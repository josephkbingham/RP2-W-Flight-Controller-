#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "rc/RcConfigurationRegistry.hpp"
#include "services/ParameterRegistry.hpp"
#include "storage/ConfigurationPolicy.hpp"
#include "storage/ConfigurationRecord.hpp"
#include "storage/FlashLayout.hpp"
#include "storage/PersistentConfiguration.hpp"

namespace {

using Slot = std::array<std::uint8_t, gasb::storage::kConfigurationSlotBytes>;
using Payload = std::array<std::uint8_t, gasb::storage::kConfigurationSlotBytes -
                                             gasb::storage::kRecordHeaderBytes>;

struct EncodedConfiguration final {
    Payload payload{};
    std::size_t payload_length{0U};
    Slot slot{};
};

[[nodiscard]] gasb::storage::PersistentConfigurationImage ExampleImage() {
    auto image = gasb::storage::DefaultConfigurationImage();
    image.parameters.values[0U] = 60U;
    image.parameters.values[1U] = 500U;
    image.parameters.values[2U] = 100U;
    image.parameters.values[3U] = 0U;
    image.parameters.values[4U] = 0U;
    image.parameters.values[5U] = 11U;
    image.parameters.values[6U] = 4U;
    image.parameters.values[7U] = 1000U;
    image.parameters.values[10U] = 400U;
    image.parameters.values[gasb::RamParameterRegistry::kAcknowledgeDefaultConfigIndex] = 1U;
    image.parameters.values[gasb::RamParameterRegistry::kBatteryScaleIndex] = 5600U;
    image.parameters.values[gasb::RamParameterRegistry::kBatteryCellCountIndex] = 4U;
    image.parameters.values[gasb::RamParameterRegistry::kBatteryWarningIndex] = 3550U;
    image.parameters.values[gasb::RamParameterRegistry::kBatteryCriticalIndex] = 3250U;
    image.parameters.values[gasb::RamParameterRegistry::kGpsBaudIndex] = 38'400U;
    image.parameters.values[gasb::RamParameterRegistry::kGpsStaleIndex] = 5000U;
    image.parameters.values[gasb::RamParameterRegistry::kBarometerOdrIndex] = 25U;
    image.parameters.values[gasb::RamParameterRegistry::kBarometerIirIndex] = 7U;
    image.parameters.values[gasb::RamParameterRegistry::kBarometerStaleIndex] = 500U;
    image.parameters.values[gasb::RamParameterRegistry::kBarometerPressureOversamplingIndex] = 8U;
    image.parameters.values[gasb::RamParameterRegistry::kBarometerTemperatureOversamplingIndex] = 2U;
    std::strcpy(image.parameters.strings[8U].data(), "LAB");
    std::strcpy(image.parameters.strings[9U].data(), "12345678");
    image.rc_calibrations[0U].minimum_us = 900;
    image.rc_calibrations[0U].center_us = 1500;
    image.rc_calibrations[0U].maximum_us = 2100;
    image.rc_calibrations[0U].reversed = true;
    image.rc_calibrations[0U].deadband_us = 25U;
    image.rc_calibrations[0U].expo = 0.4F;
    return image;
}

[[nodiscard]] EncodedConfiguration EncodeExample(
    std::uint16_t version = gasb::storage::kCurrentFormatVersion, std::uint32_t revision = 7U) {
    EncodedConfiguration encoded{};
    const auto image = ExampleImage();
    REQUIRE(gasb::storage::EncodeConfigurationPayload(
        image, encoded.payload.data(), encoded.payload.size(), encoded.payload_length));
    REQUIRE(gasb::storage::EncodeRecord(encoded.slot.data(), encoded.slot.size(), version, revision,
                                        encoded.payload.data(), encoded.payload_length));
    return encoded;
}

}  // namespace

