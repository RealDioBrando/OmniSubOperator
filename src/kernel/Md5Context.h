/*
 * Reusable scalar MD5 state machine.
 *
 * Derived with attribution from OmniOperator's StreamingMd5Context; the
 * transformation lineage is the public-domain Colin Plumb implementation.
 */

#ifndef OMNI_SUBOP_KERNEL_MD5_CONTEXT_H
#define OMNI_SUBOP_KERNEL_MD5_CONTEXT_H

#include <cstddef>
#include <cstdint>

namespace omni::subop::md5 {

class Md5Context final {
 public:
    static constexpr size_t kBinaryDigestSize = 16;
    static constexpr size_t kHexDigestSize = 32;

    Md5Context();

    void Reset();
    void Update(const uint8_t* data, uint64_t size);
    void FinishBinary(uint8_t digest[kBinaryDigestSize]);
    void FinishHex(char out[kHexDigestSize]);

    static void DigestToHex(
        const uint8_t digest[kBinaryDigestSize],
        char out[kHexDigestSize]);

 private:
    void Transform(const uint8_t block[64]);

    uint32_t state_[4]{};
    uint64_t totalBytes_ = 0;
    size_t bufferedBytes_ = 0;
    uint8_t buffer_[64]{};
};

} // namespace omni::subop::md5

#endif // OMNI_SUBOP_KERNEL_MD5_CONTEXT_H
