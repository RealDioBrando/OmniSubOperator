/*
 * OmniSubOperator - Micro-operator library for OmniRuntime and Velox
 * keyHasher micro-operator: shared packing + hashing core.
 *
 * This header contains the engine-independent core algorithm shared by
 * the column-form and row-form export wrappers. It can be inlined into
 * a plugin (OMNI_SUBOP_INLINE_CORE) to eliminate cross-library calls.
 *
 * The packing layout matches opDev (HashTable.cpp:702-1350):
 *   - PACK_FIXED: [per-col 1B flag + value] -> XXH3 per row
 *   - PER_COLUMN: per-col hash -> XXH3 the hash array
 *   - Null in PACK_FIXED: [0][zero-filled value bytes]
 *   - Null in PER_COLUMN: column hash = 0 (kNullColumnHash)
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef OMNI_SUBOP_HASH_KEYS_CORE_H
#define OMNI_SUBOP_HASH_KEYS_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "hash_primitives.h"
#include "hash_keys_batch.h"
#include "hash_keys_rows_batch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------------
 * Internal constants (match opDev values)
 * --------------------------------------------------------------------------- */
#define OMNI_SUBOP_CHUNK_TARGET_BYTES   (32 * 1024)  /* opDev kXXHashTargetChunkBytes */
#define OMNI_SUBOP_INLINE_BUF_SIZE       256          /* opDev kXXHashInlineBufSize */
#define OMNI_SUBOP_MIN_SELECTIVITY_DENOM 5            /* bolt kMinSelectivityDenominator */

/* ---------------------------------------------------------------------------
 * Selectivity helper: count set bits in active_rows bitmap.
 * Used to decide NEON vs scalar path (same math, different speed).
 * --------------------------------------------------------------------------- */
static inline int32_t omni_subop_count_active(const uint8_t* active_rows,
                                               int32_t num_rows) {
    if (!active_rows) return num_rows;
    int32_t count = 0;
    for (int32_t i = 0; i < num_rows; i++) {
        if (active_rows[i >> 3] & (1u << (i & 7))) count++;
    }
    return count;
}

/* ---------------------------------------------------------------------------
 * Column-form: PACK_FIXED path
 * Packs each row [per-col 1B flag + element_size value bytes].
 * Null cell = [0][zero-filled value bytes].
 * Then XXH3 each packed row.
 * --------------------------------------------------------------------------- */
