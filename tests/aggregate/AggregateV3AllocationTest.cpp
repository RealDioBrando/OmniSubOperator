#include "AggregateV3TestSupport.h"

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
std::atomic<bool> g_track{false};
std::atomic<unsigned long long> g_allocations{0};
} // namespace

void* operator new(std::size_t size) {
    if (g_track.load(std::memory_order_relaxed)) {
        g_allocations.fetch_add(1, std::memory_order_relaxed);
    }
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    return ::operator new(size);
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete[](void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}

namespace {

using namespace aggregate_v3_test;

template <typename Function>
void expect_zero_allocations(Function&& function) {
    g_allocations.store(0, std::memory_order_relaxed);
    g_track.store(true, std::memory_order_relaxed);
    const int32_t status = function();
    g_track.store(false, std::memory_order_relaxed);
    CHECK_EQ(status, OMNI_SUBOP_AGG_OK);
    CHECK_EQ(g_allocations.load(std::memory_order_relaxed), 0ULL);
}

void test_kernel_entries_do_not_allocate() {
    alignas(8) unsigned char value_states[3][32]{};
    char* value_bases[3]{
        reinterpret_cast<char*>(value_states[0]),
        reinterpret_cast<char*>(value_states[1]),
        reinterpret_cast<char*>(value_states[2])};
    for (int32_t group = 0; group < 3; ++group) {
        value_states[group][0] = 1;
    }
    char* row_bases[12]{};
    for (int32_t row = 0; row < 12; ++row) {
        row_bases[row] = value_bases[row % 3];
    }
    int64_t values[12]{};
    for (int32_t row = 0; row < 12; ++row) {
        values[row] = row - 5;
    }
    OmniSubOpSumI64Batch batch{};
    batch.rows = rows_all(0, 12);
    batch.values = i64_flat(values, 12);
    batch.nulls = null_none();
    batch.state = value_state_group(row_bases, 8, empty_bits());
    const auto sum_plan_value = sum_plan(OMNI_SUBOP_SUM_WRAP,
                                   OMNI_SUBOP_PHASE_RAW_UPDATE);
    expect_zero_allocations([&]() {
        return omni_subop_sum_i64_update_v3(&sum_plan_value, &batch, nullptr);
    });

    alignas(8) unsigned char counter_states[3][16]{};
    char* counter_bases[3]{
        reinterpret_cast<char*>(counter_states[0]),
        reinterpret_cast<char*>(counter_states[1]),
        reinterpret_cast<char*>(counter_states[2])};
    char* counter_row_bases[12]{};
    for (int32_t row = 0; row < 12; ++row) {
        counter_row_bases[row] = counter_bases[row % 3];
    }
    OmniSubOpCountBatch count_batch{};
    count_batch.rows = rows_all(0, 12);
    count_batch.nulls = null_none();
    count_batch.state = counter_state_group(counter_row_bases, 8);
    const auto count_plan_value = count_plan(OMNI_SUBOP_COUNT_ALL,
                                       OMNI_SUBOP_PHASE_RAW_UPDATE);
    expect_zero_allocations([&]() {
        return omni_subop_count_update_v3(&count_plan_value, &count_batch, nullptr);
    });

    for (int32_t group = 0; group < 3; ++group) {
        value_states[group][0] = 1;
    }
    OmniSubOpMinMaxI64Batch minmax_batch{};
    minmax_batch.rows = rows_all(0, 12);
    minmax_batch.values = i64_flat(values, 12);
    minmax_batch.nulls = null_none();
    minmax_batch.state = value_state_group(row_bases, 8, empty_bits());
    const auto minmax_plan_value = minmax_plan(OMNI_SUBOP_MIN_MAX_MIN,
                                         OMNI_SUBOP_PHASE_RAW_UPDATE);
    expect_zero_allocations([&]() {
        return omni_subop_min_max_i64_update_v3(
            &minmax_plan_value, &minmax_batch, nullptr);
    });

    alignas(16) unsigned char decimal_states[2][64]{};
    char* decimal_bases[2]{
        reinterpret_cast<char*>(decimal_states[0]),
        reinterpret_cast<char*>(decimal_states[1])};
    decimal_states[0][24] = 1;
    decimal_states[1][24] = 1;
    const auto decimal_layout =
        decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I64);
    OmniSubOpDecimalSumI64Batch decimal_batch{};
    decimal_batch.rows = rows_all(0, 12);
    decimal_batch.values = decimal_i64_flat(values, 12);
    decimal_batch.nulls = null_none();
    decimal_batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    char* decimal_row_bases[12]{};
    for (int32_t row = 0; row < 12; ++row) {
        decimal_row_bases[row] = decimal_bases[row % 2];
    }
    decimal_batch.group_bases = decimal_row_bases;
    decimal_batch.state_layout = decimal_layout;
    const auto decimal_plan_value = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    expect_zero_allocations([&]() {
        return omni_subop_decimal_sum_i64_update_v3(
            &decimal_plan_value, &decimal_batch, nullptr);
    });

    struct NativeWords {
        uint64_t low;
        uint64_t high;
    };
    alignas(16) unsigned char native_i128_states[64]{};
    native_i128_states[24] = 1;
    alignas(16) unsigned char native_i128_value[16 + 1]{};
    NativeWords native_words{5u, 0u};
    std::memcpy(native_i128_value + 1, &native_words, sizeof(native_words));
    char* native_groups[1]{reinterpret_cast<char*>(native_i128_states)};
    OmniSubOpDecimalI128Column native_column{};
    native_column.layout = OMNI_SUBOP_VALUE_FLAT_NATIVE_I128;
    native_column.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
        native_i128_value + 1);
    native_column.value_count = 1;
    OmniSubOpDecimalSumI128Batch native_batch{};
    native_batch.rows = rows_all(0, 1);
    native_batch.values = native_column;
    native_batch.nulls = null_none();
    native_batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
    native_batch.group_bases = native_groups;
    native_batch.state_layout =
        decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    const auto native_plan_value = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_RAW_UPDATE);
    expect_zero_allocations([&]() {
        return omni_subop_decimal_sum_i128_update_v3(
            &native_plan_value, &native_batch, nullptr);
    });

    alignas(16) unsigned char packed_state[64]{};
    packed_state[24] = 1;
    alignas(16) unsigned char packed_sums[2 * 16 + 1]{};
    NativeWords packed_words[2]{{10u, 0u}, {20u, 0u}};
    std::memcpy(packed_sums + 1, packed_words, sizeof(packed_words));
    alignas(8) unsigned char packed_flags[12]{};
    int64_t packed_overflow = 0;
    OmniSubOpDecimalSumSoAMergeBatch packed_batch{};
    packed_batch.rows = rows_all(0, 2);
    packed_batch.nulls = null_none();
    packed_batch.sums.layout = OMNI_SUBOP_VALUE_FLAT_NATIVE_I128;
    packed_batch.sums.values = reinterpret_cast<const OmniSubOpDecimalValueI128*>(
        packed_sums + 1);
    packed_batch.sums.value_count = 2;
    packed_batch.sum_nulls = null_none();
    packed_batch.empty_flags.layout = OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8;
    packed_batch.empty_flags.values = packed_flags + 1;
    packed_batch.empty_flags.value_count = 2;
    packed_batch.empty_flags.reserved = 63;
    packed_batch.empty_nulls = null_none();
    packed_batch.empty_value_row_offset = 0;
    packed_batch.invalid_flags.layout = OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8;
    packed_batch.invalid_flags.values = packed_flags + 1;
    packed_batch.invalid_flags.value_count = 2;
    packed_batch.invalid_flags.reserved = 63;
    packed_batch.invalid_nulls = null_none();
    packed_batch.invalid_value_row_offset = 0;
    packed_batch.overflows.layout = OMNI_SUBOP_VALUE_CONSTANT;
    packed_batch.overflows.values = &packed_overflow;
    packed_batch.overflows.value_count = 1;
    packed_batch.overflow_nulls = null_none();
    packed_batch.overflow_value_row_offset = 0;
    packed_batch.state_mapping = OMNI_SUBOP_STATE_SINGLE;
    packed_batch.single_base = reinterpret_cast<char*>(packed_state);
    packed_batch.state_layout =
        decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
    const auto packed_plan_value = decimal_plan(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
        OMNI_SUBOP_PHASE_MERGE);
    expect_zero_allocations([&]() {
        return omni_subop_decimal_sum_soa_merge_v3(
            &packed_plan_value, &packed_batch, nullptr);
    });

    auto run_native_i64_shape = [&](OmniSubOpValueLayout layout,
                                    const int64_t* values,
                                    int32_t value_count,
                                    const int32_t* dictionary,
                                    int32_t dictionary_count,
                                    int32_t value_row_offset) {
        alignas(16) unsigned char state[64]{};
        state[24] = 1;
        char* groups[2]{reinterpret_cast<char*>(state),
                        reinterpret_cast<char*>(state)};
        uint8_t empty = 0;
        OmniSubOpDecimalSumSoAMergeBatch batch{};
        batch.rows = rows_all(0, 2, value_row_offset);
        batch.nulls = null_none();
        batch.sums.layout = layout;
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
        batch.invalid_nulls = null_none();
        batch.overflow_nulls = null_none();
        batch.state_mapping = OMNI_SUBOP_STATE_GROUP_BASES;
        batch.group_bases = groups;
        batch.state_layout =
            decimal_flags_layout(OMNI_SUBOP_DECIMAL_SUM_I128);
        const auto plan = decimal_plan(
            OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_DECIMAL_WRAP_TRACK,
            OMNI_SUBOP_PHASE_MERGE);
        expect_zero_allocations([&]() {
            return omni_subop_decimal_sum_soa_merge_v3(
                &plan, &batch, nullptr);
        });
    };

    int64_t native_i64_flat[3]{5, -7, 11};
    run_native_i64_shape(OMNI_SUBOP_VALUE_FLAT_NATIVE_I64,
                         native_i64_flat, 3, nullptr, 0, 0);
    int64_t native_i64_constant = -4;
    run_native_i64_shape(OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64,
                         &native_i64_constant, 1, nullptr, 0, 0);
    int64_t native_i64_dictionary_values[2]{-3, 9};
    int32_t native_i64_dictionary[2]{1, 0};
    run_native_i64_shape(OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64,
                         native_i64_dictionary_values, 2,
                         native_i64_dictionary, 2, 0);
}

} // namespace

int main() {
    test_kernel_entries_do_not_allocate();
    std::printf("AggregateV3AllocationTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
