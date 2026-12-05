#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

using namespace aggregate_v3_test;

struct NativeI128Words {
    uint64_t low;
    uint64_t high;
};

void store_native_i128(
    unsigned char* base,
    int32_t index,
    OmniSubOpDecimalValueI128 value) {
    NativeI128Words words{value.low, static_cast<uint64_t>(value.high)};
    std::memcpy(base + static_cast<size_t>(index) * sizeof(words),
                &words, sizeof(words));
}

void store_native_i64(
    unsigned char* base,
    int32_t index,
    int64_t value) {
    std::memcpy(base + static_cast<size_t>(index) * sizeof(value),
                &value, sizeof(value));
}

void set_packed_bit(
    unsigned char* bytes,
    int32_t start_bit,
    int32_t relative_bit) {
    const int32_t bit = start_bit + relative_bit;
    bytes[static_cast<uint32_t>(bit) >> 3] |=
        static_cast<unsigned char>(1u << (static_cast<uint32_t>(bit) & 7u));
}

int64_t state_value(const char* base, int32_t offset) {
    int64_t value = 0;
    std::memcpy(&value, base + offset, sizeof(value));
    return value;
}

void test_native_i128_flat_constant_dictionary() {
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    {
        alignas(16) unsigned char native_values[3 * 16 + 1]{};
        store_native_i128(native_values + 1, 0, dec(5));
        store_native_i128(native_values + 1, 1, dec(-2));
        store_native_i128(native_values + 1, 2, dec(7));
        alignas(16) unsigned char state[64]{};
        char* groups[3]{reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state)};
        state[24] = 1;

        OmniSubOpDecimalI128Column column{};
        column.layout = OMNI_SUBOP_VALUE_FLAT_NATIVE_I128;
        column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
            native_values + 1);
        column.value_count = 3;
        auto batch = OmniSubOpDecimalSumI128Batch{};
        batch.rows = rows_all(0, 3);
        batch.values = column;
        batch.nulls = null_none();
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE, 38, 2, 2,
            OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, &metrics), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i128(reinterpret_cast<char*>(state), layout).low, 10u);
        CHECK_EQ(metrics.contributing_rows, 3u);

        batch.values.reserved = 1;
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    }
    {
        alignas(16) unsigned char native_value[16 + 3]{};
        store_native_i128(native_value + 3, 0, dec(9));
        alignas(16) unsigned char state[64]{};
        char* groups[2]{reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state)};
        state[24] = 1;
        OmniSubOpDecimalI128Column column{};
        column.layout = OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128;
        column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
            native_value + 3);
        column.value_count = 1;
        auto batch = OmniSubOpDecimalSumI128Batch{};
        batch.rows = rows_all(0, 2);
        batch.values = column;
        batch.nulls = null_none();
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i128(reinterpret_cast<char*>(state), layout).low, 18u);
    }
    {
        alignas(16) unsigned char native_values[2 * 16 + 1]{};
        store_native_i128(native_values + 1, 0, dec(2));
        store_native_i128(native_values + 1, 1, dec(5));
        int32_t dictionary[3]{1, 0, 1};
        alignas(16) unsigned char state[64]{};
        char* groups[3]{reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state)};
        state[24] = 1;
        OmniSubOpDecimalI128Column column{};
        column.layout = OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128;
        column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
            native_values + 1);
        column.value_count = 2;
        column.dictionary = dictionary;
        column.dictionary_count = 3;
        auto batch = OmniSubOpDecimalSumI128Batch{};
        batch.rows = rows_all(0, 3);
        batch.values = column;
        batch.nulls = null_none();
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(load_i128(reinterpret_cast<char*>(state), layout).low, 12u);

        dictionary[1] = 3;
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    }
    {
        alignas(16) unsigned char native_value[16 + 1]{};
        store_native_i128(native_value + 1, 0, dec(8));
        alignas(16) unsigned char state[64]{};
        char* groups[2]{reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state)};
        state[24] = 1;
        OmniSubOpDecimalI128Column column{};
        column.layout = OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128;
        column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
            native_value + 1);
        column.value_count = 1;
        auto batch = OmniSubOpDecimalSumI128Batch{};
        batch.rows = rows_all(0, 2);
        batch.values = column;
        batch.nulls = null_constant(true);
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout = layout;
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_RAW_UPDATE, 38, 2, 2,
            OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                     &plan, &batch, &metrics), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(state[24], 1);
        CHECK_EQ(metrics.contributing_rows, 0u);
        CHECK_EQ(metrics.null_skipped_rows, 2u);
    }
}

