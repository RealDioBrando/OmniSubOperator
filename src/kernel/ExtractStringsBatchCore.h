/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: batch string extraction inline core
 *
 * Engine-agnostic core of the batch string extraction micro-operator.
 *
 * This header exposes the implementation as inline code so engines/plugins
 * can inline it into their own translation unit (see OMNI_SUBOP_INLINE_CORE
 * in the adapters). The dynamic library entry point
 * (kernel/extract_strings_batch.cpp) is a thin wrapper over the same
 * function.
 *
 * Data flow: the scan pass resolves rows and null semantics, gathers a run of
 * non-null rows (up to kAccessorRunSize) and asks the accessor to classify
 * them **directly into the per-row slot array ** (accessor.getRun scatters by
 * index). The slot array is the pass-2 metadata itself - there is no separate
 * intermediate reference buffer and no per-row metadata copy. Null rows are
 * marked in place with an internal kind, so every slot is written exactly
 * once.
 *
 * Multiple inclusion in one TU is guarded; inclusion in several TUs is safe
 * (all entities are inline / templates or local to an unnamed detail
 * namespace).
 */

#ifndef OMNI_SUBOP_EXTRACT_STRINGS_BATCH_CORE_H
#define OMNI_SUBOP_EXTRACT_STRINGS_BATCH_CORE_H

#include <cstring>
#include <memory>

#include <stdlib.h>

