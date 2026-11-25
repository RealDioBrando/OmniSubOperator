#include "md5_batch.h"

#include "Md5Core.h"

#include <new>

extern "C" OMNI_SUBOP_API int32_t omni_subop_md5_batch(
    const OmniSubOpMd5BatchArgs* args) OMNI_SUBOP_NOEXCEPT {
    try {
        return omni::subop::md5::detail::runMd5Batch(args);
    } catch (const std::bad_alloc&) {
        return OMNI_SUBOP_ERR_INTERNAL;
    } catch (...) {
        return OMNI_SUBOP_ERR_INTERNAL;
    }
}
