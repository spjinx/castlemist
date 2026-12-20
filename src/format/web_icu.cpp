/// @file
/// @brief ICU common data and resource bundles (castlemist/format/web_icu.h).

#include "castlemist/format/web_icu.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace castlemist::format::web {

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

constexpr uint32_t kMaxEntries = 1u << 20;
constexpr size_t kMaxNodes = 400000;
constexpr int kMaxDepth = 48;
constexpr size_t kMaxStringUnits = 1u << 20;

// Resource types (uresdata.h).
enum : uint32_t {
    kString = 0,
    kBinary = 1,
    kTable = 2,
    kAlias = 3,
    kTable32 = 4,
    kTable16 = 5,
    kStringV2 = 6,
    kInt = 7,
    kArray = 8,
    kArray16 = 9,
    kIntVector = 14,
};

/// One bundle's resource data, the bounds of each area checked once.
struct Bundle {
    const uint8_t* root = nullptr;   ///< the resource words (after the data header)
    size_t bytes = 0;                ///< their length (a multiple of 4 kept)
    size_t keys_from = 0, keys_to = 0;   ///< the keys area, bytes from root
    const uint8_t* units = nullptr;  ///< the 16-bit units
    size_t unit_count = 0;
    uint32_t pool_limit = 0;         ///< string offsets below it are the pool's
    uint32_t pool_limit16 = 0;       ///< 16-bit string offsets below it are the pool's
    bool uses_pool = false;
    bool is_pool = false;
    uint32_t root_res = 0;

    uint32_t word(size_t i) const { return le32(root + i * 4); }
    size_t words() const { return bytes / 4; }
    uint16_t unit(size_t i) const { return le16(units + i * 2); }
};

bool open_bundle(const uint8_t* item, size_t n, Bundle& b, std::string& why) {
    const IcuHeader h = read_icu_header(item, n);
    if (!h.ok || h.big_endian) {
        why = h.ok ? "big-endian data is not read" : "the item has no ICU data header";
        return false;
    }
    if (h.data_format != "ResB") {
        why = "not a resource bundle (" + h.data_format + ")";
        return false;
    }
    if (h.format_version[0] < 2 || h.format_version[0] > 3) {
        why = "resource bundle format " + std::to_string(h.format_version[0]) + " is not decoded";
        return false;
    }
    b.root = item + h.header_size;
    b.bytes = ((n - h.header_size) / 4) * 4;
    if (b.words() < 2) {
        why = "the bundle is empty";
        return false;
    }
    b.root_res = b.word(0);
    const uint32_t index_length = b.word(1) & 0xFF;
    if (index_length < 5 || 1 + index_length > b.words()) {
        why = "the bundle's index table is damaged";
        return false;
    }
    auto idx = [&](uint32_t i) { return i < index_length ? b.word(1 + i) : 0u; };
    const uint32_t keys_top = idx(1);
    if (keys_top < 1 + index_length || keys_top > b.words()) {
        why = "the bundle's keys area is out of range";
        return false;
    }
    b.keys_from = (1 + index_length) * 4;
    b.keys_to = size_t(keys_top) * 4;
    if (index_length > 6) {
        const uint32_t top16 = idx(6);
        if (top16 < keys_top || top16 > b.words()) {
            why = "the bundle's 16-bit area is out of range";
            return false;
        }
        b.units = b.root + b.keys_to;
        b.unit_count = size_t(top16 - keys_top) * 2;
    }
    b.pool_limit = idx(0) >> 8;
    if (index_length > 5) {
        const uint32_t att = idx(5);
        b.is_pool = (att & 2) != 0;
        b.uses_pool = (att & 4) != 0;
        b.pool_limit |= (att & 0xF000) << 12;
        b.pool_limit16 = att >> 16;
    }
    return true;
}

struct Writer {
    const Bundle& b;
    const Bundle* pool;   ///< null when the bundle uses none (or it is missing)
    size_t max_bytes;
    std::string out;
    size_t nodes = 0;
    bool truncated = false;

    bool full() {
        if (out.size() >= max_bytes || nodes >= kMaxNodes) truncated = true;
        return truncated;
    }

