/// @file
/// @brief Tests for the font viewers' headless half (castlemist/ui/shell_font.h): which
///        document a file is, the labels, the character grid's layout, the font
///        table's rows, a glyph file's pages and its place among the ranges. Fixtures
///        are built here byte by byte; no archive is read.

#include "test_framework.h"

#include "castlemist/ui/shell_font.h"
#include "castlemist/ui/shell_viewers.h"

#include <string>
#include <vector>

namespace font = castlemist::format::font;
namespace shell = castlemist::ui::shell;

namespace {

using Bytes = std::vector<uint8_t>;

/// @p count glyphs, 3 wide and 2 high, glyph i two-level and filled when i is odd.
Bytes glyph_file(size_t count, int top = 1) {
    Bytes b;
    for (size_t i = 0; i < count; ++i) {
        b.push_back(uint8_t(top));
        b.push_back(2);   // width - 1
        b.push_back(1);   // height - 1
        b.push_back(i % 2 ? 255 : 0);
        b.push_back(5);   // one run of 6 pixels
    }
    return b;
}

font::AfntTable table_of(std::initializer_list<std::pair<int, uint32_t>> slot_files, size_t fonts) {
    font::AfntTable t;
    t.ok = true;
    t.fonts.resize(fonts);
    for (size_t i = 0; i < fonts; ++i) {
        t.fonts[i].group = uint8_t(i % 2);
        t.fonts[i].size_class = uint8_t(i % 3);
        t.fonts[i].width = uint8_t(20 + i);
        t.fonts[i].height = uint8_t(18 + i);
        for (const auto& [slot, id] : slot_files) t.fonts[i].files[size_t(slot)] = id;
    }
    return t;
}

} // namespace

CM_TEST(shell_font, the_document_kind_comes_from_the_bytes) {
    CHECK(shell::font_doc_of(nullptr, 0) == shell::FontDoc::None);
    Bytes ttf = {0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};   // one table record follows
    ttf.resize(28, 0);
    CHECK(shell::font_doc_of(ttf.data(), ttf.size()) == shell::FontDoc::Outline);
    const Bytes woff = {'w', 'O', 'F', 'F', 0, 1, 0, 0, 0, 0, 0, 44, 0, 0, 0, 0};
    CHECK(shell::font_doc_of(woff.data(), woff.size()) == shell::FontDoc::Outline);

    // A glyph file: the whole file reads as glyphs, and as many as a range holds.
    const Bytes latin = glyph_file(94);
    std::shared_ptr<const font::GlyphFile> read;
    CHECK(shell::font_doc_of(latin.data(), latin.size(), &read) == shell::FontDoc::Glyphs);
    CHECK(read != nullptr);
    if (read) CHECK_EQ(read->glyphs.size(), size_t{94});
    // 93 glyphs are no range; a file cut short is not a glyph file either.
    const Bytes odd = glyph_file(93);
    CHECK(shell::font_doc_of(odd.data(), odd.size(), &read) == shell::FontDoc::None);
    CHECK(read == nullptr);
    CHECK(shell::font_doc_of(latin.data(), latin.size() - 1) == shell::FontDoc::None);
    // A packfile is never taken for glyphs.
    Bytes pf = glyph_file(94);
    pf[0] = 'P';
    pf[1] = 'F';
    CHECK(shell::font_doc_of(pf.data(), pf.size()) == shell::FontDoc::None);
    // A range with no ink is a real file (the archive has two): every glyph empty.
    const Bytes zeros(94 * 5, 0);
    CHECK(shell::font_doc_of(zeros.data(), zeros.size(), &read) == shell::FontDoc::Glyphs);
    if (read) CHECK_EQ(read->blank, size_t{94});
    const Bytes junk(4096, 0x41);
    CHECK(shell::font_doc_of(junk.data(), junk.size()) == shell::FontDoc::None);
}

