/// @file
/// @brief Tools > Achievements (castlemist/ui/shell_achievements.h): the groups and categories, the
///        search, the details, the pictures and what is asked of the app, over a made-up archive.

#include "achievement_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/shell_achievements.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = AchievementTool;
using SideKind = Tool::SideRow::Kind;
using BlockKind = Tool::Block::Kind;
using Go = Tool::Tile::Go;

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
    test::AchievementContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true, map = true;
    uint64_t archive = 1, epoch = 1, maps = 1;
    std::mutex lock;
    std::vector<uint32_t> pictures;
    std::vector<int> sides;
    std::vector<std::string> things;
    std::vector<uint32_t> objects, maps_opened;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{{{0, 10}, "Ten Fish"}, {{0, 11}, "Daily Fish"}, {{0, 12}, "Twelve"}, {{1, 20}, "Fishing"},
                                                               {{73, 30}, "the Wet"}, {{35, 70}, "Bait"}, {{75, 40}, "Swimming"}, {{74, 2}, "The Lake"}};

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.prepare = [](HWND) {};
        h.names_epoch = [this] { return epoch; };
        h.maps_serial = [this] { return maps; };
        h.known_name = [this](uint32_t type, uint32_t id) {
            const std::lock_guard hold(lock);
            const auto it = names.find({type, id});
            return it == names.end() ? std::string() : it->second;
        };
        h.picture = [this](Gw2Dat*, uint32_t file, int side) {
            const std::lock_guard hold(lock);
            pictures.push_back(file);
            sides.push_back(side);
            return file == 400 ? Tool::Picture{} : Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.read_texts = [](Gw2Dat*, const std::vector<uint32_t>& texts) {
            std::vector<cmap::GameText> out;
            for (const uint32_t t : texts) {
                if (t == 102) out.push_back({"", true});
                else if (t == 103) out.push_back({"\xE2\x80\xA6/\xE2\x80\xA6 fish", false});
                else out.push_back({"Text " + std::to_string(t), false});
            }
            return out;
        };
        h.map_name = [](uint32_t id) { return "Map " + std::to_string(id); };
        h.open_map = [this](uint32_t id, const std::array<float, 3>&) {
            if (map) maps_opened.push_back(id);
            return map;
        };
        h.open_thing = [this](const achieve::Thing& t) { things.push_back(t.link()); };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects.push_back(id.offset); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && t.all() && !t.texts_waiting(); }

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += std::to_string(t.id_of(i)) + " ";
    return out;
}
std::string sides(const Tool& t) {
    std::string out;
    for (const Tool::SideRow& s : t.side()) out += (s.inner ? "- " : "") + s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    return out;
}
/// The details as lines: "# heading", "text", "[tile|its line]".
std::string details(const Tool& t) {
    std::string out;
    for (const Tool::Block& b : t.picked().blocks) {
        if (b.kind == BlockKind::Head) out += "# ";
        out += b.text;
        for (const Tool::Tile& i : b.tiles) out += "[" + i.name + "|" + i.sub + "]";
        out += "\n";
    }
    return out;
}
/// The tile that has this line under its name.
std::pair<size_t, size_t> tile(const Tool& t, const std::string& sub) {
    const auto& blocks = t.picked().blocks;
    for (size_t b = 0; b < blocks.size(); ++b)
        for (size_t i = 0; i < blocks[b].tiles.size(); ++i)
            if (blocks[b].tiles[i].sub == sub) return {b, i};
    return {blocks.size(), 0};
}
void pick_id(Tool& t, uint32_t id) {
    for (size_t i = 0; i < t.row_count(); ++i)
        if (t.id_of(i) == id) t.pick(static_cast<int>(i));
    pump_until([&] { return ready(t); });
}

} // namespace

