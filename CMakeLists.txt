# Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
#
# OmniSubOperator: shared micro-operator library for native engines
# (velox / OmniOperator).
#
# Layout
# ------
#   src/kernel/common/  shared declarations used by every micro-operator
#                       (export macros, error codes)
#   src/kernel/         engine-agnostic micro-operator implementations (one C
#                       ABI header + one translation unit per micro-operator)
#   src/adapters/       per-engine adapters (header-only; included by the
#                       engines)
#   src/plugins/        per-engine runtime plugins (e.g. the velox plugin .so)
#   tests/              standalone unit tests (no engine dependency; the harness
#                       style, self-contained or gtest, is detected per file)
#   cmake/              CMake helper modules (GoogleTest provisioning)
#
# Adding a new micro-operator only requires dropping src/kernel/<op>.{h,cpp}
# and tests/<op>Test.cpp; the build picks them up automatically.

cmake_minimum_required(VERSION 3.14)

project(
    omni_suboperator
    VERSION 0.2.0
    DESCRIPTION "Engine-agnostic micro-operators shared by native engines"
    LANGUAGES CXX)

# Helper modules shipped with the project (GoogleTest provisioning).
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

option(OMNI_SUBOP_BUILD_SHARED "Build libomni_subop as a shared library" ON)
option(OMNI_SUBOP_BUILD_TESTS "Build standalone micro-operator tests" ON)
option(OMNI_SUBOP_BUILD_VELOX_PLUGIN "Build the optional Velox plugins" OFF)
option(OMNI_SUBOP_BUILD_BENCHMARKS "Build standalone micro-operator benchmarks" OFF)
option(OMNI_SUBOP_ENABLE_SVE "Compile the optional ARM SVE walker" OFF)

if(OMNI_SUBOP_BUILD_SHARED)
    set(OMNI_SUBOP_LIBRARY_TYPE SHARED)
else()
    set(OMNI_SUBOP_LIBRARY_TYPE STATIC)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

file(GLOB OMNI_SUBOP_KERNEL_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/kernel/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/kernel/*/*.cpp)

add_library(omni_subop ${OMNI_SUBOP_LIBRARY_TYPE} ${OMNI_SUBOP_KERNEL_SOURCES})
add_library(omni_subop::omni_subop ALIAS omni_subop)

target_compile_features(omni_subop PUBLIC cxx_std_17)

if(OMNI_SUBOP_ENABLE_SVE)
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
        message(WARNING "OMNI_SUBOP_ENABLE_SVE is only supported on aarch64/arm64")
    else()
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag("-march=native" OMNI_SUBOP_COMPILER_SUPPORTS_MARCH_NATIVE)
        if(OMNI_SUBOP_COMPILER_SUPPORTS_MARCH_NATIVE)
            target_compile_options(omni_subop PUBLIC -march=native)
        else()
            target_compile_options(omni_subop PUBLIC -march=armv8.2-a+sve)
        endif()
    endif()
endif()

# The repository layout is preserved on install
# (<prefix>/include/kernel/..., <prefix>/include/adapters/...), so engines
# include "kernel/extract_strings_batch.h" / "adapters/<engine>/...".
target_include_directories(
    omni_subop
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

target_compile_definitions(omni_subop PRIVATE OMNI_SUBOP_VERSION_STRING="${PROJECT_VERSION}")
if(OMNI_SUBOP_BUILD_SHARED)
    target_compile_definitions(omni_subop PRIVATE OMNI_SUBOP_BUILD=1)
else()
    # Static build: consumers must see plain declarations.
    target_compile_definitions(omni_subop PUBLIC OMNI_SUBOP_STATIC=1)
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)")
    target_compile_options(omni_subop PRIVATE -O3)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(omni_subop PRIVATE -Wall -Wextra)
endif()

set_target_properties(
    omni_subop
    PROPERTIES CXX_VISIBILITY_PRESET hidden
               VISIBILITY_INLINES_HIDDEN YES
               OUTPUT_NAME "omni_subop"
               POSITION_INDEPENDENT_CODE ON)

install(TARGETS omni_subop DESTINATION ${CMAKE_INSTALL_PREFIX}/lib)
install(DIRECTORY src/kernel src/adapters
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h")

if(OMNI_SUBOP_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(OMNI_SUBOP_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if(OMNI_SUBOP_BUILD_VELOX_PLUGIN)
    add_subdirectory(src/plugins/velox)
endif()
