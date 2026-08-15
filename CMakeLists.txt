cmake_minimum_required(VERSION 3.22)

option(GASB_NATIVE_BUILD "Build host-side unit tests instead of RP2350 firmware" OFF)
option(GASB_ENABLE_SANITIZERS "Enable host address/undefined-behaviour sanitizers" OFF)

if(GASB_NATIVE_BUILD)
    project(gasb_one_native LANGUAGES CXX)

    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

    include(CTest)
    include(cmake/CompilerWarnings.cmake)

    add_library(gasb_contracts INTERFACE)
    target_include_directories(gasb_contracts INTERFACE "${CMAKE_CURRENT_LIST_DIR}/include")
    gasb_apply_project_warnings(gasb_contracts)

    add_subdirectory(third_party/Catch2 EXCLUDE_FROM_ALL)
    add_subdirectory(tests/native)

    add_custom_target(check-no-arduino
        COMMAND "${CMAKE_COMMAND}"
            "-DGASB_SOURCE_DIR=${CMAKE_CURRENT_LIST_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/CheckNoArduino.cmake"
        VERBATIM
    )
    add_test(NAME no_arduino_dependencies
        COMMAND "${CMAKE_COMMAND}"
            "-DGASB_SOURCE_DIR=${CMAKE_CURRENT_LIST_DIR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/CheckNoArduino.cmake"
    )

    return()
endif()

set(PICO_BOARD pico2_w CACHE STRING "Board type")
include(pico_sdk_import.cmake)

project(gasb_one VERSION 0.1.0 LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# Pico SDK 2.2.0 uses the GNU `asm` spelling in its C sources.
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

pico_sdk_init()
include(FreeRTOS_Kernel_import.cmake)
include(cmake/CompilerWarnings.cmake)
include(cmake/BuildVersion.cmake)

if(NOT PICO_PLATFORM STREQUAL "rp2350-arm-s")
    message(FATAL_ERROR "GASB ONE requires RP2350 Arm secure platform; got '${PICO_PLATFORM}'")
endif()

gasb_generate_build_info("${CMAKE_CURRENT_BINARY_DIR}/generated/gasb/build_info.hpp")

set(GASB_PROJECT_SOURCES
    src/main.cpp
    src/app/Application.cpp
    src/app/BuildInfo.cpp
    src/network/DhcpServer.cpp
    src/network/NetworkDiagnostics.cpp
    src/platform/BoardPlatform.cpp
    src/platform/PicoBatteryMonitor.cpp
    src/platform/PicoBmp388Bus.cpp
    src/platform/PicoMpu9250Bus.cpp
    src/storage/FlashConfigurationBackend.cpp
    src/web/HttpServer.cpp
    src/web/WebAssets.cpp
)

add_executable(gasb_one ${GASB_PROJECT_SOURCES})

# Phase 5 owns the lower 2 MiB for the active image, reserves the upper half
# for future OTA staging, and uses only the final two 4 KiB sectors for the
# dual configuration store.  Generate the SDK linker script verbatim with
# additional assertions so an oversized firmware image fails the link.
set(_gasb_default_linker_script
    "${PICO_SDK_PATH}/src/rp2_common/pico_crt0/rp2350/memmap_default.ld")
set(_gasb_phase5_linker_script
    "${CMAKE_CURRENT_BINARY_DIR}/generated/gasb_phase5_memmap.ld")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_gasb_default_linker_script}")
file(READ "${_gasb_default_linker_script}" _gasb_linker_contents)
string(APPEND _gasb_linker_contents
    "\nASSERT(ORIGIN(FLASH) == 0x10000000, \"GASB requires XIP flash at 0x10000000\")\n"
    "ASSERT(LENGTH(FLASH) == 0x400000, \"GASB Phase 5 requires 4 MiB flash\")\n"
    "ASSERT(__flash_binary_end <= 0x10200000, \"GASB active image exceeds reserved 2 MiB region\")\n")
file(WRITE "${_gasb_phase5_linker_script}" "${_gasb_linker_contents}")
pico_set_linker_script(gasb_one "${_gasb_phase5_linker_script}")

