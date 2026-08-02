# GASB ONE deliberately uses the exact project-local FreeRTOS-Kernel submodule.
set(FREERTOS_KERNEL_PATH "${CMAKE_CURRENT_LIST_DIR}/third_party/FreeRTOS-Kernel"
    CACHE PATH "Pinned GASB ONE FreeRTOS-Kernel path" FORCE)

set(_gasb_freertos_import
    "${FREERTOS_KERNEL_PATH}/portable/ThirdParty/Community-Supported-Ports/GCC/RP2350_ARM_NTZ/FreeRTOS_Kernel_import.cmake")
if(NOT EXISTS "${_gasb_freertos_import}")
    message(FATAL_ERROR
        "Pinned RP2350 Arm FreeRTOS port is missing. Run: git submodule update --init --recursive")
endif()

include("${_gasb_freertos_import}")
