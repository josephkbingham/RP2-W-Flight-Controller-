#ifndef GASB_TELEMETRY_CRSF_TELEMETRY_HPP
#define GASB_TELEMETRY_CRSF_TELEMETRY_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "rc/Crsf.hpp"

namespace gasb::telemetry {

// CRSF broadcast telemetry uses the serial sync byte in byte zero. The frame
// length covers type + payload + CRC, and the CRC covers only type + payload.
constexpr std::uint8_t kSyncByte = rc::kFlightControllerAddress;
constexpr std::uint8_t kGpsType = 0x02U;
constexpr std::uint8_t kBatteryType = 0x08U;
constexpr std::uint8_t kAttitudeType = 0x1eU;
constexpr std::uint8_t kFlightModeType = 0x21U;
constexpr std::size_t kBatteryPayloadBytes = 8U;
constexpr std::size_t kGpsPayloadBytes = 15U;
constexpr std::size_t kAttitudePayloadBytes = 6U;
constexpr std::size_t kMaximumFlightModeCharacters = 15U;
constexpr std::uint32_t kByteBudgetPerSecond = 1000U;

struct Frame final {
    std::array<std::uint8_t, rc::kMaximumFrameBytes> bytes{};
    std::size_t size{0U};
};

struct BatteryData final {
    std::uint32_t voltage_mv{0U};
    std::uint32_t current_ma{0U};
    std::uint32_t capacity_used_mah{0U};
    std::uint8_t remaining_percent{0U};
};

struct GpsData final {
    std::int32_t latitude_deg_e7{0};
    std::int32_t longitude_deg_e7{0};
    std::uint32_t ground_speed_mm_s{0U};
    std::uint32_t course_mdeg{0U};
    std::int32_t altitude_mm{0};
    std::uint8_t satellites{0U};
};

struct AttitudeData final {
    std::int16_t pitch_rad_e4{0};
    std::int16_t roll_rad_e4{0};
    std::int16_t yaw_rad_e4{0};
};

[[nodiscard]] constexpr std::uint16_t ReadBigU16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[0U]) << 8U) |
                                      static_cast<std::uint16_t>(data[1U]));
}

[[nodiscard]] constexpr std::uint32_t ReadBigU32(const std::uint8_t* data) noexcept {
    return (static_cast<std::uint32_t>(data[0U]) << 24U) |
           (static_cast<std::uint32_t>(data[1U]) << 16U) |
           (static_cast<std::uint32_t>(data[2U]) << 8U) |
           static_cast<std::uint32_t>(data[3U]);
}

constexpr void WriteBigU16(std::uint8_t* data, std::uint16_t value) noexcept {
    data[0U] = static_cast<std::uint8_t>(value >> 8U);
    data[1U] = static_cast<std::uint8_t>(value);
}

constexpr void WriteBigU24(std::uint8_t* data, std::uint32_t value) noexcept {
    data[0U] = static_cast<std::uint8_t>(value >> 16U);
    data[1U] = static_cast<std::uint8_t>(value >> 8U);
    data[2U] = static_cast<std::uint8_t>(value);
}

constexpr void WriteBigU32(std::uint8_t* data, std::uint32_t value) noexcept {
    data[0U] = static_cast<std::uint8_t>(value >> 24U);
    data[1U] = static_cast<std::uint8_t>(value >> 16U);
    data[2U] = static_cast<std::uint8_t>(value >> 8U);
    data[3U] = static_cast<std::uint8_t>(value);
}

[[nodiscard]] constexpr std::uint16_t SaturateU16(std::uint64_t value) noexcept {
    return value > UINT16_MAX ? UINT16_MAX : static_cast<std::uint16_t>(value);
}

[[nodiscard]] constexpr std::uint8_t EstimateRemainingPercent(
    std::uint32_t per_cell_mv, std::uint32_t empty_per_cell_mv) noexcept {
    constexpr std::uint32_t kFullPerCellMv = 4200U;
    if (empty_per_cell_mv >= kFullPerCellMv || per_cell_mv <= empty_per_cell_mv) return 0U;
    if (per_cell_mv >= kFullPerCellMv) return 100U;
    return static_cast<std::uint8_t>(
        ((per_cell_mv - empty_per_cell_mv) * 100U +
         (kFullPerCellMv - empty_per_cell_mv) / 2U) /
        (kFullPerCellMv - empty_per_cell_mv));
}

