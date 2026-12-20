/// @file
/// @brief The Game Content Portal manifest reader (castlemist/format/portal_manifest.h).

#include "castlemist/format/portal_manifest.h"

#include "castlemist/core/bytes.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace castlemist::format {
namespace {

using core::Bytes;

struct Malformed {
    std::string why;
};

/// Reads the packed structs of one mfst chunk. Every pointer must land inside the
/// chunk and every array must fit in it; the totals are bounded.
class Reader {
public:
    Reader(Bytes data, size_t pointer_size, uint16_t version)
        : data_(data), p_(pointer_size), v_(version) {}

    void read(PortalManifest& out) {
        const size_t map_stride = (v_ >= 2 ? 16 : 4) + 2 * (4 + p_);
        const auto [maps, map_count] = array(0, map_stride, kPortalMaxMaps, "map list");
        out.maps.reserve(map_count);
        for (size_t i = 0; i < map_count; ++i) {
            const size_t at = maps + i * map_stride;
            PortalMap map;
            size_t f = at;
            if (v_ >= 2) {
                std::memcpy(map.guid.data(), data_.data() + f, 16);
                f += 16;
            } else {
                map.map_id = data_.u32(f);
                f += 4;
            }
            read_redirectors(f, map);
            read_starts(f + 4 + p_, map);
            out.start_count += map.starts.size();
            out.model_count += map.model_count;
            out.maps.push_back(std::move(map));
        }
    }

private:
    void read_redirectors(size_t field, PortalMap& map) {
        const size_t stride = (v_ >= 2 ? 16 : 4) + 4 + 12 + 4;
        const auto [base, count] = array(field, stride, kPortalMaxRedirectors - redirectors_, "redirector list");
        redirectors_ += count;
        map.redirectors.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            size_t at = base + i * stride;
            PortalRedirector r;
            if (v_ >= 2) {
                std::memcpy(r.guid.data(), data_.data() + at, 16);
                at += 16;
            } else {
                r.map_id = data_.u32(at);
                at += 4;
            }
            r.token = data_.u32(at);
            for (int k = 0; k < 3; ++k) r.position[k] = data_.f32(at + 4 + 4 * k);
            r.radius = data_.f32(at + 16);
            map.redirectors.push_back(r);
        }
    }

    void read_starts(size_t field, PortalMap& map) {
        const size_t stride = 4 + (4 + p_) + 12 + 4;
        const auto [base, count] = array(field, stride, kPortalMaxStarts - starts_, "start point list");
        starts_ += count;
        map.starts.reserve(count);
        const size_t model_stride = p_ + 8 + (v_ >= 1 ? 8 : 0);
        for (size_t i = 0; i < count; ++i) {
            const size_t at = base + i * stride;
            PortalStart s;
            s.token = data_.u32(at);
            const size_t after = at + 4 + 4 + p_;
            for (int k = 0; k < 3; ++k) s.position[k] = data_.f32(after + 4 * k);
            s.radius = data_.f32(after + 12);
            const auto [models, n] = array(at + 4, model_stride, kPortalMaxModels - models_, "model list");
            models_ += n;
            s.models.reserve(n);
            for (size_t j = 0; j < n; ++j) {
                const size_t m = models + j * model_stride;
                PortalModel pm;
                pm.file_id = filename(m);
                pm.flags = data_.u32(m + p_);
                pm.type = data_.u32(m + p_ + 4);
                if (v_ >= 1) pm.permutation = data_.u64(m + p_ + 8);
                s.models.push_back(pm);
            }
            map.model_count += n;
            map.starts.push_back(std::move(s));
        }
    }

    // A self-relative pointer; data_.size() for null.
    size_t follow(size_t field, const char* what) const {
        if (!data_.has(field, p_)) throw Malformed{std::string(what) + " runs past the chunk"};
        const int64_t delta = p_ == 8 ? data_.i64(field) : data_.i32(field);
        if (delta == 0) return data_.size();
        if (delta < -static_cast<int64_t>(field) || delta >= static_cast<int64_t>(data_.size() - field))
            throw Malformed{std::string(what) + " points outside the chunk"};
        return static_cast<size_t>(static_cast<int64_t>(field) + delta);
    }

