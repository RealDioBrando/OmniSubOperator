/*
 * Aggregate SubOp v3 public contract.
 *
 * Rules:
 *  - No engine headers.
 *  - No C++ standard-library types.
 *  - No exceptions cross the C ABI.
 *  - Kernel entries perform no allocation and retain no borrowed pointers.
 *  - All pointers are borrowed only for the duration of a call.
 *  - Raw update, merge, and extraction use distinct typed contracts.
 *
 * Failure classes are part of the contract:
 *  - INVALID_BATCH is a pre-write validation failure. No state was modified;
 *    the caller may reject the batch or use its native path.
 *  - UNSUPPORTED_BEFORE_WRITE is a safe fallback request. No state was
 *    modified.
 *  - INVALID_PLAN is fatal and is not a fallback signal. A released plan
 *    pointer must not be passed to a typed entry; use after release is
 *    invalid API use and is not guaranteed to return INVALID_PLAN.
 *  - Every other negative status is fatal. Mutation may already have
 *    occurred, so native replay is forbidden.
 */
#ifndef OMNI_SUBOP_AGGREGATE_V3_H
#define OMNI_SUBOP_AGGREGATE_V3_H

#include <stdint.h>

#if defined(OMNI_SUBOP_STATIC)
#define OMNI_SUBOP_AGGREGATE_API
#elif defined(__GNUC__) || defined(__clang__)
#define OMNI_SUBOP_AGGREGATE_API __attribute__((visibility("default")))
#else
#define OMNI_SUBOP_AGGREGATE_API
#endif

#if defined(__GNUC__) || defined(__clang__)
#define OMNI_SUBOP_AGGREGATE_PLUGIN_API __attribute__((visibility("default")))
#define OMNI_SUBOP_AGGREGATE_HOST_API __attribute__((visibility("default")))
#else
#define OMNI_SUBOP_AGGREGATE_PLUGIN_API
#define OMNI_SUBOP_AGGREGATE_HOST_API
#endif

#ifdef __cplusplus
#define OMNI_SUBOP_AGGREGATE_NOEXCEPT noexcept
#else
#define OMNI_SUBOP_AGGREGATE_NOEXCEPT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define OMNI_SUBOP_AGGREGATE_ABI_VERSION 3u

typedef enum OmniSubOpAggregateStatus {
    OMNI_SUBOP_AGG_OK = 0,
    OMNI_SUBOP_AGG_UNSUPPORTED_BEFORE_WRITE = 1,
    OMNI_SUBOP_AGG_FATAL_AFTER_WRITE = -1,
    OMNI_SUBOP_AGG_INVALID_PLAN = -2,
    OMNI_SUBOP_AGG_INVALID_BATCH = -3,
    OMNI_SUBOP_AGG_OVERFLOW_AFTER_WRITE = -4,
    OMNI_SUBOP_AGG_STATE_ERROR_AFTER_WRITE = -5,
    OMNI_SUBOP_AGG_INTERNAL_ERROR = -6
} OmniSubOpAggregateStatus;

typedef enum OmniSubOpAggregateOperator {
    OMNI_SUBOP_OP_SUM_I64 = 1,
    OMNI_SUBOP_OP_COUNT = 2,
    OMNI_SUBOP_OP_MIN_MAX_I64 = 3,
    OMNI_SUBOP_OP_SUM_DECIMAL = 4
} OmniSubOpAggregateOperator;

typedef enum OmniSubOpAggregatePhase {
    OMNI_SUBOP_PHASE_RAW_UPDATE = 1,
    OMNI_SUBOP_PHASE_MERGE = 2,
    OMNI_SUBOP_PHASE_EXTRACT = 3
} OmniSubOpAggregatePhase;

