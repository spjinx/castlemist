/// @file
/// @brief Tools > Books (castlemist/ui/shell_books.h): the list, the search, the pages and what is
///        asked of the app, over a made-up archive.

#include "book_fixture.h"
#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_books.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = BookTool;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

struct Source : ContentTreeSource {
    test::BookContent content;
    Source() { texts = test::BookContent::texts(); }
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

struct FakeApp {
    bool open = true;
    uint64_t archive = 1;
    std::vector<uint32_t> objects_opened;

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.file = [](Gw2Dat*, uint32_t) { return std::vector<uint8_t>(); };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects_opened.push_back(id.offset); };
        return h;
    }
};

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += std::to_string(t.row(i).id) + " ";
    return out;
}

struct Opened {
    FakeApp app;
    Tool tool{app.host()};
    Opened() {
        tool.start();
        CHECK(pump_until([&] { return !tool.busy(); }));
    }
};

} // namespace

CM_TEST(shell_books, lists_by_title_the_ones_to_read_first) {
    Opened o;
    // Two of five have no text: only the readable ones, from A to Z.
    CHECK(o.tool.readable_only());
    CHECK_EQ(rows(o.tool), std::string("3 4 7 "));
    CHECK_EQ(o.tool.status(), std::string("3 of 5 books \xC2\xB7 2 cannot be read"));
    o.tool.only_readable(false);
    CHECK_EQ(rows(o.tool), std::string("3 4 7 5 9 "));
    CHECK_EQ(o.tool.row(0).title, std::string("A History, in Parts"));
    CHECK_EQ(o.tool.row(0).pages, std::string("1"));
    CHECK_EQ(o.tool.row(3).title, std::string("Locked (text 9)"));
    CHECK(o.tool.row(3).locked);
    CHECK_EQ(o.tool.row(3).pages, std::string());
    CHECK(o.tool.row(99).title.empty());
    CHECK_FALSE(o.tool.paper().valid());   // this archive has none
}

CM_TEST(shell_books, finds_titles_words_numbers_and_links) {
    Opened o;
    o.tool.search("snow");
    CHECK_EQ(rows(o.tool), std::string("7 "));
    CHECK_EQ(o.tool.picked().title, std::string("Snow"));
    CHECK(o.tool.picked().wiki.kind == WikiKind::Book);
    CHECK_EQ(o.tool.picked().wiki.number, 7u);
    CHECK_EQ(o.tool.picked().wiki.name, std::string("Snow"));
    o.tool.search("PART");   // book 3 in its title
    CHECK_EQ(rows(o.tool), std::string("3 "));
    o.tool.search("then stopped");   // only in the text; the marks do not count
    CHECK_EQ(rows(o.tool), std::string("7 "));
    o.tool.search("4");
    CHECK_EQ(rows(o.tool), std::string("4 "));
    o.tool.search(chat::encode_id(0x02, 60));
    CHECK_EQ(rows(o.tool), std::string("7 "));
    o.tool.search(chat::encode_id(0x02, 63));
    CHECK_EQ(rows(o.tool), std::string());
    CHECK_EQ(o.tool.empty_text(), std::string("No book has the name of this item."));
    CHECK_FALSE(o.tool.picked().any);
    o.tool.search("nothing like it");
    CHECK_EQ(o.tool.empty_text(), std::string("Nothing matches."));
    o.tool.search("");
    CHECK_EQ(rows(o.tool), std::string("3 4 7 "));
}

CM_TEST(shell_books, titles_come_before_texts) {
    BookShelf shelf;
    for (const uint32_t id : {1u, 2u, 3u}) shelf.books.list.push_back({.id = id});
    shelf.texts.resize(3);
    shelf.titles = {"a", "b storm", "c"};
    shelf.words = {"a storm came", "", "calm 2"};
    shelf.by_title = {0, 1, 2};
    CHECK(view_books(shelf, {parse_link_search("storm"), false}, {}) == (std::vector<uint32_t>{1, 0}));
    CHECK(view_books(shelf, {parse_link_search("2"), false}, {}) == (std::vector<uint32_t>{1, 2}));   // the number first
}

CM_TEST(shell_books, shows_the_book_picked) {
    Opened o;
    o.tool.search("7");
    const Tool::Picked& p = o.tool.picked();
    CHECK_EQ(p.line, std::string("Book 7 \xC2\xB7 1 page"));
    CHECK_EQ(p.achievement, std::string("Reading it counts for the achievement \"Reader\" (90)."));
    CHECK_EQ(p.item, std::string("Item 60 has the same name."));
    CHECK_EQ(p.link, chat::encode_id(0x02, 60));
    CHECK_EQ(o.tool.text(), std::string("Snow\n\nThe first snow fell.\nWe ran.\n\nThen it stopped."));
    CHECK(o.tool.page_words().find("We ran.") != std::string::npos);
    CHECK_EQ(o.tool.ink(2).w, 840);
    o.tool.open_object();
    CHECK(o.app.objects_opened == (std::vector<uint32_t>{0}));
    o.tool.search("ash");
    CHECK_EQ(o.tool.page_pictures().size(), size_t(1));
}

