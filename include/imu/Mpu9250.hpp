#ifndef GASB_IMU_MPU9250_HPP
#define GASB_IMU_MPU9250_HPP

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "utility/Snapshot.hpp"

namespace gasb::imu {

// MPU-9250 register addresses and values follow TDK InvenSense document
// RM-MPU-9250A-00 revision 1.6. The AK8963 sub-registers are accessed through
// the MPU's internal I2C master because the RP2350 host link is SPI.
constexpr std::uint8_t kSampleRateDividerRegister = 0x19U;
constexpr std::uint8_t kConfigRegister = 0x1aU;
constexpr std::uint8_t kGyroConfigRegister = 0x1bU;
constexpr std::uint8_t kAccelConfigRegister = 0x1cU;
constexpr std::uint8_t kAccelConfig2Register = 0x1dU;
constexpr std::uint8_t kI2cMasterControlRegister = 0x24U;
constexpr std::uint8_t kI2cSlave0AddressRegister = 0x25U;
constexpr std::uint8_t kI2cSlave0RegisterRegister = 0x26U;
constexpr std::uint8_t kI2cSlave0ControlRegister = 0x27U;
constexpr std::uint8_t kI2cSlave0DataOutRegister = 0x63U;
constexpr std::uint8_t kI2cMasterStatusRegister = 0x36U;
constexpr std::uint8_t kInterruptPinConfigRegister = 0x37U;
constexpr std::uint8_t kInterruptEnableRegister = 0x38U;
constexpr std::uint8_t kAccelOutputRegister = 0x3bU;
constexpr std::uint8_t kExternalSensorDataRegister = 0x49U;
constexpr std::uint8_t kUserControlRegister = 0x6aU;
constexpr std::uint8_t kPowerManagement1Register = 0x6bU;
constexpr std::uint8_t kPowerManagement2Register = 0x6cU;
constexpr std::uint8_t kWhoAmIRegister = 0x75U;

constexpr std::uint8_t kMpu9250WhoAmI = 0x71U;
constexpr std::uint8_t kMpu6500WhoAmI = 0x70U;
constexpr std::uint8_t kAk8963Address = 0x0cU;
constexpr std::uint8_t kAk8963WhoAmIRegister = 0x00U;
constexpr std::uint8_t kAk8963ExpectedWhoAmI = 0x48U;
constexpr std::uint8_t kAk8963Status1Register = 0x02U;
constexpr std::uint8_t kAk8963Control1Register = 0x0aU;
constexpr std::uint8_t kAk8963SensitivityRegister = 0x10U;
constexpr std::uint8_t kAk8963PowerDown = 0x00U;
constexpr std::uint8_t kAk8963FuseRom = 0x0fU;
constexpr std::uint8_t kAk8963Continuous100Hz16Bit = 0x16U;

constexpr std::uint32_t kResetDelayUs = 100'000U;
constexpr std::uint32_t kStartupDelayUs = 10'000U;
constexpr std::uint32_t kAuxiliaryDelayUs = 2'000U;
constexpr std::uint32_t kRetryDelayUs = 250'000U;
constexpr std::uint32_t kFailureLimit = 3U;
constexpr std::uint32_t kTargetPeriodUs = 1'000U;
constexpr std::size_t kMotionFrameBytes = 22U;

enum class BusResult : std::uint8_t { Ok = 0U, Timeout, Error };

class IRegisterBus {
public:
    virtual ~IRegisterBus() = default;
    virtual BusResult Read(std::uint8_t reg, std::uint8_t* data,
                           std::size_t length) noexcept = 0;
    virtual BusResult Write(std::uint8_t reg, std::uint8_t value) noexcept = 0;
    virtual void DelayMicroseconds(std::uint32_t duration_us) noexcept = 0;
    virtual BusResult Recover() noexcept = 0;
};

enum class DeviceState : std::uint8_t {
    NotPresent = 0U,
    Initializing,
    Ready,
    Degraded,
    Failed,
    Unrecognized,
};

enum class MagnetometerState : std::uint8_t {
    NotPresent = 0U,
    Ready,
    Failed,
};

[[nodiscard]] constexpr const char* ToString(DeviceState state) noexcept {
    switch (state) {
        case DeviceState::NotPresent: return "NOT_PRESENT";
        case DeviceState::Initializing: return "INITIALIZING";
        case DeviceState::Ready: return "READY";
        case DeviceState::Degraded: return "DEGRADED";
        case DeviceState::Failed: return "FAILED";
        case DeviceState::Unrecognized: return "UNRECOGNIZED";
    }
    return "UNKNOWN";
}

[[nodiscard]] constexpr const char* ToString(MagnetometerState state) noexcept {
    switch (state) {
        case MagnetometerState::NotPresent: return "NOT_PRESENT";
        case MagnetometerState::Ready: return "READY";
        case MagnetometerState::Failed: return "FAILED";
    }
    return "UNKNOWN";
}

struct Configuration final {
    std::uint32_t sample_rate_hz{1'000U};
    std::uint32_t gyro_range_dps{2'000U};
    std::uint32_t accel_range_g{8U};
    std::uint32_t dlpf_hz{92U};
    std::uint32_t stale_us{2'500U};
};

struct Reading final {
    std::array<float, 3U> accel_m_s2{};
    std::array<float, 3U> gyro_rad_s{};
    std::array<float, 3U> mag_u_t{};
    float temperature_c{0.0F};
    bool magnetometer_valid{false};
};

struct Counters final {
    std::uint32_t initialization_attempts{0U};
    std::uint32_t initializations{0U};
    std::uint32_t reinitializations{0U};
    std::uint32_t samples_ok{0U};
    std::uint32_t spi_errors{0U};
    std::uint32_t timeouts{0U};
    std::uint32_t bad_chip_ids{0U};
    std::uint32_t configuration_errors{0U};
    std::uint32_t sample_rejections{0U};
    std::uint32_t magnetometer_samples{0U};
    std::uint32_t magnetometer_overflows{0U};
    std::uint32_t recoveries{0U};
};

struct Status final {
    DeviceState state{DeviceState::NotPresent};
    MagnetometerState magnetometer_state{MagnetometerState::NotPresent};
    std::uint8_t who_am_i{0U};
    std::uint8_t magnetometer_who_am_i{0U};
    std::uint32_t consecutive_failures{0U};
    std::uint64_t next_attempt_us{0U};
    bool heading_available{false};
};

struct SampleValidation final {
    bool sequence_valid{false};
    bool dt_valid{false};
    bool fresh{false};
    bool accepted{false};
};

[[nodiscard]] constexpr bool ValidConfiguration(const Configuration& configuration) noexcept {
    const bool gyro = configuration.gyro_range_dps == 250U ||
                      configuration.gyro_range_dps == 500U ||
                      configuration.gyro_range_dps == 1'000U ||
                      configuration.gyro_range_dps == 2'000U;
    const bool accel = configuration.accel_range_g == 2U ||
                       configuration.accel_range_g == 4U ||
                       configuration.accel_range_g == 8U ||
                       configuration.accel_range_g == 16U;
    return configuration.sample_rate_hz == 1'000U && gyro && accel &&
           configuration.dlpf_hz == 92U && configuration.stale_us >= 1'200U &&
           configuration.stale_us <= 10'000U;
}

[[nodiscard]] constexpr std::uint8_t GyroConfigValue(std::uint32_t range_dps) noexcept {
    return range_dps == 250U   ? 0x00U
           : range_dps == 500U ? 0x08U
           : range_dps == 1'000U ? 0x10U
                                  : 0x18U;
}

[[nodiscard]] constexpr std::uint8_t AccelConfigValue(std::uint32_t range_g) noexcept {
    return range_g == 2U   ? 0x00U
           : range_g == 4U ? 0x08U
           : range_g == 8U ? 0x10U
                            : 0x18U;
}

[[nodiscard]] constexpr float GyroLsbPerDps(std::uint32_t range_dps) noexcept {
    return range_dps == 250U   ? 131.0F
           : range_dps == 500U ? 65.5F
           : range_dps == 1'000U ? 32.8F
                                  : 16.4F;
}

[[nodiscard]] constexpr float AccelLsbPerG(std::uint32_t range_g) noexcept {
    return range_g == 2U   ? 16'384.0F
           : range_g == 4U ? 8'192.0F
           : range_g == 8U ? 4'096.0F
                            : 2'048.0F;
}

[[nodiscard]] constexpr std::int16_t ReadBigEndianI16(const std::uint8_t* data) noexcept {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(data[0U]) << 8U) |
        static_cast<std::uint16_t>(data[1U])));
}

[[nodiscard]] constexpr std::int16_t ReadLittleEndianI16(const std::uint8_t* data) noexcept {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[0U]) |
        (static_cast<std::uint16_t>(data[1U]) << 8U)));
}