TEST_CASE("Phase 5 CRC and record header have stable canonical encodings") {
    constexpr std::array<std::uint8_t, 9U> check{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    REQUIRE(gasb::storage::Crc32(check.data(), check.size()) == 0xcbf43926U);

    const auto encoded = EncodeExample();
    const auto decoded = gasb::storage::DecodeRecord(encoded.slot.data(), encoded.slot.size());
    REQUIRE(decoded.valid);
    REQUIRE(decoded.error == gasb::storage::RecordError::None);
    REQUIRE(decoded.view.format_version == gasb::storage::kCurrentFormatVersion);
    REQUIRE(decoded.view.revision == 7U);
    REQUIRE(decoded.view.payload_length == encoded.payload_length);
    REQUIRE_FALSE(decoded.view.migrated);
    REQUIRE(std::memcmp(decoded.view.payload, encoded.payload.data(), encoded.payload_length) == 0);
}

TEST_CASE("Phase 5 rejects corruption in every protected record field") {
    const auto encoded = EncodeExample();

    SECTION("magic") {
        auto slot = encoded.slot;
        slot[0U] ^= 1U;
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::Magic);
    }
    SECTION("version") {
        auto slot = encoded.slot;
        gasb::storage::WriteU16(slot.data() + 4U, gasb::storage::kCurrentFormatVersion + 1U);
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::Version);
    }
    SECTION("header length") {
        auto slot = encoded.slot;
        gasb::storage::WriteU16(slot.data() + 6U, 0U);
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::HeaderLength);
    }
    SECTION("payload length") {
        auto slot = encoded.slot;
        gasb::storage::WriteU32(slot.data() + 8U, slot.size());
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::PayloadLength);
    }
    SECTION("revision complement") {
        auto slot = encoded.slot;
        slot[16U] ^= 1U;
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::RevisionComplement);
    }
    SECTION("payload CRC") {
        auto slot = encoded.slot;
        slot[gasb::storage::kRecordHeaderBytes] ^= 1U;
        REQUIRE(gasb::storage::DecodeRecord(slot.data(), slot.size()).error ==
                gasb::storage::RecordError::Crc);
    }
}

TEST_CASE("Canonical configuration round-trips every parameter and RC field type") {
    const auto original = ExampleImage();
    const auto encoded = EncodeExample();
    const auto record = gasb::storage::DecodeRecord(encoded.slot.data(), encoded.slot.size());
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.unknown_ids == 0U);

    for (std::size_t index = 0U; index < gasb::RamParameterRegistry::kCount; ++index) {
        REQUIRE(gasb::storage::ParameterMatches(original, decoded.image, index));
    }
    constexpr std::array<gasb::rc::CalibrationField, 6U> fields{
        gasb::rc::CalibrationField::MinimumUs,  gasb::rc::CalibrationField::CenterUs,
        gasb::rc::CalibrationField::MaximumUs,  gasb::rc::CalibrationField::Reversed,
        gasb::rc::CalibrationField::DeadbandUs, gasb::rc::CalibrationField::ExpoMilli};
    for (std::size_t channel = 0U; channel < gasb::rc::kChannelCount; ++channel) {
        for (const auto field : fields) {
            REQUIRE(gasb::storage::CalibrationMatches(original, decoded.image, channel, field));
        }
    }

    gasb::RamParameterRegistry registry{};
    gasb::rc::RcConfigurationRegistry calibrations{};
    REQUIRE(gasb::storage::ApplyConfigurationImage(decoded.image, registry, calibrations));
    const auto applied = gasb::storage::CaptureConfigurationImage(registry, calibrations);
    REQUIRE(gasb::storage::ParameterMatches(original, applied, 8U));
    REQUIRE(gasb::storage::ParameterMatches(original, applied, 9U));
    REQUIRE(gasb::storage::CalibrationMatches(original, applied, 0U,
                                              gasb::rc::CalibrationField::ExpoMilli));
}

