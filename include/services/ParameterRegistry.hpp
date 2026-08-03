#ifndef GASB_SERVICES_PARAMETER_REGISTRY_HPP
#define GASB_SERVICES_PARAMETER_REGISTRY_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb {

enum class ParameterType : std::uint8_t { Unsigned = 0, Boolean };

struct ParameterDefinition final {
    const char* name;
    ParameterType type;
    std::uint32_t default_value;
    std::uint32_t minimum;
    std::uint32_t maximum;
    bool maintenance_only;
};

class RamParameterRegistry final {
  public:
    static constexpr std::size_t kCount = 4U;

    RamParameterRegistry() noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            values_[index] = Definitions()[index].default_value;
        }
    }

    [[nodiscard]] static constexpr const std::array<ParameterDefinition, kCount>& Definitions() noexcept {
        return kDefinitions;
    }

    [[nodiscard]] Result<std::uint32_t> Get(std::size_t index) const noexcept {
        if (index >= kCount) {
            return Result<std::uint32_t>::Failure(ErrorCode::InvalidConfiguration);
        }
        return Result<std::uint32_t>::Success(values_[index]);
    }

    Result<void> Set(std::size_t index, std::uint32_t value, bool in_maintenance) noexcept {
        if (index >= kCount || (Definitions()[index].maintenance_only && !in_maintenance)) {
            return Result<void>::Failure(ErrorCode::RejectedState);
        }
        const auto& definition = Definitions()[index];
        if (value < definition.minimum || value > definition.maximum ||
            (definition.type == ParameterType::Boolean && value > 1U)) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        values_[index] = value;
        return Result<void>::Success();
    }

  private:
    inline static constexpr std::array<ParameterDefinition, kCount> kDefinitions{{
        {"system.maintenance_timeout_s", ParameterType::Unsigned, 900U, 30U, 3600U, false},
        {"watchdog.timeout_ms", ParameterType::Unsigned, 1000U, 250U, 2000U, true},
        {"watchdog.core0_heartbeat_max_ms", ParameterType::Unsigned, 500U, 50U, 1000U, true},
        {"led.enabled", ParameterType::Boolean, 1U, 0U, 1U, false},
    }};
    std::array<std::uint32_t, kCount> values_{};
};

}  // namespace gasb

#endif
