#ifndef OMNI_SUBOP_AGGREGATE_TYPED_KERNEL_HPP
#define OMNI_SUBOP_AGGREGATE_TYPED_KERNEL_HPP

#include "aggregate_common.hpp"

namespace omni_subop::aggregate::v3::detail {

template <typename T>
struct ColumnView {
    OmniSubOpValueLayout layout = OMNI_SUBOP_VALUE_FLAT;
    const T* values = nullptr;
    int32_t value_count = 0;
    const int32_t* dictionary = nullptr;
    int32_t dictionary_count = 0;
    int32_t reserved = 0;
};

inline OmniSubOpDecimalValueI128 read_native_i128(
    const void* pointer) noexcept {
#if defined(__SIZEOF_INT128__)
    unsigned __int128 raw = 0;
    std::memcpy(&raw, pointer, sizeof(raw));
    return OmniSubOpDecimalValueI128{
        static_cast<int64_t>(static_cast<uint64_t>(raw >> 64)),
        static_cast<uint64_t>(raw)};
#else
    struct NativeStorage {
        uint64_t low;
        uint64_t high;
    };
    NativeStorage raw{};
    std::memcpy(&raw, pointer, sizeof(raw));
    return OmniSubOpDecimalValueI128{
        static_cast<int64_t>(raw.high), raw.low};
#endif
}

inline OmniSubOpDecimalValueI128 read_native_i64(
    const void* pointer) noexcept {
    int64_t raw = 0;
    std::memcpy(&raw, pointer, sizeof(raw));
    return OmniSubOpDecimalValueI128{
        raw < 0 ? -1 : 0, static_cast<uint64_t>(raw)};
}

inline uint8_t read_bitpacked_u8(
    const uint8_t* values,
    int32_t start_bit,
    int32_t bit_offset) noexcept {
    const uint64_t bit = static_cast<uint64_t>(start_bit) +
        static_cast<uint64_t>(bit_offset);
    return static_cast<uint8_t>(
        (values[bit >> 3] >> (bit & 7u)) & 1u);
}

template <typename T, ValueShape Shape>
class ColumnReader {
public:
    ColumnReader(const ColumnView<T>& view, const OmniSubOpRowWindow& rows) noexcept
        : view_(view), rows_(rows) {}

