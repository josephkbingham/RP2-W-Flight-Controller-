#ifndef GASB_PLATFORM_BOARD_PLATFORM_HPP
#define GASB_PLATFORM_BOARD_PLATFORM_HPP

#include <cstdint>

namespace gasb::platform {

enum class ResetReason : std::uint8_t {
    PowerOn = 0,
    Brownout,
    External,
    Debug,
    WatchdogTimeout,
    Other,
};

void InitializeSafePins() noexcept;
[[nodiscard]] ResetReason CaptureResetReason() noexcept;
[[nodiscard]] const char* ToString(ResetReason reason) noexcept;
void SetStatusLed(bool on) noexcept;
void RequestReboot(std::uint32_t delay_ms) noexcept;

}  // namespace gasb::platform

#endif
