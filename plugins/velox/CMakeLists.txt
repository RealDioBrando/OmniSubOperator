cmake_minimum_required(VERSION 3.16)
project(OmniSubOperatorVeloxPlugin)

# This plugin does NOT link velox — velox symbols are resolved from
# the host process at runtime. It only needs the velox headers.
# Set VELOX_INCLUDE_DIR to the velox source tree.

set(OMNI_SUBOP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(hash_keys_velox_plugin SHARED
  HashKeysBatchVeloxPlugin.cpp
)

target_include_directories(hash_keys_velox_plugin PRIVATE
  ${OMNI_SUBOP_SOURCE_DIR}/kernel
  ${OMNI_SUBOP_SOURCE_DIR}/adapters
  ${VELOX_INCLUDE_DIR}
)

# Inline the core into the plugin to eliminate cross-library calls
target_compile_definitions(hash_keys_velox_plugin PRIVATE
  OMNI_SUBOP_BUILDING
  OMNI_SUBOP_INLINE_CORE
)

set_target_properties(hash_keys_velox_plugin PROPERTIES
  OUTPUT_NAME "hash_keys_velox_plugin"
  PREFIX "lib"
)

# Don't link velox — symbols resolved from host
target_link_libraries(hash_keys_velox_plugin PRIVATE dl)
