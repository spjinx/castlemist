/// @file
/// @brief Tools > Transformations (castlemist/ui/shell_transformations.h): the kinds, the search,
///        the empty ones, the pictures and what is asked of the app, over a made-up archive.

#include "test_framework.h"
#include "transformation_fixture.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/ui/shell_transformations.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using TK = transform::Kind;
using Tool = TransformationTool;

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
    test::TransformationContent content;
    explicit Source(std::vector<uint32_t> files) : content{.files = std::move(files)} {}
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

// The made-up app: what it is asked for, and what it answers.
struct FakeApp {
    bool open = true, map = false, bodies_draw = true;
    uint64_t archive = 1, epoch = 1;
    std::mutex lock;
    std::vector<uint32_t> icons, drawn, dressed;
    std::vector<int> sides;   // of the icons
    std::vector<uint32_t> files{0, 100, 200, 300, 400};   ///< that the archive names; 0: none
    std::vector<Tool::Ask> models;
    std::vector<uint32_t> files_opened, objects_opened;
    std::vector<std::string> made_opened;
    int held = 0;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{
        {{67, 1000}, "Bear"}, {{410, 20}, "Bear Tonic"}, {{302, 5}, "Raptor"}, {{64, 901}, "Bite"}, {{64, 902}, "Roar"}, {{64, 904}, "Steel Skin"}};

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>(files) : nullptr; };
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
        h.drawn = [this](Gw2Dat*, uint32_t body, int) {
            const std::lock_guard hold(lock);
            drawn.push_back(body);
            return bodies_draw ? Tool::Picture{1, 1, {4, 5, 6, 255}} : Tool::Picture{};
        };
        h.model = [this](Gw2Dat*, const Tool::Ask& ask) {
            const std::lock_guard hold(lock);
            models.push_back(ask);
            if (!ask.what.look.empty()) throw std::runtime_error("cut off");
            return Tool::Answer{std::make_shared<ModelPreview>(), {}};
        };
        h.dressed = [this](Gw2Dat*, const Tool::Ask& ask, int) {
            const std::lock_guard hold(lock);
            dressed.push_back(ask.what.number);
            CHECK(ask.map && held == 1);
            return Tool::Picture{1, 1, {7, 8, 9, 255}};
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

int row_of(const Tool& t, uint32_t number) {
    for (size_t i = 0; i < t.row_count(); ++i)
        if (t.at(i)->number == number) return static_cast<int>(i);
    return -1;
}

std::string rows(const Tool& t) {
    std::string out;
    for (size_t i = 0; i < t.row_count(); ++i) out += t.row(i).number + " " + t.row(i).name + ", ";
    return out;
}

std::string lines(const Tool& t) {
    std::string out;
    for (const TransformationLine& l : t.picked().lines)
        out += (l.look == TransformationLine::Look::Head ? "# " : l.key.empty() ? "" : l.key + ") ") + l.text + (l.note.empty() ? "" : " | " + l.note) + "\n";
    return out;
}

} // namespace

CM_TEST(shell_transformations, lists_the_named_first_and_hides_the_empty) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(rows(t), "0 Bear, 2 Steel Skin, 3 Raptor, 4 Gliding Transform, ");
    CHECK_EQ(t.status(), "4 transformations \xC2\xB7 1 empty one is hidden");
    std::string side;
    for (const Tool::SideRow& s : t.side()) side += s.label + " " + std::to_string(s.count) + (s.current ? "*, " : ", ");
    CHECK_EQ(side, "Everything 4*, Tonic or item 2, Skill 1, Mount or glider 2, Creature 1, Map or story 1, Not known 0, ");
    t.pick_side(static_cast<int>(TK::Mount));
    CHECK_EQ(rows(t), "3 Raptor, 4 Gliding Transform, ");
    t.pick_side(-1);
    t.show_empty_ones(true);
    CHECK_EQ(t.row_count(), size_t(5));
    CHECK_EQ(t.status(), "5 transformations");
    t.only_with_model(true);
    CHECK_EQ(rows(t), "0 Bear, 2 Steel Skin, 3 Raptor, ");
}