    void append(std::string_view text) {
        if (text.size() > max_bytes - out.size()) {
            truncated = true;
            return;
        }
        out += text;
    }

    void indent(int depth) {
        const size_t spaces = size_t(depth) * 2;
        if (spaces > max_bytes - out.size()) truncated = true;
        else out.append(spaces, ' ');
    }

    /// A NUL-terminated key at @p off in @p area's keys, bounded by the area.
    /// Key offsets outside the keys area: a sign they are read wrongly. Counted, shown
    /// as "?". (A key need not start after a NUL: genrb stores a key that ends another
    /// key as that key's tail, "one" inside "zone".)
    mutable size_t odd_keys = 0;

    std::string key_in(const Bundle& area, size_t off) const {
        if (off < area.keys_from || off >= area.keys_to) {
            ++odd_keys;
            return "?";
        }
        std::string s;
        for (size_t i = off; i < area.keys_to && area.root[i] != 0 && s.size() < 256; ++i)
            s.push_back(static_cast<char>(area.root[i]));
        return s;
    }
    std::string key16(uint32_t k) const {
        // ICU's RES_GET_KEY16: the local key limit is zero when there are no
        // local keys, otherwise it is KEYS_TOP in bytes from the root.
        const size_t local_limit = b.keys_to > b.keys_from ? b.keys_to : 0;
        if (k < local_limit || !pool) return key_in(b, k);
        return key_in(*pool, pool->keys_from + k - local_limit);
    }
    std::string key32(int32_t k) const {
        if (k >= 0) return key_in(b, static_cast<size_t>(k));
        if (!pool) return "?";
        return key_in(*pool, pool->keys_from + (static_cast<uint32_t>(k) & 0x7FFFFFFFu));
    }

    static void put_unit(std::string& s, uint32_t cp) {
        if (cp == '"' || cp == '\\') {
            s.push_back('\\');
            s.push_back(static_cast<char>(cp));
        } else if (cp == '\n') {
            s += "\\n";
        } else if (cp < 0x20) {
            char e[8];
            std::snprintf(e, sizeof e, "\\x%02X", cp);
            s += e;
        } else if (cp < 0x80) {
            s.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    /// UTF-16 code units @p get(0..len) as a quoted UTF-8 string.
    template <class Get>
    std::string quote(size_t len, Get get) {
        std::string s = "\"";
        const size_t remaining = max_bytes - out.size();
        for (size_t i = 0; i < len; ++i) {
            if (s.size() >= remaining || i == kMaxStringUnits) {
                truncated = true;
                break;
            }
            uint32_t c = get(i);
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len) {
                const uint32_t lo = get(i + 1);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    ++i;
                }
            }
            put_unit(s, c);
        }
        s.push_back('"');
        return s;
    }

    /// A string in 16-bit units (the "v2" form) at unit @p at of @p area.
    std::string v2_string(const Bundle& area, size_t at) {
        if (at >= area.unit_count) return "<bad string>";
        const uint32_t first = area.unit(at);
        size_t from = at, len = 0;
        if ((first & 0xFC00) != 0xDC00) {
            const size_t scan = std::min({area.unit_count - from, kMaxStringUnits + 1,
                                          max_bytes - out.size()});
            while (len < scan && area.unit(from + len) != 0) ++len;
            if (len == scan && from + len < area.unit_count && area.unit(from + len) != 0)
                truncated = true;
        } else if (first < 0xDFEF) {
            len = first & 0x3FF;
            from = at + 1;
        } else if (first < 0xDFFF) {
            if (at + 1 >= area.unit_count) return "<bad string>";
            len = (size_t(first - 0xDFEF) << 16) | area.unit(at + 1);
            from = at + 2;
        } else {
            if (at + 2 >= area.unit_count) return "<bad string>";
            len = (size_t(area.unit(at + 1)) << 16) | area.unit(at + 2);
            from = at + 3;
        }
        if (len > area.unit_count - from) return "<bad string>";
        return quote(len, [&](size_t i) { return uint32_t(area.unit(from + i)); });
    }

