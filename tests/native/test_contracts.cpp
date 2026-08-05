#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "utility/HealthState.hpp"
#include "utility/Result.hpp"
#include "utility/Snapshot.hpp"
#include "board/BoardDefinition.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"
#include "services/WifiStatePolicy.hpp"
#include "web/HttpRequest.hpp"
#include "web/JsonWriter.hpp"
#include "web/RouteTable.hpp"
#include "web/WebAssets.hpp"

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
    REQUIRE_FALSE(parameters.SetString(9U, "new-wifi-secret", false));
    REQUIRE(parameters.SetString(9U, "new-wifi-secret", true));
    char secret[gasb::RamParameterRegistry::kStringCapacity]{};
    REQUIRE(parameters.CopyString(9U, secret, sizeof(secret)));
    REQUIRE(std::string(secret) == "new-wifi-secret");
    REQUIRE_FALSE(parameters.Get(9U));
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

TEST_CASE("Bounded JSON writer escapes content and formats numeric values") {
    char buffer[160]{};
    gasb::web::JsonWriter json(buffer, sizeof(buffer));
    REQUIRE(json.BeginObject());
    REQUIRE(json.Key("message"));
    REQUIRE(json.String("quote=\" line\n"));
    REQUIRE(json.Key("unsigned"));
    REQUIRE(json.Unsigned(4'294'967'295ULL));
    REQUIRE(json.Key("signed"));
    REQUIRE(json.Signed(-42));
    REQUIRE(json.Key("ok"));
    REQUIRE(json.Boolean(true));
    REQUIRE(json.EndObject());
    REQUIRE(json.Ok());
    REQUIRE(std::string(buffer) ==
            R"({"message":"quote=\" line\n","unsigned":4294967295,"signed":-42,"ok":true})");
}

TEST_CASE("Bounded JSON writer reports exhaustion instead of truncating") {
    char buffer[12]{};
    gasb::web::JsonWriter json(buffer, sizeof(buffer));
    REQUIRE(json.BeginObject());
    REQUIRE(json.Key("value"));
    REQUIRE_FALSE(json.String("too long"));
    REQUIRE_FALSE(json.Healthy());
    REQUIRE_FALSE(json.Ok());
}

TEST_CASE("HTTP parser accepts a bounded request without web authentication") {
    constexpr char request[] =
        "GET /api/v1/status HTTP/1.1\r\n"
        "Host: 192.168.4.1\r\n"
        "\r\n";
    const auto result = gasb::web::HttpRequestParser::Parse(request, sizeof(request) - 1U);
    REQUIRE(result);
    REQUIRE(result.request.method == gasb::web::HttpMethod::Get);
    REQUIRE(std::string(result.request.path.data()) == "/api/v1/status");
}

TEST_CASE("HTTP parser rejects malformed, unsafe, and unsupported requests") {
    constexpr char missing_terminator[] = "GET / HTTP/1.1\r\nHost: local\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                missing_terminator, sizeof(missing_terminator) - 1U).error ==
            gasb::web::HttpParseError::Incomplete);

    constexpr char unsupported[] = "TRACE / HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                unsupported, sizeof(unsupported) - 1U).error ==
            gasb::web::HttpParseError::UnsupportedMethod);

    constexpr char traversal[] = "GET /../config HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                traversal, sizeof(traversal) - 1U).error ==
            gasb::web::HttpParseError::InvalidPath);

    std::array<char, gasb::web::HttpRequestParser::kRequestCapacity> oversized{};
    oversized.fill('x');
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                oversized.data(), oversized.size()).error ==
            gasb::web::HttpParseError::TooLarge);

    std::array<char, 220U> long_line{};
    const char prefix[] = "GET /";
    std::memcpy(long_line.data(), prefix, sizeof(prefix) - 1U);
    long_line.fill('a');
    std::memcpy(long_line.data(), prefix, sizeof(prefix) - 1U);
    constexpr char suffix[] = " HTTP/1.1\r\n\r\n";
    std::memcpy(long_line.data() + long_line.size() - sizeof(suffix), suffix, sizeof(suffix));
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                long_line.data(), long_line.size() - 1U).error ==
            gasb::web::HttpParseError::TooLarge);

    constexpr char encoded_traversal[] = "GET /%2e%2e/config HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(
                encoded_traversal, sizeof(encoded_traversal) - 1U).error ==
            gasb::web::HttpParseError::InvalidPath);
}

TEST_CASE("HTTP route table keeps all current endpoints read-only") {
    REQUIRE(gasb::web::RouteTable::SafetyInvariantHolds());
    for (const auto& route : gasb::web::RouteTable::Definitions()) {
        REQUIRE_FALSE(route.mutating);
    }
}

TEST_CASE("Dashboard loads its initial task snapshot before occupying an SSE slot") {
    const auto& script = gasb::web::JavaScriptAsset();
    const std::string javascript(script.data, script.size);

    REQUIRE(javascript.find("if(!r.ok)throw Error(r.status)") != std::string::npos);
    REQUIRE(javascript.find("function start(){tasks().then(()=>{connect();") !=
            std::string::npos);
    REQUIRE(javascript.find(".catch(()=>setTimeout(start,1500))") != std::string::npos);
}

TEST_CASE("Armed transition requests Wi-Fi shutdown before it can complete") {
    gasb::WifiStatePolicy policy{};
    REQUIRE(policy.RequestEnable(gasb::SystemState::DISARMED));
    policy.ConfirmActive(true);
    REQUIRE_FALSE(policy.PrepareTransition(gasb::SystemState::ARMED));
    REQUIRE(policy.ShutdownRequested());
    REQUIRE_FALSE(policy.Requested());
    policy.ConfirmActive(false);
    REQUIRE(policy.PrepareTransition(gasb::SystemState::ARMED));
    REQUIRE_FALSE(policy.RequestEnable(gasb::SystemState::ARMED));
}