CM_TEST(shell_books, a_book_without_text_says_why) {
    Opened o;
    o.tool.only_readable(false);
    o.tool.pick(3);
    CHECK_EQ(o.tool.picked().no_text, std::string("Locked (text 9)"));
    CHECK_EQ(o.tool.picked().pages, size_t(0));
    CHECK(o.tool.text().empty());
    CHECK_EQ(o.tool.ink(1).w, 0);
    o.tool.turn(1);
    CHECK_EQ(o.tool.picked().page, size_t(0));
}

namespace {
// One long book in place of the archive's.
struct Long : Source {
    Long() {
        texts.read = [](uint32_t) {
            std::vector<std::wstring> all(12, L"x");
            all[2].clear();
            for (int i = 0; i < 100; ++i) all[2] += (i == 70 ? L"The needle." : L"Hay.") + std::wstring(L"\n\n");
            std::vector<uint8_t> b{'s', 't', 'r', 's'};
            for (const std::wstring& t : all) {
                const size_t len = 6 + t.size() * 2;
                for (const uint8_t v : {uint8_t(len), uint8_t(len >> 8), uint8_t(0), uint8_t(0), uint8_t(16), uint8_t(0)}) b.push_back(v);
                for (const wchar_t c : t) b.push_back(uint8_t(c)), b.push_back(uint8_t(c >> 8));
            }
            return b;
        };
    }
};
} // namespace

CM_TEST(shell_books, pages_turn_and_a_word_opens_its_page) {
    FakeApp app;
    Tool::Host host = app.host();
    host.source = [] { return std::make_unique<Long>(); };
    Tool tool(std::move(host));
    unsigned seen = 0;
    tool.on_change = [&](unsigned c) { seen |= c; };
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    tool.search("7");
    CHECK_EQ(tool.picked().page, size_t(0));
    CHECK(tool.picked().pages >= 7);
    seen = 0;
    tool.turn(-1);
    CHECK_EQ(seen, 0u);   // there is none before the first
    tool.turn(1);
    CHECK_EQ(seen, unsigned(Tool::Page));
    CHECK_EQ(tool.picked().page, size_t(1));
    tool.turn(1000);
    CHECK_EQ(tool.picked().page, tool.picked().pages - 1);
    tool.search("needle");
    CHECK(tool.picked().page > 0);
    CHECK(tool.page_words().find("needle") != std::string::npos);
}

CM_TEST(shell_books, needs_an_archive_and_reads_the_next_one) {
    FakeApp app;
    app.open = false;
    Tool tool(app.host());
    tool.start();
    CHECK_FALSE(tool.busy());
    CHECK_EQ(tool.empty_text(), std::string("Open Gw2.dat first (File menu). The books are read from it."));
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return tool.row_count() > 0 && !tool.busy(); }));
}

CM_TEST(shell_books, a_star_brings_its_book_back) {
    Opened o;
    CHECK_EQ(o.tool.picked_thing()->id, int64_t{3});
    o.tool.search("snow");
    o.tool.show_favorite("book", 4);   // the search leaves it out
    CHECK_EQ(o.tool.picked_thing()->id, int64_t{4});
    CHECK_EQ(rows(o.tool), std::string("3 4 7 "));
    CHECK(o.tool.typed().empty());
    o.tool.show_favorite("book", 5);   // one that cannot be read
    CHECK_EQ(o.tool.picked_thing()->id, int64_t{5});
    CHECK_FALSE(o.tool.readable_only());
    o.tool.show_favorite("book", 1234);
    CHECK_EQ(o.tool.status(), std::string("Book 1234 is not in your game files any more."));
    o.tool.pick(0);
    CHECK(o.tool.status().starts_with("5"));
}

CM_TEST(shell_books, a_page_that_turns_has_a_sound) {
    std::mutex lock;
    std::vector<uint32_t> asked;
    int played = 0, loudest = 0;
    std::vector<bool> kept;
    FakeApp app;
    Tool::Host h = app.host();
    h.sound = [&](Gw2Dat*, uint32_t file) {
        const std::lock_guard hold(lock);
        asked.push_back(file);
        snd::Pcm p;
        p.channels = 1, p.sampleRate = 1000, p.samples = {1000, -1000};
        return p;
    };
    h.play = [&](snd::Pcm&& p) { ++played, loudest = p.samples.front(); };
    h.source = [] { return std::make_unique<Long>(); };
    h.page_sound = [] { return true; };
    h.keep_page_sound = [&](bool on) { kept.push_back(on); };
    Tool t(h);
    t.start();
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK(t.page_sound());
    t.search("7");
    CHECK(t.picked().pages >= 2);
    CHECK_EQ(played, 0);   // a book that opens makes no sound
    int turns = 0;
    for (int i = 0; i < 6; ++i) {
        t.turn(i % 2 ? -1 : 1);
        ++turns;
        CHECK(pump_until([&] { return played == turns; }));
    }
    for (size_t i = 1; i < asked.size(); ++i) CHECK(asked[i] != asked[i - 1]);
    for (const uint32_t f : asked) CHECK(std::ranges::count(Tool::page_sounds(), f) == 1);
    CHECK_EQ(loudest, 500);
    t.set_page_sound(false);
    CHECK(kept == std::vector<bool>{false});
    t.turn(1);
    CHECK_EQ(asked.size(), size_t(turns));
}
