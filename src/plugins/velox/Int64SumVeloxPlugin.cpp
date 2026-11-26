/*
 * Copyright (c) 2026 OmniSubOperator contributors.
 *
 * Int64 SUM velox plugin.
 *
 * This plugin installs only the int64 SUM hook and dispatches only grouped raw
 * and single-group raw batches. Intermediate merge remains engine-native.
 */
#include <atomic>
#include <cstdio>
#include <dlfcn.h>

#include "adapters/velox/SumBatch.h"
#include "velox/exec/OmniSubOpAggregateSeam.h"

namespace omni::subop::velox_plugin {
namespace {

using facebook::velox::exec::OmniSubOpAggregateCall;
using facebook::velox::exec::OmniSubOpAggregateHookResult;

OmniSubOpAggregateHookResult SumHook(
    const OmniSubOpAggregateCall& call,
    int32_t* kernelStatus) {
  if (kernelStatus == nullptr) {
    return OmniSubOpAggregateHookResult::kFatal;
  }
  *kernelStatus = 0;

  if (call.rows == nullptr || call.args == nullptr ||
      call.callbacks.is_initialized == nullptr ||
      call.callbacks.mark_initialized == nullptr) {
    *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
    return OmniSubOpAggregateHookResult::kFatal;
  }

  auto isInitializedAt = [&](char* group) {
    return call.callbacks.is_initialized(call.callbacks.context, group);
  };
  auto markInitializedAt = [&](char* group) {
    call.callbacks.mark_initialized(call.callbacks.context, group);
  };

  switch (call.kind) {
    case facebook::velox::exec::OmniSubOpAggregateKind::kSumRawGrouped:
      *kernelStatus = omni::subop::velox::SumRawBatch(
          call.groups,
          *call.rows,
          *call.args,
          call.state_offset,
          isInitializedAt,
          markInitializedAt,
          nullptr);
      break;
    case facebook::velox::exec::OmniSubOpAggregateKind::kSumRawSingle:
      *kernelStatus = omni::subop::velox::SumRawSingleGroup(
          call.single_group,
          *call.rows,
          *call.args,
          call.state_offset,
          isInitializedAt,
          markInitializedAt,
          nullptr);
      break;
  }

  if (*kernelStatus == omni::subop::SUM_OK) {
    return OmniSubOpAggregateHookResult::kHandled;
  }
  if (*kernelStatus == omni::subop::SUM_UNSUPPORTED ||
      *kernelStatus == omni::subop::SUM_INVALID_ARGUMENT) {
    return OmniSubOpAggregateHookResult::kNotHandled;
  }
  return OmniSubOpAggregateHookResult::kFatal;
}

} // namespace

std::atomic<bool> g_registered{false};

bool IsRegistered() {
  return g_registered.load(std::memory_order_acquire);
}

void Register() {
#if defined(__linux__)
  using SetHookFn = void (*)(
      facebook::velox::exec::OmniSubOpAggregateHook);
  void* velox = dlopen("libvelox.so", RTLD_LAZY);
  if (velox == nullptr) {
    std::fprintf(
        stderr,
        "[OmniSubOperator] int64 SUM plugin: libvelox.so not loaded\n");
    return;
  }
  auto setHook = reinterpret_cast<SetHookFn>(
      dlsym(velox, "omniSubOpSetAggregateHook"));
  if (setHook == nullptr) {
    std::fprintf(
        stderr,
        "[OmniSubOperator] int64 SUM plugin: seam setter not found\n");
    return;
  }
  setHook(&SumHook);
  g_registered.store(true, std::memory_order_release);
  std::fprintf(
      stdout, "[OmniSubOperator] int64 SUM plugin: hook installed\n");
#endif
}

void Unregister() {
#if defined(__linux__)
  using SetHookFn = void (*)(
      facebook::velox::exec::OmniSubOpAggregateHook);
  auto setHook = reinterpret_cast<SetHookFn>(
      dlsym(RTLD_DEFAULT, "omniSubOpSetAggregateHook"));
  if (setHook == nullptr) {
    void* velox = dlopen("libvelox.so", RTLD_LAZY);
    if (velox != nullptr) {
      setHook = reinterpret_cast<SetHookFn>(
          dlsym(velox, "omniSubOpSetAggregateHook"));
    }
  }
  if (setHook != nullptr) {
    setHook(nullptr);
  }
  g_registered.store(false, std::memory_order_release);
#endif
}

} // namespace omni::subop::velox_plugin

extern "C" void registerUdf() {
  omni::subop::velox_plugin::Register();
}

extern "C" int omniSubOpVeloxPluginRegister() {
  omni::subop::velox_plugin::Register();
  return omni::subop::velox_plugin::IsRegistered() ? 0 : -1;
}

extern "C" int omniSubOpVeloxPluginUnregister() {
  omni::subop::velox_plugin::Unregister();
  return 0;
}

extern "C" int omniSubOpVeloxPluginIsRegistered() {
  return omni::subop::velox_plugin::IsRegistered() ? 1 : 0;
}