CM_TEST(shell_font, the_registry_gives_font_documents_their_card) {
    for (int doc = 1; doc <= 3; ++doc) {
        shell::EntryFacts f;
        f.loaded = true;
        f.font_doc = doc;
        const shell::ViewerSpec& spec = shell::pick_viewer(f);
        CHECK(std::string(spec.id).rfind("font.", 0) == 0);
        CHECK(spec.host == shell::ViewerHost::SlintCard);
        CHECK_EQ(shell::view_kind_of(spec.id, f, false), 66);
    }
    shell::EntryFacts none;
    none.loaded = true;
    CHECK(std::string(shell::pick_viewer(none).id).rfind("font.", 0) != 0);
}

CM_TEST(shell_font, labels_read_plainly) {
    CHECK_EQ(shell::font_code_label(0x41), std::string("0041"));
    CHECK_EQ(shell::font_code_label(0x1F600), std::string("1F600"));
    CHECK_EQ(shell::font_char_utf8(0x41), std::string("A"));
    CHECK_EQ(shell::font_char_utf8(0x20AC), std::string("\xE2\x82\xAC"));
    CHECK_EQ(shell::font_count_label(0), std::string("0"));
    CHECK_EQ(shell::font_count_label(20902), std::string("20,902"));

    const std::u32string chars = shell::font_text_chars("A\xE2\x82\xAC\xF0\x9F\x98\x80");
    CHECK_EQ(chars.size(), size_t{3});
    if (chars.size() == 3) {
        CHECK(chars[0] == U'A');
        CHECK(chars[1] == char32_t(0x20AC));
        CHECK(chars[2] == char32_t(0x1F600));
    }
    // A damaged byte becomes U+FFFD and the text goes on; the count is capped.
    CHECK_EQ(shell::font_text_chars("\xE2\x9D\xA4\xEF\xB8\x8F").size(), size_t{1});   // a heart and its emoji look
    const std::u32string bad = shell::font_text_chars("A\xFFZ");
    CHECK_EQ(bad.size(), size_t{3});
    if (bad.size() == 3) CHECK(bad[1] == char32_t(0xFFFD));
    CHECK_EQ(shell::font_text_chars(std::string(2000, 'x'), 16).size(), size_t{16});
}

CM_TEST(shell_font, an_outline_font_names_itself_or_says_the_name_is_hidden) {
    shell::FontOpened f;
    f.format = font::FontFormat::TrueType;
    f.info.ok = true;
    f.info.glyphs = 235;
    f.info.chars.assign(231, 0x41);
    f.info.full_name = "Eason Pro Webfont";
    f.info.copyright = "Copyright (c) Someone.";
    f.info.license_url = "http://example.invalid/license";
    CHECK_EQ(shell::font_title(f), std::string("Eason Pro Webfont"));
    const std::string summary = shell::font_summary(f);
    CHECK(summary.find("235 glyphs") != std::string::npos);
    CHECK(summary.find("231 characters") != std::string::npos);
    const std::string notice = shell::font_notice(f);
    CHECK(notice.find("Copyright (c) Someone.") != std::string::npos);
    CHECK(notice.find("http://example.invalid/license") != std::string::npos);

    shell::FontOpened hidden;
    hidden.format = font::FontFormat::TrueType;
    hidden.info.ok = true;
    CHECK(shell::font_title(hidden).find("hidden") != std::string::npos);
    CHECK_EQ(shell::font_notice(hidden), std::string(""));
}

