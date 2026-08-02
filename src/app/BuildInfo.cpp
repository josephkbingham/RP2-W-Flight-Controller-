#include "app/BuildInfo.hpp"

#include <cstdio>

#include "gasb/build_info.hpp"

namespace gasb::app {

void BuildInfo::Print() {
    std::printf("\nGASB ONE\n");
    std::printf("phase:       1 - native toolchain and SMP skeleton\n");
    std::printf("firmware:    %s\n", generated::kFirmwareVersion);
    std::printf("git:         %s (%s)\n", generated::kGitCommit, generated::kGitState);
    std::printf("pico-sdk:    %s\n", generated::kPicoSdkVersion);
    std::printf("FreeRTOS:    %s\n", generated::kFreeRtosCommit);
    std::printf("build:       %s\n", generated::kBuildType);
    std::printf("compiler:    %s\n", __VERSION__);
    std::printf("timestamp:   %s\n", generated::kBuildTimestampUtc);
    std::printf("board:       %s\n", generated::kBoardTarget);
    std::printf("platform:    %s (Arm Cortex-M33)\n", generated::kPlatformTarget);
    std::printf("console:     USB CDC only; UART0=CRSF reserved, UART1=GPS reserved\n");
    std::printf("outputs:     unconfigured; connect no actuators or external modules\n");
}

}  // namespace gasb::app
