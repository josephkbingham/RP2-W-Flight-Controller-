#include "app/Application.hpp"

#include <array>
#include <atomic>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "FreeRTOS.h"
#include "hardware/watchdog.h"
#include "pico/error.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/BuildInfo.hpp"
#include "board/BoardDefinition.hpp"
#include "network/NetworkDiagnostics.hpp"
#include "platform/BoardPlatform.hpp"
#include "services/HealthRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"
#include "services/WifiStatePolicy.hpp"
#include "web/HttpServer.hpp"
#include "web/JsonWriter.hpp"

namespace gasb::app {
namespace {

// FreeRTOS represents eligible cores as a bit mask.  Keeping these names
// avoids scattering magic values such as 0x1 and 0x2 through task creation.
constexpr UBaseType_t kCore0Mask = 1U << 0U;
constexpr UBaseType_t kCore1Mask = 1U << 1U;

// Static task stack sizes are in StackType_t words, not bytes.  They are
// deliberately visible together so the `tasks` CLI output can be used to
// review each high-water mark after a representative bench run.
constexpr configSTACK_DEPTH_TYPE kStartupStackWords = 1536U;
constexpr configSTACK_DEPTH_TYPE kSupervisorStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kHealthStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kCommandStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kCliStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kHttpStackWords = 2048U;
constexpr std::uint32_t kWatchdogTestDelayMs = 2000U;
constexpr std::size_t kCliLineCapacity = 96U;

// A heartbeat is read by the watchdog from the other core.  A non-lock-free
// atomic implementation could use a hidden lock, which is unacceptable in the
// liveness path and could deadlock if a core had stopped making progress.
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "Cross-core heartbeats must be lock-free");

struct TaskSlot final {
    const char* name;
    UBaseType_t expected_affinity;
    TaskHandle_t handle;
    std::atomic<std::int32_t>* observed_core;
};

struct PublishedTask final {
    const char* name{nullptr};
    std::uint32_t expected_mask{0U};
    std::uint32_t actual_mask{0U};
    std::int32_t observed_core{-1};
    std::uint32_t priority{0U};
    std::uint32_t stack_free_words{0U};
};

struct MaintenanceSnapshot final {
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
    std::array<HealthEntry, HealthRegistry::kCount> health_entries{};
    std::array<PublishedTask, 9U> tasks{};
    std::size_t task_count{0U};
};

// Cross-core shared state.  Atomics make each individual value safe to access
// concurrently; related values that must agree are copied as one protected
// MaintenanceSnapshot below.
std::atomic<std::uint32_t> core0_heartbeat{0U};
std::atomic<std::uint32_t> core1_heartbeat{0U};
std::atomic<std::uint32_t> core0_last_ms{0U};
std::atomic<std::uint32_t> core1_last_ms{0U};
std::atomic<std::int32_t> core0_observed{-1};
std::atomic<std::int32_t> core1_observed{-1};
std::atomic<bool> watchdog_enabled{false};
std::atomic<std::uint32_t> watchdog_test_at_ms{0U};
std::atomic<std::uint32_t> led_test_until_ms{0U};
std::atomic<bool> wifi_requested{false};
std::atomic<bool> wifi_active{false};
std::atomic<bool> wifi_healthy{false};
std::atomic<std::uint32_t> core0_max_gap_us{0U};
std::atomic<std::uint32_t> http_request_count{0U};
std::atomic<std::uint32_t> http_max_request_us{0U};
// HTTP and the CLI consume this published copy rather than walking mutable
// live state.  It is copied while a very short FreeRTOS critical section is
// held, so it must remain a small, trivially copyable diagnostic structure.
MaintenanceSnapshot maintenance_snapshot{};

// `xTaskCreateStaticAffinitySet()` does not allocate these objects.  They must
// have static lifetime because FreeRTOS uses them until the task is deleted
// (which this firmware never does).
StackType_t core0_startup_stack[kStartupStackWords]{};
StackType_t core1_service_stack[kSupervisorStackWords]{};
StackType_t watchdog_stack[kSupervisorStackWords]{};
StackType_t health_stack[kHealthStackWords]{};
StackType_t command_stack[kCommandStackWords]{};
StackType_t cli_stack[kCliStackWords]{};
StackType_t http_stack[kHttpStackWords]{};
StaticTask_t core0_startup_tcb{};
StaticTask_t core1_service_tcb{};
StaticTask_t watchdog_tcb{};
StaticTask_t health_tcb{};
StaticTask_t command_tcb{};
StaticTask_t cli_tcb{};
StaticTask_t http_tcb{};

TaskHandle_t core0_startup_handle{nullptr};
TaskHandle_t core1_service_handle{nullptr};
TaskHandle_t watchdog_handle{nullptr};
TaskHandle_t health_handle{nullptr};
TaskHandle_t command_handle{nullptr};
TaskHandle_t cli_handle{nullptr};
TaskHandle_t http_handle{nullptr};

SystemStateMachine state_machine{};
HealthRegistry health{};
RamParameterRegistry parameters{};
SystemCommandQueue<16U> command_queue{};
MaintenanceTimer maintenance_timer{};

[[nodiscard]] std::uint32_t NowMs() noexcept {
    return to_ms_since_boot(get_absolute_time());
}

[[nodiscard]] bool IsMaintenance() noexcept {
    return state_machine.State() == SystemState::MAINTENANCE;
}

void UpdateMaximum(std::atomic<std::uint32_t>& maximum, std::uint32_t value) noexcept {
    std::uint32_t observed = maximum.load(std::memory_order_relaxed);
    while (value > observed &&
           !maximum.compare_exchange_weak(observed, value, std::memory_order_relaxed)) {
    }
}

[[nodiscard]] std::size_t CollectTasks(
    std::array<PublishedTask, 9U>& output) noexcept {
    const TaskSlot tasks[] = {
        {"Core0Startup", kCore0Mask, core0_startup_handle, &core0_observed},
        {"Core1Service", kCore1Mask, core1_service_handle, &core1_observed},
        {"Watchdog", kCore0Mask, watchdog_handle, &core0_observed},
        {"Health", kCore0Mask, health_handle, &core0_observed},
        {"Command", kCore0Mask, command_handle, &core0_observed},
        {"Cli", kCore0Mask, cli_handle, &core0_observed},
        {"Http", kCore0Mask, http_handle, &core0_observed},
        {"Cyw43Worker", kCore0Mask, xTaskGetHandle("async_context_task"), &core0_observed},
        {"LwipTcpip", kCore0Mask, xTaskGetHandle("LwipTcpip"), &core0_observed},
    };
    std::size_t count = 0U;
    for (const auto& task : tasks) {
        if (task.handle == nullptr || count >= output.size()) continue;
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

[[nodiscard]] bool WriteStatusObject(web::JsonWriter& json,
                                     const MaintenanceSnapshot& snapshot) noexcept {
    return json.BeginObject() &&
           json.Key("state") && json.String(ToString(snapshot.state)) &&
           json.Key("state_sequence") && json.Unsigned(snapshot.state_sequence) &&
           json.Key("uptime_ms") && json.Unsigned(snapshot.timestamp_ms) &&
           json.Key("reset") && json.String(snapshot.reset_reason) &&
           json.Key("build") && json.String(snapshot.build) &&
           json.Key("wifi_active") && json.Boolean(snapshot.wifi_active) &&
           json.Key("wifi_healthy") && json.Boolean(snapshot.wifi_healthy) &&
           json.Key("outputs_safe") && json.Boolean(true) &&
           json.Key("core0_max_gap_us") && json.Unsigned(snapshot.core0_max_gap_us) &&
           json.Key("http_requests") && json.Unsigned(snapshot.http_requests) &&
           json.Key("http_max_request_us") && json.Unsigned(snapshot.http_max_request_us) &&
           json.EndObject();
}

[[nodiscard]] bool WriteHealthArray(web::JsonWriter& json,
                                    const MaintenanceSnapshot& snapshot) noexcept {
    if (!json.BeginArray()) return false;
    for (std::size_t index = 0U; index < HealthRegistry::kCount; ++index) {
        const auto component = static_cast<HealthComponent>(index);
        const auto& entry = snapshot.health_entries[index];
        if (!(json.BeginObject() &&
              json.Key("component") && json.String(ToString(component)) &&
              json.Key("state") && json.String(ToString(entry.state)) &&
              json.Key("sequence") && json.Unsigned(entry.sequence) &&
              json.Key("age_ms") &&
                  json.Unsigned(snapshot.timestamp_ms - entry.last_update_ms) &&
              json.Key("faults") && json.Unsigned(entry.fault_count) &&
              json.EndObject())) {
            return false;
        }
    }
    return json.EndArray();
}

[[nodiscard]] bool WriteTaskArray(web::JsonWriter& json,
                                  const MaintenanceSnapshot& snapshot) noexcept {
    if (!json.BeginArray()) return false;
    for (std::size_t index = 0U; index < snapshot.task_count; ++index) {
        const auto& task = snapshot.tasks[index];
        if (!(json.BeginObject() &&
              json.Key("name") && json.String(task.name) &&
              json.Key("expected_mask") && json.Unsigned(task.expected_mask) &&
              json.Key("actual_mask") && json.Unsigned(task.actual_mask) &&
              json.Key("core") && json.Signed(task.observed_core) &&
              json.Key("priority") && json.Unsigned(task.priority) &&
              json.Key("stack_free_words") && json.Unsigned(task.stack_free_words) &&
              json.EndObject())) {
            return false;
        }
    }
    return json.EndArray();
}

[[nodiscard]] bool HttpWriteStatus(web::JsonWriter& json) noexcept {
    return WriteStatusObject(json, LoadMaintenanceSnapshot());
}

[[nodiscard]] bool HttpWriteHealth(web::JsonWriter& json) noexcept {
    const auto snapshot = LoadMaintenanceSnapshot();
    return json.BeginObject() &&
           json.Key("timestamp_ms") && json.Unsigned(snapshot.timestamp_ms) &&
           json.Key("health") && WriteHealthArray(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool HttpWriteTasks(web::JsonWriter& json) noexcept {
    const auto snapshot = LoadMaintenanceSnapshot();
    return json.BeginObject() &&
           json.Key("timestamp_ms") && json.Unsigned(snapshot.timestamp_ms) &&
           json.Key("tasks") && WriteTaskArray(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool HttpWriteEvents(web::JsonWriter& json) noexcept {
    const auto snapshot = LoadMaintenanceSnapshot();
    return json.BeginObject() &&
           json.Key("status") && WriteStatusObject(json, snapshot) &&
           json.Key("health") && WriteHealthArray(json, snapshot) && json.EndObject();
}

[[nodiscard]] bool WifiRequested() noexcept {
    return wifi_requested.load(std::memory_order_acquire);
}

[[nodiscard]] bool WifiPermitted() noexcept {
    return WifiStatePolicy::Permitted(state_machine.State());
}

[[nodiscard]] std::uint32_t UnsignedParameter(std::size_t index) noexcept {
    const auto value = parameters.Get(index);
    return value ? value.Value() : 0U;
}

[[nodiscard]] bool StringParameter(std::size_t index, char* output,
                                   std::size_t capacity) noexcept {
    return parameters.CopyString(index, output, capacity).Ok();
}

void NetworkChanged(bool active, bool healthy_state) noexcept {
    wifi_active.store(active, std::memory_order_release);
    wifi_healthy.store(healthy_state, std::memory_order_release);
    const std::uint32_t now = NowMs();
    health.Update(HealthComponent::Wifi,
                  healthy_state ? (active ? HealthState::Ok : HealthState::NotPresent)
                                : HealthState::Failed,
                  now);
    health.Update(HealthComponent::Http,
                  healthy_state ? (active ? HealthState::Ok : HealthState::NotPresent)
                                : HealthState::Failed,
                  now);
}

void HttpRequestTiming(std::uint32_t duration_us) noexcept {
    http_request_count.fetch_add(1U, std::memory_order_relaxed);
    UpdateMaximum(http_max_request_us, duration_us);
}

void PrintPrompt() { std::printf("gasb> "); }

void PrintStatus() {
    std::printf("status: state=%s state_seq=%" PRIu32 " reset=%s build=%s\n",
                ToString(state_machine.State()), state_machine.Sequence(),
                platform::ToString(platform::CaptureResetReason()), BuildInfo::GitCommit());
    std::printf("safety: outputs=GPIO_LOW pwm=DISABLED esc=INHIBITED elevons=INHIBITED wifi=%s\n",
                wifi_active.load(std::memory_order_acquire) ? "ON_DISARMED_ONLY" : "OFF");
    std::printf("commands: queued=%zu overflow=%" PRIu32 " rejected=%" PRIu32 "\n",
                command_queue.Size(), command_queue.OverflowCount(), command_queue.RejectedCount());
    std::printf("maintenance: %s timeout_s=%" PRIu32 "\n",
                IsMaintenance() ? "ACTIVE" : "INACTIVE", parameters.Get(0U).Value());
    std::printf("network: requested=%s active=%s healthy=%s ip=192.168.4.1 clients_max=2\n",
                wifi_requested.load(std::memory_order_acquire) ? "YES" : "NO",
                wifi_active.load(std::memory_order_acquire) ? "YES" : "NO",
                wifi_healthy.load(std::memory_order_acquire) ? "YES" : "NO");
    std::printf("timing: core0_max_gap_us=%" PRIu32 " http_requests=%" PRIu32
                " http_max_request_us=%" PRIu32 " heap_free=%zu heap_min=%zu\n",
                core0_max_gap_us.load(std::memory_order_acquire),
                http_request_count.load(std::memory_order_acquire),
                http_max_request_us.load(std::memory_order_acquire),
                xPortGetFreeHeapSize(), xPortGetMinimumEverFreeHeapSize());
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
    std::array<PublishedTask, 9U> tasks{};
    const std::size_t count = CollectTasks(tasks);
    for (std::size_t index = 0U; index < count; ++index) {
        const auto& task = tasks[index];
        std::printf("task: %s expected_mask=0x%" PRIx32 " actual_mask=0x%" PRIx32
                    " observed_core=%" PRId32 " priority=%" PRIu32 " stack_free=%" PRIu32 "\n",
                    task.name, task.expected_mask, task.actual_mask, task.observed_core,
                    task.priority, task.stack_free_words);
    }
}

void PrintParameters() {
    for (std::size_t index = 0U; index < RamParameterRegistry::kCount; ++index) {
        const auto& definition = RamParameterRegistry::Definitions()[index];
        if (definition.type == ParameterType::SecretString) {
            std::printf("param: %s=<redacted> persistence=RAM_ONLY\n", definition.name);
        } else if (definition.type == ParameterType::String) {
            char value[RamParameterRegistry::kStringCapacity]{};
            const auto copied = parameters.CopyString(index, value, sizeof(value));
            if (copied) {
                std::printf("param: %s=%s persistence=RAM_ONLY\n", definition.name, value);
            }
        } else {
            const auto value = parameters.Get(index);
            std::printf("param: %s=%" PRIu32 " persistence=RAM_ONLY\n",
                        definition.name, value.Value());
        }
    }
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
    std::printf("commands: help, version, status, health, tasks, config list|get|set, maintenance on|off,\n");
    std::printf("          watchdog status|enable|disable|test, led test, wifi on|off|arm-test|diag, reboot\n");
    std::printf("Phase 3: HTTP is maintenance-only; outputs inhibited; config RAM-only; arm unavailable.\n");
}

void QueueMutation(SystemCommand command) {
    // The CLI parses human text, but it intentionally does not mutate global
    // state.  The Command task is the single consumer/owner of those changes.
    // See SystemCommandQueue for its current one-producer limitation.
    const auto result = command_queue.TryPush(command);
    if (!result) {
        std::printf("error: command queue full\n");
    }
}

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
            if (command.parameter_index >= RamParameterRegistry::kCount) {
                command_queue.RecordRejected();
                std::printf("rejected: unknown parameter\n");
                break;
            }
            const auto& definition =
                RamParameterRegistry::Definitions()[command.parameter_index];
            const bool is_string = definition.type == ParameterType::String ||
                                   definition.type == ParameterType::SecretString;
            const auto result = is_string
                                    ? parameters.SetString(command.parameter_index,
                                                           command.text.data(), IsMaintenance())
                                    : parameters.Set(command.parameter_index, command.value,
                                                     IsMaintenance());
            if (!result) {
                command_queue.RecordRejected();
                std::printf("rejected: parameter policy or value\n");
            } else if (definition.type == ParameterType::SecretString) {
                std::printf("ok: %s=<redacted> (RAM only)\n", definition.name);
            } else if (definition.type == ParameterType::String) {
                std::printf("ok: %s=%s (RAM only)\n", definition.name,
                            command.text.data());
            } else {
                std::printf("ok: %s=%" PRIu32 " (RAM only)\n",
                            definition.name, command.value);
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
            std::printf("ok: watchdog enabled timeout_ms=%" PRIu32 " debug_pause=ON\n", timeout.Value());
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
            wifi_requested.store(false, std::memory_order_release);
            std::printf("ok: simulated arm policy requested Wi-Fi shutdown; state remains %s and outputs remain inhibited\n",
                        ToString(state_machine.State()));
            break;
        case SystemCommandKind::Reboot:
            std::printf("ok: reboot requested\n");
            stdio_flush();
            platform::RequestReboot(100U);
            break;
    }
}

[[nodiscard]] bool ParseUnsigned(const char* text, std::uint32_t* output) {
    char* end{nullptr};
    const unsigned long value = std::strtoul(text, &end, 10);
    if (text == end || *end != '\0' || value > UINT32_MAX) {
        return false;
    }
    *output = static_cast<std::uint32_t>(value);
    return true;
}

[[nodiscard]] char* NextToken(char** cursor) {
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
        } else if (operation != nullptr && std::strcmp(operation, "get") == 0 && name != nullptr) {
            const int index = FindParameter(name);
            if (index < 0) {
                std::printf("error: unknown parameter\n");
            } else {
                const auto& definition =
                    RamParameterRegistry::Definitions()[static_cast<std::size_t>(index)];
                if (definition.type == ParameterType::SecretString) {
                    std::printf("param: %s=<redacted> persistence=RAM_ONLY\n", name);
                } else if (definition.type == ParameterType::String) {
                    char value[RamParameterRegistry::kStringCapacity]{};
                    const auto copied = parameters.CopyString(
                        static_cast<std::size_t>(index), value, sizeof(value));
                    std::printf("param: %s=%s persistence=RAM_ONLY\n", name,
                                copied ? value : "<error>");
                } else {
                    const auto value = parameters.Get(static_cast<std::size_t>(index));
                    std::printf("param: %s=%" PRIu32 " persistence=RAM_ONLY\n",
                                name, value.Value());
                }
            }
        } else if (operation != nullptr && std::strcmp(operation, "set") == 0 && name != nullptr) {
            const char* text_value = NextToken(&save);
            std::uint32_t value{0U};
            const int index = FindParameter(name);
            if (index < 0 || text_value == nullptr) {
                std::printf("usage: config set <parameter> <value>\n");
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
                        std::memcpy(mutation.text.data(), text_value,
                                    std::strlen(text_value) + 1U);
                        QueueMutation(mutation);
                    }
                } else if (!ParseUnsigned(text_value, &value)) {
                    std::printf("error: numeric parameter requires an unsigned value\n");
                } else {
                    mutation.value = value;
                    QueueMutation(mutation);
                }
            }
        } else {
            std::printf("usage: config list | config get <parameter> | config set <parameter> <value>\n");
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

void Core1ServiceTask(void*) {
    // This is intentionally a minimal Core 1 placeholder.  It demonstrates
    // affinity and lets the watchdog prove that both cores are scheduled,
    // without introducing network, console, allocation, or blocking work on
    // the future deterministic flight-control core.
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        core1_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
        core1_heartbeat.fetch_add(1U, std::memory_order_relaxed);
        core1_last_ms.store(NowMs(), std::memory_order_release);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(50U));
    }
}

void Core0StartupTask(void*) {
    BuildInfo::Print();
    std::printf("gasb_one: phase=3 board=pico2_w platform=rp2350-arm-s reset=%s\n",
                platform::ToString(platform::CaptureResetReason()));
    std::printf("safety: GP2 GP4 GP5 GP7 SIO-low; PWM disabled; no external actuator power permitted\n");
    const auto begin_self_test = state_machine.Apply(StateRequest::BeginSelfTest);
    const auto self_test = state_machine.Apply(StateRequest::SelfTestPassed);
    if (!begin_self_test || !self_test) {
        panic("Phase 3 self-test state transition failed");
    }
    health.Update(HealthComponent::Board, HealthState::Ok, NowMs());
    health.Update(HealthComponent::Output, HealthState::Ok, NowMs());
    wifi_requested.store(parameters.Get(4U).Value() != 0U, std::memory_order_release);
    std::printf("phase3: self-test passed; state=DISARMED; AP startup=%s; type help\n",
                wifi_requested.load(std::memory_order_acquire) ? "REQUESTED" : "DISABLED");
    PrintPrompt();

    // vTaskDelayUntil schedules from a stable time base.  Unlike vTaskDelay,
    // the loop's own execution time does not accumulate into its 100 ms rate.
    TickType_t last_wake = xTaskGetTickCount();
    std::uint32_t previous_us = static_cast<std::uint32_t>(time_us_64());
    while (true) {
        const std::uint32_t now_us = static_cast<std::uint32_t>(time_us_64());
        UpdateMaximum(core0_max_gap_us, now_us - previous_us);
        previous_us = now_us;
        core0_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()), std::memory_order_release);
        core0_heartbeat.fetch_add(1U, std::memory_order_relaxed);
        core0_last_ms.store(NowMs(), std::memory_order_release);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

void WatchdogTask(void*) {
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
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        const std::uint32_t now = NowMs();
        if (IsMaintenance() && maintenance_timer.Expired(now, parameters.Get(0U).Value())) {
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
                          ? HealthState::Ok : HealthState::Stale,
                      now);
        health.Update(HealthComponent::Core1,
                      (now - core1_last_ms.load(std::memory_order_acquire)) <= max_age
                          ? HealthState::Ok : HealthState::Stale,
                      now);
        health.Update(HealthComponent::Cli, HealthState::Ok, now);
        const auto led_enabled = parameters.Get(3U);
        platform::SetStatusLed(led_enabled.Value() != 0U && LedOnForState(now));
        PublishMaintenanceSnapshot(now);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

void CommandTask(void*) {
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
    char line[kCliLineCapacity]{};
    std::size_t length{0U};
    while (true) {
        for (std::size_t received = 0U; received < 32U; ++received) {
            const int character = stdio_getchar_timeout_us(0U);
            if (character == PICO_ERROR_TIMEOUT) {
                break;
            }
            if (character == '\r' || character == '\n') {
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
    const web::HttpServerContext context{
        WifiRequested,
        WifiPermitted,
        UnsignedParameter,
        StringParameter,
        HttpWriteStatus,
        HttpWriteHealth,
        HttpWriteTasks,
        HttpWriteEvents,
        NetworkChanged,
        HttpRequestTiming,
    };
    web::HttpServer::Run(context);
}

}  // namespace

bool Application::CreateTasks() {
    // Priority 14 is intentionally below the future flight-loop priority but
    // above services.  The last argument pins each task to exactly one RP2350
    // core.  All stacks/TCBs were declared above, so task creation is static.
    core1_service_handle = xTaskCreateStaticAffinitySet(
        Core1ServiceTask, "Core1Service", kSupervisorStackWords, nullptr, 14U,
        core1_service_stack, &core1_service_tcb, kCore1Mask);
    core0_startup_handle = xTaskCreateStaticAffinitySet(
        Core0StartupTask, "Core0Startup", kStartupStackWords, nullptr, 14U,
        core0_startup_stack, &core0_startup_tcb, kCore0Mask);
    watchdog_handle = xTaskCreateStaticAffinitySet(
        WatchdogTask, "Watchdog", kSupervisorStackWords, nullptr, 14U,
        watchdog_stack, &watchdog_tcb, kCore0Mask);
    health_handle = xTaskCreateStaticAffinitySet(
        HealthTask, "Health", kHealthStackWords, nullptr, 8U,
        health_stack, &health_tcb, kCore0Mask);
    command_handle = xTaskCreateStaticAffinitySet(
        CommandTask, "Command", kCommandStackWords, nullptr, 7U,
        command_stack, &command_tcb, kCore0Mask);
    cli_handle = xTaskCreateStaticAffinitySet(
        CliTask, "Cli", kCliStackWords, nullptr, 4U,
        cli_stack, &cli_tcb, kCore0Mask);
    http_handle = xTaskCreateStaticAffinitySet(
        HttpTask, "Http", kHttpStackWords, nullptr, 5U,
        http_stack, &http_tcb, kCore0Mask);

    return core0_startup_handle != nullptr && core1_service_handle != nullptr &&
           watchdog_handle != nullptr && health_handle != nullptr && command_handle != nullptr &&
           cli_handle != nullptr && http_handle != nullptr;
}

}  // namespace gasb::app

extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char* task_name) {
    (void)task;
    panic("FreeRTOS stack overflow in %s", task_name == nullptr ? "unknown" : task_name);
}

extern "C" void vApplicationMallocFailedHook() {
    panic("FreeRTOS fixed network heap exhausted");
}
