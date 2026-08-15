#ifndef GASB_RC_CRSF_HPP
#define GASB_RC_CRSF_HPP

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "utility/Snapshot.hpp"

namespace gasb::rc {

constexpr std::uint8_t kFlightControllerAddress = 0xC8U;
constexpr std::uint8_t kLinkStatisticsType = 0x14U;
constexpr std::uint8_t kChannelsPackedType = 0x16U;
constexpr std::size_t kChannelCount = 16U;
constexpr std::size_t kPackedChannelBytes = 22U;
constexpr std::size_t kMaximumFrameBytes = 64U;
constexpr std::uint16_t kMinimumCrsfTicks = 172U;
constexpr std::uint16_t kCenterCrsfTicks = 992U;
constexpr std::uint16_t kMaximumCrsfTicks = 1811U;

enum class ReportedMode : std::uint8_t { Low = 0, Middle, High };

struct ChannelCalibration final {
    std::int16_t minimum_us{1000};
    std::int16_t center_us{1500};
    std::int16_t maximum_us{2000};
    std::uint8_t deadband_us{0U};
    bool reversed{false};
    float expo{0.0F};
};

struct ChannelMap final {
    std::uint8_t roll{1U};
    std::uint8_t pitch{2U};
    std::uint8_t throttle{3U};
    std::uint8_t yaw{4U};
    std::uint8_t arm{5U};
    std::uint8_t mode{6U};
};

struct Configuration final {
    ChannelMap map{};
    std::array<ChannelCalibration, kChannelCount> channels{};
    std::uint16_t arm_high_us{1600U};
    std::uint16_t arm_low_us{1400U};
    std::uint16_t mode_low_us{1300U};
    std::uint16_t mode_high_us{1700U};
};

struct MappedControls final {
    float roll{0.0F};
    float pitch{0.0F};
    float throttle{0.0F};
    float yaw{0.0F};
    bool arm_high{false};
    ReportedMode mode{ReportedMode::Middle};
};

struct ChannelData final {
    std::array<std::uint16_t, kChannelCount> ticks{};
    std::array<std::int16_t, kChannelCount> microseconds{};
    std::array<float, kChannelCount> normalized{};
    MappedControls mapped{};
};

struct LinkStatistics final {
    std::int16_t uplink_rssi_ant1_dbm{0};
    std::int16_t uplink_rssi_ant2_dbm{0};
    std::uint8_t uplink_link_quality_pct{0U};
    std::int8_t uplink_snr_db{0};
    std::uint8_t active_antenna{0U};
    std::uint8_t rf_mode{0U};
    std::uint8_t tx_power{0U};
    std::int16_t downlink_rssi_dbm{0};
    std::uint8_t downlink_link_quality_pct{0U};
    std::int8_t downlink_snr_db{0};
};

struct ParserCounters final {
    std::uint32_t frames_ok{0U};
    std::uint32_t rc_frames{0U};
    std::uint32_t link_frames{0U};
    std::uint32_t crc_errors{0U};
    std::uint32_t length_errors{0U};
    std::uint32_t resyncs{0U};
    std::uint32_t range_rejections{0U};
};

[[nodiscard]] constexpr std::uint8_t Crc8(const std::uint8_t* data,
                                          std::size_t length) noexcept {
    std::uint8_t crc = 0U;
    for (std::size_t index = 0U; index < length; ++index) {
        crc ^= data[index];
        for (std::uint8_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 0x80U) != 0U
                      ? static_cast<std::uint8_t>((crc << 1U) ^ 0xD5U)
                      : static_cast<std::uint8_t>(crc << 1U);
        }
    }
    return crc;
}

[[nodiscard]] constexpr std::int16_t TicksToMicroseconds(std::uint16_t ticks) noexcept {
    const std::int32_t scaled =
        (static_cast<std::int32_t>(ticks) - static_cast<std::int32_t>(kCenterCrsfTicks)) * 5;
    const std::int32_t rounded = scaled >= 0 ? (scaled + 4) / 8 : (scaled - 4) / 8;
    return static_cast<std::int16_t>(1500 + rounded);
}

[[nodiscard]] inline bool UnpackChannels(
    const std::uint8_t* payload,
    std::array<std::uint16_t, kChannelCount>& channels) noexcept {
    if (payload == nullptr) return false;
    for (std::size_t channel = 0U; channel < kChannelCount; ++channel) {
        std::uint16_t value = 0U;
        const std::size_t first_bit = channel * 11U;
        for (std::size_t bit = 0U; bit < 11U; ++bit) {
            const std::size_t packed_bit = first_bit + bit;
            const std::uint8_t source = payload[packed_bit / 8U];
            if ((source & (1U << (packed_bit % 8U))) != 0U) {
                value = static_cast<std::uint16_t>(value | (1U << bit));
            }
        }
        channels[channel] = value;
    }
    return true;
}