[[nodiscard]] inline Reading DecodeMotionFrame(
    const std::array<std::uint8_t, kMotionFrameBytes>& frame,
    const Configuration& configuration,
    const std::array<std::uint8_t, 3U>& magnetometer_adjustment,
    bool magnetometer_present) noexcept {
    constexpr float kGravityMps2 = 9.80665F;
    constexpr float kRadiansPerDegree = 0.01745329251994329577F;
    Reading reading{};
    const float accel_scale = kGravityMps2 / AccelLsbPerG(configuration.accel_range_g);
    const float gyro_scale = kRadiansPerDegree / GyroLsbPerDps(configuration.gyro_range_dps);
    for (std::size_t axis = 0U; axis < 3U; ++axis) {
        reading.accel_m_s2[axis] =
            static_cast<float>(ReadBigEndianI16(frame.data() + axis * 2U)) * accel_scale;
        reading.gyro_rad_s[axis] =
            static_cast<float>(ReadBigEndianI16(frame.data() + 8U + axis * 2U)) * gyro_scale;
    }
    reading.temperature_c =
        static_cast<float>(ReadBigEndianI16(frame.data() + 6U)) / 333.87F + 21.0F;
    const bool ready = (frame[14U] & 0x01U) != 0U;
    const bool overflow = (frame[21U] & 0x08U) != 0U;
    reading.magnetometer_valid = magnetometer_present && ready && !overflow;
    if (reading.magnetometer_valid) {
        for (std::size_t axis = 0U; axis < 3U; ++axis) {
            const float adjustment =
                (static_cast<float>(magnetometer_adjustment[axis]) - 128.0F) / 256.0F + 1.0F;
            reading.mag_u_t[axis] =
                static_cast<float>(ReadLittleEndianI16(frame.data() + 15U + axis * 2U)) *
                0.15F * adjustment;
        }
    }
    return reading;
}

