#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using namespace aggregate_v3_test;

struct ValueCells {
    alignas(8) unsigned char bytes[4][32]{};
    char* bases[4]{};

    ValueCells() {
        for (int index = 0; index < 4; ++index) {
            bases[index] = reinterpret_cast<char*>(bytes[index]);
            bytes[index][0] = 1;  // SET_MEANS_EMPTY
        }
    }

    int64_t& value(int32_t group) {
        return *reinterpret_cast<int64_t*>(bytes[group] + 8);
    }

    uint8_t& empty_byte(int32_t group) {
        return bytes[group][0];
    }
};

OmniSubOpSumI64Batch make_grouped_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64Column& values,
    const OmniSubOpNullMask& nulls,
    char** bases,
    OmniSubOpAggregateEmptyState empty = empty_bits()) {
    OmniSubOpSumI64Batch batch{};
    batch.rows = rows;
    batch.values = values;
    batch.nulls = nulls;
    batch.state = value_state_group(bases, 8, empty);
    return batch;
}

OmniSubOpSumI64MergeBatch make_grouped_merge(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64PartialColumn& partials,
    const OmniSubOpNullMask& nulls,
    char** bases,
    OmniSubOpAggregateEmptyState empty = empty_bits()) {
    OmniSubOpSumI64MergeBatch batch{};
    batch.rows = rows;
    batch.partials = partials;
    batch.nulls = nulls;
    batch.state = value_state_group(bases, 8, empty);
    return batch;
}

void test_grouped_flat_bitset_offsets_duplicates() {
    ValueCells cells;
    cells.value(1) = 10;
    cells.empty_byte(1) = 0;

    int64_t values[9] = {99, 98, 97, 5, 7, 6, 11, 13, -100};
    char* bases[6]{};
    bases[1] = cells.bases[0];
    bases[2] = cells.bases[1];
    bases[3] = cells.bases[0];
    bases[4] = cells.bases[2];
    bases[5] = cells.bases[1];

    uint64_t selected[1]{};
    set_bit(selected, 1);
    set_bit(selected, 2);
    set_bit(selected, 3);
    set_bit(selected, 5);

    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 3);

    const auto rows = rows_bitset(1, 6, selected, 2);
    const auto column = i64_flat(values, 9);
    const auto mask = null_row(nulls, 16, OMNI_SUBOP_SET_MEANS_VALID);
    auto batch = make_grouped_batch(rows, column, mask, bases);
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 5);
    CHECK_EQ(cells.value(1), 30);
    CHECK_EQ(cells.value(2), 0);
    CHECK_EQ(cells.empty_byte(0), 0);
    CHECK_EQ(cells.empty_byte(1), 0);
    CHECK_EQ(cells.empty_byte(2), 1);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 3u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);
    CHECK_EQ(metrics.state_updates, 3u);
    CHECK_EQ(metrics.backend_id, OMNI_SUBOP_BACKEND_SCALAR);
}

