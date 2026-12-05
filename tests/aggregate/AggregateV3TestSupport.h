#ifndef OMNI_SUBOP_AGGREGATE_V3_TEST_SUPPORT_H
#define OMNI_SUBOP_AGGREGATE_V3_TEST_SUPPORT_H

#include "omni_subop/aggregate/aggregate_v3.h"
#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace aggregate_v3_test {

inline int gChecks = 0;
inline int gFailures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        ++::aggregate_v3_test::gChecks;                                      \
        if (!(condition)) {                                                  \
            ++::aggregate_v3_test::gFailures;                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                    \
    } while (false)

#define CHECK_EQ(actual, expected)                                           \
    do {                                                                     \
        ++::aggregate_v3_test::gChecks;                                      \
        const auto actual_value = (actual);                                  \
        const auto expected_value = (expected);                              \
        if (!(actual_value == expected_value)) {                             \
            ++::aggregate_v3_test::gFailures;                                \
            std::printf("FAIL %s:%d: %s != %s\n", __FILE__, __LINE__,       \
                        #actual, #expected);                                 \
        }                                                                    \
    } while (false)

inline void set_bit(uint64_t* bits, int32_t row) {
    bits[static_cast<uint32_t>(row) >> 6] |=
        1ULL << (static_cast<uint32_t>(row) & 63);
}

inline void clear_bit(uint64_t* bits, int32_t row) {
    bits[static_cast<uint32_t>(row) >> 6] &=
        ~(1ULL << (static_cast<uint32_t>(row) & 63));
}

inline bool get_bit(const uint64_t* bits, int32_t row) {
    return (bits[static_cast<uint32_t>(row) >> 6] &
            (1ULL << (static_cast<uint32_t>(row) & 63))) != 0;
}

inline OmniSubOpRowWindow rows_all(int32_t begin, int32_t end,
                                   int32_t value_offset = 0) {
    OmniSubOpRowWindow rows{};
    rows.begin = begin;
    rows.end = end;
    rows.value_row_offset = value_offset;
    rows.selection_layout = OMNI_SUBOP_SELECTION_ALL;
    return rows;
}

inline OmniSubOpRowWindow rows_bitset(int32_t begin, int32_t end,
                                      const uint64_t* bits,
                                      int32_t value_offset = 0) {
    OmniSubOpRowWindow rows{};
    rows.begin = begin;
    rows.end = end;
    rows.value_row_offset = value_offset;
    rows.selected_bits = bits;
    rows.selection_layout = OMNI_SUBOP_SELECTION_BITSET;
    return rows;
}

inline OmniSubOpRowWindow rows_bytes(int32_t begin, int32_t end,
                                     const uint8_t* bytes,
                                     int32_t value_offset = 0) {
    OmniSubOpRowWindow rows{};
    rows.begin = begin;
    rows.end = end;
    rows.value_row_offset = value_offset;
    rows.selected_bytes = bytes;
    rows.selection_layout = OMNI_SUBOP_SELECTION_BYTE_ARRAY;
    return rows;
}

inline OmniSubOpRowWindow rows_auto_all(int32_t begin, int32_t end,
                                        int32_t value_offset = 0) {
    OmniSubOpRowWindow rows{};
    rows.begin = begin;
    rows.end = end;
    rows.value_row_offset = value_offset;
    return rows;
}

inline OmniSubOpNullMask null_none() {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_NONE;
    mask.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    return mask;
}

inline OmniSubOpNullMask null_constant(bool is_null) {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_CONSTANT;
    mask.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    mask.constant_is_null = is_null ? 1 : 0;
    return mask;
}

inline OmniSubOpNullMask null_row(const uint64_t* bits, int32_t bit_count,
                                 OmniSubOpMaskPolarity polarity =
                                     OMNI_SUBOP_SET_MEANS_NULL,
                                 int32_t bit_offset = 0,
                                 int32_t null_row_offset = 0) {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_ROW;
    mask.polarity = polarity;
    mask.bits = bits;
    mask.bit_count = bit_count;
    mask.bit_offset = bit_offset;
    mask.null_row_offset = null_row_offset;
    return mask;
}

inline OmniSubOpNullMask null_dictionary(const uint64_t* bits,
                                        int32_t bit_count,
                                        const int32_t* dictionary,
                                        int32_t dictionary_count,
                                        OmniSubOpMaskPolarity polarity =
                                            OMNI_SUBOP_SET_MEANS_NULL,
                                        int32_t bit_offset = 0,
                                        int32_t null_row_offset = 0) {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_DICTIONARY;
    mask.polarity = polarity;
    mask.bits = bits;
    mask.bit_count = bit_count;
    mask.bit_offset = bit_offset;
    mask.null_row_offset = null_row_offset;
    mask.dictionary = dictionary;
    mask.dictionary_count = dictionary_count;
    return mask;
}

inline OmniSubOpI64Column i64_flat(const int64_t* values, int32_t count) {
    OmniSubOpI64Column column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT;
    column.values = values;
    column.value_count = count;
    return column;
}

inline OmniSubOpI64Column i64_constant(const int64_t* value) {
    OmniSubOpI64Column column{};
    column.layout = OMNI_SUBOP_VALUE_CONSTANT;
    column.values = value;
    column.value_count = 1;
    return column;
}

inline OmniSubOpI64Column i64_dictionary(const int64_t* values,
                                        int32_t value_count,
                                        const int32_t* dictionary,
                                        int32_t dictionary_count) {
    OmniSubOpI64Column column{};
    column.layout = OMNI_SUBOP_VALUE_DICTIONARY;
    column.values = values;
    column.value_count = value_count;
    column.dictionary = dictionary;
    column.dictionary_count = dictionary_count;
    return column;
}

inline OmniSubOpI64PartialColumn i64_partial_flat(const int64_t* values,
                                                  int32_t count) {
    OmniSubOpI64PartialColumn column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT;
    column.values = values;
    column.value_count = count;
    return column;
}

inline OmniSubOpI64PartialColumn i64_partial_constant(const int64_t* value) {
    OmniSubOpI64PartialColumn column{};
    column.layout = OMNI_SUBOP_VALUE_CONSTANT;
    column.values = value;
    column.value_count = 1;
    return column;
}

inline OmniSubOpI64PartialColumn i64_partial_dictionary(
    const int64_t* values, int32_t value_count,
    const int32_t* dictionary, int32_t dictionary_count) {
    OmniSubOpI64PartialColumn column{};
    column.layout = OMNI_SUBOP_VALUE_DICTIONARY;
    column.values = values;
    column.value_count = value_count;
    column.dictionary = dictionary;
    column.dictionary_count = dictionary_count;
    return column;
}

inline OmniSubOpAggregateEmptyState empty_bits(
    int32_t byte_offset = 0,
    uint8_t set_mask = 1,
    OmniSubOpAggregateFlagPolarity polarity = OMNI_SUBOP_SET_MEANS_EMPTY,
    OmniSubOpNullCountPolicy count_policy = OMNI_SUBOP_NULL_COUNT_NONE,
    uint64_t* null_count = nullptr) {
    OmniSubOpAggregateEmptyState state{};
    state.byte_offset = byte_offset;
    state.set_mask = set_mask;
    state.polarity = polarity;
    state.count_policy = count_policy;
    state.null_count = null_count;
    return state;
}

inline OmniSubOpAggregateEmptyState empty_enum(
    int32_t byte_offset, uint8_t width, uint64_t empty_value,
    uint64_t normal_value, uint64_t overflowed_value) {
    OmniSubOpAggregateEmptyState state{};
    state.byte_offset = byte_offset;
    state.set_mask = 0;
    state.polarity = OMNI_SUBOP_SET_MEANS_HAS_VALUE;
    state.count_policy = OMNI_SUBOP_NULL_COUNT_NONE;
    state.state_model = OMNI_SUBOP_AGGREGATE_STATE_ENUM;
    state.state_width = width;
    state.empty_value = empty_value;
    state.normal_value = normal_value;
    state.overflowed_value = overflowed_value;
    return state;
}

inline OmniSubOpI64ValueStateView value_state_group(
    char** group_bases, int32_t value_offset,
    OmniSubOpAggregateEmptyState empty_state) {
    OmniSubOpI64ValueStateView state{};
    state.mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    state.group_bases = group_bases;
    state.value_offset = value_offset;
    state.empty_state = empty_state;
    return state;
}

inline OmniSubOpI64ValueStateView value_state_single(
    char* base, int32_t value_offset,
    OmniSubOpAggregateEmptyState empty_state) {
    OmniSubOpI64ValueStateView state{};
    state.mapping = OMNI_SUBOP_STATE_SINGLE;
    state.single_base = base;
    state.value_offset = value_offset;
    state.empty_state = empty_state;
    return state;
}

inline OmniSubOpI64CounterStateView counter_state_group(
    char** group_bases, int32_t value_offset) {
    OmniSubOpI64CounterStateView state{};
    state.mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    state.group_bases = group_bases;
    state.value_offset = value_offset;
    return state;
}

inline OmniSubOpI64CounterStateView counter_state_single(
    char* base, int32_t value_offset) {
    OmniSubOpI64CounterStateView state{};
    state.mapping = OMNI_SUBOP_STATE_SINGLE;
    state.single_base = base;
    state.value_offset = value_offset;
    return state;
}

inline OmniSubOpI64CounterStateView counter_state_pointer(
    int64_t* const* state_pointers) {
    OmniSubOpI64CounterStateView state{};
    state.mapping = OMNI_SUBOP_STATE_POINTERS;
    state.state_pointers = state_pointers;
    return state;
}

inline OmniSubOpSumI64Plan sum_plan(
    OmniSubOpSumOverflowPolicy policy,
    OmniSubOpAggregatePhase phase,
    uint32_t flags = 0) {
    OmniSubOpSumI64Plan plan{};
    plan.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    plan.header.operator_id = OMNI_SUBOP_OP_SUM_I64;
    plan.header.phase = static_cast<uint16_t>(phase);
    plan.header.backend = OMNI_SUBOP_BACKEND_SCALAR;
    plan.header.flags = flags;
    plan.overflow_policy = policy;
    return plan;
}

inline OmniSubOpCountPlan count_plan(
    OmniSubOpCountMode mode,
    OmniSubOpAggregatePhase phase,
    uint32_t flags = 0) {
    OmniSubOpCountPlan plan{};
    plan.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    plan.header.operator_id = OMNI_SUBOP_OP_COUNT;
    plan.header.phase = static_cast<uint16_t>(phase);
    plan.header.backend = OMNI_SUBOP_BACKEND_SCALAR;
    plan.header.flags = flags;
    plan.mode = mode;
    return plan;
}

inline OmniSubOpMinMaxI64Plan minmax_plan(
    OmniSubOpMinMaxKind kind,
    OmniSubOpAggregatePhase phase,
    uint32_t flags = 0) {
    OmniSubOpMinMaxI64Plan plan{};
    plan.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    plan.header.operator_id = OMNI_SUBOP_OP_MIN_MAX_I64;
    plan.header.phase = static_cast<uint16_t>(phase);
    plan.header.backend = OMNI_SUBOP_BACKEND_SCALAR;
    plan.header.flags = flags;
    plan.kind = kind;
    return plan;
}

inline OmniSubOpDecimalSumPlan decimal_plan(
    OmniSubOpDecimalSumKind kind,
    OmniSubOpDecimalOverflowPolicy policy,
    OmniSubOpAggregatePhase phase,
    uint8_t precision = 38,
    uint8_t input_scale = 2,
    uint8_t accumulator_scale = 2,
    uint32_t flags = 0) {
    OmniSubOpDecimalSumPlan plan{};
    plan.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    plan.header.operator_id = OMNI_SUBOP_OP_SUM_DECIMAL;
    plan.header.phase = static_cast<uint16_t>(phase);
    plan.header.backend = OMNI_SUBOP_BACKEND_SCALAR;
    plan.header.flags = flags;
    plan.accumulator_kind = kind;
    plan.overflow_policy = policy;
    plan.result_precision = precision;
    plan.input_scale = input_scale;
    plan.accumulator_scale = accumulator_scale;
    return plan;
}

inline OmniSubOpDecimalStateLayout decimal_flags_layout(
    OmniSubOpDecimalSumKind kind,
    OmniSubOpDecimalWordOrder word_order = OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
    OmniSubOpDecimalStateLayout layout{};
    layout.kind = kind;
    layout.sum_offset = 0;
    layout.overflow_offset = 16;
    layout.flags_offset = 24;
    layout.empty_mask = 1;
    layout.invalid_mask = 2;
    layout.word_order = word_order;
    layout.state_model = OMNI_SUBOP_DECIMAL_STATE_FLAGS;
    return layout;
}

inline OmniSubOpDecimalStateLayout decimal_enum_layout(
    OmniSubOpDecimalSumKind kind,
    OmniSubOpDecimalWordOrder word_order = OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
    OmniSubOpDecimalStateLayout layout{};
    layout.kind = kind;
    layout.sum_offset = 0;
    layout.overflow_offset = 16;
    layout.flags_offset = 24;
    layout.empty_mask = 0;
    layout.invalid_mask = 0;
    layout.word_order = word_order;
    layout.state_model = OMNI_SUBOP_DECIMAL_STATE_ENUM;
    layout.empty_value = 0;
    layout.normal_value = 1;
    layout.overflowed_value = 2;
    layout.state_width = 4;
    return layout;
}

inline void store_i64(char* base, int32_t offset, int64_t value) {
    std::memcpy(base + offset, &value, sizeof(value));
}

inline int64_t load_i64(const char* base, int32_t offset) {
    int64_t value = 0;
    std::memcpy(&value, base + offset, sizeof(value));
    return value;
}

inline void store_i128(char* base,
                       const OmniSubOpDecimalStateLayout& layout,
                       OmniSubOpDecimalValueI128 value) {
    if (layout.explicit_word_offsets != 0) {
        std::memcpy(base + layout.low_offset, &value.low, sizeof(value.low));
        const uint64_t high = static_cast<uint64_t>(value.high);
        std::memcpy(base + layout.high_offset, &high, sizeof(high));
    } else if (layout.word_order == OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
        std::memcpy(base + layout.sum_offset, &value.high, sizeof(value.high));
        std::memcpy(base + layout.sum_offset + 8, &value.low, sizeof(value.low));
    } else {
        std::memcpy(base + layout.sum_offset, &value.low, sizeof(value.low));
        std::memcpy(base + layout.sum_offset + 8, &value.high, sizeof(value.high));
    }
}

inline OmniSubOpDecimalValueI128 load_i128(
    const char* base, const OmniSubOpDecimalStateLayout& layout) {
    OmniSubOpDecimalValueI128 value{};
    if (layout.explicit_word_offsets != 0) {
        std::memcpy(&value.low, base + layout.low_offset, sizeof(value.low));
        uint64_t high = 0;
        std::memcpy(&high, base + layout.high_offset, sizeof(high));
        value.high = static_cast<int64_t>(high);
    } else if (layout.word_order == OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
        std::memcpy(&value.high, base + layout.sum_offset, sizeof(value.high));
        std::memcpy(&value.low, base + layout.sum_offset + 8, sizeof(value.low));
    } else {
        std::memcpy(&value.low, base + layout.sum_offset, sizeof(value.low));
        std::memcpy(&value.high, base + layout.sum_offset + 8, sizeof(value.high));
    }
    return value;
}

inline OmniSubOpDecimalValueI128 dec(int64_t value) {
    return OmniSubOpDecimalValueI128{
        value < 0 ? -1 : 0, static_cast<uint64_t>(value)};
}

inline OmniSubOpDecimalValueI128 dec_raw(int64_t high, uint64_t low) {
    return OmniSubOpDecimalValueI128{high, low};
}

inline OmniSubOpDecimalI64Column decimal_i64_flat(
    const int64_t* values, int32_t count) {
    OmniSubOpDecimalI64Column column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT;
    column.values = values;
    column.value_count = count;
    return column;
}

inline OmniSubOpDecimalI128Column decimal_i128_flat(
    const OmniSubOpDecimalValueI128* values, int32_t count) {
    OmniSubOpDecimalI128Column column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT;
    column.values = values;
    column.value_count = count;
    return column;
}

inline OmniSubOpDecimalPartial partial_normal(
    OmniSubOpDecimalValueI128 sum, int64_t overflow = 0) {
    OmniSubOpDecimalPartial value{};
    value.sum = sum;
    value.overflow = overflow;
    value.flags = 0;
    return value;
}

inline OmniSubOpDecimalPartial partial_empty() {
    OmniSubOpDecimalPartial value{};
    value.flags = OMNI_SUBOP_DECIMAL_EMPTY;
    return value;
}

inline OmniSubOpDecimalPartial partial_invalid() {
    OmniSubOpDecimalPartial value{};
    value.flags = OMNI_SUBOP_DECIMAL_INVALID;
    return value;
}

inline OmniSubOpDecimalPartialColumn decimal_partial_flat(
    const OmniSubOpDecimalPartial* values, int32_t count) {
    OmniSubOpDecimalPartialColumn column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT;
    column.values = values;
    column.value_count = count;
    return column;
}

inline OmniSubOpDecimalStateLayout layout_for(
    const OmniSubOpDecimalStateLayout& layout) {
    return layout;
}

} // namespace aggregate_v3_test

#endif
