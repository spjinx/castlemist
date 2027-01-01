/// @file
/// @brief Tools > Recipes (castlemist/ui/shell_recipes.h): the crafts, the ratings, the search, the
///        tree, the raw materials, what a thing goes into and what is asked of the app, over a
///        made-up archive.

#include "recipe_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/shell_recipes.h"

#include <windows.h>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using RK = recipes::Kind;
using Tool = RecipeTool;
using Content = test::RecipeContent;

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
    Content content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true, map = false;
    uint64_t archive = 1, epoch = 1;
    std::mutex lock;
    std::vector<uint32_t> icons;
    std::vector<int> sides;   // of the icons
    std::vector<uint32_t> files_opened, objects_opened;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{{{35, 1}, "Iron Ingot"}, {{35, 2}, "Iron Ore"}, {{35, 3}, "Iron Sword"},
        {{35, 4}, "Apple"}, {{35, 5}, "Bun"}, {{35, 6}, "Recipe: Iron Sword"}, {{14, 1}, "Coin"}, {{27, 7}, "Banner"}, {{30, 9}, "Table"}};

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.prepare = [](HWND) {};
        h.map_ready = [this] { return map; };
        h.names_epoch = [this] { return epoch; };
        h.known_name = [this](uint32_t type, uint32_t id) {
            const std::lock_guard hold(lock);
            const auto it = names.find({type, id});
            return it == names.end() ? std::string() : it->second;
        };
        h.picture = [this](Gw2Dat*, uint32_t file, int side) {
            const std::lock_guard hold(lock);
            icons.push_back(file);
            sides.push_back(side);
            return Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.text = [](Gw2Dat*, uint32_t text) { return "About " + std::to_string(text); };
        h.files = [](uint32_t type, uint32_t id) { return type == 35 && id == 1 ? std::vector<uint32_t>{70, 71} : std::vector<uint32_t>{}; };
        h.given_files = [](uint32_t item) { return item == 3 ? std::vector<uint32_t>{80} : std::vector<uint32_t>{}; };
        h.is_model = [](uint32_t file) { return file == 71 || file == 80; };
        h.open_file = [this](uint32_t file) { files_opened.push_back(file); };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects_opened.push_back(id.offset); };
        return h;
    }
};

/// A tool that has read all.
struct Ready {
    FakeApp app;
    std::unique_ptr<Tool> tool;
    explicit Ready(const std::function<void(FakeApp&)>& change = {}) {
        if (change) change(app);
        tool = std::make_unique<Tool>(app.host());
        tool->start();
        CHECK(pump_until([this] { return !tool->busy() && tool->all(); }));
    }
    Tool* operator->() { return tool.get(); }
};

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) {
        const Tool::Row r = t.row(i);
        out += r.name + (r.rating.empty() ? "" : " " + r.rating) + (r.tag.empty() ? "" : " (" + r.tag + ")") + ", ";
    }
    return out;
}
std::string lines(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.line_count(); ++i) {
        const Tool::Line l = t.line(i);
        out += std::string(static_cast<size_t>(l.depth), '.') + l.count + " " + l.name + (l.note.empty() ? "" : " (" + l.note + ")") +
               (l.can_open ? l.open ? "-" : "+" : "") + (l.choices ? " " + std::to_string(l.choice + 1) + "/" + std::to_string(l.choices) : "") + ", ";
    }
    return out;
}
std::string item_link(uint32_t id) { return chat::encode_id(chat::link_kinds()[chat::kItemLinks].header, id); }

} // namespace

CM_TEST(shell_recipes, times_in_words) {
    CHECK_EQ(making_time(1000), "1 second");
    CHECK_EQ(making_time(2500), "2.5 seconds");
    CHECK_EQ(making_time(60000), "1 minute");
    CHECK_EQ(making_time(125000), "2 minutes 5 seconds");
    CHECK_EQ(making_time(3600000 * 2 + 300000), "2 hours 5 minutes");
}