void test_constant_dictionary_and_byte_selection() {
    {
        ValueCells cells;
        const int64_t constant = 42;
        int32_t logical[8]{};
        logical[0] = 0;
        char* bases[8]{cells.bases[0], cells.bases[1], cells.bases[0],
                       cells.bases[1], cells.bases[0], cells.bases[1],
                       cells.bases[0], cells.bases[1]};
        uint8_t selected_bytes[8] = {1, 0, 1, 0, 1, 0, 1, 0};
        const auto rows = rows_bytes(0, 8, selected_bytes);
        const auto batch = make_grouped_batch(
            rows, i64_constant(&constant), null_none(), bases);
        const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                                   OMNI_SUBOP_PHASE_RAW_UPDATE,
                                   OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(cells.value(0), 168);
        CHECK_EQ(cells.value(1), 0);
        CHECK_EQ(metrics.selected_rows, 4u);
        CHECK_EQ(metrics.contributing_rows, 4u);
        CHECK_EQ(metrics.null_skipped_rows, 0u);
    }

    {
        ValueCells cells;
        int64_t dict_values[3] = {5, 9, 11};
        int32_t dictionary[4] = {0, 1, 2, 0};
        char* bases[4]{cells.bases[0], cells.bases[1], cells.bases[0],
                       cells.bases[1]};
        uint64_t null_bits[1]{};
        set_bit(null_bits, 1);
        int32_t null_dict_indices[4] = {0, 1, 2, 3};
        const auto mask = null_dictionary(
            null_bits, 16, null_dict_indices, 4, OMNI_SUBOP_SET_MEANS_VALID);
        const auto rows = rows_all(0, 4);
        const auto column = i64_dictionary(dict_values, 3, dictionary, 4);
        const auto batch = make_grouped_batch(rows, column, mask, bases);
        const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                                   OMNI_SUBOP_PHASE_RAW_UPDATE,
                                   OMNI_SUBOP_PLAN_METRICS);
        OmniSubOpAggregateMetrics metrics{};
        CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(cells.value(0), 0);
        CHECK_EQ(cells.value(1), 9);
        CHECK_EQ(cells.empty_byte(0), 1);
        CHECK_EQ(cells.empty_byte(1), 0);
        CHECK_EQ(metrics.selected_rows, 4u);
        CHECK_EQ(metrics.contributing_rows, 1u);
        CHECK_EQ(metrics.null_skipped_rows, 3u);
    }

    {
        ValueCells cells;
        uint64_t selected[1]{};
        set_bit(selected, 0);
        set_bit(selected, 2);
        set_bit(selected, 4);
        char* bases[5]{cells.bases[0], cells.bases[0], cells.bases[0],
                       cells.bases[0], cells.bases[0]};
        int64_t values[5] = {8, 9, 10, 11, 12};
        const auto rows = rows_bitset(0, 5, selected);
        const auto mask = null_constant(false);
        const auto batch = make_grouped_batch(
            rows, i64_flat(values, 5), mask, bases);
        const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                                   OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_OK);
        CHECK_EQ(cells.value(0), 30);
    }
}

void test_single_state_and_null_count() {
    ValueCells cells;
    int64_t values[4] = {2, 3, 0, 5};
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 2);
    uint64_t null_count = 1;
    const auto empty = empty_bits(
        0, 1, OMNI_SUBOP_SET_MEANS_EMPTY,
        OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR, &null_count);

    OmniSubOpSumI64Batch batch{};
    batch.rows = rows_all(0, 4);
    batch.values = i64_flat(values, 4);
    batch.nulls = null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID);
    batch.state = value_state_single(cells.bases[0], 8, empty);
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 10);
    CHECK_EQ(cells.empty_byte(0), 0);
    CHECK_EQ(null_count, 0u);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 3u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);

    int64_t all_null_values[2] = {100, 200};
    batch.values = i64_flat(all_null_values, 2);
    batch.rows = rows_all(0, 2);
    batch.nulls = null_constant(true);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 10);
    CHECK_EQ(metrics.selected_rows, 2u);
    CHECK_EQ(metrics.contributing_rows, 0u);
    CHECK_EQ(metrics.null_skipped_rows, 2u);
}

void test_merge_grouped_and_single() {
    ValueCells cells;
    cells.value(1) = 100;
    cells.empty_byte(1) = 0;
    int64_t partials[6] = {0, 7, 3, 0, 0, 11};
    uint64_t selected[1]{};
    set_bit(selected, 1);
    set_bit(selected, 2);
    set_bit(selected, 3);
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 2);
    char* bases[5]{nullptr, cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[2]};
    auto batch = make_grouped_merge(
        rows_bitset(1, 5, selected, 0), i64_partial_flat(partials, 6),
        null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID), bases);
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_MERGE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 7);
    CHECK_EQ(cells.value(1), 100);
    CHECK_EQ(metrics.selected_rows, 3u);
    CHECK_EQ(metrics.contributing_rows, 2u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);

    const int64_t constant_partial = 5;
    OmniSubOpSumI64MergeBatch single{};
    single.rows = rows_all(0, 3);
    single.partials = i64_partial_constant(&constant_partial);
    single.nulls = null_constant(false);
    single.state = value_state_single(cells.bases[2], 8, empty_bits());
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&plan, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(2), 15);
}

