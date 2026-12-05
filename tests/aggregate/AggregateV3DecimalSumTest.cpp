#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

using namespace aggregate_v3_test;

constexpr int32_t kSumOffset = 0;
constexpr int32_t kOverflowOffset = 16;
constexpr int32_t kFlagsOffset = 24;

struct DecimalCells {
    alignas(16) unsigned char bytes[4][64]{};
    char* bases[4]{};

    DecimalCells() {
        for (int index = 0; index < 4; ++index) {
            bases[index] = reinterpret_cast<char*>(bytes[index]);
        }
    }

    void flags_empty(int32_t group) { bytes[group][kFlagsOffset] = 1; }
    void flags_normal(int32_t group) { bytes[group][kFlagsOffset] = 0; }
    void flags_invalid(int32_t group) { bytes[group][kFlagsOffset] = 2; }
    void enum_empty(int32_t group) {
        const int32_t value = 0;
        std::memcpy(bytes[group] + kFlagsOffset, &value, sizeof(value));
    }
    void enum_normal(int32_t group) {
        const int32_t value = 1;
        std::memcpy(bytes[group] + kFlagsOffset, &value, sizeof(value));
    }
    void enum_invalid(int32_t group) {
        const int32_t value = 2;
        std::memcpy(bytes[group] + kFlagsOffset, &value, sizeof(value));
    }
    void overflow(int32_t group, int64_t value) {
        store_i64(bases[group], kOverflowOffset, value);
    }
    int64_t overflow(int32_t group) const {
        return load_i64(bases[group], kOverflowOffset);
    }
};

OmniSubOpDecimalSumI64Batch make_i64_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpDecimalI64Column& values,
    const OmniSubOpNullMask& nulls,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char** bases,
    const OmniSubOpDecimalStateLayout& layout) {
    OmniSubOpDecimalSumI64Batch batch{};
    batch.rows = rows;
    batch.values = values;
    batch.nulls = nulls;
    batch.state_mapping = mapping;
    batch.single_base = single_base;
    batch.group_bases = bases;
    batch.state_layout = layout;
    return batch;
}

OmniSubOpDecimalSumI128Batch make_i128_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpDecimalI128Column& values,
    const OmniSubOpNullMask& nulls,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char** bases,
    const OmniSubOpDecimalStateLayout& layout) {
    OmniSubOpDecimalSumI128Batch batch{};
    batch.rows = rows;
    batch.values = values;
    batch.nulls = nulls;
    batch.state_mapping = mapping;
    batch.single_base = single_base;
    batch.group_bases = bases;
    batch.state_layout = layout;
    return batch;
}

struct DecimalSequenceResult {
    OmniSubOpDecimalValueI128 sum{};
    int64_t overflow = 0;
    uint8_t flags = 0;
    OmniSubOpDecimalValueI128 partial_sum{};
    int64_t partial_overflow = 0;
    uint8_t partial_null = 0;
    uint8_t partial_empty = 0;
    uint8_t partial_invalid = 0;
    OmniSubOpDecimalValueI128 final_sum{};
    uint8_t final_null = 0;
};

DecimalSequenceResult run_i128_sequence(
    const OmniSubOpDecimalValueI128* values,
    int32_t count,
    OmniSubOpStateMapping mapping,
    OmniSubOpDecimalOverflowPolicy policy,
    uint8_t precision) {
    constexpr int32_t kMaxRows = 8;
    DecimalCells cells;
    cells.flags_empty(0);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    char* group_bases[kMaxRows]{};
    for (int32_t index = 0; index < count; ++index) {
        group_bases[index] = cells.bases[0];
    }
    auto batch = make_i128_batch(
        rows_all(0, count), decimal_i128_flat(values, count), null_none(),
        mapping, mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr,
        mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr, layout);
    const auto raw_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, policy, OMNI_SUBOP_PHASE_RAW_UPDATE,
        precision, 0, 0);
    CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                 &raw_plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);

    DecimalSequenceResult result;
    result.sum = load_i128(cells.bases[0], layout);
    result.overflow = cells.overflow(0);
    result.flags = cells.bytes[0][kFlagsOffset];

    OmniSubOpDecimalSumPartialExtractBatch partial{};
    partial.num_groups = 1;
    partial.group_bases = cells.bases;
    partial.state_layout = layout;
    partial.output.sums = &result.partial_sum;
    partial.output.overflow = &result.partial_overflow;
    partial.output.null_flags = &result.partial_null;
    partial.output.empty_flags = &result.partial_empty;
    partial.output.invalid_flags = &result.partial_invalid;
    const auto extract_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, policy, OMNI_SUBOP_PHASE_EXTRACT,
        precision, 0, 0);
    CHECK_EQ(omni_subop_decimal_sum_partial_extract_v3(
                 &extract_plan, &partial), OMNI_SUBOP_AGG_OK);

    OmniSubOpDecimalSumExtractBatch final{};
    final.num_groups = 1;
    final.group_bases = cells.bases;
    final.state_layout = layout;
    final.output.values = &result.final_sum;
    final.output.null_flags = &result.final_null;
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(
                 &extract_plan, &final), OMNI_SUBOP_AGG_OK);
    return result;
}

