#ifndef OMNI_SUBOP_AGGREGATE_COMMON_HPP
#define OMNI_SUBOP_AGGREGATE_COMMON_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace omni_subop::aggregate::v3::detail {

constexpr uint32_t kAllowedPlanFlags = OMNI_SUBOP_PLAN_METRICS;
constexpr int32_t kDenseWordThreshold = 32;

inline uint32_t popcount64(uint64_t value) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    return static_cast<uint32_t>(__builtin_popcountll(value));
#else
    uint32_t count = 0;
    while (value != 0) {
        value &= value - 1;
        ++count;
    }
    return count;
#endif
}

inline uint32_t trailing_zero64(uint64_t value) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    return value == 0 ? 64u : static_cast<uint32_t>(__builtin_ctzll(value));
#else
    if (value == 0) {
        return 64u;
    }
    uint32_t count = 0;
    while ((value & 1ULL) == 0) {
        value >>= 1;
        ++count;
    }
    return count;
#endif
}

inline int64_t load_i64_unaligned(const void* pointer) noexcept {
    int64_t value = 0;
    std::memcpy(&value, pointer, sizeof(value));
    return value;
}

inline void store_i64_unaligned(void* pointer, int64_t value) noexcept {
    std::memcpy(pointer, &value, sizeof(value));
}

inline uint64_t load_u64_unaligned(const void* pointer) noexcept {
    uint64_t value = 0;
    std::memcpy(&value, pointer, sizeof(value));
    return value;
}

inline void store_u64_unaligned(void* pointer, uint64_t value) noexcept {
    std::memcpy(pointer, &value, sizeof(value));
}

template <typename T>
inline bool aligned_for(const void* pointer) noexcept {
    return pointer != nullptr &&
        (reinterpret_cast<uintptr_t>(pointer) % alignof(T)) == 0;
}

inline bool pointer_range_valid(const void* pointer, size_t bytes) noexcept {
    if (pointer == nullptr || bytes == 0) {
        return pointer != nullptr || bytes == 0;
    }
    const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
    return address <= std::numeric_limits<uintptr_t>::max() - bytes;
}

inline bool ranges_overlap(
    const void* left,
    size_t left_bytes,
    const void* right,
    size_t right_bytes) noexcept {
    if (left == nullptr || right == nullptr || left_bytes == 0 || right_bytes == 0) {
        return false;
    }
    const uintptr_t l = reinterpret_cast<uintptr_t>(left);
    const uintptr_t r = reinterpret_cast<uintptr_t>(right);
    if (l > std::numeric_limits<uintptr_t>::max() - left_bytes ||
        r > std::numeric_limits<uintptr_t>::max() - right_bytes) {
        return true;
    }
    return l < r + right_bytes && r < l + left_bytes;
}

inline bool value_layout_is_native_i128(
    OmniSubOpValueLayout layout) noexcept {
    return layout == OMNI_SUBOP_VALUE_FLAT_NATIVE_I128 ||
        layout == OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128 ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128;
}

inline bool value_layout_is_native_i64(
    OmniSubOpValueLayout layout) noexcept {
    return layout == OMNI_SUBOP_VALUE_FLAT_NATIVE_I64 ||
        layout == OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64 ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64;
}

inline bool value_layout_is_bitpacked_u8(
    OmniSubOpValueLayout layout) noexcept {
    return layout == OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8 ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8;
}

inline bool valid_value_layout(OmniSubOpValueLayout layout) noexcept {
    return layout == OMNI_SUBOP_VALUE_FLAT ||
        layout == OMNI_SUBOP_VALUE_CONSTANT ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY ||
        value_layout_is_native_i128(layout) ||
        value_layout_is_native_i64(layout) ||
        value_layout_is_bitpacked_u8(layout);
}

template <typename T>
inline bool value_storage_bytes(
    OmniSubOpValueLayout layout,
    int32_t value_count,
    int32_t reserved,
    size_t* bytes) noexcept {
    if (bytes == nullptr || value_count < 0) {
        return false;
    }
    if (value_layout_is_bitpacked_u8(layout)) {
        if (reserved < 0 || reserved > 63) {
            return false;
        }
        const int64_t total_bits =
            static_cast<int64_t>(reserved) + value_count;
        *bytes = static_cast<size_t>((total_bits + 7) / 8);
        return true;
    }
    const size_t element_size = value_layout_is_native_i64(layout)
        ? sizeof(int64_t)
        : value_layout_is_native_i128(layout)
            ? sizeof(OmniSubOpDecimalValueI128)
            : sizeof(T);
    const size_t count = static_cast<size_t>(value_count);
    if (count > std::numeric_limits<size_t>::max() / element_size) {
        return false;
    }
    *bytes = count * element_size;
    return true;
}

inline bool valid_mask_layout(OmniSubOpMaskLayout layout) noexcept {
    return layout == OMNI_SUBOP_MASK_NONE ||
        layout == OMNI_SUBOP_MASK_ROW ||
        layout == OMNI_SUBOP_MASK_CONSTANT ||
        layout == OMNI_SUBOP_MASK_DICTIONARY;
}

inline bool valid_mask_polarity(OmniSubOpMaskPolarity polarity) noexcept {
    return polarity == OMNI_SUBOP_SET_MEANS_NULL ||
        polarity == OMNI_SUBOP_SET_MEANS_VALID;
}

inline bool valid_state_mapping(OmniSubOpStateMapping mapping) noexcept {
    return mapping == OMNI_SUBOP_STATE_SINGLE ||
        mapping == OMNI_SUBOP_STATE_GROUP_BASES ||
        mapping == OMNI_SUBOP_STATE_POINTERS;
}