[[nodiscard]] constexpr SampleValidation ValidateSample(
    const Snapshot<Reading>& previous, const Snapshot<Reading>& current,
    std::uint64_t now_us, std::uint32_t stale_us) noexcept {
    SampleValidation result{};
    result.sequence_valid = previous.sequence == 0U || current.sequence == previous.sequence + 1U;
    if (previous.sequence == 0U) {
        result.dt_valid = true;
    } else if (current.timestamp_us > previous.timestamp_us) {
        const std::uint64_t dt_us = current.timestamp_us - previous.timestamp_us;
        result.dt_valid = dt_us >= 500U && dt_us <= stale_us;
    }
    result.fresh = now_us >= current.timestamp_us && now_us - current.timestamp_us <= stale_us;
    result.accepted = current.validity == Validity::Valid && result.sequence_valid &&
                      result.dt_valid && result.fresh;
    return result;
}

struct TimingStatistics final {
    std::uint32_t irq_count{0U};
    std::uint32_t sample_count{0U};
    std::uint32_t notification_overruns{0U};
    std::uint32_t deadline_misses{0U};
    std::uint32_t period_us{0U};
    std::uint32_t period_min_us{0U};
    std::uint32_t period_max_us{0U};
    std::uint32_t jitter_max_us{0U};
    std::uint32_t execution_us{0U};
    std::uint32_t execution_max_us{0U};
    std::uint32_t irq_to_read_us{0U};
    std::uint32_t irq_to_read_max_us{0U};
};

