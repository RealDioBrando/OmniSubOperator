# Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
#
# Linux-only Aggregate SubOp v3 library. This source tree intentionally contains
# only the v3 aggregate kernels, public ABI, provider plugin, tests, and package
# metadata.

cmake_minimum_required(VERSION 3.14)

project(
    omni_subop
    VERSION 3.0.0
    DESCRIPTION "Aggregate SubOp v3 shared micro-operator library"
    LANGUAGES C CXX)

option(OMNI_SUBOP_BUILD_SHARED "Build libomni_subop as a shared library" ON)
option(OMNI_SUBOP_BUILD_TESTS "Build Aggregate SubOp v3 tests" ON)
option(OMNI_SUBOP_BUILD_VELOX_PLUGIN
       "Build the Aggregate SubOp v3 Velox provider plugin" OFF)

if(OMNI_SUBOP_BUILD_SHARED)
    set(OMNI_SUBOP_LIBRARY_TYPE SHARED)
else()
    set(OMNI_SUBOP_LIBRARY_TYPE STATIC)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(OMNI_SUBOP_AGGREGATE_V3_SOURCES
    src/kernel/aggregate/aggregate_v3.cpp
    src/kernel/aggregate/count_v3.cpp
    src/kernel/aggregate/decimal_sum_v3.cpp
    src/kernel/aggregate/min_max_i64_v3.cpp
    src/kernel/aggregate/sum_i64_v3.cpp)

add_library(omni_subop ${OMNI_SUBOP_LIBRARY_TYPE}
            ${OMNI_SUBOP_AGGREGATE_V3_SOURCES})
add_library(omni_subop::omni_subop ALIAS omni_subop)
target_compile_features(omni_subop PUBLIC cxx_std_17)
target_include_directories(
    omni_subop
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

if(NOT OMNI_SUBOP_BUILD_SHARED)
    target_compile_definitions(omni_subop PUBLIC OMNI_SUBOP_STATIC=1)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(omni_subop PRIVATE -Wall -Wextra)
endif()

set_target_properties(
    omni_subop
    PROPERTIES CXX_VISIBILITY_PRESET hidden
               VISIBILITY_INLINES_HIDDEN YES
               OUTPUT_NAME "omni_subop"
               EXPORT_NAME "omni_subop_aggregate_v3"
               POSITION_INDEPENDENT_CODE ON
               VERSION 3.0.0
               SOVERSION 3
               RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
               LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

install(TARGETS omni_subop
    EXPORT OmniSubOpAggregateV3Targets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

# Install only the versioned public contract. Kernel implementation details and
# test fixtures remain build-tree-only.
install(DIRECTORY src/omni_subop/aggregate
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/omni_subop"
    FILES_MATCHING PATTERN "*.h")

set(OMNI_SUBOP_AGGREGATE_V3_CMAKE_DIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/OmniSubOpAggregateV3")
configure_package_config_file(
    cmake/OmniSubOpAggregateV3Config.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/OmniSubOpAggregateV3Config.cmake"
    INSTALL_DESTINATION "${OMNI_SUBOP_AGGREGATE_V3_CMAKE_DIR}")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/OmniSubOpAggregateV3ConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)
install(EXPORT OmniSubOpAggregateV3Targets
    FILE OmniSubOpAggregateV3Targets.cmake
    NAMESPACE OmniSubOpAggregateV3::
    DESTINATION "${OMNI_SUBOP_AGGREGATE_V3_CMAKE_DIR}")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/OmniSubOpAggregateV3Config.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/OmniSubOpAggregateV3ConfigVersion.cmake"
    DESTINATION "${OMNI_SUBOP_AGGREGATE_V3_CMAKE_DIR}")

if(OMNI_SUBOP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(OMNI_SUBOP_BUILD_VELOX_PLUGIN)
    add_subdirectory(src/plugins/aggregate_v3)
endif()
