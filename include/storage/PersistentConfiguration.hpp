#ifndef GASB_STORAGE_PERSISTENT_CONFIGURATION_HPP
#define GASB_STORAGE_PERSISTENT_CONFIGURATION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "rc/RcConfigurationRegistry.hpp"
#include "services/ParameterRegistry.hpp"
#include "storage/ConfigurationRecord.hpp"

namespace gasb::storage {

constexpr std::uint16_t kRcMinimumBaseId = 0x0110U;
constexpr std::uint16_t kRcCenterBaseId = 0x0130U;
constexpr std::uint16_t kRcMaximumBaseId = 0x0150U;
constexpr std::uint16_t kRcReversedBaseId = 0x0170U;
constexpr std::uint16_t kRcDeadbandBaseId = 0x0190U;
constexpr std::uint16_t kRcExpoBaseId = 0x01B0U;

struct PersistentConfigurationImage final {
    RamParameterRegistry::Image parameters{};
    rc::RcConfigurationRegistry::Image rc_calibrations{};
};

struct PayloadDecodeResult final {
    PersistentConfigurationImage image{};
    std::uint32_t unknown_ids{0U};
    bool valid{false};
};

inline void LoadDefaultConfigurationImage(
    PersistentConfigurationImage& image) noexcept {
    RamParameterRegistry::LoadDefaultImage(image.parameters);
    for (auto& calibration : image.rc_calibrations) calibration = rc::ChannelCalibration{};
}

[[nodiscard]] inline PersistentConfigurationImage DefaultConfigurationImage() noexcept {
    PersistentConfigurationImage image{};
    LoadDefaultConfigurationImage(image);
    return image;
}

inline void CaptureConfigurationImage(
    const RamParameterRegistry& parameters,
    const rc::RcConfigurationRegistry& rc_configuration,
    PersistentConfigurationImage& image) noexcept {
    parameters.Capture(image.parameters);
    rc_configuration.Capture(image.rc_calibrations);
}

[[nodiscard]] inline PersistentConfigurationImage CaptureConfigurationImage(
    const RamParameterRegistry& parameters,
    const rc::RcConfigurationRegistry& rc_configuration) noexcept {
    PersistentConfigurationImage image{};
    CaptureConfigurationImage(parameters, rc_configuration, image);
    return image;
}

[[nodiscard]] inline bool ValidateConfigurationImage(
    const PersistentConfigurationImage& image) noexcept {
    return RamParameterRegistry::ValidateImage(image.parameters) &&
           rc::RcConfigurationRegistry::ValidateImage(image.rc_calibrations);
}

[[nodiscard]] inline bool ApplyConfigurationImage(
    const PersistentConfigurationImage& image, RamParameterRegistry& parameters,
    rc::RcConfigurationRegistry& rc_configuration) noexcept {
    if (!ValidateConfigurationImage(image)) return false;
    return parameters.Apply(image.parameters) && rc_configuration.Apply(image.rc_calibrations);
}

[[nodiscard]] inline std::size_t BoundedStringLength(const char* value,
                                                     std::size_t capacity) noexcept {
    std::size_t length = 0U;
    while (length < capacity && value[length] != '\0') ++length;
    return length;
}

[[nodiscard]] inline bool EncodeConfigurationPayload(
    const PersistentConfigurationImage& image, std::uint8_t* output,
    std::size_t capacity, std::size_t& output_length) noexcept {
    if (!ValidateConfigurationImage(image)) return false;
    PayloadWriter writer(output, capacity);
    for (std::size_t index = 0U; index < RamParameterRegistry::kCount; ++index) {
        const auto& definition = RamParameterRegistry::Definitions()[index];
        switch (definition.type) {
            case ParameterType::Unsigned:
            case ParameterType::FixedMilli:
                if (!writer.AddU32(definition.id, image.parameters.values[index])) return false;
                break;
            case ParameterType::Boolean:
                if (!writer.AddBoolean(definition.id, image.parameters.values[index] != 0U)) {
                    return false;
                }
                break;
            case ParameterType::String:
            case ParameterType::SecretString: {
                const char* value = image.parameters.strings[index].data();
                const std::size_t length = BoundedStringLength(
                    value, RamParameterRegistry::kStringCapacity);
                const CanonicalType type = definition.type == ParameterType::SecretString
                                               ? CanonicalType::SecretString
                                               : CanonicalType::String;
                if (length == RamParameterRegistry::kStringCapacity ||
                    !writer.AddString(definition.id, type, value, length)) {
                    return false;
                }
                break;
            }
        }
    }

    for (std::size_t channel = 0U; channel < rc::kChannelCount; ++channel) {
        const auto& calibration = image.rc_calibrations[channel];
        if (!writer.AddU16(static_cast<std::uint16_t>(kRcMinimumBaseId + channel),
                           static_cast<std::uint16_t>(calibration.minimum_us)) ||
            !writer.AddU16(static_cast<std::uint16_t>(kRcCenterBaseId + channel),
                           static_cast<std::uint16_t>(calibration.center_us)) ||
            !writer.AddU16(static_cast<std::uint16_t>(kRcMaximumBaseId + channel),
                           static_cast<std::uint16_t>(calibration.maximum_us)) ||
            !writer.AddBoolean(static_cast<std::uint16_t>(kRcReversedBaseId + channel),
                               calibration.reversed) ||
            !writer.AddU16(static_cast<std::uint16_t>(kRcDeadbandBaseId + channel),
                           calibration.deadband_us) ||
            !writer.AddU16(static_cast<std::uint16_t>(kRcExpoBaseId + channel),
                           static_cast<std::uint16_t>(calibration.expo * 1000.0F + 0.5F))) {
            return false;
        }
    }
    output_length = writer.Size();
    return writer.Ok();
}

enum class CalibrationIdField : std::uint8_t {
    None = 0U,
    Minimum,
    Center,
    Maximum,
    Reversed,
    Deadband,
    Expo,
};

[[nodiscard]] constexpr CalibrationIdField DecodeCalibrationId(
    std::uint16_t id, std::size_t& channel) noexcept {
    const struct Range final {
        std::uint16_t base;
        CalibrationIdField field;
    } ranges[] = {
        {kRcMinimumBaseId, CalibrationIdField::Minimum},
        {kRcCenterBaseId, CalibrationIdField::Center},
        {kRcMaximumBaseId, CalibrationIdField::Maximum},
        {kRcReversedBaseId, CalibrationIdField::Reversed},
        {kRcDeadbandBaseId, CalibrationIdField::Deadband},
        {kRcExpoBaseId, CalibrationIdField::Expo},
    };
    for (const auto& range : ranges) {
        if (id >= range.base && id < range.base + rc::kChannelCount) {
            channel = id - range.base;
            return range.field;
        }
    }
    return CalibrationIdField::None;
}

[[nodiscard]] inline bool DecodeConfigurationPayload(
    const RecordView& record, PersistentConfigurationImage& image,
    std::uint32_t& unknown_ids) noexcept {
    LoadDefaultConfigurationImage(image);
    unknown_ids = 0U;
    std::array<bool, RamParameterRegistry::kCount> parameter_seen{};
    std::array<std::array<bool, 6U>, rc::kChannelCount> calibration_seen{};
    PayloadReader reader(record.payload, record.payload_length);
    TlvView entry{};
    while (reader.Next(entry)) {
        const int parameter_index = RamParameterRegistry::FindById(entry.id);
        if (parameter_index >= 0) {
            const std::size_t index = static_cast<std::size_t>(parameter_index);
            if (parameter_seen[index]) return false;
            parameter_seen[index] = true;
            const auto type = RamParameterRegistry::Definitions()[index].type;
            if (type == ParameterType::Unsigned || type == ParameterType::FixedMilli) {
                if (entry.type != CanonicalType::Unsigned32 || entry.length != 4U) return false;
                image.parameters.values[index] = ReadU32(entry.value);
            } else if (type == ParameterType::Boolean) {
                if (entry.type != CanonicalType::Boolean || entry.length != 1U ||
                    entry.value[0U] > 1U) {
                    return false;
                }
                image.parameters.values[index] = entry.value[0U];
            } else {
                const CanonicalType expected = type == ParameterType::SecretString
                                                   ? CanonicalType::SecretString
                                                   : CanonicalType::String;
                if (entry.type != expected ||
                    entry.length >= RamParameterRegistry::kStringCapacity) {
                    return false;
                }
                auto& destination = image.parameters.strings[index];
                destination.fill('\0');
                std::memcpy(destination.data(), entry.value, entry.length);
            }
            continue;
        }

        std::size_t channel = 0U;
        const CalibrationIdField field = DecodeCalibrationId(entry.id, channel);
        if (field == CalibrationIdField::None) {
            if (unknown_ids != UINT32_MAX) ++unknown_ids;
            continue;
        }
        const std::size_t field_index = static_cast<std::size_t>(field) - 1U;
        if (calibration_seen[channel][field_index]) return false;
        calibration_seen[channel][field_index] = true;
        auto& calibration = image.rc_calibrations[channel];
        if (field == CalibrationIdField::Reversed) {
            if (entry.type != CanonicalType::Boolean || entry.length != 1U ||
                entry.value[0U] > 1U) {
                return false;
            }
            calibration.reversed = entry.value[0U] != 0U;
            continue;
        }
        if (entry.type != CanonicalType::Unsigned16 || entry.length != 2U) return false;
        const std::uint16_t value = ReadU16(entry.value);
        switch (field) {
            case CalibrationIdField::Minimum:
                calibration.minimum_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationIdField::Center:
                calibration.center_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationIdField::Maximum:
                calibration.maximum_us = static_cast<std::int16_t>(value);
                break;
            case CalibrationIdField::Deadband:
                if (value > UINT8_MAX) return false;
                calibration.deadband_us = static_cast<std::uint8_t>(value);
                break;
            case CalibrationIdField::Expo:
                calibration.expo = static_cast<float>(value) / 1000.0F;
                break;
            case CalibrationIdField::None:
            case CalibrationIdField::Reversed:
                return false;
        }
    }
    bool complete = true;
    if (record.format_version == kCurrentFormatVersion) {
        for (const bool seen : parameter_seen) complete = complete && seen;
        for (const auto& channel : calibration_seen) {
            for (const bool seen : channel) complete = complete && seen;
        }
    }
    return reader.Ok() && complete && ValidateConfigurationImage(image);
}

[[nodiscard]] inline PayloadDecodeResult DecodeConfigurationPayload(
    const RecordView& record) noexcept {
    PayloadDecodeResult result{};
    result.valid = DecodeConfigurationPayload(record, result.image,
                                              result.unknown_ids);
    return result;
}

[[nodiscard]] inline bool ParameterMatches(
    const PersistentConfigurationImage& current,
    const PersistentConfigurationImage& saved, std::size_t index) noexcept {
    if (index >= RamParameterRegistry::kCount) return false;
    const auto type = RamParameterRegistry::Definitions()[index].type;
    if (type == ParameterType::String || type == ParameterType::SecretString) {
        return std::strncmp(current.parameters.strings[index].data(),
                            saved.parameters.strings[index].data(),
                            RamParameterRegistry::kStringCapacity) == 0;
    }
    return current.parameters.values[index] == saved.parameters.values[index];
}

[[nodiscard]] inline bool CalibrationMatches(
    const PersistentConfigurationImage& current,
    const PersistentConfigurationImage& saved, std::size_t channel,
    rc::CalibrationField field) noexcept {
    if (channel >= rc::kChannelCount) return false;
    const auto& a = current.rc_calibrations[channel];
    const auto& b = saved.rc_calibrations[channel];
    switch (field) {
        case rc::CalibrationField::MinimumUs: return a.minimum_us == b.minimum_us;
        case rc::CalibrationField::CenterUs: return a.center_us == b.center_us;
        case rc::CalibrationField::MaximumUs: return a.maximum_us == b.maximum_us;
        case rc::CalibrationField::Reversed: return a.reversed == b.reversed;
        case rc::CalibrationField::DeadbandUs: return a.deadband_us == b.deadband_us;
        case rc::CalibrationField::ExpoMilli:
            return static_cast<std::uint16_t>(a.expo * 1000.0F + 0.5F) ==
                   static_cast<std::uint16_t>(b.expo * 1000.0F + 0.5F);
    }
    return false;
}

}  // namespace gasb::storage

#endif
