#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

using namespace aggregate_v3_test;

constexpr int32_t kValueOffset = 10;

int64_t load_unaligned_i64(const void* address) {
    int64_t value = 0;
    std::memcpy(&value, address, sizeof(value));
    return value;
}

void store_unaligned_i64(void* address, int64_t value) {
    std::memcpy(address, &value, sizeof(value));
}

void test_sum_unaligned_group_single_and_extract() {
    alignas(8) unsigned char cells[2][48]{};
    char* bases[2]{reinterpret_cast<char*>(cells[0]) + 1,
                   reinterpret_cast<char*>(cells[1]) + 3};
    bases[0][0] = 1;
    bases[1][0] = 0;
    store_unaligned_i64(bases[1] + kValueOffset, 20);

    int64_t values[4] = {5, 7, -2, 3};
    char* row_bases[4]{bases[0], bases[1], bases[0], bases[1]};
    OmniSubOpSumI64Batch batch{};
    batch.rows = rows_all(0, 4);
    batch.values = i64_flat(values, 4);
    batch.nulls = null_none();
    batch.state = value_state_group(row_bases, kValueOffset, empty_bits());
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(bases[0] + kValueOffset), 3);
    CHECK_EQ(load_unaligned_i64(bases[1] + kValueOffset), 30);
    CHECK_EQ(bases[0][0], 0);

    alignas(8) unsigned char single_cell[48]{};
    char* single_base = reinterpret_cast<char*>(single_cell) + 5;
    single_base[0] = 1;
    OmniSubOpSumI64Batch single{};
    single.rows = rows_all(0, 2);
    single.values = i64_flat(values, 4);
    single.nulls = null_none();
    single.state = value_state_single(
        single_base, kValueOffset, empty_bits());
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(single_base + kValueOffset), 12);

    alignas(8) unsigned char output_storage[3 * sizeof(int64_t) + 4]{};
    int64_t* output = reinterpret_cast<int64_t*>(output_storage + 3);
    uint8_t nulls[2]{};
    OmniSubOpI64ExtractBatch extract{};
    extract.num_groups = 2;
    extract.state = value_state_group(bases, kValueOffset, empty_bits());
    extract.output.values = output;
    extract.output.null_flags = nulls;
    const auto extract_plan = sum_plan(
        OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_sum_i64_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(output_storage + 3), 3);
    CHECK_EQ(load_unaligned_i64(output_storage + 3 + sizeof(int64_t)), 30);
    CHECK_EQ(nulls[0], 0);
    CHECK_EQ(nulls[1], 0);
}

void test_count_unaligned_group_pointer_and_extract() {
    alignas(8) unsigned char cells[2][48]{};
    char* bases[2]{reinterpret_cast<char*>(cells[0]) + 1,
                   reinterpret_cast<char*>(cells[1]) + 3};
    store_unaligned_i64(bases[0] + kValueOffset, 4);
    store_unaligned_i64(bases[1] + kValueOffset, 9);
    char* row_bases[3]{bases[0], bases[1], bases[0]};
    OmniSubOpCountBatch batch{};
    batch.rows = rows_all(0, 3);
    batch.nulls = null_none();
    batch.state = counter_state_group(row_bases, kValueOffset);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                 OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(bases[0] + kValueOffset), 6);
    CHECK_EQ(load_unaligned_i64(bases[1] + kValueOffset), 10);

    int64_t partials[3] = {2, 3, 5};
    OmniSubOpCountMergeBatch merge{};
    merge.rows = rows_all(0, 3);
    merge.partials = i64_partial_flat(partials, 3);
    merge.nulls = null_none();
    merge.state = counter_state_group(row_bases, kValueOffset);
    const auto merge_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                       OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_count_merge_v3(&merge_plan, &merge, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(bases[0] + kValueOffset), 13);
    CHECK_EQ(load_unaligned_i64(bases[1] + kValueOffset), 13);

    alignas(8) unsigned char pointer_cell[48]{};
    char* pointer_base = reinterpret_cast<char*>(pointer_cell) + 7;
    int64_t* pointer_values[1]{
        reinterpret_cast<int64_t*>(pointer_base + kValueOffset)};
    OmniSubOpCountBatch pointer_batch{};
    pointer_batch.rows = rows_all(0, 1);
    pointer_batch.nulls = null_none();
    pointer_batch.state = counter_state_pointer(pointer_values);
    pointer_batch.state.value_offset = kValueOffset;
    CHECK_EQ(omni_subop_count_update_v3(&plan, &pointer_batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(pointer_base + kValueOffset), 1);

    alignas(8) unsigned char output_storage[2 * sizeof(int64_t) + 1]{};
    int64_t* output = reinterpret_cast<int64_t*>(output_storage + 1);
    OmniSubOpCountExtractBatch extract{};
    extract.num_groups = 2;
    extract.state = counter_state_group(bases, kValueOffset);
    extract.output.values = output;
    const auto extract_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                         OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_count_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(output_storage + 1), 13);
    CHECK_EQ(load_unaligned_i64(
                 output_storage + 1 + sizeof(int64_t)), 13);
}

