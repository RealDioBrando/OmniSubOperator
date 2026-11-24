cmake_minimum_required(VERSION 3.16)
project(OmniSubOperator VERSION 0.1.0 LANGUAGES C CXX)

option(OMNI_SUBOP_BUILD_TESTS "Build unit tests" ON)
option(OMNI_SUBOP_BUILD_PLUGIN "Build velox plugin (requires velox headers)" OFF)
option(OMNI_SUBOP_INLINE_CORE  "Inline core into plugin (eliminate cross-lib calls)" ON)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------
# Core library: libomni_subop.so
# ---------------------------------------------------------------------------
add_library(omni_subop SHARED
  kernel/hash_keys_batch.cpp
  kernel/hash_keys_rows_batch.cpp
)

target_include_directories(omni_subop PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/kernel>
  $<INSTALL_INTERFACE:include>
)

target_compile_definitions(omni_subop PRIVATE OMNI_SUBOP_BUILDING)

# NEON support on AArch64
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|ARM64")
  target_compile_definitions(omni_subop PRIVATE OMNI_SUBOP_HAS_NEON=1)
  target_compile_options(omni_subop PRIVATE -O2)
endif()

# ---------------------------------------------------------------------------
# Optional: unit tests
# ---------------------------------------------------------------------------
if(OMNI_SUBOP_BUILD_TESTS)
  enable_testing()

  add_executable(hash_keys_batch_test
    tests/hash_keys_batch_test.cpp
  )
  target_link_libraries(hash_keys_batch_test PRIVATE omni_subop)
  target_compile_options(hash_keys_batch_test PRIVATE -O1)

  add_executable(hash_keys_rows_batch_test
    tests/hash_keys_rows_batch_test.cpp
  )
  target_link_libraries(hash_keys_rows_batch_test PRIVATE omni_subop)
  target_compile_options(hash_keys_rows_batch_test PRIVATE -O1)

  add_test(NAME hash_keys_batch COMMAND hash_keys_batch_test)
  add_test(NAME hash_keys_rows_batch COMMAND hash_keys_rows_batch_test)
endif()

# ---------------------------------------------------------------------------
# Install rules
# ---------------------------------------------------------------------------
install(TARGETS omni_subop LIBRARY DESTINATION lib)
install(DIRECTORY kernel/ DESTINATION include
  FILES_MATCHING PATTERN "*.h"
)
# The omniruntime adapter is consumed by the OmniOperator engine build
# (omni_subop_hash_hook.cpp includes it); it requires the engine headers on
# the consumer side and is therefore never compiled here.
install(DIRECTORY adapters/omniruntime/ DESTINATION include/adapters/omniruntime
  FILES_MATCHING PATTERN "*.h"
)
