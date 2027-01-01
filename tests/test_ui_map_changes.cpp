/// @file
/// @brief The Map window's layer "What changed" (src/ui/detail/map_window_changes.h) and what What's new says about a
///        map (src/ui/detail/map_notes_job.h), over made-up maps and notes.

#include "test_framework.h"

#include "castlemist/db/map_note_store.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/map_changes.h"
#include "castlemist/world/map_notes.h"
#include "castlemist/world/world_scene.h"
#include "detail/map_notes_job.h"
#include "detail/map_window_changes.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace w = castlemist::world;
namespace ui = castlemist::ui;
using castlemist::db::MapNoteStore;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_map_changes_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path index = root / "gw2_index.db";
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) fs::remove(entry.path(), ec);
        fs::remove(root, ec);
    }
};

w::NotedProp prop(uint32_t model, float x, uint32_t number) {
    w::NotedProp p;
    p.file_id = model;
    p.pos = {x, 0, -50};
    p.reach = 100;
    p.shape = model;
    p.prop = number;
    return p;
}

/// Props 0 and 1 stay, model 7 moves, 8 goes, 9 comes; the ground gets a hill and a hole.
struct TwoMaps {
    w::MapNote was, now;
    w::WorldScene scene;   ///< the map as it is now
    TwoMaps() {
        was.props = {prop(5, 0, 0), prop(5, 1000, 1), prop(7, 2000, 2), prop(8, 5000, 3), prop(8, 6000, 4)};
        now.props = {prop(5, 0, 0), prop(5, 1000, 1), prop(7, 2500, 2), prop(9, 9000, 3)};
        for (w::MapNote* n : {&was, &now}) {
            n->ground.nx = n->ground.ny = 4;
            n->ground.side = 100;
            n->ground.west = -200;
            n->ground.north = 200;
            n->ground.z.assign(16, 0.0f);
        }
        now.ground.z[5] = 60;
        now.ground.z[6] = -60;
        for (const auto& p : now.props) {
            w::PropInstance s;
            std::copy(p.pos.begin(), p.pos.end(), s.pos);
            scene.props.push_back(s);
        }
    }
};

void note(MapNoteStore& store, const std::string& revision, int64_t seen, uint32_t map, uint32_t crc, const w::MapNote& n) {
    std::string error;
    CHECK(store.begin(revision, seen, error));
    castlemist::db::MapFile file;
    file.map = map;
    file.offset = 512ull * crc;
    file.stored = 4000;
    file.crc = crc;
    CHECK(store.add(revision, file, w::kNoteWithShapes, w::squeezed_note(n), error));
    CHECK(store.finish(revision, w::kMostNoteBytes, error));
    CHECK_EQ(error, std::string());
}

} // namespace

CM_TEST(map_changes_layer, shapes_of_what_changed) {
    TwoMaps m;
    const w::MapChanges c = w::compare_maps(m.was, m.now);
    CHECK_EQ(w::changes_summary(c), std::string("1 prop new, 2 gone, 1 moved, ground changed in 1 place"));
    std::vector<uint32_t> asked;
    const auto none = [&](uint32_t id) { return asked.push_back(id), std::shared_ptr<const castlemist::render::PreparedModel>(); };
    const ui::MapChangeShapes s = ui::change_shapes(c, m.scene, false, none);
    CHECK_EQ(s.of.size(), c.all.size());
    CHECK(asked == std::vector<uint32_t>{8});   // once for two that are gone
    size_t shapes = 0;
    for (size_t i = 0; i < c.all.size(); ++i) {
        const auto [first, n] = s.of[i];
        shapes += n;
        const w::MapChange& one = c.all[i];
        if (one.what == w::MapChange::What::Ground) {
            CHECK_EQ(n, 2u);   // the hill and the hole have a colour each
            CHECK(s.shapes[first].mesh && s.shapes[first + 1].mesh && s.shapes[first].color != s.shapes[first + 1].color);
            continue;
        }
        CHECK_EQ(n, 1u);
        const auto& shape = s.shapes[first];
        if (one.how == w::MapChange::How::Gone) {
            CHECK_EQ(shape.prop, -1);
            CHECK(!shape.model);
            CHECK_EQ(shape.world[12], one.before.pos[0]);
        } else {
            CHECK_EQ(shape.prop, static_cast<int>(one.after.prop));
        }
    }
    CHECK_EQ(shapes, s.shapes.size());

    // On the map as it was the new one is the one it does not have.
    w::WorldScene old;
    for (const auto& p : m.was.props) {
        w::PropInstance one;
        std::copy(p.pos.begin(), p.pos.end(), one.pos);
        old.props.push_back(one);
    }
    asked.clear();
    ui::change_shapes(c, old, true, none);
    CHECK(asked == std::vector<uint32_t>{9});
}