CM_TEST(shell_transformations, a_row_has_its_cause_and_skills) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    const Tool::Row bear = t.row(0);
    CHECK_EQ(bear.cause, "Tonic or item: Bear Tonic");
    std::string bar;
    for (const Tool::RowSkill& s : bear.skills) bar += s.key + " " + s.name + " " + std::to_string(s.icon) + ", ";
    CHECK_EQ(bar, "1 Roar 200, 2 Bite 100, 0 Roar 200, ");   // one for each key
    CHECK_EQ(t.row(1).cause, "Skill: Steel Skin and 1 more");   // the item has no open name
    CHECK_EQ(t.row(3).cause, "Mount or glider: Gliding Transform and 1 more");
    t.show_empty_ones(true);
    CHECK(t.row(4).locked);
    CHECK_EQ(t.row(4).cause, "Not known what starts it");
    CHECK(t.row(1).skills.empty());
}

CM_TEST(shell_transformations, searches_by_name_skill_number_and_link) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.search("TONIC bear");
    CHECK_EQ(rows(t), "0 Bear, ");
    t.search("bite");
    CHECK_EQ(rows(t), "0 Bear, ");
    t.search("3");
    CHECK_EQ(rows(t), "3 Raptor, ");
    t.search("1");   // its own number shows an empty one
    CHECK_EQ(rows(t), "1 No name, ");
    t.search("");
    t.pick_side(static_cast<int>(TK::Creature));
    t.search(chat::encode_id(0x06, 904));   // a link shows what it is of whatever is picked, and picks it
    CHECK_EQ(rows(t), "2 Steel Skin, ");
    CHECK_EQ(t.picked().title, "Steel Skin");
    t.search(chat::encode_id(0x02, 72));
    CHECK_EQ(rows(t), "0 Bear, 2 Steel Skin, ");   // what gives it, and what it wears
    t.search("[&AQAAAAA=]");   // coins
    CHECK_EQ(t.row_count(), size_t(0));
    CHECK_EQ(t.empty_text(), "This link is not of an item or a skill.");
    t.pick_side(-1);
    t.search("zzz");
    CHECK_EQ(t.empty_text(), "Nothing matches.");
}

CM_TEST(shell_transformations, details_say_what_is_known) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(0);
    CHECK_EQ(t.picked().line, "Transformation 0");
    CHECK(t.picked().wiki == (WikiThing{WikiKind::Item, 72, ""}));   // what starts it
    const std::string bear = lines(t);
    for (const char* want : {"# Turns into\nBear | Creature 1000 \xC2\xB7 model file 300 \xC2\xB7 2 times the model's size\n",
                             "# Skills on its bar\n1) Roar | Skill 902\n1) Bite | Skill 901 \xC2\xB7 at times on this key\n2) Bite | Skill 901\n0) Roar | Skill 902\n",
                             "Roar | Skill 902 \xC2\xB7 on no key of its own\n", "# What starts it\nBear Tonic | Novelty 20 \xC2\xB7 from item 72\n", "It moves the camera.\n"})
        CHECK(bear.find(want) != std::string::npos);
    t.pick(row_of(t, 2));
    const std::string armor = lines(t);
    CHECK(armor.find("# Wears instead of your armor\n") != std::string::npos);
    CHECK(armor.find("The files name no skills for it.\n") != std::string::npos);
    CHECK(armor.find(" | Item 73 \xC2\xB7 through skill 904\nSteel Skin | Skill 904\n") != std::string::npos);
    t.show_empty_ones(true);
    t.pick(row_of(t, 1));
    const std::string none = lines(t);
    CHECK(none.find("The files do not say. The game's servers start it.\n# Also name its effect\n") != std::string::npos);
    CHECK_EQ(t.view_text(), "The files name no creature and no armor for it, so there is nothing to show in 3D.");
    CHECK(!t.picked().can_open);
}

