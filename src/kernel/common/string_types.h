/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: string access types shared by string micro-operators
 *
 * Types used to locate a string inside an engine row -- OmniSubOpStringKind,
 * OmniSubOpStringRef and OmniSubOpStringAccessor -- and to write an extracted
 * string into an engine output vector -- OmniSubOpStringSink.
 *
 * They are part of the C ABI and are shared by every micro-operator that reads
 * or writes string columns. The physical layout must stay stable.
 */

#ifndef OMNI_SUBOP_STRING_TYPES_H
#define OMNI_SUBOP_STRING_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Storage class of a source string, returned by the accessor. */
typedef enum OmniSubOpStringKind {
    /* The whole string is stored inside the fixed row field, engine-formatted
     * (e.g. an inline velox StringView). `storageSize` gives the number of
     * bytes the sink must copy from `data`; `size` is the logical length. */
    OMNI_SUBOP_STRING_INLINE = 0,
    /* `data`/`size` point to a contiguous byte range that lives outside the
     * row (row-stored pointer, arena, input batch buffer, ...). */
    OMNI_SUBOP_STRING_CONTIGUOUS = 1,
    /* `data` is an engine-specific token (e.g. the data pointer of a
     * multi-piece velox StringView); the engine adapter must implement
     * readMultiPiece to stream it into a contiguous destination. */
    OMNI_SUBOP_STRING_MULTI_PIECE = 2,
    OMNI_SUBOP_STRING_INVALID = -1,
} OmniSubOpStringKind;

typedef struct OmniSubOpStringRef {
    /* INLINE: engine-formatted payload inside the row (not dereferenced by the
     *         core).
     * CONTIGUOUS: start of the string bytes.
     * MULTI_PIECE: engine token, only passed back to readMultiPiece. */
    const char *data;
    /* Logical string length in bytes. */
    uint32_t size;
    /* INLINE only: number of bytes to copy from `data` (e.g.
     * sizeof(velox::StringView)); ignored for the other kinds. */
    uint32_t storageSize;
    /* An OmniSubOpStringKind value (int32_t in the C ABI, so that the core can
     * also store its own non-kind sentinels). */
    OmniSubOpStringKind kind;
    uint32_t reserved;
} OmniSubOpStringRef;

/*
 * Source accessor. Called by the core once per non-null row during the scan
 * pass. Implementations must not allocate or block.
 */
typedef struct OmniSubOpStringAccessor {
    void *ctx;
    /* Classify (and locate) the string field of `row` at byte `offset`.
     * Fills `out` and returns the kind (>= 0), or a negative value on error. */
    OmniSubOpStringKind (*get)(
            void *ctx,
            const char *row,
            int32_t offset,
            OmniSubOpStringRef *out);
    /* Reads a MULTI_PIECE string into contiguous `dst` (capacity >= ref->size).
     * Returns 0 on success. May be NULL when the accessor never returns
     * MULTI_PIECE. */
    int32_t (*readMultiPiece)(
            void *ctx,
            const OmniSubOpStringRef *ref,
            char *dst);
    /* optional: classifies a run of `numRows` rows that the core has
     * already filtered (`rows[k] != nullptr`, no rowNumbers indirection) and
     * **scatters **the results by index: out[indices[k]] receives the k-th
     * row's ref, including its `kind`. Returns 0 on success.
     *
     * `indices` are the destination row indexes inside the core's per-row slot
     * array (used as the pass-2 metadata); scattering directly removes the
     * intermediate reference buffer copy of older ABIs. Implementations should
     * keep the per-row logic identical to `get()`. May be NULL. */
    OmniSubOpStringKind (*getRun)(
            void *ctx,
            const char *const *rows,
            const int32_t *indices,
            int32_t numRows,
            int32_t offset,
            OmniSubOpStringRef *out);
} OmniSubOpStringAccessor;

/*
 * Output sink. The core invokes exactly one emit callback per result index,
 * in strictly ascending index order, after a single reserve() for all
 * out-of-line bytes. Consecutive rows of the same kind may be delivered
 * through the optional run callbacks (setNullRun / emitInlineRun), which
 * trade N per-row indirect calls for one call per run. Implementations must
 * not invalidate the pointer returned by reserve() from
 * emitInline()/setNull()/run callbacks.
 */
typedef struct OmniSubOpStringSink {
    void *ctx;
    /* Marks result indices [begin, end) as not-null. Optional; called once
     * before any other sink callback. Sinks whose empty output is already
     * not-null may leave it NULL. */
    void (*fillNotNull)(void *ctx, int32_t begin, int32_t end);
    /* Marks result `index` as null. Required whenever a row may be null and
     * setNullRun is not provided. A NULL row pointer always denotes a null
     * output row. */
    void (*setNull)(void *ctx, int32_t index);
    /* Reserves one contiguous buffer of at least `totalBytes` bytes for all
     * out-of-line strings and returns its start. Called once, only when
     * totalBytes > 0. Required when any out-of-line string is extracted. */
    char *(*reserve)(void *ctx, uint64_t totalBytes);
    /* Emits an INLINE string: copies `storageSize` engine-formatted bytes from
     * `payload` into result `index`. Required when the accessor may return
     * OMNI_SUBOP_STRING_INLINE and emitInlineRun is not provided. */
    void (*emitInline)(
            void *ctx,
            int32_t index,
            const void *payload,
            uint32_t storageSize);
    /* Emits an out-of-line string for result `index`. The bytes have already
     * been written to `dst`, which lies inside the reserved buffer. */
    void (*emitOutOfLine)(
            void *ctx,
            int32_t index,
            const char *dst,
            uint32_t size);
    /* optional: marks the consecutive result indices
     * [firstIndex, firstIndex + numRows) as null in one call. The core
     * never interprets the bitmap itself; implementations must follow their
     * engine's own null-flag polarity. */
    void (*setNullRun)(void *ctx, int32_t firstIndex, int32_t numRows);
    /* optional: emits a run of consecutive INLINE strings starting at
     * result `firstIndex`. `rowFields[k]` points to the k-th row's inline
     * payload and `storageSize` is the same for every entry in the run. */
    void (*emitInlineRun)(
            void *ctx,
            int32_t firstIndex,
            const char *const *rowFields,
            uint32_t storageSize,
            int32_t numRows);
    /* optional: emits a run of consecutive out-of-line strings
     * starting at result `firstIndex`. The bytes already live in the
     * reserved buffer starting at `firstDst`; `sizes[k]` is the k-th string's
     * length and consecutive strings are packed back-to-back. */
    void (*emitOutOfLineRun)(
            void *ctx,
            int32_t firstIndex,
            const char *firstDst,
            const uint32_t *sizes,
            int32_t numRows);
} OmniSubOpStringSink;

#ifdef __cplusplus
} // extern "C"
#endif

#endif // OMNI_SUBOP_STRING_TYPES_H
