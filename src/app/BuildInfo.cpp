#include "app/BuildInfo.hpp"

#include <cstdio>

#include "gasb/build_info.hpp"

namespace gasb::app {

const char* BuildInfo::GitCommit() {
    return generated::kGitCommit;
}

void BuildInfo::Print() {
    std::printf("\nGASB ONE\n");
    std::printf("phase:       10 - MPU-9250 and flight-loop skeleton\n");
    std::printf("firmware:    %s\n", generated::kFirmwareVersion);
    std::printf("git:         %s (%s)\n", generated::kGitCommit, generated::kGitState);
    std::printf("pico-sdk:    %s\n", generated::kPicoSdkVersion);
    std::printf("FreeRTOS:    %s\n", generated::kFreeRtosCommit);
    std::printf("build:       %s\n", generated::kBuildType);
    std::printf("compiler:    %s\n", __VERSION__);
    std::printf("timestamp:   %s\n", generated::kBuildTimestampUtc);
    std::printf("board:       %s\n", generated::kBoardTarget);
    std::printf("platform:    %s (Arm Cortex-M33)\n", generated::kPlatformTarget);
    std::printf("console:     USB CDC only; UART0=CRSF, UART1=GPS NMEA; SPI0=IMU\n");
    std::printf("outputs:     GP2/GP4/GP5/GP7 SIO-low; PWM disabled; connect no actuators\n");
    std::printf("network:     AP-only 192.168.4.1; WPA2; web auth off; forced off before arm\n");
}

}  // namespace gasb::app
