#ifndef GASB_STORAGE_FLASH_LAYOUT_HPP
#define GASB_STORAGE_FLASH_LAYOUT_HPP

#include <cstddef>
#include <cstdint>

#include "storage/ConfigurationRecord.hpp"

namespace gasb::storage {

constexpr std::uint32_t kExpectedFlashBytes = 4U * 1024U * 1024U;
constexpr std::uint32_t kActiveImageLimit = 2U * 1024U * 1024U;
constexpr std::uint32_t kFutureOtaOffset = kActiveImageLimit;
constexpr std::uint32_t kSlotAOffset =
    kExpectedFlashBytes - (2U * static_cast<std::uint32_t>(kConfigurationSlotBytes));
constexpr std::uint32_t kSlotBOffset =
    kExpectedFlashBytes - static_cast<std::uint32_t>(kConfigurationSlotBytes);
constexpr std::uint32_t kFutureOtaBytes = kSlotAOffset - kFutureOtaOffset;

static_assert(kConfigurationSlotBytes == 4096U, "configuration slot is one erase sector");
static_assert((kSlotAOffset % kConfigurationSlotBytes) == 0U, "slot A must be sector aligned");
static_assert((kSlotBOffset % kConfigurationSlotBytes) == 0U, "slot B must be sector aligned");
static_assert(kSlotAOffset + kConfigurationSlotBytes == kSlotBOffset,
              "configuration slots must be adjacent");
static_assert(kSlotBOffset + kConfigurationSlotBytes == kExpectedFlashBytes,
              "configuration slots must end at flash boundary");
static_assert(kFutureOtaBytes > 0U, "future OTA staging region must be nonempty");

}  // namespace gasb::storage

#endif