DecimalSequenceResult run_i64_sequence(
    const int64_t* values,
    int32_t count,
    OmniSubOpStateMapping mapping,
    OmniSubOpDecimalOverflowPolicy policy,
    uint8_t precision) {
    constexpr int32_t kMaxRows = 8;
    DecimalCells cells;
    cells.flags_empty(0);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    char* group_bases[kMaxRows]{};
    for (int32_t index = 0; index < count; ++index) {
        group_bases[index] = cells.bases[0];
    }
    auto batch = make_i64_batch(
        rows_all(0, count), decimal_i64_flat(values, count), null_none(),
        mapping, mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr,
        mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr, layout);
    const auto raw_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, policy, OMNI_SUBOP_PHASE_RAW_UPDATE,
        precision, 0, 0);
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                 &raw_plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);

    DecimalSequenceResult result;
    result.sum = dec(load_i64(cells.bases[0], kSumOffset));
    result.overflow = cells.overflow(0);
    result.flags = cells.bytes[0][kFlagsOffset];

    OmniSubOpDecimalSumPartialExtractBatch partial{};
    partial.num_groups = 1;
    partial.group_bases = cells.bases;
    partial.state_layout = layout;
    partial.output.sums = &result.partial_sum;
    partial.output.overflow = &result.partial_overflow;
    partial.output.null_flags = &result.partial_null;
    partial.output.empty_flags = &result.partial_empty;
    partial.output.invalid_flags = &result.partial_invalid;
    const auto extract_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, policy, OMNI_SUBOP_PHASE_EXTRACT,
        precision, 0, 0);
    CHECK_EQ(omni_subop_decimal_sum_partial_extract_v3(
                 &extract_plan, &partial), OMNI_SUBOP_AGG_OK);

    OmniSubOpDecimalSumExtractBatch final{};
    final.num_groups = 1;
    final.group_bases = cells.bases;
    final.state_layout = layout;
    final.output.values = &result.final_sum;
    final.output.null_flags = &result.final_null;
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(
                 &extract_plan, &final), OMNI_SUBOP_AGG_OK);
    return result;
}

OmniSubOpDecimalValueI128 extract_final_value(
    DecimalCells& cells,
    const OmniSubOpDecimalStateLayout& layout,
    OmniSubOpDecimalSumKind kind,
    OmniSubOpDecimalOverflowPolicy policy,
    uint8_t precision,
    uint8_t* is_null) {
    OmniSubOpDecimalValueI128 output{};
    OmniSubOpDecimalSumExtractBatch extract{};
    extract.num_groups = 1;
    extract.group_bases = cells.bases;
    extract.state_layout = layout;
    extract.output.values = &output;
    extract.output.null_flags = is_null;
    const auto plan = decimal_plan(
        kind, policy, OMNI_SUBOP_PHASE_EXTRACT, precision, 0, 0);
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(&plan, &extract),
             OMNI_SUBOP_AGG_OK);
    return output;
}

void test_raw_i64_to_i64_grouped_metrics() {
    DecimalCells cells;
    cells.flags_empty(0);
    cells.flags_normal(1);
    store_i64(cells.bases[1], kSumOffset, 100);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    int64_t values[8] = {0, 0, 5, 7, -2, 3, 9, 0};
    uint64_t selected[1]{};
    set_bit(selected, 1);
    set_bit(selected, 2);
    set_bit(selected, 3);
    set_bit(selected, 4);
    char* bases[5]{nullptr, cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[1]};
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 3);
    auto batch = make_i64_batch(
        rows_bitset(1, 5, selected, 1),
        decimal_i64_flat(values, 8),
        null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID),
        OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, layout);
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i64(cells.bases[0], kSumOffset), 5);
    CHECK_EQ(load_i64(cells.bases[1], kSumOffset), 110);
    CHECK_EQ(cells.overflow(0), 0);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 3u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);
}

void test_raw_i128_low_high_and_explicit_offsets() {
    {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WORD_LOW_HIGH);
        OmniSubOpDecimalValueI128 values[2] = {dec(10), dec(20)};
        char* bases[2]{cells.bases[0], cells.bases[0]};
        auto batch = make_i128_batch(
            rows_all(0, 2), decimal_i128_flat(values, 2), null_none(),
            OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        const OmniSubOpDecimalValueI128 result =
            load_i128(cells.bases[0], layout);
        CHECK_EQ(result.high, 0);
        CHECK_EQ(result.low, 30u);
    }
    {
        DecimalCells cells;
        cells.flags_empty(0);
        auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        layout.explicit_word_offsets = 1;
        layout.low_offset = 8;
        layout.high_offset = 0;
        OmniSubOpDecimalValueI128 value = dec_raw(3, 4);
        char* bases[1]{cells.bases[0]};
        auto batch = make_i128_batch(
            rows_all(0, 1), decimal_i128_flat(&value, 1), null_none(),
            OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        const OmniSubOpDecimalValueI128 result =
            load_i128(cells.bases[0], layout);
        CHECK_EQ(result.high, 3);
        CHECK_EQ(result.low, 4u);
    }
}

void test_raw_layouts_nulls_byte_selection_and_enum_state() {
    DecimalCells cells;
    cells.enum_empty(0);
    auto layout = decimal_enum_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    int64_t dict_values[3] = {5, 8, 11};
    int32_t dictionary[5] = {0, 1, 2, 0, 1};
    uint8_t selection[5] = {1, 0, 1, 1, 0};
    char* bases[5]{cells.bases[0], cells.bases[0], cells.bases[0],
                   cells.bases[1], cells.bases[1]};
    OmniSubOpDecimalI64Column values{};
    values.layout = OMNI_SUBOP_VALUE_DICTIONARY;
    values.values = dict_values;
    values.value_count = 3;
    values.dictionary = dictionary;
    values.dictionary_count = 5;
    uint64_t null_bits[1]{};
    set_bit(null_bits, 2);
    int32_t null_dict[5] = {0, 1, 2, 3, 4};
    auto batch = make_i64_batch(
        rows_bytes(0, 5, selection), values,
        null_dictionary(null_bits, 8, null_dict, 5),
        OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, layout);
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i64(cells.bases[0], kSumOffset), 5);
    CHECK_EQ(load_i64(cells.bases[1], kSumOffset), 5);
    CHECK_EQ(metrics.selected_rows, 3u);
    CHECK_EQ(metrics.contributing_rows, 2u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);

    DecimalCells constant_cells;
    constant_cells.flags_empty(0);
    const int64_t constant = 4;
    char* constant_bases[2]{constant_cells.bases[0], constant_cells.bases[0]};
    const auto constant_layout =
        decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    auto constant_batch = make_i64_batch(
        rows_all(0, 2), OmniSubOpDecimalI64Column{
            OMNI_SUBOP_VALUE_CONSTANT, &constant, 1, nullptr, 0, 0},
        null_constant(true), OMNI_SUBOP_STATE_GROUP_BASES, nullptr,
        constant_bases, constant_layout);
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                 &plan, &constant_batch, nullptr), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i64(constant_cells.bases[0], kSumOffset), 0);
    CHECK_EQ(constant_cells.bytes[0][kFlagsOffset], 1);
}