#include "extract_strings_batch.h"

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace omni {
namespace subop {
namespace core {


/* Internal marker for a null result slot. Distinct from the accessor kinds
 * (OMNI_SUBOP_STRING_INLINE/CONTIGUOUS/MULTI_PIECE = 0/1/2). */
constexpr OmniSubOpStringKind kSlotNull = OMNI_SUBOP_STRING_INVALID;

constexpr int32_t kStackSlotLimit = 128;
constexpr int32_t kPrefetchDistance = 16;

/* Non-null rows classified per accessor.getRun call. */
constexpr int32_t kAccessorRunSize = 64;

/* Consecutive same-kind rows per sink run callback. */
constexpr int32_t kSinkRunSize = 64;

#if defined(__GNUC__) || defined(__clang__)
#define OMNI_SUBOP_PREFETCH(ptr) __builtin_prefetch((ptr), 0, 1)
#else
#define OMNI_SUBOP_PREFETCH(ptr) ((void)0)
#endif

/*
 * Fixed-width copy without reading past the end of the source: bytes beyond
 * the first aligned-width move are covered with one overlapping move at the
 * tail (the classic small-memcpy pattern). For the hot 13..32 byte range this
 * is two 8/16-byte moves - the same instruction count as the original velox
 * over-reading fast path - and long strings are moved with 16-byte NEON
 * chunks. No branchy per-byte tail, no libc memcpy() call for short strings.
 */
inline void CopyFixed16(char *dst, const char *src)
{
#if defined(__ARM_NEON)
    vst1q_u8(
        reinterpret_cast<uint8_t *>(dst),
        vld1q_u8(reinterpret_cast<const uint8_t *>(src)));
#else
    std::memcpy(dst, src, 16);
#endif
}

inline void CopyFixed8(char *dst, const char *src)
{
    std::memcpy(dst, src, 8);
}

inline void CopyFixed4(char *dst, const char *src)
{
    std::memcpy(dst, src, 4);
}

inline void CopyFixed2(char *dst, const char *src)
{
    std::memcpy(dst, src, 2);
}

inline void CopyStringBytes(char *dst, const char *src, uint32_t size)
{
    if (size >= 16) {
        CopyFixed16(dst, src);
        if (size > 16) {
            CopyFixed16(dst + size - 16, src + size - 16);
            /* Middle (only for size > 32): fixed 16-byte chunks; the last
             * chunk may overlap the tail move, which is fine (same bytes). */
            for (uint32_t off = 16; off < size - 16; off += 16) {
                CopyFixed16(dst + off, src + off);
            }
        }
        return;
    }
    if (size >= 8) {
        CopyFixed8(dst, src);
        CopyFixed8(dst + size - 8, src + size - 8);
        return;
    }
    if (size >= 4) {
        CopyFixed4(dst, src);
        CopyFixed4(dst + size - 4, src + size - 4);
        return;
    }
    if (size >= 2) {
        CopyFixed2(dst, src);
        CopyFixed2(dst + size - 2, src + size - 2);
        return;
    }
    if (size == 1) {
        dst[0] = src[0];
    }
}

inline const char *ResolveRow(
    const OmniSubOpExtractStringsArgs &args,
    int32_t index)
{
    if (args.rowNumbers != nullptr) {
        const int32_t rowNumber = args.rowNumbers[index];
        return rowNumber >= 0 ? args.rows[rowNumber] : nullptr;
    }
    return args.rows[index];
}

/* Validates one classified slot and accumulates the run statistics. The slot
 * is consumed in place as the pass-2 metadata. */
inline int32_t ClassifySlot(
    const OmniSubOpStringAccessor &accessor,
    const OmniSubOpStringSink &sink,
    const OmniSubOpStringRef &ref,
    uint32_t &inlineRows,
    uint32_t &contiguousRows,
    uint32_t &multiPieceRows,
    uint64_t &totalBytes)
{
    const int32_t kind = ref.kind;
    if (kind == OMNI_SUBOP_STRING_INLINE) {
        if (sink.emitInline == nullptr && sink.emitInlineRun == nullptr) {
            return OMNI_SUBOP_ERR_SINK_UNSUPPORTED;
        }
        ++inlineRows;
        return OMNI_SUBOP_OK;
    }
    if (kind == OMNI_SUBOP_STRING_CONTIGUOUS ||
        kind == OMNI_SUBOP_STRING_MULTI_PIECE) {
        if (kind == OMNI_SUBOP_STRING_MULTI_PIECE) {
            if (accessor.readMultiPiece == nullptr) {
                return OMNI_SUBOP_ERR_SINK_UNSUPPORTED;
            }
            ++multiPieceRows;
        } else {
            ++contiguousRows;
        }
        if (ref.data != nullptr) {
            OMNI_SUBOP_PREFETCH(ref.data);
        }
        totalBytes += ref.size;
        return OMNI_SUBOP_OK;
    }
    return OMNI_SUBOP_ERR_ACCESSOR;
}


/*
 * Two-pass batch string extraction; see kernel/extract_strings_batch.h for
 * the contract. Non-null rows are collected into runs of
 * kAccessorRunSize and classified by a single accessor.getRun() call
 * that scatters the results directly into the per-row slot array (falling
 * back to per-row get() when getRun is not provided).
 */
inline int32_t ExtractStringsBatch(
    const OmniSubOpExtractStringsArgs *args,
    OmniSubOpExtractStringsResult *result)
{
    if (args == nullptr || args->numRows < 0 || args->resultOffset < 0) {
        return OMNI_SUBOP_ERR_INVALID_ARG;
    }

    const int32_t numRows = args->numRows;
    const int32_t resultOffset = args->resultOffset;

    if (result != nullptr) {
        std::memset(result, 0, sizeof(*result));
    }

    if (numRows == 0) {
        return OMNI_SUBOP_OK;
    }

    if (args->rows == nullptr || args->accessor.get == nullptr) {
        return OMNI_SUBOP_ERR_INVALID_ARG;
    }

    const uint8_t nullMask = static_cast<uint8_t>(args->nullMask & 0xff);
    const bool hasNulls = args->hasNulls != 0;
    const OmniSubOpStringAccessor &accessor = args->accessor;
    const OmniSubOpStringSink &sink = args->sink;

    if (sink.fillNotNull != nullptr) {
        sink.fillNotNull(sink.ctx, resultOffset, resultOffset + numRows);
    }

    /* Per-row slots double as the pass-2 metadata. Every slot is written
     * exactly once (null marker or accessor result), so the heap array is
     * deliberately default-initialized (no zero-fill). */
    OmniSubOpStringRef stackSlots[kStackSlotLimit];
    std::unique_ptr<OmniSubOpStringRef[]> heapSlots;
    OmniSubOpStringRef *slots = stackSlots;
    if (numRows > kStackSlotLimit) {
        heapSlots.reset(new OmniSubOpStringRef[static_cast<size_t>(numRows)]);
        slots = heapSlots.get();
    }

    uint64_t totalBytes = 0;
    uint32_t nullRows = 0;
    uint32_t inlineRows = 0;
    uint32_t contiguousRows = 0;
    uint32_t multiPieceRows = 0;

    /* Pass 1: resolve rows, apply null semantics, classify strings. */
    const char *runRows[kAccessorRunSize];
    int32_t runIndex[kAccessorRunSize];
    int32_t runCount = 0;

    auto flushRun = [&]() -> int32_t {
        if (runCount == 0) {
            return OMNI_SUBOP_OK;
        }
        if (accessor.getRun != nullptr) {
            if (accessor.getRun(
                        accessor.ctx,
                        runRows,
                        runIndex,
                        runCount,
                        args->offset,
                        slots) != 0) {
                return OMNI_SUBOP_ERR_ACCESSOR;
            }
        } else {
            for (int32_t k = 0; k < runCount; ++k) {
                const int32_t idx = runIndex[k];
                const OmniSubOpStringKind kind =
                    accessor.get(accessor.ctx, runRows[k], args->offset, &slots[idx]);
                if (kind < 0) {
                    return OMNI_SUBOP_ERR_ACCESSOR;
                }
                slots[idx].kind = kind;
            }
        }
        for (int32_t k = 0; k < runCount; ++k) {
            const int32_t rc = ClassifySlot(
                accessor,
                sink,
                slots[runIndex[k]],
                inlineRows,
                contiguousRows,
                multiPieceRows,
                totalBytes);
            if (rc != OMNI_SUBOP_OK) {
                return rc;
            }
        }
        runCount = 0;
        return OMNI_SUBOP_OK;
    };

    for (int32_t i = 0; i < numRows; ++i) {
        const char *const row = ResolveRow(*args, i);

        const int32_t prefetchIndex = i + kPrefetchDistance;
        if (prefetchIndex < numRows) {
            const char *const prefetchRow = ResolveRow(*args, prefetchIndex);
            if (prefetchRow != nullptr) {
                OMNI_SUBOP_PREFETCH(prefetchRow);
            }
        }

        if (row == nullptr ||
            (hasNulls && ((row[args->nullByte] & nullMask) != 0))) {
            slots[i] = {nullptr, 0, 0, kSlotNull, 0};
            ++nullRows;
            continue;
        }

        runRows[runCount] = row;
        runIndex[runCount] = i;
        ++runCount;
        if (runCount == kAccessorRunSize) {
            const int32_t rc = flushRun();
            if (rc != OMNI_SUBOP_OK) {
                return rc;
            }
        }
    }
    {
        const int32_t rc = flushRun();
        if (rc != OMNI_SUBOP_OK) {
            return rc;
        }
    }

    if (nullRows > 0 && sink.setNull == nullptr &&
        sink.setNullRun == nullptr) {
        return OMNI_SUBOP_ERR_SINK_UNSUPPORTED;
    }
    if (totalBytes > 0 &&
        (sink.reserve == nullptr ||
         (sink.emitOutOfLine == nullptr &&
          sink.emitOutOfLineRun == nullptr))) {
        return OMNI_SUBOP_ERR_SINK_UNSUPPORTED;
    }

    /* Single reservation for every out-of-line byte. */
    char *dst = nullptr;
    if (totalBytes > 0) {
        dst = sink.reserve(sink.ctx, totalBytes);
        if (dst == nullptr) {
            return OMNI_SUBOP_ERR_SINK_UNSUPPORTED;
        }
    }

    /* Pass 2: emit result slots in ascending index order. Consecutive rows of
     * the same kind go through the optional run callbacks (one indirect call
     * per run instead of per row); everything else uses the per-row
     * callbacks. */
    const char *runFields[kSinkRunSize];
    int32_t i = 0;
    while (i < numRows) {
        const int32_t kind = slots[i].kind;
        const int32_t resultIndex = resultOffset + i;

        if (kind == kSlotNull) {
            int32_t run = 0;
            while (i + run < numRows && run < kSinkRunSize &&
                   slots[i + run].kind == kSlotNull) {
                ++run;
            }
            if (sink.setNullRun != nullptr) {
                sink.setNullRun(sink.ctx, resultIndex, run);
            } else {
                for (int32_t k = 0; k < run; ++k) {
                    sink.setNull(sink.ctx, resultIndex + k);
                }
            }
            i += run;
            continue;
        }

        if (kind == OMNI_SUBOP_STRING_INLINE) {
            if (sink.emitInlineRun != nullptr) {
                const uint32_t storageSize = slots[i].storageSize;
                int32_t run = 0;
                while (i + run < numRows && run < kSinkRunSize &&
                       slots[i + run].kind == OMNI_SUBOP_STRING_INLINE &&
                       slots[i + run].storageSize == storageSize) {
                    runFields[run] = slots[i + run].data;
                    ++run;
                }
                sink.emitInlineRun(
                    sink.ctx, resultIndex, runFields, storageSize, run);
                i += run;
            } else {
                sink.emitInline(
                    sink.ctx, resultIndex, slots[i].data, slots[i].storageSize);
                ++i;
            }
            continue;
        }

        /* Out-of-line strings (contiguous or multi-piece). The bytes of
         * consecutive rows are appended sequentially to the reserved buffer,
         * so the whole run is emitted with a single call (firstDst plus the
         * per-row sizes). */
        if (kind == OMNI_SUBOP_STRING_CONTIGUOUS ||
            kind == OMNI_SUBOP_STRING_MULTI_PIECE) {
            uint32_t runSizes[kSinkRunSize];
            const char *const firstDst = dst;
            int32_t run = 0;
            while (i + run < numRows && run < kSinkRunSize) {
                const OmniSubOpStringRef &slot = slots[i + run];
                if (slot.kind != OMNI_SUBOP_STRING_CONTIGUOUS &&
                    slot.kind != OMNI_SUBOP_STRING_MULTI_PIECE) {
                    break;
                }
                if (slot.kind == OMNI_SUBOP_STRING_MULTI_PIECE) {
                    OmniSubOpStringRef ref{
                            slot.data,
                            slot.size,
                            0,
                            OMNI_SUBOP_STRING_MULTI_PIECE,
                            0};
                    const int32_t rc =
                        accessor.readMultiPiece(accessor.ctx, &ref, dst);
                    if (rc != 0) {
                        return OMNI_SUBOP_ERR_READ_FAILED;
                    }
                } else {
                    CopyStringBytes(dst, slot.data, slot.size);
                }
                runSizes[run] = slot.size;
                dst += slot.size;
                ++run;
            }
            if (sink.emitOutOfLineRun != nullptr) {
                sink.emitOutOfLineRun(
                        sink.ctx, resultIndex, firstDst, runSizes, run);
            } else {
                const char *p = firstDst;
                for (int32_t k = 0; k < run; ++k) {
                    sink.emitOutOfLine(
                            sink.ctx, resultIndex + k, p, runSizes[k]);
                    p += runSizes[k];
                }
            }
            i += run;
            continue;
        }

        /* Defensive: unknown kind (the accessor contract forbids it). */
        return OMNI_SUBOP_ERR_ACCESSOR;
    }

    if (result != nullptr) {
        result->numRows = numRows;
        result->nullRows = nullRows;
        result->totalBytes = totalBytes;
        result->inlineRows = inlineRows;
        result->contiguousRows = contiguousRows;
        result->multiPieceRows = multiPieceRows;
    }
    return OMNI_SUBOP_OK;
}

} // namespace core
} // namespace subop
} // namespace omni

#undef OMNI_SUBOP_PREFETCH

#endif // OMNI_SUBOP_EXTRACT_STRINGS_BATCH_CORE_H
