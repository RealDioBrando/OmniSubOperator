#include "decimal_sum_v3.hpp"

#include "detail/decimal_arithmetic.hpp"
#include "detail/i64_arithmetic.hpp"
#include "detail/decimal_state.hpp"
#include "detail/typed_kernel.hpp"

#include <cstring>
#include <limits>
#include <type_traits>

namespace omni_subop::aggregate::v3::kernel {
namespace detail = omni_subop::aggregate::v3::detail;

namespace {

using detail::DecimalFieldOffsets;
using detail::U128;

int32_t validate_plan(
    const OmniSubOpDecimalSumPlan& plan,
    OmniSubOpAggregatePhase phase) noexcept {
    const int32_t header_status = detail::validate_plan_header(
        plan.header, OMNI_SUBOP_OP_SUM_DECIMAL,
        static_cast<uint16_t>(phase));
    if (header_status != OMNI_SUBOP_AGG_OK) {
        return header_status;
    }
    if ((plan.accumulator_kind != OMNI_SUBOP_DECIMAL_SUM_I64 &&
         plan.accumulator_kind != OMNI_SUBOP_DECIMAL_SUM_I128) ||
        (plan.overflow_policy != OMNI_SUBOP_DECIMAL_WRAP_TRACK &&
         plan.overflow_policy != OMNI_SUBOP_DECIMAL_STRICT_NULL) ||
        plan.result_precision < 11 || plan.result_precision > 38 ||
        plan.input_scale > 38 || plan.accumulator_scale > 38 ||
        plan.input_scale != plan.accumulator_scale || plan.reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    return OMNI_SUBOP_AGG_OK;
}

inline OmniSubOpDecimalValueI128 to_i128(int64_t value) noexcept {
    return detail::i128_from_i64(value);
}

inline OmniSubOpDecimalValueI128 to_i128(
    OmniSubOpDecimalValueI128 value) noexcept {
    return value;
}

template <OmniSubOpStateMapping Mapping>
class DecimalBase {
public:
    DecimalBase(char* single_base, char* const* group_bases) noexcept
        : single_base_(single_base), group_bases_(group_bases) {}

    char* base(int32_t row) const noexcept {
        if constexpr (Mapping == OMNI_SUBOP_STATE_SINGLE) {
            (void)row;
            return single_base_;
        } else {
            return group_bases_[row];
        }
    }

private:
    char* single_base_;
    char* const* group_bases_;
};

template <OmniSubOpDecimalSumKind AccKind>
inline bool normalize_input_to_accumulator(
    OmniSubOpDecimalValueI128 input,
    OmniSubOpDecimalValueI128* normalized) noexcept {
    if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        int64_t narrow = 0;
        if (!detail::i128_to_i64(input, &narrow)) {
            return false;
        }
        *normalized = detail::i128_from_i64(narrow);
        return true;
    } else {
        *normalized = input;
        return true;
    }
}

template <OmniSubOpDecimalSumKind AccKind>
inline bool add_accumulator_values(
    OmniSubOpDecimalValueI128 current,
    OmniSubOpDecimalValueI128 input,
    OmniSubOpDecimalValueI128* result,
    int64_t* overflow_delta) noexcept {
    if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        int64_t current_i64 = 0;
        int64_t input_i64 = 0;
        if (!detail::i128_to_i64(current, &current_i64) ||
            !detail::i128_to_i64(input, &input_i64)) {
            return false;
        }
        const int64_t sum = detail::add_i64_with_overflow(
            current_i64, input_i64, overflow_delta);
        *result = detail::i128_from_i64(sum);
        return true;
    } else {
        *result = detail::add_i128_with_overflow(
            current, input, overflow_delta);
        return true;
    }
}

template <
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalMutator {
public:
    DecimalMutator(
        char* single_base,
        char* const* group_bases,
        const OmniSubOpDecimalStateLayout& layout,
        const DecimalFieldOffsets& offsets) noexcept
        : base_(single_base, group_bases), layout_(layout), offsets_(offsets) {}

    OmniSubOpAggregateLogicalState logical(char* base) const noexcept {
        return detail::read_decimal_logical_state(layout_, offsets_, base);
    }

    char* base(int32_t row) const noexcept { return base_.base(row); }

    void mark_invalid(char* base) const noexcept {
        detail::write_decimal_logical_state(
            layout_, offsets_, base, OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED);
    }

    void initialize(
        char* base,
        OmniSubOpDecimalValueI128 sum,
        int64_t overflow) const noexcept {
        if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
            detail::decimal_store_i64_sum(
                offsets_, base, detail::i128_to_i64_unchecked(sum));
        } else {
            detail::decimal_store_i128_sum(offsets_, base, sum);
        }
        detail::decimal_store_overflow(offsets_, base, overflow);
        const bool invalid =
            Policy == OMNI_SUBOP_DECIMAL_STRICT_NULL && overflow != 0;
        detail::write_decimal_logical_state(
            layout_, offsets_, base,
            invalid ? OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED
                    : OMNI_SUBOP_LOGICAL_STATE_NORMAL);
    }

    int32_t apply(
        char* base,
        OmniSubOpDecimalValueI128 input_sum,
        int64_t input_overflow,
        bool force_invalid) noexcept {
        const OmniSubOpAggregateLogicalState logical_state = logical(base);
        if (logical_state == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED) {
            return OMNI_SUBOP_AGG_OK;
        }
        if (force_invalid) {
            mark_invalid(base);
            return OMNI_SUBOP_AGG_OK;
        }
        OmniSubOpDecimalValueI128 normalized{};
        if (!normalize_input_to_accumulator<AccKind>(input_sum, &normalized)) {
            mark_invalid(base);
            return OMNI_SUBOP_AGG_OK;
        }
        if (logical_state == OMNI_SUBOP_LOGICAL_STATE_EMPTY) {
            initialize(base, normalized, input_overflow);
            return OMNI_SUBOP_AGG_OK;
        }

        OmniSubOpDecimalValueI128 current{};
        if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
            current = detail::i128_from_i64(
                detail::decimal_load_i64_sum(offsets_, base));
        } else {
            current = detail::decimal_load_i128_sum(offsets_, base);
        }
        OmniSubOpDecimalValueI128 next{};
        int64_t arithmetic_delta = 0;
        if (!add_accumulator_values<AccKind>(
                current, normalized, &next, &arithmetic_delta)) {
            mark_invalid(base);
            return OMNI_SUBOP_AGG_OK;
        }

        const int64_t overflow = detail::decimal_load_overflow(offsets_, base);
        int64_t new_overflow = 0;
        if (!detail::checked_add_i64(overflow, input_overflow, &new_overflow) ||
            !detail::checked_add_i64(
                new_overflow, arithmetic_delta, &new_overflow)) {
            mark_invalid(base);
            return OMNI_SUBOP_AGG_OK;
        }
        if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
            detail::decimal_store_i64_sum(
                offsets_, base, detail::i128_to_i64_unchecked(next));
        } else {
            detail::decimal_store_i128_sum(offsets_, base, next);
        }
        detail::decimal_store_overflow(offsets_, base, new_overflow);
        const bool invalid =
            (Policy == OMNI_SUBOP_DECIMAL_STRICT_NULL &&
             (arithmetic_delta != 0 || input_overflow != 0));
        detail::write_decimal_logical_state(
            layout_, offsets_, base,
            invalid ? OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED
                    : OMNI_SUBOP_LOGICAL_STATE_NORMAL);
        return OMNI_SUBOP_AGG_OK;
    }

