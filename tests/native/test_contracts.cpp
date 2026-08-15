#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "utility/HealthState.hpp"
#include "utility/Result.hpp"
#include "utility/Snapshot.hpp"
#include "board/BoardDefinition.hpp"
#include "battery/BatteryMonitor.hpp"
#include "barometer/Bmp388.hpp"
#include "gps/NmeaGps.hpp"
#include "imu/Mpu9250.hpp"
#include "imu/ImuCapture.hpp"
#include "rc/Crsf.hpp"
#include "rc/RcConfigurationRegistry.hpp"
#include "rc/SpscByteRing.hpp"
#include "services/ParameterRegistry.hpp"
#include "services/MaintenanceTimer.hpp"
#include "services/SystemCommand.hpp"
#include "services/SystemState.hpp"
#include "services/WifiStatePolicy.hpp"
#include "telemetry/CrsfTelemetry.hpp"
#include "web/HttpRequest.hpp"
#include "web/JsonWriter.hpp"
#include "web/RouteTable.hpp"
#include "web/WebAssets.hpp"

namespace {

class FakeBmp388Bus final : public gasb::barometer::IRegisterBus {
public:
    FakeBmp388Bus() {
        registers[gasb::barometer::kChipIdRegister] = gasb::barometer::kExpectedChipId;
        registers[gasb::barometer::kStatusRegister] =
            static_cast<std::uint8_t>(gasb::barometer::kCommandReadyMask |
                                      gasb::barometer::kDataReadyMask);
        registers[gasb::barometer::kErrorRegister] = 0U;
        const std::array<std::uint8_t, gasb::barometer::kCalibrationLength> calibration{
            0x20U, 0x4eU, 0xffU, 0xffU, 0x00U, 0x19U, 0x44U,
            0x00U, 0x40U, 0x00U, 0x00U, 0xecU, 0x2cU, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
        for (std::size_t index = 0U; index < calibration.size(); ++index) {
            registers[gasb::barometer::kCalibrationRegister + index] = calibration[index];
        }
        SetRaw(8'000'000U, 5'529'606U);
    }

    void SetRaw(std::uint32_t pressure, std::uint32_t temperature) {
        for (std::size_t byte = 0U; byte < 3U; ++byte) {
            registers[gasb::barometer::kDataRegister + byte] =
                static_cast<std::uint8_t>(pressure >> (8U * byte));
            registers[gasb::barometer::kDataRegister + 3U + byte] =
                static_cast<std::uint8_t>(temperature >> (8U * byte));
        }
    }

    gasb::barometer::BusResult Read(std::uint8_t address, std::uint8_t reg,
                                    std::uint8_t* data,
                                    std::size_t length) noexcept override {
        if (!connected || address != device_address) return failure;
        for (std::size_t index = 0U; index < length; ++index) {
            data[index] = registers[reg + index];
        }
        return gasb::barometer::BusResult::Ok;
    }

    gasb::barometer::BusResult Write(std::uint8_t address, std::uint8_t reg,
                                     std::uint8_t value) noexcept override {
        if (!connected || address != device_address) return failure;
        if (reg == gasb::barometer::kCommandRegister &&
            value == gasb::barometer::kSoftResetCommand) {
            ++soft_resets;
            registers[gasb::barometer::kErrorRegister] = 0U;
            registers[gasb::barometer::kPowerControlRegister] = 0U;
            registers[gasb::barometer::kStatusRegister] =
                static_cast<std::uint8_t>(gasb::barometer::kCommandReadyMask |
                                          gasb::barometer::kDataReadyMask);
            return gasb::barometer::BusResult::Ok;
        }
        registers[reg] = value;
        return gasb::barometer::BusResult::Ok;
    }

    void DelayMicroseconds(std::uint32_t duration_us) noexcept override {
        delayed_us += duration_us;
    }

    gasb::barometer::BusResult Recover() noexcept override {
        ++recoveries;
        return gasb::barometer::BusResult::Ok;
    }

    std::array<std::uint8_t, 256U> registers{};
    std::uint8_t device_address{gasb::barometer::kPrimaryAddress};
    gasb::barometer::BusResult failure{gasb::barometer::BusResult::Error};
    std::uint32_t recoveries{0U};
    std::uint32_t soft_resets{0U};
    std::uint32_t delayed_us{0U};
    bool connected{true};
};

class FakeMpu9250Bus final : public gasb::imu::IRegisterBus {
public:
    FakeMpu9250Bus() {
        registers[gasb::imu::kWhoAmIRegister] = gasb::imu::kMpu9250WhoAmI;
        magnetometer[gasb::imu::kAk8963WhoAmIRegister] =
            gasb::imu::kAk8963ExpectedWhoAmI;
        magnetometer[gasb::imu::kAk8963SensitivityRegister + 0U] = 128U;
        magnetometer[gasb::imu::kAk8963SensitivityRegister + 1U] = 128U;
        magnetometer[gasb::imu::kAk8963SensitivityRegister + 2U] = 128U;
        SetMotion(0, 0, 4096, 0, 0, 0, 0);
        magnetometer[gasb::imu::kAk8963Status1Register] = 1U;
        magnetometer[3U] = 100U;
        magnetometer[4U] = 0U;
        magnetometer[5U] = 56U;
        magnetometer[6U] = 0xffU;
        magnetometer[7U] = 0U;
        magnetometer[8U] = 2U;
        magnetometer[9U] = 0U;
    }

    void SetMotion(std::int16_t ax, std::int16_t ay, std::int16_t az,
                   std::int16_t temperature, std::int16_t gx, std::int16_t gy,
                   std::int16_t gz) {
        const std::int16_t values[]{ax, ay, az, temperature, gx, gy, gz};
        for (std::size_t index = 0U; index < 7U; ++index) {
            const std::uint16_t value = static_cast<std::uint16_t>(values[index]);
            registers[gasb::imu::kAccelOutputRegister + index * 2U] =
                static_cast<std::uint8_t>(value >> 8U);
            registers[gasb::imu::kAccelOutputRegister + index * 2U + 1U] =
                static_cast<std::uint8_t>(value);
        }
    }

    gasb::imu::BusResult Read(std::uint8_t reg, std::uint8_t* data,
                              std::size_t length) noexcept override {
        if (!connected) return failure;
        for (std::size_t index = 0U; index < length; ++index) {
            data[index] = registers[reg + index];
        }
        return gasb::imu::BusResult::Ok;
    }

    gasb::imu::BusResult Write(std::uint8_t reg, std::uint8_t value) noexcept override {
        if (!connected) return failure;
        if (reg == fail_write_register) {
            fail_write_register = 0xffU;
            return failure;
        }
        writes[write_count % writes.size()] = {reg, value};
        ++write_count;
        if (reg == gasb::imu::kPowerManagement1Register && value == 0x80U) {
            registers.fill(0U);
            registers[gasb::imu::kWhoAmIRegister] = who_after_reset;
            return gasb::imu::BusResult::Ok;
        }
        registers[reg] = value;
        if (reg == gasb::imu::kI2cSlave0ControlRegister && (value & 0x80U) != 0U) {
            const std::uint8_t address = registers[gasb::imu::kI2cSlave0AddressRegister];
            const std::uint8_t sub_register =
                registers[gasb::imu::kI2cSlave0RegisterRegister];
            const std::size_t transfer_length = value & 0x0fU;
            if ((address & 0x80U) != 0U) {
                for (std::size_t index = 0U; index < transfer_length; ++index) {
                    registers[gasb::imu::kExternalSensorDataRegister + index] =
                        magnetometer[sub_register + index];
                }
            } else {
                magnetometer[sub_register] =
                    registers[gasb::imu::kI2cSlave0DataOutRegister];
            }
        }
        return gasb::imu::BusResult::Ok;
    }

    void DelayMicroseconds(std::uint32_t duration_us) noexcept override {
        delayed_us += duration_us;
    }

    gasb::imu::BusResult Recover() noexcept override {
        ++recoveries;
        return gasb::imu::BusResult::Ok;
    }

    struct WriteOperation final {
        std::uint8_t reg{0U};
        std::uint8_t value{0U};
    };
    std::array<std::uint8_t, 256U> registers{};
    std::array<std::uint8_t, 256U> magnetometer{};
    std::array<WriteOperation, 96U> writes{};
    std::size_t write_count{0U};
    std::uint32_t delayed_us{0U};
    std::uint32_t recoveries{0U};
    std::uint8_t who_after_reset{gasb::imu::kMpu9250WhoAmI};
    std::uint8_t fail_write_register{0xffU};
    gasb::imu::BusResult failure{gasb::imu::BusResult::Error};
    bool connected{true};
};

class FakeTelemetrySink final : public gasb::telemetry::IFrameSink {
public:
    bool TrySend(const gasb::telemetry::Frame& frame) noexcept override {
        if (!accept) return false;
        last = frame;
        ++frames;
        bytes += static_cast<std::uint32_t>(frame.size);
        return true;
    }

