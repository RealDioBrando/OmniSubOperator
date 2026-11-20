/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: velox string extraction plugin
 *
 * OmniSubOperator velox plugin.
 *
 * This library is loaded at runtime by the host engine (e.g. Gluten loads it
 * via 'spark.gluten.sql.columnar.backend.velox.internal.udfLibraryPaths') and
 * installs the 'RowContainer::ExtractStringsBatchHook' plugin seam so that
 * velox's batch string extraction is served by the shared OmniSubOperator
 * micro-operator instead of velox's built-in implementation.
 *
 * The plugin does NOT link velox: all velox symbols are resolved at load time
 * from the host process (host must export its dynamic symbols, which is the
 * same requirement as the existing subOp plugins in the velox fork). Only
 * libomni_subop is linked.
 *
 * Loading is optional and fully reversible: when the plugin is not loaded,
 * velox behavior is unchanged (one atomic nullptr check per batch); the hook
 * returns false to fall back to the built-in implementation if the
 * micro-operator reports an error.
 *
 * NOTE: call omniSubOpVeloxPluginUnregister() (or keep the library resident)
 * before dlclose(); the installed hook points into this library.
 */

#include "adapters/velox/ExtractStringsBatch.h"

#include "velox/exec/RowContainer.h"

#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#endif

#include <cstring>

namespace {

#if defined(__linux__)
// Fallback for hosts that do NOT promote the backend library to the global
// symbol scope before loading plugins (the recommended fix lives in Gluten's
// UdfLoader). 
int PromoteVeloxLibrary(struct dl_phdr_info *info, size_t /*size */, void */*data */)
{
    const char *name = info->dlpi_name;
    if (name != nullptr && name[0] != '\0' && std::strstr(name, "velox") != nullptr) {
        // RTLD_NOLOAD: never load a second copy; if the object is already
        // resident (it is - the JVM loaded it), promote it to the global
        // symbol scope.
        dlopen(name, RTLD_LAZY | RTLD_GLOBAL | RTLD_NOLOAD);
    }
    return 0;
}

void PromoteLoadedVeloxToGlobalScope()
{
    dl_iterate_phdr(&PromoteVeloxLibrary, nullptr);
}
#else
void PromoteLoadedVeloxToGlobalScope()
{
}
#endif

bool OmniSubOpExtractStringsBatchHook(
    const char *const *rows,
    folly::Range<const facebook::velox::vector_size_t *> rowNumbers,
    int32_t numRows,
    int32_t offset,
    int32_t nullByte,
    uint8_t nullMask,
    int32_t resultOffset,
    facebook::velox::FlatVector<facebook::velox::StringView> *result,
    bool hasNulls)
{
    return omni::subop::velox::ExtractStringsBatch(
        rows,
        rowNumbers,
        numRows,
        offset,
        nullByte,
        nullMask,
        resultOffset,
        result,
        hasNulls) == OMNI_SUBOP_OK;
}

} // namespace

namespace facebook {
namespace velox {
namespace exec {

/// Installs the OmniSubOperator string extraction hook. Idempotent.
void RegisterOmniSubOpExtractStringsBatch()
{
    PromoteLoadedVeloxToGlobalScope();
    RowContainer::setExtractStringsBatchHook(OmniSubOpExtractStringsBatchHook);
}

/// Removes the hook; velox returns to its built-in implementation.
void UnregisterOmniSubOpExtractStringsBatch()
{
    PromoteLoadedVeloxToGlobalScope();
    RowContainer::setExtractStringsBatchHook(nullptr);
}

/// True when this plugin's hook is the active one.
bool IsOmniSubOpExtractStringsBatchRegistered()
{
    PromoteLoadedVeloxToGlobalScope();
    return RowContainer::extractStringsBatchHook() ==
        &OmniSubOpExtractStringsBatchHook;
}

} // namespace exec
} // namespace velox
} // namespace facebook

// ---------------------------------------------------------------------------
// Gluten UDF-library loader interface. Gluten dlopens the plugin and calls
// these three symbols; see 'spark.gluten.sql.columnar.backend.velox
// .internal.udfLibraryPaths'. Kept ABI-compatible with the existing subOp
// plugins (e.g. libenhanced_hash_agg_plugin.so).
// ---------------------------------------------------------------------------
namespace gluten {
struct UdfEntry {
    const char *name;
    const char *dataType;
    int numArgs;
    const char **argTypes;
};
} // namespace gluten

extern "C" int getNumUdf()
{
    // The plugin registers no scalar functions.
    return 0;
}

extern "C" void getUdfEntries(gluten::UdfEntry */*udfEntries */)
{
    // Nothing to populate.
}

extern "C" void registerUdf()
{
    facebook::velox::exec::RegisterOmniSubOpExtractStringsBatch();
}

// ---------------------------------------------------------------------------
// Explicit entry points for hosts that dlopen the plugin directly.
// ---------------------------------------------------------------------------
extern "C" int omniSubOpVeloxPluginRegister()
{
    facebook::velox::exec::RegisterOmniSubOpExtractStringsBatch();
    return facebook::velox::exec::IsOmniSubOpExtractStringsBatchRegistered()
        ? 0
        : -1;
}

extern "C" int omniSubOpVeloxPluginUnregister()
{
    facebook::velox::exec::UnregisterOmniSubOpExtractStringsBatch();
    return facebook::velox::exec::IsOmniSubOpExtractStringsBatchRegistered()
        ? -1
        : 0;
}

extern "C" int omniSubOpVeloxPluginIsRegistered()
{
    return facebook::velox::exec::IsOmniSubOpExtractStringsBatchRegistered()
        ? 1
        : 0;
}
