/// @file
/// @brief Tools > Collectibles (castlemist/ui/shell_collectibles.h): the kinds, the search, the
///        public lists, the pictures and what is asked of the app, over a made-up archive.

#include "collectible_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_collectibles.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>
#include <stdexcept>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using collect::Collectible;
using collect::NoModel;
using CK = collect::Kind;
using Tool = CollectibleTool;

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
    test::CollectibleContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true, map = false;
    uint64_t archive = 1, epoch = 1;
    std::shared_ptr<const PublicLists> lists;
    std::string lists_note;
    std::mutex lock;
    std::vector<uint32_t> icons, drawn;
    std::vector<int> sides;   // of the icons
    std::vector<Tool::Ask> models;
    std::vector<uint32_t> files_opened, objects_opened;
    std::vector<std::string> made_opened;
    int lists_asked = 0, held = 0;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{{{302, 1}, "Fire Raptor"}, {{48, 5}, "Mini Choya"}, {{51, 40}, "Fancy Winter Outfit"}};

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
        h.drawn = [this](Gw2Dat*, const Tool::Ask& ask, int) {
            const std::lock_guard hold(lock);
            drawn.push_back(ask.file);
            return ask.file ? Tool::Picture{1, 1, {4, 5, 6, 255}} : Tool::Picture{};
        };
        h.model = [this](Gw2Dat*, const Tool::Ask& ask) {
            {
                const std::lock_guard hold(lock);
                models.push_back(ask);
            }
            if (ask.file == 401) throw std::runtime_error("cut off");
            return Tool::Answer{std::make_shared<ModelPreview>(), {}};
        };
        h.text = [](Gw2Dat*, uint32_t text) { return "About " + std::to_string(text); };
        h.public_lists = [this] {
            const std::lock_guard hold(lock);
            ++lists_asked;
            return Tool::Lists{lists, lists_note};
        };
        h.hold_map = [this] {
            const std::lock_guard hold(lock);
            ++held;
            return std::shared_ptr<void>(nullptr, [this](void*) {
                const std::lock_guard freed(lock);
                --held;
            });
        };
        h.open_file = [this](uint32_t file) { files_opened.push_back(file); };
        h.open_made = [this](std::shared_ptr<ModelPreview>, const std::string& title, const std::string&) { made_opened.push_back(title); };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects_opened.push_back(id.offset); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && t.all(); }

int row_of(const Tool& t, CK kind, uint32_t id) {
    for (size_t i = 0; i < t.row_count(); ++i)
        if (t.at(i)->kind == kind && t.at(i)->id == id) return static_cast<int>(i);
    return -1;
}

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += std::string(collect::kind_word(t.at(i)->kind)) + " " + std::to_string(t.at(i)->id) + ", ";
    return out;
}

PublicLists lists_with(std::vector<uint32_t> mounts, std::vector<uint32_t> minis) {
    PublicLists l;
    l.ids = {std::move(mounts), std::move(minis), {20, 21}, {30}, {40}};
    l.time = 1767052800;
    return l;
}

} // namespace

CM_TEST(shell_collectibles, public_lists_go_to_a_file_and_back) {
    const PublicLists l = lists_with({1, 2, 900}, {5});
    const auto back = read_public_lists(write_public_lists(l));
    CHECK(back.has_value());
    CHECK(back->ids == l.ids);
    CHECK_EQ(back->time, l.time);
    CHECK(back->has(CK::Mount, 900));
    CHECK(!back->has(CK::Mini, 900));
    for (const char* bad : {"", "[]", "{}", R"({"version":1,"time":5,"ids":{"minis":[1]}})", R"({"version":2})", R"({"version":1,"time":"x","ids":{}})"})
        CHECK(!read_public_lists(bad));
}

