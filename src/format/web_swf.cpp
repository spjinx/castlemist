/// @file
/// @brief Flash movies (castlemist/format/web_swf.h).

#include "castlemist/format/web_swf.h"

#include "castlemist/format/web_inflate.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <string_view>

namespace castlemist::format::web {

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

constexpr size_t kMaxStrings = 20000;
constexpr size_t kMaxStringBytes = size_t(1) << 20;
constexpr size_t kMaxName = 256;
constexpr size_t kMaxNames = 4096;
constexpr size_t kMaxMetadata = 64 * 1024;
constexpr size_t kMaxTags = 200000;

/// Reads bits most significant first (SWF's RECT).
struct Bits {
    const uint8_t* d;
    size_t n;
    size_t bit = 0;
    bool ok = true;
    uint32_t u(int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i) {
            const size_t byte = bit >> 3;
            if (byte >= n) {
                ok = false;
                return 0;
            }
            v = (v << 1) | ((d[byte] >> (7 - (bit & 7))) & 1);
            ++bit;
        }
        return v;
    }
    int32_t s(int count) {
        const uint32_t v = u(count);
        if (count > 0 && count < 32 && (v >> (count - 1)) & 1) return static_cast<int32_t>(v | (~0u << count));
        return static_cast<int32_t>(v);
    }
};

/// The AVM2 cursor: u30 variable-length integers and bounded reads.
struct Abc {
    const uint8_t* d;
    size_t n;
    size_t at = 0;
    bool ok = true;
    uint32_t u30() {
        uint32_t v = 0;
        for (int i = 0; i < 5; ++i) {
            if (at >= n) {
                ok = false;
                return 0;
            }
            const uint8_t c = d[at++];
            v |= uint32_t(c & 0x7F) << (7 * i);
            if (!(c & 0x80)) return v;
        }
        return v;
    }
    void skip(size_t k) {
        if (k > n - std::min(at, n)) {
            ok = false;
            at = n;
        } else {
            at += k;
        }
    }
    /// A pool count: each entry takes at least @p min_bytes, so a count the rest of
    /// the block cannot hold is refused before anything is reserved for it.
    uint32_t count(size_t min_bytes) {
        const uint32_t c = u30();
        if (!ok) return 0;
        if (c > 1 && uint64_t(c - 1) * min_bytes > n - at) {
            ok = false;
            return 0;
        }
        return c;
    }
};

std::string strip_tags(const std::string& s) {
    std::string out;
    bool tag = false;
    for (char c : s) {
        if (c == '<') tag = true;
        else if (c == '>') tag = false;
        else if (!tag) out.push_back(c);
    }
    const size_t a = out.find_first_not_of(" \t\r\n");
    const size_t b = out.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
}

std::string xml_field(const std::string& xml, const char* name) {
    const std::string open = std::string("<") + name;
    const std::string close = std::string("</") + name + ">";
    const size_t a = xml.find(open);
    if (a == std::string::npos) return {};
    const size_t gt = xml.find('>', a);
    if (gt == std::string::npos || xml[gt - 1] == '/') return {};
    const size_t b = xml.find(close, gt);
    if (b == std::string::npos) return {};
    return strip_tags(xml.substr(gt + 1, b - gt - 1));
}

std::string_view cstr(const uint8_t* d, size_t n, size_t& at) {
    const size_t from = at;
    while (at < n && d[at] != 0) ++at;
    const size_t len = at - from;
    if (at < n) ++at;
    return {reinterpret_cast<const char*>(d + from), len};
}

void keep_name(std::vector<std::string>& names, std::string_view name) {
    if (names.size() < kMaxNames) names.emplace_back(name.substr(0, kMaxName));
}