TEST_CASE("Older records migrate defaults and unknown IDs are ignored safely") {
    std::array<std::uint8_t, 32U> payload{};
    gasb::storage::PayloadWriter writer(payload.data(), payload.size());
    REQUIRE(writer.AddU32(0x0003U, 120U));
    REQUIRE(writer.AddU32(0xf100U, 0x12345678U));
    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(),
                                        gasb::storage::kOldestSupportedFormatVersion, 9U,
                                        payload.data(), writer.Size()));

    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.unknown_ids == 1U);
    REQUIRE(decoded.image.parameters.values[0U] == 120U);
    REQUIRE(decoded.image.parameters.values[1U] ==
            gasb::RamParameterRegistry::Definitions()[1U].default_value);
}

TEST_CASE("Phase 5 version 2 records migrate with safe Phase 6 battery defaults") {
    const auto image = ExampleImage();
    Payload full_payload{};
    std::size_t full_length = 0U;
    REQUIRE(gasb::storage::EncodeConfigurationPayload(image, full_payload.data(),
                                                      full_payload.size(), full_length));

    Payload legacy_payload{};
    gasb::storage::PayloadWriter writer(legacy_payload.data(), legacy_payload.size());
    gasb::storage::PayloadReader reader(full_payload.data(), full_length);
    gasb::storage::TlvView entry{};
    while (reader.Next(entry)) {
        const bool battery_id = entry.id >= 0x0201U && entry.id <= 0x0206U;
        const bool gps_id = entry.id >= 0x0220U && entry.id <= 0x0221U;
        const bool barometer_id = entry.id >= 0x0210U && entry.id <= 0x0214U;
        if (!battery_id && !gps_id && !barometer_id) {
            REQUIRE(writer.Add(entry.id, entry.type, entry.value, entry.length));
        }
    }
    REQUIRE(reader.Ok());

    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(), 2U, 10U, legacy_payload.data(),
                                        writer.Size()));
    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kBatteryScaleIndex] ==
            5545U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kBatteryCellCountIndex] ==
            3U);
}

TEST_CASE("Phase 6 version 3 records migrate with safe Phase 8 GPS defaults") {
    const auto image = ExampleImage();
    Payload full_payload{};
    std::size_t full_length = 0U;
    REQUIRE(gasb::storage::EncodeConfigurationPayload(image, full_payload.data(),
                                                      full_payload.size(), full_length));

    Payload legacy_payload{};
    gasb::storage::PayloadWriter writer(legacy_payload.data(), legacy_payload.size());
    gasb::storage::PayloadReader reader(full_payload.data(), full_length);
    gasb::storage::TlvView entry{};
    while (reader.Next(entry)) {
        const bool gps_id = entry.id >= 0x0220U && entry.id <= 0x0221U;
        const bool barometer_id = entry.id >= 0x0210U && entry.id <= 0x0214U;
        if (!gps_id && !barometer_id) {
            REQUIRE(writer.Add(entry.id, entry.type, entry.value, entry.length));
        }
    }
    REQUIRE(reader.Ok());

    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(), 3U, 11U, legacy_payload.data(),
                                        writer.Size()));
    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kGpsBaudIndex] == 9600U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kGpsStaleIndex] == 3000U);
}

TEST_CASE("Phase 8 version 4 records migrate with safe BMP388 defaults") {
    const auto image = ExampleImage();
    Payload full_payload{};
    std::size_t full_length = 0U;
    REQUIRE(gasb::storage::EncodeConfigurationPayload(image, full_payload.data(),
                                                      full_payload.size(), full_length));

    Payload legacy_payload{};
    gasb::storage::PayloadWriter writer(legacy_payload.data(), legacy_payload.size());
    gasb::storage::PayloadReader reader(full_payload.data(), full_length);
    gasb::storage::TlvView entry{};
    while (reader.Next(entry)) {
        if (entry.id < 0x0210U || entry.id > 0x0214U) {
            REQUIRE(writer.Add(entry.id, entry.type, entry.value, entry.length));
        }
    }
    REQUIRE(reader.Ok());

    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(), 4U, 12U,
                                        legacy_payload.data(), writer.Size()));
    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kBarometerOdrIndex] ==
            50U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kBarometerIirIndex] == 3U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kBarometerStaleIndex] ==
            200U);
    REQUIRE(decoded.image.parameters.values[
                gasb::RamParameterRegistry::kBarometerPressureOversamplingIndex] == 4U);
    REQUIRE(decoded.image.parameters.values[
                gasb::RamParameterRegistry::kBarometerTemperatureOversamplingIndex] == 1U);
}

