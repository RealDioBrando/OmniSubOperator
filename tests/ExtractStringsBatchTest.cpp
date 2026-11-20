/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: string extraction micro-operator tests
 *
 * GoogleTest cases for the OmniSubOperator strings-batch core: argument
 * validation, null handling, run (batch) accessor/sink callbacks, offsets
 * sink ordering, fixed-width copies and the error paths.
 *
 * Linked against GTest::gtest_main (see tests/CMakeLists.txt); no main() and
 * no custom check macros, so a failing case is reported per TEST.
 */

#include "kernel/extract_strings_batch.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int32_t kFieldOffset = 8;
constexpr int32_t kNullByte = 0;
constexpr uint8_t kNullMask = 0x01;
constexpr uint32_t kInlineStorage = 16;
constexpr uint8_t kNullFlag = 0x01;

/* Mock row:
 *   [0]       null flags
 *   [1..7]    padding
 *   [8..11]   string size
 *   [12..15]  string kind (OmniSubOpStringKind)
 *   [16..31]  inline payload (for INLINE)
 *   [32..39]  data pointer (for CONTIGUOUS / MULTI_PIECE token)
 */
struct alignas(16) MockRow {
    uint8_t nullFlags;
    uint8_t padding[7];
    uint32_t size;
    OmniSubOpStringKind kind;
    uint8_t inlinePayload[16];
    const char *data;
};

struct MockMultiToken {
    const char *lo;
    uint32_t loSize;
    const char *hi;
    uint32_t hiSize;
};

int32_t gGetCalls = 0;
int32_t gGetRunCalls = 0;
int32_t gGetRunRows = 0;

OmniSubOpStringKind MockGet(
        void */*ctx */,
        const char *row,
        int32_t offset,
        OmniSubOpStringRef *out)
{
    ++gGetCalls;
    const auto *mock = reinterpret_cast<const MockRow *>(row + offset - kFieldOffset);
    out->size = mock->size;
    out->kind = mock->kind;
    out->storageSize = 0;
    out->reserved = 0;
    switch (mock->kind) {
        case OMNI_SUBOP_STRING_INLINE:
            /* Like velox: the inline payload starts at the row field itself. */
            out->data = reinterpret_cast<const char *>(mock) + kFieldOffset;
            out->storageSize = kInlineStorage;
            return OMNI_SUBOP_STRING_INLINE;
        case OMNI_SUBOP_STRING_CONTIGUOUS:
            out->data = mock->data;
            return OMNI_SUBOP_STRING_CONTIGUOUS;
        case OMNI_SUBOP_STRING_MULTI_PIECE:
            out->data = mock->data;
            return OMNI_SUBOP_STRING_MULTI_PIECE;
        default:
            return OMNI_SUBOP_STRING_INVALID;
    }
}

OmniSubOpStringKind MockGetRun(
        void *ctx,
        const char *const *rows,
        const int32_t *indices,
        int32_t numRows,
        int32_t offset,
        OmniSubOpStringRef *out)
{
    ++gGetRunCalls;
    gGetRunRows += numRows;
    for (int32_t i = 0; i < numRows; ++i) {
        const OmniSubOpStringKind kind = MockGet(ctx, rows[i], offset, &out[indices[i]]);
        if (kind < 0) {
            return kind;
        }
    }
    return OMNI_SUBOP_STRING_INLINE;
}

int32_t MockReadMulti(
        void */*ctx */,
        const OmniSubOpStringRef *ref,
        char *dst)
{
    const auto *token = reinterpret_cast<const MockMultiToken *>(ref->data);
    std::memcpy(dst, token->lo, token->loSize);
    std::memcpy(dst + token->loSize, token->hi, token->hiSize);
    return (token->loSize + token->hiSize) == ref->size ? 0 : -1;
}

/* velox-like sink: 16-byte slots + nulls bitmap + one reserved buffer. */
struct VeloxLikeSink {
    std::vector<std::array<uint8_t, 16>> slots;
    std::vector<uint8_t> nulls;
    std::vector<int32_t> outOfLineOffsets;
    std::vector<uint32_t> outOfLineSizes;
    std::vector<char> buffer;
    size_t cursor = 0;
    int reserveCalls = 0;
    int fillCalls = 0;
    int setNullCalls = 0;
    int inlineCalls = 0;
    int outOfLineCalls = 0;
    int setNullRunCalls = 0;
    int setNullRunRows = 0;
    int inlineRunCalls = 0;
    int inlineRunRows = 0;
    int outOfLineRunCalls = 0;
    int outOfLineRunRows = 0;