CM_TEST(shell_achievements, groups_open_to_their_categories) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(rows(t), "10 11 12 13 ");
    CHECK_EQ(sides(t), "All achievements 4*, No name 3, No name 3, In no group 1, Titles 1, Masteries 1, Mastery points 1, ");
    t.pick_side(SideKind::Group, 1);
    CHECK_EQ(sides(t), "All achievements 4, No name 3, No name 3*, - Fishing 3, In no group 1, Titles 1, Masteries 1, Mastery points 1, ");
    CHECK_EQ(rows(t), "11 12 10 ");   // in the game's order
    t.pick_side(SideKind::Category, 1);
    CHECK_EQ(rows(t), "11 12 10 ");
    CHECK(t.side()[3].current);
    t.pick_side(SideKind::Group, 1);
    CHECK(t.side()[2].current);
    t.pick_side(SideKind::Group, 1);   // again: it closes
    CHECK(t.side()[0].current);
    t.pick_side(SideKind::NoGroup, -1);
    CHECK_EQ(rows(t), "12 ");
    CHECK_EQ(t.status(), "1 achievement of 4");
    t.pick_side(SideKind::Points, -1);
    CHECK_EQ(rows(t), "50 ");
    t.pick_side(SideKind::Region, 0);
    CHECK_EQ(rows(t), "50 ");
    CHECK_EQ(t.status(), "1 mastery point");
    t.pick_side(SideKind::Category, 99);   // one that is not there
    CHECK_EQ(rows(t), "50 ");
}

CM_TEST(shell_achievements, those_in_no_category) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(SideKind::Titles, -1);
    t.only_loose(true);
    CHECK_EQ(rows(t), "13 ");
    pick_id(t, 13);
    CHECK(details(t).find("It is not in any category.") != std::string::npos);
    CHECK(details(t).find("The game hides it until it is done.") != std::string::npos);
    t.pick_side(SideKind::Group, 0);   // a group has none of them: the filter goes off
    CHECK(!t.loose());
    CHECK_EQ(t.row_count(), size_t(3));
}

CM_TEST(shell_achievements, searches_by_name_number_and_link) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.search("FISH");
    CHECK_EQ(rows(t), "10 11 ");
    CHECK_EQ(sides(t), "All achievements 2*, No name 2, No name 2, Mastery points 1, ");   // the point: 10 gives it
    t.search("12");
    CHECK_EQ(rows(t), "12 ");
    t.search("");
    t.pick_side(SideKind::Titles, -1);
    t.search("[&DgoAAAA=]");   // whatever is picked at the left, and it is picked
    CHECK_EQ(rows(t), "10 ");
    CHECK_EQ(t.picked().title, "Ten Fish");
    t.search("[&AgFGAAAA]");   // the item 10 gives and 12 has as its daily bonus
    CHECK_EQ(rows(t), "10 12 ");
    t.search("[&AgEBAAAA]");
    CHECK_EQ(t.empty_text(), "No achievement gives or needs this one.");
    t.search("[&AQAAAAA=]");   // coins
    CHECK_EQ(t.empty_text(), "This link is not of an achievement, an item or a skin.");
    t.search("nothing at all");
    CHECK_EQ(t.empty_text(), "Nothing matches.");
}

CM_TEST(shell_achievements, a_picked_one_shows_all_it_has) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_id(t, 10);
    CHECK_EQ(t.picked().line, "Achievement 10 \xC2\xB7 25 points");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Achievement, 10, "Ten Fish"}));
    CHECK_EQ(t.picked().link, "[&DgoAAAA=]");
    CHECK_EQ(t.picked().file, 200u);
    CHECK_EQ(details(t),
             "Text 104\n0/25 fish\nOne of its texts is locked.\n# Tiers\n5 \xC2\xB7 10 points\n25 \xC2\xB7 15 points \xC2\xB7 3 \xC3\x97 Bait\n"
             "# Rewards\n[2 \xC3\x97 Bait|Item 70][3 \xC3\x97 Bait|at 25][the Wet|Title][Mastery point|The Lake]\n"
             "# What to get or do \xC2\xB7 2 of 3 will do\n[Bait|Item 70][Bait|Mini 90 or 1 more][Text 111|Achievement 13]\n"
             "# Categories\n[No name|No name][Fishing|No name]\n");
    pick_id(t, 11);
    CHECK_EQ(t.picked().line, "Achievement 11 \xC2\xB7 daily \xC2\xB7 can be done again for up to 150 points");
    CHECK(details(t).find("# Do this one first\n[Ten Fish|Achievement 10]") != std::string::npos);
    pick_id(t, 12);
    CHECK(details(t).find("Before it is unlocked: Text 107\n# Rewards\n[Bait|Daily bonus][50 silver|Coins]") != std::string::npos);
    CHECK_EQ(coins_text(1005020), "100 gold 50 silver 20 copper");
}

