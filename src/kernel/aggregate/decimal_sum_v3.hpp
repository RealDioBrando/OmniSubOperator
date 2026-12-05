#ifndef OMNI_SUBOP_DECIMAL_SUM_V3_HPP
#define OMNI_SUBOP_DECIMAL_SUM_V3_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

namespace omni_subop::aggregate::v3::kernel {

int32_t decimal_sum_i64_update(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t decimal_sum_i128_update(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumI128Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t decimal_sum_merge(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t decimal_sum_soa_merge(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumSoAMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t decimal_sum_extract(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumExtractBatch* batch) noexcept;

int32_t decimal_sum_partial_extract(
    const OmniSubOpDecimalSumPlan* plan,
    const OmniSubOpDecimalSumPartialExtractBatch* batch) noexcept;

} // namespace omni_subop::aggregate::v3::kernel

#endif // OMNI_SUBOP_DECIMAL_SUM_V3_HPP