typedef enum OmniSubOpBackendPolicy {
    OMNI_SUBOP_BACKEND_AUTO = 0,
    OMNI_SUBOP_BACKEND_SCALAR = 1,
    OMNI_SUBOP_BACKEND_SVE = 2,
    OMNI_SUBOP_BACKEND_NEON = 3,
    OMNI_SUBOP_BACKEND_AVX2 = 4,
    OMNI_SUBOP_BACKEND_AVX512 = 5
} OmniSubOpBackendPolicy;

typedef enum OmniSubOpPlanFlagBits {
    OMNI_SUBOP_PLAN_METRICS = 1u
} OmniSubOpPlanFlagBits;

/* semantic_flags feature bits (bits 24-31 of the capability descriptor). */
#define OMNI_SUBOP_FEATURE_METRICS     (1u << 24)
#define OMNI_SUBOP_FEATURE_DECIMAL_SOA_PARTIAL_MERGE     (1u << 25)
#define OMNI_SUBOP_FEATURE_DECIMAL_PARTIAL_EXTRACT     (1u << 26)
#define OMNI_SUBOP_FEATURE_BYTE_SELECTION     (1u << 27)
#define OMNI_SUBOP_FEATURE_THREE_STATE_LOGICAL_STATE     (1u << 28)
#define OMNI_SUBOP_FEATURE_DECIMAL_EXPLICIT_WORD_OFFSETS     (1u << 29)
#define OMNI_SUBOP_FEATURE_DECIMAL_NATIVE_I64_SOA     (1u << 30)

/* Capability type_signature bit positions. */
#define OMNI_SUBOP_TYPE_INPUT_KIND_SHIFT       0u
#define OMNI_SUBOP_TYPE_ACCUMULATOR_KIND_SHIFT 16u
#define OMNI_SUBOP_TYPE_INPUT_SCALE_SHIFT      32u
#define OMNI_SUBOP_TYPE_ACCUMULATOR_SCALE_SHIFT 40u
#define OMNI_SUBOP_TYPE_RESULT_PRECISION_SHIFT 48u
#define OMNI_SUBOP_TYPE_RESERVED_SHIFT         56u

typedef struct OmniSubOpAggregatePlanHeader {
    uint32_t abi_version;
    uint16_t operator_id;
    uint16_t phase;
    OmniSubOpBackendPolicy backend;
    uint8_t reserved[3];
    uint32_t flags;
} OmniSubOpAggregatePlanHeader;

typedef struct OmniSubOpAggregateCapabilityDesc {
    uint32_t abi_version;
    uint32_t capability_id;
    uint16_t operator_id;
    uint16_t phase;
    uint64_t type_signature;
    uint64_t semantic_flags;
    const char* name;
} OmniSubOpAggregateCapabilityDesc;

typedef enum OmniSubOpValueLayout {
    /* Frozen layouts. reserved must be zero. */
    OMNI_SUBOP_VALUE_FLAT = 0,
    OMNI_SUBOP_VALUE_CONSTANT = 1,
    OMNI_SUBOP_VALUE_DICTIONARY = 2,

    /*
     * Additive native int128 layouts. values points to host-native signed
     * int128 elements (16-byte two's-complement, native byte order). The
     * kernel converts each selected element by value using memcpy and does not
     * require the pointer to be aligned. reserved must be zero.
     */
    OMNI_SUBOP_VALUE_FLAT_NATIVE_I128 = 3,
    OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I128 = 4,
    OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I128 = 5,

    /*
     * Additive bit-packed U8 layouts. values points to the underlying bit
     * array, value_count is the number of bits addressable after the start bit,
     * and reserved is the starting bit index in [0, 63]. The backing pointer
     * must cover ceil((reserved + value_count) / 8) bytes. Flat access uses
     * reserved + value_row_offset + row; dictionary entries add to reserved.
     * No row-aligned byte or word scratch is needed.
     */
    OMNI_SUBOP_VALUE_FLAT_BITPACKED_U8 = 6,
    OMNI_SUBOP_VALUE_DICTIONARY_BITPACKED_U8 = 7,

    /*
     * Additive native int64 layouts for OmniSubOpDecimalI128Column sums.
     * `values` is a borrowed pointer to host-native signed int64_t elements;
     * callers may reinterpret the existing I128 column pointer field. The
     * decimal SoA reader sign-extends each element into the neutral I128 value
     * with an unaligned-safe memcpy. `value_count` is the number of int64
     * elements and `reserved` must be zero. No row-aligned scratch is built.
     */
    OMNI_SUBOP_VALUE_FLAT_NATIVE_I64 = 8,
    OMNI_SUBOP_VALUE_CONSTANT_NATIVE_I64 = 9,
    OMNI_SUBOP_VALUE_DICTIONARY_NATIVE_I64 = 10
} OmniSubOpValueLayout;

