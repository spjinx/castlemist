/// @file
/// @brief The pages of "All about it" (castlemist/ui/one_page.h) over small made-up parts.

#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/one_page.h"

#include <algorithm>
#include <map>

using namespace castlemist;
using namespace castlemist::ui::shell;
using Kind = OneSection::Kind;

namespace {

PageThing thing(const char* kind, int64_t id) { return {kind, id}; }

// Names and files as the test says.
struct World {
    std::map<std::pair<uint32_t, uint32_t>, std::string> names;
    std::map<uint32_t, std::string> texts;
    std::map<uint32_t, FileWord> files;
    std::map<uint32_t, std::vector<uint32_t>> links;
    std::vector<std::pair<uint32_t, uint32_t>> maps_with;
    format::MapNames maps;

    OneAsk ask() {
        OneAsk a;
        a.name = [this](uint32_t type, uint32_t id) {
            const auto it = names.find({type, id});
            return it == names.end() ? std::string() : it->second;
        };
        a.text = [this](uint32_t text) {
            const auto it = texts.find(text);
            return it == texts.end() ? cmap::GameText{"", text != 0} : cmap::GameText{it->second, false};
        };
        a.file = [this](uint32_t file) {
            const auto it = files.find(file);
            return it == files.end() ? FileWord{} : it->second;
        };
        a.placed = [this](uint32_t, size_t& all) {
            all = maps_with.size();
            return maps_with;
        };
        a.names_files = [this](uint32_t file) { return links[file]; };
        a.maps = &maps;
        return a;
    }
};

const OneRow* row(const OnePage& p, Kind kind, const std::string& label) {
    const OneSection* s = p.section(kind);
    if (!s) return nullptr;
    const auto it = std::ranges::find(s->rows, label, &OneRow::label);
    return it == s->rows.end() ? nullptr : &*it;
}

OneFacts all_read() {
    OneFacts f;
    f.read = (1u << kOneParts) - 1;
    return f;
}

} // namespace

CM_TEST(one_page, things_with_several_kinds_have_one_page) {
    CHECK(page_of(favorite_thing(favorite::kGemItem, 12, "")) == thing(favorite::kItem, 12));
    CHECK(page_of(favorite_thing(favorite::kMaterial, 12, "")) == thing(favorite::kItem, 12));
    CHECK(page_of(favorite_thing("file", 77, "")) == thing("file", 77));
    CHECK(!page_of(favorite_thing(favorite::kArmorSet, 5, "")));
    CHECK(!page_of(favorite_thing(favorite::kSpokenLine, 5, "")));
    CHECK(page_of(favorite_thing("mini", 3, "")).has_value());
}

CM_TEST(one_page, an_object_keeps_its_type_and_number) {
    for (const uint32_t type : {0u, 12u, 35u, 45u, 64u, 66u, 67u, 199u, 302u, 999u}) {
        const PageObject o = object_of(page_of_content(type, 4711));
        CHECK(o.is);
        CHECK_EQ(o.type, type);
        CHECK_EQ(o.id, 4711u);
    }
    CHECK_EQ(page_of_content(999, 1).kind, std::string(page::kContent));
    CHECK_EQ(object_of(page_of_content(0, 0)).id, 0u);   // the game counts some things from 0
    CHECK(!object_of({"file", 9}).is);
    CHECK_EQ(page_word(page_of_content(67, 1)), std::string("Creature"));
    CHECK_EQ(page_word(page_of_content(45, 1)), std::string("Map"));
}

CM_TEST(one_page, every_part_is_read_once_and_the_tree_after_the_packs) {
    for (const uint32_t type : {35u, 66u, 64u, 67u, 0u, 12u, 45u, 57u, 414u, 51u, 199u}) {
        std::vector<OnePart> order = part_order(page_of_content(type, 1));
        CHECK_EQ(order.size(), kOneParts);
        CHECK(std::ranges::find(order, OnePart::Packs) < std::ranges::find(order, OnePart::Web));
        std::ranges::sort(order);
        CHECK(std::ranges::adjacent_find(order) == order.end());
    }
    CHECK(part_order(page_of_content(12, 1)).front() == OnePart::Recipes);
}

