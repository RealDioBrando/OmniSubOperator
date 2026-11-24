/*
 * OmniSubOperator - Micro-operator library for OmniRuntime and Velox
 * Export macro definitions for dynamic library symbol visibility.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef OMNI_SUBOP_EXPORT_H
#define OMNI_SUBOP_EXPORT_H

#if defined(_WIN32) || defined(__CYGWIN__)
  #ifdef OMNI_SUBOP_BUILDING
    #define OMNI_SUBOP_API __declspec(dllexport)
  #else
    #define OMNI_SUBOP_API __declspec(dllimport)
  #endif
  #define OMNI_SUBOP_LOCAL
#else
  #define OMNI_SUBOP_API __attribute__((visibility("default")))
  #define OMNI_SUBOP_LOCAL  __attribute__((visibility("hidden")))
#endif

#endif /* OMNI_SUBOP_EXPORT_H */
