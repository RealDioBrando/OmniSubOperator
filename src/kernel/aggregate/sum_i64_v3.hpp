#ifndef OMNI_SUBOP_SUM_I64_V3_HPP
#define OMNI_SUBOP_SUM_I64_V3_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

namespace omni_subop::aggregate::v3::kernel {

int32_t sum_i64_update(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t sum_i64_merge(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpSumI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t sum_i64_extract(
    const OmniSubOpSumI64Plan* plan,
    const OmniSubOpI64ExtractBatch* batch) noexcept;

} // namespace omni_subop::aggregate::v3::kernel

#endif // OMNI_SUBOP_SUM_I64_V3_HPP
