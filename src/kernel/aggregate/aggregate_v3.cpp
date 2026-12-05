#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include "count_v3.hpp"
#include "decimal_sum_v3.hpp"
#include "min_max_i64_v3.hpp"
#include "sum_i64_v3.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr uint64_t kProviderMagic = 0x4F4D4E4953554233ULL;
constexpr uint8_t kBackendMask =
    static_cast<uint8_t>((1u << OMNI_SUBOP_BACKEND_AUTO) |
                         (1u << OMNI_SUBOP_BACKEND_SCALAR));

enum class TypeInput : uint64_t {
    I64 = 1,
    DECIMAL_I64 = 2,
    DECIMAL_I128 = 3,
    DECIMAL_PARTIAL_AOS = 4,
    DECIMAL_PARTIAL_SOA = 5
};

enum class TypeAccumulator : uint64_t {
    I64 = 1,
    I128 = 2
};

uint64_t type_signature(
    TypeInput input,
    TypeAccumulator accumulator,
    uint8_t input_scale = 0,
    uint8_t accumulator_scale = 0,
    uint8_t result_precision = 0) noexcept {
    return (static_cast<uint64_t>(input) & 0xffffULL) |
        ((static_cast<uint64_t>(accumulator) & 0xffffULL) << 16) |
        ((static_cast<uint64_t>(input_scale) & 0xffULL) << 32) |
        ((static_cast<uint64_t>(accumulator_scale) & 0xffULL) << 40) |
        ((static_cast<uint64_t>(result_precision) & 0xffULL) << 48);
}

uint64_t semantic_flags(uint16_t policy, uint32_t features) noexcept {
    return (static_cast<uint64_t>(policy) & 0xffffULL) |
        (static_cast<uint64_t>(kBackendMask) << 16) |
        features;
}

class PlanRecordBase {
public:
    virtual ~PlanRecordBase() = default;
    virtual const OmniSubOpAggregatePlanHeader* header() const noexcept = 0;
};

template <typename Plan>
class PlanRecord final : public PlanRecordBase {
public:
    explicit PlanRecord(const Plan& value) noexcept : plan(value) {}
    const OmniSubOpAggregatePlanHeader* header() const noexcept override {
        return &plan.header;
    }
    Plan plan;
};

} // namespace

struct OmniSubOpAggregateProvider {
    uint64_t magic = kProviderMagic;
    uint32_t abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    std::mutex mutex;
    std::vector<OmniSubOpAggregateCapabilityDesc> capabilities;
    std::unordered_map<const OmniSubOpAggregatePlanHeader*,
                       std::unique_ptr<PlanRecordBase>>
        plans;
};