void test_single_and_all_four_type_combinations() {
    {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
        int64_t values[3] = {2, 3, -1};
        auto batch = make_i64_batch(
            rows_all(0, 3), decimal_i64_flat(values, 3), null_none(),
            OMNI_SUBOP_STATE_SINGLE, cells.bases[0], nullptr, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE, 38, 2, 2,
            OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(&plan, &batch, &metrics),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i64(cells.bases[0], kSumOffset), 4);
        CHECK_EQ(metrics.contributing_rows, 3u);
    }
    {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        int64_t values[2] = {7, 8};
        auto batch = make_i64_batch(
            rows_all(0, 2), decimal_i64_flat(values, 2), null_none(),
            OMNI_SUBOP_STATE_SINGLE, cells.bases[0], nullptr, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        const auto result = load_i128(cells.bases[0], layout);
        CHECK_EQ(result.high, 0);
        CHECK_EQ(result.low, 15u);
    }
    {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
        OmniSubOpDecimalValueI128 values[2] = {dec(9), dec(-4)};
        auto batch = make_i128_batch(
            rows_all(0, 2), decimal_i128_flat(values, 2), null_none(),
            OMNI_SUBOP_STATE_SINGLE, cells.bases[0], nullptr, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i64(cells.bases[0], kSumOffset), 5);
    }
    {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        OmniSubOpDecimalValueI128 values[2] = {dec(9), dec(-4)};
        auto batch = make_i128_batch(
            rows_all(0, 2), decimal_i128_flat(values, 2), null_none(),
            OMNI_SUBOP_STATE_SINGLE, cells.bases[0], nullptr, layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        const auto result = load_i128(cells.bases[0], layout);
        CHECK_EQ(result.low, 5u);
    }
}

void test_overflow_adjust_and_strict() {
    // DECIMAL(38,0) fixtures: 10^38 - 1 and 9e37.
    constexpr int64_t kMaxDecimal38High = 0x4b3b4ca85a86c47aLL;
    constexpr uint64_t kMaxDecimal38Low = 0x098a223fffffffffULL;
    constexpr int64_t kOverflowOperandHigh = 0x43b55e9784ac7da1LL;
    constexpr uint64_t kOverflowOperandLow = 0x0895eba000000000ULL;
    constexpr int64_t kWrappedNonRecoverableHigh = 0x076abd2f0958fb42LL;
    constexpr uint64_t kWrappedNonRecoverableLow = 0x112bd74000000001ULL;
    constexpr uint64_t kWrappedNonRecoverableBeforeOneLow = 0x112bd74000000000ULL;
    const OmniSubOpDecimalValueI128 max38 =
        dec_raw(kMaxDecimal38High, kMaxDecimal38Low);
    const OmniSubOpDecimalValueI128 negative_max38 =
        dec_raw(-0x4b3b4ca85a86c47bLL, 0xf675ddc000000001ULL);
    const OmniSubOpDecimalValueI128 overflow_operand =
        dec_raw(kOverflowOperandHigh, kOverflowOperandLow);
    const OmniSubOpDecimalValueI128 nonrecoverable[3] = {
        overflow_operand, overflow_operand, dec(1)};
    const OmniSubOpDecimalValueI128 recoverable[3] = {
        max38, max38, negative_max38};
    const OmniSubOpDecimalValueI128 negative_recoverable[3] = {
        negative_max38, negative_max38, max38};

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        const auto wrapped = run_i128_sequence(
            nonrecoverable, 3, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38);
        CHECK_EQ(wrapped.sum.high, kWrappedNonRecoverableHigh);
        CHECK_EQ(wrapped.sum.low, kWrappedNonRecoverableLow);
        CHECK_EQ(wrapped.overflow, 1);
        CHECK_EQ(wrapped.flags, 0);
        CHECK_EQ(wrapped.partial_sum.high, kWrappedNonRecoverableHigh);
        CHECK_EQ(wrapped.partial_sum.low, kWrappedNonRecoverableLow);
        CHECK_EQ(wrapped.partial_overflow, 1);
        CHECK_EQ(wrapped.partial_null, 0);
        CHECK_EQ(wrapped.partial_empty, 0);
        CHECK_EQ(wrapped.partial_invalid, 0);
        CHECK_EQ(wrapped.final_null, 1);
        CHECK_EQ(wrapped.final_sum.high, 0);
        CHECK_EQ(wrapped.final_sum.low, 0u);

        const auto cancelled = run_i128_sequence(
            recoverable, 3, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38);
        CHECK_EQ(cancelled.overflow, 1);
        CHECK_EQ(cancelled.partial_invalid, 0);
        CHECK_EQ(cancelled.final_null, 0);
        CHECK_EQ(cancelled.final_sum.high, kMaxDecimal38High);
        CHECK_EQ(cancelled.final_sum.low, kMaxDecimal38Low);

        const auto negative_cancelled = run_i128_sequence(
            negative_recoverable, 3, mapping,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38);
        CHECK_EQ(negative_cancelled.overflow, -1);
        CHECK_EQ(negative_cancelled.partial_invalid, 0);
        CHECK_EQ(negative_cancelled.final_null, 0);
        CHECK_EQ(negative_cancelled.final_sum.high, negative_max38.high);
        CHECK_EQ(negative_cancelled.final_sum.low, negative_max38.low);

        const auto strict = run_i128_sequence(
            nonrecoverable, 3, mapping, OMNI_SUBOP_DECIMAL_STRICT_NULL, 38);
        CHECK_EQ(strict.sum.high, kWrappedNonRecoverableHigh);
        CHECK_EQ(strict.sum.low, kWrappedNonRecoverableBeforeOneLow);
        CHECK_EQ(strict.overflow, 1);
        CHECK_EQ(strict.flags, 2);
        CHECK_EQ(strict.partial_sum.high, kWrappedNonRecoverableHigh);
        CHECK_EQ(strict.partial_sum.low, kWrappedNonRecoverableBeforeOneLow);
        CHECK_EQ(strict.partial_overflow, 1);
        CHECK_EQ(strict.partial_null, 1);
        CHECK_EQ(strict.partial_invalid, 1);
        CHECK_EQ(strict.final_null, 1);
    }
}

void test_aos_merge() {
    DecimalCells cells;
    cells.flags_empty(0);
    cells.flags_normal(1);
    store_i128(cells.bases[1],
               decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128), dec(10));
    cells.overflow(1, 1);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    OmniSubOpDecimalPartial partials[5] = {
        partial_normal(dec(5)), partial_empty(),
        partial_normal(dec(7)), partial_invalid(), partial_normal(dec(-2))};
    char* bases[5]{cells.bases[0], cells.bases[0], cells.bases[1],
                   cells.bases[1], cells.bases[0]};
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 4);
    OmniSubOpDecimalSumMergeBatch batch{};
    batch.rows = rows_all(0, 5);
    batch.partials = decimal_partial_flat(partials, 5);
    batch.nulls = null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID);
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = bases;
    batch.state_layout = layout;
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_decimal_sum_merge_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i128(cells.bases[0], layout).low, 5u);
    CHECK_EQ(cells.overflow(0), 0);
    CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
    CHECK_EQ(cells.bytes[1][kFlagsOffset], 2);
    CHECK_EQ(metrics.selected_rows, 5u);
    CHECK_EQ(metrics.contributing_rows, 4u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);
}

