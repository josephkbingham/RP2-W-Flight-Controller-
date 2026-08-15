#ifndef GASB_SERVICES_SYSTEM_STATE_HPP
#define GASB_SERVICES_SYSTEM_STATE_HPP

#include <atomic>
#include <cstdint>

#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb {

enum class SystemState : std::uint8_t {
    BOOT = 0,
    SELF_TEST,
    DISARMED,
    MAINTENANCE,
    ARMING_CHECK,
    ARMED,
    FAILSAFE,
    FAULT,
};

enum class FlightMode : std::uint8_t { MANUAL = 0, RATE_ASSIST, ATTITUDE_ASSIST };
enum class FailsafeReason : std::uint8_t { NONE = 0, RC_LOSS, SENSOR_FAILURE, WATCHDOG, OPERATOR };
enum class AuthoritySource : std::uint8_t { PILOT = 0, FLIGHT_CONTROLLER, FAILSAFE };

enum class StateRequest : std::uint8_t {
    BeginSelfTest,
    SelfTestPassed,
    EnterMaintenance,
    ExitMaintenance,
    Arm,
    Disarm,
    Fault,
};

class SystemStateMachine final {
public:
    [[nodiscard]] SystemState State() const noexcept {
        return static_cast<SystemState>(state_.load(std::memory_order_acquire));
    }
    [[nodiscard]] std::uint32_t Sequence() const noexcept {
        return sequence_.load(std::memory_order_acquire);
    }

    Result<void> Apply(StateRequest request) noexcept {
        const SystemState current = State();
        const SystemState next = NextState(current, request);
        if (next == current) {
            return Result<void>::Failure(ErrorCode::RejectedState);
        }
        state_.store(static_cast<std::uint8_t>(next), std::memory_order_release);
        sequence_.fetch_add(1U, std::memory_order_release);
        return Result<void>::Success();
    }

private:
    [[nodiscard]] static constexpr SystemState NextState(SystemState state,
                                                         StateRequest request) noexcept {
        switch (request) {
            case StateRequest::BeginSelfTest:
                return state == SystemState::BOOT ? SystemState::SELF_TEST : state;
            case StateRequest::SelfTestPassed:
                return state == SystemState::SELF_TEST ? SystemState::DISARMED : state;
            case StateRequest::EnterMaintenance:
                return state == SystemState::DISARMED ? SystemState::MAINTENANCE : state;
            case StateRequest::ExitMaintenance:
                return state == SystemState::MAINTENANCE ? SystemState::DISARMED : state;
            case StateRequest::Disarm:
                return state == SystemState::ARMED || state == SystemState::ARMING_CHECK ||
                               state == SystemState::FAILSAFE
                           ? SystemState::DISARMED
                           : state;
            case StateRequest::Fault:
                return SystemState::FAULT;
            case StateRequest::Arm:
                // Phase 10 acquires the IMU but still has no validated actuator path;
                // therefore arm remains prohibited.
                return state;
        }
        return state;
    }

    std::atomic<std::uint8_t> state_{static_cast<std::uint8_t>(SystemState::BOOT)};
    std::atomic<std::uint32_t> sequence_{0U};
};

[[nodiscard]] constexpr const char* ToString(SystemState state) noexcept {
    switch (state) {
        case SystemState::BOOT:
            return "BOOT";
        case SystemState::SELF_TEST:
            return "SELF_TEST";
        case SystemState::DISARMED:
            return "DISARMED";
        case SystemState::MAINTENANCE:
            return "MAINTENANCE";
        case SystemState::ARMING_CHECK:
            return "ARMING_CHECK";
        case SystemState::ARMED:
            return "ARMED";
        case SystemState::FAILSAFE:
            return "FAILSAFE";
        case SystemState::FAULT:
            return "FAULT";
    }
    return "UNKNOWN";
}

}  // namespace gasb

#endif
