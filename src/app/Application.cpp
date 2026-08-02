#include "app/Application.hpp"

#include <atomic>
#include <cinttypes>
#include <cstdint>
#include <cstdio>

#include "FreeRTOS.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/BuildInfo.hpp"

namespace gasb::app {
namespace {

constexpr UBaseType_t kCore0Mask = 1U << 0U;
constexpr UBaseType_t kCore1Mask = 1U << 1U;
constexpr UBaseType_t kHeartbeatPriority = 5U;
constexpr configSTACK_DEPTH_TYPE kHeartbeatStackWords = 512U;

static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "Cross-core heartbeat counters must be lock-free");

std::atomic<std::uint32_t> core0_count{0};
std::atomic<std::uint32_t> core1_count{0};
std::atomic<std::int32_t> core0_observed{-1};
std::atomic<std::int32_t> core1_observed{-1};

StackType_t core0_stack[kHeartbeatStackWords]{};
StackType_t core1_stack[kHeartbeatStackWords]{};
StaticTask_t core0_task_buffer{};
StaticTask_t core1_task_buffer{};
TaskHandle_t core0_task_handle{nullptr};
TaskHandle_t core1_task_handle{nullptr};

void Core1HeartbeatTask(void*) {
    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        core1_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                             std::memory_order_release);
        core1_count.fetch_add(1U, std::memory_order_relaxed);
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(250U));
    }
}

void Core0HeartbeatTask(void*) {
    BuildInfo::Print();

    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        core0_observed.store(static_cast<std::int32_t>(portGET_CORE_ID()),
                             std::memory_order_release);
        const std::uint32_t current_core0 =
            core0_count.fetch_add(1U, std::memory_order_relaxed) + 1U;
        const std::uint32_t current_core1 = core1_count.load(std::memory_order_acquire);

        std::printf("heartbeat: core0 expected=0 actual=%" PRId32 " seq=%" PRIu32
                    " stack_free=%" PRIu32
                    " | core1 expected=1 actual=%" PRId32 " seq=%" PRIu32
                    " stack_free=%" PRIu32 "\n",
                    core0_observed.load(std::memory_order_acquire), current_core0,
                    static_cast<std::uint32_t>(
                        uxTaskGetStackHighWaterMark(core0_task_handle)),
                    core1_observed.load(std::memory_order_acquire), current_core1,
                    static_cast<std::uint32_t>(
                        uxTaskGetStackHighWaterMark(core1_task_handle)));

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000U));
    }
}

}  // namespace

bool Application::CreateTasks() {
    core1_task_handle = xTaskCreateStaticAffinitySet(
        Core1HeartbeatTask, "Heartbeat1", kHeartbeatStackWords, nullptr,
        kHeartbeatPriority, core1_stack, &core1_task_buffer, kCore1Mask);
    core0_task_handle = xTaskCreateStaticAffinitySet(
        Core0HeartbeatTask, "Heartbeat0", kHeartbeatStackWords, nullptr,
        kHeartbeatPriority, core0_stack, &core0_task_buffer, kCore0Mask);

    return core0_task_handle != nullptr && core1_task_handle != nullptr;
}

}  // namespace gasb::app

extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char* task_name) {
    (void)task;
    panic("FreeRTOS stack overflow in %s", task_name == nullptr ? "unknown" : task_name);
}
