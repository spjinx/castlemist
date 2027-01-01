/// @file
/// @brief Tools > All about it without its window (castlemist/ui/shell_one_page.h): the way back and
///        forward, the search, long sections and what a click does. The app is a made-up one.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_one_page.h"
#include "castlemist/ui/shell_windows.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = OnePageTool;
using Opens = OneRow::Opens;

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

struct NoPacks : ContentTreeSource {
    std::vector<uint8_t> read_pack(uint32_t) override { throw std::runtime_error("no such pack"); }
};

PageThing item(int64_t id) { return {favorite::kItem, id}; }

struct FakeApp {
    bool open = true;
    uint64_t archive = 1;
    std::atomic<int> made{0}, drawn{0}, side{0};
    std::vector<uint32_t> files_opened, maps_opened;
    std::vector<PageThing> windows_opened;
    std::vector<uint32_t> objects_opened;

    // Item 1 has one long section and one row of each sort; the others an empty page.
    OnePage make(const PageThing& thing) {
        ++made;
        OnePage p;
        p.thing = thing;
        p.there = true;
        p.title = "Thing " + std::to_string(thing.id);
        if (thing.id != 1) return p;
        p.home = "Recipes";
        p.picture = 500;
        OneSection many;
        many.kind = OneSection::Kind::For;
        many.title = "What it is for";
        many.more = 5;
        for (int i = 0; i < 20; ++i) {
            OneRow r;
            r.text = "Thing " + std::to_string(i);
            r.page = item(i);
            many.rows.push_back(r);
        }
        OneSection sorts;
        sorts.kind = OneSection::Kind::Files;
        sorts.title = "Files";
        const auto add = [&](Opens opens) -> OneRow& {
            OneRow r;
            r.opens = opens;
            return sorts.rows.emplace_back(r);
        };
        add(Opens::File).file = 77;
        add(Opens::Map).file = 88;
        add(Opens::Window).window = {favorite::kSkill, 9};
        add(Opens::Object).object = {66, 3};
        add(Opens::Nothing);
        p.sections = {many, sorts};
        return p;
    }

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [this] { return std::string(open ? "Z:\\no such\\Gw2.dat" : ""); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<NoPacks>() : nullptr; };
        h.map_ready = [] { return false; };
        h.names_epoch = [] { return uint64_t{0}; };
        h.known_name = [](uint32_t, uint32_t) { return std::string(); };
        h.maps = [] { return std::make_shared<const format::MapNames>(); };
        h.picture = [this](Gw2Dat*, uint32_t file, int s) {
            ++drawn;
            if (file == 5) side = s;
            if (file == 666) throw std::runtime_error("broken");
            return Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.model = [](Gw2Dat*, const CollectibleTool::Ask&) { return Tool::Answer{}; };
        h.make = [this](const PageThing& t, const OneFacts&) { return make(t); };
        h.open_file = [this](uint32_t f) { files_opened.push_back(f); };
        h.open_map = [this](uint32_t f, const Tool::Place&) { maps_opened.push_back(f); };
        h.open_window = [this](const PageThing& t) { windows_opened.push_back(t); };
        h.open_object = [this](const cschema::ContentObjectId& o) { objects_opened.push_back(o.pack_file_id); };
        return h;
    }
};

bool settled(const Tool& t) { return t.has_page() && t.complete() && !t.busy(); }
int line_of(const Tool& t, Opens opens) {
    for (size_t i = 0; i < t.lines().size(); ++i)
        if (const OneRow* r = t.row(i); r && !r->page && r->opens == opens) return static_cast<int>(i);
    return -1;
}
size_t count(const Tool& t, Tool::Line::Kind kind) {
    size_t n = 0;
    for (const Tool::Line& l : t.lines()) n += l.kind == kind;
    return n;
}
} // namespace

CM_TEST(shell_one_page, back_and_forward_like_a_browser) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(!t.has_page() && !t.can_back() && !t.can_forward());
    for (const int64_t id : {2, 3, 4}) {
        t.go(item(id));
        CHECK(pump_until([&] { return settled(t); }));
    }
    CHECK_EQ(t.page().title, std::string("Thing 4"));
    CHECK_EQ(t.back_name(), std::string("Thing 3"));
    t.go(item(4));   // the page on show: no step of its own
    t.back();
    CHECK(pump_until([&] { return settled(t); }));
    CHECK_EQ(t.page().title, std::string("Thing 3"));
    CHECK_EQ(t.forward_name(), std::string("Thing 4"));
    t.back();
    t.back();   // there is nothing before the first
    CHECK(pump_until([&] { return settled(t); }));
    CHECK(!t.can_back());
    CHECK_EQ(t.page().title, std::string("Thing 2"));
    t.go(item(5));   // a new way: the old one ahead is gone
    CHECK(!t.can_forward());
    CHECK_EQ(t.back_name(), std::string("Thing 2"));
}

