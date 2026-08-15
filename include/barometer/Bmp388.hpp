#ifndef GASB_BAROMETER_BMP388_HPP
#define GASB_BAROMETER_BMP388_HPP

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "utility/Snapshot.hpp"

namespace gasb::barometer {

// Register addresses and scaling follow Bosch BMP388 datasheet revision 1.7
// and Bosch's BMP3 SensorAPI. Keeping them here also makes the native fake-bus
// tests exercise the exact transactions used by the target driver.
constexpr std::uint8_t kPrimaryAddress = 0x76U;
constexpr std::uint8_t kSecondaryAddress = 0x77U;
constexpr std::uint8_t kExpectedChipId = 0x50U;
constexpr std::uint8_t kChipIdRegister = 0x00U;
constexpr std::uint8_t kErrorRegister = 0x02U;
constexpr std::uint8_t kStatusRegister = 0x03U;
constexpr std::uint8_t kDataRegister = 0x04U;
constexpr std::uint8_t kPowerControlRegister = 0x1bU;
constexpr std::uint8_t kOversamplingRegister = 0x1cU;
constexpr std::uint8_t kOdrRegister = 0x1dU;
constexpr std::uint8_t kConfigRegister = 0x1fU;
constexpr std::uint8_t kCommandRegister = 0x7eU;
constexpr std::uint8_t kCalibrationRegister = 0x31U;
constexpr std::size_t kCalibrationLength = 21U;
constexpr std::uint8_t kDataReadyMask = 0x60U;
constexpr std::uint8_t kCommandReadyMask = 0x10U;
constexpr std::uint8_t kSensorErrorMask = 0x07U;
constexpr std::uint8_t kSoftResetCommand = 0xb6U;
constexpr std::uint32_t kSoftResetDelayUs = 2'000U;
constexpr std::uint32_t kRetryUs = 250'000U;
constexpr std::uint32_t kAbsentRetryUs = 1'000'000U;
constexpr std::uint32_t kFailureLimit = 3U;
constexpr std::uint32_t kMaximumPressureRatePaPerSecond = 25'000U;
constexpr std::size_t kNoiseWindowSamples = 250U;

enum class BusResult : std::uint8_t { Ok = 0U, Timeout, Error };

class IRegisterBus {
public:
    virtual ~IRegisterBus() = default;
    virtual BusResult Read(std::uint8_t address, std::uint8_t reg, std::uint8_t* data,
                           std::size_t length) noexcept = 0;
    virtual BusResult Write(std::uint8_t address, std::uint8_t reg, std::uint8_t value) noexcept = 0;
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

struct Configuration final {
    std::uint32_t odr_hz{50U};
    std::uint32_t iir_coefficient{3U};
    // 4x pressure + 1x temperature is the highest datasheet profile
    // comfortably inside a 20 ms (50 Hz) conversion period.
    std::uint32_t pressure_oversampling{4U};
    std::uint32_t temperature_oversampling{1U};
    std::uint32_t stale_ms{200U};
};

struct Reading final {
    std::int32_t pressure_centi_pa{0};
    std::int32_t temperature_milli_c{0};
    std::int32_t relative_altitude_mm{0};
    std::uint32_t raw_pressure{0U};
    std::uint32_t raw_temperature{0U};
    std::uint8_t address{0U};
    std::uint8_t chip_id{0U};
};

struct Counters final {
    std::uint32_t initialization_attempts{0U};
    std::uint32_t initializations{0U};
    std::uint32_t samples_ok{0U};
    std::uint32_t not_ready{0U};
    std::uint32_t bus_errors{0U};
    std::uint32_t timeouts{0U};
    std::uint32_t bad_chip_ids{0U};
    std::uint32_t configuration_errors{0U};
    std::uint32_t plausibility_rejections{0U};
    std::uint32_t jump_rejections{0U};
    std::uint32_t recoveries{0U};
};

struct Status final {
    DeviceState state{DeviceState::NotPresent};
    std::uint8_t address{0U};
    std::uint8_t chip_id{0U};
    std::uint32_t consecutive_failures{0U};
    std::uint64_t last_attempt_us{0U};
    // Last values observed directly in the BMP388. These readbacks make a
    // stopped conversion loop diagnosable without attaching a logic analyzer.
    std::uint8_t sensor_status{0U};
    std::uint8_t error_register{0U};
    std::uint8_t power_control{0U};
    std::uint8_t oversampling{0U};
    std::uint8_t odr{0U};
    std::uint8_t config{0U};
};

struct Calibration final {
    double par_t1{0.0};
    double par_t2{0.0};
    double par_t3{0.0};
    double par_p1{0.0};
    double par_p2{0.0};
    double par_p3{0.0};
    double par_p4{0.0};
    double par_p5{0.0};
    double par_p6{0.0};
    double par_p7{0.0};
    double par_p8{0.0};
    double par_p9{0.0};
    double par_p10{0.0};
    double par_p11{0.0};
};

struct Compensated final {
    double pressure_pa{0.0};
    double temperature_c{0.0};
};

[[nodiscard]] constexpr std::uint16_t U16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(data[0U]) |
        (static_cast<std::uint32_t>(data[1U]) << 8U));
}

