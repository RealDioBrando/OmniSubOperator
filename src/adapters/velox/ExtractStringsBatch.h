/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: velox adapter for the string extraction micro-operator
 *
 * OmniSubOperator velox adapter for omni_subop_extract_strings_batch.
 *
 * Include this header from a velox translation unit (e.g.
 * velox/exec/RowContainer.cpp) after defining nothing special; it links
 * against libomni_subop.
 *
 * Row layout (matches RowContainer): the string column is a 16-byte
 * velox::StringView stored at `row + offset`; null flags live at
 * `row[nullByte] & nullMask`. String bytes may be inline (<= 12 chars),
 * contiguous in a HashStringAllocator block, or split across a continued
 * chain of blocks.
 */

#ifndef OMNI_SUBOP_ADAPTER_VELOX_EXTRACT_STRINGS_BATCH_H
#define OMNI_SUBOP_ADAPTER_VELOX_EXTRACT_STRINGS_BATCH_H

#include "kernel/extract_strings_batch.h"

#if defined(OMNI_SUBOP_INLINE_CORE)
/* Inline the micro-operator core into the including translation unit (used by
 * the velox plugin to avoid per-row cross-library callback overhead). */
#include "kernel/ExtractStringsBatchCore.h"
#endif

#include "folly/Range.h"
#include "velox/common/base/BitUtil.h"
#include "velox/common/base/Nulls.h"
#include "velox/common/memory/HashStringAllocator.h"
#include "velox/vector/FlatVector.h"

namespace omni {
namespace subop {
namespace velox {


namespace bits = ::facebook::velox::bits;
using ::facebook::velox::HashStringAllocator;
using ::facebook::velox::StringView;
using ::facebook::velox::vector_size_t;

struct AccessorCtx {};

inline OmniSubOpStringKind GetString(
    void */*ctx */,
    const char *row,
    int32_t offset,
    OmniSubOpStringRef *out)
{
    const auto value = *reinterpret_cast<const StringView *>(row + offset);
    out->reserved = 0;
    if (value.isInline()) {
        out->data = row + offset;
        out->size = static_cast<uint32_t>(value.size());
        out->storageSize = sizeof(StringView);
        out->kind = OMNI_SUBOP_STRING_INLINE;
        return out->kind;
    }
    const auto *header = reinterpret_cast<const HashStringAllocator::Header *>(value.data()) - 1;
    out->data = value.data();
    out->size = static_cast<uint32_t>(value.size());
    out->storageSize = 0;
    if (header->isContinued() ||
        static_cast<uint32_t>(header->size()) < value.size()) {
        out->kind = OMNI_SUBOP_STRING_MULTI_PIECE;
    } else {
        out->kind = OMNI_SUBOP_STRING_CONTIGUOUS;
    }
    return out->kind;
}

/* Batch classification used by the core (one call per run of non-null rows);
 * results are scattered to out[indices[k]]. */
inline OmniSubOpStringKind GetStringRun(
    void *ctx,
    const char *const *rows,
    const int32_t *indices,
    int32_t numRows,
    int32_t offset,
    OmniSubOpStringRef *out)
{
    for (int32_t k = 0; k < numRows; ++k) {
        const OmniSubOpStringKind kind = GetString(ctx, rows[k], offset, &out[indices[k]]);
        if (kind < 0) {
            return kind;
        }
    }
    return OMNI_SUBOP_STRING_INLINE;
}

inline int32_t ReadMultiPiece(
    void */*ctx */,
    const OmniSubOpStringRef *ref,
    char *dst)
{
    auto *header = HashStringAllocator::headerOf(ref->data);
    auto stream = HashStringAllocator::prepareRead(header);
    stream->readBytes(dst, static_cast<int32_t>(ref->size));
    return 0;
}

using VeloxStringVector = ::facebook::velox::FlatVector<StringView>;

struct SinkCtx {
    VeloxStringVector *result;
    int32_t maxRows;
    uint64_t *rawNulls;
};

inline void FillNotNull(void *rawCtx, int32_t begin, int32_t end)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    auto &nullBuffer = ctx->result->mutableNulls(ctx->maxRows);
    ctx->rawNulls = nullBuffer->asMutable<uint64_t>();
    bits::fillBits(ctx->rawNulls, begin, end, bits::kNotNull);
}

inline void SetNull(void *rawCtx, int32_t index)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    bits::setNull(ctx->rawNulls, index, true);
}

/* batch callbacks: one sink call per run of consecutive same-kind rows. */
inline void SetNullRun(void *rawCtx, int32_t firstIndex, int32_t numRows)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    /* NOTE: this velox fork uses the validity-bit convention
     * (Nulls.h: kNull = false, kNotNull = true), i.e. bit 1 = not null and
     * bit 0 = null. Fill the run with kNull (0), not `true`. */
    bits::fillBits(ctx->rawNulls, firstIndex, firstIndex + numRows, bits::kNull);
}

