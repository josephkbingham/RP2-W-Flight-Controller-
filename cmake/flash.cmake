# Flash driver for the `flash`, `flash-usb`, and `flash-swd` targets.
#
# FLASH_METHOD selects the transport:
#   usb  - picotool over the Pico's native Micro-USB port (needs BOOTSEL or a
#          running Pico SDK USB application exposing the reset interface);
#   swd  - OpenOCD over a Raspberry Pi Debug Probe on the SWD header (needs no
#          BOOTSEL, but the Pico must be powered separately); or
#   auto - try USB, then fall back to SWD.

# These are single-argument set() calls on purpose: a multi-argument set()
# builds a list, which message() would print with ';' separators.
set(_usb_hint
"picotool uses the Pico 2 W's own Micro-USB port. The Debug Probe's USB port \
is not a substitute. If no application exposing the Pico SDK USB reset \
interface is running, disconnect Pico power, hold BOOTSEL, reconnect its \
Micro-USB port, then release BOOTSEL."
)

set(_swd_hint
"OpenOCD drives the Debug Probe's SWD header (SWCLK / GND / SWDIO). The probe \
does not power the target, so the Pico 2 W still needs its own supply -- USB \
or VSYS. 'cannot read IDR' means the probe is fine but the target is \
unpowered, miswired, or missing a common ground."
)

function(_flash_run_step _label _result_var)
    message(STATUS "${_label}")
    # Output is intentionally not captured so progress streams to the terminal.
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE _step_result
    )
    set(${_result_var} "${_step_result}" PARENT_SCOPE)
endfunction()

function(_flash_via_usb _result_var)
    if (NOT PICOTOOL_EXECUTABLE OR NOT EXISTS "${PICOTOOL_EXECUTABLE}")
        message(STATUS "picotool executable not found: ${PICOTOOL_EXECUTABLE}")
        set(${_result_var} "no-tool" PARENT_SCOPE)
        return()
    endif ()

    if (NOT UF2_FILE OR NOT EXISTS "${UF2_FILE}")
        message(FATAL_ERROR "Firmware UF2 not found: ${UF2_FILE}")
    endif ()

    _flash_run_step("Flashing ${UF2_FILE} over native USB (picotool)" _result
        "${PICOTOOL_EXECUTABLE}" load -f -v -x "${UF2_FILE}"
    )
    set(${_result_var} "${_result}" PARENT_SCOPE)
endfunction()

function(_flash_via_swd _result_var)
    if (NOT OPENOCD_EXECUTABLE OR NOT EXISTS "${OPENOCD_EXECUTABLE}")
        message(STATUS "OpenOCD executable not found: ${OPENOCD_EXECUTABLE}")
        set(${_result_var} "no-tool" PARENT_SCOPE)
        return()
    endif ()

    if (NOT OPENOCD_SCRIPTS_DIR OR NOT IS_DIRECTORY "${OPENOCD_SCRIPTS_DIR}")
        message(STATUS "OpenOCD scripts directory not found: ${OPENOCD_SCRIPTS_DIR}")
        set(${_result_var} "no-tool" PARENT_SCOPE)
        return()
    endif ()

    if (NOT ELF_FILE OR NOT EXISTS "${ELF_FILE}")
        message(FATAL_ERROR "Firmware ELF not found: ${ELF_FILE}")
    endif ()

    set(_openocd_args
        -s "${OPENOCD_SCRIPTS_DIR}"
        -f "${OPENOCD_INTERFACE_CFG}"
        -f "${OPENOCD_TARGET_CFG}"
        -c "adapter speed ${OPENOCD_ADAPTER_SPEED}"
    )
    if (DEFINED DEBUG_PROBE_SERIAL AND NOT DEBUG_PROBE_SERIAL STREQUAL "")
        list(APPEND _openocd_args -c "adapter serial ${DEBUG_PROBE_SERIAL}")
    endif ()
    list(APPEND _openocd_args -c "program \"${ELF_FILE}\" verify reset exit")

    _flash_run_step("Flashing ${ELF_FILE} over SWD (OpenOCD via Debug Probe)" _result
        "${OPENOCD_EXECUTABLE}" ${_openocd_args}
    )
    set(${_result_var} "${_result}" PARENT_SCOPE)
endfunction()

if (NOT DEFINED FLASH_METHOD)
    set(FLASH_METHOD "auto")
endif ()

if (FLASH_METHOD STREQUAL "usb")
    _flash_via_usb(_result)
    if (NOT "${_result}" STREQUAL "0")
        message(FATAL_ERROR "picotool flash failed (${_result}).\n\n${_usb_hint}")
    endif ()
elseif (FLASH_METHOD STREQUAL "swd")
    _flash_via_swd(_result)
    if (NOT "${_result}" STREQUAL "0")
        message(FATAL_ERROR "OpenOCD flash failed (${_result}).\n\n${_swd_hint}")
    endif ()
elseif (FLASH_METHOD STREQUAL "auto")
    _flash_via_usb(_usb_result)
    if ("${_usb_result}" STREQUAL "0")
        set(_result 0)
    else ()
        message(STATUS "Native USB flash unavailable (${_usb_result}); trying SWD")
        _flash_via_swd(_swd_result)
        set(_result "${_swd_result}")
        if (NOT "${_result}" STREQUAL "0")
            message(FATAL_ERROR
                "Both flash transports failed: picotool/USB (${_usb_result}) "
                "and OpenOCD/SWD (${_swd_result}).\n\n"
                "USB path: ${_usb_hint}\n\n"
                "SWD path: ${_swd_hint}"
            )
        endif ()
    endif ()
else ()
    message(FATAL_ERROR "Unknown FLASH_METHOD '${FLASH_METHOD}'; expected auto, usb, or swd")
endif ()

message(STATUS "Flash and verification completed")
