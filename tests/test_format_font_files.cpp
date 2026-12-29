/// @file
/// @brief Tests for the font readers (castlemist/format/font_files.h): the bitmap font
///        table, the glyph files and the outline font facts, on fixtures built here
///        byte by byte. Good files, files cut off at every length, wrong versions.

#include "test_framework.h"

#include "castlemist/format/font_files.h"

#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace font = castlemist::format::font;

namespace {

using Bytes = std::vector<uint8_t>;

void put16(Bytes& b, uint32_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
void put32(Bytes& b, uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}
void set32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void be16(Bytes& b, uint32_t v) {
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v));
}
void be32(Bytes& b, uint32_t v) {
    be16(b, v >> 16);
    be16(b, v & 0xFFFF);
}
void put(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }

/// A font table of @p fonts fonts; font i's slot s names file id 1000 + i * 13 + s
/// when (i + s) is even, and nothing otherwise.
Bytes make_afnt(uint32_t fonts, uint16_t version = 0) {
    Bytes b;
    put(b, "PF");
    put16(b, 1);
    put16(b, 0);
    put16(b, 12);
    put(b, "AFNT");
    put(b, "AFNT");
    const size_t size_at = b.size();
    put32(b, 0);
    put16(b, version);
    put16(b, 16);
    put32(b, 0);
    const size_t begin = b.size();
    put32(b, fonts);
    put32(b, 4);   // the array follows the pointer
    const size_t array = b.size();
    b.resize(array + size_t(fonts) * 68, 0);
    for (uint32_t i = 0; i < fonts; ++i) {
        uint8_t* f = b.data() + array + size_t(i) * 68;
        f[0] = uint8_t(i % 3);
        f[1] = uint8_t(i % 2);
        for (int k = 0; k < 12; ++k) f[2 + k] = uint8_t(0xA0 + k);
        f[14] = uint8_t(20 + i);
        f[15] = uint8_t(18 + i);
    }
    for (uint32_t i = 0; i < fonts; ++i) {
        for (uint32_t s = 0; s < 13; ++s) {
            if ((i + s) % 2) continue;
            const size_t field = array + size_t(i) * 68 + 16 + s * 4;
            set32(b, field, static_cast<uint32_t>(b.size() - field));
            const uint32_t id = 1000 + i * 13 + s;
            put16(b, 0xFF + id % 0xFF00);
            put16(b, 0x100 + id / 0xFF00);
            put16(b, 0);
        }
    }
    (void)begin;
    set32(b, size_at, static_cast<uint32_t>(b.size() - size_at - 4));
    return b;
}

/// One glyph: its header and @p runs as given.
void glyph(Bytes& b, int top, int w, int h, int mode, std::initializer_list<int> runs) {
    b.push_back(uint8_t(top));
    b.push_back(uint8_t(w - 1));
    b.push_back(uint8_t(h - 1));
    b.push_back(uint8_t(mode));
    for (int r : runs) b.push_back(uint8_t(r));
}

Bytes pixels(const Bytes& file, const font::Glyph& g) {
    Bytes out(size_t(g.width) * g.height, 0x77);
    CHECK(font::decode_glyph(file.data(), file.size(), g, out.data(), out.size()));
    return out;
}

struct TableSpec {
    std::string tag;
    Bytes data;
};

Bytes make_sfnt(const std::vector<TableSpec>& tables) {
    Bytes b;
    be32(b, 0x00010000);
    be16(b, static_cast<uint32_t>(tables.size()));
    be16(b, 0);
    be16(b, 0);
    be16(b, 0);
    size_t at = 12 + tables.size() * 16;
    for (const TableSpec& t : tables) {
        put(b, t.tag);
        be32(b, 0);
        be32(b, static_cast<uint32_t>(at));
        be32(b, static_cast<uint32_t>(t.data.size()));
        at += t.data.size();
    }
    for (const TableSpec& t : tables) b.insert(b.end(), t.data.begin(), t.data.end());
    return b;
}