inline bool valid_empty_polarity(OmniSubOpAggregateFlagPolarity polarity) noexcept {
    return polarity == OMNI_SUBOP_SET_MEANS_EMPTY ||
        polarity == OMNI_SUBOP_SET_MEANS_HAS_VALUE;
}

inline bool valid_null_count_policy(OmniSubOpNullCountPolicy policy) noexcept {
    return policy == OMNI_SUBOP_NULL_COUNT_NONE ||
        policy == OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR;
}

inline bool valid_backend_policy(OmniSubOpBackendPolicy backend) noexcept {
    return backend == OMNI_SUBOP_BACKEND_AUTO ||
        backend == OMNI_SUBOP_BACKEND_SCALAR ||
        backend == OMNI_SUBOP_BACKEND_SVE ||
        backend == OMNI_SUBOP_BACKEND_NEON ||
        backend == OMNI_SUBOP_BACKEND_AVX2 ||
        backend == OMNI_SUBOP_BACKEND_AVX512;
}

inline int32_t validate_plan_header(
    const OmniSubOpAggregatePlanHeader& header,
    uint16_t expected_operator,
    uint16_t expected_phase) noexcept {
    if (header.abi_version != OMNI_SUBOP_AGGREGATE_ABI_VERSION ||
        header.operator_id != expected_operator ||
        header.phase != expected_phase ||
        (header.flags & ~kAllowedPlanFlags) != 0 ||
        header.reserved[0] != 0 || header.reserved[1] != 0 ||
        header.reserved[2] != 0 || !valid_backend_policy(header.backend)) {
        return OMNI_SUBOP_AGG_INVALID_PLAN;
    }
    if (header.backend == OMNI_SUBOP_BACKEND_AUTO ||
        header.backend == OMNI_SUBOP_BACKEND_SCALAR) {
        return OMNI_SUBOP_AGG_OK;
    }
    /* Architecture-specific backends are declared in the ABI but are not
       present in this scalar delivery. */
    return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
}

inline bool valid_selection_layout(OmniSubOpSelectionLayout layout) noexcept {
    return layout == OMNI_SUBOP_SELECTION_AUTO ||
        layout == OMNI_SUBOP_SELECTION_ALL ||
        layout == OMNI_SUBOP_SELECTION_BITSET ||
        layout == OMNI_SUBOP_SELECTION_BYTE_ARRAY;
}

