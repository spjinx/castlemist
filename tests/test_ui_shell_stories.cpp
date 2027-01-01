/// @file
/// @brief Tools > Stories (castlemist/ui/shell_stories.h): the seasons and stories at the left, the
///        quests in order, the search, the details, the pictures and what is asked of the app, over a
///        made-up archive.

#include "story_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/shell_stories.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = StoryTool;
using SideKind = Tool::SideRow::Kind;
using BlockKind = Tool::Block::Kind;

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
    test::StoryContent content;
    Source() { texts = test::StoryContent::texts(); }
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true;
    uint64_t archive = 1;
    std::mutex lock;
    std::vector<uint32_t> pictures, maps, files, objects, lines;
    std::string lines_of, person;

    std::vector<int> sides;   // of the pictures
    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.picture = [this](Gw2Dat*, uint32_t file, int side) {
            const std::lock_guard hold(lock);
            pictures.push_back(file);
            sides.push_back(side);
            return file == 400 ? Tool::Picture{} : Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.open_map = [this](uint32_t file) { maps.push_back(file); };
        h.open_file = [this](uint32_t file) { files.push_back(file); };
        h.open_lines = [this](const std::string& of, std::vector<uint32_t> texts) { lines_of = of, lines = std::move(texts); };
        h.open_person = [this](const std::string& name) { person = name; };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects.push_back(id.offset); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && t.all(); }
void start(Tool& t) {
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
}

/// "Sooner: / 100 / ...": a heading's name, a quest's number.
std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) {
        const Tool::Row r = t.row(i);
        out += (out.empty() ? "" : " ") + (r.head ? "<" + r.name + ">" : std::to_string(t.id_of(i)));
    }
    return out;
}
std::string sides(const Tool& t) {
    std::string out;
    for (const Tool::SideRow& s : t.side()) out += (s.inner ? "- " : "") + s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    return out;
}
/// The details as lines: "# heading", "text", "[tile|its line|its words]".
std::string details(const Tool& t) {
    std::string out;
    for (const Tool::Block& b : t.picked().blocks) {
        if (b.kind == BlockKind::Head) out += "# ";
        out += b.text;
        for (const Tool::Tile& i : b.tiles) out += "[" + i.name + "|" + i.sub + (i.about.empty() ? "" : "|" + i.about) + "]";
        out += "\n";
    }
    return out;
}
void show(Tool& t, uint32_t quest) { t.show_quest(t.all()->all->find_quest(quest)); }
/// Clicks the first thing of that name.
void click(Tool& t, const std::string& name) {
    const auto& blocks = t.picked().blocks;
    for (size_t b = 0; b < blocks.size(); ++b)
        for (size_t i = 0; i < blocks[b].tiles.size(); ++i)
            if (blocks[b].tiles[i].name == name) return t.go(b, i);
    CHECK_EQ("nothing is called " + name, details(t));
}

} // namespace

CM_TEST(shell_stories, a_season_opens_to_its_stories) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    CHECK_EQ(sides(t), "All stories 6, Sooner 1*, - 7. Only One 1, Later 5, ");   // the first season
    CHECK_EQ(rows(t), "<7. Only One> 104");
    t.pick_side(SideKind::Season, 1);
    CHECK_EQ(sides(t), "All stories 6, Sooner 1, Later 5*, - The Test (human) 5, ");
    CHECK_EQ(rows(t), "<The Test (human)> <Part one> 100 101 102 <Part two> 103 <No other quest leads to these> 105");
    CHECK(!t.row(0).faint);
    CHECK(t.row(1).faint);
    t.pick_side(SideKind::Story, 1);
    CHECK_EQ(rows(t), "<Part one> 100 101 102 <Part two> 103 <No other quest leads to these> 105");
    CHECK(t.picked().what == Tool::Picked::What::Story);
    CHECK_EQ(t.picked().id, 10u);
    CHECK_EQ(t.picked().line, "Story 10 \xC2\xB7 1325 AE \xC2\xB7 level 10 \xC2\xB7 5 quests");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Story, 10, "The Test"}));   // without the race
    CHECK_EQ(details(t), "It is a test.\nOnly for human players.\n# It starts with\n[Small House|Quest 100]\n");
    t.pick_side(SideKind::Season, 1);
    t.pick_side(SideKind::Season, 1);   // again: it closes
    CHECK_EQ(sides(t), "All stories 6*, Sooner 1, Later 5, ");
    CHECK_EQ(t.status(), "6 quests");
}

