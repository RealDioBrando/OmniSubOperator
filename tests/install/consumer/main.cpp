#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include <cstdio>

int main() {
    if (omni_subop_aggregate_abi_version_v3() !=
        static_cast<int32_t>(OMNI_SUBOP_AGGREGATE_ABI_VERSION)) {
        return 1;
    }
    OmniSubOpAggregateProvider* provider = nullptr;
    if (omni_subop_aggregate_provider_open_v3(&provider) !=
            OMNI_SUBOP_AGG_OK ||
        provider == nullptr) {
        return 2;
    }
    if (omni_subop_aggregate_provider_abi_version_v3(provider) != 3 ||
        omni_subop_aggregate_provider_capability_count_v3(provider) <= 0) {
        return 3;
    }
    if (omni_subop_aggregate_provider_close_v3(provider) !=
        OMNI_SUBOP_AGG_OK) {
        return 4;
    }
    std::printf("AggregateV3InstalledConsumer: package consumer OK\n");
    return 0;
}
