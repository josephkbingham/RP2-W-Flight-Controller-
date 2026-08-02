cmake_minimum_required(VERSION 3.13)

# The Pico SDK must be imported before project().
include(cmake/pico_sdk_import.cmake)

project(pico2w_elrs_reader C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

add_executable(pico2w_elrs_reader
    src/main.c
    src/crsf.c
)

target_include_directories(pico2w_elrs_reader PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
)

target_link_libraries(pico2w_elrs_reader PRIVATE
    pico_stdlib
    hardware_irq
    hardware_uart
)

# Keep strict diagnostics on project code without applying them to SDK sources.
set_source_files_properties(
    src/main.c
    src/crsf.c
    PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic"
)

# Debug Probe serial: UART0 TX=GP0 and RX=GP1 at 115200 baud.
pico_enable_stdio_uart(pico2w_elrs_reader 1)
# USB stdio also exposes the SDK reset interface used by `picotool -f`, while
# UART0 remains available for the Debug Probe serial connection.
pico_enable_stdio_usb(pico2w_elrs_reader 1)

pico_add_extra_outputs(pico2w_elrs_reader)

# ---------------------------------------------------------------------------
# Flashing
#
# Two transports are supported, because they need different cables:
#   * picotool over the Pico's own Micro-USB port; and
#   * OpenOCD over a Raspberry Pi Debug Probe wired to the SWD header.
# ---------------------------------------------------------------------------

# The Pico VS Code extension installs OpenOCD under ~/.pico-sdk/openocd/<ver>,
# which is not on PATH, so search there as well as the usual locations. The
# environment variables are normalized first because a Windows USERPROFILE
# contains backslashes, which file(GLOB) would treat as escapes.
set(_openocd_hint_dirs "")
foreach (_home_var USERPROFILE HOME)
    if (DEFINED ENV{${_home_var}})
        file(TO_CMAKE_PATH "$ENV{${_home_var}}" _home_dir)
        file(GLOB _home_openocd_dirs "${_home_dir}/.pico-sdk/openocd/*")
        list(APPEND _openocd_hint_dirs ${_home_openocd_dirs})
    endif ()
endforeach ()

# NO_CMAKE_FIND_ROOT_PATH matters here: the Pico SDK toolchain file is a
# cross-compiling one, so without it these host tools are searched for inside
# the Arm sysroot and never found.
find_program(OPENOCD_EXECUTABLE
    NAMES openocd
    HINTS ${_openocd_hint_dirs}
    PATH_SUFFIXES bin
    NO_CMAKE_FIND_ROOT_PATH
    DOC "OpenOCD executable used to flash and debug over the SWD Debug Probe"
)

if (OPENOCD_EXECUTABLE)
    get_filename_component(_openocd_bin_dir "${OPENOCD_EXECUTABLE}" DIRECTORY)
    find_path(OPENOCD_SCRIPTS_DIR
        NAMES target/rp2350.cfg
        HINTS "${_openocd_bin_dir}" "${_openocd_bin_dir}/.."
        PATH_SUFFIXES scripts share/openocd/scripts openocd/scripts
        NO_CMAKE_FIND_ROOT_PATH
        DOC "OpenOCD scripts directory containing target/rp2350.cfg"
    )
endif ()

set(OPENOCD_INTERFACE_CFG "interface/cmsis-dap.cfg" CACHE STRING
    "OpenOCD interface config; the Raspberry Pi Debug Probe is CMSIS-DAP")
set(OPENOCD_TARGET_CFG "target/rp2350.cfg" CACHE STRING
    "OpenOCD target config for the Pico 2 W's RP2350")
set(OPENOCD_ADAPTER_SPEED "5000" CACHE STRING
    "SWD clock in kHz; lower this if long jumper wires cause SWD errors")

if (OPENOCD_EXECUTABLE AND OPENOCD_SCRIPTS_DIR)
    message(STATUS "OpenOCD SWD flashing available: ${OPENOCD_EXECUTABLE}")
else ()
    message(STATUS "OpenOCD not found; only native-USB (picotool) flashing is available")
endif ()

# Shared invocation for every flash target. FLASH_METHOD is appended per target.
set(_flash_command
    ${CMAKE_COMMAND}
    "-DPICOTOOL_EXECUTABLE=$<TARGET_FILE:picotool>"
    "-DUF2_FILE=$<TARGET_FILE_DIR:pico2w_elrs_reader>/pico2w_elrs_reader.uf2"
    "-DELF_FILE=$<TARGET_FILE:pico2w_elrs_reader>"
    "-DOPENOCD_EXECUTABLE=${OPENOCD_EXECUTABLE}"
    "-DOPENOCD_SCRIPTS_DIR=${OPENOCD_SCRIPTS_DIR}"
    "-DOPENOCD_INTERFACE_CFG=${OPENOCD_INTERFACE_CFG}"
    "-DOPENOCD_TARGET_CFG=${OPENOCD_TARGET_CFG}"
    "-DOPENOCD_ADAPTER_SPEED=${OPENOCD_ADAPTER_SPEED}"
)
set(_flash_script "${CMAKE_CURRENT_LIST_DIR}/cmake/flash.cmake")

# `flash` rebuilds the firmware, then flashes over whichever cable is present:
# native USB first, falling back to the SWD Debug Probe.
add_custom_target(flash
    COMMAND ${_flash_command} "-DFLASH_METHOD=auto" -P "${_flash_script}"
    DEPENDS pico2w_elrs_reader
    COMMENT "Flashing Pico 2 W (native USB, falling back to SWD)"
    USES_TERMINAL
    VERBATIM
)

# `flash-usb` asks picotool to enter BOOTSEL, program and verify the UF2, and
# execute it. This uses the Pico's native USB connection only.
add_custom_target(flash-usb
    COMMAND ${_flash_command} "-DFLASH_METHOD=usb" -P "${_flash_script}"
    DEPENDS pico2w_elrs_reader
    COMMENT "Flashing Pico 2 W with picotool over native USB"
    USES_TERMINAL
    VERBATIM
)

# `flash-swd` programs, verifies, and resets through the Debug Probe. It needs
# no BOOTSEL and no native USB cable, but the Pico must be powered separately.
add_custom_target(flash-swd
    COMMAND ${_flash_command} "-DFLASH_METHOD=swd" -P "${_flash_script}"
    DEPENDS pico2w_elrs_reader
    COMMENT "Flashing Pico 2 W with OpenOCD over the SWD Debug Probe"
    USES_TERMINAL
    VERBATIM
)
