#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

using namespace aggregate_v3_test;

struct CounterCells {
    alignas(8) unsigned char bytes[4][16]{};
    char* bases[4]{};
    int64_t* pointers[4]{};

    CounterCells() {
        for (int index = 0; index < 4; ++index) {
            bases[index] = reinterpret_cast<char*>(bytes[index]);
            pointers[index] = reinterpret_cast<int64_t*>(bytes[index] + 8);
        }
    }

    int64_t& value(int32_t group) {
        return *reinterpret_cast<int64_t*>(bytes[group] + 8);
    }
};

OmniSubOpCountBatch make_group_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    char** bases) {
    OmniSubOpCountBatch batch{};
    batch.rows = rows;
    batch.nulls = nulls;
    batch.state = counter_state_group(bases, 8);
    return batch;
}

void test_count_all_ignores_nulls_and_uses_byte_selection() {
    CounterCells cells;
    cells.value(1) = 100;
    char* bases[6]{cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[1], cells.bases[2], cells.bases[2]};
    uint8_t selection[6] = {1, 1, 0, 1, 1, 0};
    uint64_t malformed_nulls[1]{};
    OmniSubOpNullMask ignored{};
    ignored.layout = OMNI_SUBOP_MASK_ROW;
    ignored.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    ignored.bits = malformed_nulls;
    ignored.bit_count = 1;
    ignored.bit_offset = 0;
    ignored.null_row_offset = 0;
    ignored.reserved = 123;
    const auto rows = rows_bytes(0, 6, selection);
    auto batch = make_group_batch(rows, ignored, bases);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                 OMNI_SUBOP_PHASE_RAW_UPDATE,
                                 OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 1);
    CHECK_EQ(cells.value(1), 102);
    CHECK_EQ(cells.value(2), 1);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 4u);
    CHECK_EQ(metrics.null_skipped_rows, 0u);
    CHECK_EQ(metrics.state_updates, 4u);
}

void test_count_expr_all_null_layouts() {
    CounterCells cells;
    char* bases[4]{cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[1]};
    const auto plan = count_plan(OMNI_SUBOP_COUNT_EXPR,
                                 OMNI_SUBOP_PHASE_RAW_UPDATE,
                                 OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};

    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 1);
    auto batch = make_group_batch(
        rows_all(0, 4), null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID), bases);
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 2);
    CHECK_EQ(cells.value(1), 1);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);

    batch = make_group_batch(rows_all(0, 2), null_constant(true), bases);
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 2);
    CHECK_EQ(cells.value(1), 1);
    CHECK_EQ(metrics.selected_rows, 2u);
    CHECK_EQ(metrics.null_skipped_rows, 2u);

    uint64_t null_bits[1]{};
    set_bit(null_bits, 0);
    set_bit(null_bits, 2);
    int32_t dict[4] = {0, 1, 2, 3};
    batch = make_group_batch(
        rows_all(0, 4),
        null_dictionary(null_bits, 8, dict, 4, OMNI_SUBOP_SET_MEANS_VALID),
        bases);
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 4);
    CHECK_EQ(cells.value(1), 1);
    CHECK_EQ(metrics.contributing_rows, 2u);
}

void test_single_and_pointer_state() {
    CounterCells cells;
    cells.value(0) = 5;
    OmniSubOpCountBatch batch{};
    uint64_t selected[1]{};
    set_bit(selected, 0);
    set_bit(selected, 2);
    set_bit(selected, 4);
    batch.rows = rows_bitset(0, 5, selected);
    batch.nulls = null_constant(false);
    batch.state = counter_state_single(cells.bases[0], 8);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                 OMNI_SUBOP_PHASE_RAW_UPDATE,
                                 OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 8);
    CHECK_EQ(metrics.selected_rows, 3u);
    CHECK_EQ(metrics.contributing_rows, 3u);

    int64_t* pointers[4]{cells.pointers[0], cells.pointers[1],
                         cells.pointers[0], cells.pointers[1]};
    OmniSubOpCountBatch pointer_batch{};
    pointer_batch.rows = rows_all(0, 4);
    pointer_batch.nulls = null_none();
    pointer_batch.state = counter_state_pointer(pointers);
    CHECK_EQ(omni_subop_count_update_v3(&plan, &pointer_batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 10);
    CHECK_EQ(cells.value(1), 2);
}

void test_merge_layouts_and_validation() {
    CounterCells cells;
    cells.value(0) = 3;
    cells.value(1) = 9;
    char* bases[4]{cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[1]};
    int64_t values[3] = {2, 4, 1};
    int32_t dictionary[4] = {0, 1, 2, 0};
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 1);
    OmniSubOpCountMergeBatch batch{};
    batch.rows = rows_all(0, 4);
    batch.partials.layout = OMNI_SUBOP_VALUE_DICTIONARY;
    batch.partials.values = values;
    batch.partials.value_count = 3;
    batch.partials.dictionary = dictionary;
    batch.partials.dictionary_count = 4;
    batch.nulls = null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID);
    batch.state = counter_state_group(bases, 8);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                 OMNI_SUBOP_PHASE_MERGE,
                                 OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_count_merge_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 6);
    CHECK_EQ(cells.value(1), 11);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 3u);

    const int64_t constant = 7;
    OmniSubOpCountMergeBatch single{};
    single.rows = rows_all(0, 2);
    single.partials = i64_partial_constant(&constant);
    single.nulls = null_constant(false);
    single.state = counter_state_single(cells.bases[2], 8);
    CHECK_EQ(omni_subop_count_merge_v3(&plan, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(2), 14);
}