CM_TEST(one_page, a_page_is_there_before_its_parts_and_says_what_waits) {
    World w;
    w.names[{35, 100}] = "Iron Axe";
    const OnePage p = make_one_page({favorite::kItem, 100}, {}, w.ask());
    CHECK(p.there);
    CHECK(!p.sure);
    CHECK_EQ(p.title, std::string("Iron Axe"));
    CHECK_EQ(p.number, std::string("Item 100"));
    CHECK_EQ(p.link, std::string("[&AgFkAAAA]"));
    CHECK(p.waits());
    CHECK(p.star && p.star->kind == favorite::kItem);
    CHECK(p.section(Kind::From) && p.section(Kind::From)->waits);
}

CM_TEST(one_page, a_thing_the_archive_has_not_is_gone_once_all_is_read) {
    World w;
    const OnePage p = make_one_page({favorite::kItem, 100}, all_read(), w.ask());
    CHECK(p.sure);
    CHECK(!p.there);
    CHECK(!p.waits());
    CHECK_EQ(p.title, std::string("Item 100"));
}

CM_TEST(one_page, an_achievement_names_what_it_gives_and_both_ways_lead_there) {
    World w;
    w.texts = {{1, "Slayer"}, {2, "Kill 5 Bats"}, {3, "Bat Wing"}, {4, "First One"}};
    auto all = std::make_shared<achieve::Achievements>();
    achieve::Thing wing;
    wing.id = 900, wing.name_text = 3;
    all->things = {wing};
    achieve::Achievement first, second;
    first.id = 10, first.name_text = 4;
    second.id = 11, second.name_text = 1, second.task_text = 2, second.before = 0;
    second.tiers = {{5, 3, {0, 2}}};
    all->list = {first, second};
    OneFacts f = all_read();
    f.achievements = all;

    const OnePage p = make_one_page({favorite::kAchievement, 11}, f, w.ask());
    CHECK(p.there);
    CHECK_EQ(p.title, std::string("Slayer"));
    CHECK_EQ(p.home, std::string("Achievements"));
    const OneRow* gives = row(p, Kind::For, "Gives");
    CHECK(gives != nullptr);
    if (gives) {
        CHECK_EQ(gives->text, std::string("Bat Wing"));
        CHECK(gives->note.starts_with("2 of them"));
        CHECK(gives->page == thing(favorite::kItem, 900));
    }
    CHECK(row(p, Kind::From, "First do") && row(p, Kind::From, "First do")->page == thing(favorite::kAchievement, 10));

    const OnePage item = make_one_page({favorite::kItem, 900}, f, w.ask());
    CHECK(row(item, Kind::From, "Achievement") && row(item, Kind::From, "Achievement")->page == thing(favorite::kAchievement, 11));
    CHECK(row(make_one_page({favorite::kAchievement, 10}, f, w.ask()), Kind::For, "Needed by") != nullptr);
    CHECK(!item.notes.empty());   // what the server decides
}