[[nodiscard]] inline bool EncodeBroadcast(std::uint8_t type, const std::uint8_t* payload,
                                          std::size_t payload_size, Frame& frame) noexcept {
    const std::size_t total_size = payload_size + 4U;
    if (payload == nullptr || total_size > frame.bytes.size() || payload_size > 60U) return false;
    frame.bytes[0U] = kSyncByte;
    frame.bytes[1U] = static_cast<std::uint8_t>(payload_size + 2U);
    frame.bytes[2U] = type;
    std::memcpy(frame.bytes.data() + 3U, payload, payload_size);
    frame.bytes[total_size - 1U] = rc::Crc8(frame.bytes.data() + 2U, payload_size + 1U);
    frame.size = total_size;
    return true;
}

[[nodiscard]] inline bool EncodeBattery(const BatteryData& value, Frame& frame) noexcept {
    std::array<std::uint8_t, kBatteryPayloadBytes> payload{};
    // Legacy EdgeTX/ExpressLRS scaling is 0.1 V and 0.1 A per count.
    WriteBigU16(payload.data(),
                SaturateU16((static_cast<std::uint64_t>(value.voltage_mv) + 50U) / 100U));
    WriteBigU16(payload.data() + 2U,
                SaturateU16((static_cast<std::uint64_t>(value.current_ma) + 50U) / 100U));
    const std::uint32_t capacity =
        value.capacity_used_mah > 0x00ffffffU ? 0x00ffffffU : value.capacity_used_mah;
    WriteBigU24(payload.data() + 4U, capacity);
    payload[7U] = value.remaining_percent > 100U ? 100U : value.remaining_percent;
    return EncodeBroadcast(kBatteryType, payload.data(), payload.size(), frame);
}

[[nodiscard]] inline bool EncodeGps(const GpsData& value, Frame& frame) noexcept {
    std::array<std::uint8_t, kGpsPayloadBytes> payload{};
    WriteBigU32(payload.data(), static_cast<std::uint32_t>(value.latitude_deg_e7));
    WriteBigU32(payload.data() + 4U, static_cast<std::uint32_t>(value.longitude_deg_e7));
    // mm/s -> 0.1 km/h: 1 m/s = 36 counts.
    WriteBigU16(payload.data() + 8U,
                SaturateU16((static_cast<std::uint64_t>(value.ground_speed_mm_s) * 36U + 500U) /
                            1000U));
    WriteBigU16(payload.data() + 10U,
                SaturateU16((static_cast<std::uint64_t>(value.course_mdeg) + 5U) / 10U));
    std::int64_t altitude_m = value.altitude_mm >= 0
                                  ? (static_cast<std::int64_t>(value.altitude_mm) + 500) / 1000
                                  : (static_cast<std::int64_t>(value.altitude_mm) - 500) / 1000;
    altitude_m += 1000;
    if (altitude_m < 0) altitude_m = 0;
    if (altitude_m > UINT16_MAX) altitude_m = UINT16_MAX;
    WriteBigU16(payload.data() + 12U, static_cast<std::uint16_t>(altitude_m));
    payload[14U] = value.satellites;
    return EncodeBroadcast(kGpsType, payload.data(), payload.size(), frame);
}

[[nodiscard]] inline bool EncodeAttitude(const AttitudeData& value, Frame& frame) noexcept {
    std::array<std::uint8_t, kAttitudePayloadBytes> payload{};
    WriteBigU16(payload.data(), static_cast<std::uint16_t>(value.pitch_rad_e4));
    WriteBigU16(payload.data() + 2U, static_cast<std::uint16_t>(value.roll_rad_e4));
    WriteBigU16(payload.data() + 4U, static_cast<std::uint16_t>(value.yaw_rad_e4));
    return EncodeBroadcast(kAttitudeType, payload.data(), payload.size(), frame);
}

[[nodiscard]] inline bool EncodeFlightMode(const char* mode, Frame& frame) noexcept {
    if (mode == nullptr) return false;
    std::size_t length = 0U;
    while (length <= kMaximumFlightModeCharacters && mode[length] != '\0') ++length;
    if (length == 0U || length > kMaximumFlightModeCharacters) return false;
    std::array<std::uint8_t, kMaximumFlightModeCharacters + 1U> payload{};
    std::memcpy(payload.data(), mode, length);
    return EncodeBroadcast(kFlightModeType, payload.data(), length + 1U, frame);
}

