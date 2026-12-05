#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <dlfcn.h>
#include <unistd.h>

#ifndef OMNI_SUBOP_TEST_PLUGIN_PATH
#error "OMNI_SUBOP_TEST_PLUGIN_PATH must name the built aggregate-v3 plugin"
#endif

namespace {

using AbiVersionFn = int32_t (*)() noexcept;
using GetDescriptorFn = int32_t (*)(
    const OmniSubOpAggregatePluginDesc**) noexcept;
using RegisterFn = int32_t (*)() noexcept;
using UnregisterFn = int32_t (*)() noexcept;
using IsRegisteredFn = int32_t (*)() noexcept;
using RegisterUdfFn = void (*)() noexcept;

std::atomic<const OmniSubOpAggregatePluginDesc*> g_hostDescriptor{nullptr};
std::atomic<bool> g_rejectRegistration{false};
std::atomic<int> g_hostSetCalls{0};
std::atomic<int> g_hostClearCalls{0};

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(condition)) {                                                  \
            ++g_failures;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__,             \
                        #condition);                                         \
        }                                                                    \
    } while (false)

bool valid_descriptor(const OmniSubOpAggregatePluginDesc* descriptor) {
    return descriptor != nullptr &&
        descriptor->plugin_abi_version == OMNI_SUBOP_AGGREGATE_ABI_VERSION &&
        descriptor->provider_abi_version == OMNI_SUBOP_AGGREGATE_ABI_VERSION &&
        descriptor->name != nullptr &&
        descriptor->create_provider != nullptr &&
        descriptor->destroy_provider != nullptr;
}

void validate_provider_creation(
    const OmniSubOpAggregatePluginDesc* descriptor) {
    CHECK(descriptor != nullptr);
    if (descriptor == nullptr) {
        return;
    }
    OmniSubOpAggregateProvider* provider = nullptr;
    CHECK(descriptor->create_provider(&provider) == OMNI_SUBOP_AGG_OK);
    CHECK(provider != nullptr);
    if (provider != nullptr) {
        CHECK(omni_subop_aggregate_provider_abi_version_v3(provider) == 3);
        CHECK(omni_subop_aggregate_provider_capability_count_v3(provider) > 0);
        CHECK(descriptor->destroy_provider(provider) == OMNI_SUBOP_AGG_OK);
    }
}

bool capture_register_udf_failure(RegisterUdfFn register_udf) {
    int pipe_fds[2] = {-1, -1};
    if (pipe(pipe_fds) != 0) {
        return false;
    }
    const int saved_stderr = dup(STDERR_FILENO);
    if (saved_stderr < 0) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return false;
    }
    if (dup2(pipe_fds[1], STDERR_FILENO) < 0) {
        close(saved_stderr);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return false;
    }
    close(pipe_fds[1]);

    g_rejectRegistration.store(true);
    register_udf();
    g_rejectRegistration.store(false);
    std::fflush(stderr);
    const bool restored = dup2(saved_stderr, STDERR_FILENO) >= 0;
    close(saved_stderr);

    char message[256] = {};
    const auto count = read(pipe_fds[0], message, sizeof(message) - 1);
    close(pipe_fds[0]);
    if (!restored || count <= 0) {
        return false;
    }
    return std::strstr(message, "registerUdf failed") != nullptr &&
        std::strstr(message, "status=-2") != nullptr;
}

