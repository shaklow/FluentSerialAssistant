cmake_minimum_required(VERSION 3.16)
project(FluentSerialDeviceProtocols LANGUAGES C)

add_library(fsa_device STATIC src/fsa_device.c)
target_include_directories(fsa_device PUBLIC src)
target_compile_features(fsa_device PUBLIC c_std_99)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(fsa_device_demo demo/stdio_device.c)
    target_link_libraries(fsa_device_demo PRIVATE fsa_device)

    include(CTest)
    if(BUILD_TESTING)
        add_executable(fsa_device_test tests/test_device.c)
        target_link_libraries(fsa_device_test PRIVATE fsa_device)
        add_test(NAME fsa_device_protocols COMMAND fsa_device_test)
    endif()
endif()
