/// @file
/// @brief Real-data checks for the font viewers (castlemist/ui/shell_font.h).
///
/// Finds the fonts through the index (the "ttf", "otf", "woff", "woff2" and "eot"
/// entries, and the packfile with an AFNT chunk), so it needs GW2_TEST_INDEX_DB as
/// well as Gw2.dat, and skips without them. Every outline font is opened from memory
/// and drawn: a sample line and every page of its character grid. The font table is
/// read and every file it names is opened: a glyph file must read to its last byte
/// and hold as many glyphs as its range has characters. It prints what it finds; the
/// checks are what must hold in any archive revision.
///
/// CM_FONT_SHOTS=<dir> also writes pictures of what the viewer draws: t12-1 and t12-2
/// (the largest TrueType font's sample lines and character grid), t12-3 (the first
/// page of the largest glyph file) and t12-4 (a Basic Latin glyph file).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/ui/shell_font.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace gw2 = castlemist::test::gw2;
namespace font = castlemist::format::font;
using namespace castlemist::ui::shell;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

struct TestIndex {
    explicit TestIndex(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        std::string err;
        const std::string s(idx);
        if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        db::bind_archive(db::archive_identity_of(dat).to_string());
        std::string why;
        if (!db::usable_for_archive(&why)) {
            close();
            castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
        }
    }
    ~TestIndex() { close(); }
    static void close() {
        db::close();
        db::bind_archive("");
    }
};

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

std::vector<uint8_t> base_bytes(Gw2Dat& dat, uint32_t base) {
    uint32_t row = 0;
    if (!mft_row_of_base_id(dat, base, row)) return {};
    try {
        return gw2::row_bytes(dat, row);
    } catch (const std::exception&) {
        return {};
    }
}

// ---- pictures: the layers as the card shows them, on the dark theme's colours ----

struct Canvas {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    Canvas(int width, int height) : w(width), h(height), rgba(size_t(width) * height * 4) {
        for (size_t i = 0; i < rgba.size(); i += 4) {
            rgba[i] = 0x15;
            rgba[i + 1] = 0x17;
            rgba[i + 2] = 0x1c;
            rgba[i + 3] = 255;
        }
    }
    /// @p layer (white, coverage as alpha) in colour @p rgb at (@p x, @p y).
    void tint(const ImagePixels& layer, int x, int y, uint32_t rgb) {
        if (!layer.valid()) return;
        const uint8_t c[3] = {uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb)};
        for (int yy = 0; yy < layer.height && y + yy < h; ++yy)
            for (int xx = 0; xx < layer.width && x + xx < w; ++xx) {
                const unsigned a = (*layer.rgba)[(size_t(yy) * layer.width + xx) * 4 + 3];
                uint8_t* p = &rgba[(size_t(y + yy) * w + x + xx) * 4];
                for (int k = 0; k < 3; ++k) p[k] = uint8_t((p[k] * (255 - a) + c[k] * a + 127) / 255);
            }
    }
    ImagePixels pixels() const {
        ImagePixels p;
        p.width = w;
        p.height = h;
        p.rgba = std::make_shared<std::vector<uint8_t>>(rgba);
        return p;
    }
};

void save_shot(const ImagePixels& image, const char* name) {
    const char* dir = std::getenv("CM_FONT_SHOTS");
    if (!dir || !*dir || !image.valid()) return;
    const std::string s = std::string(dir) + "\\" + name;
    std::string why;
    if (font_save_png(image, std::wstring(s.begin(), s.end()), why)) std::printf("[font] wrote %s (%d x %d)\n", s.c_str(), image.width, image.height);
    else std::printf("[font] did not write %s: %s\n", s.c_str(), why.c_str());
}

} // namespace

