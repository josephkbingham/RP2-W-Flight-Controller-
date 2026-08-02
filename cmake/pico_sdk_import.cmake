# Pico SDK importer. An explicit PICO_SDK_PATH still wins, but on Windows this
# also discovers SDK/toolchain versions installed by the Raspberry Pi Pico
# VS Code extension under %USERPROFILE%/.pico-sdk.
if (DEFINED ENV{PICO_SDK_PATH} AND (NOT PICO_SDK_PATH))
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif ()

if (NOT PICO_SDK_PATH)
    set(_pico_sdk_candidates)

    if (DEFINED ENV{USERPROFILE})
        file(TO_CMAKE_PATH "$ENV{USERPROFILE}" _pico_user_home)
        file(GLOB _pico_extension_sdks LIST_DIRECTORIES true
            "${_pico_user_home}/.pico-sdk/sdk/*")
        list(SORT _pico_extension_sdks)
        list(REVERSE _pico_extension_sdks)
        list(APPEND _pico_sdk_candidates
            ${_pico_extension_sdks}
            "${_pico_user_home}/pico/pico-sdk")
    endif ()

    if (DEFINED ENV{HOME})
        file(TO_CMAKE_PATH "$ENV{HOME}" _pico_home)
        file(GLOB _pico_home_sdks LIST_DIRECTORIES true
            "${_pico_home}/.pico-sdk/sdk/*")
        list(SORT _pico_home_sdks)
        list(REVERSE _pico_home_sdks)
        list(APPEND _pico_sdk_candidates
            ${_pico_home_sdks}
            "${_pico_home}/pico/pico-sdk")
    endif ()

    foreach (_candidate IN LISTS _pico_sdk_candidates)
        if (EXISTS "${_candidate}/external/pico_sdk_import.cmake")
            set(PICO_SDK_PATH "${_candidate}")
            message(STATUS "Auto-detected Pico SDK: ${PICO_SDK_PATH}")
            break()
        endif ()
    endforeach ()
endif ()

set(PICO_SDK_PATH "${PICO_SDK_PATH}" CACHE PATH "Path to the Raspberry Pi Pico SDK")

if (NOT PICO_SDK_PATH)
    message(FATAL_ERROR
        "PICO_SDK_PATH is not set. Install pico-sdk, initialize its submodules, "
        "then set PICO_SDK_PATH or pass -DPICO_SDK_PATH=/path/to/pico-sdk.")
endif ()

get_filename_component(PICO_SDK_PATH "${PICO_SDK_PATH}" REALPATH BASE_DIR "${CMAKE_BINARY_DIR}")

if (NOT EXISTS "${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
    message(FATAL_ERROR "PICO_SDK_PATH does not point to a valid Pico SDK: ${PICO_SDK_PATH}")
endif ()

# The Pico extension installs versioned Arm toolchains alongside the SDK. The
# SDK consumes this cache variable later, when project() enables C/C++/ASM.
if (NOT PICO_TOOLCHAIN_PATH AND DEFINED _pico_user_home)
    file(GLOB _pico_toolchains LIST_DIRECTORIES true
        "${_pico_user_home}/.pico-sdk/toolchain/*/bin")
    list(SORT _pico_toolchains)
    list(REVERSE _pico_toolchains)
    foreach (_candidate IN LISTS _pico_toolchains)
        if (EXISTS "${_candidate}/arm-none-eabi-gcc.exe" OR
            EXISTS "${_candidate}/arm-none-eabi-gcc")
            set(PICO_TOOLCHAIN_PATH "${_candidate}" CACHE PATH
                "Path to the Arm GNU toolchain")
            message(STATUS "Auto-detected Pico toolchain: ${PICO_TOOLCHAIN_PATH}")
            break()
        endif ()
    endforeach ()
endif ()

include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
