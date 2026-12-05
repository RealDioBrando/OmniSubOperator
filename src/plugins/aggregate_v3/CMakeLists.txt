# Aggregate SubOp v3 provider plugin. The plugin contains control-plane
# registration only; arithmetic remains in libomni_subop.

cmake_minimum_required(VERSION 3.14)

add_library(omni_subop_aggregate_velox_v3 SHARED
    AggregateV3VeloxPlugin.cpp)
target_compile_features(omni_subop_aggregate_velox_v3 PRIVATE cxx_std_17)
target_link_libraries(omni_subop_aggregate_velox_v3 PRIVATE
    omni_subop ${CMAKE_DL_LIBS})

set_target_properties(omni_subop_aggregate_velox_v3 PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "omni_subop_aggregate_velox_v3"
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    INSTALL_RPATH "$ORIGIN")

install(TARGETS omni_subop_aggregate_velox_v3
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

if(OMNI_SUBOP_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_aggregate_v3_plugin_load_test_source
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/plugin/AggregateV3PluginLoadTest.cpp")
    add_executable(AggregateV3PluginLoadTest
        "${_aggregate_v3_plugin_load_test_source}")
    target_compile_features(AggregateV3PluginLoadTest PRIVATE cxx_std_17)
    target_compile_definitions(AggregateV3PluginLoadTest PRIVATE
        OMNI_SUBOP_TEST_PLUGIN_PATH="$<TARGET_FILE:omni_subop_aggregate_velox_v3>")
    # The test executable is the host in this dependency-free load test. Export
    # its registry stubs so the plugin's RTLD_DEFAULT lookup resolves them.
    set_target_properties(AggregateV3PluginLoadTest PROPERTIES ENABLE_EXPORTS TRUE)
    target_link_libraries(AggregateV3PluginLoadTest PRIVATE
        omni_subop ${CMAKE_DL_LIBS})
    add_dependencies(AggregateV3PluginLoadTest
        omni_subop_aggregate_velox_v3)
    set_target_properties(AggregateV3PluginLoadTest PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME AggregateV3PluginLoadTest
             COMMAND AggregateV3PluginLoadTest)
    set_tests_properties(AggregateV3PluginLoadTest PROPERTIES
        ENVIRONMENT "LD_LIBRARY_PATH=${CMAKE_BINARY_DIR}/lib:$ENV{LD_LIBRARY_PATH}")
endif()