CM_TEST(shell_font, the_character_grid_fits_the_view_and_pages) {
    const shell::FontGrid g = shell::font_grid_layout(231, 800, 1.0f);
    CHECK_EQ(g.cell, 56);
    CHECK_EQ(g.cols, 14);
    CHECK_EQ(g.rows, 17);   // 231 / 14, rounded up
    CHECK_EQ(g.width, 14 * 56 + 1);
    CHECK_EQ(g.height, 17 * 56 + 1);
    // Twice the pixels at 200 %: the same columns in the same view.
    const shell::FontGrid hi = shell::font_grid_layout(231, 1600, 2.0f);
    CHECK_EQ(hi.cell, 112);
    CHECK_EQ(hi.cols, 14);
    // A narrow view keeps four columns; a huge one stops at forty.
    CHECK_EQ(shell::font_grid_layout(10, 10, 1.0f).cols, 4);
    CHECK_EQ(shell::font_grid_layout(5000, 100000, 1.0f).cols, 40);
    // A page holds 480 characters at most.
    CHECK_EQ(shell::font_grid_layout(5000, 560, 1.0f).rows, 48);
    CHECK_EQ(shell::font_grid_pages(0), size_t{0});
    CHECK_EQ(shell::font_grid_pages(480), size_t{1});
    CHECK_EQ(shell::font_grid_pages(481), size_t{2});
    CHECK_EQ(shell::font_grid_layout(0, 800, 1.0f).rows, 0);
}

CM_TEST(shell_font, the_font_table_lists_fonts_and_their_ranges) {
    font::AfntTable t = table_of({{0, 1000}, {10, 1010}}, 3);
    t.fonts[2].files[10] = 0;
    t.fonts[1].key = {0xA8, 0x04, 0x92, 0xDC, 1, 1, 0, 0, 0, 0, 0, 0};
    const shell::FontTableRow r = shell::font_table_row(t, 1);
    CHECK_EQ(r.name, std::string("Font 1"));
    CHECK_EQ(r.group, std::string("Group 1, size 1"));
    CHECK_EQ(r.cell, std::string("21 \xC3\x97 19"));
    CHECK_EQ(r.key, std::string("A80492DC 0101 0000 0000 0000"));
    CHECK_EQ(r.files, std::string("2 ranges"));
    CHECK_EQ(shell::font_table_row(t, 2).files, std::string("1 range"));
    CHECK_EQ(shell::font_table_row(t, 99).name, std::string(""));
    CHECK(shell::font_table_files(t) == (std::vector<uint32_t>{1000, 1010}));
    const std::string summary = shell::font_table_summary(t);
    CHECK(summary.find("3 fonts") != std::string::npos);
    CHECK(summary.find("2 glyph files") != std::string::npos);

    const auto rows = shell::font_slot_rows(t.fonts[0]);
    CHECK_EQ(rows.size(), size_t{13});
    if (rows.size() == 13) {
        CHECK_EQ(rows[0].range, std::string("Basic Latin"));
        CHECK_EQ(rows[0].codes, std::string("U+0021-U+007E"));
        CHECK_EQ(rows[0].count, std::string("94"));
        CHECK_EQ(rows[0].file_id, 1000u);
        CHECK_EQ(rows[1].file_id, 0u);
        CHECK_EQ(rows[10].range, std::string("CJK Unified Ideographs"));
        CHECK_EQ(rows[10].codes, std::string("U+4E00-U+9FA5"));
        CHECK_EQ(rows[10].count, std::string("20,902"));
    }
}

