# Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
#
# Aggregate SubOp v3 tests. Each C++ test is a dependency-free executable with
# its own main(); CTest also runs the installed-package consumer.

file(GLOB OMNI_SUBOP_AGGREGATE_TEST_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/aggregate/*Test.cpp")

add_executable(AggregateV3CAbiTest
    "${CMAKE_CURRENT_SOURCE_DIR}/aggregate/AggregateV3CAbiTest.c")
target_compile_features(AggregateV3CAbiTest PRIVATE c_std_11)
set_target_properties(AggregateV3CAbiTest PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_link_libraries(AggregateV3CAbiTest PRIVATE omni_subop::omni_subop)
add_test(NAME AggregateV3CAbiTest COMMAND AggregateV3CAbiTest)

foreach(test_source IN LISTS OMNI_SUBOP_AGGREGATE_TEST_SOURCES)
    get_filename_component(test_name "${test_source}" NAME_WE)
    add_executable(${test_name} "${test_source}")
    target_compile_features(${test_name} PRIVATE cxx_std_20)
    target_link_libraries(${test_name} PRIVATE omni_subop::omni_subop)
    set_target_properties(${test_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${test_name} PRIVATE -Wall -Wextra)
    endif()

    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

set(_omni_subop_install_test_build_type "${CMAKE_BUILD_TYPE}")
if(NOT _omni_subop_install_test_build_type)
    set(_omni_subop_install_test_build_type "Release")
endif()
add_test(
    NAME AggregateV3InstalledConsumerTest
    COMMAND "${CMAKE_COMMAND}"
        "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
        "-DPROJECT_ROOT=${CMAKE_SOURCE_DIR}"
        "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DBUILD_TYPE=${_omni_subop_install_test_build_type}"
        "-DINSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/install/AggregateV3InstalledConsumerTest.cmake")
set_tests_properties(AggregateV3InstalledConsumerTest PROPERTIES TIMEOUT 120)