CM_TEST(shell_stories, a_row_says_where_and_who) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    t.pick_side(SideKind::Story, 1);
    CHECK_EQ(t.row(1).name, "Small House");
    CHECK_EQ(t.row(1).about, "Small House: Night \xC2\xB7 level 10");
    CHECK_EQ(t.row(1).number, "1");
    CHECK_EQ(t.row(1).file, 300u);
    CHECK_EQ(t.row(2).about, "Hall (Past) \xC2\xB7 quest 101 \xC2\xB7 Vigil \xC2\xB7 one of 2 ways");
    CHECK_EQ(t.row(3).name, "Name locked in the files");
    CHECK(t.row(3).faint);
    CHECK_EQ(t.row(7).name, "Quest without a name");
    CHECK_EQ(t.row(7).number, "");
    CHECK_EQ(quest_players(*t.all()->all, t.all()->all->quests[t.all()->all->find_quest(101)]), "human players of the Vigil");
    CHECK_EQ(quest_players(*t.all()->all, t.all()->all->quests[t.all()->all->find_quest(104)]), "");
}

CM_TEST(shell_stories, a_quest_shows_all_that_belongs_to_it) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    show(t, 100);
    CHECK(t.picked().what == Tool::Picked::What::Quest);
    CHECK_EQ(t.picked().id, 100u);
    CHECK(t.picked().wiki == WikiThing{});   // only its map's name
    CHECK_EQ(t.picked().line, "Quest 100 \xC2\xB7 level 10 \xC2\xB7 The Test (human) \xC2\xB7 Part one");
    CHECK_EQ(details(t),
             "Its name is locked in the files. This is the name of its map, which is mostly the same.\n"
             "Only for human players.\n"
             "# Before it\n[The Last Quest|Only for human players of the Vigil]\n"
             "# After it, one of these\n[Quest without a name|Only for human players of the Vigil][Name locked in the files|Quest 102]\n"
             "# Maps\n[Small House: Night|Only for this quest][Open Field|Open to everyone]\n"
             "# Steps \xC2\xB7 2\n[1. Open Field|2 goals in The Garden|Go there][2. Small House: Night||I did it.]\n"
             "Some of their words are locked in the files.\n"
             "# Letter\n[Come!|From Anna|Dear friend,\ncome.]\n"
             "# Cutscenes \xC2\xB7 1\n[Cutscene 1|File 600 \xC2\xB7 2 lines|It ends.]\n"
             "# Talk scenes \xC2\xB7 1\n[Scene 1|2 lines by the player, Anna|Anna: Who are you?\nYou: Hello.]\n"
             "# People in its scenes\n[Anna|]\n"
             "# Everything people say\n[Show its 6 lines in Spoken lines|There you can hear those that have a voice.]\n");
}

CM_TEST(shell_stories, a_click_opens_what_it_is) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    show(t, 100);
    click(t, "Small House: Night");
    CHECK(app.maps == std::vector<uint32_t>{100});
    click(t, "Cutscene 1");
    CHECK(app.files == std::vector<uint32_t>{600});
    click(t, "Anna");
    CHECK_EQ(app.person, "Anna");
    click(t, "Scene 1");
    CHECK_EQ(app.lines_of, "Small House, scene 1");
    CHECK(app.lines == (std::vector<uint32_t>{20, 21}));
    click(t, "Show its 6 lines in Spoken lines");
    CHECK(app.lines == (std::vector<uint32_t>{9, 20, 21, 23, 24, 25}));
    t.open_object();
    CHECK_EQ(app.objects.size(), size_t{1});
    click(t, "The Last Quest");
    CHECK_EQ(t.picked().id, 103u);
    CHECK_EQ(t.id_of(static_cast<size_t>(t.picked_row())), 103u);
    t.go(99, 0);   // nothing there
    t.go(0, 99);
}

CM_TEST(shell_stories, one_steps_over_the_headings) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    t.pick_side(SideKind::Story, 1);
    t.step(1);
    CHECK_EQ(t.picked().id, 100u);
    CHECK(!t.picked().can_before);
    CHECK(t.picked().can_after);
    for (int i = 0; i < 3; ++i) t.step(1);
    CHECK_EQ(t.picked().id, 103u);
    t.step(-1);
    CHECK_EQ(t.picked().id, 102u);
    for (int i = 0; i < 5; ++i) t.step(1);
    CHECK_EQ(t.picked().id, 105u);
    CHECK(!t.picked().can_after);
    t.pick(0);   // a heading is its story
    CHECK(t.picked().what == Tool::Picked::What::Story);
    CHECK_EQ(t.picked_row(), -1);
}