    gasb::telemetry::Frame last{};
    std::uint32_t frames{0U};
    std::uint32_t bytes{0U};
    bool accept{true};
};

using ChannelFrame = std::array<std::uint8_t, 26U>;

[[nodiscard]] ChannelFrame MakeChannelFrame(
    const std::array<std::uint16_t, gasb::rc::kChannelCount>& channels) {
    ChannelFrame frame{};
    frame[0U] = gasb::rc::kFlightControllerAddress;
    frame[1U] = 24U;
    frame[2U] = gasb::rc::kChannelsPackedType;
    for (std::size_t channel = 0U; channel < channels.size(); ++channel) {
        const std::size_t first_bit = channel * 11U;
        for (std::size_t bit = 0U; bit < 11U; ++bit) {
            if ((channels[channel] & (1U << bit)) != 0U) {
                const std::size_t packed_bit = first_bit + bit;
                frame[3U + (packed_bit / 8U)] = static_cast<std::uint8_t>(
                    frame[3U + (packed_bit / 8U)] | (1U << (packed_bit % 8U)));
            }
        }
    }
    frame.back() = gasb::rc::Crc8(frame.data() + 2U, 23U);
    return frame;
}

template <std::size_t Size>
void Feed(gasb::rc::CrsfParser& parser, const std::array<std::uint8_t, Size>& bytes,
          std::uint64_t now_us) {
    for (const auto byte : bytes) parser.Feed(byte, now_us);
}

[[nodiscard]] std::string Nmea(const std::string& body) {
    std::uint8_t checksum = 0U;
    for (const char character : body) checksum ^= static_cast<std::uint8_t>(character);
    constexpr char hex[] = "0123456789ABCDEF";
    std::string sentence = "$" + body + "*";
    sentence.push_back(hex[(checksum >> 4U) & 0x0fU]);
    sentence.push_back(hex[checksum & 0x0fU]);
    sentence += "\r\n";
    return sentence;
}

void FeedNmea(gasb::gps::NmeaGps& parser, const std::string& sentence, std::uint64_t now_us) {
    for (const char character : sentence) {
        parser.FeedByte(static_cast<std::uint8_t>(character), now_us);
    }
}

}  // namespace

TEST_CASE("BMP388 Bosch compensation equations produce a controlled vector") {
    gasb::barometer::Calibration calibration{};
    calibration.par_t1 = 5'000'000.0;
    calibration.par_t2 = 0.00001;
    calibration.par_p1 = 0.01;
    calibration.par_p5 = 20'000.0;
    const auto result = gasb::barometer::Compensate(
        calibration, 8'000'000U, 7'500'000U);
    REQUIRE(result.temperature_c == Catch::Approx(25.0).margin(0.000001));
    REQUIRE(result.pressure_pa == Catch::Approx(100'000.0).margin(0.001));
}

TEST_CASE("MPU-9250 initialization writes and verifies the qualified 1 kHz profile") {
    FakeMpu9250Bus bus{};
    gasb::imu::Mpu9250 driver{bus};
    const gasb::imu::Configuration configuration{};
    REQUIRE(driver.Initialize(configuration, 1U));
    const auto status = driver.DriverStatus();
    REQUIRE(status.state == gasb::imu::DeviceState::Ready);
    REQUIRE(status.who_am_i == gasb::imu::kMpu9250WhoAmI);
    REQUIRE(status.magnetometer_state == gasb::imu::MagnetometerState::Ready);
    REQUIRE(status.magnetometer_who_am_i == gasb::imu::kAk8963ExpectedWhoAmI);
    REQUIRE(status.heading_available);
    REQUIRE(bus.registers[gasb::imu::kSampleRateDividerRegister] == 0x00U);
    REQUIRE(bus.registers[gasb::imu::kConfigRegister] == 0x02U);
    REQUIRE(bus.registers[gasb::imu::kGyroConfigRegister] == 0x18U);
    REQUIRE(bus.registers[gasb::imu::kAccelConfigRegister] == 0x10U);
    REQUIRE(bus.registers[gasb::imu::kAccelConfig2Register] == 0x02U);
    REQUIRE(bus.registers[gasb::imu::kInterruptEnableRegister] == 0x01U);
    REQUIRE(bus.delayed_us >= gasb::imu::kResetDelayUs + gasb::imu::kStartupDelayUs);
    REQUIRE(driver.DriverCounters().initializations == 1U);
    const auto first_write = [&bus](std::uint8_t reg, std::uint8_t value) {
        for (std::size_t index = 0U; index < bus.write_count && index < bus.writes.size(); ++index) {
            if (bus.writes[index].reg == reg && bus.writes[index].value == value) return index;
        }
        return bus.writes.size();
    };
    REQUIRE(first_write(gasb::imu::kPowerManagement1Register, 0x80U) <
            first_write(gasb::imu::kPowerManagement1Register, 0x01U));
    REQUIRE(first_write(gasb::imu::kPowerManagement1Register, 0x01U) <
            first_write(gasb::imu::kInterruptEnableRegister, 0x01U));
}

TEST_CASE("MPU-9250 rejects an unknown primary identity and tolerates an absent AK8963") {
    FakeMpu9250Bus unknown_bus{};
    unknown_bus.registers[gasb::imu::kWhoAmIRegister] = 0x42U;
    gasb::imu::Mpu9250 unknown{unknown_bus};
    REQUIRE_FALSE(unknown.Initialize({}, 1U));
    REQUIRE(unknown.DriverStatus().state == gasb::imu::DeviceState::Unrecognized);
    REQUIRE(unknown.DriverCounters().bad_chip_ids == 1U);

    FakeMpu9250Bus six_axis_bus{};
    six_axis_bus.magnetometer[gasb::imu::kAk8963WhoAmIRegister] = 0x00U;
    gasb::imu::Mpu9250 six_axis{six_axis_bus};
    REQUIRE(six_axis.Initialize({}, 1U));
    REQUIRE(six_axis.DriverStatus().state == gasb::imu::DeviceState::Ready);
    REQUIRE(six_axis.DriverStatus().magnetometer_state ==
            gasb::imu::MagnetometerState::NotPresent);
    REQUIRE_FALSE(six_axis.DriverStatus().heading_available);

    FakeMpu9250Bus failed_auxiliary_bus{};
    failed_auxiliary_bus.fail_write_register = gasb::imu::kI2cSlave0DataOutRegister;
    gasb::imu::Mpu9250 failed_auxiliary{failed_auxiliary_bus};
    REQUIRE_FALSE(failed_auxiliary.Initialize({}, 1U));
    REQUIRE_FALSE(failed_auxiliary.Ready());
    REQUIRE(failed_auxiliary.DriverStatus().state == gasb::imu::DeviceState::Failed);
    REQUIRE(failed_auxiliary.DriverCounters().spi_errors == 1U);
    REQUIRE_FALSE(failed_auxiliary.CanAttempt(gasb::imu::kRetryDelayUs));
    REQUIRE(failed_auxiliary.CanAttempt(gasb::imu::kRetryDelayUs + 1U));
}

TEST_CASE("MPU-9250 acquires a validated burst and bounds recovery after bus failures") {
    FakeMpu9250Bus bus{};
    gasb::imu::Mpu9250 driver{bus};
    REQUIRE(driver.Initialize({}, 1U));
    bus.SetMotion(4096, 0, 0, 0, 164, 0, 0);
    REQUIRE(driver.Acquire({}, 1'000U));
    REQUIRE(driver.Latest().validity == gasb::Validity::Valid);
    REQUIRE(driver.DriverCounters().samples_ok == 1U);
    bus.connected = false;
    REQUIRE_FALSE(driver.Acquire({}, 2'000U));
    REQUIRE_FALSE(driver.Acquire({}, 3'000U));
    REQUIRE_FALSE(driver.Acquire({}, 4'000U));
    REQUIRE_FALSE(driver.Ready());
    REQUIRE(driver.DriverStatus().state == gasb::imu::DeviceState::Failed);
    REQUIRE(driver.DriverCounters().spi_errors == 3U);
    REQUIRE(driver.DriverCounters().recoveries == 1U);
    REQUIRE_FALSE(driver.CanAttempt(253'999U));
    REQUIRE(driver.CanAttempt(254'000U));
}

TEST_CASE("MPU-9250 burst decode preserves signs and converts to SI units") {
    std::array<std::uint8_t, gasb::imu::kMotionFrameBytes> frame{};
    const auto set_be = [&frame](std::size_t offset, std::int16_t value) {
        const std::uint16_t bits = static_cast<std::uint16_t>(value);
        frame[offset] = static_cast<std::uint8_t>(bits >> 8U);
        frame[offset + 1U] = static_cast<std::uint8_t>(bits);
    };
    set_be(0U, 4096);
    set_be(2U, -2048);
    set_be(4U, 1024);
    set_be(6U, 3339);
    set_be(8U, 1640);
    set_be(10U, -820);
    set_be(12U, 0);
    frame[14U] = 1U;
    frame[15U] = 100U;
    frame[16U] = 0U;
    frame[17U] = 56U;
    frame[18U] = 0xffU;
    frame[19U] = 0U;
    frame[20U] = 2U;
    frame[21U] = 0U;
    const auto reading = gasb::imu::DecodeMotionFrame(
        frame, {}, std::array<std::uint8_t, 3U>{128U, 128U, 128U}, true);
    REQUIRE(reading.accel_m_s2[0U] == Catch::Approx(9.80665F).margin(0.0001F));
    REQUIRE(reading.accel_m_s2[1U] == Catch::Approx(-4.903325F).margin(0.0001F));
    REQUIRE(reading.gyro_rad_s[0U] == Catch::Approx(1.745329F).margin(0.0001F));
    REQUIRE(reading.gyro_rad_s[1U] == Catch::Approx(-0.872665F).margin(0.0001F));
    REQUIRE(reading.temperature_c == Catch::Approx(31.0F).margin(0.02F));
    REQUIRE(reading.magnetometer_valid);
    REQUIRE(reading.mag_u_t[0U] == Catch::Approx(15.0F));
    REQUIRE(reading.mag_u_t[1U] == Catch::Approx(-30.0F));
    REQUIRE(reading.mag_u_t[2U] == Catch::Approx(76.8F));
}

TEST_CASE("IMU sample validation rejects sequence gaps invalid dt and stale data") {
    gasb::Snapshot<gasb::imu::Reading> previous{};
    previous.sequence = 10U;
    previous.timestamp_us = 1'000U;
    previous.validity = gasb::Validity::Valid;
    auto current = previous;
    current.sequence = 11U;
    current.timestamp_us = 2'000U;
    REQUIRE(gasb::imu::ValidateSample(previous, current, 2'100U, 2'500U).accepted);
    current.sequence = 12U;
    REQUIRE_FALSE(gasb::imu::ValidateSample(previous, current, 2'100U, 2'500U).accepted);
    current.sequence = 11U;
    current.timestamp_us = 1'200U;
    REQUIRE_FALSE(gasb::imu::ValidateSample(previous, current, 1'300U, 2'500U).accepted);
    current.timestamp_us = 2'000U;
    REQUIRE_FALSE(gasb::imu::ValidateSample(previous, current, 5'000U, 2'500U).accepted);
}

TEST_CASE("Flight-loop timing accumulator measures WCET jitter latency and misses") {
    gasb::imu::TimingAccumulator timing{};
    timing.Reset(100U);
    timing.Record(101U, 1U, 1'000U, 1'025U, 1'100U, true);
    timing.Record(102U, 1U, 2'010U, 2'040U, 2'120U, true);
    auto result = timing.Statistics();
    REQUIRE(result.irq_count == 2U);
    REQUIRE(result.sample_count == 2U);
    REQUIRE(result.period_us == 1'010U);
    REQUIRE(result.jitter_max_us == 10U);
    REQUIRE(result.execution_max_us == 80U);
    REQUIRE(result.irq_to_read_max_us == 30U);
    REQUIRE(result.deadline_misses == 0U);
    timing.Record(104U, 2U, 4'010U, 4'200U, 5'300U, false);
    result = timing.Statistics();
    REQUIRE(result.notification_overruns == 1U);
    REQUIRE(result.deadline_misses == 3U);
    REQUIRE(result.sample_count == 2U);
}

TEST_CASE("IMU replay capture is bounded decimated and readable only when complete") {
    gasb::imu::ImuCapture capture{};
    REQUIRE(capture.Request());
    REQUIRE_FALSE(capture.Request());
    gasb::Snapshot<gasb::imu::Reading> sample{};
    sample.validity = gasb::Validity::Valid;
    for (std::uint32_t index = 1U;
         index <= gasb::imu::ImuCapture::kCapacity * gasb::imu::ImuCapture::kDecimation;
         ++index) {
        sample.sequence = index;
        sample.timestamp_us = static_cast<std::uint64_t>(index) * 1'000U;
        sample.value.accel_m_s2[0U] = static_cast<float>(index);
        capture.Add(sample);
    }
    REQUIRE(capture.State() == gasb::imu::CaptureState::Complete);
    REQUIRE(capture.Count() == gasb::imu::ImuCapture::kCapacity);
    gasb::imu::CaptureSample captured{};
    REQUIRE(capture.Get(0U, captured));
    REQUIRE(captured.timestamp_us == 10'000U);
    REQUIRE(captured.reading.accel_m_s2[0U] == 10.0F);
    REQUIRE(capture.Get(gasb::imu::ImuCapture::kCapacity - 1U, captured));
    REQUIRE(captured.timestamp_us == 10'000'000U);
    REQUIRE_FALSE(capture.Get(gasb::imu::ImuCapture::kCapacity, captured));
}

TEST_CASE("CRSF telemetry encoders produce byte-exact standard frames") {
    gasb::telemetry::Frame frame{};
    const gasb::telemetry::BatteryData battery{12'300U, 4'500U, 0x012345U, 67U};
    REQUIRE(gasb::telemetry::EncodeBattery(battery, frame));
    constexpr std::array<std::uint8_t, 12U> expected_battery{
        0xc8U, 0x0aU, 0x08U, 0x00U, 0x7bU, 0x00U,
        0x2dU, 0x01U, 0x23U, 0x45U, 0x43U, 0xd5U};
    REQUIRE(frame.size == expected_battery.size());
    REQUIRE(std::equal(expected_battery.begin(), expected_battery.end(), frame.bytes.begin()));

    const gasb::telemetry::GpsData gps{338'164'458, -1'180'622'563, 525U, 0U, 5'200, 6U};
    REQUIRE(gasb::telemetry::EncodeGps(gps, frame));
    constexpr std::array<std::uint8_t, 19U> expected_gps{
        0xc8U, 0x11U, 0x02U, 0x14U, 0x27U, 0xfaU, 0xeaU, 0xb9U, 0xa1U, 0x21U,
        0x1dU, 0x00U, 0x13U, 0x00U, 0x00U, 0x03U, 0xedU, 0x06U, 0x0eU};
    REQUIRE(frame.size == expected_gps.size());
    REQUIRE(std::equal(expected_gps.begin(), expected_gps.end(), frame.bytes.begin()));

    const gasb::telemetry::AttitudeData attitude{1000, -2000, 3000};
    REQUIRE(gasb::telemetry::EncodeAttitude(attitude, frame));
    constexpr std::array<std::uint8_t, 10U> expected_attitude{
        0xc8U, 0x08U, 0x1eU, 0x03U, 0xe8U, 0xf8U, 0x30U, 0x0bU, 0xb8U, 0x1dU};
    REQUIRE(frame.size == expected_attitude.size());
    REQUIRE(std::equal(expected_attitude.begin(), expected_attitude.end(), frame.bytes.begin()));

    REQUIRE(gasb::telemetry::EncodeFlightMode("DISARMED", frame));
    constexpr std::array<std::uint8_t, 13U> expected_mode{
        0xc8U, 0x0bU, 0x21U, 0x44U, 0x49U, 0x53U, 0x41U,
        0x52U, 0x4dU, 0x45U, 0x44U, 0x00U, 0x6eU};
    REQUIRE(frame.size == expected_mode.size());
    REQUIRE(std::equal(expected_mode.begin(), expected_mode.end(), frame.bytes.begin()));
}

TEST_CASE("CRSF telemetry round-trips and Phase 4 framing accepts every sensor") {
    gasb::rc::CrsfParser parser{};
    gasb::telemetry::Frame frame{};

    const gasb::telemetry::BatteryData battery{12'300U, 4'500U, 0x012345U, 67U};
    REQUIRE(gasb::telemetry::EncodeBattery(battery, frame));
    gasb::telemetry::BatteryData decoded_battery{};
    REQUIRE(gasb::telemetry::DecodeBattery(frame, decoded_battery));
    REQUIRE(decoded_battery.voltage_mv == battery.voltage_mv);
    REQUIRE(decoded_battery.current_ma == battery.current_ma);
    REQUIRE(decoded_battery.capacity_used_mah == battery.capacity_used_mah);
    REQUIRE(decoded_battery.remaining_percent == battery.remaining_percent);
    for (std::size_t index = 0U; index < frame.size; ++index) parser.Feed(frame.bytes[index], 1U);

    const gasb::telemetry::GpsData gps{338'164'458, -1'180'622'563, 525U, 12'340U, 5'200, 6U};
    REQUIRE(gasb::telemetry::EncodeGps(gps, frame));
    gasb::telemetry::GpsData decoded_gps{};
    REQUIRE(gasb::telemetry::DecodeGps(frame, decoded_gps));
    REQUIRE(decoded_gps.latitude_deg_e7 == gps.latitude_deg_e7);
    REQUIRE(decoded_gps.longitude_deg_e7 == gps.longitude_deg_e7);
    REQUIRE(decoded_gps.ground_speed_mm_s == Catch::Approx(gps.ground_speed_mm_s).margin(28U));
    REQUIRE(decoded_gps.course_mdeg == Catch::Approx(gps.course_mdeg).margin(5U));
    REQUIRE(decoded_gps.altitude_mm == Catch::Approx(gps.altitude_mm).margin(500U));
    REQUIRE(decoded_gps.satellites == gps.satellites);
    for (std::size_t index = 0U; index < frame.size; ++index) parser.Feed(frame.bytes[index], 2U);

    const gasb::telemetry::AttitudeData attitude{1000, -2000, 3000};
    REQUIRE(gasb::telemetry::EncodeAttitude(attitude, frame));
    gasb::telemetry::AttitudeData decoded_attitude{};
    REQUIRE(gasb::telemetry::DecodeAttitude(frame, decoded_attitude));
    REQUIRE(decoded_attitude.pitch_rad_e4 == attitude.pitch_rad_e4);
    REQUIRE(decoded_attitude.roll_rad_e4 == attitude.roll_rad_e4);
    REQUIRE(decoded_attitude.yaw_rad_e4 == attitude.yaw_rad_e4);
    for (std::size_t index = 0U; index < frame.size; ++index) parser.Feed(frame.bytes[index], 3U);

    REQUIRE(gasb::telemetry::EncodeFlightMode("DISARMED", frame));
    std::array<char, 16U> decoded_mode{};
    REQUIRE(gasb::telemetry::DecodeFlightMode(frame, decoded_mode.data(), decoded_mode.size()));
    REQUIRE(std::strcmp(decoded_mode.data(), "DISARMED") == 0);
    for (std::size_t index = 0U; index < frame.size; ++index) parser.Feed(frame.bytes[index], 4U);

    REQUIRE(parser.Counters().frames_ok == 4U);
    REQUIRE(parser.Counters().crc_errors == 0U);
    REQUIRE(parser.Counters().length_errors == 0U);
}

TEST_CASE("CRSF telemetry scheduler is rate-limited budgeted and nonblocking") {
    gasb::telemetry::Scheduler scheduler{};
    FakeTelemetrySink sink{};
    gasb::telemetry::Sources sources{};
    sources.battery_valid = true;
    sources.gps_valid = true;
    sources.attitude_valid = true;
    sources.flight_mode = "DISARMED";
    const gasb::telemetry::RateConfiguration deliberately_excessive{100U, 100U, 100U, 100U};
    for (std::uint64_t now_us = 0U; now_us < 1'000'000U; now_us += 1'000U) {
        (void)scheduler.Run(now_us, deliberately_excessive, sources, sink);
        REQUIRE(scheduler.BytesThisWindow() <= gasb::telemetry::kByteBudgetPerSecond);
    }
    REQUIRE(sink.bytes <= gasb::telemetry::kByteBudgetPerSecond);
    REQUIRE(scheduler.SchedulerCounters().budget_deferrals > 0U);
    REQUIRE(scheduler.SchedulerCounters().frames_queued == sink.frames);

    gasb::telemetry::Scheduler rejected_scheduler{};
    FakeTelemetrySink rejecting_sink{};
    rejecting_sink.accept = false;
    const gasb::telemetry::RateConfiguration normal{2U, 2U, 1U, 0U};
    REQUIRE_FALSE(rejected_scheduler.Run(0U, normal, sources, rejecting_sink));
    REQUIRE(rejected_scheduler.SchedulerCounters().queue_full == 1U);
    REQUIRE(rejecting_sink.bytes == 0U);
}

TEST_CASE("SPSC byte ring publishes a multi-byte frame atomically") {
    gasb::rc::SpscByteRing<4U> ring{};
    constexpr std::array<std::uint8_t, 3U> first{1U, 2U, 3U};
    constexpr std::array<std::uint8_t, 2U> overflow{4U, 5U};
    REQUIRE(ring.TryPush(first.data(), first.size()));
    REQUIRE_FALSE(ring.TryPush(overflow.data(), overflow.size()));
    REQUIRE(ring.Size() == first.size());
    std::uint8_t byte = 0U;
    for (const auto expected : first) {
        REQUIRE(ring.TryPop(byte));
        REQUIRE(byte == expected);
    }
    REQUIRE_FALSE(ring.TryPop(byte));
    REQUIRE(ring.OverflowCount() == 1U);
}

TEST_CASE("BMP388 altitude zero and pressure direction are explicit") {
    REQUIRE(gasb::barometer::RelativeAltitudeMm(10'000'000, 10'000'000) == 0);
    const auto raised =
        gasb::barometer::RelativeAltitudeMm(9'998'800, 10'000'000);
    REQUIRE(raised > 900);
    REQUIRE(raised < 1100);
    const auto lowered =
        gasb::barometer::RelativeAltitudeMm(10'001'200, 10'000'000);
    REQUIRE(lowered < -900);
    REQUIRE(lowered > -1100);
}

TEST_CASE("BMP388 driver probes configures samples zeroes and measures noise") {
    FakeBmp388Bus bus{};
    gasb::barometer::Bmp388 driver(bus);
    gasb::barometer::Configuration configuration{};
    REQUIRE_FALSE(driver.Poll(configuration, 0U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Ready);
    REQUIRE(driver.DriverStatus().address == gasb::barometer::kPrimaryAddress);
    REQUIRE(bus.soft_resets == 1U);
    REQUIRE(bus.delayed_us == gasb::barometer::kSoftResetDelayUs);
    REQUIRE(bus.registers[gasb::barometer::kPowerControlRegister] == 0x33U);
    REQUIRE(bus.registers[gasb::barometer::kOversamplingRegister] == 0x02U);
    REQUIRE(bus.registers[gasb::barometer::kOdrRegister] == 0x02U);
    REQUIRE(bus.registers[gasb::barometer::kConfigRegister] == 0x04U);
    REQUIRE(driver.DriverStatus().power_control == 0x33U);

    REQUIRE(driver.Poll(configuration, 20'000U));
    const auto first = driver.Latest();
    REQUIRE(first.validity == gasb::Validity::Valid);
    REQUIRE(first.value.pressure_centi_pa > 9'999'000);
    REQUIRE(first.value.pressure_centi_pa < 10'001'000);
    REQUIRE(first.value.temperature_milli_c > 24'990);
    REQUIRE(first.value.temperature_milli_c < 25'010);
    REQUIRE(first.value.relative_altitude_mm == 0);
    REQUIRE(driver.Zero());

    bus.SetRaw(7'988'000U, 5'529'606U);
    REQUIRE(driver.Poll(configuration, 40'000U));
    REQUIRE(driver.Latest().value.relative_altitude_mm > 800);
    REQUIRE(driver.Latest().value.relative_altitude_mm < 1200);

    gasb::barometer::PressureNoiseWindow noise{};
    noise.Add(10'000);
    noise.Add(10'200);
    REQUIRE(noise.RmsCentiPa() == 100U);
}

TEST_CASE("BMP388 plausibility and jump gates reject without publishing") {
    FakeBmp388Bus bus{};
    gasb::barometer::Bmp388 driver(bus);
    gasb::barometer::Configuration configuration{};
    REQUIRE_FALSE(driver.Poll(configuration, 0U));
    REQUIRE(driver.Poll(configuration, 20'000U));
    const std::uint32_t sequence = driver.Latest().sequence;

    bus.SetRaw(1'000'000U, 5'529'606U);
    REQUIRE_FALSE(driver.Poll(configuration, 40'000U));
    REQUIRE(driver.Latest().sequence == sequence);
    REQUIRE(driver.DriverCounters().jump_rejections == 1U);
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Degraded);

    bus.SetRaw(8'000'000U, 0U);
    REQUIRE_FALSE(driver.Poll(configuration, 60'000U));
    REQUIRE(driver.Latest().sequence == sequence);
    REQUIRE(driver.DriverCounters().plausibility_rejections == 1U);
}

TEST_CASE("BMP388 timeout recovery degrades fails and recovers with a fake bus") {
    FakeBmp388Bus bus{};
    gasb::barometer::Bmp388 driver(bus);
    gasb::barometer::Configuration configuration{};
    REQUIRE_FALSE(driver.Poll(configuration, 0U));
    REQUIRE(driver.Poll(configuration, 20'000U));

    bus.connected = false;
    bus.failure = gasb::barometer::BusResult::Timeout;
    REQUIRE_FALSE(driver.Poll(configuration, 40'000U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Degraded);
    REQUIRE(driver.DriverCounters().timeouts == 1U);
    REQUIRE(bus.recoveries == 1U);
    REQUIRE_FALSE(driver.Poll(configuration, 300'000U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Degraded);
    REQUIRE_FALSE(driver.Poll(configuration, 560'000U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Failed);

    bus.connected = true;
    REQUIRE_FALSE(driver.Poll(configuration, 820'000U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Ready);
    REQUIRE(driver.Poll(configuration, 840'000U));
    REQUIRE(driver.DriverStatus().state == gasb::barometer::DeviceState::Ready);
}

TEST_CASE("BMP388 absent and wrong-chip startup states are honest") {
    gasb::barometer::Configuration configuration{};
    FakeBmp388Bus absent_bus{};
    absent_bus.connected = false;
    gasb::barometer::Bmp388 absent(absent_bus);
    REQUIRE_FALSE(absent.Poll(configuration, 0U));
    REQUIRE(absent.DriverStatus().state == gasb::barometer::DeviceState::NotPresent);
    REQUIRE(absent.Latest().sequence == 0U);

    FakeBmp388Bus wrong_bus{};
    wrong_bus.registers[gasb::barometer::kChipIdRegister] = 0x60U;
    gasb::barometer::Bmp388 wrong(wrong_bus);
    REQUIRE_FALSE(wrong.Poll(configuration, 0U));
    REQUIRE(wrong.DriverStatus().state == gasb::barometer::DeviceState::Unrecognized);
    REQUIRE(wrong.DriverCounters().bad_chip_ids == 1U);
}

TEST_CASE("BMP388 stale detection uses the injected clock") {
    gasb::Snapshot<gasb::barometer::Reading> reading{};
    REQUIRE(gasb::barometer::Stale(reading, 1U, 200U));
    reading.validity = gasb::Validity::Valid;
    reading.timestamp_us = 1'000'000U;
    REQUIRE_FALSE(gasb::barometer::Stale(reading, 1'200'000U, 200U));
    REQUIRE(gasb::barometer::Stale(reading, 1'200'001U, 200U));
}

TEST_CASE("NMEA parser verifies checksums and extracts an RMC fix") {
    gasb::gps::NmeaGps parser{};
    const std::string sentence =
        Nmea("GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W");
    FeedNmea(parser, sentence, 1'000'000U);

    const auto fix = parser.LatestFix();
    REQUIRE(fix.validity == gasb::Validity::Valid);
    REQUIRE(fix.sequence == 1U);
    REQUIRE(fix.timestamp_us == 1'000'000U);
    REQUIRE(fix.value.latitude_deg_e7 == 481'173'000);
    REQUIRE(fix.value.longitude_deg_e7 == 115'166'667);
    REQUIRE(fix.value.utc_time_ms == 45'319'000U);
    REQUIRE(fix.value.ground_speed_mm_s == 11'524U);
    REQUIRE(fix.value.course_mdeg == 84'400U);
    REQUIRE(fix.value.has_rmc);
    REQUIRE(parser.ParserCounters().rmc == 1U);

    std::string corrupt = sentence;
    corrupt[corrupt.size() - 4U] = corrupt[corrupt.size() - 4U] == '0' ? '1' : '0';
    FeedNmea(parser, corrupt, 2'000'000U);
    REQUIRE(parser.LatestFix().sequence == 1U);
    REQUIRE(parser.ParserCounters().checksum_errors == 1U);
}

TEST_CASE("NMEA GGA handles southern western coordinates and negative altitude") {
    gasb::gps::NmeaGps parser{};
    FeedNmea(parser, Nmea("GNGGA,123520.50,4807.038,S,01131.000,W,1,08,0.9,-12.3,M,46.9,M,,"),
             3'000'000U);
    const auto fix = parser.LatestFix();
    REQUIRE(fix.validity == gasb::Validity::Valid);
    REQUIRE(fix.value.latitude_deg_e7 == -481'173'000);
    REQUIRE(fix.value.longitude_deg_e7 == -115'166'667);
    REQUIRE(fix.value.utc_time_ms == 45'320'500U);
    REQUIRE(fix.value.fix_quality == 1U);
    REQUIRE(fix.value.satellites == 8U);
    REQUIRE(fix.value.hdop_milli == 900U);
    REQUIRE(fix.value.altitude_mm == -12'300);
    REQUIRE(fix.value.has_gga);
}

TEST_CASE("NMEA no-fix and empty fields are honest and never publish coordinates") {
    gasb::gps::NmeaGps parser{};
    FeedNmea(parser, Nmea("GPRMC,123519,V,,,,,,,230394,,,"), 1U);
    REQUIRE_FALSE(parser.ParserStatus().fix_active);
    REQUIRE(parser.LatestFix().sequence == 0U);
    REQUIRE(parser.ParserCounters().malformed == 0U);

    FeedNmea(parser, Nmea("GPGGA,123520,,,,,0,00,99.99,,,,,,"), 2U);
    REQUIRE_FALSE(parser.ParserStatus().fix_active);
    REQUIRE(parser.LatestFix().sequence == 0U);
    REQUIRE(parser.ParserCounters().gga == 1U);
}

TEST_CASE("NMEA line overflow split input garbage resync and skipped sentences are bounded") {
    gasb::gps::NmeaGps parser{};
    parser.FeedByte('$', 1U);
    for (std::size_t index = 0U; index < gasb::gps::kLineCapacity + 20U; ++index) {
        parser.FeedByte('A', 1U);
    }
    parser.FeedByte('\n', 1U);
    REQUIRE(parser.ParserCounters().line_overflows == 1U);

    const std::string valid = Nmea("GPRMC,123519,A,4807.038,N,01131.000,E,,,230394,,");
    parser.FeedByte('$', 2U);
    parser.FeedByte('X', 2U);
    parser.FeedByte('X', 2U);
    FeedNmea(parser, valid, 3U);
    REQUIRE(parser.ParserCounters().resyncs >= 1U);
    REQUIRE(parser.LatestFix().sequence == 1U);

    FeedNmea(parser, Nmea("GPGSA,A,3,04,05,,,,,,,,,,,1.8,1.0,1.2"), 4U);
    REQUIRE(parser.ParserCounters().skipped == 1U);
}

TEST_CASE("NMEA mutation corpus never publishes out-of-range data and recovers") {
    const std::string valid = Nmea("GPRMC,123519,A,4807.038,N,01131.000,E,1.0,2.0,230394,,");
    for (std::size_t mutation = 0U; mutation < valid.size(); ++mutation) {
        gasb::gps::NmeaGps parser{};
        std::string candidate = valid;
        candidate[mutation] =
            static_cast<char>(static_cast<unsigned char>(candidate[mutation]) ^ 0x5aU);
        FeedNmea(parser, candidate, mutation + 1U);
        const auto fix = parser.LatestFix();
        if (fix.validity == gasb::Validity::Valid) {
            REQUIRE(fix.value.latitude_deg_e7 >= -900'000'000);
            REQUIRE(fix.value.latitude_deg_e7 <= 900'000'000);
            REQUIRE(fix.value.longitude_deg_e7 >= -1'800'000'000);
            REQUIRE(fix.value.longitude_deg_e7 <= 1'800'000'000);
        }
    }

    gasb::gps::NmeaGps parser{};
    std::uint32_t state = 0x12345678U;
    for (std::size_t index = 0U; index < 4096U; ++index) {
        state = state * 1664525U + 1013904223U;
        parser.FeedByte(static_cast<std::uint8_t>(state >> 24U), index);
    }
    FeedNmea(parser, valid, 10'000U);
    REQUIRE(parser.LatestFix().validity == gasb::Validity::Valid);
}

TEST_CASE("GPS stale detection uses active-fix state and an injected clock") {
    gasb::gps::NmeaGps parser{};
    FeedNmea(parser, Nmea("GPRMC,123519,A,4807.038,N,01131.000,E,1.0,2.0,230394,,"), 1'000'000U);
    REQUIRE_FALSE(
        gasb::gps::FixStale(parser.LatestFix(), parser.ParserStatus(), 3'999'999U, 3000U));
    REQUIRE(gasb::gps::FixStale(parser.LatestFix(), parser.ParserStatus(), 4'000'001U, 3000U));
    FeedNmea(parser, Nmea("GPRMC,123520,V,,,,,,,230394,,,"), 4'100'000U);
    REQUIRE(gasb::gps::FixStale(parser.LatestFix(), parser.ParserStatus(), 4'100'000U, 3000U));
}

TEST_CASE("Result carries either a value or an explicit error") {
    const auto success = gasb::Result<std::uint32_t>::Success(42U);
    REQUIRE(success.Ok());
    REQUIRE(success.Error() == gasb::ErrorCode::None);
    REQUIRE(success.Value() == 42U);

    const auto failure =
        gasb::Result<std::uint32_t>::Failure(gasb::ErrorCode::InvalidConfiguration);
    REQUIRE_FALSE(failure.Ok());
    REQUIRE(failure.Error() == gasb::ErrorCode::InvalidConfiguration);
}

TEST_CASE("Board definition locks the actuator PWM relationships at compile time") {
    REQUIRE(gasb::board::AreUnique());
    REQUIRE(gasb::board::PwmSliceForPin(gasb::board::kEscPwmPin) !=
            gasb::board::PwmSliceForPin(gasb::board::kLeftElevonPin));
    REQUIRE(gasb::board::PwmSliceForPin(gasb::board::kLeftElevonPin) ==
            gasb::board::PwmSliceForPin(gasb::board::kRightElevonPin));
}

TEST_CASE("Battery calibration solver reproduces the measured pack voltage") {
    std::uint32_t scale_milli = 0U;
    REQUIRE(gasb::battery::SolveScaleMilli(2200U, 12'200U, scale_milli));
    REQUIRE(scale_milli == 5545U);
    REQUIRE((2200U * scale_milli + 500U) / 1000U == 12'199U);
    REQUIRE_FALSE(gasb::battery::SolveScaleMilli(0U, 12'200U, scale_milli));
    REQUIRE_FALSE(gasb::battery::SolveScaleMilli(1000U, 12'200U, scale_milli));
}

TEST_CASE("Battery estimator classifies disconnected over-range stuck and noisy input") {
    gasb::battery::Configuration configuration{};

    gasb::battery::Estimator disconnected{};
    REQUIRE(disconnected.Update(0U, configuration).fault == gasb::battery::Fault::Disconnected);

    gasb::battery::Estimator floating_pin{};
    REQUIRE(floating_pin.Update(800U, configuration).fault == gasb::battery::Fault::Disconnected);

    gasb::battery::Estimator over_range{};
    REQUIRE(over_range.Update(gasb::battery::kAdcMaximumCount, configuration).fault ==
            gasb::battery::Fault::OverRange);

    gasb::battery::Estimator stuck{};
    gasb::battery::Reading stuck_reading{};
    for (std::uint32_t sample = 0U; sample < gasb::battery::kStuckSampleLimit; ++sample) {
        stuck_reading = stuck.Update(2500U, configuration);
    }
    REQUIRE(stuck_reading.fault == gasb::battery::Fault::Stuck);

    gasb::battery::Estimator noisy{};
    gasb::battery::Reading noisy_reading{};
    for (std::uint32_t sample = 0U; sample < gasb::battery::kStuckSampleLimit * 2U; ++sample) {
        noisy_reading =
            noisy.Update(static_cast<std::uint16_t>(2500U + sample % 2U), configuration);
    }
    REQUIRE(noisy_reading.fault == gasb::battery::Fault::None);
}

TEST_CASE("Battery filter settles and alarm thresholds clear only with hysteresis") {
    gasb::battery::Configuration configuration{};
    configuration.filter_milli_hz = 10'000U;
    gasb::battery::Estimator estimator{};

    const auto raw_for_per_cell = [&configuration](std::uint32_t per_cell_mv) {
        const std::uint64_t pack_mv =
            static_cast<std::uint64_t>(per_cell_mv) * configuration.cell_count;
        return static_cast<std::uint16_t>(
            (pack_mv * 1000U * gasb::battery::kAdcMaximumCount +
             configuration.scale_milli * gasb::battery::kAdcReferenceMv / 2U) /
            (configuration.scale_milli * gasb::battery::kAdcReferenceMv));
    };
    const auto settle = [&estimator, &configuration, &raw_for_per_cell](std::uint32_t per_cell_mv) {
        gasb::battery::Reading reading{};
        for (std::uint32_t sample = 0U; sample < 20U; ++sample) {
            reading = estimator.Update(raw_for_per_cell(per_cell_mv), configuration);
        }
        return reading;
    };

    REQUIRE(settle(4000U).alarm == gasb::battery::Alarm::Normal);
    REQUIRE(settle(3450U).alarm == gasb::battery::Alarm::Warning);
    REQUIRE(settle(3550U).alarm == gasb::battery::Alarm::Warning);
    REQUIRE(settle(3650U).alarm == gasb::battery::Alarm::Normal);
    REQUIRE(settle(3200U).alarm == gasb::battery::Alarm::Critical);
    REQUIRE(settle(3450U).alarm == gasb::battery::Alarm::Warning);
}

TEST_CASE("Phase 2 only permits the disarmed maintenance state transition") {
    gasb::SystemStateMachine machine{};
    REQUIRE(machine.Apply(gasb::StateRequest::BeginSelfTest));
    REQUIRE(machine.Apply(gasb::StateRequest::SelfTestPassed));
    REQUIRE(machine.State() == gasb::SystemState::DISARMED);
    REQUIRE(machine.Apply(gasb::StateRequest::EnterMaintenance));
    REQUIRE(machine.State() == gasb::SystemState::MAINTENANCE);
    REQUIRE_FALSE(machine.Apply(gasb::StateRequest::Arm));
    REQUIRE(machine.State() == gasb::SystemState::MAINTENANCE);
    REQUIRE(machine.Apply(gasb::StateRequest::ExitMaintenance));
    REQUIRE(machine.State() == gasb::SystemState::DISARMED);
}

TEST_CASE("RAM parameters are bounded and maintenance-gated") {
    gasb::RamParameterRegistry parameters{};
    REQUIRE_FALSE(parameters.Set(1U, 1500U, false));
    REQUIRE(parameters.Set(1U, 1500U, true));
    REQUIRE(parameters.Get(1U).Value() == 1500U);
    REQUIRE_FALSE(parameters.Set(1U, 9000U, true));
    REQUIRE_FALSE(parameters.SetString(9U, "new-wifi-secret", false));
    REQUIRE(parameters.SetString(9U, "new-wifi-secret", true));
    char secret[gasb::RamParameterRegistry::kStringCapacity]{};
    REQUIRE(parameters.CopyString(9U, secret, sizeof(secret)));
    REQUIRE(std::string(secret) == "new-wifi-secret");
    REQUIRE_FALSE(parameters.Get(9U));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kRcTimeoutIndex, 350U, false));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kRcTimeoutIndex, 350U, true));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kRcMapRollIndex, 2U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kRcMapRollIndex, 7U, true));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kRcArmLowIndex, 1700U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kRcArmLowIndex, 1350U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kBatteryScaleIndex, 5600U, false));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kBatteryScaleIndex, 8000U, false));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kBatteryCriticalIndex, 3600U, false));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kBatteryWarningIndex, 3600U, false));
    REQUIRE_FALSE(parameters.Set(
        gasb::RamParameterRegistry::kBarometerPressureOversamplingIndex, 8U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kBarometerOdrIndex, 25U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kBarometerPressureOversamplingIndex, 8U,
                           true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kBarometerTemperatureOversamplingIndex, 2U,
                           true));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kBarometerOdrIndex, 100U, true));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kTelemetryBatteryHzIndex, 10U, false));
    REQUIRE_FALSE(parameters.Set(gasb::RamParameterRegistry::kTelemetryBatteryHzIndex, 11U,
                                 false));
    REQUIRE(parameters.Set(gasb::RamParameterRegistry::kTelemetryAttitudeHzIndex, 0U, false));
}

TEST_CASE("Fixed system command queue counts overflow and supports FIFO") {
    gasb::SystemCommandQueue<2U> queue{};
    REQUIRE(queue.TryPush({gasb::SystemCommandKind::EnterMaintenance, 0U, 0U}));
    REQUIRE(queue.TryPush({gasb::SystemCommandKind::ExitMaintenance, 0U, 0U}));
    REQUIRE_FALSE(queue.TryPush({gasb::SystemCommandKind::Reboot, 0U, 0U}));
    REQUIRE(queue.OverflowCount() == 1U);
    REQUIRE(queue.TryPop().Value().kind == gasb::SystemCommandKind::EnterMaintenance);
    REQUIRE(queue.TryPop().Value().kind == gasb::SystemCommandKind::ExitMaintenance);
    REQUIRE_FALSE(queue.TryPop());
}

TEST_CASE("Maintenance timer expires safely and handles a wrapping millisecond counter") {
    gasb::MaintenanceTimer timer{};
    REQUIRE_FALSE(timer.Expired(50U, 30U));
    timer.Enter(1'000U);
    REQUIRE_FALSE(timer.Expired(30'999U, 30U));
    REQUIRE(timer.Expired(31'000U, 30U));
    timer.Exit();
    REQUIRE_FALSE(timer.Expired(31'000U, 30U));

    timer.Enter(0xFFFF'FFF0U);
    REQUIRE(timer.Expired(29'984U, 30U));
}

TEST_CASE("Snapshot metadata is explicit and unit independent") {
    gasb::Snapshot<float> voltage{};
    voltage.value = 11.4F;
    voltage.timestamp_us = 1'234'567U;
    voltage.sequence = 7U;
    voltage.validity = gasb::Validity::Valid;

    REQUIRE(voltage.value == 11.4F);
    REQUIRE(voltage.timestamp_us == 1'234'567U);
    REQUIRE(voltage.sequence == 7U);
    REQUIRE(voltage.validity == gasb::Validity::Valid);
    REQUIRE(gasb::HealthState::NotPresent != gasb::HealthState::Failed);
}

TEST_CASE("Bounded JSON writer escapes content and formats numeric values") {
    char buffer[160]{};
    gasb::web::JsonWriter json(buffer, sizeof(buffer));
    REQUIRE(json.BeginObject());
    REQUIRE(json.Key("message"));
    REQUIRE(json.String("quote=\" line\n"));
    REQUIRE(json.Key("unsigned"));
    REQUIRE(json.Unsigned(4'294'967'295ULL));
    REQUIRE(json.Key("signed"));
    REQUIRE(json.Signed(-42));
    REQUIRE(json.Key("ok"));
    REQUIRE(json.Boolean(true));
    REQUIRE(json.EndObject());
    REQUIRE(json.Ok());
    REQUIRE(std::string(buffer) ==
            R"({"message":"quote=\" line\n","unsigned":4294967295,"signed":-42,"ok":true})");
}

TEST_CASE("Bounded JSON writer reports exhaustion instead of truncating") {
    char buffer[12]{};
    gasb::web::JsonWriter json(buffer, sizeof(buffer));
    REQUIRE(json.BeginObject());
    REQUIRE(json.Key("value"));
    REQUIRE_FALSE(json.String("too long"));
    REQUIRE_FALSE(json.Healthy());
    REQUIRE_FALSE(json.Ok());
}

TEST_CASE("Bounded JSON writer formats fixed-point normalized values") {
    char buffer[96]{};
    gasb::web::JsonWriter json(buffer, sizeof(buffer));
    REQUIRE(json.BeginArray());
    REQUIRE(json.Fixed(-1000, 3U));
    REQUIRE(json.Fixed(0, 3U));
    REQUIRE(json.Fixed(375, 3U));
    REQUIRE(json.Fixed(1000, 3U));
    REQUIRE(json.Fixed(481'173'000, 7U));
    REQUIRE(json.EndArray());
    REQUIRE(json.Ok());
    REQUIRE(std::string(buffer) == "[-1.000,0.000,0.375,1.000,48.1173000]");
}

TEST_CASE("HTTP parser accepts a bounded request without web authentication") {
    constexpr char request[] =
        "GET /api/v1/status HTTP/1.1\r\n"
        "Host: 192.168.4.1\r\n"
        "\r\n";
    const auto result = gasb::web::HttpRequestParser::Parse(request, sizeof(request) - 1U);
    REQUIRE(result);
    REQUIRE(result.request.method == gasb::web::HttpMethod::Get);
    REQUIRE(std::string(result.request.path.data()) == "/api/v1/status");
}

TEST_CASE("HTTP parser rejects malformed, unsafe, and unsupported requests") {
    constexpr char missing_terminator[] = "GET / HTTP/1.1\r\nHost: local\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(missing_terminator, sizeof(missing_terminator) - 1U)
                .error == gasb::web::HttpParseError::Incomplete);

    constexpr char unsupported[] = "TRACE / HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(unsupported, sizeof(unsupported) - 1U).error ==
            gasb::web::HttpParseError::UnsupportedMethod);

    constexpr char traversal[] = "GET /../config HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(traversal, sizeof(traversal) - 1U).error ==
            gasb::web::HttpParseError::InvalidPath);

    std::array<char, gasb::web::HttpRequestParser::kRequestCapacity> oversized{};
    oversized.fill('x');
    REQUIRE(gasb::web::HttpRequestParser::Parse(oversized.data(), oversized.size()).error ==
            gasb::web::HttpParseError::TooLarge);

    std::array<char, 220U> long_line{};
    const char prefix[] = "GET /";
    std::memcpy(long_line.data(), prefix, sizeof(prefix) - 1U);
    long_line.fill('a');
    std::memcpy(long_line.data(), prefix, sizeof(prefix) - 1U);
    constexpr char suffix[] = " HTTP/1.1\r\n\r\n";
    std::memcpy(long_line.data() + long_line.size() - sizeof(suffix), suffix, sizeof(suffix));
    REQUIRE(gasb::web::HttpRequestParser::Parse(long_line.data(), long_line.size() - 1U).error ==
            gasb::web::HttpParseError::TooLarge);

    constexpr char encoded_traversal[] = "GET /%2e%2e/config HTTP/1.1\r\n\r\n";
    REQUIRE(gasb::web::HttpRequestParser::Parse(encoded_traversal, sizeof(encoded_traversal) - 1U)
                .error == gasb::web::HttpParseError::InvalidPath);
}

TEST_CASE("HTTP route table keeps all current endpoints read-only") {
    REQUIRE(gasb::web::RouteTable::SafetyInvariantHolds());
    for (const auto& route : gasb::web::RouteTable::Definitions()) {
        REQUIRE_FALSE(route.mutating);
    }
    REQUIRE(gasb::web::RouteTable::Find(gasb::web::HttpMethod::Get, "/api/v1/rc") != nullptr);
    REQUIRE(gasb::web::RouteTable::Find(gasb::web::HttpMethod::Get, "/api/v1/battery") != nullptr);
    REQUIRE(gasb::web::RouteTable::Find(gasb::web::HttpMethod::Get, "/api/v1/barometer") !=
            nullptr);
    REQUIRE(gasb::web::RouteTable::Find(gasb::web::HttpMethod::Get, "/api/v1/gps") != nullptr);
    REQUIRE(gasb::web::RouteTable::Find(gasb::web::HttpMethod::Get, "/api/v1/imu") != nullptr);
}

TEST_CASE("Dashboard loads its initial task snapshot before occupying an SSE slot") {
    const auto& script = gasb::web::JavaScriptAsset();
    const std::string javascript(script.data, script.size);

    REQUIRE(javascript.find("if(!r.ok)throw Error(r.status)") != std::string::npos);
    REQUIRE(javascript.find("function start(){tasks().then(()=>{connect();") != std::string::npos);
    REQUIRE(javascript.find(".catch(()=>setTimeout(start,1500))") != std::string::npos);
    REQUIRE(javascript.find("r.microseconds.map") != std::string::npos);
    REQUIRE(javascript.find("d.battery") != std::string::npos);
    REQUIRE(javascript.find("d.barometer") != std::string::npos);
    REQUIRE(javascript.find("d.gps") != std::string::npos);
    REQUIRE(javascript.find("d.imu") != std::string::npos);
    const auto& dashboard = gasb::web::DashboardAsset();
    REQUIRE(std::string(dashboard.data, dashboard.size).find("id=\"barometer\"") !=
            std::string::npos);
    REQUIRE(std::string(dashboard.data, dashboard.size).find("id=\"gps\"") != std::string::npos);
    REQUIRE(std::string(dashboard.data, dashboard.size).find("id=\"imu\"") != std::string::npos);
}

TEST_CASE("Armed transition requests Wi-Fi shutdown before it can complete") {
    gasb::WifiStatePolicy policy{};
    REQUIRE(policy.RequestEnable(gasb::SystemState::DISARMED));
    policy.ConfirmActive(true);
    REQUIRE_FALSE(policy.PrepareTransition(gasb::SystemState::ARMED));
    REQUIRE(policy.ShutdownRequested());
    REQUIRE_FALSE(policy.Requested());
    policy.ConfirmActive(false);
    REQUIRE(policy.PrepareTransition(gasb::SystemState::ARMED));
    REQUIRE_FALSE(policy.RequestEnable(gasb::SystemState::ARMED));
}

TEST_CASE("CRSF CRC-8 uses the DVB-S2 0xD5 polynomial") {
    constexpr std::array<std::uint8_t, 9U> vector{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    REQUIRE(gasb::rc::Crc8(vector.data(), vector.size()) == 0xBCU);
}

TEST_CASE("CRSF channel conversion rounds the documented endpoints") {
    REQUIRE(gasb::rc::TicksToMicroseconds(172U) == 987);
    REQUIRE(gasb::rc::TicksToMicroseconds(992U) == 1500);
    REQUIRE(gasb::rc::TicksToMicroseconds(1811U) == 2012);
}

TEST_CASE("CRSF unpack preserves boundary and alternating channel patterns") {
    const std::array<std::array<std::uint16_t, gasb::rc::kChannelCount>, 4U> patterns{{
        {172U, 992U, 1811U, 172U, 992U, 1811U, 172U, 992U, 1811U, 172U, 992U, 1811U, 172U, 992U,
         1811U, 992U},
        {172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U, 172U,
         172U},
        {1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U, 1811U,
         1811U, 1811U, 1811U},
        {172U, 1811U, 172U, 1811U, 172U, 1811U, 172U, 1811U, 172U, 1811U, 172U, 1811U, 172U, 1811U,
         172U, 1811U},
    }};
    for (const auto& expected : patterns) {
        const auto frame = MakeChannelFrame(expected);
        std::array<std::uint16_t, gasb::rc::kChannelCount> actual{};
        REQUIRE(gasb::rc::UnpackChannels(frame.data() + 3U, actual));
        REQUIRE(actual == expected);
    }
}

TEST_CASE("CRSF parser publishes only complete CRC-valid channel snapshots") {
    std::array<std::uint16_t, gasb::rc::kChannelCount> ticks{};
    ticks.fill(gasb::rc::kCenterCrsfTicks);
    const auto frame = MakeChannelFrame(ticks);
    gasb::rc::CrsfParser parser{};

    for (std::size_t index = 0U; index + 1U < frame.size(); ++index) {
        parser.Feed(frame[index], 10'000U);
    }
    REQUIRE(parser.Channels().sequence == 0U);
    REQUIRE(parser.Channels().validity == gasb::Validity::Invalid);

    parser.Feed(frame.back(), 10'000U);
    REQUIRE(parser.Channels().sequence == 1U);
    REQUIRE(parser.Channels().timestamp_us == 10'000U);
    REQUIRE(parser.Channels().validity == gasb::Validity::Valid);
    REQUIRE(parser.Counters().frames_ok == 1U);
    REQUIRE(parser.Counters().rc_frames == 1U);
}

TEST_CASE("CRSF parser rejects bad CRC and resynchronizes across garbage and truncation") {
    std::array<std::uint16_t, gasb::rc::kChannelCount> ticks{};
    ticks.fill(gasb::rc::kCenterCrsfTicks);
    const auto valid = MakeChannelFrame(ticks);
    auto corrupt = valid;
    corrupt.back() ^= 0x01U;
    gasb::rc::CrsfParser parser{};

    const std::array<std::uint8_t, 5U> garbage{0x00U, 0x55U, 0xC8U, 0x01U, 0x7FU};
    Feed(parser, garbage, 1U);
    Feed(parser, corrupt, 2U);
    for (std::size_t index = 0U; index < 10U; ++index) parser.Feed(valid[index], 3U);
    Feed(parser, valid, 4U);

    REQUIRE(parser.Channels().sequence == 1U);
    REQUIRE(parser.Channels().timestamp_us == 4U);
    REQUIRE(parser.Counters().crc_errors >= 2U);
    REQUIRE(parser.Counters().length_errors >= 1U);
    REQUIRE(parser.Counters().resyncs >= 1U);
}

TEST_CASE("CRSF parser accepts back-to-back frames and a frame split across fills") {
    std::array<std::uint16_t, gasb::rc::kChannelCount> ticks{};
    ticks.fill(gasb::rc::kCenterCrsfTicks);
    const auto frame = MakeChannelFrame(ticks);
    gasb::rc::CrsfParser parser{};

    for (std::size_t index = 0U; index < 8U; ++index) parser.Feed(frame[index], 10U);
    for (std::size_t index = 8U; index < frame.size(); ++index) parser.Feed(frame[index], 11U);
    Feed(parser, frame, 12U);

    REQUIRE(parser.Channels().sequence == 2U);
    REQUIRE(parser.Counters().frames_ok == 2U);
    REQUIRE(parser.Counters().rc_frames == 2U);
}

TEST_CASE("CRSF calibration applies deadband reversal expo and configurable AETR map") {
    gasb::rc::Configuration configuration{};
    configuration.channels[0U].deadband_us = 20U;
    configuration.channels[0U].reversed = true;
    configuration.channels[0U].expo = 0.5F;
    gasb::rc::CrsfParser parser{};
    REQUIRE(parser.SetConfiguration(configuration));

    std::array<std::uint16_t, gasb::rc::kChannelCount> ticks{};
    ticks.fill(gasb::rc::kCenterCrsfTicks);
    ticks[0U] = gasb::rc::kMaximumCrsfTicks;
    ticks[4U] = gasb::rc::kMaximumCrsfTicks;
    ticks[5U] = gasb::rc::kMinimumCrsfTicks;
    Feed(parser, MakeChannelFrame(ticks), 20U);

    REQUIRE(parser.Channels().value.mapped.roll < -0.99F);
    REQUIRE(parser.Channels().value.mapped.pitch == 0.0F);
    REQUIRE(parser.Channels().value.mapped.arm_high);
    REQUIRE(parser.Channels().value.mapped.mode == gasb::rc::ReportedMode::Low);

    ticks[4U] = gasb::rc::kCenterCrsfTicks;
    Feed(parser, MakeChannelFrame(ticks), 21U);
    REQUIRE(parser.Channels().value.mapped.arm_high);
    ticks[4U] = gasb::rc::kMinimumCrsfTicks;
    Feed(parser, MakeChannelFrame(ticks), 22U);
    REQUIRE_FALSE(parser.Channels().value.mapped.arm_high);

    configuration.map.pitch = configuration.map.roll;
    REQUIRE_FALSE(parser.SetConfiguration(configuration));
    configuration.map.pitch = 2U;
    configuration.channels[3U].center_us = configuration.channels[3U].minimum_us;
    REQUIRE_FALSE(parser.SetConfiguration(configuration));
}

TEST_CASE("RC calibration registry is maintenance-gated and preserves ordered limits") {
    gasb::rc::RcConfigurationRegistry registry{};
    REQUIRE_FALSE(registry.Set(0U, gasb::rc::CalibrationField::MinimumUs, 900U, false));
    REQUIRE(registry.Set(0U, gasb::rc::CalibrationField::MinimumUs, 900U, true));
    REQUIRE(registry.Set(0U, gasb::rc::CalibrationField::DeadbandUs, 25U, true));
    REQUIRE(registry.Set(0U, gasb::rc::CalibrationField::Reversed, 1U, true));
    REQUIRE(registry.Set(0U, gasb::rc::CalibrationField::ExpoMilli, 400U, true));
    REQUIRE_FALSE(registry.Set(0U, gasb::rc::CalibrationField::CenterUs, 900U, true));
    REQUIRE_FALSE(registry.Set(0U, gasb::rc::CalibrationField::ExpoMilli, 801U, true));
    REQUIRE_FALSE(
        registry.Set(gasb::rc::kChannelCount, gasb::rc::CalibrationField::MinimumUs, 900U, true));

    const auto calibration = registry.Get(0U);
    REQUIRE(calibration.minimum_us == 900);
    REQUIRE(calibration.deadband_us == 25U);
    REQUIRE(calibration.reversed);
    REQUIRE(calibration.expo > 0.399F);
    REQUIRE(calibration.expo < 0.401F);
}

TEST_CASE("CRSF range and frame-age checks use explicit inclusive boundaries") {
    std::array<std::int16_t, gasb::rc::kChannelCount> microseconds{};
    microseconds.fill(1500);
    REQUIRE(gasb::rc::ChannelsWithinRange(microseconds));
    microseconds[7U] = 799;
    REQUIRE_FALSE(gasb::rc::ChannelsWithinRange(microseconds));

    gasb::Snapshot<gasb::rc::ChannelData> channels{};
    channels.validity = gasb::Validity::Valid;
    channels.timestamp_us = 1'000'000U;
    REQUIRE_FALSE(gasb::rc::LinkLost(channels, 1'299'999U, 300U));
    REQUIRE(gasb::rc::LinkLost(channels, 1'300'000U, 300U));
}

TEST_CASE("CRSF link-statistics frame decodes signed radio metrics") {
    std::array<std::uint8_t, 14U> frame{gasb::rc::kFlightControllerAddress,
                                        12U,
                                        gasb::rc::kLinkStatisticsType,
                                        70U,
                                        72U,
                                        98U,
                                        0xF9U,
                                        1U,
                                        3U,
                                        4U,
                                        80U,
                                        90U,
                                        5U,
                                        0U};
    frame.back() = gasb::rc::Crc8(frame.data() + 2U, 11U);
    gasb::rc::CrsfParser parser{};
    Feed(parser, frame, 42U);

    REQUIRE(parser.Link().validity == gasb::Validity::Valid);
    REQUIRE(parser.Link().value.uplink_rssi_ant1_dbm == -70);
    REQUIRE(parser.Link().value.uplink_link_quality_pct == 98U);
    REQUIRE(parser.Link().value.uplink_snr_db == -7);
    REQUIRE(parser.Link().value.downlink_rssi_dbm == -80);
    REQUIRE(parser.Link().value.downlink_snr_db == 5);
}

TEST_CASE("CRSF ISR ring drops newest bytes and preserves queued order") {
    gasb::rc::SpscByteRing<4U> ring{};
    REQUIRE(ring.TryPush(1U));
    REQUIRE(ring.TryPush(2U));
    REQUIRE(ring.TryPush(3U));
    REQUIRE(ring.TryPush(4U));
    REQUIRE_FALSE(ring.TryPush(5U));
    REQUIRE(ring.OverflowCount() == 1U);
    REQUIRE(ring.Size() == 4U);

    std::uint8_t value = 0U;
    for (std::uint8_t expected = 1U; expected <= 4U; ++expected) {
        REQUIRE(ring.TryPop(value));
        REQUIRE(value == expected);
    }
    REQUIRE_FALSE(ring.TryPop(value));
}