[[nodiscard]] constexpr bool ValidMap(const ChannelMap& map) noexcept {
    const std::array<std::uint8_t, 6U> values{
        map.roll, map.pitch, map.throttle, map.yaw, map.arm, map.mode};
    for (std::size_t index = 0U; index < values.size(); ++index) {
        if (values[index] == 0U || values[index] > kChannelCount) return false;
        for (std::size_t other = index + 1U; other < values.size(); ++other) {
            if (values[index] == values[other]) return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool ValidCalibration(const ChannelCalibration& calibration) noexcept {
    const std::int16_t lower_span = calibration.center_us - calibration.minimum_us;
    const std::int16_t upper_span = calibration.maximum_us - calibration.center_us;
    return calibration.minimum_us >= 800 && calibration.maximum_us <= 2200 &&
           lower_span > 0 && upper_span > 0 &&
           calibration.deadband_us < static_cast<std::uint16_t>(lower_span) &&
           calibration.deadband_us < static_cast<std::uint16_t>(upper_span) &&
           calibration.expo >= 0.0F && calibration.expo <= 0.8F;
}

[[nodiscard]] inline float Normalize(std::int16_t microseconds,
                                     const ChannelCalibration& calibration) noexcept {
    const std::int32_t offset = static_cast<std::int32_t>(microseconds) - calibration.center_us;
    const std::int32_t magnitude = offset < 0 ? -offset : offset;
    if (magnitude <= calibration.deadband_us) return 0.0F;

    const std::int32_t available = offset < 0
                                       ? calibration.center_us - calibration.minimum_us
                                       : calibration.maximum_us - calibration.center_us;
    const std::int32_t adjusted = magnitude - calibration.deadband_us;
    const std::int32_t adjusted_span = available - calibration.deadband_us;
    float normalized = static_cast<float>(adjusted) / static_cast<float>(adjusted_span);
    if (normalized > 1.0F) normalized = 1.0F;
    if (offset < 0) normalized = -normalized;
    if (calibration.reversed) normalized = -normalized;
    const float curved = normalized * normalized * normalized;
    return normalized * (1.0F - calibration.expo) + curved * calibration.expo;
}

[[nodiscard]] constexpr bool ChannelsWithinRange(
    const std::array<std::int16_t, kChannelCount>& microseconds) noexcept {
    for (const auto value : microseconds) {
        if (value < 800 || value > 2200) return false;
    }
    return true;
}

[[nodiscard]] inline bool LinkLost(const Snapshot<ChannelData>& channels,
                                   std::uint64_t now_us,
                                   std::uint32_t timeout_ms) noexcept {
    return channels.validity != Validity::Valid || now_us < channels.timestamp_us ||
           (now_us - channels.timestamp_us) >= static_cast<std::uint64_t>(timeout_ms) * 1000U;
}

class CrsfParser final {
  public:
    [[nodiscard]] bool SetConfiguration(const Configuration& configuration) noexcept {
        if (!ValidMap(configuration.map) ||
            configuration.arm_low_us >= configuration.arm_high_us ||
            configuration.mode_low_us >= configuration.mode_high_us) {
            return false;
        }
        for (const auto& channel : configuration.channels) {
            if (!ValidCalibration(channel)) return false;
        }
        configuration_ = configuration;
        return true;
    }

    void Feed(std::uint8_t byte, std::uint64_t now_us) noexcept {
        if (candidate_size_ == candidate_.size()) {
            Increment(counters_.resyncs);
            RemovePrefix(1U);
        }
        candidate_[candidate_size_++] = byte;
        Process(now_us);
    }

    [[nodiscard]] const Snapshot<ChannelData>& Channels() const noexcept { return channels_; }
    [[nodiscard]] const Snapshot<LinkStatistics>& Link() const noexcept { return link_; }
    [[nodiscard]] const ParserCounters& Counters() const noexcept { return counters_; }

  private:
    static void Increment(std::uint32_t& counter) noexcept {
        if (counter != std::numeric_limits<std::uint32_t>::max()) ++counter;
    }

    void RemovePrefix(std::size_t count) noexcept {
        if (count >= candidate_size_) {
            candidate_size_ = 0U;
            return;
        }
        const std::size_t remaining = candidate_size_ - count;
        std::memmove(candidate_.data(), candidate_.data() + count, remaining);
        candidate_size_ = remaining;
    }

    void Process(std::uint64_t now_us) noexcept {
        while (candidate_size_ > 0U) {
            std::size_t destination = 0U;
            while (destination < candidate_size_ &&
                   candidate_[destination] != kFlightControllerAddress) {
                ++destination;
            }
            if (destination == candidate_size_) {
                Increment(counters_.resyncs);
                candidate_size_ = 0U;
                return;
            }
            if (destination > 0U) {
                Increment(counters_.resyncs);
                RemovePrefix(destination);
            }
            if (candidate_size_ < 2U) return;

            const std::uint8_t length = candidate_[1U];
            if (length < 2U || length > (kMaximumFrameBytes - 2U)) {
                Increment(counters_.length_errors);
                Increment(counters_.resyncs);
                RemovePrefix(1U);
                continue;
            }
            const std::size_t total = static_cast<std::size_t>(length) + 2U;
            if (candidate_size_ < total) return;

            const std::uint8_t expected_crc = candidate_[total - 1U];
            const std::uint8_t actual_crc = Crc8(candidate_.data() + 2U, length - 1U);
            if (actual_crc != expected_crc) {
                Increment(counters_.crc_errors);
                Increment(counters_.resyncs);
                RemovePrefix(1U);
                continue;
            }

            Increment(counters_.frames_ok);
            Dispatch(length, now_us);
            RemovePrefix(total);
        }
    }

    void Dispatch(std::uint8_t length, std::uint64_t now_us) noexcept {
        const std::uint8_t type = candidate_[2U];
        const std::size_t payload_length = static_cast<std::size_t>(length) - 2U;
        const std::uint8_t* payload = candidate_.data() + 3U;
        if (type == kChannelsPackedType) {
            if (payload_length != kPackedChannelBytes) {
                Increment(counters_.length_errors);
                return;
            }
            DecodeChannels(payload, now_us);
        } else if (type == kLinkStatisticsType) {
            if (payload_length != 10U) {
                Increment(counters_.length_errors);
                return;
            }
            DecodeLink(payload, now_us);
        }
    }

    void DecodeChannels(const std::uint8_t* payload, std::uint64_t now_us) noexcept {
        Snapshot<ChannelData> next{};
        if (!UnpackChannels(payload, next.value.ticks)) return;
        for (std::size_t index = 0U; index < kChannelCount; ++index) {
            const std::int16_t microseconds = TicksToMicroseconds(next.value.ticks[index]);
            next.value.microseconds[index] = microseconds;
            next.value.normalized[index] = Normalize(microseconds, configuration_.channels[index]);
        }
        if (!ChannelsWithinRange(next.value.microseconds)) {
            Increment(counters_.range_rejections);
            return;
        }
        const auto mapped = [this](std::uint8_t channel) {
            return static_cast<std::size_t>(channel - 1U);
        };
        next.value.mapped.roll = next.value.normalized[mapped(configuration_.map.roll)];
        next.value.mapped.pitch = next.value.normalized[mapped(configuration_.map.pitch)];
        next.value.mapped.throttle = next.value.normalized[mapped(configuration_.map.throttle)];
        next.value.mapped.yaw = next.value.normalized[mapped(configuration_.map.yaw)];
        const std::int16_t arm_us =
            next.value.microseconds[mapped(configuration_.map.arm)];
        next.value.mapped.arm_high = channels_.validity == Validity::Valid
                                          ? channels_.value.mapped.arm_high
                                          : false;
        if (arm_us >= configuration_.arm_high_us) {
            next.value.mapped.arm_high = true;
        } else if (arm_us <= configuration_.arm_low_us) {
            next.value.mapped.arm_high = false;
        }
        const std::int16_t mode_us = next.value.microseconds[mapped(configuration_.map.mode)];
        next.value.mapped.mode = mode_us < configuration_.mode_low_us
                                     ? ReportedMode::Low
                                     : (mode_us > configuration_.mode_high_us
                                            ? ReportedMode::High
                                            : ReportedMode::Middle);
        next.timestamp_us = now_us;
        next.sequence = channels_.sequence + 1U;
        next.validity = Validity::Valid;
        channels_ = next;
        Increment(counters_.rc_frames);
    }

    void DecodeLink(const std::uint8_t* payload, std::uint64_t now_us) noexcept {
        Snapshot<LinkStatistics> next{};
        next.value.uplink_rssi_ant1_dbm = -static_cast<std::int16_t>(payload[0U]);
        next.value.uplink_rssi_ant2_dbm = -static_cast<std::int16_t>(payload[1U]);
        next.value.uplink_link_quality_pct = payload[2U];
        next.value.uplink_snr_db = static_cast<std::int8_t>(payload[3U]);
        next.value.active_antenna = payload[4U];
        next.value.rf_mode = payload[5U];
        next.value.tx_power = payload[6U];
        next.value.downlink_rssi_dbm = -static_cast<std::int16_t>(payload[7U]);
        next.value.downlink_link_quality_pct = payload[8U];
        next.value.downlink_snr_db = static_cast<std::int8_t>(payload[9U]);
        next.timestamp_us = now_us;
        next.sequence = link_.sequence + 1U;
        next.validity = Validity::Valid;
        link_ = next;
        Increment(counters_.link_frames);
    }

    Configuration configuration_{};
    std::array<std::uint8_t, kMaximumFrameBytes> candidate_{};
    std::size_t candidate_size_{0U};
    Snapshot<ChannelData> channels_{};
    Snapshot<LinkStatistics> link_{};
    ParserCounters counters_{};
};

}  // namespace gasb::rc

#endif