private:
    DecimalBase<Mapping> base_;
    const OmniSubOpDecimalStateLayout& layout_;
    const DecimalFieldOffsets& offsets_;
};

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalLocalAccumulator {
public:
    bool add(
        OmniSubOpDecimalValueI128 input_sum,
        int64_t input_overflow,
        bool force_invalid) noexcept {
        if (invalid_ || force_invalid) {
            invalid_ = true;
            return false;
        }
        OmniSubOpDecimalValueI128 normalized{};
        if (!normalize_input_to_accumulator<AccKind>(input_sum, &normalized)) {
            invalid_ = true;
            return false;
        }
        if (!has_value_) {
            sum_ = normalized;
            overflow_ = input_overflow;
            has_value_ = true;
            if (Policy == OMNI_SUBOP_DECIMAL_STRICT_NULL &&
                input_overflow != 0) {
                invalid_ = true;
            }
            return !invalid_;
        }
        OmniSubOpDecimalValueI128 next{};
        int64_t arithmetic_delta = 0;
        if (!add_accumulator_values<AccKind>(
                sum_, normalized, &next, &arithmetic_delta)) {
            invalid_ = true;
            return false;
        }
        int64_t next_overflow = 0;
        if (!detail::checked_add_i64(
                overflow_, input_overflow, &next_overflow) ||
            !detail::checked_add_i64(
                next_overflow, arithmetic_delta, &next_overflow)) {
            invalid_ = true;
            return false;
        }
        sum_ = next;
        overflow_ = next_overflow;
        if (Policy == OMNI_SUBOP_DECIMAL_STRICT_NULL &&
            (arithmetic_delta != 0 || input_overflow != 0)) {
            invalid_ = true;
        }
        return !invalid_;
    }

    template <OmniSubOpStateMapping Mapping>
    int32_t apply_to(
        DecimalMutator<Mapping, AccKind, Policy>& mutator,
        char* base) noexcept {
        if (!has_value_ && !invalid_) {
            return OMNI_SUBOP_AGG_OK;
        }
        if (mutator.logical(base) == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED) {
            return OMNI_SUBOP_AGG_OK;
        }
        if (invalid_) {
            if (has_value_) {
                // Publish the accumulated raw payload before exposing the
                // OVERFLOWED state, matching grouped updates at detection.
                const int32_t status =
                    mutator.apply(base, sum_, overflow_, false);
                if (status != OMNI_SUBOP_AGG_OK) {
                    return status;
                }
            }
            mutator.mark_invalid(base);
            return OMNI_SUBOP_AGG_OK;
        }
        if (mutator.logical(base) == OMNI_SUBOP_LOGICAL_STATE_EMPTY) {
            mutator.initialize(base, sum_, overflow_);
            return OMNI_SUBOP_AGG_OK;
        }
        return mutator.apply(base, sum_, overflow_, false);
    }

private:
    OmniSubOpDecimalValueI128 sum_{};
    int64_t overflow_ = 0;
    bool has_value_ = false;
    bool invalid_ = false;
};

template <OmniSubOpStateMapping Mapping, OmniSubOpDecimalSumKind AccKind,
          OmniSubOpDecimalOverflowPolicy Policy, typename InputT>
class DecimalRawUpdater {
public:
    using input_type = InputT;

    DecimalRawUpdater(
        char* single_base,
        char* const* group_bases,
        const OmniSubOpDecimalStateLayout& layout,
        const DecimalFieldOffsets& offsets) noexcept
        : mutator_(single_base, group_bases, layout, offsets) {}

    int32_t apply(int32_t row, const InputT& value) noexcept {
        return mutator_.apply(mutator_.base(row), to_i128(value), 0, false);
    }

private:
    DecimalMutator<Mapping, AccKind, Policy> mutator_;
};

template <OmniSubOpDecimalSumKind AccKind,
          OmniSubOpDecimalOverflowPolicy Policy, typename InputT>
class DecimalRawDelta {
public:
    using input_type = InputT;

    int32_t apply(int32_t, const InputT& value) noexcept {
        accumulator_.add(to_i128(value), 0, false);
        return OMNI_SUBOP_AGG_OK;
    }

    template <OmniSubOpStateMapping Mapping>
    int32_t apply_to(
        DecimalMutator<Mapping, AccKind, Policy>& mutator,
        char* base) noexcept {
        return accumulator_.apply_to(mutator, base);
    }

private:
    DecimalLocalAccumulator<AccKind, Policy> accumulator_;
};

class DecimalI128FitsI64 {
public:
    using input_type = OmniSubOpDecimalValueI128;

    int32_t apply(
        int32_t,
        const OmniSubOpDecimalValueI128& value) noexcept {
        int64_t ignored = 0;
        return detail::i128_to_i64(value, &ignored)
            ? OMNI_SUBOP_AGG_OK
            : OMNI_SUBOP_AGG_INVALID_BATCH;
    }
};

template <OmniSubOpStateMapping Mapping>
char* decimal_single_base(
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    int32_t row) noexcept {
    if constexpr (Mapping == OMNI_SUBOP_STATE_SINGLE) {
        (void)mapping;
        (void)group_bases;
        (void)row;
        return single_base;
    } else {
        (void)mapping;
        (void)single_base;
        return group_bases[row];
    }
}

template <
    typename InputT,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
