# GASB ONE deliberately uses the exact project-local Pico SDK submodule.
set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/third_party/pico-sdk" CACHE PATH
    "Pinned GASB ONE Pico SDK path" FORCE)

if(NOT EXISTS "${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
    message(FATAL_ERROR
        "Pinned Pico SDK is missing. Run: git submodule update --init --recursive")
endif()

include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
