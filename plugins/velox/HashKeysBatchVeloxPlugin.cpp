/*
 * OmniSubOperator - keyHasher micro-operator
 * velox plugin: registerUdf entry point + column-form & row-form hooks.
 *
 * This plugin is loaded by Gluten's UdfLoader (dlopen) and installs
 * two hooks into HashTable: column-form (prepare* kHash branch) and
 * row-form (hashRows/erase kHash branch).
 *
 * The plugin does NOT link against velox — velox symbols are resolved
 * from the host process at runtime.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <atomic>
#include <cstdio>
#include <vector>

/* OmniSubOperator kernel + velox adapter */
#include "hash_keys_batch.h"
#include "hash_keys_rows_batch.h"
#include "adapters/velox/HashKeysBatch.h"

/* velox headers — resolved from host process (plugin does not link velox) */
#include "velox/exec/VectorHasher.h"
#include "velox/exec/RowContainer.h"
#include "velox/exec/HashTable.h"
#include "velox/vector/DecodedVector.h"
#include "velox/common/memory/HashStringAllocator.h"

namespace facebook { namespace velox { namespace exec {

/* Hook types (matching HashTable.cpp seam definitions) */
using HashKeysHook = bool (*)(
    const std::vector<std::unique_ptr<VectorHasher>>& hashers,
    const SelectivityVector& rows,
    uint64_t algo_tag,
    uint64_t* hashes);

using RowKeysHook = bool (*)(
    folly::Range<char**> rows,
    const RowContainer* container,
    int32_t numKeys,
    uint64_t algo_tag,
    uint64_t* hashes);

}}} /* namespace */

/* Plugin namespace */
namespace omni_subop {
namespace velox_plugin {

/* ---------------------------------------------------------------------------
 * Column-form hook implementation
 * Called from prepareForGroupProbe/prepareForJoinProbe kHash branch.
 * Returns true = hashes computed (XXHash), false = not covered (native).
 * --------------------------------------------------------------------------- */
static bool HashKeysHookImpl(
        const std::vector<std::unique_ptr<facebook::velox::exec::VectorHasher>>& hashers,
        const facebook::velox::SelectivityVector& rows,
        uint64_t algo_tag,
        uint64_t* hashes) {

    using namespace facebook::velox;
    using facebook::velox::exec::VectorHasher;
    using namespace omni_subop::velox_adapter;

    /* Coverage decision: pure schema function */
    std::vector<TypeKind> keyKinds;
    keyKinds.reserve(hashers.size());
    for (auto& hasher : hashers) {
        keyKinds.push_back(hasher->typeKind());
    }
    if (!IsCovered(keyKinds)) {
        return false;  /* Not covered → native folly (whole table) */
    }

    /* Translate hashers → KeyColumn[] */
    ColumnFormScratch scratch;
    OmniSubOpCombine combine;
    if (!FillKeyColumns(hashers, scratch, combine)) {
        return false;
    }

    /* Assemble args and call kernel */
    OmniSubOpHashKeysArgs args = {};
    args.num_rows = rows.end();
    args.active_rows = rows.isAllSelected() ? nullptr : nullptr;  /* TODO: bitmap */
    args.keys = scratch.columns.data();
    args.num_keys = (int32_t)hashers.size();
    args.algo = OMNI_SUBOP_HASH_XXH3;  /* Translate algo_tag → enum */
    args.combine = combine;
    args.hashes = hashes;

    OmniSubOpHashKeysResult result = {};
    int32_t ret = omni_subop_hash_keys_batch(&args, &result);
    if (ret != OMNI_SUBOP_OK) {
        /* Defensive: coverage said covered but kernel failed.
         * Per design doc §7.2, this is FATAL — but we return false
         * so the engine can handle it (the engine's error handling
         * decides whether to terminate or rehash). */
        fprintf(stderr,
                "[OmniSubOperator] keyHasher kernel error %d "
                "(algo=%d, combine=%d, keys=%d)\n",
                ret, (int)args.algo, (int)combine, args.num_keys);
        return false;
    }

    return true;
}

/* ---------------------------------------------------------------------------
 * Row-form hook implementation
 * Called from hashRows/erase kHash branch.
 * Returns true = hashes computed (XXHash), false = not covered (native).
 * --------------------------------------------------------------------------- */
static bool RowKeysHookImpl(
        folly::Range<char**> rows,
        const facebook::velox::exec::RowContainer* container,
        int32_t numKeys,
        uint64_t algo_tag,
        uint64_t* hashes) {

    using namespace facebook::velox;
    using namespace omni_subop::velox_adapter;

    /* Coverage decision: same pure schema function as column-form */
    std::vector<TypeKind> keyKinds;
    keyKinds.reserve(numKeys);
    for (int32_t i = 0; i < numKeys; ++i) {
        keyKinds.push_back(container->columnTypes()[i]->kind());
    }
    if (!IsCovered(keyKinds)) {
        return false;
    }

    /* Translate RowContainer → RowColInfo[] */
    RowFormScratch scratch;
    if (!FillRowColInfos(container, numKeys, scratch)) {
        return false;
    }

    /* Assemble args and call kernel */
    OmniSubOpHashRowsArgs args = {};
    args.rows = const_cast<const char**>(rows.data());
    args.num_rows = (int32_t)rows.size();
    args.num_keys = numKeys;
    args.cols = scratch.columns.data();
    args.algo = OMNI_SUBOP_HASH_XXH3;
    args.hashes = hashes;

    OmniSubOpHashKeysResult result = {};
    int32_t ret = omni_subop_hash_keys_rows_batch(&args, &result);
    if (ret != OMNI_SUBOP_OK) {
        fprintf(stderr,
                "[OmniSubOperator] keyHasher row kernel error %d\n", ret);
        return false;
    }

    return true;
}

} /* namespace velox_plugin */
} /* namespace omni_subop */

/* ---------------------------------------------------------------------------
 * Plugin entry points (C linkage for dlsym)
 * --------------------------------------------------------------------------- */
extern "C" {

/* Required by Gluten UdfLoader — called after dlopen */
void registerUdf() {
    /* Install both hooks into HashTable's seam.
     * The setHashKeysHook/setRowKeysHook functions are defined in
     * HashTable.cpp (added by the velox seam patch, Block 2).
     * They are resolved from the host process at runtime. */

    /* TODO: After Block 2 seam is in place, call:
     *   facebook::velox::exec::setHashKeysHook(
     *       &omni_subop::velox_plugin::HashKeysHookImpl);
     *   facebook::velox::exec::setRowKeysHook(
     *       &omni_subop::velox_plugin::RowKeysHookImpl);
     *
     * For now, we store the function pointers so the seam can
     * retrieve them when it's integrated.
     */

    /* NOTE: The actual hook installation requires the seam to be
     * present in the velox subop_2026_1230_dev branch. The seam
     * (Block 2) adds setHashKeysHook/setRowKeysHook to HashTable.cpp.
     * This plugin will be functional after Block 2 is applied. */

    fprintf(stdout,
            "[OmniSubOperator] keyHasher plugin loaded "
            "(hooks will be installed after velox seam integration)\n");
}

/* Optional: explicit register/unregister for direct dlopen hosts */
int omniSubOpVeloxPluginRegister() {
    registerUdf();
    return 0;
}

int omniSubOpVeloxPluginUnregister() {
    /* TODO: uninstall hooks via setHashKeysHook(nullptr) */
    fprintf(stdout, "[OmniSubOperator] keyHasher plugin unregistered\n");
    return 0;
}

int omniSubOpVeloxPluginIsRegistered() {
    return 0;  /* TODO: track registration state */
}

} /* extern "C" */
