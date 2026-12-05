#include "AggregateV3TestSupport.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <set>
#include <tuple>
#include <type_traits>

namespace {

using namespace aggregate_v3_test;

#if INTPTR_MAX == INT64_MAX
static_assert(sizeof(OmniSubOpAggregatePlanHeader) == 20, "plan header ABI");
static_assert(sizeof(OmniSubOpAggregateCapabilityDesc) == 40, "cap ABI");
static_assert(sizeof(OmniSubOpRowWindow) == 40, "row window ABI");
static_assert(sizeof(OmniSubOpI64Column) == 40, "i64 column ABI");
static_assert(sizeof(OmniSubOpNullMask) == 56, "null mask ABI");
static_assert(sizeof(OmniSubOpAggregateEmptyState) == 56, "logical state ABI");
static_assert(sizeof(OmniSubOpI64CounterStateView) == 40, "counter view ABI");
static_assert(sizeof(OmniSubOpI64ValueStateView) == 96, "value view ABI");
static_assert(sizeof(OmniSubOpDecimalValueI128) == 16, "decimal i128 ABI");
static_assert(sizeof(OmniSubOpDecimalStateLayout) == 80, "decimal layout ABI");
#endif

static_assert(std::is_standard_layout<OmniSubOpAggregatePlanHeader>::value, "");
static_assert(std::is_standard_layout<OmniSubOpRowWindow>::value, "");
static_assert(std::is_standard_layout<OmniSubOpNullMask>::value, "");
static_assert(std::is_standard_layout<OmniSubOpDecimalSumSoAMergeBatch>::value, "");

void test_enum_values_and_abi_version() {
    CHECK_EQ(OMNI_SUBOP_AGGREGATE_ABI_VERSION, 3u);
    CHECK_EQ(omni_subop_aggregate_abi_version_v3(), 3);
    CHECK_EQ(OMNI_SUBOP_AGG_OK, 0);
    CHECK_EQ(OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE, 1);
    CHECK_EQ(OMNI_SUBOP_AGG_FATAL_AFTER_WRITE, -1);
    CHECK_EQ(OMNI_SUBOP_AGG_INVALID_PLAN, -2);
    CHECK_EQ(OMNI_SUBOP_AGG_INVALID_BATCH, -3);
    CHECK_EQ(OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE, -4);
    CHECK_EQ(OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE, -5);
    CHECK_EQ(OMNI_SUBOP_AGG_INTERNAL_ERROR, -6);
    CHECK_EQ(OMNI_SUBOP_SELECTION_AUTO, 0);
    CHECK_EQ(OMNI_SUBOP_SELECTION_BYTE_ARRAY, 3);
    CHECK_EQ(OMNI_SUBOP_AGGREGATE_STATE_ENUM, 1);
    CHECK_EQ(OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED, 2);
    CHECK_EQ(OMNI_SUBOP_DECIMAL_WORD_LOW_HIGH, 1);
    CHECK_EQ(OMNI_SUBOP_DECIMAL_STATE_ENUM, 1);
    CHECK_EQ(OMNI_SUBOP_VALUE_FLAT_NATIVE_I128, 3);
    CHECK_EQ(OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128, 4);
    CHECK_EQ(OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128, 5);
    CHECK_EQ(OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8, 6);
    CHECK_EQ(OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8, 7);
    CHECK_EQ(OMNI_SUBOP_VALUE_FLAT_NATIVE_I64, 8);
    CHECK_EQ(OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64, 9);
    CHECK_EQ(OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64, 10);
    CHECK_EQ(OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA, 1u << 30);
}

bool has_feature(const OmniSubOpAggregateCapabilityDesc* caps, int count,
                 uint64_t feature) {
    for (int index = 0; index < count; ++index) {
        if ((caps[index].semantic_flags & feature) != 0) {
            return true;
        }
    }
    return false;
}


uint64_t pack_type_signature(
    uint16_t input_kind,
    uint16_t accumulator_kind,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    uint8_t precision) {
    return static_cast<uint64_t>(input_kind) |
        (static_cast<uint64_t>(accumulator_kind) <<
         OMNI_SUBOP_TYPE_ACCUMULATOR_KIND_SHIFT) |
        (static_cast<uint64_t>(input_scale) <<
         OMNI_SUBOP_TYPE_INPUT_SCALE_SHIFT) |
        (static_cast<uint64_t>(accumulator_scale) <<
         OMNI_SUBOP_TYPE_ACCUMULATOR_SCALE_SHIFT) |
        (static_cast<uint64_t>(precision) <<
         OMNI_SUBOP_TYPE_RESULT_PRECISION_SHIFT);
}

void test_capability_type_signatures(const OmniSubOpAggregateCapabilityDesc* caps,
                                     int count) {
    std::set<std::tuple<uint32_t, uint16_t, uint16_t, uint64_t, uint64_t>>
        identities;
    bool exact_raw = false;
    bool exact_soa = false;
    bool exact_partial_extract = false;
    for (int index = 0; index < count; ++index) {
        const auto& cap = caps[index];
        CHECK(identities.emplace(cap.abi_version, cap.operator_id, cap.phase,
                                 cap.type_signature, cap.semantic_flags).second);
        CHECK_EQ(cap.type_signature >> OMNI_SUBOP_TYPE_RESERVED_SHIFT, 0ULL);
        const uint16_t input_kind =
            static_cast<uint16_t>(cap.type_signature & 0xffffULL);
        const uint16_t accumulator_kind = static_cast<uint16_t>(
            (cap.type_signature >> OMNI_SUBOP_TYPE_ACCUMULATOR_KIND_SHIFT) &
            0xffffULL);
        const uint8_t input_scale = static_cast<uint8_t>(
            (cap.type_signature >> OMNI_SUBOP_TYPE_INPUT_SCALE_SHIFT) & 0xffULL);
        const uint8_t accumulator_scale = static_cast<uint8_t>(
            (cap.type_signature >> OMNI_SUBOP_TYPE_ACCUMULATOR_SCALE_SHIFT) &
            0xffULL);
        const uint8_t precision = static_cast<uint8_t>(
            (cap.type_signature >> OMNI_SUBOP_TYPE_RESULT_PRECISION_SHIFT) &
            0xffULL);
        if (cap.operator_id == OMNI_SUBOP_OP_SUM_DECIMAL) {
            CHECK(input_kind >= 2 && input_kind <= 5);
            CHECK(accumulator_kind == 1 || accumulator_kind == 2);
            CHECK(input_scale <= 38);
            CHECK_EQ(input_scale, accumulator_scale);
            CHECK(precision >= 11 && precision <= 38);
            if (input_kind == 2 && accumulator_kind == 2 &&
                input_scale == 2 && precision == 38 &&
                cap.phase == OMNI_SUBOP_PHASE_RAW_UPDATE &&
                (cap.semantic_flags & 0xffffULL) ==
                    OMNI_SUBOP_DECIMAL_WRAP_TRACK) {
                exact_raw = true;
            }
            if (input_kind == 5 && accumulator_kind == 2 &&
                input_scale == 4 && precision == 30 &&
                cap.phase == OMNI_SUBOP_PHASE_MERGE &&
                (cap.semantic_flags &
                 OMNI_SUBOP_FEATURE_DECIMAL_SOA_PARTIAL_MERGE) != 0 &&
                (cap.semantic_flags &
                 OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA) != 0) {
                exact_soa = true;
            }
            if (input_kind == 3 && accumulator_kind == 1 &&
                input_scale == 7 && precision == 25 &&
                cap.phase == OMNI_SUBOP_PHASE_EXTRACT &&
                (cap.semantic_flags &
                 OMNI_SUBOP_FEATURE_DECIMAL_PARTIAL_EXTRACT) != 0) {
                exact_partial_extract = true;
            }
        } else {
            CHECK_EQ(input_scale, 0);
            CHECK_EQ(accumulator_scale, 0);
            CHECK_EQ(precision, 0);
        }
    }
    CHECK_EQ(static_cast<int>(identities.size()), count);
    CHECK(exact_raw);
    CHECK(exact_soa);
    CHECK(exact_partial_extract);
}

void test_provider_capabilities_and_lifecycle() {
    std::printf("TRACE provider lifecycle start\n");
    OmniSubOpAggregateProvider* provider = nullptr;
    CHECK_EQ(omni_subop_aggregate_provider_open_v3(nullptr),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_aggregate_provider_open_v3(&provider),
             OMNI_SUBOP_AGG_OK);
    std::printf("TRACE provider opened\n");
    CHECK(provider != nullptr);
    CHECK_EQ(omni_subop_aggregate_provider_abi_version_v3(provider), 3);

    const int count =
        omni_subop_aggregate_provider_capability_count_v3(provider);
    CHECK(count > 30);
    const OmniSubOpAggregateCapabilityDesc* caps = nullptr;
    int returned = 0;
    CHECK_EQ(omni_subop_aggregate_provider_capabilities_v3(
                 provider, &caps, &returned), OMNI_SUBOP_AGG_OK);
    CHECK_EQ(returned, count);
    CHECK(caps != nullptr);
    for (int index = 0; index < count; ++index) {
        CHECK_EQ(caps[index].abi_version, 3u);
        CHECK(caps[index].operator_id >= OMNI_SUBOP_OP_SUM_I64 &&
              caps[index].operator_id <= OMNI_SUBOP_OP_SUM_DECIMAL);
        CHECK(caps[index].phase >= OMNI_SUBOP_PHASE_RAW_UPDATE &&
              caps[index].phase <= OMNI_SUBOP_PHASE_EXTRACT);
        CHECK(caps[index].capability_id != 0);
        CHECK(caps[index].name != nullptr);
        CHECK((caps[index].semantic_flags & 0xff000000ULL) != 0);
    }
    CHECK(has_feature(caps, count,
        OMNI_SUBOP_FEATURE_DECIMAL_SOA_PARTIAL_MERGE));
    CHECK(has_feature(caps, count,
        OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA));
    CHECK(has_feature(caps, count,
        OMNI_SUBOP_FEATURE_DECIMAL_PARTIAL_EXTRACT));
    CHECK(has_feature(caps, count, OMNI_SUBOP_FEATURE_BYTE_SELECTION));
    CHECK(has_feature(caps, count,
        OMNI_SUBOP_FEATURE_THREE_STATE_LOGICAL_STATE));
    CHECK(has_feature(caps, count,
        OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS));
    test_capability_type_signatures(caps, count);

    const OmniSubOpSumI64Plan* sum_plan = nullptr;
    OmniSubOpSumI64UpdateV3 sum_entry = nullptr;
    CHECK_EQ(omni_subop_provider_create_sum_i64_update_plan_v3(
                 provider, OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_BACKEND_AUTO,
                 OMNI_SUBOP_PLAN_METRICS, &sum_plan, &sum_entry),
             OMNI_SUBOP_AGG_OK);
    CHECK(sum_plan != nullptr);
    CHECK(sum_entry != nullptr);
    CHECK_EQ(sum_plan->header.operator_id, OMNI_SUBOP_OP_SUM_I64);
    CHECK_EQ(sum_plan->header.phase, OMNI_SUBOP_PHASE_RAW_UPDATE);
    CHECK_EQ(sum_plan->header.backend, OMNI_SUBOP_BACKEND_SCALAR);
    CHECK_EQ(omni_subop_aggregate_provider_close_v3(provider),
             OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE);
    CHECK_EQ(omni_subop_aggregate_plan_release_v3(&sum_plan->header),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(omni_subop_aggregate_plan_release_v3(&sum_plan->header),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_aggregate_provider_close_v3(provider),
             OMNI_SUBOP_AGG_OK);
    std::printf("TRACE provider closed\n");
}

void test_all_typed_plan_creation() {
    OmniSubOpAggregateProvider* provider = nullptr;
    CHECK_EQ(omni_subop_aggregate_provider_open_v3(&provider),
             OMNI_SUBOP_AGG_OK);

    const OmniSubOpAggregatePlanHeader* headers[16]{};
    int used = 0;
    {
        const OmniSubOpSumI64Plan* plan = nullptr;
        OmniSubOpSumI64UpdateV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_sum_i64_update_plan_v3(
                     provider, OMNI_SUBOP_SUM_CHECKED,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpSumI64Plan* plan = nullptr;
        OmniSubOpSumI64MergeV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_sum_i64_merge_plan_v3(
                     provider, OMNI_SUBOP_SUM_WRAP,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpSumI64Plan* plan = nullptr;
        OmniSubOpSumI64ExtractV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_sum_i64_extract_plan_v3(
                     provider, OMNI_SUBOP_SUM_WRAP,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpCountPlan* plan = nullptr;
        OmniSubOpCountUpdateV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_count_update_plan_v3(
                     provider, OMNI_SUBOP_COUNT_EXPR,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpCountPlan* plan = nullptr;
        OmniSubOpCountMergeV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_count_merge_plan_v3(
                     provider, OMNI_SUBOP_COUNT_ALL,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpCountPlan* plan = nullptr;
        OmniSubOpCountExtractV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_count_extract_plan_v3(
                     provider, OMNI_SUBOP_COUNT_ALL,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpMinMaxI64Plan* plan = nullptr;
        OmniSubOpMinMaxI64UpdateV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_min_max_i64_update_plan_v3(
                     provider, OMNI_SUBOP_MIN_MAX_MIN,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpMinMaxI64Plan* plan = nullptr;
        OmniSubOpMinMaxI64MergeV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_min_max_i64_merge_plan_v3(
                     provider, OMNI_SUBOP_MIN_MAX_MAX,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpMinMaxI64Plan* plan = nullptr;
        OmniSubOpMinMaxI64ExtractV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_min_max_i64_extract_plan_v3(
                     provider, OMNI_SUBOP_MIN_MAX_MAX,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumI64UpdateV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_decimal_sum_i64_update_plan_v3(
                     provider, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 2,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumI128UpdateV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_decimal_sum_i128_update_plan_v3(
                     provider, OMNI_SUBOP_DECIMAL_STRICT_NULL, 38, 2, 2,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumMergeV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_decimal_sum_merge_plan_v3(
                     provider, OMNI_SUBOP_DECIMAL_SUM_I128,
                     OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 2,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumSoAMergeV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_decimal_sum_soa_merge_plan_v3(
                     provider, OMNI_SUBOP_DECIMAL_SUM_I128,
                     OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 2,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumExtractV3 entry = nullptr;
        CHECK_EQ(omni_subop_provider_create_decimal_sum_extract_plan_v3(
                     provider, OMNI_SUBOP_DECIMAL_SUM_I128,
                     OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 2,
                     OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
                 OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    {
        const OmniSubOpDecimalSumPlan* plan = nullptr;
        OmniSubOpDecimalSumPartialExtractV3 entry = nullptr;
        CHECK_EQ(
            omni_subop_provider_create_decimal_sum_partial_extract_plan_v3(
                provider, OMNI_SUBOP_DECIMAL_SUM_I128,
                OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 2,
                OMNI_SUBOP_BACKEND_SCALAR, 0, &plan, &entry),
            OMNI_SUBOP_AGG_OK);
        headers[used++] = &plan->header;
    }
    CHECK_EQ(used, 15);
    for (int index = 0; index < used; ++index) {
        CHECK(headers[index] != nullptr);
        CHECK_EQ(omni_subop_aggregate_plan_release_v3(headers[index]),
                 OMNI_SUBOP_AGG_OK);
    }
    CHECK_EQ(omni_subop_aggregate_provider_close_v3(provider),
             OMNI_SUBOP_AGG_OK);
}

void test_plan_rejections() {
    OmniSubOpAggregateProvider* provider = nullptr;
    CHECK_EQ(omni_subop_aggregate_provider_open_v3(&provider),
             OMNI_SUBOP_AGG_OK);
    const OmniSubOpSumI64Plan* sum_plan = nullptr;
    OmniSubOpSumI64UpdateV3 sum_entry = nullptr;
    CHECK_EQ(omni_subop_provider_create_sum_i64_update_plan_v3(
                 provider, OMNI_SUBOP_SUM_WRAP, OMNI_SUBOP_BACKEND_SVE,
                 0, &sum_plan, &sum_entry),
             OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE);
    CHECK(sum_plan == nullptr);
    CHECK(sum_entry == nullptr);
    CHECK_EQ(omni_subop_provider_create_sum_i64_update_plan_v3(
                 provider, OMNI_SUBOP_SUM_WRAP,
                 OMNI_SUBOP_BACKEND_SCALAR, 0x80000000u,
                 &sum_plan, &sum_entry),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_provider_create_sum_i64_update_plan_v3(
                 provider, static_cast<OmniSubOpSumOverflowPolicy>(99),
                 OMNI_SUBOP_BACKEND_SCALAR, 0, &sum_plan, &sum_entry),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    const OmniSubOpDecimalSumPlan* decimal_plan_out = nullptr;
    OmniSubOpDecimalSumI128UpdateV3 decimal_entry = nullptr;
    CHECK_EQ(omni_subop_provider_create_decimal_sum_i128_update_plan_v3(
                 provider, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 10, 2, 2,
                 OMNI_SUBOP_BACKEND_SCALAR, 0,
                 &decimal_plan_out, &decimal_entry),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_provider_create_decimal_sum_i128_update_plan_v3(
                 provider, OMNI_SUBOP_DECIMAL_WRAP_TRACK, 38, 2, 3,
                 OMNI_SUBOP_BACKEND_SCALAR, 0,
                 &decimal_plan_out, &decimal_entry),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_aggregate_plan_release_v3(nullptr),
             OMNI_SUBOP_AGG_INVALID_PLAN);
    CHECK_EQ(omni_subop_aggregate_provider_close_v3(provider),
             OMNI_SUBOP_AGG_OK);
    CHECK_EQ(omni_subop_aggregate_provider_close_v3(nullptr),
             OMNI_SUBOP_AGG_INVALID_PLAN);
}


} // namespace

int main() {
    test_enum_values_and_abi_version();
    test_provider_capabilities_and_lifecycle();
    test_all_typed_plan_creation();
    test_plan_rejections();
    std::printf("AggregateV3AbiProviderTest: %d checks, %d failures\n",
                gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