void test_wrap_checked_and_partial_write() {
    ValueCells cells;
    cells.value(0) = std::numeric_limits<int64_t>::max();
    cells.empty_byte(0) = 0;
    cells.value(1) = std::numeric_limits<int64_t>::max();
    cells.empty_byte(1) = 0;
    int64_t values[2] = {1, 1};
    char* bases[2]{cells.bases[0], cells.bases[1]};

    const auto wrap = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE);
    auto batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 2), null_none(), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&wrap, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::min());

    cells.value(0) = 10;
    const auto checked = sum_plan(OMNI_SUBOP_SUM_CHECKED,
                                  OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 11);

    char* bases2[2]{cells.bases[0], cells.bases[1]};
    batch = make_grouped_batch(
        rows_all(0, 2), i64_flat(values, 2), null_none(), bases2);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &batch, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), 12);
    CHECK_EQ(cells.value(1), std::numeric_limits<int64_t>::max());

    cells.value(0) = 2;
    cells.empty_byte(0) = 0;
    int64_t single_values[3] = {
        std::numeric_limits<int64_t>::max(), 1, 1};
    OmniSubOpSumI64Batch single{};
    single.rows = rows_all(0, 3);
    single.values = i64_flat(single_values, 3);
    single.nulls = null_none();
    single.state = value_state_single(cells.bases[0], 8, empty_bits());
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), 2);
}

void test_checked_single_uses_running_accumulator() {
    ValueCells cells;
    cells.value(0) = -1;
    cells.empty_byte(0) = 0;
    int64_t cancellation_values[2] = {
        std::numeric_limits<int64_t>::max(), 1};

    OmniSubOpSumI64Batch single{};
    single.rows = rows_all(0, 2);
    single.values = i64_flat(cancellation_values, 2);
    single.nulls = null_none();
    single.state = value_state_single(cells.bases[0], 8, empty_bits());
    const auto checked = sum_plan(OMNI_SUBOP_SUM_CHECKED,
                                  OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());
    CHECK_EQ(cells.empty_byte(0), 0);

    // The running accumulator is INT64_MAX, so adding 1 must fail immediately;
    // the following -1 is never replayed to cancel the first row.
    cells.value(0) = std::numeric_limits<int64_t>::max();
    int64_t overflow_values[2] = {1, -1};
    single.values = i64_flat(overflow_values, 2);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    // {1,-2} distinguishes stop-on-first-overflow from a replay that stores
    // the wrapped overflow and then applies the later row.
    int64_t no_replay_values[2] = {1, -2};
    single.values = i64_flat(no_replay_values, 2);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    single.values = i64_flat(overflow_values, 2);
    const auto wrap = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&wrap, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    // The same running state must be carried across separate raw-update calls.
    cells.value(0) = -1;
    int64_t first_cancellation = std::numeric_limits<int64_t>::max();
    single.rows = rows_all(0, 1);
    single.values = i64_flat(&first_cancellation, 1);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max() - 1);
    int64_t second_cancellation = 1;
    single.values = i64_flat(&second_cancellation, 1);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&checked, &single, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    // Merge must use the same running-accumulator rule as raw update.
    cells.value(0) = -1;
    OmniSubOpSumI64MergeBatch single_merge{};
    single_merge.rows = rows_all(0, 2);
    single_merge.partials = i64_partial_flat(cancellation_values, 2);
    single_merge.nulls = null_none();
    single_merge.state = value_state_single(cells.bases[0], 8, empty_bits());
    const auto checked_merge = sum_plan(OMNI_SUBOP_SUM_CHECKED,
                                        OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&checked_merge, &single_merge, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    // Separate merge calls must also continue from the actual running state.
    cells.value(0) = -1;
    int64_t first_merge = std::numeric_limits<int64_t>::max();
    single_merge.rows = rows_all(0, 1);
    single_merge.partials = i64_partial_flat(&first_merge, 1);
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&checked_merge, &single_merge, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max() - 1);
    int64_t second_merge = 1;
    single_merge.partials = i64_partial_flat(&second_merge, 1);
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&checked_merge, &single_merge, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    cells.value(0) = std::numeric_limits<int64_t>::max();
    single_merge.rows = rows_all(0, 2);
    single_merge.partials = i64_partial_flat(overflow_values, 2);
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&checked_merge, &single_merge, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());

    single_merge.partials = i64_partial_flat(no_replay_values, 2);
    CHECK_EQ(omni_subop_sum_i64_merge_v3(&checked_merge, &single_merge, nullptr),
             OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::max());
}

