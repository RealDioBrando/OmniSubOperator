#include "count_v3.hpp"

#include "detail/i64_arithmetic.hpp"
#include "detail/state_access.hpp"
#include "detail/typed_kernel.hpp"

#include <limits>

namespace omni_subop::aggregate::v3::kernel {
namespace detail = omni_subop::aggregate::v3::detail;

namespace {

int32_t validate_plan(
    const OmniSubOpCountPlan& plan,
    OmniSubOpAggregatePhase phase) noexcept {
    const int32_t header_status = detail::validate_plan_header(
        plan.header, OMNI_SUBOP_OP_COUNT,
        static_cast<uint16_t>(phase));
    if (header_status != OMNI_SUBOP_AGG_OK) {
        return header_status;
    }
    if ((plan.mode != OMNI_SUBOP_COUNT_ALL &&
         plan.mode != OMNI_SUBOP_COUNT_EXPR) ||
        plan.reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return OMNI_SUBOP_AGG_OK;
}

template <OmniSubOpStateMapping Mapping>
class CountPartialUpdater {
public:
    using input_type = int64_t;

    explicit CountPartialUpdater(
        const OmniSubOpI64CounterStateView& state) noexcept
        : state_(state) {}

    int32_t apply(int32_t row, const int64_t& value) noexcept {
        if (value < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
        const int64_t counter = state_.load(row);
        if (counter < 0 ||
            !detail::checked_add_count(counter, value)) {
            return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
        }
        state_.store(row, counter + value);
        return OMNI_SUBOP_AGG_OK;
    }

private:
    detail::CounterStateValue<Mapping> state_;
};

template <OmniSubOpStateMapping Mapping>
class CountUpdater {
public:
    using input_type = int64_t;

    explicit CountUpdater(const OmniSubOpI64CounterStateView& state) noexcept
        : state_(state) {}

    int32_t apply(int32_t row) noexcept {
        const int64_t counter = state_.load(row);
        if (counter < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
        if (counter == std::numeric_limits<int64_t>::max()) {
            return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
        }
        state_.store(row, counter + 1);
        return OMNI_SUBOP_AGG_OK;
    }

private:
    detail::CounterStateValue<Mapping> state_;
};

class CountDeltaUpdater {
public:
    using input_type = int64_t;

    int32_t apply(int32_t) noexcept {
        if (delta_ == static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
        }
        ++delta_;
        return OMNI_SUBOP_AGG_OK;
    }

    uint64_t delta() const noexcept { return delta_; }

private:
    uint64_t delta_ = 0;
};

class CountPartialValidator {
public:
    using input_type = int64_t;

    int32_t apply(int32_t, const int64_t& value) noexcept {
        return value < 0 ? OMNI_SUBOP_AGG_FATAL_AFTER_WRITE
                         : OMNI_SUBOP_AGG_OK;
    }
};

class CountPartialDelta {
public:
    using input_type = int64_t;

    int32_t apply(int32_t, const int64_t& value) noexcept {
        if (value < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
        int64_t next = 0;
        if (!detail::checked_add_i64(delta_, value, &next)) {
            return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
        }
        delta_ = next;
        return OMNI_SUBOP_AGG_OK;
    }

    int64_t delta() const noexcept { return delta_; }

private:
    int64_t delta_ = 0;
};

OmniSubOpNullMask no_nulls() noexcept {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_NONE;
    mask.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    return mask;
}

int32_t validate_counter_and_alias(
    const OmniSubOpI64CounterStateView& state,
    const OmniSubOpRowWindow& rows,
    const int64_t* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    const OmniSubOpNullMask& nulls) noexcept {
    int32_t status = detail::validate_counter_state(state, rows, true);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    return detail::validate_count_input_aliases(
        values, value_count, dictionary, dictionary_count, nulls, rows, state);
}

int32_t dispatch_grouped_update(
    const OmniSubOpCountPlan& plan,
    const OmniSubOpCountBatch& batch,
    const OmniSubOpNullMask& effective_nulls,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (batch.state.mapping) {
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        CountUpdater<OMNI_SUBOP_STATE_GROUP_BASES> updater(batch.state);
        return detail::dispatch_count(
            plan.header, batch.rows, effective_nulls, updater, metrics);
    }
    case OMNI_SUBOP_STATE_POINTERS: {
        CountUpdater<OMNI_SUBOP_STATE_POINTERS> updater(batch.state);
        return detail::dispatch_count(
            plan.header, batch.rows, effective_nulls, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

int32_t dispatch_single_update(
    const OmniSubOpCountPlan& plan,
    const OmniSubOpCountBatch& batch,
    const OmniSubOpNullMask& effective_nulls,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    CountDeltaUpdater delta_updater;
    int32_t status = detail::dispatch_count(
        plan.header, batch.rows, effective_nulls, delta_updater, metrics);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    char* const counter_address =
        batch.state.single_base + batch.state.value_offset;
    const int64_t counter = detail::load_i64_unaligned(counter_address);
    if (delta_updater.delta() >
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max() - counter)) {
        return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
    }
    detail::store_i64_unaligned(
        counter_address,
        counter + static_cast<int64_t>(delta_updater.delta()));
    return OMNI_SUBOP_AGG_OK;
}

int32_t dispatch_grouped_merge(
    const OmniSubOpCountPlan& plan,
    const OmniSubOpCountMergeBatch& batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    detail::ColumnView<int64_t> column;
    column.layout = batch.partials.layout;
    column.values = batch.partials.values;
    column.value_count = batch.partials.value_count;
    column.dictionary = batch.partials.dictionary;
    column.dictionary_count = batch.partials.dictionary_count;
    column.reserved = batch.partials.reserved;

    switch (batch.state.mapping) {
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        CountPartialUpdater<OMNI_SUBOP_STATE_GROUP_BASES> updater(batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    case OMNI_SUBOP_STATE_POINTERS: {
        CountPartialUpdater<OMNI_SUBOP_STATE_POINTERS> updater(batch.state);
        return detail::dispatch_typed(
            plan.header, batch.rows, batch.nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

int32_t dispatch_single_merge(
    const OmniSubOpCountPlan& plan,
    const OmniSubOpCountMergeBatch& batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    detail::ColumnView<int64_t> column;
    column.layout = batch.partials.layout;
    column.values = batch.partials.values;
    column.value_count = batch.partials.value_count;
    column.dictionary = batch.partials.dictionary;
    column.dictionary_count = batch.partials.dictionary_count;
    column.reserved = batch.partials.reserved;
    CountPartialDelta delta_updater;
    int32_t status = detail::dispatch_typed(
        plan.header, batch.rows, batch.nulls, column, delta_updater, metrics);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    char* const counter_address =
        batch.state.single_base + batch.state.value_offset;
    const int64_t counter = detail::load_i64_unaligned(counter_address);
    if (delta_updater.delta() >
        std::numeric_limits<int64_t>::max() - counter) {
        return OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE;
    }
    detail::store_i64_unaligned(
        counter_address, counter + delta_updater.delta());
    return OMNI_SUBOP_AGG_OK;
}

} // namespace

int32_t count_update(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountBatch* batch,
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
    int32_t status = detail::validate_row_window(batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    if (plan->mode == OMNI_SUBOP_COUNT_EXPR) {
        status = detail::validate_null_mask(batch->nulls, batch->rows);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
    }
    status = detail::validate_counter_state(batch->state, batch->rows, true);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    const OmniSubOpNullMask effective_nulls =
        plan->mode == OMNI_SUBOP_COUNT_ALL ? no_nulls() : batch->nulls;
    status = detail::validate_count_input_aliases(
        nullptr, 0, nullptr, 0, effective_nulls, batch->rows, batch->state);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    if (batch->state.mapping == OMNI_SUBOP_STATE_SINGLE) {
        return dispatch_single_update(*plan, *batch, effective_nulls, metrics);
    }
    return dispatch_grouped_update(*plan, *batch, effective_nulls, metrics);
}

int32_t count_merge(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountMergeBatch* batch,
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
    status = validate_counter_and_alias(
        batch->state, batch->rows, batch->partials.values,
        batch->partials.value_count, batch->partials.dictionary,
        batch->partials.dictionary_count, batch->nulls);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }

    if (batch->state.mapping != OMNI_SUBOP_STATE_SINGLE) {
        detail::ColumnView<int64_t> column;
        column.layout = batch->partials.layout;
        column.values = batch->partials.values;
        column.value_count = batch->partials.value_count;
        column.dictionary = batch->partials.dictionary;
        column.dictionary_count = batch->partials.dictionary_count;
        column.reserved = batch->partials.reserved;
        CountPartialValidator validator;
        status = detail::dispatch_typed(
            plan->header, batch->rows, batch->nulls, column, validator, nullptr);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        return dispatch_grouped_merge(*plan, *batch, metrics);
    }
    return dispatch_single_merge(*plan, *batch, metrics);
}

int32_t count_extract(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountExtractBatch* batch) noexcept {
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
    const int32_t batch_status = detail::validate_extract_counter_state(
        batch->state, batch->num_groups, batch->output.values);
    if (batch_status != OMNI_SUBOP_AGG_OK) {
        return batch_status;
    }
    for (int32_t group = 0; group < batch->num_groups; ++group) {
        char* base = batch->state.group_bases[group];
        detail::store_i64_unaligned(
            reinterpret_cast<char*>(batch->output.values) +
                static_cast<size_t>(group) * sizeof(int64_t),
            detail::load_i64_unaligned(
                base + batch->state.value_offset));
    }
    return OMNI_SUBOP_AGG_OK;
}

} // namespace omni_subop::aggregate::v3::kernel

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_update_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::count_update(plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_merge_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::count_merge(plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_extract_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::count_extract(plan, batch);
}