void test_native_i128_alias_rejected() {
    const auto layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    alignas(16) unsigned char state[64]{};
    char* groups[1]{reinterpret_cast<char*>(state)};
    state[24] = 1;
    OmniSubOpDecimalI128Column column{};
    column.layout = OMNI_SUBOP_VALUE_FLAT_NATIVE_I128;
    column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(state);
    column.value_count = 1;
    OmniSubOpDecimalSumI128Batch batch{};
    batch.rows = rows_all(0, 1);
    batch.values = column;
    batch.nulls = null_none();
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = groups;
    batch.state_layout = layout;
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
}

void test_native_i64_soa_shapes() {
    const auto state_layout = decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE);

    auto run_shape = [&](OmniSubOpValueLayout value_layout,
                         const unsigned char* values,
                         int32_t value_count,
                         const int32_t* dictionary,
                         int32_t dictionary_count,
                         int32_t value_row_offset,
                         int64_t expected) {
        alignas(16) unsigned char state[64]{};
        state[24] = 1;
        char* groups[3]{
            reinterpret_cast<char*>(state),
            reinterpret_cast<char*>(state),
            reinterpret_cast<char*>(state)};
        uint8_t empty = 0;

        OmniSubOpDecimalSumSoAMergeBatch batch{};
        batch.rows = rows_all(0, 3, value_row_offset);
        batch.nulls = null_none();
        batch.sums.layout = value_layout;
        batch.sums.values =
            reinterpret_cast<const OmniSubOpDecimalValueI128*>(values);
        batch.sums.value_count = value_count;
        batch.sums.dictionary = dictionary;
        batch.sums.dictionary_count = dictionary_count;
        batch.sum_nulls = null_none();
        batch.empty_flags.layout = OMNI_SUBOP_VALUE_CONSTANT;
        batch.empty_flags.values = &empty;
        batch.empty_flags.value_count = 1;
        batch.empty_nulls = null_none();
        batch.empty_value_row_offset = 0;
        batch.invalid_flags.values = nullptr;
        batch.invalid_nulls = null_none();
        batch.invalid_value_row_offset = 0;
        batch.overflows.values = nullptr;
        batch.overflow_nulls = null_none();
        batch.overflow_value_row_offset = 0;
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout = state_layout;

        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        const auto actual = load_i128(
            reinterpret_cast<char*>(state), state_layout);
        CHECK_EQ(actual.low, static_cast<uint64_t>(expected));
        CHECK_EQ(actual.high, expected < 0 ? -1 : 0);
    };

    alignas(16) unsigned char flat_values[4 * sizeof(int64_t) + 1]{};
    store_native_i64(flat_values + 1, 0, 99);
    store_native_i64(flat_values + 1, 1, -5);
    store_native_i64(flat_values + 1, 2, 7);
    store_native_i64(flat_values + 1, 3, 11);
    run_shape(OMNI_SUBOP_VALUE_FLAT_NATIVE_I64, flat_values + 1, 4,
              nullptr, 0, 1, 13);

    alignas(16) unsigned char constant_value[sizeof(int64_t) + 1]{};
    store_native_i64(constant_value + 1, 0, -9);
    run_shape(OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64, constant_value + 1, 1,
              nullptr, 0, 0, -27);

    alignas(16) unsigned char dictionary_values[2 * sizeof(int64_t) + 1]{};
    store_native_i64(dictionary_values + 1, 0, -2);
    store_native_i64(dictionary_values + 1, 1, 100);
    int32_t dictionary[4]{0, 1, 0, 1};
    run_shape(OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64, dictionary_values + 1,
              2, dictionary, 4, 1, 198);

    dictionary[1] = 2;
    alignas(16) unsigned char unchanged_state[64]{};
    unchanged_state[24] = 1;
    char* groups[3]{
        reinterpret_cast<char*>(unchanged_state),
        reinterpret_cast<char*>(unchanged_state),
        reinterpret_cast<char*>(unchanged_state)};
    uint8_t empty = 0;
    OmniSubOpDecimalSumSoAMergeBatch invalid{};
    invalid.rows = rows_all(0, 3, 1);
    invalid.nulls = null_none();
    invalid.sums.layout = OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64;
    invalid.sums.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
        dictionary_values + 1);
    invalid.sums.value_count = 2;
    invalid.sums.dictionary = dictionary;
    invalid.sums.dictionary_count = 4;
    invalid.sum_nulls = null_none();
    invalid.empty_flags.layout = OMNI_SUBOP_VALUE_CONSTANT;
    invalid.empty_flags.values = &empty;
    invalid.empty_flags.value_count = 1;
    invalid.empty_nulls = null_none();
    invalid.invalid_nulls = null_none();
    invalid.overflow_nulls = null_none();
    invalid.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    invalid.group_bases = groups;
    invalid.state_layout = state_layout;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &invalid, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK_EQ(unchanged_state[24], 1);

    dictionary[1] = 1;
    invalid.sums.reserved = 1;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &invalid, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK_EQ(unchanged_state[24], 1);
}