TEST_CASE("Phase 7 version 5 records migrate with safe CRSF telemetry defaults") {
    const auto image = ExampleImage();
    Payload full_payload{};
    std::size_t full_length = 0U;
    REQUIRE(gasb::storage::EncodeConfigurationPayload(image, full_payload.data(),
                                                      full_payload.size(), full_length));

    Payload legacy_payload{};
    gasb::storage::PayloadWriter writer(legacy_payload.data(), legacy_payload.size());
    gasb::storage::PayloadReader reader(full_payload.data(), full_length);
    gasb::storage::TlvView entry{};
    while (reader.Next(entry)) {
        if (entry.id < 0x0501U || entry.id > 0x0504U) {
            REQUIRE(writer.Add(entry.id, entry.type, entry.value, entry.length));
        }
    }
    REQUIRE(reader.Ok());

    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(), 5U, 13U,
                                        legacy_payload.data(), writer.Size()));
    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kTelemetryBatteryHzIndex] ==
            2U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kTelemetryGpsHzIndex] ==
            2U);
    REQUIRE(decoded.image.parameters.values[
                gasb::RamParameterRegistry::kTelemetryFlightModeHzIndex] == 1U);
    REQUIRE(decoded.image.parameters.values[
                gasb::RamParameterRegistry::kTelemetryAttitudeHzIndex] == 0U);
}

TEST_CASE("Phase 9 version 6 records migrate with safe MPU-9250 defaults") {
    const auto image = ExampleImage();
    Payload full_payload{};
    std::size_t full_length = 0U;
    REQUIRE(gasb::storage::EncodeConfigurationPayload(image, full_payload.data(),
                                                      full_payload.size(), full_length));

    Payload legacy_payload{};
    gasb::storage::PayloadWriter writer(legacy_payload.data(), legacy_payload.size());
    gasb::storage::PayloadReader reader(full_payload.data(), full_length);
    gasb::storage::TlvView entry{};
    while (reader.Next(entry)) {
        if (entry.id < 0x0230U || entry.id > 0x0234U) {
            REQUIRE(writer.Add(entry.id, entry.type, entry.value, entry.length));
        }
    }
    REQUIRE(reader.Ok());

    Slot slot{};
    REQUIRE(gasb::storage::EncodeRecord(slot.data(), slot.size(), 6U, 14U,
                                        legacy_payload.data(), writer.Size()));
    const auto record = gasb::storage::DecodeRecord(slot.data(), slot.size());
    REQUIRE(record.valid);
    REQUIRE(record.view.migrated);
    const auto decoded = gasb::storage::DecodeConfigurationPayload(record.view);
    REQUIRE(decoded.valid);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kImuSampleRateIndex] ==
            1000U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kImuGyroRangeIndex] ==
            2000U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kImuAccelRangeIndex] ==
            8U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kImuDlpfIndex] == 92U);
    REQUIRE(decoded.image.parameters.values[gasb::RamParameterRegistry::kImuStaleUsIndex] ==
            2500U);
}

