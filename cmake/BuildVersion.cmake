function(gasb_generate_build_info output_file)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GASB_FIRMWARE_VERSION)
    string(STRIP "${GASB_FIRMWARE_VERSION}" GASB_FIRMWARE_VERSION)

    execute_process(
        COMMAND git rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE GASB_GIT_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(NOT GASB_GIT_COMMIT)
        set(GASB_GIT_COMMIT "unknown")
    endif()

    execute_process(
        COMMAND git status --porcelain --untracked-files=normal
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE _gasb_git_status
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(_gasb_git_status)
        set(GASB_GIT_DIRTY "dirty")
    else()
        set(GASB_GIT_DIRTY "clean")
    endif()

    string(TIMESTAMP GASB_BUILD_TIMESTAMP_UTC "%Y-%m-%dT%H:%M:%SZ" UTC)
    set(GASB_BUILD_TYPE "${CMAKE_BUILD_TYPE}")
    set(GASB_BOARD_TARGET "${PICO_BOARD}")
    set(GASB_PLATFORM_TARGET "${PICO_PLATFORM}")
    set(GASB_PICO_SDK_VERSION "${PICO_SDK_VERSION_STRING}")
    set(GASB_FREERTOS_COMMIT "4269c69a16f924c11adeedbb31591f6fad9f41b2")

    get_filename_component(_gasb_output_dir "${output_file}" DIRECTORY)
    file(MAKE_DIRECTORY "${_gasb_output_dir}")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_info.hpp.in"
        "${output_file}"
        @ONLY
    )
endfunction()