void run_loaded_plugin(
    AbiVersionFn abi_version,
    GetDescriptorFn get_descriptor,
    RegisterFn register_plugin,
    UnregisterFn unregister_plugin,
    IsRegisteredFn is_registered,
    RegisterUdfFn register_udf) {
    CHECK(abi_version != nullptr);
    CHECK(get_descriptor != nullptr);
    CHECK(register_plugin != nullptr);
    CHECK(unregister_plugin != nullptr);
    CHECK(is_registered != nullptr);
    CHECK(register_udf != nullptr);
    if (abi_version == nullptr || get_descriptor == nullptr ||
        register_plugin == nullptr || unregister_plugin == nullptr ||
        is_registered == nullptr || register_udf == nullptr) {
        return;
    }

    CHECK(abi_version() == 3);
    const OmniSubOpAggregatePluginDesc* descriptor = nullptr;
    CHECK(get_descriptor(&descriptor) == OMNI_SUBOP_AGG_OK);
    const bool descriptorValid = valid_descriptor(descriptor);
    CHECK(descriptorValid);
    if (!descriptorValid) {
        return;
    }
    CHECK(is_registered() == 0);
    CHECK(g_hostDescriptor.load() == nullptr);

    // The fixed void ABI must perform a real host registration.
    register_udf();
    CHECK(g_hostDescriptor.load() == descriptor);
    CHECK(is_registered() == 1);
    validate_provider_creation(g_hostDescriptor.load());

    CHECK(unregister_plugin() == OMNI_SUBOP_AGG_OK);
    CHECK(g_hostDescriptor.load() == nullptr);
    CHECK(is_registered() == 0);

    // A host rejection must propagate through the explicit registration
    // entrypoint and must not leave plugin-local state marked active.
    g_rejectRegistration.store(true);
    CHECK(register_plugin() == OMNI_SUBOP_AGG_INVALID_PLAN);
    g_rejectRegistration.store(false);
    CHECK(g_hostDescriptor.load() == nullptr);
    CHECK(is_registered() == 0);
    CHECK(g_hostSetCalls.load() == 2);

    // Explicit registration/unregistration must also round-trip host state.
    CHECK(register_plugin() == OMNI_SUBOP_AGG_OK);
    CHECK(g_hostDescriptor.load() == descriptor);
    CHECK(is_registered() == 1);
    validate_provider_creation(g_hostDescriptor.load());
    CHECK(unregister_plugin() == OMNI_SUBOP_AGG_OK);
    CHECK(g_hostDescriptor.load() == nullptr);
    CHECK(is_registered() == 0);
    CHECK(g_hostSetCalls.load() == 3);
    CHECK(g_hostClearCalls.load() == 2);

    // The fixed void ABI must visibly report a rejected registration.
    CHECK(capture_register_udf_failure(register_udf));
    CHECK(g_hostDescriptor.load() == nullptr);
    CHECK(is_registered() == 0);
    CHECK(g_hostSetCalls.load() == 4);
    CHECK(g_hostClearCalls.load() == 2);
}

} // namespace

extern "C" OMNI_SUBOP_AGGREGATE_HOST_API int32_t
omniSubOpSetAggregateProviderPluginV3(
    const OmniSubOpAggregatePluginDesc* descriptor) noexcept {
    g_hostSetCalls.fetch_add(1);
    if (g_rejectRegistration.load() || !valid_descriptor(descriptor)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    const auto previous = g_hostDescriptor.load();
    if (previous != nullptr && previous != descriptor) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    g_hostDescriptor.store(descriptor);
    return OMNI_SUBOP_AGG_OK;
}

extern "C" OMNI_SUBOP_AGGREGATE_HOST_API int32_t
omniSubOpClearAggregateProviderPluginV3(
    const OmniSubOpAggregatePluginDesc* descriptor) noexcept {
    g_hostClearCalls.fetch_add(1);
    const auto active = g_hostDescriptor.load();
    if (descriptor != nullptr && active != nullptr && active != descriptor) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    g_hostDescriptor.store(nullptr);
    return OMNI_SUBOP_AGG_OK;
}

int main() {
    void* library = dlopen(OMNI_SUBOP_TEST_PLUGIN_PATH, RTLD_NOW | RTLD_LOCAL);
    CHECK(library != nullptr);
    if (library == nullptr) {
        std::printf("AggregateV3PluginLoadTest: load failed (%s)\n", dlerror());
        return 1;
    }
    auto abi_version = reinterpret_cast<AbiVersionFn>(
        dlsym(library, "omni_subop_aggregate_plugin_abi_version_v3"));
    auto get_descriptor = reinterpret_cast<GetDescriptorFn>(
        dlsym(library, "omni_subop_aggregate_plugin_get_descriptor_v3"));
    auto register_plugin = reinterpret_cast<RegisterFn>(
        dlsym(library, "omniSubOpAggregateV3VeloxPluginRegister"));
    auto unregister_plugin = reinterpret_cast<UnregisterFn>(
        dlsym(library, "omniSubOpAggregateV3VeloxPluginUnregister"));
    auto is_registered = reinterpret_cast<IsRegisteredFn>(
        dlsym(library, "omniSubOpAggregateV3VeloxPluginIsRegistered"));
    auto register_udf = reinterpret_cast<RegisterUdfFn>(
        dlsym(library, "registerUdf"));
    run_loaded_plugin(
        abi_version,
        get_descriptor,
        register_plugin,
        unregister_plugin,
        is_registered,
        register_udf);
    CHECK(dlclose(library) == 0);
    std::printf("AggregateV3PluginLoadTest: %d checks, %d failures\n",
                g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
