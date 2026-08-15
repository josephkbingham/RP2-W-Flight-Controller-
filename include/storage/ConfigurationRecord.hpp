#ifndef GASB_STORAGE_CONFIGURATION_RECORD_HPP
#define GASB_STORAGE_CONFIGURATION_RECORD_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace gasb::storage {

constexpr std::uint32_t kConfigurationMagic = 0x46433147U;  // "G1CF" little-endian.
// Version 7 adds the five Phase 10 MPU-9250 acquisition parameters. Older
// versions remain readable; missing fields receive defaults and set
// migration_pending.
constexpr std::uint16_t kCurrentFormatVersion = 7U;
constexpr std::uint16_t kOldestSupportedFormatVersion = 1U;
constexpr std::size_t kRecordHeaderBytes = 24U;
constexpr std::size_t kConfigurationSlotBytes = 4096U;

enum class CanonicalType : std::uint8_t {
    Unsigned32 = 1U,
    Boolean = 2U,
    String = 3U,
    SecretString = 4U,
    Unsigned16 = 5U,
};

struct RecordView final {
    const std::uint8_t* payload{nullptr};
    std::uint32_t payload_length{0U};
    std::uint32_t revision{0U};
    std::uint16_t format_version{0U};
    bool migrated{false};
};

enum class RecordError : std::uint8_t {
    None = 0U,
    Magic,
    Version,
    HeaderLength,
    PayloadLength,
    RevisionComplement,
    Crc,
    PayloadSchema,
};

struct DecodeResult final {
    RecordView view{};
    RecordError error{RecordError::Magic};
    bool valid{false};
};

enum class SlotSelection : std::uint8_t { None = 0U, A, B };

[[nodiscard]] constexpr std::uint16_t ReadU16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[0U]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1U]) << 8U));
}

[[nodiscard]] constexpr std::uint32_t ReadU32(const std::uint8_t* data) noexcept {
    return static_cast<std::uint32_t>(data[0U]) | (static_cast<std::uint32_t>(data[1U]) << 8U) |
           (static_cast<std::uint32_t>(data[2U]) << 16U) |
           (static_cast<std::uint32_t>(data[3U]) << 24U);
}

constexpr void WriteU16(std::uint8_t* data, std::uint16_t value) noexcept {
    data[0U] = static_cast<std::uint8_t>(value & 0xffU);
    data[1U] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
}

constexpr void WriteU32(std::uint8_t* data, std::uint32_t value) noexcept {
    data[0U] = static_cast<std::uint8_t>(value & 0xffU);
    data[1U] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
    data[2U] = static_cast<std::uint8_t>((value >> 16U) & 0xffU);
    data[3U] = static_cast<std::uint8_t>((value >> 24U) & 0xffU);
}

[[nodiscard]] constexpr std::uint32_t Crc32(const std::uint8_t* data, std::size_t length) noexcept {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t index = 0U; index < length; ++index) {
        crc ^= data[index];
        for (std::uint8_t bit = 0U; bit < 8U; ++bit) {
            const std::uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1U) ^ (0xedb88320U & mask);
        }
    }
    return ~crc;
}

class PayloadWriter final {
public:
    PayloadWriter(std::uint8_t* output, std::size_t capacity) noexcept
        : output_(output), capacity_(capacity) {}

    [[nodiscard]] bool Add(std::uint16_t id, CanonicalType type, const std::uint8_t* value,
                           std::uint8_t length) noexcept {
        const std::size_t required = 4U + length;
        if (!ok_ || output_ == nullptr || value == nullptr || size_ + required > capacity_) {
            ok_ = false;
            return false;
        }
        WriteU16(output_ + size_, id);
        output_[size_ + 2U] = static_cast<std::uint8_t>(type);
        output_[size_ + 3U] = length;
        for (std::size_t index = 0U; index < length; ++index) {
            output_[size_ + 4U + index] = value[index];
        }
        size_ += required;
        return true;
    }

    [[nodiscard]] bool AddU32(std::uint16_t id, std::uint32_t value) noexcept {
        std::array<std::uint8_t, 4U> encoded{};
        WriteU32(encoded.data(), value);
        return Add(id, CanonicalType::Unsigned32, encoded.data(), encoded.size());
    }

    [[nodiscard]] bool AddU16(std::uint16_t id, std::uint16_t value) noexcept {
        std::array<std::uint8_t, 2U> encoded{};
        WriteU16(encoded.data(), value);
        return Add(id, CanonicalType::Unsigned16, encoded.data(), encoded.size());
    }

    [[nodiscard]] bool AddBoolean(std::uint16_t id, bool value) noexcept {
        const std::uint8_t encoded = value ? 1U : 0U;
        return Add(id, CanonicalType::Boolean, &encoded, 1U);
    }

    [[nodiscard]] bool AddString(std::uint16_t id, CanonicalType type, const char* value,
                                 std::size_t length) noexcept {
        if (length > std::numeric_limits<std::uint8_t>::max()) {
            ok_ = false;
            return false;
        }
        return Add(id, type, reinterpret_cast<const std::uint8_t*>(value),
                   static_cast<std::uint8_t>(length));
    }

