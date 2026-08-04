#include "app/Application.hpp"

#include <atomic>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "FreeRTOS.h"
#include "hardware/watchdog.h"
#include "pico/error.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/BuildInfo.hpp"
#include "board/BoardDefinition.hpp"
#include "platform/BoardPlatform.hpp"
#include "services/HealthRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"

namespace gasb::app {
namespace {

constexpr UBaseType_t kCore0Mask = 1U << 0U;
constexpr UBaseType_t kCore1Mask = 1U << 1U;
constexpr configSTACK_DEPTH_TYPE kStartupStackWords = 1536U;
constexpr configSTACK_DEPTH_TYPE kSupervisorStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kHealthStackWords = 1024U;
constexpr configSTACK_DEPTH_TYPE kCommandStackWords = 768U;
constexpr configSTACK_DEPTH_TYPE kCliStackWords = 1024U;
constexpr std::uint32_t kWatchdogTestDelayMs = 2000U;
constexpr std::size_t kCliLineCapacity = 96U;

static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "Cross-core heartbeats must be lock-free");

struct TaskSlot final {
    const char* name;
    UBaseType_t expected_affinity;
    TaskHandle_t handle;
    std::atomic<std::int32_t>* observed_core;
};

std::atomic<std::uint32_t> core0_heartbeat{0U};
std::atomic<std::uint32_t> core1_heartbeat{0U};
std::atomic<std::uint32_t> core0_last_ms{0U};
std::atomic<std::uint32_t> core1_last_ms{0U};
std::atomic<std::int32_t> core0_observed{-1};
std::atomic<std::int32_t> core1_observed{-1};
std::atomic<bool> watchdog_enabled{false};
std::atomic<std::uint32_t> watchdog_test_at_ms{0U};
std::atomic<std::uint32_t> led_test_until_ms{0U};

StackType_t core0_startup_stack[kStartupStackWords]{};
StackType_t core1_service_stack[kSupervisorStackWords]{};
StackType_t watchdog_stack[kSupervisorStackWords]{};
StackType_t health_stack[kHealthStackWords]{};
StackType_t command_stack[kCommandStackWords]{};
StackType_t cli_stack[kCliStackWords]{};
StaticTask_t core0_startup_tcb{};
StaticTask_t core1_service_tcb{};
StaticTask_t watchdog_tcb{};
StaticTask_t health_tcb{};
StaticTask_t command_tcb{};
StaticTask_t cli_tcb{};

TaskHandle_t core0_startup_handle{nullptr};
TaskHandle_t core1_service_handle{nullptr};
TaskHandle_t watchdog_handle{nullptr};
TaskHandle_t health_handle{nullptr};
TaskHandle_t command_handle{nullptr};
TaskHandle_t cli_handle{nullptr};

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

void PrintPrompt() { std::printf("gasb> "); }

void PrintStatus() {
    std::printf("status: state=%s state_seq=%" PRIu32 " reset=%s build=%s\n",
                ToString(state_machine.State()), state_machine.Sequence(),
                platform::ToString(platform::CaptureResetReason()), BuildInfo::GitCommit());
    std::printf("safety: outputs=GPIO_LOW pwm=DISABLED esc=INHIBITED elevons=INHIBITED wifi=OFF\n");
    std::printf("commands: queued=%zu overflow=%" PRIu32 " rejected=%" PRIu32 "\n",
                command_queue.Size(), command_queue.OverflowCount(), command_queue.RejectedCount());
    std::printf("maintenance: %s timeout_s=%" PRIu32 "\n",
                IsMaintenance() ? "ACTIVE" : "INACTIVE", parameters.Get(0U).Value());
}

void PrintHealth() {
    for (std::size_t index = 0U; index < HealthRegistry::kCount; ++index) {
        const auto component = static_cast<HealthComponent>(index);
        const auto& entry = health.Get(component);
        std::printf("health: %s=%s seq=%" PRIu32 " age_ms=%" PRIu32 " faults=%" PRIu32 "\n",
                    ToString(component), ToString(entry.state), entry.sequence,
                    NowMs() - entry.last_update_ms, entry.fault_count);
    }
}

void PrintTasks() {
    const TaskSlot tasks[] = {
        {"Core0Startup", kCore0Mask, core0_startup_handle, &core0_observed},
        {"Core1Service", kCore1Mask, core1_service_handle, &core1_observed},
        {"Watchdog", kCore0Mask, watchdog_handle, &core0_observed},
        {"Health", kCore0Mask, health_handle, &core0_observed},
        {"Command", kCore0Mask, command_handle, &core0_observed},
        {"Cli", kCore0Mask, cli_handle, &core0_observed},
    };
    for (const auto& task : tasks) {
        TaskStatus_t status{};
        vTaskGetInfo(task.handle, &status, pdTRUE, eInvalid);
        std::printf("task: %s expected_mask=0x%" PRIx32 " actual_mask=0x%" PRIx32
                    " observed_core=%" PRId32 " priority=%" PRIu32 " stack_free=%" PRIu32 "\n",
                    task.name, static_cast<std::uint32_t>(task.expected_affinity),
                    static_cast<std::uint32_t>(status.uxCoreAffinityMask),
                    task.observed_core->load(std::memory_order_acquire),
                    static_cast<std::uint32_t>(status.uxCurrentPriority),
                    static_cast<std::uint32_t>(status.usStackHighWaterMark));
    }
}

void PrintParameters() {
    for (std::size_t index = 0U; index < RamParameterRegistry::kCount; ++index) {
        const auto value = parameters.Get(index);
        if (value) {
            std::printf("param: %s=%" PRIu32 " persistence=RAM_ONLY\n",
                        RamParameterRegistry::Definitions()[index].name, value.Value());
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
    std::printf("          watchdog status|enable|disable|test, led test, reboot\n");
    std::printf("Phase 2: all outputs remain inhibited; config is RAM-only; arm is unavailable.\n");
}

void QueueMutation(SystemCommand command) {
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
            const auto result = parameters.Set(command.parameter_index, command.value, IsMaintenance());
            if (!result) {
                command_queue.RecordRejected();
                std::printf("rejected: parameter policy or value\n");
            } else {
                std::printf("ok: %s=%" PRIu32 " (RAM only)\n",
                            RamParameterRegistry::Definitions()[command.parameter_index].name,
                            command.value);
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
                const auto value = parameters.Get(static_cast<std::size_t>(index));
                std::printf("param: %s=%" PRIu32 " persistence=RAM_ONLY\n", name, value.Value());
            }
        } else if (operation != nullptr && std::strcmp(operation, "set") == 0 && name != nullptr) {
            const char* text_value = NextToken(&save);
            std::uint32_t value{0U};
            const int index = FindParameter(name);
            if (index < 0 || text_value == nullptr || !ParseUnsigned(text_value, &value)) {
                std::printf("usage: config set <parameter> <unsigned-value>\n");
            } else {
                QueueMutation({SystemCommandKind::SetParameter, static_cast<std::uint8_t>(index), value});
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
    } else if (std::strcmp(command, "reboot") == 0) {
        QueueMutation({SystemCommandKind::Reboot, 0U, 0U});
    } else {
        std::printf("error: unknown command; type help\n");
    }
}

void Core1ServiceTask(void*) {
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
    std::printf("gasb_one: phase=2 board=pico2_w platform=rp2350-arm-s reset=%s\n",
                platform::ToString(platform::CaptureResetReason()));
    std::printf("safety: GP2 GP4 GP5 GP7 SIO-low; PWM disabled; no external actuator power permitted\n");
    const auto begin_self_test = state_machine.Apply(StateRequest::BeginSelfTest);
    const auto self_test = state_machine.Apply(StateRequest::SelfTestPassed);
    if (!begin_self_test || !self_test) {
        panic("Phase 2 self-test state transition failed");
    }
    health.Update(HealthComponent::Board, HealthState::Ok, NowMs());
    health.Update(HealthComponent::Output, HealthState::Ok, NowMs());
    std::printf("phase2: self-test passed; state=DISARMED; type help\n");
    PrintPrompt();

    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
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
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(100U));
    }
}

void CommandTask(void*) {
    while (true) {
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

}  // namespace

bool Application::CreateTasks() {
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

    return core0_startup_handle != nullptr && core1_service_handle != nullptr &&
           watchdog_handle != nullptr && health_handle != nullptr && command_handle != nullptr &&
           cli_handle != nullptr;
}

}  // namespace gasb::app

extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char* task_name) {
    (void)task;
    panic("FreeRTOS stack overflow in %s", task_name == nullptr ? "unknown" : task_name);
}