typedef enum OmniSubOpMaskLayout {
    OMNI_SUBOP_MASK_NONE = 0,
    OMNI_SUBOP_MASK_ROW = 1,
    OMNI_SUBOP_MASK_CONSTANT = 2,
    OMNI_SUBOP_MASK_DICTIONARY = 3
} OmniSubOpMaskLayout;

typedef enum OmniSubOpMaskPolarity {
    OMNI_SUBOP_SET_MEANS_NULL = 0,
    OMNI_SUBOP_SET_MEANS_VALID = 1
} OmniSubOpMaskPolarity;

typedef enum OmniSubOpSelectionLayout {
    /* AUTO infers BITSET when selected_bits is non-null, BYTE_ARRAY when
     * selected_bytes is non-null, and ALL when both are null. */
    OMNI_SUBOP_SELECTION_AUTO = 0,
    OMNI_SUBOP_SELECTION_ALL = 1,
    OMNI_SUBOP_SELECTION_BITSET = 2,
    OMNI_SUBOP_SELECTION_BYTE_ARRAY = 3
} OmniSubOpSelectionLayout;

typedef struct OmniSubOpRowWindow {
    int32_t begin;
    int32_t end;
    int32_t value_row_offset;
    int32_t reserved;
    const uint64_t* selected_bits;
    /* Appended fields. AUTO keeps pre-extension callers source compatible. */
    const uint8_t* selected_bytes;
    OmniSubOpSelectionLayout selection_layout;
    uint32_t reserved2;
} OmniSubOpRowWindow;

