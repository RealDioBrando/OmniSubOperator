/*
 * Ordinary MD5 over a mapped batch of contiguous byte strings.
 */

#ifndef OMNI_SUBOP_KERNEL_MD5_BATCH_H
#define OMNI_SUBOP_KERNEL_MD5_BATCH_H

#include "common/export.h"
#include "md5_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OmniSubOpMd5BatchArgs {
    int32_t num_rows;
    uint32_t min_multibuffer_rows;
    OmniSubOpMd5RowMap row_map;
    OmniSubOpMd5InputAccessor input;
    OmniSubOpMd5OutputSink output;
} OmniSubOpMd5BatchArgs;

OMNI_SUBOP_API int32_t omni_subop_md5_batch(
    const OmniSubOpMd5BatchArgs* args) OMNI_SUBOP_NOEXCEPT;

#ifdef __cplusplus
}
#endif

#endif // OMNI_SUBOP_KERNEL_MD5_BATCH_H