CM_TEST(shell_font, a_glyph_file_is_cut_into_pages) {
    // 20,902 glyphs of 43 x 46: cells of 44 x 47, 32 x 24 a page, 28 pages.
    font::GlyphFile big;
    big.ok = true;
    big.glyphs.resize(20902);
    big.cell_width = 43;
    big.cell_height = 46;
    const shell::GlyphPaging p = shell::glyph_paging(big);
    CHECK_EQ(p.cell_w, 44);
    CHECK_EQ(p.cell_h, 47);
    CHECK_EQ(p.cols, 32);
    CHECK_EQ(p.rows, 24);
    CHECK_EQ(p.per_page, size_t{768});
    CHECK_EQ(p.pages, size_t{28});
    size_t first = 9, count = 9;
    shell::glyph_page_span(p, big.glyphs.size(), 0, first, count);
    CHECK_EQ(first, size_t{0});
    CHECK_EQ(count, size_t{768});
    shell::glyph_page_span(p, big.glyphs.size(), 27, first, count);
    CHECK_EQ(first, size_t{27 * 768});
    CHECK_EQ(count, size_t{20902 - 27 * 768});
    shell::glyph_page_span(p, big.glyphs.size(), 28, first, count);   // past the end
    CHECK_EQ(count, size_t{0});

    // Tall glyphs take fewer rows: no page is over 2,048 pixels a side.
    font::GlyphFile tall;
    tall.ok = true;
    tall.glyphs.resize(94);
    tall.cell_width = 120;
    tall.cell_height = 200;
    const shell::GlyphPaging q = shell::glyph_paging(tall);
    CHECK(q.cols * q.cell_w < 2048);
    CHECK(q.rows * q.cell_h < 2048);
    CHECK_EQ(q.pages, (size_t{94} + q.per_page - 1) / q.per_page);

    font::GlyphFile empty;
    CHECK_EQ(shell::glyph_paging(empty).pages, size_t{0});
}

CM_TEST(shell_font, a_glyph_page_draws_each_glyph_in_its_cell) {
    const Bytes file = glyph_file(94, 1);
    const font::GlyphFile f = font::read_glyph_file(file.data(), file.size());
    CHECK(f.ok);
    const shell::GlyphPaging p = shell::glyph_paging(f);
    CHECK_EQ(p.cell_w, 4);
    CHECK_EQ(p.cell_h, 4);   // top 1 + height 2, and the gap
    CHECK_EQ(p.pages, size_t{1});
    shell::ImagePixels img;
    CHECK(shell::glyph_page_image(file.data(), file.size(), f, p, 0, img));
    CHECK(img.valid());
    CHECK_EQ(img.width, 32 * 4 + 1);
    CHECK_EQ(img.height, 3 * 4 + 1);   // 94 glyphs in rows of 32
    auto px = [&](int x, int y) { return (*img.rgba)[(size_t(y) * img.width + x) * 4]; };
    auto alpha = [&](int x, int y) { return (*img.rgba)[(size_t(y) * img.width + x) * 4 + 3]; };
    // Glyph 0 is clear; glyph 1 is filled, 3 x 2 pixels from its cell's left, one row down.
    CHECK_EQ(px(1, 2), 0);
    CHECK_EQ(px(5, 1), 0);     // above its top
    CHECK_EQ(px(5, 2), 255);
    CHECK_EQ(px(7, 3), 255);
    CHECK_EQ(px(8, 2), 0);     // the gap
    CHECK_EQ(px(5, 4), 0);
    CHECK_EQ(alpha(0, 0), 255);   // opaque: black where there is no ink
    // Glyph 33 is on the second row.
    CHECK_EQ(px(4 + 1, 4 + 2), 255);
    // No page 1; a file that lost its end draws nothing.
    CHECK_FALSE(shell::glyph_page_image(file.data(), file.size(), f, p, 1, img));
    CHECK_FALSE(shell::glyph_page_image(file.data(), file.size() - 300, f, p, 0, img));
    CHECK_FALSE(shell::glyph_page_image(nullptr, 0, f, p, 0, img));
}

