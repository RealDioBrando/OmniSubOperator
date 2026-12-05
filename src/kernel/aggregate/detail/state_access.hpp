#ifndef OMNI_SUBOP_AGGREGATE_STATE_ACCESS_HPP
#define OMNI_SUBOP_AGGREGATE_STATE_ACCESS_HPP

#include "aggregate_common.hpp"

namespace omni_subop::aggregate::v3::detail {

template <OmniSubOpStateMapping Mapping>
class ValueStateBase {
public:
    explicit ValueStateBase(const OmniSubOpI64ValueStateView& state) noexcept
        : state_(state) {}

    char* base(int32_t row) const noexcept {
        if constexpr (Mapping == OMNI_SUBOP_STATE_SINGLE) {
            (void)row;
            return state_.single_base;
        } else {
            return state_.group_bases[row];
        }
    }

private:
    const OmniSubOpI64ValueStateView& state_;
};

template <OmniSubOpStateMapping Mapping>
class CounterStateValue {
public:
    explicit CounterStateValue(const OmniSubOpI64CounterStateView& state) noexcept
        : state_(state) {}

    char* address(int32_t row) const noexcept {
        if constexpr (Mapping == OMNI_SUBOP_STATE_POINTERS) {
            return reinterpret_cast<char*>(state_.state_pointers[row]);
        } else if constexpr (Mapping == OMNI_SUBOP_STATE_SINGLE) {
            (void)row;
            return state_.single_base + state_.value_offset;
        } else {
            return state_.group_bases[row] + state_.value_offset;
        }
    }

    int64_t load(int32_t row) const noexcept {
        return load_i64_unaligned(address(row));
    }

    void store(int32_t row, int64_t value) const noexcept {
        store_i64_unaligned(address(row), value);
    }

private:
    const OmniSubOpI64CounterStateView& state_;
};

template <OmniSubOpStateMapping Mapping>
class DecimalStateBase {
public:
    explicit DecimalStateBase(
        OmniSubOpStateMapping mapping,
        char* single_base,
        char* const* group_bases) noexcept
        : mapping_(mapping), single_base_(single_base), group_bases_(group_bases) {}

    char* base(int32_t row) const noexcept {
        return mapping_ == OMNI_SUBOP_STATE_SINGLE
            ? single_base_
            : group_bases_[row];
    }

    OmniSubOpStateMapping mapping() const noexcept { return mapping_; }

private:
    OmniSubOpStateMapping mapping_;
    char* single_base_;
    char* const* group_bases_;
};

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_STATE_ACCESS_HPP