CM_TEST(shell_achievements, a_click_goes_to_the_thing) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_id(t, 10);
    const auto click = [&](const std::string& sub) {
        const auto [b, i] = tile(t, sub);
        t.go(b, i);
        CHECK(pump_until([&] { return ready(t); }));
    };
    click("Item 70");
    CHECK(app.things == (std::vector<std::string>{"[&AgFGAAAA]"}));
    t.open_object();
    CHECK(app.objects == (std::vector<uint32_t>{0}));
    click("Achievement 13");
    CHECK_EQ(t.picked().line, "Achievement 13");
    CHECK_EQ(rows(t), "10 11 12 13 ");
    pick_id(t, 10);
    click("Title");   // the list goes to where it is
    CHECK_EQ(t.picked().title, "the Wet");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Title, 30, "the Wet", 10}));   // and the achievement that gives it
    CHECK_EQ(rows(t), "30 ");
    CHECK_EQ(t.picked_row(), 0);
    CHECK_EQ(details(t), "# This achievement gives it\n[Ten Fish|Achievement 10]\n");
    click("Achievement 10");
    CHECK_EQ(t.picked().title, "Ten Fish");
    CHECK_EQ(rows(t), "11 12 10 ");   // in its category
    click("The Lake");
    CHECK_EQ(t.picked().title, "Mastery point 50");
    t.go(99, 99);
    CHECK_EQ(t.picked().title, "Mastery point 50");
}

CM_TEST(shell_achievements, masteries_and_the_place_of_a_point) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(SideKind::Masteries, -1);
    CHECK_EQ(t.row(0).name, "Swimming");
    pick_id(t, 40);
    CHECK_EQ(t.picked().line, "Mastery 40 \xC2\xB7 The Lake");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Mastery, 40, "Swimming"}));
    CHECK_EQ(details(t), "Text 182\n# Levels\n[Text 183|1 point \xC2\xB7 1,000 experience][Text 186|2 points \xC2\xB7 2,000 experience]\n");
    CHECK_EQ(t.picked().blocks.back().tiles[0].about, "Text 184\nText 185");
    CHECK(t.picked().link.empty());
    t.pick_side(SideKind::Points, -1);
    pick_id(t, 50);
    CHECK(t.picked().can_map);
    CHECK_EQ(details(t), "Its place: Map 1043\n# This achievement gives it\n[Ten Fish|Achievement 10]\n");
    app.map = false;
    t.open_map();
    CHECK(!t.picked().wrong.empty());
    app.map = true;
    t.open_map();
    CHECK(t.picked().wrong.empty());
    CHECK(app.maps_opened == (std::vector<uint32_t>{1043}));
}

CM_TEST(shell_achievements, many_tiers_alike_are_one_line) {
    using castlemist::achieve::Tier;
    const auto lines = [](std::vector<Tier> tiers) { return tier_lines(tiers, [](const castlemist::achieve::Gift& g) { return "gift " + std::to_string(g.thing); }); };
    CHECK_EQ(lines({{1, 5}, {2, 5}}), "1 \xC2\xB7 5 points\n2 \xC2\xB7 5 points");
    CHECK_EQ(lines({{1, 1}, {2, 1}, {3, 1}, {4, 1}, {5, 1}, {9, 3}}), "Each one up to 5 \xC2\xB7 1 point\n9 \xC2\xB7 3 points");
    CHECK_EQ(lines({{10, 0}, {20, 0}, {30, 0}, {40, 0}, {50, 0}}), "Every 10 up to 50");
    CHECK_EQ(lines({{1, 0, {7, 1}}, {2, 0, {7, 1}}, {3, 0, {7, 1}}, {4, 0, {7, 1}}, {5, 0, {8, 1}}}),
             "1 \xC2\xB7 gift 7\n2 \xC2\xB7 gift 7\n3 \xC2\xB7 gift 7\n4 \xC2\xB7 gift 7\n5 \xC2\xB7 gift 8");
    CHECK_EQ(lines({}), "");
}