void test_soa_merge_and_partial_extraction() {
    DecimalCells cells;
    cells.flags_empty(0);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    OmniSubOpDecimalValueI128 sums[4] = {
        dec(5), dec(99), dec(7), dec(11)};
    uint8_t empty_flags[4] = {0, 1, 0, 0};
    uint8_t invalid_flags[4] = {0, 0, 1, 0};
    int64_t overflow_values[4] = {1, 0, 0, -1};
    uint64_t sum_nulls_bits[1]{};
    set_bit(sum_nulls_bits, 3);
    char* bases[4]{cells.bases[0], cells.bases[0], cells.bases[1],
                   cells.bases[1]};
    uint8_t selection[4] = {1, 1, 1, 1};
    OmniSubOpDecimalSumSoAMergeBatch batch{};
    batch.rows = rows_bytes(0, 4, selection);
    batch.nulls = null_none();
    batch.sums = decimal_i128_flat(sums, 4);
    batch.sum_nulls = null_row(sum_nulls_bits, 8);
    batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.empty_flags.values = empty_flags;
    batch.empty_flags.value_count = 4;
    batch.empty_nulls = null_none();
    batch.empty_value_row_offset = 0;
    batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.invalid_flags.values = invalid_flags;
    batch.invalid_flags.value_count = 4;
    batch.invalid_nulls = null_none();
    batch.invalid_value_row_offset = 0;
    batch.overflows.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.overflows.values = overflow_values;
    batch.overflows.value_count = 4;
    batch.overflow_nulls = null_none();
    batch.overflow_value_row_offset = 0;
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = bases;
    batch.state_layout = layout;
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i128(cells.bases[0], layout).low, 5u);
    CHECK_EQ(cells.overflow(0), 1);
    CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
    CHECK_EQ(cells.bytes[1][kFlagsOffset], 2);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 4u);

    cells.flags_empty(2);
    OmniSubOpDecimalSumPartialExtractBatch partial{};
    OmniSubOpDecimalPartialOutput output{};
    OmniSubOpDecimalValueI128 output_sums[3]{};
    int64_t output_overflow[3]{};
    uint8_t output_null[3]{};
    uint8_t output_empty[3]{};
    uint8_t output_invalid[3]{};
    output.sums = output_sums;
    output.overflow = output_overflow;
    output.null_flags = output_null;
    output.empty_flags = output_empty;
    output.invalid_flags = output_invalid;
    char* three_bases[3]{cells.bases[0], cells.bases[1], cells.bases[2]};
    partial.num_groups = 3;
    partial.group_bases = three_bases;
    partial.state_layout = layout;
    partial.output = output;
    const auto extract_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_decimal_sum_partial_extract_v3(
                 &extract_plan, &partial), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(output_null[0], 0);
    CHECK_EQ(output_empty[0], 0);
    CHECK_EQ(output_invalid[0], 0);
    CHECK_EQ(output_overflow[0], 1);
    CHECK_EQ(output_sums[0].low, 5u);
    CHECK_EQ(output_null[1], 1);
    CHECK_EQ(output_empty[1], 0);
    CHECK_EQ(output_invalid[1], 1);
    CHECK_EQ(output_null[2], 1);
    CHECK_EQ(output_empty[2], 1);
    CHECK_EQ(output_invalid[2], 0);
}