CM_TEST(shell_collectibles, an_id_list_is_a_list_of_numbers) {
    CHECK(*read_id_list("[3,1,2]") == (std::vector<uint32_t>{1, 2, 3}));
    for (const char* bad : {"", "[]", R"({"text":"API not active"})", "[1,-2]", "[1,\"2\"]", "[99999999999]"}) CHECK(!read_id_list(bad));
}

CM_TEST(shell_collectibles, lists_a_kind_and_counts_all) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(rows(t), "Mount skin 1, Mount skin 900, Mount skin 901, ");
    std::string side;
    for (const Tool::SideRow& s : t.side())
        if (s.count || s.group < 0) side += s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    CHECK_EQ(side, "Everything 9, Mount skins 3*, Raptor 1, Chairs 1, Other mounts 1, Minis 2, Novelties 2, Chairs 1, Tonics 1, Gliders 1, Outfits 1, ");
    CHECK_EQ(t.row(0).name, "Fire Raptor");
    CHECK(t.row(1).locked);
    t.pick_side(static_cast<int>(CK::Mount), static_cast<int>(collect::Mount::Raptor));
    CHECK_EQ(rows(t), "Mount skin 1, ");
    t.pick_side(-1, -1);
    CHECK_EQ(t.row_count(), size_t(9));
    CHECK_EQ(t.status(), "9 entries");
}

CM_TEST(shell_collectibles, searches_by_name_number_and_link) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(-1, -1);
    t.search("CHOYA");
    CHECK_EQ(rows(t), "Mini 5, ");
    t.search("raptor fire");
    CHECK_EQ(rows(t), "Mount skin 1, ");
    t.search("40");
    CHECK_EQ(rows(t), "Outfit 40, ");
    // A link shows what it is of whatever kind is picked, and picks it.
    t.search("");
    t.pick_side(static_cast<int>(CK::Glider), -1);
    t.search("[&AgFGAAAA]");   // an item can give more than one
    CHECK_EQ(rows(t), "Mount skin 1, Novelty 20, ");
    CHECK_EQ(t.picked().title, "Fire Raptor");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::MountSkin, 1, "Fire Raptor", 70}));
    CHECK_EQ(t.picked().link, "[&AgFGAAAA]");
    const std::string outfit = t.all()->list.back().link();
    t.search(outfit);
    CHECK_EQ(rows(t), "Outfit 40, ");
    t.search("[&AQAAAAA=]");   // coins
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), "This link is not of a collectible.");
}

CM_TEST(shell_collectibles, not_in_the_public_list) {
    FakeApp app;
    app.lists = std::make_shared<PublicLists>(lists_with({1}, {5}));
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(-1, -1);
    CHECK_EQ(app.lists_asked, 0);   // nothing goes online before it is asked for
    t.only_not_public(true);
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(rows(t), "Mount skin 900, Mount skin 901, Mini 6, ");
    t.pick(0);
    CHECK_EQ(t.picked().not_public, "The game's public list does not have it.");
    t.only_not_public(false);
    CHECK_EQ(t.row_count(), size_t(9));
    t.pick(row_of(t, CK::Mini, 5));
    CHECK_EQ(t.picked().not_public, "");
    t.only_not_public(true);
    CHECK_EQ(app.lists_asked, 1);
}

CM_TEST(shell_collectibles, without_the_public_list_it_says_so) {
    FakeApp app;
    app.lists_note = "The game's public list could not be read. No connection.";
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.only_not_public(true);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), app.lists_note);
    CHECK_EQ(t.picked().not_public, "");
}

