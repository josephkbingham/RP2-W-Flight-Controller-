#ifndef GASB_STORAGE_FLASH_CONFIGURATION_BACKEND_HPP
#define GASB_STORAGE_FLASH_CONFIGURATION_BACKEND_HPP

#include <array>
#include <cstdint>

#include "rc/RcConfigurationRegistry.hpp"
#include "services/ParameterRegistry.hpp"
#include "storage/ConfigurationRecord.hpp"
#include "storage/PersistentConfiguration.hpp"
#include "utility/ErrorCode.hpp"
#include "utility/Result.hpp"

namespace gasb::storage {

enum class CorruptTarget : std::uint8_t { A = 0U, B, Both };

struct ConfigurationDiagnostics final {
    bool slot_a_valid{false};
    bool slot_b_valid{false};
    RecordError slot_a_error{RecordError::Magic};
    RecordError slot_b_error{RecordError::Magic};
    SlotSelection active_slot{SlotSelection::None};
    std::uint32_t revision{0U};
    std::uint16_t format_version{0U};
    std::uint32_t unknown_ids{0U};
    bool migrated{false};
    bool used_defaults{true};
    bool arming_blocked{true};
    std::int32_t last_flash_result{0};
};

class FlashConfigurationBackend final {
  public:
    [[nodiscard]] ConfigurationDiagnostics Load(
        RamParameterRegistry& parameters,
        rc::RcConfigurationRegistry& rc_configuration) noexcept;

    [[nodiscard]] Result<ConfigurationDiagnostics> Save(
        const RamParameterRegistry& parameters,
        const rc::RcConfigurationRegistry& rc_configuration,
        const ConfigurationDiagnostics& current) noexcept;

    [[nodiscard]] Result<ConfigurationDiagnostics> CorruptForTest(
        CorruptTarget target) noexcept;

    [[nodiscard]] ConfigurationDiagnostics Inspect() noexcept;

  private:
    std::array<std::uint8_t, kConfigurationSlotBytes> slot_buffer_{};
    std::array<std::uint8_t, kConfigurationSlotBytes - kRecordHeaderBytes> payload_buffer_{};
    PersistentConfigurationImage image_buffer_{};
};

[[nodiscard]] constexpr const char* ToString(SlotSelection slot) noexcept {
    switch (slot) {
        case SlotSelection::None: return "NONE";
        case SlotSelection::A: return "A";
        case SlotSelection::B: return "B";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ToString(RecordError error) noexcept {
    switch (error) {
        case RecordError::None: return "NONE";
        case RecordError::Magic: return "MAGIC";
        case RecordError::Version: return "VERSION";
        case RecordError::HeaderLength: return "HEADER_LENGTH";
        case RecordError::PayloadLength: return "PAYLOAD_LENGTH";
        case RecordError::RevisionComplement: return "REVISION_COMPLEMENT";
        case RecordError::Crc: return "CRC";
        case RecordError::PayloadSchema: return "PAYLOAD_SCHEMA";
    }
    return "UNKNOWN";
}

}  // namespace gasb::storage

#endif
