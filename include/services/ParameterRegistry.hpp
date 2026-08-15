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

enum class ParameterType : std::uint8_t {
    Unsigned = 0,
    Boolean,
    String,
    SecretString,
    FixedMilli,
};

struct ParameterDefinition final {
    std::uint16_t id;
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
    static constexpr std::size_t kCount = 44U;
    static constexpr std::size_t kStringCapacity = 64U;
    static constexpr std::size_t kRcTimeoutIndex = 10U;
    static constexpr std::size_t kRcMapRollIndex = 11U;
    static constexpr std::size_t kRcMapPitchIndex = 12U;
    static constexpr std::size_t kRcMapThrottleIndex = 13U;
    static constexpr std::size_t kRcMapYawIndex = 14U;
    static constexpr std::size_t kRcMapArmIndex = 15U;
    static constexpr std::size_t kRcMapModeIndex = 16U;
    static constexpr std::size_t kRcArmHighIndex = 17U;
    static constexpr std::size_t kRcArmLowIndex = 18U;
    static constexpr std::size_t kRcModeLowIndex = 19U;
    static constexpr std::size_t kRcModeHighIndex = 20U;
    static constexpr std::size_t kAcknowledgeDefaultConfigIndex = 21U;
    static constexpr std::size_t kBatteryScaleIndex = 22U;
    static constexpr std::size_t kBatteryCellCountIndex = 23U;
    static constexpr std::size_t kBatteryWarningIndex = 24U;
    static constexpr std::size_t kBatteryCriticalIndex = 25U;
    static constexpr std::size_t kBatteryHysteresisIndex = 26U;
    static constexpr std::size_t kBatteryFilterIndex = 27U;
    static constexpr std::size_t kGpsBaudIndex = 28U;
    static constexpr std::size_t kGpsStaleIndex = 29U;
    static constexpr std::size_t kBarometerOdrIndex = 30U;
    static constexpr std::size_t kBarometerIirIndex = 31U;
    static constexpr std::size_t kBarometerStaleIndex = 32U;
    static constexpr std::size_t kBarometerPressureOversamplingIndex = 33U;
    static constexpr std::size_t kBarometerTemperatureOversamplingIndex = 34U;
    static constexpr std::size_t kTelemetryBatteryHzIndex = 35U;
    static constexpr std::size_t kTelemetryGpsHzIndex = 36U;
    static constexpr std::size_t kTelemetryFlightModeHzIndex = 37U;
    static constexpr std::size_t kTelemetryAttitudeHzIndex = 38U;
    static constexpr std::size_t kImuSampleRateIndex = 39U;
    static constexpr std::size_t kImuGyroRangeIndex = 40U;
    static constexpr std::size_t kImuAccelRangeIndex = 41U;
    static constexpr std::size_t kImuDlpfIndex = 42U;
    static constexpr std::size_t kImuStaleUsIndex = 43U;

    struct Image final {
        std::array<std::uint32_t, kCount> values{};
        std::array<std::array<char, kStringCapacity>, kCount> strings{};
    };

