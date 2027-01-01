/// @file
/// @brief Real-data checks for the in-game books (castlemist/format/books.h): how many can be read,
///        and that the game's own font and paper make their pages.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/book_text.h"
#include "castlemist/format/books.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/book_pages.h"
#include "castlemist/ui/shell_web.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::book;

namespace {

struct Loaded {
    Books books;
    std::vector<BookText> texts;
    std::vector<uint8_t> paper, font;
};

const Loaded& loaded() {
    static const Loaded all = [] {
        const char* path = std::getenv("GW2_TEST_DAT");
        Loaded l;
        if (test::gate_data_free() || !path || !std::filesystem::exists(path)) return l;
        Gw2Dat dat;
        load_dat_file(dat, path);
        const auto start = std::chrono::steady_clock::now();
        const auto ms = [&] {
            return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        };
        const auto file = [&](uint32_t id) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, id);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        };
        l.books = load_books(file);
        const long long packs = ms();
        const cmap::TextSource source = cmap::text_source_of(dat);
        l.texts = read_books(l.books.list, source);
        const long long texts = ms();
        find_book_items(l.books, l.texts, source);
        l.paper = file(kPaperFile), l.font = file(kFontFile);
        std::printf("  packs in %lld ms, texts in %lld ms, items in %lld ms\n", packs, texts - packs, ms() - texts);
        return l;
    }();
    if (all.books.list.empty() && all.books.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

} // namespace

CM_TEST(books_dat, nearly_all_can_be_read) {
    const Loaded& l = loaded();
    size_t titles = 0, readable = 0, items = 0, achievements = 0;
    for (size_t i = 0; i < l.texts.size(); ++i) {
        titles += !l.texts[i].title.empty(), readable += l.texts[i].readable();
        items += l.texts[i].item != 0, achievements += l.books.list[i].achievement != 0;
    }
    std::printf("  %zu books, %zu titles, %zu readable, %zu items, %zu achievements\n", l.texts.size(), titles, readable, items, achievements);
    CHECK(l.texts.size() >= 1047);
    CHECK(titles >= 1030);
    CHECK(readable >= 1043);
    CHECK(items >= 90);
    CHECK(achievements >= 20);
    // Each has a number of its own.
    CHECK(std::ranges::adjacent_find(l.books.list, {}, &Book::id) == l.books.list.end());
}

CM_TEST(books_dat, no_mark_of_the_game_is_left) {
    const Loaded& l = loaded();
    size_t pictures = 0;
    for (const BookText& t : l.texts) {
        for (const char* mark : {"[lbracket]", "[rbracket]", "<c", "</c>", "<br", "%str", "[null]"}) CHECK(t.text.find(mark) == std::string::npos);
        for (const Block& b : read_book_text(t.text))
            if (b.kind == Block::Kind::Picture) {
                ++pictures;
                CHECK(b.url.starts_with("https://"));
            }
    }
    CHECK(pictures >= 6);
}

CM_TEST(books_dat, the_games_font_and_paper_make_the_pages) {
    const Loaded& l = loaded();
    ui::shell::ImagePixels paper;
    std::string why;
    CHECK(ui::shell::web_decode_image(l.paper.data(), l.paper.size(), paper, why));
    CHECK_EQ(paper.width, static_cast<int>(ui::kPaperWidth));
    CHECK_EQ(paper.height, static_cast<int>(ui::kPaperHeight));
    const ui::BookPress press(l.font);
    CHECK(press.own_font());
    size_t pages = 0, longest = 0;
    for (const BookText& t : l.texts) {
        if (!t.readable()) continue;
        const auto blocks = read_book_text(t.text);
        const auto made = press.lay(blocks);
        pages += made->count(), longest = std::max(longest, made->count());
        // Every letter of the text is on a page.
        size_t in = 0, out = 0;
        const auto letters = [](const std::string& s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return c != ' ' && c != '\n'; })); };
        for (const Block& b : blocks)
            if (b.kind != Block::Kind::Picture) in += letters(b.words());
        for (size_t p = 0; p < made->count(); ++p) out += letters(made->words(p));
        CHECK_EQ(in, out);
    }
    std::printf("  %zu pages, the longest book %zu\n", pages, longest);
    CHECK(pages > 1500);
    CHECK(longest < 40);
}