    std::pair<size_t, size_t> array(size_t field, size_t stride, size_t max_count, const char* what) const {
        if (!data_.has(field, 4 + p_)) throw Malformed{std::string(what) + " runs past the chunk"};
        const size_t count = data_.u32(field);
        if (count == 0) return {0, 0};
        const size_t base = follow(field + 4, what);
        if (base == data_.size()) throw Malformed{std::string(what) + " has a count and no data"};
        if (count > max_count) throw Malformed{std::string(what) + " is longer than the reader allows"};
        if (count > (data_.size() - base) / stride) throw Malformed{std::string(what) + " runs past the chunk"};
        return {base, count};
    }

    uint32_t filename(size_t field) const {
        const size_t target = follow(field, "a model's file name");
        if (target == data_.size()) return 0;
        if (!data_.has(target, 4)) throw Malformed{"a model's file name runs past the chunk"};
        return core::decode_fileref(data_.u16(target), data_.u16(target + 2));
    }

    Bytes data_;
    size_t p_;
    uint16_t v_;
    size_t redirectors_ = 0, starts_ = 0, models_ = 0;
};

} // namespace

PortalManifest read_portal_manifest(const uint8_t* data, size_t size) {
    PortalManifest out;
    const Bytes file(data, size);
    if (size < 16 || !file.match(0, "PF", 2) || !file.match(8, "prlt", 4)) {
        out.error = "not a Game Content Portal file (prlt)";
        return out;
    }
    const uint16_t pf_version = file.u16(2);
    const size_t header_size = file.u16(6);
    out.pointer_size = (pf_version & 4) ? 8 : 4;
    if (header_size < 12 || header_size > size) {
        out.error = "the packfile header does not read";
        return out;
    }
    // Walk the chunks: fourcc, size, then the chunk's own header (version at +8,
    // header size at +10); the chunk's payload is size bytes after the first 8.
    size_t at = header_size;
    bool found = false;
    size_t chunk_at = 0, chunk_len = 0, chunk_header = 0;
    for (int guard = 0; guard < 64 && file.has(at, 8); ++guard) {
        const uint32_t len = file.u32(at + 4);
        if (!file.has(at + 8, len)) {
            out.error = "a chunk runs past the end of the file";
            return out;
        }
        if (file.match(at, "mfst", 4)) {
            if (found) {
                out.error = "the file has two mfst chunks";
                return out;
            }
            found = true;
            chunk_at = at;
            chunk_len = 8ull + len;
            out.version = file.u16(at + 8);
            chunk_header = file.u16(at + 10);
        }
        at += 8ull + len;
    }
    if (!found) {
        out.error = "the file has no mfst chunk";
        return out;
    }
    if (out.version > 2) {
        out.error = "mfst version " + std::to_string(out.version) + " is not one Castlemist reads (0 to 2)";
        return out;
    }
    if (chunk_header < 16 || chunk_header > chunk_len) {
        out.error = "the mfst chunk's header does not read";
        return out;
    }
    const Bytes chunk(data + chunk_at + chunk_header, chunk_len - chunk_header);
    try {
        Reader(chunk, static_cast<size_t>(out.pointer_size), out.version).read(out);
        out.ok = true;
    } catch (const Malformed& m) {
        out = PortalManifest{.error = m.why, .version = out.version, .pointer_size = out.pointer_size};
    }
    return out;
}

std::string content_map_guid_text(const ContentGuid& g) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}", g[3], g[2],
                  g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return buf;
}

bool parse_content_map_guid(const std::string& text, ContentGuid& out) {
    std::string hex;
    for (char c : text) {
        if (c == '{' || c == '}' || c == '-' || c == ' ') continue;
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        hex.push_back(c);
    }
    if (hex.size() != 32) return false;
    uint8_t b[16];
    for (int i = 0; i < 16; ++i) b[i] = static_cast<uint8_t>(std::stoul(hex.substr(static_cast<size_t>(i) * 2, 2), nullptr, 16));
    // Back from the printed order: the first three groups are little-endian.
    static const int kOrder[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; ++i) out[static_cast<size_t>(kOrder[i])] = b[i];
    return true;
}

std::string portal_map_label(const PortalManifest& m, const PortalMap& map) {
    return m.version >= 2 ? content_map_guid_text(map.guid) : "map " + std::to_string(map.map_id);
}

} // namespace castlemist::format
