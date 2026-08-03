#include <cstdio>

#include "FreeRTOS.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/Application.hpp"
#include "platform/BoardPlatform.hpp"

int main() {
    gasb::platform::InitializeSafePins();
    stdio_init_all();

    if (!gasb::app::Application::CreateTasks()) {
        panic("Failed to create static GASB ONE Phase 1 tasks");
    }

    vTaskStartScheduler();
    panic("FreeRTOS scheduler returned unexpectedly");
}