int32_t dispatch_raw_update(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    const detail::ColumnView<InputT>& column,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if constexpr (AccKind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        if constexpr (std::is_same<InputT,
                          OmniSubOpDecimalValueI128>::value) {
            DecimalI128FitsI64 validator;
            const int32_t status = detail::dispatch_typed(
                plan.header, rows, nulls, column, validator, nullptr);
            if (status != OMNI_SUBOP_AGG_OK) {
                return status;
            }
        }
    }
    switch (mapping) {
    case OMNI_SUBOP_STATE_SINGLE: {
        DecimalRawDelta<AccKind, Policy, InputT> delta;
        int32_t status = detail::dispatch_typed(
            plan.header, rows, nulls, column, delta, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        DecimalMutator<OMNI_SUBOP_STATE_SINGLE, AccKind, Policy> mutator(
            single_base, group_bases, layout, offsets);
        return delta.apply_to(mutator, single_base);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        DecimalRawUpdater<OMNI_SUBOP_STATE_GROUP_BASES, AccKind, Policy, InputT>
            updater(single_base, group_bases, layout, offsets);
        return detail::dispatch_typed(
            plan.header, rows, nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

OmniSubOpNullMask no_nulls() noexcept {
    OmniSubOpNullMask mask{};
    mask.layout = OMNI_SUBOP_MASK_NONE;
    mask.polarity = OMNI_SUBOP_SET_MEANS_NULL;
    return mask;
}

template <typename T>
detail::ColumnView<T> column_view(
    OmniSubOpValueLayout layout,
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    int32_t reserved = 0) noexcept {
    detail::ColumnView<T> view;
    view.layout = layout;
    view.values = values;
    view.value_count = value_count;
    view.dictionary = dictionary;
    view.dictionary_count = dictionary_count;
    view.reserved = reserved;
    return view;
}

bool valid_child_offset(int32_t offset, const OmniSubOpRowWindow& rows) noexcept {
    return offset >= 0 &&
        static_cast<int64_t>(offset) + rows.end <=
            std::numeric_limits<int32_t>::max();
}

OmniSubOpRowWindow child_rows(
    const OmniSubOpRowWindow& rows,
    int32_t child_offset) noexcept {
    OmniSubOpRowWindow child = rows;
    child.value_row_offset = child_offset;
    return child;
}

template <typename T>
T read_runtime_child(
    OmniSubOpValueLayout layout,
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    int32_t reserved,
    int32_t row_offset,
    int32_t row) noexcept {
    const int32_t source = row_offset + row;
    switch (layout) {
    case OMNI_SUBOP_VALUE_FLAT:
        return values[source];
    case OMNI_SUBOP_VALUE_CONSTANT:
        (void)value_count;
        (void)dictionary;
        (void)dictionary_count;
        return values[0];
    case OMNI_SUBOP_VALUE_DICTIONARY:
        return values[dictionary[source]];
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I128:
        if constexpr (sizeof(T) == 16) {
            return detail::read_native_i128(
                reinterpret_cast<const char*>(values) +
                static_cast<size_t>(source) * sizeof(T));
        }
        return T{};
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128:
        if constexpr (sizeof(T) == 16) {
            return detail::read_native_i128(
                reinterpret_cast<const char*>(values));
        }
        return T{};
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128:
        if constexpr (sizeof(T) == 16) {
            const int32_t index = dictionary[source];
            return detail::read_native_i128(
                reinterpret_cast<const char*>(values) +
                static_cast<size_t>(index) * sizeof(T));
        }
        return T{};
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I64:
        if constexpr (sizeof(T) == 16) {
            return detail::read_native_i64(
                reinterpret_cast<const char*>(values) +
                static_cast<size_t>(source) * sizeof(int64_t));
        }
        return T{};
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64:
        if constexpr (sizeof(T) == 16) {
            return detail::read_native_i64(
                reinterpret_cast<const char*>(values));
        }
        return T{};
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64:
        if constexpr (sizeof(T) == 16) {
            const int32_t index = dictionary[source];
            return detail::read_native_i64(
                reinterpret_cast<const char*>(values) +
                static_cast<size_t>(index) * sizeof(int64_t));
        }
        return T{};
    case OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8:
        if constexpr (sizeof(T) == 1) {
            return static_cast<T>(detail::read_bitpacked_u8(
                reinterpret_cast<const uint8_t*>(values), reserved, source));
        }
        return T{};
    case OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8:
        if constexpr (sizeof(T) == 1) {
            return static_cast<T>(detail::read_bitpacked_u8(
                reinterpret_cast<const uint8_t*>(values), reserved,
                dictionary[source]));
        }
        return T{};
    default:
        return T{};
    }
}

template <typename T>
int32_t validate_flag_column(
    OmniSubOpValueLayout layout,
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    int32_t reserved,
    const OmniSubOpRowWindow& rows) noexcept {
    int32_t status = detail::validate_typed_column(
        layout, values, value_count, dictionary, dictionary_count, reserved,
        rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!detail::row_is_selected(rows, row)) {
            continue;
        }
        const T value = read_runtime_child(
            layout, values, value_count, dictionary, dictionary_count,
            reserved, rows.value_row_offset, row);
        if (value != static_cast<T>(0) && value != static_cast<T>(1)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

class DecimalPartialFlagValidator {
public:
    using input_type = OmniSubOpDecimalPartial;

    int32_t apply(
        int32_t,
        const OmniSubOpDecimalPartial& value) noexcept {
        const uint8_t flags = value.flags;
        if ((flags & static_cast<uint8_t>(
                         ~(OMNI_SUBOP_DECIMAL_EMPTY |
                           OMNI_SUBOP_DECIMAL_INVALID))) != 0 ||
            (flags & OMNI_SUBOP_DECIMAL_EMPTY) != 0 &&
             (flags & OMNI_SUBOP_DECIMAL_INVALID) != 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        for (uint8_t byte : value.reserved) {
            if (byte != 0) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        return OMNI_SUBOP_AGG_OK;
    }
};

template <
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalPartialUpdater {
public:
    using input_type = OmniSubOpDecimalPartial;

    DecimalPartialUpdater(
        char* single_base,
        char* const* group_bases,
        const OmniSubOpDecimalStateLayout& layout,
        const DecimalFieldOffsets& offsets) noexcept
        : mutator_(single_base, group_bases, layout, offsets) {}

    int32_t apply(
        int32_t row,
        const OmniSubOpDecimalPartial& value) noexcept {
        if ((value.flags & OMNI_SUBOP_DECIMAL_EMPTY) != 0) {
            return OMNI_SUBOP_AGG_OK;
        }
        const bool invalid =
            (value.flags & OMNI_SUBOP_DECIMAL_INVALID) != 0;
        return mutator_.apply(
            mutator_.base(row), value.sum, value.overflow, invalid);
    }

private:
    DecimalMutator<Mapping, AccKind, Policy> mutator_;
};

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalPartialDelta {
public:
    using input_type = OmniSubOpDecimalPartial;

    int32_t apply(
        int32_t,
        const OmniSubOpDecimalPartial& value) noexcept {
        if ((value.flags & OMNI_SUBOP_DECIMAL_EMPTY) != 0) {
            return OMNI_SUBOP_AGG_OK;
        }
        accumulator_.add(
            value.sum, value.overflow,
            (value.flags & OMNI_SUBOP_DECIMAL_INVALID) != 0);
        return OMNI_SUBOP_AGG_OK;
    }

    template <OmniSubOpStateMapping Mapping>
    int32_t apply_to(
        DecimalMutator<Mapping, AccKind, Policy>& mutator,
        char* base) noexcept {
        return accumulator_.apply_to(mutator, base);
    }

private:
    DecimalLocalAccumulator<AccKind, Policy> accumulator_;
};

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
int32_t dispatch_aos_merge(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpDecimalPartialColumn& partials,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    const detail::ColumnView<OmniSubOpDecimalPartial> column = column_view(
        partials.layout, partials.values, partials.value_count,
        partials.dictionary, partials.dictionary_count,
        partials.reserved);
    DecimalPartialFlagValidator validator;
    int32_t status = detail::dispatch_typed(
        plan.header, rows, nulls, column, validator, nullptr);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    switch (mapping) {
    case OMNI_SUBOP_STATE_SINGLE: {
        DecimalPartialDelta<AccKind, Policy> delta;
        status = detail::dispatch_typed(
            plan.header, rows, nulls, column, delta, metrics);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        DecimalMutator<OMNI_SUBOP_STATE_SINGLE, AccKind, Policy> mutator(
            single_base, group_bases, layout, offsets);
        return delta.apply_to(mutator, single_base);
    }
    case OMNI_SUBOP_STATE_GROUP_BASES: {
        DecimalPartialUpdater<OMNI_SUBOP_STATE_GROUP_BASES, AccKind, Policy>
            updater(single_base, group_bases, layout, offsets);
        return detail::dispatch_typed(
            plan.header, rows, nulls, column, updater, metrics);
    }
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

template <
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalSoAUpdater {
public:
    DecimalSoAUpdater(
        char* single_base,
        char* const* group_bases,
        const OmniSubOpDecimalStateLayout& layout,
        const DecimalFieldOffsets& offsets) noexcept
        : mutator_(single_base, group_bases, layout, offsets) {}

    int32_t apply(
        int32_t row,
        OmniSubOpDecimalValueI128 sum,
        bool sum_is_null,
        bool empty,
        bool invalid,
        int64_t overflow) noexcept {
        if (empty && invalid) {
            return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
        }
        if (empty) {
            return OMNI_SUBOP_AGG_OK;
        }
        if (sum_is_null || invalid) {
            mutator_.mark_invalid(mutator_.base(row));
            return OMNI_SUBOP_AGG_OK;
        }
        return mutator_.apply(mutator_.base(row), sum, overflow, false);
    }

private:
    DecimalMutator<Mapping, AccKind, Policy> mutator_;
};

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
class DecimalSoADelta {
public:
    int32_t apply(int32_t, OmniSubOpDecimalValueI128 sum, bool sum_is_null,
                  bool empty, bool invalid, int64_t overflow) noexcept {
        return apply(sum, sum_is_null, empty, invalid, overflow);
    }

    int32_t apply(
        OmniSubOpDecimalValueI128 sum,
        bool sum_is_null,
        bool empty,
        bool invalid,
        int64_t overflow) noexcept {
        if (empty && invalid) {
            return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
        }
        if (empty) {
            return OMNI_SUBOP_AGG_OK;
        }
        accumulator_.add(sum, overflow, invalid || sum_is_null);
        return OMNI_SUBOP_AGG_OK;
    }

    template <OmniSubOpStateMapping Mapping>
    int32_t apply_to(
        DecimalMutator<Mapping, AccKind, Policy>& mutator,
        char* base) noexcept {
        return accumulator_.apply_to(mutator, base);
    }

private:
    DecimalLocalAccumulator<AccKind, Policy> accumulator_;
};

struct SoAFlags {
    bool sum_is_null = false;
    bool empty = false;
    bool invalid = false;
    int64_t overflow = 0;
};

SoAFlags read_soa_flags(
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    int32_t row) noexcept {
    SoAFlags flags;
    flags.sum_is_null = detail::null_at(batch.sum_nulls, row);
    if (!detail::null_at(batch.empty_nulls, row)) {
        flags.empty = read_runtime_child<uint8_t>(
            batch.empty_flags.layout, batch.empty_flags.values,
            batch.empty_flags.value_count, batch.empty_flags.dictionary,
            batch.empty_flags.dictionary_count,
            batch.empty_flags.reserved, batch.empty_value_row_offset, row) != 0;
    }
    if (batch.invalid_flags.values != nullptr &&
        !detail::null_at(batch.invalid_nulls, row)) {
        flags.invalid = read_runtime_child<uint8_t>(
            batch.invalid_flags.layout, batch.invalid_flags.values,
            batch.invalid_flags.value_count, batch.invalid_flags.dictionary,
            batch.invalid_flags.dictionary_count,
            batch.invalid_flags.reserved, batch.invalid_value_row_offset, row) != 0;
    }
    if (batch.overflows.values != nullptr &&
        !detail::null_at(batch.overflow_nulls, row)) {
        flags.overflow = read_runtime_child<int64_t>(
            batch.overflows.layout, batch.overflows.values,
            batch.overflows.value_count, batch.overflows.dictionary,
            batch.overflows.dictionary_count,
            batch.overflows.reserved, batch.overflow_value_row_offset, row);
    }
    return flags;
}

class DecimalSoAFlagValidator {
public:
    explicit DecimalSoAFlagValidator(
        const OmniSubOpDecimalSumSoAMergeBatch& batch) noexcept
        : batch_(batch) {}

    int32_t apply(int32_t row) noexcept {
        uint8_t empty = 0;
        if (!detail::null_at(batch_.empty_nulls, row)) {
            empty = read_runtime_child<uint8_t>(
                batch_.empty_flags.layout, batch_.empty_flags.values,
                batch_.empty_flags.value_count, batch_.empty_flags.dictionary,
                batch_.empty_flags.dictionary_count,
                batch_.empty_flags.reserved, batch_.empty_value_row_offset, row);
            if (empty > 1) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        uint8_t invalid = 0;
        if (batch_.invalid_flags.values != nullptr &&
            !detail::null_at(batch_.invalid_nulls, row)) {
            invalid = read_runtime_child<uint8_t>(
                batch_.invalid_flags.layout, batch_.invalid_flags.values,
                batch_.invalid_flags.value_count,
                batch_.invalid_flags.dictionary,
                batch_.invalid_flags.dictionary_count,
                batch_.invalid_flags.reserved, batch_.invalid_value_row_offset, row);
            if (invalid > 1) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        if (empty != 0 && invalid != 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }

private:
    const OmniSubOpDecimalSumSoAMergeBatch& batch_;
};

template <
    detail::SelectionShape Selection,
    detail::ValueShape SumShape,
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy,
    bool CollectMetrics,
    typename Updater>
int32_t run_soa_merge(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    const detail::ColumnView<OmniSubOpDecimalValueI128> sum_view = column_view(
        batch.sums.layout, batch.sums.values, batch.sums.value_count,
        batch.sums.dictionary, batch.sums.dictionary_count,
        batch.sums.reserved);
    const detail::ColumnReader<OmniSubOpDecimalValueI128, SumShape> sum_reader(
        sum_view, batch.rows);
    detail::RowWalker<Selection> walker(batch.rows);
    uint64_t selected_count = 0;
    uint64_t contributing_count = 0;
    uint64_t null_skipped_count = 0;
    int32_t block[4];
    int32_t count = 0;
    while ((count = walker.next4(block)) != 0) {
        if constexpr (CollectMetrics) {
            selected_count += static_cast<uint32_t>(count);
        }
        for (int32_t index = 0; index < count; ++index) {
            const int32_t row = block[index];
            if (detail::null_at(batch.nulls, row)) {
                if constexpr (CollectMetrics) {
                    ++null_skipped_count;
                }
                continue;
            }
            const SoAFlags flags = read_soa_flags(batch, row);
            const OmniSubOpDecimalValueI128 sum = flags.sum_is_null
                ? OmniSubOpDecimalValueI128{}
                : sum_reader.get(row);
            const int32_t status = updater.apply(
                row, sum, flags.sum_is_null, flags.empty, flags.invalid,
                flags.overflow);
            if (status != OMNI_SUBOP_AGG_OK) {
                if constexpr (CollectMetrics) {
                    detail::store_metrics(
                        plan.header, metrics, selected_count,
                        contributing_count, null_skipped_count);
                }
                return status;
            }
            if constexpr (CollectMetrics) {
                ++contributing_count;
            }
        }
    }
    if constexpr (CollectMetrics) {
        detail::store_metrics(
            plan.header, metrics, selected_count, contributing_count,
            null_skipped_count);
    }
    return OMNI_SUBOP_AGG_OK;
}

template <
    detail::SelectionShape Selection,
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy,
    bool CollectMetrics,
    typename Updater>
int32_t dispatch_soa_sum_shape(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (batch.sums.layout) {
    case OMNI_SUBOP_VALUE_FLAT:
        return run_soa_merge<Selection, detail::ValueShape::Flat, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_CONSTANT:
        return run_soa_merge<Selection, detail::ValueShape::Constant, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_DICTIONARY:
        return run_soa_merge<Selection, detail::ValueShape::Dictionary, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I128:
        return run_soa_merge<Selection, detail::ValueShape::NativeFlat, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128:
        return run_soa_merge<Selection, detail::ValueShape::NativeConstant, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128:
        return run_soa_merge<Selection, detail::ValueShape::NativeDictionary, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I64:
        return run_soa_merge<Selection, detail::ValueShape::NativeI64Flat, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64:
        return run_soa_merge<Selection, detail::ValueShape::NativeI64Constant, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64:
        return run_soa_merge<Selection, detail::ValueShape::NativeI64Dictionary, Mapping,
            AccKind, Policy, CollectMetrics>(
                plan, batch, updater, metrics);
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

template <
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy,
    bool CollectMetrics,
    typename Updater>
int32_t dispatch_soa_selection(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    detail::SelectionShape selection,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (selection) {
    case detail::SelectionShape::All:
        return dispatch_soa_sum_shape<detail::SelectionShape::All, Mapping,
            AccKind, Policy, CollectMetrics>(plan, batch, updater, metrics);
    case detail::SelectionShape::Bitmap:
        return dispatch_soa_sum_shape<detail::SelectionShape::Bitmap, Mapping,
            AccKind, Policy, CollectMetrics>(plan, batch, updater, metrics);
    case detail::SelectionShape::ByteArray:
        return dispatch_soa_sum_shape<detail::SelectionShape::ByteArray, Mapping,
            AccKind, Policy, CollectMetrics>(plan, batch, updater, metrics);
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

template <
    OmniSubOpStateMapping Mapping,
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
int32_t dispatch_soa_merge_mapping(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    const DecimalFieldOffsets& offsets,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    detail::SelectionShape selection{};
    if (!detail::resolve_selection_shape(batch.rows, &selection)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const bool collect_metrics =
        metrics != nullptr && (plan.header.flags & OMNI_SUBOP_PLAN_METRICS) != 0;
    if constexpr (Mapping == OMNI_SUBOP_STATE_SINGLE) {
        DecimalSoADelta<AccKind, Policy> delta;
        int32_t status = OMNI_SUBOP_AGG_INTERNAL_ERROR;
        if (collect_metrics) {
            status = dispatch_soa_selection<Mapping, AccKind, Policy, true>(
                plan, batch, selection, delta, metrics);
        } else {
            status = dispatch_soa_selection<Mapping, AccKind, Policy, false>(
                plan, batch, selection, delta, metrics);
        }
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
        DecimalMutator<Mapping, AccKind, Policy> mutator(
            batch.single_base, batch.group_bases, batch.state_layout, offsets);
        return delta.apply_to(mutator, batch.single_base);
    } else {
        DecimalSoAUpdater<Mapping, AccKind, Policy> updater(
            batch.single_base, batch.group_bases, batch.state_layout, offsets);
        if (collect_metrics) {
            return dispatch_soa_selection<Mapping, AccKind, Policy, true>(
                plan, batch, selection, updater, metrics);
        }
        return dispatch_soa_selection<Mapping, AccKind, Policy, false>(
            plan, batch, selection, updater, metrics);
    }
}

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
int32_t dispatch_soa_merge(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumSoAMergeBatch& batch,
    const DecimalFieldOffsets& offsets,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (batch.state_mapping) {
    case OMNI_SUBOP_STATE_SINGLE:
        return dispatch_soa_merge_mapping<OMNI_SUBOP_STATE_SINGLE, AccKind,
            Policy>(plan, batch, offsets, metrics);
    case OMNI_SUBOP_STATE_GROUP_BASES:
        return dispatch_soa_merge_mapping<OMNI_SUBOP_STATE_GROUP_BASES, AccKind,
            Policy>(plan, batch, offsets, metrics);
    default:
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
}

template <typename T>
int32_t validate_optional_column(
    OmniSubOpValueLayout layout,
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    int32_t reserved,
    const OmniSubOpRowWindow& rows,
    bool* present) noexcept {
    if (values == nullptr) {
        *present = false;
        return (layout == OMNI_SUBOP_VALUE_FLAT && value_count == 0 &&
                dictionary == nullptr && dictionary_count == 0 &&
                reserved == 0)
            ? OMNI_SUBOP_AGG_OK
            : OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    *present = true;
    return detail::validate_typed_column(
        layout, values, value_count, dictionary, dictionary_count, reserved,
        rows);
}

int32_t validate_decimal_common(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    DecimalFieldOffsets* offsets) noexcept {
    int32_t status = detail::validate_row_window(rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::validate_null_mask(nulls, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    status = detail::normalize_decimal_layout(
        layout, plan.accumulator_kind, offsets);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    return detail::validate_decimal_state_for_rows(
        layout, *offsets, mapping, single_base, group_bases, rows);
}

bool state_range_overlaps(
    const DecimalFieldOffsets& offsets,
    const OmniSubOpDecimalStateLayout& layout,
    char* base,
    const void* data,
    size_t bytes) noexcept {
    if (base == nullptr || data == nullptr || bytes == 0) {
        return false;
    }
    if (detail::ranges_overlap(
            data, bytes, base + offsets.low_offset,
            layout.kind == OMNI_SUBOP_DECIMAL_SUM_I64
                ? sizeof(int64_t) : sizeof(uint64_t))) {
        return true;
    }
    if (layout.kind == OMNI_SUBOP_DECIMAL_SUM_I128 &&
        detail::ranges_overlap(
            data, bytes, base + offsets.high_offset, sizeof(uint64_t))) {
        return true;
    }
    return detail::ranges_overlap(
               data, bytes, base + offsets.overflow_offset,
               sizeof(int64_t)) ||
        detail::ranges_overlap(
               data, bytes, base + offsets.state_offset,
               offsets.state_width);
}

int32_t validate_decimal_range_against_state(
    const void* data,
    size_t bytes,
    const OmniSubOpRowWindow& rows,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets) noexcept {
    if (data == nullptr || bytes == 0 || rows.end == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (mapping == OMNI_SUBOP_STATE_SINGLE) {
        return state_range_overlaps(offsets, layout, single_base, data, bytes)
            ? OMNI_SUBOP_AGG_INVALID_BATCH : OMNI_SUBOP_AGG_OK;
    }
    if (group_bases == nullptr) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (detail::ranges_overlap(data, bytes, group_bases,
            static_cast<size_t>(rows.end) * sizeof(char*))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!detail::row_is_selected(rows, row)) {
            continue;
        }
        if (state_range_overlaps(
                offsets, layout, group_bases[row], data, bytes)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

int32_t validate_decimal_input_aliases(
    const void* values,
    size_t value_bytes,
    const void* dictionary,
    size_t dictionary_bytes,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpRowWindow& rows,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets) noexcept {
    const void* ranges[6]{};
    size_t sizes[6]{};
    int count = 0;
    if (values != nullptr && value_bytes != 0) {
        ranges[count] = values;
        sizes[count++] = value_bytes;
    }
    if (dictionary != nullptr && dictionary_bytes != 0) {
        ranges[count] = dictionary;
        sizes[count++] = dictionary_bytes;
    }
    if ((nulls.layout == OMNI_SUBOP_MASK_ROW ||
         nulls.layout == OMNI_SUBOP_MASK_DICTIONARY) &&
        nulls.bits != nullptr && nulls.bit_count > 0) {
        ranges[count] = nulls.bits;
        sizes[count++] = ((static_cast<size_t>(nulls.bit_count) + 63u) / 64u) *
            sizeof(uint64_t);
        if (nulls.layout == OMNI_SUBOP_MASK_DICTIONARY &&
            nulls.dictionary != nullptr && nulls.dictionary_count > 0) {
            ranges[count] = nulls.dictionary;
            sizes[count++] = static_cast<size_t>(nulls.dictionary_count) *
                sizeof(int32_t);
        }
    }
    if (rows.selected_bits != nullptr && rows.end > 0) {
        ranges[count] = rows.selected_bits;
        sizes[count++] = ((static_cast<size_t>(rows.end) + 63u) / 64u) *
            sizeof(uint64_t);
    } else if (rows.selected_bytes != nullptr && rows.end > 0) {
        ranges[count] = rows.selected_bytes;
        sizes[count++] = static_cast<size_t>(rows.end);
    }
    for (int index = 0; index < count; ++index) {
        const int32_t status = validate_decimal_range_against_state(
            ranges[index], sizes[index], rows, mapping, single_base,
            group_bases, layout, offsets);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

template <typename T>
int32_t validate_state_alias_for_column(
    const T* values,
    int32_t value_count,
    const OmniSubOpRowWindow& rows,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets) noexcept {
    if (values == nullptr || value_count <= 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    const size_t bytes = static_cast<size_t>(value_count) * sizeof(T);
    if (mapping == OMNI_SUBOP_STATE_SINGLE) {
        return state_range_overlaps(offsets, layout, single_base, values, bytes)
            ? OMNI_SUBOP_AGG_INVALID_BATCH : OMNI_SUBOP_AGG_OK;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!detail::row_is_selected(rows, row)) {
            continue;
        }
        if (state_range_overlaps(
                offsets, layout, group_bases[row], values, bytes)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

int32_t validate_raw_common(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    DecimalFieldOffsets* offsets) noexcept {
    return validate_decimal_common(
        plan, rows, nulls, mapping, single_base, group_bases, layout, offsets);
}

template <typename T>
int32_t validate_value_column_and_alias(
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    OmniSubOpValueLayout value_layout,
    int32_t reserved,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpRowWindow& rows,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets) noexcept {
    int32_t status = detail::validate_typed_column(
        value_layout, values, value_count, dictionary, dictionary_count,
        reserved, rows);
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    size_t value_bytes = 0;
    if (!detail::value_storage_bytes<T>(
            value_layout, value_count, reserved, &value_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const size_t dictionary_bytes = dictionary != nullptr
        ? static_cast<size_t>(dictionary_count) * sizeof(int32_t) : 0;
    return validate_decimal_input_aliases(
        values, value_bytes, dictionary, dictionary_bytes, nulls, rows,
        mapping, single_base, group_bases, layout, offsets);
}

template <
    OmniSubOpDecimalSumKind AccKind,
    OmniSubOpDecimalOverflowPolicy Policy>
int32_t dispatch_aos_merge_type(
    const OmniSubOpDecimalSumPlan& plan,
    const OmniSubOpDecimalSumMergeBatch& batch,
    const DecimalFieldOffsets& offsets,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    return dispatch_aos_merge<AccKind, Policy>(
        plan, batch.rows, batch.nulls, batch.partials, batch.state_mapping,
        batch.single_base, batch.group_bases, batch.state_layout, offsets,
        metrics);
}

int32_t validate_output_array(
    const void* pointer,
    size_t bytes) noexcept {
    return pointer != nullptr && detail::pointer_range_valid(pointer, bytes)
        ? OMNI_SUBOP_AGG_OK : OMNI_SUBOP_AGG_INVALID_BATCH;
}

bool outputs_overlap(const void* a, size_t as, const void* b, size_t bs) noexcept {
    return detail::ranges_overlap(a, as, b, bs);
}

} // namespace

int32_t decimal_sum_i64_update(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_RAW_UPDATE);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = validate_raw_common(
        *plan, batch->rows, batch->nulls, batch->state_mapping,
        batch->single_base, batch->group_bases, batch->state_layout, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = validate_value_column_and_alias(
        batch->values.values, batch->values.value_count,
        batch->values.dictionary, batch->values.dictionary_count,
        batch->values.layout, batch->values.reserved, batch->nulls, batch->rows,
        batch->state_mapping, batch->single_base, batch->group_bases,
        batch->state_layout, offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    const detail::ColumnView<int64_t> column = column_view(
        batch->values.layout, batch->values.values,
        batch->values.value_count, batch->values.dictionary,
        batch->values.dictionary_count, batch->values.reserved);
    if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
            ? dispatch_raw_update<int64_t, OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_WRAP_TRACK>(
                  *plan, batch->rows, batch->nulls, column,
                  batch->state_mapping, batch->single_base, batch->group_bases,
                  batch->state_layout, offsets, metrics)
            : dispatch_raw_update<int64_t, OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_STRICT_NULL>(
                  *plan, batch->rows, batch->nulls, column,
                  batch->state_mapping, batch->single_base, batch->group_bases,
                  batch->state_layout, offsets, metrics);
    }
    return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
        ? dispatch_raw_update<int64_t, OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_WRAP_TRACK>(
              *plan, batch->rows, batch->nulls, column, batch->state_mapping,
              batch->single_base, batch->group_bases, batch->state_layout,
              offsets, metrics)
        : dispatch_raw_update<int64_t, OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_STRICT_NULL>(
              *plan, batch->rows, batch->nulls, column, batch->state_mapping,
              batch->single_base, batch->group_bases, batch->state_layout,
              offsets, metrics);
}

int32_t decimal_sum_i128_update(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI128Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_RAW_UPDATE);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = validate_raw_common(
        *plan, batch->rows, batch->nulls, batch->state_mapping,
        batch->single_base, batch->group_bases, batch->state_layout, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = validate_value_column_and_alias(
        batch->values.values, batch->values.value_count,
        batch->values.dictionary, batch->values.dictionary_count,
        batch->values.layout, batch->values.reserved, batch->nulls, batch->rows,
        batch->state_mapping, batch->single_base, batch->group_bases,
        batch->state_layout, offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    const detail::ColumnView<OmniSubOpDecimalValueI128> column = column_view(
        batch->values.layout, batch->values.values, batch->values.value_count,
        batch->values.dictionary, batch->values.dictionary_count,
        batch->values.reserved);
    if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
            ? dispatch_raw_update<OmniSubOpDecimalValueI128,
                  OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_WRAP_TRACK>(
                  *plan, batch->rows, batch->nulls, column,
                  batch->state_mapping, batch->single_base, batch->group_bases,
                  batch->state_layout, offsets, metrics)
            : dispatch_raw_update<OmniSubOpDecimalValueI128,
                  OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_STRICT_NULL>(
                  *plan, batch->rows, batch->nulls, column,
                  batch->state_mapping, batch->single_base, batch->group_bases,
                  batch->state_layout, offsets, metrics);
    }
    return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
        ? dispatch_raw_update<OmniSubOpDecimalValueI128,
              OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_WRAP_TRACK>(
              *plan, batch->rows, batch->nulls, column, batch->state_mapping,
              batch->single_base, batch->group_bases, batch->state_layout,
              offsets, metrics)
        : dispatch_raw_update<OmniSubOpDecimalValueI128,
              OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_STRICT_NULL>(
              *plan, batch->rows, batch->nulls, column, batch->state_mapping,
              batch->single_base, batch->group_bases, batch->state_layout,
              offsets, metrics);
}

int32_t decimal_sum_merge(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_MERGE);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = validate_decimal_common(
        *plan, batch->rows, batch->nulls, batch->state_mapping,
        batch->single_base, batch->group_bases, batch->state_layout, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = validate_value_column_and_alias(
        batch->partials.values, batch->partials.value_count,
        batch->partials.dictionary, batch->partials.dictionary_count,
        batch->partials.layout, batch->partials.reserved, batch->nulls,
        batch->rows, batch->state_mapping, batch->single_base, batch->group_bases,
        batch->state_layout, offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
            ? dispatch_aos_merge_type<OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_WRAP_TRACK>(*plan, *batch, offsets, metrics)
            : dispatch_aos_merge_type<OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_STRICT_NULL>(*plan, *batch, offsets, metrics);
    }
    return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
        ? dispatch_aos_merge_type<OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_WRAP_TRACK>(*plan, *batch, offsets, metrics)
        : dispatch_aos_merge_type<OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_STRICT_NULL>(*plan, *batch, offsets, metrics);
}

int32_t decimal_sum_soa_merge(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumSoAMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_MERGE);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = validate_decimal_common(
        *plan, batch->rows, batch->nulls, batch->state_mapping,
        batch->single_base, batch->group_bases, batch->state_layout, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch->reserved != 0 ||
        !valid_child_offset(batch->empty_value_row_offset, batch->rows) ||
        !valid_child_offset(batch->invalid_value_row_offset, batch->rows) ||
        !valid_child_offset(batch->overflow_value_row_offset, batch->rows)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    status = validate_value_column_and_alias(
        batch->sums.values, batch->sums.value_count, batch->sums.dictionary,
        batch->sums.dictionary_count, batch->sums.layout, batch->sums.reserved,
        batch->sum_nulls, batch->rows, batch->state_mapping, batch->single_base,
        batch->group_bases, batch->state_layout, offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = detail::validate_null_mask(batch->sum_nulls, batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    const OmniSubOpRowWindow empty_rows = child_rows(
        batch->rows, batch->empty_value_row_offset);
    status = detail::validate_typed_column(
        batch->empty_flags.layout, batch->empty_flags.values,
        batch->empty_flags.value_count, batch->empty_flags.dictionary,
        batch->empty_flags.dictionary_count, batch->empty_flags.reserved,
        empty_rows);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = detail::validate_null_mask(batch->empty_nulls, batch->rows);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = validate_decimal_input_aliases(
        batch->empty_flags.values,
        static_cast<size_t>(batch->empty_flags.value_count) * sizeof(uint8_t),
        batch->empty_flags.dictionary,
        batch->empty_flags.dictionary != nullptr
            ? static_cast<size_t>(batch->empty_flags.dictionary_count) *
                  sizeof(int32_t)
            : 0,
        batch->empty_nulls, batch->rows, batch->state_mapping,
        batch->single_base, batch->group_bases, batch->state_layout, offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    bool has_invalid = false;
    const OmniSubOpRowWindow invalid_rows = child_rows(
        batch->rows, batch->invalid_value_row_offset);
    status = validate_optional_column(
        batch->invalid_flags.layout, batch->invalid_flags.values,
        batch->invalid_flags.value_count, batch->invalid_flags.dictionary,
        batch->invalid_flags.dictionary_count, batch->invalid_flags.reserved,
        invalid_rows, &has_invalid);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (has_invalid) {
        status = detail::validate_null_mask(batch->invalid_nulls, batch->rows);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_decimal_input_aliases(
            batch->invalid_flags.values,
            static_cast<size_t>(batch->invalid_flags.value_count) * sizeof(uint8_t),
            batch->invalid_flags.dictionary,
            batch->invalid_flags.dictionary != nullptr
                ? static_cast<size_t>(batch->invalid_flags.dictionary_count) *
                      sizeof(int32_t)
                : 0,
            batch->invalid_nulls, batch->rows, batch->state_mapping,
            batch->single_base, batch->group_bases, batch->state_layout,
            offsets);
        if (status != OMNI_SUBOP_AGG_OK) return status;
    }
    bool has_overflow = false;
    const OmniSubOpRowWindow overflow_rows = child_rows(
        batch->rows, batch->overflow_value_row_offset);
    status = validate_optional_column(
        batch->overflows.layout, batch->overflows.values,
        batch->overflows.value_count, batch->overflows.dictionary,
        batch->overflows.dictionary_count, batch->overflows.reserved,
        overflow_rows, &has_overflow);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (has_overflow) {
        status = detail::validate_null_mask(batch->overflow_nulls, batch->rows);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_decimal_input_aliases(
            batch->overflows.values,
            static_cast<size_t>(batch->overflows.value_count) * sizeof(int64_t),
            batch->overflows.dictionary,
            batch->overflows.dictionary != nullptr
                ? static_cast<size_t>(batch->overflows.dictionary_count) *
                      sizeof(int32_t)
                : 0,
            batch->overflow_nulls, batch->rows, batch->state_mapping,
            batch->single_base, batch->group_bases, batch->state_layout,
            offsets);
        if (status != OMNI_SUBOP_AGG_OK) return status;
    }
    DecimalSoAFlagValidator validator(*batch);
    status = detail::dispatch_count(
        plan->header, batch->rows, batch->nulls, validator, nullptr);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
            ? dispatch_soa_merge<OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_WRAP_TRACK>(*plan, *batch, offsets, metrics)
            : dispatch_soa_merge<OMNI_SUBOP_DECIMAL_SUM_I64,
                  OMNI_SUBOP_DECIMAL_STRICT_NULL>(*plan, *batch, offsets, metrics);
    }
    return plan->overflow_policy == OMNI_SUBOP_DECIMAL_WRAP_TRACK
        ? dispatch_soa_merge<OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_WRAP_TRACK>(*plan, *batch, offsets, metrics)
        : dispatch_soa_merge<OMNI_SUBOP_DECIMAL_SUM_I128,
              OMNI_SUBOP_DECIMAL_STRICT_NULL>(*plan, *batch, offsets, metrics);
}

int32_t decimal_sum_extract(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumExtractBatch* batch) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_EXTRACT);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = detail::normalize_decimal_layout(
        batch->state_layout, plan->accumulator_kind, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = detail::validate_decimal_extract_groups(
        batch->state_layout, offsets, batch->num_groups, batch->group_bases);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch->num_groups > 0) {
        const size_t value_bytes =
            static_cast<size_t>(batch->num_groups) *
            sizeof(OmniSubOpDecimalValueI128);
        status = validate_output_array(
            batch->output.values, value_bytes);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_output_array(
            batch->output.null_flags,
            static_cast<size_t>(batch->num_groups));
        if (status != OMNI_SUBOP_AGG_OK) return status;
        if (outputs_overlap(
                batch->output.values, value_bytes,
                batch->output.null_flags,
                static_cast<size_t>(batch->num_groups)) ||
            detail::ranges_overlap(
                batch->output.values, value_bytes, batch->group_bases,
                static_cast<size_t>(batch->num_groups) * sizeof(char*)) ||
            detail::ranges_overlap(
                batch->output.null_flags,
                static_cast<size_t>(batch->num_groups),
                batch->group_bases,
                static_cast<size_t>(batch->num_groups) * sizeof(char*))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        for (int32_t group = 0; group < batch->num_groups; ++group) {
            char* base = batch->group_bases[group];
            if (state_range_overlaps(
                    offsets, batch->state_layout, base, batch->output.values,
                    value_bytes) ||
                state_range_overlaps(
                    offsets, batch->state_layout, base,
                    batch->output.null_flags,
                    static_cast<size_t>(batch->num_groups))) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
    }
    for (int32_t group = 0; group < batch->num_groups; ++group) {
        char* base = batch->group_bases[group];
        const OmniSubOpAggregateLogicalState logical =
            detail::read_decimal_logical_state(batch->state_layout, offsets, base);
        const size_t value_offset =
            static_cast<size_t>(group) * sizeof(OmniSubOpDecimalValueI128);
        if (logical != OMNI_SUBOP_LOGICAL_STATE_NORMAL) {
            const OmniSubOpDecimalValueI128 zero{};
            std::memcpy(
                reinterpret_cast<char*>(batch->output.values) + value_offset,
                &zero, sizeof(zero));
            batch->output.null_flags[group] = 1;
            continue;
        }
        const int64_t overflow =
            detail::decimal_load_overflow(offsets, base);
        OmniSubOpDecimalValueI128 adjusted{};
        bool valid = false;
        if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
            valid = detail::adjust_decimal_sum_i64(
                    detail::decimal_load_i64_sum(offsets, base),
                    overflow, &adjusted) &&
                detail::decimal_fits_precision(
                    adjusted, plan->result_precision);
        } else {
            valid = detail::adjust_decimal_sum_i128(
                detail::decimal_load_i128_sum(offsets, base),
                overflow, &adjusted) &&
                detail::decimal_fits_precision(
                    adjusted, plan->result_precision);
        }
        if (valid) {
            std::memcpy(
                reinterpret_cast<char*>(batch->output.values) + value_offset,
                &adjusted, sizeof(adjusted));
            batch->output.null_flags[group] = 0;
        } else {
            const OmniSubOpDecimalValueI128 zero{};
            std::memcpy(
                reinterpret_cast<char*>(batch->output.values) + value_offset,
                &zero, sizeof(zero));
            batch->output.null_flags[group] = 1;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

int32_t decimal_sum_partial_extract(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumPartialExtractBatch* batch) noexcept {
    if (plan == nullptr) return OMNI_SUBOP_AGG_INVALID_PLAN;
    int32_t status = validate_plan(*plan, OMNI_SUBOP_PHASE_EXTRACT);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch == nullptr) return OMNI_SUBOP_AGG_INVALID_BATCH;
    DecimalFieldOffsets offsets{};
    status = detail::normalize_decimal_layout(
        batch->state_layout, plan->accumulator_kind, &offsets);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    status = detail::validate_decimal_extract_groups(
        batch->state_layout, offsets, batch->num_groups, batch->group_bases);
    if (status != OMNI_SUBOP_AGG_OK) return status;
    if (batch->num_groups > 0) {
        const size_t group_count = static_cast<size_t>(batch->num_groups);
        const size_t sum_bytes = group_count * sizeof(OmniSubOpDecimalValueI128);
        status = validate_output_array(
            batch->output.sums, sum_bytes);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_output_array(
            batch->output.overflow, group_count * sizeof(int64_t));
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_output_array(
            batch->output.null_flags, group_count);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_output_array(
            batch->output.empty_flags, group_count);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        status = validate_output_array(
            batch->output.invalid_flags, group_count);
        if (status != OMNI_SUBOP_AGG_OK) return status;
        const void* arrays[] = {
            batch->output.sums, batch->output.overflow,
            batch->output.null_flags, batch->output.empty_flags,
            batch->output.invalid_flags};
        const size_t sizes[] = {
            sum_bytes, group_count * sizeof(int64_t), group_count,
            group_count, group_count};
        for (int32_t left = 0; left < 5; ++left) {
            for (int32_t right = left + 1; right < 5; ++right) {
                if (outputs_overlap(arrays[left], sizes[left],
                                    arrays[right], sizes[right])) {
                    return OMNI_SUBOP_AGG_INVALID_BATCH;
                }
            }
            if (detail::ranges_overlap(
                    arrays[left], sizes[left], batch->group_bases,
                    static_cast<size_t>(batch->num_groups) * sizeof(char*))) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
            for (int32_t group = 0; group < batch->num_groups; ++group) {
                if (state_range_overlaps(
                        offsets, batch->state_layout,
                        batch->group_bases[group], arrays[left],
                        sizes[left])) {
                    return OMNI_SUBOP_AGG_INVALID_BATCH;
                }
            }
        }
    }
    for (int32_t group = 0; group < batch->num_groups; ++group) {
        char* base = batch->group_bases[group];
        const OmniSubOpAggregateLogicalState logical =
            detail::read_decimal_logical_state(batch->state_layout, offsets, base);
        const int64_t overflow =
            detail::decimal_load_overflow(offsets, base);
        OmniSubOpDecimalValueI128 sum{};
        if (plan->accumulator_kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
            sum = detail::i128_from_i64(
                detail::decimal_load_i64_sum(offsets, base));
        } else {
            sum = detail::decimal_load_i128_sum(offsets, base);
        }
        std::memcpy(
            reinterpret_cast<char*>(batch->output.sums) +
                static_cast<size_t>(group) * sizeof(sum),
            &sum, sizeof(sum));
        detail::store_i64_unaligned(
            reinterpret_cast<char*>(batch->output.overflow) +
                static_cast<size_t>(group) * sizeof(int64_t),
            overflow);
        batch->output.empty_flags[group] =
            logical == OMNI_SUBOP_LOGICAL_STATE_EMPTY ? 1 : 0;
        batch->output.invalid_flags[group] =
            logical == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED ? 1 : 0;
        batch->output.null_flags[group] =
            logical == OMNI_SUBOP_LOGICAL_STATE_NORMAL ? 0 : 1;
        if (logical == OMNI_SUBOP_LOGICAL_STATE_EMPTY) {
            const OmniSubOpDecimalValueI128 zero{};
            std::memcpy(
                reinterpret_cast<char*>(batch->output.sums) +
                    static_cast<size_t>(group) * sizeof(zero),
                &zero, sizeof(zero));
            detail::store_i64_unaligned(
                reinterpret_cast<char*>(batch->output.overflow) +
                    static_cast<size_t>(group) * sizeof(int64_t),
                0);
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

} // namespace omni_subop::aggregate::v3::kernel

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_i64_update_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_i64_update(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_i128_update_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI128Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_i128_update(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_merge_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_merge(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_soa_merge_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumSoAMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_soa_merge(
        plan, batch, metrics);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_extract_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_extract(plan, batch);
}

extern "C" OMNI_SUBOP_AGGREGATE_API int32_t
omni_subop_decimal_sum_partial_extract_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumPartialExtractBatch* batch)
    OMNI_SUBOP_AGGREGATE_NOEXCEPT {
    return omni_subop::aggregate::v3::kernel::decimal_sum_partial_extract(
        plan, batch);
}