[[nodiscard]] inline bool ValidFrame(const Frame& frame, std::uint8_t type,
                                     std::size_t payload_size) noexcept {
    return frame.size == payload_size + 4U && frame.bytes[0U] == kSyncByte &&
           frame.bytes[1U] == payload_size + 2U && frame.bytes[2U] == type &&
           frame.bytes[frame.size - 1U] == rc::Crc8(frame.bytes.data() + 2U, payload_size + 1U);
}

[[nodiscard]] inline bool DecodeBattery(const Frame& frame, BatteryData& value) noexcept {
    if (!ValidFrame(frame, kBatteryType, kBatteryPayloadBytes)) return false;
    const std::uint8_t* payload = frame.bytes.data() + 3U;
    value.voltage_mv = static_cast<std::uint32_t>(ReadBigU16(payload)) * 100U;
    value.current_ma = static_cast<std::uint32_t>(ReadBigU16(payload + 2U)) * 100U;
    value.capacity_used_mah = (static_cast<std::uint32_t>(payload[4U]) << 16U) |
                              (static_cast<std::uint32_t>(payload[5U]) << 8U) |
                              static_cast<std::uint32_t>(payload[6U]);
    value.remaining_percent = payload[7U];
    return true;
}

[[nodiscard]] inline bool DecodeGps(const Frame& frame, GpsData& value) noexcept {
    if (!ValidFrame(frame, kGpsType, kGpsPayloadBytes)) return false;
    const std::uint8_t* payload = frame.bytes.data() + 3U;
    value.latitude_deg_e7 = static_cast<std::int32_t>(ReadBigU32(payload));
    value.longitude_deg_e7 = static_cast<std::int32_t>(ReadBigU32(payload + 4U));
    value.ground_speed_mm_s =
        (static_cast<std::uint32_t>(ReadBigU16(payload + 8U)) * 1000U + 18U) / 36U;
    value.course_mdeg = static_cast<std::uint32_t>(ReadBigU16(payload + 10U)) * 10U;
    value.altitude_mm =
        (static_cast<std::int32_t>(ReadBigU16(payload + 12U)) - 1000) * 1000;
    value.satellites = payload[14U];
    return true;
}

[[nodiscard]] inline bool DecodeAttitude(const Frame& frame, AttitudeData& value) noexcept {
    if (!ValidFrame(frame, kAttitudeType, kAttitudePayloadBytes)) return false;
    const std::uint8_t* payload = frame.bytes.data() + 3U;
    value.pitch_rad_e4 = static_cast<std::int16_t>(ReadBigU16(payload));
    value.roll_rad_e4 = static_cast<std::int16_t>(ReadBigU16(payload + 2U));
    value.yaw_rad_e4 = static_cast<std::int16_t>(ReadBigU16(payload + 4U));
    return true;
}

[[nodiscard]] inline bool DecodeFlightMode(const Frame& frame, char* output,
                                           std::size_t capacity) noexcept {
    if (frame.size < 5U || frame.bytes[2U] != kFlightModeType || output == nullptr ||
        capacity == 0U || frame.bytes[1U] + 2U != frame.size ||
        frame.bytes[frame.size - 1U] != rc::Crc8(frame.bytes.data() + 2U, frame.size - 3U)) {
        return false;
    }
    const std::size_t payload_size = frame.size - 4U;
    if (payload_size < 2U || frame.bytes[3U + payload_size - 1U] != 0U ||
        payload_size > capacity) {
        return false;
    }
    std::memcpy(output, frame.bytes.data() + 3U, payload_size);
    return true;
}

struct RateConfiguration final {
    std::uint32_t battery_hz{2U};
    std::uint32_t gps_hz{2U};
    std::uint32_t flight_mode_hz{1U};
    std::uint32_t attitude_hz{0U};
};

struct Sources final {
    BatteryData battery{};
    GpsData gps{};
    AttitudeData attitude{};
    const char* flight_mode{"DISARMED"};
    bool battery_valid{false};
    bool gps_valid{false};
    bool attitude_valid{false};
};

struct Counters final {
    std::uint32_t frames_queued{0U};
    std::uint32_t bytes_queued{0U};
    std::uint32_t battery_frames{0U};
    std::uint32_t gps_frames{0U};
    std::uint32_t flight_mode_frames{0U};
    std::uint32_t attitude_frames{0U};
    std::uint32_t invalid_source_skips{0U};
    std::uint32_t queue_full{0U};
    std::uint32_t budget_deferrals{0U};
    std::uint32_t encoding_errors{0U};
};

