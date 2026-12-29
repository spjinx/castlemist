/// @file
/// @brief The archive's font files (castlemist/format/font_files.h).

#include "castlemist/format/font_files.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace castlemist::format::font {

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// The ranges, by slot. None is stored in a file: each was read off the glyphs and
// checked against the glyph count, which is the same in every file a slot names
// (docs/research/gw2-fonts.md).
const AfntRange kRanges[kAfntSlots] = {
    {0x0021, 0x007E, "Basic Latin"},
    {0x00A1, 0x00FE, "Latin-1 Supplement"},
    {0x0100, 0x017F, "Latin Extended-A"},
    {0x0391, 0x045F, "Greek and Cyrillic"},
    {0x2010, 0x266A, "Punctuation and Symbols"},
    {0x3000, 0x301F, "CJK Symbols and Punctuation"},
    {0x3041, 0x30FF, "Hiragana and Katakana"},
    {0x3105, 0x3129, "Bopomofo"},
    {0x3131, 0x318E, "Hangul Compatibility Jamo"},
    {0xAC00, 0xD7A3, "Hangul Syllables"},
    {0x4E00, 0x9FA5, "CJK Unified Ideographs"},
    {0xF900, 0xFA6A, "CJK Compatibility Ideographs"},
    {0xFF01, 0xFFE6, "Halfwidth and Fullwidth Forms"},
};
const AfntRange kNoRange{};

constexpr size_t kFontSize = 68;
constexpr uint32_t kMaxFonts = 4096;

void append_utf8(std::string& s, uint32_t c) {
    if (c < 0x80) {
        s.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        s.push_back(static_cast<char>(0xC0 | c >> 6));
        s.push_back(static_cast<char>(0x80 | (c & 63)));
    } else if (c < 0x10000) {
        s.push_back(static_cast<char>(0xE0 | c >> 12));
        s.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
        s.push_back(static_cast<char>(0x80 | (c & 63)));
    } else {
        s.push_back(static_cast<char>(0xF0 | c >> 18));
        s.push_back(static_cast<char>(0x80 | ((c >> 12) & 63)));
        s.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
        s.push_back(static_cast<char>(0x80 | (c & 63)));
    }
}

constexpr size_t kMaxNameChars = 600;