typedef struct OmniSubOpI64Column {
    OmniSubOpValueLayout layout;
    const int64_t* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpI64Column;

typedef struct OmniSubOpNullMask {
    OmniSubOpMaskLayout layout;
    OmniSubOpMaskPolarity polarity;
    const uint64_t* bits;
    int32_t bit_count;
    int32_t bit_offset;
    int32_t null_row_offset;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t constant_is_null;
    int32_t reserved;
} OmniSubOpNullMask;

typedef enum OmniSubOpStateMapping {
    OMNI_SUBOP_STATE_SINGLE = 0,
    OMNI_SUBOP_STATE_GROUP_BASES = 1,
    OMNI_SUBOP_STATE_POINTERS = 2
} OmniSubOpStateMapping;

typedef enum OmniSubOpNullCountPolicy {
    OMNI_SUBOP_NULL_COUNT_NONE = 0,
    OMNI_SUBOP_NULL_COUNT_DECREMENT_ON_CLEAR = 1
} OmniSubOpNullCountPolicy;

typedef enum OmniSubOpAggregateFlagPolarity {
    OMNI_SUBOP_SET_MEANS_EMPTY = 0,
    OMNI_SUBOP_SET_MEANS_HAS_VALUE = 1
} OmniSubOpAggregateFlagPolarity;

typedef enum OmniSubOpAggregateStateModel {
    /* Original one-bit empty/has-value descriptor. */
    OMNI_SUBOP_AGGREGATE_STATE_BITS = 0,
    /* Raw engine enum/word with distinct EMPTY, NORMAL and OVERFLOWED values. */
    OMNI_SUBOP_AGGREGATE_STATE_ENUM = 1
} OmniSubOpAggregateStateModel;

typedef enum OmniSubOpAggregateLogicalState {
    OMNI_SUBOP_LOGICAL_STATE_EMPTY = 0,
    OMNI_SUBOP_LOGICAL_STATE_NORMAL = 1,
    OMNI_SUBOP_LOGICAL_STATE_OVERFLOWED = 2
} OmniSubOpAggregateLogicalState;

typedef struct OmniSubOpAggregateEmptyState {
    int32_t byte_offset;
    uint8_t set_mask;
    uint8_t reserved[3];
    OmniSubOpAggregateFlagPolarity polarity;
    OmniSubOpNullCountPolicy count_policy;
    uint64_t* null_count;
    /* Appended tri-state extension. width is 1, 2, 4 or 8 bytes. */
    OmniSubOpAggregateStateModel state_model;
    uint8_t state_width;
    uint8_t reserved2[3];
    uint64_t empty_value;
    uint64_t normal_value;
    uint64_t overflowed_value;
} OmniSubOpAggregateEmptyState;

typedef struct OmniSubOpI64CounterStateView {
    OmniSubOpStateMapping mapping;
    char* single_base;
    char* const* group_bases;
    int32_t value_offset;
    int32_t reserved;
    int64_t* const* state_pointers;
} OmniSubOpI64CounterStateView;

typedef struct OmniSubOpI64ValueStateView {
    OmniSubOpStateMapping mapping;
    char* single_base;
    char* const* group_bases;
    int32_t value_offset;
    int32_t reserved;
    OmniSubOpAggregateEmptyState empty_state;
    int64_t* const* state_pointers;
} OmniSubOpI64ValueStateView;

typedef enum OmniSubOpSumOverflowPolicy {
    OMNI_SUBOP_SUM_WRAP = 0,
    OMNI_SUBOP_SUM_CHECKED = 1
} OmniSubOpSumOverflowPolicy;

typedef struct OmniSubOpSumI64Plan {
    OmniSubOpAggregatePlanHeader header;
    OmniSubOpSumOverflowPolicy overflow_policy;
    uint32_t reserved;
} OmniSubOpSumI64Plan;

typedef struct OmniSubOpSumI64Batch {
    OmniSubOpRowWindow rows;
    OmniSubOpI64Column values;
    OmniSubOpNullMask nulls;
    OmniSubOpI64ValueStateView state;
} OmniSubOpSumI64Batch;

typedef struct OmniSubOpI64PartialColumn {
    OmniSubOpValueLayout layout;
    const int64_t* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpI64PartialColumn;

/* A byte column used by the columnar decimal partial contract. By convention
 * boolean payloads are normalized to 0 or 1; other values are invalid input. */
typedef struct OmniSubOpU8Column {
    OmniSubOpValueLayout layout;
    const uint8_t* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpU8Column;

typedef struct OmniSubOpSumI64MergeBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpI64PartialColumn partials;
    OmniSubOpNullMask nulls;
    OmniSubOpI64ValueStateView state;
} OmniSubOpSumI64MergeBatch;

typedef struct OmniSubOpI64Output {
    int64_t* values;
    uint8_t* null_flags;
} OmniSubOpI64Output;

typedef struct OmniSubOpI64ExtractBatch {
    int32_t num_groups;
    OmniSubOpI64ValueStateView state;
    OmniSubOpI64Output output;
} OmniSubOpI64ExtractBatch;

typedef enum OmniSubOpCountMode {
    OMNI_SUBOP_COUNT_ALL = 0,
    OMNI_SUBOP_COUNT_EXPR = 1
} OmniSubOpCountMode;

typedef struct OmniSubOpCountPlan {
    OmniSubOpAggregatePlanHeader header;
    OmniSubOpCountMode mode;
    uint32_t reserved;
} OmniSubOpCountPlan;

typedef struct OmniSubOpCountBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpNullMask nulls;
    OmniSubOpI64CounterStateView state;
} OmniSubOpCountBatch;

typedef struct OmniSubOpCountMergeBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpI64PartialColumn partials;
    OmniSubOpNullMask nulls;
    OmniSubOpI64CounterStateView state;
} OmniSubOpCountMergeBatch;