inline char *Reserve(void *rawCtx, uint64_t totalBytes)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    return ctx->result->getRawStringBufferWithSpace(
            static_cast<size_t>(totalBytes), true);
}

inline void EmitInline(
    void *rawCtx,
    int32_t index,
    const void *payload,
    uint32_t storageSize)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    VELOX_DCHECK_EQ(storageSize, sizeof(StringView));
    ctx->result->mutableRawValues()[index] = *reinterpret_cast<const StringView *>(payload);
}

inline void EmitInlineRun(
    void *rawCtx,
    int32_t firstIndex,
    const char *const *rowFields,
    uint32_t storageSize,
    int32_t numRows)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    VELOX_DCHECK_EQ(storageSize, sizeof(StringView));
    auto *rawValues = ctx->result->mutableRawValues();
    for (int32_t k = 0; k < numRows; ++k) {
        rawValues[firstIndex + k] = *reinterpret_cast<const StringView *>(rowFields[k]);
    }
}

inline void EmitOutOfLine(
    void *rawCtx,
    int32_t index,
    const char *dst,
    uint32_t size)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    /* Null bits are maintained in bulk (FillNotNull/SetNullRun); write the
     * slot directly like the fork's in-tree batch implementation instead of
     * paying setNoCopy's per-row ensureValues/null-clear. */
    ctx->result->mutableRawValues()[index] = StringView(dst, static_cast<int32_t>(size));
}

inline void EmitOutOfLineRun(
    void *rawCtx,
    int32_t firstIndex,
    const char *firstDst,
    const uint32_t *sizes,
    int32_t numRows)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    auto *rawValues = ctx->result->mutableRawValues();
    const char *p = firstDst;
    for (int32_t k = 0; k < numRows; ++k) {
        rawValues[firstIndex + k] = StringView(p, static_cast<int32_t>(sizes[k]));
        p += sizes[k];
    }
}


/*
 * velox-style entry point. Drop-in replacement for
 * RowContainer::extractStringsBatch with the same argument semantics:
 *   - when `rowNumbers` is non-empty, `numRows == rowNumbers.size()` and
 *     negative entries yield null output rows;
 *   - `hasNulls == false` skips null-flag inspection;
 *   - `result` must already be resized to at least numRows + resultOffset and
 *     be a writable FlatVector<StringView>.
 *
 * Returns OMNI_SUBOP_OK (0) or a negative OmniSubOp error code.
 */
inline int32_t ExtractStringsBatch(
    const char *const *rows,
    folly::Range<const vector_size_t *> rowNumbers,
    int32_t numRows,
    int32_t offset,
    int32_t nullByte,
    uint8_t nullMask,
    int32_t resultOffset,
    VeloxStringVector *result,
    bool hasNulls)
{
    AccessorCtx accessorCtx;
    OmniSubOpStringAccessor accessor{};
    accessor.ctx = &accessorCtx;
    accessor.get = &GetString;
    accessor.readMultiPiece = &ReadMultiPiece;
    accessor.getRun = &GetStringRun;

    SinkCtx sinkCtx{result, numRows + resultOffset, nullptr};
    OmniSubOpStringSink sink{};
    sink.ctx = &sinkCtx;
    sink.fillNotNull = &FillNotNull;
    sink.setNull = &SetNull;
    sink.reserve = &Reserve;
    sink.emitInline = &EmitInline;
    sink.emitOutOfLine = &EmitOutOfLine;
    sink.setNullRun = &SetNullRun;
    sink.emitInlineRun = &EmitInlineRun;
    sink.emitOutOfLineRun = &EmitOutOfLineRun;

    OmniSubOpExtractStringsArgs args{};
    args.rows = rows;
    args.rowNumbers = rowNumbers.empty() ? nullptr : rowNumbers.data();
    args.numRows = numRows;
    args.offset = offset;
    args.nullByte = nullByte;
    args.nullMask = static_cast<uint32_t>(nullMask);
    args.hasNulls = hasNulls ? 1 : 0;
    args.resultOffset = resultOffset;
    args.accessor = accessor;
    args.sink = sink;

#if defined(OMNI_SUBOP_INLINE_CORE)
    return omni::subop::core::ExtractStringsBatch(&args, nullptr);
#else
    return omni_subop_extract_strings_batch(&args, nullptr);
#endif
}

} // namespace velox
} // namespace subop
} // namespace omni

#endif // OMNI_SUBOP_ADAPTER_VELOX_EXTRACT_STRINGS_BATCH_H