    T get(int32_t row) const noexcept {
        const int32_t source_row = rows_.value_row_offset + row;
        if constexpr (Shape == ValueShape::Constant) {
            return view_.values[0];
        } else if constexpr (Shape == ValueShape::NativeConstant) {
            if constexpr (sizeof(T) == 16) {
                return read_native_i128(
                    reinterpret_cast<const char*>(view_.values));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::NativeFlat) {
            if constexpr (sizeof(T) == 16) {
                return read_native_i128(
                    reinterpret_cast<const char*>(view_.values) +
                    static_cast<size_t>(source_row) * sizeof(T));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::NativeDictionary) {
            if constexpr (sizeof(T) == 16) {
                const int32_t index = view_.dictionary[source_row];
                return read_native_i128(
                    reinterpret_cast<const char*>(view_.values) +
                    static_cast<size_t>(index) * sizeof(T));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::NativeI64Constant) {
            if constexpr (sizeof(T) == 16) {
                return read_native_i64(
                    reinterpret_cast<const char*>(view_.values));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::NativeI64Flat) {
            if constexpr (sizeof(T) == 16) {
                return read_native_i64(
                    reinterpret_cast<const char*>(view_.values) +
                    static_cast<size_t>(source_row) * sizeof(int64_t));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::NativeI64Dictionary) {
            if constexpr (sizeof(T) == 16) {
                const int32_t index = view_.dictionary[source_row];
                return read_native_i64(
                    reinterpret_cast<const char*>(view_.values) +
                    static_cast<size_t>(index) * sizeof(int64_t));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::BitpackedFlat) {
            if constexpr (sizeof(T) == 1) {
                return static_cast<T>(read_bitpacked_u8(
                    reinterpret_cast<const uint8_t*>(view_.values),
                    view_.reserved, source_row));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::BitpackedDictionary) {
            if constexpr (sizeof(T) == 1) {
                const int32_t index = view_.dictionary[source_row];
                return static_cast<T>(read_bitpacked_u8(
                    reinterpret_cast<const uint8_t*>(view_.values),
                    view_.reserved, index));
            }
            return T{};
        } else if constexpr (Shape == ValueShape::Dictionary) {
            return view_.values[view_.dictionary[source_row]];
        } else {
            return view_.values[source_row];
        }
    }

private:
    const ColumnView<T>& view_;
    const OmniSubOpRowWindow& rows_;
};

template <NullShape Shape>
class NullReader {
public:
    NullReader(const OmniSubOpNullMask& nulls) noexcept : nulls_(nulls) {}

    bool is_null(int32_t row) const noexcept {
        if constexpr (Shape == NullShape::None) {
            return false;
        } else if constexpr (Shape == NullShape::Constant) {
            return nulls_.constant_is_null != 0;
        } else if constexpr (Shape == NullShape::Row) {
            const int32_t bit = nulls_.bit_offset + nulls_.null_row_offset + row;
            const bool set = (nulls_.bits[static_cast<uint32_t>(bit) >> 6] &
                              (1ULL << (static_cast<uint32_t>(bit) & 63))) != 0;
            return nulls_.polarity == OMNI_SUBOP_SET_MEANS_NULL ? set : !set;
        } else {
            const int32_t dictionary_index = nulls_.null_row_offset + row;
            const int32_t bit = nulls_.bit_offset +
                nulls_.dictionary[dictionary_index];
            const bool set = (nulls_.bits[static_cast<uint32_t>(bit) >> 6] &
                              (1ULL << (static_cast<uint32_t>(bit) & 63))) != 0;
            return nulls_.polarity == OMNI_SUBOP_SET_MEANS_NULL ? set : !set;
        }
    }

private:
    const OmniSubOpNullMask& nulls_;
};

template <
    SelectionShape Selection,
    ValueShape Value,
    NullShape Null,
    typename Updater,
    bool CollectMetrics>
int32_t run_typed_rows(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    const ColumnView<typename Updater::input_type>& column,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    uint64_t selected_count = 0;
    uint64_t contributing_count = 0;
    uint64_t null_skipped_count = 0;

    if constexpr (Null == NullShape::Constant) {
        if (nulls.constant_is_null != 0) {
            RowWalker<Selection> walker(rows);
            int32_t block[4];
            int32_t count = 0;
            while ((count = walker.next4(block)) != 0) {
                selected_count += static_cast<uint32_t>(count);
                null_skipped_count += static_cast<uint32_t>(count);
            }
            if constexpr (CollectMetrics) {
                store_metrics(header, metrics, selected_count, 0,
                              null_skipped_count);
            }
            return OMNI_SUBOP_AGG_OK;
        }
    }

    const ColumnReader<typename Updater::input_type, Value> reader(column, rows);
    const NullReader<Null> null_reader(nulls);
    RowWalker<Selection> walker(rows);
    int32_t block[4];
    int32_t count = 0;
    while ((count = walker.next4(block)) != 0) {
        if constexpr (CollectMetrics) {
            selected_count += static_cast<uint32_t>(count);
        }
        for (int32_t index = 0; index < count; ++index) {
            const int32_t row = block[index];
            if (null_reader.is_null(row)) {
                if constexpr (CollectMetrics) {
                    ++null_skipped_count;
                }
                continue;
            }
            const int32_t status = updater.apply(row, reader.get(row));
            if (status != OMNI_SUBOP_AGG_OK) {
                if constexpr (CollectMetrics) {
                    store_metrics(header, metrics, selected_count,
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
        store_metrics(header, metrics, selected_count, contributing_count,
                      null_skipped_count);
    }
    return OMNI_SUBOP_AGG_OK;
}

inline bool resolve_selection_shape(
    const OmniSubOpRowWindow& rows,
    SelectionShape* shape) noexcept {
    if (shape == nullptr) {
        return false;
    }
    switch (rows.selection_layout) {
    case OMNI_SUBOP_SELECTION_AUTO:
        if (rows.selected_bits != nullptr && rows.selected_bytes == nullptr) {
            *shape = SelectionShape::Bitmap;
            return true;
        }
        if (rows.selected_bits == nullptr && rows.selected_bytes != nullptr) {
            *shape = SelectionShape::ByteArray;
            return true;
        }
        if (rows.selected_bits == nullptr && rows.selected_bytes == nullptr) {
            *shape = SelectionShape::All;
            return true;
        }
        return false;
    case OMNI_SUBOP_SELECTION_ALL:
        *shape = SelectionShape::All;
        return true;
    case OMNI_SUBOP_SELECTION_BITSET:
        *shape = SelectionShape::Bitmap;
        return true;
    case OMNI_SUBOP_SELECTION_BYTE_ARRAY:
        *shape = SelectionShape::ByteArray;
        return true;
    default:
        return false;
    }
}

template <SelectionShape Selection, typename Updater, bool CollectMetrics>
int32_t dispatch_value_null(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    const ColumnView<typename Updater::input_type>& column,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (column.layout) {
    case OMNI_SUBOP_VALUE_FLAT:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::Flat, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::Flat, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::Flat, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::Flat, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_CONSTANT:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::Constant, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::Constant, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::Constant, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::Constant, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I128:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeFlat, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeFlat, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeFlat, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeFlat, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeConstant, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeConstant, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeConstant, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeConstant, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeDictionary, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeDictionary, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeDictionary, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeDictionary, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_FLAT_NATIVE_I64:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeI64Flat, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeI64Flat, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeI64Flat, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeI64Flat, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeI64Constant, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeI64Constant, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeI64Constant, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeI64Constant, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::NativeI64Dictionary, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::NativeI64Dictionary, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::NativeI64Dictionary, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::NativeI64Dictionary, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::BitpackedFlat, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::BitpackedFlat, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::BitpackedFlat, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::BitpackedFlat, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::BitpackedDictionary, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::BitpackedDictionary, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::BitpackedDictionary, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::BitpackedDictionary, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    case OMNI_SUBOP_VALUE_DICTIONARY:
        switch (nulls.layout) {
        case OMNI_SUBOP_MASK_NONE:
            return run_typed_rows<Selection, ValueShape::Dictionary, NullShape::None,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_ROW:
            return run_typed_rows<Selection, ValueShape::Dictionary, NullShape::Row,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_CONSTANT:
            return run_typed_rows<Selection, ValueShape::Dictionary, NullShape::Constant,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        case OMNI_SUBOP_MASK_DICTIONARY:
            return run_typed_rows<Selection, ValueShape::Dictionary, NullShape::Dictionary,
                Updater, CollectMetrics>(header, rows, nulls, column, updater, metrics);
        default:
            return OMNI_SUBOP_AGG_INVALID_BATCH;
        }
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

template <typename Updater>
int32_t dispatch_typed(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    const ColumnView<typename Updater::input_type>& column,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    SelectionShape selection{};
    if (!resolve_selection_shape(rows, &selection)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const bool collect_metrics =
        metrics != nullptr && (header.flags & OMNI_SUBOP_PLAN_METRICS) != 0;
    switch (selection) {
    case SelectionShape::All:
        if (collect_metrics) {
            return dispatch_value_null<SelectionShape::All, Updater, true>(
                header, rows, nulls, column, updater, metrics);
        }
        return dispatch_value_null<SelectionShape::All, Updater, false>(
            header, rows, nulls, column, updater, metrics);
    case SelectionShape::Bitmap:
        if (collect_metrics) {
            return dispatch_value_null<SelectionShape::Bitmap, Updater, true>(
                header, rows, nulls, column, updater, metrics);
        }
        return dispatch_value_null<SelectionShape::Bitmap, Updater, false>(
            header, rows, nulls, column, updater, metrics);
    case SelectionShape::ByteArray:
        if (collect_metrics) {
            return dispatch_value_null<SelectionShape::ByteArray, Updater, true>(
                header, rows, nulls, column, updater, metrics);
        }
        return dispatch_value_null<SelectionShape::ByteArray, Updater, false>(
            header, rows, nulls, column, updater, metrics);
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

template <
    SelectionShape Selection,
    NullShape Null,
    typename Updater,
    bool CollectMetrics>
int32_t run_count_rows(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    uint64_t selected_count = 0;
    uint64_t contributing_count = 0;
    uint64_t null_skipped_count = 0;
    if constexpr (Null == NullShape::Constant) {
        if (nulls.constant_is_null != 0) {
            RowWalker<Selection> walker(rows);
            int32_t block[4];
            int32_t count = 0;
            while ((count = walker.next4(block)) != 0) {
                selected_count += static_cast<uint32_t>(count);
                null_skipped_count += static_cast<uint32_t>(count);
            }
            if constexpr (CollectMetrics) {
                store_metrics(header, metrics, selected_count, 0,
                              null_skipped_count);
            }
            return OMNI_SUBOP_AGG_OK;
        }
    }
    const NullReader<Null> null_reader(nulls);
    RowWalker<Selection> walker(rows);
    int32_t block[4];
    int32_t count = 0;
    while ((count = walker.next4(block)) != 0) {
        if constexpr (CollectMetrics) {
            selected_count += static_cast<uint32_t>(count);
        }
        for (int32_t index = 0; index < count; ++index) {
            const int32_t row = block[index];
            if (null_reader.is_null(row)) {
                if constexpr (CollectMetrics) {
                    ++null_skipped_count;
                }
                continue;
            }
            const int32_t status = updater.apply(row);
            if (status != OMNI_SUBOP_AGG_OK) {
                if constexpr (CollectMetrics) {
                    store_metrics(header, metrics, selected_count,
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
        store_metrics(header, metrics, selected_count, contributing_count,
                      null_skipped_count);
    }
    return OMNI_SUBOP_AGG_OK;
}

template <SelectionShape Selection, typename Updater, bool CollectMetrics>
int32_t dispatch_null(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,
    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    switch (nulls.layout) {
    case OMNI_SUBOP_MASK_NONE:
        return run_count_rows<Selection, NullShape::None, Updater,
            CollectMetrics>(header, rows, nulls, updater, metrics);
    case OMNI_SUBOP_MASK_ROW:
        return run_count_rows<Selection, NullShape::Row, Updater,
            CollectMetrics>(header, rows, nulls, updater, metrics);
    case OMNI_SUBOP_MASK_CONSTANT:
        return run_count_rows<Selection, NullShape::Constant, Updater,
            CollectMetrics>(header, rows, nulls, updater, metrics);
    case OMNI_SUBOP_MASK_DICTIONARY:
        return run_count_rows<Selection, NullShape::Dictionary, Updater,
            CollectMetrics>(header, rows, nulls, updater, metrics);
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

template <typename Updater>
int32_t dispatch_count(
    const OmniSubOpAggregatePlanHeader& header,
    const OmniSubOpRowWindow& rows,
    const OmniSubOpNullMask& nulls,

    Updater& updater,
    OmniSubOpAggregateMetrics* metrics) noexcept {
    SelectionShape selection{};
    if (!resolve_selection_shape(rows, &selection)) {
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
    const bool collect_metrics =
        metrics != nullptr && (header.flags & OMNI_SUBOP_PLAN_METRICS) != 0;
    switch (selection) {
    case SelectionShape::All:
        if (collect_metrics) {
            return dispatch_null<SelectionShape::All, Updater, true>(
                header, rows, nulls, updater, metrics);
        }
        return dispatch_null<SelectionShape::All, Updater, false>(
            header, rows, nulls, updater, metrics);
    case SelectionShape::Bitmap:
        if (collect_metrics) {
            return dispatch_null<SelectionShape::Bitmap, Updater, true>(
                header, rows, nulls, updater, metrics);
        }
        return dispatch_null<SelectionShape::Bitmap, Updater, false>(
            header, rows, nulls, updater, metrics);
    case SelectionShape::ByteArray:
        if (collect_metrics) {
            return dispatch_null<SelectionShape::ByteArray, Updater, true>(
                header, rows, nulls, updater, metrics);
        }
        return dispatch_null<SelectionShape::ByteArray, Updater, false>(
            header, rows, nulls, updater, metrics);
    default:
        return OMNI_SUBOP_AGG_INVALID_BATCH;
    }
}

} // namespace omni_subop::aggregate::v3::detail

#endif // OMNI_SUBOP_AGGREGATE_TYPED_KERNEL_HPP
