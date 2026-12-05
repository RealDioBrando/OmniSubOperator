#ifndef OMNI_SUBOP_AGGREGATE_DECIMAL_ARITHMETIC_HPP
#define OMNI_SUBOP_AGGREGATE_DECIMAL_ARITHMETIC_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

#include <cstdint>
#include <limits>

namespace omni_subop::aggregate::v3::detail {

struct U128 {
    uint64_t high;
    uint64_t low;
};

inline U128 u128_from_i128(OmniSubOpDecimalValueI128 value) noexcept {
    return U128{static_cast<uint64_t>(value.high), value.low};
}

inline OmniSubOpDecimalValueI128 i128_from_u128(U128 value) noexcept {
    return OmniSubOpDecimalValueI128{
        static_cast<int64_t>(value.high), value.low};
}

inline bool i128_is_negative(OmniSubOpDecimalValueI128 value) noexcept {
    return value.high < 0;
}

inline bool u128_less(U128 left, U128 right) noexcept {
    return left.high < right.high ||
        (left.high == right.high && left.low < right.low);
}

inline bool u128_less_equal(U128 left, U128 right) noexcept {
    return !u128_less(right, left);
}

inline bool u128_is_zero(U128 value) noexcept {
    return value.high == 0 && value.low == 0;
}

inline U128 u128_add(U128 left, U128 right) noexcept {
    const uint64_t low = left.low + right.low;
    const uint64_t carry = low < left.low ? 1u : 0u;
    return U128{left.high + right.high + carry, low};
}

inline U128 u128_negate(U128 value) noexcept {
    return U128{~value.high + (value.low == 0 ? 1u : 0u),
                ~value.low + 1u};
}

inline int i128_compare(
    OmniSubOpDecimalValueI128 left,
    OmniSubOpDecimalValueI128 right) noexcept {
    if (left.high < right.high) {
        return -1;
    }
    if (left.high > right.high) {
        return 1;
    }
    if (left.low < right.low) {
        return -1;
    }
    if (left.low > right.low) {
        return 1;
    }
    return 0;
}

inline OmniSubOpDecimalValueI128 i128_from_i64(int64_t value) noexcept {
    return OmniSubOpDecimalValueI128{
        value < 0 ? -1 : 0, static_cast<uint64_t>(value)};
}

inline int64_t i128_to_i64_unchecked(
    OmniSubOpDecimalValueI128 value) noexcept {
    return static_cast<int64_t>(value.low);
}

inline bool i128_to_i64(
    OmniSubOpDecimalValueI128 value,
    int64_t* result) noexcept {
    if (value.high == 0 &&
        value.low <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        *result = static_cast<int64_t>(value.low);
        return true;
    }
    if (value.high == -1 &&
        value.low >= static_cast<uint64_t>(std::numeric_limits<int64_t>::min())) {
        *result = static_cast<int64_t>(value.low);
        return true;
    }
    return false;
}

inline OmniSubOpDecimalValueI128 add_i128_with_overflow(
    OmniSubOpDecimalValueI128 left,
    OmniSubOpDecimalValueI128 right,
    int64_t* overflow_delta) noexcept {
    // Velox represents an overflowing same-sign sum as the carry out of bit
    // 127 plus the lower 127 magnitude bits, negated for negative operands.
    const bool left_negative = i128_is_negative(left);
    const bool right_negative = i128_is_negative(right);
    if (left_negative != right_negative) {
        *overflow_delta = 0;
        return i128_from_u128(u128_add(
            u128_from_i128(left), u128_from_i128(right)));
    }

    const U128 left_magnitude = left_negative
        ? u128_negate(u128_from_i128(left))
        : u128_from_i128(left);
    const U128 right_magnitude = right_negative
        ? u128_negate(u128_from_i128(right))
        : u128_from_i128(right);
    const U128 magnitude_sum = u128_add(left_magnitude, right_magnitude);
    const uint64_t carry = (magnitude_sum.high >> 63) & 1u;
    const U128 lower_magnitude{
        magnitude_sum.high & static_cast<uint64_t>(
            std::numeric_limits<int64_t>::max()),
        magnitude_sum.low};
    *overflow_delta = left_negative
        ? -static_cast<int64_t>(carry)
        : static_cast<int64_t>(carry);
    return i128_from_u128(
        left_negative ? u128_negate(lower_magnitude) : lower_magnitude);
}

inline int64_t add_i64_with_overflow(
    int64_t left,
    int64_t right,
    int64_t* overflow_delta) noexcept {
    // The 64-bit accumulator uses the analogous lower-63-bit representation.
    const bool left_negative = left < 0;
    const bool right_negative = right < 0;
    if (left_negative != right_negative) {
        *overflow_delta = 0;
        return left + right;
    }

    const uint64_t left_magnitude = left_negative
        ? uint64_t{0} - static_cast<uint64_t>(left)
        : static_cast<uint64_t>(left);
    const uint64_t right_magnitude = right_negative
        ? uint64_t{0} - static_cast<uint64_t>(right)
        : static_cast<uint64_t>(right);
    // Keep the full 65-bit magnitude sum so the carry count is 0, 1, or 2.
    const U128 magnitude_sum = u128_add(
        U128{0, left_magnitude}, U128{0, right_magnitude});
    const uint64_t carry = (magnitude_sum.high << 1) |
        (magnitude_sum.low >> 63);
    const uint64_t lower_magnitude = magnitude_sum.low &
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    const uint64_t result = left_negative
        ? uint64_t{0} - lower_magnitude
        : lower_magnitude;
    *overflow_delta = left_negative
        ? -static_cast<int64_t>(carry)
        : static_cast<int64_t>(carry);
    return static_cast<int64_t>(result);
}

inline uint64_t multiply_u64_by_ten(
    uint64_t value,
    uint64_t* carry) noexcept {
    const uint64_t low_part = value & 0xffffffffULL;
    const uint64_t high_part = value >> 32;
    const uint64_t low_product = low_part * 10u;
    const uint64_t high_product = high_part * 10u + (low_product >> 32);
    *carry = high_product >> 32;
    return (low_product & 0xffffffffULL) | (high_product << 32);
}

inline U128 u128_multiply_ten(U128 value) noexcept {
    uint64_t carry = 0;
    const uint64_t low = multiply_u64_by_ten(value.low, &carry);
    const uint64_t high = value.high * 10u + carry;
    return U128{high, low};
}

inline U128 decimal_power_of_ten(unsigned precision) noexcept {
    U128 result{0, 1};
    for (unsigned index = 0; index < precision; ++index) {
        result = u128_multiply_ten(result);
    }
    return result;
}

inline U128 absolute_i128(OmniSubOpDecimalValueI128 value) noexcept {
    const U128 raw = u128_from_i128(value);
    return value.high < 0 ? u128_negate(raw) : raw;
}

inline bool decimal_fits_precision(
    OmniSubOpDecimalValueI128 value,
    uint8_t precision) noexcept {
    if (precision >= 39) {
        return false;
    }
    U128 limit = decimal_power_of_ten(precision);
    limit.low -= 1u;
    if (limit.low == std::numeric_limits<uint64_t>::max()) {
        --limit.high;
    }
    return u128_less_equal(absolute_i128(value), limit);
}

inline bool adjust_decimal_sum_i128(
    OmniSubOpDecimalValueI128 sum,
    int64_t overflow,
    OmniSubOpDecimalValueI128* adjusted) noexcept {
    if (overflow == 0) {
        *adjusted = sum;
        return true;
    }
    const U128 two_to_127{0x8000000000000000ULL, 0};
    if (overflow == 1 && i128_is_negative(sum)) {
        *adjusted = i128_from_u128(u128_add(u128_from_i128(sum), two_to_127));
        return true;
    }
    if (overflow == -1 && !i128_is_negative(sum) &&
        !u128_is_zero(u128_from_i128(sum))) {
        *adjusted = i128_from_u128(u128_add(u128_from_i128(sum), two_to_127));
        return true;
    }
    return false;
}

inline bool adjust_decimal_sum_i64(
    int64_t sum,
    int64_t overflow,
    OmniSubOpDecimalValueI128* adjusted) noexcept {
    // overflow * 2^63 fits in I128 for every int64 overflow count.
    const bool overflow_negative = overflow < 0;
    const uint64_t overflow_magnitude = overflow_negative
        ? uint64_t{0} - static_cast<uint64_t>(overflow)
        : static_cast<uint64_t>(overflow);
    U128 overflow_units{
        overflow_magnitude >> 1, overflow_magnitude << 63};
    if (overflow_negative) {
        overflow_units = u128_negate(overflow_units);
    }
    *adjusted = i128_from_u128(u128_add(
        u128_from_i128(i128_from_i64(sum)), overflow_units));
    return true;
}

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_DECIMAL_ARITHMETIC_HPP