static int32_t omni_subop_hash_pack_fixed(
        const OmniSubOpHashKeysArgs* args,
        OmniSubOpHashKeysResult* result) {
    const int32_t num_rows = args->num_rows;
    const int32_t num_keys = args->num_keys;
    const OmniSubOpKeyColumn* keys = args->keys;
    uint64_t* hashes = args->hashes;

    /* Compute total row size */
    int32_t total_row_size = 0;
    for (int32_t c = 0; c < num_keys; c++) {
        total_row_size += 1 + keys[c].element_size;
    }

    /* Constant-column optimization: precompute hash of the single value */
    /* (For simplicity, v1 processes all rows uniformly; constant optimization
     * is a v2 refinement — the correctness is identical since we hash the
     * same packed bytes.) */

    /* Determine chunk size */
    int32_t chunk_rows = total_row_size > 0
        ? (OMNI_SUBOP_CHUNK_TARGET_BYTES / total_row_size)
        : num_rows;
    if (chunk_rows < 1) chunk_rows = 1;

    /* Allocate chunk buffer on stack for small batches, heap for large */
    /* For portability we use a simple approach: process one row at a time
     * with a stack buffer when total_row_size <= OMNI_SUBOP_INLINE_BUF_SIZE,
     * otherwise process in chunks with a heap buffer. */
    if (total_row_size <= OMNI_SUBOP_INLINE_BUF_SIZE) {
        /* Fast path: single-row stack buffer */
        uint8_t buf[OMNI_SUBOP_INLINE_BUF_SIZE];
        for (int32_t i = 0; i < num_rows; i++) {
            if (args->active_rows &&
                !(args->active_rows[i >> 3] & (1u << (i & 7)))) {
                continue;  /* Skip inactive row */
            }
            int32_t pos = 0;
            for (int32_t c = 0; c < num_keys; c++) {
                const OmniSubOpKeyColumn* col = &keys[c];
                const uint8_t is_null = col->has_nulls && col->nulls &&
                    (col->nulls[i >> 3] & (1u << (i & 7)));
                if (is_null) {
                    buf[pos] = 0;
                    memset(buf + pos + 1, 0, col->element_size);
                } else {
                    buf[pos] = 1;
                    const char* src;
                    if (col->layout == OMNI_SUBOP_KEY_DICTIONARY) {
                        src = (const char*)col->values +
                              (size_t)col->indices[i] * col->element_size;
                    } else if (col->layout == OMNI_SUBOP_KEY_CONSTANT) {
                        src = (const char*)col->values;
                    } else {
                        src = (const char*)col->values +
                              (size_t)i * col->element_size;
                    }
                    memcpy(buf + pos + 1, src, col->element_size);
                }
                pos += 1 + col->element_size;
            }
            hashes[i] = omni_subop_xxh3_64(buf, pos);
            result->packed_rows++;
        }
    } else {
        /* Large row path: heap buffer, process in chunks */
        uint8_t* chunk_buf = (uint8_t*)malloc(
            (size_t)chunk_rows * total_row_size);
        if (!chunk_buf) return OMNI_SUBOP_ERR_INVALID_ARG;

        for (int32_t chunk_start = 0; chunk_start < num_rows;
             chunk_start += chunk_rows) {
            int32_t chunk_size = num_rows - chunk_start;
            if (chunk_size > chunk_rows) chunk_size = chunk_rows;

            /* Pack the chunk */
            for (int32_t ci = 0; ci < chunk_size; ci++) {
                int32_t i = chunk_start + ci;
                if (args->active_rows &&
                    !(args->active_rows[i >> 3] & (1u << (i & 7)))) {
                    continue;
                }
                uint8_t* dst = chunk_buf + (size_t)ci * total_row_size;
                int32_t pos = 0;
                for (int32_t c = 0; c < num_keys; c++) {
                    const OmniSubOpKeyColumn* col = &keys[c];
                    const uint8_t is_null = col->has_nulls && col->nulls &&
                        (col->nulls[i >> 3] & (1u << (i & 7)));
                    if (is_null) {
                        dst[pos] = 0;
                        memset(dst + pos + 1, 0, col->element_size);
                    } else {
                        dst[pos] = 1;
                        const char* src;
                        if (col->layout == OMNI_SUBOP_KEY_DICTIONARY) {
                            src = (const char*)col->values +
                                  (size_t)col->indices[i] * col->element_size;
                        } else if (col->layout == OMNI_SUBOP_KEY_CONSTANT) {
                            src = (const char*)col->values;
                        } else {
                            src = (const char*)col->values +
                                  (size_t)i * col->element_size;
                        }
                        memcpy(dst + pos + 1, src, col->element_size);
                    }
                    pos += 1 + col->element_size;
                }
            }

            /* Hash the packed rows in this chunk */
            for (int32_t ci = 0; ci < chunk_size; ci++) {
                int32_t i = chunk_start + ci;
                if (args->active_rows &&
                    !(args->active_rows[i >> 3] & (1u << (i & 7)))) {
                    continue;
                }
                hashes[i] = omni_subop_xxh3_64(
                    chunk_buf + (size_t)ci * total_row_size, total_row_size);
                result->packed_rows++;
            }
        }
        free(chunk_buf);
    }

    return OMNI_SUBOP_OK;
}

/* ---------------------------------------------------------------------------
 * Column-form: PER_COLUMN path
 * Hash each column independently (fixed = raw bytes, varlen = string bytes,
 * prehashed = take u64), null -> 0, then XXH3 the per-row hash array.
 * Matches opDev xxhashMixedColumns Phase1/Phase2.
 * --------------------------------------------------------------------------- */
