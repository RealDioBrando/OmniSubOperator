#include "AggregateV3TestSupport.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

using namespace aggregate_v3_test;

constexpr int32_t kBegin = 7;
constexpr int32_t kEnd = 123;
constexpr int32_t kValueOffset = 3;
constexpr int32_t kGroups = 5;
constexpr int32_t kRows = 140;

uint64_t mix(uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
}

struct Fixture {
    alignas(8) unsigned char states[kGroups][32]{};
    char* bases[kGroups]{};
    int64_t initial[kGroups]{};
    uint64_t selected_bits[4]{};
    uint8_t selected_bytes[kRows]{};
    uint64_t row_null_bits[4]{};
    uint64_t dictionary_null_bits[4]{};
    int32_t dictionary_null_indices[kRows + 2]{};
    int64_t values[kRows + 8]{};
    int32_t value_dictionary[kRows + 8]{};
    char* row_bases[kRows]{};

    Fixture() {
        for (int32_t group = 0; group < kGroups; ++group) {
            bases[group] = reinterpret_cast<char*>(states[group]);
            states[group][0] = (group % 2 == 0) ? 1 : 0;
            initial[group] = (group % 2 == 0) ? 0 : (group * 17 - 21);
            *reinterpret_cast<int64_t*>(states[group] + 8) = initial[group];
        }
        for (int32_t row = 0; row < kRows; ++row) {
            row_bases[row] = bases[row % kGroups];
            const uint64_t random = mix(static_cast<uint64_t>(row) + 0x1234u);
            values[row + kValueOffset] = static_cast<int64_t>(random % 1001u) - 500;
            value_dictionary[row + kValueOffset] =
                static_cast<int32_t>((random >> 17) % 9u);
            if ((row & 7) != 0) {
                set_bit(selected_bits, row);
            }
            selected_bytes[row] = static_cast<uint8_t>((random & 3u) != 0);
            if ((row % 5) >= 2) {
                set_bit(row_null_bits, 5 + 2 + row);
            }
            dictionary_null_indices[row + 1] =
                static_cast<int32_t>((random >> 29) % 96u);
            if ((random & 1u) != 0) {
                set_bit(dictionary_null_bits, 3 + dictionary_null_indices[row + 1]);
            }
        }
        set_bit(selected_bits, 2);
        set_bit(selected_bits, 126);
        set_bit(selected_bits, 127);
    }

    void reset() {
        for (int32_t group = 0; group < kGroups; ++group) {
            std::memset(states[group], 0, sizeof(states[group]));
            states[group][0] = (group % 2 == 0) ? 1 : 0;
            *reinterpret_cast<int64_t*>(states[group] + 8) = initial[group];
        }
    }

    int64_t state_value(int32_t group) const {
        return *reinterpret_cast<const int64_t*>(states[group] + 8);
    }
    bool state_empty(int32_t group) const { return (states[group][0] & 1) != 0; }
};

bool selected(const OmniSubOpRowWindow& rows, int32_t row) {
    if (rows.selection_layout == OMNI_SUBOP_SELECTION_ALL) {
        return true;
    }
    if (rows.selection_layout == OMNI_SUBOP_SELECTION_BYTE_ARRAY) {
        return rows.selected_bytes[row] != 0;
    }
    return get_bit(rows.selected_bits, row);
}

bool null_at_reference(const OmniSubOpNullMask& mask, int32_t row) {
    if (mask.layout == OMNI_SUBOP_MASK_NONE) {
        return false;
    }
    if (mask.layout == OMNI_SUBOP_MASK_CONSTANT) {
        return mask.constant_is_null != 0;
    }
    int32_t bit = mask.bit_offset + mask.null_row_offset + row;
    if (mask.layout == OMNI_SUBOP_MASK_DICTIONARY) {
        bit = mask.bit_offset + mask.dictionary[mask.null_row_offset + row];
    }
    const bool set = get_bit(mask.bits, bit);
    return mask.polarity == OMNI_SUBOP_SET_MEANS_NULL ? set : !set;
}

int64_t value_reference(
    const OmniSubOpI64Column& column,
    const OmniSubOpRowWindow& rows,
    int32_t row) {
    if (column.layout == OMNI_SUBOP_VALUE_CONSTANT) {
        return column.values[0];
    }
    const int32_t source = rows.value_row_offset + row;
    if (column.layout == OMNI_SUBOP_VALUE_DICTIONARY) {
        return column.values[column.dictionary[source]];
    }
    return column.values[source];
}