    RamParameterRegistry() noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            values_[index].store(Definitions()[index].default_value, std::memory_order_relaxed);
            const char* text = Definitions()[index].default_text;
            for (std::size_t character = 0U; character < kStringCapacity; ++character) {
                const char value = text != nullptr ? text[character] : '\0';
                strings_[index][character].store(value, std::memory_order_relaxed);
                if (value == '\0')
                    break;
            }
        }
    }

    [[nodiscard]] static constexpr const std::array<ParameterDefinition, kCount>&
    Definitions() noexcept {
        return kDefinitions;
    }

    static void LoadDefaultImage(Image& image) noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            image.values[index] = Definitions()[index].default_value;
            image.strings[index].fill('\0');
            const char* text = Definitions()[index].default_text;
            if (text != nullptr) {
                const std::size_t length = std::strlen(text);
                std::memcpy(image.strings[index].data(), text, length + 1U);
            }
        }
    }

    [[nodiscard]] static Image DefaultImage() noexcept {
        Image image{};
        LoadDefaultImage(image);
        return image;
    }

    void Capture(Image& image) const noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            image.values[index] = values_[index].load(std::memory_order_acquire);
            image.strings[index].fill('\0');
            for (std::size_t character = 0U; character < kStringCapacity; ++character) {
                const char value = strings_[index][character].load(std::memory_order_acquire);
                image.strings[index][character] = value;
                if (value == '\0')
                    break;
            }
        }
    }

    [[nodiscard]] Image Capture() const noexcept {
        Image image{};
        Capture(image);
        return image;
    }

    [[nodiscard]] static bool ValidateImage(const Image& image) noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            const auto& definition = Definitions()[index];
            if (definition.type == ParameterType::String ||
                definition.type == ParameterType::SecretString) {
                const char* text = image.strings[index].data();
                std::size_t length = 0U;
                while (length < kStringCapacity && text[length] != '\0') ++length;
                if (length == kStringCapacity || length < definition.minimum ||
                    length > definition.maximum_length) {
                    return false;
                }
                for (std::size_t character = 0U; character < length; ++character) {
                    const auto code = static_cast<unsigned char>(text[character]);
                    if (code < 0x21U || code > 0x7eU)
                        return false;
                }
            } else {
                const std::uint32_t value = image.values[index];
                if (value < definition.minimum || value > definition.maximum ||
                    (definition.type == ParameterType::Boolean && value > 1U)) {
                    return false;
                }
            }
        }
        for (std::size_t index = kRcMapRollIndex; index <= kRcMapModeIndex; ++index) {
            for (std::size_t other = index + 1U; other <= kRcMapModeIndex; ++other) {
                if (image.values[index] == image.values[other])
                    return false;
            }
        }
        return image.values[kRcArmLowIndex] < image.values[kRcArmHighIndex] &&
               image.values[kRcModeLowIndex] < image.values[kRcModeHighIndex] &&
               image.values[kBatteryCriticalIndex] < image.values[kBatteryWarningIndex] &&
               ValidBarometerOdr(image.values[kBarometerOdrIndex]) &&
               ValidBarometerIir(image.values[kBarometerIirIndex]) &&
               ValidBarometerOversampling(
                   image.values[kBarometerPressureOversamplingIndex]) &&
               ValidBarometerOversampling(
                   image.values[kBarometerTemperatureOversamplingIndex]) &&
               ValidBarometerTiming(
                   image.values[kBarometerOdrIndex],
                   image.values[kBarometerPressureOversamplingIndex],
                   image.values[kBarometerTemperatureOversamplingIndex]) &&
               ValidImuSampleRate(image.values[kImuSampleRateIndex]) &&
               ValidImuGyroRange(image.values[kImuGyroRangeIndex]) &&
               ValidImuAccelRange(image.values[kImuAccelRangeIndex]) &&
               ValidImuDlpf(image.values[kImuDlpfIndex]);
    }

    [[nodiscard]] bool Apply(const Image& image) noexcept {
        if (!ValidateImage(image))
            return false;
        for (std::size_t index = 0U; index < kCount; ++index) {
            const auto type = Definitions()[index].type;
            if (type == ParameterType::String || type == ParameterType::SecretString) {
                for (std::size_t character = 0U; character < kStringCapacity; ++character) {
                    const char value = image.strings[index][character];
                    strings_[index][character].store(value, std::memory_order_release);
                    if (value == '\0')
                        break;
                }
            } else {
                values_[index].store(image.values[index], std::memory_order_release);
            }
        }
        return true;
    }

    [[nodiscard]] static int FindById(std::uint16_t id) noexcept {
        for (std::size_t index = 0U; index < kCount; ++index) {
            if (Definitions()[index].id == id)
                return static_cast<int>(index);
        }
        return -1;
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
        if (index >= kRcMapRollIndex && index <= kRcMapModeIndex) {
            for (std::size_t map_index = kRcMapRollIndex; map_index <= kRcMapModeIndex;
                 ++map_index) {
                if (map_index != index &&
                    values_[map_index].load(std::memory_order_acquire) == value) {
                    return Result<void>::Failure(ErrorCode::InvalidConfiguration);
                }
            }
        }
        if ((index == kRcArmHighIndex &&
             value <= values_[kRcArmLowIndex].load(std::memory_order_acquire)) ||
            (index == kRcArmLowIndex &&
             value >= values_[kRcArmHighIndex].load(std::memory_order_acquire)) ||
            (index == kRcModeHighIndex &&
             value <= values_[kRcModeLowIndex].load(std::memory_order_acquire)) ||
            (index == kRcModeLowIndex &&
             value >= values_[kRcModeHighIndex].load(std::memory_order_acquire))) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        if ((index == kBatteryCriticalIndex &&
             value >= values_[kBatteryWarningIndex].load(std::memory_order_acquire)) ||
            (index == kBatteryWarningIndex &&
             value <= values_[kBatteryCriticalIndex].load(std::memory_order_acquire))) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        if ((index == kBarometerOdrIndex && !ValidBarometerOdr(value)) ||
            (index == kBarometerIirIndex && !ValidBarometerIir(value)) ||
            ((index == kBarometerPressureOversamplingIndex ||
              index == kBarometerTemperatureOversamplingIndex) &&
             !ValidBarometerOversampling(value))) {
            return Result<void>::Failure(ErrorCode::InvalidConfiguration);
        }
        if (index == kBarometerOdrIndex || index == kBarometerPressureOversamplingIndex ||
            index == kBarometerTemperatureOversamplingIndex) {
            const std::uint32_t odr =
                index == kBarometerOdrIndex
                    ? value
                    : values_[kBarometerOdrIndex].load(std::memory_order_acquire);
            const std::uint32_t pressure =
                index == kBarometerPressureOversamplingIndex
                    ? value
                    : values_[kBarometerPressureOversamplingIndex].load(
                          std::memory_order_acquire);
            const std::uint32_t temperature =
                index == kBarometerTemperatureOversamplingIndex
                    ? value
                    : values_[kBarometerTemperatureOversamplingIndex].load(
                          std::memory_order_acquire);
            if (!ValidBarometerTiming(odr, pressure, temperature)) {
                return Result<void>::Failure(ErrorCode::InvalidConfiguration);
            }
        }
        if ((index == kImuSampleRateIndex && !ValidImuSampleRate(value)) ||
            (index == kImuGyroRangeIndex && !ValidImuGyroRange(value)) ||
            (index == kImuAccelRangeIndex && !ValidImuAccelRange(value)) ||
            (index == kImuDlpfIndex && !ValidImuDlpf(value))) {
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
            if (value == '\0')
                return Result<void>::Success();
        }
        output[capacity - 1U] = '\0';
        return Result<void>::Failure(ErrorCode::CapacityExhausted);
    }