namespace {

std::mutex& registry_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<const OmniSubOpAggregatePlanHeader*,
                   OmniSubOpAggregateProvider*>&
plan_owners() {
    static std::unordered_map<const OmniSubOpAggregatePlanHeader*,
                              OmniSubOpAggregateProvider*>
        owners;
    return owners;
}

bool valid_flags(uint32_t flags) noexcept {
    return (flags & ~static_cast<uint32_t>(OMNI_SUBOP_PLAN_METRICS)) == 0;
}

int32_t select_backend(
    OmniSubOpBackendPolicy requested,
    OmniSubOpBackendPolicy* selected) noexcept {
    switch (requested) {
    case OMNI_SUBOP_BACKEND_AUTO:
    case OMNI_SUBOP_BACKEND_SCALAR:
        *selected = OMNI_SUBOP_BACKEND_SCALAR;
        return OMNI_SUBOP_AGG_OK;
    case OMNI_SUBOP_BACKEND_SVE:
    case OMNI_SUBOP_BACKEND_NEON:
    case OMNI_SUBOP_BACKEND_AVX2:
    case OMNI_SUBOP_BACKEND_AVX512:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    default:
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
}

void add_capability(
    std::vector<OmniSubOpAggregateCapabilityDesc>* capabilities,
    uint32_t capability_id,
    uint16_t operator_id,
    OmniSubOpAggregatePhase phase,
    uint64_t type,
    uint16_t policy,
    uint32_t features,
    const char* name) {
    OmniSubOpAggregateCapabilityDesc descriptor{};
    descriptor.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    descriptor.capability_id = capability_id;
    descriptor.operator_id = operator_id;
    descriptor.phase = static_cast<uint16_t>(phase);
    descriptor.type_signature = type;
    descriptor.semantic_flags = semantic_flags(policy, features);
    descriptor.name = name;
    capabilities->push_back(descriptor);
}

int32_t validate_provider(
    const OmniSubOpAggregateProvider* provider) noexcept;

template <typename Plan>
int32_t insert_plan(
    OmniSubOpAggregateProvider* provider,
    const Plan& plan,
    const OmniSubOpAggregatePlanHeader** out_header) {
    std::unique_ptr<PlanRecord<Plan>> record(
        new (std::nothrow) PlanRecord<Plan>(plan));
    if (!record) {
        return OMNI_SUBOP_AGG_INTERNAL_ERROR;
    }
    const OmniSubOpAggregatePlanHeader* header = record->header();
    std::lock_guard<std::mutex> registry_lock(registry_mutex());
    std::lock_guard<std::mutex> provider_lock(provider->mutex);
    if (provider->magic != kProviderMagic) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    try {
        provider->plans.emplace(header, std::move(record));
        plan_owners()[header] = provider;
    } catch (const std::bad_alloc&) {
        provider->plans.erase(header);
        plan_owners().erase(header);
        return OMNI_SUBOP_AGG_INTERNAL_ERROR;
    }
    *out_header = header;
    return OMNI_SUBOP_AGG_OK;
}

template <typename Plan, typename Entry>
int32_t make_plan(
    OmniSubOpAggregateProvider* provider,
    const Plan& candidate,
    Entry entry,
    const Plan** out_plan,
    Entry* out_entry) {
    if (provider == nullptr || out_plan == nullptr || out_entry == nullptr ||
        !entry) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    *out_plan = nullptr;
    *out_entry = nullptr;
    const int32_t provider_status = validate_provider(provider);
    if (provider_status != OMNI_SUBOP_AGG_OK) {
        return provider_status;
    }
    const OmniSubOpAggregatePlanHeader* header = nullptr;
    const int32_t status = insert_plan(provider, candidate, &header);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    *out_plan = reinterpret_cast<const Plan*>(header);
    *out_entry = entry;
    return OMNI_SUBOP_AGG_OK;
}

} // namespace

namespace {

int32_t validate_provider(
    const OmniSubOpAggregateProvider* provider) noexcept {
    if (provider == nullptr || provider->magic != kProviderMagic ||
        provider->abi_version != OMNI_SUBOP_AGGREGATE_ABI_VERSION) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return OMNI_SUBOP_AGG_OK;
}


} // namespace

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_abi_version_v3(void) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return static_cast<int32_t>(OMNI_SUBOP_AGGREGATE_ABI_VERSION);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_provider_open_v3(
    OmniSubOpAggregateProvider** provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (provider == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    *provider = nullptr;
    try {
        std::unique_ptr<OmniSubOpAggregateProvider> instance(
            new (std::nothrow) OmniSubOpAggregateProvider());
        if (!instance) {
            return OMNI_SUBOP_AGG_INTERNAL_ERROR;
        }
        instance->capabilities.reserve(25000);
        uint32_t id = 1;
        const uint64_t i64_i64 = type_signature(TypeInput::I64,
                                                TypeAccumulator::I64);
        constexpr uint32_t base_features =
            OMNI_SUBOP_FEATURE_METRICS |
            OMNI_SUBOP_FEATURE_BYTE_SELECTION |
            OMNI_SUBOP_FEATURE_THREE_STATE_LOGICAL_STATE;

        /* int64 SUM. */
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_SUM_WRAP,
            base_features, "sum_i64.raw.wrap");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_SUM_CHECKED,
            base_features, "sum_i64.raw.checked");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_SUM_WRAP,
            base_features, "sum_i64.merge.wrap");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_SUM_CHECKED,
            base_features, "sum_i64.merge.checked");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_SUM_WRAP,
            base_features, "sum_i64.extract.wrap");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_SUM_I64,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_SUM_CHECKED,
            base_features, "sum_i64.extract.checked");

        /* COUNT. */
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_COUNT_ALL,
            base_features, "count.raw.all");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_COUNT_EXPR,
            base_features, "count.raw.expr");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_COUNT_ALL,
            base_features, "count.merge.all");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_COUNT_EXPR,
            base_features, "count.merge.expr");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_COUNT_ALL,
            base_features, "count.extract.all");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_COUNT,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_COUNT_EXPR,
            base_features, "count.extract.expr");

        /* int64 MIN/MAX. */
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_MIN_MAX_MIN,
            base_features, "min_max_i64.raw.min");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_RAW_UPDATE, i64_i64, OMNI_SUBOP_MIN_MAX_MAX,
            base_features, "min_max_i64.raw.max");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_MIN_MAX_MIN,
            base_features, "min_max_i64.merge.min");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_MERGE, i64_i64, OMNI_SUBOP_MIN_MAX_MAX,
            base_features, "min_max_i64.merge.max");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_MIN_MAX_MIN,
            base_features, "min_max_i64.extract.min");
        add_capability(&instance->capabilities, id++, OMNI_SUBOP_OP_MIN_MAX_I64,
            OMNI_SUBOP_PHASE_EXTRACT, i64_i64, OMNI_SUBOP_MIN_MAX_MAX,
            base_features, "min_max_i64.extract.max");

        /* Decimal capabilities enumerate the supported precision/scale
         * matrix so capability identity distinguishes each exact type. */
        for (uint8_t precision = 11; precision <= 38; ++precision) {
            for (uint8_t scale = 0; scale <= 38; ++scale) {
                const uint64_t decimal_raw_types[] = {
                    type_signature(TypeInput::DECIMAL_I64,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I64,
                                   TypeAccumulator::I128, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I128,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I128,
                                   TypeAccumulator::I128, scale, scale, precision)};
                for (uint64_t type : decimal_raw_types) {
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_RAW_UPDATE, type,
                        OMNI_SUBOP_DECIMAL_WRAP_TRACK,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.raw.wrap");
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_RAW_UPDATE, type,
                        OMNI_SUBOP_DECIMAL_STRICT_NULL,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.raw.strict");
                }

                const uint64_t decimal_aos_types[] = {
                    type_signature(TypeInput::DECIMAL_PARTIAL_AOS,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_PARTIAL_AOS,
                                   TypeAccumulator::I128, scale, scale, precision)};
                const uint64_t decimal_soa_types[] = {
                    type_signature(TypeInput::DECIMAL_PARTIAL_SOA,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_PARTIAL_SOA,
                                   TypeAccumulator::I128, scale, scale, precision)};
                for (uint64_t type : decimal_aos_types) {
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_MERGE, type,
                        OMNI_SUBOP_DECIMAL_WRAP_TRACK,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.merge.aos.wrap");
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_MERGE, type,
                        OMNI_SUBOP_DECIMAL_STRICT_NULL,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.merge.aos.strict");
                }
                for (uint64_t type : decimal_soa_types) {
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_MERGE, type,
                        OMNI_SUBOP_DECIMAL_WRAP_TRACK,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_SOA_PARTIAL_MERGE |
                            OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.merge.soa.wrap");
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_MERGE, type,
                        OMNI_SUBOP_DECIMAL_STRICT_NULL,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_SOA_PARTIAL_MERGE |
                            OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.merge.soa.strict");
                }

                const uint64_t decimal_extract_types[] = {
                    type_signature(TypeInput::DECIMAL_I64,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I64,
                                   TypeAccumulator::I128, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I128,
                                   TypeAccumulator::I64, scale, scale, precision),
                    type_signature(TypeInput::DECIMAL_I128,
                                   TypeAccumulator::I128, scale, scale, precision)};
                for (uint64_t type : decimal_extract_types) {
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_EXTRACT, type,
                        OMNI_SUBOP_DECIMAL_WRAP_TRACK,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_PARTIAL_EXTRACT |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.extract.wrap");
                    add_capability(&instance->capabilities, id++,
                        OMNI_SUBOP_OP_SUM_DECIMAL,
                        OMNI_SUBOP_PHASE_EXTRACT, type,
                        OMNI_SUBOP_DECIMAL_STRICT_NULL,
                        base_features |
                            OMNI_SUBOP_FEATURE_DECIMAL_PARTIAL_EXTRACT |
                            OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS,
                        "decimal_sum.extract.strict");
                }
            }
        }

        *provider = instance.release();
        return OMNI_SUBOP_AGG_OK;
    } catch (...) {
        return OMNI_SUBOP_AGG_INTERNAL_ERROR;
    }
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_provider_close_v3(
    OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    const int32_t status = validate_provider(provider);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    {
        std::lock_guard<std::mutex> lock(provider->mutex);
        if (!provider->plans.empty()) {
            return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
        }
        provider->magic = 0;
    }
    delete provider;
    return OMNI_SUBOP_AGG_OK;
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_provider_abi_version_v3(
    const OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return validate_provider(provider) == OMNI_SUBOP_AGG_OK
        ? static_cast<int32_t>(provider->abi_version)
        : OMNI_SUBOP_AGG_INVALID_PLAN;
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_provider_capability_count_v3(
    const OmniSubOpAggregateProvider* provider) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (validate_provider(provider) != OMNI_SUBOP_AGG_OK) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return static_cast<int32_t>(provider->capabilities.size());
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_provider_capabilities_v3(
    const OmniSubOpAggregateProvider* provider,
    const OmniSubOpAggregateCapabilityDesc** capabilities,
    int32_t* capability_count) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (validate_provider(provider) != OMNI_SUBOP_AGG_OK ||
        capabilities == nullptr || capability_count == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    *capabilities = provider->capabilities.data();
    *capability_count = static_cast<int32_t>(provider->capabilities.size());
    return OMNI_SUBOP_AGG_OK;
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_aggregate_plan_release_v3(
    const OmniSubOpAggregatePlanHeader* plan) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    std::lock_guard<std::mutex> registry_lock(registry_mutex());
    const auto owner_it = plan_owners().find(plan);
    if (owner_it == plan_owners().end()) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    OmniSubOpAggregateProvider* provider = owner_it->second;
    std::lock_guard<std::mutex> provider_lock(provider->mutex);
    const auto plan_it = provider->plans.find(plan);
    if (plan_it == provider->plans.end()) {
        plan_owners().erase(owner_it);
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    provider->plans.erase(plan_it);
    plan_owners().erase(owner_it);
    return OMNI_SUBOP_AGG_OK;
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_sum_i64_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((overflow_policy != OMNI_SUBOP_SUM_WRAP &&
         overflow_policy != OMNI_SUBOP_SUM_CHECKED) || !valid_flags(flags)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpSumI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_SUM_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_RAW_UPDATE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.overflow_policy = overflow_policy;
    return make_plan(provider, candidate, &omni_subop_sum_i64_update_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_sum_i64_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64MergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((overflow_policy != OMNI_SUBOP_SUM_WRAP &&
         overflow_policy != OMNI_SUBOP_SUM_CHECKED) || !valid_flags(flags)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpSumI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_SUM_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_MERGE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.overflow_policy = overflow_policy;
    return make_plan(provider, candidate, &omni_subop_sum_i64_merge_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_sum_i64_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpSumOverflowPolicy overflow_policy,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpSumI64Plan** plan,
    OmniSubOpSumI64ExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((overflow_policy != OMNI_SUBOP_SUM_WRAP &&
         overflow_policy != OMNI_SUBOP_SUM_CHECKED) || !valid_flags(flags)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpSumI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_SUM_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_EXTRACT;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.overflow_policy = overflow_policy;
    return make_plan(provider, candidate, &omni_subop_sum_i64_extract_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_count_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountUpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((mode != OMNI_SUBOP_COUNT_ALL && mode != OMNI_SUBOP_COUNT_EXPR) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpCountPlan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_COUNT;
    candidate.header.phase = OMNI_SUBOP_PHASE_RAW_UPDATE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.mode = mode;
    return make_plan(provider, candidate, &omni_subop_count_update_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_count_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((mode != OMNI_SUBOP_COUNT_ALL && mode != OMNI_SUBOP_COUNT_EXPR) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpCountPlan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_COUNT;
    candidate.header.phase = OMNI_SUBOP_PHASE_MERGE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.mode = mode;
    return make_plan(provider, candidate, &omni_subop_count_merge_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_count_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpCountMode mode,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpCountPlan** plan,
    OmniSubOpCountExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((mode != OMNI_SUBOP_COUNT_ALL && mode != OMNI_SUBOP_COUNT_EXPR) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpCountPlan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_COUNT;
    candidate.header.phase = OMNI_SUBOP_PHASE_EXTRACT;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.mode = mode;
    return make_plan(provider, candidate, &omni_subop_count_extract_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_min_max_i64_update_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((kind != OMNI_SUBOP_MIN_MAX_MIN && kind != OMNI_SUBOP_MIN_MAX_MAX) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpMinMaxI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_MIN_MAX_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_RAW_UPDATE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.kind = kind;
    return make_plan(provider, candidate, &omni_subop_min_max_i64_update_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_min_max_i64_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64MergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((kind != OMNI_SUBOP_MIN_MAX_MIN && kind != OMNI_SUBOP_MIN_MAX_MAX) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpMinMaxI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_MIN_MAX_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_MERGE;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.kind = kind;
    return make_plan(provider, candidate, &omni_subop_min_max_i64_merge_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_min_max_i64_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpMinMaxKind kind,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpMinMaxI64Plan** plan,
    OmniSubOpMinMaxI64ExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    if ((kind != OMNI_SUBOP_MIN_MAX_MIN && kind != OMNI_SUBOP_MIN_MAX_MAX) ||
        !valid_flags(flags)) return OMNI_SUBOP_AGG_INVALID_PLAN;
    OmniSubOpBackendPolicy selected{};
    int32_t status = select_backend(backend, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    OmniSubOpMinMaxI64Plan candidate{};
    candidate.header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate.header.operator_id = OMNI_SUBOP_OP_MIN_MAX_I64;
    candidate.header.phase = OMNI_SUBOP_PHASE_EXTRACT;
    candidate.header.backend = selected;
    candidate.header.flags = flags;
    candidate.kind = kind;
    return make_plan(provider, candidate, &omni_subop_min_max_i64_extract_v3,
                     plan, entry);
}

int32_t make_decimal_plan_common(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    OmniSubOpAggregatePhase phase,
    OmniSubOpDecimalSumPlan* candidate,
    OmniSubOpBackendPolicy* selected) noexcept {
    if (provider == nullptr || candidate == nullptr || selected == nullptr ||
        (accumulator_kind != OMNI_SUBOP_DECIMAL_SUM_I64 &&
         accumulator_kind != OMNI_SUBOP_DECIMAL_SUM_I128) ||
        (overflow_policy != OMNI_SUBOP_DECIMAL_WRAP_TRACK &&
         overflow_policy != OMNI_SUBOP_DECIMAL_STRICT_NULL) ||
        result_precision < 11 || result_precision > 38 ||
        input_scale > 38 || accumulator_scale > 38 ||
        input_scale != accumulator_scale || !valid_flags(flags)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    const int32_t backend_status = select_backend(backend, selected);
    if (backend_status != OMNI_SUBOP_AGG_OK) {
        return backend_status;
    }
    *candidate = OmniSubOpDecimalSumPlan{};
    candidate->header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    candidate->header.operator_id = OMNI_SUBOP_OP_SUM_DECIMAL;
    candidate->header.phase = static_cast<uint16_t>(phase);
    candidate->header.backend = *selected;
    candidate->header.flags = flags;
    candidate->accumulator_kind = accumulator_kind;
    candidate->overflow_policy = overflow_policy;
    candidate->result_precision = result_precision;
    candidate->input_scale = input_scale;
    candidate->accumulator_scale = accumulator_scale;
    return OMNI_SUBOP_AGG_OK;
}

#define OMNI_SUBOP_DECIMAL_PLAN_ARGS \
    OmniSubOpAggregateProvider* provider, \
    OmniSubOpDecimalOverflowPolicy overflow_policy, \
    uint8_t result_precision, \
    uint8_t input_scale, \
    uint8_t accumulator_scale, \
    OmniSubOpBackendPolicy backend, \
    uint32_t flags, \
    const OmniSubOpDecimalSumPlan** plan

#define OMNI_SUBOP_DECIMAL_PLAN_BODY(AccKind, Phase, EntryFn, EntryOut) \
    do { \
        if (plan == nullptr || (entry) == nullptr) \
            return OMNI_SUBOP_AGG_INVALID_PLAN; \
        *plan = nullptr; \
        *(entry) = nullptr; \
        OmniSubOpDecimalSumPlan candidate{}; \
        OmniSubOpBackendPolicy selected{}; \
        const int32_t status = make_decimal_plan_common( \
            provider, (AccKind), overflow_policy, result_precision, \
            input_scale, accumulator_scale, backend, flags, (Phase), \
            &candidate, &selected); \
        if (status != OMNI_SUBOP_AGG_OK) return status; \
        return make_plan(provider, candidate, (EntryFn), plan, (EntryOut)); \
    } while (false)

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_i64_update_plan_v3(
    OMNI_SUBOP_DECIMAL_PLAN_ARGS,
    OmniSubOpDecimalSumI64UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    OMNI_SUBOP_DECIMAL_PLAN_BODY(
        OMNI_SUBOP_DECIMAL_SUM_I64, OMNI_SUBOP_PHASE_RAW_UPDATE,
        &omni_subop_decimal_sum_i64_update_v3, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_i128_update_plan_v3(
    OMNI_SUBOP_DECIMAL_PLAN_ARGS,
    OmniSubOpDecimalSumI128UpdateV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    OMNI_SUBOP_DECIMAL_PLAN_BODY(
        OMNI_SUBOP_DECIMAL_SUM_I128, OMNI_SUBOP_PHASE_RAW_UPDATE,
        &omni_subop_decimal_sum_i128_update_v3, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    OmniSubOpDecimalSumPlan candidate{};
    OmniSubOpBackendPolicy selected{};
    const int32_t status = make_decimal_plan_common(
        provider, accumulator_kind, overflow_policy, result_precision,
        input_scale, accumulator_scale, backend, flags, OMNI_SUBOP_PHASE_MERGE,
        &candidate, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    return make_plan(provider, candidate, &omni_subop_decimal_sum_merge_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_soa_merge_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumSoAMergeV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    OmniSubOpDecimalSumPlan candidate{};
    OmniSubOpBackendPolicy selected{};
    const int32_t status = make_decimal_plan_common(
        provider, accumulator_kind, overflow_policy, result_precision,
        input_scale, accumulator_scale, backend, flags, OMNI_SUBOP_PHASE_MERGE,
        &candidate, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    return make_plan(provider, candidate, &omni_subop_decimal_sum_soa_merge_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    OmniSubOpDecimalSumPlan candidate{};
    OmniSubOpBackendPolicy selected{};
    const int32_t status = make_decimal_plan_common(
        provider, accumulator_kind, overflow_policy, result_precision,
        input_scale, accumulator_scale, backend, flags, OMNI_SUBOP_PHASE_EXTRACT,
        &candidate, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    return make_plan(provider, candidate, &omni_subop_decimal_sum_extract_v3,
                     plan, entry);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_provider_create_decimal_sum_partial_extract_plan_v3(
    OmniSubOpAggregateProvider* provider,
    OmniSubOpDecimalSumKind accumulator_kind,
    OmniSubOpDecimalOverflowPolicy overflow_policy,
    uint8_t result_precision,
    uint8_t input_scale,
    uint8_t accumulator_scale,
    OmniSubOpBackendPolicy backend,
    uint32_t flags,
    const OmniSubOpDecimalSumPlan** plan,
    OmniSubOpDecimalSumPartialExtractV3* entry) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    if (plan == nullptr || entry == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    *plan = nullptr;
    *entry = nullptr;
    OmniSubOpDecimalSumPlan candidate{};
    OmniSubOpBackendPolicy selected{};
    const int32_t status = make_decimal_plan_common(
        provider, accumulator_kind, overflow_policy, result_precision,
        input_scale, accumulator_scale, backend, flags, OMNI_SUBOP_PHASE_EXTRACT,
        &candidate, &selected);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    return make_plan(
        provider, candidate, &omni_subop_decimal_sum_partial_extract_v3,
        plan, entry);
}
