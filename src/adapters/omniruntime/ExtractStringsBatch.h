/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: OmniOperator adapter for the string extraction micro-operator
 *
 * OmniSubOperator OmniOperator (omniruntime) adapter for
 * omni_subop_extract_strings_batch.
 *
 * Include this header from an OmniOperator translation unit (e.g.
 * core/src/operator/hashmap/row_container.cpp) and link against
 * libomni_subop.
 *
 * Row layout (matches omniruntime::op::RowContainer): the VARCHAR/CHAR/
 * VARBINARY key is either
 *   - a RowContainer::StringViewStorage {const char *, uint32_t} stored at
 *     `row + offset` (TAPER non-merge layout / plain container), or
 *   - absent from the key area when a TAPER VarcharResolver is supplied; the
 *     string is then resolved through the payload (batchId, rowId).
 * Null flags live at `row[nullByte] & nullMask`.
 *
 * Output layout (matches Vector<LargeStringContainer<std::string_view>>):
 *   - offsets[index]/offsets[index + 1] delimit the string bytes inside the
 *     container buffer;
 *   - the container string buffer is grown once via
 *     UnsafeStringContainer::GetBufferWithSpace before the batch copy;
 *   - null slots are written through BaseVector::SetNull (the OmniOperator
 *     Vector override would otherwise run FillSlots() and corrupt the offsets
 *     written by the batch pass).
 *
 * NOTE: this adapter deliberately reports every string as CONTIGUOUS (the
 * OmniOperator container has no inline representation), so no emitInline
 * callback is provided. All sink callbacks run in ascending index order.
 */

#ifndef OMNI_SUBOP_ADAPTER_OMNIRUNTIME_EXTRACT_STRINGS_BATCH_H
#define OMNI_SUBOP_ADAPTER_OMNIRUNTIME_EXTRACT_STRINGS_BATCH_H

#include "kernel/extract_strings_batch.h"

#if defined(OMNI_SUBOP_INLINE_CORE)
/* Inline the micro-operator core into the including translation unit. */
#include "kernel/ExtractStringsBatchCore.h"
#endif

#include "operator/hashmap/row_container.h"
#include "vector/unsafe_string_container.h"
#include "vector/unsafe_vector.h"
#include "vector/vector.h"

namespace omni {
namespace subop {
namespace omniruntime {


using ::omniruntime::op::RowContainer;
using ::omniruntime::vec::BaseVector;
using ::omniruntime::vec::LargeStringContainer;
using ::omniruntime::vec::Vector;
using ::omniruntime::vec::unsafe::UnsafeStringContainer;
using ::omniruntime::vec::unsafe::UnsafeStringVector;

using OmniStringVector = Vector<LargeStringContainer<std::string_view>>;

struct AccessorCtx {
    const RowContainer::VarcharResolver *resolver;
    int32_t colIdx;
};

inline OmniSubOpStringKind GetString(
    void *rawCtx,
    const char *row,
    int32_t offset,
    OmniSubOpStringRef *out)
{
    const auto *ctx = static_cast<const AccessorCtx *>(rawCtx);
    std::string_view value;
    if (ctx->resolver != nullptr) {
        /* TAPER layout: the key area holds no string bytes; the value is fetched
         * from the batch containers through the payload (batchId, rowId). */
        value = ctx->resolver->Resolve(ctx->colIdx, row);
    } else {
        const auto storage = RowContainer::ReadValue<RowContainer::StringViewStorage>(row, offset);
        value = std::string_view(storage.data, storage.size);
    }
    out->data = value.data();
    out->size = static_cast<uint32_t>(value.size());
    out->storageSize = 0;
    out->kind = OMNI_SUBOP_STRING_CONTIGUOUS;
    out->reserved = 0;
    return out->kind;
}

/* Batch classification used by the core (one call per run of non-null rows);
 * results are scattered to out[indices[k]]. */
inline OmniSubOpStringKind GetStringRun(
    void *rawCtx,
    const char *const *rows,
    const int32_t *indices,
    int32_t numRows,
    int32_t offset,
    OmniSubOpStringRef *out)
{
    for (int32_t k = 0; k < numRows; ++k) {
        const OmniSubOpStringKind kind = GetString(rawCtx, rows[k], offset, &out[indices[k]]);
        if (kind < 0) {
            return kind;
        }
    }
    return OMNI_SUBOP_STRING_INLINE;
}

struct SinkCtx {
    OmniStringVector *output;
    LargeStringContainer<std::string_view> *container;
    int32_t *offsets;
    int32_t resultOffset;
};

inline void SetNull(void *rawCtx, int32_t index)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    /* Bypass Vector::SetNull(): its container->SetNull() runs FillSlots() with
     * stale lastOffsetPosition state, which would overwrite the offsets chain
     * written by this batch pass. */
    static_cast<BaseVector *>(ctx->output)->SetNull(index);
    ctx->offsets[index + 1] = ctx->offsets[index];
}

/* batch callback: one call per run of consecutive null rows. */
inline void SetNullRun(void *rawCtx, int32_t firstIndex, int32_t numRows)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    for (int32_t k = 0; k < numRows; ++k) {
        const int32_t index = firstIndex + k;
        static_cast<BaseVector *>(ctx->output)->SetNull(index);
        ctx->offsets[index + 1] = ctx->offsets[index];
    }
}

inline char *Reserve(void *rawCtx, uint64_t totalBytes)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    const int32_t start = ctx->offsets[ctx->resultOffset];
    const size_t need = static_cast<size_t>(start) + totalBytes;
    char *base = UnsafeStringContainer::GetBufferWithSpace(ctx->container, need);
    return base + start;
}