OmniSubOpDecimalSumSoAMergeBatch make_packed_soa_batch(
    const unsigned char* sums,
    const unsigned char* empty_bits,
    const int32_t* empty_dictionary,
    int32_t empty_dictionary_count,
    OmniSubOpValueLayout empty_layout,
    int32_t empty_reserved,
    const unsigned char* invalid_bits,
    int32_t invalid_reserved,
    char** groups) {
    static int64_t zero_overflow = 0;
    OmniSubOpDecimalSumSoAMergeBatch batch{};
    batch.rows = rows_all(0, 4);
    batch.nulls = null_none();
    batch.sums.layout = OMNI_SUBOP_VALUE_FLAT_NATIVE_I128;
    batch.sums.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
        sums);
    batch.sums.value_count = 4;
    batch.sum_nulls = null_none();
    batch.empty_flags.layout = empty_layout;
    batch.empty_flags.values = empty_bits;
    batch.empty_flags.value_count = 8;
    batch.empty_flags.dictionary = empty_dictionary;
    batch.empty_flags.dictionary_count = empty_dictionary_count;
    batch.empty_flags.reserved = empty_reserved;
    batch.empty_nulls = null_none();
    batch.empty_value_row_offset = 0;
    batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8;
    batch.invalid_flags.values = invalid_bits;
    batch.invalid_flags.value_count = 8;
    batch.invalid_nulls = null_none();
    batch.invalid_value_row_offset = 0;
    batch.invalid_flags.reserved = invalid_reserved;
    batch.overflows.layout = OMNI_SUBOP_VALUE_CONSTANT;
    batch.overflows.values = &zero_overflow;
    batch.overflows.value_count = 1;
    batch.overflow_nulls = null_none();
    batch.overflow_value_row_offset = 0;
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = groups;
    batch.state_layout =
        decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    return batch;
}

void test_bitpacked_flat_starts() {
    const int32_t starts[] = {0, 1, 7, 8, 63};
    for (int32_t start : starts) {
        alignas(16) unsigned char native_sums[4 * 16 + 1]{};
        store_native_i128(native_sums + 1, 0, dec(10));
        store_native_i128(native_sums + 1, 1, dec(20));
        store_native_i128(native_sums + 1, 2, dec(30));
        store_native_i128(native_sums + 1, 3, dec(40));
        alignas(8) unsigned char empty_bytes[16]{};
        alignas(8) unsigned char invalid_bytes[16]{};
        set_packed_bit(empty_bytes + 1, start, 1);
        set_packed_bit(invalid_bytes + 1, start, 2);
        alignas(16) unsigned char state[2][64]{};
        char* groups[4]{reinterpret_cast<char*>(state[0]),
                        reinterpret_cast<char*>(state[1]),
                        reinterpret_cast<char*>(state[0]),
                        reinterpret_cast<char*>(state[1])};
        state[0][24] = 1;
        state[1][24] = 1;
        auto batch = make_packed_soa_batch(
            native_sums + 1, empty_bytes + 1, nullptr, 0,
            OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8, start,
            invalid_bytes + 1, start, groups);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE);
        CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                     &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
        CHECK_EQ(state[0][24], 2);
        CHECK_EQ(state[1][24], 0);
        CHECK_EQ(load_i128(reinterpret_cast<char*>(state[1]),
                           batch.state_layout).low, 40u);
    }
}