typedef struct OmniSubOpCountExtractBatch {
    int32_t num_groups;
    OmniSubOpI64CounterStateView state;
    OmniSubOpI64Output output;
} OmniSubOpCountExtractBatch;

typedef enum OmniSubOpMinMaxKind {
    OMNI_SUBOP_MIN_MAX_MIN = 0,
    OMNI_SUBOP_MIN_MAX_MAX = 1
} OmniSubOpMinMaxKind;

typedef struct OmniSubOpMinMaxI64Plan {
    OmniSubOpAggregatePlanHeader header;
    OmniSubOpMinMaxKind kind;
    uint32_t reserved;
} OmniSubOpMinMaxI64Plan;

typedef struct OmniSubOpMinMaxI64Batch {
    OmniSubOpRowWindow rows;
    OmniSubOpI64Column values;
    OmniSubOpNullMask nulls;
    OmniSubOpI64ValueStateView state;
} OmniSubOpMinMaxI64Batch;

typedef struct OmniSubOpMinMaxI64MergeBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpI64PartialColumn partials;
    OmniSubOpNullMask nulls;
    OmniSubOpI64ValueStateView state;
} OmniSubOpMinMaxI64MergeBatch;

typedef struct OmniSubOpMinMaxI64ExtractBatch {
    int32_t num_groups;
    OmniSubOpI64ValueStateView state;
    OmniSubOpI64Output output;
} OmniSubOpMinMaxI64ExtractBatch;

typedef struct OmniSubOpDecimalValueI128 {
    int64_t high;
    uint64_t low;
} OmniSubOpDecimalValueI128;

typedef enum OmniSubOpDecimalSumKind {
    OMNI_SUBOP_DECIMAL_SUM_I64 = 0,
    OMNI_SUBOP_DECIMAL_SUM_I128 = 1
} OmniSubOpDecimalSumKind;

typedef enum OmniSubOpDecimalOverflowPolicy {
    OMNI_SUBOP_DECIMAL_WRAP_TRACK = 0,
    OMNI_SUBOP_DECIMAL_STRICT_NULL = 1
} OmniSubOpDecimalOverflowPolicy;

typedef enum OmniSubOpDecimalStateFlagBits {
    OMNI_SUBOP_DECIMAL_EMPTY = 1u,
    OMNI_SUBOP_DECIMAL_INVALID = 2u
} OmniSubOpDecimalStateFlagBits;

typedef struct OmniSubOpDecimalSumState {
    OmniSubOpDecimalValueI128 sum;
    int64_t overflow;
    uint8_t flags;
    uint8_t reserved[7];
} OmniSubOpDecimalSumState;

typedef enum OmniSubOpDecimalWordOrder {
    /* sum_offset points to the high 64-bit word, low follows at +8. */
    OMNI_SUBOP_DECIMAL_WORD_HIGH_LOW = 0,
    /* sum_offset points to the low 64-bit word, high follows at +8. */
    OMNI_SUBOP_DECIMAL_WORD_LOW_HIGH = 1
} OmniSubOpDecimalWordOrder;

typedef enum OmniSubOpDecimalStateModel {
    /* flags_offset + empty_mask/invalid_mask bit encoding. */
    OMNI_SUBOP_DECIMAL_STATE_FLAGS = 0,
    /* flags_offset points to a width-sized EMPTY/NORMAL/OVERFLOWED enum. */
    OMNI_SUBOP_DECIMAL_STATE_ENUM = 1
} OmniSubOpDecimalStateModel;

