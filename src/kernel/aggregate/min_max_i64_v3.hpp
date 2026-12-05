#ifndef OMNI_SUBOP_MIN_MAX_I64_V3_HPP
#define OMNI_SUBOP_MIN_MAX_I64_V3_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

namespace omni_subop::aggregate::v3::kernel {

int32_t min_max_i64_update(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64Batch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t min_max_i64_merge(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64MergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t min_max_i64_extract(
    const OmniSubOpMinMaxI64Plan* plan,
    const OmniSubOpMinMaxI64ExtractBatch* batch) noexcept;

} // namespace omni_subop::aggregate::v3::kernel

#endif // OMNI_SUBOP_MIN_MAX_I64_V3_HPP
