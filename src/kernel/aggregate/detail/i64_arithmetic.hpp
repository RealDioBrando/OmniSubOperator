#ifndef OMNI_SUBOP_AGGREGATE_I64_ARITHMETIC_HPP
#define OMNI_SUBOP_AGGREGATE_I64_ARITHMETIC_HPP

#include <cstdint>
#include <limits>

namespace omni_subop::aggregate::v3::detail {

inline int64_t wrap_add_i64(int64_t left, int64_t right) noexcept {
    return static_cast<int64_t>(
        static_cast<uint64_t>(left) + static_cast<uint64_t>(right));
}

inline bool checked_add_i64(
    int64_t left,
    int64_t right,
    int64_t* result) noexcept {
    if (right > 0 &&
        left > std::numeric_limits<int64_t>::max() - right) {
        return false;
    }
    if (right < 0 &&
        left < std::numeric_limits<int64_t>::min() - right) {
        return false;
    }
    *result = left + right;
    return true;
}

inline bool checked_increment_i64(int64_t* value) noexcept {
    if (*value < 0 || *value == std::numeric_limits<int64_t>::max()) {
        return false;
    }
    ++*value;
    return true;
}

inline bool checked_add_count(int64_t counter, int64_t delta) noexcept {
    return delta >= 0 && counter >= 0 &&
        delta <= std::numeric_limits<int64_t>::max() - counter;
}

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_I64_ARITHMETIC_HPP
