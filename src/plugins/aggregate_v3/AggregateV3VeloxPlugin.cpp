/*
 * Aggregate SubOp v3 Velox provider plugin.
 *
 * This library is control-plane only. It exports the plugin descriptor and
 * bindings to the core provider implementation; it contains no aggregate
 * arithmetic or hot-path semantics.
 */
#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include <atomic>
#include <cstdio>

#include <dlfcn.h>

namespace {

const OmniSubOpAggregatePluginDesc kAggregateV3PluginDesc = {
    OMNI_SUBOP_AGGREGATE_ABI_VERSION,
    OMNI_SUBOP_AGGREGATE_ABI_VERSION,
    "omni_subop_aggregate_velox_v3",
    &omni_subop_aggregate_provider_open_v3,
    &omni_subop_aggregate_provider_close_v3,
};

std::atomic<bool> g_registered{false};

using SetPluginFn =
    int32_t (*)(const OmniSubOpAggregatePluginDesc*) noexcept;
using ClearPluginFn =
    int32_t (*)(const OmniSubOpAggregatePluginDesc*) noexcept;

SetPluginFn resolve_set_plugin() noexcept {
    return reinterpret_cast<SetPluginFn>(
        dlsym(RTLD_DEFAULT, "omniSubOpSetAggregateProviderPluginV3"));
}

ClearPluginFn resolve_clear_plugin() noexcept {
    return reinterpret_cast<ClearPluginFn>(
        dlsym(RTLD_DEFAULT, "omniSubOpClearAggregateProviderPluginV3"));
}

} // namespace

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t
omni_subop_aggregate_plugin_abi_version_v3(void)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return static_cast<int32_t>(OMNI_SUBOP_AGGREGATE_ABI_VERSION);
}

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t
omni_subop_aggregate_plugin_get_descriptor_v3(
    const OmniSubOpAggregatePluginDesc** descriptor)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (descriptor == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    *descriptor = &kAggregateV3PluginDesc;
    return OMNI_SUBOP_AGG_OK;
}

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t
omniSubOpAggregateV3VeloxPluginRegister(void)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    const SetPluginFn set_plugin = resolve_set_plugin();
    if (set_plugin == nullptr) {
        return OMNI_SUBOP_AGG_INTERNAL_ERROR;
    }
    const int32_t status = set_plugin(&kAggregateV3PluginDesc);
    g_registered.store(status == OMNI_SUBOP_AGG_OK,
                       std::memory_order_release);
    return status;
}

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t
omniSubOpAggregateV3VeloxPluginUnregister(void)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    const ClearPluginFn clear_plugin = resolve_clear_plugin();
    if (clear_plugin == nullptr) {
        return OMNI_SUBOP_AGG_INTERNAL_ERROR;
    }
    const int32_t status = clear_plugin(&kAggregateV3PluginDesc);
    if (status == OMNI_SUBOP_AGG_OK) {
        g_registered.store(false, std::memory_order_release);
    }
    return status;
}

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API int32_t
omniSubOpAggregateV3VeloxPluginIsRegistered(void)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return g_registered.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" OMNI_SUBOP_AGGREGATE_PLUGIN_API void registerUdf(void) {
    const int32_t status = omniSubOpAggregateV3VeloxPluginRegister();
    if (status != OMNI_SUBOP_AGG_OK) {
        std::fprintf(
            stderr,
            "omni_subop aggregate v3 plugin: registerUdf failed, "
            "status=%d\n",
            status);
        std::fflush(stderr);
    }
}
