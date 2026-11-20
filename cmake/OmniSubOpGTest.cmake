# Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
#
# GoogleTest provisioning for the OmniSubOperator tests.
#
# Provider selection (cache variable OMNI_SUBOP_GTEST_PROVIDER):
#   auto   - use an installed googletest when CMake finds one, otherwise fetch
#            the pinned release at configure time (default)
#   system - require an installed googletest (find_package(GTest)); configure
#            fails when it is missing
#   fetch  - always use the pinned release, never the system one (reproducible
#            builds; requires network or OMNI_SUBOP_GTEST_SOURCE_DIR)
#
# Offline / air-gapped builds: point OMNI_SUBOP_GTEST_SOURCE_DIR at a local
# googletest checkout and no network access is needed.
#
# After omni_subop_provide_gtest() returns, link the gtest-based tests against
# ${OMNI_SUBOP_GTEST_MAIN_TARGET}. The variable resolves to GTest::gtest_main
# (CMake >= 3.20 / googletest >= 1.13), GTest::Main (older FindGTest) or the
# plain gtest_main target when googletest comes from FetchContent.

set(
    OMNI_SUBOP_GTEST_PROVIDER "auto"
    CACHE STRING
          "Where the tests get GoogleTest from: auto, system or fetch")
set_property(
    CACHE OMNI_SUBOP_GTEST_PROVIDER PROPERTY STRINGS auto system fetch)

set(
    OMNI_SUBOP_GTEST_TAG "v1.14.0"
    CACHE STRING "GoogleTest release tag used when the sources are fetched")

set(
    OMNI_SUBOP_GTEST_SOURCE_DIR ""
    CACHE PATH
          "Local GoogleTest checkout used instead of fetching from the network")

# Resolves the gtest_main target created by either provider. A macro (not a
# function) so that it assigns OMNI_SUBOP_GTEST_MAIN_TARGET in the caller's
# scope; omni_subop_provide_gtest() then forwards it with PARENT_SCOPE.
macro(_omni_subop_gtest_resolve_target)
    if(TARGET GTest::gtest_main)
        set(OMNI_SUBOP_GTEST_MAIN_TARGET GTest::gtest_main)
    elseif(TARGET GTest::Main)
        set(OMNI_SUBOP_GTEST_MAIN_TARGET GTest::Main)
    elseif(TARGET gtest_main)
        set(OMNI_SUBOP_GTEST_MAIN_TARGET gtest_main)
    else()
        message(
            FATAL_ERROR
                "GoogleTest was provided but no gtest_main target exists; "
                "check the googletest version (>= 1.10) or the provider "
                "selection (OMNI_SUBOP_GTEST_PROVIDER).")
    endif()
endmacro()

function(omni_subop_provide_gtest)
    if(NOT OMNI_SUBOP_GTEST_PROVIDER MATCHES "^(auto|system|fetch)$")
        message(
            FATAL_ERROR
                "Invalid OMNI_SUBOP_GTEST_PROVIDER="
                "'${OMNI_SUBOP_GTEST_PROVIDER}'; use auto, system or fetch.")
    endif()

    set(_try_system FALSE)
    if(OMNI_SUBOP_GTEST_PROVIDER STREQUAL "system")
        set(_try_system TRUE)
    elseif(OMNI_SUBOP_GTEST_PROVIDER STREQUAL "auto"
           AND NOT OMNI_SUBOP_GTEST_SOURCE_DIR)
        set(_try_system TRUE)
    endif()

    if(_try_system)
        find_package(GTest QUIET)
        if(GTest_FOUND)
            _omni_subop_gtest_resolve_target()
            set(OMNI_SUBOP_GTEST_MAIN_TARGET
                "${OMNI_SUBOP_GTEST_MAIN_TARGET}"
                PARENT_SCOPE)
            message(
                STATUS
                    "OmniSubOperator tests: using the installed GoogleTest (${OMNI_SUBOP_GTEST_MAIN_TARGET})"
            )
            return()
        endif()
        if(OMNI_SUBOP_GTEST_PROVIDER STREQUAL "system")
            message(
                FATAL_ERROR
                    "OMNI_SUBOP_GTEST_PROVIDER=system but GoogleTest was not "
                    "found.\n"
                    "Install googletest (e.g. libgtest-dev), pass "
                    "-DCMAKE_PREFIX_PATH=<gtest-prefix>, or switch to "
                    "-DOMNI_SUBOP_GTEST_PROVIDER=auto|fetch.")
        endif()
        message(
            STATUS
                "OmniSubOperator tests: GoogleTest not installed, fetching ${OMNI_SUBOP_GTEST_TAG}"
        )
    endif()

    include(FetchContent)
    if(OMNI_SUBOP_GTEST_SOURCE_DIR)
        message(
            STATUS
                "OmniSubOperator tests: using local GoogleTest at "
                "${OMNI_SUBOP_GTEST_SOURCE_DIR}")
        FetchContent_Declare(googletest
                             SOURCE_DIR "${OMNI_SUBOP_GTEST_SOURCE_DIR}")
    else()
        FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG ${OMNI_SUBOP_GTEST_TAG}
            GIT_SHALLOW TRUE)
    endif()

    # The micro-operator tests only need the gtest framework: skip gmock and
    # the googletest install rules.
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

    FetchContent_MakeAvailable(googletest)

    _omni_subop_gtest_resolve_target()
    set(OMNI_SUBOP_GTEST_MAIN_TARGET
        "${OMNI_SUBOP_GTEST_MAIN_TARGET}"
        PARENT_SCOPE)
    message(
        STATUS
            "OmniSubOperator tests: using fetched GoogleTest (${OMNI_SUBOP_GTEST_MAIN_TARGET})"
    )
endfunction()