static int32_t omni_subop_hash_per_column(
        const OmniSubOpHashKeysArgs* args,
        OmniSubOpHashKeysResult* result) {
    const int32_t num_rows = args->num_rows;
    const int32_t num_keys = args->num_keys;
    const OmniSubOpKeyColumn* keys = args->keys;
    uint64_t* hashes = args->hashes;

    /* Allocate per-column hash array on stack for small key counts */
    uint64_t stack_hashes[16];
    uint64_t* per_col = (num_keys <= 16) ? stack_hashes
        : (uint64_t*)malloc(sizeof(uint64_t) * num_keys);
    if (!per_col) return OMNI_SUBOP_ERR_INVALID_ARG;

    for (int32_t i = 0; i < num_rows; i++) {
        if (args->active_rows &&
            !(args->active_rows[i >> 3] & (1u << (i & 7)))) {
            continue;
        }

        for (int32_t c = 0; c < num_keys; c++) {
            const OmniSubOpKeyColumn* col = &keys[c];
            const uint8_t is_null = col->has_nulls && col->nulls &&
                (col->nulls[i >> 3] & (1u << (i & 7)));

            if (is_null) {
                per_col[c] = OMNI_SUBOP_NULL_COLUMN_HASH;
            } else if (col->col_type == OMNI_SUBOP_COL_FIXED) {
                const char* src;
                if (col->layout == OMNI_SUBOP_KEY_DICTIONARY) {
                    src = (const char*)col->values +
                          (size_t)col->indices[i] * col->element_size;
                } else if (col->layout == OMNI_SUBOP_KEY_CONSTANT) {
                    src = (const char*)col->values;
                } else {
                    src = (const char*)col->values +
                          (size_t)i * col->element_size;
                }
                per_col[c] = omni_subop_xxh3_64(src, col->element_size);
            } else if (col->col_type == OMNI_SUBOP_COL_VARLEN) {
                const OmniSubOpStringRef* ref;
                if (col->layout == OMNI_SUBOP_KEY_DICTIONARY) {
                    ref = (const OmniSubOpStringRef*)col->values + col->indices[i];
                } else if (col->layout == OMNI_SUBOP_KEY_CONSTANT) {
                    ref = (const OmniSubOpStringRef*)col->values;
                } else {
                    ref = (const OmniSubOpStringRef*)col->values + i;
                }
                per_col[c] = omni_subop_xxh3_64(ref->data, ref->size);
            } else {
                /* PREHASHED: take the pre-computed u64 directly */
                const uint64_t* pre;
                if (col->layout == OMNI_SUBOP_KEY_DICTIONARY) {
                    pre = (const uint64_t*)col->values + col->indices[i];
                } else if (col->layout == OMNI_SUBOP_KEY_CONSTANT) {
                    pre = (const uint64_t*)col->values;
                } else {
                    pre = (const uint64_t*)col->values + i;
                }
                per_col[c] = *pre;
            }
        }

        /* Phase 2: combine the per-column hashes with XXH3 */
        hashes[i] = omni_subop_xxh3_64(per_col, sizeof(uint64_t) * num_keys);
        result->packed_rows++;
    }

    if (per_col != stack_hashes) free(per_col);
    return OMNI_SUBOP_OK;
}

/* ---------------------------------------------------------------------------
 * Row-form: shared core
 * Reads values from RowContainer rows via RowColInfo (offset/nullByte/nullMask).
 * PACK_FIXED: pack [1B flag + value] per column, then XXH3 per row.
 * PER_COLUMN: hash each column, then XXH3 the hash array.
 * --------------------------------------------------------------------------- */