CM_TEST(shell_one_page, a_long_section_unfolds) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    t.go(item(1));
    CHECK(pump_until([&] { return settled(t); }));
    CHECK_EQ(count(t, Tool::Line::Kind::Row), Tool::kFolded + 5);
    CHECK_EQ(t.lines()[0].text, std::string("What it is for"));
    const size_t more = 1 + Tool::kFolded;
    CHECK_EQ(t.lines()[more].text, std::string("Show all 20"));
    t.unfold(0);   // a title does nothing
    t.unfold(more);
    CHECK_EQ(count(t, Tool::Line::Kind::Row), size_t(25));
    CHECK_EQ(t.lines()[21].text, std::string("and 5 more"));   // left out of the page itself
    t.go(item(2));
    t.back();
    CHECK(pump_until([&] { return settled(t); }));
    CHECK_EQ(count(t, Tool::Line::Kind::Row), Tool::kFolded + 5);
}

CM_TEST(shell_one_page, a_click_goes_to_the_page_or_opens_what_has_none) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    t.go(item(1));
    CHECK(pump_until([&] { return settled(t); }));
    for (const Opens o : {Opens::File, Opens::Map, Opens::Window, Opens::Object, Opens::Nothing}) t.click(static_cast<size_t>(line_of(t, o)));
    t.click(0);
    t.click(9999);
    CHECK(app.files_opened == std::vector<uint32_t>{77});
    CHECK(app.maps_opened == std::vector<uint32_t>{88});
    CHECK_EQ(app.windows_opened.size(), size_t(1));
    CHECK_EQ(app.windows_opened[0].id, int64_t(9));
    CHECK(app.objects_opened == std::vector<uint32_t>{66});
    t.open_home();
    CHECK(app.windows_opened.back() == item(1));
    t.open_view();
    CHECK_EQ(app.files_opened.back(), 500u);
    t.click(4);
    CHECK(pump_until([&] { return settled(t); }));
    CHECK_EQ(t.page().title, std::string("Thing 3"));
    CHECK_EQ(t.back_name(), std::string("Thing 1"));
}

CM_TEST(shell_one_page, the_search_takes_a_chat_link_and_enter_waits_for_it) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    t.search("[&AgFkAAAA]");
    CHECK(t.searching());
    t.enter();   // before the answer
    CHECK(pump_until([&] { return settled(t); }));
    CHECK(t.page().thing == item(100));
    CHECK(t.found().empty() && t.typed().empty());
    t.search("no such thing at all");
    CHECK(pump_until([&] { return !t.searching(); }));
    CHECK(t.found().empty());
    t.enter();
    CHECK(t.page().thing == item(100));
}

CM_TEST(shell_one_page, pictures_come_once_and_a_broken_one_stays_out) {
    FakeApp app;
    Tool t(app.host());
    std::vector<uint32_t> told;
    t.on_icon = [&](uint32_t f) { told.push_back(f); };
    t.start();
    CHECK(!t.icon(0, 39));
    CHECK(!t.icon(5, 39) && !t.icon(5, 39) && !t.icon(666, 39));
    CHECK(pump_until([&] { return told.size() == 2; }));
    CHECK(t.icon(5, 39) != nullptr);
    CHECK(!t.icon(666, 39));
    CHECK_EQ(app.drawn.load(), 2);
    CHECK_EQ(app.side.load(), 39);
    t.go(item(1));
    CHECK(pump_until([&] { return settled(t); }));
    CHECK(t.large() != nullptr);   // its picture, large
    CHECK(!t.can_switch() && !t.has_view());
}

CM_TEST(shell_one_page, another_archive_starts_again_with_the_same_page) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    t.go(item(2));
    CHECK_EQ(t.status(), castlemist::ui::shell::needs_dat());
    CHECK(!t.has_page());
    app.open = true;
    app.archive = 2;
    CHECK(pump_until([&] { return settled(t); }));
    CHECK_EQ(t.page().title, std::string("Thing 2"));
    const int before = app.made;
    app.archive = 3;
    CHECK(pump_until([&] { return app.made > before && settled(t); }));
    CHECK_EQ(t.page().title, std::string("Thing 2"));
}