class IFrameSink {
public:
    virtual ~IFrameSink() = default;
    virtual bool TrySend(const Frame& frame) noexcept = 0;
};

class Scheduler final {
public:
    [[nodiscard]] bool Run(std::uint64_t now_us, const RateConfiguration& configuration,
                           const Sources& sources, IFrameSink& sink) noexcept {
        RefreshBudgetWindow(now_us);
        const std::array<std::uint32_t, 4U> rates{
            configuration.battery_hz, configuration.gps_hz,
            configuration.flight_mode_hz, configuration.attitude_hz};
        for (std::size_t examined = 0U; examined < rates.size(); ++examined) {
            const std::size_t sensor = (next_sensor_ + examined) % rates.size();
            const std::uint32_t rate = rates[sensor];
            if (rate == 0U || (next_due_us_[sensor] != 0U && now_us < next_due_us_[sensor])) {
                continue;
            }
            Frame frame{};
            bool valid_source = true;
            bool encoded = false;
            switch (sensor) {
                case 0U:
                    valid_source = sources.battery_valid;
                    if (valid_source) encoded = EncodeBattery(sources.battery, frame);
                    break;
                case 1U:
                    valid_source = sources.gps_valid;
                    if (valid_source) encoded = EncodeGps(sources.gps, frame);
                    break;
                case 2U:
                    encoded = EncodeFlightMode(sources.flight_mode, frame);
                    break;
                case 3U:
                    valid_source = sources.attitude_valid;
                    if (valid_source) encoded = EncodeAttitude(sources.attitude, frame);
                    break;
                default:
                    break;
            }
            next_sensor_ = (sensor + 1U) % rates.size();
            const std::uint64_t period_us = 1'000'000U / rate;
            next_due_us_[sensor] =
                now_us > UINT64_MAX - period_us ? UINT64_MAX : now_us + period_us;
            if (!valid_source) {
                Increment(counters_.invalid_source_skips);
                continue;
            }
            if (!encoded) {
                Increment(counters_.encoding_errors);
                continue;
            }
            if (frame.size > kByteBudgetPerSecond - bytes_this_window_) {
                Increment(counters_.budget_deferrals);
                continue;
            }
            if (!sink.TrySend(frame)) {
                Increment(counters_.queue_full);
                // The transport is congested. Stop immediately instead of
                // trying more due sensors in the same RC-task iteration.
                return false;
            }
            bytes_this_window_ += static_cast<std::uint32_t>(frame.size);
            Increment(counters_.frames_queued);
            AddSaturated(counters_.bytes_queued, static_cast<std::uint32_t>(frame.size));
            switch (sensor) {
                case 0U: Increment(counters_.battery_frames); break;
                case 1U: Increment(counters_.gps_frames); break;
                case 2U: Increment(counters_.flight_mode_frames); break;
                case 3U: Increment(counters_.attitude_frames); break;
                default: break;
            }
            return true;
        }
        return false;
    }

    [[nodiscard]] const Counters& SchedulerCounters() const noexcept { return counters_; }
    [[nodiscard]] std::uint32_t BytesThisWindow() const noexcept { return bytes_this_window_; }

private:
    static void Increment(std::uint32_t& value) noexcept {
        if (value != UINT32_MAX) ++value;
    }

    static void AddSaturated(std::uint32_t& value, std::uint32_t increment) noexcept {
        value = increment > UINT32_MAX - value ? UINT32_MAX : value + increment;
    }

    void RefreshBudgetWindow(std::uint64_t now_us) noexcept {
        if (!budget_initialized_ || now_us < budget_window_start_us_ ||
            now_us - budget_window_start_us_ >= 1'000'000U) {
            budget_initialized_ = true;
            budget_window_start_us_ = now_us;
            bytes_this_window_ = 0U;
        }
    }

    std::array<std::uint64_t, 4U> next_due_us_{};
    Counters counters_{};
    std::uint64_t budget_window_start_us_{0U};
    std::uint32_t bytes_this_window_{0U};
    std::size_t next_sensor_{0U};
    bool budget_initialized_{false};
};

}  // namespace gasb::telemetry

#endif