CM_TEST(shell_recipes, lists_all_from_a_to_z_and_counts_the_crafts) {
    Ready t;
    // Items 7 and 8 have no name here.
    CHECK_EQ(rows(*t.tool), "Apple 0, Bun 0, Iron Ingot 0, Iron Ingot x 5 75, Iron Ore 0, Iron Sword 400, Table 225, No name 200, No name 150, ");
    std::string side;
    for (const Tool::SideRow& s : t->side())
        if (s.count) side += s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    CHECK_EQ(side, "All recipes 9*, Armorsmith 1, Chef 2, Weaponsmith 4, Scribe 1, Homesteader 1, No craft named 1, Raw materials 3, ");
    CHECK_EQ(t->status(), "9 recipes");
    CHECK(t->row(8).locked);   // drawn as such
    t->pick_side(7);
    CHECK_EQ(rows(*t.tool), "Iron Ingot 0, Iron Ingot x 5 75, Iron Sword 400, No name 200, ");
    CHECK_EQ(t->status(), "4 recipes of 9");
    t->pick_side(RecipeQuery::kNoCraft);
    CHECK_EQ(rows(*t.tool), "Iron Ore 0, ");
    // Nothing goes into the ore's own recipe, so it is a raw material.
    t->pick_side(RecipeQuery::kRaw);
    CHECK_EQ(rows(*t.tool), "Coin, Iron Ore, No name, ");
    CHECK_EQ(t->status(), "3 raw materials");
}

CM_TEST(shell_recipes, a_range_of_ratings) {
    Ready t;
    t->set_ratings("200", "");
    CHECK_EQ(rows(*t.tool), "Iron Sword 400, Table 225, No name 200, ");
    t->set_ratings("76", "225");
    CHECK_EQ(rows(*t.tool), "Table 225, No name 200, No name 150, ");
    CHECK_EQ(t->side()[0].count, size_t(3));
    t->set_ratings("", "abc");   // not a number: no end
    CHECK_EQ(t->row_count(), size_t(9));
}

CM_TEST(shell_recipes, searches_by_name_number_and_link) {
    Ready t;
    t->search("ingot IRON");
    CHECK_EQ(rows(*t.tool), "Iron Ingot 0, Iron Ingot x 5 75, ");
    t->search("sword");
    CHECK_EQ(rows(*t.tool), "Iron Sword 400, ");
    t->search("12");   // the recipe's number
    CHECK_EQ(rows(*t.tool), "Iron Sword 400, ");
    t->search("3");    // the item's
    CHECK_EQ(rows(*t.tool), "Iron Sword 400, ");
    CHECK(!t->picked().any);
    // An item's link: what makes it, then what it goes into, whatever craft is picked.
    t->pick_side(1);
    t->search(item_link(Content::kIngot));
    CHECK_EQ(rows(*t.tool), "Iron Ingot 0 (Makes it), Iron Ingot x 5 75 (Makes it), Iron Sword 400 (Uses it), No name 200 (Uses it), No name 150 (Uses it), ");
    CHECK_EQ(t->picked().title, "Iron Ingot");
    CHECK(t->picked().wiki == (WikiThing{WikiKind::Item, Content::kIngot, "Iron Ingot"}));
    CHECK_EQ(t->picked_row(), 0);
    t->search(item_link(Content::kSheet));   // it teaches two
    CHECK_EQ(rows(*t.tool), "Iron Sword 400 (It teaches), No name 200 (It teaches), ");
    CHECK_EQ(t->picked().title, "Iron Sword");
    t->search(item_link(60));                // a stand-in: nothing
    CHECK_EQ(t->row_count(), size_t(0));
    t->search("[&CQwAAAA=]");
    CHECK_EQ(rows(*t.tool), "Iron Sword 400, ");
    CHECK_EQ(t->picked().title, "Iron Sword");
    t->search(item_link(999));
    CHECK_EQ(t->empty_text(), "No recipe has anything to do with this item.");
    t->search("[&CWMAAAA=]");
    CHECK_EQ(t->empty_text(), "The game's data has no such recipe.");
    t->search("[&AQAAAAA=]");   // coins
    CHECK_EQ(t->empty_text(), "This link is not of a recipe or an item.");
    t->search("[&zz");
    CHECK_EQ(t->row_count(), size_t(0));
}

CM_TEST(shell_recipes, says_all_of_the_one_picked) {
    Ready t;
    t->search("[&CQwAAAA=]");
    const Tool::Picked& p = t->picked();
    CHECK_EQ(p.line, "Recipe 12 \xC2\xB7 Weaponsmith \xC2\xB7 rating 400 \xC2\xB7 takes 5 seconds");
    CHECK_EQ(p.learned, "Learned from an item: No name, Recipe: Iron Sword.");
    CHECK_EQ(p.needs, "Needs End of Dragons.");
    CHECK_EQ(p.link, "[&CQwAAAA=]");
    CHECK_EQ(p.icon, t->row(0).icon);
    CHECK(p.icon != 0u);
    CHECK_EQ(p.recipes, size_t(1));
    CHECK_EQ(p.uses, size_t(0));
    CHECK(pump_until([&] { return t->picked().about == "About 113"; }));
    t->open_object();
    CHECK(t.app.objects_opened == std::vector<uint32_t>{1024});
    t->search("17");
    t->pick(0);
    CHECK_EQ(t->picked().also, "Also gives the guild upgrade Banner.");
}