CM_TEST(shell_font_dat, every_outline_font_opens_from_memory_and_draws) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    std::vector<uint32_t> bases;
    for (const char* type : {"ttf", "otf", "woff", "woff2", "eot"}) {
        const std::vector<uint32_t> found = db::query_base_ids(type, "", 0, false, false, 100000);
        std::printf("[font] %zu %s file(s)\n", found.size(), type);
        bases.insert(bases.end(), found.begin(), found.end());
    }
    CHECK(!bases.empty());
    const std::u32string line = font_text_chars("The quick brown fox jumps over the lazy dog 0123456789");
    uint32_t shot_base = 0;
    size_t shot_size = 0;
    for (uint32_t base : bases) {
        const std::vector<uint8_t> bytes = base_bytes(dat, base);
        CHECK(!bytes.empty());
        CHECK(font_doc_of(bytes.data(), bytes.size()) == FontDoc::Outline);
        const auto t0 = std::chrono::steady_clock::now();
        const FontOpened f = font_open(bytes.data(), bytes.size());
        const double opened = ms_since(t0);
        std::printf("[font] base %u, %zu bytes: %s | %s | opened in %.1f ms%s%s\n", base, bytes.size(), font_title(f).c_str(),
                    font_summary(f).c_str(), opened, f.error.empty() ? "" : " | ", f.error.c_str());
        CHECK(f.font != nullptr);
        if (!f.font) continue;
        CHECK(f.info.glyphs > 0);
        CHECK(!f.info.chars.empty());
        const std::string notice = font_notice(f);
        if (!notice.empty()) std::printf("[font]   notice: %s\n", notice.c_str());

        // A line of text; a character no font maps is counted as missing, not replaced.
        ImagePixels drawn;
        int missing = -1;
        CHECK(font_draw_line(*f.font, line, 28.0f, 1200, drawn, &missing));
        CHECK(drawn.valid());
        CHECK(missing >= 0);
        const std::u32string none = {char32_t(0x10FFFD)};
        CHECK(font_draw_line(*f.font, none, 28.0f, 1200, drawn, &missing));
        CHECK_EQ(missing, 1);
        // Every character the font maps has a glyph: none of them counts as missing.
        const std::u32string own(f.info.chars.begin(), f.info.chars.begin() + std::min<size_t>(f.info.chars.size(), 400));
        CHECK(font_draw_line(*f.font, own, 20.0f, 8192, drawn, &missing));
        CHECK_EQ(missing, 0);
        // A text much longer than the picture still draws, at the biggest size of a 200 % screen.
        const std::u32string far_text(512, static_cast<char32_t>(own[own.size() / 2]));
        CHECK(font_draw_line(*f.font, far_text, 128.0f, 1200, drawn, &missing));
        ImagePixels near_text;
        CHECK(font_draw_line(*f.font, far_text.substr(0, 60), 128.0f, 1200, near_text, &missing));
        if (drawn.width == near_text.width) CHECK(*drawn.rgba == *near_text.rgba);

        // Every page of the grid.
        const size_t pages = font_grid_pages(f.info.chars.size());
        for (size_t page = 0; page < pages; ++page) {
            const size_t first = page * kFontGridPage;
            const size_t count = std::min(kFontGridPage, f.info.chars.size() - first);
            const FontGrid grid = font_grid_layout(count, 900, 1.0f);
            ImagePixels glyphs, frame;
            CHECK(font_draw_grid(*f.font, f.info.chars.data() + first, count, grid, 1.0f, glyphs, frame));
            CHECK(glyphs.valid());
            CHECK_EQ(glyphs.width, grid.width);
            CHECK_EQ(frame.height, grid.height);
            // Some ink landed.
            size_t ink = 0;
            if (glyphs.valid())
                for (size_t i = 3; i < glyphs.rgba->size(); i += 4) ink += (*glyphs.rgba)[i] != 0;
            CHECK(ink > 0);
        }
        if (f.format == font::FontFormat::TrueType && bytes.size() > shot_size) {
            shot_size = bytes.size();
            shot_base = base;
        }
    }

    if (shot_base && std::getenv("CM_FONT_SHOTS")) {
        const std::vector<uint8_t> bytes = base_bytes(dat, shot_base);
        const FontOpened f = font_open(bytes.data(), bytes.size());
        if (f.font) {
            std::printf("[font] pictures of base %u\n", shot_base);
            Canvas sample(1000, 330);
            int y = 14;
            for (float size : {14.0f, 20.0f, 28.0f, 40.0f, 64.0f}) {
                ImagePixels p;
                if (font_draw_line(*f.font, line, size, 960, p)) sample.tint(p, 20, y, 0xe6e8ee);
                y += p.height + 8;
            }
            save_shot(sample.pixels(), "t12-1-base62-sample.png");
            const size_t count = std::min(kFontGridPage, f.info.chars.size());
            const FontGrid grid = font_grid_layout(count, 960, 1.0f);
            ImagePixels glyphs, frame;
            if (font_draw_grid(*f.font, f.info.chars.data(), count, grid, 1.0f, glyphs, frame)) {
                Canvas page(grid.width + 40, grid.height + 40);
                page.tint(frame, 20, 20, 0x9aa1b2);
                page.tint(glyphs, 20, 20, 0xe6e8ee);
                save_shot(page.pixels(), "t12-2-base62-grid.png");
            }
        }
    }
}