CM_TEST(shell_achievements, a_picture_is_read_once) {
    FakeApp app;
    Tool t(app.host());
    std::vector<uint32_t> came;
    t.on_picture = [&](uint32_t file) { came.push_back(file); };
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(!t.picture(100, 40));
    CHECK(!t.picture(200, 40));
    CHECK(!t.picture(100, 40));
    CHECK(!t.picture(400, 40));
    CHECK(!t.picture(0, 40));
    CHECK(pump_until([&] { return came.size() == 3; }));
    CHECK_EQ(t.pictures_waiting(), size_t(0));
    CHECK_EQ(app.pictures.size(), size_t(3));
    CHECK_EQ(t.picture(100, 40)->px[0], 1);
    CHECK(t.picture(400, 40)->px.empty());   // nothing to draw: it is not asked for again
    // In another size it is another picture: a renderer that makes one smaller by leaving lines out has nothing to do.
    CHECK(!t.picture(100, 56));
    CHECK(pump_until([&] { return came.size() == 4; }));
    CHECK_EQ(app.sides.back(), 56);
    CHECK(t.picture(100, 56) && t.picture(100, 40));
}

CM_TEST(shell_achievements, a_category_opens_whole_after_a_search) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.search("ten");
    pick_id(t, 10);
    const auto& blocks = t.picked().blocks;
    std::pair<size_t, size_t> at{blocks.size(), 0};
    for (size_t b = 0; b < blocks.size(); ++b)
        for (size_t i = 0; i < blocks[b].tiles.size(); ++i)
            if (blocks[b].tiles[i].go == Go::Category) at = {b, i};
    CHECK(at.first < blocks.size());
    t.go(at.first, at.second);
    CHECK_EQ(t.typed(), "");
    size_t inside = 0;
    for (const Tool::SideRow& s : t.side())
        if (s.current) inside = s.count;
    CHECK(inside > 1);
    CHECK_EQ(t.row_count(), inside);
}

CM_TEST(shell_achievements, a_name_that_is_still_read_is_three_dots) {
    FakeApp app;
    Tool t(app.host());
    std::string first;
    t.on_change = [&](unsigned) { if (first.empty() && t.row_count()) first = t.row(0).name; };
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(first, "\xE2\x80\xA6");
}

CM_TEST(shell_achievements, another_archive_is_read_again) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), "Open Gw2.dat first (File menu). The list is read from it.");
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(SideKind::Group, 1);
    pick_id(t, 11);
    // Names that were downloaded meanwhile.
    {
        const std::lock_guard hold(app.lock);
        app.names[{0, 11}] = "Another Fish";
    }
    ++app.epoch;
    CHECK(pump_until([&] { return ready(t) && t.picked().title == "Another Fish"; }));
    CHECK_EQ(t.row_count(), size_t(3));   // the same place
    ++app.archive;
    CHECK(pump_until([&] { return ready(t) && !t.picked().any; }));
    CHECK_EQ(t.row_count(), size_t(4));   // all: the groups are of another archive
}

CM_TEST(shell_achievements, groups_without_a_match_are_left_out) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    for (const Tool::SideRow& s : t.side()) CHECK(s.count > 0 || s.kind == SideKind::All);
    t.search("Twelve");
    CHECK_EQ(rows(t), "12 ");
    for (const Tool::SideRow& s : t.side()) CHECK(s.count > 0 || s.current || s.kind == SideKind::All);
    CHECK_EQ(sides(t).find("Masteries"), std::string::npos);
    t.search("");
    t.pick_side(SideKind::Group, 1);
    t.search("no such thing");   // the group that is picked stays
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK(std::ranges::any_of(t.side(), [](const Tool::SideRow& s) { return s.current; }));
}

CM_TEST(shell_achievements, a_star_brings_its_thing_back) {
    FakeApp app;
    Tool t(app.host());
    CHECK(!t.picked_thing());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_id(t, 10);
    const auto fish = t.picked_thing();
    CHECK(fish && fish->kind == "achievement" && fish->id == 10 && fish->name == "Ten Fish");
    t.show_favorite("mastery-point", 50);
    CHECK_EQ(t.picked_thing()->kind, "mastery-point");
    t.search("twelve");
    t.show_favorite(fish->kind, fish->id);
    CHECK_EQ(t.picked_thing()->id, int64_t(10));
    CHECK(t.picked_row() >= 0);
    t.show_favorite("title", 9);
    CHECK_EQ(t.status(), "Title 9 is not in your game files any more.");
}