    void Init(int32_t maxRows)
{
        slots.assign(static_cast<size_t>(maxRows), {});
        nulls.assign(static_cast<size_t>(maxRows), 0);
        outOfLineOffsets.assign(static_cast<size_t>(maxRows), -1);
        outOfLineSizes.assign(static_cast<size_t>(maxRows), 0);
        buffer.clear();
        cursor = 0;
    }
};

void VeloxFillNotNull(void *ctx, int32_t begin, int32_t end)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->fillCalls;
    for (int32_t i = begin; i < end; ++i) {
        s->nulls[static_cast<size_t>(i)] = 0;
    }
}

void VeloxSetNull(void *ctx, int32_t index)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->setNullCalls;
    s->nulls[static_cast<size_t>(index)] = 1;
}

char *VeloxReserve(void *ctx, uint64_t totalBytes)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->reserveCalls;
    s->buffer.assign(static_cast<size_t>(totalBytes), 0);
    s->cursor = 0;
    return s->buffer.data();
}

void VeloxEmitInline(
        void *ctx,
        int32_t index,
        const void *payload,
        uint32_t storageSize)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->inlineCalls;
    EXPECT_EQ(storageSize, kInlineStorage);
    std::memcpy(
            s->slots[static_cast<size_t>(index)].data(), payload, storageSize);
}

void VeloxSetNullRun(void *ctx, int32_t firstIndex, int32_t numRows)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->setNullRunCalls;
    s->setNullRunRows += numRows;
    for (int32_t k = 0; k < numRows; ++k) {
        s->nulls[static_cast<size_t>(firstIndex + k)] = 1;
    }
}

void VeloxEmitInlineRun(
        void *ctx,
        int32_t firstIndex,
        const char *const *rowFields,
        uint32_t storageSize,
        int32_t numRows)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->inlineRunCalls;
    s->inlineRunRows += numRows;
    EXPECT_EQ(storageSize, kInlineStorage);
    for (int32_t k = 0; k < numRows; ++k) {
        std::memcpy(
                s->slots[static_cast<size_t>(firstIndex + k)].data(),
                rowFields[k],
                storageSize);
    }
}

void VeloxEmitOutOfLineRun(
        void *ctx,
        int32_t firstIndex,
        const char *firstDst,
        const uint32_t *sizes,
        int32_t numRows)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->outOfLineRunCalls;
    s->outOfLineRunRows += numRows;
    const char *p = firstDst;
    for (int32_t k = 0; k < numRows; ++k) {
        const uint32_t size = sizes[k];
        const uint32_t toCopy = size < 16 ? size : 16;
        std::memcpy(
                s->slots[static_cast<size_t>(firstIndex + k)].data(), p, toCopy);
        s->outOfLineOffsets[static_cast<size_t>(firstIndex + k)] =
                static_cast<int32_t>(p - s->buffer.data());
        s->outOfLineSizes[static_cast<size_t>(firstIndex + k)] = size;
        s->cursor += size;
        p += size;
    }
}

void VeloxEmitOutOfLine(
        void *ctx,
        int32_t index,
        const char *dst,
        uint32_t size)
{
    auto *s = static_cast<VeloxLikeSink *>(ctx);
    ++s->outOfLineCalls;
    const uint32_t toCopy = size < 16 ? size : 16;
    std::memcpy(s->slots[static_cast<size_t>(index)].data(), dst, toCopy);
    s->outOfLineOffsets[static_cast<size_t>(index)] =
            static_cast<int32_t>(dst - s->buffer.data());
    s->outOfLineSizes[static_cast<size_t>(index)] = size;
    s->cursor += size;
}

/* OmniOperator-like sink: offsets chain + container buffer + nulls. */
struct OffsetsSink {
    std::vector<int32_t> offsets;
    std::vector<char> buffer;
    std::vector<uint8_t> nulls;
    int32_t resultOffset = 0;
    int32_t offsetBase = 0;
    int reserveCalls = 0;
    int setNullCalls = 0;

    void Init(int32_t maxRows, int32_t resultOffsetIn, int32_t offsetBaseIn)
{
        offsets.assign(static_cast<size_t>(maxRows) + 1, 0);
        nulls.assign(static_cast<size_t>(maxRows), 0);
        resultOffset = resultOffsetIn;
        offsetBase = offsetBaseIn;
    }
};

void OffsetsSetNull(void *ctx, int32_t index)
{
    auto *s = static_cast<OffsetsSink *>(ctx);
    ++s->setNullCalls;
    s->nulls[static_cast<size_t>(index)] = 1;
    s->offsets[static_cast<size_t>(index) + 1] =
            s->offsets[static_cast<size_t>(index)];
}

char *OffsetsReserve(void *ctx, uint64_t totalBytes)
{
    auto *s = static_cast<OffsetsSink *>(ctx);
    ++s->reserveCalls;
    s->buffer.assign(
            static_cast<size_t>(s->offsetBase) + static_cast<size_t>(totalBytes), 0);
    return s->buffer.data() + s->offsetBase;
}

