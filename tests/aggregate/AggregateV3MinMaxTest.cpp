#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace {

using namespace aggregate_v3_test;

struct ValueCells {
    alignas(8) unsigned char bytes[4][32]{};
    char* bases[4]{};

    ValueCells() {
        for (int index = 0; index < 4; ++index) {
            bases[index] = reinterpret_cast<char*>(bytes[index]);
            bytes[index][0] = 1;
        }
    }
    int64_t& value(int32_t group) {
        return *reinterpret_cast<int64_t*>(bytes[group] + 8);
    }
    uint8_t& empty_byte(int32_t group) { return bytes[group][0]; }
};

OmniSubOpMinMaxI64Batch make_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64Column& values,
    const OmniSubOpNullMask& nulls,
    char** bases) {
    OmniSubOpMinMaxI64Batch batch{};
    batch.rows = rows;
    batch.values = values;
    batch.nulls = nulls;
    batch.state = value_state_group(bases, 8, empty_bits());
    return batch;
}

void test_grouped_min_max_and_sparse() {
    ValueCells cells;
    cells.value(1) = 4;
    cells.empty_byte(1) = 0;
    int64_t values[8] = {0, 0, 0, 7, -3, 100, 12, 0};
    char* bases[5]{nullptr, cells.bases[0], cells.bases[1], cells.bases[0],
                   cells.bases[1]};
    uint64_t selected[1]{};
    set_bit(selected, 1);
    set_bit(selected, 2);
    set_bit(selected, 3);
    set_bit(selected, 4);
    uint64_t nulls[1]{};
    nulls[0] = ~0ULL;
    clear_bit(nulls, 3);
    auto rows = rows_bitset(1, 5, selected, 2);
    auto mask = null_row(nulls, 8, OMNI_SUBOP_SET_MEANS_VALID);
    OmniSubOpI64Column column = i64_flat(values, 8);

    auto min_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                                OMNI_SUBOP_PHASE_RAW_UPDATE,
                                OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    auto batch = make_batch(rows, column, mask, bases);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&min_plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), 7);
    CHECK_EQ(cells.value(1), -3);
    CHECK_EQ(metrics.selected_rows, 4u);
    CHECK_EQ(metrics.contributing_rows, 3u);
    CHECK_EQ(metrics.null_skipped_rows, 1u);

    ValueCells max_cells;
    max_cells.value(1) = 4;
    max_cells.empty_byte(1) = 0;
    char* max_bases[5]{nullptr, max_cells.bases[0], max_cells.bases[1],
                       max_cells.bases[0], max_cells.bases[1]};
    auto max_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MAX,
                                OMNI_SUBOP_PHASE_RAW_UPDATE);
    batch = make_batch(rows, column, mask, max_bases);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&max_plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(max_cells.value(0), 7);
    CHECK_EQ(max_cells.value(1), 12);
}

void test_constant_dictionary_byte_and_extremes() {
    ValueCells cells;
    const int64_t constant = std::numeric_limits<int64_t>::min();
    uint8_t selection[5] = {1, 0, 1, 1, 0};
    char* bases[5]{cells.bases[0], cells.bases[0], cells.bases[1],
                   cells.bases[1], cells.bases[1]};
    auto batch = make_batch(rows_bytes(0, 5, selection),
                            i64_constant(&constant), null_none(), bases);
    auto plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                            OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), std::numeric_limits<int64_t>::min());
    CHECK_EQ(cells.value(1), std::numeric_limits<int64_t>::min());

    ValueCells max_cells;
    int64_t max_constant = std::numeric_limits<int64_t>::max();
    char* max_bases[1]{max_cells.bases[0]};
    auto max_batch = make_batch(rows_bytes(0, 1, selection),
                                i64_constant(&max_constant), null_none(),
                                max_bases);
    auto max_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MAX,
                                OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(
                 &max_plan, &max_batch, nullptr), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(max_cells.value(0), std::numeric_limits<int64_t>::max());

    ValueCells dict_cells;
    int64_t dict_values[3] = {9, 2, 15};
    int32_t dictionary[4] = {0, 1, 2, 0};
    uint64_t null_bits[1]{};
    set_bit(null_bits, 2);
    char* dict_bases[4]{dict_cells.bases[0], dict_cells.bases[0],
                        dict_cells.bases[0], dict_cells.bases[0]};
    auto dict_batch = make_batch(
        rows_all(0, 4), i64_dictionary(dict_values, 3, dictionary, 4),
        null_row(null_bits, 8, OMNI_SUBOP_SET_MEANS_NULL), dict_bases);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(
                 &plan, &dict_batch, nullptr), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(dict_cells.value(0), 2);
}