/// UTF-16 text as UTF-8: control characters dropped, lone surrogates replaced, at most
/// kMaxNameChars characters, spaces trimmed.
std::string utf16_text(const uint8_t* p, size_t bytes, bool big_endian) {
    std::string s;
    size_t chars = 0;
    for (size_t i = 0; i + 1 < bytes && chars < kMaxNameChars; i += 2) {
        uint32_t c = big_endian ? be16(p + i) : le16(p + i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < bytes) {
            const uint32_t lo = big_endian ? be16(p + i + 2) : le16(p + i + 2);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 0x20 || c == 0x7F) continue;
        append_utf8(s, c);
        ++chars;
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    size_t lead = 0;
    while (lead < s.size() && s[lead] == ' ') ++lead;
    return s.substr(lead);
}

/// Mac Roman or Latin text: ASCII kept, the rest shown as '?'.
std::string byte_text(const uint8_t* p, size_t bytes) {
    std::string s;
    for (size_t i = 0; i < bytes && s.size() < kMaxNameChars; ++i) {
        if (p[i] < 0x20 || p[i] == 0x7F) continue;
        s.push_back(p[i] < 0x80 ? static_cast<char>(p[i]) : '?');
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

/// A run's length: the pixel already named, plus the count bytes (255 goes on).
/// False at the end of the file (@p cut set) or past @p limit pixels.
bool run_length(const uint8_t* d, size_t n, size_t& at, size_t limit, size_t& out, bool* cut = nullptr) {
    size_t k = 1;
    if (cut) *cut = false;
    for (;;) {
        if (at >= n) {
            if (cut) *cut = true;
            return false;
        }
        const uint8_t c = d[at++];
        k += c;
        if (k > limit) return false;
        if (c != 255) break;
    }
    out = k;
    return true;
}

} // namespace

// ------------------------------------------------------------------- AFNT --

const AfntRange& afnt_range(int slot) { return slot >= 0 && slot < kAfntSlots ? kRanges[slot] : kNoRange; }

size_t afnt_range_size(int slot) {
    if (slot < 0 || slot >= kAfntSlots) return 0;
    return kRanges[slot].last - kRanges[slot].first + 1;
}

int afnt_slot_of_char(uint32_t c) {
    for (int s = 0; s < kAfntSlots; ++s)
        if (c >= kRanges[s].first && c <= kRanges[s].last) return s;
    return -1;
}

std::vector<int> afnt_slots_of_count(size_t glyphs) {
    std::vector<int> out;
    for (int s = 0; s < kAfntSlots; ++s)
        if (afnt_range_size(s) == glyphs) out.push_back(s);
    return out;
}

std::string afnt_range_label(int slot) {
    if (slot < 0 || slot >= kAfntSlots) return {};
    char b[40];
    std::snprintf(b, sizeof b, "U+%04X-U+%04X", kRanges[slot].first, kRanges[slot].last);
    return b;
}

bool is_afnt(const uint8_t* d, size_t n) { return d && n >= 12 && d[0] == 'P' && d[1] == 'F' && std::memcmp(d + 8, "AFNT", 4) == 0; }

AfntTable read_afnt(const uint8_t* d, size_t n) {
    AfntTable t;
    if (!is_afnt(d, n)) {
        t.error = "This is not a bitmap font table (no AFNT packfile header).";
        return t;
    }
    if (le16(d + 2) & 4) {
        t.error = "This font table uses 64-bit offsets, which Castlemist has not seen and does not read.";
        return t;
    }
    // The chunks: fourcc, u32 size of what follows it, u16 version, u16 header size,
    // u32 offset table. The data starts 16 bytes in.
    size_t at = le16(d + 6);
    for (;;) {
        if (at < 12 || at + 16 > n) {
            t.error = "The file ends before its AFNT chunk.";
            return t;
        }
        const uint32_t size = le32(d + at + 4);
        if (size < 8 || size > n - at - 8) {
            t.error = "The file is cut off: a chunk says it is longer than the file.";
            return t;
        }
        if (std::memcmp(d + at, "AFNT", 4) == 0) break;
        at += 8 + size_t(size);
    }
    const uint16_t version = le16(d + at + 8);
    if (version != 0) {
        t.error = "This font table is version " + std::to_string(version) + "; Castlemist reads version 0.";
        return t;
    }
    const size_t begin = at + 16, end = at + 8 + le32(d + at + 4);
    if (end - begin < 8) {
        t.error = "The font table is cut off before its font count.";
        return t;
    }
    const uint32_t count = le32(d + begin);
    const uint32_t ptr = le32(d + begin + 4);
    if (count > kMaxFonts) {
        t.error = "The font table says it holds " + std::to_string(count) + " fonts, more than any real one.";
        return t;
    }
    if (count == 0) {
        t.ok = true;
        return t;
    }
    // An offset is from its own position.
    const size_t fonts = begin + 4 + size_t(ptr);
    if (ptr == 0 || fonts > end || (end - fonts) / kFontSize < count) {
        t.error = "The font table is cut off: its " + std::to_string(count) + " fonts do not fit in the file.";
        return t;
    }
    t.fonts.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* f = d + fonts + size_t(i) * kFontSize;
        AfntFont& o = t.fonts[i];
        o.group = f[0];
        o.size_class = f[1];
        std::memcpy(o.key.data(), f + 2, 12);
        o.width = f[14];
        o.height = f[15];
        for (int s = 0; s < kAfntSlots; ++s) {
            const size_t field = fonts + size_t(i) * kFontSize + 16 + size_t(s) * 4;
            const uint32_t off = le32(d + field);
            if (off == 0) continue;
            const size_t ref = field + size_t(off);
            if (off > end || ref + 6 > end) {
                t.fonts.clear();
                t.error = "The font table is damaged: font " + std::to_string(i) + " points outside the file.";
                return t;
            }
            // A file reference: two 16-bit halves, each 0x100 or more, then 0.
            const uint32_t lo = le16(d + ref), hi = le16(d + ref + 2);
            if (lo < 0x100 || hi < 0x100 || le16(d + ref + 4) != 0) {
                t.fonts.clear();
                t.error = "The font table is damaged: font " + std::to_string(i) + " has a file reference that does not read.";
                return t;
            }
            o.files[static_cast<size_t>(s)] = 0xFF00u * (hi - 0x100) + (lo - 0xFF);
        }
    }
    t.ok = true;
    return t;
}

AfntUse afnt_use_of(const AfntTable& t, uint32_t file_id) {
    AfntUse u;
    if (file_id == 0) return u;
    for (size_t i = 0; i < t.fonts.size(); ++i) {
        bool used = false;
        for (int s = 0; s < kAfntSlots; ++s) {
            if (t.fonts[i].files[static_cast<size_t>(s)] != file_id) continue;
            used = true;
            if (std::find(u.slots.begin(), u.slots.end(), s) == u.slots.end()) u.slots.push_back(s);
        }
        if (used) u.fonts.push_back(static_cast<int>(i));
    }
    std::sort(u.slots.begin(), u.slots.end());
    if (u.slots.size() == 1) u.slot = u.slots[0];
    return u;
}

// ----------------------------------------------------------------- glyphs --

GlyphFile read_glyph_file(const uint8_t* d, size_t n, size_t max_glyphs) {
    GlyphFile f;
    if (!d || n == 0) {
        f.error = "The file is empty.";
        return f;
    }
    if (n > UINT32_MAX) {
        f.error = "The file is too large to be a glyph file.";
        return f;
    }
    size_t at = 0;
    auto fail = [&](const std::string& why) {
        f.error = why;
        return f;
    };
    while (at < n) {
        const size_t index = f.glyphs.size();
        const std::string which = "glyph " + std::to_string(index);
        if (index >= max_glyphs) return fail("The file holds more than " + std::to_string(max_glyphs) + " glyphs; it is not read further.");
        if (n - at < 4) return fail("The file is cut off inside the header of " + which + ".");
        Glyph g;
        g.offset = static_cast<uint32_t>(at);
        g.top = d[at];
        g.width = uint16_t(d[at + 1] + 1);
        g.height = uint16_t(d[at + 2] + 1);
        g.mode = d[at + 3];
        at += 4;
        const size_t need = size_t(g.width) * g.height;
        size_t got = 0;
        bool any = false, cut = false;
        if (g.mode == 1) {
            while (got < need) {
                if (at >= n) return fail("The file is cut off inside " + which + ".");
                const uint8_t b = d[at++];
                size_t k = 1;
                if (b == 0 || b == 255) {
                    if (!run_length(d, n, at, need - got, k, &cut))
                        return fail(cut ? "The file is cut off inside " + which + "." : "The runs of " + which + " do not fit its size.");
                }
                any |= b != 0;
                got += k;
            }
            ++f.grey;
        } else if (g.mode == 0 || g.mode == 255) {
            bool on = g.mode == 255;
            while (got < need) {
                size_t k = 0;
                if (!run_length(d, n, at, need - got, k, &cut))
                    return fail(cut ? "The file is cut off inside " + which + "." : "The runs of " + which + " do not fit its size.");
                any |= on;
                on = !on;
                got += k;
            }
        } else {
            char b[8];
            std::snprintf(b, sizeof b, "0x%02X", g.mode);
            return fail("This is not a glyph file Castlemist reads: " + which + " has the unknown packing " + b + ".");
        }
        g.blank = !any;
        f.blank += g.blank;
        g.size = static_cast<uint32_t>(at - g.offset);
        f.cell_width = std::max<int>(f.cell_width, g.width);
        f.cell_height = std::max<int>(f.cell_height, g.top + g.height);
        f.glyphs.push_back(g);
    }
    f.ok = true;
    return f;
}

bool decode_glyph(const uint8_t* d, size_t n, const Glyph& g, uint8_t* out, size_t out_size) {
    const size_t need = size_t(g.width) * g.height;
    if (!d || !out || need == 0 || out_size < need) return false;
    if (g.offset > n || n - g.offset < 4 || g.size < 4 || g.size > n - g.offset) return false;
    const size_t end = size_t(g.offset) + g.size;   // the runs stay inside the glyph's own bytes
    size_t at = size_t(g.offset) + 4, got = 0;
    if (g.mode == 1) {
        while (got < need) {
            if (at >= end) return false;
            const uint8_t b = d[at++];
            size_t k = 1;
            if ((b == 0 || b == 255) && !run_length(d, end, at, need - got, k)) return false;
            std::memset(out + got, b, k);
            got += k;
        }
        return true;
    }
    if (g.mode != 0 && g.mode != 255) return false;
    bool on = g.mode == 255;
    while (got < need) {
        size_t k = 0;
        if (!run_length(d, end, at, need - got, k)) return false;
        std::memset(out + got, on ? 255 : 0, k);
        on = !on;
        got += k;
    }
    return true;
}

// ---------------------------------------------------------- outline fonts --

FontFormat font_format_of(const uint8_t* d, size_t n) {
    if (!d || n < 12) return FontFormat::None;
    if (std::memcmp(d, "wOFF", 4) == 0) return FontFormat::Woff;
    if (std::memcmp(d, "wOF2", 4) == 0) return FontFormat::Woff2;
    if (std::memcmp(d, "OTTO", 4) == 0) return FontFormat::OpenType;
    if (std::memcmp(d, "ttcf", 4) == 0) return FontFormat::Collection;
    const uint32_t tag = be32(d);
    if (tag == 0x00010000 || std::memcmp(d, "true", 4) == 0) {
        // An sfnt's table count and first table record have to make sense too.
        const uint16_t tables = be16(d + 4);
        if (tables == 0 || tables > 512 || 12 + size_t(tables) * 16 > n) return FontFormat::None;
        return FontFormat::TrueType;
    }
    // EOT: its own size first, and the magic 0x504C at byte 34.
    if (n >= 82 && le32(d) == n && le16(d + 34) == 0x504C) return FontFormat::Eot;
    return FontFormat::None;
}

const char* font_format_label(FontFormat f) {
    switch (f) {
        case FontFormat::TrueType: return "TrueType";
        case FontFormat::OpenType: return "OpenType (CFF)";
        case FontFormat::Collection: return "TrueType collection";
        case FontFormat::Woff: return "WOFF";
        case FontFormat::Woff2: return "WOFF2";
        case FontFormat::Eot: return "EOT";
        default: return "";
    }
}

namespace {

struct Table {
    const uint8_t* p = nullptr;
    size_t size = 0;
};

Table find_table(const uint8_t* d, size_t n, const char* tag) {
    const uint16_t tables = be16(d + 4);
    for (uint16_t t = 0; t < tables; ++t) {
        const uint8_t* rec = d + 12 + size_t(t) * 16;
        if (std::memcmp(rec, tag, 4) != 0) continue;
        const uint64_t off = be32(rec + 8), len = be32(rec + 12);
        if (off > n || len > n - off) return {};
        return {d + off, static_cast<size_t>(len)};
    }
    return {};
}

void read_names(const Table& name, SfntInfo& out) {
    if (name.size < 6) return;
    const uint16_t count = be16(name.p + 2);
    const uint16_t strings = be16(name.p + 4);
    if (6 + size_t(count) * 12 > name.size || strings > name.size) return;
    // Per name id, the best record seen: Windows English, any Windows, Unicode, Mac.
    struct Pick {
        int rank = 0;
        std::string text;
    };
    Pick picks[15];
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t* r = name.p + 6 + size_t(i) * 12;
        const uint16_t platform = be16(r), encoding = be16(r + 2), language = be16(r + 4), id = be16(r + 6);
        const uint16_t len = be16(r + 8), off = be16(r + 10);
        if (id >= 15 || size_t(strings) + off + len > name.size) continue;
        const uint8_t* s = name.p + strings + off;
        int rank = 0;
        std::string text;
        if (platform == 3 && (encoding == 1 || encoding == 10 || encoding == 0)) {
            rank = language == 0x0409 ? 4 : 3;
            text = utf16_text(s, len, true);
        } else if (platform == 0) {
            rank = 2;
            text = utf16_text(s, len, true);
        } else if (platform == 1 && encoding == 0) {
            rank = 1;
            text = byte_text(s, len);
        } else {
            continue;
        }
        // A name of dots and spaces only is a webfont's way of hiding it.
        if (text.find_first_not_of(". ") == std::string::npos) continue;
        if (rank > picks[id].rank) picks[id] = {rank, std::move(text)};
    }
    out.copyright = picks[0].text;
    out.family = picks[1].text;
    out.subfamily = picks[2].text;
    out.full_name = picks[4].text;
    out.version = picks[5].text;
    out.trademark = picks[7].text;
    out.license = picks[13].text;
    out.license_url = picks[14].text;
}

/// Adds the characters of one cmap subtable. False when the subtable is damaged.
bool read_cmap_subtable(const uint8_t* p, size_t size, uint32_t glyphs, std::vector<uint32_t>& chars) {
    if (size < 4) return false;
    const uint16_t format = be16(p);
    auto add = [&](uint32_t c, uint32_t glyph) {
        if (glyph == 0 || glyph >= glyphs || c > 0x10FFFF) return true;
        if (chars.size() >= kMaxFontChars) return false;
        chars.push_back(c);
        return true;
    };
    if (format == 0) {
        if (size < 6 + 256) return false;
        for (uint32_t c = 0; c < 256; ++c)
            if (!add(c, p[6 + c])) return false;
        return true;
    }
    if (format == 4) {
        if (size < 14) return false;
        const size_t length = std::min<size_t>(be16(p + 2), size);
        const size_t segs = be16(p + 6) / 2;
        if (segs == 0 || 16 + segs * 8 > length) return false;
        const uint8_t* ends = p + 14;
        const uint8_t* starts = ends + segs * 2 + 2;
        const uint8_t* deltas = starts + segs * 2;
        const uint8_t* offsets = deltas + segs * 2;
        size_t steps = 0;   // the segments of a sound font do not overlap: 65,536 in all
        for (size_t s = 0; s < segs; ++s) {
            const uint32_t end = be16(ends + s * 2), start = be16(starts + s * 2);
            const uint16_t delta = be16(deltas + s * 2), range = be16(offsets + s * 2);
            if (start > end) continue;
            if ((steps += end - start + 1) > 0x20000) return false;
            for (uint32_t c = start; c <= end; ++c) {
                if (c == 0xFFFF) break;
                uint32_t glyph = 0;
                if (range == 0) {
                    glyph = (c + delta) & 0xFFFF;
                } else {
                    const size_t at = static_cast<size_t>(offsets + s * 2 - p) + range + size_t(c - start) * 2;
                    if (at + 2 > length) continue;
                    glyph = be16(p + at);
                    if (glyph) glyph = (glyph + delta) & 0xFFFF;
                }
                if (!add(c, glyph)) return false;
            }
        }
        return true;
    }
    if (format == 6) {
        if (size < 10) return false;
        const uint32_t first = be16(p + 6), count = be16(p + 8);
        if (10 + size_t(count) * 2 > size) return false;
        for (uint32_t i = 0; i < count; ++i)
            if (!add(first + i, be16(p + 10 + size_t(i) * 2))) return false;
        return true;
    }
    if (format == 12) {
        if (size < 16) return false;
        const size_t length = std::min<size_t>(be32(p + 4), size);
        const uint32_t groups = be32(p + 12);
        if (length < 16 || groups > (length - 16) / 12) return false;
        for (uint32_t g = 0; g < groups; ++g) {
            const uint8_t* r = p + 16 + size_t(g) * 12;
            const uint32_t start = be32(r), glyph = be32(r + 8);
            uint32_t end = be32(r + 4);
            if (start > end || end > 0x10FFFF || glyph >= glyphs) continue;
            end = std::min(end, start + (glyphs - 1 - glyph));   // past the last glyph there is nothing to add
            if (end - start >= kMaxFontChars) return false;
            for (uint32_t c = start; c <= end; ++c)
                if (!add(c, glyph + (c - start))) return false;
        }
        return true;
    }
    return false;
}

void read_cmap(const Table& cmap, uint32_t glyphs, SfntInfo& out) {
    if (cmap.size < 4) return;
    const uint16_t count = be16(cmap.p + 2);
    if (4 + size_t(count) * 8 > cmap.size) return;
    // The fullest Unicode subtable there is: 32-bit before 16-bit, then anything.
    int best = -1, best_rank = 0;
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t* r = cmap.p + 4 + size_t(i) * 8;
        const uint16_t platform = be16(r), encoding = be16(r + 2);
        const uint32_t off = be32(r + 4);
        if (off > cmap.size || cmap.size - off < 4) continue;
        const uint16_t format = be16(cmap.p + off);
        if (format != 0 && format != 4 && format != 6 && format != 12) continue;
        int rank = 1;
        if (platform == 3 && encoding == 10) rank = 6;
        else if (platform == 0 && (encoding == 4 || encoding == 6)) rank = 5;
        else if (platform == 3 && encoding == 1) rank = 4;
        else if (platform == 0) rank = 3;
        else if (platform == 3 && encoding == 0) rank = 2;   // a symbol font
        if (rank > best_rank) {
            best_rank = rank;
            best = i;
        }
    }
    if (best < 0) return;
    const uint32_t off = be32(cmap.p + 4 + size_t(best) * 8 + 4);
    std::vector<uint32_t> chars;
    if (!read_cmap_subtable(cmap.p + off, cmap.size - off, glyphs, chars)) return;
    std::sort(chars.begin(), chars.end());
    chars.erase(std::unique(chars.begin(), chars.end()), chars.end());
    out.chars = std::move(chars);
}

} // namespace