CM_TEST(shell_recipes, the_tree_opens_and_closes) {
    Ready t;
    t->search("[&CQwAAAA=]");
    CHECK_EQ(lines(*t.tool), "1 Iron Sword, .3 Iron Ingot+ 1/2, .1 No name+, ");
    t->toggle(1);
    CHECK_EQ(lines(*t.tool), "1 Iron Sword, .3 Iron Ingot- 1/2, ..6 Iron Ore, .1 No name+, ");
    // The other recipe for the ingots, still open.
    t->step_choice(1, 1);
    CHECK_EQ(lines(*t.tool), "1 Iron Sword, .3 Iron Ingot- 2/2, ..8 Iron Ore, ..1 Coin, .1 No name+, ");
    t->step_choice(1, 1);
    t->close_all();
    CHECK_EQ(lines(*t.tool), "1 Iron Sword, .3 Iron Ingot+ 1/2, .1 No name+, ");
    t->open_all();
    CHECK_EQ(lines(*t.tool), "1 Iron Sword, .3 Iron Ingot- 1/2, ..6 Iron Ore, .1 No name-, ..2 Iron Ingot- 1/2, ...4 Iron Ore, ..5 Iron Ore, ");
    CHECK_EQ(t->lines_note(), "");
}

CM_TEST(shell_recipes, all_raw_materials) {
    Ready t;
    t->search("[&CQwAAAA=]");
    t->set_raw(true);
    CHECK_EQ(lines(*t.tool), "15 Iron Ore, ");
    CHECK_EQ(t->lines_note(), "All it takes, down to what no recipe makes: 7 crafting steps, 11 seconds.");
    // A thing that needs itself ends.
    t->search("bun");
    t->pick(0);
    CHECK(t->lines_note().find("needs itself") != std::string::npos);
    CHECK(t->line_count() > 0);
    t->set_raw(false);
    t->open_all();
    CHECK(lines(*t.tool).find("(needs itself)") != std::string::npos);
}

CM_TEST(shell_recipes, what_a_thing_goes_into) {
    Ready t;
    t->show({RK::Item, Content::kIngot});
    CHECK(t->tab() == Tool::Tab::Tree);
    t->set_tab(Tool::Tab::Uses);
    CHECK_EQ(lines(*t.tool), "takes 3 Iron Sword (Weaponsmith, rating 400), takes 2 No name (Weaponsmith, rating 200), takes 10 No name (Scribe, rating 150), ");
    t->pick_line(0);
    CHECK_EQ(t->picked().title, "Iron Sword");
    CHECK(t->tab() == Tool::Tab::Tree);
    t->pick_line(1);   // its ingots
    CHECK_EQ(t->picked().title, "Iron Ingot");
    CHECK(t->can_back());
    t->back();
    CHECK_EQ(t->picked().title, "Iron Sword");
    t->back();
    CHECK_EQ(t->picked().title, "Iron Ingot");
    CHECK(!t->can_back());
    // What nothing makes shows what it goes into, and has the item's own link.
    t->show({RK::Currency, 1});
    CHECK(t->tab() == Tool::Tab::Uses);
    CHECK_EQ(t->picked().learned, "No recipe makes it.");
    CHECK_EQ(t->picked().link, "");
    CHECK_EQ(lines(*t.tool), "takes 1 Iron Ingot (Weaponsmith, rating 75), ");
}

CM_TEST(shell_recipes, steps_through_the_recipes_of_one_item) {
    Ready t;
    t->show({RK::Item, Content::kIngot});
    CHECK_EQ(t->picked().recipes, size_t(2));
    CHECK_EQ(lines(*t.tool), "1 Iron Ingot, .2 Iron Ore, ");
    t->step_recipe(1);
    CHECK_EQ(t->picked().recipe_at, size_t(1));
    CHECK_EQ(lines(*t.tool), "5 Iron Ingot, .8 Iron Ore, .1 Coin, ");
    CHECK_EQ(t->picked_row(), 3);
    t->step_recipe(1);
    CHECK_EQ(t->picked().recipe_at, size_t(0));
}

CM_TEST(shell_recipes, opens_the_model_once_the_map_is_there) {
    Ready t;
    t->show({RK::Item, Content::kIngot});
    CHECK(!t->picked().can_model);
    t.app.map = true;
    CHECK(pump_until([&] { return t->picked().can_model; }));
    t->open_model();
    t->show({RK::Item, Content::kSword});   // its skin has it
    t->open_model();
    CHECK(t.app.files_opened == (std::vector<uint32_t>{71, 80}));
    t->show({RK::Item, Content::kOre});
    CHECK(!t->picked().can_model);
}

