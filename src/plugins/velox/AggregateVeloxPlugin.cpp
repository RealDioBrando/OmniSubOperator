/*
 * Copyright (c) 2026 OmniSubOperator contributors.
 *
 * Velox aggregate plugin.
 *
 * The plugin owns hook registration and aggregate-call dispatch only. It does
 * not own group lookup, accumulator layout, partial serialization, spill, or
 * final extraction. Engine-specific data is translated by the Velox adapters
 * before any shared kernel is entered.
 *
 * The host Velox build must provide the seam declared in velox/exec/Aggregate.h:
 *   extern "C" void omniSubOpSetAggregateHook(OmniSubOpAggregateHook hook);
 *
 * The plugin intentionally does not compile a second aggregate implementation.
 */

#include "velox/exec/Aggregate.h"
#include "velox/functions/sparksql/aggregates/DecimalSumAggregate.h"

#include "adapters/velox/CountBatch.h"
#include "adapters/velox/DecimalSumBatch.h"
#include "adapters/velox/MinMaxBatch.h"
#include "adapters/velox/SumBatch.h"

#if defined(__linux__)
#include <dlfcn.h>
#endif

#include <atomic>
#include <cstdio>

namespace {

using facebook::velox::exec::OmniSubOpAggregateCall;
using facebook::velox::exec::OmniSubOpAggregateHookResult;
using facebook::velox::exec::OmniSubOpAggregateKind;
using facebook::velox::exec::OmniSubOpDecimalAccumulatorKind;
using facebook::velox::exec::OmniSubOpMinMaxKind;

std::atomic<bool> g_registered{false};

bool IsCountFallbackStatus(int32_t status) {
  return status == OMNI_SUBOP_COUNT_INVALID_ARGUMENT ||
      status == OMNI_SUBOP_COUNT_UNSUPPORTED_ENCODING;
}

bool IsSumFallbackStatus(int32_t status) {
  return status == omni::subop::SUM_UNSUPPORTED ||
      status == omni::subop::SUM_INVALID_ARGUMENT;
}

template <typename Finish>
OmniSubOpAggregateHookResult FinishResult(int32_t status, Finish finish) {
  if (status == 0) {
    return OmniSubOpAggregateHookResult::kHandled;
  }
  return finish(status);
}

template <typename IsInitializedAt, typename MarkInitializedAt>
OmniSubOpAggregateHookResult DispatchSumLike(
    const OmniSubOpAggregateCall& call,
    IsInitializedAt isInitializedAt,
    MarkInitializedAt markInitializedAt,
    int32_t* kernelStatus) {
  omni::subop::SumResult result{};
  switch (call.kind) {
    case OmniSubOpAggregateKind::kSumRawGrouped:
      *kernelStatus = omni::subop::velox::SumRawBatch(
          call.groups,
          *call.rows,
          *call.args,
          call.state_offset,
          isInitializedAt,
          markInitializedAt,
          &result);
      break;
    case OmniSubOpAggregateKind::kSumRawSingle:
      *kernelStatus = omni::subop::velox::SumRawSingleGroup(
          call.single_group,
          *call.rows,
          *call.args,
          call.state_offset,
          isInitializedAt,
          markInitializedAt,
          &result);
      break;
    case OmniSubOpAggregateKind::kMinMaxRawGrouped: {
      const auto kind =
          call.min_max.kind == OmniSubOpMinMaxKind::kMax
          ? omni::subop::MIN_MAX_MAX
          : omni::subop::MIN_MAX_MIN;
      *kernelStatus = omni::subop::velox::MinMaxRawBatch(
          call.groups,
          *call.rows,
          *call.args,
          call.state_offset,
          kind,
          isInitializedAt,
          markInitializedAt,
          &result);
      break;
    }
    default:
      return OmniSubOpAggregateHookResult::kNotHandled;
  }
  return FinishResult(*kernelStatus, [](int32_t status) {
    return IsSumFallbackStatus(status)
        ? OmniSubOpAggregateHookResult::kNotHandled
        : OmniSubOpAggregateHookResult::kFatal;
  });
}

template <typename TInputType, typename TSumType, uint8_t ResultPrecision>
OmniSubOpAggregateHookResult DispatchDecimalRawPrecision(
    const OmniSubOpAggregateCall& call,
    int32_t* kernelStatus) {
  using AccumulatorType = typename facebook::velox::functions::aggregate::
      sparksql::DecimalSumAggregate<
          TInputType,
          TSumType,
          ResultPrecision>::AccumulatorType;
  auto markInitializedAt = [&](char* group) {
    call.callbacks.mark_initialized(call.callbacks.context, group);
  };
  omni::subop::SumResult result{};
  *kernelStatus = omni::subop::velox::DecimalSumRawBatch<
      TInputType,
      AccumulatorType>(
      call.groups,
      *call.rows,
      *call.args,
      call.state_offset,
      markInitializedAt,
      &result);
  return FinishResult(*kernelStatus, [](int32_t status) {
    return IsSumFallbackStatus(status)
        ? OmniSubOpAggregateHookResult::kNotHandled
        : OmniSubOpAggregateHookResult::kFatal;
  });
}

template <typename TInputType, typename TSumType>
OmniSubOpAggregateHookResult DispatchDecimalRaw(
    const OmniSubOpAggregateCall& call,
    int32_t* kernelStatus) {
  switch (static_cast<uint8_t>(call.decimal_sum.result_precision)) {
#define OMNI_SUBOP_DECIMAL_PRECISION_CASE(precision) \
  case precision:                                    \
    return DispatchDecimalRawPrecision<TInputType, TSumType, precision>( \
        call, kernelStatus);
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(11)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(12)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(13)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(14)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(15)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(16)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(17)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(18)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(19)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(20)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(21)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(22)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(23)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(24)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(25)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(26)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(27)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(28)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(29)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(30)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(31)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(32)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(33)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(34)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(35)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(36)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(37)
    OMNI_SUBOP_DECIMAL_PRECISION_CASE(38)
#undef OMNI_SUBOP_DECIMAL_PRECISION_CASE
    default:
      *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
      return OmniSubOpAggregateHookResult::kFatal;
  }
}

OmniSubOpAggregateHookResult Dispatch(
    const OmniSubOpAggregateCall& call,
    int32_t* kernelStatus) {
  if (kernelStatus == nullptr) {
    return OmniSubOpAggregateHookResult::kFatal;
  }
  *kernelStatus = 0;

  if (call.rows == nullptr || call.args == nullptr) {
    *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
    return OmniSubOpAggregateHookResult::kFatal;
  }

  switch (call.kind) {
    case OmniSubOpAggregateKind::kCountRawGrouped: {
      OmniSubOpCountResult result{};
      *kernelStatus = omni::subop::velox::CountRawBatch(
          call.groups, *call.rows, *call.args, call.state_offset, &result);
      return FinishResult(*kernelStatus, [](int32_t status) {
        return IsCountFallbackStatus(status)
            ? OmniSubOpAggregateHookResult::kNotHandled
            : OmniSubOpAggregateHookResult::kFatal;
      });
    }
    case OmniSubOpAggregateKind::kCountRawSingle: {
      if (call.single_group == nullptr) {
        *kernelStatus = OMNI_SUBOP_COUNT_INVALID_ARGUMENT;
        return OmniSubOpAggregateHookResult::kFatal;
      }
      OmniSubOpCountResult result{};
      auto* state = reinterpret_cast<int64_t*>(
          call.single_group + call.state_offset);
      *kernelStatus = omni::subop::velox::CountRawSingleGroup(
          *call.rows, *call.args, state, &result);
      return FinishResult(*kernelStatus, [](int32_t status) {
        return IsCountFallbackStatus(status)
            ? OmniSubOpAggregateHookResult::kNotHandled
            : OmniSubOpAggregateHookResult::kFatal;
      });
    }
    case OmniSubOpAggregateKind::kSumRawGrouped:
    case OmniSubOpAggregateKind::kSumRawSingle:
    case OmniSubOpAggregateKind::kMinMaxRawGrouped: {
      const auto& callbacks = call.callbacks;
      if (callbacks.is_initialized == nullptr ||
          callbacks.mark_initialized == nullptr) {
        *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
        return OmniSubOpAggregateHookResult::kFatal;
      }
      auto isInitializedAt = [&](char* group) {
        return callbacks.is_initialized(callbacks.context, group);
      };
      auto markInitializedAt = [&](char* group) {
        callbacks.mark_initialized(callbacks.context, group);
      };
      return DispatchSumLike(
          call, isInitializedAt, markInitializedAt, kernelStatus);
    }
    case OmniSubOpAggregateKind::kDecimalSumRaw64Grouped:
    case OmniSubOpAggregateKind::kDecimalSumRaw128Grouped: {
      const auto& callbacks = call.callbacks;
      if (callbacks.mark_initialized == nullptr) {
        *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
        return OmniSubOpAggregateHookResult::kFatal;
      }
      const bool shortSum =
          call.decimal_sum.accumulator_kind ==
          OmniSubOpDecimalAccumulatorKind::kInt64;
      if (call.kind == OmniSubOpAggregateKind::kDecimalSumRaw64Grouped) {
        return shortSum
            ? DispatchDecimalRaw<int64_t, int64_t>(call, kernelStatus)
            : DispatchDecimalRaw<int64_t, facebook::velox::int128_t>(
                  call, kernelStatus);
      }
      return shortSum
          ? DispatchDecimalRaw<facebook::velox::int128_t, int64_t>(
                call, kernelStatus)
          : DispatchDecimalRaw<
                facebook::velox::int128_t,
                facebook::velox::int128_t>(call, kernelStatus);
    }
    case OmniSubOpAggregateKind::kCountMergeGrouped:
    case OmniSubOpAggregateKind::kCountMergeSingle:
      *kernelStatus = OMNI_SUBOP_COUNT_UNSUPPORTED_ENCODING;
      return OmniSubOpAggregateHookResult::kNotHandled;
    case OmniSubOpAggregateKind::kSumMergeGrouped:
    case OmniSubOpAggregateKind::kSumMergeSingle:
    case OmniSubOpAggregateKind::kDecimalSumMergeGrouped:
    case OmniSubOpAggregateKind::kMinMaxMergeGrouped:
      /* Partial merge and intermediate wire formats remain engine-owned. */
      *kernelStatus = omni::subop::SUM_UNSUPPORTED;
      return OmniSubOpAggregateHookResult::kNotHandled;
  }
  *kernelStatus = omni::subop::SUM_INVALID_ARGUMENT;
  return OmniSubOpAggregateHookResult::kFatal;
}

bool InstallHook() {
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
  if (setHook == nullptr) {
    std::fprintf(
        stderr,
        "[OmniSubOperator] aggregate plugin: aggregate hook seam not found\n");
    return false;
  }

  setHook(&Dispatch);
  g_registered.store(true, std::memory_order_release);
  std::fprintf(
      stdout, "[OmniSubOperator] aggregate plugin: hook installed\n");
  return true;
#else
  return false;
#endif
}

void RemoveHook() {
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

} // namespace

extern "C" void registerUdf() {
  InstallHook();
}

extern "C" int omniSubOpVeloxPluginRegister() {
  return InstallHook() ? 0 : -1;
}

extern "C" int omniSubOpVeloxPluginUnregister() {
  RemoveHook();
  return 0;
}

extern "C" int omniSubOpVeloxPluginIsRegistered() {
  return g_registered.load(std::memory_order_acquire) ? 1 : 0;
}