    [[nodiscard]] bool Ok() const noexcept {
        return ok_;
    }
    [[nodiscard]] std::size_t Size() const noexcept {
        return size_;
    }

private:
    std::uint8_t* output_{nullptr};
    std::size_t capacity_{0U};
    std::size_t size_{0U};
    bool ok_{true};
};

struct TlvView final {
    std::uint16_t id{0U};
    CanonicalType type{CanonicalType::Unsigned32};
    const std::uint8_t* value{nullptr};
    std::uint8_t length{0U};
};

class PayloadReader final {
public:
    PayloadReader(const std::uint8_t* payload, std::size_t length) noexcept
        : payload_(payload), length_(length) {}

    [[nodiscard]] bool Next(TlvView& output) noexcept {
        if (!ok_ || offset_ == length_)
            return false;
        if (payload_ == nullptr || length_ - offset_ < 4U) {
            ok_ = false;
            return false;
        }
        const std::uint8_t value_length = payload_[offset_ + 3U];
        if (length_ - offset_ - 4U < value_length) {
            ok_ = false;
            return false;
        }
        output.id = ReadU16(payload_ + offset_);
        output.type = static_cast<CanonicalType>(payload_[offset_ + 2U]);
        output.length = value_length;
        output.value = payload_ + offset_ + 4U;
        offset_ += 4U + value_length;
        return true;
    }

    [[nodiscard]] bool Ok() const noexcept {
        return ok_ && offset_ == length_;
    }

private:
    const std::uint8_t* payload_{nullptr};
    std::size_t length_{0U};
    std::size_t offset_{0U};
    bool ok_{true};
};

[[nodiscard]] inline bool EncodeRecord(std::uint8_t* slot, std::size_t slot_bytes,
                                       std::uint16_t format_version, std::uint32_t revision,
                                       const std::uint8_t* payload,
                                       std::size_t payload_length) noexcept {
    if (slot == nullptr || payload == nullptr || slot_bytes < kRecordHeaderBytes ||
        payload_length > slot_bytes - kRecordHeaderBytes ||
        payload_length > std::numeric_limits<std::uint32_t>::max()) {
        return false;
    }
    for (std::size_t index = 0U; index < slot_bytes; ++index) slot[index] = 0xffU;
    WriteU32(slot + 0U, kConfigurationMagic);
    WriteU16(slot + 4U, format_version);
    WriteU16(slot + 6U, static_cast<std::uint16_t>(kRecordHeaderBytes));
    WriteU32(slot + 8U, static_cast<std::uint32_t>(payload_length));
    WriteU32(slot + 12U, revision);
    WriteU32(slot + 16U, ~revision);
    for (std::size_t index = 0U; index < payload_length; ++index) {
        slot[kRecordHeaderBytes + index] = payload[index];
    }
    WriteU32(slot + 20U, Crc32(payload, payload_length));
    return true;
}

[[nodiscard]] inline DecodeResult DecodeRecord(const std::uint8_t* slot,
                                               std::size_t slot_bytes) noexcept {
    DecodeResult result{};
    if (slot == nullptr || slot_bytes < kRecordHeaderBytes ||
        ReadU32(slot + 0U) != kConfigurationMagic) {
        result.error = RecordError::Magic;
        return result;
    }
    const std::uint16_t version = ReadU16(slot + 4U);
    if (version < kOldestSupportedFormatVersion || version > kCurrentFormatVersion) {
        result.error = RecordError::Version;
        return result;
    }
    if (ReadU16(slot + 6U) != kRecordHeaderBytes) {
        result.error = RecordError::HeaderLength;
        return result;
    }
    const std::uint32_t payload_length = ReadU32(slot + 8U);
    if (payload_length > slot_bytes - kRecordHeaderBytes) {
        result.error = RecordError::PayloadLength;
        return result;
    }
    const std::uint32_t revision = ReadU32(slot + 12U);
    if (ReadU32(slot + 16U) != ~revision) {
        result.error = RecordError::RevisionComplement;
        return result;
    }
    const std::uint8_t* payload = slot + kRecordHeaderBytes;
    if (ReadU32(slot + 20U) != Crc32(payload, payload_length)) {
        result.error = RecordError::Crc;
        return result;
    }
    result.view = {payload, payload_length, revision, version, version != kCurrentFormatVersion};
    result.error = RecordError::None;
    result.valid = true;
    return result;
}

[[nodiscard]] constexpr bool RevisionNewer(std::uint32_t candidate,
                                           std::uint32_t reference) noexcept {
    const std::uint32_t distance = candidate - reference;
    return distance != 0U && distance < 0x80000000U;
}

[[nodiscard]] constexpr SlotSelection SelectNewest(bool a_valid, std::uint32_t a_revision,
                                                   bool b_valid,
                                                   std::uint32_t b_revision) noexcept {
    if (a_valid && b_valid) {
        return RevisionNewer(b_revision, a_revision) ? SlotSelection::B : SlotSelection::A;
    }
    if (a_valid)
        return SlotSelection::A;
    if (b_valid)
        return SlotSelection::B;
    return SlotSelection::None;
}

}  // namespace gasb::storage

#endif
