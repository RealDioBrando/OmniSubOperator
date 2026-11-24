/*
 * OmniSubOperator - keyHasher micro-operator
 * OmniOperator adapter: translates engine vector types into C ABI
 * KeyColumn, performs schema-based coverage decision.
 *
 * This header is compiled into the OmniOperator engine (under
 * OMNI_SUBOP_ENABLED). It includes omniruntime headers and therefore
 * must NOT be included by the kernel.
 *
 * NOTE: This is a template/skeleton. The actual omniruntime API names
 * (Vector<T> methods, serializer interfaces) need to be confirmed against
 * the subop_2026_1230_dev branch at implementation time.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef OMNI_SUBOP_ADAPTER_OMNIRUNTIME_HASH_KEYS_BATCH_H
#define OMNI_SUBOP_ADAPTER_OMNIRUNTIME_HASH_KEYS_BATCH_H

/* OmniSubOperator C ABI */
#include "hash_keys_batch.h"

#include <vector>

namespace omni_subop {
namespace omniruntime_adapter {

/* ---------------------------------------------------------------------------
 * Coverage decision — pure schema function (design doc §6.4.2).
 * OmniOperator key types map differently from velox:
 *   - Single integer key (int8/16/32/64) → covered (XXH3 replaces crc32cx)
 *   - Multi-column / string keys → covered via serialization (D2-b path)
 *   - Everything else → not covered (native path)
 * --------------------------------------------------------------------------- */
inline bool IsCoveredSingleIntKey(int32_t dataTypeId) {
    /* OmniDataTypeId values (to be confirmed against engine headers):
     *   OMNI_DATATYPE_INT8 / INT16 / INT32 / INT64 → covered */
    switch (dataTypeId) {
        case 1:  /* INT8 */
        case 2:  /* INT16 */
        case 3:  /* INT32 */
        case 4:  /* INT64 */
            return true;
        default:
            return false;
    }
}

inline bool IsCoveredMultiCol(int32_t numCols) {
    /* Multi-column keys are covered via serialization (D2-b).
     * Omni's serializer handles all types internally. */
    return numCols >= 1;
}

/* ---------------------------------------------------------------------------
 * Single integer key translation: Vector<T> → KeyColumn
 * NOTE: Method names are indicative; confirm against engine API.
 * --------------------------------------------------------------------------- */
template <typename T>
struct SingleKeyScratch {
    OmniSubOpKeyColumn column;
    std::vector<OmniSubOpStringRef> varlen_refs;  /* unused for int keys */
};

/*
 * Single int key: fills KeyColumn from Vector<T>.
 * The adapter receives the key vector from the call site.
 * null rows are expected to be pre-filtered by the caller
 * (Omni's null keys go to nullSlot, don't enter hashing).
 *
 * Returns true if covered, false if not (caller falls back to native).
 */
template <typename T>
inline bool FillSingleIntKey(
        const void* raw_values,    /* T* flat value array */
        const int32_t* indices,    /* dict indices, or NULL */
        int32_t dict_size,
        bool is_constant,
        int32_t num_rows,
        SingleKeyScratch<T>& scratch) {

    auto& col = scratch.column;
    col.col_type = OMNI_SUBOP_COL_FIXED;
    col.element_size = sizeof(T);

    if (is_constant) {
        col.layout = OMNI_SUBOP_KEY_CONSTANT;
    } else if (indices) {
        col.layout = OMNI_SUBOP_KEY_DICTIONARY;
        col.indices = indices;
        col.dict_size = dict_size;
    } else {
        col.layout = OMNI_SUBOP_KEY_FLAT;
    }

    col.values = raw_values;
    col.nulls = nullptr;
    col.has_nulls = 0;  /* null rows pre-filtered by caller */
    return true;
}

/* ---------------------------------------------------------------------------
 * Multi-column key translation: serialization + blob → KeyColumn (VARLEN)
 * Design doc §6.4.2 HashKeysBatchMultiCol (D2-b path).
 * The adapter calls the engine's serializer to produce per-row blobs,
 * then wraps them as a single VARLEN column for the kernel.
 *
 * NOTE: The actual serialization call needs to be confirmed against
 * OmniOperator's column_marshaller API. This is a structural template.
 * --------------------------------------------------------------------------- */
struct MultiColScratch {
    std::vector<OmniSubOpStringRef> blob_refs;
    std::vector<char> blob_buffer;
    OmniSubOpKeyColumn column;
};

/*
 * Multi-column path: serialize each row's keys into a blob, then
 * wrap as single VARLEN column.
 * The serializer call is a placeholder — actual integration point
 * is OmniOperator's ColumnSerializeHandler / vector_serializer.
 *
 * Returns true if covered, false if serialization fails.
 */
inline bool FillMultiColKey(
        int32_t numCols,
        int32_t num_rows,
        MultiColScratch& scratch) {

    /* TODO: actual serialization call goes here.
     * For now, return false (not covered) until the serializer
     * interface is confirmed at implementation time.
     * This is the "Omni 序列化器批量接口" deferred task (App-C #4). */

    auto& col = scratch.column;
    col.col_type = OMNI_SUBOP_COL_VARLEN;
    col.layout = OMNI_SUBOP_KEY_FLAT;
    col.values = scratch.blob_refs.data();
    col.element_size = 0;
    col.indices = nullptr;
    col.dict_size = 0;
    col.nulls = nullptr;
    col.has_nulls = 0;

    /* Placeholder: not yet implemented — return false so caller
     * falls back to native path (serialization + XXH64 in engine). */
    return false;
}

} /* namespace omniruntime_adapter */
} /* namespace omni_subop */

#endif /* OMNI_SUBOP_ADAPTER_OMNIRUNTIME_HASH_KEYS_BATCH_H */