static int32_t omni_subop_hash_rows_core(
        const OmniSubOpHashRowsArgs* args,
        OmniSubOpHashKeysResult* result) {
    const int32_t num_rows = args->num_rows;
    const int32_t num_keys = args->num_keys;
    const OmniSubOpRowColInfo* cols = args->cols;
    const char* const* rows = args->rows;
    uint64_t* hashes = args->hashes;

    /* Schema classification. The row form must produce IDENTICAL hashes to
     * the column form for the same table (col-vs-row consistency, design
     * doc §6.6): all-fixed schemas use PACK_FIXED math in both forms,
     * mixed schemas use PER_COLUMN math in both forms. The path choice
     * below depends only on the schema, never on batch size. */
    int all_fixed = 1;
    int32_t total_row_size = 0;
    for (int32_t c = 0; c < num_keys; c++) {
        if (cols[c].col_type != OMNI_SUBOP_COL_FIXED) {
            all_fixed = 0;
            break;
        }
        total_row_size += 1 + cols[c].element_size;
    }

    if (all_fixed) {
        /* PACK_FIXED: pack [1B flag + value] per column per row -> XXH3.
         * Stack buffer for narrow rows, heap for wide ones — same math. */
        uint8_t stack_buf[OMNI_SUBOP_INLINE_BUF_SIZE];
        uint8_t* buf = stack_buf;
        uint8_t* heap_buf = NULL;
        if (total_row_size > OMNI_SUBOP_INLINE_BUF_SIZE) {
            heap_buf = (uint8_t*)malloc((size_t)total_row_size);
            if (!heap_buf) return OMNI_SUBOP_ERR_INVALID_ARG;
            buf = heap_buf;
        }
        for (int32_t i = 0; i < num_rows; i++) {
            const char* row = rows[i];
            int32_t pos = 0;
            for (int32_t c = 0; c < num_keys; c++) {
                const OmniSubOpRowColInfo* ci = &cols[c];
                if ((row[ci->null_byte] & ci->null_mask) != 0) {
                    buf[pos] = 0;
                    memset(buf + pos + 1, 0, ci->element_size);
                } else {
                    buf[pos] = 1;
                    memcpy(buf + pos + 1, row + ci->offset, ci->element_size);
                }
                pos += 1 + ci->element_size;
            }
            hashes[i] = omni_subop_xxh3_64(buf, pos);
            result->packed_rows++;
        }
        if (heap_buf) free(heap_buf);
        return OMNI_SUBOP_OK;
    }

    /* Mixed schema: PER_COLUMN math — per column XXH3 (FIXED raw bytes,
     * non-FIXED adapter pre-hash from the matrix), then XXH3 over the
     * per-row hash array; null -> OMNI_SUBOP_NULL_COLUMN_HASH. Identical
     * to the column form's PER_COLUMN path (design §6.4.3: varlen is
     * normalized by the adapter, complex is pre-hashed by the adapter,
     * kernel has zero callbacks). */
    uint64_t stack_hashes[16];
    uint64_t* per_col = (num_keys <= 16) ? stack_hashes
        : (uint64_t*)malloc(sizeof(uint64_t) * num_keys);
    if (!per_col) return OMNI_SUBOP_ERR_INVALID_ARG;

    for (int32_t i = 0; i < num_rows; i++) {
        const char* row = rows[i];
        for (int32_t c = 0; c < num_keys; c++) {
            const OmniSubOpRowColInfo* ci = &cols[c];
            if ((row[ci->null_byte] & ci->null_mask) != 0) {
                per_col[c] = OMNI_SUBOP_NULL_COLUMN_HASH;
            } else if (ci->col_type == OMNI_SUBOP_COL_FIXED) {
                per_col[c] = omni_subop_xxh3_64(row + ci->offset,
                                                 ci->element_size);
            } else if (args->prehashed) {
                per_col[c] = args->prehashed[(size_t)i * num_keys + c];
            } else {
                /* Non-FIXED column without an adapter pre-hash matrix:
                 * refuse rather than produce a hash that cannot match the
                 * column form (same-table-same-source, design §7). */
                if (per_col != stack_hashes) free(per_col);
                return OMNI_SUBOP_ERR_INVALID_ARG;
            }
        }
        hashes[i] = omni_subop_xxh3_64(per_col,
                                        sizeof(uint64_t) * num_keys);
        result->packed_rows++;
    }
    if (per_col != stack_hashes) free(per_col);
    return OMNI_SUBOP_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* OMNI_SUBOP_HASH_KEYS_CORE_H */
