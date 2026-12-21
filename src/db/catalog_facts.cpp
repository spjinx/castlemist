/// @file
/// @brief Implementation of the catalogue's byte readers (catalog_facts.h).

#include "castlemist/db/catalog_facts.h"

#include <cstring>

namespace castlemist::db {
namespace {

struct Bytes {
    std::span<const uint8_t> d;
    size_t size() const { return d.size(); }
    bool has(size_t off, size_t n) const { return off <= d.size() && n <= d.size() - off; }
    bool eq(size_t off, const char* m, size_t n) const { return has(off, n) && std::memcmp(d.data() + off, m, n) == 0; }
    uint32_t u16le(size_t p) const { return has(p, 2) ? uint32_t(d[p] | (d[p + 1] << 8)) : 0; }
    uint32_t u24le(size_t p) const { return has(p, 3) ? uint32_t(d[p] | (d[p + 1] << 8) | (d[p + 2] << 16)) : 0; }
    uint32_t u32le(size_t p) const { return has(p, 4) ? u24le(p) | (uint32_t(d[p + 3]) << 24) : 0; }
    uint32_t u16be(size_t p) const { return has(p, 2) ? uint32_t((d[p] << 8) | d[p + 1]) : 0; }
    uint32_t u32be(size_t p) const { return has(p, 4) ? (u16be(p) << 16) | u16be(p + 2) : 0; }
};

ImageSize jpeg_size(const Bytes& b) {
    // Segments after SOI: FF, marker, big-endian length that counts itself. A frame
    // header is {precision u8, height u16, width u16}. Stop at the scan: the frame
    // header comes before it.
    size_t p = 2;
    for (int guard = 0; guard < 4096 && b.has(p, 4); ++guard) {
        if (b.d[p] != 0xFF) return {};
        const uint8_t m = b.d[p + 1];
        if (m == 0xFF) { ++p; continue; }  // fill bytes
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { p += 2; continue; }  // no length
        if (m == 0xDA || m == 0xD9) return {};
        const uint32_t len = b.u16be(p + 2);
        if (len < 2 || !b.has(p + 2, len)) return {};
        // A frame header is at least {length, precision, height, width, component count}:
        // 8 bytes. A shorter one has no size, whatever bytes follow it.
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)
            return len >= 8 ? ImageSize{b.u16be(p + 7), b.u16be(p + 5)} : ImageSize{};
        p += 2 + len;
    }
    return {};
}

ImageSize webp_size(const Bytes& b) {
    // RIFF size "WEBP", then chunks {fourcc, u32 size, payload}; the first one says
    // which kind of file it is.
    if (!b.eq(0, "RIFF", 4) || !b.eq(8, "WEBP", 4) || !b.has(12, 8)) return {};
    const size_t at = 20;
    // What is read lies inside the first chunk, as its size declares, and in the data.
    const uint32_t chunk = b.u32le(16);
    auto inside = [&](size_t n) { return chunk >= n && b.has(at, n); };
    if (b.eq(12, "VP8X", 4))  // flags u8, 3 reserved, canvas width - 1 and height - 1 (24 bits each)
        return inside(10) ? ImageSize{b.u24le(at + 4) + 1, b.u24le(at + 7) + 1} : ImageSize{};
    if (b.eq(12, "VP8 ", 4))  // 3-byte frame tag, start code 9D 01 2A, 14-bit width and height
        return inside(10) && b.d[at + 3] == 0x9D && b.d[at + 4] == 0x01 && b.d[at + 5] == 0x2A
                   ? ImageSize{b.u16le(at + 6) & 0x3FFF, b.u16le(at + 8) & 0x3FFF}
                   : ImageSize{};
    if (b.eq(12, "VP8L", 4)) {  // signature 2F, then 14 bits width - 1, 14 bits height - 1
        if (!inside(5) || b.d[at] != 0x2F) return {};
        const uint32_t v = b.u32le(at + 1);
        return {(v & 0x3FFF) + 1, ((v >> 14) & 0x3FFF) + 1};
    }
    return {};
}

} // namespace

ImageSize image_size(const std::string& type, std::span<const uint8_t> d) {
    const Bytes b{d};
    ImageSize s;
    if (type == "dds") {
        // DDS_HEADER follows the magic whole: dwSize 124, then dwFlags, dwHeight, dwWidth.
        if (b.eq(0, "DDS ", 4) && b.has(0, 4 + 124) && b.u32le(4) == 124) s = {b.u32le(16), b.u32le(12)};
    } else if (type == "png") {
        // The first chunk is IHDR, its length 13: width, height and five one-byte fields.
        if (b.eq(0, "\x89PNG\r\n\x1a\n", 8) && b.u32be(8) == 13 && b.eq(12, "IHDR", 4) && b.has(16, 13))
            s = {b.u32be(16), b.u32be(20)};
    } else if (type == "jpeg") {
        if (b.has(0, 2) && d[0] == 0xFF && d[1] == 0xD8) s = jpeg_size(b);
    } else if (type == "webp") {
        s = webp_size(b);
    }
    return s.known() ? s : ImageSize{};
}

const char* language_code(int language) {
    switch (language) {
    case 0: return "en";
    case 1: return "ko";
    case 2: return "fr";
    case 3: return "de";
    case 4: return "es";
    case 5: return "zh";
    default: return "";
    }
}

const char* text_kind(std::span<const uint8_t> d) {
    return kTextKinds[static_cast<int>(core::classify_text(d))];
}

} // namespace castlemist::db
