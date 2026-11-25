/*
 * OmniSubOperator Velox plugin: installs the ordinary MD5 and fused
 * MD5(CONCAT_WS()) hook slots. Velox symbols are resolved from the host.
 */

#include "adapters/velox/Md5.h"
#include "adapters/velox/Md5ConcatWs.h"

#include "velox/functions/sparksql/Md5Hook.h"

#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#endif

#include <cstring>
#ifdef OMNI_SUBOP_TRACE
#include <atomic>
#include <cstdio>
#endif

namespace {

#ifdef OMNI_SUBOP_TRACE
void traceOnce(int slot, const char* message) {
    static std::atomic<bool> emitted[2];
    if (!emitted[slot].exchange(true, std::memory_order_acq_rel)) {
        std::fprintf(stderr, "OMNI_SUBOP_TRACE %s\n", message);
        std::fflush(stderr);
    }
}
#endif

#if defined(__linux__)
int promoteVeloxLibrary(
    struct dl_phdr_info* info,
    size_t,
    void*) {
    const char* name = info->dlpi_name;
    if (name != nullptr && name[0] != '\0' &&
        std::strstr(name, "velox") != nullptr) {
        dlopen(name, RTLD_LAZY | RTLD_GLOBAL | RTLD_NOLOAD);
    }
    return 0;
}

void promoteVeloxToGlobalScope() {
    dl_iterate_phdr(&promoteVeloxLibrary, nullptr);
}
#else
void promoteVeloxToGlobalScope() {}
#endif

bool subOpMd5Hook(
    const facebook::velox::SelectivityVector& rows,
    std::vector<facebook::velox::VectorPtr>& args,
    const facebook::velox::TypePtr& outputType,
    facebook::velox::exec::EvalCtx& context,
    facebook::velox::VectorPtr& result) {
#ifdef OMNI_SUBOP_TRACE
    traceOnce(0, "ordinary_md5_hook");
#endif
    try {
        return omni::subop::velox::Md5(
                   rows,
                   args,
                   outputType,
                   context,
                   result) == OMNI_SUBOP_OK;
    } catch (...) {
        return false;
    }
}

bool subOpMd5ConcatWsHook(
    const facebook::velox::SelectivityVector& rows,
    std::vector<facebook::velox::VectorPtr>& args,
    const facebook::velox::TypePtr& outputType,
    facebook::velox::exec::EvalCtx& context,
    facebook::velox::VectorPtr& result) {
#ifdef OMNI_SUBOP_TRACE
    traceOnce(1, "fused_md5_concat_ws_hook");
#endif
    try {
        return omni::subop::velox::Md5ConcatWs(
                   rows,
                   args,
                   outputType,
                   context,
                   result) == OMNI_SUBOP_OK;
    } catch (...) {
        return false;
    }
}

} // namespace

namespace facebook::velox::functions::sparksql {

void registerOmniSubOpMd5() {
#ifdef OMNI_SUBOP_TRACE
    std::fprintf(stderr, "OMNI_SUBOP_TRACE register_plugin\n");
    std::fflush(stderr);
#endif
    promoteVeloxToGlobalScope();
    setMd5Hook(&subOpMd5Hook);
    setMd5ConcatWsHook(&subOpMd5ConcatWsHook);
}

void unregisterOmniSubOpMd5() {
    promoteVeloxToGlobalScope();
    setMd5Hook(nullptr);
    setMd5ConcatWsHook(nullptr);
}

bool isOmniSubOpMd5Registered() {
    promoteVeloxToGlobalScope();
    return md5Hook() == &subOpMd5Hook &&
        md5ConcatWsHook() == &subOpMd5ConcatWsHook;
}

} // namespace facebook::velox::functions::sparksql

extern "C" void registerUdf() {
    facebook::velox::functions::sparksql::registerOmniSubOpMd5();
}

extern "C" int getNumUdf() {
    return 0;
}

extern "C" void getUdfEntries(void*) {}

extern "C" int omniSubOpVeloxPluginRegister() {
    facebook::velox::functions::sparksql::registerOmniSubOpMd5();
    return facebook::velox::functions::sparksql::isOmniSubOpMd5Registered()
        ? 0
        : -1;
}

extern "C" int omniSubOpVeloxPluginUnregister() {
    facebook::velox::functions::sparksql::unregisterOmniSubOpMd5();
    return facebook::velox::functions::sparksql::isOmniSubOpMd5Registered()
        ? -1
        : 0;
}

extern "C" int omniSubOpVeloxPluginIsRegistered() {
    return facebook::velox::functions::sparksql::isOmniSubOpMd5Registered()
        ? 1
        : 0;
}