CM_TEST(shell_transformations, pictures_come_from_the_body_else_an_icon) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    for (size_t i = 0; i < t.row_count(); ++i) t.picture(i, 78);
    t.icon(200, 30);
    CHECK(!t.icon(200, 30));
    CHECK(t.icon(0, 30)->px.empty());   // no icon is an answer too
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(t.picture(0, 78)->px[0], 4);
    CHECK_EQ(t.picture(1, 78)->px[0], 1);
    CHECK_EQ(t.icon(200, 30)->px[0], 1);
    CHECK(app.drawn == (std::vector<uint32_t>{300}));
    CHECK(app.icons == (std::vector<uint32_t>{200, 200}));   // the big one, for a skill and a mount skin alike, and the small one
    std::ranges::sort(app.sides);
    CHECK(app.sides == (std::vector<int>{30, 78}));
}

CM_TEST(shell_transformations, a_body_that_draws_nothing_gets_the_icon) {
    FakeApp app;
    app.bodies_draw = false;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.picture(0, 78);
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(t.picture(0, 78)->px[0], 1);
    CHECK(app.icons == (std::vector<uint32_t>{100}));   // the novelty's
}

CM_TEST(shell_transformations, without_an_icon_the_character_is_drawn_once_the_content_map_is_there) {
    FakeApp app;
    app.files[2] = 0;   // the icon of the mount skin
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    const auto raptor = static_cast<size_t>(row_of(t, 3));
    CHECK(!t.picture(raptor, 78));
    CHECK(!pump_until([&] { return t.picture(raptor, 78) != nullptr; }, 300));
    CHECK(app.dressed.empty());
    app.map = true;
    CHECK(pump_until([&] { return !t.pictures_waiting(); }));
    CHECK_EQ(t.picture(raptor, 78)->px[0], 7);
    CHECK(app.dressed == std::vector<uint32_t>{3});
    CHECK_EQ(app.held, 0);
}

CM_TEST(shell_transformations, a_star_brings_its_one_back) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(row_of(t, 0));
    const auto bear = t.picked_thing();   // the game counts them from 0, and the store takes no 0
    CHECK(bear && bear->kind == "transformation" && bear->id == kFavoriteZero && bear->name == "Bear");
    t.search("raptor");
    t.show_favorite(bear->kind, bear->id);
    CHECK_EQ(t.picked().title, "Bear");
    CHECK(t.typed().empty());
    t.show_favorite("transformation", 1);   // an empty one
    CHECK_EQ(t.at(static_cast<size_t>(t.picked_row()))->number, 1u);
    t.show_favorite("transformation", 77);
    CHECK_EQ(t.status(), "Transformation 77 is not in your game files any more.");
}

CM_TEST(shell_transformations, models_and_what_waits_for_the_content_map) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(0);   // a creature with a body needs no content map
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(app.models.size(), size_t(1));
    CHECK(t.picked().can_open);
    t.open_model();
    t.open_object();
    CHECK(app.files_opened == (std::vector<uint32_t>{300}));
    CHECK(app.objects_opened == (std::vector<uint32_t>{0}));

    t.pick(row_of(t, 2));   // armor on a body does
    CHECK(t.picked().worn);
    CHECK_EQ(app.models.size(), size_t(1));
    CHECK(t.view_text().find("content map") != std::string::npos);
    app.map = true;
    CHECK(pump_until([&] { return app.models.size() == 2 && ready(t); }));
    CHECK(app.models[1].map);
    t.set_body(3);
    CHECK(pump_until([&] { return app.models.size() == 3 && ready(t); }));
    CHECK_EQ(app.models[2].body, 3);
    CHECK_EQ(app.held, 0);   // the content map is let go of
    t.open_model();
    CHECK(app.made_opened == (std::vector<std::string>{"Steel Skin"}));

    t.pick(row_of(t, 3));
    CHECK(!t.picked().worn);
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.view_text(), "The model did not load: cut off");
}

CM_TEST(shell_transformations, another_archive_and_new_names_are_read_again) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.empty_text(), "Open Gw2.dat first (File menu). The list is read from it.");
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.row_count(), size_t(4));
    t.pick(0);
    {
        const std::lock_guard hold(app.lock);
        app.names[{67, 1000}] = "Brown Bear";
    }
    ++app.epoch;
    CHECK(pump_until([&] { return ready(t) && t.row(0).name == "Brown Bear"; }));
    CHECK_EQ(t.picked().title, "Brown Bear");
}
