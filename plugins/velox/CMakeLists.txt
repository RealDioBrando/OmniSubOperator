cmake_minimum_required(VERSION 3.16)
project(OmniSubOperatorVeloxPlugin)

# This plugin does NOT link velox — velox symbols are resolved from
# the host process at runtime. It only needs the velox headers.
# Set VELOX_INCLUDE_DIR to the velox source tree.

set(OMNI_SUBOP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# OMNI_SUBOP_INLINE_CORE: compile the kernel entry sources into the
# plugin so the .so is self-contained — the host process (velox) does
# not need libomni_subop.so on its library path for the plugin to
# resolve. Without this the plugin would carry undefined references to
# omni_subop_hash_keys_* and dlopen would fail at load time.
add_library(hash_keys_velox_plugin SHARED
  HashKeysBatchVeloxPlugin.cpp
  ${OMNI_SUBOP_SOURCE_DIR}/kernel/hash_keys_batch.cpp
  ${OMNI_SUBOP_SOURCE_DIR}/kernel/hash_keys_rows_batch.cpp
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

# Link against the host velox library: the JVM loads libvelox.so with
# RTLD_LOCAL, so a plugin relying on lazy binding to "symbols resolved
# from host" cannot see velox symbols at call time (symbol lookup error
# kills the executor JVM). A DT_NEEDED dependency binds the plugin's
# velox references directly; at runtime the loader matches the SONAME
# against the already-loaded libvelox.so instance. Pass the full path to
# the built libvelox.so via -DVELOX_LIBRARY=<dir>/libvelox.so.
if(NOT DEFINED VELOX_LIBRARY OR NOT EXISTS "${VELOX_LIBRARY}")
  message(FATAL_ERROR
    "VELOX_LIBRARY must point to the host velox shared library "
    "(e.g. <gluten>/cpp/build/releases/libvelox.so)")
endif()
target_link_libraries(hash_keys_velox_plugin PRIVATE dl "${VELOX_LIBRARY}")