void test_bitpacked_dictionary_and_failures() {
    constexpr int32_t start = 8;
    alignas(16) unsigned char native_sums[4 * 16 + 1]{};
    store_native_i128(native_sums + 1, 0, dec(10));
    store_native_i128(native_sums + 1, 1, dec(20));
    store_native_i128(native_sums + 1, 2, dec(30));
    store_native_i128(native_sums + 1, 3, dec(40));
    alignas(8) unsigned char empty_bytes[16]{};
    alignas(8) unsigned char invalid_bytes[16]{};
    set_packed_bit(empty_bytes + 1, start, 3);
    int32_t dictionary[4]{0, 3, 2, 5};
    alignas(16) unsigned char state[2][64]{};
    char* groups[4]{reinterpret_cast<char*>(state[0]),
                    reinterpret_cast<char*>(state[1]),
                    reinterpret_cast<char*>(state[0]),
                    reinterpret_cast<char*>(state[1])};
    state[0][24] = 1;
    state[1][24] = 1;
    auto batch = make_packed_soa_batch(
        native_sums + 1, empty_bytes + 1, dictionary, 4,
        OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8, start,
        invalid_bytes + 1, start, groups);
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i128(reinterpret_cast<char*>(state[0]),
                       batch.state_layout).low, 40u);
    CHECK_EQ(load_i128(reinterpret_cast<char*>(state[1]),
                       batch.state_layout).low, 40u);

    dictionary[1] = 8;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.reserved = 64;
    dictionary[1] = 3;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.reserved = start;
    batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8;
    batch.empty_flags.value_count = 3;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.value_count = 8;
    batch.empty_flags.values = reinterpret_cast<const uint8_t*>(state[0] + 24);
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.values = empty_bytes + 1;
    batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT;
    batch.empty_flags.reserved = 1;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    batch.empty_flags.layout =
        static_cast<OmniSubOpValueLayout>(99);
    batch.empty_flags.reserved = 0;
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &plan, &batch, nullptr), OMNI_SUBOP_AGG_INVALID_BATCH);

    alignas(16) unsigned char null_state[64]{};
    null_state[24] = 1;
    char* null_groups[4]{
        reinterpret_cast<char*>(null_state),
        reinterpret_cast<char*>(null_state),
        reinterpret_cast<char*>(null_state),
        reinterpret_cast<char*>(null_state)};
    auto all_null_batch = make_packed_soa_batch(
        native_sums + 1, empty_bytes + 1, nullptr, 0,
        OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8, start,
        invalid_bytes + 1, start, null_groups);
    all_null_batch.nulls = null_constant(true);
    OmniSubOpAggregateMetrics null_metrics{};
    const auto metrics_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE, 38, 2, 2, OMNI_SUBOP_PLAN_METRICS);
    CHECK_EQ(omni_subop_decimal_sum_soa_merge_v3(
                 &metrics_plan, &all_null_batch, &null_metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(null_metrics.selected_rows, 4u);
    CHECK_EQ(null_metrics.contributing_rows, 0u);
    CHECK_EQ(null_metrics.null_skipped_rows, 4u);
    CHECK_EQ(null_state[24], 1);
}

} // namespace

int main() {
    test_native_i128_flat_constant_dictionary();
    test_native_i128_alias_rejected();
    test_native_i64_soa_shapes();
    test_bitpacked_flat_starts();
    test_bitpacked_dictionary_and_failures();
    std::printf("AggregateV3AdditiveLayoutTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