    std::string string_v2(uint32_t off) {
        if (off < b.pool_limit) return pool ? v2_string(*pool, off) : "<string in the missing pool bundle>";
        return v2_string(b, off - b.pool_limit);
    }

    uint32_t from16(uint32_t r16) const {
        const uint32_t off = r16 < b.pool_limit16 ? r16 : r16 - b.pool_limit16 + b.pool_limit;
        return (kStringV2 << 28) | off;
    }

    /// A 32-bit-unit string (or alias path) at word @p off.
    std::string string32(uint32_t off) {
        if (off == 0) return "\"\"";
        if (size_t(off) + 1 > b.words()) return "<bad string>";
        const uint32_t len = b.word(off);
        const size_t from = (size_t(off) + 1) * 4;
        if (len > kMaxStringUnits || from + size_t(len) * 2 > b.bytes) return "<bad string>";
        return quote(len, [&](size_t i) { return uint32_t(le16(b.root + from + i * 2)); });
    }

    void line(int depth, const std::string& key, const std::string& value) {
        indent(depth);
        if (!key.empty()) {
            append(key);
            if (!value.empty()) append(": ");
        }
        append(value);
        append("\n");
    }

    void write(uint32_t res, const std::string& key, int depth) {
        if (full()) return;
        ++nodes;
        if (depth > kMaxDepth) {
            line(depth, key, "<nested too deep>");
            truncated = true;
            return;
        }
        const uint32_t type = res >> 28;
        const uint32_t off = res & 0x0FFFFFFFu;
        switch (type) {
            case kString: line(depth, key, string32(off)); return;
            case kAlias: line(depth, key, "-> " + string32(off)); return;
            case kStringV2: line(depth, key, string_v2(off)); return;
            case kInt: {
                const int32_t v = static_cast<int32_t>(res << 4) >> 4;
                line(depth, key, std::to_string(v));
                return;
            }
            case kBinary: {
                if (off == 0 || size_t(off) + 1 > b.words()) {
                    line(depth, key, "<binary, 0 bytes>");
                    return;
                }
                const uint32_t len = b.word(off);
                std::string v = "<binary, " + std::to_string(len) + " bytes";
                const size_t from = (size_t(off) + 1) * 4;
                if (from + len <= b.bytes) {
                    v += ":";
                    for (uint32_t i = 0; i < len && i < 32; ++i) {
                        char h[4];
                        std::snprintf(h, sizeof h, " %02X", b.root[from + i]);
                        v += h;
                    }
                    if (len > 32) v += " ...";
                }
                line(depth, key, v + ">");
                return;
            }
            case kIntVector: {
                if (off == 0 || size_t(off) + 1 > b.words()) {
                    line(depth, key, "<int vector, 0 values>");
                    return;
                }
                const uint32_t count = b.word(off);
                std::string v = "<int vector, " + std::to_string(count) + " values";
                if (size_t(off) + 1 + count <= b.words()) {
                    v += ":";
                    for (uint32_t i = 0; i < count && i < 24; ++i) v += " " + std::to_string(static_cast<int32_t>(b.word(off + 1 + i)));
                    if (count > 24) v += " ...";
                }
                line(depth, key, v + ">");
                return;
            }
            case kTable: case kTable32: case kTable16: write_table(type, off, key, depth); return;
            case kArray: case kArray16: write_array(type, off, key, depth); return;
            default:
                line(depth, key, "<resource type " + std::to_string(type) + ">");
                return;
        }
    }

    void open(int depth, const std::string& key, char bracket, size_t count) {
        indent(depth);
        if (!key.empty()) append(key + " ");
        append(std::string(1, bracket) + "   // " + std::to_string(count) +
               (bracket == '{' ? (count == 1 ? " entry" : " entries") :
                                 (count == 1 ? " item" : " items")) + "\n");
    }
    void close(int depth, char bracket) {
        indent(depth);
        append(std::string(1, bracket) + "\n");
    }

    template<class Child>
    void write_children(int depth, const std::string& key, char bracket, size_t count, Child child) {
        open(depth, key, bracket, count);
        for (size_t i = 0; i < count && !full(); ++i) child(i);
        close(depth, bracket == '{' ? '}' : ']');
    }