CM_TEST(shell_font, a_glyph_file_finds_its_range_and_fonts) {
    font::GlyphFile cjk;
    cjk.ok = true;
    cjk.glyphs.resize(20902);
    cjk.cell_width = 43;
    cjk.cell_height = 46;
    cjk.grey = 20902;

    // The table names it: slot 10, twelve fonts.
    font::AfntUse use;
    use.slot = 10;
    use.slots = {10};
    use.fonts = {7, 8, 21, 22, 35, 36, 91, 92, 105, 106, 119, 120};
    const shell::GlyphPlace place = shell::glyph_place(cjk, use);
    CHECK_EQ(place.slot, 10);
    CHECK(place.from_table);
    CHECK_EQ(shell::glyph_range_name(place), std::string("CJK Unified Ideographs"));
    CHECK_EQ(shell::glyph_range_codes(place), std::string("U+4E00-U+9FA5"));
    CHECK_EQ(shell::glyph_fonts_label(place), std::string("used by fonts 7, 8, 21, 22, 35, 36, 91, 92, 105, 106, 119, 120"));
    CHECK_EQ(shell::glyph_fonts_label(place, 3), std::string("used by fonts 7, 8, 21 and 9 more"));
    const shell::GlyphPaging p = shell::glyph_paging(cjk);
    CHECK(shell::glyph_page_label(place, p, cjk.glyphs.size(), 0).find("Page 1 of 28") != std::string::npos);
    CHECK(shell::glyph_page_label(place, p, cjk.glyphs.size(), 0).find("U+4E00-U+50FF") != std::string::npos);
    CHECK(shell::glyph_page_label(place, p, cjk.glyphs.size(), 27).find("U+9F00-U+9FA5") != std::string::npos);
    const std::string summary = shell::glyph_file_summary(cjk);
    CHECK(summary.find("20,902 glyphs") != std::string::npos);
    CHECK(summary.find("grey") != std::string::npos);

    // No table: 20,902 glyphs fit one range only, so it is still known.
    const shell::GlyphPlace alone = shell::glyph_place(cjk, font::AfntUse{});
    CHECK_EQ(alone.slot, 10);
    CHECK_FALSE(alone.from_table);
    CHECK_EQ(shell::glyph_fonts_label(alone), std::string(""));

    // 94 glyphs fit three ranges: without the table the range is one of them.
    font::GlyphFile latin;
    latin.ok = true;
    latin.glyphs.resize(94);
    const shell::GlyphPlace open = shell::glyph_place(latin, font::AfntUse{});
    CHECK_EQ(open.slot, -1);
    CHECK_EQ(open.candidates.size(), size_t{3});
    CHECK_EQ(shell::glyph_range_name(open), std::string("Basic Latin, Latin-1 Supplement or Hangul Compatibility Jamo"));
    CHECK_EQ(shell::glyph_range_codes(open), std::string(""));
    CHECK(shell::glyph_page_label(open, shell::glyph_paging(latin), 94, 0).find("U+") == std::string::npos);
    // With the table's slot the range is settled.
    font::AfntUse one;
    one.slot = 1;
    one.slots = {1};
    one.fonts = {4};
    const shell::GlyphPlace settled = shell::glyph_place(latin, one);
    CHECK_EQ(settled.slot, 1);
    CHECK_EQ(shell::glyph_range_name(settled), std::string("Latin-1 Supplement"));
    CHECK_EQ(shell::glyph_fonts_label(settled), std::string("used by font 4"));
    // A table slot the glyph count does not fit is not believed.
    font::AfntUse wrong;
    wrong.slot = 10;
    wrong.slots = {10};
    wrong.fonts = {4};
    const shell::GlyphPlace doubted = shell::glyph_place(latin, wrong);
    CHECK_EQ(doubted.slot, -1);
    CHECK(doubted.from_table);
    CHECK_EQ(doubted.candidates.size(), size_t{3});
}

namespace {

/// Basic Latin for the text tests, two-level. A letter is a solid 4 x 6 block at row 2;
/// a digit is 6 wide with one clear column on each side; 'z' is empty.
std::shared_ptr<const shell::BitmapRange> text_latin() {
    Bytes b;
    for (uint32_t c = 0x21; c <= 0x7E; ++c) {
        const bool digit = c >= '0' && c <= '9';
        const Bytes head = {2, uint8_t(digit ? 5 : 3), 5};
        b.insert(b.end(), head.begin(), head.end());
        if (c == 'z') {
            b.insert(b.end(), {0, 23});                 // one clear run
        } else if (digit) {
            b.push_back(0);
            b.push_back(0);                             // 1 clear, then 4 filled and 2 clear by turns
            for (int y = 0; y < 6; ++y) {
                b.push_back(3);
                b.push_back(y == 5 ? 0 : 1);
            }
        } else {
            b.insert(b.end(), {255, 23});               // one filled run
        }
    }
    return shell::bitmap_range(std::move(b));
}

shell::BitmapFont text_font() {
    shell::BitmapFont f;
    f.height = 10;
    f.ranges[0] = text_latin();
    return f;
}

int alpha(const shell::ImagePixels& p, int x, int y) { return (*p.rgba)[(static_cast<size_t>(y) * p.width + x) * 4 + 3]; }

} // namespace

