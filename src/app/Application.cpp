#include "app/Application.hpp"

#include <array>
#include <atomic>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "FreeRTOS.h"
#include "hardware/irq.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"
#include "hardware/watchdog.h"
#include "pico/error.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/BuildInfo.hpp"
#include "barometer/Bmp388.hpp"
#include "battery/BatteryMonitor.hpp"
#include "board/BoardDefinition.hpp"
#include "gps/NmeaGps.hpp"
#include "imu/Mpu9250.hpp"
#include "imu/ImuCapture.hpp"
#include "network/NetworkDiagnostics.hpp"
#include "platform/BoardPlatform.hpp"
#include "platform/PicoBatteryMonitor.hpp"
#include "platform/PicoBmp388Bus.hpp"
#include "platform/PicoMpu9250Bus.hpp"
#include "rc/Crsf.hpp"
#include "rc/RcConfigurationRegistry.hpp"
#include "rc/SpscByteRing.hpp"
#include "services/HealthRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"
#include "services/WifiStatePolicy.hpp"
#include "storage/ConfigurationPolicy.hpp"
#include "storage/FlashConfigurationBackend.hpp"
#include "storage/PersistentConfiguration.hpp"
#include "telemetry/CrsfTelemetry.hpp"
#include "utility/LockFreeLatestValue.hpp"
#include "web/HttpServer.hpp"
#include "web/JsonWriter.hpp"

