/// @file
/// @brief Hand-made load lists for the tests: the ARMF directory and the MFST lists
///        (castlemist/format/asset_manifest.h), and a small archive that holds them.
#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/format/asset_manifest.h"

namespace cm_test_manifest {

using Bytes = std::vector<uint8_t>;
using castlemist::format::ManifestFile;
using castlemist::format::ManifestStream;

/// A PF file of one chunk, whose payload grows as arrays are put behind the root.
class Pack {
public:
    Pack(const char* chunk, uint16_t version, size_t root_size, int pointer = 8) : p_(static_cast<size_t>(pointer)) {
        d_.assign(12 + 16 + root_size, 0);
        std::memcpy(d_.data(), "PF", 2);
        d_[2] = p_ == 8 ? 5 : 1;
        d_[6] = 12;
        std::memcpy(d_.data() + 8, "ARMF", 4);
        std::memcpy(d_.data() + 12, chunk, 4);
        put(20, version, 2);
        put(22, 16, 2);
    }
    static constexpr size_t root = 28;
    size_t width() const { return 4 + p_; }
    size_t pointer() const { return p_; }
    void put(size_t at, uint64_t v, size_t n = 4) {
        for (size_t i = 0; i < n; ++i) d_[at + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    size_t add(size_t n) {
        d_.resize(d_.size() + n, 0);
        return d_.size() - n;
    }
    void point(size_t field, size_t to) { put(field, static_cast<uint64_t>(static_cast<int64_t>(to) - static_cast<int64_t>(field)), p_); }
    void array(size_t field, size_t count, size_t to) {
        put(field, count);
        if (count) point(field + 4, to);
    }
    Bytes done() {
        put(16, d_.size() - 20);
        return d_;
    }

private:
    Bytes d_;
    size_t p_;
};

struct Group {
    uint32_t asset_id = 0, file_id = 0, size = 0, flags = 0;
    std::string name;   ///< ASCII
};

inline Bytes directory(uint32_t build, const std::vector<Group>& groups, int pointer = 8) {
    Pack k("ARMF", 1, 4 + 2 * (4 + static_cast<size_t>(pointer)), pointer);
    k.put(Pack::root, build);
    const size_t stride = 16 + k.pointer(), at = k.add(stride * groups.size());
    k.array(Pack::root + 4, groups.size(), at);
    for (size_t i = 0; i < groups.size(); ++i) {
        const Group& g = groups[i];
        const size_t e = at + i * stride;
        k.put(e, g.asset_id);
        k.put(e + 4, g.file_id);
        k.put(e + 8, g.size);
        k.put(e + 12, g.flags);
        const size_t text = k.add(2 * g.name.size() + 2);
        for (size_t c = 0; c < g.name.size(); ++c) k.put(text + 2 * c, static_cast<uint8_t>(g.name[c]), 2);
        k.point(e + 16, text);
    }
    return k.done();
}

/// @p by_property: links written as properties of type 0 instead of as streams.
inline Bytes list(uint32_t build, const std::vector<ManifestFile>& files, const std::vector<ManifestStream>& streams = {},
                  const std::vector<ManifestStream>& by_property = {}, int pointer = 8) {
    Pack k("MFST", 6, 12 + 4 * (4 + static_cast<size_t>(pointer)), pointer);
    const size_t w = k.width(), fields = Pack::root + 12;
    k.put(Pack::root, build);
    uint64_t total = 0;
    size_t at = k.add(16 * files.size());
    k.array(fields, files.size(), at);
    for (const ManifestFile& f : files) {
        k.put(at, f.asset_id);
        k.put(at + 4, f.file_id);
        k.put(at + 8, f.size);
        k.put(at + 12, f.flags);
        at += 16;
        total += f.size;
    }
    k.put(Pack::root + 4, total, 8);
    at = k.add(8 * streams.size());
    k.array(fields + w, streams.size(), at);
    for (const ManifestStream& s : streams) {
        k.put(at, s.parent);
        k.put(at + 4, s.stream);
        at += 8;
    }
    const size_t property = 1 + w, props = k.add(property * by_property.size()), table = k.add(8 * by_property.size());
    k.array(fields + 2 * w, by_property.size(), props);
    k.array(fields + 3 * w, by_property.size(), table);
    for (size_t i = 0; i < by_property.size(); ++i) {
        const size_t data = k.add(4);
        k.put(data, by_property[i].stream);
        k.array(props + i * property + 1, 4, data);
        k.put(table + 8 * i, by_property[i].parent);
        k.put(table + 8 * i + 4, i);
    }
    return k.done();
}

/// An archive in the game's layout holding @p files (file id, bytes), stored unpacked. File i has
/// base id i + 3. @p also: further file ids, each with the base id it stands for.
inline void write_archive(const std::filesystem::path& path, const std::vector<std::pair<uint32_t, Bytes>>& files,
                          const std::vector<std::pair<uint32_t, uint32_t>>& also = {}) {
    const auto put = [](Bytes& out, uint64_t v, size_t n) {
        for (size_t i = 0; i < n; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    std::vector<Bytes> rows = {{'x'}, {}};   // row 1 is the file id table, stored raw
    for (size_t i = 0; i < files.size(); ++i) {
        put(rows[1], files[i].first, 4);
        put(rows[1], i + 3, 4);
    }
    for (const auto& [id, base] : also) {
        put(rows[1], id, 4);
        put(rows[1], base, 4);
    }
    for (const auto& [id, bytes] : files) rows.push_back(castlemist::cmp::add_crc32_framing(bytes));
    rows[0] = castlemist::cmp::add_crc32_framing(rows[0]);
    Bytes blobs, mft = {'M', 'f', 't', 0x1a};
    put(mft, 0, 8);
    put(mft, rows.size() + 1, 4);
    put(mft, 0, 8);
    for (const Bytes& r : rows) {
        put(mft, 40 + blobs.size(), 8);
        put(mft, r.size(), 4);
        put(mft, 0, 12);
        blobs.insert(blobs.end(), r.begin(), r.end());
    }
    Bytes head = {151, 'A', 'N', 0x1a};
    put(head, 40, 4);
    put(head, 0, 4);
    put(head, 0x10000, 4);
    put(head, 0, 8);
    put(head, 40 + blobs.size(), 8);
    put(head, mft.size(), 4);
    put(head, 0, 4);
    std::ofstream out(path, std::ios::binary);
    for (const Bytes* b : {&head, &blobs, &mft}) out.write(reinterpret_cast<const char*>(b->data()), static_cast<std::streamsize>(b->size()));
}

} // namespace cm_test_manifest