CM_TEST(shell_font, typed_text_keeps_its_line_breaks_only_when_asked) {
    CHECK(shell::font_text_chars("a\r\nb\tc", 512, true) == U"a\nb c");
    CHECK(shell::font_text_chars("a\nb") == U"a b");
}

CM_TEST(shell_font, bitmap_text_is_laid_out_with_the_fonts_own_room) {
    const shell::BitmapFont f = text_font();
    CHECK(f.ranges[0]->glyphs.ok);
    CHECK_EQ(shell::bitmap_font_gap(f), 2);   // a digit's two clear columns

    shell::BitmapText t;
    CHECK(shell::bitmap_text_draw(f, U"ab", t));
    CHECK_EQ(t.missing, size_t(0));
    CHECK_EQ(t.image.width, 2 + 4 + 2 + 4 + 2);     // margins, two letters, the gap
    CHECK_EQ(t.image.height, 2 + 10 + 2);
    CHECK_EQ(alpha(t.image, 0, 0), 0);              // clear around the ink
    CHECK_EQ(alpha(t.image, 2, 2 + 1), 0);          // the letter starts at row 2 of its line
    CHECK_EQ(alpha(t.image, 2, 2 + 2), 255);
    CHECK_EQ(alpha(t.image, 6, 2 + 2), 0);          // the gap
    CHECK_EQ(alpha(t.image, 8, 2 + 2), 255);
    CHECK_EQ(int((*t.image.rgba)[0]), 255);         // white, also where it is clear

    // Digits bring their own room: nothing is added between two of them.
    CHECK(shell::bitmap_text_draw(f, U"23", t));
    CHECK_EQ(t.image.width, 2 + 6 + 6 + 2);

    // A line break starts a new line; an empty one keeps its height.
    CHECK(shell::bitmap_text_draw(f, U"a\n\nb", t));
    CHECK_EQ(t.image.height, 2 + 30 + 2);
    CHECK_EQ(alpha(t.image, 2, 2 + 22), 255);
}

CM_TEST(shell_font, letters_a_bitmap_font_lacks_are_boxes_and_counted) {
    const shell::BitmapFont f = text_font();
    shell::BitmapText t;
    // An empty glyph, a range without a file, and a character of no range.
    CHECK(shell::bitmap_text_draw(f, U"az\u4E00\U0001F600", t));
    CHECK_EQ(t.missing, size_t(3));
    CHECK_EQ(shell::bitmap_text_note(t), std::string("3 letters are not in this font. They show as empty boxes."));
    CHECK(shell::bitmap_text_draw(f, U"z", t));
    CHECK_EQ(shell::bitmap_text_note(t), std::string("1 letter is not in this font. It shows as an empty box."));
    CHECK_EQ(alpha(t.image, 2, 2 + 2), 255);        // its edge
    CHECK_EQ(alpha(t.image, 3, 2 + 4), 0);          // clear inside
    CHECK(shell::bitmap_text_draw(f, U"a b", t));
    CHECK_EQ(shell::bitmap_text_note(t), std::string());

    // Nothing to draw.
    CHECK_FALSE(shell::bitmap_text_draw(f, U"", t));
    CHECK_FALSE(shell::bitmap_text_draw(f, U" \n ", t));

    // A font with no file that reads: every letter is a box, never a crash.
    shell::BitmapFont none;
    none.ranges[0] = shell::bitmap_range({2, 3, 5, 0x40, 1});
    CHECK_FALSE(none.ranges[0]->glyphs.ok);
    CHECK_FALSE(none.ranges[0]->glyphs.error.empty());
    CHECK(shell::bitmap_text_draw(none, U"abc", t));
    CHECK_EQ(t.missing, size_t(3));
}