void test_extract_and_tristate() {
    ValueCells cells;
    cells.empty_byte(0) = 1;
    cells.value(1) = -9;
    cells.empty_byte(1) = 0;
    cells.value(2) = 77;
    cells.empty_byte(2) = 1;
    char* bases[3]{cells.bases[0], cells.bases[1], cells.bases[2]};
    int64_t output[3]{};
    uint8_t null_flags[3]{};

    OmniSubOpI64ExtractBatch batch{};
    batch.num_groups = 3;
    batch.state = value_state_group(bases, 8, empty_bits());
    batch.output.values = output;
    batch.output.null_flags = null_flags;
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_sum_i64_extract_v3(&plan, &batch),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(null_flags[0], 1);
    CHECK_EQ(null_flags[1], 0);
    CHECK_EQ(output[1], -9);
    CHECK_EQ(null_flags[2], 1);

    unsigned char enum_cells[2][32]{};
    enum_cells[0][0] = 2;
    enum_cells[1][0] = 1;
    *reinterpret_cast<int64_t*>(enum_cells[0] + 8) = 1234;
    *reinterpret_cast<int64_t*>(enum_cells[1] + 8) = 5678;
    char* enum_bases[2]{reinterpret_cast<char*>(enum_cells[0]),
                        reinterpret_cast<char*>(enum_cells[1])};
    OmniSubOpI64ValueStateView enum_state = value_state_group(
        enum_bases, 8, empty_enum(0, 1, 0, 1, 2));
    int64_t enum_out[2]{};
    uint8_t enum_null[2]{};
    OmniSubOpI64ExtractBatch enum_batch{};
    enum_batch.num_groups = 2;
    enum_batch.state = enum_state;
    enum_batch.output.values = enum_out;
    enum_batch.output.null_flags = enum_null;
    CHECK_EQ(omni_subop_sum_i64_extract_v3(&plan, &enum_batch),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(enum_null[0], 1);
    CHECK_EQ(enum_null[1], 0);
    CHECK_EQ(enum_out[1], 5678);
}

void test_malformed_is_nonmutating() {
    ValueCells cells;
    cells.value(0) = 10;
    cells.empty_byte(0) = 0;
    unsigned char snapshot[32]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    int64_t values[3] = {5, 6, 7};
    int32_t bad_dictionary[3] = {0, 9, 1};
    int64_t dict_values[2] = {1, 2};
    char* bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE);

    auto batch = make_grouped_batch(
        rows_all(0, 3), i64_dictionary(dict_values, 2, bad_dictionary, 3),
        null_none(), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    batch = make_grouped_batch(
        rows_all(0, 3), i64_flat(values, 2), null_none(), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    bases[1] = nullptr;
    batch = make_grouped_batch(
        rows_all(0, 2), i64_flat(values, 3), null_none(), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
    bases[1] = cells.bases[0];

    uint64_t bad_nulls[1]{};
    uint64_t selected[1]{3};
    batch = make_grouped_batch(
        rows_bitset(0, 3, selected), i64_flat(values, 3),
        null_row(bad_nulls, 2), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    auto bad_empty = empty_bits();
    bad_empty.set_mask = 0;
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 3), null_none(), bases, bad_empty);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    batch = make_grouped_batch(
        rows_all(0, 2), i64_flat(values, 3), null_none(), bases);
    batch.rows.end = -1;
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    OmniSubOpSumI64Batch alias{};
    alias.rows = rows_all(0, 1);
    alias.values = i64_flat(&cells.value(0), 1);
    alias.nulls = null_none();
    alias.state = value_state_single(cells.bases[0], 8, empty_bits());
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &alias, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);
}


void test_state_pointer_underflow_and_zero_group_extract() {
    ValueCells cells;
    cells.value(0) = 4;
    cells.empty_byte(0) = 0;
    unsigned char snapshot[32]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    int64_t value = 1;
    int64_t* pointers[1]{&cells.value(0)};
    OmniSubOpSumI64Batch pointer_batch{};
    pointer_batch.rows = rows_all(0, 1);
    pointer_batch.values = i64_flat(&value, 1);
    pointer_batch.nulls = null_none();
    pointer_batch.state.mapping = OMNI_SUBOP_STATE_POINTERS;
    pointer_batch.state.state_pointers = pointers;
    pointer_batch.state.value_offset = 8;
    pointer_batch.state.empty_state = empty_bits();
    auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &pointer_batch, nullptr),
             OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    cells.empty_byte(0) = 1;
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    uint64_t null_count = 0;
    const auto underflow_empty = empty_bits(
        0, 1, OMNI_SUBOP_SET_MEANS_EMPTY,
        OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR, &null_count);
    auto batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(&value, 1), null_none(),
        cells.bases, underflow_empty);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    auto overlap_empty = empty_bits();
    overlap_empty.byte_offset = 8;
    batch.state.empty_state = overlap_empty;
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    unsigned char enum_cell[32]{};
    enum_cell[0] = 2;
    *reinterpret_cast<int64_t*>(enum_cell + 8) = 9;
    char* enum_bases[1]{reinterpret_cast<char*>(enum_cell)};
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(&value, 1), null_none(), enum_bases,
        empty_enum(0, 1, 0, 1, 2));
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE);
    CHECK_EQ(enum_cell[0], 2);

    OmniSubOpI64ExtractBatch empty_extract{};
    empty_extract.num_groups = 0;
    empty_extract.state = value_state_group(cells.bases, 8, empty_bits());
    const auto extract_plan = sum_plan(
        OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_sum_i64_extract_v3(&extract_plan, &empty_extract),
             OMNI_SUBOP_AGG_OK);

    auto wrong_phase = plan;
    wrong_phase.header.phase = OMNI_SUBOP_PHASE_MERGE;
    CHECK_EQ(omni_subop_sum_i64_update_v3(&wrong_phase, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_PLAN);
}