void test_merge_overflow_representation() {
    constexpr int64_t kMaxDecimal38High = 0x4b3b4ca85a86c47aLL;
    constexpr uint64_t kMaxDecimal38Low = 0x098a223fffffffffULL;
    constexpr int64_t kRecoverableRawHigh = -0x34c4b357a5793b86LL;
    const OmniSubOpDecimalValueI128 max38 =
        dec_raw(kMaxDecimal38High, kMaxDecimal38Low);
    const OmniSubOpDecimalValueI128 negative_max38 =
        dec_raw(-0x4b3b4ca85a86c47bLL, 0xf675ddc000000001ULL);

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        char* group_bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
        OmniSubOpDecimalPartial partials[3] = {
            partial_normal(max38), partial_normal(max38),
            partial_normal(negative_max38)};
        OmniSubOpDecimalSumMergeBatch batch{};
        batch.rows = rows_all(0, 3);
        batch.partials = decimal_partial_flat(partials, 3);
        batch.nulls = null_none();
        batch.state_mapping = mapping;
        batch.single_base =
            mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr;
        batch.group_bases =
            mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE, 38, 0, 0);
        CHECK_EQ(omni_subop_decimal_sum_merge_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_OK);
        // Assert the raw merged partial, not only the recovered final value.
        const auto raw = load_i128(cells.bases[0], layout);
        CHECK_EQ(raw.high, kRecoverableRawHigh);
        CHECK_EQ(raw.low, kMaxDecimal38Low);
        CHECK_EQ(cells.overflow(0), 1);
        CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
        uint8_t is_null = 1;
        const auto output = extract_final_value(
            cells, layout, OMNI_SUBOP_DECIMAL_SUM_I128,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, &is_null);
        CHECK_EQ(is_null, 0);
        CHECK_EQ(output.high, kMaxDecimal38High);
        CHECK_EQ(output.low, kMaxDecimal38Low);
    }

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        char* group_bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
        OmniSubOpDecimalValueI128 sums[3] = {
            max38, max38, negative_max38};
        uint8_t empty_flags[3]{};
        uint8_t invalid_flags[3]{};
        int64_t overflow_flags[3]{};
        OmniSubOpDecimalSumSoAMergeBatch batch{};
        batch.rows = rows_all(0, 3);
        batch.nulls = null_none();
        batch.sums = decimal_i128_flat(sums, 3);
        batch.sum_nulls = null_none();
        batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.empty_flags.values = empty_flags;
        batch.empty_flags.value_count = 3;
        batch.empty_nulls = null_none();
        batch.empty_value_row_offset = 0;
        batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.invalid_flags.values = invalid_flags;
        batch.invalid_flags.value_count = 3;
        batch.invalid_nulls = null_none();
        batch.invalid_value_row_offset = 0;
        batch.overflows.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.overflows.values = overflow_flags;
        batch.overflows.value_count = 3;
        batch.overflow_nulls = null_none();
        batch.overflow_value_row_offset = 0;
        batch.state_mapping = mapping;
        batch.single_base =
            mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr;
        batch.group_bases =
            mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE, 38, 0, 0);
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_OK);
        const auto raw = load_i128(cells.bases[0], layout);
        CHECK_EQ(raw.high, kRecoverableRawHigh);
        CHECK_EQ(raw.low, kMaxDecimal38Low);
        CHECK_EQ(cells.overflow(0), 1);
        CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
        uint8_t is_null = 1;
        const auto output = extract_final_value(
            cells, layout, OMNI_SUBOP_DECIMAL_SUM_I128,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, &is_null);
        CHECK_EQ(is_null, 0);
        CHECK_EQ(output.high, kMaxDecimal38High);
        CHECK_EQ(output.low, kMaxDecimal38Low);
    }

    constexpr int64_t kMaxI64 = std::numeric_limits<int64_t>::max();
    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
        char* group_bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
        OmniSubOpDecimalPartial partials[3] = {
            partial_normal(dec(kMaxI64)), partial_normal(dec(1)),
            partial_normal(dec(-kMaxI64))};
        OmniSubOpDecimalSumMergeBatch batch{};
        batch.rows = rows_all(0, 3);
        batch.partials = decimal_partial_flat(partials, 3);
        batch.nulls = null_none();
        batch.state_mapping = mapping;
        batch.single_base =
            mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr;
        batch.group_bases =
            mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE, 19, 0, 0);
        CHECK_EQ(omni_subop_decimal_sum_merge_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i64(cells.bases[0], kSumOffset), -kMaxI64);
        CHECK_EQ(cells.overflow(0), 1);
        CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
        uint8_t is_null = 1;
        const auto output = extract_final_value(
            cells, layout, OMNI_SUBOP_DECIMAL_SUM_I64,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19, &is_null);
        CHECK_EQ(is_null, 0);
        CHECK_EQ(output.high, 0);
        CHECK_EQ(output.low, 1u);
    }

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        DecimalCells cells;
        cells.flags_empty(0);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
        char* group_bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
        OmniSubOpDecimalValueI128 sums[3] = {
            dec(kMaxI64), dec(1), dec(-kMaxI64)};
        uint8_t empty_flags[3]{};
        uint8_t invalid_flags[3]{};
        int64_t overflow_flags[3]{};
        OmniSubOpDecimalSumSoAMergeBatch batch{};
        batch.rows = rows_all(0, 3);
        batch.nulls = null_none();
        batch.sums = decimal_i128_flat(sums, 3);
        batch.sum_nulls = null_none();
        batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.empty_flags.values = empty_flags;
        batch.empty_flags.value_count = 3;
        batch.empty_nulls = null_none();
        batch.empty_value_row_offset = 0;
        batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.invalid_flags.values = invalid_flags;
        batch.invalid_flags.value_count = 3;
        batch.invalid_nulls = null_none();
        batch.invalid_value_row_offset = 0;
        batch.overflows.layout = OMNI_SUBOP_VALUE_FLAT;
        batch.overflows.values = overflow_flags;
        batch.overflows.value_count = 3;
        batch.overflow_nulls = null_none();
        batch.overflow_value_row_offset = 0;
        batch.state_mapping = mapping;
        batch.single_base =
            mapping == OMNI_SUBOP_STATE_SINGLE ? cells.bases[0] : nullptr;
        batch.group_bases =
            mapping == OMNI_SUBOP_STATE_GROUP_BASES ? group_bases : nullptr;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE, 19, 0, 0);
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i64(cells.bases[0], kSumOffset), -kMaxI64);
        CHECK_EQ(cells.overflow(0), 1);
        CHECK_EQ(cells.bytes[0][kFlagsOffset], 0);
        uint8_t is_null = 1;
        const auto output = extract_final_value(
            cells, layout, OMNI_SUBOP_DECIMAL_SUM_I64,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19, &is_null);
        CHECK_EQ(is_null, 0);
        CHECK_EQ(output.high, 0);
        CHECK_EQ(output.low, 1u);
    }
}

