#ifndef GASB_PLATFORM_PICO_BMP388_BUS_HPP
#define GASB_PLATFORM_PICO_BMP388_BUS_HPP

#include <cstddef>
#include <cstdint>

#include "barometer/Bmp388.hpp"

namespace gasb::platform {

class PicoBmp388Bus final : public barometer::IRegisterBus {
public:
    void Initialize() noexcept;
    barometer::BusResult Read(std::uint8_t address, std::uint8_t reg, std::uint8_t* data,
                              std::size_t length) noexcept override;
    barometer::BusResult Write(std::uint8_t address, std::uint8_t reg,
                               std::uint8_t value) noexcept override;
    void DelayMicroseconds(std::uint32_t duration_us) noexcept override;
    barometer::BusResult Recover() noexcept override;

private:
    bool initialized_{false};
};

}  // namespace gasb::platform

#endif
