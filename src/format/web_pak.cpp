/// @file
/// @brief Chromium resource packs (castlemist/format/web_pak.h).

#include "castlemist/format/web_pak.h"

#include "castlemist/format/sdk_image.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string_view>

namespace castlemist::format::web {

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

bool starts(const uint8_t* d, size_t n, const char* s) {
    const size_t k = std::strlen(s);
    return n >= k && std::memcmp(d, s, k) == 0;
}

bool text_char(uint32_t c) {
    return (c >= 0x20 && c != 0x7F) || c == '\t' || c == '\n' ||
           c == '\r' || c == '\f' || c == 0x1B;
}

/// Strict UTF-8 with no NUL and no C0 control but tab, LF, FF, CR (and ESC, which
/// some terminal-coloured logs hold). Overlong forms, surrogates and code points past
/// U+10FFFF fail.
bool is_text(const uint8_t* d, size_t n) {
    size_t i = 0;
    while (i < n) {
        const uint8_t c = d[i];
        if (c < 0x80) {
            if (!text_char(c)) return false;
            ++i;
            continue;
        }
        size_t len;
        uint32_t cp;
        if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((d[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d[i + k] & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += len;
    }
    return true;
}

constexpr size_t kTextHead = 64 * 1024;

size_t count(std::string_view s, std::string_view what) {
    size_t c = 0;
    for (size_t at = s.find(what); at != std::string_view::npos; at = s.find(what, at + what.size())) ++c;
    return c;
}

/// The text after a byte-order mark, white space and leading comments (/* */, //, <!-- -->).
std::string_view skip_lead(std::string_view s) {
    if (s.size() >= 3 && static_cast<uint8_t>(s[0]) == 0xEF && static_cast<uint8_t>(s[1]) == 0xBB &&
        static_cast<uint8_t>(s[2]) == 0xBF)
        s.remove_prefix(3);
    for (;;) {
        const size_t ws = s.find_first_not_of(" \t\r\n\f");
        if (ws == std::string_view::npos) return {};
        s.remove_prefix(ws);
        if (s.substr(0, 2) == "/*") {
            const size_t e = s.find("*/", 2);
            if (e == std::string_view::npos) return {};
            s.remove_prefix(e + 2);
        } else if (s.substr(0, 2) == "//") {
            const size_t e = s.find('\n');
            if (e == std::string_view::npos) return {};
            s.remove_prefix(e + 1);
        } else if (s.substr(0, 4) == "<!--") {
            const size_t e = s.find("-->", 4);
            if (e == std::string_view::npos) return {};
            s.remove_prefix(e + 3);
        } else {
            return s;
        }
    }
}

bool icontains(std::string_view s, std::string_view what) {
    if (what.size() > s.size()) return false;
    for (size_t i = 0; i + what.size() <= s.size(); ++i) {
        size_t k = 0;
        while (k < what.size() && std::tolower(static_cast<unsigned char>(s[i + k])) == what[k]) ++k;
        if (k == what.size()) return true;
    }
    return false;
}

/// Chromium modules often embed CSS, and stylesheets start with licence comments.
PakKind chromium_kind(std::string_view head) {
    const std::string_view s = skip_lead(head);
    if (s.empty()) return PakKind::Plain;
    if (s[0] == '{' || s[0] == '[') {
        // A JSON value: an object opens with a quoted key (or a // comment, as
        // Chromium's extension manifests have), an array with a value. An ICU message
        // ("{COUNT, plural, ...}") opens with a bare word and stays text.
        const size_t at = s.find_first_not_of(" \t\r\n", 1);
        const char c = at == std::string_view::npos ? '\0' : s[at];
        const bool json = s[0] == '{' ? (c == '"' || c == '}' || c == '/')
                                      : (c == '"' || c == '{' || c == '[' || c == ']' || c == '-' || (c >= '0' && c <= '9') ||
                                         c == 't' || c == 'f' || c == 'n');
        return json ? PakKind::Json : PakKind::Plain;
    }
    if (s[0] == '<') {
        // An SVG document: the <svg> element before any other markup that is not a
        // declaration (<?xml>, <!DOCTYPE>).
        const std::string_view top = s.substr(0, 2048);
        if (icontains(top, "<svg")) {
            size_t at = 0;
            while (at < top.size() && top[at] == '<' && (top.substr(at, 2) == "<?" || top.substr(at, 2) == "<!")) {
                const size_t e = top.find('>', at);
                if (e == std::string_view::npos) break;
                at = top.find_first_not_of(" \t\r\n", e + 1);
                if (at == std::string_view::npos) break;
            }
            if (at != std::string_view::npos && icontains(top.substr(at, 5), "<svg")) return PakKind::Xml;
        }
        return PakKind::Html;
    }
    // What a module or script opens with (Chromium's own and minified DevTools ones);
    // a style sheet's at-rule.
    for (const char* lead : {"import ", "import*", "import{", "import(", "export ", "'use strict'", "\"use strict\"",
                             "(function", "(()", "!function", "var ", "let ", "const ", "function", "class ", "async "})
        if (s.substr(0, std::strlen(lead)) == lead) return PakKind::JavaScript;
    for (const char* lead : {"@namespace", "@viewport", "@media", "@import", "@charset", "@font-face", "@keyframes", "@supports"})
        if (s.substr(0, std::strlen(lead)) == lead) return PakKind::Css;
    // Script against style sheet: which constructs the text holds. "@import" is CSS,
    // so it does not count for "import ".
    const size_t imports = count(s, "import ");
    const size_t css_imports = count(s, "@import");
    const size_t js = count(s, "function") + count(s, "const ") + count(s, "let ") + count(s, "var ") +
                      (imports - std::min(imports, css_imports)) +
                      count(s, "export ") + count(s, "return") + count(s, "=>") + count(s, "===") + count(s, "!==") +
                      count(s, "this.") + count(s, "window.") + count(s, "document.") + count(s, "use strict") +
                      count(s, "async ") + count(s, "await ");
    const size_t css = count(s, ":root") + count(s, "@media") + css_imports + count(s, "!important") +
                       count(s, "px;") + count(s, "em;") + count(s, "color:") + count(s, "display:") +
                       count(s, "margin:") + count(s, "padding:") + count(s, "margin-") + count(s, "padding-") +
                       count(s, "font-") + count(s, "var(--") + count(s, "@keyframes") + count(s, "{\n  --");
    if (js >= 2 && js > css) return PakKind::JavaScript;
    if (css >= 2 && css >= js) return PakKind::Css;
    if (js >= 1 && css == 0 && (s.find('(') != std::string_view::npos)) return PakKind::JavaScript;
    // One declaration in a rule ("body { margin: 0; }").
    if (css >= 1 && js == 0 && s.find('{') != std::string_view::npos) return PakKind::Css;
    return PakKind::Plain;
}

PakKind text_kind(std::span<const uint8_t> text) {
    if (text.empty()) return PakKind::Plain;
    const auto head = text.first(std::min(text.size(), kTextHead));
    const std::string_view s(reinterpret_cast<const char*>(head.data()), head.size());
    const PakKind kind = chromium_kind(s);
    if (kind != PakKind::Plain) return kind;

    // Keep UI strings such as "Open in new tab" plain. Only accept Markdown
    // headings and inline links from the catalogue's broader prose rules.
    const auto shared = core::classify_text(head);
    if (shared == core::TextKind::Documentation &&
        (s.find("# ") != s.npos || s.find("\n===") != s.npos || s.find("\n---") != s.npos))
        return PakKind::Documentation;
    if (shared == core::TextKind::Html && icontains(s, "</a>") && (icontains(s, "<a ") || icontains(s, "<a>")))
        return PakKind::Html;
    return PakKind::Plain;
}

PakKind utf16_kind(const uint8_t* d, size_t n) {
    if (n & 1) return PakKind::Binary;
    const bool be = n >= 2 && le16(d) == 0xFFFE;
    size_t i = n >= 2 && (be || le16(d) == 0xFEFF) ? 2 : 0;
    if (n > kMaxUnpacked) return PakKind::Binary;
    std::vector<uint8_t> text;
    text.reserve(std::min(n / 2, kTextHead));
    auto code = [&](size_t at) {
        return be ? uint16_t(d[at] << 8 | d[at + 1]) : le16(d + at);
    };
    for (; i < n; i += 2) {
        uint32_t c = code(i);
        if (!text_char(c) || (c >= 0xDC00 && c <= 0xDFFF)) return PakKind::Binary;
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (n - i < 4 || code(i + 2) < 0xDC00 || code(i + 2) > 0xDFFF)
                return PakKind::Binary;
            c = 0x10000 + ((c - 0xD800) << 10) + (code(i + 2) - 0xDC00);
            i += 2;
        }
        // Validate the entire string, but only convert the prefix used above.
        if (text.size() >= kTextHead) continue;
        if (c < 0x80) {
            text.push_back(static_cast<uint8_t>(c));
            continue;
        }
        const int extra = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        const int prefix = extra == 1 ? 0xC0 : extra == 2 ? 0xE0 : 0xF0;
        text.push_back(static_cast<uint8_t>(prefix | (c >> (6 * extra))));
        for (int j = extra - 1; j >= 0; --j)
            text.push_back(static_cast<uint8_t>(0x80 | ((c >> (6 * j)) & 63)));
    }
    return text_kind(text);
}

struct PakTable {
    uint32_t version = 0, encoding = 0;
    size_t count = 0, aliases = 0, entries_at = 0, aliases_at = 0;
};

// IDs are 16-bit and strictly increasing, so even v4 cannot have more than
// 65,536 resources. Validate the bounded tables without allocating or unpacking.
const char* read_table(const uint8_t* d, size_t n, PakTable& t) {
    if (n < 9) return "too short for a resource pack header";
    t.version = le32(d);
    if (t.version == 4) {
        t.count = le32(d + 4);
        t.encoding = d[8];
        t.entries_at = 9;
    } else if (t.version == 5 && n >= 12) {
        t.encoding = d[4];
        t.count = le16(d + 8);
        t.aliases = le16(d + 10);
        t.entries_at = 12;
    } else {
        return "not a supported resource pack header";
    }
    if (t.encoding > 2) return "unknown text encoding";
    if (!t.count || t.count > 65536) return "invalid resource count";
    t.aliases_at = t.entries_at + (t.count + 1) * 6;
    size_t previous_offset = t.aliases_at + t.aliases * 4;
    if (previous_offset > n) return "the resource table runs past the end of the file";
    uint16_t previous_id = 0;
    for (size_t i = 0; i <= t.count; ++i) {
        const uint8_t* e = d + t.entries_at + i * 6;
        const uint16_t id = le16(e);
        const uint32_t offset = le32(e + 2);
        if (offset < previous_offset || offset > n)
            return "a resource offset is out of order or past the end";
        if (i > 0 && i < t.count && id <= previous_id)
            return "resource ids are not ascending";
        previous_id = id;
        previous_offset = offset;
    }
    for (size_t i = 0; i < t.aliases; ++i)
        if (le16(d + t.aliases_at + i * 4 + 2) >= t.count)
            return "an alias points past the resources";
    return nullptr;
}

} // namespace

const char* pak_kind_label(PakKind k) {
    if (pak_kind_is_text(k)) return core::kTextKinds[static_cast<int>(k)];
    switch (k) {
        case PakKind::Avif: return "avif";
        case PakKind::Png: return "png";
        case PakKind::Binary: return "binary";
        case PakKind::Webp: return "webp";
        case PakKind::Font: return "font";
        case PakKind::Jpeg: return "jpeg";
        case PakKind::Gif: return "gif";
        default: return "?";
    }
}

bool pak_kind_is_image(PakKind k) {
    return k == PakKind::Png || k == PakKind::Webp || k == PakKind::Jpeg || k == PakKind::Gif ||
           k == PakKind::Avif;
}

bool pak_kind_is_text(PakKind k) {
    return static_cast<int>(k) >= 0 && static_cast<int>(k) < static_cast<int>(core::TextKind::Count);
}

std::string pak_encoding_label(uint32_t encoding) {
    switch (encoding) {
        case 0: return "binary";
        case 1: return "UTF-8";
        case 2: return "UTF-16";
        default: return "unknown (" + std::to_string(encoding) + ")";
    }
}

PakFile read_pak(const uint8_t* d, size_t n) {
    PakFile p;
    PakTable t;
    const char* error = read_table(d, n, t);
    p.version = t.version;
    p.encoding = t.encoding;
    if (error) {
        p.error = error;
        return p;
    }
    p.entries.reserve(t.count + t.aliases);
    for (size_t i = 0; i < t.count; ++i) {
        const uint8_t* e = d + t.entries_at + i * 6;
        PakEntry r;
        r.id = le16(e);
        r.offset = le32(e + 2);
        r.stored = le32(e + 8) - r.offset;
        p.entries.push_back(std::move(r));
    }
    for (size_t i = 0; i < t.aliases; ++i) {
        const uint8_t* a = d + t.aliases_at + i * 4;
        const uint16_t index = le16(a + 2);
        PakEntry r;
        r.id = le16(a);
        r.alias_of = index;
        r.offset = p.entries[index].offset;
        r.stored = p.entries[index].stored;
        p.entries.push_back(std::move(r));
    }
    p.resources = t.count;
    p.aliases = t.aliases;
    p.ok = true;
    return p;
}

bool is_pak(const uint8_t* d, size_t n) {
    PakTable t;
    return read_table(d, n, t) == nullptr;
}

PakKind sniff_resource(const uint8_t* d, size_t n, std::string* note, uint32_t encoding) {
    auto say = [&](const char* s) {
        if (note) *note = s;
    };
    if (n == 0) {
        say("empty");
        return PakKind::Binary;
    }
    if (starts(d, n, "\x89PNG\r\n\x1a\n")) return PakKind::Png;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return PakKind::Jpeg;
    if (starts(d, n, "GIF87a") || starts(d, n, "GIF89a")) return PakKind::Gif;
    if (n >= 12 && starts(d, n, "RIFF") && std::memcmp(d + 8, "WEBP", 4) == 0) return PakKind::Webp;
    if (starts(d, n, "wOFF") || starts(d, n, "wOF2") || starts(d, n, "OTTO") || starts(d, n, "true") ||
        (n >= 12 && le32(d) == 0x00000100u && d[4] == 0 && d[5] != 0))  // sfnt 1.0, 1..255 tables (big-endian)
        return PakKind::Font;
    if (img::is_avif(d, n)) return PakKind::Avif;
    if (starts(d, n, "fLaC")) {
        say("FLAC audio");
        return PakKind::Binary;
    }
    if (starts(d, n, "OggS")) {
        say("Ogg audio");
        return PakKind::Binary;
    }
    if (starts(d, n, "ID3")) {
        say("MP3 audio");
        return PakKind::Binary;
    }
    if (encoding == 2) return utf16_kind(d, n);
    if (n > kMaxUnpacked || !is_text(d, n)) return PakKind::Binary;
    return text_kind({d, n});
}

void classify_pak(PakFile& pak, const uint8_t* d, size_t n, size_t limit, size_t budget,
                  const std::function<bool()>& cancelled) {
    size_t spent = 0;
    for (PakEntry& e : pak.entries) {
        if (cancelled && cancelled()) return;
        if (e.alias_of >= 0) continue;
        if (uint64_t(e.offset) + e.stored > n) {
            e.note = "runs past the end of the file";
            e.classified = true;
            continue;
        }
        const uint8_t* p = d + e.offset;
        e.packing = packing_of(p, e.stored);
        e.size = e.packing == Packing::None ? e.stored : declared_size(p, e.stored);
        // Charge both the input and the advertised output even if decoding fails.
        const uint64_t work = uint64_t(e.stored) + e.size;
        if (e.packing == Packing::None) {
            e.kind = sniff_resource(p, e.stored, &e.note, pak.encoding);
        } else if (e.size > limit || work > budget - spent) {
            e.kind = PakKind::Binary;
            e.note = std::string(packing_label(e.packing)) + "-packed, too large to unpack here";
        } else {
            spent += static_cast<size_t>(work);
            Unpacked u = unpack(p, e.stored, limit);
            if (u.ok) {
                e.kind = sniff_resource(u.bytes.data(), u.bytes.size(), &e.note, pak.encoding);
            } else {
                e.kind = PakKind::Binary;
                e.note = u.why;
            }
        }
        e.classified = true;
    }
    for (PakEntry& e : pak.entries) {
        if (cancelled && cancelled()) return;
        if (e.alias_of < 0) continue;
        const PakEntry& t = pak.entries[static_cast<size_t>(e.alias_of)];
        e.packing = t.packing;
        e.size = t.size;
        e.kind = t.kind;
        e.note = t.note;
        e.classified = t.classified;
    }
}

Unpacked pak_resource(const PakFile& pak, const uint8_t* d, size_t n, size_t index, size_t limit) {
    Unpacked u;
    if (index >= pak.entries.size()) {
        u.why = "no such resource";
        return u;
    }
    const PakEntry* e = &pak.entries[index];
    if (e->alias_of >= 0) e = &pak.entries[static_cast<size_t>(e->alias_of)];
    if (uint64_t(e->offset) + e->stored > n) {
        u.why = "the resource runs past the end of the file";
        return u;
    }
    return unpack(d + e->offset, e->stored, limit);
}

} // namespace castlemist::format::web
