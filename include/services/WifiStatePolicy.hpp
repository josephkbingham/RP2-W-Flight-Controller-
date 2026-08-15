#ifndef GASB_SERVICES_WIFI_STATE_POLICY_HPP
#define GASB_SERVICES_WIFI_STATE_POLICY_HPP

#include "services/SystemState.hpp"

namespace gasb {

class WifiStatePolicy final {
  public:
    [[nodiscard]] bool RequestEnable(SystemState state) noexcept {
        if (!Permitted(state)) return false;
        requested_ = true;
        return true;
    }

    void RequestDisable() noexcept { requested_ = false; }
    void ConfirmActive(bool active) noexcept { active_ = active; }

    [[nodiscard]] bool PrepareTransition(SystemState target) noexcept {
        if (target != SystemState::ARMED) return true;
        requested_ = false;
        shutdown_requested_ = active_;
        return !active_;
    }

    [[nodiscard]] bool Requested() const noexcept { return requested_; }
    [[nodiscard]] bool Active() const noexcept { return active_; }
    [[nodiscard]] bool ShutdownRequested() const noexcept { return shutdown_requested_; }
    [[nodiscard]] static constexpr bool Permitted(SystemState state) noexcept {
        return state == SystemState::DISARMED || state == SystemState::MAINTENANCE;
    }

  private:
    bool requested_{false};
    bool active_{false};
    bool shutdown_requested_{false};
};

}  // namespace gasb

#endif