CM_TEST(shell_stories, search_by_name_number_and_text) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    const auto found = [&](const char* text) {
        t.search(text);
        return rows(t);
    };
    CHECK_EQ(found("LAST quest"), "<The Test (human)> <Part two> 103");   // in all seasons
    CHECK_EQ(sides(t), "All stories 1*, Sooner 0, Later 1, ");
    CHECK_EQ(found("104"), "<7. Only One> 104");
    CHECK_EQ(found("11"), "<7. Only One> 104");         // a story's number
    CHECK_EQ(found("dear friend"), "<The Test (human)> <Part one> 100");
    CHECK_EQ(found("anna"), "<The Test (human)> <Part one> 100");
    CHECK_EQ(found("vigil"), "<The Test (human)> <Part one> 101 <Part two> 103");
    CHECK_EQ(found("nothing"), "");
    CHECK_EQ(t.empty_text(), "Nothing matches.");
    CHECK_EQ(found("[&AgH1WQAA]"), "");
    CHECK_EQ(t.empty_text(), "Quests have no chat links. Type a name, a number or a word.");
    t.search("anna");
    show(t, 104);   // the search has it not: it shows in its story
    CHECK_EQ(t.typed(), "");
    CHECK_EQ(t.picked().id, 104u);
    CHECK_EQ(rows(t), "104");
}

CM_TEST(shell_stories, only_what_a_race_and_an_order_can_play) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    t.pick_side(SideKind::All, -1);
    t.only_for(1, StoryQuery::kAny);
    CHECK_EQ(rows(t), "<7. Only One> 104");
    t.only_for(2, 1);   // a human of the Order of Whispers
    CHECK_EQ(rows(t), "<7. Only One> 104 <The Test (human)> <Part one> 100 102 <No other quest leads to these> 105");
    CHECK_EQ(t.status(), "4 quests of 6");
}

CM_TEST(shell_stories, pictures_come_on_a_worker_and_once) {
    FakeApp app;
    Tool t(app.host());
    start(t);
    CHECK(!t.picture(300, 75));
    CHECK(!t.picture(400, 75));
    CHECK(!t.picture(0, 75));
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK(t.picture(300, 75) && !t.picture(300, 75)->px.empty());
    CHECK(t.picture(400, 75) && t.picture(400, 75)->px.empty());
    CHECK_EQ(app.pictures.size(), size_t{2});
    CHECK(!t.picture(300, 192));   // the same one, larger: as large as it is drawn
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK(app.sides == (std::vector<int>{75, 75, 192}));
}

CM_TEST(shell_stories, without_an_archive_and_with_another_one) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.row_count(), size_t{0});
    CHECK_EQ(t.empty_text(), "Open Gw2.dat first (File menu). The list is read from it.");
    t.pick(0);
    t.step(1);
    t.pick_side(SideKind::Story, 0);
    CHECK(!t.picked().any);
    app.open = true;
    app.archive = 2;
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(rows(t), "<7. Only One> 104");
}

CM_TEST(shell_stories, a_star_brings_its_quest_back) {
    FakeApp app;
    Tool t(app.host());
    t.show_favorite("quest", 103);   // asked for before the list is there
    start(t);
    CHECK_EQ(t.picked().id, 103u);
    const auto quest = t.picked_thing();
    CHECK(quest && quest->kind == "quest" && quest->id == 103);
    t.show_favorite("story", 11);
    CHECK(t.picked().what == Tool::Picked::What::Story);
    CHECK_EQ(t.picked_thing()->kind, "story");
    CHECK_EQ(t.picked_thing()->id, int64_t(11));
    t.show_favorite("quest", 9999);
    CHECK_EQ(t.status(), "Quest 9999 is not in your game files any more.");
}

CM_TEST(shell_stories, names_of_the_web_api_come_when_a_download_ends) {
    FakeApp app;
    std::atomic<uint64_t> epoch = 1;
    std::atomic<bool> there = false;
    Tool::Host h = app.host();
    h.names_epoch = [&] { return epoch.load(); };
    h.known_name = [&](story::Named what, uint32_t id, const std::string&) {
        return there && what == story::Named::Quest && id == 102 ? std::string("Their Own Way") : std::string();
    };
    Tool t(h);
    start(t);
    show(t, 102);
    CHECK_EQ(t.picked().title, "Name locked in the files");
    there = true;
    ++epoch;
    CHECK(pump_until([&] { return t.picked().title == "Their Own Way"; }));
    CHECK(details(t).find("comes from the game's web API") != std::string::npos);
}