void test_negative_partial_and_overflow() {
    CounterCells cells;
    cells.value(0) = 10;
    cells.value(1) = std::numeric_limits<int64_t>::max();
    char* bases[2]{cells.bases[0], cells.bases[1]};
    int64_t negative[2] = {5, -1};
    OmniSubOpCountMergeBatch batch{};
    batch.rows = rows_all(0, 2);
    batch.partials = i64_partial_flat(negative, 2);
    batch.nulls = null_none();
    batch.state = counter_state_group(bases, 8);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                 OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_count_merge_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_FATAL_AFTER_WRITE);
    CHECK_EQ(cells.value(0), 10);
    CHECK_EQ(cells.value(1), std::numeric_limits<int64_t>::max());

    int64_t positive[2] = {1, 1};
    batch.partials = i64_partial_flat(positive, 2);
    CHECK_EQ(omni_subop_count_merge_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), 11);
    CHECK_EQ(cells.value(1), std::numeric_limits<int64_t>::max());

    OmniSubOpCountBatch single{};
    single.rows = rows_all(0, 2);
    single.nulls = null_constant(false);
    single.state = counter_state_single(cells.bases[1], 8);
    const auto raw_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                     OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_count_update_v3(&raw_plan, &single, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(1), std::numeric_limits<int64_t>::max());
}

void test_extract_and_malformed() {
    CounterCells cells;
    cells.value(0) = 0;
    cells.value(1) = 5;
    cells.value(2) = 9;
    char* bases[3]{cells.bases[0], cells.bases[1], cells.bases[2]};
    int64_t output[3]{};
    OmniSubOpCountExtractBatch extract{};
    extract.num_groups = 3;
    extract.state = counter_state_group(bases, 8);
    extract.output.values = output;
    const auto extract_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                         OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_count_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(output[0], 0);
    CHECK_EQ(output[1], 5);
    CHECK_EQ(output[2], 9);

    unsigned char snapshot[16]{};
    std::memcpy(snapshot, cells.bytes[1], sizeof(snapshot));
    int64_t values[3] = {1, 2, 3};
    OmniSubOpCountMergeBatch malformed{};
    malformed.rows = rows_all(0, 2);
    malformed.partials = i64_partial_flat(values, 3);
    malformed.nulls = null_none();
    malformed.state = counter_state_group(bases, 8);
    malformed.state.group_bases = nullptr;
    const auto merge_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                       OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_count_merge_v3(&merge_plan, &malformed, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[1], sizeof(snapshot)) == 0);

    uint64_t nulls[1]{};
    OmniSubOpCountBatch raw{};
    raw.rows = rows_all(0, 2);
    raw.nulls = null_row(nulls, 0);
    raw.state = counter_state_single(cells.bases[0], 8);
    const auto raw_plan = count_plan(OMNI_SUBOP_COUNT_EXPR,
                                     OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_count_update_v3(&raw_plan, &raw, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK_EQ(cells.value(0), 0);
}


void test_review_pointer_and_alias_regressions() {
    CounterCells cells;
    cells.value(0) = 7;
    unsigned char snapshot[16]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    char* bases[1]{cells.bases[0]};

    OmniSubOpNullMask aliasing_nulls{};
    aliasing_nulls.layout = OMNI_SUBOP_MASK_ROW;
    aliasing_nulls.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    aliasing_nulls.bits = reinterpret_cast<uint64_t*>(cells.bases[0] + 8);
    aliasing_nulls.bit_count = 64;
    OmniSubOpCountBatch raw{};
    raw.rows = rows_all(0, 1);
    raw.nulls = aliasing_nulls;
    raw.state = counter_state_single(cells.bases[0], 8);
    const auto expr_plan = count_plan(OMNI_SUBOP_COUNT_EXPR,
                                      OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_count_update_v3(&expr_plan, &raw, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    raw.state = counter_state_group(bases, 8);
    raw.state.group_bases = reinterpret_cast<char* const*>(
        std::numeric_limits<uintptr_t>::max() - 7u);
    CHECK_EQ(omni_subop_count_update_v3(&expr_plan, &raw, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    int64_t* pointers[1]{&cells.value(0)};
    OmniSubOpCountMergeBatch merge{};
    const int64_t partial = 1;
    merge.rows = rows_all(0, 1);
    merge.partials = i64_partial_constant(&partial);
    merge.nulls = null_none();
    merge.state = counter_state_pointer(pointers);
    merge.state.state_pointers = reinterpret_cast<int64_t* const*>(
        std::numeric_limits<uintptr_t>::max() - 7u);
    const auto merge_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                       OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_count_merge_v3(&merge_plan, &merge, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    int64_t output_value = 0;
    OmniSubOpCountExtractBatch extract{};
    extract.num_groups = 1;
    extract.state = counter_state_group(bases, 8);
    extract.state.group_bases = reinterpret_cast<char* const*>(
        std::numeric_limits<uintptr_t>::max() - 7u);
    extract.output.values = &output_value;
    const auto extract_plan = count_plan(OMNI_SUBOP_COUNT_ALL,
                                         OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_count_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
}

void test_empty_metrics() {
    CounterCells cells;
    char* bases[1]{cells.bases[0]};
    auto batch = make_group_batch(rows_all(0, 0), null_row(nullptr, 0), bases);
    const auto plan = count_plan(OMNI_SUBOP_COUNT_EXPR,
                                 OMNI_SUBOP_PHASE_RAW_UPDATE,
                                 OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_count_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(metrics.selected_rows, 0u);
    CHECK_EQ(cells.value(0), 0);
}

} // namespace

int main() {
    test_count_all_ignores_nulls_and_uses_byte_selection();
    test_count_expr_all_null_layouts();
    test_single_and_pointer_state();
    test_merge_layouts_and_validation();
    test_negative_partial_and_overflow();
    test_extract_and_malformed();
    test_review_pointer_and_alias_regressions();
    test_empty_metrics();
    std::printf("AggregateV3CountTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