class TimingAccumulator final {
public:
    void Reset(std::uint32_t absolute_irq_count = 0U) noexcept {
        statistics_ = {};
        irq_base_ = absolute_irq_count;
        last_irq_us_ = 0U;
    }

    void Record(std::uint32_t absolute_irq_count, std::uint32_t notification_count,
                std::uint64_t irq_us, std::uint64_t start_us,
                std::uint64_t end_us, bool sample_accepted) noexcept {
        statistics_.irq_count = absolute_irq_count - irq_base_;
        if (sample_accepted) Increment(statistics_.sample_count);
        if (notification_count > 1U) {
            Add(statistics_.notification_overruns, notification_count - 1U);
            Add(statistics_.deadline_misses, notification_count - 1U);
        }
        if (last_irq_us_ != 0U && irq_us >= last_irq_us_) {
            const std::uint32_t period = SaturateU32(irq_us - last_irq_us_);
            statistics_.period_us = period;
            if (statistics_.period_min_us == 0U || period < statistics_.period_min_us) {
                statistics_.period_min_us = period;
            }
            if (period > statistics_.period_max_us) statistics_.period_max_us = period;
            const std::uint32_t jitter = period > kTargetPeriodUs
                                             ? period - kTargetPeriodUs
                                             : kTargetPeriodUs - period;
            if (jitter > statistics_.jitter_max_us) statistics_.jitter_max_us = jitter;
            if (period > kTargetPeriodUs + kTargetPeriodUs / 2U) {
                Increment(statistics_.deadline_misses);
            }
        }
        last_irq_us_ = irq_us;
        const std::uint32_t execution = end_us >= start_us ? SaturateU32(end_us - start_us) : 0U;
        statistics_.execution_us = execution;
        if (execution > statistics_.execution_max_us) statistics_.execution_max_us = execution;
        if (execution > kTargetPeriodUs) Increment(statistics_.deadline_misses);
        const std::uint32_t latency = start_us >= irq_us ? SaturateU32(start_us - irq_us) : 0U;
        statistics_.irq_to_read_us = latency;
        if (latency > statistics_.irq_to_read_max_us) statistics_.irq_to_read_max_us = latency;
    }

    [[nodiscard]] TimingStatistics Statistics() const noexcept { return statistics_; }

private:
    static void Increment(std::uint32_t& value) noexcept {
        if (value != UINT32_MAX) ++value;
    }
    static void Add(std::uint32_t& value, std::uint32_t amount) noexcept {
        value = UINT32_MAX - value < amount ? UINT32_MAX : value + amount;
    }
    [[nodiscard]] static constexpr std::uint32_t SaturateU32(std::uint64_t value) noexcept {
        return value > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(value);
    }

    TimingStatistics statistics_{};
    std::uint32_t irq_base_{0U};
    std::uint64_t last_irq_us_{0U};
};

class IImu {
public:
    virtual ~IImu() = default;
    virtual bool Initialize(const Configuration& configuration,
                            std::uint64_t now_us) noexcept = 0;
    virtual bool Acquire(const Configuration& configuration,
                         std::uint64_t timestamp_us) noexcept = 0;
    [[nodiscard]] virtual bool Ready() const noexcept = 0;
    [[nodiscard]] virtual bool CanAttempt(std::uint64_t now_us) const noexcept = 0;
    [[nodiscard]] virtual Snapshot<Reading> Latest() const noexcept = 0;
    [[nodiscard]] virtual Status DriverStatus() const noexcept = 0;
    [[nodiscard]] virtual Counters DriverCounters() const noexcept = 0;
};

