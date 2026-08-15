#include "platform/PicoBatteryMonitor.hpp"

#include <cstdint>

#include "hardware/adc.h"

#include "board/BoardDefinition.hpp"

namespace gasb::platform {

void PicoBatteryMonitor::Initialize() noexcept {
    adc_init();
    adc_gpio_init(board::kBatteryAdcPin);
    adc_select_input(2U);  // GP28 is ADC2 on RP2350.
}

battery::Reading PicoBatteryMonitor::Sample(
    const battery::Configuration& configuration) noexcept {
    std::uint32_t sum = 0U;
    for (std::uint32_t sample = 0U; sample < battery::kOversampleCount; ++sample) {
        sum += adc_read();
    }
    const auto averaged = static_cast<std::uint16_t>(
        (sum + battery::kOversampleCount / 2U) / battery::kOversampleCount);
    return estimator_.Update(averaged, configuration);
}

}  // namespace gasb::platform