void OffsetsEmitOutOfLine(
        void *ctx,
        int32_t index,
        const char */*dst */,
        uint32_t size)
{
    auto *s = static_cast<OffsetsSink *>(ctx);
    s->offsets[static_cast<size_t>(index) + 1] =
            s->offsets[static_cast<size_t>(index)] + static_cast<int32_t>(size);
}

OmniSubOpExtractStringsArgs MakeArgs(
        const char *const *rows,
        const int32_t *rowNumbers,
        int32_t numRows,
        int32_t resultOffset,
        bool hasNulls,
        void *sinkCtx)
{
    OmniSubOpExtractStringsArgs args{};
    args.rows = rows;
    args.rowNumbers = rowNumbers;
    args.numRows = numRows;
    args.offset = kFieldOffset;
    args.nullByte = kNullByte;
    args.nullMask = kNullMask;
    args.hasNulls = hasNulls ? 1 : 0;
    args.resultOffset = resultOffset;
    args.accessor.ctx = nullptr;
    args.accessor.get = &MockGet;
    args.accessor.readMultiPiece = &MockReadMulti;
    args.sink.ctx = sinkCtx;
    args.sink.fillNotNull = nullptr;
    args.sink.setNull = nullptr;
    args.sink.reserve = nullptr;
    args.sink.emitInline = nullptr;
    args.sink.emitOutOfLine = nullptr;
    return args;
}

/* Builds mock rows and keeps their backing memory stable. */
class MockTable {
public:
    explicit MockTable(size_t capacity)
{
        storage_.reserve(capacity);
        rowPtrs_.reserve(capacity);
    }

    int32_t AddInline(const std::string &value, bool isNull = false)
{
        MockRow &row = NewRow(OMNI_SUBOP_STRING_INLINE, isNull);
        row.size = static_cast<uint32_t>(value.size());
        for (size_t i = 0; i < kInlineStorage; ++i) {
            row.inlinePayload[i] = static_cast<uint8_t>(i + value.size());
        }
        if (!value.empty()) {
            std::memcpy(row.inlinePayload, value.data(), value.size());
        }
        return IndexOf(row);
    }

    int32_t AddContiguous(const std::string &value, bool isNull = false)
{
        MockRow &row = NewRow(OMNI_SUBOP_STRING_CONTIGUOUS, isNull);
        row.size = static_cast<uint32_t>(value.size());
        strings_.push_back(value);
        row.data = strings_.back().data();
        return IndexOf(row);
    }

    int32_t AddMulti(
            const std::string &lo,
            const std::string &hi,
            bool isNull = false)
{
        MockRow &row = NewRow(OMNI_SUBOP_STRING_MULTI_PIECE, isNull);
        row.size = static_cast<uint32_t>(lo.size() + hi.size());
        pieces_.push_back({lo, hi});
        const auto &piece = pieces_.back();
        tokens_.push_back(MockMultiToken{
            piece.first.data(),
            static_cast<uint32_t>(piece.first.size()),
            piece.second.data(),
            static_cast<uint32_t>(piece.second.size())});
        row.data = reinterpret_cast<const char *>(&tokens_.back());
        return IndexOf(row);
    }

    int32_t AddNullPtr()
{
        rowPtrs_.push_back(nullptr);
        return static_cast<int32_t>(rowPtrs_.size()) - 1;
    }

    const char *const *Rows() const
{
        return rowPtrs_.data();
    }

    int32_t Size() const
{
        return static_cast<int32_t>(rowPtrs_.size());
    }

    const MockRow &RowAt(int32_t index) const
{
        return storage_[static_cast<size_t>(index)];
    }

private:
    MockRow &NewRow(OmniSubOpStringKind kind, bool isNull)
{
        storage_.push_back(MockRow{});
        MockRow &row = storage_.back();
        std::memset(&row, 0, sizeof(row));
        row.nullFlags = isNull ? kNullFlag : 0;
        row.kind = kind;
        rowPtrs_.push_back(reinterpret_cast<char *>(&row));
        return row;
    }

    int32_t IndexOf(const MockRow &row) const
{
        return static_cast<int32_t>(&row - storage_.data());
    }

    std::vector<MockRow> storage_;
    std::vector<char *> rowPtrs_;
    /* Deques keep element addresses stable across push_back, which the row
     * data pointers rely on. */
    std::deque<std::string> strings_;
    std::deque<std::pair<std::string, std::string>> pieces_;
    std::deque<MockMultiToken> tokens_;
};

/* ------------------------------------------------------------------ */

