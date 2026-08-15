#include "platform/PicoMpu9250Bus.hpp"

#include <cstddef>
#include <cstdint>

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include "board/BoardDefinition.hpp"

namespace gasb::platform {
namespace {

constexpr std::uint32_t kSpiFrequencyHz = 1'000'000U;
constexpr std::uint32_t kTransactionTimeoutUs = 500U;

}  // namespace

void PicoMpu9250Bus::Initialize() noexcept {
    (void)spi_init(spi0, kSpiFrequencyHz);
    // The installed MPU-9250 module and the planned board use SPI mode 3.
    spi_set_format(spi0, 8U, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    gpio_set_function(board::kImuMisoPin, GPIO_FUNC_SPI);
    gpio_set_function(board::kImuSckPin, GPIO_FUNC_SPI);
    gpio_set_function(board::kImuMosiPin, GPIO_FUNC_SPI);
    gpio_init(board::kImuCsPin);
    gpio_set_dir(board::kImuCsPin, GPIO_OUT);
    gpio_put(board::kImuCsPin, 1);
    initialized_ = true;
}

imu::BusResult PicoMpu9250Bus::TransferByte(std::uint8_t output, std::uint8_t& input,
                                            std::uint64_t started_us) noexcept {
    while (!spi_is_writable(spi0)) {
        if (time_us_64() - started_us >= kTransactionTimeoutUs) return imu::BusResult::Timeout;
    }
    spi_get_hw(spi0)->dr = output;
    while (!spi_is_readable(spi0)) {
        if (time_us_64() - started_us >= kTransactionTimeoutUs) return imu::BusResult::Timeout;
    }
    input = static_cast<std::uint8_t>(spi_get_hw(spi0)->dr);
    return imu::BusResult::Ok;
}

imu::BusResult PicoMpu9250Bus::Read(std::uint8_t reg, std::uint8_t* data,
                                    std::size_t length) noexcept {
    if (!initialized_) Initialize();
    if (data == nullptr || length == 0U) return imu::BusResult::Error;
    const std::uint64_t started_us = time_us_64();
    while (spi_is_readable(spi0)) (void)spi_get_hw(spi0)->dr;
    gpio_put(board::kImuCsPin, 0);
    std::uint8_t discarded = 0U;
    imu::BusResult result =
        TransferByte(static_cast<std::uint8_t>(reg | 0x80U), discarded, started_us);
    for (std::size_t index = 0U; result == imu::BusResult::Ok && index < length; ++index) {
        result = TransferByte(0x00U, data[index], started_us);
    }
    while (result == imu::BusResult::Ok && spi_is_busy(spi0)) {
        if (time_us_64() - started_us >= kTransactionTimeoutUs) result = imu::BusResult::Timeout;
    }
    gpio_put(board::kImuCsPin, 1);
    return result;
}

imu::BusResult PicoMpu9250Bus::Write(std::uint8_t reg, std::uint8_t value) noexcept {
    if (!initialized_) Initialize();
    const std::uint64_t started_us = time_us_64();
    while (spi_is_readable(spi0)) (void)spi_get_hw(spi0)->dr;
    gpio_put(board::kImuCsPin, 0);
    std::uint8_t discarded = 0U;
    imu::BusResult result =
        TransferByte(static_cast<std::uint8_t>(reg & 0x7fU), discarded, started_us);
    if (result == imu::BusResult::Ok) result = TransferByte(value, discarded, started_us);
    while (result == imu::BusResult::Ok && spi_is_busy(spi0)) {
        if (time_us_64() - started_us >= kTransactionTimeoutUs) result = imu::BusResult::Timeout;
    }
    gpio_put(board::kImuCsPin, 1);
    return result;
}

void PicoMpu9250Bus::DelayMicroseconds(std::uint32_t duration_us) noexcept {
    sleep_us(duration_us);
}

imu::BusResult PicoMpu9250Bus::Recover() noexcept {
    gpio_put(board::kImuCsPin, 1);
    if (initialized_) spi_deinit(spi0);
    initialized_ = false;
    Initialize();
    return imu::BusResult::Ok;
}

}  // namespace gasb::platform