[[nodiscard]] constexpr std::int16_t I16(const std::uint8_t* data) noexcept {
    return static_cast<std::int16_t>(U16(data));
}

[[nodiscard]] inline Calibration ParseCalibration(
    const std::array<std::uint8_t, kCalibrationLength>& data) noexcept {
    Calibration calibration{};
    calibration.par_t1 = static_cast<double>(U16(data.data())) * 256.0;
    calibration.par_t2 = static_cast<double>(U16(data.data() + 2U)) / 1'073'741'824.0;
    calibration.par_t3 = static_cast<double>(static_cast<std::int8_t>(data[4U])) /
                         281'474'976'710'656.0;
    calibration.par_p1 = (static_cast<double>(I16(data.data() + 5U)) - 16'384.0) /
                         1'048'576.0;
    calibration.par_p2 = (static_cast<double>(I16(data.data() + 7U)) - 16'384.0) /
                         536'870'912.0;
    calibration.par_p3 = static_cast<double>(static_cast<std::int8_t>(data[9U])) /
                         4'294'967'296.0;
    calibration.par_p4 = static_cast<double>(static_cast<std::int8_t>(data[10U])) /
                         137'438'953'472.0;
    calibration.par_p5 = static_cast<double>(U16(data.data() + 11U)) * 8.0;
    calibration.par_p6 = static_cast<double>(U16(data.data() + 13U)) / 64.0;
    calibration.par_p7 = static_cast<double>(static_cast<std::int8_t>(data[15U])) / 256.0;
    calibration.par_p8 = static_cast<double>(static_cast<std::int8_t>(data[16U])) / 32'768.0;
    calibration.par_p9 = static_cast<double>(I16(data.data() + 17U)) /
                         281'474'976'710'656.0;
    calibration.par_p10 = static_cast<double>(static_cast<std::int8_t>(data[19U])) /
                          281'474'976'710'656.0;
    calibration.par_p11 = static_cast<double>(static_cast<std::int8_t>(data[20U])) /
                          36'893'488'147'419'103'232.0;
    return calibration;
}

[[nodiscard]] inline Compensated Compensate(const Calibration& calibration,
                                             std::uint32_t raw_pressure,
                                             std::uint32_t raw_temperature) noexcept {
    // These are Bosch's floating-point compensation equations, expressed with
    // named powers so the target does not need the generic pow() routine here.
    const double temperature_delta =
        static_cast<double>(raw_temperature) - calibration.par_t1;
    const double temperature_delta2 = temperature_delta * temperature_delta;
    const double t_lin = temperature_delta * calibration.par_t2 +
                         temperature_delta2 * calibration.par_t3;
    const double t2 = t_lin * t_lin;
    const double t3 = t2 * t_lin;
    const double pressure = static_cast<double>(raw_pressure);
    const double pressure2 = pressure * pressure;
    const double pressure3 = pressure2 * pressure;
    const double offset = calibration.par_p5 + calibration.par_p6 * t_lin +
                          calibration.par_p7 * t2 + calibration.par_p8 * t3;
    const double sensitivity =
        pressure * (calibration.par_p1 + calibration.par_p2 * t_lin +
                    calibration.par_p3 * t2 + calibration.par_p4 * t3);
    const double nonlinearity =
        pressure2 * (calibration.par_p9 + calibration.par_p10 * t_lin) +
        pressure3 * calibration.par_p11;
    return {offset + sensitivity + nonlinearity, t_lin};
}

[[nodiscard]] inline std::int32_t RelativeAltitudeMm(std::int32_t pressure_centi_pa,
                                                     std::int32_t reference_centi_pa) noexcept {
    if (pressure_centi_pa <= 0 || reference_centi_pa <= 0) return 0;
    const double ratio = static_cast<double>(pressure_centi_pa) /
                         static_cast<double>(reference_centi_pa);
    const double altitude_m = 44'330.0 * (1.0 - std::pow(ratio, 0.19029495718363465));
    const double altitude_mm = altitude_m * 1000.0;
    if (altitude_mm > static_cast<double>(INT32_MAX)) return INT32_MAX;
    if (altitude_mm < static_cast<double>(INT32_MIN)) return INT32_MIN;
    return static_cast<std::int32_t>(std::llround(altitude_mm));
}

[[nodiscard]] constexpr bool ValidOdr(std::uint32_t value) noexcept {
    return value == 25U || value == 50U || value == 100U;
}

[[nodiscard]] constexpr bool ValidIir(std::uint32_t value) noexcept {
    return value == 0U || value == 1U || value == 3U || value == 7U || value == 15U ||
           value == 31U || value == 63U || value == 127U;
}

[[nodiscard]] constexpr bool ValidOversampling(std::uint32_t value) noexcept {
    return value == 1U || value == 2U || value == 4U || value == 8U || value == 16U ||
           value == 32U;
}

[[nodiscard]] constexpr std::uint8_t OdrCode(std::uint32_t value) noexcept {
    return value == 100U ? 1U : value == 50U ? 2U : 3U;
}

[[nodiscard]] constexpr std::uint8_t IirCode(std::uint32_t value) noexcept {
    return value == 0U   ? 0U
           : value == 1U ? 1U
           : value == 3U ? 2U
           : value == 7U ? 3U
           : value == 15U ? 4U
           : value == 31U ? 5U
           : value == 63U ? 6U
                          : 7U;
}

[[nodiscard]] constexpr std::uint8_t OversamplingCode(std::uint32_t value) noexcept {
    return value == 1U   ? 0U
           : value == 2U ? 1U
           : value == 4U ? 2U
           : value == 8U ? 3U
           : value == 16U ? 4U
                          : 5U;
}

class PressureNoiseWindow final {
public:
    void Add(std::int32_t pressure_centi_pa) noexcept {
        values_[next_] = pressure_centi_pa;
        next_ = (next_ + 1U) % values_.size();
        if (count_ < values_.size()) ++count_;
    }

    [[nodiscard]] std::uint32_t RmsCentiPa() const noexcept {
        if (count_ < 2U) return 0U;
        double sum = 0.0;
        for (std::size_t index = 0U; index < count_; ++index) {
            sum += static_cast<double>(values_[index]);
        }
        const double mean = sum / static_cast<double>(count_);
        double squared = 0.0;
        for (std::size_t index = 0U; index < count_; ++index) {
            const double delta = static_cast<double>(values_[index]) - mean;
            squared += delta * delta;
        }
        const double rms = std::sqrt(squared / static_cast<double>(count_));
        return rms >= static_cast<double>(UINT32_MAX)
                   ? UINT32_MAX
                   : static_cast<std::uint32_t>(std::llround(rms));
    }

    [[nodiscard]] std::size_t Count() const noexcept { return count_; }

    void Reset() noexcept {
        values_.fill(0);
        next_ = 0U;
        count_ = 0U;
    }

private:
    std::array<std::int32_t, kNoiseWindowSamples> values_{};
    std::size_t next_{0U};
    std::size_t count_{0U};
};

class IBarometer {
public:
    virtual ~IBarometer() = default;
    virtual bool Poll(const Configuration& configuration, std::uint64_t now_us) noexcept = 0;
    virtual bool Zero() noexcept = 0;
    [[nodiscard]] virtual Snapshot<Reading> Latest() const noexcept = 0;
    [[nodiscard]] virtual Status DriverStatus() const noexcept = 0;
    [[nodiscard]] virtual Counters DriverCounters() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t NoiseCentiPaRms() const noexcept = 0;
    [[nodiscard]] virtual std::size_t NoiseSampleCount() const noexcept = 0;
};

class Bmp388 final : public IBarometer {
public:
    explicit Bmp388(IRegisterBus& bus) noexcept : bus_(bus) {}

    bool Poll(const Configuration& configuration, std::uint64_t now_us) noexcept override {
        if (!initialized_) {
            if (now_us < next_attempt_us_) return false;
            const AttemptResult attempt = TryInitialize(configuration, now_us);
            if (attempt == AttemptResult::Ready) return false;
            if (attempt == AttemptResult::Unrecognized) {
                status_.state = DeviceState::Unrecognized;
                next_attempt_us_ = now_us + kAbsentRetryUs;
                return false;
            }
            if (!ever_initialized_) {
                status_.state = DeviceState::NotPresent;
                next_attempt_us_ = now_us + kAbsentRetryUs;
            } else {
                RecordFailure(attempt == AttemptResult::Timeout ? BusResult::Timeout
                                                                 : BusResult::Error,
                              now_us);
            }
            return false;
        }

        std::uint8_t sensor_status = 0U;
        const BusResult status_result =
            bus_.Read(status_.address, kStatusRegister, &sensor_status, 1U);
        if (status_result != BusResult::Ok) {
            RecordFailure(status_result, now_us);
            return false;
        }
        status_.sensor_status = sensor_status;
        if ((sensor_status & kDataReadyMask) != kDataReadyMask) {
            Increment(counters_.not_ready);
            // Refresh the mode/configuration readbacks about once per second
            // while conversions are stalled. A BMP388 forced-mode conversion
            // automatically returns PWR_CTRL to sleep, whereas normal mode
            // must retain 0x33; that distinction is essential bench evidence.
            if (++not_ready_diagnostic_count_ >= 50U) {
                not_ready_diagnostic_count_ = 0U;
                (void)ReadDiagnosticRegisters(status_.address);
            }
            return false;
        }
        not_ready_diagnostic_count_ = 0U;

        std::array<std::uint8_t, 6U> data{};
        const BusResult data_result =
            bus_.Read(status_.address, kDataRegister, data.data(), data.size());
        if (data_result != BusResult::Ok) {
            RecordFailure(data_result, now_us);
            return false;
        }
        const std::uint32_t raw_pressure = U24(data.data());
        const std::uint32_t raw_temperature = U24(data.data() + 3U);
        const Compensated compensated =
            Compensate(calibration_, raw_pressure, raw_temperature);
        if (!Plausible(compensated)) {
            Increment(counters_.plausibility_rejections);
            RecordDataRejection();
            return false;
        }
        const std::int32_t pressure_centi_pa =
            static_cast<std::int32_t>(std::llround(compensated.pressure_pa * 100.0));
        if (latest_.validity == Validity::Valid && now_us > latest_.timestamp_us) {
            const std::uint64_t elapsed_us = now_us - latest_.timestamp_us;
            const std::uint64_t delta = pressure_centi_pa >= latest_.value.pressure_centi_pa
                                            ? static_cast<std::uint64_t>(
                                                  pressure_centi_pa -
                                                  latest_.value.pressure_centi_pa)
                                            : static_cast<std::uint64_t>(
                                                  latest_.value.pressure_centi_pa -
                                                  pressure_centi_pa);
            const std::uint64_t rate_pa_s = delta * 10'000U / elapsed_us;
            if (rate_pa_s > kMaximumPressureRatePaPerSecond) {
                Increment(counters_.jump_rejections);
                RecordDataRejection();
                return false;
            }
        }

        if (reference_pressure_centi_pa_ == 0) reference_pressure_centi_pa_ = pressure_centi_pa;
        Reading reading{};
        reading.pressure_centi_pa = pressure_centi_pa;
        reading.temperature_milli_c =
            static_cast<std::int32_t>(std::llround(compensated.temperature_c * 1000.0));
        reading.relative_altitude_mm =
            RelativeAltitudeMm(pressure_centi_pa, reference_pressure_centi_pa_);
        reading.raw_pressure = raw_pressure;
        reading.raw_temperature = raw_temperature;
        reading.address = status_.address;
        reading.chip_id = status_.chip_id;
        latest_.value = reading;
        latest_.timestamp_us = now_us;
        Increment(latest_.sequence);
        latest_.validity = Validity::Valid;
        noise_.Add(pressure_centi_pa);
        Increment(counters_.samples_ok);
        status_.consecutive_failures = 0U;
        status_.state = DeviceState::Ready;
        return true;
    }

    bool Zero() noexcept override {
        if (latest_.validity != Validity::Valid) return false;
        reference_pressure_centi_pa_ = latest_.value.pressure_centi_pa;
        latest_.value.relative_altitude_mm = 0;
        noise_.Reset();
        return true;
    }

    [[nodiscard]] Snapshot<Reading> Latest() const noexcept override { return latest_; }
    [[nodiscard]] Status DriverStatus() const noexcept override { return status_; }
    [[nodiscard]] Counters DriverCounters() const noexcept override { return counters_; }
    [[nodiscard]] std::uint32_t NoiseCentiPaRms() const noexcept override {
        return noise_.RmsCentiPa();
    }
    [[nodiscard]] std::size_t NoiseSampleCount() const noexcept override {
        return noise_.Count();
    }

private:
    enum class AttemptResult : std::uint8_t { Ready = 0U, Absent, Timeout, Error, Unrecognized };

    static void Increment(std::uint32_t& value) noexcept {
        if (value != std::numeric_limits<std::uint32_t>::max()) ++value;
    }

    [[nodiscard]] static constexpr std::uint32_t U24(const std::uint8_t* data) noexcept {
        return static_cast<std::uint32_t>(data[0U]) |
               (static_cast<std::uint32_t>(data[1U]) << 8U) |
               (static_cast<std::uint32_t>(data[2U]) << 16U);
    }

    [[nodiscard]] static bool Plausible(const Compensated& value) noexcept {
        return std::isfinite(value.pressure_pa) && std::isfinite(value.temperature_c) &&
               value.pressure_pa >= 30'000.0 && value.pressure_pa <= 125'000.0 &&
               value.temperature_c >= -40.0 && value.temperature_c <= 85.0;
    }

    [[nodiscard]] static BusResult WriteConfiguration(IRegisterBus& bus, std::uint8_t address,
                                                      const Configuration& configuration) noexcept {
        const std::uint8_t oversampling = static_cast<std::uint8_t>(
            OversamplingCode(configuration.pressure_oversampling) |
            (OversamplingCode(configuration.temperature_oversampling) << 3U));
        const std::uint8_t config =
            static_cast<std::uint8_t>(IirCode(configuration.iir_coefficient) << 1U);
        constexpr std::uint8_t power_normal_pressure_temperature = 0x33U;
        BusResult result = bus.Write(address, kPowerControlRegister, 0x00U);
        if (result == BusResult::Ok)
            result = bus.Write(address, kOversamplingRegister, oversampling);
        if (result == BusResult::Ok)
            result = bus.Write(address, kOdrRegister, OdrCode(configuration.odr_hz));
        if (result == BusResult::Ok) result = bus.Write(address, kConfigRegister, config);
        if (result == BusResult::Ok) {
            result = bus.Write(address, kPowerControlRegister,
                               power_normal_pressure_temperature);
        }
        return result;
    }

    [[nodiscard]] BusResult ReadDiagnosticRegisters(std::uint8_t address) noexcept {
        struct RegisterDestination final {
            std::uint8_t address;
            std::uint8_t* destination;
        };
        const std::array<RegisterDestination, 5U> registers{{
            {kPowerControlRegister, &status_.power_control},
            {kOversamplingRegister, &status_.oversampling},
            {kOdrRegister, &status_.odr},
            {kConfigRegister, &status_.config},
            {kErrorRegister, &status_.error_register},
        }};
        for (const auto& item : registers) {
            const BusResult result = bus_.Read(address, item.address, item.destination, 1U);
            if (result != BusResult::Ok) return result;
        }
        return BusResult::Ok;
    }

    [[nodiscard]] bool ConfigurationReadbackMatches(
        const Configuration& configuration) const noexcept {
        const std::uint8_t expected_oversampling = static_cast<std::uint8_t>(
            OversamplingCode(configuration.pressure_oversampling) |
            (OversamplingCode(configuration.temperature_oversampling) << 3U));
        const std::uint8_t expected_config =
            static_cast<std::uint8_t>(IirCode(configuration.iir_coefficient) << 1U);
        return (status_.power_control & 0x33U) == 0x33U &&
               (status_.oversampling & 0x3fU) == expected_oversampling &&
               (status_.odr & 0x1fU) == OdrCode(configuration.odr_hz) &&
               (status_.config & 0x0eU) == expected_config;
    }

    AttemptResult TryInitialize(const Configuration& configuration,
                                std::uint64_t now_us) noexcept {
        Increment(counters_.initialization_attempts);
        status_.last_attempt_us = now_us;
        status_.state = DeviceState::Initializing;
        bool response_seen = false;
        bool timeout_seen = false;
        for (const std::uint8_t address : {kPrimaryAddress, kSecondaryAddress}) {
            std::uint8_t chip_id = 0U;
            const BusResult result = bus_.Read(address, kChipIdRegister, &chip_id, 1U);
            if (result == BusResult::Timeout) timeout_seen = true;
            if (result != BusResult::Ok) continue;
            response_seen = true;
            if (chip_id != kExpectedChipId) {
                Increment(counters_.bad_chip_ids);
                continue;
            }

            // Bosch's SensorAPI resets every recognized BMP3 device before it
            // reads calibration and applies settings. This clears stale
            // configuration errors and guarantees a known sleep-mode starting
            // point. The command is accepted only while CMD_RDY is asserted.
            std::uint8_t sensor_status = 0U;
            BusResult initialization_result =
                bus_.Read(address, kStatusRegister, &sensor_status, 1U);
            status_.sensor_status = sensor_status;
            if (initialization_result != BusResult::Ok) {
                return initialization_result == BusResult::Timeout ? AttemptResult::Timeout
                                                                   : AttemptResult::Error;
            }
            if ((sensor_status & kCommandReadyMask) == 0U) {
                Increment(counters_.configuration_errors);
                return AttemptResult::Error;
            }
            initialization_result =
                bus_.Write(address, kCommandRegister, kSoftResetCommand);
            if (initialization_result != BusResult::Ok) {
                return initialization_result == BusResult::Timeout ? AttemptResult::Timeout
                                                                   : AttemptResult::Error;
            }
            bus_.DelayMicroseconds(kSoftResetDelayUs);
            std::uint8_t reset_error = 0U;
            initialization_result =
                bus_.Read(address, kErrorRegister, &reset_error, 1U);
            status_.error_register = reset_error;
            if (initialization_result != BusResult::Ok) {
                return initialization_result == BusResult::Timeout ? AttemptResult::Timeout
                                                                   : AttemptResult::Error;
            }
            if ((reset_error & kSensorErrorMask) != 0U) {
                Increment(counters_.configuration_errors);
                return AttemptResult::Error;
            }

            std::array<std::uint8_t, kCalibrationLength> calibration_data{};
            const BusResult calibration_result = bus_.Read(
                address, kCalibrationRegister, calibration_data.data(), calibration_data.size());
            if (calibration_result != BusResult::Ok) {
                return calibration_result == BusResult::Timeout ? AttemptResult::Timeout
                                                                : AttemptResult::Error;
            }
            const BusResult configuration_result =
                WriteConfiguration(bus_, address, configuration);
            if (configuration_result != BusResult::Ok) {
                Increment(counters_.configuration_errors);
                return configuration_result == BusResult::Timeout ? AttemptResult::Timeout
                                                                  : AttemptResult::Error;
            }
            const BusResult readback_result = ReadDiagnosticRegisters(address);
            if (readback_result != BusResult::Ok) {
                return readback_result == BusResult::Timeout ? AttemptResult::Timeout
                                                             : AttemptResult::Error;
            }
            if ((status_.error_register & kSensorErrorMask) != 0U ||
                !ConfigurationReadbackMatches(configuration)) {
                Increment(counters_.configuration_errors);
                return AttemptResult::Error;
            }
            calibration_ = ParseCalibration(calibration_data);
            initialized_ = true;
            ever_initialized_ = true;
            status_.state = DeviceState::Ready;
            status_.address = address;
            status_.chip_id = chip_id;
            status_.consecutive_failures = 0U;
            Increment(counters_.initializations);
            return AttemptResult::Ready;
        }
        if (response_seen) return AttemptResult::Unrecognized;
        return timeout_seen ? AttemptResult::Timeout : AttemptResult::Absent;
    }

    void RecordFailure(BusResult result, std::uint64_t now_us, bool recover = true) noexcept {
        if (result == BusResult::Timeout) {
            Increment(counters_.timeouts);
        } else {
            Increment(counters_.bus_errors);
        }
        if (status_.consecutive_failures != UINT32_MAX) ++status_.consecutive_failures;
        status_.state = status_.consecutive_failures >= kFailureLimit ? DeviceState::Failed
                                                                      : DeviceState::Degraded;
        initialized_ = false;
        next_attempt_us_ = now_us + kRetryUs;
        if (recover && bus_.Recover() == BusResult::Ok) Increment(counters_.recoveries);
    }

    void RecordDataRejection() noexcept {
        if (status_.consecutive_failures != UINT32_MAX) ++status_.consecutive_failures;
        status_.state = status_.consecutive_failures >= kFailureLimit ? DeviceState::Failed
                                                                      : DeviceState::Degraded;
    }

    IRegisterBus& bus_;
    Calibration calibration_{};
    Snapshot<Reading> latest_{};
    Counters counters_{};
    Status status_{};
    PressureNoiseWindow noise_{};
    std::int32_t reference_pressure_centi_pa_{0};
    std::uint64_t next_attempt_us_{0U};
    std::uint32_t not_ready_diagnostic_count_{0U};
    bool initialized_{false};
    bool ever_initialized_{false};
};

[[nodiscard]] constexpr bool Stale(const Snapshot<Reading>& reading, std::uint64_t now_us,
                                   std::uint32_t stale_ms) noexcept {
    return reading.validity != Validity::Valid || now_us < reading.timestamp_us ||
           now_us - reading.timestamp_us > static_cast<std::uint64_t>(stale_ms) * 1000U;
}

}  // namespace gasb::barometer

#endif
