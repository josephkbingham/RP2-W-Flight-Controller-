function(gasb_apply_project_warnings target)
    if(MSVC)
        target_compile_options(${target} INTERFACE /W4 /WX)
        return()
    endif()

    set(_gasb_warnings
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wshadow
        -Wdouble-promotion
        -Wformat=2
        -Wundef
        -Werror
    )

    get_target_property(_gasb_target_type ${target} TYPE)
    if(_gasb_target_type STREQUAL "INTERFACE_LIBRARY")
        target_compile_options(${target} INTERFACE ${_gasb_warnings})
    else()
        target_compile_options(${target} PRIVATE ${_gasb_warnings})
    endif()
endfunction()

function(gasb_apply_project_source_warnings)
    if(MSVC)
        set(_gasb_source_warnings /W4 /WX)
    else()
        set(_gasb_source_warnings
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wshadow
            -Wdouble-promotion
            -Wformat=2
            -Wundef
            -Werror
            -fno-exceptions
            -fno-rtti
        )
    endif()

    set_source_files_properties(${ARGN} PROPERTIES
        COMPILE_OPTIONS "${_gasb_source_warnings}"
    )
endfunction()
