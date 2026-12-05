#include "sum_i64_v3.hpp"

#include "detail/i64_arithmetic.hpp"
#include "detail/state_access.hpp"
#include "detail/typed_kernel.hpp"

namespace omni_subop::aggregate::v3::kernel {
namespace detail = omni_subop::aggregate::v3::detail;

namespace {

int32_t validate_plan(
    const OmniSubOpSumI64Plan& plan,
    OmniSubOpAggregatePhase phase) noexcept {
    const int32_t header_status = detail::validate_plan_header(
        plan.header, OMNI_SUBOP_OP_SUM_I64,
        static_cast<uint16_t>(phase));
    if (header_status != OMNI_SUBOP_AGG_OK) {
        return header_status;
    }
    if ((plan.overflow_policy != OMNI_SUBOP_SUM_WRAP &&
         plan.overflow_policy != OMNI_SUBOP_SUM_CHECKED) ||
        plan.reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return OMNI_SUBOP_AGG_OK;
}

template <OmniSubOpStateMapping Mapping, OmniSubOpSumOverflowPolicy Policy>
class SumStateUpdater {
public:
    using input_type = int64_t;

    explicit SumStateUpdater(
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
        const int64_t current = detail::load_i64_unaligned(accumulator);
        if constexpr (Policy == OMNI_SUBOP_SUM_WRAP) {
            detail::store_i64_unaligned(
                accumulator, detail::wrap_add_i64(current, value));
            return OMNI_SUBOP_AGG_OK;
        } else {
            int64_t result = 0;
            if (!detail::checked_add_i64(current, value, &result)) {
                return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
            }
            detail::store_i64_unaligned(accumulator, result);
            return OMNI_SUBOP_AGG_OK;
        }
    }

private:
    const OmniSubOpI64ValueStateView& state_;
    detail::ValueStateBase<Mapping> base_;
};

template <OmniSubOpSumOverflowPolicy Policy>
class SumDeltaUpdater {
public:
    using input_type = int64_t;

    int32_t apply(int32_t, const int64_t& value) noexcept {
        if constexpr (Policy == OMNI_SUBOP_SUM_WRAP) {
            delta_ = detail::wrap_add_i64(delta_, value);
            has_value_ = true;
            return OMNI_SUBOP_AGG_OK;
        } else {
            int64_t next = 0;
            if (!detail::checked_add_i64(delta_, value, &next)) {
                return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
            }
            delta_ = next;
            has_value_ = true;
            return OMNI_SUBOP_AGG_OK;
        }
    }

    bool has_value() const noexcept { return has_value_; }
    int64_t delta() const noexcept { return delta_; }

private:
    int64_t delta_ = 0;
    bool has_value_ = false;
};

template <OmniSubOpSumOverflowPolicy Policy>
int32_t apply_single_delta(
    const OmniSubOpI64ValueStateView& state,
    const SumDeltaUpdater<Policy>& delta) noexcept {
    if (!delta.has_value()) {
        return OMNI_SUBOP_AGG_OK;
    }
    char* const base = state.single_base;
    char* const accumulator = base + state.value_offset;
    if (detail::state_is_empty(state, base)) {
        const int32_t status = detail::mark_state_has_value(state, base);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        detail::store_i64_unaligned(accumulator, delta.delta());
        return OMNI_SUBOP_AGG_OK;
    }
    const int64_t current = detail::load_i64_unaligned(accumulator);
    if constexpr (Policy == OMNI_SUBOP_SUM_WRAP) {
        detail::store_i64_unaligned(
            accumulator, detail::wrap_add_i64(current, delta.delta()));
        return OMNI_SUBOP_AGG_OK;
    } else {
        int64_t result = 0;
        if (!detail::checked_add_i64(current, delta.delta(), &result)) {
            return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
        }
        detail::store_i64_unaligned(accumulator, result);
        return OMNI_SUBOP_AGG_OK;
    }
}

template <OmniSubOpSumOverflowPolicy Policy>
int32_t dispatch_update(
    const OmniSubOpSumI64Plan& plan,
    const OmniSubOpSumI64Batch& batch,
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
        SumDeltaUpdater<Policy> delta;
        const int32_t status = detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, delta, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        return apply_single_delta(batch.state, delta);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        SumStateUpdater<OMNI_SUBOP_STATE_GROUP_BASES, Policy> updater(batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

int32_t validate_update_batch(
    const OmniSubOpSumI64Batch& batch) noexcept {
    int32_t status = detail::validate_row_window(batch.rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_typed_column(
        batch.values.layout, batch.values.values, batch.values.value_count,
        batch.values.dictionary, batch.values.dictionary_count,
        batch.values.reserved, batch.rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_null_mask(batch.nulls, batch.rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_value_state<false>(batch.state, batch.rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    return detail::validate_input_aliases(
        batch.values.values, batch.values.value_count,
        batch.values.dictionary, batch.values.dictionary_count,
        batch.nulls, batch.rows, batch.state);
}

template <OmniSubOpSumOverflowPolicy Policy>
int32_t dispatch_merge(
    const OmniSubOpSumI64Plan& plan,
    const OmniSubOpSumI64MergeBatch& batch,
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
        SumDeltaUpdater<Policy> delta;
        const int32_t status = detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, delta, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        return apply_single_delta(batch.state, delta);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        SumStateUpdater<OMNI_SUBOP_STATE_GROUP_BASES, Policy> updater(batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

} // namespace

int32_t sum_i64_update(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64Batch* batch,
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
    const int32_t batch_status = validate_update_batch(*batch);
    if (batch_status != OMNI_SUBOP_AGG_OK) {
        return batch_status;
    }
    if (plan->overflow_policy == OMNI_SUBOP_SUM_WRAP) {
        return dispatch_update<OMNI_SUBOP_SUM_WRAP>(*plan, *batch, metrics);
    }
    return dispatch_update<OMNI_SUBOP_SUM_CHECKED>(*plan, *batch, metrics);
}

int32_t sum_i64_merge(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64MergeBatch* batch,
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
    int32_t status = detail::validate_row_window(batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_typed_column(
        batch->partials.layout, batch->partials.values,
        batch->partials.value_count, batch->partials.dictionary,
        batch->partials.dictionary_count, batch->partials.reserved,
        batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_null_mask(batch->nulls, batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_value_state<false>(batch->state, batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_input_aliases(
        batch->partials.values, batch->partials.value_count,
        batch->partials.dictionary, batch->partials.dictionary_count,
        batch->nulls, batch->rows, batch->state);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    if (plan->overflow_policy == OMNI_SUBOP_SUM_WRAP) {
        return dispatch_merge<OMNI_SUBOP_SUM_WRAP>(*plan, *batch, metrics);
    }
    return dispatch_merge<OMNI_SUBOP_SUM_CHECKED>(*plan, *batch, metrics);
}

int32_t sum_i64_extract(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpI64ExtractBatch* batch) noexcept {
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

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_update_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::sum_i64_update(plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_merge_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::sum_i64_merge(plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_extract_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::sum_i64_extract(plan, batch);
}
