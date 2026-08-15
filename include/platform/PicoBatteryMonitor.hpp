#ifndef GASB_PLATFORM_PICO_BATTERY_MONITOR_HPP
#define GASB_PLATFORM_PICO_BATTERY_MONITOR_HPP

#include "battery/BatteryMonitor.hpp"

namespace gasb::platform {

class PicoBatteryMonitor final : public battery::IBatteryMonitor {
  public:
    void Initialize() noexcept override;
    [[nodiscard]] battery::Reading Sample(
        const battery::Configuration& configuration) noexcept override;

  private:
    battery::Estimator estimator_{};
};

}  // namespace gasb::platform

#endif