CM_TEST(shell_collectibles, pictures_come_from_the_icon_else_the_model) {
    FakeApp app;
    Tool t(app.host());
    std::vector<size_t> came;
    t.on_row = [&](size_t row) { came.push_back(row); };
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(-1, -1);
    for (size_t i = 0; i < t.row_count(); ++i) CHECK(!t.picture(i, 96));
    CHECK(pump_until([&] { return came.size() == 9; }));
    std::ranges::sort(app.icons);
    CHECK(app.icons == (std::vector<uint32_t>{100, 100, 100, 500, 600}));
    CHECK_EQ(app.drawn.size(), size_t(4));   // no icon: skins 900 and 901, mini 6, novelty 21
    CHECK_EQ(t.picture(0, 96)->px[0], 1);
    CHECK(t.picture(static_cast<size_t>(row_of(t, CK::Mount, 900)), 96)->px.empty());   // nothing to draw: it is not asked for again
    CHECK_EQ(t.pictures_waiting(), size_t(0));
    // On a screen of another scale all are read again, as large as they are drawn there.
    CHECK(std::ranges::all_of(app.sides, [](int s) { return s == 96; }));
    CHECK(!t.picture(0, 144));
    CHECK(pump_until([&] { return t.pictures_waiting() == 0; }));
    CHECK_EQ(app.sides.back(), 144);
    CHECK(t.picture(0, 144) != nullptr);
}

CM_TEST(shell_collectibles, a_picked_one_gets_its_model_and_words) {
    FakeApp app;
    app.map = true;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(0);
    CHECK(pump_until([&] { return ready(t) && !t.picked().about.empty(); }));
    CHECK_EQ(t.picked().line, "Mount skin 1 \xC2\xB7 Raptor");
    CHECK_EQ(t.picked().about, "About 11");
    CHECK_EQ(t.picked().files, "Model file 200 \xC2\xB7 Icon file 100");
    CHECK_EQ(app.models.back().file, 200u);
    CHECK(app.models.back().map);
    CHECK_EQ(app.held, 0);   // the content map is let go of
    t.open_model();
    t.open_object();
    CHECK(app.files_opened == (std::vector<uint32_t>{200}));
    CHECK_EQ(app.objects_opened.size(), size_t(1));
}

CM_TEST(shell_collectibles, one_with_more_models_steps_through_them) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_side(static_cast<int>(CK::Novelty), -1);
    t.pick(row_of(t, CK::Novelty, 20));
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.picked().models, size_t(2));
    CHECK_EQ(app.models.back().file, 400u);
    t.step_model(-1);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(app.models.back().file, 401u);
    CHECK_EQ(t.view_text(), "The model did not load: cut off");
    t.pick(row_of(t, CK::Novelty, 21));
    CHECK_EQ(t.picked().link, "");
    CHECK(!t.picked().can_open);
    CHECK_EQ(t.view_text(), collect::no_model_text(NoModel::NoEffect));
}

CM_TEST(shell_collectibles, dyes_and_outfits_wait_for_the_content_map) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(0);   // dyed: shown at once, and again with its colours
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(app.models.size(), size_t(1));
    CHECK(!app.models[0].map);
    CHECK_EQ(t.view_note(), "Its own colors come when the content map is read.");
    app.map = true;
    CHECK(pump_until([&] { return app.models.size() == 2 && ready(t); }));
    CHECK(app.models[1].map);
    CHECK_EQ(t.view_note(), "");

    t.pick_side(static_cast<int>(CK::Outfit), -1);
    t.pick(0);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK(t.picked().worn);
    CHECK_EQ(app.models.back().file, 0u);
    t.set_body(3);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(app.models.back().body, 3);
    t.open_model();
    CHECK(app.made_opened == (std::vector<std::string>{"Fancy Winter Outfit"}));
}

CM_TEST(shell_collectibles, another_archive_is_read_again) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), "Open Gw2.dat first (File menu). The list is read from it.");
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.row_count(), size_t(3));
    // Names that were downloaded meanwhile.
    {
        const std::lock_guard hold(app.lock);
        app.names[{302, 900}] = "Blue Beetle";
    }
    ++app.epoch;
    CHECK(pump_until([&] { return t.row(1).name == "Blue Beetle"; }));
}

