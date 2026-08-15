#include "platform/PicoBmp388Bus.hpp"

#include <cstddef>
#include <cstdint>

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/error.h"
#include "pico/stdlib.h"

#include "board/BoardDefinition.hpp"

namespace gasb::platform {
namespace {

constexpr std::uint32_t kBusFrequencyHz = 400'000U;
constexpr std::uint32_t kTransactionTimeoutUs = 5'000U;

[[nodiscard]] barometer::BusResult Translate(int result,
                                             std::size_t expected) noexcept {
    if (result == PICO_ERROR_TIMEOUT) return barometer::BusResult::Timeout;
    if (result < 0 || static_cast<std::size_t>(result) != expected) {
        return barometer::BusResult::Error;
    }
    return barometer::BusResult::Ok;
}

[[nodiscard]] std::uint32_t Remaining(std::uint64_t start_us) noexcept {
    const std::uint64_t elapsed = time_us_64() - start_us;
    return elapsed >= kTransactionTimeoutUs
               ? 0U
               : static_cast<std::uint32_t>(kTransactionTimeoutUs - elapsed);
}

}  // namespace

void PicoBmp388Bus::Initialize() noexcept {
    (void)i2c_init(i2c0, kBusFrequencyHz);
    gpio_set_function(board::kBarometerSdaPin, GPIO_FUNC_I2C);
    gpio_set_function(board::kBarometerSclPin, GPIO_FUNC_I2C);
    // Internal pull-ups make an unpopulated bus settle high. The breakout must
    // still provide suitable external pull-ups (normally 4.7 kOhm) for 400 kHz.
    gpio_pull_up(board::kBarometerSdaPin);
    gpio_pull_up(board::kBarometerSclPin);
    initialized_ = true;
}

barometer::BusResult PicoBmp388Bus::Read(std::uint8_t address, std::uint8_t reg,
                                        std::uint8_t* data,
                                        std::size_t length) noexcept {
    if (!initialized_) Initialize();
    if (data == nullptr || length == 0U) return barometer::BusResult::Error;
    const std::uint64_t start_us = time_us_64();
    const int address_result = i2c_write_timeout_us(
        i2c0, address, &reg, 1U, true, kTransactionTimeoutUs);
    const barometer::BusResult address_status = Translate(address_result, 1U);
    if (address_status != barometer::BusResult::Ok) return address_status;
    const std::uint32_t remaining = Remaining(start_us);
    if (remaining == 0U) return barometer::BusResult::Timeout;
    const int data_result =
        i2c_read_timeout_us(i2c0, address, data, length, false, remaining);
    return Translate(data_result, length);
}

barometer::BusResult PicoBmp388Bus::Write(std::uint8_t address,
                                         std::uint8_t reg,
                                         std::uint8_t value) noexcept {
    if (!initialized_) Initialize();
    const std::uint8_t data[]{reg, value};
    return Translate(i2c_write_timeout_us(i2c0, address, data, sizeof(data),
                                          false, kTransactionTimeoutUs),
                     sizeof(data));
}

void PicoBmp388Bus::DelayMicroseconds(std::uint32_t duration_us) noexcept {
    sleep_us(duration_us);
}

barometer::BusResult PicoBmp388Bus::Recover() noexcept {
    // A failed slave can hold SDA low. Temporarily release SDA, pulse SCL up to
    // nine times, synthesize a STOP, then restore the hardware controller. The
    // complete recovery is bounded to well below one millisecond.
    if (initialized_) i2c_deinit(i2c0);
    gpio_init(board::kBarometerSdaPin);
    gpio_init(board::kBarometerSclPin);
    gpio_pull_up(board::kBarometerSdaPin);
    gpio_pull_up(board::kBarometerSclPin);
    gpio_set_dir(board::kBarometerSdaPin, GPIO_IN);
    gpio_set_dir(board::kBarometerSclPin, GPIO_OUT);
    gpio_put(board::kBarometerSclPin, 1);
    sleep_us(5U);
    for (std::uint32_t pulse = 0U;
         pulse < 9U && gpio_get(board::kBarometerSdaPin) == 0; ++pulse) {
        gpio_put(board::kBarometerSclPin, 0);
        sleep_us(5U);
        gpio_put(board::kBarometerSclPin, 1);
        sleep_us(5U);
    }
    gpio_set_dir(board::kBarometerSdaPin, GPIO_OUT);
    gpio_put(board::kBarometerSdaPin, 0);
    sleep_us(5U);
    gpio_put(board::kBarometerSclPin, 1);
    sleep_us(5U);
    gpio_set_dir(board::kBarometerSdaPin, GPIO_IN);
    sleep_us(5U);
    initialized_ = false;
    Initialize();
    return gpio_get(board::kBarometerSdaPin) != 0
               ? barometer::BusResult::Ok
               : barometer::BusResult::Error;
}

}  // namespace gasb::platform
