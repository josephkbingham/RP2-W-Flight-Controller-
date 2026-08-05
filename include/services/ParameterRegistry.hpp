#ifndef GASB_SERVICES_PARAMETER_REGISTRY_HPP
#define GASB_SERVICES_PARAMETER_REGISTRY_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb {

enum class ParameterType : std::uint8_t { Unsigned = 0, Boolean, String, SecretString };

struct ParameterDefinition final {
    const char* name;
    ParameterType type;
    std::uint32_t default_value;
    std::uint32_t minimum;
    std::uint32_t maximum;
    bool maintenance_only;
    const char* default_text;
    std::uint8_t maximum_length;
};

class RamParameterRegistry final {
  public:
    static constexpr std::size_t kCount = 10U;
    static constexpr std::size_t kStringCapacity = 64U;

    RamParameterRegistry() noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            values_[index].store(Definitions()[index].default_value, std::memory_order_relaxed);
            const char* text = Definitions()[index].default_text;
            for (std::size_t character = 0U; character < kStringCapacity; ++character) {
                const char value = text != nullptr ? text[character] : '\0';
                strings_[index][character].store(value, std::memory_order_relaxed);
                if (value == '\0') break;
            }
        }
    }

    [[nodiscard]] static constexpr const std::array<ParameterDefinition, kCount>& Definitions() noexcept {
        return kDefinitions;
    }

    [[nodiscard]] Result<std::uint32_t> Get(std::size_t index) const noexcept {
        if (index >= kCount) {
            return Result<std::uint32_t>::Failure(ErrorCode::InvalidConfiguration);
        }
        if (Definitions()[index].type == ParameterType::String ||
            Definitions()[index].type == ParameterType::SecretString) {
            return Result<std::uint32_t>::Failure(ErrorCode::InvalidConfiguration);
        }
        return Result<std::uint32_t>::Success(values_[index].load(std::memory_order_acquire));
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
        if (definition.type == ParameterType::String ||
            definition.type == ParameterType::SecretString) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        values_[index].store(value, std::memory_order_release);
        return Result<void>::Success();
    }

    Result<void> SetString(std::size_t index, const char* value, bool in_maintenance) noexcept {
        if (index >= kCount || value == nullptr ||
            (Definitions()[index].maintenance_only && !in_maintenance)) {
            return Result<void>::Failure(ErrorCode::RejectedState);
        }
        const auto& definition = Definitions()[index];
        if (definition.type != ParameterType::String &&
            definition.type != ParameterType::SecretString) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        const std::size_t length = std::strlen(value);
        if (length < definition.minimum || length > definition.maximum_length ||
            length >= kStringCapacity) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        for (std::size_t character = 0U; character < length; ++character) {
            const unsigned char code = static_cast<unsigned char>(value[character]);
            if (code < 0x21U || code > 0x7eU) {
                return Result<void>::Failure(ErrorCode::InvalidConfiguration);
            }
        }
        for (std::size_t character = 0U; character <= length; ++character) {
            strings_[index][character].store(value[character], std::memory_order_release);
        }
        return Result<void>::Success();
    }

    Result<void> CopyString(std::size_t index, char* output, std::size_t capacity) const noexcept {
        if (index >= kCount || output == nullptr || capacity == 0U ||
            (Definitions()[index].type != ParameterType::String &&
             Definitions()[index].type != ParameterType::SecretString)) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        for (std::size_t character = 0U; character < capacity; ++character) {
            const char value = strings_[index][character].load(std::memory_order_acquire);
            output[character] = value;
            if (value == '\0') return Result<void>::Success();
        }
        output[capacity - 1U] = '\0';
        return Result<void>::Failure(ErrorCode::CapacityExhausted);
    }

  private:
    inline static constexpr std::array<ParameterDefinition, kCount> kDefinitions{{
        {"system.maintenance_timeout_s", ParameterType::Unsigned, 900U, 30U, 3600U, false, nullptr, 0U},
        {"watchdog.timeout_ms", ParameterType::Unsigned, 1000U, 250U, 2000U, true, nullptr, 0U},
        {"watchdog.core0_heartbeat_max_ms", ParameterType::Unsigned, 500U, 50U, 1000U, true, nullptr, 0U},
        {"led.enabled", ParameterType::Boolean, 1U, 0U, 1U, false, nullptr, 0U},
        {"wifi.ap_enabled", ParameterType::Boolean, 1U, 0U, 1U, false, nullptr, 0U},
        {"wifi.ap_channel", ParameterType::Unsigned, 6U, 1U, 11U, true, nullptr, 0U},
        {"http.sse_hz", ParameterType::Unsigned, 5U, 1U, 5U, false, nullptr, 0U},
        {"http.request_timeout_ms", ParameterType::Unsigned, 2000U, 250U, 5000U, false, nullptr, 0U},
        {"wifi.ap_ssid_suffix", ParameterType::String, 0U, 1U, 0U, true, "SETUP", 16U},
        {"wifi.ap_password", ParameterType::SecretString, 0U, 8U, 0U, true,
         "gasb-one-setup", 63U},
    }};
    std::array<std::atomic<std::uint32_t>, kCount> values_{};
    std::array<std::array<std::atomic<char>, kStringCapacity>, kCount> strings_{};
};

}  // namespace gasb

#endif
