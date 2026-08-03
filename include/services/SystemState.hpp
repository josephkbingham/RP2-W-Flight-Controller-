#ifndef GASB_SERVICES_SYSTEM_STATE_HPP
#define GASB_SERVICES_SYSTEM_STATE_HPP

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
    [[nodiscard]] constexpr SystemState State() const noexcept { return state_; }
    [[nodiscard]] constexpr std::uint32_t Sequence() const noexcept { return sequence_; }

    Result<void> Apply(StateRequest request) noexcept {
        const SystemState next = NextState(request);
        if (next == state_) {
            return Result<void>::Failure(ErrorCode::RejectedState);
        }
        state_ = next;
        ++sequence_;
        return Result<void>::Success();
    }

  private:
    [[nodiscard]] constexpr SystemState NextState(StateRequest request) const noexcept {
        switch (request) {
            case StateRequest::BeginSelfTest:
                return state_ == SystemState::BOOT ? SystemState::SELF_TEST : state_;
            case StateRequest::SelfTestPassed:
                return state_ == SystemState::SELF_TEST ? SystemState::DISARMED : state_;
            case StateRequest::EnterMaintenance:
                return state_ == SystemState::DISARMED ? SystemState::MAINTENANCE : state_;
            case StateRequest::ExitMaintenance:
                return state_ == SystemState::MAINTENANCE ? SystemState::DISARMED : state_;
            case StateRequest::Disarm:
                return state_ == SystemState::ARMED || state_ == SystemState::ARMING_CHECK ||
                               state_ == SystemState::FAILSAFE
                           ? SystemState::DISARMED
                           : state_;
            case StateRequest::Fault:
                return SystemState::FAULT;
            case StateRequest::Arm:
                // Phase 2 has no validated receiver or actuator path, therefore arm is prohibited.
                return state_;
        }
        return state_;
    }

    SystemState state_{SystemState::BOOT};
    std::uint32_t sequence_{0U};
};

[[nodiscard]] constexpr const char* ToString(SystemState state) noexcept {
    switch (state) {
        case SystemState::BOOT: return "BOOT";
        case SystemState::SELF_TEST: return "SELF_TEST";
        case SystemState::DISARMED: return "DISARMED";
        case SystemState::MAINTENANCE: return "MAINTENANCE";
        case SystemState::ARMING_CHECK: return "ARMING_CHECK";
        case SystemState::ARMED: return "ARMED";
        case SystemState::FAILSAFE: return "FAILSAFE";
        case SystemState::FAULT: return "FAULT";
    }
    return "UNKNOWN";
}

}  // namespace gasb

#endif
