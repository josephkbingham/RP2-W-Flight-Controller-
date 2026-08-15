add_executable(gasb_one_native_tests
    test_contracts.cpp
    test_configuration.cpp
    ../../src/web/WebAssets.cpp
)

target_link_libraries(gasb_one_native_tests PRIVATE
    gasb_contracts
    Catch2::Catch2WithMain
)

if(GASB_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(gasb_one_native_tests PRIVATE
        -fno-omit-frame-pointer
        -fsanitize=address,undefined
    )
    target_link_options(gasb_one_native_tests PRIVATE
        -fno-omit-frame-pointer
        -fsanitize=address,undefined
    )
endif()

include(Catch)
catch_discover_tests(gasb_one_native_tests)