SfntInfo read_sfnt(const uint8_t* d, size_t n) {
    SfntInfo out;
    const FontFormat f = font_format_of(d, n);
    if (f == FontFormat::Collection) {
        out.error = "This is a font collection; Castlemist reads single fonts.";
        return out;
    }
    if (f != FontFormat::TrueType && f != FontFormat::OpenType) {
        out.error = "This is not a TrueType or OpenType font.";
        return out;
    }
    const uint16_t tables = be16(d + 4);
    if (tables == 0 || tables > 512 || 12 + size_t(tables) * 16 > n) {
        out.error = "The font is cut off inside its table list.";
        return out;
    }
    for (uint16_t t = 0; t < tables; ++t) {
        const uint8_t* rec = d + 12 + size_t(t) * 16;
        const uint64_t off = be32(rec + 8), len = be32(rec + 12);
        if (off > n || len > n - off) {
            out.error = "The font is cut off: its '" + std::string(reinterpret_cast<const char*>(rec), 4) +
                        "' table runs past the end of the file.";
            for (char& c : out.error)
                if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) c = '?';
            return out;
        }
    }
    const Table maxp = find_table(d, n, "maxp");
    if (maxp.size < 6) {
        out.error = "The font has no glyph count (no 'maxp' table).";
        return out;
    }
    out.glyphs = be16(maxp.p + 4);
    out.cff = find_table(d, n, "CFF ").p != nullptr || find_table(d, n, "CFF2").p != nullptr;
    read_names(find_table(d, n, "name"), out);
    read_cmap(find_table(d, n, "cmap"), out.glyphs, out);
    out.ok = true;
    return out;
}