TEST(ExtractStringsBatch, BasicMix)
{
    MockTable table(8);
    table.AddInline("hello");
    table.AddContiguous("world!");
    table.AddMulti("foo", "bar");
    table.AddContiguous("");

    VeloxLikeSink sink;
    sink.Init(4);
    auto args = MakeArgs(table.Rows(), nullptr, 4, 0, false, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.setNull = &VeloxSetNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitInline = &VeloxEmitInline;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);

    EXPECT_EQ(result.numRows, 4);
    EXPECT_EQ(result.inlineRows, 1);
    EXPECT_EQ(result.contiguousRows, 2);
    EXPECT_EQ(result.multiPieceRows, 1);
    EXPECT_EQ(result.nullRows, 0);
    EXPECT_EQ(result.totalBytes, 12);

    EXPECT_EQ(sink.fillCalls, 1);
    EXPECT_EQ(sink.inlineCalls, 1);
    EXPECT_EQ(sink.outOfLineCalls, 3);
    EXPECT_EQ(sink.reserveCalls, 1);
    EXPECT_EQ(sink.setNullCalls, 0);
    EXPECT_EQ(sink.cursor, 12);

    /* Inline slot must equal the 16-byte row field payload. */
    const auto &row0 = table.RowAt(0);
    EXPECT_EQ(
        std::memcmp(
            sink.slots[0].data(),
            reinterpret_cast<const char *>(&row0) + kFieldOffset,
            kInlineStorage),
        0);
    EXPECT_EQ(std::memcmp(sink.slots[1].data(), "world!", 6), 0);
    EXPECT_EQ(std::memcmp(sink.slots[2].data(), "foobar", 6), 0);
    EXPECT_EQ(sink.outOfLineSizes[3], 0);

    const std::string packed(sink.buffer.data(), sink.buffer.size());
    EXPECT_EQ(packed, std::string("world!foobar"));
}

TEST(ExtractStringsBatch, WithNulls)
{
    MockTable table(8);
    table.AddContiguous("a");
    table.AddContiguous("ignored", true /* null flag */);
    table.AddNullPtr();
    table.AddInline("xyz");

    VeloxLikeSink sink;
    sink.Init(4);
    auto args = MakeArgs(table.Rows(), nullptr, 4, 0, true, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.setNull = &VeloxSetNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitInline = &VeloxEmitInline;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.nullRows, 2);
    EXPECT_EQ(result.totalBytes, 1);
    EXPECT_EQ(sink.nulls[0], 0);
    EXPECT_EQ(sink.nulls[1], 1);
    EXPECT_EQ(sink.nulls[2], 1);
    EXPECT_EQ(sink.nulls[3], 0);
    EXPECT_EQ(sink.setNullCalls, 2);
    EXPECT_EQ(std::memcmp(sink.slots[0].data(), "a", 1), 0);
}

TEST(ExtractStringsBatch, NullFlagIgnoredWithoutHasNulls)
{
    MockTable table(4);
    table.AddContiguous("kept", true /* null flag */);

    VeloxLikeSink sink;
    sink.Init(1);
    auto args = MakeArgs(table.Rows(), nullptr, 1, 0, false, &sink);
    args.sink.reserve = &VeloxReserve;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.nullRows, 0);
    EXPECT_EQ(result.contiguousRows, 1);
    EXPECT_EQ(std::memcmp(sink.slots[0].data(), "kept", 4), 0);
}

TEST(ExtractStringsBatch, RowNumbers)
{
    MockTable table(4);
    table.AddContiguous("a");
    table.AddContiguous("b");
    table.AddContiguous("c");

    const int32_t rowNumbers[] = {2, -1, 0, 2};
    VeloxLikeSink sink;
    sink.Init(4);
    auto args = MakeArgs(table.Rows(), rowNumbers, 4, 0, false, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.setNull = &VeloxSetNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.nullRows, 1);
    EXPECT_EQ(sink.nulls[1], 1);
    EXPECT_EQ(std::memcmp(sink.slots[0].data(), "c", 1), 0);
    EXPECT_EQ(std::memcmp(sink.slots[2].data(), "a", 1), 0);
    EXPECT_EQ(std::memcmp(sink.slots[3].data(), "c", 1), 0);
    const std::string packed(sink.buffer.data(), sink.buffer.size());
    EXPECT_EQ(packed, std::string("cac"));
}

