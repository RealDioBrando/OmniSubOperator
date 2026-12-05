#ifndef OMNI_SUBOP_COUNT_V3_HPP
#define OMNI_SUBOP_COUNT_V3_HPP

#include "omni_subop/aggregate/aggregate_v3.h"

namespace omni_subop::aggregate::v3::kernel {

int32_t count_update(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t count_merge(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountMergeBatch* batch,
    OmniSubOpAggregateMetrics* metrics) noexcept;

int32_t count_extract(
    const OmniSubOpCountPlan* plan,
    const OmniSubOpCountExtractBatch* batch) noexcept;

} // namespace omni_subop::aggregate::v3::kernel

#endif // OMNI_SUBOP_COUNT_V3_HPP
