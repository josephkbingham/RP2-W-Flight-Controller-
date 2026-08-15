#include <cstdio>

#include "FreeRTOS.h"
#include "pico/stdlib.h"
#include "task.h"

#include "app/Application.hpp"
#include "platform/BoardPlatform.hpp"

int main() {
    // This runs before the scheduler, so no task can race with the safe GPIO
    // setup.  The function leaves all actuator pins as ordinary outputs held
    // low; it does not enable any PWM peripheral.
    gasb::platform::InitializeSafePins();
    stdio_init_all();

    // Each task has application-owned static storage.  A false return means a
    // task control block could not be initialized, which is unsafe to recover
    // from because the watchdog and health model would be incomplete.
    if (!gasb::app::Application::CreateTasks()) {
        panic("Failed to create static GASB ONE Phase 10 tasks");
    }

    // This normally never returns.  From this point FreeRTOS chooses which
    // ready task executes; code below is therefore an unexpected fatal path.
    vTaskStartScheduler();
    panic("FreeRTOS scheduler returned unexpectedly");
}
