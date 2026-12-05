#include "omni_subop/aggregate/aggregate_v3.h"
#include "omni_subop/aggregate/aggregate_v3_provider.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    if (OMNI_SUBOP_AGGREGATE_ABI_VERSION != 3u ||
        omni_subop_aggregate_abi_version_v3() != 3) {
        return 1;
    }

    OmniSubOpAggregatePlanHeader header;
    memset(&header, 0, sizeof(header));
    header.abi_version = OMNI_SUBOP_AGGREGATE_ABI_VERSION;
    header.operator_id = OMNI_SUBOP_OP_SUM_I64;
    header.phase = OMNI_SUBOP_PHASE_RAW_UPDATE;
    header.backend = OMNI_SUBOP_BACKEND_SCALAR;

    OmniSubOpRowWindow rows;
    memset(&rows, 0, sizeof(rows));
    rows.begin = 0;
    rows.end = 0;
    rows.selection_layout = OMNI_SUBOP_SELECTION_BYTE_ARRAY;

    OmniSubOpAggregateEmptyState logical;
    memset(&logical, 0, sizeof(logical));
    logical.byte_offset = 0;
    logical.set_mask = 1;
    logical.polarity = OMNI_SUBOP_SET_MEANS_EMPTY;
    logical.state_model = OMNI_SUBOP_AGGREGATE_STATE_ENUM;
    logical.state_width = 4;
    logical.empty_value = 0;
    logical.normal_value = 1;
    logical.overflowed_value = 2;

    OmniSubOpDecimalStateLayout decimal;
    memset(&decimal, 0, sizeof(decimal));
    decimal.kind = OMNI_SUBOP_DECIMAL_SUM_I128;
    decimal.word_order = OMNI_SUBOP_DECIMAL_WORD_LOW_HIGH;
    decimal.state_model = OMNI_SUBOP_DECIMAL_STATE_ENUM;
    decimal.state_width = 4;
    decimal.empty_value = 0;
    decimal.normal_value = 1;
    decimal.overflowed_value = 2;

    OmniSubOpAggregateProvider* provider = NULL;
    if (omni_subop_aggregate_provider_open_v3(&provider) != OMNI_SUBOP_AGG_OK ||
        provider == NULL) {
        return 2;
    }
    if (omni_subop_aggregate_provider_abi_version_v3(provider) != 3 ||
        omni_subop_aggregate_provider_capability_count_v3(provider) <= 0) {
        return 3;
    }
    if (omni_subop_aggregate_provider_close_v3(provider) != OMNI_SUBOP_AGG_OK) {
        return 4;
    }

    printf("AggregateV3CAbiTest: C11 ABI import OK\n");
    return 0;
}