class Mpu9250 final : public IImu {
public:
    explicit Mpu9250(IRegisterBus& bus) noexcept : bus_(bus) {}

    bool Initialize(const Configuration& configuration,
                    std::uint64_t now_us) noexcept override {
        if (!CanAttempt(now_us)) return false;
        Increment(counters_.initialization_attempts);
        status_.state = DeviceState::Initializing;
        if (!ValidConfiguration(configuration)) {
            Increment(counters_.configuration_errors);
            status_.state = DeviceState::Failed;
            status_.next_attempt_us = now_us + kRetryDelayUs;
            return false;
        }

        std::uint8_t who_am_i = 0U;
        if (!Read(kWhoAmIRegister, &who_am_i, 1U, now_us)) return false;
        status_.who_am_i = who_am_i;
        if (who_am_i != kMpu9250WhoAmI && who_am_i != kMpu6500WhoAmI) {
            Increment(counters_.bad_chip_ids);
            status_.state = who_am_i == 0U || who_am_i == 0xffU
                                ? DeviceState::NotPresent
                                : DeviceState::Unrecognized;
            status_.next_attempt_us = now_us + kRetryDelayUs;
            return false;
        }

        if (!Write(kPowerManagement1Register, 0x80U, now_us)) return false;
        bus_.DelayMicroseconds(kResetDelayUs);
        if (!Read(kWhoAmIRegister, &who_am_i, 1U, now_us) ||
            (who_am_i != kMpu9250WhoAmI && who_am_i != kMpu6500WhoAmI)) {
            Increment(counters_.bad_chip_ids);
            status_.state = DeviceState::Unrecognized;
            status_.next_attempt_us = now_us + kRetryDelayUs;
            return false;
        }
        status_.who_am_i = who_am_i;
        const struct RegisterValue final {
            std::uint8_t reg;
            std::uint8_t value;
        } setup[] = {
            {kPowerManagement1Register, 0x01U},
            {kPowerManagement2Register, 0x00U},
            {kSampleRateDividerRegister, 0x00U},
            {kConfigRegister, 0x02U},
            {kGyroConfigRegister, GyroConfigValue(configuration.gyro_range_dps)},
            {kAccelConfigRegister, AccelConfigValue(configuration.accel_range_g)},
            {kAccelConfig2Register, 0x02U},
            // Enable the auxiliary I2C master and disable the primary I2C
            // slave interface because the host connection is SPI.
            {kUserControlRegister, 0x30U},
            {kI2cMasterControlRegister, 0x0dU},
            {kInterruptPinConfigRegister, 0x10U},
            {kInterruptEnableRegister, 0x01U},
        };
        for (const auto& item : setup) {
            if (!Write(item.reg, item.value, now_us)) return false;
        }
        bus_.DelayMicroseconds(kStartupDelayUs);
        for (const auto& item : setup) {
            std::uint8_t readback = 0U;
            if (!Read(item.reg, &readback, 1U, now_us) || readback != item.value) {
                Increment(counters_.configuration_errors);
                status_.state = DeviceState::Failed;
                status_.next_attempt_us = now_us + kRetryDelayUs;
                initialized_ = false;
                return false;
            }
        }

        const std::uint32_t failures_before_magnetometer = status_.consecutive_failures;
        ConfigureMagnetometer(now_us);
        // An auxiliary-device NACK is an honest "magnetometer absent" result,
        // but an SPI transport failure during auxiliary setup invalidates the
        // whole initialization attempt. Do not overwrite that failure with a
        // misleading primary-device READY state.
        if (status_.consecutive_failures != failures_before_magnetometer) {
            initialized_ = false;
            status_.state = DeviceState::Failed;
            status_.next_attempt_us = now_us + kRetryDelayUs;
            return false;
        }
        latest_ = {};
        latest_.validity = Validity::Initializing;
        status_.state = DeviceState::Ready;
        status_.consecutive_failures = 0U;
        status_.next_attempt_us = 0U;
        initialized_ = true;
        if (ever_initialized_) Increment(counters_.reinitializations);
        ever_initialized_ = true;
        Increment(counters_.initializations);
        return true;
    }