void test_min_max_unaligned_state_and_extract() {
    alignas(8) unsigned char cells[2][48]{};
    char* bases[2]{reinterpret_cast<char*>(cells[0]) + 1,
                   reinterpret_cast<char*>(cells[1]) + 3};
    bases[0][0] = 1;
    bases[1][0] = 0;
    store_unaligned_i64(bases[1] + kValueOffset, 25);
    char* row_bases[3]{bases[0], bases[1], bases[0]};
    int64_t values[3] = {18, 11, 4};
    OmniSubOpMinMaxI64Batch batch{};
    batch.rows = rows_all(0, 3);
    batch.values = i64_flat(values, 3);
    batch.nulls = null_none();
    batch.state = value_state_group(row_bases, kValueOffset, empty_bits());
    const auto min_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                                      OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&min_plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(bases[0] + kValueOffset), 4);
    CHECK_EQ(load_unaligned_i64(bases[1] + kValueOffset), 11);

    alignas(8) unsigned char output_storage[2 * sizeof(int64_t) + 3]{};
    uint8_t nulls[2]{};
    OmniSubOpMinMaxI64ExtractBatch extract{};
    extract.num_groups = 2;
    extract.state = value_state_group(bases, kValueOffset, empty_bits());
    extract.output.values = reinterpret_cast<int64_t*>(output_storage + 3);
    extract.output.null_flags = nulls;
    const auto extract_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                                          OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_min_max_i64_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(output_storage + 3), 4);
    CHECK_EQ(load_unaligned_i64(output_storage + 3 + sizeof(int64_t)), 11);
}