EotInfo read_eot(const uint8_t* d, size_t n) {
    EotInfo e;
    if (!d || n < 82) {
        e.error = "The file is too short to be an EOT font.";
        return e;
    }
    if (le16(d + 34) != 0x504C) {
        e.error = "This is not an EOT font (its magic number is missing).";
        return e;
    }
    if (le32(d) != n) {
        e.error = "The EOT font is cut off: it says it is " + std::to_string(le32(d)) + " bytes long, the file is " +
                  std::to_string(n) + ".";
        return e;
    }
    e.font_size = le32(d + 4);
    e.version = le32(d + 8);
    e.flags = le32(d + 12);
    if (e.version != 0x00010000 && e.version != 0x00020001 && e.version != 0x00020002) {
        char b[16];
        std::snprintf(b, sizeof b, "0x%08X", e.version);
        e.error = std::string("This EOT font is version ") + b + ", which Castlemist does not read.";
        return e;
    }
    if (e.font_size == 0 || e.font_size > n - 82) {
        e.error = "The EOT font is damaged: its font data does not fit in the file.";
        return e;
    }
    e.compressed = (e.flags & 0x4) != 0;
    e.scrambled = (e.flags & 0x10000000) != 0;
    e.font_offset = static_cast<uint32_t>(n - e.font_size);
    // The names: each is u16 padding, u16 byte size, UTF-16LE text. Version 1 has no
    // padding before the first.
    size_t at = 80;
    std::string* names[4] = {&e.family, &e.style, &e.version_name, &e.full_name};
    for (std::string* name : names) {
        if (at + 4 > e.font_offset) break;
        const uint16_t size = le16(d + at + 2);
        at += 4;
        if (size > e.font_offset - at) break;
        *name = utf16_text(d + at, size, false);
        at += size;
    }
    e.ok = true;
    return e;
}

} // namespace castlemist::format::font
