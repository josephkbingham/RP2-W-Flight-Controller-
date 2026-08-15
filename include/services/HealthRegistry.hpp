#ifndef GASB_SERVICES_HEALTH_REGISTRY_HPP
#define GASB_SERVICES_HEALTH_REGISTRY_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "utility/HealthState.hpp"

namespace gasb {

enum class HealthComponent : std::uint8_t {
    Board = 0,
    Core0,
    Core1,
    Cli,
    Watchdog,
    Output,
    Wifi,
    Http,
    Rc,
    Battery,
    Barometer,
    Gps,
    Imu,
    Magnetometer,
    Configuration,
    Count,
};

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
        const auto previous = static_cast<HealthState>(entry.state.load(std::memory_order_relaxed));
        if ((state == HealthState::Failed || state == HealthState::Stale) && previous != state &&
            entry.fault_count.load(std::memory_order_relaxed) != UINT32_MAX) {
            entry.fault_count.fetch_add(1U, std::memory_order_relaxed);
        }
        entry.last_update_ms.store(now_ms, std::memory_order_relaxed);
        entry.sequence.fetch_add(1U, std::memory_order_relaxed);
        // State is written last with release ordering.  A reader that observes
        // it with acquire ordering also sees the preceding sequence/time data.
        entry.state.store(static_cast<std::uint8_t>(state), std::memory_order_release);
    }

    [[nodiscard]] HealthEntry Get(HealthComponent component) const noexcept {
        const auto& entry = entries_[static_cast<std::size_t>(component)];
        HealthEntry result{};
        // Read the release-published state first.  The remaining values are a
        // useful diagnostic snapshot; they may advance again immediately after
        // this function returns, which is normal in an RTOS.
        result.state = static_cast<HealthState>(entry.state.load(std::memory_order_acquire));
        result.sequence = entry.sequence.load(std::memory_order_relaxed);
        result.last_update_ms = entry.last_update_ms.load(std::memory_order_relaxed);
        result.fault_count = entry.fault_count.load(std::memory_order_relaxed);
        return result;
    }

private:
    struct AtomicHealthEntry final {
        std::atomic<std::uint8_t> state{static_cast<std::uint8_t>(HealthState::Initializing)};
        std::atomic<std::uint32_t> sequence{0U};
        std::atomic<std::uint32_t> last_update_ms{0U};
        std::atomic<std::uint32_t> fault_count{0U};
    };
    std::array<AtomicHealthEntry, kCount> entries_{};
};

[[nodiscard]] constexpr const char* ToString(HealthState state) noexcept {
    switch (state) {
        case HealthState::Initializing:
            return "INITIALIZING";
        case HealthState::Ok:
            return "OK";
        case HealthState::Degraded:
            return "DEGRADED";
        case HealthState::Failed:
            return "FAILED";
        case HealthState::Stale:
            return "STALE";
        case HealthState::NotPresent:
            return "NOT_PRESENT";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ToString(HealthComponent component) noexcept {
    switch (component) {
        case HealthComponent::Board:
            return "board";
        case HealthComponent::Core0:
            return "core0";
        case HealthComponent::Core1:
            return "core1";
        case HealthComponent::Cli:
            return "cli";
        case HealthComponent::Watchdog:
            return "watchdog";
        case HealthComponent::Output:
            return "output";
        case HealthComponent::Wifi:
            return "wifi";
        case HealthComponent::Http:
            return "http";
        case HealthComponent::Rc:
            return "rc";
        case HealthComponent::Battery:
            return "battery";
        case HealthComponent::Barometer:
            return "barometer";
        case HealthComponent::Gps:
            return "gps";
        case HealthComponent::Imu:
            return "imu";
        case HealthComponent::Magnetometer:
            return "magnetometer";
        case HealthComponent::Configuration:
            return "configuration";
        case HealthComponent::Count:
            break;
    }
    return "unknown";
}

}  // namespace gasb

#endif