TEST(ExtractStringsBatch, ResultOffset)
{
    MockTable table(4);
    table.AddContiguous("xx");
    table.AddContiguous("yyy");

    VeloxLikeSink sink;
    sink.Init(4);
    sink.nulls[0] = 1;
    sink.nulls[1] = 1;
    sink.slots[0][0] = 0xAB;

    auto args = MakeArgs(table.Rows(), nullptr, 2, 2, false, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.totalBytes, 5);
    /* Slots before resultOffset are untouched. */
    EXPECT_EQ(sink.nulls[0], 1);
    EXPECT_EQ(sink.nulls[1], 1);
    EXPECT_EQ(sink.slots[0][0], 0xAB);
    EXPECT_EQ(sink.nulls[2], 0);
    EXPECT_EQ(sink.nulls[3], 0);
    EXPECT_EQ(std::memcmp(sink.slots[2].data(), "xx", 2), 0);
    EXPECT_EQ(std::memcmp(sink.slots[3].data(), "yyy", 3), 0);
}

TEST(ExtractStringsBatch, ZeroRows)
{
    VeloxLikeSink sink;
    sink.Init(1);
    auto args = MakeArgs(nullptr, nullptr, 0, 0, false, &sink);
    args.rows = nullptr;
    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.numRows, 0);
    EXPECT_EQ(sink.fillCalls, 0);
    EXPECT_EQ(sink.reserveCalls, 0);
}

TEST(ExtractStringsBatch, AllNull)
{
    MockTable table(4);
    table.AddContiguous("n1", true);
    table.AddNullPtr();

    OffsetsSink sink;
    sink.Init(2, 0, 0);
    auto args = MakeArgs(table.Rows(), nullptr, 2, 0, true, &sink);
    args.sink.setNull = &OffsetsSetNull;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.totalBytes, 0);
    EXPECT_EQ(sink.reserveCalls, 0);
    EXPECT_EQ(sink.setNullCalls, 2);
    EXPECT_EQ(sink.offsets[0], 0);
    EXPECT_EQ(sink.offsets[1], 0);
    EXPECT_EQ(sink.offsets[2], 0);
}

TEST(ExtractStringsBatch, LargeBatchHeapMeta)
{
    constexpr int32_t kNumRows = 600;
    MockTable table(kNumRows);
    std::vector<int32_t> expected;
    for (int32_t i = 0; i < kNumRows; ++i) {
        if (i % 3 == 0) {
            table.AddInline(std::string(1, 'a' + (i % 26)));
        } else if (i % 3 == 1) {
            table.AddContiguous(std::string(static_cast<size_t>(i % 40) + 1, 'x'));
        } else {
            table.AddMulti("lo", std::string(static_cast<size_t>(i % 5), 'm'));
        }
    }

    VeloxLikeSink sink;
    sink.Init(kNumRows);
    auto args = MakeArgs(table.Rows(), nullptr, kNumRows, 0, false, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitInline = &VeloxEmitInline;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.numRows, kNumRows);
    EXPECT_EQ(result.inlineRows, 200);
    EXPECT_EQ(sink.inlineCalls, 200);
    EXPECT_EQ(sink.outOfLineCalls, 400);
    EXPECT_EQ(sink.cursor, result.totalBytes);
}

TEST(ExtractStringsBatch, OffsetsSinkOrdering)
{
    MockTable table(8);
    table.AddContiguous("aa");           /* row 0 */
    table.AddContiguous("bbb", true);    /* row 1: null flag */
    table.AddContiguous("c");            /* row 2 */
    table.AddNullPtr();                  /* row 3: nullptr */
    table.AddMulti("ll", "oo");          /* row 4 */

    OffsetsSink sink;
    sink.Init(8, 3, 100);
    /* Simulate previously written container content: offsets[3] == 100. */
    sink.offsets[3] = 100;

    auto args = MakeArgs(table.Rows(), nullptr, 5, 3, true, &sink);
    args.sink.setNull = &OffsetsSetNull;
    args.sink.reserve = &OffsetsReserve;
    args.sink.emitOutOfLine = &OffsetsEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.totalBytes, 7);
    EXPECT_EQ(sink.reserveCalls, 1);
    EXPECT_EQ(sink.setNullCalls, 2);

    EXPECT_EQ(sink.offsets[3], 100);
    EXPECT_EQ(sink.offsets[4], 102);  /* "aa" */
    EXPECT_EQ(sink.offsets[5], 102);  /* null */
    EXPECT_EQ(sink.offsets[6], 103);  /* "c" */
    EXPECT_EQ(sink.offsets[7], 103);  /* nullptr */
    EXPECT_EQ(sink.offsets[8], 107);  /* "lloo" */

    const std::string s1(
            sink.buffer.data() + sink.offsets[3],
            sink.offsets[4] - sink.offsets[3]);
    const std::string s3(
            sink.buffer.data() + sink.offsets[5],
            sink.offsets[6] - sink.offsets[5]);
    const std::string s5(
            sink.buffer.data() + sink.offsets[7],
            sink.offsets[8] - sink.offsets[7]);
    EXPECT_EQ(s1, std::string("aa"));
    EXPECT_EQ(s3, std::string("c"));
    EXPECT_EQ(s5, std::string("lloo"));
}

