if(NOT SIZE_TOOL OR NOT EXISTS "${SIZE_TOOL}")
    message(FATAL_ERROR "Arm size tool not found: '${SIZE_TOOL}'")
endif()
if(NOT ELF_FILE OR NOT EXISTS "${ELF_FILE}")
    message(FATAL_ERROR "Firmware ELF not found: '${ELF_FILE}'")
endif()

execute_process(
    COMMAND "${SIZE_TOOL}" --format=berkeley "${ELF_FILE}"
    RESULT_VARIABLE _gasb_size_result
    OUTPUT_VARIABLE _gasb_size_output
    ERROR_VARIABLE _gasb_size_error
)
if(NOT _gasb_size_result EQUAL 0)
    message(FATAL_ERROR "Size report failed: ${_gasb_size_error}")
endif()
file(WRITE "${OUTPUT_FILE}" "${_gasb_size_output}")
message(STATUS "Firmware size report: ${OUTPUT_FILE}")