/// The string and namespace pools of one abcFile (the rest is not needed).
void read_abc(const uint8_t* d, size_t n, SwfMovie& m, std::set<std::string_view>& packages, size_t& string_bytes) {
    Abc a{d, n};
    a.skip(4);   // minor, major
    uint32_t c = a.count(1);
    for (uint32_t i = 1; i < c && a.ok; ++i) a.u30();   // ints
    c = a.count(1);
    for (uint32_t i = 1; i < c && a.ok; ++i) a.u30();   // uints
    c = a.count(8);
    if (a.ok && c > 1) a.skip(size_t(c - 1) * 8);       // doubles
    c = a.count(1);
    std::vector<std::string_view> strings;
    strings.reserve(std::min<size_t>(c, kMaxStrings + 1));
    strings.emplace_back();   // index 0: "*"
    for (uint32_t i = 1; i < c && a.ok; ++i) {
        const uint32_t len = a.u30();
        const size_t from = a.at;
        a.skip(len);
        if (!a.ok) break;
        const std::string_view str(reinterpret_cast<const char*>(d + from), len);
        if (i <= kMaxStrings) strings.push_back(str);
        if (m.abc_strings.size() < kMaxStrings && len <= kMaxStringBytes - string_bytes) {
            m.abc_strings.emplace_back(str);
            string_bytes += len;
        } else {
            m.abc_complete = false;
        }
    }
    c = a.count(2);
    for (uint32_t i = 1; i < c && a.ok; ++i) {
        const uint8_t kind = a.at < n ? d[a.at] : 0;
        a.skip(1);
        const uint32_t name = a.u30();
        // Resolve package namespaces against the retained prefix. Only look up
        // each index once per block, and bound the length of a package name.
        if (!a.ok || (kind != 0x16 && kind != 0x17) || name == 0) continue;
        if (name >= strings.size() || strings[name].size() > kMaxName ||
            (packages.size() == kMaxNames && !strings[name].empty())) {
            m.abc_complete = false;
        } else if (!strings[name].empty()) {
            packages.insert(strings[name]);
            strings[name] = {};
        }
    }
    if (!a.ok) m.abc_complete = false;
}

} // namespace

std::string swf_tag_name(uint16_t code) {
    switch (code) {
        case 0: return "End";
        case 1: return "ShowFrame";
        case 2: return "DefineShape";
        case 4: return "PlaceObject";
        case 5: return "RemoveObject";
        case 6: return "DefineBits";
        case 7: return "DefineButton";
        case 8: return "JPEGTables";
        case 9: return "SetBackgroundColor";
        case 10: return "DefineFont";
        case 11: return "DefineText";
        case 12: return "DoAction";
        case 13: return "DefineFontInfo";
        case 14: return "DefineSound";
        case 15: return "StartSound";
        case 17: return "DefineButtonSound";
        case 18: return "SoundStreamHead";
        case 19: return "SoundStreamBlock";
        case 20: return "DefineBitsLossless";
        case 21: return "DefineBitsJPEG2";
        case 22: return "DefineShape2";
        case 23: return "DefineButtonCxform";
        case 24: return "Protect";
        case 26: return "PlaceObject2";
        case 28: return "RemoveObject2";
        case 32: return "DefineShape3";
        case 33: return "DefineText2";
        case 34: return "DefineButton2";
        case 35: return "DefineBitsJPEG3";
        case 36: return "DefineBitsLossless2";
        case 37: return "DefineEditText";
        case 39: return "DefineSprite";
        case 41: return "ProductInfo";
        case 43: return "FrameLabel";
        case 45: return "SoundStreamHead2";
        case 46: return "DefineMorphShape";
        case 48: return "DefineFont2";
        case 56: return "ExportAssets";
        case 57: return "ImportAssets";
        case 58: return "EnableDebugger";
        case 59: return "DoInitAction";
        case 60: return "DefineVideoStream";
        case 61: return "VideoFrame";
        case 62: return "DefineFontInfo2";
        case 63: return "DebugID";
        case 64: return "EnableDebugger2";
        case 65: return "ScriptLimits";
        case 66: return "SetTabIndex";
        case 69: return "FileAttributes";
        case 70: return "PlaceObject3";
        case 71: return "ImportAssets2";
        case 72: return "DoABC (no header)";
        case 73: return "DefineFontAlignZones";
        case 74: return "CSMTextSettings";
        case 75: return "DefineFont3";
        case 76: return "SymbolClass";
        case 77: return "Metadata";
        case 78: return "DefineScalingGrid";
        case 82: return "DoABC";
        case 83: return "DefineShape4";
        case 84: return "DefineMorphShape2";
        case 86: return "DefineSceneAndFrameLabelData";
        case 87: return "DefineBinaryData";
        case 88: return "DefineFontName";
        case 89: return "StartSound2";
        case 90: return "DefineBitsJPEG4";
        case 91: return "DefineFont4";
        default: return "Tag " + std::to_string(code);
    }
}

bool is_swf(const uint8_t* d, size_t n) {
    return n >= 8 && (d[0] == 'F' || d[0] == 'C' || d[0] == 'Z') && d[1] == 'W' && d[2] == 'S' && d[3] >= 1 && d[3] <= 64;
}