Bytes maxp(uint32_t glyphs) {
    Bytes b;
    be32(b, 0x00010000);
    be16(b, glyphs);
    return b;
}

/// A name table of Windows English records.
Bytes name_table(const std::vector<std::pair<int, std::string>>& names) {
    Bytes b, strings;
    be16(b, 0);
    be16(b, static_cast<uint32_t>(names.size()));
    be16(b, static_cast<uint32_t>(6 + names.size() * 12));
    for (const auto& [id, text] : names) {
        be16(b, 3);
        be16(b, 1);
        be16(b, 0x0409);
        be16(b, static_cast<uint32_t>(id));
        be16(b, static_cast<uint32_t>(text.size() * 2));
        be16(b, static_cast<uint32_t>(strings.size()));
        for (char c : text) be16(strings, static_cast<uint8_t>(c));
    }
    b.insert(b.end(), strings.begin(), strings.end());
    return b;
}

/// A cmap with one format 4 subtable: 'A'..'C' to glyphs 1..3, then the end segment.
Bytes cmap4() {
    Bytes sub;
    be16(sub, 4);
    be16(sub, 32);    // length
    be16(sub, 0);
    be16(sub, 4);     // segCountX2
    be16(sub, 0);
    be16(sub, 0);
    be16(sub, 0);
    be16(sub, 'C');   // end codes
    be16(sub, 0xFFFF);
    be16(sub, 0);     // reserved
    be16(sub, 'A');   // start codes
    be16(sub, 0xFFFF);
    be16(sub, static_cast<uint16_t>(1 - 'A'));   // deltas
    be16(sub, 1);
    be16(sub, 0);     // range offsets
    be16(sub, 0);
    Bytes b;
    be16(b, 0);
    be16(b, 1);
    be16(b, 3);
    be16(b, 1);
    be32(b, 12);
    b.insert(b.end(), sub.begin(), sub.end());
    return b;
}

Bytes cmap12() {
    Bytes b;
    be16(b, 0);
    be16(b, 1);
    be16(b, 3);
    be16(b, 10);
    be32(b, 12);
    be16(b, 12);
    be16(b, 0);
    be32(b, 16 + 2 * 12);
    be32(b, 0);
    be32(b, 2);
    be32(b, 0x41);      // 'A'..'B' -> 1..2
    be32(b, 0x42);
    be32(b, 1);
    be32(b, 0x1F600);   // one emoji -> 3
    be32(b, 0x1F600);
    be32(b, 3);
    return b;
}

Bytes make_eot(const Bytes& font_data, uint32_t flags, uint32_t version = 0x00020001) {
    Bytes b(80, 0);
    set32(b, 4, static_cast<uint32_t>(font_data.size()));
    set32(b, 8, version);
    set32(b, 12, flags);
    b[34] = 0x4C;
    b[35] = 0x50;
    for (const char* name : {"Test Sans", "Bold", "Version 1.0", "Test Sans Bold"}) {
        put16(b, 0);
        put16(b, static_cast<uint32_t>(std::strlen(name) * 2));
        for (const char* c = name; *c; ++c) put16(b, static_cast<uint8_t>(*c));
    }
    put16(b, 0);
    put16(b, 0);   // no root string
    b.insert(b.end(), font_data.begin(), font_data.end());
    set32(b, 0, static_cast<uint32_t>(b.size()));
    return b;
}

} // namespace

// ------------------------------------------------------------------- AFNT --

