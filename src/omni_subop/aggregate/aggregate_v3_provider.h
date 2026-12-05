/*
 * Aggregate SubOp v3 provider control-plane API.
 *
 * The provider API is control-plane only. It creates immutable typed plans and
 * returns typed entry functions. It is never called per aggregate batch.
 *
 * Provider lifecycle:
 *  - open allocates a provider and its borrowed capability table;
 *  - close succeeds only after every plan has been released;
 *  - typed plans are immutable and owned by the provider;
 *  - plan_release accepts the common header pointer at the start of a typed
 *    plan and invalidates that plan.
 *
 * The standalone library also exports the plugin discovery functions below so
 * a dependency-free host can exercise the provider plugin control plane. An
 * engine-specific plugin may export the same two symbols from its own module;
 * link exactly one discovery provider into a host.
 */
#ifndef OMNI_SUBOP_AGGREGATE_V3_PROVIDER_H
#define OMNI_SUBOP_AGGREGATE_V3_PROVIDER_H

#include "aggregate_v3.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OmniSubOpAggregateProvider OmniSubOpAggregateProvider;

/* Plugin ABI and discovery contract.
 *
 * Ownership rule:
 *  - Engine-native consumers call provider_open_v3/provider_close_v3 directly.
 *  - A plugin host obtains the descriptor and calls only descriptor->create_provider
 *    and descriptor->destroy_provider.
 *  - A provider created through descriptor->create_provider must be released through
 *    descriptor->destroy_provider after all plans are released.
 *  - The host must never call both provider_close_v3 and destroy_provider for the
 *    same provider instance.
 */
typedef int32_t (*OmniSubOpAggregateProviderFactoryV3)(
    OmniSubOpAggregateProvider** provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;
typedef int32_t (*OmniSubOpAggregateProviderDestroyerV3)(
    OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;
typedef struct OmniSubOpAggregatePluginDesc {
    uint32_t plugin_abi_version;
    uint32_t provider_abi_version;
    const char* name;
    OmniSubOpAggregateProviderFactoryV3 create_provider;
    OmniSubOpAggregateProviderDestroyerV3 destroy_provider;
} OmniSubOpAggregatePluginDesc;

/* Plugin exports these C symbols. */
OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t omni_subop_aggregate_plugin_abi_version_v3(void) OMNI_SUBOP_AGGREGATE_NOEXCEPT;
OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t omni_subop_aggregate_plugin_get_descriptor_v3(
    const OmniSubOpAggregatePluginDesc** descriptor) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Host-side registry seam exported by the engine. */
OMNI_SUBOP_AGGREGATE_HOST_API int32_t omniSubOpSetAggregateProviderPluginV3(
    const OmniSubOpAggregatePluginDesc* descriptor) OMNI_SUBOP_AGGREGATE_NOEXCEPT;
OMNI_SUBOP_AGGREGATE_HOST_API int32_t omniSubOpClearAggregateProviderPluginV3(
    const OmniSubOpAggregatePluginDesc* descriptor) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Typed kernel entries returned by plan creation. */
typedef int32_t (*OmniSubOpSumI64UpdateV3)(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpSumI64MergeV3)(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpSumI64ExtractV3)(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpCountUpdateV3)(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpCountMergeV3)(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpCountExtractV3)(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpMinMaxI64UpdateV3)(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpMinMaxI64MergeV3)(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpMinMaxI64ExtractV3)(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumI64UpdateV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumI128UpdateV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI128Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumMergeV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumSoAMergeV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumSoAMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumPartialExtractV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumPartialExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

typedef int32_t (*OmniSubOpDecimalSumExtractV3)(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Library ABI check. */
OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_abi_version_v3(void) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Provider lifecycle. */
OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_provider_open_v3(
    OmniSubOpAggregateProvider** provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_provider_close_v3(
    OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_provider_abi_version_v3(
    const OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_provider_capability_count_v3(
    const OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_provider_capabilities_v3(
    const OmniSubOpAggregateProvider* provider,
    const OmniSubOpAggregateCapabilityDesc** capabilities,
    int32_t* capability_count) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Plan lifecycle. */
OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_aggregate_plan_release_v3(
    const OmniSubOpAggregatePlanHeader* plan) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

/* Typed plan creation. Returned plans are immutable and provider-owned. */
OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_sum_i64_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_sum_i64_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64MergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_sum_i64_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64ExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_count_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountUpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_count_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_count_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_min_max_i64_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_min_max_i64_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64MergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_min_max_i64_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64ExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_i64_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_i128_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumI128UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_soa_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumSoAMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_provider_create_decimal_sum_partial_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumPartialExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

#ifdef __cplusplus
}
#endif

#endif /* OMNI_SUBOP_AGGREGATE_V3_PROVIDER_H */