SwfMovie read_swf(const uint8_t* d, size_t n) {
    SwfMovie m;
    if (!is_swf(d, n)) {
        m.error = "not a Flash movie";
        return m;
    }
    m.compression = static_cast<char>(d[0]);
    m.version = d[3];
    m.file_length = le32(d + 4);
    if (n > UINT32_MAX) {
        m.error = "the stored movie is too large";
        return m;
    }
    m.stored_length = static_cast<uint32_t>(n);
    if (m.compression == 'Z') {
        m.error = "LZMA-compressed movie (ZWS): not unpacked here";
        return m;
    }
    if (m.file_length < 8 + 5) {
        m.error = "the header declares a file shorter than a header";
        return m;
    }
    const size_t declared = m.file_length - 8;
    if (declared > kMaxSwfBody) {
        m.error = "the movie declares " + std::to_string(declared) + " bytes unpacked, over the limit";
        return m;
    }
    const uint8_t* p = d + 8;
    std::vector<uint8_t> body;
    const size_t len = m.compression == 'F' ? std::min(declared, n - 8) : declared;
    if (m.compression != 'F') {
        std::string why;
        if (!zlib_inflate(d + 8, n - 8, len, kMaxSwfBody, body, why)) {
            m.error = "the movie does not unpack: " + why;
            return m;
        }
        p = body.data();
    }

    Bits bits{p, len};
    const int nb = static_cast<int>(bits.u(5));
    m.xmin = bits.s(nb);
    m.xmax = bits.s(nb);
    m.ymin = bits.s(nb);
    m.ymax = bits.s(nb);
    size_t at = (bits.bit + 7) >> 3;
    if (!bits.ok || at + 4 > len) {
        m.error = "the header is cut short";
        return m;
    }
    m.frame_rate = p[at + 1] + p[at] / 256.0;
    m.frames = le16(p + at + 2);
    at += 4;
    m.ok = true;

    std::set<std::string_view> packages;
    size_t string_bytes = 0;
    bool shown = false;
    while (at + 2 <= len && m.tags.size() < kMaxTags) {
        const uint16_t head = le16(p + at);
        at += 2;
        SwfTag t;
        t.code = head >> 6;
        uint32_t tl = head & 0x3F;
        if (tl == 0x3F) {
            if (at + 4 > len) break;
            tl = le32(p + at);
            at += 4;
        }
        if (tl > len - at) break;   // runs past the body: keep the tags before it
        t.offset = static_cast<uint32_t>(at + 8);
        t.length = tl;
        m.tags.push_back(t);
        const uint8_t* td = p + at;
        switch (t.code) {
            case 0: m.tags_complete = true; break;
            case 1: shown = true; break;
            case 9:
                if (tl >= 3) {
                    m.has_background = true;
                    m.background = uint32_t(td[0]) << 16 | uint32_t(td[1]) << 8 | td[2];
                }
                break;
            case 69:
                if (tl >= 1) {
                    m.as3 = (td[0] & 0x08) != 0;
                    m.use_network = (td[0] & 0x01) != 0;
                }
                break;
            case 77:
                m.has_metadata = true;
                m.metadata.assign(reinterpret_cast<const char*>(td), std::min<size_t>(tl, kMaxMetadata));
                m.title = xml_field(m.metadata, "dc:title");
                m.description = xml_field(m.metadata, "dc:description");
                break;
            case 43: {
                size_t k = 0;
                keep_name(m.frame_labels, cstr(td, tl, k));
                break;
            }
            case 76:
                if (tl >= 2) {
                    const uint16_t count = le16(td);
                    size_t k = 2;
                    for (uint16_t i = 0; i < count && k + 2 <= tl; ++i) {
                        k += 2;   // the character id
                        keep_name(m.symbol_classes, cstr(td, tl, k));
                    }
                }
                break;
            case 2: case 22: case 32: case 83: case 46: case 84: ++m.shapes; break;
            case 39: ++m.sprites; break;
            case 11: case 33: case 37: ++m.texts; break;
            case 10: case 48: case 75: case 91: ++m.fonts; break;
            case 6: case 21: case 35: case 90: case 20: case 36: ++m.bitmaps; break;
            case 14: case 18: case 45: ++m.sounds; break;
            case 60: ++m.videos; break;
            case 7: case 34: ++m.buttons; break;
            case 4: case 26: case 70:
                ++m.placements;
                if (!shown) ++m.first_frame_placements;
                break;
            case 12: case 59: ++m.as1_actions; break;
            case 82: {
                ++m.abc_blocks;
                size_t k = 4;
                if (tl >= 4) {
                    cstr(td, tl, k);
                    if (k < tl) read_abc(td + k, tl - k, m, packages, string_bytes);
                }
                break;
            }
            case 72:
                ++m.abc_blocks;
                read_abc(td, tl, m, packages, string_bytes);
                break;
            default: break;
        }
        at += tl;
        if (t.code == 0) break;
    }
    m.abc_packages.assign(packages.begin(), packages.end());
    return m;
}

} // namespace castlemist::format::web