CM_TEST(font_files, the_thirteen_ranges_and_their_sizes) {
    CHECK_EQ(font::afnt_range_size(0), size_t(94));
    CHECK_EQ(font::afnt_range_size(2), size_t(128));
    CHECK_EQ(font::afnt_range_size(4), size_t(1627));
    CHECK_EQ(font::afnt_range_size(9), size_t(11172));
    CHECK_EQ(font::afnt_range_size(10), size_t(20902));
    CHECK_EQ(font::afnt_range_size(13), size_t(0));
    CHECK_EQ(font::afnt_range_size(-1), size_t(0));
    CHECK_EQ(font::afnt_range_label(10), std::string("U+4E00-U+9FA5"));
    CHECK_EQ(std::string(font::afnt_range(10).name), std::string("CJK Unified Ideographs"));
    // A glyph count names its slot, except 94, which three ranges share.
    CHECK(font::afnt_slots_of_count(20902) == std::vector<int>{10});
    CHECK(font::afnt_slots_of_count(94) == (std::vector<int>{0, 1, 8}));
    CHECK(font::afnt_slots_of_count(95).empty());
    // No two ranges overlap.
    for (int a = 0; a < font::kAfntSlots; ++a)
        for (int b = a + 1; b < font::kAfntSlots; ++b)
            CHECK(font::afnt_range(a).last < font::afnt_range(b).first || font::afnt_range(b).last < font::afnt_range(a).first);
}

CM_TEST(font_files, a_font_table_reads_fonts_metrics_and_files) {
    const Bytes b = make_afnt(5);
    CHECK(font::is_afnt(b.data(), b.size()));
    const font::AfntTable t = font::read_afnt(b.data(), b.size());
    CHECK(t.ok);
    CHECK_EQ(t.fonts.size(), size_t(5));
    CHECK_EQ(int(t.fonts[4].group), 1);
    CHECK_EQ(int(t.fonts[3].size_class), 1);
    CHECK_EQ(int(t.fonts[2].key[11]), 0xAB);
    CHECK_EQ(int(t.fonts[2].width), 22);
    CHECK_EQ(int(t.fonts[2].height), 20);
    CHECK_EQ(t.fonts[0].files[0], uint32_t(1000));
    CHECK_EQ(t.fonts[0].files[1], uint32_t(0));
    CHECK_EQ(t.fonts[3].files[1], uint32_t(1000 + 3 * 13 + 1));

    const font::AfntUse use = font::afnt_use_of(t, 1000 + 2 * 13 + 4);
    CHECK_EQ(use.slot, 4);
    CHECK(use.fonts == std::vector<int>{2});
    CHECK(font::afnt_use_of(t, 5).fonts.empty());
    CHECK(font::afnt_use_of(t, 0).fonts.empty());
}

CM_TEST(font_files, a_cut_off_or_wrong_font_table_gives_a_reason) {
    const Bytes good = make_afnt(3);
    // Cut off at every length: never a crash, never ok, always a reason. (The size
    // fields say the file is longer than it is.)
    for (size_t n = 0; n < good.size(); ++n) {
        const font::AfntTable t = font::read_afnt(good.data(), n);
        CHECK_FALSE(t.ok);
        CHECK_FALSE(t.error.empty());
        CHECK(t.fonts.empty());
    }
    const Bytes v1 = make_afnt(3, 1);
    const font::AfntTable wrong = font::read_afnt(v1.data(), v1.size());
    CHECK_FALSE(wrong.ok);
    CHECK(wrong.error.find("version 1") != std::string::npos);

    Bytes many = good;
    set32(many, 28, 0x7FFFFFFF);   // the font count
    CHECK_FALSE(font::read_afnt(many.data(), many.size()).ok);
    Bytes far = good;
    set32(far, 32, 0x7FFFFFF0);    // the array's offset
    CHECK_FALSE(font::read_afnt(far.data(), far.size()).ok);
    Bytes ref = good;
    set32(ref, 36 + 16, 0x00FFFFFF);   // font 0's first file reference
    CHECK_FALSE(font::read_afnt(ref.data(), ref.size()).ok);

    Bytes other = good;
    std::memcpy(other.data() + 8, "MODL", 4);
    CHECK_FALSE(font::is_afnt(other.data(), other.size()));
    CHECK_FALSE(font::read_afnt(other.data(), other.size()).ok);
    CHECK_FALSE(font::read_afnt(nullptr, 0).ok);
}

