#ifndef GASB_SERVICES_MAINTENANCE_TIMER_HPP
#define GASB_SERVICES_MAINTENANCE_TIMER_HPP

#include <cstdint>

namespace gasb {

class MaintenanceTimer final {
  public:
    void Enter(std::uint32_t now_ms) noexcept {
        entered_at_ms_ = now_ms;
        active_ = true;
    }

    void Exit() noexcept { active_ = false; }

    [[nodiscard]] bool Expired(std::uint32_t now_ms, std::uint32_t timeout_seconds) const noexcept {
        constexpr std::uint32_t kMillisecondsPerSecond = 1000U;
        return active_ && (now_ms - entered_at_ms_) >= timeout_seconds * kMillisecondsPerSecond;
    }

    [[nodiscard]] constexpr bool Active() const noexcept { return active_; }

  private:
    std::uint32_t entered_at_ms_{0U};
    bool active_{false};
};

}  // namespace gasb

#endif
