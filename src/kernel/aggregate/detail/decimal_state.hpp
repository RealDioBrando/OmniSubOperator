#ifndef OMNI_SUBOP_AGGREGATE_DECIMAL_STATE_HPP
#define OMNI_SUBOP_AGGREGATE_DECIMAL_STATE_HPP

#include "aggregate_common.hpp"
#include "decimal_arithmetic.hpp"

#include <cstring>

namespace omni_subop::aggregate::v3::detail {

struct DecimalFieldOffsets {
    int32_t low_offset;
    int32_t high_offset;
    int32_t overflow_offset;
    int32_t state_offset;
    uint8_t state_width;
    OmniSubOpDecimalStateModel state_model;
    uint8_t empty_mask;
    uint8_t invalid_mask;
    uint64_t empty_value;
    uint64_t normal_value;
    uint64_t overflowed_value;
};

inline bool valid_decimal_word_order(OmniSubOpDecimalWordOrder order) noexcept {
    return order == OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW ||
        order == OMNI_SUBOP_DECIMAL_WORD_LOW_HIGH;
}

inline bool valid_decimal_state_model(
    OmniSubOpDecimalStateModel model) noexcept {
    return model == OMNI_SUBOP_DECIMAL_STATE_FLAGS ||
        model == OMNI_SUBOP_DECIMAL_STATE_ENUM;
}

inline bool offset_range_valid(int32_t offset, size_t bytes) noexcept {
    return offset >= 0 && bytes != 0 &&
        static_cast<uint64_t>(offset) + bytes <=
            static_cast<uint64_t>(std::numeric_limits<int32_t>::max());
}

inline bool intervals_overlap(
    int32_t left_offset,
    size_t left_bytes,
    int32_t right_offset,
    size_t right_bytes) noexcept {
    const int64_t left_begin = left_offset;
    const int64_t left_end = left_begin + static_cast<int64_t>(left_bytes);
    const int64_t right_begin = right_offset;
    const int64_t right_end = right_begin + static_cast<int64_t>(right_bytes);
    return left_begin < right_end && right_begin < left_end;
}

inline int32_t normalize_decimal_layout(
    const OmniSubOpDecimalStateLayout& layout,
    OmniSubOpDecimalSumKind expected_kind,
    DecimalFieldOffsets* normalized) noexcept {
    if (normalized == nullptr ||
        (layout.kind != OMNI_SUBOP_DECIMAL_SUM_I64 &&
         layout.kind != OMNI_SUBOP_DECIMAL_SUM_I128) ||
        layout.kind != expected_kind ||
        !valid_decimal_word_order(layout.word_order) ||
        !valid_decimal_state_model(layout.state_model) ||
        layout.reserved[0] != 0 || layout.reserved[1] != 0 ||
        layout.reserved2[0] != 0 || layout.reserved2[1] != 0 ||
        layout.reserved2[2] != 0 || layout.reserved2[3] != 0 ||
        layout.reserved2[4] != 0 || layout.reserved2[5] != 0 ||
        layout.reserved2[6] != 0 || layout.reserved3[0] != 0 ||
        layout.reserved3[1] != 0 || layout.reserved3[2] != 0 ||
        layout.reserved3[3] != 0 || layout.reserved3[4] != 0 ||
        layout.reserved3[5] != 0 || layout.reserved3[6] != 0 ||
        (layout.explicit_word_offsets != 0 &&
         layout.explicit_word_offsets != 1) ||
        !offset_range_valid(layout.overflow_offset, sizeof(int64_t))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }

    int32_t low_offset = -1;
    int32_t high_offset = -1;
    if (layout.kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        if (layout.word_order != OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (layout.explicit_word_offsets != 0) {
            return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
        }
        if (!offset_range_valid(layout.sum_offset, sizeof(int64_t))) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        low_offset = layout.sum_offset;
        high_offset = -1;
    } else if (layout.explicit_word_offsets != 0) {
        if (!offset_range_valid(layout.low_offset, sizeof(uint64_t)) ||
            !offset_range_valid(layout.high_offset, sizeof(uint64_t)) ||
            layout.low_offset == layout.high_offset) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        low_offset = layout.low_offset;
        high_offset = layout.high_offset;
    } else {
        if (!offset_range_valid(layout.sum_offset, sizeof(uint64_t) * 2)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (layout.word_order == OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW) {
            high_offset = layout.sum_offset;
            low_offset = layout.sum_offset + static_cast<int32_t>(sizeof(uint64_t));
        } else {
            low_offset = layout.sum_offset;
            high_offset = layout.sum_offset + static_cast<int32_t>(sizeof(uint64_t));
        }
    }

    const size_t sum_bytes = layout.kind == OMNI_SUBOP_DECIMAL_SUM_I64
        ? sizeof(int64_t)
        : sizeof(uint64_t) * 2;
    int32_t state_offset = layout.flags_offset;
    uint8_t state_width = layout.state_width;
    if (layout.state_model == OMNI_SUBOP_DECIMAL_STATE_FLAGS) {
        if (layout.empty_mask == 0 || layout.invalid_mask == 0 ||
            (layout.empty_mask & layout.invalid_mask) != 0 ||
            layout.state_width != 0 || layout.empty_value != 0 ||
            layout.normal_value != 0 || layout.overflowed_value != 0 ||
            !offset_range_valid(state_offset, 1)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        state_width = 1;
    } else {
        if (layout.empty_mask != 0 || layout.invalid_mask != 0 ||
            !valid_state_width(layout.state_width) ||
            !state_value_fits_width(layout.empty_value, layout.state_width) ||
            !state_value_fits_width(layout.normal_value, layout.state_width) ||
            !state_value_fits_width(layout.overflowed_value, layout.state_width) ||
            layout.empty_value == layout.normal_value ||
            layout.empty_value == layout.overflowed_value ||
            layout.normal_value == layout.overflowed_value ||
            !offset_range_valid(state_offset, layout.state_width)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }

    if (layout.kind == OMNI_SUBOP_DECIMAL_SUM_I64) {
        if (intervals_overlap(low_offset, sizeof(int64_t),
                              layout.overflow_offset, sizeof(int64_t)) ||
            intervals_overlap(low_offset, sizeof(int64_t),
                              state_offset, state_width) ||
            intervals_overlap(layout.overflow_offset, sizeof(int64_t),
                              state_offset, state_width)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    } else {
        if (intervals_overlap(low_offset, sizeof(uint64_t),
                              high_offset, sizeof(uint64_t)) ||
            intervals_overlap(low_offset, sizeof(uint64_t),
                              layout.overflow_offset, sizeof(int64_t)) ||
            intervals_overlap(high_offset, sizeof(uint64_t),
                              layout.overflow_offset, sizeof(int64_t)) ||
            intervals_overlap(low_offset, sizeof(uint64_t),
                              state_offset, state_width) ||
            intervals_overlap(high_offset, sizeof(uint64_t),
                              state_offset, state_width) ||
            intervals_overlap(layout.overflow_offset, sizeof(int64_t),
                              state_offset, state_width)) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    }
    (void)sum_bytes;

    normalized->low_offset = low_offset;
    normalized->high_offset = high_offset;
    normalized->overflow_offset = layout.overflow_offset;
    normalized->state_offset = state_offset;
    normalized->state_width = state_width;
    normalized->state_model = layout.state_model;
    normalized->empty_mask = layout.empty_mask;
    normalized->invalid_mask = layout.invalid_mask;
    normalized->empty_value = layout.empty_value;
    normalized->normal_value = layout.normal_value;
    normalized->overflowed_value = layout.overflowed_value;
    return OMNI_SUBOP_AGG_OK;
}

inline OmniSubOpAggregateLogicalState read_decimal_logical_state(
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    const char* base) noexcept {
    if (layout.state_model == OMNI_SUBOP_DECIMAL_STATE_ENUM) {
        const uint64_t raw = load_raw_state_value(
            base, offsets.state_offset, offsets.state_width);
        if (raw == offsets.empty_value) {
            return OMNI_SUBOP_LOGICAL_STATE_EMPTY;
        }
        if (raw == offsets.overflowed_value) {
            return OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED;
        }
        return OMNI_SUBOP_LOGICAL_STATE_NORMAL;
    }
    const uint8_t flags = *reinterpret_cast<const uint8_t*>(
        base + offsets.state_offset);
    if ((flags & offsets.empty_mask) != 0) {
        return OMNI_SUBOP_LOGICAL_STATE_EMPTY;
    }
    if ((flags & offsets.invalid_mask) != 0) {
        return OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED;
    }
    return OMNI_SUBOP_LOGICAL_STATE_NORMAL;
}

inline void write_decimal_state_bits(
    const DecimalFieldOffsets& offsets,
    char* base,
    bool empty,
    bool invalid) noexcept {
    uint8_t* flags = reinterpret_cast<uint8_t*>(base + offsets.state_offset);
    *flags = static_cast<uint8_t>(
        *flags & static_cast<uint8_t>(~(offsets.empty_mask | offsets.invalid_mask)));
    if (empty) {
        *flags = static_cast<uint8_t>(*flags | offsets.empty_mask);
    }
    if (invalid) {
        *flags = static_cast<uint8_t>(*flags | offsets.invalid_mask);
    }
}

inline void write_decimal_logical_state(
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    char* base,
    OmniSubOpAggregateLogicalState state) noexcept {
    if (layout.state_model == OMNI_SUBOP_DECIMAL_STATE_ENUM) {
        const uint64_t raw = state == OMNI_SUBOP_LOGICAL_STATE_EMPTY
            ? offsets.empty_value
            : (state == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED
                   ? offsets.overflowed_value
                   : offsets.normal_value);
        store_raw_state_value(base, offsets.state_offset,
                              offsets.state_width, raw);
        return;
    }
    write_decimal_state_bits(
        offsets, base, state == OMNI_SUBOP_LOGICAL_STATE_EMPTY,
        state == OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED);
}

inline char* decimal_overflow_address(
    const DecimalFieldOffsets& offsets,
    char* base) noexcept {
    return base + offsets.overflow_offset;
}

inline int64_t decimal_load_overflow(
    const DecimalFieldOffsets& offsets,
    const char* base) noexcept {
    return load_i64_unaligned(base + offsets.overflow_offset);
}

inline void decimal_store_overflow(
    const DecimalFieldOffsets& offsets,
    char* base,
    int64_t value) noexcept {
    store_i64_unaligned(base + offsets.overflow_offset, value);
}

inline int64_t decimal_load_i64_sum(
    const DecimalFieldOffsets& offsets,
    const char* base) noexcept {
    int64_t value = 0;
    std::memcpy(&value, base + offsets.low_offset, sizeof(value));
    return value;
}

inline void decimal_store_i64_sum(
    const DecimalFieldOffsets& offsets,
    char* base,
    int64_t value) noexcept {
    std::memcpy(base + offsets.low_offset, &value, sizeof(value));
}

inline OmniSubOpDecimalValueI128 decimal_load_i128_sum(
    const DecimalFieldOffsets& offsets,
    const char* base) noexcept {
    uint64_t low = 0;
    uint64_t high = 0;
    std::memcpy(&low, base + offsets.low_offset, sizeof(low));
    std::memcpy(&high, base + offsets.high_offset, sizeof(high));
    return OmniSubOpDecimalValueI128{static_cast<int64_t>(high), low};
}

inline void decimal_store_i128_sum(
    const DecimalFieldOffsets& offsets,
    char* base,
    OmniSubOpDecimalValueI128 value) noexcept {
    const uint64_t high = static_cast<uint64_t>(value.high);
    std::memcpy(base + offsets.low_offset, &value.low, sizeof(value.low));
    std::memcpy(base + offsets.high_offset, &high, sizeof(high));
}

inline int32_t validate_decimal_state_for_rows(
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    OmniSubOpStateMapping mapping,
    char* single_base,
    char* const* group_bases,
    const OmniSubOpRowWindow& rows) noexcept {
    if (mapping != OMNI_SUBOP_STATE_SINGLE &&
        mapping != OMNI_SUBOP_STATE_GROUP_BASES) {
        return OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE;
    }
    auto validate_base = [&](char* base) noexcept -> int32_t {
        if (base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (layout.state_model == OMNI_SUBOP_DECIMAL_STATE_ENUM) {
            const uint64_t raw = load_raw_state_value(
                base, offsets.state_offset, offsets.state_width);
            if (raw != offsets.empty_value && raw != offsets.normal_value &&
                raw != offsets.overflowed_value) {
                return OMNI_SUBOP_AGG_FATAL_AFTER_WRITE;
            }
        } else {
            const uint8_t flags = *reinterpret_cast<const uint8_t*>(
                base + offsets.state_offset);
            if ((flags & offsets.empty_mask) != 0 &&
                (flags & offsets.invalid_mask) != 0) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
        return OMNI_SUBOP_AGG_OK;
    };
    if (mapping == OMNI_SUBOP_STATE_SINGLE) {
        return validate_base(single_base);
    }
    if (rows.end == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (group_bases == nullptr || !aligned_for<char* const>(group_bases) ||
        !pointer_range_valid(group_bases,
            static_cast<size_t>(rows.end) * sizeof(char*))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t row = rows.begin; row < rows.end; ++row) {
        if (!row_is_selected(rows, row)) {
            continue;
        }
        const int32_t status = validate_base(group_bases[row]);
        if (status != OMNI_SUBOP_AGG_OK) {
            return status;
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

inline int32_t validate_decimal_extract_layout(
    const OmniSubOpDecimalStateLayout& layout,
    OmniSubOpDecimalSumKind expected_kind,
    DecimalFieldOffsets* offsets) noexcept {
    return normalize_decimal_layout(layout, expected_kind, offsets);
}

inline int32_t validate_decimal_extract_groups(
    const OmniSubOpDecimalStateLayout& layout,
    const DecimalFieldOffsets& offsets,
    int32_t num_groups,
    char* const* group_bases) noexcept {
    if (num_groups < 0) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    if (num_groups == 0) {
        return OMNI_SUBOP_AGG_OK;
    }
    if (group_bases == nullptr || !aligned_for<char* const>(group_bases) ||
        !pointer_range_valid(group_bases,
            static_cast<size_t>(num_groups) * sizeof(char*))) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    for (int32_t group = 0; group < num_groups; ++group) {
        char* base = group_bases[group];
        if (base == nullptr) {
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
        if (layout.state_model == OMNI_SUBOP_DECIMAL_STATE_ENUM) {
            const uint64_t raw = load_raw_state_value(
                base, offsets.state_offset, offsets.state_width);
            if (raw != offsets.empty_value && raw != offsets.normal_value &&
                raw != offsets.overflowed_value) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        } else {
            const uint8_t flags = *reinterpret_cast<const uint8_t*>(
                base + offsets.state_offset);
            if ((flags & offsets.empty_mask) != 0 &&
                (flags & offsets.invalid_mask) != 0) {
                return OMNI_SUBOP_AGG_INVALID_BATCH;
            }
        }
    }
    return OMNI_SUBOP_AGG_OK;
}

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_DECIMAL_STATE_HPP
