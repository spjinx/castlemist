/// @file
/// @brief Tools > Gem Store (castlemist/ui/shell_gem_store.h): the groups, the search, the details,
///        the pictures and what is asked of the app, over a made-up archive.

#include "gem_store_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/shell_gem_store.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = GemStoreTool;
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
    test::GemStoreContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true;
    uint64_t archive = 1, epoch = 1;
    std::mutex lock;
    std::vector<uint32_t> pictures, drawn, files, objects;
    std::vector<int> sides, drawn_sides;
    std::vector<std::string> collectibles;
    std::vector<chat::LookLink> looks;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{{{35, 70}, "Raven Helm Skin"}, {{35, 71}, "Raven Box"}, {{35, 72}, "Black Key"},
                                                               {{35, 74}, "Mini Owl"}, {{35, 75}, "Mount License"}, {{35, 79}, "Silk Outfit"},
                                                               {{302, 91}, "Striped Raptor"}};

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.prepare = [](HWND) {};
        h.names_epoch = [this] { return epoch; };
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
        h.drawn = [this](Gw2Dat*, uint32_t model, int side) {
            const std::lock_guard hold(lock);
            drawn.push_back(model);
            drawn_sides.push_back(side);
            return Tool::Picture{1, 1, {4, 5, 6, 255}};
        };
        h.read_texts = [](Gw2Dat*, const std::vector<uint32_t>& texts) {
            std::vector<cmap::GameText> out;
            for (const uint32_t t : texts) {
                if (t == 403) out.push_back({"", true});
                else if (t == 102) out.push_back({"Text 402  \nAnd more", false});   // the shop's words, and more
                else if (t == 502) out.push_back({"[[1123203]]", false});
                else if (t == 503) out.push_back({"One  \nTwo ", false});
                else out.push_back({"Text " + std::to_string(t), false});
            }
            return out;
        };
        h.open_file = [this](uint32_t file) { files.push_back(file); };
        h.open_look = [this](const chat::LookLink& l) { looks.push_back(l); };
        h.open_collectible = [this](const std::string& link) { collectibles.push_back(link); };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects.push_back(id.offset); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && t.all() && !t.texts_waiting() && !t.models_waiting(); }

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += (out.empty() ? "" : ", ") + t.row(i).name + "|" + t.row(i).about;
    return out;
}
std::string sides(const Tool& t) {
    std::string out;
    for (const Tool::SideRow& s : t.side()) out += s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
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
void pick_item(Tool& t, uint32_t item) {
    t.show({false, t.all()->all->find_item(item)});
    pump_until([&] { return ready(t); });
}
void click(Tool& t, const std::string& name) {
    const auto& blocks = t.picked().blocks;
    for (size_t b = 0; b < blocks.size(); ++b)
        for (size_t i = 0; i < blocks[b].tiles.size(); ++i)
            if (blocks[b].tiles[i].name == name) {
                t.go(b, i);
                pump_until([&] { return ready(t); });
                return;
            }
    CHECK(!"no such tile");
}

} // namespace

CM_TEST(shell_gem_store, groups_with_counts) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(sides(t), "Everything 13*, Outfits 2, Armor skins 1, Mounts and skiffs 1, Minis 1, Emotes 1, Home and homestead 1, Account upgrades 1, "
                       "Supplies and boxes 2, Story episodes 1, Packages 2, ");
    CHECK_EQ(t.row(0).name, "Black Key");   // from A to Z, those without a name last
    CHECK_EQ(t.row(12).name, "No name");
    CHECK(t.row(12).faint);
    CHECK_EQ(t.status(), "13 things");
    t.pick_side(static_cast<int>(gems::Group::Supplies));
    CHECK_EQ(rows(t), "Black Key|Item \xC2\xB7 72, Raven Box|Box with 6 things \xC2\xB7 71");
    CHECK_EQ(t.status(), "2 things of 13");
    t.pick_side(static_cast<int>(gems::Group::Outfits));
    CHECK_EQ(t.row(0).about, "Outfit \xC2\xB7 79 \xC2\xB7 other shop");
    CHECK_EQ(t.row(1).about, "Choice of 1 thing \xC2\xB7 78");
    t.pick_side(static_cast<int>(gems::Group::Packages));
    CHECK_EQ(t.row(0).about, "Package of 3 things");
    CHECK_EQ(t.row(0).file, 100u);
    t.pick_side(99);   // one that is not there
    CHECK_EQ(t.row_count(), size_t(2));
}

