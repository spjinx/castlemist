/// @file
/// @brief The browser shell's font viewers, the pure half and the bridge
///        (castlemist/ui/shell_font.h): labels, the font table's rows, glyph pages.
///        The outline font drawing is shell_font_draw.cpp.

#include "castlemist/ui/shell_font.h"

#include "detail/app_state.h"

#include "castlemist/exportgltf/sky_project.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace castlemist::ui::shell {

namespace {

const char kSep[] = "  \xC2\xB7  ";

std::string plural(uint64_t n, const char* one, const char* many) { return font_count_label(n) + " " + (n == 1 ? one : many); }

} // namespace

FontDoc font_doc_of(const uint8_t* d, size_t n, std::shared_ptr<const fontfmt::GlyphFile>* glyphs) {
    if (glyphs) glyphs->reset();
    if (!d || n < 5) return FontDoc::None;
    if (fontfmt::is_afnt(d, n)) return FontDoc::Table;
    if (fontfmt::font_format_of(d, n) != fontfmt::FontFormat::None) return FontDoc::Outline;
    // A glyph file starts with no magic, so other files are told apart first: a
    // packfile, and the common containers that begin with printable letters.
    if (d[0] == 'P' && d[1] == 'F') return FontDoc::None;
    // The smallest range holds 32 glyphs of 5 bytes or more.
    if (n < 160 || (d[3] > 1 && d[3] != 255)) return FontDoc::None;
    auto f = std::make_shared<fontfmt::GlyphFile>(fontfmt::read_glyph_file(d, n));
    if (!f->ok || fontfmt::afnt_slots_of_count(f->glyphs.size()).empty()) return FontDoc::None;
    if (glyphs) *glyphs = std::move(f);
    return FontDoc::Glyphs;
}

// ----------------------------------------------------------------- labels --

std::string font_code_label(uint32_t c) {
    char b[12];
    std::snprintf(b, sizeof b, "%04X", c);
    return b;
}

std::string font_char_utf8(uint32_t c) {
    std::string s;
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD;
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
    return s;
}

std::u32string font_text_chars(const std::string& utf8, size_t max, bool keep_lines) {
    std::u32string out;
    const auto* p = reinterpret_cast<const uint8_t*>(utf8.data());
    const size_t n = utf8.size();
    for (size_t i = 0; i < n && out.size() < max;) {
        const uint8_t b = p[i];
        uint32_t c = 0xFFFD;
        size_t len = 1;
        if (b < 0x80) {
            c = b;
        } else if (b >= 0xC2 && b < 0xE0) {
            len = 2;
        } else if (b >= 0xE0 && b < 0xF0) {
            len = 3;
        } else if (b >= 0xF0 && b < 0xF5) {
            len = 4;
        }
        if (len > 1) {
            bool good = i + len <= n;
            uint32_t v = b & (0xFF >> (len + 1));
            for (size_t k = 1; good && k < len; ++k) {
                good = (p[i + k] & 0xC0) == 0x80;
                v = v << 6 | (p[i + k] & 63);
            }
            const uint32_t least = len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
            if (good && v >= least && v <= 0x10FFFF && !(v >= 0xD800 && v < 0xE000)) c = v;
            else len = 1;
        }
        i += len;
        if (keep_lines && c == '\n') {
            out.push_back(U'\n');
            continue;
        }
        if (keep_lines && c == '\r') continue;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c < 0x20) continue;
        // Marks that pick a look or join the characters beside them: nothing to draw on their own.
        if (c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF)) continue;
        out.push_back(static_cast<char32_t>(c));
    }
    return out;
}