/* Fixed-width copy correctness across size-class boundaries (2/4/8/16/32/64
 * and neighbors), with byte patterns that expose shifts/duplications. */
TEST(ExtractStringsBatch, FixedWidthCopySizes)
{
    const int32_t kSizes[] = {
        1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 12, 13, 14, 15,
        16, 17, 20, 31, 32, 33, 47, 48, 49, 63, 64, 65, 100, 255};
    constexpr int32_t kNum =
        static_cast<int32_t>(sizeof(kSizes) / sizeof(kSizes[0]));
    MockTable table(kNum);
    std::vector<std::string> expected;
    expected.reserve(kNum);
    uint64_t expectedBytes = 0;
    for (int32_t i = 0; i < kNum; ++i) {
        std::string value(static_cast<size_t>(kSizes[i]), '\0');
        for (int32_t j = 0; j < kSizes[i]; ++j) {
            value[static_cast<size_t>(j)] =
                static_cast<char>('A' + ((kSizes[i] + j) % 26));
        }
        expectedBytes += static_cast<uint64_t>(kSizes[i]);
        expected.push_back(std::move(value));
        table.AddContiguous(expected.back());
    }

    VeloxLikeSink sink;
    sink.Init(kNum);
    auto args = MakeArgs(table.Rows(), nullptr, kNum, 0, false, &sink);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;

    OmniSubOpExtractStringsResult result{};
    EXPECT_EQ(omni_subop_extract_strings_batch(&args, &result), OMNI_SUBOP_OK);
    EXPECT_EQ(result.totalBytes, expectedBytes);
    for (int32_t i = 0; i < kNum; ++i) {
        EXPECT_EQ(
                sink.outOfLineSizes[static_cast<size_t>(i)],
                static_cast<uint32_t>(kSizes[i]));
        const char *copied =
            sink.buffer.data() + sink.outOfLineOffsets[static_cast<size_t>(i)];
        EXPECT_EQ(
                std::memcmp(
                        copied,
                        expected[static_cast<size_t>(i)].data(),
                        static_cast<size_t>(kSizes[i])),
                0);
    }
}

/* accessor.getRun() classifies runs of non-null rows in one call and
 * must produce exactly the same output as the per-row get() path, including
 * chunking across the internal run size (64). */
TEST(ExtractStringsBatch, BatchRunAccessor)
{
    constexpr int32_t kNumRows = 200;
    MockTable table(kNumRows);
    int32_t expectedNonNull = 0;
    for (int32_t i = 0; i < kNumRows; ++i) {
        if (i % 17 == 0) {
            table.AddContiguous(
                    std::string(static_cast<size_t>(i % 40) + 1, 'a'),
                    true /* null flag */);
        } else if (i % 23 == 0) {
            table.AddNullPtr();
        } else if (i % 3 == 0) {
            table.AddInline(std::string(1, 'a' + (i % 26)));
            ++expectedNonNull;
        } else if (i % 3 == 1) {
            table.AddContiguous(
                    std::string(static_cast<size_t>(i % 40) + 1, 'c'));
            ++expectedNonNull;
        } else {
            table.AddMulti("ll", std::string(static_cast<size_t>(i % 7), 'm'));
            ++expectedNonNull;
        }
    }

    /* Per-row get() reference path (getRun left NULL). */
    VeloxLikeSink sinkSingle;
    sinkSingle.Init(kNumRows);
    auto argsSingle =
            MakeArgs(table.Rows(), nullptr, kNumRows, 0, true, &sinkSingle);
    argsSingle.sink.fillNotNull = &VeloxFillNotNull;
    argsSingle.sink.setNull = &VeloxSetNull;
    argsSingle.sink.reserve = &VeloxReserve;
    argsSingle.sink.emitInline = &VeloxEmitInline;
    argsSingle.sink.emitOutOfLine = &VeloxEmitOutOfLine;
    gGetCalls = 0;
    gGetRunCalls = 0;
    gGetRunRows = 0;
    OmniSubOpExtractStringsResult resultSingle{};
    EXPECT_EQ(
            omni_subop_extract_strings_batch(&argsSingle, &resultSingle),
            OMNI_SUBOP_OK);
    EXPECT_EQ(gGetRunCalls, 0);
    EXPECT_EQ(gGetCalls, expectedNonNull);

    /* Batch run path. */
    VeloxLikeSink sinkRun;
    sinkRun.Init(kNumRows);
    auto argsRun = MakeArgs(table.Rows(), nullptr, kNumRows, 0, true, &sinkRun);
    argsRun.sink.fillNotNull = &VeloxFillNotNull;
    argsRun.sink.setNull = &VeloxSetNull;
    argsRun.sink.reserve = &VeloxReserve;
    argsRun.sink.emitInline = &VeloxEmitInline;
    argsRun.sink.emitOutOfLine = &VeloxEmitOutOfLine;
    argsRun.accessor.getRun = &MockGetRun;
    gGetCalls = 0;
    gGetRunCalls = 0;
    gGetRunRows = 0;
    OmniSubOpExtractStringsResult resultRun{};
    EXPECT_EQ(
            omni_subop_extract_strings_batch(&argsRun, &resultRun),
            OMNI_SUBOP_OK);
    EXPECT_TRUE(gGetRunCalls > 0);
    EXPECT_EQ(gGetRunRows, expectedNonNull);
    /* get() is only reached through MockGetRun's own loop; if the core had
       also called it per row, this counter would be twice the non-null count. */
    EXPECT_EQ(gGetCalls, expectedNonNull);

    EXPECT_EQ(resultRun.nullRows, resultSingle.nullRows);
    EXPECT_EQ(resultRun.totalBytes, resultSingle.totalBytes);
    EXPECT_EQ(resultRun.inlineRows, resultSingle.inlineRows);
    EXPECT_EQ(resultRun.contiguousRows, resultSingle.contiguousRows);
    EXPECT_EQ(resultRun.multiPieceRows, resultSingle.multiPieceRows);
    EXPECT_EQ(sinkRun.nulls, sinkSingle.nulls);
    EXPECT_EQ(sinkRun.slots, sinkSingle.slots);
    EXPECT_EQ(sinkRun.buffer, sinkSingle.buffer);

    /* getRun failure propagates as an accessor error. */
    argsRun.accessor.getRun = [](void *,
                                  const char *const *,
                                  const int32_t *,
                                  int32_t,
                                  int32_t,
                                  OmniSubOpStringRef *) { return OMNI_SUBOP_STRING_INVALID; };
    EXPECT_EQ(
            omni_subop_extract_strings_batch(&argsRun, &resultRun),
            OMNI_SUBOP_ERR_ACCESSOR);
}

