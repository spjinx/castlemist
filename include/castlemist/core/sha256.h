#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace castlemist::core {

/// Streaming FIPS 180-4 SHA-256. finish() consumes the state.
class Sha256 {
public:
    void update(const void* data, size_t n);
    std::array<uint8_t, 32> finish();

private:
    void compress();

    std::array<uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                               0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block_[64]{};
    size_t fill_ = 0;
    uint64_t bits_ = 0;
};

} // namespace castlemist::core
