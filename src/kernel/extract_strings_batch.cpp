/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2026. All rights reserved.
 * Description: batch string extraction library entry point
 *
 * Engine-agnostic core of the batch string extraction micro-operator.
 *
 * Thin wrapper over the inline implementation in ExtractStringsBatchCore.h
 * so the algorithm can also be inlined by engines/plugins
 * (OMNI_SUBOP_INLINE_CORE).
 */

#include "extract_strings_batch.h"

#include "ExtractStringsBatchCore.h"

extern "C" int32_t omni_subop_extract_strings_batch(
    const OmniSubOpExtractStringsArgs *args,
    OmniSubOpExtractStringsResult *result)
{
    return omni::subop::core::ExtractStringsBatch(args, result);
}