// ----------------------------------------------------------------- glyphs --

CM_TEST(font_files, glyphs_decode_in_all_three_modes) {
    Bytes b;
    // Grey, 4 x 2: 10 20, two clear, three filled, 30.
    glyph(b, 3, 4, 2, 1, {0x10, 0x20, 0x00, 0x01, 0xFF, 0x02, 0x30});
    // Two-level from clear, 3 x 2: two clear, one filled, three clear.
    glyph(b, 0, 3, 2, 0, {1, 0, 2});
    // Two-level from filled, 5 x 1: all five filled.
    glyph(b, 7, 5, 1, 255, {4});
    // An empty glyph: one clear pixel.
    glyph(b, 0, 1, 1, 0, {0});
    const font::GlyphFile f = font::read_glyph_file(b.data(), b.size());
    CHECK(f.ok);
    CHECK_EQ(f.glyphs.size(), size_t(4));
    CHECK_EQ(f.cell_width, 5);
    CHECK_EQ(f.cell_height, 8);
    CHECK_EQ(f.grey, size_t(1));
    CHECK_EQ(f.blank, size_t(1));
    CHECK_EQ(int(f.glyphs[0].top), 3);
    CHECK_EQ(int(f.glyphs[0].size), 11);
    CHECK(pixels(b, f.glyphs[0]) == (Bytes{0x10, 0x20, 0, 0, 255, 255, 255, 0x30}));
    CHECK(pixels(b, f.glyphs[1]) == (Bytes{0, 0, 255, 0, 0, 0}));
    CHECK(pixels(b, f.glyphs[2]) == (Bytes{255, 255, 255, 255, 255}));
    CHECK(pixels(b, f.glyphs[3]) == (Bytes{0}));
    CHECK(f.glyphs[3].blank);
    CHECK_FALSE(f.glyphs[2].blank);
    // Too small a buffer is refused.
    uint8_t small[4];
    CHECK_FALSE(font::decode_glyph(b.data(), b.size(), f.glyphs[0], small, sizeof small));
}

CM_TEST(font_files, a_count_of_255_goes_on_in_the_next_byte) {
    Bytes b;
    // 52 x 49 = 2,548 clear pixels: 1 + 9 * 255 + 252.
    glyph(b, 0, 52, 49, 0, {255, 255, 255, 255, 255, 255, 255, 255, 255, 252});
    // Grey, 20 x 20 = 400: 300 clear (1 + 255 + 44), then 100 filled (1 + 99).
    glyph(b, 0, 20, 20, 1, {0x00, 255, 44, 0xFF, 99});
    const font::GlyphFile f = font::read_glyph_file(b.data(), b.size());
    CHECK(f.ok);
    CHECK_EQ(f.glyphs.size(), size_t(2));
    CHECK(f.glyphs[0].blank);
    const Bytes px = pixels(b, f.glyphs[1]);
    CHECK_EQ(int(px[299]), 0);
    CHECK_EQ(int(px[300]), 255);
    CHECK_EQ(int(px[399]), 255);
}