CM_TEST(shell_recipes, reads_a_picture_once) {
    Ready t;
    const uint32_t file = t->row(2).icon;
    CHECK(file != 0u);
    int told = 0;
    t->on_pictures = [&] { ++told; };
    CHECK(t->picture(file, 32) == nullptr);
    CHECK(t->picture(file, 32) == nullptr);
    CHECK(pump_until([&] { return told > 0; }));
    CHECK_EQ(t->picture(file, 32)->w, 1);
    CHECK(t.app.icons == std::vector<uint32_t>{file});
    CHECK_EQ(t->picture(0, 32)->w, 0);   // a thing without one
    told = 0;
    CHECK(t->picture(file, 24) == nullptr);   // a line of the tree is smaller than a row
    CHECK(pump_until([&] { return told > 0; }));
    CHECK(t.app.sides == (std::vector<int>{32, 24}));
}

CM_TEST(shell_recipes, takes_new_names_and_another_archive) {
    Ready t;
    t->show({RK::Item, Content::kHilt});
    CHECK_EQ(t->picked().title, "No name");
    {
        const std::lock_guard hold(t.app.lock);
        t.app.names[{35, Content::kHilt}] = "Iron Hilt";
    }
    t.app.epoch = 2;
    CHECK(pump_until([&] { return t->picked().title == "Iron Hilt"; }));
    CHECK_EQ(t->lines_note(), "");
    CHECK_EQ(t->line_count(), size_t(3));   // the tree stays
    t.app.open = false;
    t.app.archive = 2;
    CHECK(pump_until([&] { return t->row_count() == 0; }));
    CHECK(!t->picked().any);
    CHECK_EQ(t->empty_text(), "Open Gw2.dat first (File menu). The recipes are read from it.");
}

CM_TEST(shell_recipes, extra_recipes_are_marked_only_when_asked) {
    int asked = 0;
    Ready t;
    t->pick(0);
    const auto known = static_cast<uint32_t>(t->picked_thing()->id);
    Tool::Host h = t.app.host();
    h.public_recipes = [&](std::string&) {
        ++asked;
        return std::vector<uint32_t>{known};
    };
    Tool tool(h);
    tool.start();
    CHECK(pump_until([&] { return !tool.busy() && tool.all(); }));
    CHECK(!tool.marks_extra());
    CHECK_EQ(asked, 0);
    CHECK(rows(tool).find("Extra") == std::string::npos);
    tool.mark_extra(true);
    CHECK(pump_until([&] { return tool.status().find("extra") != std::string::npos; }));
    CHECK_EQ(tool.status(), "9 recipes \xC2\xB7 8 extra");
    CHECK_EQ(tool.row(0).tag, "");
    CHECK_EQ(tool.row(1).tag, "Extra");
    tool.pick(1);
    CHECK_EQ(tool.picked().extra, "Extra: this recipe is not in the game's public list.");
    tool.mark_extra(false);
    CHECK(rows(tool).find("Extra") == std::string::npos);
    CHECK_EQ(tool.picked().extra, "");
    tool.mark_extra(true);   // the list is there already
    CHECK_EQ(asked, 1);
}

CM_TEST(shell_recipes, without_the_public_list_nothing_is_marked) {
    FakeApp app;
    Tool::Host h = app.host();
    h.public_recipes = [](std::string& why) { return why = "No connection.", std::vector<uint32_t>(); };
    Tool tool(h);
    tool.start();
    CHECK(pump_until([&] { return !tool.busy() && tool.all(); }));
    tool.mark_extra(true);
    CHECK(pump_until([&] { return tool.status().find("No connection.") != std::string::npos; }));
    CHECK(rows(tool).find("Extra") == std::string::npos);
}

CM_TEST(shell_recipes, a_star_brings_its_recipe_back) {
    Ready t;
    t->pick(5);
    const auto sword = t->picked_thing();
    CHECK(sword && sword->kind == "recipe" && sword->name == "Iron Sword");
    t->search("apple");
    t->show_favorite(sword->kind, sword->id);
    CHECK_EQ(t->picked().title, "Iron Sword");
    CHECK_EQ(t->picked_row(), 5);
    CHECK(t->typed().empty());
    t->show_favorite("currency", 1);   // no recipe makes it
    CHECK_EQ(t->picked_thing()->kind, "currency");
    CHECK_EQ(t->picked().title, "Coin");
    t->show_favorite("recipe", 12345);
    CHECK_EQ(t->status(), "Recipe 12345 is not in your game files any more.");
}
