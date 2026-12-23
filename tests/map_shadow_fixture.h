#pragma once
/// @file
/// @brief A synthetic `mpsd` packfile for the map shadow tests
///        (docs/research/gw2-map-shadows.md).

#include "castlemist/native/cmp_compress_method0.hpp"

#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

namespace map_shadow_fixture {

/// One tile as the builder takes it: a flat depth, or the codes of a packed tile.
struct Tile {
    uint32_t mode = 0;
    float flat = 1.0f;
    float lo = 0, hi = 1;
    std::vector<uint16_t> codes;      ///< tile_w * tile_h absolute codes (stored as running differences)
    std::vector<uint8_t> raw;         ///< when not empty: stored as is, whatever the mode
};

inline Tile flat(float v) {
    Tile t;
    t.flat = v;
    return t;
}
inline Tile packed(float lo, float hi, std::vector<uint16_t> codes) {
    Tile t;
    t.mode = 2;
    t.lo = lo;
    t.hi = hi;
    t.codes = std::move(codes);
    return t;
}

/// An `mpsd` packfile: chunk `shad` at 12, its data at 28, the tile table after
/// the fixed part, then each tile's bytes.
struct ShadowBytes {
    std::vector<uint8_t> bytes;
    size_t ptr;
    static constexpr size_t chunk = 12, root = 28;

    void put(size_t at, uint64_t value, size_t size) {
        if (bytes.size() < at + size) bytes.resize(at + size);
        for (size_t i = 0; i < size; ++i) bytes[at + i] = static_cast<uint8_t>(value >> (i * 8));
    }
    void putf(size_t at, float f) { put(at, std::bit_cast<uint32_t>(f), 4); }
    void point(size_t field, size_t target) { put(field, static_cast<uint64_t>(target) - field, ptr); }
    size_t fixed(uint16_t version) const { return 20 + ptr + 64 + 24 + (version >= 1 ? 36 : 0); }
    size_t table() const { return table_at; }
    size_t table_at = 0;
    std::vector<size_t> tile_at;

    ShadowBytes(size_t ptr_size, uint16_t version, uint32_t w, uint32_t h, uint32_t tw, uint32_t th,
                const std::vector<Tile>& tiles)
        : ptr(ptr_size) {
        bytes.assign(root, 0);
        std::memcpy(bytes.data(), "PF", 2);
        put(2, ptr == 8 ? 5 : 1, 2);
        put(6, 12, 2);
        std::memcpy(bytes.data() + 8, "mpsd", 4);
        std::memcpy(bytes.data() + chunk, "shad", 4);
        put(chunk + 8, version, 2);
        put(chunk + 10, 16, 2);
        put(root, w, 4);
        put(root + 4, h, 4);
        put(root + 8, tw, 4);
        put(root + 12, th, 4);
        put(root + 16, tiles.size(), 4);
        size_t f = root + 20 + ptr;
        for (int i = 0; i < 16; ++i) putf(f + i * 4, static_cast<float>(i + 1));
        f += 64;
        for (int i = 0; i < 6; ++i) putf(f + i * 4, static_cast<float>(100 + i));
        f += 24;
        if (version >= 1)
            for (int i = 0; i < 9; ++i) putf(f + i * 4, static_cast<float>(200 + i));
        table_at = root + fixed(version);
        bytes.resize(table_at + tiles.size() * (8 + ptr), 0);
        if (!tiles.empty()) point(root + 20, table_at);
        for (size_t i = 0; i < tiles.size(); ++i) {
            const Tile& t = tiles[i];
            std::vector<uint8_t> data = t.raw;
            if (data.empty() && t.mode == 0) {
                data.resize(4);
                const uint32_t v = std::bit_cast<uint32_t>(t.flat);
                std::memcpy(data.data(), &v, 4);
            } else if (data.empty()) {
                std::vector<uint8_t> plain(8 + t.codes.size() * 2);
                std::memcpy(plain.data(), &t.lo, 4);
                std::memcpy(plain.data() + 4, &t.hi, 4);
                uint16_t prev = 0;
                for (size_t k = 0; k < t.codes.size(); ++k) {
                    const uint16_t d = static_cast<uint16_t>(t.codes[k] - prev);
                    prev = t.codes[k];
                    plain[8 + k * 2] = static_cast<uint8_t>(d);
                    plain[9 + k * 2] = static_cast<uint8_t>(d >> 8);
                }
                data = castlemist::cmp::compress_method0(plain);
            }
            const size_t rec = table_at + i * (8 + ptr);
            const size_t at = bytes.size();
            tile_at.push_back(at);
            bytes.insert(bytes.end(), data.begin(), data.end());
            put(rec, t.mode, 4);
            put(rec + 4, data.size(), 4);
            point(rec + 8, at);
        }
        put(chunk + 4, bytes.size() - chunk - 8, 4);
    }
};

} // namespace map_shadow_fixture