TEST_CASE("Malformed and duplicate canonical fields fail closed") {
    SECTION("current format requires a complete image") {
        std::array<std::uint8_t, 16U> payload{};
        gasb::storage::PayloadWriter writer(payload.data(), payload.size());
        REQUIRE(writer.AddU32(0x0003U, 120U));
        const gasb::storage::RecordView view{payload.data(),
                                             static_cast<std::uint32_t>(writer.Size()), 1U,
                                             gasb::storage::kCurrentFormatVersion, false};
        REQUIRE_FALSE(gasb::storage::DecodeConfigurationPayload(view).valid);
    }
    SECTION("truncated TLV") {
        const std::array<std::uint8_t, 5U> payload{0x03U, 0x00U, 0x01U, 0x04U, 0x78U};
        const gasb::storage::RecordView view{payload.data(), payload.size(), 1U,
                                             gasb::storage::kCurrentFormatVersion, false};
        REQUIRE_FALSE(gasb::storage::DecodeConfigurationPayload(view).valid);
    }
    SECTION("duplicate known ID") {
        std::array<std::uint8_t, 32U> payload{};
        gasb::storage::PayloadWriter writer(payload.data(), payload.size());
        REQUIRE(writer.AddU32(0x0003U, 120U));
        REQUIRE(writer.AddU32(0x0003U, 121U));
        const gasb::storage::RecordView view{payload.data(),
                                             static_cast<std::uint32_t>(writer.Size()), 1U,
                                             gasb::storage::kCurrentFormatVersion, false};
        REQUIRE_FALSE(gasb::storage::DecodeConfigurationPayload(view).valid);
    }
    SECTION("known ID with wrong type") {
        std::array<std::uint8_t, 16U> payload{};
        gasb::storage::PayloadWriter writer(payload.data(), payload.size());
        REQUIRE(writer.AddBoolean(0x0003U, true));
        const gasb::storage::RecordView view{payload.data(),
                                             static_cast<std::uint32_t>(writer.Size()), 1U,
                                             gasb::storage::kCurrentFormatVersion, false};
        REQUIRE_FALSE(gasb::storage::DecodeConfigurationPayload(view).valid);
    }
}

TEST_CASE("Newest-valid slot selection handles corruption and revision wrap") {
    using gasb::storage::SelectNewest;
    using gasb::storage::SlotSelection;
    REQUIRE(SelectNewest(false, 0U, false, 0U) == SlotSelection::None);
    REQUIRE(SelectNewest(true, 5U, false, 99U) == SlotSelection::A);
    REQUIRE(SelectNewest(false, 99U, true, 5U) == SlotSelection::B);
    REQUIRE(SelectNewest(true, 5U, true, 6U) == SlotSelection::B);
    REQUIRE(SelectNewest(true, std::numeric_limits<std::uint32_t>::max(), true, 0U) ==
            SlotSelection::B);
    REQUIRE(SelectNewest(true, 0U, true, std::numeric_limits<std::uint32_t>::max()) ==
            SlotSelection::A);
}

TEST_CASE("Flash layout and configuration safety policies are explicit") {
    REQUIRE(gasb::storage::kExpectedFlashBytes == 4U * 1024U * 1024U);
    REQUIRE(gasb::storage::kActiveImageLimit == 2U * 1024U * 1024U);
    REQUIRE(gasb::storage::kSlotAOffset == 0x003fe000U);
    REQUIRE(gasb::storage::kSlotBOffset == 0x003ff000U);
    REQUIRE(gasb::storage::kFutureOtaOffset == 0x00200000U);
    REQUIRE(gasb::storage::ConfigurationSavePermitted(gasb::SystemState::DISARMED));
    REQUIRE(gasb::storage::ConfigurationSavePermitted(gasb::SystemState::MAINTENANCE));
    REQUIRE_FALSE(gasb::storage::ConfigurationSavePermitted(gasb::SystemState::ARMED));
    REQUIRE(gasb::storage::ConfigurationArmingBlocked(true, false));
    REQUIRE_FALSE(gasb::storage::ConfigurationArmingBlocked(true, true));
    REQUIRE_FALSE(gasb::storage::ConfigurationArmingBlocked(false, false));
}

TEST_CASE("Canonical parameter IDs are nonzero and unique") {
    const auto& definitions = gasb::RamParameterRegistry::Definitions();
    for (std::size_t index = 0U; index < definitions.size(); ++index) {
        REQUIRE(definitions[index].id != 0U);
        REQUIRE(gasb::RamParameterRegistry::FindById(definitions[index].id) ==
                static_cast<int>(index));
        for (std::size_t other = index + 1U; other < definitions.size(); ++other) {
            REQUIRE(definitions[index].id != definitions[other].id);
        }
    }
}
