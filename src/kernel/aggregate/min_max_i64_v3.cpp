#include "min_max_i64_v3.hpp"

#include "detail/state_access.hpp"
#include "detail/typed_kernel.hpp"

namespace omni_subop::aggregate::v3::kernel {
namespace detail = omni_subop::aggregate::v3::detail;

namespace {

int32_t validate_plan(
    const OmniSubOpMinMaxI64Plan& plan,
    OmniSubOpAggregatePhase phase) noexcept {
    const int32_t header_status = detail::validate_plan_header(
        plan.header, OMNI_SUBOP_OP_MIN_MAX_I64,
        static_cast<uint16_t>(phase));
    if (header_status != OMNI_SUBOP_AGG_OK) {
        return header_status;
    }
    if ((plan.kind != OMNI_SUBOP_MIN_MAX_MIN &&
         plan.kind != OMNI_SUBOP_MIN_MAX_MAX) ||
        plan.reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return OMNI_SUBOP_AGG_OK;
}

template <OmniSubOpMinMaxKind Kind>
inline bool better(int64_t candidate, int64_t current) noexcept {
    if constexpr (Kind == OMNI_SUBOP_MIN_MAX_MIN) {
        return candidate < current;
    } else {
        return candidate > current;
    }
}

template <OmniSubOpStateMapping Mapping, OmniSubOpMinMaxKind Kind>
class MinMaxStateUpdater {
public:
    using input_type = int64_t;

    explicit MinMaxStateUpdater(
        const OmniSubOpI64ValueStateView& state) noexcept
        : state_(state), base_(state) {}

    int32_t apply(int32_t row, const int64_t& value) noexcept {
        char* const state_base = base_.base(row);
        char* const accumulator = state_base + state_.value_offset;
        if (detail::state_is_empty(state_, state_base)) {
            const int32_t status = detail::mark_state_has_value(
                state_, state_base);
            if (status != OMNI_SUBOP_AGG_OK) {
                return status;
            }
            detail::store_i64_unaligned(accumulator, value);
            return OMNI_SUBOP_AGG_OK;
        }
        if (better<Kind>(
                value, detail::load_i64_unaligned(accumulator))) {
            detail::store_i64_unaligned(accumulator, value);
        }
        return OMNI_SUBOP_AGG_OK;
    }

private:
    const OmniSubOpI64ValueStateView& state_;
    detail::ValueStateBase<Mapping> base_;
};

template <OmniSubOpMinMaxKind Kind>
class MinMaxCandidate {
public:
    using input_type = int64_t;

    int32_t apply(int32_t, const int64_t& value) noexcept {
        if (!has_value_ || better<Kind>(value, candidate_)) {
            candidate_ = value;
            has_value_ = true;
        }
        return OMNI_SUBOP_AGG_OK;
    }

    bool has_value() const noexcept { return has_value_; }
    int64_t candidate() const noexcept { return candidate_; }

private:
    int64_t candidate_ = 0;
    bool has_value_ = false;
};

template <OmniSubOpMinMaxKind Kind>
int32_t apply_single_candidate(
    const OmniSubOpI64ValueStateView& state,
    const MinMaxCandidate<Kind>& candidate) noexcept {
    if (!candidate.has_value()) {
        return OMNI_SUBOP_AGG_OK;
    }
    char* const base = state.single_base;
    char* const accumulator = base + state.value_offset;
    if (detail::state_is_empty(state, base)) {
        const int32_t status = detail::mark_state_has_value(state, base);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        detail::store_i64_unaligned(accumulator, candidate.candidate());
        return OMNI_SUBOP_AGG_OK;
    }
    if (better<Kind>(candidate.candidate(),
                     detail::load_i64_unaligned(accumulator))) {
        detail::store_i64_unaligned(accumulator, candidate.candidate());
    }
    return OMNI_SUBOP_AGG_OK;
}

template <OmniSubOpMinMaxKind Kind>
int32_t dispatch_update(
    const OmniSubOpMinMaxI64Plan& plan,
    const OmniSubOpMinMaxI64Batch& batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    detail::ColumnView<int64_t> column;
    column.layout = batch.values.layout;
    column.values = batch.values.values;
    column.value_count = batch.values.value_count;
    column.dictionary = batch.values.dictionary;
    column.dictionary_count = batch.values.dictionary_count;
    column.reserved = batch.values.reserved;
    switch (batch.state.mapping) {
    case OMNI_SUBOP_STATE_SINGLE: {
        MinMaxCandidate<Kind> candidate;
        const int32_t status = detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, candidate, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        return apply_single_candidate(batch.state, candidate);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        MinMaxStateUpdater<OMNI_SUBOP_STATE_GROUP_BASES, Kind> updater(
            batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

template <OmniSubOpMinMaxKind Kind>
int32_t dispatch_merge(
    const OmniSubOpMinMaxI64Plan& plan,
    const OmniSubOpMinMaxI64MergeBatch& batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    detail::ColumnView<int64_t> column;
    column.layout = batch.partials.layout;
    column.values = batch.partials.values;
    column.value_count = batch.partials.value_count;
    column.dictionary = batch.partials.dictionary;
    column.dictionary_count = batch.partials.dictionary_count;
    column.reserved = batch.partials.reserved;
    switch (batch.state.mapping) {
    case OMNI_SUBOP_STATE_SINGLE: {
        MinMaxCandidate<Kind> candidate;
        const int32_t status = detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, candidate, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        return apply_single_candidate(batch.state, candidate);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        MinMaxStateUpdater<OMNI_SUBOP_STATE_GROUP_BASES, Kind> updater(
            batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

int32_t validate_value_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64Column& values,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpI64ValueStateView& state) noexcept {
    int32_t status = detail::validate_row_window(rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_typed_column(
        values.layout, values.values, values.value_count, values.dictionary,
        values.dictionary_count, values.reserved, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_null_mask(nulls, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_value_state<false>(state, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    return detail::validate_input_aliases(
        values.values, values.value_count, values.dictionary,
        values.dictionary_count, nulls, rows, state);
}

int32_t validate_partial_batch(
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64PartialColumn& partials,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpI64ValueStateView& state) noexcept {
    int32_t status = detail::validate_row_window(rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_typed_column(
        partials.layout, partials.values, partials.value_count,
        partials.dictionary, partials.dictionary_count, partials.reserved,
        rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_null_mask(nulls, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_value_state<false>(state, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    return detail::validate_input_aliases(
        partials.values, partials.value_count, partials.dictionary,
        partials.dictionary_count, nulls, rows, state);
}

} // namespace

int32_t min_max_i64_update(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    const int32_t plan_status = validate_plan(*plan, OMNI_SUBOP_PHASE_RAW_UPDATE);
    if (plan_status != OMNI_SUBOP_AGG_OK) {
        return plan_status;
    }
    if (batch == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const int32_t batch_status = validate_value_batch(
        batch->rows, batch->values, batch->nulls, batch->state);
    if (batch_status != OMNI_SUBOP_AGG_OK) {
        return batch_status;
    }
    if (plan->kind == OMNI_SUBOP_MIN_MAX_MIN) {
        return dispatch_update<OMNI_SUBOP_MIN_MAX_MIN>(*plan, *batch, metrics);
    }
    return dispatch_update<OMNI_SUBOP_MIN_MAX_MAX>(*plan, *batch, metrics);
}

int32_t min_max_i64_merge(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    const int32_t plan_status = validate_plan(*plan, OMNI_SUBOP_PHASE_MERGE);
    if (plan_status != OMNI_SUBOP_AGG_OK) {
        return plan_status;
    }
    if (batch == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const int32_t batch_status = validate_partial_batch(
        batch->rows, batch->partials, batch->nulls, batch->state);
    if (batch_status != OMNI_SUBOP_AGG_OK) {
        return batch_status;
    }
    if (plan->kind == OMNI_SUBOP_MIN_MAX_MIN) {
        return dispatch_merge<OMNI_SUBOP_MIN_MAX_MIN>(*plan, *batch, metrics);
    }
    return dispatch_merge<OMNI_SUBOP_MIN_MAX_MAX>(*plan, *batch, metrics);
}

int32_t min_max_i64_extract(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64ExtractBatch* batch) noexcept {
    if (plan == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    const int32_t plan_status = validate_plan(*plan, OMNI_SUBOP_PHASE_EXTRACT);
    if (plan_status != OMNI_SUBOP_AGG_OK) {
        return plan_status;
    }
    if (batch == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const int32_t batch_status = detail::validate_extract_value_state<false>(
        batch->state, batch->num_groups, batch->output.values,
        batch->output.null_flags, true);
    if (batch_status != OMNI_SUBOP_AGG_OK) {
        return batch_status;
    }
    for (int32_t group = 0; group < batch->num_groups; ++group) {
        char* base = batch->state.group_bases[group];
        const OmniSubOpAggregateLogicalState logical =
            detail::read_logical_state(batch->state.empty_state, base);
        if (logical != OMNI_SUBOP_LOGICAL_STATE_NORMAL) {
            detail::store_i64_unaligned(
                reinterpret_cast<char*>(batch->output.values) +
                    static_cast<size_t>(group) * sizeof(int64_t),
                0);
            batch->output.null_flags[group] = 1;
        } else {
            detail::store_i64_unaligned(
                reinterpret_cast<char*>(batch->output.values) +
                    static_cast<size_t>(group) * sizeof(int64_t),
                detail::load_i64_unaligned(
                    base + batch->state.value_offset));
            batch->output.null_flags[group] = 0;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

} // namespace omni_subop::aggregate::v3::kernel

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_update_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::min_max_i64_update(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_merge_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::min_max_i64_merge(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_extract_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::min_max_i64_extract(plan, batch);
}