void test_review_regressions_bounds_alias_and_width() {
    ValueCells cells;
    cells.value(0) = 10;
    cells.empty_byte(0) = 0;
    unsigned char snapshot[32]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    int64_t values[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    char* bases[8]{};
    for (int32_t row = 0; row < 8; ++row) {
        bases[row] = cells.bases[0];
    }
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE);

    uint64_t tight_null_bits[1]{};
    auto batch = make_grouped_batch(
        rows_all(0, 8), i64_flat(values, 8),
        null_row(tight_null_bits, 8, OMNI_SUBOP_SET_MEANS_NULL, 1, 0), bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    auto bad_enum = empty_enum(0, 1, 256, 1, 2);
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 8), null_none(), bases, bad_enum);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    unsigned char unknown_enum_cell[32]{};
    unknown_enum_cell[0] = 3;
    *reinterpret_cast<int64_t*>(unknown_enum_cell + 8) = 99;
    char* unknown_base[1]{reinterpret_cast<char*>(unknown_enum_cell)};
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 8), null_none(), unknown_base,
        empty_enum(0, 1, 0, 1, 2));
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK_EQ(unknown_enum_cell[0], 3);

    OmniSubOpNullMask alias_mask{};
    alias_mask.layout = OMNI_SUBOP_MASK_ROW;
    alias_mask.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    alias_mask.bits = reinterpret_cast<uint64_t*>(cells.bases[0]);
    alias_mask.bit_count = 64;
    alias_mask.bit_offset = 0;
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 8), alias_mask, bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    uint64_t null_count = 1;
    batch.state = value_state_single(
        cells.bases[0], 8,
        empty_bits(0, 1, OMNI_SUBOP_SET_MEANS_HAS_VALUE,
                   OMNI_SUBOP_NULL_COUNT_NONE, nullptr));
    batch.rows = rows_all(0, 1);
    batch.values = i64_flat(reinterpret_cast<int64_t*>(&null_count), 1);
    batch.nulls = null_none();
    batch.state.empty_state = empty_bits(
        0, 1, OMNI_SUBOP_SET_MEANS_EMPTY,
        OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR, &null_count);
    cells.empty_byte(0) = 0;
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    char* near_max_bases = reinterpret_cast<char*>(
        std::numeric_limits<uintptr_t>::max() - 7u);
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 8), null_none(), &near_max_bases);
    batch.state.group_bases = reinterpret_cast<char* const*>(near_max_bases);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    uint64_t output_value = 0;
    uint8_t* output_nulls_alias = reinterpret_cast<uint8_t*>(cells.bases[0]);
    OmniSubOpI64ExtractBatch extract{};
    extract.num_groups = 1;
    extract.state = value_state_group(cells.bases, 8, empty_bits());
    extract.output.values = reinterpret_cast<int64_t*>(&output_value);
    extract.output.null_flags = output_nulls_alias;
    const auto extract_plan = sum_plan(
        OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_sum_i64_extract_v3(&extract_plan, &extract),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    uint64_t near_max_null_count = 0;
    auto far_empty = empty_bits(
        0, 1, OMNI_SUBOP_SET_MEANS_EMPTY,
        OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR,
        reinterpret_cast<uint64_t*>(
            std::numeric_limits<uintptr_t>::max() - 7u));
    batch = make_grouped_batch(
        rows_all(0, 1), i64_flat(values, 8), null_none(), bases, far_empty);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    (void)near_max_null_count;
}

