/// @file
/// @brief Hand-made files that name other files, for castlemist/extract/file_links.h, and a
///        hand-made program with file references in its constants.
#pragma once

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "asset_manifest_fixture.h"
#include "castlemist/core/bytes.h"

namespace cm_test_links {

using Bytes = std::vector<uint8_t>;

inline void put(Bytes& out, size_t at, uint64_t v, size_t n) {
    for (size_t i = 0; i < n; ++i) out[at + i] = static_cast<uint8_t>(v >> (8 * i));
}
inline void put_reference(Bytes& out, size_t at, uint32_t file) {
    uint8_t four[4] = {};
    if (castlemist::core::encode_fileref(file, four)) std::memcpy(out.data() + at, four, 4);
}

/// A packfile of kind @p type with one chunk that points at a reference to each of @p files, in
/// this order, and lists its pointers behind its data as the game's files do.
inline Bytes pack(const char* type, const std::vector<uint32_t>& files, const char* chunk = "main", size_t pointer = 8) {
    Bytes d(12 + 16 + files.size() * (pointer + 8) + 4 + 4 * files.size(), 0);
    std::memcpy(d.data(), "PF", 2);
    d[2] = pointer == 8 ? 5 : 1;
    d[6] = 12;
    std::memcpy(d.data() + 8, type, 4);
    std::memcpy(d.data() + 12, chunk, 4);
    put(d, 16, d.size() - 20, 4);
    put(d, 20, 1, 2);
    put(d, 22, 16, 2);
    const size_t base = 28, text = base + pointer * files.size(), table = text + 8 * files.size();
    put(d, 24, table - base, 4);
    put(d, table, files.size(), 4);
    for (size_t i = 0; i < files.size(); ++i) {
        const size_t field = base + pointer * i, to = text + 8 * i;
        put(d, field, to - field, pointer);
        put_reference(d, to, files[i]);
        put(d, table + 4 + 4 * i, field - base, 4);
    }
    return d;
}

/// A 64-bit Windows program with a section of code and one of constants. Both hold a reference
/// to @p by_reference; the constants also a row { path, @p by_path }, and a plain number.
inline Bytes program(uint32_t by_reference, uint32_t by_path, uint32_t plain) {
    constexpr size_t pe = 0x80, sections = pe + 24 + 240, code = 0x400, constants = 0x600;
    constexpr uint64_t image = 0x140000000ull;
    Bytes d(0x800, 0);
    std::memcpy(d.data(), "MZ", 2);
    put(d, 0x3c, pe, 4);
    std::memcpy(d.data() + pe, "PE\0\0", 4);
    put(d, pe + 6, 2, 2);        // sections
    put(d, pe + 20, 240, 2);     // the optional header's size
    put(d, pe + 24, 0x20b, 2);
    put(d, pe + 24 + 24, image, 8);
    const auto section = [&](size_t i, uint32_t address, size_t at, uint32_t flags) {
        const size_t s = sections + 40 * i;
        put(d, s + 8, 0x200, 4);
        put(d, s + 12, address, 4);
        put(d, s + 16, 0x200, 4);
        put(d, s + 20, at, 4);
        put(d, s + 36, flags, 4);
    };
    section(0, 0x1000, code, 0x60000020);
    section(1, 0x2000, constants, 0x40000040);
    put_reference(d, constants + 0x20, by_reference);
    put(d, constants + 0x40, image + 0x2000 + 0x100, 8);
    put(d, constants + 0x48, by_path, 4);
    put(d, constants + 0x80, plain, 4);
    put_reference(d, code + 0x20, plain);
    const std::string path = "web/launcher/app.js";
    for (size_t i = 0; i < path.size(); ++i) d[constants + 0x100 + 2 * i] = static_cast<uint8_t>(path[i]);
    return d;
}

} // namespace cm_test_links