inline int32_t validate_row_window(const OmniSubOpRowWindow& rows) noexcept {
    if (rows.begin < 0 || rows.end < rows.begin ||
        rows.begin > rows.end || rows.value_row_offset < 0 ||
        rows.reserved != 0 || rows.reserved2 != 0 ||
        !valid_selection_layout(rows.selection_layout)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const int64_t source_end =
        static_cast<int64_t>(rows.value_row_offset) + rows.end;
    if (source_end > std::numeric_limits<int32_t>::max()) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const bool has_bits = rows.selected_bits != nullptr;
    const bool has_bytes = rows.selected_bytes != nullptr;
    switch (rows.selection_layout) {
    case OMNI_SUBOP_SELECTION_AUTO:
        if (has_bits && has_bytes) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        break;
    case OMNI_SUBOP_SELECTION_ALL:
        if (has_bits || has_bytes) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        break;
    case OMNI_SUBOP_SELECTION_BITSET:
        if (!has_bits || has_bytes) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        break;
    case OMNI_SUBOP_SELECTION_BYTE_ARRAY:
        if (has_bits || !has_bytes) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        break;
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (has_bits && !aligned_for<uint64_t>(rows.selected_bits)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (has_bits && rows.end != 0) {
        const size_t word_count =
            (static_cast<size_t>(rows.end) + 63u) / 64u;
        if (!pointer_range_valid(rows.selected_bits,
                                 word_count * sizeof(uint64_t))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    if (has_bytes && rows.end != 0 &&
        !pointer_range_valid(rows.selected_bytes, static_cast<size_t>(rows.end))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool row_is_selected(const OmniSubOpRowWindow& rows, int32_t row) noexcept {
    if (rows.selection_layout == OMNI_SUBOP_SELECTION_BYTE_ARRAY ||
        (rows.selection_layout == OMNI_SUBOP_SELECTION_AUTO &&
         rows.selected_bits == nullptr && rows.selected_bytes != nullptr)) {
        return rows.selected_bytes[row] != 0;
    }
    if (rows.selection_layout == OMNI_SUBOP_SELECTION_ALL ||
        (rows.selection_layout == OMNI_SUBOP_SELECTION_AUTO &&
         rows.selected_bits == nullptr && rows.selected_bytes == nullptr)) {
        return true;
    }
    return rows.selected_bits != nullptr &&
        (rows.selected_bits[static_cast<uint32_t>(row) >> 6] &
         (1ULL << (static_cast<uint32_t>(row) & 63))) != 0;
}

template <typename T>
inline int32_t validate_typed_column(
    OmniSubOpValueLayout layout,
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    int32_t reserved,
    const OmniSubOpRowWindow& rows) noexcept {
    if (!valid_value_layout(layout) || values == nullptr || value_count < 0) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    const bool native_i128 = value_layout_is_native_i128(layout);
    const bool native_i64 = value_layout_is_native_i64(layout);
    const bool bitpacked_u8 = value_layout_is_bitpacked_u8(layout);
    const bool constant_layout =
        layout == OMNI_SUBOP_VALUE_CONSTANT ||
        layout == OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128 ||
        layout == OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64;
    const bool dictionary_layout =
        layout == OMNI_SUBOP_VALUE_DICTIONARY ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128 ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64 ||
        layout == OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8;

    if (bitpacked_u8) {
        if (sizeof(T) != 1 || reserved < 0 || reserved > 63) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    } else if (reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    if ((native_i128 || native_i64) && sizeof(T) != 16) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (!native_i128 && !native_i64 && !bitpacked_u8 &&
        !aligned_for<T>(values)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    size_t value_bytes = 0;
    if (!value_storage_bytes<T>(layout, value_count, reserved, &value_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (value_bytes != 0 && !pointer_range_valid(values, value_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    if (constant_layout && value_count < 1) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    if (dictionary_layout) {
        if (dictionary == nullptr || dictionary_count < 0 ||
            !aligned_for<int32_t>(dictionary)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        const size_t dictionary_bytes =
            static_cast<size_t>(dictionary_count) * sizeof(int32_t);
        if (dictionary_bytes != 0 &&
            !pointer_range_valid(dictionary, dictionary_bytes)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    } else if (layout == OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8 &&
               (dictionary != nullptr || dictionary_count != 0)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!row_is_selected(rows, row)) {
            continue;
        }
        const int32_t source_row = rows.value_row_offset + row;
        if (layout == OMNI_SUBOP_VALUE_FLAT ||
            layout == OMNI_SUBOP_VALUE_FLAT_NATIVE_I128 ||
            layout == OMNI_SUBOP_VALUE_FLAT_NATIVE_I64) {
            if (source_row >= value_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        } else if (layout == OMNI_SUBOP_VALUE_DICTIONARY ||
                   layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128 ||
                   layout == OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64) {
            if (source_row >= dictionary_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
            const int32_t index = dictionary[source_row];
            if (index < 0 || index >= value_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        } else if (layout == OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8) {
            if (source_row >= value_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        } else if (layout ==
                   OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8) {
            if (source_row >= dictionary_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
            const int32_t index = dictionary[source_row];
            if (index < 0 || index >= value_count) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline int32_t validate_null_mask(
    const OmniSubOpNullMask& nulls,
    const OmniSubOpRowWindow& rows) noexcept {
    if (!valid_mask_layout(nulls.layout) ||
        !valid_mask_polarity(nulls.polarity) ||
        nulls.bit_count < 0 || nulls.bit_offset < 0 || nulls.bit_offset >= 64 ||
        nulls.null_row_offset < 0 || nulls.reserved != 0) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (static_cast<int64_t>(nulls.null_row_offset) + rows.end >
        std::numeric_limits<int32_t>::max()) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    if (nulls.layout == OMNI_SUBOP_MASK_NONE) {
        if (nulls.bits != nullptr || nulls.dictionary != nullptr ||
            nulls.bit_count != 0 || nulls.bit_offset != 0 ||
            nulls.null_row_offset != 0 || nulls.dictionary_count != 0 ||
            nulls.constant_is_null != 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }

    if (nulls.layout == OMNI_SUBOP_MASK_CONSTANT) {
        if (nulls.bits != nullptr || nulls.dictionary != nullptr ||
            nulls.bit_count != 0 || nulls.bit_offset != 0 ||
            nulls.null_row_offset != 0 || nulls.dictionary_count != 0 ||
            (nulls.constant_is_null != 0 && nulls.constant_is_null != 1)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }

    if (nulls.layout == OMNI_SUBOP_MASK_ROW && rows.end == 0 &&
        nulls.bit_count == nulls.bit_offset) {
        if (nulls.constant_is_null != 0 || nulls.dictionary != nullptr ||
            nulls.dictionary_count != 0 ||
            (nulls.bits != nullptr && !aligned_for<uint64_t>(nulls.bits))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }

    if (nulls.bits == nullptr || !aligned_for<uint64_t>(nulls.bits) ||
        nulls.constant_is_null != 0 ||
        nulls.bit_count <= nulls.bit_offset) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const size_t word_count =
        (static_cast<size_t>(nulls.bit_count) + 63u) / 64u;
    if (!pointer_range_valid(nulls.bits, word_count * sizeof(uint64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    if (nulls.layout == OMNI_SUBOP_MASK_ROW) {
        if (nulls.dictionary != nullptr || nulls.dictionary_count != 0 ||
            static_cast<int64_t>(nulls.bit_offset) +
                    nulls.null_row_offset + rows.end >
                nulls.bit_count) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }

    if (nulls.dictionary == nullptr || nulls.dictionary_count <= 0 ||
        !aligned_for<int32_t>(nulls.dictionary) ||
        static_cast<int64_t>(nulls.null_row_offset) + rows.end >
            nulls.dictionary_count) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const size_t dictionary_bytes =
        static_cast<size_t>(nulls.dictionary_count) * sizeof(int32_t);
    if (!pointer_range_valid(nulls.dictionary, dictionary_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!row_is_selected(rows, row)) {
            continue;
        }
        const int32_t dictionary_index = nulls.null_row_offset + row;
        const int32_t index = nulls.dictionary[dictionary_index];
        if (index < 0 || index > std::numeric_limits<int32_t>::max() - nulls.bit_offset ||
            nulls.bit_offset + index >= nulls.bit_count) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool null_at(
    const OmniSubOpNullMask& nulls,
    int32_t row) noexcept {
    switch (nulls.layout) {
    case OMNI_SUBOP_MASK_NONE:
        return false;
    case OMNI_SUBOP_MASK_CONSTANT:
        return nulls.constant_is_null != 0;
    case OMNI_SUBOP_MASK_ROW: {
        const int32_t bit = nulls.bit_offset + nulls.null_row_offset + row;
        const bool set = (nulls.bits[static_cast<uint32_t>(bit) >> 6] &
                          (1ULL << (static_cast<uint32_t>(bit) & 63))) != 0;
        return nulls.polarity == OMNI_SUBOP_SET_MEANS_NULL ? set : !set;
    }
    case OMNI_SUBOP_MASK_DICTIONARY: {
        const int32_t dictionary_index = nulls.null_row_offset + row;
        const int32_t bit = nulls.bit_offset + nulls.dictionary[dictionary_index];
        const bool set = (nulls.bits[static_cast<uint32_t>(bit) >> 6] &
                          (1ULL << (static_cast<uint32_t>(bit) & 63))) != 0;
        return nulls.polarity == OMNI_SUBOP_SET_MEANS_NULL ? set : !set;
    }
    default:
        return true;
    }
}

inline bool valid_aggregate_state_model(OmniSubOpAggregateStateModel model) noexcept;
inline bool valid_state_width(uint8_t width) noexcept;
inline bool state_value_fits_width(uint64_t value, uint8_t width) noexcept;

inline size_t logical_state_storage_bytes(
    const OmniSubOpAggregateEmptyState& empty) noexcept {
    return empty.state_model == OMNI_SUBOP_AGGREGATE_STATE_ENUM
        ? static_cast<size_t>(empty.state_width) : 1u;
}

inline int32_t validate_empty_descriptor(
    const OmniSubOpAggregateEmptyState& empty,
    int32_t value_offset,
    size_t value_size) noexcept {
    if (empty.byte_offset < 0 ||
        empty.byte_offset > std::numeric_limits<int32_t>::max() -
            static_cast<int32_t>(
                empty.state_model == OMNI_SUBOP_AGGREGATE_STATE_ENUM
                    ? (empty.state_width == 0 ? 1u : empty.state_width)
                    : 1u) ||
        !valid_empty_polarity(empty.polarity) ||
        !valid_null_count_policy(empty.count_policy) ||
        empty.reserved[0] != 0 || empty.reserved[1] != 0 ||
        empty.reserved[2] != 0 || empty.reserved2[0] != 0 ||
        empty.reserved2[1] != 0 || empty.reserved2[2] != 0 ||
        !valid_aggregate_state_model(empty.state_model)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (empty.state_model == OMNI_SUBOP_AGGREGATE_STATE_BITS) {
        if (empty.set_mask == 0 || empty.state_width != 0 ||
            empty.empty_value != 0 || empty.normal_value != 0 ||
            empty.overflowed_value != 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (empty.polarity == OMNI_SUBOP_SET_MEANS_EMPTY &&
            empty.count_policy == OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR) {
            if (empty.null_count == nullptr ||
                !pointer_range_valid(empty.null_count, sizeof(uint64_t))) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        if (empty.polarity == OMNI_SUBOP_SET_MEANS_HAS_VALUE &&
            (empty.count_policy != OMNI_SUBOP_NULL_COUNT_NONE ||
             empty.null_count != nullptr)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    } else {
        if (empty.set_mask != 0 || !valid_state_width(empty.state_width) ||
            !state_value_fits_width(empty.empty_value, empty.state_width) ||
            !state_value_fits_width(empty.normal_value, empty.state_width) ||
            !state_value_fits_width(empty.overflowed_value, empty.state_width) ||
            empty.empty_value == empty.normal_value ||
            empty.empty_value == empty.overflowed_value ||
            empty.normal_value == empty.overflowed_value ||
            empty.count_policy != OMNI_SUBOP_NULL_COUNT_NONE ||
            empty.null_count != nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    const int64_t empty_begin = empty.byte_offset;
    const int64_t empty_end = empty_begin +
        (empty.state_model == OMNI_SUBOP_AGGREGATE_STATE_ENUM
             ? static_cast<int64_t>(empty.state_width)
             : 1);
    const int64_t value_begin = value_offset;
    const int64_t value_end = value_begin + static_cast<int64_t>(value_size);
    if (empty_begin < value_end && value_begin < empty_end) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool valid_aggregate_state_model(
    OmniSubOpAggregateStateModel model) noexcept {
    return model == OMNI_SUBOP_AGGREGATE_STATE_BITS ||
        model == OMNI_SUBOP_AGGREGATE_STATE_ENUM;
}

inline bool valid_state_width(uint8_t width) noexcept {
    return width == 1 || width == 2 || width == 4 || width == 8;
}

inline bool state_value_fits_width(uint64_t value, uint8_t width) noexcept {
    if (!valid_state_width(width)) {
        return false;
    }
    if (width == 8) {
        return true;
    }
    const uint64_t limit = (1ULL << (static_cast<uint32_t>(width) * 8u)) - 1ULL;
    return value <= limit;
}

inline uint64_t load_raw_state_value(
    const char* base, int32_t offset, uint8_t width) noexcept {
    const char* source = base + offset;
    switch (width) {
    case 1: {
        uint8_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    case 2: {
        uint16_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    case 4: {
        uint32_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    case 8: {
        uint64_t value = 0;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    default:
        return 0;
    }
}

inline void store_raw_state_value(
    char* base, int32_t offset, uint8_t width, uint64_t value) noexcept {
    char* destination = base + offset;
    switch (width) {
    case 1: {
        const uint8_t narrowed = static_cast<uint8_t>(value);
        std::memcpy(destination, &narrowed, sizeof(narrowed));
        break;
    }
    case 2: {
        const uint16_t narrowed = static_cast<uint16_t>(value);
        std::memcpy(destination, &narrowed, sizeof(narrowed));
        break;
    }
    case 4: {
        const uint32_t narrowed = static_cast<uint32_t>(value);
        std::memcpy(destination, &narrowed, sizeof(narrowed));
        break;
    }
    case 8:
        std::memcpy(destination, &value, sizeof(value));
        break;
    default:
        break;
    }
}

inline bool validate_logical_state_word(
    const OmniSubOpAggregateEmptyState& descriptor,
    const char* base) noexcept {
    if (descriptor.state_model != OMNI_SUBOP_AGGREGATE_STATE_ENUM) {
        return true;
    }
    const uint64_t raw = load_raw_state_value(
        base, descriptor.byte_offset, descriptor.state_width);
    return raw == descriptor.empty_value || raw == descriptor.normal_value ||
        raw == descriptor.overflowed_value;
}

inline OmniSubOpAggregateLogicalState read_logical_state(
    const OmniSubOpAggregateEmptyState& descriptor,
    const char* base) noexcept {
    if (descriptor.state_model == OMNI_SUBOP_AGGREGATE_STATE_ENUM) {
        const uint64_t raw = load_raw_state_value(
            base, descriptor.byte_offset, descriptor.state_width);
        if (raw == descriptor.empty_value) {
            return OMNI_SUBOP_LOGICAL_STATE_EMPTY;
        }
        if (raw == descriptor.overflowed_value) {
            return OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED;
        }
        return OMNI_SUBOP_LOGICAL_STATE_NORMAL;
    }
    const uint8_t byte = *reinterpret_cast<const uint8_t*>(
        base + descriptor.byte_offset);
    const bool set = (byte & descriptor.set_mask) != 0;
    const bool empty = descriptor.polarity == OMNI_SUBOP_SET_MEANS_EMPTY
        ? set : !set;
    return empty ? OMNI_SUBOP_LOGICAL_STATE_EMPTY
                 : OMNI_SUBOP_LOGICAL_STATE_NORMAL;
}

inline int32_t mark_state_normal(
    const OmniSubOpAggregateEmptyState& descriptor,
    char* base) noexcept {
    const OmniSubOpAggregateLogicalState logical =
        read_logical_state(descriptor, base);
    if (logical == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED) {
        return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
    }
    if (logical == OMNI_SUBOP_LOGICAL_STATE_NORMAL) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (descriptor.state_model == OMNI_SUBOP_AGGREGATE_STATE_ENUM) {
        store_raw_state_value(
            base, descriptor.byte_offset, descriptor.state_width,
            descriptor.normal_value);
        return OMNI_SUBOP_AGG_OK;
    }
    uint8_t* byte = reinterpret_cast<uint8_t*>(
        base + descriptor.byte_offset);
    if (descriptor.polarity == OMNI_SUBOP_SET_MEANS_EMPTY) {
        if (descriptor.count_policy ==
                OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR) {
            const uint64_t null_count =
                load_u64_unaligned(descriptor.null_count);
            if (null_count == 0) {
                return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
            }
            store_u64_unaligned(descriptor.null_count, null_count - 1u);
        }
        *byte = static_cast<uint8_t>(*byte & ~descriptor.set_mask);
    } else {
        *byte = static_cast<uint8_t>(*byte | descriptor.set_mask);
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool state_is_empty(
    const OmniSubOpI64ValueStateView& state,
    char* base) noexcept {
    return read_logical_state(state.empty_state, base) ==
        OMNI_SUBOP_LOGICAL_STATE_EMPTY;
}

inline int32_t mark_state_has_value(
    const OmniSubOpI64ValueStateView& state,
    char* base) noexcept {
    return mark_state_normal(state.empty_state, base);
}

template <bool AllowPointers>
inline int32_t validate_value_state(
    const OmniSubOpI64ValueStateView& state,
    const OmniSubOpRowWindow& rows) noexcept {
    if (!valid_state_mapping(state.mapping) || state.reserved != 0 ||
        state.value_offset < 0 ||
        state.value_offset > std::numeric_limits<int32_t>::max() -
            static_cast<int32_t>(sizeof(int64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    int32_t status = validate_empty_descriptor(
        state.empty_state, state.value_offset, sizeof(int64_t));
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    if (state.mapping == OMNI_SUBOP_STATE_POINTERS) {
        if constexpr (!AllowPointers) {
            return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
        }
        if (state.state_pointers == nullptr ||
            !aligned_for<int64_t* const>(state.state_pointers) ||
            !pointer_range_valid(state.state_pointers,
                static_cast<size_t>(rows.end) * sizeof(int64_t*))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            int64_t* value = state.state_pointers[row];
            if (value == nullptr) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        return OMNI_SUBOP_AGG_OK;
    }
    if (state.mapping == OMNI_SUBOP_STATE_SINGLE) {
        if (state.single_base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (!validate_logical_state_word(state.empty_state, state.single_base)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        const OmniSubOpAggregateLogicalState logical =
            read_logical_state(state.empty_state, state.single_base);
        if (logical == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED) {
            return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
        }
        if (logical == OMNI_SUBOP_LOGICAL_STATE_EMPTY &&
            state.empty_state.state_model == OMNI_SUBOP_AGGREGATE_STATE_BITS &&
            state.empty_state.polarity == OMNI_SUBOP_SET_MEANS_EMPTY &&
            state.empty_state.count_policy ==
                OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR &&
            load_u64_unaligned(state.empty_state.null_count) == 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        return OMNI_SUBOP_AGG_OK;
    }
    if (rows.end == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (state.group_bases == nullptr ||
        !aligned_for<char* const>(state.group_bases) ||
        !pointer_range_valid(state.group_bases,
            static_cast<size_t>(rows.end) * sizeof(char*))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!row_is_selected(rows, row)) {
            continue;
        }
        char* base = state.group_bases[row];
        if (base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (!validate_logical_state_word(state.empty_state, base)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        const OmniSubOpAggregateLogicalState logical =
            read_logical_state(state.empty_state, base);
        if (logical == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED) {
            return OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE;
        }
        if (logical == OMNI_SUBOP_LOGICAL_STATE_EMPTY &&
            state.empty_state.state_model == OMNI_SUBOP_AGGREGATE_STATE_BITS &&
            state.empty_state.polarity == OMNI_SUBOP_SET_MEANS_EMPTY &&
            state.empty_state.count_policy ==
                OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR &&
            load_u64_unaligned(state.empty_state.null_count) == 0) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline int32_t validate_counter_state(
    const OmniSubOpI64CounterStateView& state,
    const OmniSubOpRowWindow& rows,
    bool allow_pointers) noexcept {
    if (!valid_state_mapping(state.mapping) || state.reserved != 0 ||
        state.value_offset < 0 ||
        state.value_offset > std::numeric_limits<int32_t>::max() -
            static_cast<int32_t>(sizeof(int64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (state.mapping == OMNI_SUBOP_STATE_POINTERS) {
        if (!allow_pointers) {
            return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
        }
        if (state.state_pointers == nullptr ||
            !aligned_for<int64_t* const>(state.state_pointers) ||
            !pointer_range_valid(state.state_pointers,
                static_cast<size_t>(rows.end) * sizeof(int64_t*))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            const int64_t* value = state.state_pointers[row];
            if (value == nullptr) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
            if (load_i64_unaligned(value) < 0) {
                return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
            }
        }
        return OMNI_SUBOP_AGG_OK;
    }
    if (state.mapping == OMNI_SUBOP_STATE_SINGLE) {
        if (state.single_base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (load_i64_unaligned(
                state.single_base + state.value_offset) < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
        return OMNI_SUBOP_AGG_OK;
    }
    if (rows.end == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (state.group_bases == nullptr ||
        !aligned_for<char* const>(state.group_bases) ||
        !pointer_range_valid(state.group_bases,
            static_cast<size_t>(rows.end) * sizeof(char*))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!row_is_selected(rows, row)) {
            continue;
        }
        char* base = state.group_bases[row];
        if (base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (load_i64_unaligned(base + state.value_offset) < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool aliases_value_state(
    const void* data,
    size_t bytes,
    const OmniSubOpI64ValueStateView& state,
    const OmniSubOpRowWindow& rows) noexcept {
    if (data == nullptr || bytes == 0) {
        return false;
    }
    const size_t pointer_array_bytes =
        static_cast<size_t>(rows.end) * sizeof(void*);
    if (state.group_bases != nullptr &&
        ranges_overlap(data, bytes, state.group_bases, pointer_array_bytes)) {
        return true;
    }
    if (state.state_pointers != nullptr &&
        ranges_overlap(data, bytes, state.state_pointers, pointer_array_bytes)) {
        return true;
    }
    if (state.empty_state.null_count != nullptr &&
        ranges_overlap(data, bytes, state.empty_state.null_count,
                       sizeof(uint64_t))) {
        return true;
    }
    auto aliases_base = [&](char* base) noexcept {
        if (base == nullptr) {
            return true;
        }
        return ranges_overlap(
                   data, bytes, base + state.value_offset, sizeof(int64_t)) ||
            ranges_overlap(
                   data, bytes, base + state.empty_state.byte_offset,
                   logical_state_storage_bytes(state.empty_state));
    };
    if (state.mapping == OMNI_SUBOP_STATE_SINGLE) {
        return aliases_base(state.single_base);
    }
    if (state.mapping == OMNI_SUBOP_STATE_GROUP_BASES) {
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            if (aliases_base(state.group_bases[row])) {
                return true;
            }
        }
    } else if (state.mapping == OMNI_SUBOP_STATE_POINTERS) {
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            int64_t* value = state.state_pointers[row];
            if (value == nullptr ||
                ranges_overlap(data, bytes, value, sizeof(int64_t)) ||
                ranges_overlap(data, bytes,
                    reinterpret_cast<char*>(value) -
                        state.value_offset +
                        state.empty_state.byte_offset,
                    logical_state_storage_bytes(state.empty_state))) {
                return true;
            }
        }
    }
    return false;
}

inline bool aliases_counter_state(
    const void* data,
    size_t bytes,
    const OmniSubOpI64CounterStateView& state,
    const OmniSubOpRowWindow& rows) noexcept {
    if (data == nullptr || bytes == 0) {
        return false;
    }
    const size_t pointer_array_bytes =
        static_cast<size_t>(rows.end) * sizeof(void*);
    if (state.group_bases != nullptr &&
        ranges_overlap(data, bytes, state.group_bases, pointer_array_bytes)) {
        return true;
    }
    if (state.state_pointers != nullptr &&
        ranges_overlap(data, bytes, state.state_pointers, pointer_array_bytes)) {
        return true;
    }
    if (state.mapping == OMNI_SUBOP_STATE_SINGLE) {
        return ranges_overlap(
            data, bytes, state.single_base + state.value_offset,
            sizeof(int64_t));
    }
    if (state.mapping == OMNI_SUBOP_STATE_GROUP_BASES) {
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            if (ranges_overlap(
                    data, bytes, state.group_bases[row] + state.value_offset,
                    sizeof(int64_t))) {
                return true;
            }
        }
    } else if (state.mapping == OMNI_SUBOP_STATE_POINTERS) {
        for (int32_t row = rows.begin; row < rows.end; ++row) {
            if (!row_is_selected(rows, row)) {
                continue;
            }
            if (ranges_overlap(
                    data, bytes, state.state_pointers[row],
                    sizeof(int64_t))) {
                return true;
            }
        }
    }
    return false;
}

inline bool range_for_null_bits(
    const OmniSubOpNullMask& nulls,
    const void** pointer,
    size_t* bytes) noexcept {
    if (nulls.layout == OMNI_SUBOP_MASK_ROW ||
        nulls.layout == OMNI_SUBOP_MASK_DICTIONARY) {
        *pointer = nulls.bits;
        *bytes = ((static_cast<size_t>(nulls.bit_count) + 63u) / 64u) *
            sizeof(uint64_t);
        return true;
    }
    return false;
}

template <typename T>
inline int32_t validate_input_aliases(
    const T* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64ValueStateView& state) noexcept {
    const void* ranges[6]{};
    size_t sizes[6]{};
    int count = 0;
    if (values != nullptr && value_count > 0) {
        ranges[count] = values;
        sizes[count++] = static_cast<size_t>(value_count) * sizeof(T);
    }
    if (dictionary != nullptr && dictionary_count > 0) {
        ranges[count] = dictionary;
        sizes[count++] = static_cast<size_t>(dictionary_count) * sizeof(int32_t);
    }
    const void* null_bits = nullptr;
    size_t null_bit_bytes = 0;
    if (range_for_null_bits(nulls, &null_bits, &null_bit_bytes)) {
        ranges[count] = null_bits;
        sizes[count++] = null_bit_bytes;
    }
    if (nulls.layout == OMNI_SUBOP_MASK_DICTIONARY &&
        nulls.dictionary != nullptr && nulls.dictionary_count > 0) {
        ranges[count] = nulls.dictionary;
        sizes[count++] = static_cast<size_t>(nulls.dictionary_count) *
            sizeof(int32_t);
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
        if (aliases_value_state(ranges[index], sizes[index], state, rows)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline int32_t validate_count_input_aliases(
    const int64_t* values,
    int32_t value_count,
    const int32_t* dictionary,
    int32_t dictionary_count,
    const OmniSubOpNullMask& nulls,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpI64CounterStateView& state) noexcept {
    const void* ranges[7]{};
    size_t sizes[7]{};
    int count = 0;
    if (values != nullptr && value_count > 0) {
        ranges[count] = values;
        sizes[count++] = static_cast<size_t>(value_count) * sizeof(int64_t);
    }
    if (dictionary != nullptr && dictionary_count > 0) {
        ranges[count] = dictionary;
        sizes[count++] = static_cast<size_t>(dictionary_count) * sizeof(int32_t);
    }
    const void* null_bits = nullptr;
    size_t null_bit_bytes = 0;
    if (range_for_null_bits(nulls, &null_bits, &null_bit_bytes)) {
        ranges[count] = null_bits;
        sizes[count++] = null_bit_bytes;
    }
    if (nulls.layout == OMNI_SUBOP_MASK_DICTIONARY &&
        nulls.dictionary != nullptr && nulls.dictionary_count > 0) {
        ranges[count] = nulls.dictionary;
        sizes[count++] = static_cast<size_t>(nulls.dictionary_count) *
            sizeof(int32_t);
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
        if (aliases_counter_state(ranges[index], sizes[index], state, rows)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline void store_metrics(
    const OmniSubOpAggregatePlanHeader& header,
    OmniSubOpAggregateMetrics* metrics,
    uint64_t selected_rows,
    uint64_t contributing_rows,
    uint64_t null_skipped_rows) noexcept {
    if (metrics == nullptr || (header.flags & OMNI_SUBOP_PLAN_METRICS) == 0) {
        return;
    }
    metrics->selected_rows = selected_rows;
    metrics->contributing_rows = contributing_rows;
    metrics->null_skipped_rows = null_skipped_rows;
    metrics->state_updates = contributing_rows;
    metrics->backend_id = OMNI_SUBOP_BACKEND_SCALAR;
    metrics->reserved = 0;
}

template <bool AllowPointers>
inline int32_t validate_extract_value_state(
    const OmniSubOpI64ValueStateView& state,
    int32_t num_groups,
    int64_t* output_values,
    uint8_t* output_nulls,
    bool require_nulls) noexcept {
    if (num_groups < 0 || state.mapping != OMNI_SUBOP_STATE_GROUP_BASES ||
        state.reserved != 0 || state.value_offset < 0 ||
        state.value_offset > std::numeric_limits<int32_t>::max() -
            static_cast<int32_t>(sizeof(int64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    int32_t status = validate_empty_descriptor(
        state.empty_state, state.value_offset, sizeof(int64_t));
    if (status != OMNI_SUBOP_AGG_OK) {
        return status;
    }
    if (num_groups == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    const size_t group_count = static_cast<size_t>(num_groups);
    const size_t value_bytes = group_count * sizeof(int64_t);
    const size_t null_bytes = group_count;
    const size_t group_base_bytes = group_count * sizeof(char*);
    if (state.group_bases == nullptr ||
        !aligned_for<char* const>(state.group_bases) ||
        !pointer_range_valid(state.group_bases, group_base_bytes) ||
        output_values == nullptr ||
        !pointer_range_valid(output_values, value_bytes) ||
        (require_nulls &&
         (output_nulls == nullptr ||
          !pointer_range_valid(output_nulls, null_bytes)))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (require_nulls && ranges_overlap(
            output_values, value_bytes, output_nulls, null_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (ranges_overlap(output_values, value_bytes,
                       state.group_bases, group_base_bytes) ||
        (require_nulls && ranges_overlap(
            output_nulls, null_bytes, state.group_bases, group_base_bytes)) ||
        (state.empty_state.null_count != nullptr &&
         (ranges_overlap(output_values, value_bytes,
                         state.empty_state.null_count, sizeof(uint64_t)) ||
          (require_nulls && ranges_overlap(
              output_nulls, null_bytes,
              state.empty_state.null_count, sizeof(uint64_t)))))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const size_t empty_bytes = logical_state_storage_bytes(state.empty_state);
    for (int32_t group = 0; group < num_groups; ++group) {
        char* base = state.group_bases[group];
        if (base == nullptr ||
            !validate_logical_state_word(state.empty_state, base)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        const void* accumulator = base + state.value_offset;
        const void* logical_state = base + state.empty_state.byte_offset;
        if (ranges_overlap(output_values, value_bytes,
                           accumulator, sizeof(int64_t)) ||
            ranges_overlap(output_values, value_bytes,
                           logical_state, empty_bytes) ||
            (require_nulls &&
             (ranges_overlap(output_nulls, null_bytes,
                             accumulator, sizeof(int64_t)) ||
              ranges_overlap(output_nulls, null_bytes,
                             logical_state, empty_bytes)))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline int32_t validate_extract_counter_state(
    const OmniSubOpI64CounterStateView& state,
    int32_t num_groups,
    int64_t* output_values) noexcept {
    if (num_groups < 0 || state.mapping != OMNI_SUBOP_STATE_GROUP_BASES ||
        state.reserved != 0 || state.value_offset < 0 ||
        state.value_offset > std::numeric_limits<int32_t>::max() -
            static_cast<int32_t>(sizeof(int64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (num_groups == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    const size_t group_count = static_cast<size_t>(num_groups);
    const size_t value_bytes = group_count * sizeof(int64_t);
    const size_t group_base_bytes = group_count * sizeof(char*);
    if (state.group_bases == nullptr ||
        !aligned_for<char* const>(state.group_bases) ||
        !pointer_range_valid(state.group_bases, group_base_bytes) ||
        output_values == nullptr ||
        !pointer_range_valid(output_values, value_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (ranges_overlap(output_values, value_bytes,
                       state.group_bases, group_base_bytes)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t group = 0; group < num_groups; ++group) {
        char* base = state.group_bases[group];
        if (base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        const char* counter = base + state.value_offset;
        if (load_i64_unaligned(counter) < 0) {
            return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
        }
        if (ranges_overlap(output_values, value_bytes,
                           counter, sizeof(int64_t))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

enum class SelectionShape { All, Bitmap, ByteArray };
enum class ValueShape {
    Flat,
    Constant,
    Dictionary,
    NativeFlat,
    NativeConstant,
    NativeDictionary,
    NativeI64Flat,
    NativeI64Constant,
    NativeI64Dictionary,
    BitpackedFlat,
    BitpackedDictionary
};
enum class NullShape { None, Row, Constant, Dictionary };

template <SelectionShape Shape>
class RowWalker {
public:
    explicit RowWalker(const OmniSubOpRowWindow& rows) noexcept
        : rows_(rows), row_(rows.begin) {
        if constexpr (Shape == SelectionShape::Bitmap) {
            if (rows.begin < rows.end) {
                word_index_ = static_cast<uint32_t>(rows.begin) >> 6;
                end_word_ = static_cast<uint32_t>(rows.end - 1) >> 6;
            } else {
                word_index_ = 0;
                end_word_ = 0;
                exhausted_ = true;
            }
        }
    }

    int32_t next() noexcept {
        if constexpr (Shape == SelectionShape::All) {
            return row_ < rows_.end ? row_++ : -1;
        } else if constexpr (Shape == SelectionShape::ByteArray) {
            while (row_ < rows_.end) {
                const int32_t row = row_++;
                if (rows_.selected_bytes[row] != 0) {
                    return row;
                }
            }
            return -1;
        } else {
            while (bits_ == 0) {
                if (!load_word()) {
                    return -1;
                }
            }
            uint32_t bit = 0;
            if (popcount64(bits_) >= static_cast<uint32_t>(kDenseWordThreshold)) {
                uint64_t probe = bits_;
                while ((probe & 1ULL) == 0) {
                    probe >>= 1;
                    ++bit;
                }
            } else {
                bit = trailing_zero64(bits_);
            }
            const int32_t row = bit_base_ + static_cast<int32_t>(bit);
            bits_ &= bits_ - 1;
            return row;
        }
    }

    int32_t next4(int32_t (&out)[4]) noexcept {
        int32_t count = 0;
        while (count < 4) {
            const int32_t row = next();
            if (row < 0) {
                break;
            }
            out[count++] = row;
        }
        return count;
    }

private:
    bool load_word() noexcept {
        while (!exhausted_ && word_index_ <= end_word_) {
            const uint32_t current_index = word_index_++;
            uint64_t word = rows_.selected_bits[current_index];
            const int32_t word_start = static_cast<int32_t>(current_index * 64u);
            int32_t start = rows_.begin > word_start ? rows_.begin - word_start : 0;
            int32_t stop = rows_.end < word_start + 64 ? rows_.end - word_start : 64;
            if (stop <= start) {
                continue;
            }
            word &= (~0ULL << static_cast<uint32_t>(start));
            if (stop < 64) {
                word &= (1ULL << static_cast<uint32_t>(stop)) - 1ULL;
            }
            if (word != 0) {
                bits_ = word;
                bit_base_ = word_start;
                return true;
            }
        }
        return false;
    }

    const OmniSubOpRowWindow& rows_;
    int32_t row_ = 0;
    uint32_t word_index_ = 0;
    uint32_t end_word_ = 0;
    uint64_t bits_ = 0;
    int32_t bit_base_ = 0;
    bool exhausted_ = false;
};

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_COMMON_HPP