/* sink run callbacks (setNullRun/emitInlineRun) must produce the
 * same output as the per-row callbacks while batching consecutive rows and
 * splitting runs at the internal run size (64). */
TEST(ExtractStringsBatch, SinkRunCallbacks)
{
    constexpr int32_t kNumRows = 300;
    constexpr int32_t kInlineRows = 100;
    constexpr int32_t kNullFlagRows = 50;
    constexpr int32_t kContiguousRows = 100;
    constexpr int32_t kNullPtrRows =
        kNumRows - kInlineRows - kNullFlagRows - kContiguousRows;

    MockTable table(kNumRows);
    for (int32_t i = 0; i < kInlineRows; ++i) {
        table.AddInline(std::string(1, 'a' + (i % 26)));
    }
    for (int32_t i = 0; i < kNullFlagRows; ++i) {
        table.AddContiguous(
                std::string(static_cast<size_t>(i % 10) + 1, 'n'),
                true /* null flag */);
    }
    for (int32_t i = 0; i < kContiguousRows; ++i) {
        table.AddContiguous(std::string(static_cast<size_t>(i % 40) + 1, 'c'));
    }
    for (int32_t i = 0; i < kNullPtrRows; ++i) {
        table.AddNullPtr();
    }

    /* Reference: per-row callbacks only. */
    VeloxLikeSink sinkPerRow;
    sinkPerRow.Init(kNumRows);
    auto args = MakeArgs(table.Rows(), nullptr, kNumRows, 0, true, &sinkPerRow);
    args.sink.fillNotNull = &VeloxFillNotNull;
    args.sink.setNull = &VeloxSetNull;
    args.sink.reserve = &VeloxReserve;
    args.sink.emitInline = &VeloxEmitInline;
    args.sink.emitOutOfLine = &VeloxEmitOutOfLine;
    OmniSubOpExtractStringsResult resultPerRow{};
    EXPECT_EQ(
            omni_subop_extract_strings_batch(&args, &resultPerRow),
            OMNI_SUBOP_OK);
    EXPECT_EQ(sinkPerRow.setNullCalls, kNullFlagRows + kNullPtrRows);
    EXPECT_EQ(sinkPerRow.inlineCalls, kInlineRows);

    /* Run callbacks enabled. */
    VeloxLikeSink sinkRun;
    sinkRun.Init(kNumRows);
    auto argsRun = MakeArgs(table.Rows(), nullptr, kNumRows, 0, true, &sinkRun);
    argsRun.sink.fillNotNull = &VeloxFillNotNull;
    argsRun.sink.setNull = &VeloxSetNull;
    argsRun.sink.reserve = &VeloxReserve;
    argsRun.sink.emitInline = &VeloxEmitInline;
    argsRun.sink.emitOutOfLine = &VeloxEmitOutOfLine;
    argsRun.sink.setNullRun = &VeloxSetNullRun;
    argsRun.sink.emitInlineRun = &VeloxEmitInlineRun;
    argsRun.sink.emitOutOfLineRun = &VeloxEmitOutOfLineRun;
    OmniSubOpExtractStringsResult resultRun{};
    EXPECT_EQ(
            omni_subop_extract_strings_batch(&argsRun, &resultRun),
            OMNI_SUBOP_OK);

    EXPECT_EQ(resultRun.nullRows, resultPerRow.nullRows);
    EXPECT_EQ(resultRun.totalBytes, resultPerRow.totalBytes);
    EXPECT_EQ(resultRun.inlineRows, resultPerRow.inlineRows);
    EXPECT_EQ(sinkRun.nulls, sinkPerRow.nulls);
    EXPECT_EQ(sinkRun.slots, sinkPerRow.slots);
    EXPECT_EQ(sinkRun.buffer, sinkPerRow.buffer);

    /* Per-row callbacks must not be used for the batched kinds. */
    EXPECT_EQ(sinkRun.setNullCalls, 0);
    EXPECT_EQ(sinkRun.inlineCalls, 0);
    EXPECT_EQ(sinkRun.outOfLineCalls, 0);
    EXPECT_EQ(sinkRun.setNullRunRows, kNullFlagRows + kNullPtrRows);
    EXPECT_EQ(sinkRun.inlineRunRows, kInlineRows);
    EXPECT_EQ(sinkRun.outOfLineRunRows, kContiguousRows);
    /* 100 consecutive rows split into runs of at most 64. */
    EXPECT_TRUE(sinkRun.inlineRunCalls >= 2);
    EXPECT_TRUE(sinkRun.setNullRunCalls >= 2);
    EXPECT_TRUE(sinkRun.outOfLineRunCalls >= 2);
}

