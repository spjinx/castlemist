// The name code of docs/research/gw2-content-namespaces.md as 30 bits, for the research tools
// here: with the processor's SHA instructions one thread makes several million a second.
// Without them the program's own mangle_name() is used, about ten times slower.
#pragma once

#include "castlemist/format/content_names.h"

#include <cpuid.h>
#include <immintrin.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace name_code {

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr size_t kMaxName = 200;     // of a hashed text, folder path included

alignas(16) constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

/// The 30 bits the five base64 characters spell.
inline uint32_t unpack_code(const std::string& code) {
    uint32_t out = 0;
    for (const char c : code) {
        const char* at = std::strchr(kBase64, c);
        out = out * 64 + (at && c ? static_cast<uint32_t>(at - kBase64) : 0);
    }
    return out;
}

inline std::string pack_code(uint32_t bits) {
    std::string out(5, 'A');
    for (int i = 4; i >= 0; --i, bits >>= 6) out[static_cast<size_t>(i)] = kBase64[bits & 63];
    return out;
}

__attribute__((target("sha,sse4.1,ssse3"))) inline void sha_block(__m128i& abef, __m128i& cdgh, const uint8_t* block) {
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
    __m128i w[4];
    for (int i = 0; i < 4; ++i)
        w[i] = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 16 * i)), swap);
    const __m128i abef0 = abef, cdgh0 = cdgh;
    for (int i = 0; i < 16; ++i) {
        const __m128i k = _mm_add_epi32(w[i & 3], _mm_load_si128(reinterpret_cast<const __m128i*>(kRound + 4 * i)));
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, k);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(k, 0x0e));
        if (i < 12) {
            const __m128i mixed = _mm_add_epi32(_mm_sha256msg1_epu32(w[i & 3], w[(i + 1) & 3]),
                                                _mm_alignr_epi8(w[(i + 3) & 3], w[(i + 2) & 3], 4));
            w[i & 3] = _mm_sha256msg2_epu32(mixed, w[(i + 3) & 3]);
        }
    }
    abef = _mm_add_epi32(abef, abef0);
    cdgh = _mm_add_epi32(cdgh, cdgh0);
}

/// mangle_name() of an ASCII name, as 30 bits.
__attribute__((target("sha,sse4.1,ssse3"))) inline uint32_t fast_code(const char* name, size_t size) {
    alignas(16) uint8_t text[2 * kMaxName + 64 + 9] = {};
    for (size_t i = 0; i < size; ++i) text[2 * i] = static_cast<uint8_t>(name[i]);
    const size_t bytes = 2 * size;
    text[bytes] = 0x80;
    const size_t blocks = (bytes + 9 + 63) / 64;
    const uint32_t bits = static_cast<uint32_t>(bytes * 8);
    text[blocks * 64 - 1] = static_cast<uint8_t>(bits);
    text[blocks * 64 - 2] = static_cast<uint8_t>(bits >> 8);
    __m128i abef = _mm_set_epi32(0x6a09e667, static_cast<int>(0xbb67ae85), 0x510e527f, static_cast<int>(0x9b05688c));
    __m128i cdgh = _mm_set_epi32(0x3c6ef372, static_cast<int>(0xa54ff53a), 0x1f83d9ab, 0x5be0cd19);
    for (size_t i = 0; i < blocks; ++i) sha_block(abef, cdgh, text + 64 * i);
    alignas(16) uint32_t a[4], c[4];
    _mm_store_si128(reinterpret_cast<__m128i*>(a), abef);
    _mm_store_si128(reinterpret_cast<__m128i*>(c), cdgh);
    const uint32_t digest[8] = {a[3], a[2], c[3], c[2], a[1], a[0], c[1], c[0]};
    uint64_t folded = 0xcbf29ce484222325ull;
    for (const uint32_t big_endian : digest) {
        uint32_t word = __builtin_bswap32(big_endian);
        for (int i = 0; i < 4; ++i, word >>= 8) folded = (folded ^ word) * 0x100000001b3ull;
    }
    return __builtin_bswap32(static_cast<uint32_t>(folded)) >> 2;
}

inline uint32_t slow_code(const char* name, size_t size) {
    const std::u16string code = castlemist::cschema::mangle_name(std::u16string(name, name + size));
    return unpack_code(std::string(code.begin(), code.end()));
}

/// True when the SHA instructions are there; ends the program if they give a wrong code.
inline bool has_fast_code() {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d) || !(b >> 29 & 1)) return false;
    for (const size_t size : {1, 9, 27, 28, 59, 60, 96, 200}) {
        const std::string probe(size, 'x');
        if (fast_code(probe.data(), size) == slow_code(probe.data(), size)) continue;
        std::cerr << "the fast hash is wrong for " << size << " characters\n";
        std::exit(1);
    }
    return true;
}

} // namespace name_code