void run_case(int selection_case, int value_case, int null_case) {
    Fixture fixture;
    OmniSubOpRowWindow rows{};
    if (selection_case == 0) {
        rows = rows_all(kBegin, kEnd, kValueOffset);
    } else if (selection_case == 1) {
        rows = rows_bitset(kBegin, kEnd, fixture.selected_bits, kValueOffset);
    } else if (selection_case == 2) {
        for (int32_t row = 0; row < kRows; ++row) {
            fixture.selected_bytes[row] = static_cast<uint8_t>(row % 11 == 0);
        }
        rows = rows_bytes(kBegin, kEnd, fixture.selected_bytes, kValueOffset);
    } else {
        rows = rows_bytes(kBegin, kEnd, fixture.selected_bytes, kValueOffset);
    }

    int64_t constant = 13;
    OmniSubOpI64Column column{};
    if (value_case == 0) {
        column = i64_flat(fixture.values, kRows + 8);
    } else if (value_case == 1) {
        column = i64_constant(&constant);
    } else {
        column = i64_dictionary(fixture.values, 9,
                                fixture.value_dictionary, kRows + 8);
    }

    OmniSubOpNullMask nulls{};
    if (null_case == 0) {
        nulls = null_none();
    } else if (null_case == 1) {
        nulls = null_row(fixture.row_null_bits, kRows + 8,
                         OMNI_SUBOP_SET_MEANS_VALID, 5, 2);
    } else if (null_case == 2) {
        nulls = null_constant((selection_case + value_case) & 1);
    } else {
        nulls = null_dictionary(
            fixture.dictionary_null_bits, 128,
            fixture.dictionary_null_indices, kRows + 2,
            OMNI_SUBOP_SET_MEANS_VALID, 3, 1);
    }

    OmniSubOpSumI64Batch batch{};
    batch.rows = rows;
    batch.values = column;
    batch.nulls = nulls;
    batch.state = value_state_group(fixture.row_bases, 8, empty_bits());
    const auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                               OMNI_SUBOP_PHASE_RAW_UPDATE,
                               OMNI_SUBOP_PLAN_METRICS);
    OmniSubOpAggregateMetrics metrics{};
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, &metrics),
             OMNI_SUBOP_AGG_OK);

    int64_t expected[kGroups]{};
    bool expected_empty[kGroups]{};
    uint64_t selected_rows = 0;
    uint64_t contributing_rows = 0;
    uint64_t null_rows = 0;
    for (int32_t group = 0; group < kGroups; ++group) {
        expected[group] = fixture.initial[group];
        expected_empty[group] = fixture.state_empty(group);
    }
    for (int32_t row = kBegin; row < kEnd; ++row) {
        if (!selected(rows, row)) {
            continue;
        }
        ++selected_rows;
        if (null_at_reference(nulls, row)) {
            ++null_rows;
            continue;
        }
        const int32_t group = row % kGroups;
        const int64_t value = value_reference(column, rows, row);
        if (expected_empty[group]) {
            expected[group] = value;
            expected_empty[group] = false;
        } else {
            expected[group] = static_cast<int64_t>(
                static_cast<uint64_t>(expected[group]) +
                static_cast<uint64_t>(value));
        }
        ++contributing_rows;
    }
    for (int32_t group = 0; group < kGroups; ++group) {
        CHECK_EQ(fixture.state_value(group), expected[group]);
        CHECK_EQ(fixture.state_empty(group), expected_empty[group]);
    }
    CHECK_EQ(metrics.selected_rows, selected_rows);
    CHECK_EQ(metrics.contributing_rows, contributing_rows);
    CHECK_EQ(metrics.null_skipped_rows, null_rows);
}

void test_dense_sparse_offsets_and_all_shapes() {
    for (int selection = 0; selection < 4; ++selection) {
        for (int value = 0; value < 3; ++value) {
            for (int null_layout = 0; null_layout < 4; ++null_layout) {
                run_case(selection, value, null_layout);
            }
        }
    }
}

void test_more_than_two_bitmap_words() {
    std::vector<int64_t> values(kRows + 8, 1);
    std::vector<char*> bases(kRows, nullptr);
    std::array<unsigned char[32], kGroups> states{};
    char* groups[kGroups]{};
    for (int32_t group = 0; group < kGroups; ++group) {
        groups[group] = reinterpret_cast<char*>(states[group]);
        states[group][0] = 1;
    }
    for (int32_t row = 0; row < kRows; ++row) {
        bases[row] = groups[0];
    }
    uint64_t selected[3]{};
    for (int32_t row = 60; row < 130; ++row) {
        set_bit(selected, row);
    }
    auto batch = OmniSubOpSumI64Batch{};
    batch.rows = rows_bitset(60, 130, selected, 0);
    batch.values = i64_flat(values.data(), kRows + 8);
    batch.nulls = null_none();
    batch.state = value_state_group(bases.data(), 8, empty_bits());
    auto plan = sum_plan(OMNI_SUBOP_SUM_WRAP,
                         OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(omni_subop_sum_i64_update_v3(&plan, &batch, nullptr),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(*reinterpret_cast<int64_t*>(states[0] + 8), 70);
}

} // namespace

int main() {
    test_dense_sparse_offsets_and_all_shapes();
    test_more_than_two_bitmap_words();
    std::printf("AggregateV3SelectionStressTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
