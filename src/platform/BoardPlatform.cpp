#include "platform/BoardPlatform.hpp"

#include "hardware/gpio.h"
#include "hardware/regs/powman.h"
#include "hardware/structs/powman.h"
#include "hardware/watchdog.h"

#include "board/BoardDefinition.hpp"

namespace gasb::platform {

void InitializeSafePins() noexcept {
    // Phase 2 deliberately leaves all actuator PWM slices disabled.  Driving
    // these pins as SIO low establishes a known inactive level before any
    // future output driver may claim them.
    constexpr std::uint8_t kActuatorPins[] = {
        board::kEscPwmPin,
        board::kLeftElevonPin,
        board::kRightElevonPin,
        board::kSpareActuatorPin,
    };
    for (const auto pin : kActuatorPins) {
        gpio_init(pin);
        gpio_put(pin, false);
        gpio_set_dir(pin, GPIO_OUT);
    }

    gpio_init(board::kStatusLedPin);
    gpio_put(board::kStatusLedPin, false);
    gpio_set_dir(board::kStatusLedPin, GPIO_OUT);
}

ResetReason CaptureResetReason() noexcept {
    const std::uint32_t reason = powman_hw->chip_reset;
    if (watchdog_enable_caused_reboot() ||
        (reason & POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_RSM_BITS) != 0U) {
        return ResetReason::WatchdogTimeout;
    }
    if ((reason & POWMAN_CHIP_RESET_HAD_BOR_BITS) != 0U) {
        return ResetReason::Brownout;
    }
    if ((reason & POWMAN_CHIP_RESET_HAD_POR_BITS) != 0U) {
        return ResetReason::PowerOn;
    }
    if ((reason & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) != 0U) {
        return ResetReason::External;
    }
    if ((reason & (POWMAN_CHIP_RESET_HAD_HZD_SYS_RESET_REQ_BITS |
                   POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS)) != 0U) {
        return ResetReason::Debug;
    }
    return ResetReason::Other;
}

const char* ToString(ResetReason reason) noexcept {
    switch (reason) {
        case ResetReason::PowerOn: return "POWER_ON";
        case ResetReason::Brownout: return "BROWNOUT";
        case ResetReason::External: return "EXTERNAL_RESET";
        case ResetReason::Debug: return "DEBUG_RESET";
        case ResetReason::WatchdogTimeout: return "WATCHDOG_TIMEOUT";
        case ResetReason::Other: return "OTHER_RESET";
    }
    return "UNKNOWN";
}

void SetStatusLed(bool on) noexcept { gpio_put(board::kStatusLedPin, on); }

void RequestReboot(std::uint32_t delay_ms) noexcept { watchdog_reboot(0U, 0U, delay_ms); }

}  // namespace gasb::platform