CM_TEST(shell_font_dat, the_font_table_reads_and_every_glyph_file_matches_its_range) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    const std::vector<uint32_t> tables = db::packfiles_with_chunk("AFNT", 0);
    std::printf("[font] %zu packfile(s) with an AFNT v0 chunk\n", tables.size());
    CHECK(!tables.empty());
    if (tables.empty()) return;
    const std::vector<uint8_t> table_bytes = base_bytes(dat, tables[0]);
    CHECK(font_doc_of(table_bytes.data(), table_bytes.size()) == FontDoc::Table);
    const font::AfntTable table = font::read_afnt(table_bytes.data(), table_bytes.size());
    CHECK(table.ok);
    if (!table.ok) {
        std::printf("[font] the table did not read: %s\n", table.error.c_str());
        return;
    }
    std::printf("[font] base %u, %zu bytes: %s\n", tables[0], table_bytes.size(), font_table_summary(table).c_str());
    CHECK(!table.fonts.empty());
    std::map<int, int> groups;
    for (const font::AfntFont& f : table.fonts) ++groups[f.group];
    for (const auto& [group, n] : groups) std::printf("[font]   group %d: %d fonts\n", group, n);
    // A table cut anywhere gives a reason or fewer fonts, never a crash.
    for (size_t cut = 0; cut < table_bytes.size(); cut += 97) {
        const font::AfntTable t = font::read_afnt(table_bytes.data(), cut);
        CHECK(!t.ok || t.fonts.size() <= table.fonts.size());
    }

    const std::vector<uint32_t> ids = font_table_files(table);
    size_t good = 0, textures = 0, missing = 0, wrong_count = 0;
    std::vector<std::string> odd;
    uint32_t largest_base = 0, latin_base = 0;
    size_t largest_size = 0;
    std::map<int, size_t> per_slot;
    for (uint32_t id : ids) {
        const std::vector<uint32_t> found = db::query_base_ids("", "", id, true, true, 1);
        if (found.empty()) {
            ++missing;
            odd.push_back("file " + std::to_string(id) + ": not in the archive");
            continue;
        }
        const uint32_t base = found[0];
        const std::vector<uint8_t> bytes = base_bytes(dat, base);
        const font::AfntUse use = font::afnt_use_of(table, id);
        CHECK(!use.fonts.empty());
        std::shared_ptr<const font::GlyphFile> glyphs;
        const FontDoc doc = font_doc_of(bytes.data(), bytes.size(), &glyphs);
        if (doc != FontDoc::Glyphs || !glyphs) {
            const std::string tag = gw2::type_tag(bytes);
            if (tag.rfind("ATE", 0) == 0 || tag.rfind("ATT", 0) == 0) ++textures;
            const font::GlyphFile tried = font::read_glyph_file(bytes.data(), bytes.size());
            odd.push_back("base " + std::to_string(base) + " (file " + std::to_string(id) + ", " + std::to_string(bytes.size()) +
                          " bytes, starts " + tag + "): " + (tried.ok ? "glyph count fits no range" : tried.error));
            continue;
        }
        const GlyphPlace place = glyph_place(*glyphs, use);
        if (place.slot < 0 || glyphs->glyphs.size() != font::afnt_range_size(place.slot)) {
            ++wrong_count;
            odd.push_back("base " + std::to_string(base) + ": " + std::to_string(glyphs->glyphs.size()) + " glyphs, the table says slot " +
                          std::to_string(use.slot));
            continue;
        }
        ++good;
        ++per_slot[place.slot];
        // The first and last page draw.
        const GlyphPaging paging = glyph_paging(*glyphs);
        CHECK(paging.pages >= 1);
        ImagePixels page;
        CHECK(glyph_page_image(bytes.data(), bytes.size(), *glyphs, paging, 0, page));
        CHECK(page.valid());
        CHECK(page.width <= 2048 && page.height <= 2048);
        CHECK(glyph_page_image(bytes.data(), bytes.size(), *glyphs, paging, paging.pages - 1, page));
        if (bytes.size() > largest_size) {
            largest_size = bytes.size();
            largest_base = base;
        }
        if (place.slot == 0 && !latin_base && glyphs->cell_height >= 24) latin_base = base;
    }
    std::printf("[font] %zu files named: %zu glyph files read whole and match their range, %zu textures, %zu not in the archive, "
                "%zu with another glyph count, %zu odd in all\n",
                ids.size(), good, textures, missing, wrong_count, odd.size());
    for (const auto& [slot, n] : per_slot)
        std::printf("[font]   slot %2d %-36s %s: %zu files\n", slot, font::afnt_range(slot).name, font::afnt_range_label(slot).c_str(), n);
    for (const std::string& s : odd) std::printf("[font]   odd: %s\n", s.c_str());
    CHECK(good > 0);
    // Nearly all: an archive may hold a file in a packing this reader does not know.
    CHECK(odd.size() * 20 <= ids.size());

    // The largest file, as the viewer opens it: told apart and read, cut into pages,
    // the first page drawn. Then every page.
    if (largest_base) {
        const std::vector<uint8_t> bytes = base_bytes(dat, largest_base);
        auto t0 = std::chrono::steady_clock::now();
        std::shared_ptr<const font::GlyphFile> glyphs;
        CHECK(font_doc_of(bytes.data(), bytes.size(), &glyphs) == FontDoc::Glyphs);
        const double read_ms = ms_since(t0);
        if (!glyphs) return;
        t0 = std::chrono::steady_clock::now();
        const GlyphPaging paging = glyph_paging(*glyphs);
        ImagePixels first;
        CHECK(glyph_page_image(bytes.data(), bytes.size(), *glyphs, paging, 0, first));
        const double page_ms = ms_since(t0);
        t0 = std::chrono::steady_clock::now();
        for (size_t page = 1; page < paging.pages; ++page) {
            ImagePixels p;
            CHECK(glyph_page_image(bytes.data(), bytes.size(), *glyphs, paging, page, p));
        }
        const double rest_ms = ms_since(t0);
        std::vector<int> fonts;
        font::AfntUse use;
        for (uint32_t id : ids) {
            const std::vector<uint32_t> found = db::query_base_ids("", "", id, true, true, 1);
            if (!found.empty() && found[0] == largest_base) use = font::afnt_use_of(table, id);
        }
        const GlyphPlace place = glyph_place(*glyphs, use);
        std::printf("[font] largest glyph file: base %u, %zu bytes: %s\n", largest_base, bytes.size(), glyph_file_summary(*glyphs).c_str());
        std::printf("[font]   %s %s, %s\n", glyph_range_name(place).c_str(), glyph_range_codes(place).c_str(), glyph_fonts_label(place).c_str());
        std::printf("[font]   %s; page image %d x %d\n", glyph_page_label(place, paging, glyphs->glyphs.size(), 0).c_str(), first.width, first.height);
        std::printf("[font]   read and checked in %.0f ms, first page drawn in %.1f ms, the other %zu pages in %.0f ms\n", read_ms, page_ms,
                    paging.pages - 1, rest_ms);
        save_shot(first, "t12-3-base720324-page1.png");
    }
    if (latin_base) {
        const std::vector<uint8_t> bytes = base_bytes(dat, latin_base);
        std::shared_ptr<const font::GlyphFile> glyphs;
        if (font_doc_of(bytes.data(), bytes.size(), &glyphs) == FontDoc::Glyphs && glyphs) {
            ImagePixels page;
            if (glyph_page_image(bytes.data(), bytes.size(), *glyphs, glyph_paging(*glyphs), 0, page)) {
                std::printf("[font] latin glyph file: base %u, %zu bytes: %s\n", latin_base, bytes.size(), glyph_file_summary(*glyphs).c_str());
                save_shot(page, "t12-4-latin-glyphs.png");
            }
        }
    }
}

