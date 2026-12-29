/// @file
/// @brief The game's load lists (castlemist/format/asset_manifest.h).
///
/// Ported from upstream: Ridwan Hidayatullah (MIT), commit aa1986f, src/core/asset_manifest.cpp.
///
/// Packed structs, pointers relative to themselves (P = 4 or 8 bytes by the PF header's bit 2),
/// array = u32 count + P:
///
///   ARMF v1  +0 build, +4 groups[], +4+A extra files[] (not read: one crc list that no
///            archive here holds)
///     group  +0 asset id, +4 file id, +8 size, +12 flags, +16 name (UTF-16)
///   MFST v6  +0 build, +4 u64 record bytes, +12 files[], +12+A streams[],
///            +12+2A properties[], +12+3A property table[]
///     file   +0 asset id, +4 file id, +8 size, +12 flags
///     stream +0 parent asset id, +4 stream asset id
///     property        +0 u8 type, +1 u8 data[]
///     property table  +0 asset id, +4 place in properties[]
///
/// A property of type 0 with four bytes is a second way to write a stream link.

#include "castlemist/format/asset_manifest.h"

#include "castlemist/core/bytes.h"

#include <algorithm>
#include <cstring>

namespace castlemist::format {
namespace {

struct Bad {};

void add_utf8(std::string& out, uint32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | c >> 6);
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;   // half of a pair: no group name has one
        out += static_cast<char>(0xE0 | c >> 12);
        out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

/// The one chunk of an ARMF file. Every array and pointer must land behind the root and fit.
class Chunk {
public:
    explicit Chunk(const std::vector<uint8_t>& bytes) : d_(bytes) {}

    ManifestRead open(const char* fourcc, uint32_t version) {
        if (d_.size() < 12 || std::memcmp(d_.data(), "PF", 2) || std::memcmp(d_.data() + 8, "ARMF", 4))
            return ManifestRead::NotManifest;
        p_ = d_.u16(2) & 4 ? 8 : 4;
        const size_t at = d_.u16(6);
        if (at < 12 || d_.size() < 16 || at > d_.size() - 16) return ManifestRead::Damaged;
        if (std::memcmp(d_.data() + at, fourcc, 4)) return ManifestRead::NotManifest;
        if (d_.u16(at + 8) != version) return ManifestRead::Newer;
        // The size counts from behind the tag and itself.
        const uint64_t end = uint64_t(at) + 8 + d_.u32(at + 4);
        if (end < at + 16 || end > d_.size()) return ManifestRead::Damaged;
        root_ = at + 16;
        end_ = static_cast<size_t>(end);
        return ManifestRead::Ok;
    }

    size_t width() const { return 4 + p_; }     // of an array field
    size_t pointer() const { return p_; }
    size_t root(size_t root_size) {
        if (end_ - root_ < root_size) throw Bad{};
        body_ = root_ + root_size;
        return root_;
    }
    uint32_t u32(size_t at) const { return d_.u32(at); }
    uint64_t u64(size_t at) const { return d_.u64(at); }
    uint8_t u8(size_t at) const { return d_.u8(at); }

    size_t follow(size_t field) const {
        const int64_t rel = p_ == 8 ? d_.i64(field) : static_cast<int32_t>(d_.u32(field));
        const int64_t size = static_cast<int64_t>(end_);
        if (rel <= -size || rel >= size) throw Bad{};
        const int64_t to = static_cast<int64_t>(field) + rel;
        if (to < static_cast<int64_t>(body_) || to >= size) throw Bad{};
        return static_cast<size_t>(to);
    }
    struct Array {
        size_t at = 0, count = 0;
    };
    Array array(size_t field, size_t stride, size_t most = SIZE_MAX) const {
        const size_t n = u32(field);
        if (!n) return {};
        const size_t at = follow(field + 4);
        if (n > most || n > (end_ - at) / stride) throw Bad{};
        return {at, n};
    }
    std::string text(size_t field) const {
        size_t at = follow(field);
        std::string out;
        for (size_t n = 0;; at += 2, ++n) {
            if (end_ - at < 2 || n > kManifestMaxName) throw Bad{};
            const uint32_t c = d_.u16(at);
            if (!c) break;
            add_utf8(out, c);
        }
        if (out.empty()) throw Bad{};
        return out;
    }

private:
    core::Bytes d_;
    size_t p_ = 4, root_ = 0, body_ = 0, end_ = 0;
};

} // namespace

ManifestDirectory read_manifest_directory(const std::vector<uint8_t>& bytes) {
    ManifestDirectory out;
    Chunk c(bytes);
    out.status = c.open("ARMF", 1);
    if (out.status != ManifestRead::Ok) return out;
    try {
        const size_t root = c.root(4 + 2 * c.width()), stride = 16 + c.pointer();
        out.build = c.u32(root);
        const auto groups = c.array(root + 4, stride, kManifestMaxGroups);
        out.groups.reserve(groups.count);
        for (size_t i = 0, at = groups.at; i < groups.count; ++i, at += stride)
            out.groups.push_back({c.u32(at), c.u32(at + 4), c.u32(at + 8), c.u32(at + 12), c.text(at + 16)});
    } catch (const Bad&) {
        out = {};
        out.status = ManifestRead::Damaged;
    }
    return out;
}

ManifestList read_manifest_list(const std::vector<uint8_t>& bytes) {
    ManifestList out;
    Chunk c(bytes);
    out.status = c.open("MFST", 6);
    if (out.status != ManifestRead::Ok) return out;
    try {
        const size_t w = c.width(), root = c.root(12 + 4 * w), fields = root + 12;
        out.build = c.u32(root);
        out.record_bytes = c.u64(root + 4);
        const auto files = c.array(fields, 16);
        const auto streams = c.array(fields + w, 8);
        const size_t property = 1 + w;
        const auto properties = c.array(fields + 2 * w, property);
        const auto table = c.array(fields + 3 * w, 8);

        out.files.reserve(files.count);
        for (size_t i = 0, at = files.at; i < files.count; ++i, at += 16)
            out.files.push_back({c.u32(at), c.u32(at + 4), c.u32(at + 8), c.u32(at + 12)});
        out.streams.reserve(streams.count);
        for (size_t i = 0, at = streams.at; i < streams.count; ++i, at += 8)
            out.streams.push_back({c.u32(at), c.u32(at + 4)});
        for (size_t i = 0, at = table.at; i < table.count; ++i, at += 8) {
            const size_t place = c.u32(at + 4);
            if (place >= properties.count) throw Bad{};
            const size_t prop = properties.at + place * property;
            const auto data = c.array(prop + 1, 1);
            if (c.u8(prop) == 0 && data.count == 4 && c.u32(data.at)) out.streams.push_back({c.u32(at), c.u32(data.at)});
        }
        std::sort(out.streams.begin(), out.streams.end());
        out.streams.erase(std::unique(out.streams.begin(), out.streams.end()), out.streams.end());
    } catch (const Bad&) {
        out = {};
        out.status = ManifestRead::Damaged;
    }
    return out;
}

} // namespace castlemist::format