    void write_table(uint32_t type, uint32_t off, const std::string& key, int depth) {
        if (type == kTable16) {
            if (off >= b.unit_count) return line(depth, key, "<bad table>");
            const size_t count = b.unit(off);
            if (off + 1 + 2 * count > b.unit_count) return line(depth, key, "<bad table>");
            return write_children(depth, key, '{', count, [&](size_t i) {
                write(from16(b.unit(off + 1 + count + i)), key16(b.unit(off + 1 + i)), depth + 1);
            });
        }
        if (!off) {
            open(depth, key, '{', 0);
            return close(depth, '}');
        }
        if (type == kTable) {
            const size_t at = size_t(off) * 4;
            if (at + 2 > b.bytes) return line(depth, key, "<bad table>");
            const size_t count = le16(b.root + at);
            const size_t items_at = at + ((2 + count * 2 + 3) & ~size_t(3));
            if (items_at + count * 4 > b.bytes) return line(depth, key, "<bad table>");
            return write_children(depth, key, '{', count, [&](size_t i) {
                write(le32(b.root + items_at + i * 4), key16(le16(b.root + at + 2 + i * 2)), depth + 1);
            });
        }
        if (off >= b.words()) return line(depth, key, "<bad table>");
        const size_t count = b.word(off);
        if (count > (b.words() - off - 1) / 2) return line(depth, key, "<bad table>");
        write_children(depth, key, '{', count, [&](size_t i) {
            write(b.word(off + 1 + count + i), key32(static_cast<int32_t>(b.word(off + 1 + i))), depth + 1);
        });
    }

    void write_array(uint32_t type, uint32_t off, const std::string& key, int depth) {
        const bool narrow = type == kArray16;
        const size_t units = narrow ? b.unit_count : b.words();
        if ((narrow || off) && off >= units) return line(depth, key, "<bad array>");
        const size_t count = narrow ? b.unit(off) : off ? b.word(off) : 0;
        if (count && count > units - off - 1) return line(depth, key, "<bad array>");
        write_children(depth, key, '[', count, [&](size_t i) {
            const uint32_t value = narrow ? from16(b.unit(off + 1 + i)) : b.word(off + 1 + i);
            write(value, "[" + std::to_string(i) + "]", depth + 1);
        });
    }
};

} // namespace

std::string icu_version_label(const std::array<uint8_t, 4>& v) {
    return std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]) + "." + std::to_string(v[3]);
}

IcuHeader read_icu_header(const uint8_t* d, size_t n) {
    IcuHeader h;
    if (n < 4 + 20 || d[2] != 0xDA || d[3] != 0x27) return h;
    h.header_size = le16(d);
    const uint16_t info = le16(d + 4);
    if (h.header_size < 4 + 20 || h.header_size > n || info < 20 || 4u + info > h.header_size) return h;
    h.big_endian = d[8] != 0;
    h.data_format.assign(reinterpret_cast<const char*>(d + 12), 4);
    std::memcpy(h.format_version.data(), d + 16, 4);
    std::memcpy(h.data_version.data(), d + 20, 4);
    for (size_t i = 4 + info; i < h.header_size && d[i] != 0; ++i) h.copyright.push_back(static_cast<char>(d[i]));
    const size_t a = h.copyright.find_first_not_of(' ');
    const size_t b = h.copyright.find_last_not_of(' ');
    h.copyright = a == std::string::npos ? std::string() : h.copyright.substr(a, b - a + 1);
    h.ok = true;
    return h;
}

bool is_icu_common(const uint8_t* d, size_t n) {
    const IcuHeader h = read_icu_header(d, n);
    return h.ok && h.data_format == "CmnD";
}