void test_precision_and_empty_extraction() {
    DecimalCells cells;
    cells.flags_empty(0);
    cells.flags_normal(1);
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    store_i128(cells.bases[1], layout, dec_raw(0, 1000000000000000000ULL));
    cells.overflow(1, 0);
    char* bases[2]{cells.bases[0], cells.bases[1]};
    OmniSubOpDecimalValueI128 output[2]{};
    uint8_t nulls[2]{};
    OmniSubOpDecimalSumExtractBatch extract{};
    extract.num_groups = 2;
    extract.group_bases = bases;
    extract.state_layout = layout;
    extract.output.values = output;
    extract.output.null_flags = nulls;
    auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_EXTRACT, 18);
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(&plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(nulls[0], 1);
    CHECK_EQ(nulls[1], 1);

    plan.result_precision = 19;
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(&plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(nulls[1], 0);
    CHECK_EQ(output[1].low, 1000000000000000000ULL);

}


void test_i64_accumulator_overflow_and_soa_children() {
    // DECIMAL(19,0) fixture: 5e18 + 5e18 + 1 is not representable.
    constexpr int64_t kFiveE18 = 5000000000000000000LL;
    constexpr int64_t kWrappedNonRecoverable = 776627963145224193LL;
    constexpr int64_t kWrappedNonRecoverableBeforeOne = 776627963145224192LL;
    const int64_t nonrecoverable[3] = {kFiveE18, kFiveE18, 1};
    const int64_t recoverable[3] = {
        std::numeric_limits<int64_t>::max(), 1,
        -std::numeric_limits<int64_t>::max()};
    const int64_t negative_recoverable[3] = {
        -std::numeric_limits<int64_t>::max(),
        -std::numeric_limits<int64_t>::max(),
        std::numeric_limits<int64_t>::max()};

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        const auto wrapped = run_i64_sequence(
            nonrecoverable, 3, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(wrapped.sum.high, 0);
        CHECK_EQ(wrapped.sum.low,
                 static_cast<uint64_t>(kWrappedNonRecoverable));
        CHECK_EQ(wrapped.overflow, 1);
        CHECK_EQ(wrapped.flags, 0);
        CHECK_EQ(wrapped.partial_sum.high, 0);
        CHECK_EQ(wrapped.partial_sum.low,
                 static_cast<uint64_t>(kWrappedNonRecoverable));
        CHECK_EQ(wrapped.partial_overflow, 1);
        CHECK_EQ(wrapped.partial_null, 0);
        CHECK_EQ(wrapped.partial_empty, 0);
        CHECK_EQ(wrapped.partial_invalid, 0);
        CHECK_EQ(wrapped.final_null, 1);
        CHECK_EQ(wrapped.final_sum.high, 0);
        CHECK_EQ(wrapped.final_sum.low, 0u);

        const auto cancelled = run_i64_sequence(
            recoverable, 3, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(cancelled.overflow, 1);
        CHECK_EQ(cancelled.partial_invalid, 0);
        CHECK_EQ(cancelled.final_null, 0);
        CHECK_EQ(cancelled.final_sum.high, 0);
        CHECK_EQ(cancelled.final_sum.low, 1u);

        const auto negative_cancelled = run_i64_sequence(
            negative_recoverable, 3, mapping,
            OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(negative_cancelled.overflow, -1);
        CHECK_EQ(negative_cancelled.partial_invalid, 0);
        CHECK_EQ(negative_cancelled.final_null, 0);
        CHECK_EQ(negative_cancelled.final_sum.high, -1);
        CHECK_EQ(negative_cancelled.final_sum.low,
                 static_cast<uint64_t>(
                     -std::numeric_limits<int64_t>::max()));

        const auto strict = run_i64_sequence(
            nonrecoverable, 3, mapping, OMNI_SUBOP_DECIMAL_STRICT_NULL, 19);
        CHECK_EQ(strict.sum.high, 0);
        CHECK_EQ(strict.sum.low,
                 static_cast<uint64_t>(kWrappedNonRecoverableBeforeOne));
        CHECK_EQ(strict.overflow, 1);
        CHECK_EQ(strict.flags, 2);
        CHECK_EQ(strict.partial_sum.high, 0);
        CHECK_EQ(strict.partial_sum.low,
                 static_cast<uint64_t>(kWrappedNonRecoverableBeforeOne));
        CHECK_EQ(strict.partial_overflow, 1);
        CHECK_EQ(strict.partial_null, 1);
        CHECK_EQ(strict.partial_invalid, 1);
        CHECK_EQ(strict.final_null, 1);
    }

    {
        DecimalCells cells;
        cells.flags_empty(0);
        cells.flags_empty(1);
        const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        OmniSubOpDecimalValueI128 sum_values[2] = {dec(10), dec(20)};
        int32_t sum_dictionary[5] = {0, 1, 1, 0, 1};
        uint8_t empty_values[2] = {0, 1};
        int32_t empty_dictionary[5] = {0, 1, 0, 1, 0};
        uint8_t invalid_constant = 0;
        int64_t overflow_constant = 0;
        uint8_t selection[5] = {1, 1, 1, 0, 1};
        char* bases[5]{cells.bases[0], cells.bases[0], cells.bases[1],
                       cells.bases[0], cells.bases[1]};
        OmniSubOpDecimalSumSoAMergeBatch batch{};
        batch.rows = rows_bytes(0, 5, selection);
        batch.nulls = null_none();
        batch.sums.layout = OMNI_SUBOP_VALUE_DICTIONARY;
        batch.sums.values = sum_values;
        batch.sums.value_count = 2;
        batch.sums.dictionary = sum_dictionary;
        batch.sums.dictionary_count = 5;
        batch.sum_nulls = null_constant(false);
        batch.empty_flags.layout = OMNI_SUBOP_VALUE_DICTIONARY;
        batch.empty_flags.values = empty_values;
        batch.empty_flags.value_count = 2;
        batch.empty_flags.dictionary = empty_dictionary;
        batch.empty_flags.dictionary_count = 5;
        batch.empty_nulls = null_none();
        batch.empty_value_row_offset = 0;
        batch.invalid_flags.layout = OMNI_SUBOP_VALUE_CONSTANT;
        batch.invalid_flags.values = &invalid_constant;
        batch.invalid_flags.value_count = 1;
        batch.invalid_nulls = null_none();
        batch.invalid_value_row_offset = 0;
        batch.overflows.layout = OMNI_SUBOP_VALUE_CONSTANT;
        batch.overflows.values = &overflow_constant;
        batch.overflows.value_count = 1;
        batch.overflow_nulls = null_none();
        batch.overflow_value_row_offset = 0;
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = bases;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(&plan, &batch, &metrics),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i128(cells.bases[0], layout).low, 10u);
        CHECK_EQ(load_i128(cells.bases[1], layout).low, 40u);
        CHECK_EQ(metrics.selected_rows, 4u);
        CHECK_EQ(metrics.contributing_rows, 4u);
    }
}

void test_i64_carry_and_widened_final_adjustment() {
    constexpr int64_t kMinI64 = std::numeric_limits<int64_t>::min();
    constexpr int64_t kMaxI64 = std::numeric_limits<int64_t>::max();
    constexpr int64_t kTwoPow62 = int64_t{1} << 62;
    constexpr uint64_t kTwoPow63 = 0x8000000000000000ULL;
    constexpr int64_t kNineE18 = 9000000000000000000LL;
    constexpr uint64_t kPlusTwoResultLow = 0x831993af1d7c0000ULL;
    constexpr uint64_t kMinusTwoResultLow = 0x7ce66c50e2840000ULL;
    const int64_t min_pair[2] = {kMinI64, kMinI64};
    const int64_t max_plus_one[2] = {kMaxI64, 1};
    const int64_t min_minus_one[2] = {kMinI64, -1};
    const int64_t half_pair[2] = {kTwoPow62, kTwoPow62};
    const int64_t max_pair[2] = {kMaxI64, kMaxI64};
    // Accumulate two carry units, then cancel back into DECIMAL(19).
    const int64_t overflow_plus_two[5] = {
        kMaxI64, 1, kMaxI64, 1, -kNineE18};
    const int64_t overflow_minus_two[5] = {
        -kMaxI64, -1, -kMaxI64, -1, kNineE18};

    for (const OmniSubOpStateMapping mapping :
         {OMNI_SUBOP_STATE_SINGLE, OMNI_SUBOP_STATE_GROUP_BASES}) {
        const auto min_sum = run_i64_sequence(
            min_pair, 2, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(min_sum.sum.high, 0);
        CHECK_EQ(min_sum.sum.low, 0u);
        CHECK_EQ(min_sum.overflow, -2);
        CHECK_EQ(min_sum.flags, 0);
        CHECK_EQ(min_sum.partial_sum.high, 0);
        CHECK_EQ(min_sum.partial_sum.low, 0u);
        CHECK_EQ(min_sum.partial_overflow, -2);
        CHECK_EQ(min_sum.partial_invalid, 0);
        CHECK_EQ(min_sum.final_null, 1);
        CHECK_EQ(min_sum.final_sum.high, 0);
        CHECK_EQ(min_sum.final_sum.low, 0u);

        const auto max_one = run_i64_sequence(
            max_plus_one, 2, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(max_one.overflow, 1);
        CHECK_EQ(max_one.final_null, 0);
        CHECK_EQ(max_one.final_sum.high, 0);
        CHECK_EQ(max_one.final_sum.low, kTwoPow63);

        const auto min_one = run_i64_sequence(
            min_minus_one, 2, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(min_one.overflow, -1);
        CHECK_EQ(min_one.final_null, 0);
        CHECK_EQ(min_one.final_sum.high, -1);
        CHECK_EQ(min_one.final_sum.low, 0x7fffffffffffffffULL);

        const auto halves = run_i64_sequence(
            half_pair, 2, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(halves.overflow, 1);
        CHECK_EQ(halves.final_null, 0);
        CHECK_EQ(halves.final_sum.high, 0);
        CHECK_EQ(halves.final_sum.low, kTwoPow63);

        const auto max_sum = run_i64_sequence(
            max_pair, 2, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(max_sum.sum.high, 0);
        CHECK_EQ(max_sum.sum.low, 0x7ffffffffffffffeULL);
        CHECK_EQ(max_sum.overflow, 1);
        CHECK_EQ(max_sum.partial_invalid, 0);
        CHECK_EQ(max_sum.final_null, 1);
        CHECK_EQ(max_sum.final_sum.high, 0);
        CHECK_EQ(max_sum.final_sum.low, 0u);

        const auto plus_two = run_i64_sequence(
            overflow_plus_two, 5, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(plus_two.sum.high, -1);
        CHECK_EQ(plus_two.sum.low, kPlusTwoResultLow);
        CHECK_EQ(plus_two.overflow, 2);
        CHECK_EQ(plus_two.partial_invalid, 0);
        CHECK_EQ(plus_two.final_null, 0);
        CHECK_EQ(plus_two.final_sum.high, 0);
        CHECK_EQ(plus_two.final_sum.low, kPlusTwoResultLow);

        const auto minus_two = run_i64_sequence(
            overflow_minus_two, 5, mapping, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 19);
        CHECK_EQ(minus_two.sum.high, 0);
        CHECK_EQ(minus_two.sum.low, kMinusTwoResultLow);
        CHECK_EQ(minus_two.overflow, -2);
        CHECK_EQ(minus_two.partial_invalid, 0);
        CHECK_EQ(minus_two.final_null, 0);
        CHECK_EQ(minus_two.final_sum.high, -1);
        CHECK_EQ(minus_two.final_sum.low, kMinusTwoResultLow);
    }
}


void test_review_p0_p1_regressions() {
    DecimalCells cells;
    cells.flags_normal(0);
    store_i64(cells.bases[0], kSumOffset, 10);
    unsigned char snapshot[64]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    const auto flags_layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    char* bases[4]{cells.bases[0], cells.bases[0], cells.bases[0],
                   cells.bases[0]};

    {
        OmniSubOpDecimalValueI128 sums[4] = {
            dec(1), dec(2), dec(3), dec(4)};
        uint8_t empty_flags[4] = {0, 0, 0, 0};
        uint8_t invalid_flags[4] = {0, 0, 0, 0};
        int64_t overflow_flags[4] = {0, 0, 0, 0};
        OmniSubOpDecimalSumSoAMergeBatch soa{};
        soa.rows = rows_all(0, 4);
        soa.nulls = null_none();
        soa.sums = decimal_i128_flat(sums, 4);
        soa.sum_nulls = null_none();
        soa.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        soa.empty_flags.values = empty_flags;
        soa.empty_flags.value_count = 4;
        soa.empty_nulls = null_none();
        soa.empty_value_row_offset = 4;
        soa.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT;
        soa.invalid_flags.values = invalid_flags;
        soa.invalid_flags.value_count = 4;
        soa.invalid_nulls = null_none();
        soa.invalid_value_row_offset = 0;
        soa.overflows.layout = OMNI_SUBOP_VALUE_FLAT;
        soa.overflows.values = overflow_flags;
        soa.overflows.value_count = 4;
        soa.overflow_nulls = null_none();
        soa.overflow_value_row_offset = 0;
        soa.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        soa.group_bases = bases;
        soa.state_layout =
            decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE);
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                     &plan, &soa, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

        soa.empty_value_row_offset = 0;
        empty_flags[0] = 1;
        invalid_flags[0] = 1;
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                     &plan, &soa, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    }

    {
        auto bad_enum = decimal_enum_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
        bad_enum.state_width = 1;
        bad_enum.empty_value = 256;
        int64_t value = 1;
        auto batch = make_i64_batch(
            rows_all(0, 1), decimal_i64_flat(&value, 1), null_none(),
            OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, bad_enum);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    }

    {
        int64_t value = 1;
        OmniSubOpNullMask aliasing_nulls{};
        aliasing_nulls.layout = OMNI_SUBOP_MASK_ROW;
        aliasing_nulls.polarity = OMNI_SUBOP_SET_MEANS_NULL;
        aliasing_nulls.bits = reinterpret_cast<uint64_t*>(cells.bases[0]);
        aliasing_nulls.bit_count = 64;
        auto batch = make_i64_batch(
            rows_all(0, 1), decimal_i64_flat(&value, 1), aliasing_nulls,
            OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, flags_layout);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    }

    {
        OmniSubOpDecimalValueI128 output = dec(0);
        OmniSubOpDecimalSumExtractBatch extract{};
        extract.num_groups = 1;
        extract.group_bases = bases;
        extract.state_layout = flags_layout;
        extract.output.values = &output;
        extract.output.null_flags =
            reinterpret_cast<uint8_t*>(cells.bases[0]);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_EXTRACT);
        CHECK_EQ(omni_subop_decimal_sum_extract_v3(&plan, &extract),
                 OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    }

    {
        int64_t value = 1;
        auto batch = make_i64_batch(
            rows_all(0, 1), decimal_i64_flat(&value, 1), null_none(),
            OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, flags_layout);
        batch.group_bases = reinterpret_cast<char* const*>(
            std::numeric_limits<uintptr_t>::max() - 7u);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    }
}

void test_zero_row_merge_mask_and_null_group_bases() {
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    OmniSubOpDecimalValueI128 sums[1]{dec(1)};
    uint8_t empty_flags[1]{0};
    OmniSubOpDecimalSumSoAMergeBatch batch{};
    batch.rows = rows_all(0, 0);
    batch.nulls = null_row(nullptr, 0);
    batch.sums = decimal_i128_flat(sums, 1);
    batch.sum_nulls = null_row(nullptr, 0);
    batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.empty_flags.values = empty_flags;
    batch.empty_flags.value_count = 1;
    batch.empty_nulls = null_row(nullptr, 0);
    batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.overflows.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = nullptr;
    batch.state_layout = layout;
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(metrics.selected_rows, 0u);
    CHECK_EQ(metrics.contributing_rows, 0u);
    CHECK_EQ(metrics.null_skipped_rows, 0u);
    CHECK_EQ(metrics.state_updates, 0u);
}

void test_malformed_is_nonmutating() {
    DecimalCells cells;
    cells.flags_normal(0);
    store_i64(cells.bases[0], kSumOffset, 10);
    unsigned char snapshot[64]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    int64_t values[2] = {1, 2};
    char* bases[2]{cells.bases[0], cells.bases[0]};
    auto batch = make_i64_batch(
        rows_all(0, 2), decimal_i64_flat(values, 2), null_none(),
        OMNI_SUBOP_STATE_GROUP_BASES, nullptr, bases, layout);
    auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    plan.input_scale = 3;
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    plan.input_scale = 2;
    auto bad_layout = layout;
    bad_layout.overflow_offset = 0;
    auto bad_batch = batch;
    bad_batch.state_layout = bad_layout;
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(
                 &plan, &bad_batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    OmniSubOpDecimalPartial bad_partial[2] = {
        partial_normal(dec(1)), partial_normal(dec(2))};
    bad_partial[1].flags = OMNI_SUBOP_DECIMAL_EMPTY |
                           OMNI_SUBOP_DECIMAL_INVALID;
    OmniSubOpDecimalSumMergeBatch merge{};
    merge.rows = rows_all(0, 2);
    merge.partials = decimal_partial_flat(bad_partial, 2);
    merge.nulls = null_none();
    merge.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    merge.group_bases = bases;
    merge.state_layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    auto merge_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_decimal_sum_merge_v3(
                 &merge_plan, &merge, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    OmniSubOpDecimalValueI128 output[1]{};
    uint8_t nulls[1]{};
    OmniSubOpDecimalSumExtractBatch extract{};
    extract.num_groups = 1;
    extract.group_bases = bases;
    extract.state_layout = layout;
    extract.output.values = reinterpret_cast<OmniSubOpDecimalValueI128*>(
        cells.bases[0] + kSumOffset);
    extract.output.null_flags = nulls;
    auto extract_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(
                 &extract_plan, &extract), OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
}

} // namespace

int main() {
    test_raw_i64_to_i64_grouped_metrics();
    test_raw_i128_low_high_and_explicit_offsets();
    test_raw_layouts_nulls_byte_selection_and_enum_state();
    test_single_and_all_four_type_combinations();
    test_overflow_adjust_and_strict();
    test_aos_merge();
    test_soa_merge_and_partial_extraction();
    test_merge_overflow_representation();
    test_precision_and_empty_extraction();
    test_i64_accumulator_overflow_and_soa_children();
    test_i64_carry_and_widened_final_adjustment();
    test_review_p0_p1_regressions();
    test_zero_row_merge_mask_and_null_group_bases();
    test_malformed_is_nonmutating();
    std::printf("AggregateV3DecimalSumTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