inline void EmitOutOfLine(
    void *rawCtx,
    int32_t index,
    const char */*dst */,
    uint32_t size)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    ctx->offsets[index + 1] = ctx->offsets[index] + static_cast<int32_t>(size);
}

/* batch callback: one call per run of consecutive out-of-line rows;
 * the container offsets chain is written for the whole run. */
inline void EmitOutOfLineRun(
    void *rawCtx,
    int32_t firstIndex,
    const char */*firstDst */,
    const uint32_t *sizes,
    int32_t numRows)
{
    auto *ctx = static_cast<SinkCtx *>(rawCtx);
    for (int32_t k = 0; k < numRows; ++k) {
        const int32_t index = firstIndex + k;
        ctx->offsets[index + 1] = ctx->offsets[index] + static_cast<int32_t>(sizes[k]);
    }
}


/*
 * Entry point for OmniOperator RowContainer VARCHAR extraction.
 *
 * @param rows          Row start pointers (RowContainer::ListRows output or
 *                      probe-side row chain).
 * @param numRows       Number of rows.
 * @param colIdx        Container column index; meaningful for the
 *                      VarcharResolver path.
 * @param offset        RowContainer::RowColumn::Offset().
 * @param nullByte      RowContainer::RowColumn::NullByte().
 * @param nullMask      RowContainer::RowColumn::NullMask().
 * @param output        Destination flat VARCHAR vector; must already be sized.
 * @param resolver      Optional TAPER resolver.
 * @param resultOffset  First output index to write (defaults to 0).
 *
 * Returns OMNI_SUBOP_OK (0) or a negative OmniSubOp error code.
 */
inline int32_t ExtractStringsBatch(
    const char *const *rows,
    int32_t numRows,
    int32_t colIdx,
    int32_t offset,
    int32_t nullByte,
    uint8_t nullMask,
    OmniStringVector *output,
    const ::omniruntime::op::RowContainer::VarcharResolver *resolver,
    int32_t resultOffset = 0)
{
    if (numRows <= 0) {
        return OMNI_SUBOP_OK;
    }

    auto container = UnsafeStringVector::GetContainer(output);
    AccessorCtx accessorCtx{resolver, colIdx};
    OmniSubOpStringAccessor accessor{};
    accessor.ctx = &accessorCtx;
    accessor.get = &GetString;
    accessor.readMultiPiece = nullptr;
    accessor.getRun = &GetStringRun;

    SinkCtx sinkCtx{
        output,
        container.get(),
        UnsafeStringContainer::GetOffsets(container.get()),
        resultOffset};
    OmniSubOpStringSink sink{};
    sink.ctx = &sinkCtx;
    /* OmniOperator vectors are not-null by default; only nulls are written. */
    sink.fillNotNull = nullptr;
    sink.setNull = &SetNull;
    sink.reserve = &Reserve;
    sink.emitInline = nullptr;
    sink.emitOutOfLine = &EmitOutOfLine;
    sink.setNullRun = &SetNullRun;
    sink.emitInlineRun = nullptr;
    sink.emitOutOfLineRun = &EmitOutOfLineRun;

    OmniSubOpExtractStringsArgs args{};
    args.rows = rows;
    args.rowNumbers = nullptr;
    args.numRows = numRows;
    args.offset = offset;
    args.nullByte = nullByte;
    args.nullMask = static_cast<uint32_t>(nullMask);
    args.hasNulls = 1;
    args.resultOffset = resultOffset;
    args.accessor = accessor;
    args.sink = sink;

#if defined(OMNI_SUBOP_INLINE_CORE)
    const int32_t rc = omni::subop::core::ExtractStringsBatch(&args, nullptr);
#else
    const int32_t rc = omni_subop_extract_strings_batch(&args, nullptr);
#endif
    if (rc == OMNI_SUBOP_OK) {
        /* Keep FillSlots() consistent for any later SetValue()/SetNull() on the
         * same container: all rows in [resultOffset, resultOffset + numRows) now
         * have their offsets written. */
        container->SetLastOffsetPosition(resultOffset + numRows - 1);
    }
    return rc;
}

} // namespace omniruntime
} // namespace subop
} // namespace omni

#endif // OMNI_SUBOP_ADAPTER_OMNIRUNTIME_EXTRACT_STRINGS_BATCH_H