void test_decimal_unaligned_fields_and_output() {
    alignas(8) unsigned char cells[2][64]{};
    char* bases[2]{reinterpret_cast<char*>(cells[0]) + 1,
                   reinterpret_cast<char*>(cells[1]) + 3};
    OmniSubOpDecimalStateLayout layout{};
    layout.kind = OMNI_SUBOP_DECIMAL_SUM_I64;
    layout.sum_offset = 10;
    layout.overflow_offset = 18;
    layout.flags_offset = 26;
    layout.empty_mask = 1;
    layout.invalid_mask = 2;
    layout.word_order = OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW;
    layout.state_model = OMNI_SUBOP_DECIMAL_STATE_FLAGS;
    bases[0][26] = 1;
    bases[1][26] = 1;

    int64_t values[3] = {4, 6, -2};
    char* row_bases[3]{bases[0], bases[1], bases[0]};
    OmniSubOpDecimalSumI64Batch batch{};
    batch.rows = rows_all(0, 3);
    batch.values = decimal_i64_flat(values, 3);
    batch.nulls = null_none();
    batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    batch.group_bases = row_bases;
    batch.state_layout = layout;
    const auto plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_decimal_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_unaligned_i64(bases[0] + layout.sum_offset), 2);
    CHECK_EQ(load_unaligned_i64(bases[1] + layout.sum_offset), 6);
    CHECK_EQ(load_unaligned_i64(bases[0] + layout.overflow_offset), 0);

    OmniSubOpDecimalStateLayout i128_layout{};
    i128_layout.kind = OMNI_SUBOP_DECIMAL_SUM_I128;
    i128_layout.sum_offset = 10;
    i128_layout.overflow_offset = 26;
    i128_layout.flags_offset = 34;
    i128_layout.empty_mask = 1;
    i128_layout.invalid_mask = 2;
    i128_layout.word_order = OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW;
    i128_layout.state_model = OMNI_SUBOP_DECIMAL_STATE_FLAGS;
    bases[0][34] = 1;
    bases[1][34] = 1;
    OmniSubOpDecimalValueI128 i128_values[2] = {dec(8), dec(-3)};
    OmniSubOpDecimalSumI128Batch i128_batch{};
    i128_batch.rows = rows_all(0, 2);
    i128_batch.values = decimal_i128_flat(i128_values, 2);
    i128_batch.nulls = null_none();
    i128_batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    i128_batch.group_bases = bases;
    i128_batch.state_layout = i128_layout;
    const auto i128_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_decimal_sum_i128_update_v3(
                 &i128_plan, &i128_batch, nullptr), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(load_i128(bases[0], i128_layout).low, 8u);
    CHECK_EQ(load_i128(bases[1], i128_layout).low,
             std::numeric_limits<uint64_t>::max() - 2u);

    alignas(8) unsigned char output_storage[
        2 * sizeof(OmniSubOpDecimalValueI128) + 7]{};
    uint8_t output_nulls[2]{};
    OmniSubOpDecimalSumExtractBatch extract{};
    extract.num_groups = 2;
    extract.group_bases = bases;
    extract.state_layout = i128_layout;
    extract.output.values = reinterpret_cast<OmniSubOpDecimalValueI128*>(
        output_storage + 7);
    extract.output.null_flags = output_nulls;
    const auto extract_plan = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_decimal_sum_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_OK);
    OmniSubOpDecimalValueI128 loaded{};
    std::memcpy(&loaded, output_storage + 7, sizeof(loaded));
    CHECK_EQ(loaded.low, 8u);
    std::memcpy(&loaded, output_storage + 7 +
                 sizeof(OmniSubOpDecimalValueI128), sizeof(loaded));
    CHECK_EQ(loaded.low, std::numeric_limits<uint64_t>::max() - 2u);
}

void test_unaligned_null_count() {
    alignas(8) unsigned char cell[48]{};
    char* base = reinterpret_cast<char*>(cell) + 1;
    base[0] = 1;
    alignas(8) unsigned char null_count_storage[16]{};
    uint64_t* null_count = reinterpret_cast<uint64_t*>(null_count_storage + 3);
    const uint64_t one = 1;
    std::memcpy(null_count, &one, sizeof(one));
    const auto empty = empty_bits(
        0, 1, OMNI_SUBOP_SET_MEANS_EMPTY,
        OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR, null_count);
    int64_t value = 12;
    OmniSubOpSumI64Batch batch{};
    batch.rows = rows_all(0, 1);
    batch.values = i64_flat(&value, 1);
    batch.nulls = null_none();
    batch.state = value_state_single(base, kValueOffset, empty);
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    uint64_t loaded = 99;
    std::memcpy(&loaded, null_count, sizeof(loaded));
    CHECK_EQ(loaded, 0u);
    CHECK_EQ(load_unaligned_i64(base + kValueOffset), 12);
}

} // namespace

int main() {
    test_sum_unaligned_group_single_and_extract();
    test_count_unaligned_group_pointer_and_extract();
    test_min_max_unaligned_state_and_extract();
    test_decimal_unaligned_fields_and_output();
    test_unaligned_null_count();
    std::printf("AggregateV3UnalignedStateTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