typedef struct OmniSubOpDecimalStateLayout {
    OmniSubOpDecimalSumKind kind;
    int32_t sum_offset;
    int32_t overflow_offset;
    int32_t flags_offset;
    uint8_t empty_mask;
    uint8_t invalid_mask;
    uint8_t reserved[2];
    /* Appended explicit field addressing. When low_offset/high_offset are
     * non-negative they override word_order/sum_offset addressing. */
    OmniSubOpDecimalWordOrder word_order;
    OmniSubOpDecimalStateModel state_model;
    int32_t low_offset;
    int32_t high_offset;
    uint64_t empty_value;
    uint64_t normal_value;
    uint64_t overflowed_value;
    uint8_t state_width;
    uint8_t reserved2[7];
    /* 0 = derive low/high addressing from sum_offset + word_order
     *     (compatibility addressing);
     * 1 = low_offset/high_offset are authoritative. */
    uint8_t explicit_word_offsets;
    uint8_t reserved3[7];
} OmniSubOpDecimalStateLayout;

typedef struct OmniSubOpDecimalI64Column {
    OmniSubOpValueLayout layout;
    const int64_t* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpDecimalI64Column;

typedef struct OmniSubOpDecimalI128Column {
    OmniSubOpValueLayout layout;
    /* For native-I64 layouts this field is reinterpreted as int64_t*. */
    const OmniSubOpDecimalValueI128* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpDecimalI128Column;

typedef struct OmniSubOpDecimalSumPlan {
    OmniSubOpAggregatePlanHeader header;
    OmniSubOpDecimalSumKind accumulator_kind;
    OmniSubOpDecimalOverflowPolicy overflow_policy;
    uint8_t result_precision;
    uint8_t input_scale;
    uint8_t accumulator_scale;
    uint8_t reserved;
} OmniSubOpDecimalSumPlan;

typedef struct OmniSubOpDecimalSumI64Batch {
    OmniSubOpRowWindow rows;
    OmniSubOpDecimalI64Column values;
    OmniSubOpNullMask nulls;
    OmniSubOpStateMapping state_mapping;
    char* single_base;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
} OmniSubOpDecimalSumI64Batch;

typedef struct OmniSubOpDecimalSumI128Batch {
    OmniSubOpRowWindow rows;
    OmniSubOpDecimalI128Column values;
    OmniSubOpNullMask nulls;
    OmniSubOpStateMapping state_mapping;
    char* single_base;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
} OmniSubOpDecimalSumI128Batch;

typedef struct OmniSubOpDecimalPartial {
    OmniSubOpDecimalValueI128 sum;
    int64_t overflow;
    uint8_t flags;
    uint8_t reserved[7];
} OmniSubOpDecimalPartial;

typedef struct OmniSubOpDecimalPartialColumn {
    OmniSubOpValueLayout layout;
    const OmniSubOpDecimalPartial* values;
    int32_t value_count;
    const int32_t* dictionary;
    int32_t dictionary_count;
    int32_t reserved;
} OmniSubOpDecimalPartialColumn;

typedef struct OmniSubOpDecimalSumMergeBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpDecimalPartialColumn partials;
    OmniSubOpNullMask nulls;
    OmniSubOpStateMapping state_mapping;
    char* single_base;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
} OmniSubOpDecimalSumMergeBatch;

typedef struct OmniSubOpDecimalI128Output {
    OmniSubOpDecimalValueI128* values;
    uint8_t* null_flags;
} OmniSubOpDecimalI128Output;

/*
 * Columnar decimal partial merge input.
 *
 * This is the native shape for a Velox ROW(sum, isEmpty) partial without
 * materializing a row-aligned array of OmniSubOpDecimalPartial values. The
 * top-level `nulls` mask describes the whole partial row. Child null masks are
 * independent and follow the same layouts/polarities as every other column.
 *
 * `rows.value_row_offset` addresses the sum column. Flag columns may have
 * independent source-row offsets. A null `invalid_flags.values` means the
 * older ROW(sum, isEmpty) representation, where sum == NULL with isEmpty == 0
 * maps to INVALID. Optional null child masks on `isEmpty`/`invalid_flags` are
 * treated as false for a non-null partial row. `sums` accepts the additive
 * native-I64 layouts for p<=8 bridge values and sign-extends them in place.
 */
typedef struct OmniSubOpDecimalSumSoAMergeBatch {
    OmniSubOpRowWindow rows;
    OmniSubOpNullMask nulls;
    OmniSubOpDecimalI128Column sums;
    OmniSubOpNullMask sum_nulls;
    OmniSubOpU8Column empty_flags;
    OmniSubOpNullMask empty_nulls;
    int32_t empty_value_row_offset;
    OmniSubOpU8Column invalid_flags;
    OmniSubOpNullMask invalid_nulls;
    int32_t invalid_value_row_offset;
    /* Optional pairwise overflow child. A null values pointer in native FLAT
     * layout means "no overflow child"; overflow is then zero. */
    OmniSubOpI64Column overflows;
    OmniSubOpNullMask overflow_nulls;
    int32_t overflow_value_row_offset;
    int32_t reserved;
    OmniSubOpStateMapping state_mapping;
    char* single_base;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
} OmniSubOpDecimalSumSoAMergeBatch;

/*
 * Columnar intermediate output for decimal SUM.
 *
 * `sums` contains the lower-127-bit signed-magnitude payload for I128, or the
 * lower-63-bit signed-magnitude payload for I64 sign-extended into the common
 * I128 field. `overflow` is the signed carry count in units of 2^127 or 2^63
 * respectively. EMPTY outputs are initialized with zero sum and overflow.
 * INVALID outputs set null_flags and retain the raw payload/overflow captured
 * at overflow detection when available. `null_flags[i]` is 1 when no non-null
 * sum child may be published (EMPTY or INVALID).
 * `empty_flags` and `invalid_flags` preserve the Velox ROW(isEmpty) /
 * invalid-overflow semantics for the next merge stage.
 * Outputs are caller-owned and must not alias accumulator state.
 */
typedef struct OmniSubOpDecimalPartialOutput {
    OmniSubOpDecimalValueI128* sums;
    int64_t* overflow;
    uint8_t* null_flags;
    uint8_t* empty_flags;
    uint8_t* invalid_flags;
} OmniSubOpDecimalPartialOutput;

typedef struct OmniSubOpDecimalSumPartialExtractBatch {
    int32_t num_groups;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
    OmniSubOpDecimalPartialOutput output;
} OmniSubOpDecimalSumPartialExtractBatch;

typedef struct OmniSubOpDecimalSumExtractBatch {
    int32_t num_groups;
    char* const* group_bases;
    OmniSubOpDecimalStateLayout state_layout;
    OmniSubOpDecimalI128Output output;
} OmniSubOpDecimalSumExtractBatch;

typedef struct OmniSubOpAggregateMetrics {
    uint64_t selected_rows;
    uint64_t contributing_rows;
    uint64_t null_skipped_rows;
    uint64_t state_updates;
    uint32_t backend_id;
    uint32_t reserved;
} OmniSubOpAggregateMetrics;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_update_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_update_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_update_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_i64_update_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_i128_update_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI128Batch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_merge_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_merge_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_merge_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_merge_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_sum_i64_extract_v3(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_count_extract_v3(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_min_max_i64_extract_v3(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64ExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_extract_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_soa_merge_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumSoAMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

OMNI_SUBOP_AGGREGATE_API int32_t omni_subop_decimal_sum_partial_extract_v3(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumPartialExtractBatch* batch) OMNI_SUBOP_AGGREGATE_NOEXCEPT;

#ifdef __cplusplus
}
#endif

#endif /* OMNI_SUBOP_AGGREGATE_V3_H */