IcuData read_icu_common(const uint8_t* d, size_t n) {
    IcuData icu;
    icu.header = read_icu_header(d, n);
    if (!icu.header.ok || icu.header.data_format != "CmnD") {
        icu.error = "not an ICU common data file";
        return icu;
    }
    if (icu.header.big_endian) {
        icu.error = "big-endian ICU data is not read";
        return icu;
    }
    const size_t toc = icu.header.header_size;
    if (toc + 4 > n) {
        icu.error = "the table of contents is missing";
        return icu;
    }
    const uint32_t count = le32(d + toc);
    if (count > kMaxEntries || toc + 4 + uint64_t(count) * 8 > n) {
        icu.error = "the table of contents runs past the end of the file";
        return icu;
    }
    std::vector<uint32_t> starts;
    starts.reserve(count);
    icu.entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t name_at = toc + uint64_t(le32(d + toc + 4 + i * 8));
        const uint64_t data_at = toc + uint64_t(le32(d + toc + 8 + i * 8));
        if (name_at >= n || data_at > n) {
            icu.error = "entry " + std::to_string(i) + " points past the end of the file";
            icu.entries.clear();
            return icu;
        }
        std::string full;
        for (size_t k = static_cast<size_t>(name_at); k < n && d[k] != 0 && full.size() < 512; ++k) full.push_back(static_cast<char>(d[k]));
        IcuEntry e;
        const size_t slash = full.find('/');
        if (icu.package.empty() && slash != std::string::npos) icu.package = full.substr(0, slash);
        e.name = slash == std::string::npos ? full : full.substr(slash + 1);
        const size_t sub = e.name.find('/');
        if (sub != std::string::npos) e.tree = e.name.substr(0, sub);
        e.offset = static_cast<uint32_t>(data_at);
        icu.entries.push_back(std::move(e));
        starts.push_back(static_cast<uint32_t>(data_at));
    }
    // An item runs to the next item's start (in file order), the last one to the end.
    std::sort(starts.begin(), starts.end());
    for (IcuEntry& e : icu.entries) {
        const auto next = std::upper_bound(starts.begin(), starts.end(), e.offset);
        e.size = static_cast<uint32_t>((next == starts.end() ? n : *next) - e.offset);
    }
    icu.ok = true;
    return icu;
}

std::string icu_item_kind(const std::string& name) {
    const size_t dot = name.rfind('.');
    const std::string ext = dot == std::string::npos ? std::string() : name.substr(dot + 1);
    if (ext == "res") return "resource bundle";
    if (ext == "brk") return "break iterator rules";
    if (ext == "dict") return "break iterator dictionary";
    if (ext == "cnv") return "character set converter";
    if (ext == "nrm") return "normalization data";
    if (ext == "icu") return "ICU data";
    if (ext == "cfu") return "confusables (spoof checker) data";
    if (ext == "spp") return "string preparation profile";
    return "";
}

IcuText icu_bundle_text(const IcuData& icu, const uint8_t* d, size_t n, size_t index, size_t max_bytes) {
    IcuText t;
    if (!icu.ok || index >= icu.entries.size()) {
        t.error = "no such entry";
        return t;
    }
    const IcuEntry& e = icu.entries[index];
    if (uint64_t(e.offset) + e.size > n) {
        t.error = "the entry runs past the end of the file";
        return t;
    }
    Bundle b;
    if (!open_bundle(d + e.offset, e.size, b, t.error)) return t;
    Bundle pool_bundle;
    const Bundle* pool = nullptr;
    t.uses_pool = b.uses_pool;
    t.has_local_keys = b.keys_to > b.keys_from;
    if (b.uses_pool) {
        const std::string want = e.tree.empty() ? "pool.res" : e.tree + "/pool.res";
        for (const IcuEntry& p : icu.entries) {
            if (p.name != want) continue;
            std::string why;
            if (uint64_t(p.offset) + p.size <= n && open_bundle(d + p.offset, p.size, pool_bundle, why) && pool_bundle.is_pool)
                pool = &pool_bundle;
            break;
        }
        if (!pool) {
            t.error = "the bundle shares its strings with " + want + ", which did not read";
            return t;
        }
    }
    Writer w{b, pool, max_bytes};
    w.write(b.root_res, e.name.substr(e.name.rfind('/') == std::string::npos ? 0 : e.name.rfind('/') + 1), 0);
    t.text = std::move(w.out);
    t.odd_keys = w.odd_keys;
    t.nodes = w.nodes;
    t.truncated = w.truncated;
    t.ok = true;
    return t;
}

} // namespace castlemist::format::web
