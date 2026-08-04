#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "utility/HealthState.hpp"
#include "utility/Result.hpp"
#include "utility/Snapshot.hpp"
#include "board/BoardDefinition.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"

TEST_CASE("Result carries either a value or an explicit error") {
    const auto success = gasb::Result<std::uint32_t>::Success(42U);
    REQUIRE(success.Ok());
    REQUIRE(success.Error() == gasb::ErrorCode::None);
    REQUIRE(success.Value() == 42U);

    const auto failure =
        gasb::Result<std::uint32_t>::Failure(gasb::ErrorCode::InvalidConfiguration);
    REQUIRE_FALSE(failure.Ok());
    REQUIRE(failure.Error() == gasb::ErrorCode::InvalidConfiguration);
}

TEST_CASE("Board definition locks the actuator PWM relationships at compile time") {
    REQUIRE(gasb::board::AreUnique());
    REQUIRE(gasb::board::PwmSliceForPin(gasb::board::kEscPwmPin) !=
            gasb::board::PwmSliceForPin(gasb::board::kLeftElevonPin));
    REQUIRE(gasb::board::PwmSliceForPin(gasb::board::kLeftElevonPin) ==
            gasb::board::PwmSliceForPin(gasb::board::kRightElevonPin));
}

TEST_CASE("Phase 2 only permits the disarmed maintenance state transition") {
    gasb::SystemStateMachine machine{};
    REQUIRE(machine.Apply(gasb::StateRequest::BeginSelfTest));
    REQUIRE(machine.Apply(gasb::StateRequest::SelfTestPassed));
    REQUIRE(machine.State() == gasb::SystemState::DISARMED);
    REQUIRE(machine.Apply(gasb::StateRequest::EnterMaintenance));
    REQUIRE(machine.State() == gasb::SystemState::MAINTENANCE);
    REQUIRE_FALSE(machine.Apply(gasb::StateRequest::Arm));
    REQUIRE(machine.State() == gasb::SystemState::MAINTENANCE);
    REQUIRE(machine.Apply(gasb::StateRequest::ExitMaintenance));
    REQUIRE(machine.State() == gasb::SystemState::DISARMED);
}

TEST_CASE("RAM parameters are bounded and maintenance-gated") {
    gasb::RamParameterRegistry parameters{};
    REQUIRE_FALSE(parameters.Set(1U, 1500U, false));
    REQUIRE(parameters.Set(1U, 1500U, true));
    REQUIRE(parameters.Get(1U).Value() == 1500U);
    REQUIRE_FALSE(parameters.Set(1U, 9000U, true));
}

TEST_CASE("Fixed system command queue counts overflow and supports FIFO") {
    gasb::SystemCommandQueue<2U> queue{};
    REQUIRE(queue.TryPush({gasb::SystemCommandKind::EnterMaintenance, 0U, 0U}));
    REQUIRE(queue.TryPush({gasb::SystemCommandKind::ExitMaintenance, 0U, 0U}));
    REQUIRE_FALSE(queue.TryPush({gasb::SystemCommandKind::Reboot, 0U, 0U}));
    REQUIRE(queue.OverflowCount() == 1U);
    REQUIRE(queue.TryPop().Value().kind == gasb::SystemCommandKind::EnterMaintenance);
    REQUIRE(queue.TryPop().Value().kind == gasb::SystemCommandKind::ExitMaintenance);
    REQUIRE_FALSE(queue.TryPop());
}

TEST_CASE("Maintenance timer expires safely and handles a wrapping millisecond counter") {
    gasb::MaintenanceTimer timer{};
    REQUIRE_FALSE(timer.Expired(50U, 30U));
    timer.Enter(1'000U);
    REQUIRE_FALSE(timer.Expired(30'999U, 30U));
    REQUIRE(timer.Expired(31'000U, 30U));
    timer.Exit();
    REQUIRE_FALSE(timer.Expired(31'000U, 30U));

    timer.Enter(0xFFFF'FFF0U);
    REQUIRE(timer.Expired(29'984U, 30U));
}

TEST_CASE("Snapshot metadata is explicit and unit independent") {
    gasb::Snapshot<float> voltage{};
    voltage.value = 11.4F;
    voltage.timestamp_us = 1'234'567U;
    voltage.sequence = 7U;
    voltage.validity = gasb::Validity::Valid;

    REQUIRE(voltage.value == 11.4F);
    REQUIRE(voltage.timestamp_us == 1'234'567U);
    REQUIRE(voltage.sequence == 7U);
    REQUIRE(voltage.validity == gasb::Validity::Valid);
    REQUIRE(gasb::HealthState::NotPresent != gasb::HealthState::Failed);
}