    bool Acquire(const Configuration& configuration,
                 std::uint64_t timestamp_us) noexcept override {
        if (!initialized_ || !ValidConfiguration(configuration)) return false;
        std::array<std::uint8_t, kMotionFrameBytes> frame{};
        if (!Read(kAccelOutputRegister, frame.data(), frame.size(), timestamp_us)) return false;
        Snapshot<Reading> next{};
        next.value = DecodeMotionFrame(frame, configuration, magnetometer_adjustment_,
                                       status_.magnetometer_state == MagnetometerState::Ready);
        next.timestamp_us = timestamp_us;
        next.sequence = latest_.sequence + 1U;
        next.validity = Validity::Valid;
        const auto validation = ValidateSample(latest_, next, timestamp_us, configuration.stale_us);
        if (!validation.accepted) {
            next.validity = Validity::Invalid;
            Increment(counters_.sample_rejections);
            latest_ = next;
            return false;
        }
        if (status_.magnetometer_state == MagnetometerState::Ready) {
            if ((frame[21U] & 0x08U) != 0U) Increment(counters_.magnetometer_overflows);
            if (next.value.magnetometer_valid) Increment(counters_.magnetometer_samples);
        }
        latest_ = next;
        status_.state = DeviceState::Ready;
        status_.consecutive_failures = 0U;
        Increment(counters_.samples_ok);
        return true;
    }

    [[nodiscard]] bool Ready() const noexcept override { return initialized_; }
    [[nodiscard]] bool CanAttempt(std::uint64_t now_us) const noexcept override {
        return !initialized_ && now_us >= status_.next_attempt_us;
    }
    [[nodiscard]] Snapshot<Reading> Latest() const noexcept override { return latest_; }
    [[nodiscard]] Status DriverStatus() const noexcept override { return status_; }
    [[nodiscard]] Counters DriverCounters() const noexcept override { return counters_; }

private:
    static void Increment(std::uint32_t& value) noexcept {
        if (value != UINT32_MAX) ++value;
    }

    bool Read(std::uint8_t reg, std::uint8_t* data, std::size_t length,
              std::uint64_t now_us) noexcept {
        const BusResult result = bus_.Read(reg, data, length);
        if (result == BusResult::Ok) return true;
        RecordBusFailure(result, now_us);
        return false;
    }

    bool Write(std::uint8_t reg, std::uint8_t value, std::uint64_t now_us) noexcept {
        const BusResult result = bus_.Write(reg, value);
        if (result == BusResult::Ok) return true;
        RecordBusFailure(result, now_us);
        return false;
    }

    void RecordBusFailure(BusResult result, std::uint64_t now_us) noexcept {
        if (result == BusResult::Timeout) {
            Increment(counters_.timeouts);
        } else {
            Increment(counters_.spi_errors);
        }
        Increment(status_.consecutive_failures);
        status_.state = status_.consecutive_failures >= kFailureLimit
                            ? DeviceState::Failed
                            : DeviceState::Degraded;
        if (status_.consecutive_failures >= kFailureLimit) {
            initialized_ = false;
            status_.next_attempt_us = now_us + kRetryDelayUs;
            if (bus_.Recover() == BusResult::Ok) Increment(counters_.recoveries);
        }
    }