target_include_directories(gasb_one PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/include"
    "${CMAKE_CURRENT_LIST_DIR}/config"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

gasb_apply_project_source_warnings(${GASB_PROJECT_SOURCES})

target_link_libraries(gasb_one PRIVATE
    pico_stdlib
    hardware_gpio
    hardware_adc
    hardware_flash
    hardware_i2c
    hardware_spi
    hardware_uart
    hardware_watchdog
    FreeRTOS-Kernel-Static
    FreeRTOS-Kernel-Heap4
    pico_flash
    pico_cyw43_arch_lwip_sys_freertos
)

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_definitions(gasb_one PRIVATE GASB_ENABLE_DESTRUCTIVE_FLASH_TESTS=1)
endif()

target_compile_definitions(gasb_one PRIVATE
    PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=2000
    PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=1
    CYW43_TASK_PRIORITY=13
    CYW43_TASK_STACK_SIZE=1024
)

# Capture bounded AP ingress evidence before the SDK copies a frame into an
# lwIP pbuf. GNU ld's wrapper keeps the vendored Pico SDK submodule untouched.
target_link_options(gasb_one PRIVATE "LINKER:--wrap=cyw43_cb_process_ethernet")

get_filename_component(_gasb_toolchain_bin "${CMAKE_C_COMPILER}" DIRECTORY)
find_program(GASB_SIZE_EXECUTABLE
    NAMES arm-none-eabi-size arm-none-eabi-size.exe
    HINTS "${_gasb_toolchain_bin}"
    NO_CMAKE_FIND_ROOT_PATH
    REQUIRED
)

pico_enable_stdio_uart(gasb_one 0)
pico_enable_stdio_usb(gasb_one 1)
pico_set_program_name(gasb_one "GASB ONE")
pico_set_program_version(gasb_one "${PROJECT_VERSION}")
pico_add_extra_outputs(gasb_one)

add_custom_command(TARGET gasb_one POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DSIZE_TOOL=${GASB_SIZE_EXECUTABLE}"
        "-DELF_FILE=$<TARGET_FILE:gasb_one>"
        "-DOUTPUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/gasb_one.size.txt"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/WriteSizeReport.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/gasb_one.size.txt"
    COMMENT "Writing firmware size report"
    VERBATIM
)

add_custom_target(size
    COMMAND "${CMAKE_COMMAND}" -E cat "${CMAKE_CURRENT_BINARY_DIR}/gasb_one.size.txt"
    DEPENDS gasb_one
    USES_TERMINAL
)

add_custom_target(check-no-arduino
    COMMAND "${CMAKE_COMMAND}"
        "-DGASB_SOURCE_DIR=${CMAKE_CURRENT_LIST_DIR}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/CheckNoArduino.cmake"
    VERBATIM
)

set(GASB_OPENOCD_INTERFACE_CFG "interface/cmsis-dap.cfg" CACHE STRING "OpenOCD probe interface")
set(GASB_OPENOCD_TARGET_CFG "target/rp2350.cfg" CACHE STRING "OpenOCD RP2350 target")
set(GASB_OPENOCD_ADAPTER_SPEED "5000" CACHE STRING "SWD speed in kHz")
set(GASB_DEBUG_PROBE_SERIAL "" CACHE STRING "Optional Debug Probe serial number")

set(_gasb_openocd_hints "")
foreach(_env_name PICO_OPENOCD_PATH OPENOCD_PATH)
    if(DEFINED ENV{${_env_name}})
        file(TO_CMAKE_PATH "$ENV{${_env_name}}" _gasb_openocd_hint)
        list(APPEND _gasb_openocd_hints "${_gasb_openocd_hint}")
    endif()
endforeach()
find_program(GASB_OPENOCD_EXECUTABLE NAMES openocd openocd.exe
    HINTS ${_gasb_openocd_hints} PATH_SUFFIXES bin NO_CMAKE_FIND_ROOT_PATH)
find_path(GASB_OPENOCD_SCRIPTS_DIR NAMES target/rp2350.cfg
    HINTS ${_gasb_openocd_hints} PATH_SUFFIXES scripts share/openocd/scripts
    NO_CMAKE_FIND_ROOT_PATH)

if(TARGET picotool)
    set(_gasb_picotool "$<TARGET_FILE:picotool>")
else()
    find_program(_gasb_picotool NAMES picotool picotool.exe NO_CMAKE_FIND_ROOT_PATH)
endif()

set(_gasb_flash_command
    "${CMAKE_COMMAND}"
    "-DPICOTOOL_EXECUTABLE=${_gasb_picotool}"
    "-DUF2_FILE=$<TARGET_FILE_DIR:gasb_one>/gasb_one.uf2"
    "-DELF_FILE=$<TARGET_FILE:gasb_one>"
    "-DOPENOCD_EXECUTABLE=${GASB_OPENOCD_EXECUTABLE}"
    "-DOPENOCD_SCRIPTS_DIR=${GASB_OPENOCD_SCRIPTS_DIR}"
    "-DOPENOCD_INTERFACE_CFG=${GASB_OPENOCD_INTERFACE_CFG}"
    "-DOPENOCD_TARGET_CFG=${GASB_OPENOCD_TARGET_CFG}"
    "-DOPENOCD_ADAPTER_SPEED=${GASB_OPENOCD_ADAPTER_SPEED}"
    "-DDEBUG_PROBE_SERIAL=${GASB_DEBUG_PROBE_SERIAL}"
)

foreach(_method auto usb swd)
    if(_method STREQUAL "auto")
        set(_target flash)
    else()
        set(_target "flash-${_method}")
    endif()
    add_custom_target(${_target}
        COMMAND ${_gasb_flash_command}
            "-DFLASH_METHOD=${_method}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/flash.cmake"
        DEPENDS gasb_one
        USES_TERMINAL
        VERBATIM
    )
endforeach()