CM_TEST(shell_font_dat, a_cut_off_glyph_file_or_font_gives_a_reason) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    // The first TrueType font, cut at many lengths: it opens or says why, never crashes.
    const std::vector<uint32_t> ttf = db::query_base_ids("ttf", "", 0, false, false, 1);
    if (!ttf.empty()) {
        const std::vector<uint8_t> bytes = base_bytes(dat, ttf[0]);
        size_t opened = 0, refused = 0;
        for (size_t cut = 0; cut < bytes.size(); cut += std::max<size_t>(1, bytes.size() / 40)) {
            const FontOpened f = font_open(bytes.data(), cut);
            if (f.font) ++opened;
            else {
                ++refused;
                CHECK(!f.error.empty());
            }
        }
        std::printf("[font] base %u cut at 40 lengths: %zu refused with a reason, %zu still opened\n", ttf[0], refused, opened);
        CHECK(refused > 0);
    }
    // A glyph file cut short: the reader says where it ended.
    const std::vector<uint32_t> tables = db::packfiles_with_chunk("AFNT", 0);
    if (tables.empty()) return;
    const std::vector<uint8_t> table_bytes = base_bytes(dat, tables[0]);
    const font::AfntTable table = font::read_afnt(table_bytes.data(), table_bytes.size());
    if (!table.ok || table.fonts.empty() || !table.fonts[0].files[0]) return;
    const std::vector<uint32_t> found = db::query_base_ids("", "", table.fonts[0].files[0], true, true, 1);
    if (found.empty()) return;
    const std::vector<uint8_t> bytes = base_bytes(dat, found[0]);
    const font::GlyphFile whole = font::read_glyph_file(bytes.data(), bytes.size());
    CHECK(whole.ok);
    size_t refused = 0;
    for (size_t cut = 1; cut < bytes.size(); cut += 7) {
        const font::GlyphFile f = font::read_glyph_file(bytes.data(), cut);
        if (!f.ok) {
            ++refused;
            CHECK(!f.error.empty());
        }
        CHECK(font_doc_of(bytes.data(), cut) != FontDoc::Table);
    }
    std::printf("[font] base %u cut every 7 bytes: %zu cuts refused with a reason\n", found[0], refused);
    CHECK(refused > 0);
}