    bool AuxiliaryWrite(std::uint8_t reg, std::uint8_t value,
                        std::uint64_t now_us) noexcept {
        return Write(kI2cSlave0ControlRegister, 0x00U, now_us) &&
               Write(kI2cSlave0AddressRegister, kAk8963Address, now_us) &&
               Write(kI2cSlave0RegisterRegister, reg, now_us) &&
               Write(kI2cSlave0DataOutRegister, value, now_us) &&
               Write(kI2cSlave0ControlRegister, 0x81U, now_us) &&
               DelayAndCheckAuxiliary(now_us);
    }

    bool AuxiliaryRead(std::uint8_t reg, std::uint8_t* data, std::size_t length,
                       std::uint64_t now_us) noexcept {
        if (data == nullptr || length == 0U || length > 15U ||
            !Write(kI2cSlave0ControlRegister, 0x00U, now_us) ||
            !Write(kI2cSlave0AddressRegister,
                   static_cast<std::uint8_t>(0x80U | kAk8963Address), now_us) ||
            !Write(kI2cSlave0RegisterRegister, reg, now_us) ||
            !Write(kI2cSlave0ControlRegister,
                   static_cast<std::uint8_t>(0x80U | length), now_us) ||
            !DelayAndCheckAuxiliary(now_us)) {
            return false;
        }
        return Read(kExternalSensorDataRegister, data, length, now_us);
    }

    bool DelayAndCheckAuxiliary(std::uint64_t now_us) noexcept {
        bus_.DelayMicroseconds(kAuxiliaryDelayUs);
        std::uint8_t status = 0U;
        return Read(kI2cMasterStatusRegister, &status, 1U, now_us) &&
               (status & 0x01U) == 0U;
    }

    void ConfigureMagnetometer(std::uint64_t now_us) noexcept {
        status_.magnetometer_state = MagnetometerState::NotPresent;
        status_.magnetometer_who_am_i = 0U;
        status_.heading_available = false;
        magnetometer_adjustment_.fill(128U);
        std::uint8_t who_am_i = 0U;
        if (!AuxiliaryWrite(kAk8963Control1Register, kAk8963PowerDown, now_us) ||
            !AuxiliaryRead(kAk8963WhoAmIRegister, &who_am_i, 1U, now_us)) {
            status_.magnetometer_state = MagnetometerState::NotPresent;
            return;
        }
        status_.magnetometer_who_am_i = who_am_i;
        if (who_am_i != kAk8963ExpectedWhoAmI) {
            status_.magnetometer_state = MagnetometerState::NotPresent;
            (void)Write(kI2cSlave0ControlRegister, 0x00U, now_us);
            return;
        }
        if (!AuxiliaryWrite(kAk8963Control1Register, kAk8963FuseRom, now_us) ||
            !AuxiliaryRead(kAk8963SensitivityRegister, magnetometer_adjustment_.data(),
                           magnetometer_adjustment_.size(), now_us) ||
            !AuxiliaryWrite(kAk8963Control1Register, kAk8963PowerDown, now_us) ||
            !AuxiliaryWrite(kAk8963Control1Register, kAk8963Continuous100Hz16Bit, now_us) ||
            !Write(kI2cSlave0AddressRegister,
                   static_cast<std::uint8_t>(0x80U | kAk8963Address), now_us) ||
            !Write(kI2cSlave0RegisterRegister, kAk8963Status1Register, now_us) ||
            !Write(kI2cSlave0ControlRegister, 0x88U, now_us)) {
            status_.magnetometer_state = MagnetometerState::Failed;
            return;
        }
        status_.magnetometer_state = MagnetometerState::Ready;
        status_.heading_available = true;
    }

    IRegisterBus& bus_;
    Snapshot<Reading> latest_{};
    Status status_{};
    Counters counters_{};
    std::array<std::uint8_t, 3U> magnetometer_adjustment_{128U, 128U, 128U};
    bool initialized_{false};
    bool ever_initialized_{false};
};

}  // namespace gasb::imu

#endif