std::string font_count_label(uint64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// ---------------------------------------------------------- outline fonts --

std::string font_title(const FontOpened& f) {
    const fontfmt::SfntInfo& s = f.info;
    if (!s.family.empty()) {
        // "Regular" adds nothing; any other style is part of the name.
        if (s.subfamily.empty() || s.subfamily == "Regular" || s.family.find(s.subfamily) != std::string::npos) return s.family;
        return s.family + " " + s.subfamily;
    }
    if (!s.full_name.empty()) return s.full_name;
    if (!f.eot.full_name.empty()) return f.eot.full_name;
    if (!f.eot.family.empty()) return f.eot.family;
    return "Name hidden by the font";
}

std::string font_summary(const FontOpened& f) {
    std::string s = fontfmt::font_format_label(f.format);
    if (f.format == fontfmt::FontFormat::Eot || f.format == fontfmt::FontFormat::Woff || f.format == fontfmt::FontFormat::Woff2)
        s += f.info.cff ? " (OpenType CFF inside)" : " (TrueType inside)";
    if (f.format == fontfmt::FontFormat::Eot && f.eot.compressed) s += ", MicroType packed";
    if (!f.info.ok) return s;
    s += kSep + plural(f.info.glyphs, "glyph", "glyphs") + kSep + plural(f.info.chars.size(), "character", "characters");
    return s;
}

std::string font_notice(const FontOpened& f) {
    std::string s;
    auto add = [&](const std::string& line) {
        if (line.empty() || s.find(line) != std::string::npos) return;
        if (!s.empty()) s += "\n";
        s += line;
    };
    add(f.info.copyright);
    add(f.info.trademark);
    add(f.info.license);
    add(f.info.license_url);
    return s;
}

FontGrid font_grid_layout(size_t count, int width_px, float scale) {
    FontGrid g;
    scale = std::clamp(scale, 1.0f, 4.0f);
    g.cell = static_cast<int>(56.0f * scale + 0.5f);
    width_px = std::clamp(width_px, g.cell * 4, 8192);
    g.cols = std::clamp(width_px / g.cell, 4, 40);
    count = std::min(count, kFontGridPage);
    g.rows = static_cast<int>((count + static_cast<size_t>(g.cols) - 1) / static_cast<size_t>(g.cols));
    g.width = g.cols * g.cell + 1;
    g.height = g.rows * g.cell + 1;
    return g;
}

size_t font_grid_pages(size_t chars) { return (chars + kFontGridPage - 1) / kFontGridPage; }

// ------------------------------------------------------------- font table --

FontTableRow font_table_row(const fontfmt::AfntTable& t, size_t index) {
    FontTableRow r;
    if (index >= t.fonts.size()) return r;
    const fontfmt::AfntFont& f = t.fonts[index];
    r.name = "Font " + std::to_string(index);
    r.group = "Group " + std::to_string(f.group) + ", size " + std::to_string(f.size_class);
    r.cell = std::to_string(f.width) + " \xC3\x97 " + std::to_string(f.height);
    char b[40];
    std::snprintf(b, sizeof b, "%02X%02X%02X%02X %02X%02X %02X%02X %02X%02X %02X%02X", f.key[0], f.key[1], f.key[2], f.key[3],
                  f.key[4], f.key[5], f.key[6], f.key[7], f.key[8], f.key[9], f.key[10], f.key[11]);
    r.key = b;
    size_t files = 0;
    for (uint32_t id : f.files) files += id != 0;
    r.files = plural(files, "range", "ranges");
    return r;
}

std::vector<uint32_t> font_table_files(const fontfmt::AfntTable& t) {
    std::vector<uint32_t> ids;
    for (const fontfmt::AfntFont& f : t.fonts)
        for (uint32_t id : f.files)
            if (id) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::string font_table_summary(const fontfmt::AfntTable& t) {
    return plural(t.fonts.size(), "font", "fonts") + kSep + std::to_string(fontfmt::kAfntSlots) + " character ranges each" + kSep +
           plural(font_table_files(t).size(), "glyph file", "glyph files");
}

std::vector<FontSlotRow> font_slot_rows(const fontfmt::AfntFont& f) {
    std::vector<FontSlotRow> rows;
    for (int s = 0; s < fontfmt::kAfntSlots; ++s) {
        FontSlotRow r;
        r.slot = s;
        r.range = fontfmt::afnt_range(s).name;
        r.codes = fontfmt::afnt_range_label(s);
        r.count = font_count_label(fontfmt::afnt_range_size(s));
        r.file_id = f.files[static_cast<size_t>(s)];
        rows.push_back(std::move(r));
    }
    return rows;
}

// ------------------------------------------------------------ glyph pages --

GlyphPaging glyph_paging(const fontfmt::GlyphFile& f, int max_cols, int max_rows) {
    GlyphPaging p;
    p.cell_w = std::max(1, f.cell_width) + 1;
    p.cell_h = std::max(1, f.cell_height) + 1;
    // A page stays under 2,048 pixels a side, whatever the glyph size.
    p.cols = std::clamp(2047 / p.cell_w, 1, std::clamp(max_cols, 1, 32));
    p.rows = std::clamp(2047 / p.cell_h, 1, std::clamp(max_rows, 1, 24));
    p.per_page = static_cast<size_t>(p.cols) * static_cast<size_t>(p.rows);
    p.pages = (f.glyphs.size() + p.per_page - 1) / p.per_page;
    return p;
}

void glyph_page_span(const GlyphPaging& p, size_t glyphs, size_t page, size_t& first, size_t& count) {
    first = count = 0;
    if (p.per_page == 0 || page >= p.pages) return;
    first = page * p.per_page;
    if (first >= glyphs) {
        first = 0;
        return;
    }
    count = std::min(p.per_page, glyphs - first);
}

bool glyph_page_image(const uint8_t* d, size_t n, const fontfmt::GlyphFile& f, const GlyphPaging& p, size_t page, ImagePixels& out) {
    size_t first = 0, count = 0;
    glyph_page_span(p, f.glyphs.size(), page, first, count);
    if (!d || count == 0) return false;
    const int rows = static_cast<int>((count + static_cast<size_t>(p.cols) - 1) / static_cast<size_t>(p.cols));
    const int width = p.cols * p.cell_w + 1, height = rows * p.cell_h + 1;
    // White ink on black, opaque: readable on any background, in the viewer and as a PNG.
    auto rgba = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(width) * height * 4, 0);
    for (size_t i = 3; i < rgba->size(); i += 4) (*rgba)[i] = 255;
    std::vector<uint8_t> cover;
    for (size_t i = 0; i < count; ++i) {
        const fontfmt::Glyph& g = f.glyphs[first + i];
        if (g.blank) continue;
        cover.resize(static_cast<size_t>(g.width) * g.height);
        if (!fontfmt::decode_glyph(d, n, g, cover.data(), cover.size())) return false;
        const int x0 = static_cast<int>(i % static_cast<size_t>(p.cols)) * p.cell_w + 1;
        const int y0 = static_cast<int>(i / static_cast<size_t>(p.cols)) * p.cell_h + 1 + g.top;
        for (int y = 0; y < g.height; ++y) {
            if (y0 + y >= height) break;
            uint8_t* row = rgba->data() + (static_cast<size_t>(y0 + y) * width + x0) * 4;
            const uint8_t* src = cover.data() + static_cast<size_t>(y) * g.width;
            const int w = std::min<int>(g.width, width - x0);
            for (int x = 0; x < w; ++x) row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = src[x];
        }
    }
    out.width = width;
    out.height = height;
    out.rgba = std::move(rgba);
    out.format = f.grey == f.glyphs.size() ? "grey glyphs" : f.grey == 0 ? "two-level glyphs" : "glyphs";
    return true;
}

GlyphPlace glyph_place(const fontfmt::GlyphFile& f, const fontfmt::AfntUse& use) {
    GlyphPlace p;
    const std::vector<int> fits = fontfmt::afnt_slots_of_count(f.glyphs.size());
    if (!use.fonts.empty()) {
        p.fonts = use.fonts;
        p.from_table = true;
        // The table's slot counts only when the file holds that range's glyphs.
        std::vector<int> both;
        for (int s : use.slots)
            if (std::find(fits.begin(), fits.end(), s) != fits.end()) both.push_back(s);
        if (both.size() == 1) p.slot = both[0];
        else p.candidates = both.empty() ? fits : both;
        return p;
    }
    if (fits.size() == 1) p.slot = fits[0];
    else p.candidates = fits;
    return p;
}

std::string glyph_range_name(const GlyphPlace& p) {
    if (p.slot >= 0) return fontfmt::afnt_range(p.slot).name;
    std::string s;
    for (size_t i = 0; i < p.candidates.size(); ++i) {
        if (i) s += i + 1 == p.candidates.size() ? " or " : ", ";
        s += fontfmt::afnt_range(p.candidates[i]).name;
    }
    return s.empty() ? "Character range not known" : s;
}

std::string glyph_range_codes(const GlyphPlace& p) { return p.slot >= 0 ? fontfmt::afnt_range_label(p.slot) : std::string(); }

std::string glyph_fonts_label(const GlyphPlace& p, size_t max_listed) {
    if (p.fonts.empty()) return {};
    std::string s = p.fonts.size() == 1 ? "used by font " : "used by fonts ";
    const size_t shown = std::min(p.fonts.size(), max_listed);
    for (size_t i = 0; i < shown; ++i) {
        if (i) s += ", ";
        s += std::to_string(p.fonts[i]);
    }
    if (p.fonts.size() > shown) s += " and " + std::to_string(p.fonts.size() - shown) + " more";
    return s;
}

std::string glyph_page_label(const GlyphPlace& place, const GlyphPaging& p, size_t glyphs, size_t page) {
    size_t first = 0, count = 0;
    glyph_page_span(p, glyphs, page, first, count);
    std::string s = "Page " + font_count_label(page + 1) + " of " + font_count_label(std::max<size_t>(1, p.pages));
    if (place.slot >= 0 && count) {
        const uint32_t base = fontfmt::afnt_range(place.slot).first;
        char b[48];
        std::snprintf(b, sizeof b, "U+%04X-U+%04X", static_cast<unsigned>(base + first), static_cast<unsigned>(base + first + count - 1));
        s += kSep + std::string(b);
    } else if (count) {
        s += kSep + std::string("glyphs ") + font_count_label(first) + "-" + font_count_label(first + count - 1);
    }
    return s;
}

std::string glyph_file_summary(const fontfmt::GlyphFile& f) {
    std::string s = plural(f.glyphs.size(), "glyph", "glyphs") + kSep + "up to " + std::to_string(f.cell_width) + " \xC3\x97 " +
                    std::to_string(f.cell_height) + " pixels" + kSep +
                    (f.grey == f.glyphs.size() ? "grey" : f.grey == 0 ? "two-level (no grey)" : "grey and two-level");
    if (f.blank) s += kSep + font_count_label(f.blank) + " blank";
    return s;
}

// ----------------------------------------------------------------- bridge --

namespace {

/// What font_doc_of() said of the entry on show, kept while that entry stays: the
/// check reads a glyph file to its end, so it runs once per entry.
struct Seen {
    std::weak_ptr<ExtractedEntry> owner;
    const uint8_t* data = nullptr;
    size_t size = 0;
    uint64_t ends = 0;      ///< the first and last bytes, should the same block be filled again
    FontDoc kind = FontDoc::None;
    std::shared_ptr<const fontfmt::GlyphFile> glyphs;
};
Seen g_seen;

uint64_t ends_of(const std::vector<uint8_t>& b) {
    uint64_t h = 1469598103934665603ull;
    const size_t k = std::min<size_t>(b.size(), 64);
    for (size_t i = 0; i < k; ++i) h = (h ^ b[i]) * 1099511628211ull;
    for (size_t i = b.size() - k; i < b.size(); ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

const Seen& look() {
    const auto& owner = g_app->current_entry_owner;
    const auto& b = g_app->current_entry().decompressed;
    const uint64_t ends = ends_of(b);
    if (g_seen.owner.lock() != owner || g_seen.data != b.data() || g_seen.size != b.size() || g_seen.ends != ends) {
        g_seen.owner = owner;
        g_seen.data = b.data();
        g_seen.size = b.size();
        g_seen.ends = ends;
        g_seen.kind = font_doc_of(b.data(), b.size(), &g_seen.glyphs);
    }
    return g_seen;
}

} // namespace

FontDoc font_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return FontDoc::None;
    return look().kind;
}

FontDocEntry font_doc_entry() {
    FontDocEntry e;
    e.kind = font_doc_kind();
    if (e.kind == FontDoc::None) return e;
    e.base = g_app->loose_path.empty() ? g_app->current_mft_index + 1 : 0;
    e.bytes = std::shared_ptr<const std::vector<uint8_t>>(g_app->current_entry_owner, &g_app->current_entry().decompressed);
    e.glyphs = look().glyphs;
    return e;
}

std::vector<uint8_t> font_read_entry(uint32_t base, size_t max_size) {
    const auto read = font_entry_reader(base, max_size);
    return read ? read() : std::vector<uint8_t>{};
}

std::function<std::vector<uint8_t>()> font_entry_reader(uint32_t base, size_t max_size) {
    if (!g_app || !g_app->dat_loaded || base == 0) return {};
    const auto& list = g_app->data_gw2.mft_data_list;
    uint32_t row = 0;
    if (!mft_row_of_base_id(g_app->data_gw2, base, row) || row >= list.size()) return {};
    return [path = g_app->data_gw2.file_info.file_path, entry = MftData(list[row]), max_size]() -> std::vector<uint8_t> {
        try {
            const std::vector<uint8_t> raw = read_entry_bytes(path, entry);
            std::vector<uint8_t> out = castlemist::cmp::decode_entry(raw, entry.compression_flag != 0, max_size + 1);
            if (out.size() > max_size) return {};
            return out;
        } catch (const std::exception&) {
            return {};
        }
    };
}

bool font_save_png(const ImagePixels& image, const std::wstring& path, std::string& why) {
    if (!image.valid()) {
        why = "there is no picture to save";
        return false;
    }
    castlemist::exportgltf::sky::Image img;
    img.width = image.width;
    img.height = image.height;
    img.rgba.assign(image.rgba->begin(), image.rgba->begin() + static_cast<ptrdiff_t>(static_cast<size_t>(image.width) * image.height * 4));
    try {
        return castlemist::exportgltf::sky::write_png(img, std::filesystem::path(path), why);
    } catch (const std::exception&) {
        why = "the picture could not be written";
        return false;
    }
}

} // namespace castlemist::ui::shell