CM_TEST(shell_gem_store, searches_by_name_number_and_link) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.search("RAVEN box");
    CHECK_EQ(rows(t), "Raven Box|Box with 6 things \xC2\xB7 71");
    t.search("72");
    CHECK_EQ(t.row(0).name, "Black Key");
    t.search("");
    t.pick_side(static_cast<int>(gems::Group::Mounts));
    t.search("[&AgFGAAAA]");   // item 70, whatever is picked at the left: itself, then what has it in it
    CHECK_EQ(t.picked().title, "Raven Helm Skin");
    CHECK_EQ(t.row(0).name, "Raven Helm Skin");
    CHECK_EQ(t.row_count(), size_t(4));   // the box and both packages
    t.search("[&ClAAAAA=]");   // the skin it unlocks
    CHECK_EQ(t.row(0).name, "Raven Helm Skin");
    t.search("[&C1wAAAA=]");   // an outfit
    CHECK_EQ(t.row(0).name, "Silk Outfit");
    t.search("[&AgEBAAAA]");
    CHECK_EQ(t.empty_text(), "The shop does not have this one.");
    t.search("[&DgoAAAA=]");
    CHECK_EQ(t.empty_text(), "This link is not of an item, a skin or an outfit.");
    t.search("nothing at all");
    CHECK_EQ(t.empty_text(), "Nothing matches.");
}

CM_TEST(shell_gem_store, a_picked_one_shows_the_shops_words) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_item(t, 70);
    const Tool::Picked& p = t.picked();
    CHECK_EQ(p.title, "Raven Helm Skin");
    CHECK_EQ(p.line, "Item 70 \xC2\xB7 Rare \xC2\xB7 armor skin 80");
    CHECK_EQ(p.link, "[&AgFGAAAA]");
    CHECK_EQ(p.type, 35u);
    CHECK_EQ(p.id, 70u);
    CHECK_EQ(details(t), "Text 404\nText 402\nAnd more\n# In these packages \xC2\xB7 2\n[No name|Package of 3 things][No name|Package of 2 things]\n");   // 403 is locked
    pick_item(t, 79);
    CHECK_EQ(details(t), "From the game's other shop, most likely the one in China.\n");
}

CM_TEST(shell_gem_store, boxes_and_packages_open_to_their_things) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_item(t, 71);
    CHECK_EQ(details(t), "# What is in it \xC2\xB7 6\n[Raven Helm Skin|Armor skin 70][5 \xC3\x97 Black Key|Item 72]\n");
    pick_item(t, 73);
    CHECK_EQ(details(t), "# You get some of these \xC2\xB7 2\nText 302 \xC2\xB7 1\n[Mini Owl|Mini 74]\nText 303 \xC2\xB7 1\n[3 \xC3\x97 Mini Owl|Mini 74]\n");
    click(t, "Mini Owl");   // the shop does not sell it by itself
    CHECK_EQ(t.picked().title, "Mini Owl");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Item, 74, "Mini Owl"}));
    CHECK_EQ(t.picked().line, "Item 74 \xC2\xB7 Junk \xC2\xB7 mini 90");
    CHECK_EQ(t.picked_row(), -1);
    CHECK_EQ(t.picked().collectible, "[&AgFKAAAA]");
    t.pick_side(static_cast<int>(gems::Group::Packages));
    t.pick(0);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.picked().line, "Package of 3 things");
    CHECK(t.picked().wiki == WikiThing{});
    CHECK(t.picked().link.empty());
    CHECK_EQ(details(t), "One\nTwo\n# What you get \xC2\xB7 3\n[Raven Helm Skin|Armor skin][2 \xC3\x97 Black Key|Item]\n");   // its first words are not written yet
    click(t, "2 \xC3\x97 Black Key");
    CHECK_EQ(t.picked().title, "Black Key");
    CHECK_EQ(t.query().group, static_cast<int>(gems::Group::Supplies));   // the list goes to where it is
    CHECK_EQ(t.picked_row(), 0);
    t.go(99, 99);
    CHECK_EQ(t.picked().title, "Black Key");
}

