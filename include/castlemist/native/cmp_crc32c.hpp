// cmp_crc32c.hpp -- the CRC-32C words between the blocks of a Gw2.dat entry
//
// Gw2.dat stores every payload with a CRC-32C after each 0xFFFC content bytes (one every
// 0x10000 bytes on disk) and one more after the last, shorter block. Measured against the
// retail archive (2026-12-05): all 820,758 framed payloads verify, including the 10 whose
// size is a multiple of 0x10000.
#ifndef GW2CMP_CRC32C_HPP
#define GW2CMP_CRC32C_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#if defined(__x86_64__)
#include <nmmintrin.h>
#endif

namespace castlemist::cmp {

namespace detail {

inline uint32_t crc32c_soft(const uint8_t *p, size_t n) {
    static const std::array<uint32_t, 256> TAB = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0x82F63B78u : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = (c >> 8) ^ TAB[(c ^ p[i]) & 0xFF];
    return c ^ 0xFFFFFFFFu;
}

#if defined(__x86_64__)
__attribute__((target("sse4.2"))) inline uint32_t crc32c_sse42(const uint8_t *p, size_t n) {
    uint64_t c = 0xFFFFFFFFu;
    for (; n >= 8; p += 8, n -= 8) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        c = _mm_crc32_u64(c, v);
    }
    uint32_t c32 = static_cast<uint32_t>(c);
    for (; n > 0; ++p, --n) c32 = _mm_crc32_u8(c32, *p);
    return c32 ^ 0xFFFFFFFFu;
}
#endif

} // namespace detail

// CRC-32C (Castagnoli, reflected poly 0x82F63B78, init/xorout 0xFFFFFFFF): the exact
// checksum GW2 embeds in the .dat framing. Uses the SSE4.2 instruction when there is one.
inline uint32_t crc32c(const uint8_t *p, size_t n) {
#if defined(__x86_64__)
    static const bool hw = __builtin_cpu_supports("sse4.2");
    if (hw) return detail::crc32c_sse42(p, n);
#endif
    return detail::crc32c_soft(p, n);
}

// One block as stored: its content, then the CRC of that content.
inline bool block_crc_ok(const uint8_t *block, size_t n) {
    if (n < 4) return false;
    uint32_t want;
    std::memcpy(&want, block + n - 4, 4);
    return crc32c(block, n - 4) == want;
}

inline constexpr size_t no_bad_block = SIZE_MAX;

// The first 64 KB block (0-based) of a raw entry whose CRC does not match, or no_bad_block.
inline size_t first_bad_block(std::span<const uint8_t> raw) {
    size_t block = 0;
    do {
        const size_t n = std::min<size_t>(0x10000, raw.size());
        if (!block_crc_ok(raw.data(), n)) return block;
        raw = raw.subspan(n);
        ++block;
    } while (!raw.empty());
    return no_bad_block;
}

} // namespace castlemist::cmp

#endif // GW2CMP_CRC32C_HPP