TEST(ExtractStringsBatch, ErrorPaths)
{
    MockTable table(4);
    table.AddContiguous("a");
    table.AddMulti("l", "o");
    table.AddContiguous("b", true);

    OmniSubOpExtractStringsResult result{};

    /* NULL args / NULL rows / negative numRows. */
    EXPECT_EQ(
            omni_subop_extract_strings_batch(nullptr, nullptr),
            OMNI_SUBOP_ERR_INVALID_ARG);
    {
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(table.Rows(), nullptr, 1, 0, false, &sink);
        args.rows = nullptr;
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, nullptr),
                OMNI_SUBOP_ERR_INVALID_ARG);
    }
    {
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(table.Rows(), nullptr, -1, 0, false, &sink);
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, nullptr),
                OMNI_SUBOP_ERR_INVALID_ARG);
    }

    /* Inline without emitInline. */
    {
        MockTable t(2);
        t.AddInline("abc");
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_SINK_UNSUPPORTED);
    }

    /* Multi-piece without readMultiPiece. */
    {
        MockTable t(2);
        t.AddMulti("ab", "cd");
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        args.accessor.readMultiPiece = nullptr;
        args.sink.reserve = &VeloxReserve;
        args.sink.emitOutOfLine = &VeloxEmitOutOfLine;
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_SINK_UNSUPPORTED);
    }

    /* Null rows without setNull. */
    {
        MockTable t(2);
        t.AddNullPtr();
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_SINK_UNSUPPORTED);
    }

    /* Out-of-line bytes without reserve. */
    {
        MockTable t(2);
        t.AddContiguous("abc");
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        args.sink.emitOutOfLine = &VeloxEmitOutOfLine;
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_SINK_UNSUPPORTED);
    }

    /* readMultiPiece failure propagates. */
    {
        MockTable t(2);
        t.AddMulti("ab", "cd");
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        args.sink.reserve = &VeloxReserve;
        args.sink.emitOutOfLine = &VeloxEmitOutOfLine;
        args.accessor.readMultiPiece = [](void *, const OmniSubOpStringRef *, char *) {
            return -1;
        };
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_READ_FAILED);
    }

    /* Unknown accessor kind. */
    {
        MockTable t(2);
        t.AddContiguous("abc");
        VeloxLikeSink sink;
        sink.Init(1);
        auto args = MakeArgs(t.Rows(), nullptr, 1, 0, false, &sink);
        args.accessor.get = [](void *, const char *, int32_t, OmniSubOpStringRef *) {
            return OMNI_SUBOP_STRING_INVALID;
        };
        EXPECT_EQ(
                omni_subop_extract_strings_batch(&args, &result),
                OMNI_SUBOP_ERR_ACCESSOR);
    }
}

} // namespace