CM_TEST(shell_collectibles, a_model_stands_with_its_ground_idle) {
    using Clips = std::vector<std::pair<std::string, float>>;
    CHECK_EQ(Tool::standing_clip({}), -1);
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}}), -1);
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"TiredIdle", 2.0f}, {"ummidlelong", 9.0f}, {"ummidle ", 3.0f}}), 3);
    CHECK_EQ(Tool::standing_clip(Clips{{"uwmidle ", 3.0f}, {"wgmidle ", 2.0f}}), 1);
    // A glider hangs in its loop, not in its start or its end.
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"StowedA", 9.0f}, {"glider04", 1.0f}, {"glider12", 2.0f}, {"glider08", 1.5f}}), 4);
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"bufft04", 0.3f}, {"bufft12", 5.0f}, {"bufft08", 3.3f}}), 3);
    // Nothing is called a loop: the longest.
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"wave", 1.0f}, {"ballet", 30.0f}}), 2);
}

CM_TEST(shell_collectibles, a_weapon_stands_as_it_is_held) {
    using Clips = std::vector<std::pair<std::string, float>>;
    // The hit is the longest and shows the bare blade.
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.17f}, {"StowedA", 0.13f}, {"DrawingA", 0.13f}, {"DrawnA", 0.13f}, {"StowingA", 0.13f}, {"HitTDay", 3.3f}}), 3);
    CHECK_EQ(Tool::standing_clip(Clips{{"drawnb08", 4.0f}, {"drawna04", 1.0f}, {"DrawnA ", 1.0f}, {"drawna08", 2.0f}}), 3);
    CHECK_EQ(Tool::standing_clip(Clips{{"drawnb08", 4.0f}, {"DrawnA", 1.0f}}), 1);
    CHECK_EQ(Tool::standing_clip(Clips{{"drawing04", 4.0f}, {"drawna12", 1.0f}, {"wave", 5.0f}}), 2);
}

CM_TEST(shell_collectibles, a_weapon_of_several_colors_stands_as_the_plain_one) {
    using Clips = std::vector<std::pair<std::string, float>>;
    constexpr uint64_t red = 11, plain = 12;
    const extract::ClipVisTracks no_red{{red, {0.0f}}}, no_plain{{plain, {0.0f}}};
    const Clips sword{{"zeropose", 0.03f}, {"DrawnA", 1.0f}, {"DrawnD", 1.0f}};
    CHECK_EQ(Tool::standing_clip(sword, {}, {no_red, no_plain, no_red}, {red, plain}), 2);
    CHECK_EQ(Tool::standing_clip(sword, {}, {no_plain, no_plain, no_red}, {red, plain}), 1);
    CHECK_EQ(Tool::standing_clip(sword), 1);
}

CM_TEST(shell_collectibles, a_clip_that_hides_a_part_is_not_how_a_model_stands) {
    using Clips = std::vector<std::pair<std::string, float>>;
    const Clips door{{"zeropose", 0.03f}, {"open", 1.0f}, {"demolish", 9.0f}};
    CHECK_EQ(Tool::standing_clip(door), 2);
    using enum extract::ClipShows;
    CHECK_EQ(Tool::standing_clip(door, {Whole, Whole, Some}), 1);
    CHECK_EQ(Tool::standing_clip(door, {Whole, Some, Some}), -1);   // at rest
    // What it is for says more: a glider's pack goes when it opens, a sword leaves its sheath, and an idle is an idle.
    for (const char* name : {"glider08", "drawna"}) {
        CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {name, 1.0f}}, {Whole, Some}), 1);
        CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {name, 1.0f}}, {Whole, Nothing}), -1);
    }
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"idle", 1.0f}}, {Whole, Nothing}), 1);
    // The glider folded away is longer and shows nothing of it.
    CHECK_EQ(Tool::standing_clip(Clips{{"zeropose", 0.03f}, {"gliderback08", 4.0f}, {"glider08", 2.0f}}, {Some, Nothing, Whole}), 2);
}