CM_TEST(shell_gem_store, buttons_ask_the_app) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    pick_item(t, 70);
    CHECK_EQ(t.picked().model, 400u);
    CHECK(t.picked().can_wear);
    CHECK(t.picked().collectible.empty());
    t.open_model();
    t.open_object();
    t.wear();
    CHECK(app.files == (std::vector<uint32_t>{400}));
    CHECK(app.objects == (std::vector<uint32_t>{0}));
    CHECK_EQ(app.looks.size(), size_t(1));
    CHECK_EQ(app.looks[0].slots.size(), size_t(15));
    CHECK_EQ(int(app.looks[0].slots[5].skin), 80);   // a helm
    CHECK(!chat::encode_look(app.looks[0]).empty());
    pick_item(t, 79);
    t.wear();
    CHECK_EQ(int(app.looks.back().slots[8].skin), 92);   // an outfit, and nothing under it
    CHECK_EQ(int(app.looks.back().slots[5].skin), 0);
    t.open_collectible();
    CHECK_EQ(app.collectibles.size(), size_t(1));
    pick_item(t, 72);
    CHECK(!t.picked().can_wear);
    t.wear(), t.open_model(), t.open_collectible();   // nothing to do
    CHECK_EQ(app.looks.size(), size_t(2));
    CHECK_EQ(app.files.size(), size_t(1));
    CHECK_EQ(app.collectibles.size(), size_t(1));
    pick_item(t, 75);
    click(t, "Striped Raptor");
    CHECK_EQ(t.picked().line, "Mount skin 91");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::MountSkin, 91, "Striped Raptor"}));
}

CM_TEST(shell_gem_store, pictures_are_read_once) {
    FakeApp app;
    Tool t(app.host());
    std::vector<uint32_t> came;
    t.on_picture = [&](uint32_t file) { came.push_back(file); };
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(!t.picture(100, 60));
    CHECK(!t.picture(400, 60));
    CHECK(!t.picture(100, 60));
    CHECK(!t.picture(0, 60));
    CHECK(pump_until([&] { return came.size() == 2; }));
    CHECK_EQ(app.pictures.size(), size_t(2));
    CHECK_EQ(t.picture(100, 60)->px[0], 1);
    CHECK(t.picture(400, 60)->px.empty());   // nothing to draw: it is not asked for again
    CHECK(!t.drawn(426));                   // nothing is picked
    pick_item(t, 70);
    CHECK(!t.picked().draws);            // armor: it has its colors on a body only
    pick_item(t, 75);
    click(t, "Striped Raptor");
    CHECK(t.picked().draws);
    CHECK(!t.drawn(426));
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(t.drawn(426)->px[0], 4);
    CHECK(app.drawn == (std::vector<uint32_t>{200}));
    CHECK(app.drawn_sides == std::vector<int>{426});
    CHECK(std::ranges::all_of(app.sides, [](int s) { return s == 60; }));
    // As large as it is drawn: on a screen of another scale it is another picture.
    CHECK(!t.picture(100, 40));
    CHECK(pump_until([&] { return came.size() == 3; }));
    CHECK_EQ(app.sides.back(), 40);
    CHECK(t.picture(100, 40) && t.picture(100, 60));
}

CM_TEST(shell_gem_store, another_archive_is_read_again) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), "Open Gw2.dat first (File menu). The list is read from it.");
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return ready(t); }));
    pick_item(t, 72);
    {   // names that were downloaded meanwhile
        const std::lock_guard hold(app.lock);
        app.names[{35, 72}] = "White Key";
    }
    ++app.epoch;
    CHECK(pump_until([&] { return ready(t) && t.picked().title == "White Key"; }));
    ++app.archive;
    CHECK(pump_until([&] { return ready(t) && !t.picked().any; }));
    CHECK_EQ(t.row_count(), size_t(13));
}

CM_TEST(shell_gem_store, a_star_brings_its_thing_back) {
    FakeApp app;
    Tool t(app.host());
    CHECK(!t.picked_thing());
    t.show_favorite("gem-item", 72);   // asked for before the list is there
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.picked().title, "Black Key");
    const auto key = t.picked_thing();
    CHECK(key && key->kind == "gem-item" && key->id == 72 && key->name == "Black Key");
    t.pick_side(static_cast<int>(gems::Group::Packages));
    t.pick(0);
    const auto package = t.picked_thing();
    CHECK(package && package->kind == "gem-package" && package->picture == 100);
    t.search("raven box");
    t.show_favorite("gem-package", package->id);
    CHECK_EQ(t.picked_thing()->id, package->id);
    t.show_favorite("gem-item", 999);
    CHECK_EQ(t.status(), "Gem Store item 999 is not in your game files any more.");
}