CM_TEST(one_page, a_mini_knows_its_item_its_creature_and_its_model) {
    World w;
    w.texts = {{1, "Mini Bat"}, {2, "Mini Bat Box"}, {3, "Bat"}};
    w.files = {{50, {FileSort::Model, "Model"}}, {51, {FileSort::Picture, "Picture"}}};
    auto all = std::make_shared<collect::Collectibles>();
    collect::Collectible c;
    c.kind = collect::Kind::Mini, c.id = 7, c.name_text = 1, c.item = 70, c.item_text = 2, c.creature = 700, c.creature_text = 3, c.icon = 51, c.models = {50};
    c.dyes[0] = {333, 1};
    all->list = {c};
    OneFacts f = all_read();
    f.collectibles = all;

    const OnePage p = make_one_page({"mini", 7}, f, w.ask());
    CHECK_EQ(p.title, std::string("Mini Bat"));
    CHECK_EQ(p.model, 50u);
    CHECK_EQ(p.picture, 51u);
    CHECK(!p.made);   // the model file does
    CHECK(row(p, Kind::From, "Comes with") && row(p, Kind::From, "Comes with")->page == thing(favorite::kItem, 70));
    CHECK(row(p, Kind::Looks, "Looks like") && row(p, Kind::Looks, "Looks like")->page == thing(favorite::kNpc, 700));
    CHECK(row(p, Kind::Looks, "Dye slot 1") != nullptr);
    CHECK(row(p, Kind::Files, "Model") && row(p, Kind::Files, "Model")->opens == OneRow::Opens::File);

    const OnePage item = make_one_page({favorite::kItem, 70}, f, w.ask());
    CHECK(row(item, Kind::Looks, "Unlocks") && row(item, Kind::Looks, "Unlocks")->page == thing("mini", 7));
    CHECK_EQ(item.model, 50u);
    const OnePage bat = make_one_page({favorite::kNpc, 700}, f, w.ask());
    CHECK(row(bat, Kind::For, "As a mini") != nullptr);
}

CM_TEST(one_page, a_quest_called_like_its_map_is_a_guess) {
    World w;
    w.texts = {{1, "Hallowed Ground: Kodash Bazaar"}};
    auto all = std::make_shared<story::Stories>();
    story::Map m;
    m.id = 30, m.name_text = 1, m.instance = true, m.quests = {0};
    all->maps = {m};
    story::Quest q;
    q.id = 5, q.name_text = 99, q.own_maps = {0};   // 99 is locked
    all->quests = {q};
    OneFacts f = all_read();
    f.stories = all;
    const OnePage p = make_one_page({favorite::kQuest, 5}, f, w.ask());
    CHECK_EQ(p.title, std::string("Hallowed Ground"));
    CHECK(row(p, Kind::About, "Name") && row(p, Kind::About, "Name")->guess);
    CHECK(row(p, Kind::World, "Takes place in") != nullptr);
    CHECK(one_page_text(p).find("~ It is called like its map") != std::string::npos);
}

CM_TEST(one_page, a_file_shows_what_it_names_and_the_maps_with_it) {
    World w;
    w.files = {{50, {FileSort::Model, "Model"}}, {60, {FileSort::Shader, "Shader"}}};
    w.links[50] = {60, 61};   // 61: a number the archive has no file for
    w.maps_with = {{1000, 12}};
    w.maps = format::MapNames({{15, 1000, 0, "Queensdale", "ValleyHill"}});
    const OnePage p = make_one_page({"file", 50}, all_read(), w.ask());
    CHECK(p.there);
    CHECK_EQ(p.model, 50u);
    CHECK(row(p, Kind::Files, "It names") && row(p, Kind::Files, "It names")->file == 60u);
    CHECK_EQ(p.section(Kind::Files)->rows.size(), size_t(2));
    const OneRow* map = row(p, Kind::World, "Stands in");
    CHECK(map != nullptr);
    if (map) {
        CHECK_EQ(map->text, std::string("Queensdale"));
        CHECK_EQ(map->note, std::string("12 times"));
        CHECK(map->opens == OneRow::Opens::Map);
        CHECK(map->page == thing(page::kMap, 15));
    }
    CHECK(!make_one_page({"file", 51}, all_read(), w.ask()).there);
}