namespace gasb::app {
namespace {

/*
 * APPLICATION.CPP READING GUIDE
 * =============================
 *
 * This file is the composition root for the firmware.  The smaller headers
 * implement reusable policies and drivers; this file creates their long-lived
 * objects, connects them to FreeRTOS tasks, and defines which task may change
 * each piece of state.
 *
 * Start-up, in order:
 *
 *   main()
 *     -> sets every actuator-capable GPIO to its safe level
 *     -> calls Application::CreateTasks()
 *          -> reads and validates both internal-flash configuration slots
 *          -> loads the newest valid configuration, or safe defaults
 *          -> creates every application task with static stack/TCB storage
 *     -> starts the FreeRTOS scheduler
 *
 * The principal run-time paths are:
 *
 *   USB text -> CliTask -> ProcessLine -> command_queue
 *                                      -> ConfigurationTask -> ProcessCommand
 *
 *   RP3 bytes -> UART0 interrupt -> rc_rx_ring -> RcInputTask -> rc_snapshot
 *
 *   GP28/ADC2 -> BatteryTask -> battery_snapshot -> CLI/health/HTTP
 *
 *   GP20/GP21 -> I2C0 -> BarometerTask -> barometer_snapshot -> CLI/health/HTTP
 *
 *   NEO-6M bytes -> UART1 interrupt -> gps_rx_ring -> GpsTask -> gps_snapshot
 *
 *   GP22 IRQ -> FlightLoopTask/Core 1 -> SPI0 MPU-9250 -> imu_snapshot
 *
 *   producers -> atomics/registries -> HealthTask -> maintenance_snapshot
 *                                                  -> HTTP readers
 *
 * Task ownership is intentional:
 *
 *   Core0Startup      publishes the Core 0 heartbeat and initial banner.
 *   FlightLoop        owns SPI0/MPU-9250 and the DRDY-driven 1 kHz Core 1 path.
 *   Watchdog          is the only periodic hardware-watchdog feeder.
 *   Health            derives health states and publishes coherent diagnostics.
 *   Configuration     serializes state mutations and is the only application
 *                     task allowed to erase/program configuration flash.
 *   Cli               collects bounded USB input and performs read-only output.
 *   Http              owns the local maintenance server and its client loop.
 *   RcInput           owns the CRSF parser; the UART ISR only queues bytes.
 *   Battery           owns ADC2 sampling, oversampling, filtering, and alarms.
 *   Barometer         owns I2C0, BMP388 compensation, recovery, and altitude zero.
 *   Gps               owns bounded NMEA assembly, parsing, and fix publication.
 *
 * Core 0 currently owns every service that may allocate, block, print, touch
 * flash, or use networking.  Core 1 remains deliberately quiet so later flight
 * timing work begins from a controlled baseline.
 *
 * There are three synchronization styles in this file:
 *
 *   1. Atomics for independent counters, flags, timestamps, and registry values.
 *   2. Very short critical-section copies for structures whose fields must be
 *      observed together (maintenance_snapshot and rc_snapshot).
 *   3. Single-writer ownership for complex mutations (ConfigurationTask) and
 *      CRSF parsing (RcInputTask).
 *
 * Safety boundary for Phase 10: RC switch positions are diagnostic only, PWM is
 * never enabled, actuator outputs stay low, and StateRequest::Arm is rejected.
 */

// ---------------------------------------------------------------------------
// Compile-time scheduling, protocol, and buffer limits
// ---------------------------------------------------------------------------

// FreeRTOS represents eligible cores as a bit mask.  Keeping these names
// avoids scattering magic values such as 0x1 and 0x2 through task creation.
constexpr UBaseType_t kCore0Mask = 1U << 0U;
constexpr UBaseType_t kCore1Mask = 1U << 1U;

// Static task stack sizes are in StackType_t words, not bytes.  They are
// deliberately visible together so the `tasks` CLI output can be used to
// review each high-water mark after a representative bench run.
constexpr configSTACK_DEPTH_TYPE kStartupStackWords = 1536U;
constexpr configSTACK_DEPTH_TYPE kFlightLoopStackWords = 2048U;
constexpr configSTACK_DEPTH_TYPE kSupervisorStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kHealthStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kConfigurationStackWords = 1536U;
constexpr configSTACK_DEPTH_TYPE kCliStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kHttpStackWords = 3584U;
constexpr configSTACK_DEPTH_TYPE kRcInputStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kBatteryStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kBarometerStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kGpsStackWords = 1024U;
constexpr std::uint32_t kWatchdogTestDelayMs = 2000U;
constexpr std::size_t kCliLineCapacity = 96U;
constexpr std::uint32_t kCrsfBaud = 420'000U;
constexpr std::size_t kRcDrainBatch = 256U;
constexpr std::size_t kGpsDrainBatch = 256U;

// A heartbeat is read by the watchdog from the other core.  A non-lock-free
// atomic implementation could use a hidden lock, which is unacceptable in the
// liveness path and could deadlock if a core had stopped making progress.
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "Cross-core heartbeats must be lock-free");

struct TaskSlot final {
    // Temporary description used while collecting live FreeRTOS task data.
    // `observed_core` is written by application code; the affinity/priority
    // fields reported by FreeRTOS describe how the scheduler is configured.
    const char* name;
    UBaseType_t expected_affinity;
    TaskHandle_t handle;
    std::atomic<std::int32_t>* observed_core;
};

struct PublishedTask final {
    // Plain-data copy suitable for a CLI line or bounded JSON response.  No
    // TaskHandle_t escapes into an HTTP snapshot.
    const char* name{nullptr};
    std::uint32_t expected_mask{0U};
    std::uint32_t actual_mask{0U};
    std::int32_t observed_core{-1};
    std::uint32_t priority{0U};
    std::uint32_t stack_free_words{0U};
};

struct MaintenanceSnapshot final {
    // One coherent, read-only view of the maintenance plane.  HealthTask is
    // the publisher; HTTP and other diagnostic consumers only copy this view.
    SystemState state{SystemState::BOOT};
    std::uint32_t state_sequence{0U};
    std::uint32_t timestamp_ms{0U};
    const char* reset_reason{"OTHER_RESET"};
    const char* build{"unknown"};
    bool wifi_active{false};
    bool wifi_healthy{false};
    std::uint32_t core0_max_gap_us{0U};
    std::uint32_t http_requests{0U};
    std::uint32_t http_max_request_us{0U};
    bool configuration_dirty{false};
    bool configuration_fault{true};
    bool configuration_arming_blocked{true};
    std::uint32_t configuration_revision{0U};
    std::array<HealthEntry, HealthRegistry::kCount> health_entries{};
    std::array<PublishedTask, 13U> tasks{};
    std::size_t task_count{0U};
};

struct RcDiagnosticSnapshot final {
    // CRSF channel and link frames arrive independently.  Publishing them with
    // counters in this wrapper prevents a reader from walking parser internals.
    Snapshot<rc::ChannelData> channels{};
    Snapshot<rc::LinkStatistics> link{};
    rc::ParserCounters counters{};
    std::uint32_t ring_overflows{0U};
};

struct TelemetryDiagnosticSnapshot final {
    telemetry::Counters counters{};
    telemetry::RateConfiguration rates{};
    std::uint32_t tx_bytes_sent{0U};
    std::uint32_t tx_ring_overflows{0U};
    std::uint32_t tx_ring_pending{0U};
    std::uint32_t bytes_in_budget_window{0U};
};

struct GpsDiagnosticSnapshot final {
    Snapshot<gps::Fix> fix{};
    gps::Counters counters{};
    gps::Status status{};
    std::uint32_t ring_overflows{0U};
};

struct BarometerDiagnosticSnapshot final {
    // BarometerTask is the sole driver owner. This plain diagnostic copy keeps
    // HTTP and CLI readers away from mutable I2C/recovery state.
    Snapshot<barometer::Reading> reading{};
    barometer::Counters counters{};
    barometer::Status status{};
    std::uint32_t noise_centi_pa_rms{0U};
    std::uint32_t noise_sample_count{0U};
};

struct ImuDiagnosticSnapshot final {
    Snapshot<imu::Reading> sample{};
    imu::Counters counters{};
    imu::Status status{};
    imu::TimingStatistics timing{};
    imu::Configuration configuration{};
};

// ---------------------------------------------------------------------------
// Cross-task and cross-core publication state
// ---------------------------------------------------------------------------

// Cross-core shared state.  Atomics make each individual value safe to access
// concurrently; related values that must agree are copied as one protected
// MaintenanceSnapshot below.
std::atomic<std::uint32_t> core0_heartbeat{0U};
std::atomic<std::uint32_t> core1_heartbeat{0U};
std::atomic<std::uint32_t> core0_last_ms{0U};
std::atomic<std::uint32_t> core1_last_ms{0U};
std::atomic<std::int32_t> core0_observed{-1};
std::atomic<std::int32_t> rc_observed{-1};
std::atomic<std::int32_t> battery_observed{-1};
std::atomic<std::int32_t> barometer_observed{-1};
std::atomic<std::int32_t> gps_observed{-1};
std::atomic<std::int32_t> imu_observed{-1};
std::atomic<std::uint32_t> imu_irq_count{0U};
std::atomic<std::uint32_t> imu_last_irq_us{0U};
std::atomic<bool> imu_timing_clear_requested{false};
std::atomic<bool> barometer_zero_requested{false};
std::atomic<bool> watchdog_enabled{false};
std::atomic<std::uint32_t> watchdog_test_at_ms{0U};
std::atomic<std::uint32_t> led_test_until_ms{0U};
std::atomic<bool> wifi_requested{false};
std::atomic<bool> wifi_active{false};
std::atomic<bool> wifi_healthy{false};
std::atomic<std::uint32_t> core0_max_gap_us{0U};
std::atomic<std::uint32_t> http_request_count{0U};
std::atomic<std::uint32_t> http_max_request_us{0U};
// HTTP consumes this published copy rather than walking mutable live state.
// The CLI has separate explicit renderers for interactive diagnostics.  The
// snapshot is copied while a very short FreeRTOS critical section is held, so
// it must remain a small, trivially copyable diagnostic structure.
MaintenanceSnapshot maintenance_snapshot{};
RcDiagnosticSnapshot rc_snapshot{};
TelemetryDiagnosticSnapshot telemetry_snapshot{};
Snapshot<battery::Reading> battery_snapshot{};
BarometerDiagnosticSnapshot barometer_snapshot{};
GpsDiagnosticSnapshot gps_snapshot{};
LockFreeLatestValue<ImuDiagnosticSnapshot> imu_snapshot{};
// The ISR is the sole producer and RcInputTask is the sole consumer of this
// fixed ring.  When full it drops new bytes and increments an overflow counter;
// it never allocates memory or blocks inside the interrupt.
rc::SpscByteRing<1024U> rc_rx_ring{};
rc::SpscByteRing<256U> rc_tx_ring{};
rc::SpscByteRing<512U> gps_rx_ring{};
// Only RcInputTask calls Feed()/SetConfiguration().  Everyone else reads the
// separately published rc_snapshot.
rc::CrsfParser crsf_parser{};
telemetry::Scheduler telemetry_scheduler{};
gps::NmeaGps nmea_gps{};
std::atomic<std::uint32_t> crsf_tx_bytes_sent{0U};

// ---------------------------------------------------------------------------
// Static FreeRTOS task storage and handles
// ---------------------------------------------------------------------------

// `xTaskCreateStaticAffinitySet()` does not allocate these objects.  They must
// have static lifetime because FreeRTOS uses them until the task is deleted
// (which this firmware never does).
StackType_t core0_startup_stack[kStartupStackWords]{};
StackType_t flight_loop_stack[kFlightLoopStackWords]{};
StackType_t watchdog_stack[kSupervisorStackWords]{};
StackType_t health_stack[kHealthStackWords]{};
StackType_t configuration_stack[kConfigurationStackWords]{};
StackType_t cli_stack[kCliStackWords]{};
StackType_t http_stack[kHttpStackWords]{};
StackType_t rc_input_stack[kRcInputStackWords]{};
StackType_t battery_stack[kBatteryStackWords]{};
StackType_t barometer_stack[kBarometerStackWords]{};
StackType_t gps_stack[kGpsStackWords]{};
StaticTask_t core0_startup_tcb{};
StaticTask_t flight_loop_tcb{};
StaticTask_t watchdog_tcb{};
StaticTask_t health_tcb{};
StaticTask_t configuration_tcb{};
StaticTask_t cli_tcb{};
StaticTask_t http_tcb{};
StaticTask_t rc_input_tcb{};
StaticTask_t battery_tcb{};
StaticTask_t barometer_tcb{};
StaticTask_t gps_tcb{};

TaskHandle_t core0_startup_handle{nullptr};
TaskHandle_t flight_loop_handle{nullptr};
TaskHandle_t watchdog_handle{nullptr};
TaskHandle_t health_handle{nullptr};
TaskHandle_t configuration_handle{nullptr};
TaskHandle_t cli_handle{nullptr};
TaskHandle_t http_handle{nullptr};
TaskHandle_t rc_input_handle{nullptr};
TaskHandle_t battery_handle{nullptr};
TaskHandle_t barometer_handle{nullptr};
TaskHandle_t gps_handle{nullptr};

// ---------------------------------------------------------------------------
// Long-lived application services and configuration state
// ---------------------------------------------------------------------------

// These objects intentionally have static lifetime.  There is no object graph
// allocated during start-up, and the registries remain valid for every task.
SystemStateMachine state_machine{};
HealthRegistry health{};
RamParameterRegistry parameters{};
rc::RcConfigurationRegistry rc_configuration_registry{};
storage::FlashConfigurationBackend flash_configuration{};
storage::ConfigurationDiagnostics configuration_diagnostics{};
SystemCommandQueue<16U> command_queue{};
MaintenanceTimer maintenance_timer{};
platform::PicoBatteryMonitor pico_battery_monitor{};
platform::PicoBmp388Bus pico_bmp388_bus{};
barometer::Bmp388 bmp388{pico_bmp388_bus};
platform::PicoMpu9250Bus pico_mpu9250_bus{};
imu::Mpu9250 mpu9250{pico_mpu9250_bus};
imu::TimingAccumulator imu_timing{};
imu::ImuCapture imu_capture{};

// A dirty bit means the live RAM value differs from the last accepted flash
// image.  Separate calibration bits let `config list` explain exactly which RC
// field is pending.  The following atomics are a small published summary of the
// richer diagnostics returned by FlashConfigurationBackend.
std::array<std::atomic<bool>, RamParameterRegistry::kCount> parameter_dirty{};
std::array<std::array<std::atomic<bool>, 6U>, rc::kChannelCount> calibration_dirty{};
std::atomic<bool> configuration_has_saved{false};
std::atomic<bool> configuration_used_defaults{true};
std::atomic<bool> configuration_arming_blocked{true};
std::atomic<bool> configuration_migration_pending{false};
std::atomic<bool> configuration_slot_a_valid{false};
std::atomic<bool> configuration_slot_b_valid{false};
std::atomic<std::uint8_t> configuration_slot_a_error{
    static_cast<std::uint8_t>(storage::RecordError::Magic)};
std::atomic<std::uint8_t> configuration_slot_b_error{
    static_cast<std::uint8_t>(storage::RecordError::Magic)};
std::atomic<std::uint8_t> configuration_active_slot{
    static_cast<std::uint8_t>(storage::SlotSelection::None)};
std::atomic<std::uint32_t> configuration_revision{0U};
std::atomic<std::uint32_t> configuration_unknown_ids{0U};

// ---------------------------------------------------------------------------
// Small state, timing, and persistence helpers
// ---------------------------------------------------------------------------

// Milliseconds are convenient for operator-facing timeouts and health ages;
// microseconds are retained where RC frame age and service jitter need finer
// resolution.  Both Pico clocks are monotonic since boot.
[[nodiscard]] std::uint32_t NowMs() noexcept {
    return to_ms_since_boot(get_absolute_time());
}

[[nodiscard]] std::uint64_t NowUs() noexcept {
    return time_us_64();
}

[[nodiscard]] bool IsMaintenance() noexcept {
    return state_machine.State() == SystemState::MAINTENANCE;
}

void SetAllConfigurationDirty(bool dirty) noexcept {
    // Used after a successful save (clear everything) and after loading an old
    // or forward-extended record (mark everything for canonical rewrite).
    for (auto& value : parameter_dirty) value.store(dirty, std::memory_order_release);
    for (auto& channel : calibration_dirty) {
        for (auto& value : channel) value.store(dirty, std::memory_order_release);
    }
}

[[nodiscard]] bool AnyConfigurationDirty() noexcept {
    for (const auto& value : parameter_dirty) {
        if (value.load(std::memory_order_acquire))
            return true;
    }
    for (const auto& channel : calibration_dirty) {
        for (const auto& value : channel) {
            if (value.load(std::memory_order_acquire))
                return true;
        }
    }
    return false;
}

void PublishConfigurationDiagnostics(
    const storage::ConfigurationDiagnostics& diagnostics) noexcept {
    // The backend returns one ordinary structure after validating flash.  Copy
    // its fields to atomics so the health, HTTP, and CLI tasks never read flash
    // sectors or race a backend scratch buffer.
    configuration_slot_a_valid.store(diagnostics.slot_a_valid, std::memory_order_release);
    configuration_slot_b_valid.store(diagnostics.slot_b_valid, std::memory_order_release);
    configuration_slot_a_error.store(static_cast<std::uint8_t>(diagnostics.slot_a_error),
                                     std::memory_order_release);
    configuration_slot_b_error.store(static_cast<std::uint8_t>(diagnostics.slot_b_error),
                                     std::memory_order_release);
    configuration_active_slot.store(static_cast<std::uint8_t>(diagnostics.active_slot),
                                    std::memory_order_release);
    configuration_revision.store(diagnostics.revision, std::memory_order_release);
    configuration_unknown_ids.store(diagnostics.unknown_ids, std::memory_order_release);
    configuration_has_saved.store(diagnostics.active_slot != storage::SlotSelection::None,
                                  std::memory_order_release);
    configuration_used_defaults.store(diagnostics.used_defaults, std::memory_order_release);
    const bool acknowledged =
        parameters.Get(RamParameterRegistry::kAcknowledgeDefaultConfigIndex).Value() != 0U;
    // A blank/corrupt board may operate diagnostically on safe defaults, but a
    // future arming path must remain blocked until the owner explicitly accepts
    // those defaults.  Merely rebooting does not count as acknowledgement.
    configuration_arming_blocked.store(
        storage::ConfigurationArmingBlocked(diagnostics.used_defaults, acknowledged),
        std::memory_order_release);
    configuration_migration_pending.store(diagnostics.migrated || diagnostics.unknown_ids != 0U,
                                          std::memory_order_release);
}

void InitializeConfigurationPersistence() noexcept {
    // Called before the scheduler starts.  Load() performs read-only XIP flash
    // inspection and applies one complete validated image.  Actual erase and
    // program operations happen later only in ConfigurationTask.
    configuration_diagnostics = flash_configuration.Load(parameters, rc_configuration_registry);
    PublishConfigurationDiagnostics(configuration_diagnostics);
    SetAllConfigurationDirty(configuration_diagnostics.migrated ||
                             configuration_diagnostics.unknown_ids != 0U);
}

[[nodiscard]] const char* ParameterPersistence(std::size_t index) noexcept {
    // These labels describe RAM versus the selected flash record; they are not
    // generic storage media names.  DEFAULT_FAULT means no valid record existed.
    if (parameter_dirty[index].load(std::memory_order_acquire))
        return "PENDING_SAVE";
    if (configuration_used_defaults.load(std::memory_order_acquire) &&
        !configuration_has_saved.load(std::memory_order_acquire)) {
        return "DEFAULT_FAULT";
    }
    return "SAVED";
}

[[nodiscard]] const char* CalibrationPersistence(std::size_t channel,
                                                 rc::CalibrationField field) noexcept {
    const std::size_t field_index = static_cast<std::size_t>(field);
    if (calibration_dirty[channel][field_index].load(std::memory_order_acquire)) {
        return "PENDING_SAVE";
    }
    if (configuration_used_defaults.load(std::memory_order_acquire) &&
        !configuration_has_saved.load(std::memory_order_acquire)) {
        return "DEFAULT_FAULT";
    }
    return "SAVED";
}

void UpdateMaximum(std::atomic<std::uint32_t>& maximum, std::uint32_t value) noexcept {
    // Lock-free compare/exchange implements an atomic "maximum so far".  If a
    // competing task raises the maximum first, `observed` is refreshed and the
    // loop decides whether our value still needs publishing.
    std::uint32_t observed = maximum.load(std::memory_order_relaxed);
    while (value > observed &&
           !maximum.compare_exchange_weak(observed, value, std::memory_order_relaxed)) {
    }
}

[[nodiscard]] std::size_t CollectTasks(std::array<PublishedTask, 13U>& output) noexcept {
    // The two network task handles are created inside Pico SDK/lwIP, so they
    // are looked up by their stable RTOS names.  A missing handle is skipped
    // during early start-up rather than rendered as a fake healthy task.
    const TaskSlot tasks[] = {
        {"Core0Startup", kCore0Mask, core0_startup_handle, &core0_observed},
        {"FlightLoop", kCore1Mask, flight_loop_handle, &imu_observed},
        {"Watchdog", kCore0Mask, watchdog_handle, &core0_observed},
        {"Health", kCore0Mask, health_handle, &core0_observed},
        {"Configuration", kCore0Mask, configuration_handle, &core0_observed},
        {"Cli", kCore0Mask, cli_handle, &core0_observed},
        {"Http", kCore0Mask, http_handle, &core0_observed},
        {"RcInput", kCore0Mask, rc_input_handle, &rc_observed},
        {"Battery", kCore0Mask, battery_handle, &battery_observed},
        {"Barometer", kCore0Mask, barometer_handle, &barometer_observed},
        {"Gps", kCore0Mask, gps_handle, &gps_observed},
        {"Cyw43Worker", kCore0Mask, xTaskGetHandle("async_context_task"), &core0_observed},
        {"LwipTcpip", kCore0Mask, xTaskGetHandle("LwipTcpip"), &core0_observed},
    };
    std::size_t count = 0U;
    for (const auto& task : tasks) {
        if (task.handle == nullptr || count >= output.size())
            continue;
        TaskStatus_t status{};
        vTaskGetInfo(task.handle, &status, pdTRUE, eInvalid);
        output[count++] = {
            task.name,
            static_cast<std::uint32_t>(task.expected_affinity),
            static_cast<std::uint32_t>(status.uxCoreAffinityMask),
            task.observed_core->load(std::memory_order_acquire),
            static_cast<std::uint32_t>(status.uxCurrentPriority),
            static_cast<std::uint32_t>(status.usStackHighWaterMark),
        };
    }
    return count;
}

void PublishMaintenanceSnapshot(std::uint32_t now_ms) noexcept {
    // Build `next` without holding the critical section.  Registry lookups and
    // vTaskGetInfo() are bounded but much too slow to run with interrupts and
    // scheduling constrained.  Only the final structure assignment is atomic.
    MaintenanceSnapshot next{};
    next.state = state_machine.State();
    next.state_sequence = state_machine.Sequence();
    next.timestamp_ms = now_ms;
    next.reset_reason = platform::ToString(platform::CaptureResetReason());
    next.build = BuildInfo::GitCommit();
    next.wifi_active = wifi_active.load(std::memory_order_acquire);
    next.wifi_healthy = wifi_healthy.load(std::memory_order_acquire);
    next.core0_max_gap_us = core0_max_gap_us.load(std::memory_order_acquire);
    next.http_requests = http_request_count.load(std::memory_order_acquire);
    next.http_max_request_us = http_max_request_us.load(std::memory_order_acquire);
    next.configuration_dirty = AnyConfigurationDirty();
    next.configuration_fault = !configuration_slot_a_valid.load(std::memory_order_acquire) ||
                               !configuration_slot_b_valid.load(std::memory_order_acquire);
    next.configuration_arming_blocked =
        configuration_arming_blocked.load(std::memory_order_acquire);
    next.configuration_revision = configuration_revision.load(std::memory_order_acquire);
    for (std::size_t index = 0U; index < HealthRegistry::kCount; ++index) {
        next.health_entries[index] = health.Get(static_cast<HealthComponent>(index));
    }
    next.task_count = CollectTasks(next.tasks);
    // Protect only the structure assignment.  Do all potentially slow work
    // above: disabling scheduling/interrupt service for longer than necessary
    // harms real-time latency on both cores.
    taskENTER_CRITICAL();
    maintenance_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] MaintenanceSnapshot LoadMaintenanceSnapshot() noexcept {
    // A structure copy is many individual machine operations.  The matching
    // critical section prevents a reader from observing half the old snapshot
    // and half the newly published one.
    taskENTER_CRITICAL();
    const MaintenanceSnapshot snapshot = maintenance_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

void PublishRcSnapshot() noexcept {
    // RcInputTask is the only parser owner.  It copies complete parser outputs
    // here after draining queued UART bytes; readers never see a partly decoded
    // CRSF frame.
    RcDiagnosticSnapshot next{};
    next.channels = crsf_parser.Channels();
    next.link = crsf_parser.Link();
    next.counters = crsf_parser.Counters();
    next.ring_overflows = rc_rx_ring.OverflowCount();
    taskENTER_CRITICAL();
    rc_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] RcDiagnosticSnapshot LoadRcSnapshot() noexcept {
    // Match PublishRcSnapshot's critical section so channels, link data, and
    // counters all come from the same publication instant.
    taskENTER_CRITICAL();
    const RcDiagnosticSnapshot snapshot = rc_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

[[nodiscard]] battery::Configuration BatteryConfiguration() noexcept {
    battery::Configuration configuration{};
    configuration.scale_milli = parameters.Get(RamParameterRegistry::kBatteryScaleIndex).Value();
    configuration.cell_count = static_cast<std::uint8_t>(
        parameters.Get(RamParameterRegistry::kBatteryCellCountIndex).Value());
    configuration.warning_per_cell_mv =
        parameters.Get(RamParameterRegistry::kBatteryWarningIndex).Value();
    configuration.critical_per_cell_mv =
        parameters.Get(RamParameterRegistry::kBatteryCriticalIndex).Value();
    configuration.hysteresis_per_cell_mv =
        parameters.Get(RamParameterRegistry::kBatteryHysteresisIndex).Value();
    configuration.filter_milli_hz =
        parameters.Get(RamParameterRegistry::kBatteryFilterIndex).Value();
    return configuration;
}

void PublishBatterySnapshot(const battery::Reading& reading) noexcept {
    Snapshot<battery::Reading> next{};
    next.value = reading;
    next.timestamp_us = NowUs();
    next.sequence = reading.sequence;
    next.validity = reading.fault == battery::Fault::None ? Validity::Valid : Validity::Invalid;
    taskENTER_CRITICAL();
    battery_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] Snapshot<battery::Reading> LoadBatterySnapshot() noexcept {
    taskENTER_CRITICAL();
    const auto snapshot = battery_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

[[nodiscard]] std::uint32_t BatteryAgeMs(const Snapshot<battery::Reading>& snapshot,
                                         std::uint64_t now_us) noexcept {
    if (snapshot.sequence == 0U || now_us < snapshot.timestamp_us)
        return UINT32_MAX;
    const std::uint64_t age_ms = (now_us - snapshot.timestamp_us) / 1000U;
    return age_ms > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age_ms);
}

[[nodiscard]] barometer::Configuration BarometerConfiguration() noexcept {
    // Translate persisted scalar parameters into the strongly typed driver
    // configuration. Registry validation has already rejected unsupported
    // BMP388 register encodings before values can reach this boundary.
    barometer::Configuration configuration{};
    configuration.odr_hz =
        parameters.Get(RamParameterRegistry::kBarometerOdrIndex).Value();
    configuration.iir_coefficient =
        parameters.Get(RamParameterRegistry::kBarometerIirIndex).Value();
    configuration.stale_ms =
        parameters.Get(RamParameterRegistry::kBarometerStaleIndex).Value();
    configuration.pressure_oversampling = parameters
                                                  .Get(RamParameterRegistry::
                                                           kBarometerPressureOversamplingIndex)
                                                  .Value();
    configuration.temperature_oversampling =
        parameters.Get(RamParameterRegistry::kBarometerTemperatureOversamplingIndex).Value();
    return configuration;
}

void PublishBarometerSnapshot() noexcept {
    BarometerDiagnosticSnapshot next{};
    next.reading = bmp388.Latest();
    next.counters = bmp388.DriverCounters();
    next.status = bmp388.DriverStatus();
    next.noise_centi_pa_rms = bmp388.NoiseCentiPaRms();
    next.noise_sample_count = static_cast<std::uint32_t>(bmp388.NoiseSampleCount());
    taskENTER_CRITICAL();
    barometer_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] BarometerDiagnosticSnapshot LoadBarometerSnapshot() noexcept {
    taskENTER_CRITICAL();
    const auto snapshot = barometer_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

[[nodiscard]] std::uint32_t BarometerAgeMs(const BarometerDiagnosticSnapshot& snapshot,
                                           std::uint64_t now_us) noexcept {
    if (snapshot.reading.sequence == 0U || now_us < snapshot.reading.timestamp_us) {
        return UINT32_MAX;
    }
    const std::uint64_t age_ms = (now_us - snapshot.reading.timestamp_us) / 1000U;
    return age_ms > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age_ms);
}

[[nodiscard]] bool BarometerStale(const BarometerDiagnosticSnapshot& snapshot,
                                  std::uint64_t now_us) noexcept {
    return barometer::Stale(
        snapshot.reading, now_us,
        parameters.Get(RamParameterRegistry::kBarometerStaleIndex).Value());
}

void PublishGpsSnapshot() noexcept {
    GpsDiagnosticSnapshot next{};
    next.fix = nmea_gps.LatestFix();
    next.counters = nmea_gps.ParserCounters();
    next.status = nmea_gps.ParserStatus();
    next.ring_overflows = gps_rx_ring.OverflowCount();
    taskENTER_CRITICAL();
    gps_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] GpsDiagnosticSnapshot LoadGpsSnapshot() noexcept {
    taskENTER_CRITICAL();
    const auto snapshot = gps_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

[[nodiscard]] std::uint32_t GpsFixAgeMs(const GpsDiagnosticSnapshot& snapshot,
                                        std::uint64_t now_us) noexcept {
    if (snapshot.fix.sequence == 0U || now_us < snapshot.fix.timestamp_us) {
        return UINT32_MAX;
    }
    const std::uint64_t age_ms = (now_us - snapshot.fix.timestamp_us) / 1000U;
    return age_ms > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age_ms);
}

[[nodiscard]] std::uint32_t GpsSentenceAgeMs(const GpsDiagnosticSnapshot& snapshot,
                                             std::uint64_t now_us) noexcept {
    if (snapshot.status.last_sentence_us == 0U || now_us < snapshot.status.last_sentence_us) {
        return UINT32_MAX;
    }
    const std::uint64_t age_ms = (now_us - snapshot.status.last_sentence_us) / 1000U;
    return age_ms > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age_ms);
}

[[nodiscard]] bool GpsFixStale(const GpsDiagnosticSnapshot& snapshot,
                               std::uint64_t now_us) noexcept {
    return gps::FixStale(snapshot.fix, snapshot.status, now_us,
                         parameters.Get(RamParameterRegistry::kGpsStaleIndex).Value());
}

[[nodiscard]] imu::Configuration ImuConfiguration() noexcept {
    imu::Configuration configuration{};
    configuration.sample_rate_hz =
        parameters.Get(RamParameterRegistry::kImuSampleRateIndex).Value();
    configuration.gyro_range_dps =
        parameters.Get(RamParameterRegistry::kImuGyroRangeIndex).Value();
    configuration.accel_range_g =
        parameters.Get(RamParameterRegistry::kImuAccelRangeIndex).Value();
    configuration.dlpf_hz = parameters.Get(RamParameterRegistry::kImuDlpfIndex).Value();
    configuration.stale_us = parameters.Get(RamParameterRegistry::kImuStaleUsIndex).Value();
    return configuration;
}

void PublishImuSnapshot(const imu::Configuration& configuration) noexcept {
    ImuDiagnosticSnapshot next{};
    next.sample = mpu9250.Latest();
    next.counters = mpu9250.DriverCounters();
    next.status = mpu9250.DriverStatus();
    next.timing = imu_timing.Statistics();
    next.configuration = configuration;
    (void)imu_snapshot.Store(next);
}

[[nodiscard]] ImuDiagnosticSnapshot LoadImuSnapshot() noexcept {
    return imu_snapshot.Load();
}

[[nodiscard]] std::uint32_t ImuAgeUs(const ImuDiagnosticSnapshot& snapshot,
                                     std::uint64_t now_us) noexcept {
    if (snapshot.sample.sequence == 0U || now_us < snapshot.sample.timestamp_us) return UINT32_MAX;
    const std::uint64_t age = now_us - snapshot.sample.timestamp_us;
    return age > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age);
}

[[nodiscard]] telemetry::RateConfiguration TelemetryRateConfiguration() noexcept {
    telemetry::RateConfiguration configuration{};
    configuration.battery_hz =
        parameters.Get(RamParameterRegistry::kTelemetryBatteryHzIndex).Value();
    configuration.gps_hz = parameters.Get(RamParameterRegistry::kTelemetryGpsHzIndex).Value();
    configuration.flight_mode_hz =
        parameters.Get(RamParameterRegistry::kTelemetryFlightModeHzIndex).Value();
    configuration.attitude_hz =
        parameters.Get(RamParameterRegistry::kTelemetryAttitudeHzIndex).Value();
    return configuration;
}

[[nodiscard]] telemetry::Sources TelemetrySources(std::uint64_t now_us) noexcept {
    telemetry::Sources sources{};
    const auto battery_state = LoadBatterySnapshot();
    sources.battery_valid = battery_state.validity == Validity::Valid &&
                            BatteryAgeMs(battery_state, now_us) <= 200U;
    if (sources.battery_valid) {
        sources.battery.voltage_mv = battery_state.value.pack_mv;
        // Phase 10 has voltage sensing only. Current and consumed capacity stay
        // explicitly zero until the future GP27 current-sensor hardware exists.
        sources.battery.current_ma = 0U;
        sources.battery.capacity_used_mah = 0U;
        sources.battery.remaining_percent = telemetry::EstimateRemainingPercent(
            battery_state.value.per_cell_mv,
            parameters.Get(RamParameterRegistry::kBatteryCriticalIndex).Value());
    }

    const auto gps_state = LoadGpsSnapshot();
    sources.gps_valid = !GpsFixStale(gps_state, now_us);
    if (sources.gps_valid) {
        const auto& fix = gps_state.fix.value;
        sources.gps.latitude_deg_e7 = fix.latitude_deg_e7;
        sources.gps.longitude_deg_e7 = fix.longitude_deg_e7;
        sources.gps.ground_speed_mm_s = fix.ground_speed_mm_s;
        sources.gps.course_mdeg = fix.course_mdeg;
        sources.gps.altitude_mm = fix.altitude_mm;
        sources.gps.satellites = fix.satellites;
    }
    sources.flight_mode = ToString(state_machine.State());
    // The byte-exact attitude encoder is reserved now, but no attitude source
    // exists until Phase 12. Keeping validity false prevents fabricated zeros.
    sources.attitude_valid = false;
    return sources;
}

void PublishTelemetrySnapshot() noexcept {
    TelemetryDiagnosticSnapshot next{};
    next.counters = telemetry_scheduler.SchedulerCounters();
    next.rates = TelemetryRateConfiguration();
    next.tx_bytes_sent = crsf_tx_bytes_sent.load(std::memory_order_acquire);
    next.tx_ring_overflows = rc_tx_ring.OverflowCount();
    next.tx_ring_pending = static_cast<std::uint32_t>(rc_tx_ring.Size());
    next.bytes_in_budget_window = telemetry_scheduler.BytesThisWindow();
    taskENTER_CRITICAL();
    telemetry_snapshot = next;
    taskEXIT_CRITICAL();
}

[[nodiscard]] TelemetryDiagnosticSnapshot LoadTelemetrySnapshot() noexcept {
    taskENTER_CRITICAL();
    const auto snapshot = telemetry_snapshot;
    taskEXIT_CRITICAL();
    return snapshot;
}

[[nodiscard]] rc::Configuration RcConfiguration() noexcept {
    // Translate the generic parameter registry into the strongly typed CRSF
    // configuration expected by the parser.  Registry validation guarantees
    // unique channel mappings and ordered thresholds before values reach here.
    rc::Configuration configuration{};
    configuration.map.roll =
        static_cast<std::uint8_t>(parameters.Get(RamParameterRegistry::kRcMapRollIndex).Value());
    configuration.map.pitch =
        static_cast<std::uint8_t>(parameters.Get(RamParameterRegistry::kRcMapPitchIndex).Value());
    configuration.map.throttle = static_cast<std::uint8_t>(
        parameters.Get(RamParameterRegistry::kRcMapThrottleIndex).Value());
    configuration.map.yaw =
        static_cast<std::uint8_t>(parameters.Get(RamParameterRegistry::kRcMapYawIndex).Value());
    configuration.map.arm =
        static_cast<std::uint8_t>(parameters.Get(RamParameterRegistry::kRcMapArmIndex).Value());
    configuration.map.mode =
        static_cast<std::uint8_t>(parameters.Get(RamParameterRegistry::kRcMapModeIndex).Value());
    configuration.arm_high_us =
        static_cast<std::uint16_t>(parameters.Get(RamParameterRegistry::kRcArmHighIndex).Value());
    configuration.arm_low_us =
        static_cast<std::uint16_t>(parameters.Get(RamParameterRegistry::kRcArmLowIndex).Value());
    configuration.mode_low_us =
        static_cast<std::uint16_t>(parameters.Get(RamParameterRegistry::kRcModeLowIndex).Value());
    configuration.mode_high_us =
        static_cast<std::uint16_t>(parameters.Get(RamParameterRegistry::kRcModeHighIndex).Value());
    for (std::size_t channel = 0U; channel < rc::kChannelCount; ++channel) {
        configuration.channels[channel] = rc_configuration_registry.Get(channel);
    }
    return configuration;
}

[[nodiscard]] std::uint32_t RcFrameAgeMs(const RcDiagnosticSnapshot& snapshot,
                                         std::uint64_t now_us) noexcept {
    // UINT32_MAX is an explicit "unknown/unavailable" sentinel.  Saturation
    // also prevents a very old timestamp from wrapping into a deceptively young
    // frame age.
    if (snapshot.channels.validity != Validity::Valid || now_us < snapshot.channels.timestamp_us) {
        return UINT32_MAX;
    }
    const std::uint64_t age_ms = (now_us - snapshot.channels.timestamp_us) / 1000U;
    return age_ms > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(age_ms);
}

[[nodiscard]] bool RcLinkLost(const RcDiagnosticSnapshot& snapshot, std::uint64_t now_us) noexcept {
    return rc::LinkLost(snapshot.channels, now_us,
                        parameters.Get(RamParameterRegistry::kRcTimeoutIndex).Value());
}

[[nodiscard]] std::int32_t NormalizedMilli(float value) noexcept {
    // JsonWriter emits fixed-point values without printf/heap formatting.  The
    // parser's [-1, +1] float is therefore rounded to integer thousandths here.
    const float scaled = value * 1000.0F;
    return static_cast<std::int32_t>(scaled >= 0.0F ? scaled + 0.5F : scaled - 0.5F);
}

[[nodiscard]] std::int32_t ScaledFloat(float value, float scale) noexcept {
    if (!std::isfinite(value)) return 0;
    const double scaled = static_cast<double>(value) * static_cast<double>(scale);
    if (scaled >= static_cast<double>(INT32_MAX)) return INT32_MAX;
    if (scaled <= static_cast<double>(INT32_MIN)) return INT32_MIN;
    return static_cast<std::int32_t>(scaled >= 0.0 ? scaled + 0.5 : scaled - 0.5);
}

[[nodiscard]] const char* ToString(rc::ReportedMode mode) noexcept {
    switch (mode) {
        case rc::ReportedMode::Low:
            return "LOW";
        case rc::ReportedMode::Middle:
            return "MIDDLE";
        case rc::ReportedMode::High:
            return "HIGH";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ImuModelName(std::uint8_t who_am_i) noexcept {
    return who_am_i == imu::kMpu9250WhoAmI
               ? "MPU-9250"
               : (who_am_i == imu::kMpu6500WhoAmI ? "MPU-6500" : "UNKNOWN");
}

// ---------------------------------------------------------------------------
// Bounded JSON serialization for the local read-only HTTP API
// ---------------------------------------------------------------------------

// Every Write* function appends into JsonWriter's caller-owned fixed buffer and
// returns false as soon as capacity is exhausted.  The long `&&` expressions
// are deliberate short-circuit pipelines: after any failed append, no later
// field is attempted and HttpServer can return an explicit error instead of
// sending truncated JSON.
[[nodiscard]] bool WriteStatusObject(web::JsonWriter& json,
                                     const MaintenanceSnapshot& snapshot) noexcept {
    return json.BeginObject() && json.Key("state") && json.String(ToString(snapshot.state)) &&
           json.Key("state_sequence") && json.Unsigned(snapshot.state_sequence) &&
           json.Key("uptime_ms") && json.Unsigned(snapshot.timestamp_ms) && json.Key("reset") &&
           json.String(snapshot.reset_reason) && json.Key("build") && json.String(snapshot.build) &&
           json.Key("wifi_active") && json.Boolean(snapshot.wifi_active) &&
           json.Key("wifi_healthy") && json.Boolean(snapshot.wifi_healthy) &&
           json.Key("outputs_safe") && json.Boolean(true) && json.Key("core0_max_gap_us") &&
           json.Unsigned(snapshot.core0_max_gap_us) && json.Key("http_requests") &&
           json.Unsigned(snapshot.http_requests) && json.Key("http_max_request_us") &&
           json.Unsigned(snapshot.http_max_request_us) && json.Key("configuration_dirty") &&
           json.Boolean(snapshot.configuration_dirty) && json.Key("configuration_fault") &&
           json.Boolean(snapshot.configuration_fault) && json.Key("configuration_arming_blocked") &&
           json.Boolean(snapshot.configuration_arming_blocked) &&
           json.Key("configuration_revision") && json.Unsigned(snapshot.configuration_revision) &&
           json.EndObject();
}

[[nodiscard]] bool WriteHealthArray(web::JsonWriter& json,
                                    const MaintenanceSnapshot& snapshot) noexcept {
    if (!json.BeginArray())
        return false;
    for (std::size_t index = 0U; index < HealthRegistry::kCount; ++index) {
        const auto component = static_cast<HealthComponent>(index);
        const auto& entry = snapshot.health_entries[index];
        if (!(json.BeginObject() && json.Key("component") && json.String(ToString(component)) &&
              json.Key("state") && json.String(ToString(entry.state)) && json.Key("sequence") &&
              json.Unsigned(entry.sequence) && json.Key("age_ms") &&
              json.Unsigned(snapshot.timestamp_ms - entry.last_update_ms) && json.Key("faults") &&
              json.Unsigned(entry.fault_count) && json.EndObject())) {
            return false;
        }
    }
    return json.EndArray();
}

[[nodiscard]] bool WriteTaskArray(web::JsonWriter& json,
                                  const MaintenanceSnapshot& snapshot) noexcept {
    if (!json.BeginArray())
        return false;
    for (std::size_t index = 0U; index < snapshot.task_count; ++index) {
        const auto& task = snapshot.tasks[index];
        if (!(json.BeginObject() && json.Key("name") && json.String(task.name) &&
              json.Key("expected_mask") && json.Unsigned(task.expected_mask) &&
              json.Key("actual_mask") && json.Unsigned(task.actual_mask) && json.Key("core") &&
              json.Signed(task.observed_core) && json.Key("priority") &&
              json.Unsigned(task.priority) && json.Key("stack_free_words") &&
              json.Unsigned(task.stack_free_words) && json.EndObject())) {
            return false;
        }
    }
    return json.EndArray();
}

[[nodiscard]] bool WriteRcChannelsUs(web::JsonWriter& json,
                                     const RcDiagnosticSnapshot& snapshot) noexcept {
    if (!json.BeginArray())
        return false;
    for (const auto value : snapshot.channels.value.microseconds) {
        if (!json.Signed(value))
            return false;
    }
    return json.EndArray();
}

[[nodiscard]] bool WriteRcObject(web::JsonWriter& json, const RcDiagnosticSnapshot& snapshot,
                                 std::uint64_t now_us) noexcept {
    // This is the detailed on-demand RC endpoint.  SSE uses the smaller event
    // form below so a complete event always fits its bounded response buffer.
    const bool valid = snapshot.channels.validity == Validity::Valid;
    if (!(json.BeginObject() && json.Key("valid") && json.Boolean(valid) && json.Key("sequence") &&
          json.Unsigned(snapshot.channels.sequence) && json.Key("frame_age_ms") &&
          json.Unsigned(RcFrameAgeMs(snapshot, now_us)) && json.Key("link_lost") &&
          json.Boolean(RcLinkLost(snapshot, now_us)) && json.Key("ticks") && json.BeginArray())) {
        return false;
    }
    for (const auto value : snapshot.channels.value.ticks) {
        if (!json.Unsigned(value))
            return false;
    }
    if (!(json.EndArray() && json.Key("microseconds") && WriteRcChannelsUs(json, snapshot) &&
          json.Key("normalized") && json.BeginArray())) {
        return false;
    }
    for (const auto value : snapshot.channels.value.normalized) {
        if (!json.Fixed(NormalizedMilli(value), 3U))
            return false;
    }
    const auto& mapped = snapshot.channels.value.mapped;
    const auto& link = snapshot.link.value;
    const auto& counters = snapshot.counters;
    return json.EndArray() && json.Key("mapped") && json.BeginObject() && json.Key("roll") &&
           json.Fixed(NormalizedMilli(mapped.roll), 3U) && json.Key("pitch") &&
           json.Fixed(NormalizedMilli(mapped.pitch), 3U) && json.Key("throttle") &&
           json.Fixed(NormalizedMilli(mapped.throttle), 3U) && json.Key("yaw") &&
           json.Fixed(NormalizedMilli(mapped.yaw), 3U) && json.Key("arm_high") &&
           json.Boolean(mapped.arm_high) && json.Key("mode") &&
           json.String(ToString(mapped.mode)) && json.EndObject() && json.Key("link") &&
           json.BeginObject() && json.Key("valid") &&
           json.Boolean(snapshot.link.validity == Validity::Valid) && json.Key("rssi_ant1_dbm") &&
           json.Signed(link.uplink_rssi_ant1_dbm) && json.Key("rssi_ant2_dbm") &&
           json.Signed(link.uplink_rssi_ant2_dbm) && json.Key("lq_pct") &&
           json.Unsigned(link.uplink_link_quality_pct) && json.Key("snr_db") &&
           json.Signed(link.uplink_snr_db) && json.Key("active_antenna") &&
           json.Unsigned(link.active_antenna) && json.Key("rf_mode") &&
           json.Unsigned(link.rf_mode) && json.Key("tx_power") && json.Unsigned(link.tx_power) &&
           json.Key("downlink_rssi_dbm") && json.Signed(link.downlink_rssi_dbm) &&
           json.Key("downlink_lq_pct") && json.Unsigned(link.downlink_link_quality_pct) &&
           json.Key("downlink_snr_db") && json.Signed(link.downlink_snr_db) && json.EndObject() &&
           json.Key("counters") && json.BeginObject() && json.Key("frames_ok") &&
           json.Unsigned(counters.frames_ok) && json.Key("rc_frames") &&
           json.Unsigned(counters.rc_frames) && json.Key("link_frames") &&
           json.Unsigned(counters.link_frames) && json.Key("crc_errors") &&
           json.Unsigned(counters.crc_errors) && json.Key("length_errors") &&
           json.Unsigned(counters.length_errors) && json.Key("resyncs") &&
           json.Unsigned(counters.resyncs) && json.Key("range_rejections") &&
           json.Unsigned(counters.range_rejections) && json.Key("ring_overflows") &&
           json.Unsigned(snapshot.ring_overflows) && json.EndObject() && json.EndObject();
}

[[nodiscard]] bool WriteRcEventObject(web::JsonWriter& json, const RcDiagnosticSnapshot& snapshot,
                                      std::uint64_t now_us) noexcept {
    // Keep frequently changing pilot inputs and link quality, but omit bulky
    // raw/parser diagnostics that the dashboard can request separately.
    const auto& mapped = snapshot.channels.value.mapped;
    const auto& link = snapshot.link.value;
    return json.BeginObject() && json.Key("valid") &&
           json.Boolean(snapshot.channels.validity == Validity::Valid) && json.Key("sequence") &&
           json.Unsigned(snapshot.channels.sequence) && json.Key("frame_age_ms") &&
           json.Unsigned(RcFrameAgeMs(snapshot, now_us)) && json.Key("link_lost") &&
           json.Boolean(RcLinkLost(snapshot, now_us)) && json.Key("lq_pct") &&
           json.Unsigned(link.uplink_link_quality_pct) && json.Key("rssi_dbm") &&
           json.Signed(link.uplink_rssi_ant1_dbm) && json.Key("roll") &&
           json.Fixed(NormalizedMilli(mapped.roll), 3U) && json.Key("pitch") &&
           json.Fixed(NormalizedMilli(mapped.pitch), 3U) && json.Key("throttle") &&
           json.Fixed(NormalizedMilli(mapped.throttle), 3U) && json.Key("yaw") &&
           json.Fixed(NormalizedMilli(mapped.yaw), 3U) && json.Key("arm_high") &&
           json.Boolean(mapped.arm_high) && json.Key("mode") &&
           json.String(ToString(mapped.mode)) && json.Key("microseconds") &&
           WriteRcChannelsUs(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool WriteTelemetryObject(web::JsonWriter& json,
                                        const TelemetryDiagnosticSnapshot& snapshot,
                                        const telemetry::Sources& sources) noexcept {
    const auto& counters = snapshot.counters;
    return json.BeginObject() && json.Key("battery_valid") &&
           json.Boolean(sources.battery_valid) && json.Key("gps_valid") &&
           json.Boolean(sources.gps_valid) && json.Key("attitude_valid") &&
           json.Boolean(sources.attitude_valid) && json.Key("flight_mode") &&
           json.String(sources.flight_mode) && json.Key("rates_hz") && json.BeginObject() &&
           json.Key("battery") && json.Unsigned(snapshot.rates.battery_hz) && json.Key("gps") &&
           json.Unsigned(snapshot.rates.gps_hz) && json.Key("flight_mode") &&
           json.Unsigned(snapshot.rates.flight_mode_hz) && json.Key("attitude") &&
           json.Unsigned(snapshot.rates.attitude_hz) && json.EndObject() && json.Key("transport") &&
           json.BeginObject() && json.Key("tx_bytes_sent") &&
           json.Unsigned(snapshot.tx_bytes_sent) && json.Key("ring_pending") &&
           json.Unsigned(snapshot.tx_ring_pending) && json.Key("ring_overflows") &&
           json.Unsigned(snapshot.tx_ring_overflows) && json.Key("budget_bytes_per_second") &&
           json.Unsigned(telemetry::kByteBudgetPerSecond) && json.Key("budget_window_used") &&
           json.Unsigned(snapshot.bytes_in_budget_window) && json.EndObject() &&
           json.Key("counters") && json.BeginObject() && json.Key("frames_queued") &&
           json.Unsigned(counters.frames_queued) && json.Key("bytes_queued") &&
           json.Unsigned(counters.bytes_queued) && json.Key("battery_frames") &&
           json.Unsigned(counters.battery_frames) && json.Key("gps_frames") &&
           json.Unsigned(counters.gps_frames) && json.Key("flight_mode_frames") &&
           json.Unsigned(counters.flight_mode_frames) && json.Key("attitude_frames") &&
           json.Unsigned(counters.attitude_frames) && json.Key("invalid_source_skips") &&
           json.Unsigned(counters.invalid_source_skips) && json.Key("queue_full") &&
           json.Unsigned(counters.queue_full) && json.Key("budget_deferrals") &&
           json.Unsigned(counters.budget_deferrals) && json.Key("encoding_errors") &&
           json.Unsigned(counters.encoding_errors) && json.EndObject() && json.EndObject();
}

[[nodiscard]] bool WriteBatteryObject(web::JsonWriter& json,
                                      const Snapshot<battery::Reading>& snapshot,
                                      std::uint64_t now_us) noexcept {
    const auto& reading = snapshot.value;
    return json.BeginObject() && json.Key("valid") &&
           json.Boolean(snapshot.sequence != 0U && reading.fault == battery::Fault::None) &&
           json.Key("sequence") && json.Unsigned(snapshot.sequence) && json.Key("age_ms") &&
           json.Unsigned(BatteryAgeMs(snapshot, now_us)) && json.Key("raw_counts") &&
           json.Unsigned(reading.raw_counts) && json.Key("adc_voltage_v") &&
           json.Fixed(reading.adc_mv, 3U) && json.Key("pack_voltage_v") &&
           json.Fixed(reading.pack_mv, 3U) && json.Key("per_cell_v") &&
           json.Fixed(reading.per_cell_mv, 3U) && json.Key("cell_count") &&
           json.Unsigned(parameters.Get(RamParameterRegistry::kBatteryCellCountIndex).Value()) &&
           json.Key("alarm") && json.String(battery::ToString(reading.alarm)) &&
           json.Key("fault") && json.String(battery::ToString(reading.fault)) && json.EndObject();
}

[[nodiscard]] bool WriteBarometerObject(web::JsonWriter& json,
                                        const BarometerDiagnosticSnapshot& snapshot,
                                        std::uint64_t now_us) noexcept {
    const auto& reading = snapshot.reading.value;
    const auto& counters = snapshot.counters;
    const bool present = snapshot.status.chip_id == barometer::kExpectedChipId;
    const bool valid = snapshot.status.state == barometer::DeviceState::Ready &&
                       !BarometerStale(snapshot, now_us);
    return json.BeginObject() && json.Key("present") && json.Boolean(present) &&
           json.Key("valid") && json.Boolean(valid) && json.Key("state") &&
           json.String(barometer::ToString(snapshot.status.state)) && json.Key("address") &&
           json.Unsigned(snapshot.status.address) && json.Key("chip_id") &&
           json.Unsigned(snapshot.status.chip_id) && json.Key("sequence") &&
           json.Unsigned(snapshot.reading.sequence) && json.Key("age_ms") &&
           json.Unsigned(BarometerAgeMs(snapshot, now_us)) && json.Key("sensor_status") &&
           json.Unsigned(snapshot.status.sensor_status) && json.Key("error_register") &&
           json.Unsigned(snapshot.status.error_register) && json.Key("power_control") &&
           json.Unsigned(snapshot.status.power_control) && json.Key("oversampling_register") &&
           json.Unsigned(snapshot.status.oversampling) && json.Key("odr_register") &&
           json.Unsigned(snapshot.status.odr) && json.Key("config_register") &&
           json.Unsigned(snapshot.status.config) && json.Key("pressure_pa") &&
           json.Fixed(reading.pressure_centi_pa, 2U) && json.Key("temperature_c") &&
           json.Fixed(reading.temperature_milli_c, 3U) && json.Key("relative_altitude_m") &&
           json.Fixed(reading.relative_altitude_mm, 3U) && json.Key("noise_pa_rms") &&
           json.Fixed(snapshot.noise_centi_pa_rms, 2U) && json.Key("noise_samples") &&
           json.Unsigned(snapshot.noise_sample_count) && json.Key("raw_pressure") &&
           json.Unsigned(reading.raw_pressure) && json.Key("raw_temperature") &&
           json.Unsigned(reading.raw_temperature) && json.Key("counters") &&
           json.BeginObject() && json.Key("initialization_attempts") &&
           json.Unsigned(counters.initialization_attempts) && json.Key("initializations") &&
           json.Unsigned(counters.initializations) && json.Key("samples_ok") &&
           json.Unsigned(counters.samples_ok) && json.Key("not_ready") &&
           json.Unsigned(counters.not_ready) && json.Key("bus_errors") &&
           json.Unsigned(counters.bus_errors) && json.Key("timeouts") &&
           json.Unsigned(counters.timeouts) && json.Key("bad_chip_ids") &&
           json.Unsigned(counters.bad_chip_ids) && json.Key("configuration_errors") &&
           json.Unsigned(counters.configuration_errors) && json.Key("plausibility_rejections") &&
           json.Unsigned(counters.plausibility_rejections) && json.Key("jump_rejections") &&
           json.Unsigned(counters.jump_rejections) && json.Key("recoveries") &&
           json.Unsigned(counters.recoveries) && json.EndObject() && json.EndObject();
}

[[nodiscard]] bool WriteBarometerEventObject(web::JsonWriter& json,
                                             const BarometerDiagnosticSnapshot& snapshot,
                                             std::uint64_t now_us) noexcept {
    const auto& reading = snapshot.reading.value;
    const bool present = snapshot.status.chip_id == barometer::kExpectedChipId;
    const bool valid = snapshot.status.state == barometer::DeviceState::Ready &&
                       !BarometerStale(snapshot, now_us);
    return json.BeginObject() && json.Key("present") && json.Boolean(present) &&
           json.Key("valid") && json.Boolean(valid) && json.Key("state") &&
           json.String(barometer::ToString(snapshot.status.state)) && json.Key("age_ms") &&
           json.Unsigned(BarometerAgeMs(snapshot, now_us)) && json.Key("pressure_pa") &&
           json.Fixed(reading.pressure_centi_pa, 2U) && json.Key("temperature_c") &&
           json.Fixed(reading.temperature_milli_c, 3U) && json.Key("relative_altitude_m") &&
           json.Fixed(reading.relative_altitude_mm, 3U) && json.Key("noise_pa_rms") &&
           json.Fixed(snapshot.noise_centi_pa_rms, 2U) && json.EndObject();
}

[[nodiscard]] bool WriteGpsObject(web::JsonWriter& json, const GpsDiagnosticSnapshot& snapshot,
                                  std::uint64_t now_us) noexcept {
    const auto& fix = snapshot.fix.value;
    const auto& counters = snapshot.counters;
    const std::uint32_t stale_ms = parameters.Get(RamParameterRegistry::kGpsStaleIndex).Value();
    const std::uint32_t sentence_age_ms = GpsSentenceAgeMs(snapshot, now_us);
    const bool present = snapshot.status.last_sentence_us != 0U && sentence_age_ms <= stale_ms;
    const bool valid = present && !GpsFixStale(snapshot, now_us);
    return json.BeginObject() && json.Key("present") && json.Boolean(present) &&
           json.Key("valid") && json.Boolean(valid) && json.Key("sequence") &&
           json.Unsigned(snapshot.fix.sequence) && json.Key("fix_age_ms") &&
           json.Unsigned(GpsFixAgeMs(snapshot, now_us)) && json.Key("sentence_age_ms") &&
           json.Unsigned(sentence_age_ms) && json.Key("sentence") &&
           json.String(gps::ToString(snapshot.status.last_sentence)) && json.Key("latitude_deg") &&
           json.Fixed(fix.latitude_deg_e7, 7U) && json.Key("longitude_deg") &&
           json.Fixed(fix.longitude_deg_e7, 7U) && json.Key("ground_speed_m_s") &&
           json.Fixed(fix.ground_speed_mm_s, 3U) && json.Key("course_deg") &&
           json.Fixed(fix.course_mdeg, 3U) && json.Key("utc_time_ms") &&
           json.Unsigned(fix.utc_time_ms) && json.Key("altitude_m") &&
           json.Fixed(fix.altitude_mm, 3U) && json.Key("fix_quality") &&
           json.Unsigned(fix.fix_quality) && json.Key("satellites") &&
           json.Unsigned(fix.satellites) && json.Key("hdop") && json.Fixed(fix.hdop_milli, 3U) &&
           json.Key("counters") && json.BeginObject() && json.Key("bytes") &&
           json.Unsigned(counters.bytes) && json.Key("lines") && json.Unsigned(counters.lines) &&
           json.Key("sentences_ok") && json.Unsigned(counters.sentences_ok) &&
           json.Key("checksum_errors") && json.Unsigned(counters.checksum_errors) &&
           json.Key("malformed") && json.Unsigned(counters.malformed) &&
           json.Key("line_overflows") && json.Unsigned(counters.line_overflows) &&
           json.Key("resyncs") && json.Unsigned(counters.resyncs) && json.Key("rmc") &&
           json.Unsigned(counters.rmc) && json.Key("gga") && json.Unsigned(counters.gga) &&
           json.Key("skipped") && json.Unsigned(counters.skipped) && json.Key("ring_overflows") &&
           json.Unsigned(snapshot.ring_overflows) && json.EndObject() && json.EndObject();
}

[[nodiscard]] bool WriteGpsEventObject(web::JsonWriter& json, const GpsDiagnosticSnapshot& snapshot,
                                       std::uint64_t now_us) noexcept {
    // SSE is sent repeatedly, so it carries only the values needed by the
    // dashboard.  Detailed parser counters remain available from /api/v1/gps.
    const auto& fix = snapshot.fix.value;
    const std::uint32_t stale_ms = parameters.Get(RamParameterRegistry::kGpsStaleIndex).Value();
    const std::uint32_t sentence_age_ms = GpsSentenceAgeMs(snapshot, now_us);
    const bool present = snapshot.status.last_sentence_us != 0U && sentence_age_ms <= stale_ms;
    const bool valid = present && !GpsFixStale(snapshot, now_us);
    return json.BeginObject() && json.Key("present") && json.Boolean(present) &&
           json.Key("valid") && json.Boolean(valid) && json.Key("fix_age_ms") &&
           json.Unsigned(GpsFixAgeMs(snapshot, now_us)) && json.Key("latitude_deg") &&
           json.Fixed(fix.latitude_deg_e7, 7U) && json.Key("longitude_deg") &&
           json.Fixed(fix.longitude_deg_e7, 7U) && json.Key("altitude_m") &&
           json.Fixed(fix.altitude_mm, 3U) && json.Key("ground_speed_m_s") &&
           json.Fixed(fix.ground_speed_mm_s, 3U) && json.Key("satellites") &&
           json.Unsigned(fix.satellites) && json.Key("hdop") && json.Fixed(fix.hdop_milli, 3U) &&
           json.EndObject();
}

[[nodiscard]] bool WriteVector(web::JsonWriter& json,
                               const std::array<float, 3U>& values,
                               float scale, std::uint8_t decimals) noexcept {
    return json.BeginArray() && json.Fixed(ScaledFloat(values[0U], scale), decimals) &&
           json.Fixed(ScaledFloat(values[1U], scale), decimals) &&
           json.Fixed(ScaledFloat(values[2U], scale), decimals) && json.EndArray();
}

[[nodiscard]] bool WriteImuObject(web::JsonWriter& json,
                                  const ImuDiagnosticSnapshot& snapshot,
                                  std::uint64_t now_us) noexcept {
    const auto& sample = snapshot.sample.value;
    const auto& status = snapshot.status;
    const auto& counters = snapshot.counters;
    const auto& timing = snapshot.timing;
    const bool valid = snapshot.sample.validity == Validity::Valid &&
                       ImuAgeUs(snapshot, now_us) <= snapshot.configuration.stale_us;
    return json.BeginObject() && json.Key("present") &&
           json.Boolean(status.who_am_i == imu::kMpu9250WhoAmI ||
                        status.who_am_i == imu::kMpu6500WhoAmI) &&
           json.Key("valid") && json.Boolean(valid) && json.Key("state") &&
           json.String(imu::ToString(status.state)) && json.Key("who_am_i") &&
           json.Unsigned(status.who_am_i) && json.Key("model") &&
           json.String(ImuModelName(status.who_am_i)) &&
           json.Key("sequence") && json.Unsigned(snapshot.sample.sequence) && json.Key("age_us") &&
           json.Unsigned(ImuAgeUs(snapshot, now_us)) && json.Key("accel_m_s2") &&
           WriteVector(json, sample.accel_m_s2, 1'000.0F, 3U) && json.Key("gyro_rad_s") &&
           WriteVector(json, sample.gyro_rad_s, 1'000'000.0F, 6U) &&
           json.Key("temperature_c") &&
           json.Fixed(ScaledFloat(sample.temperature_c, 1'000.0F), 3U) &&
           json.Key("magnetometer") && json.BeginObject() && json.Key("state") &&
           json.String(imu::ToString(status.magnetometer_state)) && json.Key("who_am_i") &&
           json.Unsigned(status.magnetometer_who_am_i) && json.Key("heading_available") &&
           json.Boolean(status.heading_available) && json.Key("valid") &&
           json.Boolean(sample.magnetometer_valid) && json.Key("field_u_t") &&
           WriteVector(json, sample.mag_u_t, 1'000.0F, 3U) && json.EndObject() &&
           json.Key("counters") && json.BeginObject() && json.Key("initialization_attempts") &&
           json.Unsigned(counters.initialization_attempts) && json.Key("initializations") &&
           json.Unsigned(counters.initializations) && json.Key("reinitializations") &&
           json.Unsigned(counters.reinitializations) && json.Key("samples_ok") &&
           json.Unsigned(counters.samples_ok) && json.Key("spi_errors") &&
           json.Unsigned(counters.spi_errors) && json.Key("timeouts") &&
           json.Unsigned(counters.timeouts) && json.Key("bad_chip_ids") &&
           json.Unsigned(counters.bad_chip_ids) && json.Key("configuration_errors") &&
           json.Unsigned(counters.configuration_errors) && json.Key("sample_rejections") &&
           json.Unsigned(counters.sample_rejections) && json.Key("magnetometer_samples") &&
           json.Unsigned(counters.magnetometer_samples) && json.Key("magnetometer_overflows") &&
           json.Unsigned(counters.magnetometer_overflows) && json.Key("recoveries") &&
           json.Unsigned(counters.recoveries) && json.EndObject() && json.Key("timing") &&
           json.BeginObject() && json.Key("irq_count") && json.Unsigned(timing.irq_count) &&
           json.Key("sample_count") && json.Unsigned(timing.sample_count) &&
           json.Key("notification_overruns") && json.Unsigned(timing.notification_overruns) &&
           json.Key("deadline_misses") && json.Unsigned(timing.deadline_misses) &&
           json.Key("period_us") && json.Unsigned(timing.period_us) &&
           json.Key("period_min_us") && json.Unsigned(timing.period_min_us) &&
           json.Key("period_max_us") && json.Unsigned(timing.period_max_us) &&
           json.Key("jitter_max_us") && json.Unsigned(timing.jitter_max_us) &&
           json.Key("execution_us") && json.Unsigned(timing.execution_us) &&
           json.Key("execution_max_us") && json.Unsigned(timing.execution_max_us) &&
           json.Key("irq_to_read_us") && json.Unsigned(timing.irq_to_read_us) &&
           json.Key("irq_to_read_max_us") && json.Unsigned(timing.irq_to_read_max_us) &&
           json.EndObject() && json.EndObject();
}

[[nodiscard]] bool WriteImuEventObject(web::JsonWriter& json,
                                       const ImuDiagnosticSnapshot& snapshot,
                                       std::uint64_t now_us) noexcept {
    const auto& sample = snapshot.sample.value;
    const bool valid = snapshot.sample.validity == Validity::Valid &&
                       ImuAgeUs(snapshot, now_us) <= snapshot.configuration.stale_us;
    return json.BeginObject() && json.Key("valid") && json.Boolean(valid) &&
           json.Key("state") && json.String(imu::ToString(snapshot.status.state)) &&
           json.Key("age_us") && json.Unsigned(ImuAgeUs(snapshot, now_us)) &&
           json.Key("accel_m_s2") && WriteVector(json, sample.accel_m_s2, 1'000.0F, 3U) &&
           json.Key("gyro_rad_s") && WriteVector(json, sample.gyro_rad_s, 1'000'000.0F, 6U) &&
           json.Key("temperature_c") &&
           json.Fixed(ScaledFloat(sample.temperature_c, 1'000.0F), 3U) &&
           json.Key("magnetometer") &&
           json.String(imu::ToString(snapshot.status.magnetometer_state)) &&
           json.Key("deadline_misses") && json.Unsigned(snapshot.timing.deadline_misses) &&
           json.EndObject();
}

[[nodiscard]] bool HttpWriteStatus(web::JsonWriter& json) noexcept {
    // Callback adapters isolate HttpServer from the application's globals.  A
    // future transport can reuse the same serializers without owning state.
    return WriteStatusObject(json, LoadMaintenanceSnapshot());
}

[[nodiscard]] bool HttpWriteHealth(web::JsonWriter& json) noexcept {
    const auto snapshot = LoadMaintenanceSnapshot();
    return json.BeginObject() && json.Key("timestamp_ms") && json.Unsigned(snapshot.timestamp_ms) &&
           json.Key("health") && WriteHealthArray(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool HttpWriteTasks(web::JsonWriter& json) noexcept {
    const auto snapshot = LoadMaintenanceSnapshot();
    return json.BeginObject() && json.Key("timestamp_ms") && json.Unsigned(snapshot.timestamp_ms) &&
           json.Key("tasks") && WriteTaskArray(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool HttpWriteRc(web::JsonWriter& json) noexcept {
    return WriteRcObject(json, LoadRcSnapshot(), NowUs());
}

[[nodiscard]] bool HttpWriteTelemetry(web::JsonWriter& json) noexcept {
    return WriteTelemetryObject(json, LoadTelemetrySnapshot(), TelemetrySources(NowUs()));
}

[[nodiscard]] bool HttpWriteBattery(web::JsonWriter& json) noexcept {
    return WriteBatteryObject(json, LoadBatterySnapshot(), NowUs());
}

[[nodiscard]] bool HttpWriteBarometer(web::JsonWriter& json) noexcept {
    return WriteBarometerObject(json, LoadBarometerSnapshot(), NowUs());
}

[[nodiscard]] bool HttpWriteGps(web::JsonWriter& json) noexcept {
    return WriteGpsObject(json, LoadGpsSnapshot(), NowUs());
}

[[nodiscard]] bool HttpWriteImu(web::JsonWriter& json) noexcept {
    return WriteImuObject(json, LoadImuSnapshot(), NowUs());
}

[[nodiscard]] bool HttpWriteEvents(web::JsonWriter& json) noexcept {
    // Take each published snapshot once.  All fields inside this SSE event then
    // describe a consistent maintenance/RC view rather than repeated live reads.
    const auto snapshot = LoadMaintenanceSnapshot();
    const auto radio = LoadRcSnapshot();
    const auto battery_state = LoadBatterySnapshot();
    const auto barometer_state = LoadBarometerSnapshot();
    const auto gps_state = LoadGpsSnapshot();
    const auto imu_state = LoadImuSnapshot();
    return json.BeginObject() && json.Key("status") && WriteStatusObject(json, snapshot) &&
           json.Key("health") && WriteHealthArray(json, snapshot) && json.Key("rc") &&
           WriteRcEventObject(json, radio, NowUs()) && json.Key("battery") &&
           WriteBatteryObject(json, battery_state, NowUs()) && json.Key("barometer") &&
           WriteBarometerEventObject(json, barometer_state, NowUs()) && json.Key("gps") &&
           WriteGpsEventObject(json, gps_state, NowUs()) && json.Key("imu") &&
           WriteImuEventObject(json, imu_state, NowUs()) && json.EndObject();
}

[[nodiscard]] bool WifiRequested() noexcept {
    // "Requested" is operator/config intent; "permitted" below is safety
    // policy.  HttpServer starts the AP only when both are true.
    return wifi_requested.load(std::memory_order_acquire);
}

[[nodiscard]] bool WifiPermitted() noexcept {
    return WifiStatePolicy::Permitted(state_machine.State());
}

[[nodiscard]] std::uint32_t UnsignedParameter(std::size_t index) noexcept {
    const auto value = parameters.Get(index);
    return value ? value.Value() : 0U;
}

[[nodiscard]] bool StringParameter(std::size_t index, char* output, std::size_t capacity) noexcept {
    return parameters.CopyString(index, output, capacity).Ok();
}

void NetworkChanged(bool active, bool healthy_state) noexcept {
    // HttpServer reports actual driver state through this callback.  Publishing
    // it separately from wifi_requested makes failed start/stop operations
    // visible instead of treating intent as proof of success.
    wifi_active.store(active, std::memory_order_release);
    wifi_healthy.store(healthy_state, std::memory_order_release);
    const std::uint32_t now = NowMs();
    health.Update(
        HealthComponent::Wifi,
        healthy_state ? (active ? HealthState::Ok : HealthState::NotPresent) : HealthState::Failed,
        now);
    health.Update(
        HealthComponent::Http,
        healthy_state ? (active ? HealthState::Ok : HealthState::NotPresent) : HealthState::Failed,
        now);
}

void HttpRequestTiming(std::uint32_t duration_us) noexcept {
    // Diagnostics only: relaxed ordering is sufficient because consumers need
    // totals/maxima, not synchronization with request contents.
    http_request_count.fetch_add(1U, std::memory_order_relaxed);
    UpdateMaximum(http_max_request_us, duration_us);
}

void PrintPrompt() {
    std::printf("gasb> ");
}

// ---------------------------------------------------------------------------
// Human-readable USB CLI diagnostics
// ---------------------------------------------------------------------------

// These Print* functions are read-only views.  They may read atomics and
// published snapshots directly, but state-changing commands must travel through
// command_queue to ConfigurationTask.
void PrintStatus() {
    std::printf("status: state=%s state_seq=%" PRIu32 " reset=%s build=%s\n",
                ToString(state_machine.State()), state_machine.Sequence(),
                platform::ToString(platform::CaptureResetReason()), BuildInfo::GitCommit());
    std::printf("safety: outputs=GPIO_LOW pwm=DISABLED esc=INHIBITED elevons=INHIBITED wifi=%s\n",
                wifi_active.load(std::memory_order_acquire) ? "ON_DISARMED_ONLY" : "OFF");
    std::printf("commands: queued=%zu overflow=%" PRIu32 " rejected=%" PRIu32 "\n",
                command_queue.Size(), command_queue.OverflowCount(), command_queue.RejectedCount());
    std::printf("maintenance: %s timeout_s=%" PRIu32 "\n", IsMaintenance() ? "ACTIVE" : "INACTIVE",
                parameters.Get(0U).Value());
    std::printf("configuration: revision=%" PRIu32 " dirty=%s fault=%s arming_blocked=%s\n",
                configuration_revision.load(std::memory_order_acquire),
                AnyConfigurationDirty() ? "YES" : "NO",
                (!configuration_slot_a_valid.load(std::memory_order_acquire) ||
                 !configuration_slot_b_valid.load(std::memory_order_acquire))
                    ? "YES"
                    : "NO",
                configuration_arming_blocked.load(std::memory_order_acquire) ? "YES" : "NO");
    std::printf("network: requested=%s active=%s healthy=%s ip=192.168.4.1 clients_max=2\n",
                wifi_requested.load(std::memory_order_acquire) ? "YES" : "NO",
                wifi_active.load(std::memory_order_acquire) ? "YES" : "NO",
                wifi_healthy.load(std::memory_order_acquire) ? "YES" : "NO");
    std::printf("timing: core0_max_gap_us=%" PRIu32 " http_requests=%" PRIu32
                " http_max_request_us=%" PRIu32 " heap_free=%zu heap_min=%zu\n",
                core0_max_gap_us.load(std::memory_order_acquire),
                http_request_count.load(std::memory_order_acquire),
                http_max_request_us.load(std::memory_order_acquire), xPortGetFreeHeapSize(),
                xPortGetMinimumEverFreeHeapSize());
}

void PrintHealth() {
    for (std::size_t index = 0U; index < HealthRegistry::kCount; ++index) {
        const auto component = static_cast<HealthComponent>(index);
        const auto entry = health.Get(component);
        std::printf("health: %s=%s seq=%" PRIu32 " age_ms=%" PRIu32 " faults=%" PRIu32 "\n",
                    ToString(component), ToString(entry.state), entry.sequence,
                    NowMs() - entry.last_update_ms, entry.fault_count);
    }
}

void PrintTasks() {
    // stack_free is FreeRTOS's minimum-ever unused stack in StackType_t words,
    // not current free bytes.  On RP2350 one word is four bytes.  A low value
    // therefore records a historical near-overflow even if the task is idle now.
    std::array<PublishedTask, 13U> tasks{};
    const std::size_t count = CollectTasks(tasks);
    for (std::size_t index = 0U; index < count; ++index) {
        const auto& task = tasks[index];
        std::printf("task: %s expected_mask=0x%" PRIx32 " actual_mask=0x%" PRIx32
                    " observed_core=%" PRId32 " priority=%" PRIu32 " stack_free=%" PRIu32 "\n",
                    task.name, task.expected_mask, task.actual_mask, task.observed_core,
                    task.priority, task.stack_free_words);
    }
}

void PrintRc() {
    // RC is explicitly report-only in Phase 10. Showing arm_high does not call
    // StateRequest::Arm and cannot enable any actuator output.
    const auto snapshot = LoadRcSnapshot();
    const std::uint64_t now_us = NowUs();
    const bool valid = snapshot.channels.validity == Validity::Valid;
    std::printf("rc: valid=%s link_lost=%s frame_age_ms=%" PRIu32 " sequence=%" PRIu32 "\n",
                valid ? "YES" : "NO", RcLinkLost(snapshot, now_us) ? "YES" : "NO",
                RcFrameAgeMs(snapshot, now_us), snapshot.channels.sequence);
    for (std::size_t index = 0U; index < rc::kChannelCount; ++index) {
        std::printf("rc: ch%02zu ticks=%" PRIu16 " us=%" PRId16 " normalized=%.3f\n", index + 1U,
                    snapshot.channels.value.ticks[index],
                    snapshot.channels.value.microseconds[index],
                    static_cast<double>(snapshot.channels.value.normalized[index]));
    }
    const auto& mapped = snapshot.channels.value.mapped;
    std::printf(
        "rc: map=AETR roll=%.3f pitch=%.3f throttle=%.3f yaw=%.3f"
        " arm_high=%s mode=%s report_only=YES\n",
        static_cast<double>(mapped.roll), static_cast<double>(mapped.pitch),
        static_cast<double>(mapped.throttle), static_cast<double>(mapped.yaw),
        mapped.arm_high ? "YES" : "NO", ToString(mapped.mode));
    const auto& link = snapshot.link.value;
    std::printf("rc: link valid=%s rssi1_dbm=%" PRId16 " rssi2_dbm=%" PRId16 " lq_pct=%" PRIu8
                " snr_db=%" PRId8 " antenna=%" PRIu8 " rf_mode=%" PRIu8 " tx_power=%" PRIu8 "\n",
                snapshot.link.validity == Validity::Valid ? "YES" : "NO", link.uplink_rssi_ant1_dbm,
                link.uplink_rssi_ant2_dbm, link.uplink_link_quality_pct, link.uplink_snr_db,
                link.active_antenna, link.rf_mode, link.tx_power);
    const auto& counters = snapshot.counters;
    std::printf("rc: counters frames_ok=%" PRIu32 " rc_frames=%" PRIu32 " link_frames=%" PRIu32
                " crc_errors=%" PRIu32 " length_errors=%" PRIu32 " resyncs=%" PRIu32
                " range_rejections=%" PRIu32 " ring_overflows=%" PRIu32 "\n",
                counters.frames_ok, counters.rc_frames, counters.link_frames, counters.crc_errors,
                counters.length_errors, counters.resyncs, counters.range_rejections,
                snapshot.ring_overflows);
}

void PrintTelemetry() {
    const auto snapshot = LoadTelemetrySnapshot();
    const auto sources = TelemetrySources(NowUs());
    std::printf("telemetry: enabled=YES transport=CRSF UART0 GP0=TX baud=%" PRIu32
                " budget_bytes_s=%" PRIu32 "\n",
                kCrsfBaud, telemetry::kByteBudgetPerSecond);
    std::printf("telemetry: rates battery_hz=%" PRIu32 " gps_hz=%" PRIu32
                " flight_mode_hz=%" PRIu32 " attitude_hz=%" PRIu32 "\n",
                snapshot.rates.battery_hz, snapshot.rates.gps_hz,
                snapshot.rates.flight_mode_hz, snapshot.rates.attitude_hz);
    std::printf("telemetry: sources battery_valid=%s gps_valid=%s attitude_valid=%s"
                " flight_mode=%s current_capacity_available=NO\n",
                sources.battery_valid ? "YES" : "NO", sources.gps_valid ? "YES" : "NO",
                sources.attitude_valid ? "YES" : "NO", sources.flight_mode);
    const auto& counters = snapshot.counters;
    std::printf("telemetry: counters frames=%" PRIu32 " bytes_queued=%" PRIu32
                " tx_bytes=%" PRIu32 " battery=%" PRIu32 " gps=%" PRIu32
                " flight_mode=%" PRIu32 " attitude=%" PRIu32 "\n",
                counters.frames_queued, counters.bytes_queued, snapshot.tx_bytes_sent,
                counters.battery_frames, counters.gps_frames, counters.flight_mode_frames,
                counters.attitude_frames);
    std::printf("telemetry: errors invalid_source_skips=%" PRIu32 " queue_full=%" PRIu32
                " ring_overflows=%" PRIu32 " budget_deferrals=%" PRIu32
                " encoding_errors=%" PRIu32 " ring_pending=%" PRIu32
                " budget_window_used=%" PRIu32 "\n",
                counters.invalid_source_skips, counters.queue_full, snapshot.tx_ring_overflows,
                counters.budget_deferrals, counters.encoding_errors, snapshot.tx_ring_pending,
                snapshot.bytes_in_budget_window);
}

void PrintBattery() {
    const auto snapshot = LoadBatterySnapshot();
    const auto& reading = snapshot.value;
    std::printf("battery: valid=%s sequence=%" PRIu32 " age_ms=%" PRIu32 " raw_counts=%" PRIu16
                " adc_v=%.3f\n",
                snapshot.sequence != 0U && reading.fault == battery::Fault::None ? "YES" : "NO",
                snapshot.sequence, BatteryAgeMs(snapshot, NowUs()), reading.raw_counts,
                static_cast<double>(reading.adc_mv) / 1000.0);
    std::printf("battery: pack_v=%.3f cells=%" PRIu32
                " per_cell_v=%.3f"
                " alarm=%s fault=%s\n",
                static_cast<double>(reading.pack_mv) / 1000.0,
                parameters.Get(RamParameterRegistry::kBatteryCellCountIndex).Value(),
                static_cast<double>(reading.per_cell_mv) / 1000.0, battery::ToString(reading.alarm),
                battery::ToString(reading.fault));
    std::printf(
        "battery: scale=%.3f filter_hz=%.3f sample_hz=%" PRIu32 " oversample=%" PRIu32
        " pin=GP28/ADC2\n",
        static_cast<double>(parameters.Get(RamParameterRegistry::kBatteryScaleIndex).Value()) /
            1000.0,
        static_cast<double>(parameters.Get(RamParameterRegistry::kBatteryFilterIndex).Value()) /
            1000.0,
        battery::kSampleRateHz, battery::kOversampleCount);
}

void PrintBarometer() {
    const auto snapshot = LoadBarometerSnapshot();
    const std::uint64_t now_us = NowUs();
    const bool present = snapshot.status.chip_id == barometer::kExpectedChipId;
    const bool valid = snapshot.status.state == barometer::DeviceState::Ready &&
                       !BarometerStale(snapshot, now_us);
    const auto& reading = snapshot.reading.value;
    std::printf("baro: present=%s valid=%s state=%s address=0x%02" PRIx8
                " chip_id=0x%02" PRIx8 " age_ms=%" PRIu32 " sequence=%" PRIu32 "\n",
                present ? "YES" : "NO", valid ? "YES" : "NO",
                barometer::ToString(snapshot.status.state), snapshot.status.address,
                snapshot.status.chip_id, BarometerAgeMs(snapshot, now_us),
                snapshot.reading.sequence);
    std::printf("baro: pressure_pa=%.2f temperature_c=%.3f relative_altitude_m=%.3f"
                " noise_pa_rms=%.2f noise_samples=%" PRIu32 "\n",
                static_cast<double>(reading.pressure_centi_pa) / 100.0,
                static_cast<double>(reading.temperature_milli_c) / 1000.0,
                static_cast<double>(reading.relative_altitude_mm) / 1000.0,
                static_cast<double>(snapshot.noise_centi_pa_rms) / 100.0,
                snapshot.noise_sample_count);
    const auto& counters = snapshot.counters;
    std::printf("baro: counters init_attempts=%" PRIu32 " initializations=%" PRIu32
                " samples_ok=%" PRIu32 " not_ready=%" PRIu32 " bus_errors=%" PRIu32
                " timeouts=%" PRIu32 " bad_chip_ids=%" PRIu32 " config_errors=%" PRIu32
                " plausibility_rejections=%" PRIu32 " jump_rejections=%" PRIu32
                " recoveries=%" PRIu32 "\n",
                counters.initialization_attempts, counters.initializations, counters.samples_ok,
                counters.not_ready, counters.bus_errors, counters.timeouts,
                counters.bad_chip_ids, counters.configuration_errors,
                counters.plausibility_rejections, counters.jump_rejections, counters.recoveries);
    std::printf("baro: registers status=0x%02" PRIx8 " error=0x%02" PRIx8
                " pwr_ctrl=0x%02" PRIx8 " osr=0x%02" PRIx8 " odr=0x%02" PRIx8
                " config=0x%02" PRIx8 "\n",
                snapshot.status.sensor_status, snapshot.status.error_register,
                snapshot.status.power_control, snapshot.status.oversampling,
                snapshot.status.odr, snapshot.status.config);
    const auto configuration = BarometerConfiguration();
    std::printf("baro: bus=I2C0 sda=GP20 scl=GP21 odr_hz=%" PRIu32
                " pressure_os=%" PRIu32 " temperature_os=%" PRIu32
                " iir=%" PRIu32 " stale_ms=%" PRIu32 " timeout_ms=5\n",
                configuration.odr_hz, configuration.pressure_oversampling,
                configuration.temperature_oversampling, configuration.iir_coefficient,
                configuration.stale_ms);
}

void PrintGps() {
    const auto snapshot = LoadGpsSnapshot();
    const std::uint64_t now_us = NowUs();
    const std::uint32_t stale_ms = parameters.Get(RamParameterRegistry::kGpsStaleIndex).Value();
    const std::uint32_t sentence_age_ms = GpsSentenceAgeMs(snapshot, now_us);
    const bool present = snapshot.status.last_sentence_us != 0U && sentence_age_ms <= stale_ms;
    const bool valid = present && !GpsFixStale(snapshot, now_us);
    const auto& fix = snapshot.fix.value;
    const std::uint32_t utc_ms = fix.utc_time_ms;
    const std::uint32_t utc_hours = utc_ms / 3'600'000U;
    const std::uint32_t utc_minutes = (utc_ms / 60'000U) % 60U;
    const std::uint32_t utc_seconds = (utc_ms / 1000U) % 60U;
    std::printf("gps: present=%s valid=%s sentence=%s sentence_age_ms=%" PRIu32
                " fix_age_ms=%" PRIu32 " sequence=%" PRIu32 "\n",
                present ? "YES" : "NO", valid ? "YES" : "NO",
                gps::ToString(snapshot.status.last_sentence), sentence_age_ms,
                GpsFixAgeMs(snapshot, now_us), snapshot.fix.sequence);
    std::printf(
        "gps: latitude_deg=%.7f longitude_deg=%.7f altitude_m=%.3f"
        " satellites=%" PRIu8 " hdop=%.3f quality=%" PRIu8 "\n",
        static_cast<double>(fix.latitude_deg_e7) / 10'000'000.0,
        static_cast<double>(fix.longitude_deg_e7) / 10'000'000.0,
        static_cast<double>(fix.altitude_mm) / 1000.0, fix.satellites,
        static_cast<double>(fix.hdop_milli) / 1000.0, fix.fix_quality);
    std::printf("gps: speed_m_s=%.3f course_deg=%.3f utc=%02" PRIu32 ":%02" PRIu32 ":%02" PRIu32
                ".%03" PRIu32 "\n",
                static_cast<double>(fix.ground_speed_mm_s) / 1000.0,
                static_cast<double>(fix.course_mdeg) / 1000.0, utc_hours, utc_minutes, utc_seconds,
                utc_ms % 1000U);
    const auto& counters = snapshot.counters;
    std::printf("gps: counters bytes=%" PRIu32 " lines=%" PRIu32 " sentences_ok=%" PRIu32
                " rmc=%" PRIu32 " gga=%" PRIu32 " skipped=%" PRIu32 " checksum_errors=%" PRIu32
                " malformed=%" PRIu32 " line_overflows=%" PRIu32 " resyncs=%" PRIu32
                " ring_overflows=%" PRIu32 "\n",
                counters.bytes, counters.lines, counters.sentences_ok, counters.rmc, counters.gga,
                counters.skipped, counters.checksum_errors, counters.malformed,
                counters.line_overflows, counters.resyncs, snapshot.ring_overflows);
}

void PrintImu() {
    const auto snapshot = LoadImuSnapshot();
    const auto& sample = snapshot.sample.value;
    const auto& status = snapshot.status;
    const char* model = ImuModelName(status.who_am_i);
    std::printf("imu: present=%s valid=%s state=%s model=%s who_am_i=0x%02" PRIx8
                " sequence=%" PRIu32 " age_us=%" PRIu32 "\n",
                status.who_am_i == imu::kMpu9250WhoAmI ||
                        status.who_am_i == imu::kMpu6500WhoAmI
                    ? "YES"
                    : "NO",
                snapshot.sample.validity == Validity::Valid ? "YES" : "NO",
                imu::ToString(status.state), model, status.who_am_i,
                snapshot.sample.sequence, ImuAgeUs(snapshot, NowUs()));
    std::printf("imu: accel_m_s2 x=%.4f y=%.4f z=%.4f gyro_rad_s x=%.6f y=%.6f z=%.6f"
                " temperature_c=%.3f\n",
                static_cast<double>(sample.accel_m_s2[0U]),
                static_cast<double>(sample.accel_m_s2[1U]),
                static_cast<double>(sample.accel_m_s2[2U]),
                static_cast<double>(sample.gyro_rad_s[0U]),
                static_cast<double>(sample.gyro_rad_s[1U]),
                static_cast<double>(sample.gyro_rad_s[2U]),
                static_cast<double>(sample.temperature_c));
    std::printf("imu: magnetometer=%s who_am_i=0x%02" PRIx8
                " heading_available=%s sample_valid=%s field_uT x=%.3f y=%.3f z=%.3f\n",
                imu::ToString(status.magnetometer_state), status.magnetometer_who_am_i,
                status.heading_available ? "YES" : "NO",
                sample.magnetometer_valid ? "YES" : "NO",
                static_cast<double>(sample.mag_u_t[0U]),
                static_cast<double>(sample.mag_u_t[1U]),
                static_cast<double>(sample.mag_u_t[2U]));
    const auto& counters = snapshot.counters;
    std::printf("imu: counters init_attempts=%" PRIu32 " initializations=%" PRIu32
                " reinitializations=%" PRIu32 " samples_ok=%" PRIu32
                " spi_errors=%" PRIu32 " timeouts=%" PRIu32 " bad_ids=%" PRIu32
                " config_errors=%" PRIu32 " sample_rejections=%" PRIu32
                " mag_samples=%" PRIu32 " mag_overflows=%" PRIu32 " recoveries=%" PRIu32
                "\n",
                counters.initialization_attempts, counters.initializations,
                counters.reinitializations, counters.samples_ok, counters.spi_errors,
                counters.timeouts, counters.bad_chip_ids, counters.configuration_errors,
                counters.sample_rejections, counters.magnetometer_samples,
                counters.magnetometer_overflows, counters.recoveries);
    const auto& configuration = snapshot.configuration;
    std::printf("imu: bus=SPI0 miso=GP16 cs=GP17 sck=GP18 mosi=GP19 drdy=GP22"
                " sample_hz=%" PRIu32 " gyro_dps=%" PRIu32 " accel_g=%" PRIu32
                " dlpf_hz=%" PRIu32 " stale_us=%" PRIu32 "\n",
                configuration.sample_rate_hz, configuration.gyro_range_dps,
                configuration.accel_range_g, configuration.dlpf_hz,
                configuration.stale_us);
}

void PrintTiming() {
    const auto timing = LoadImuSnapshot().timing;
    std::printf("timing: irq_count=%" PRIu32 " sample_count=%" PRIu32
                " notification_overruns=%" PRIu32 " deadline_misses=%" PRIu32 "\n",
                timing.irq_count, timing.sample_count, timing.notification_overruns,
                timing.deadline_misses);
    std::printf("timing: period_us=%" PRIu32 " min_us=%" PRIu32 " max_us=%" PRIu32
                " jitter_max_us=%" PRIu32 "\n",
                timing.period_us, timing.period_min_us, timing.period_max_us,
                timing.jitter_max_us);
    std::printf("timing: execution_us=%" PRIu32 " execution_max_us=%" PRIu32
                " irq_to_read_us=%" PRIu32 " irq_to_read_max_us=%" PRIu32 "\n",
                timing.execution_us, timing.execution_max_us, timing.irq_to_read_us,
                timing.irq_to_read_max_us);
}

void PrintImuCaptureStatus() {
    std::printf("imu_capture: state=%s samples=%zu capacity=%zu rate_hz=100 duration_s=10\n",
                imu::ToString(imu_capture.State()), imu_capture.Count(),
                imu::ImuCapture::kCapacity);
}

void PrintImuCaptureCsv() {
    if (imu_capture.State() != imu::CaptureState::Complete) {
        std::printf("rejected: IMU capture is not complete\n");
        PrintImuCaptureStatus();
        return;
    }
    std::printf("time_us,ax_m_s2,ay_m_s2,az_m_s2,gx_rad_s,gy_rad_s,gz_rad_s,temp_c,"
                "mag_valid,mx_uT,my_uT,mz_uT\n");
    imu::CaptureSample sample{};
    for (std::size_t index = 0U; index < imu_capture.Count(); ++index) {
        if (!imu_capture.Get(index, sample)) break;
        const auto& value = sample.reading;
        std::printf("%" PRIu64 ",%.6f,%.6f,%.6f,%.8f,%.8f,%.8f,%.4f,%u,%.4f,%.4f,%.4f\n",
                    sample.timestamp_us, static_cast<double>(value.accel_m_s2[0U]),
                    static_cast<double>(value.accel_m_s2[1U]),
                    static_cast<double>(value.accel_m_s2[2U]),
                    static_cast<double>(value.gyro_rad_s[0U]),
                    static_cast<double>(value.gyro_rad_s[1U]),
                    static_cast<double>(value.gyro_rad_s[2U]),
                    static_cast<double>(value.temperature_c),
                    value.magnetometer_valid ? 1U : 0U,
                    static_cast<double>(value.mag_u_t[0U]),
                    static_cast<double>(value.mag_u_t[1U]),
                    static_cast<double>(value.mag_u_t[2U]));
    }
}

[[nodiscard]] const char* CalibrationSuffix(rc::CalibrationField field) noexcept {
    switch (field) {
        case rc::CalibrationField::MinimumUs:
            return "min_us";
        case rc::CalibrationField::CenterUs:
            return "center_us";
        case rc::CalibrationField::MaximumUs:
            return "max_us";
        case rc::CalibrationField::Reversed:
            return "reversed";
        case rc::CalibrationField::DeadbandUs:
            return "deadband_us";
        case rc::CalibrationField::ExpoMilli:
            return "expo";
    }
    return "unknown";
}

void PrintRcCalibration(std::size_t channel, rc::CalibrationField field) {
    const auto calibration = rc_configuration_registry.Get(channel);
    std::printf("param: rc.channel.%zu.%s=", channel + 1U, CalibrationSuffix(field));
    switch (field) {
        case rc::CalibrationField::MinimumUs:
            std::printf("%" PRId16, calibration.minimum_us);
            break;
        case rc::CalibrationField::CenterUs:
            std::printf("%" PRId16, calibration.center_us);
            break;
        case rc::CalibrationField::MaximumUs:
            std::printf("%" PRId16, calibration.maximum_us);
            break;
        case rc::CalibrationField::Reversed:
            std::printf("%s", calibration.reversed ? "true" : "false");
            break;
        case rc::CalibrationField::DeadbandUs:
            std::printf("%" PRIu8, calibration.deadband_us);
            break;
        case rc::CalibrationField::ExpoMilli:
            std::printf("%.3f", static_cast<double>(calibration.expo));
            break;
    }
    std::printf(" persistence=%s\n", CalibrationPersistence(channel, field));
}

void PrintAllRcCalibrations() {
    constexpr std::array<rc::CalibrationField, 6U> fields{
        rc::CalibrationField::MinimumUs,  rc::CalibrationField::CenterUs,
        rc::CalibrationField::MaximumUs,  rc::CalibrationField::Reversed,
        rc::CalibrationField::DeadbandUs, rc::CalibrationField::ExpoMilli};
    for (std::size_t channel = 0U; channel < rc::kChannelCount; ++channel) {
        for (const auto field : fields) PrintRcCalibration(channel, field);
    }
}

void PrintParameters() {
    // SecretString values are never copied into console output.  Ordinary
    // strings use a fixed local buffer and preserve their persistence label.
    for (std::size_t index = 0U; index < RamParameterRegistry::kCount; ++index) {
        const auto& definition = RamParameterRegistry::Definitions()[index];
        if (definition.type == ParameterType::SecretString) {
            std::printf("param: %s=<redacted> persistence=%s\n", definition.name,
                        ParameterPersistence(index));
        } else if (definition.type == ParameterType::String) {
            char value[RamParameterRegistry::kStringCapacity]{};
            const auto copied = parameters.CopyString(index, value, sizeof(value));
            if (copied) {
                std::printf("param: %s=%s persistence=%s\n", definition.name, value,
                            ParameterPersistence(index));
            }
        } else if (definition.type == ParameterType::FixedMilli) {
            const auto value = parameters.Get(index);
            std::printf("param: %s=%" PRIu32 ".%03" PRIu32 " persistence=%s\n", definition.name,
                        value.Value() / 1000U, value.Value() % 1000U, ParameterPersistence(index));
        } else {
            const auto value = parameters.Get(index);
            std::printf("param: %s=%" PRIu32 " persistence=%s\n", definition.name, value.Value(),
                        ParameterPersistence(index));
        }
    }
    PrintAllRcCalibrations();
}

void PrintConfigurationStatus() {
    // `fault` and redundancy are intentionally distinct concepts: one valid
    // slot is usable and selected, but the missing peer still reports degraded
    // health until another successful save restores redundancy.
    const auto active = static_cast<storage::SlotSelection>(
        configuration_active_slot.load(std::memory_order_acquire));
    const auto error_a = static_cast<storage::RecordError>(
        configuration_slot_a_error.load(std::memory_order_acquire));
    const auto error_b = static_cast<storage::RecordError>(
        configuration_slot_b_error.load(std::memory_order_acquire));
    std::printf("config: slot_a=%s error=%s slot_b=%s error=%s active=%s revision=%" PRIu32 "\n",
                configuration_slot_a_valid.load(std::memory_order_acquire) ? "VALID" : "INVALID",
                storage::ToString(error_a),
                configuration_slot_b_valid.load(std::memory_order_acquire) ? "VALID" : "INVALID",
                storage::ToString(error_b), storage::ToString(active),
                configuration_revision.load(std::memory_order_acquire));
    std::printf("config: dirty=%s defaults_fault=%s migration_pending=%s unknown_ids=%" PRIu32
                " arming_blocked=%s\n",
                AnyConfigurationDirty() ? "YES" : "NO",
                configuration_used_defaults.load(std::memory_order_acquire) ? "YES" : "NO",
                configuration_migration_pending.load(std::memory_order_acquire) ? "YES" : "NO",
                configuration_unknown_ids.load(std::memory_order_acquire),
                configuration_arming_blocked.load(std::memory_order_acquire) ? "YES" : "NO");
#ifdef GASB_ENABLE_DESTRUCTIVE_FLASH_TESTS
    std::printf("config: destructive_test_hooks=ENABLED debug_build=YES\n");
#else
    std::printf("config: destructive_test_hooks=DISABLED debug_build=NO\n");
#endif
}

[[nodiscard]] bool ParseRcCalibrationName(const char* name, std::size_t* channel,
                                          rc::CalibrationField* field) noexcept {
    // Convert the external one-based name (rc.channel.1.min_us) to the internal
    // zero-based channel and enum field.  Exact suffix matching rejects typos
    // instead of silently applying a value to a neighboring field.
    constexpr char prefix[] = "rc.channel.";
    if (name == nullptr || channel == nullptr || field == nullptr ||
        std::strncmp(name, prefix, sizeof(prefix) - 1U) != 0) {
        return false;
    }
    const char* cursor = name + sizeof(prefix) - 1U;
    std::uint32_t parsed_channel = 0U;
    while (*cursor >= '0' && *cursor <= '9') {
        parsed_channel = parsed_channel * 10U + static_cast<std::uint32_t>(*cursor - '0');
        ++cursor;
    }
    if (*cursor != '.' || parsed_channel == 0U || parsed_channel > rc::kChannelCount) {
        return false;
    }
    ++cursor;
    constexpr std::array<const char*, 6U> suffixes{"min_us",   "center_us",   "max_us",
                                                   "reversed", "deadband_us", "expo"};
    for (std::size_t index = 0U; index < suffixes.size(); ++index) {
        if (std::strcmp(cursor, suffixes[index]) == 0) {
            *channel = parsed_channel - 1U;
            *field = static_cast<rc::CalibrationField>(index);
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool ParseExpoMilli(const char* text, std::uint32_t* output) noexcept {
    // Store expo canonically as integer thousandths even though the CLI accepts
    // familiar decimal text.  Restricting the grammar to 0, 0.x, 0.xx, or 0.xxx
    // avoids locale-dependent floating-point parsing.
    if (text == nullptr || output == nullptr)
        return false;
    const char* cursor = text;
    if (*cursor != '0')
        return false;
    ++cursor;
    std::uint32_t fraction = 0U;
    std::uint32_t digits = 0U;
    if (*cursor == '.') {
        ++cursor;
        while (*cursor >= '0' && *cursor <= '9' && digits < 3U) {
            fraction = fraction * 10U + static_cast<std::uint32_t>(*cursor - '0');
            ++cursor;
            ++digits;
        }
        if (*cursor != '\0' || digits == 0U)
            return false;
    } else if (*cursor != '\0') {
        return false;
    }
    while (digits < 3U) {
        fraction *= 10U;
        ++digits;
    }
    if (fraction > 800U)
        return false;
    *output = fraction;
    return true;
}

[[nodiscard]] int FindParameter(const char* name) {
    for (std::size_t index = 0U; index < RamParameterRegistry::kCount; ++index) {
        if (std::strcmp(name, RamParameterRegistry::Definitions()[index].name) == 0) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void PrintHelp() {
    std::printf(
        "commands: help, version, status, health, tasks, config list|get|set|save|status, "
        "maintenance on|off,\n");
    std::printf(
        "          rc, telemetry, battery, baro [zero], gps, imu [capture start|status|dump], timing [clear], cal battery <measured_v>, watchdog "
        "status|enable|disable|test,\n");
    std::printf("          led test, wifi on|off|arm-test|diag, reboot\n");
    std::printf(
        "config tests: test-armed-save; Debug only test-corrupt a|b|both (maintenance required)\n");
    std::printf(
        "Phase 10: DRDY-driven MPU-9250 acquisition active; RC remains report-only and outputs inhibited.\n");
}

void QueueMutation(SystemCommand command) {
    // The CLI parses human text, but it intentionally does not mutate global
    // state.  The Configuration task is the single consumer/owner of those
    // changes and is the only application task that writes flash.
    // See SystemCommandQueue for its current one-producer limitation.
    const auto result = command_queue.TryPush(command);
    if (!result) {
        std::printf("error: command queue full\n");
    }
}

// ---------------------------------------------------------------------------
// Single-owner command execution
// ---------------------------------------------------------------------------

// ProcessCommand runs only in ConfigurationTask.  This is the important half
// of the CLI design: parsing may occur concurrently in CliTask, but mutations
// are applied in one ordered stream.  Registry validation, maintenance gates,
// dirty-bit publication, flash writes, and user-visible acceptance/rejection
// therefore happen in a deterministic order.
void ProcessCommand(const SystemCommand& command) {
    switch (command.kind) {
        case SystemCommandKind::EnterMaintenance: {
            const auto result = state_machine.Apply(StateRequest::EnterMaintenance);
            if (!result) {
                command_queue.RecordRejected();
                std::printf("rejected: maintenance requires DISARMED\n");
            } else {
                maintenance_timer.Enter(NowMs());
                std::printf("ok: maintenance entered\n");
            }
            break;
        }
        case SystemCommandKind::ExitMaintenance: {
            const auto result = state_machine.Apply(StateRequest::ExitMaintenance);
            if (!result) {
                command_queue.RecordRejected();
                std::printf("rejected: not in maintenance\n");
            } else {
                maintenance_timer.Exit();
                std::printf("ok: maintenance exited\n");
            }
            break;
        }
        case SystemCommandKind::SetParameter: {
            // Revalidate at the point of mutation.  The queue stores an index
            // and raw value/text; it does not grant authority to bypass bounds
            // or maintenance-only policy.
            if (command.parameter_index >= RamParameterRegistry::kCount) {
                command_queue.RecordRejected();
                std::printf("rejected: unknown parameter\n");
                break;
            }
            const auto& definition = RamParameterRegistry::Definitions()[command.parameter_index];
            const bool is_string = definition.type == ParameterType::String ||
                                   definition.type == ParameterType::SecretString;
            const auto result =
                is_string ? parameters.SetString(command.parameter_index, command.text.data(),
                                                 IsMaintenance())
                          : parameters.Set(command.parameter_index, command.value, IsMaintenance());
            if (!result) {
                command_queue.RecordRejected();
                std::printf("rejected: parameter policy or value\n");
            } else {
                parameter_dirty[command.parameter_index].store(true, std::memory_order_release);
                if (command.parameter_index ==
                    RamParameterRegistry::kAcknowledgeDefaultConfigIndex) {
                    // Acknowledgement changes the future arming interlock in
                    // RAM immediately, but remains PENDING_SAVE like any other
                    // parameter until a valid flash record is written.
                    configuration_arming_blocked.store(
                        storage::ConfigurationArmingBlocked(
                            configuration_used_defaults.load(std::memory_order_acquire),
                            command.value != 0U),
                        std::memory_order_release);
                }
                if (definition.type == ParameterType::SecretString) {
                    std::printf("ok: %s=<redacted> (pending save)\n", definition.name);
                } else if (definition.type == ParameterType::String) {
                    std::printf("ok: %s=%s (pending save)\n", definition.name, command.text.data());
                } else if (definition.type == ParameterType::FixedMilli) {
                    std::printf("ok: %s=%" PRIu32 ".%03" PRIu32 " (pending save)\n",
                                definition.name, command.value / 1000U, command.value % 1000U);
                } else {
                    std::printf("ok: %s=%" PRIu32 " (pending save)\n", definition.name,
                                command.value);
                }
            }
            break;
        }
        case SystemCommandKind::WatchdogEnable: {
            if (!IsMaintenance()) {
                command_queue.RecordRejected();
                std::printf("rejected: watchdog changes require maintenance\n");
                break;
            }
            const auto timeout = parameters.Get(1U);
            watchdog_enable(timeout.Value(), true);
            watchdog_enabled.store(true, std::memory_order_release);
            std::printf("ok: watchdog enabled timeout_ms=%" PRIu32 " debug_pause=ON\n",
                        timeout.Value());
            break;
        }
        case SystemCommandKind::WatchdogDisable:
            watchdog_disable();
            watchdog_enabled.store(false, std::memory_order_release);
            watchdog_test_at_ms.store(0U, std::memory_order_release);
            std::printf("ok: watchdog disabled\n");
            break;
        case SystemCommandKind::WatchdogTest: {
            if (!IsMaintenance()) {
                command_queue.RecordRejected();
                std::printf("rejected: watchdog test requires maintenance\n");
                break;
            }
            const auto timeout = parameters.Get(1U);
            watchdog_enable(timeout.Value(), true);
            watchdog_enabled.store(true, std::memory_order_release);
            watchdog_test_at_ms.store(NowMs() + kWatchdogTestDelayMs, std::memory_order_release);
            // WatchdogTask observes the test timestamp and intentionally stops
            // feeding after it.  The test therefore exercises the real reset
            // path rather than issuing a software reboot with a fake reason.
            std::printf("warning: watchdog test will intentionally reset this board in %" PRIu32
                        " ms; reset reason must report WATCHDOG_TIMEOUT\n",
                        kWatchdogTestDelayMs);
            break;
        }
        case SystemCommandKind::LedTest:
            if (!IsMaintenance()) {
                command_queue.RecordRejected();
                std::printf("rejected: LED test requires maintenance\n");
            } else {
                led_test_until_ms.store(NowMs() + 5000U, std::memory_order_release);
                std::printf("ok: GP6 LED test active for 5 seconds\n");
            }
            break;
        case SystemCommandKind::WifiEnable:
            if (!WifiStatePolicy::Permitted(state_machine.State())) {
                command_queue.RecordRejected();
                std::printf("rejected: Wi-Fi is permitted only while DISARMED or MAINTENANCE\n");
            } else {
                wifi_requested.store(true, std::memory_order_release);
                std::printf("ok: Wi-Fi AP start requested; Wi-Fi password remains redacted\n");
            }
            break;
        case SystemCommandKind::WifiDisable:
            wifi_requested.store(false, std::memory_order_release);
            std::printf("ok: Wi-Fi AP shutdown requested\n");
            break;
        case SystemCommandKind::WifiArmTest:
            // Phase 10 cannot truly arm. This command tests only the invariant
            // that an arming attempt first removes the Wi-Fi request.
            wifi_requested.store(false, std::memory_order_release);
            std::printf(
                "ok: simulated arm policy requested Wi-Fi shutdown; state remains %s and outputs "
                "remain inhibited\n",
                ToString(state_machine.State()));
            break;
        case SystemCommandKind::SetRcCalibration: {
            const auto field = static_cast<rc::CalibrationField>(command.sub_index);
            const auto result = rc_configuration_registry.Set(command.parameter_index, field,
                                                              command.value, IsMaintenance());
            if (!result) {
                command_queue.RecordRejected();
                std::printf(
                    "rejected: RC calibration requires maintenance and valid ordered limits\n");
            } else {
                calibration_dirty[command.parameter_index][command.sub_index].store(
                    true, std::memory_order_release);
                std::printf("ok: ");
                PrintRcCalibration(command.parameter_index, field);
            }
            break;
        }
        case SystemCommandKind::SaveConfiguration: {
            // First gate on system state.  MAINTENANCE is a non-armed diagnostic
            // substate, so both it and DISARMED are safe flash-write states.
            if (!storage::ConfigurationSavePermitted(state_machine.State())) {
                command_queue.RecordRejected();
                std::printf("rejected: config save requires DISARMED or MAINTENANCE\n");
                break;
            }
            const bool acknowledged =
                parameters.Get(RamParameterRegistry::kAcknowledgeDefaultConfigIndex).Value() != 0U;
            if (configuration_used_defaults.load(std::memory_order_acquire) && !acknowledged) {
                // Without this second gate, a blank/corrupt board could save
                // defaults and clear its fault without an explicit owner action.
                command_queue.RecordRejected();
                std::printf(
                    "rejected: defaults are active; set "
                    "safety.acknowledge_default_config=1 before saving\n");
                break;
            }
            const auto result = flash_configuration.Save(parameters, rc_configuration_registry,
                                                         configuration_diagnostics);
            // Save() encodes into a static scratch buffer, writes the non-active
            // slot with the SDK's SMP-safe procedure, reads both slots back, and
            // returns success only when the new revision validates as active.
            if (!result) {
                command_queue.RecordRejected();
                std::printf("error: config save failed code=%u\n",
                            static_cast<unsigned>(result.Error()));
                break;
            }
            configuration_diagnostics = result.Value();
            PublishConfigurationDiagnostics(configuration_diagnostics);
            // Clear dirty bits only after read-back validation.  On any error,
            // RAM continues to say PENDING_SAVE and the older slot remains valid.
            SetAllConfigurationDirty(false);
            std::printf(
                "ok: config saved slot=%s revision=%" PRIu32 " redundancy=%s\n",
                storage::ToString(configuration_diagnostics.active_slot),
                configuration_diagnostics.revision,
                configuration_diagnostics.slot_a_valid && configuration_diagnostics.slot_b_valid
                    ? "FULL"
                    : "DEGRADED_SAVE_AGAIN");
            break;
        }
        case SystemCommandKind::CorruptConfigurationA:
        case SystemCommandKind::CorruptConfigurationB:
        case SystemCommandKind::CorruptConfigurationBoth: {
#ifdef GASB_ENABLE_DESTRUCTIVE_FLASH_TESTS
            // These hooks deliberately damage internal-flash record magic and
            // are compiled out of Release.  Maintenance gating helps prevent an
            // accidental console typo from consuming flash endurance or forcing
            // a default-config recovery exercise.
            if (!IsMaintenance()) {
                command_queue.RecordRejected();
                std::printf("rejected: destructive config hook requires MAINTENANCE\n");
                break;
            }
            const storage::CorruptTarget target =
                command.kind == SystemCommandKind::CorruptConfigurationA
                    ? storage::CorruptTarget::A
                    : (command.kind == SystemCommandKind::CorruptConfigurationB
                           ? storage::CorruptTarget::B
                           : storage::CorruptTarget::Both);
            const auto result = flash_configuration.CorruptForTest(target);
            if (!result) {
                command_queue.RecordRejected();
                std::printf("error: config corruption hook failed code=%u\n",
                            static_cast<unsigned>(result.Error()));
                break;
            }
            // Exercise the same newest-valid/default fallback path used at
            // boot so the live CLI cannot claim that stale RAM is saved in the
            // surviving slot after a destructive test.
            configuration_diagnostics =
                flash_configuration.Load(parameters, rc_configuration_registry);
            PublishConfigurationDiagnostics(configuration_diagnostics);
            SetAllConfigurationDirty(configuration_diagnostics.migrated ||
                                     configuration_diagnostics.unknown_ids != 0U);
            std::printf(
                "warning: config slot corruption injected; reboot now to verify recovery\n");
            PrintConfigurationStatus();
#else
            command_queue.RecordRejected();
            std::printf("rejected: destructive config hooks exist only in Debug firmware\n");
#endif
            break;
        }
        case SystemCommandKind::TestArmedConfigurationSave:
            // This is a pure policy test: it supplies ARMED to the predicate but
            // never changes the real state machine and never invokes flash code.
            if (!storage::ConfigurationSavePermitted(SystemState::ARMED)) {
                std::printf("ok: simulated ARMED config save rejected; flash unchanged\n");
            } else {
                command_queue.RecordRejected();
                std::printf("error: simulated ARMED save policy unexpectedly permitted\n");
            }
            break;
        case SystemCommandKind::CalibrateBattery: {
            if (!storage::ConfigurationSavePermitted(state_machine.State())) {
                command_queue.RecordRejected();
                std::printf("rejected: battery calibration requires DISARMED or MAINTENANCE\n");
                break;
            }
            const auto snapshot = LoadBatterySnapshot();
            if (snapshot.sequence == 0U || snapshot.value.fault != battery::Fault::None) {
                command_queue.RecordRejected();
                std::printf("rejected: battery reading is not valid; fault=%s\n",
                            battery::ToString(snapshot.value.fault));
                break;
            }
            std::uint32_t scale_milli = 0U;
            if (!battery::SolveScaleMilli(snapshot.value.adc_mv, command.value, scale_milli) ||
                !parameters.Set(RamParameterRegistry::kBatteryScaleIndex, scale_milli,
                                IsMaintenance())) {
                command_queue.RecordRejected();
                std::printf("rejected: measured voltage produces scale outside 4.000..7.000\n");
                break;
            }
            parameter_dirty[RamParameterRegistry::kBatteryScaleIndex].store(
                true, std::memory_order_release);
            std::printf("ok: battery calibrated measured_v=%" PRIu32 ".%03" PRIu32 " adc_v=%" PRIu32
                        ".%03" PRIu32 " scale=%" PRIu32 ".%03" PRIu32 " (pending save)\n",
                        command.value / 1000U, command.value % 1000U, snapshot.value.adc_mv / 1000U,
                        snapshot.value.adc_mv % 1000U, scale_milli / 1000U, scale_milli % 1000U);
            break;
        }
        case SystemCommandKind::Reboot:
            std::printf("ok: reboot requested\n");
            stdio_flush();
            platform::RequestReboot(100U);
            break;
    }
}

[[nodiscard]] bool ParseUnsigned(const char* text, std::uint32_t* output) {
    // strtoul supplies overflow/end-pointer checking while avoiding exceptions.
    // The caller still applies parameter-specific bounds in the registry.
    char* end{nullptr};
    const unsigned long value = std::strtoul(text, &end, 10);
    if (text == end || *end != '\0' || value > UINT32_MAX) {
        return false;
    }
    *output = static_cast<std::uint32_t>(value);
    return true;
}

[[nodiscard]] bool ParseFixedMilli(const char* text, std::uint32_t* output) noexcept {
    if (text == nullptr || output == nullptr || *text < '0' || *text > '9')
        return false;
    const char* cursor = text;
    std::uint32_t whole = 0U;
    while (*cursor >= '0' && *cursor <= '9') {
        const std::uint32_t digit = static_cast<std::uint32_t>(*cursor - '0');
        if (whole > (UINT32_MAX - digit) / 10U)
            return false;
        whole = whole * 10U + digit;
        ++cursor;
    }
    std::uint32_t fraction = 0U;
    std::uint32_t digits = 0U;
    if (*cursor == '.') {
        ++cursor;
        while (*cursor >= '0' && *cursor <= '9' && digits < 3U) {
            fraction = fraction * 10U + static_cast<std::uint32_t>(*cursor - '0');
            ++cursor;
            ++digits;
        }
        if (digits == 0U || *cursor != '\0')
            return false;
    } else if (*cursor != '\0') {
        return false;
    }
    while (digits < 3U) {
        fraction *= 10U;
        ++digits;
    }
    if (whole > (UINT32_MAX - fraction) / 1000U)
        return false;
    *output = whole * 1000U + fraction;
    return true;
}

[[nodiscard]] char* NextToken(char** cursor) {
    // Tokenize in place: replace a delimiter with NUL and advance the caller's
    // cursor.  CliTask owns the line buffer, so no allocation or shared mutable
    // string is involved.
    char* current = *cursor;
    while (*current == ' ' || *current == '\t') {
        ++current;
    }
    if (*current == '\0') {
        *cursor = current;
        return nullptr;
    }
    char* token = current;
    while (*current != '\0' && *current != ' ' && *current != '\t') {
        ++current;
    }
    if (*current != '\0') {
        *current = '\0';
        ++current;
    }
    *cursor = current;
    return token;
}

void ProcessLine(char* line) {
    // Read-only commands execute immediately because they cannot violate state
    // ownership.  Every command that mutates state constructs a bounded
    // SystemCommand and queues it; ProcessLine never writes flash or registries.
    char* save = line;
    char* command = NextToken(&save);
    if (command == nullptr) {
        return;
    }
    if (std::strcmp(command, "help") == 0) {
        PrintHelp();
    } else if (std::strcmp(command, "version") == 0) {
        BuildInfo::Print();
    } else if (std::strcmp(command, "status") == 0) {
        PrintStatus();
    } else if (std::strcmp(command, "health") == 0) {
        PrintHealth();
    } else if (std::strcmp(command, "tasks") == 0) {
        PrintTasks();
    } else if (std::strcmp(command, "rc") == 0) {
        PrintRc();
    } else if (std::strcmp(command, "telemetry") == 0) {
        PrintTelemetry();
    } else if (std::strcmp(command, "battery") == 0) {
        PrintBattery();
    } else if (std::strcmp(command, "baro") == 0) {
        const char* operation = NextToken(&save);
        if (operation == nullptr) {
            PrintBarometer();
        } else if (std::strcmp(operation, "zero") == 0 && NextToken(&save) == nullptr) {
            // BarometerTask owns the driver, so the CLI publishes a one-shot
            // request instead of mutating the driver's reference directly.
            barometer_zero_requested.store(true, std::memory_order_release);
            std::printf("ok: barometer zero requested\n");
        } else {
            std::printf("usage: baro [zero]\n");
        }
    } else if (std::strcmp(command, "gps") == 0) {
        PrintGps();
    } else if (std::strcmp(command, "imu") == 0) {
        const char* operation = NextToken(&save);
        if (operation == nullptr) {
            PrintImu();
        } else if (std::strcmp(operation, "capture") == 0) {
            const char* capture_operation = NextToken(&save);
            if (capture_operation != nullptr && std::strcmp(capture_operation, "start") == 0 &&
                NextToken(&save) == nullptr) {
                if (imu_capture.Request()) {
                    std::printf("ok: 10-second 100 Hz IMU capture requested\n");
                } else {
                    std::printf("rejected: IMU capture already active\n");
                }
            } else if (capture_operation != nullptr &&
                       std::strcmp(capture_operation, "status") == 0 &&
                       NextToken(&save) == nullptr) {
                PrintImuCaptureStatus();
            } else if (capture_operation != nullptr &&
                       std::strcmp(capture_operation, "dump") == 0 &&
                       NextToken(&save) == nullptr) {
                PrintImuCaptureCsv();
            } else {
                std::printf("usage: imu [capture start|status|dump]\n");
            }
        } else {
            std::printf("usage: imu [capture start|status|dump]\n");
        }
    } else if (std::strcmp(command, "timing") == 0) {
        const char* operation = NextToken(&save);
        if (operation == nullptr) {
            PrintTiming();
        } else if (std::strcmp(operation, "clear") == 0 && NextToken(&save) == nullptr) {
            imu_timing_clear_requested.store(true, std::memory_order_release);
            std::printf("ok: flight-loop timing clear requested\n");
        } else {
            std::printf("usage: timing [clear]\n");
        }
    } else if (std::strcmp(command, "cal") == 0) {
        const char* target = NextToken(&save);
        const char* measured = NextToken(&save);
        std::uint32_t measured_mv = 0U;
        if (target != nullptr && std::strcmp(target, "battery") == 0 && measured != nullptr &&
            ParseFixedMilli(measured, &measured_mv) && NextToken(&save) == nullptr) {
            QueueMutation({SystemCommandKind::CalibrateBattery, 0U, measured_mv});
        } else {
            std::printf("usage: cal battery <multimeter_voltage_v>\n");
        }
    } else if (std::strcmp(command, "maintenance") == 0) {
        const char* argument = NextToken(&save);
        if (argument != nullptr && std::strcmp(argument, "on") == 0) {
            QueueMutation({SystemCommandKind::EnterMaintenance, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "off") == 0) {
            QueueMutation({SystemCommandKind::ExitMaintenance, 0U, 0U});
        } else {
            std::printf("usage: maintenance on|off\n");
        }
    } else if (std::strcmp(command, "config") == 0) {
        const char* operation = NextToken(&save);
        const char* name = NextToken(&save);
        if (operation != nullptr && std::strcmp(operation, "list") == 0) {
            PrintParameters();
        } else if (operation != nullptr && std::strcmp(operation, "status") == 0 &&
                   name == nullptr) {
            PrintConfigurationStatus();
        } else if (operation != nullptr && std::strcmp(operation, "save") == 0 && name == nullptr) {
            QueueMutation({SystemCommandKind::SaveConfiguration, 0U, 0U});
        } else if (operation != nullptr && std::strcmp(operation, "test-armed-save") == 0 &&
                   name == nullptr) {
            QueueMutation({SystemCommandKind::TestArmedConfigurationSave, 0U, 0U});
        } else if (operation != nullptr && std::strcmp(operation, "test-corrupt") == 0 &&
                   name != nullptr) {
            if (std::strcmp(name, "a") == 0) {
                QueueMutation({SystemCommandKind::CorruptConfigurationA, 0U, 0U});
            } else if (std::strcmp(name, "b") == 0) {
                QueueMutation({SystemCommandKind::CorruptConfigurationB, 0U, 0U});
            } else if (std::strcmp(name, "both") == 0) {
                QueueMutation({SystemCommandKind::CorruptConfigurationBoth, 0U, 0U});
            } else {
                std::printf("usage: config test-corrupt a|b|both\n");
            }
        } else if (operation != nullptr && std::strcmp(operation, "get") == 0 && name != nullptr) {
            const int index = FindParameter(name);
            if (index < 0) {
                std::size_t channel = 0U;
                rc::CalibrationField field{};
                if (ParseRcCalibrationName(name, &channel, &field)) {
                    PrintRcCalibration(channel, field);
                } else {
                    std::printf("error: unknown parameter\n");
                }
            } else {
                const auto& definition =
                    RamParameterRegistry::Definitions()[static_cast<std::size_t>(index)];
                const char* persistence = ParameterPersistence(static_cast<std::size_t>(index));
                if (definition.type == ParameterType::SecretString) {
                    std::printf("param: %s=<redacted> persistence=%s\n", name, persistence);
                } else if (definition.type == ParameterType::String) {
                    char value[RamParameterRegistry::kStringCapacity]{};
                    const auto copied = parameters.CopyString(static_cast<std::size_t>(index),
                                                              value, sizeof(value));
                    std::printf("param: %s=%s persistence=%s\n", name, copied ? value : "<error>",
                                persistence);
                } else if (definition.type == ParameterType::FixedMilli) {
                    const auto value = parameters.Get(static_cast<std::size_t>(index));
                    std::printf("param: %s=%" PRIu32 ".%03" PRIu32 " persistence=%s\n", name,
                                value.Value() / 1000U, value.Value() % 1000U, persistence);
                } else {
                    const auto value = parameters.Get(static_cast<std::size_t>(index));
                    std::printf("param: %s=%" PRIu32 " persistence=%s\n", name, value.Value(),
                                persistence);
                }
            }
        } else if (operation != nullptr && std::strcmp(operation, "set") == 0 && name != nullptr) {
            const char* text_value = NextToken(&save);
            std::uint32_t value{0U};
            const int index = FindParameter(name);
            if (text_value == nullptr) {
                std::printf("usage: config set <parameter> <value>\n");
            } else if (index < 0) {
                std::size_t channel = 0U;
                rc::CalibrationField field{};
                if (!ParseRcCalibrationName(name, &channel, &field)) {
                    std::printf("error: unknown parameter\n");
                } else if (field == rc::CalibrationField::ExpoMilli
                               ? !ParseExpoMilli(text_value, &value)
                               : !ParseUnsigned(text_value, &value)) {
                    std::printf("error: invalid RC calibration value\n");
                } else {
                    SystemCommand mutation{};
                    mutation.kind = SystemCommandKind::SetRcCalibration;
                    mutation.parameter_index = static_cast<std::uint8_t>(channel);
                    mutation.sub_index = static_cast<std::uint8_t>(field);
                    mutation.value = value;
                    QueueMutation(mutation);
                }
            } else {
                const auto& definition =
                    RamParameterRegistry::Definitions()[static_cast<std::size_t>(index)];
                SystemCommand mutation{};
                mutation.kind = SystemCommandKind::SetParameter;
                mutation.parameter_index = static_cast<std::uint8_t>(index);
                if (definition.type == ParameterType::String ||
                    definition.type == ParameterType::SecretString) {
                    if (std::strlen(text_value) >= mutation.text.size()) {
                        std::printf("error: parameter string too long\n");
                    } else {
                        std::memcpy(mutation.text.data(), text_value, std::strlen(text_value) + 1U);
                        QueueMutation(mutation);
                    }
                } else if (definition.type == ParameterType::FixedMilli
                               ? !ParseFixedMilli(text_value, &value)
                               : !ParseUnsigned(text_value, &value)) {
                    std::printf("error: invalid numeric parameter value\n");
                } else {
                    mutation.value = value;
                    QueueMutation(mutation);
                }
            }
        } else {
            std::printf(
                "usage: config list|status|save | config get <parameter> | "
                "config set <parameter> <value> | config test-armed-save | "
                "config test-corrupt a|b|both\n");
        }
    } else if (std::strcmp(command, "watchdog") == 0) {
        const char* argument = NextToken(&save);
        if (argument != nullptr && std::strcmp(argument, "status") == 0) {
            std::printf("watchdog: enabled=%s remaining_ms=%" PRIu32 " pause_on_debug=ON\n",
                        watchdog_enabled.load(std::memory_order_acquire) ? "YES" : "NO",
                        watchdog_enabled.load(std::memory_order_acquire)
                            ? watchdog_get_time_remaining_ms()
                            : 0U);
        } else if (argument != nullptr && std::strcmp(argument, "enable") == 0) {
            QueueMutation({SystemCommandKind::WatchdogEnable, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "disable") == 0) {
            QueueMutation({SystemCommandKind::WatchdogDisable, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "test") == 0) {
            QueueMutation({SystemCommandKind::WatchdogTest, 0U, 0U});
        } else {
            std::printf("usage: watchdog status|enable|disable|test\n");
        }
    } else if (std::strcmp(command, "led") == 0) {
        const char* argument = NextToken(&save);
        if (argument != nullptr && std::strcmp(argument, "test") == 0) {
            QueueMutation({SystemCommandKind::LedTest, 0U, 0U});
        } else {
            std::printf("usage: led test\n");
        }
    } else if (std::strcmp(command, "wifi") == 0) {
        const char* argument = NextToken(&save);
        if (argument != nullptr && std::strcmp(argument, "on") == 0) {
            QueueMutation({SystemCommandKind::WifiEnable, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "off") == 0) {
            QueueMutation({SystemCommandKind::WifiDisable, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "arm-test") == 0) {
            QueueMutation({SystemCommandKind::WifiArmTest, 0U, 0U});
        } else if (argument != nullptr && std::strcmp(argument, "diag") == 0) {
            network::PrintDiagnostics(wifi_active.load(std::memory_order_acquire));
        } else {
            std::printf("usage: wifi on|off|arm-test|diag\n");
        }
    } else if (std::strcmp(command, "reboot") == 0) {
        QueueMutation({SystemCommandKind::Reboot, 0U, 0U});
    } else {
        std::printf("error: unknown command; type help\n");
    }
}

// ---------------------------------------------------------------------------
// CRSF UART ingress and telemetry egress
// ---------------------------------------------------------------------------

void IncrementAtomicSaturated(std::atomic<std::uint32_t>& counter) noexcept {
    std::uint32_t value = counter.load(std::memory_order_relaxed);
    while (value != UINT32_MAX &&
           !counter.compare_exchange_weak(value, value + 1U, std::memory_order_relaxed)) {
    }
}

void FillUart0TransmitFifo() noexcept {
    std::uint8_t tx_byte = 0U;
    while (uart_is_writable(uart0) && rc_tx_ring.TryPop(tx_byte)) {
        uart_putc_raw(uart0, tx_byte);
        IncrementAtomicSaturated(crsf_tx_bytes_sent);
    }
}

class Uart0TelemetrySink final : public telemetry::IFrameSink {
public:
    bool TrySend(const telemetry::Frame& frame) noexcept override {
        if (frame.size == 0U || !rc_tx_ring.TryPush(frame.bytes.data(), frame.size)) return false;
        // PL011 does not reliably assert its TX interrupt merely because TXIM
        // changes from masked to enabled while an already-empty FIFO is below
        // its threshold. Prime the FIFO here so that draining it later crosses
        // the threshold and generates an interrupt for any queued remainder.
        //
        // UART0's NVIC line is masked only for these nonblocking register
        // writes. Incoming CRSF bytes remain protected by the hardware RX FIFO
        // and any pending RX interrupt is serviced as soon as the line is
        // re-enabled. This also preserves the software ring's single-consumer
        // rule: task context and the ISR never pop it concurrently.
        irq_set_enabled(UART0_IRQ, false);
        FillUart0TransmitFifo();
        uart_set_irq_enables(uart0, true, rc_tx_ring.Size() != 0U);
        irq_set_enabled(UART0_IRQ, true);
        return true;
    }
};

void Uart0IrqHandler() {
    // Interrupt handlers should finish quickly: drain the hardware FIFO into
    // the fixed SPSC ring, notify RcInputTask once, and leave all framing, CRC,
    // calibration, printing, and publication work to task context.
    BaseType_t higher_priority_task_woken = pdFALSE;
    bool received = false;
    while (uart_is_readable(uart0)) {
        const std::uint8_t byte = static_cast<std::uint8_t>(uart_getc(uart0));
        received = rc_rx_ring.TryPush(byte) || received;
    }
    FillUart0TransmitFifo();
    if (rc_tx_ring.Size() == 0U) {
        // A continuously enabled TX-empty interrupt would spin forever. The
        // task re-enables it only after atomically publishing another frame.
        uart_set_irq_enables(uart0, true, false);
    }
    if (received && rc_input_handle != nullptr) {
        // The FromISR API may make the higher-priority RC task ready.  Yielding
        // here lets it drain the ring promptly instead of waiting for a tick.
        vTaskNotifyGiveFromISR(rc_input_handle, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

void InitializeCrsfUart() {
    // RadioMaster CRSF is non-inverted 420 kbaud 8N1 here.  GP1 is receiver TX
    // -> Pico RX; GP0 is reserved Pico TX -> receiver RX for later telemetry.
    (void)uart_init(uart0, kCrsfBaud);
    gpio_set_function(board::kCrsfTxPin, GPIO_FUNC_UART);
    gpio_set_function(board::kCrsfRxPin, GPIO_FUNC_UART);
    uart_set_hw_flow(uart0, false, false);
    uart_set_format(uart0, 8U, 1U, UART_PARITY_NONE);
    uart_set_fifo_enabled(uart0, true);
    irq_set_exclusive_handler(UART0_IRQ, Uart0IrqHandler);
    irq_set_enabled(UART0_IRQ, true);
    uart_set_irq_enables(uart0, true, false);
}

void RcInputTask(void*) {
    // Ownership rule: this is the only context that mutates crsf_parser.  It
    // validates the persisted mapping/calibration before enabling UART input.
    rc_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
    if (!crsf_parser.SetConfiguration(RcConfiguration())) {
        panic("Invalid Phase 4 RC configuration");
    }
    InitializeCrsfUart();
    PublishRcSnapshot();
    PublishTelemetrySnapshot();
    std::printf("rc: UART0 GP1=RX GP0=TX baud=%" PRIu32
                " format=8N1 inverted=NO duplex=FULL report_only=YES telemetry=ON\n",
                kCrsfBaud);
    Uart0TelemetrySink telemetry_sink{};

    while (true) {
        // Wake immediately on an ISR notification, or every 20 ms so snapshot
        // age/health continues to update even during radio silence.
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20U));
        rc_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
        (void)crsf_parser.SetConfiguration(RcConfiguration());
        std::size_t drained = 0U;
        std::uint8_t byte = 0U;
        do {
            // Process bounded chunks, but continue immediately while a complete
            // chunk was available.  This catches up after short scheduler stalls
            // without permanently limiting throughput to 256 bytes per wake.
            drained = 0U;
            const std::uint64_t now_us = NowUs();
            while (drained < kRcDrainBatch && rc_rx_ring.TryPop(byte)) {
                crsf_parser.Feed(byte, now_us);
                ++drained;
            }
        } while (drained == kRcDrainBatch);
        // RX is completely drained before at most one due telemetry frame is
        // queued. This ordering, the fixed scheduler byte budget, and IRQ-based
        // TX ensure handset telemetry cannot starve control-frame parsing.
        const std::uint64_t telemetry_now_us = NowUs();
        (void)telemetry_scheduler.Run(telemetry_now_us, TelemetryRateConfiguration(),
                                      TelemetrySources(telemetry_now_us), telemetry_sink);
        PublishRcSnapshot();
        PublishTelemetrySnapshot();
    }
}

void BatteryTask(void*) {
    battery_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
    pico_battery_monitor.Initialize();
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        battery_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                               std::memory_order_release);
        PublishBatterySnapshot(pico_battery_monitor.Sample(BatteryConfiguration()));
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000U / battery::kSampleRateHz));
    }
}

void BarometerTask(void*) {
    // This task is the only owner of I2C0 and the BMP388 driver. The bus layer
    // bounds every transaction to 5 ms; reconnect recovery is also bounded, so
    // a missing or wedged breakout cannot lock the scheduler.
    barometer_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                             std::memory_order_release);
    pico_bmp388_bus.Initialize();
    const barometer::Configuration boot_configuration = BarometerConfiguration();
    PublishBarometerSnapshot();
    std::printf("baro: I2C0 GP20=SDA GP21=SCL probe=0x76,0x77 chip_id=0x50"
                " sample_hz=50 timeout_ms=5\n");

    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        barometer_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                                 std::memory_order_release);
        (void)bmp388.Poll(boot_configuration, NowUs());
        if (barometer_zero_requested.exchange(false, std::memory_order_acq_rel)) {
            (void)bmp388.Zero();
        }
        PublishBarometerSnapshot();
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(20U));
    }
}

// ---------------------------------------------------------------------------
// NMEA GPS UART ingress
// ---------------------------------------------------------------------------

void Uart1IrqHandler() {
    // The interrupt does no NMEA parsing.  It copies each available hardware
    // byte into the fixed SPSC ring and wakes GpsTask once per interrupt.
    BaseType_t higher_priority_task_woken = pdFALSE;
    bool received = false;
    while (uart_is_readable(uart1)) {
        const std::uint8_t byte = static_cast<std::uint8_t>(uart_getc(uart1));
        received = gps_rx_ring.TryPush(byte) || received;
    }
    if (received && gps_handle != nullptr) {
        vTaskNotifyGiveFromISR(gps_handle, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

void InitializeGpsUart() {
    // NEO-6M TX connects to GP9 (Pico UART1 RX).  GP8 is configured as UART1
    // TX and reserved for optional receiver configuration; this phase sends
    // nothing.  The persisted baud rate is read only at task start/reboot.
    const std::uint32_t baud = parameters.Get(RamParameterRegistry::kGpsBaudIndex).Value();
    (void)uart_init(uart1, baud);
    gpio_set_function(board::kGpsTxPin, GPIO_FUNC_UART);
    gpio_set_function(board::kGpsRxPin, GPIO_FUNC_UART);
    uart_set_hw_flow(uart1, false, false);
    uart_set_format(uart1, 8U, 1U, UART_PARITY_NONE);
    uart_set_fifo_enabled(uart1, true);
    irq_set_exclusive_handler(UART1_IRQ, Uart1IrqHandler);
    irq_set_enabled(UART1_IRQ, true);
    uart_set_irq_enables(uart1, true, false);
}

void GpsTask(void*) {
    // This task is the sole owner of nmea_gps.  Readers see only the short,
    // critical-section-protected diagnostic snapshot published below.
    gps_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
    InitializeGpsUart();
    PublishGpsSnapshot();
    std::printf("gps: UART1 GP9=RX GP8=TX baud=%" PRIu32 " format=8N1 protocol=NMEA line_max=%zu\n",
                parameters.Get(RamParameterRegistry::kGpsBaudIndex).Value(), gps::kLineCapacity);

    while (true) {
        // The timeout republishes age/absence information even if the module is
        // unplugged and no interrupt arrives.
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100U));
        gps_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
        std::size_t drained = 0U;
        std::uint8_t byte = 0U;
        do {
            drained = 0U;
            const std::uint64_t now_us = NowUs();
            while (drained < kGpsDrainBatch && gps_rx_ring.TryPop(byte)) {
                nmea_gps.FeedByte(byte, now_us);
                ++drained;
            }
        } while (drained == kGpsDrainBatch);
        PublishGpsSnapshot();
    }
}

// ---------------------------------------------------------------------------
// FreeRTOS task entry points
// ---------------------------------------------------------------------------

[[nodiscard]] std::uint64_t ExpandIrqTimestamp(std::uint32_t low_us,
                                               std::uint64_t now_us) noexcept {
    std::uint64_t expanded = (now_us & ~UINT64_C(0xffffffff)) | low_us;
    if (expanded > now_us) expanded -= UINT64_C(0x100000000);
    return expanded;
}

void ImuDrdyIrqHandler(unsigned int gpio, std::uint32_t events) {
    if (gpio != board::kImuDrdyPin || (events & GPIO_IRQ_EDGE_RISE) == 0U) return;
    imu_last_irq_us.store(static_cast<std::uint32_t>(time_us_64()), std::memory_order_release);
    IncrementAtomicSaturated(imu_irq_count);
    if (flight_loop_handle != nullptr) {
        BaseType_t higher_priority_task_woken = pdFALSE;
        vTaskNotifyGiveFromISR(flight_loop_handle, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

void FlightLoopTask(void*) {
    // This is the Core 1 real-time boundary. Once initialization is complete,
    // the hot path is notification -> bounded SPI burst -> validation ->
    // lock-free publication. It performs no allocation, printing, flash,
    // filesystem, networking, or unbounded RTOS wait.
    imu_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                       std::memory_order_release);
    // Full-scale, filter, and ODR are boot-applied parameters. Retain one
    // coherent profile for register programming and SI conversion so a
    // pending maintenance edit cannot change scaling before the next reboot.
    const imu::Configuration boot_configuration = ImuConfiguration();
    pico_mpu9250_bus.Initialize();
    gpio_init(board::kImuDrdyPin);
    gpio_set_dir(board::kImuDrdyPin, GPIO_IN);
    gpio_pull_down(board::kImuDrdyPin);
    gpio_set_irq_enabled_with_callback(board::kImuDrdyPin, GPIO_IRQ_EDGE_RISE, true,
                                       ImuDrdyIrqHandler);
    PublishImuSnapshot(boot_configuration);
    std::uint32_t publications = 0U;

    while (true) {
        imu::Configuration runtime_configuration = boot_configuration;
        // The stale threshold is explicitly runtime-publishable and is one
        // lock-free scalar in the parameter registry; it does not change any
        // sensor register or conversion scale.
        runtime_configuration.stale_us =
            parameters.Get(RamParameterRegistry::kImuStaleUsIndex).Value();
        const std::uint64_t attempt_us = NowUs();
        if (mpu9250.CanAttempt(attempt_us) &&
            mpu9250.Initialize(runtime_configuration, attempt_us)) {
            // Initialization enables DRDY before the AK8963 setup finishes, so
            // discard those startup notifications and begin timing from a
            // clean, explicitly reviewable baseline.
            (void)ulTaskNotifyTake(pdTRUE, 0U);
            imu_timing.Reset(imu_irq_count.load(std::memory_order_acquire));
            PublishImuSnapshot(runtime_configuration);
        }

        const std::uint32_t notifications =
            static_cast<std::uint32_t>(ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50U)));
        imu_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                           std::memory_order_release);
        core1_heartbeat.fetch_add(1U, std::memory_order_relaxed);
        core1_last_ms.store(NowMs(), std::memory_order_release);
        if (imu_timing_clear_requested.exchange(false, std::memory_order_acq_rel)) {
            imu_timing.Reset(imu_irq_count.load(std::memory_order_acquire));
            PublishImuSnapshot(runtime_configuration);
        }
        if (notifications == 0U || !mpu9250.Ready()) {
            PublishImuSnapshot(runtime_configuration);
            continue;
        }

        const std::uint64_t started_us = NowUs();
        const std::uint64_t irq_us = ExpandIrqTimestamp(
            imu_last_irq_us.load(std::memory_order_acquire), started_us);
        const bool acquired = mpu9250.Acquire(runtime_configuration, irq_us);
        const std::uint64_t ended_us = NowUs();
        if (acquired) imu_capture.Add(mpu9250.Latest());
        imu_timing.Record(imu_irq_count.load(std::memory_order_acquire), notifications,
                          irq_us, started_us, ended_us, acquired);
        ++publications;
        if (!acquired || publications >= 40U) {
            PublishImuSnapshot(runtime_configuration);
            publications = 0U;
        }
    }
}

void Core0StartupTask(void*) {
    // Despite its historical "Startup" name, this task remains alive after the
    // banner.  Its periodic heartbeat is the watchdog's proof that critical
    // Core 0 scheduling still advances.
    BuildInfo::Print();
    std::printf("gasb_one: phase=10 board=pico2_w platform=rp2350-arm-s reset=%s\n",
                platform::ToString(platform::CaptureResetReason()));
    std::printf(
        "safety: RP3 receiver, GP28 battery divider, BMP388, UART1 GPS, and MPU-9250 only;"
        " GP2 GP4 GP5 GP7 SIO-low; PWM disabled; motor and propeller absent\n");
    const auto begin_self_test = state_machine.Apply(StateRequest::BeginSelfTest);
    const auto self_test = state_machine.Apply(StateRequest::SelfTestPassed);
    // The Phase 10 self-test is intentionally conservative: safe GPIO setup was
    // performed in main(), configuration was loaded before task creation, and
    // no actuator path is initialized.  A failed legal state transition panics.
    if (!begin_self_test || !self_test) {
        panic("Phase 10 self-test state transition failed");
    }
    health.Update(HealthComponent::Board, HealthState::Ok, NowMs());
    health.Update(HealthComponent::Output, HealthState::Ok, NowMs());
    wifi_requested.store(parameters.Get(4U).Value() != 0U, std::memory_order_release);
    std::printf(
        "phase10: self-test passed; state=DISARMED; MPU-9250=SPI0/GP22 DRDY;"
        " RC report-only; outputs inhibited; AP startup=%s; type help\n",
        wifi_requested.load(std::memory_order_acquire) ? "REQUESTED" : "DISABLED");
    PrintConfigurationStatus();
    PrintPrompt();

    // vTaskDelayUntil schedules from a stable time base.  Unlike vTaskDelay,
    // the loop's own execution time does not accumulate into its 100 ms rate.
    TickType_t last_wake = xTaskGetTickCount();
    std::uint32_t previous_us = static_cast<std::uint32_t>(time_us_64());
    while (true) {
        const std::uint32_t now_us = static_cast<std::uint32_t>(time_us_64());
        UpdateMaximum(core0_max_gap_us, now_us - previous_us);
        previous_us = now_us;
        core0_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                             std::memory_order_release);
        core0_heartbeat.fetch_add(1U, std::memory_order_relaxed);
        core0_last_ms.store(NowMs(), std::memory_order_release);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

void WatchdogTask(void*) {
    // A timestamp alone is insufficient proof of life: a stale task could leave
    // a recent-looking value near timer wrap.  Requiring both freshness and a
    // changed heartbeat proves each core made progress since the last poll.
    std::uint32_t previous_core0{0U};
    std::uint32_t previous_core1{0U};
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        const std::uint32_t now = NowMs();
        const bool testing = watchdog_test_at_ms.load(std::memory_order_acquire) != 0U &&
                             now >= watchdog_test_at_ms.load(std::memory_order_acquire);
        // Feeding is conditional: the watchdog only receives a feed when both
        // core heartbeats are recent *and* have advanced since the prior poll.
        // If either core hangs, this task deliberately withholds the feed.
        if (watchdog_enabled.load(std::memory_order_acquire) && !testing) {
            const std::uint32_t current_core0 = core0_heartbeat.load(std::memory_order_acquire);
            const std::uint32_t current_core1 = core1_heartbeat.load(std::memory_order_acquire);
            const auto max_age = parameters.Get(2U).Value();
            const bool current = (now - core0_last_ms.load(std::memory_order_acquire)) <= max_age &&
                                 (now - core1_last_ms.load(std::memory_order_acquire)) <= max_age;
            if (current && current_core0 != previous_core0 && current_core1 != previous_core1) {
                watchdog_update();
                health.Update(HealthComponent::Watchdog, HealthState::Ok, now);
            } else {
                health.Update(HealthComponent::Watchdog, HealthState::Stale, now);
            }
            previous_core0 = current_core0;
            previous_core1 = current_core1;
        } else if (!watchdog_enabled.load(std::memory_order_acquire)) {
            health.Update(HealthComponent::Watchdog, HealthState::Ok, now);
        }
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

[[nodiscard]] bool LedOnForState(std::uint32_t now_ms) {
    // The function computes a waveform from monotonic time instead of blocking
    // for LED delays.  HealthTask can therefore update diagnostics at 10 Hz
    // regardless of which visual pattern is active.
    if (led_test_until_ms.load(std::memory_order_acquire) > now_ms) {
        return ((now_ms / 125U) % 2U) == 0U;
    }
    if (state_machine.State() == SystemState::MAINTENANCE) {
        const std::uint32_t phase = now_ms % 1200U;
        return phase < 100U || (phase >= 200U && phase < 300U) || (phase >= 400U && phase < 500U);
    }
    if (state_machine.State() == SystemState::FAULT) {
        return ((now_ms / 100U) % 2U) == 0U;
    }
    return (now_ms % 1000U) < 100U;  // DISARMED: one conservative pulse per second.
}

void HealthTask(void*) {
    // This task is the diagnostics publisher.  Every 100 ms it derives health
    // from producer timestamps/flags, updates the status LED, and commits one
    // MaintenanceSnapshot for HTTP readers.
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        const std::uint32_t now = NowMs();
        if (IsMaintenance() && maintenance_timer.Expired(now, parameters.Get(0U).Value())) {
            // Maintenance is self-expiring so a forgotten bench session returns
            // to the more restrictive DISARMED state without operator input.
            const auto result = state_machine.Apply(StateRequest::ExitMaintenance);
            if (result) {
                maintenance_timer.Exit();
                led_test_until_ms.store(0U, std::memory_order_release);
                std::printf("notice: maintenance timeout expired; state=DISARMED\n");
                PrintPrompt();
            }
        }
        const auto max_age = parameters.Get(2U).Value();
        health.Update(HealthComponent::Core0,
                      (now - core0_last_ms.load(std::memory_order_acquire)) <= max_age
                          ? HealthState::Ok
                          : HealthState::Stale,
                      now);
        health.Update(HealthComponent::Core1,
                      (now - core1_last_ms.load(std::memory_order_acquire)) <= max_age
                          ? HealthState::Ok
                          : HealthState::Stale,
                      now);
        health.Update(HealthComponent::Cli, HealthState::Ok, now);
        const auto radio = LoadRcSnapshot();
        const std::uint32_t rc_timeout =
            parameters.Get(RamParameterRegistry::kRcTimeoutIndex).Value();
        const HealthState rc_state =
            radio.channels.validity == Validity::Valid
                ? (RcLinkLost(radio, NowUs()) ? HealthState::Stale : HealthState::Ok)
                : (now >= rc_timeout ? HealthState::Stale : HealthState::Initializing);
        health.Update(HealthComponent::Rc, rc_state, now);
        const auto battery_state = LoadBatterySnapshot();
        HealthState battery_health = HealthState::Initializing;
        if (battery_state.sequence != 0U) {
            if (BatteryAgeMs(battery_state, NowUs()) > 200U) {
                battery_health = HealthState::Stale;
            } else if (battery_state.value.fault != battery::Fault::None ||
                       battery_state.value.alarm == battery::Alarm::Critical) {
                battery_health = HealthState::Failed;
            } else if (battery_state.value.alarm == battery::Alarm::Warning) {
                battery_health = HealthState::Degraded;
            } else {
                battery_health = HealthState::Ok;
            }
        }
        health.Update(HealthComponent::Battery, battery_health, now);
        const auto barometer_state = LoadBarometerSnapshot();
        HealthState barometer_health = HealthState::NotPresent;
        switch (barometer_state.status.state) {
            case barometer::DeviceState::NotPresent:
                barometer_health = HealthState::NotPresent;
                break;
            case barometer::DeviceState::Initializing:
                barometer_health = HealthState::Initializing;
                break;
            case barometer::DeviceState::Ready:
                barometer_health = BarometerStale(barometer_state, NowUs())
                                       ? HealthState::Stale
                                       : HealthState::Ok;
                break;
            case barometer::DeviceState::Degraded:
                barometer_health = HealthState::Degraded;
                break;
            case barometer::DeviceState::Failed:
            case barometer::DeviceState::Unrecognized:
                barometer_health = HealthState::Failed;
                break;
        }
        health.Update(HealthComponent::Barometer, barometer_health, now);
        const auto gps_state = LoadGpsSnapshot();
        const std::uint32_t gps_stale_ms =
            parameters.Get(RamParameterRegistry::kGpsStaleIndex).Value();
        const std::uint32_t sentence_age_ms = GpsSentenceAgeMs(gps_state, NowUs());
        HealthState gps_health = HealthState::NotPresent;
        if (gps_state.status.last_sentence_us != 0U) {
            if (sentence_age_ms > gps_stale_ms) {
                gps_health = HealthState::Stale;
            } else if (GpsFixStale(gps_state, NowUs())) {
                // Current, checksum-valid NMEA proves the receiver is present;
                // no active fix is expected indoors and is not a hard failure.
                gps_health = HealthState::Degraded;
            } else {
                gps_health = HealthState::Ok;
            }
        }
        health.Update(HealthComponent::Gps, gps_health, now);
        const auto imu_state = LoadImuSnapshot();
        HealthState imu_health = HealthState::NotPresent;
        switch (imu_state.status.state) {
            case imu::DeviceState::NotPresent:
                imu_health = HealthState::NotPresent;
                break;
            case imu::DeviceState::Initializing:
                imu_health = HealthState::Initializing;
                break;
            case imu::DeviceState::Ready:
                if (imu_state.sample.sequence == 0U) {
                    imu_health = HealthState::Initializing;
                } else if (imu_state.sample.validity != Validity::Valid ||
                           ImuAgeUs(imu_state, NowUs()) >
                               imu_state.configuration.stale_us) {
                    imu_health = HealthState::Stale;
                } else {
                    imu_health = HealthState::Ok;
                }
                break;
            case imu::DeviceState::Degraded:
                imu_health = HealthState::Degraded;
                break;
            case imu::DeviceState::Failed:
            case imu::DeviceState::Unrecognized:
                imu_health = HealthState::Failed;
                break;
        }
        health.Update(HealthComponent::Imu, imu_health, now);
        HealthState magnetometer_health = HealthState::NotPresent;
        switch (imu_state.status.magnetometer_state) {
            case imu::MagnetometerState::NotPresent:
                magnetometer_health = HealthState::NotPresent;
                break;
            case imu::MagnetometerState::Ready:
                magnetometer_health = imu_state.counters.magnetometer_samples == 0U
                                           ? HealthState::Initializing
                                           : HealthState::Ok;
                break;
            case imu::MagnetometerState::Failed:
                magnetometer_health = HealthState::Failed;
                break;
        }
        health.Update(HealthComponent::Magnetometer, magnetometer_health, now);
        const bool slot_a = configuration_slot_a_valid.load(std::memory_order_acquire);
        const bool slot_b = configuration_slot_b_valid.load(std::memory_order_acquire);
        const HealthState configuration_state =
            !slot_a && !slot_b ? HealthState::Failed
                               : ((slot_a && slot_b &&
                                   !configuration_migration_pending.load(std::memory_order_acquire))
                                      ? HealthState::Ok
                                      : HealthState::Degraded);
        health.Update(HealthComponent::Configuration, configuration_state, now);
        // No valid slots is FAILED.  Exactly one valid slot, an old format, or
        // unknown IDs is DEGRADED.  Two current, understood slots is OK.
        const auto led_enabled = parameters.Get(3U);
        platform::SetStatusLed(led_enabled.Value() != 0U && LedOnForState(now));
        PublishMaintenanceSnapshot(now);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

void ConfigurationTask(void*) {
    // This task deliberately polls a tiny fixed queue instead of blocking on a
    // dynamically created object.  At most one command is executed per loop,
    // keeping command ordering obvious and providing a scheduling point between
    // potentially verbose CLI responses.
    while (true) {
        // Do not execute mutations in the serial-input task.  This separate
        // ownership point keeps state transitions ordered and makes adding
        // validation/audit counters straightforward.
        const auto command = command_queue.TryPop();
        if (command) {
            ProcessCommand(command.Value());
        }
        vTaskDelay(pdMS_TO_TICKS(20U));
    }
}

void CliTask(void*) {
    // The USB console accepts only printable ASCII plus newline/backspace into
    // a fixed 96-byte line.  Processing at most 32 received characters per loop
    // prevents a busy console from monopolizing Core 0.
    char line[kCliLineCapacity]{};
    std::size_t length{0U};
    while (true) {
        for (std::size_t received = 0U; received < 32U; ++received) {
            const int character = stdio_getchar_timeout_us(0U);
            if (character == PICO_ERROR_TIMEOUT) {
                break;
            }
            if (character == '\r' || character == '\n') {
                // Ignore empty CR/LF pairs.  Nonempty lines are NUL-terminated
                // before the in-place tokenizer sees them.
                if (length > 0U) {
                    line[length] = '\0';
                    std::printf("\n");
                    ProcessLine(line);
                    length = 0U;
                    PrintPrompt();
                }
            } else if (character == '\b' || character == 127) {
                if (length > 0U) {
                    --length;
                    std::printf("\b \b");
                }
            } else if (character >= 32 && character <= 126) {
                if (length + 1U < kCliLineCapacity) {
                    line[length++] = static_cast<char>(character);
                    std::putchar(character);
                } else {
                    // Reject the entire overlong line; never pass a truncated
                    // command to the parser because it could mean something else.
                    std::printf("\nerror: command line too long\n");
                    length = 0U;
                    PrintPrompt();
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20U));
    }
}

void HttpTask(void*) {
    // HttpServer receives behavior as a table of callbacks.  This keeps the
    // network implementation independent from these globals and makes the
    // application/network boundary explicit in one place.
    const web::HttpServerContext context{
        WifiRequested,      WifiPermitted,       UnsignedParameter, StringParameter,
        HttpWriteStatus,    HttpWriteHealth,     HttpWriteTasks,     HttpWriteRc,
        HttpWriteTelemetry, HttpWriteBattery,    HttpWriteBarometer, HttpWriteGps,
        HttpWriteImu,       HttpWriteEvents,     NetworkChanged,      HttpRequestTiming,
    };
    web::HttpServer::Run(context);
}

}  // namespace

bool Application::CreateTasks() {
    // Loading is read-only and happens before scheduling.  All erase/program
    // operations are later serialized through ConfigurationTask.
    InitializeConfigurationPersistence();
    // Priority rationale:
    //   15: DRDY-driven Core 1 flight loop
    //   14: heartbeat/watchdog supervisors
    //   13: latency-sensitive RC receive and SDK CYW43 worker
    //   12: lwIP TCP/IP task (created by the SDK)
    //   10: bounded 50 Hz barometer sampling and I2C recovery
    //    9: low-rate battery ADC sampling and UART1 GPS parsing
    //    8: health derivation/publication
    //    7: ordered mutations and configuration flash
    //    5: bounded HTTP service
    //    4: interactive CLI
    // These are all below the future flight-loop priority.  The last argument
    // pins each task to exactly one RP2350 core.  All application stacks/TCBs
    // were declared above, so their creation performs no heap allocation.
    flight_loop_handle = xTaskCreateStaticAffinitySet(
        FlightLoopTask, "FlightLoop", kFlightLoopStackWords, nullptr, 15U, flight_loop_stack,
        &flight_loop_tcb, kCore1Mask);
    core0_startup_handle =
        xTaskCreateStaticAffinitySet(Core0StartupTask, "Core0Startup", kStartupStackWords, nullptr,
                                     14U, core0_startup_stack, &core0_startup_tcb, kCore0Mask);
    watchdog_handle =
        xTaskCreateStaticAffinitySet(WatchdogTask, "Watchdog", kSupervisorStackWords, nullptr, 14U,
                                     watchdog_stack, &watchdog_tcb, kCore0Mask);
    health_handle = xTaskCreateStaticAffinitySet(HealthTask, "Health", kHealthStackWords, nullptr,
                                                 8U, health_stack, &health_tcb, kCore0Mask);
    configuration_handle = xTaskCreateStaticAffinitySet(
        ConfigurationTask, "Configuration", kConfigurationStackWords, nullptr, 7U,
        configuration_stack, &configuration_tcb, kCore0Mask);
    cli_handle = xTaskCreateStaticAffinitySet(CliTask, "Cli", kCliStackWords, nullptr, 4U,
                                              cli_stack, &cli_tcb, kCore0Mask);
    http_handle = xTaskCreateStaticAffinitySet(HttpTask, "Http", kHttpStackWords, nullptr, 5U,
                                               http_stack, &http_tcb, kCore0Mask);
    rc_input_handle =
        xTaskCreateStaticAffinitySet(RcInputTask, "RcInput", kRcInputStackWords, nullptr, 13U,
                                     rc_input_stack, &rc_input_tcb, kCore0Mask);
    battery_handle =
        xTaskCreateStaticAffinitySet(BatteryTask, "Battery", kBatteryStackWords, nullptr, 9U,
                                     battery_stack, &battery_tcb, kCore0Mask);
    barometer_handle = xTaskCreateStaticAffinitySet(
        BarometerTask, "Barometer", kBarometerStackWords, nullptr, 10U, barometer_stack,
        &barometer_tcb, kCore0Mask);
    gps_handle = xTaskCreateStaticAffinitySet(GpsTask, "Gps", kGpsStackWords, nullptr, 9U,
                                              gps_stack, &gps_tcb, kCore0Mask);

    // Do not start a partially supervised application.  main() panics if any
    // required handle is null, before vTaskStartScheduler() is called.
    return core0_startup_handle != nullptr && flight_loop_handle != nullptr &&
           watchdog_handle != nullptr && health_handle != nullptr &&
           configuration_handle != nullptr && cli_handle != nullptr && http_handle != nullptr &&
           rc_input_handle != nullptr && battery_handle != nullptr &&
           barometer_handle != nullptr && gps_handle != nullptr;
}

}  // namespace gasb::app

extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char* task_name) {
    // FreeRTOS calls this only when stack-overflow checking detects corruption.
    // Continuing would make every safety claim unreliable, so fail visibly.
    (void)task;
    panic("FreeRTOS stack overflow in %s", task_name == nullptr ? "unknown" : task_name);
}

extern "C" void vApplicationMallocFailedHook() {
    // Application tasks are static, but Pico SDK networking and flash-safe SMP
    // coordination use the fixed FreeRTOS heap.  Exhaustion is therefore fatal.
    panic("FreeRTOS fixed network heap exhausted");
}
