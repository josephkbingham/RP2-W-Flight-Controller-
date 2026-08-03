#ifndef GASB_SERVICES_HEALTH_REGISTRY_HPP
#define GASB_SERVICES_HEALTH_REGISTRY_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "utility/HealthState.hpp"

namespace gasb {

enum class HealthComponent : std::uint8_t { Board = 0, Core0, Core1, Cli, Watchdog, Output, Count };

struct HealthEntry final {
    HealthState state{HealthState::Initializing};
    std::uint32_t sequence{0U};
    std::uint32_t last_update_ms{0U};
    std::uint32_t fault_count{0U};
};

class HealthRegistry final {
  public:
    static constexpr std::size_t kCount = static_cast<std::size_t>(HealthComponent::Count);

    void Update(HealthComponent component, HealthState state, std::uint32_t now_ms) noexcept {
        auto& entry = entries_[static_cast<std::size_t>(component)];
        if ((state == HealthState::Failed || state == HealthState::Stale) &&
            entry.state != state && entry.fault_count != UINT32_MAX) {
            ++entry.fault_count;
        }
        entry.state = state;
        entry.last_update_ms = now_ms;
        ++entry.sequence;
    }

    [[nodiscard]] constexpr const HealthEntry& Get(HealthComponent component) const noexcept {
        return entries_[static_cast<std::size_t>(component)];
    }

  private:
    std::array<HealthEntry, kCount> entries_{};
};

[[nodiscard]] constexpr const char* ToString(HealthState state) noexcept {
    switch (state) {
        case HealthState::Initializing: return "INITIALIZING";
        case HealthState::Ok: return "OK";
        case HealthState::Degraded: return "DEGRADED";
        case HealthState::Failed: return "FAILED";
        case HealthState::Stale: return "STALE";
        case HealthState::NotPresent: return "NOT_PRESENT";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ToString(HealthComponent component) noexcept {
    switch (component) {
        case HealthComponent::Board: return "board";
        case HealthComponent::Core0: return "core0";
        case HealthComponent::Core1: return "core1";
        case HealthComponent::Cli: return "cli";
        case HealthComponent::Watchdog: return "watchdog";
        case HealthComponent::Output: return "output";
        case HealthComponent::Count: break;
    }
    return "unknown";
}

}  // namespace gasb

#endif