private:
    inline static constexpr std::array<ParameterDefinition, kCount> kDefinitions{{
        {0x0003U, "system.maintenance_timeout_s", ParameterType::Unsigned, 900U, 30U, 3600U, false,
         nullptr, 0U},
        {0x0010U, "watchdog.timeout_ms", ParameterType::Unsigned, 1000U, 250U, 2000U, true, nullptr,
         0U},
        {0x0012U, "watchdog.core0_heartbeat_max_ms", ParameterType::Unsigned, 500U, 50U, 1000U,
         true, nullptr, 0U},
        {0x0004U, "led.enabled", ParameterType::Boolean, 1U, 0U, 1U, false, nullptr, 0U},
        {0x0401U, "wifi.ap_enabled", ParameterType::Boolean, 1U, 0U, 1U, false, nullptr, 0U},
        {0x0402U, "wifi.ap_channel", ParameterType::Unsigned, 6U, 1U, 11U, true, nullptr, 0U},
        {0x0406U, "http.sse_hz", ParameterType::Unsigned, 5U, 1U, 5U, false, nullptr, 0U},
        {0x0407U, "http.request_timeout_ms", ParameterType::Unsigned, 2000U, 250U, 5000U, false,
         nullptr, 0U},
        {0x0403U, "wifi.ap_ssid_suffix", ParameterType::String, 0U, 1U, 0U, true, "SETUP", 16U},
        {0x0404U, "wifi.ap_password", ParameterType::SecretString, 0U, 8U, 0U, true,
         "gasb-one-setup", 63U},
        {0x0101U, "rc.timeout_ms", ParameterType::Unsigned, 300U, 100U, 1000U, true, nullptr, 0U},
        {0x0102U, "rc.map.roll", ParameterType::Unsigned, 1U, 1U, 16U, true, nullptr, 0U},
        {0x0103U, "rc.map.pitch", ParameterType::Unsigned, 2U, 1U, 16U, true, nullptr, 0U},
        {0x0104U, "rc.map.throttle", ParameterType::Unsigned, 3U, 1U, 16U, true, nullptr, 0U},
        {0x0105U, "rc.map.yaw", ParameterType::Unsigned, 4U, 1U, 16U, true, nullptr, 0U},
        {0x0106U, "rc.map.arm", ParameterType::Unsigned, 5U, 1U, 16U, true, nullptr, 0U},
        {0x0107U, "rc.map.mode", ParameterType::Unsigned, 6U, 1U, 16U, true, nullptr, 0U},
        {0x0108U, "rc.arm_high_us", ParameterType::Unsigned, 1600U, 1200U, 2100U, true, nullptr,
         0U},
        {0x0109U, "rc.arm_low_us", ParameterType::Unsigned, 1400U, 900U, 1800U, true, nullptr, 0U},
        {0x010AU, "rc.mode_low_us", ParameterType::Unsigned, 1300U, 900U, 1600U, true, nullptr, 0U},
        {0x010BU, "rc.mode_high_us", ParameterType::Unsigned, 1700U, 1400U, 2100U, true, nullptr,
         0U},
        {0x0013U, "safety.acknowledge_default_config", ParameterType::Boolean, 0U, 0U, 1U, false,
         nullptr, 0U},
        {0x0201U, "battery.scale", ParameterType::FixedMilli, 5545U, 4000U, 7000U, false, nullptr,
         0U},
        {0x0202U, "battery.cell_count", ParameterType::Unsigned, 3U, 2U, 6U, false, nullptr, 0U},
        {0x0203U, "battery.warning_per_cell_v", ParameterType::FixedMilli, 3500U, 3000U, 4100U,
         false, nullptr, 0U},
        {0x0204U, "battery.critical_per_cell_v", ParameterType::FixedMilli, 3300U, 2800U, 4099U,
         false, nullptr, 0U},
        {0x0205U, "battery.alarm_hysteresis_v", ParameterType::FixedMilli, 100U, 20U, 300U, false,
         nullptr, 0U},
        {0x0206U, "battery.filter_hz", ParameterType::FixedMilli, 2000U, 200U, 10000U, false,
         nullptr, 0U},
        {0x0220U, "gps.baud", ParameterType::Unsigned, 9600U, 9600U, 115200U, true, nullptr, 0U},
        {0x0221U, "gps.stale_ms", ParameterType::Unsigned, 3000U, 1000U, 10000U, false, nullptr,
         0U},
        {0x0210U, "barometer.odr_hz", ParameterType::Unsigned, 50U, 25U, 100U, true, nullptr, 0U},
        {0x0211U, "barometer.iir_coefficient", ParameterType::Unsigned, 3U, 0U, 127U, true, nullptr,
         0U},
        {0x0212U, "barometer.stale_ms", ParameterType::Unsigned, 200U, 50U, 2000U, false, nullptr,
         0U},
        {0x0213U, "barometer.pressure_oversampling", ParameterType::Unsigned, 4U, 1U, 32U, true,
         nullptr, 0U},
        {0x0214U, "barometer.temperature_oversampling", ParameterType::Unsigned, 1U, 1U, 32U,
         true, nullptr, 0U},
        {0x0501U, "telemetry.battery_hz", ParameterType::Unsigned, 2U, 0U, 10U, false, nullptr,
         0U},
        {0x0502U, "telemetry.gps_hz", ParameterType::Unsigned, 2U, 0U, 10U, false, nullptr, 0U},
        {0x0503U, "telemetry.flight_mode_hz", ParameterType::Unsigned, 1U, 0U, 10U, false,
         nullptr, 0U},
        {0x0504U, "telemetry.attitude_hz", ParameterType::Unsigned, 0U, 0U, 10U, false, nullptr,
         0U},
        {0x0230U, "imu.sample_rate_hz", ParameterType::Unsigned, 1000U, 1000U, 1000U, true,
         nullptr, 0U},
        {0x0231U, "imu.gyro_range_dps", ParameterType::Unsigned, 2000U, 250U, 2000U, true,
         nullptr, 0U},
        {0x0232U, "imu.accel_range_g", ParameterType::Unsigned, 8U, 2U, 16U, true, nullptr, 0U},
        {0x0233U, "imu.dlpf_hz", ParameterType::Unsigned, 92U, 92U, 92U, true, nullptr, 0U},
        {0x0234U, "imu.stale_us", ParameterType::Unsigned, 2500U, 1200U, 10000U, false, nullptr,
         0U},
    }};

    [[nodiscard]] static constexpr bool ValidBarometerOdr(std::uint32_t value) noexcept {
        return value == 25U || value == 50U || value == 100U;
    }

    [[nodiscard]] static constexpr bool ValidBarometerIir(std::uint32_t value) noexcept {
        return value == 0U || value == 1U || value == 3U || value == 7U || value == 15U ||
               value == 31U || value == 63U || value == 127U;
    }

    [[nodiscard]] static constexpr bool ValidBarometerOversampling(
        std::uint32_t value) noexcept {
        return value == 1U || value == 2U || value == 4U || value == 8U || value == 16U ||
               value == 32U;
    }

    [[nodiscard]] static constexpr bool ValidBarometerTiming(
        std::uint32_t odr_hz, std::uint32_t pressure_oversampling,
        std::uint32_t temperature_oversampling) noexcept {
        if (!ValidBarometerOdr(odr_hz) ||
            !ValidBarometerOversampling(pressure_oversampling) ||
            !ValidBarometerOversampling(temperature_oversampling)) {
            return false;
        }
        // Datasheet section 3.9 gives the typical conversion time as fixed
        // setup plus 2 ms per oversampling repetition. A 20% guard covers the
        // published maximum-time spread and prevents configurations whose
        // conversion cannot finish before the next normal-mode ODR period.
        const std::uint32_t typical_us = 234U + 392U + pressure_oversampling * 2000U +
                                         313U + temperature_oversampling * 2000U;
        const std::uint32_t guarded_us = (typical_us * 6U + 4U) / 5U;
        return guarded_us <= 1'000'000U / odr_hz;
    }

    [[nodiscard]] static constexpr bool ValidImuSampleRate(std::uint32_t value) noexcept {
        return value == 1'000U;
    }

    [[nodiscard]] static constexpr bool ValidImuGyroRange(std::uint32_t value) noexcept {
        return value == 250U || value == 500U || value == 1'000U || value == 2'000U;
    }

    [[nodiscard]] static constexpr bool ValidImuAccelRange(std::uint32_t value) noexcept {
        return value == 2U || value == 4U || value == 8U || value == 16U;
    }

    [[nodiscard]] static constexpr bool ValidImuDlpf(std::uint32_t value) noexcept {
        // Phase 10 qualifies one deterministic 1 kHz profile. Additional DLPF
        // codes can be admitted only with new timing/noise evidence.
        return value == 92U;
    }
    std::array<std::atomic<std::uint32_t>, kCount> values_{};
    std::array<std::array<std::atomic<char>, kStringCapacity>, kCount> strings_{};
};

}  // namespace gasb

#endif