CM_TEST(shell_font, accented_letters_stand_on_the_same_line) {
    shell::BitmapFont f = text_font();
    // Latin-1 counts its rows from its own highest glyph: here its letters end 3 rows lower.
    Bytes b;
    for (int i = 0; i < 94; ++i) b.insert(b.end(), {uint8_t(i == 0 ? 0 : 5), 3, 5, 255, 23});
    f.ranges[1] = shell::bitmap_range(std::move(b));
    CHECK(f.ranges[1]->glyphs.ok);
    CHECK_EQ(shell::bitmap_range_shift(f, 0), 0);
    CHECK_EQ(shell::bitmap_range_shift(f, 1), -3);
    CHECK_EQ(shell::bitmap_range_shift(f, 2), 0);   // no file
    CHECK_EQ(shell::bitmap_range_shift(f, 99), 0);
    shell::BitmapText t;
    CHECK(shell::bitmap_text_draw(f, U"e\u00E9", t));
    CHECK_EQ(t.image.height, 2 + 10 + 2);
    CHECK_EQ(alpha(t.image, 2, 2 + 2), 255);
    CHECK_EQ(alpha(t.image, 8, 2 + 2), 255);        // both start at row 2
    // Moved above its line (row 0 - 3): the picture grows and nothing is cut.
    CHECK(shell::bitmap_text_draw(f, U"\u00A1", t));
    CHECK_EQ(t.image.height, 2 + 13 + 2);
    CHECK_EQ(alpha(t.image, 2, 2), 255);
}

CM_TEST(shell_font, a_long_text_stays_inside_the_picture) {
    const shell::BitmapFont f = text_font();
    shell::BitmapText t;
    // One word with no space is broken; words move to the next line whole.
    CHECK(shell::bitmap_text_draw(f, std::u32string(2000, U'a'), t));
    CHECK(t.image.width <= shell::kBitmapTextSide);
    CHECK_EQ(t.image.height, 2 + 30 + 2);           // 682 letters a line
    CHECK_FALSE(t.cut);
    CHECK(shell::bitmap_text_draw(f, std::u32string(600, U'a') + U" " + std::u32string(600, U'b'), t));
    CHECK_EQ(t.image.width, 2 + 600 * 6 - 2 + 2);
    CHECK_EQ(t.image.height, 2 + 20 + 2);
    // More lines than the picture can be high.
    std::u32string lines;
    for (int i = 0; i < 1000; ++i) lines += U"a\n";
    CHECK(shell::bitmap_text_draw(f, lines, t));
    CHECK(t.cut);
    CHECK(t.image.height <= shell::kBitmapTextSide);
    CHECK_FALSE(shell::bitmap_text_note(t).empty());
}

CM_TEST(shell_font, a_small_view_takes_fewer_letters_a_page) {
    const auto latin = text_latin();
    const shell::GlyphPaging p = shell::glyph_paging(latin->glyphs, 14, 5);
    CHECK_EQ(p.cols, 14);
    CHECK_EQ(p.per_page, size_t(70));
    CHECK_EQ(p.pages, size_t(2));
}

CM_TEST(shell_font, a_text_asks_for_the_ranges_it_needs) {
    CHECK(shell::bitmap_text_slots(U"") == std::vector<int>({0}));
    CHECK(shell::bitmap_text_slots(U"\u00E9 \u4E00\u4E01 \U0001F600") == std::vector<int>({0, 1, 10}));
}