CM_TEST(font_files, a_cut_off_or_damaged_glyph_file_gives_a_reason) {
    Bytes b;
    glyph(b, 3, 4, 2, 1, {0x10, 0x20, 0x00, 0x01, 0xFF, 0x02, 0x30});
    glyph(b, 0, 3, 2, 0, {1, 0, 2});
    glyph(b, 7, 5, 1, 255, {4});
    // Every shorter length either ends on a glyph (the first one or two read) or fails
    // with a reason; nothing reads past the end.
    for (size_t n = 0; n < b.size(); ++n) {
        const font::GlyphFile f = font::read_glyph_file(b.data(), n);
        if (n == 11 || n == 18) {
            CHECK(f.ok);
        } else {
            CHECK_FALSE(f.ok);
            CHECK_FALSE(f.error.empty());
        }
    }
    CHECK_FALSE(font::read_glyph_file(nullptr, 0).ok);

    // Runs that overshoot the glyph's size.
    Bytes over;
    glyph(over, 0, 2, 2, 1, {0x00, 0x09});
    const font::GlyphFile o = font::read_glyph_file(over.data(), over.size());
    CHECK_FALSE(o.ok);
    CHECK(o.error.find("do not fit") != std::string::npos);
    // An unknown packing byte.
    Bytes mode;
    glyph(mode, 0, 2, 2, 0x40, {1, 2, 3, 4});
    const font::GlyphFile m = font::read_glyph_file(mode.data(), mode.size());
    CHECK_FALSE(m.ok);
    CHECK(m.error.find("0x40") != std::string::npos);
    // More glyphs than allowed.
    Bytes many;
    for (int i = 0; i < 10; ++i) glyph(many, 0, 1, 1, 0, {0});
    CHECK(font::read_glyph_file(many.data(), many.size(), 10).ok);
    CHECK_FALSE(font::read_glyph_file(many.data(), many.size(), 9).ok);

    // decode_glyph keeps to the glyph's own bytes: a record that lies is refused.
    const font::GlyphFile f = font::read_glyph_file(b.data(), b.size());
    CHECK(f.ok);
    font::Glyph lie = f.glyphs[0];
    lie.width = 40;
    lie.height = 40;
    Bytes out(1600);
    CHECK_FALSE(font::decode_glyph(b.data(), b.size(), lie, out.data(), out.size()));
    lie = f.glyphs[2];
    lie.offset = 1u << 30;
    CHECK_FALSE(font::decode_glyph(b.data(), b.size(), lie, out.data(), out.size()));
}

// ---------------------------------------------------------- outline fonts --

CM_TEST(font_files, the_format_comes_from_the_first_bytes) {
    const Bytes ttf = make_sfnt({{"maxp", maxp(4)}});
    CHECK(font::font_format_of(ttf.data(), ttf.size()) == font::FontFormat::TrueType);
    Bytes woff(44, 0);
    std::memcpy(woff.data(), "wOFF", 4);
    CHECK(font::font_format_of(woff.data(), woff.size()) == font::FontFormat::Woff);
    std::memcpy(woff.data(), "wOF2", 4);
    CHECK(font::font_format_of(woff.data(), woff.size()) == font::FontFormat::Woff2);
    const Bytes eot = make_eot(ttf, 0);
    CHECK(font::font_format_of(eot.data(), eot.size()) == font::FontFormat::Eot);
    const Bytes junk(64, 0x5A);
    CHECK(font::font_format_of(junk.data(), junk.size()) == font::FontFormat::None);
    CHECK(font::font_format_of(nullptr, 0) == font::FontFormat::None);
    CHECK_EQ(std::string(font::font_format_label(font::FontFormat::Eot)), std::string("EOT"));
}

CM_TEST(font_files, an_sfnt_gives_names_glyphs_and_characters) {
    const Bytes ttf = make_sfnt({{"cmap", cmap4()},
                                 {"maxp", maxp(4)},
                                 {"name", name_table({{0, "Copyright Someone"}, {1, "Test Sans"}, {2, "Bold"},
                                                      {4, "Test Sans Bold"}, {13, "Free to use"}})}});
    const font::SfntInfo s = font::read_sfnt(ttf.data(), ttf.size());
    CHECK(s.ok);
    CHECK_EQ(s.glyphs, uint32_t(4));
    CHECK_EQ(s.family, std::string("Test Sans"));
    CHECK_EQ(s.subfamily, std::string("Bold"));
    CHECK_EQ(s.full_name, std::string("Test Sans Bold"));
    CHECK_EQ(s.copyright, std::string("Copyright Someone"));
    CHECK_EQ(s.license, std::string("Free to use"));
    CHECK(s.chars == (std::vector<uint32_t>{'A', 'B', 'C'}));
    CHECK_FALSE(s.cff);

    const Bytes wide = make_sfnt({{"cmap", cmap12()}, {"maxp", maxp(4)}});
    const font::SfntInfo w = font::read_sfnt(wide.data(), wide.size());
    CHECK(w.ok);
    CHECK(w.chars == (std::vector<uint32_t>{0x41, 0x42, 0x1F600}));
    CHECK(w.family.empty());
}

