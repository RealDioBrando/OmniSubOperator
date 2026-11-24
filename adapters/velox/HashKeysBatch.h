/*
 * OmniSubOperator - keyHasher micro-operator
 * velox adapter: translates engine hasher/vector types into C ABI
 * KeyColumn/RowColInfo, performs pure-schema coverage decision.
 *
 * This header is compiled into the velox plugin (or directly into the
 * engine when OMNI_SUBOP_ENABLED is used). It includes velox headers
 * and therefore must NOT be included by the kernel.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef OMNI_SUBOP_ADAPTER_VELOX_HASH_KEYS_BATCH_H
#define OMNI_SUBOP_ADAPTER_VELOX_HASH_KEYS_BATCH_H

/* velox engine headers — required for adapter translation.
 * These are NOT included by the kernel (engine-independent constraint). */

#include "velox/exec/VectorHasher.h"
#include "velox/vector/DecodedVector.h"
#include "velox/vector/FlatVector.h"
#include "velox/common/memory/HashStringAllocator.h"
#include "velox/exec/RowContainer.h"
#include "velox/exec/ContainerRowSerde.h"

/* OmniSubOperator C ABI */
#include "hash_keys_batch.h"
#include "hash_keys_rows_batch.h"

#include <string>
#include <vector>

namespace omni_subop {
namespace velox_adapter {

/* ---------------------------------------------------------------------------
 * Coverage decision — pure schema function (design doc §6.4.1).
 * Exclusion-based classification matching opDev buildXXHashColumnInfos
 * (HashTable.cpp:734): only VARLEN (VARCHAR/VARBINARY) and COMPLEX
 * (ROW/ARRAY/MAP) are special-cased; everything else is FIXED.
 * This function is shared by both column-form and row-form hooks
 * (design doc §7.4 coverage-decision invariant).
 * --------------------------------------------------------------------------- */
inline bool IsCovered(const std::vector<facebook::velox::TypeKind>& keyKinds) {
    using facebook::velox::TypeKind;
    for (auto kind : keyKinds) {
        switch (kind) {
            case TypeKind::VARCHAR:
            case TypeKind::VARBINARY:
            case TypeKind::ROW:
            case TypeKind::ARRAY:
            case TypeKind::MAP:
                /* Handled types — covered */
                continue;
            default:
                /* Everything else treated as fixed-width — covered.
                 * Only UNKNOWN/INVALID fall through as non-key types. */
                if (kind == TypeKind::UNKNOWN) {
                    return false;
                }
                continue;
        }
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Column-form translation: hashers → KeyColumn[]
 * Template: opDev buildXXHashColumnInfos (HashTable.cpp:734)
 * --------------------------------------------------------------------------- */
struct ColumnFormScratch {
    /* For varlen columns: OmniSubOpStringRef descriptor array */
    std::vector<OmniSubOpStringRef> varlen_refs;
    /* For complex columns: pre-hashed u64 array */
    std::vector<uint64_t> prehashed;
    /* KeyColumn array (owned here to keep pointers alive) */
    std::vector<OmniSubOpKeyColumn> columns;
};

inline bool FillKeyColumns(
        const std::vector<std::unique_ptr<facebook::velox::exec::VectorHasher>>& hashers,
        ColumnFormScratch& scratch,
        OmniSubOpCombine& out_combine) {

    using namespace facebook::velox;
    using facebook::velox::exec::VectorHasher;

    const int32_t numKeys = (int32_t)hashers.size();
    scratch.columns.resize(numKeys);
    bool allFixed = true;

    for (int32_t i = 0; i < numKeys; ++i) {
        auto& d = hashers[i]->decodedVector();
        auto& c = scratch.columns[i];
        auto kind = d.base()->typeKind();

        if (kind == TypeKind::VARCHAR || kind == TypeKind::VARBINARY) {
            c.col_type = OMNI_SUBOP_COL_VARLEN;
            allFixed = false;
            /* Translate StringView array → OmniSubOpStringRef array.
             * Column-form strings are always contiguous (StringView either
             * is inline or points to a contiguous buffer). */
            const int32_t numRows = d.size();
            scratch.varlen_refs.resize(numRows);
            const auto* strViews =
                reinterpret_cast<const StringView*>(d.data<void>());
            for (int32_t r = 0; r < numRows; ++r) {
                scratch.varlen_refs[r].data = strViews[r].data();
                scratch.varlen_refs[r].size = (uint32_t)strViews[r].size();
            }
            c.values = scratch.varlen_refs.data();
            c.element_size = 0;
        } else if (kind == TypeKind::ROW || kind == TypeKind::ARRAY ||
                   kind == TypeKind::MAP) {
            c.col_type = OMNI_SUBOP_COL_PREHASHED;
            allFixed = false;
            /* Pre-hash complex types via engine's virtual call.
             * Matches opDev xxhashMixedColumns Phase1 (hashValueAt). */
            const int32_t numRows = d.size();
            scratch.prehashed.resize(numRows);
            auto* base = d.base();
            for (int32_t r = 0; r < numRows; ++r) {
                scratch.prehashed[r] = base->hashValueAt(d.index(r));
            }
            c.values = scratch.prehashed.data();
            c.element_size = 0;
        } else {
            c.col_type = OMNI_SUBOP_COL_FIXED;
            c.element_size =
                (int32_t)d.base()->type()->cppSizeInBytes();
        }

        /* Layout: constant / flat / dictionary (tri-form) */
        if (d.isConstantMapping()) {
            c.layout = OMNI_SUBOP_KEY_CONSTANT;
            c.values = d.data<void>();
        } else if (d.isIdentityMapping()) {
            c.layout = OMNI_SUBOP_KEY_FLAT;
            c.values = d.data<void>();
        } else {
            c.layout = OMNI_SUBOP_KEY_DICTIONARY;
            c.indices = d.indices();
            c.values = d.base()->data<void>();
            c.dict_size = (int32_t)d.base()->size();
        }

        /* Null bitmap (polarity normalized to 1 = null) */
        if (d.mayHaveNulls()) {
            c.nulls = reinterpret_cast<const uint8_t*>(d.nulls());
            c.has_nulls = 1;
        } else {
            c.nulls = nullptr;
            c.has_nulls = 0;
        }
    }

    out_combine = allFixed ? OMNI_SUBOP_COMBINE_PACK_FIXED
                           : OMNI_SUBOP_COMBINE_PER_COLUMN;
    return true;
}

/* ---------------------------------------------------------------------------
 * Row-form translation: RowContainer → RowColInfo[]
 * Template: opDev buildXXHashRowColInfos (HashTable.cpp:1351)
 * --------------------------------------------------------------------------- */
struct RowFormScratch {
    std::vector<OmniSubOpRowColInfo> columns;
    /* For varlen rows: contiguous string scratch buffers */
    std::vector<std::string> string_scratch;
    /* For varlen rows: contiguous descriptors (pointers into scratch) */
    std::vector<OmniSubOpStringRef> varlen_refs;
    /* For complex rows: pre-hashed u64 values */
    std::vector<uint64_t> prehashed;
};

inline bool FillRowColInfos(
        const facebook::velox::exec::RowContainer* container,
        int32_t numKeys,
        RowFormScratch& scratch) {

    using namespace facebook::velox;
    using facebook::velox::exec::RowContainer;

    scratch.columns.resize(numKeys);
    for (int32_t i = 0; i < numKeys; ++i) {
        auto column = container->columnAt(i);
        auto kind = container->columnTypes()[i]->kind();
        auto& ci = scratch.columns[i];

        if (kind == TypeKind::VARCHAR || kind == TypeKind::VARBINARY) {
            ci.col_type = OMNI_SUBOP_COL_VARLEN;
            ci.element_size = 0;
            ci.offset = column.offset();
        } else if (kind == TypeKind::ROW || kind == TypeKind::ARRAY ||
                   kind == TypeKind::MAP) {
            ci.col_type = OMNI_SUBOP_COL_PREHASHED;
            ci.element_size = 0;
            ci.offset = column.offset();  /* points to a u64 slot or handle */
        } else {
            ci.col_type = OMNI_SUBOP_COL_FIXED;
            ci.element_size =
                (int32_t)container->columnTypes()[i]->cppSizeInBytes();
            ci.offset = column.offset();
        }

        ci.null_byte = column.nullByte();
        ci.null_mask = column.nullMask();
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Row-form varlen normalization (design doc §6.4.3, App-C #2).
 * Called per-row for varlen columns to ensure contiguous string data.
 * Uses HashStringAllocator::contiguousString (same call as opDev).
 * --------------------------------------------------------------------------- */
inline OmniSubOpStringRef NormalizeRowString(
        const char* row,
        const OmniSubOpRowColInfo& ci,
        std::string& scratch) {
    /* Read the StringView from the row */
    const auto* sv =
        reinterpret_cast<const StringView*>(row + ci.offset);
    /* Normalize: nearly always zero-copy, copies only non-contiguous */
    auto contiguous =
        HashStringAllocator::contiguousString(*sv, scratch);
    return {contiguous.data(), (uint32_t)contiguous.size()};
}

/* ---------------------------------------------------------------------------
 * Row-form complex pre-hash (design doc §6.4.3).
 * Uses ContainerRowSerde::hash via stream (same call as opDev
 * xxhashRowKeysBatch, HashTable.cpp:1440-1446).
 * --------------------------------------------------------------------------- */
inline uint64_t PreHashRowComplex(
        const char* row,
        const OmniSubOpRowColInfo& ci,
        const facebook::velox::TypePtr& type) {
    const auto* view =
        reinterpret_cast<const std::string_view*>(row + ci.offset);
    auto stream = HashStringAllocator::prepareRead(
        HashStringAllocator::headerOf(view->data()));
    return facebook::velox::exec::ContainerRowSerde::hash(*stream, type);
}

} /* namespace velox_adapter */
} /* namespace omni_subop */

#endif /* OMNI_SUBOP_ADAPTER_VELOX_HASH_KEYS_BATCH_H */
