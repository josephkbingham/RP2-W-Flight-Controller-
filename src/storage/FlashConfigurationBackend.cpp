   #include "storage/FlashConfigurationBackend.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"
#include "pico/error.h"
#include "pico/flash.h"

#include "storage/FlashLayout.hpp"

namespace gasb::storage {
namespace {

static_assert(PICO_FLASH_SIZE_BYTES == kExpectedFlashBytes,
              "Phase 5 flash layout requires the Pico 2 W 4 MiB device");
static_assert(FLASH_SECTOR_SIZE == kConfigurationSlotBytes,
              "configuration slot must match one physical erase sector");
static_assert((kConfigurationSlotBytes % FLASH_PAGE_SIZE) == 0U,
              "configuration slot must contain complete program pages");

[[nodiscard]] const std::uint8_t* SlotAddress(std::uint32_t offset) noexcept {
    return reinterpret_cast<const std::uint8_t*>(XIP_BASE + offset);
}

struct EvaluatedSlot final {
    DecodeResult record{};
    std::uint32_t unknown_ids{0U};
    bool valid{false};
};

[[nodiscard]] EvaluatedSlot Evaluate(
    const std::uint8_t* bytes,
    PersistentConfigurationImage& image_scratch) noexcept {
    EvaluatedSlot result{};
    result.record = DecodeRecord(bytes, kConfigurationSlotBytes);
    if (!result.record.valid) return result;
    if (!DecodeConfigurationPayload(result.record.view, image_scratch,
                                    result.unknown_ids)) {
        result.record.valid = false;
        result.record.error = RecordError::PayloadSchema;
        return result;
    }
    result.valid = true;
    return result;
}

[[nodiscard]] ConfigurationDiagnostics InspectFlash(
    PersistentConfigurationImage& image_scratch) noexcept {
    const EvaluatedSlot a = Evaluate(SlotAddress(kSlotAOffset), image_scratch);
    const EvaluatedSlot b = Evaluate(SlotAddress(kSlotBOffset), image_scratch);
    ConfigurationDiagnostics diagnostics{};
    diagnostics.slot_a_valid = a.valid;
    diagnostics.slot_b_valid = b.valid;
    diagnostics.slot_a_error = a.record.error;
    diagnostics.slot_b_error = b.record.error;
    diagnostics.active_slot = SelectNewest(
        a.valid, a.record.view.revision, b.valid, b.record.view.revision);
    const EvaluatedSlot* selected = diagnostics.active_slot == SlotSelection::A
                                        ? &a
                                        : (diagnostics.active_slot == SlotSelection::B ? &b
                                                                                      : nullptr);
    if (selected != nullptr) {
        diagnostics.revision = selected->record.view.revision;
        diagnostics.format_version = selected->record.view.format_version;
        diagnostics.unknown_ids = selected->unknown_ids;
        diagnostics.migrated = selected->record.view.migrated;
        diagnostics.used_defaults = false;
        diagnostics.arming_blocked = false;
    }
    return diagnostics;
}

struct FlashWriteOperation final {
    std::uint32_t offset{0U};
    const std::uint8_t* data{nullptr};
    bool erase{true};
    bool second{false};
    std::uint32_t second_offset{0U};
};

void ExecuteFlashWrite(void* context) {
    auto* operation = static_cast<FlashWriteOperation*>(context);
    if (operation->erase) flash_range_erase(operation->offset, kConfigurationSlotBytes);
    flash_range_program(operation->offset, operation->data,
                        operation->erase ? kConfigurationSlotBytes : FLASH_PAGE_SIZE);
    if (operation->second) {
        flash_range_program(operation->second_offset, operation->data, FLASH_PAGE_SIZE);
    }
}

}  // namespace

ConfigurationDiagnostics FlashConfigurationBackend::Load(
    RamParameterRegistry& parameters,
    rc::RcConfigurationRegistry& rc_configuration) noexcept {
    ConfigurationDiagnostics diagnostics = InspectFlash(image_buffer_);
    const std::uint8_t* selected =
        diagnostics.active_slot == SlotSelection::A
            ? SlotAddress(kSlotAOffset)
            : (diagnostics.active_slot == SlotSelection::B
                   ? SlotAddress(kSlotBOffset)
                   : nullptr);
    std::uint32_t unknown_ids = 0U;
    const DecodeResult record = selected == nullptr
                                    ? DecodeResult{}
                                    : DecodeRecord(selected, kConfigurationSlotBytes);
    if (selected == nullptr || !record.valid ||
        !DecodeConfigurationPayload(record.view, image_buffer_, unknown_ids) ||
        !ApplyConfigurationImage(image_buffer_, parameters, rc_configuration)) {
        LoadDefaultConfigurationImage(image_buffer_);
        (void)ApplyConfigurationImage(image_buffer_, parameters, rc_configuration);
        diagnostics.active_slot = SlotSelection::None;
        diagnostics.revision = 0U;
        diagnostics.format_version = 0U;
        diagnostics.unknown_ids = 0U;
        diagnostics.migrated = false;
        diagnostics.used_defaults = true;
        diagnostics.arming_blocked = true;
    }
    return diagnostics;
}

Result<ConfigurationDiagnostics> FlashConfigurationBackend::Save(
    const RamParameterRegistry& parameters,
    const rc::RcConfigurationRegistry& rc_configuration,
    const ConfigurationDiagnostics& current) noexcept {
    CaptureConfigurationImage(parameters, rc_configuration, image_buffer_);
    std::size_t payload_length = 0U;
    if (!EncodeConfigurationPayload(image_buffer_, payload_buffer_.data(),
                                    payload_buffer_.size(), payload_length)) {
        return Result<ConfigurationDiagnostics>::Failure(ErrorCode::InvalidConfiguration);
    }
    const std::uint32_t next_revision = current.active_slot == SlotSelection::None
                                            ? 1U
                                            : current.revision + 1U;
    if (!EncodeRecord(slot_buffer_.data(), slot_buffer_.size(), kCurrentFormatVersion,
                      next_revision, payload_buffer_.data(), payload_length)) {
        return Result<ConfigurationDiagnostics>::Failure(ErrorCode::CapacityExhausted);
    }
    const std::uint32_t target_offset = current.active_slot == SlotSelection::A
                                            ? kSlotBOffset
                                            : kSlotAOffset;
    FlashWriteOperation operation{target_offset, slot_buffer_.data(), true, false, 0U};
    const int flash_result = flash_safe_execute(ExecuteFlashWrite, &operation, 1000U);
    if (flash_result != PICO_OK) {
        return Result<ConfigurationDiagnostics>::Failure(
            flash_result == PICO_ERROR_TIMEOUT ? ErrorCode::Timeout : ErrorCode::InternalFault);
    }
    ConfigurationDiagnostics diagnostics = InspectFlash(image_buffer_);
    diagnostics.last_flash_result = flash_result;
    if (diagnostics.active_slot == SlotSelection::None ||
        diagnostics.revision != next_revision) {
        return Result<ConfigurationDiagnostics>::Failure(ErrorCode::InvalidResponse);
    }
    return Result<ConfigurationDiagnostics>::Success(diagnostics);
}

Result<ConfigurationDiagnostics> FlashConfigurationBackend::CorruptForTest(
    CorruptTarget target) noexcept {
    slot_buffer_.fill(0xffU);
    slot_buffer_[0U] = 0U;
    const std::uint32_t first_offset = target == CorruptTarget::B ? kSlotBOffset : kSlotAOffset;
    FlashWriteOperation operation{first_offset, slot_buffer_.data(), false,
                                  target == CorruptTarget::Both, kSlotBOffset};
    const int flash_result = flash_safe_execute(ExecuteFlashWrite, &operation, 1000U);
    if (flash_result != PICO_OK) {
        return Result<ConfigurationDiagnostics>::Failure(
            flash_result == PICO_ERROR_TIMEOUT ? ErrorCode::Timeout : ErrorCode::InternalFault);
    }
    ConfigurationDiagnostics diagnostics = InspectFlash(image_buffer_);
    diagnostics.last_flash_result = flash_result;
    return Result<ConfigurationDiagnostics>::Success(diagnostics);
}

ConfigurationDiagnostics FlashConfigurationBackend::Inspect() noexcept {
    return InspectFlash(image_buffer_);
}

}  // namespace gasb::storage
