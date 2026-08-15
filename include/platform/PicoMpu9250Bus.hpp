#ifndef GASB_PLATFORM_PICO_MPU9250_BUS_HPP
#define GASB_PLATFORM_PICO_MPU9250_BUS_HPP

#include <cstddef>
#include <cstdint>

#include "imu/Mpu9250.hpp"

namespace gasb::platform {

class PicoMpu9250Bus final : public imu::IRegisterBus {
public:
    void Initialize() noexcept;
    imu::BusResult Read(std::uint8_t reg, std::uint8_t* data,
                        std::size_t length) noexcept override;
    imu::BusResult Write(std::uint8_t reg, std::uint8_t value) noexcept override;
    void DelayMicroseconds(std::uint32_t duration_us) noexcept override;
    imu::BusResult Recover() noexcept override;

private:
    imu::BusResult TransferByte(std::uint8_t output, std::uint8_t& input,
                                std::uint64_t started_us) noexcept;
    bool initialized_{false};
};

}  // namespace gasb::platform

#endif