CM_TEST(shell_font_dat, every_bitmap_font_draws_typed_text) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    const std::vector<uint32_t> tables = db::packfiles_with_chunk("AFNT", 0);
    CHECK(!tables.empty());
    if (tables.empty()) return;
    const std::vector<uint8_t> table_bytes = base_bytes(dat, tables[0]);
    const font::AfntTable table = font::read_afnt(table_bytes.data(), table_bytes.size());
    CHECK(table.ok);
    const std::u32string latin = U"The quick brown fox jumps over the lazy dog, \"0123456789\"!\nWAVE Tyrol (Illinois) 2.50";
    const std::u32string mixed = U"H\u00E9llo Stra\u00DFe \u010Desk\u00FD \u0395\u03BB\u03BB\u03AC\u03B4\u03B1 \u041F\u0440\u0438\u0432\u0435\u0442\n"
                                 U"\u3053\u3093\u306B\u3061\u306F \u4F60\u597D \uD55C\uAD6D\uC5B4 \u201Cok\u201D \U0001F600";
    std::map<uint32_t, std::shared_ptr<const BitmapRange>> read;
    std::map<int, int> gaps;
    std::map<size_t, int> missing;
    size_t glyphs = 0, unread = 0;
    for (size_t i = 0; i < table.fonts.size(); ++i) {
        BitmapFont f;
        f.height = table.fonts[i].height;
        for (int s = 0; s < font::kAfntSlots; ++s) {
            const uint32_t id = table.fonts[i].files[static_cast<size_t>(s)];
            if (!id) continue;
            auto& range = read[id];
            if (!range) {
                const std::vector<uint32_t> found = db::query_base_ids("", "", id, true, true, 1);
                range = bitmap_range(found.empty() ? std::vector<uint8_t>{} : base_bytes(dat, found[0]));
                if (range->glyphs.ok) glyphs += range->glyphs.glyphs.size();
                else {
                    ++unread;
                    std::printf("[font]   file %u: %s\n", id, range->glyphs.error.c_str());
                    CHECK(!range->glyphs.error.empty());
                }
            }
            f.ranges[static_cast<size_t>(s)] = range;
        }
        ++gaps[bitmap_font_gap(f)];
        BitmapText t;
        CHECK(bitmap_text_draw(f, latin, t));
        CHECK_EQ(t.missing, size_t(0));   // every font has all of Basic Latin
        CHECK_FALSE(t.cut);
        if (i == 35 || i == 91) save_shot(t.image, i == 35 ? "text-font35.png" : "text-font91.png");
        CHECK(bitmap_text_draw(f, mixed, t));
        CHECK(t.missing >= 1);            // the last character is in no range
        ++missing[t.missing];
        if (i == 35 || i == 91) save_shot(t.image, i == 35 ? "text-font35-mixed.png" : "text-font91-mixed.png");
    }
    std::printf("[font] %zu fonts drew typed text; %zu glyph files, %zu read, %zu glyphs\n", table.fonts.size(), read.size(),
                read.size() - unread, glyphs);
    for (const auto& [gap, n] : gaps) std::printf("[font]   letter gap %d: %d fonts\n", gap, n);
    for (const auto& [m, n] : missing) std::printf("[font]   mixed text, %zu missing: %d fonts\n", m, n);
    CHECK(unread * 20 <= read.size());
}
