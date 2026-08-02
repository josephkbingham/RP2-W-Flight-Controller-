if(NOT GASB_SOURCE_DIR)
    message(FATAL_ERROR "GASB_SOURCE_DIR is required")
endif()

file(GLOB_RECURSE _gasb_project_files
    "${GASB_SOURCE_DIR}/src/*.[ch]"
    "${GASB_SOURCE_DIR}/src/*.[ch]pp"
    "${GASB_SOURCE_DIR}/include/*.[ch]"
    "${GASB_SOURCE_DIR}/include/*.[ch]pp"
    "${GASB_SOURCE_DIR}/config/*.[ch]"
    "${GASB_SOURCE_DIR}/config/*.[ch]pp"
)

set(_gasb_forbidden_regex
    "(#include[ \t]*[<\"]Arduino\\.h|[.]ino([^A-Za-z0-9_]|$)|digitalWrite[ \t]*[(]|analogWrite[ \t]*[(]|Arduino[ \t]*String|void[ \t]+setup[ \t]*[(]|void[ \t]+loop[ \t]*[(])")

foreach(_gasb_file IN LISTS _gasb_project_files)
    file(READ "${_gasb_file}" _gasb_content)
    if(_gasb_content MATCHES "${_gasb_forbidden_regex}")
        message(FATAL_ERROR "Forbidden Arduino symbol or dependency in ${_gasb_file}")
    endif()
endforeach()

message(STATUS "No Arduino dependencies or symbols found in project code")