CM_TEST(map_changes_layer, signs) {
    TwoMaps m;
    const w::MapChanges c = w::compare_maps(m.was, m.now);
    size_t moved = 0;
    while (c.all[moved].how != w::MapChange::How::Moved) ++moved;
    const auto set = ui::change_signs(c, m.scene.terrain, static_cast<int>(moved));
    CHECK_EQ(set.markers.size(), 1u);
    CHECK_EQ(set.markers[0].pos[0], 2500.0f);
    CHECK(set.markers[0].label.find(L"Moved") != std::wstring::npos);
    CHECK_EQ(set.lines.size(), 2u);   // the way, and where it was
    CHECK_EQ(set.lines[0].points.size(), 2u);
    CHECK_EQ(set.lines[0].points[0][0], 2000.0f);
    CHECK_EQ(set.lines[0].points[1][0], 2500.0f);
    const auto nothing = ui::change_signs(w::MapChanges{}, m.scene.terrain, -1);
    CHECK(nothing.lines.empty() && nothing.markers[0].label.empty());
}

CM_TEST(map_changes_layer, what_a_map_can_be_compared_with) {
    Scratch scratch;
    castlemist::render::WorldView view;
    ui::MapWinChanges::Frame f;
    f.view = &view;
    f.scene = std::make_shared<w::WorldScene>();
    f.dat = std::make_shared<Gw2Dat>();
    ui::MapWinChanges::Env env;
    int asked = 0;
    const auto get = [&] { return ++asked, env; };

    ui::MapWinChanges off(5);
    off.tick(f, get);
    CHECK_EQ(asked, 0);   // off: nothing of it runs
    off.show(true);
    off.tick(f, get);
    CHECK(off.choices().empty());
    CHECK(off.note().find("Open or build the index") != std::string::npos);

    // An index whose notes were never made, as after the update of Castlemist.
    const std::u8string at = scratch.index.u8string();
    env = {std::string(at.begin(), at.end()), "now"};
    ui::MapWinChanges fresh(5);
    fresh.show(true);
    fresh.tick(f, get);
    CHECK(fresh.choices().empty() && !fresh.working());
    CHECK(fresh.note().find("not seen an update") != std::string::npos);

    TwoMaps m;
    std::string error;
    {
        const auto store = MapNoteStore::open(MapNoteStore::default_path(scratch.index), error);
        CHECK(store != nullptr);
        note(*store, "first", 1796688000, 5, 1, m.was);
        note(*store, "second", 1796688000 + 7 * 86400, 5, 2, m.now);
        note(*store, "now", 1796688000 + 14 * 86400, 5, 3, m.now);
    }
    // The list opened again finds them.
    fresh.show(false);
    fresh.show(true);
    fresh.tick(f, get);
    CHECK_EQ(fresh.choices().size(), 2u);   // not what the map is now
    CHECK_EQ(fresh.choices()[0].name, std::string("The game of 2026-12-15"));
    CHECK_EQ(fresh.choice(), 0);
    CHECK_EQ(fresh.before().revision, std::string("second"));
    fresh.pick(ui::MapBefore{"", "D:\\old\\Gw2.dat", 0});
    CHECK_EQ(fresh.choices().size(), 3u);
    CHECK_EQ(fresh.choice(), 2);

    // The What's new window asks for one: the next window of that map starts with it, no other.
    std::string dat_path = "today";
    std::optional<MftData> entry;
    ui::start_map_changes({6, {"first", "", 0}, false, std::nullopt});
    CHECK(!ui::take_map_changes(5, dat_path, entry)->before().any());
    ui::start_map_changes({5, {"first", "", 0}, false, std::nullopt});
    const auto asked_for = ui::take_map_changes(5, dat_path, entry);
    asked_for->show(true);
    asked_for->tick(f, get);
    CHECK_EQ(asked_for->choice(), 1);
    CHECK_EQ(asked_for->before().revision, std::string("first"));
    CHECK_EQ(dat_path, std::string("today"));
    // The map as it was: from the other file.
    ui::start_map_changes({5, {"", "older", 0}, true, std::nullopt});
    CHECK(ui::take_map_changes(5, dat_path, entry)->before_shown());
    CHECK_EQ(dat_path, std::string("older"));
}

CM_TEST(map_changes_layer, what_the_news_say_about_a_map) {
    Scratch scratch;
    TwoMaps m;
    std::string error;
    const fs::path notes = MapNoteStore::default_path(scratch.index);
    castlemist::db::NewsEntry n;
    n.file_id = 5;
    Gw2Dat dat;
    CHECK(ui::map_news(dat, notes, n, "first", "second").words.find("was not written down") != std::string::npos);
    {
        const auto store = MapNoteStore::open(notes, error);
        CHECK(store != nullptr);
        note(*store, "first", 1, 5, 1, m.was);
        note(*store, "second", 2, 5, 2, m.now);
        note(*store, "third", 3, 5, 3, m.now);
    }
    const ui::MapNews news = ui::map_news(dat, notes, n, "first", "second");
    CHECK_EQ(news.words, std::string("1 prop new, 2 gone, 1 moved, ground changed in 1 place."));
    CHECK(news.can_show);
    const ui::MapNews same = ui::map_news(dat, notes, n, "second", "third");
    CHECK_EQ(same.words, std::string("Nothing you can see changed."));
    CHECK(!same.can_show);
}