// Ranges that lead past the last glyph: they add nothing, and must not take time either.
CM_TEST(font_files, a_crafted_character_map_does_not_take_long) {
    constexpr uint32_t groups = 100000;
    Bytes b;
    be16(b, 0);
    be16(b, 1);
    be16(b, 3);
    be16(b, 10);
    be32(b, 12);
    be16(b, 12);
    be16(b, 0);
    be32(b, 16 + groups * 12);
    be32(b, 0);
    be32(b, groups);
    for (uint32_t i = 0; i < groups; ++i) {
        be32(b, 0x41);
        be32(b, 0x41 + 60000);
        be32(b, i == 0 ? 2 : 4);   // glyphs 2 and 3 are there, 4 is not
    }
    const Bytes ttf = make_sfnt({{"cmap", b}, {"maxp", maxp(4)}});
    const auto t0 = std::chrono::steady_clock::now();
    const font::SfntInfo s = font::read_sfnt(ttf.data(), ttf.size());
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2));
    CHECK(s.chars == (std::vector<uint32_t>{0x41, 0x42}));

    // Format 4: two thousand segments over the same characters.
    Bytes sub;
    constexpr uint16_t segs = 2000;
    be16(sub, 4);
    be16(sub, 16 + segs * 8);
    be16(sub, 0);
    be16(sub, segs * 2);
    for (int i = 0; i < 3; ++i) be16(sub, 0);
    for (int i = 0; i < segs; ++i) be16(sub, 0xFFF0);
    be16(sub, 0);
    for (int i = 0; i < segs; ++i) be16(sub, 0x100);
    for (int i = 0; i < segs * 2; ++i) be16(sub, 0);
    Bytes b4;
    be16(b4, 0);
    be16(b4, 1);
    be16(b4, 3);
    be16(b4, 1);
    be32(b4, 12);
    b4.insert(b4.end(), sub.begin(), sub.end());
    const Bytes four = make_sfnt({{"cmap", b4}, {"maxp", maxp(4)}});
    CHECK(font::read_sfnt(four.data(), four.size()).chars.empty());
}

CM_TEST(font_files, a_hidden_name_reads_as_no_name) {
    // Webfonts hide their names as a dot, a DEL or nothing at all.
    const Bytes ttf = make_sfnt({{"maxp", maxp(2)}, {"name", name_table({{1, "."}, {2, "\x7F"}, {4, ". "}})}});
    const font::SfntInfo s = font::read_sfnt(ttf.data(), ttf.size());
    CHECK(s.ok);
    CHECK(s.family.empty());
    CHECK(s.subfamily.empty());
    CHECK(s.full_name.empty());
}