CM_TEST(one_page, long_lists_are_cut_and_say_so) {
    World w;
    auto all = std::make_shared<achieve::Achievements>();
    achieve::Thing x;
    x.id = 900;
    all->things = {x};
    for (uint32_t i = 0; i < 250; ++i) {
        achieve::Achievement a;
        a.id = i + 1, a.gift = {0, 1};
        all->list.push_back(a);
    }
    OneFacts f = all_read();
    f.achievements = all;
    const OnePage p = make_one_page({favorite::kItem, 900}, f, w.ask());
    const OneSection* s = p.section(Kind::From);
    CHECK(s != nullptr);
    if (s) CHECK_EQ(s->rows.size() + s->more, size_t(250));
    if (s) CHECK(s->more > 0);
}

CM_TEST(one_page, the_web_counts_each_link_once_and_both_ways) {
    ObjectWeb web;   // without a store there is nothing to point at
    web.set_links({{0, 1}, {1, 2}});
    CHECK(web.names(0).empty());
    CHECK(web.named_by(1).empty());
    CHECK_EQ(web.find(35, 1), ObjectWeb::kNone);
}

CM_TEST(one_page, a_search_takes_a_link_a_number_and_words) {
    const cmap::ContentTextNames names;
    format::MapNames maps({{15, 1000, 0, "Queensdale", "ValleyHill"}, {28, 1001, 0, "Wayfarer Foothills", ""}, {16, 1002, 0, "Queensdale Outskirts", ""}});
    const auto file = [](uint32_t f) { return f == 15; };
    const auto link = find_one_page("[&AgFkAAAA]", names, &maps, file);
    CHECK_EQ(link.size(), size_t(1));
    if (!link.empty()) CHECK(link[0].thing == thing(favorite::kItem, 100));
    const auto words = find_one_page("queensdale", names, &maps, file);
    CHECK_EQ(words.size(), size_t(2));
    if (words.size() == 2) {
        CHECK(words[0].thing == thing(page::kMap, 15));   // the whole name first
        CHECK_EQ(words[0].note, std::string("Map 15"));
    }
    const auto number = find_one_page("15", names, &maps, file);
    CHECK(!number.empty() && number[0].thing == thing("file", 15));
    CHECK(std::ranges::any_of(number, [](const OneFound& f) { return f.thing == thing(page::kMap, 15) && f.name == "Queensdale"; }));
    CHECK(std::ranges::any_of(number, [](const OneFound& f) { return f.thing == thing(favorite::kItem, 15); }));
    CHECK(find_one_page("", names, &maps, file).empty());
    CHECK(find_one_page("no such name", names, &maps, file).empty());
}

CM_TEST(one_page, every_section_has_a_title_and_a_key) {
    for (size_t i = 0; i < kSections; ++i) {
        CHECK(std::string(section_title(static_cast<Kind>(i))) != "");
        CHECK(std::string(section_key(static_cast<Kind>(i))) != "");
    }
    for (size_t i = 0; i < kOneParts; ++i) CHECK(std::string(part_word(static_cast<OnePart>(i))).starts_with("the ") || static_cast<OnePart>(i) == OnePart::Web);
}

CM_TEST(one_page, a_name_loses_the_holes_the_game_fills_in) {
    World w;
    w.texts = {{1, "\xE2\x80\xA6\xE2\x80\xA6Skyscale Focus\xE2\x80\xA6\xE2\x80\xA6"}, {2, "((554036))"}, {3, "Wait for it\xE2\x80\xA6"}};
    auto all = std::make_shared<achieve::Achievements>();
    for (const uint32_t t : {1u, 2u, 3u}) {
        achieve::Achievement a;
        a.id = t, a.name_text = t;
        all->list.push_back(a);
    }
    OneFacts f = all_read();
    f.achievements = all;
    CHECK_EQ(make_one_page({favorite::kAchievement, 1}, f, w.ask()).title, std::string("Skyscale Focus"));
    CHECK_EQ(make_one_page({favorite::kAchievement, 2}, f, w.ask()).title, std::string("Achievement 2"));
    CHECK_EQ(make_one_page({favorite::kAchievement, 3}, f, w.ask()).title, std::string("Wait for it\xE2\x80\xA6"));
}
