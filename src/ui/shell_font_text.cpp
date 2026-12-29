/// @file
/// @brief The user's own text drawn with a bitmap font of the game (AFNT), below the
///        Slint surface (castlemist/ui/shell_font.h).
///
/// The idea of a text preview for these fonts, with a box for a letter the font lacks
/// and an estimated width for the space, is Ridwan Hidayatullah's (upstream Castlemist,
/// MIT, commit 0387a03). The file layout and the spacing here were worked out from the
/// font files themselves (docs/research/gw2-fonts.md); no code was taken over.

#include "castlemist/ui/shell_font.h"

#include <algorithm>
#include <map>

namespace castlemist::ui::shell {

namespace {

/// A character's glyph, unpacked. No cover: the font does not have it.
struct Drawn {
    int width = 0, height = 0, top = 0;
    std::vector<uint8_t> cover;
    bool tight = true;   ///< ink in its first and last column: the box holds no room beside it
};

bool column_has_ink(const Drawn& g, int x) {
    for (int y = 0; y < g.height; ++y)
        if (g.cover[static_cast<size_t>(y) * g.width + x]) return true;
    return false;
}

/// False when the range has no such glyph, or an empty one.
bool unpack(const BitmapFont& font, uint32_t c, Drawn& out) {
    const int slot = fontfmt::afnt_slot_of_char(c);
    if (slot < 0) return false;
    const auto& range = font.ranges[static_cast<size_t>(slot)];
    if (!range || !range->glyphs.ok) return false;
    const size_t index = c - fontfmt::afnt_range(slot).first;
    if (index >= range->glyphs.glyphs.size()) return false;
    const fontfmt::Glyph& g = range->glyphs.glyphs[index];
    if (g.blank) return false;
    Drawn d;
    d.width = g.width;
    d.height = g.height;
    d.top = g.top;
    d.cover.resize(static_cast<size_t>(g.width) * g.height);
    if (!fontfmt::decode_glyph(range->bytes.data(), range->bytes.size(), g, d.cover.data(), d.cover.size())) return false;
    d.tight = column_has_ink(d, 0) && column_has_ink(d, d.width - 1);
    out = std::move(d);
    return true;
}

/// The box shown for a character the font does not have.
Drawn missing_box(int line) {
    Drawn d;
    d.width = std::max(4, line * 2 / 5);
    d.height = std::max(5, line * 3 / 5);
    d.top = line / 5;
    d.cover.assign(static_cast<size_t>(d.width) * d.height, 0);
    const int pen = std::max(1, line / 24);
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x)
            if (x < pen || y < pen || x >= d.width - pen || y >= d.height - pen) d.cover[static_cast<size_t>(y) * d.width + x] = 255;
    return d;
}

/// The glyph of @p c by its header alone; null when the font has none or it is empty.
const fontfmt::Glyph* glyph_of(const BitmapFont& font, uint32_t c) {
    const int slot = fontfmt::afnt_slot_of_char(c);
    if (slot < 0) return nullptr;
    const auto& range = font.ranges[static_cast<size_t>(slot)];
    if (!range || !range->glyphs.ok) return nullptr;
    const size_t index = c - fontfmt::afnt_range(slot).first;
    if (index >= range->glyphs.glyphs.size() || range->glyphs.glyphs[index].blank) return nullptr;
    return &range->glyphs.glyphs[index];
}

int median(std::vector<int>& v) {
    if (v.empty()) return 0;
    const auto mid = v.begin() + static_cast<ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

/// Two characters that stand on the same row.
struct Twin {
    uint32_t c, latin;
};
constexpr Twin kTwins[] = {
    {0xC0, 'A'}, {0xC9, 'E'}, {0xD1, 'N'}, {0xD3, 'O'}, {0xE0, 'a'}, {0xE9, 'e'}, {0xF1, 'n'}, {0xF3, 'o'}, {0xEC, 'i'},
    {0x100, 'A'}, {0x10C, 'C'}, {0x111, 'd'}, {0x11B, 'e'}, {0x141, 'L'}, {0x142, 'l'}, {0x160, 'S'}, {0x161, 's'}, {0x17E, 'z'},
    {0x391, 'A'}, {0x395, 'E'}, {0x39F, 'O'}, {0x3BF, 'o'}, {0x410, 'A'}, {0x415, 'E'}, {0x430, 'a'}, {0x435, 'e'}, {0x43E, 'o'},
    {0x2026, '.'}, {0x20AC, '0'}, {0x2122, 'T'},
    {0xFF21, 'A'}, {0xFF28, 'H'}, {0xFF2E, 'N'}, {0xFF41, 'a'}, {0xFF4E, 'n'},
};

} // namespace

std::shared_ptr<const BitmapRange> bitmap_range(std::vector<uint8_t> bytes) {
    auto r = std::make_shared<BitmapRange>();
    r->bytes = std::move(bytes);
    r->glyphs = fontfmt::read_glyph_file(r->bytes.data(), r->bytes.size());
    return r;
}

std::vector<int> bitmap_text_slots(const std::u32string& text) {
    std::array<bool, fontfmt::kAfntSlots> need{};
    need[0] = true;
    for (char32_t c : text) {
        const int s = fontfmt::afnt_slot_of_char(c);
        if (s >= 0) need[static_cast<size_t>(s)] = true;
    }
    std::vector<int> out;
    for (int s = 0; s < fontfmt::kAfntSlots; ++s)
        if (need[static_cast<size_t>(s)]) out.push_back(s);
    return out;
}

int bitmap_font_gap(const BitmapFont& font) {
    int room = 0, digits = 0;
    for (uint32_t c = '0'; c <= '9'; ++c) {
        Drawn g;
        // The 1 is narrow in a box as wide as the others: its room says nothing.
        if (c == '1' || !unpack(font, c, g)) continue;
        int left = 0, right = 0;
        while (left < g.width && !column_has_ink(g, left)) ++left;
        while (right < g.width - left && !column_has_ink(g, g.width - 1 - right)) ++right;
        room += left + right;
        ++digits;
    }
    return digits ? (room * 2 + digits) / (digits * 2) : 1;
}

int bitmap_range_shift(const BitmapFont& font, int slot) {
    if (slot <= 0 || slot >= fontfmt::kAfntSlots || !font.ranges[static_cast<size_t>(slot)]) return 0;
    std::vector<int> v;
    if (slot >= 5 && slot <= 11) {
        const fontfmt::Glyph* h = glyph_of(font, 'H');
        if (!h) return 0;
        const std::vector<fontfmt::Glyph>& all = font.ranges[static_cast<size_t>(slot)]->glyphs.glyphs;
        const uint32_t first = fontfmt::afnt_range(slot).first;
        // The marks of slot 5 sit high or low in their square: its brackets fill it.
        const std::vector<uint32_t> marks = {0x3008, 0x300A, 0x3010, 0x3014};
        const size_t count = slot == 5 ? marks.size() : std::min<size_t>(all.size(), 512);
        for (size_t i = 0; i < count; ++i)
            if (const fontfmt::Glyph* g = glyph_of(font, slot == 5 ? marks[i] : first + static_cast<uint32_t>(i))) v.push_back(2 * g->top + g->height);
        if (v.empty()) return 0;
        return (2 * h->top + h->height - median(v)) / 2;
    }
    for (const Twin& t : kTwins) {
        if (fontfmt::afnt_slot_of_char(t.c) != slot) continue;
        // The trade mark sign hangs from the top of the capitals.
        const bool tops = t.c == 0x2122;
        const fontfmt::Glyph* g = glyph_of(font, t.c);
        const fontfmt::Glyph* l = glyph_of(font, t.latin);
        if (g && l) v.push_back(tops ? l->top - g->top : l->top + l->height - g->top - g->height);
    }
    return median(v);
}

bool bitmap_text_draw(const BitmapFont& font, const std::u32string& text, BitmapText& out) {
    out = {};
    const int line_h = font.height > 0 ? std::min(font.height, 255) : 16;
    const int gap = bitmap_font_gap(font);
    const int space = std::max(2, line_h / 4);
    constexpr int kMargin = 2;
    constexpr int kSide = kBitmapTextSide - 2 * kMargin;
    // A glyph may reach out of its line, by its largest top, height and shift.
    const int max_lines = std::max(1, (kSide - 1536) / line_h);
    std::array<int, fontfmt::kAfntSlots> shift{};
    for (int s : bitmap_text_slots(text)) shift[static_cast<size_t>(s)] = bitmap_range_shift(font, s);

    struct Placed {
        int x = 0, line = 0;
        const Drawn* glyph = nullptr;
    };
    std::map<char32_t, Drawn> made;   // its nodes do not move
    const Drawn box = missing_box(line_h);
    std::vector<Placed> placed;
    int pen = 0, line = 0;
    const Drawn* before = nullptr;    // the glyph just before, for the gap; null after a space
    size_t word = 0;                  // where the word being placed starts
    for (char32_t c : text) {
        if (c == U'\n') {
            pen = 0;
            before = nullptr;
            word = placed.size();
            if (++line >= max_lines) {
                out.cut = true;
                break;
            }
            continue;
        }
        if (c == U' ' || c == 0xA0 || c == 0x3000) {
            pen = std::min(pen + (c == 0x3000 ? line_h : space), kSide);
            before = nullptr;
            word = placed.size();
            continue;
        }
        if (c == 0xAD) continue;      // a soft hyphen is not drawn
        auto it = made.find(c);
        if (it == made.end()) {
            Drawn g;
            // Left without a cover when the font lacks it.
            if (unpack(font, c, g)) g.top += shift[static_cast<size_t>(fontfmt::afnt_slot_of_char(c))];
            it = made.emplace(c, std::move(g)).first;
        }
        const Drawn* g = it->second.cover.empty() ? &box : &it->second;
        if (before) pen += (gap * (int(before->tight) + int(g->tight)) + 1) / 2;
        if (pen + g->width > kSide) {
            // Too long for the picture: the word goes to the next line, or is broken
            // when it fills the line on its own.
            if (line + 1 >= max_lines) {
                out.cut = true;
                break;
            }
            ++line;
            const int from = word < placed.size() ? placed[word].x : 0;
            if (from > 0) {
                for (size_t i = word; i < placed.size(); ++i) {
                    placed[i].x -= from;
                    placed[i].line = line;
                }
                pen -= from;
            } else {
                pen = 0;
                word = placed.size();
            }
        }
        out.missing += g == &box;
        placed.push_back({pen, line, g});
        pen += g->width;
        before = g;
    }
    if (placed.empty()) return false;

    int right = 0, top = 0, bottom = (placed.back().line + 1) * line_h;
    for (const Placed& p : placed) {
        right = std::max(right, p.x + p.glyph->width);
        top = std::max(-512, std::min(top, p.line * line_h + p.glyph->top));
        bottom = std::max(bottom, p.line * line_h + p.glyph->top + p.glyph->height);
    }
    const int width = right + 2 * kMargin, height = std::min(bottom - top, kSide) + 2 * kMargin;
    auto rgba = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(width) * height * 4, uint8_t(255));
    for (size_t i = 3; i < rgba->size(); i += 4) (*rgba)[i] = 0;
    for (const Placed& p : placed) {
        const Drawn& g = *p.glyph;
        for (int y = 0; y < g.height; ++y) {
            const int at = kMargin - top + p.line * line_h + g.top + y;
            if (at < 0 || at >= height) continue;
            const size_t row = static_cast<size_t>(at) * width + kMargin + p.x;
            for (int x = 0; x < g.width; ++x) {
                uint8_t& a = (*rgba)[(row + x) * 4 + 3];
                a = std::max(a, g.cover[static_cast<size_t>(y) * g.width + x]);
            }
        }
    }
    out.image.width = width;
    out.image.height = height;
    out.image.rgba = std::move(rgba);
    out.image.format = "text";
    return true;
}

std::string bitmap_text_note(const BitmapText& t) {
    std::string s;
    if (t.missing == 1) s = "1 letter is not in this font. It shows as an empty box.";
    else if (t.missing) s = font_count_label(t.missing) + " letters are not in this font. They show as empty boxes.";
    if (t.cut) s += std::string(s.empty() ? "" : " ") + "The text is too long: the end is left out.";
    return s;
}

} // namespace castlemist::ui::shell