void test_native_wide_layouts_rejected_for_i64_column() {
    const OmniSubOpValueLayout layouts[] = {
        OMNI_SUBOP_VALUE_FLAT_NATIVE_I64,
        OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64,
        OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64,
        OMNI_SUBOP_VALUE_FLAT_NATIVE_I128,
        OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128,
        OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128};
    for (OmniSubOpValueLayout layout : layouts) {
        ValueCells cells;
        int64_t value = 7;
        int32_t dictionary[1]{0};
        OmniSubOpI64Column column{};
        column.layout = layout;
        column.values = &value;
        column.value_count = 1;
        const bool dictionary_layout =
            layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64 ||
            layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128;
        column.dictionary = dictionary_layout ? dictionary : nullptr;
        column.dictionary_count = dictionary_layout ? 1 : 0;
        char* bases[1]{cells.bases[0]};
        const auto batch = make_grouped_batch(
            rows_all(0, 1), column, null_none(), bases);
        const auto plan = sum_plan(
            OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_PHASE_RAW_UPDATE);
        CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
                 OMNI_SUBOP_AGG_INVALID_BATCH);
        CHECK_EQ(cells.value(0), 0);
        CHECK_EQ(cells.empty_byte(0), 1);
    }
}

void test_empty_batch_metrics() {
    ValueCells cells;
    int64_t value = 1;
    char* bases[1]{cells.bases[0]};
    auto batch = make_grouped_batch(
        rows_all(0, 0), i64_constant(&value), null_row(nullptr, 0), bases);
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(metrics.selected_rows, 0u);
    CHECK_EQ(metrics.contributing_rows, 0u);
    CHECK_EQ(metrics.null_skipped_rows, 0u);
    CHECK_EQ(cells.empty_byte(0), 1);
}

} // namespace

int main() {
    test_grouped_flat_bitset_offsets_duplicates();
    test_constant_dictionary_and_byte_selection();
    test_single_state_and_null_count();
    test_merge_grouped_and_single();
    test_wrap_checked_and_partial_write();
    test_checked_single_uses_running_accumulator();
    test_extract_and_tristate();
    test_malformed_is_nonmutating();
    test_state_pointer_underflow_and_zero_group_extract();
    test_review_regressions_bounds_alias_and_width();
    test_native_wide_layouts_rejected_for_i64_column();
    test_empty_batch_metrics();
    std::printf("AggregateV3SumI64Test: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