void test_single_and_merge() {
    ValueCells cells;
    cells.value(0) = 20;
    cells.empty_byte(0) = 0;
    int64_t values[4] = {10, 30, -5, 8};
    OmniSubOpMinMaxI64Batch single{};
    single.rows = rows_all(0, 4);
    single.values = i64_flat(values, 4);
    single.nulls = null_none();
    single.state = value_state_single(cells.bases[0], 8, empty_bits());
    auto min_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                                OMNI_SUBOP_PHASE_RAW_UPDATE,
                                OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&min_plan, &single, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(cells.value(0), -5);
    CHECK_EQ(metrics.contributing_rows, 4u);

    ValueCells merge_cells;
    merge_cells.value(1) = 15;
    merge_cells.empty_byte(1) = 0;
    int64_t partials[4] = {9, 2, 7, 30};
    char* bases[4]{merge_cells.bases[0], merge_cells.bases[1],
                   merge_cells.bases[0], merge_cells.bases[1]};
    OmniSubOpMinMaxI64MergeBatch merge{};
    merge.rows = rows_all(0, 4);
    merge.partials = i64_partial_flat(partials, 4);
    merge.nulls = null_constant(false);
    merge.state = value_state_group(bases, 8, empty_bits());
    auto max_plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MAX,
                                OMNI_SUBOP_PHASE_MERGE);
    CHECK_EQ(omni_subop_min_max_i64_merge_v3(&max_plan, &merge, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(merge_cells.value(0), 9);
    CHECK_EQ(merge_cells.value(1), 30);
}

void test_extract_and_tristate() {
    ValueCells cells;
    cells.empty_byte(0) = 1;
    cells.value(1) = 11;
    cells.empty_byte(1) = 0;
    cells.value(2) = 22;
    cells.empty_byte(2) = 1;
    char* bases[3]{cells.bases[0], cells.bases[1], cells.bases[2]};
    int64_t output[3]{};
    uint8_t null_flags[3]{};
    OmniSubOpMinMaxI64ExtractBatch batch{};
    batch.num_groups = 3;
    batch.state = value_state_group(bases, 8, empty_bits());
    batch.output.values = output;
    batch.output.null_flags = null_flags;
    auto plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MAX,
                            OMNI_SUBOP_PHASE_EXTRACT);
    CHECK_EQ(omni_subop_min_max_i64_extract_v3(&plan, &batch),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(null_flags[0], 1);
    CHECK_EQ(null_flags[1], 0);
    CHECK_EQ(output[1], 11);
    CHECK_EQ(null_flags[2], 1);

    unsigned char enum_cells[2][16]{};
    enum_cells[0][0] = 2;
    enum_cells[1][0] = 1;
    *reinterpret_cast<int64_t*>(enum_cells[0] + 8) = 999;
    *reinterpret_cast<int64_t*>(enum_cells[1] + 8) = 1000;
    char* enum_bases[2]{reinterpret_cast<char*>(enum_cells[0]),
                        reinterpret_cast<char*>(enum_cells[1])};
    batch.num_groups = 2;
    batch.state = value_state_group(
        enum_bases, 8, empty_enum(0, 1, 0, 1, 2));
    CHECK_EQ(omni_subop_min_max_i64_extract_v3(&plan, &batch),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(null_flags[0], 1);
    CHECK_EQ(null_flags[1], 0);
    CHECK_EQ(output[1], 1000);
}

void test_malformed_and_overflow_state() {
    ValueCells cells;
    cells.value(0) = 10;
    cells.empty_byte(0) = 0;
    unsigned char snapshot[32]{};
    std::memcpy(snapshot, cells.bytes[0], sizeof(snapshot));
    int64_t values[3] = {1, 2, 3};
    int32_t bad_dictionary[3] = {0, 5, 1};
    char* bases[3]{cells.bases[0], cells.bases[0], cells.bases[0]};
    auto plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                            OMNI_SUBOP_PHASE_RAW_UPDATE);
    auto batch = make_batch(
        rows_all(0, 3), i64_dictionary(values, 2, bad_dictionary, 3),
        null_none(), bases);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_INVALID_BATCH);
    CHECK(std::memcmp(snapshot, cells.bytes[0], sizeof(snapshot)) == 0);

    unsigned char enum_cell[16]{};
    enum_cell[0] = 2;
    *reinterpret_cast<int64_t*>(enum_cell + 8) = 5;
    char* enum_base[1]{reinterpret_cast<char*>(enum_cell)};
    batch = make_batch(
        rows_all(0, 1), i64_flat(values, 3), null_none(), enum_base);
    batch.state.empty_state = empty_enum(0, 1, 0, 1, 2);
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE);
    CHECK_EQ(enum_cell[0], 2);
}

void test_empty_metrics() {
    ValueCells cells;
    int64_t value = 1;
    char* bases[1]{cells.bases[0]};
    auto batch = make_batch(rows_all(0, 0), i64_constant(&value),
                            null_row(nullptr, 0), bases);
    auto plan = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                            OMNI_SUBOP_PHASE_RAW_UPDATE,
                            OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_min_max_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(metrics.selected_rows, 0u);
    CHECK_EQ(cells.empty_byte(0), 1);
}

} // namespace

int main() {
    test_grouped_min_max_and_sparse();
    test_constant_dictionary_byte_and_extremes();
    test_single_and_merge();
    test_extract_and_tristate();
    test_malformed_and_overflow_state();
    test_empty_metrics();
    std::printf("AggregateV3MinMaxTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