CM_TEST(font_files, a_cut_off_or_damaged_sfnt_gives_a_reason) {
    const Bytes ttf = make_sfnt({{"cmap", cmap4()}, {"maxp", maxp(4)}, {"name", name_table({{1, "Test Sans"}})}});
    for (size_t n = 0; n < ttf.size(); ++n) {
        const font::SfntInfo s = font::read_sfnt(ttf.data(), n);
        CHECK_FALSE(s.ok);
        CHECK_FALSE(s.error.empty());
    }
    // No glyph count.
    const Bytes bare = make_sfnt({{"cmap", cmap4()}});
    CHECK_FALSE(font::read_sfnt(bare.data(), bare.size()).ok);
    // A damaged cmap leaves the font readable, with no characters: every byte of the
    // subtable set to 0xFF in turn, and the whole of it.
    const size_t cmap_at = 12 + 3 * 16;
    for (size_t i = 0; i < cmap4().size(); ++i) {
        Bytes bad = ttf;
        bad[cmap_at + i] = 0xFF;
        const font::SfntInfo s = font::read_sfnt(bad.data(), bad.size());
        CHECK(s.ok);
        CHECK(s.chars.size() <= size_t(65536));
    }
    Bytes wild = ttf;
    std::memset(wild.data() + cmap_at + 12, 0xFF, cmap4().size() - 12);
    CHECK(font::read_sfnt(wild.data(), wild.size()).ok);
    // A format 12 group that claims every character lists only as many as there are glyphs.
    Bytes huge = make_sfnt({{"cmap", cmap12()}, {"maxp", maxp(4)}});
    const size_t group = 12 + 2 * 16 + 12 + 16;
    huge[group + 4] = 0x00;
    huge[group + 5] = 0x10;
    huge[group + 6] = 0xFF;
    huge[group + 7] = 0xFF;   // end 0x10FFFF
    const font::SfntInfo h = font::read_sfnt(huge.data(), huge.size());
    CHECK(h.ok);
    CHECK(h.chars.size() <= size_t{4});
    // A collection is named as such.
    Bytes ttc = ttf;
    std::memcpy(ttc.data(), "ttcf", 4);
    CHECK(font::read_sfnt(ttc.data(), ttc.size()).error.find("collection") != std::string::npos);
}

CM_TEST(font_files, an_eot_header_gives_names_and_where_the_font_is) {
    const Bytes ttf = make_sfnt({{"maxp", maxp(4)}});
    const Bytes eot = make_eot(ttf, 0x4);
    const font::EotInfo e = font::read_eot(eot.data(), eot.size());
    CHECK(e.ok);
    CHECK(e.compressed);
    CHECK_FALSE(e.scrambled);
    CHECK_EQ(e.family, std::string("Test Sans"));
    CHECK_EQ(e.style, std::string("Bold"));
    CHECK_EQ(e.full_name, std::string("Test Sans Bold"));
    CHECK_EQ(size_t(e.font_size), ttf.size());
    CHECK_EQ(size_t(e.font_offset), eot.size() - ttf.size());

    for (size_t n = 0; n < eot.size(); ++n) {
        const font::EotInfo cut = font::read_eot(eot.data(), n);
        CHECK_FALSE(cut.ok);
        CHECK_FALSE(cut.error.empty());
    }
    const Bytes v9 = make_eot(ttf, 0, 0x00090000);
    CHECK(font::read_eot(v9.data(), v9.size()).error.find("version") != std::string::npos);
    Bytes big = eot;
    set32(big, 4, 0x7FFFFFFF);
    CHECK_FALSE(font::read_eot(big.data(), big.size()).ok);
    // A name size that runs past the font data stops the names, not the reader.
    Bytes name = eot;
    name[82] = 0xFF;
    name[83] = 0xFF;
    const font::EotInfo n2 = font::read_eot(name.data(), name.size());
    CHECK(n2.ok);
    CHECK(n2.family.empty());
}

CM_TEST(font_files, a_character_finds_its_range) {
    CHECK_EQ(font::afnt_slot_of_char('!'), 0);
    CHECK_EQ(font::afnt_slot_of_char('~'), 0);
    CHECK_EQ(font::afnt_slot_of_char(' '), -1);
    CHECK_EQ(font::afnt_slot_of_char(0xA0), -1);
    CHECK_EQ(font::afnt_slot_of_char(0xE9), 1);
    CHECK_EQ(font::afnt_slot_of_char(0xFF), -1);   // no file holds it
    CHECK_EQ(font::afnt_slot_of_char(0x4E00), 10);
    CHECK_EQ(font::afnt_slot_of_char(0x9FA6), -1);
    CHECK_EQ(font::afnt_slot_of_char(0x1F600), -1);
    CHECK_EQ(font::afnt_slot_of_char(0xFFFFFFFF), -1);
}
