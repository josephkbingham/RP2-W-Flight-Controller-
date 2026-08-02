#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "utility/HealthState.hpp"
#include "utility/Result.hpp"
#include "utility/Snapshot.hpp"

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
