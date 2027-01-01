/// @file
/// @brief The Map window's prop list without a window (castlemist/ui/shell_map_props.h):
///        the folder tree, the filter, stepping through placements, the bounded picture
///        store, the picture queue and the camera for one prop; and one real picture.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_map_props.h"
#include "castlemist/world/world_scene.h"
#include "castlemist/extract/entry_extractor.h"
#include "detail/map_window.h"
#include "ripper_real_data.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sh = castlemist::ui::shell;
namespace world = castlemist::world;

namespace {

/// Models 100, 200, ... with @p placed[i] placements of model i, 10 units apart along x.
world::WorldScene scene_of(const std::vector<int>& placed) {
    world::WorldScene s;
    for (size_t m = 0; m < placed.size(); ++m) {
        s.models.push_back({static_cast<uint32_t>((m + 1) * 100)});
        for (int k = 0; k < placed[m]; ++k) {
            world::PropInstance p;
            p.model = static_cast<uint32_t>(m);
            p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
            p.world[12] = 10.0f * static_cast<float>(s.props.size());
            s.props.push_back(p);
        }
    }
    return s;
}

std::vector<sh::MapPropModel> sample() {
    static const std::map<uint32_t, std::string> paths = {
        {100, "Prop\\Setdressing\\Valley\\Lionsarch\\Crate.amdl2"},
        {200, "Prop\\Setdressing\\Valley\\Lionsarch\\Barrel.amdl2"},
        {300, "prop\\setdressing\\Arid\\Pot.amdl2"},   // the same folders in another case
        {500, "Creature\\Crab.amdl2"},
    };
    return sh::map_prop_models(scene_of({3, 1, 2, 4, 1, 0, 2}), [](uint32_t id) {
        const auto it = paths.find(id);
        return it == paths.end() ? std::string() : it->second;
    });
}

/// The rows as text: two spaces per level, "+" / "-" for a closed / open folder.
std::string shape(const sh::MapPropTree& t) {
    std::string s;
    for (const sh::MapPropRow& r : t.rows()) {
        s += std::string(static_cast<size_t>(r.depth) * 2, ' ');
        if (r.folder) s += r.open ? "- " : "+ ";
        s += r.name + " " + (r.folder ? std::to_string(r.models) + "/" : "") + std::to_string(r.placed) + "\n";
    }
    return s;
}

size_t row_named(const sh::MapPropTree& t, const std::string& name) {
    for (size_t i = 0; i < t.rows().size(); ++i)
        if (t.rows()[i].name == name) return i;
    return t.rows().size();
}

template <class F>
bool wait_for(F&& f) {
    for (int i = 0; i < 1000; ++i) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

} // namespace

CM_TEST(shell_map_props, only_placed_models_are_listed) {
    const auto v = sample();
    CHECK_EQ(v.size(), size_t(6));   // model 600 has no placement
    CHECK_EQ(v[0].file_id, 100u);
    CHECK_EQ(v[0].props.size(), size_t(3));
    CHECK_EQ(v[5].model, 6u);
    CHECK_EQ(v[5].props[1], 12u);
    CHECK(v[3].path.empty());
}

CM_TEST(shell_map_props, tree_groups_by_folder_with_unknown_last) {
    sh::MapPropTree t;
    t.set(sample());
    const std::string none = sh::kMapPropNoPath;
    // At first the top folders are open and the rest closed.
    CHECK_EQ(shape(t), "- Creature 1/1\n  Crab.amdl2 1\n- Prop 3/6\n  + Setdressing 3/6\n+ " + none + " 2/6\n");
    CHECK(t.toggle(row_named(t, "Setdressing")));
    CHECK(t.toggle(row_named(t, "Valley")));
    CHECK(t.toggle(row_named(t, "Lionsarch")));
    CHECK(t.toggle(row_named(t, none)));
    CHECK_EQ(shape(t),
             "- Creature 1/1\n  Crab.amdl2 1\n- Prop 3/6\n  - Setdressing 3/6\n    + Arid 1/2\n    - Valley 2/4\n"
             "      - Lionsarch 2/4\n        Barrel.amdl2 1\n        Crate.amdl2 3\n- " +
                 none + " 2/6\n  File 400 4\n  File 700 2\n");
    CHECK_FALSE(t.toggle(row_named(t, "Barrel.amdl2")));
    CHECK_FALSE(t.toggle(999));
    CHECK(t.toggle(row_named(t, "Prop")));
    CHECK_EQ(row_named(t, "Setdressing"), t.rows().size());

    // Late names: the opened folders stay as they were.
    CHECK(t.toggle(row_named(t, "Prop")));
    t.set(sample());
    CHECK(row_named(t, "Barrel.amdl2") < t.rows().size());
}

CM_TEST(shell_map_props, without_any_name_the_group_is_open) {
    sh::MapPropTree t;
    t.set(sh::map_prop_models(scene_of({1, 2}), {}));
    CHECK_EQ(shape(t), std::string("- ") + sh::kMapPropNoPath + " 2/3\n  File 100 1\n  File 200 2\n");
    t.set({});
    CHECK(t.rows().empty());
}

CM_TEST(shell_map_props, filter_takes_words_and_ids) {
    sh::MapPropTree t;
    t.set(sample());
    t.set_filter("LIONS bar");
    CHECK_EQ(t.matches(), size_t(1));
    CHECK_EQ(shape(t), "- Prop 1/1\n  - Setdressing 1/1\n    - Valley 1/1\n      - Lionsarch 1/1\n        Barrel.amdl2 1\n");
    t.set_filter("valley/lionsarch");   // either slash
    CHECK_EQ(t.matches(), size_t(2));
    t.set_filter("700");
    CHECK_EQ(shape(t), std::string("- ") + sh::kMapPropNoPath + " 1/2\n  File 700 2\n");
    // A folder closed under one filter is open again under the next.
    CHECK(t.toggle(0));
    CHECK_EQ(t.rows().size(), size_t(1));
    t.set_filter("70");
    CHECK_EQ(t.rows().size(), size_t(2));
    t.set_filter("no such prop");
    CHECK_EQ(t.matches(), size_t(0));
    CHECK(t.rows().empty());
    t.set_filter("   ");   // only spaces: no filter
    CHECK_EQ(t.matches(), size_t(6));
}

CM_TEST(shell_map_props, reveal_opens_the_folders_above) {
    sh::MapPropTree t;
    t.set(sample());
    const int crate = t.item_of_model(0);
    CHECK(crate >= 0);
    CHECK_EQ(t.row_of(crate), -1);
    const int row = t.reveal(crate);
    CHECK(row >= 0);
    CHECK_EQ(t.rows()[static_cast<size_t>(row)].name, std::string("Crate.amdl2"));
    t.set_filter("crab");
    CHECK_EQ(t.reveal(crate), -1);   // the filter hides it
    CHECK_EQ(t.reveal(-1), -1);
    CHECK_EQ(t.item_of_model(5), -1);   // never placed
}

CM_TEST(shell_map_props, filter_is_fast_on_a_big_map) {
    std::vector<sh::MapPropModel> v;
    for (uint32_t i = 0; i < 8000; ++i) {
        sh::MapPropModel m;
        m.model = i;
        m.file_id = 100000 + i;
        m.props = {i};
        if (i % 3) m.path = "Prop\\Set" + std::to_string(i % 97) + "\\Sub" + std::to_string(i % 13) + "\\Model" + std::to_string(i) + ".amdl2";
        v.push_back(std::move(m));
    }
    sh::MapPropTree t;
    t.set(std::move(v));
    const auto t0 = std::chrono::steady_clock::now();
    for (const char* q : {"m", "mo", "mod", "model", "model7", "model77", "", "sub3 9"}) t.set_filter(q);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8;
    std::printf("    8000 models: %.1f ms a filter\n", ms);
    CHECK(ms < 250);   // a debug build on a busy machine
}

CM_TEST(shell_map_props, placements_step_round_from_the_nearest) {
    const world::WorldScene s = scene_of({5});   // x = 0, 10, 20, 30, 40
    const float from[3] = {31, 0, 0};
    const std::vector<uint32_t> want = {3, 4, 2, 1, 0};
    CHECK(sh::map_prop_order(s, {0, 1, 2, 3, 4}, from) == want);
    world::WorldScene bad = s;
    bad.props[3].world[12] = std::nanf("");
    CHECK_EQ(sh::map_prop_order(bad, {0, 1, 2, 3, 4}, from).back(), 3u);
    CHECK_EQ(sh::map_prop_step(0, 5, 1), size_t(1));
    CHECK_EQ(sh::map_prop_step(4, 5, 1), size_t(0));
    CHECK_EQ(sh::map_prop_step(0, 5, -1), size_t(4));
    CHECK_EQ(sh::map_prop_step(0, 1, -1), size_t(0));
    CHECK_EQ(sh::map_prop_step(3, 0, 1), size_t(0));
    CHECK_EQ(sh::map_prop_position(2, 41), std::string("3 of 41"));
    CHECK_EQ(sh::map_prop_position(0, 0), std::string());
    CHECK_EQ(sh::map_prop_textures_text({1003105, 1493728, 0, 1003105, 740535}),
             std::string("Textures changed: 3 (1003105, 1493728, 740535)"));
    CHECK_EQ(sh::map_prop_textures_text({0, 0}), std::string());
}

CM_TEST(shell_map_props, picture_store_is_bounded) {
    sh::MapPropCache<int> c(3);
    for (int i = 1; i <= 3; ++i) c.put(static_cast<uint32_t>(i), i * 10);
    CHECK(c.find(1) && *c.find(1) == 10);   // 1 is now the newest, 2 the oldest
    c.put(4, 40);
    CHECK_EQ(c.size(), size_t(3));
    CHECK_FALSE(c.has(2));
    CHECK(c.has(1) && c.has(3) && c.has(4));
    c.put(3, 33);   // replaced, not added
    CHECK_EQ(c.size(), size_t(3));
    CHECK_EQ(*c.find(3), 33);
    for (uint32_t i = 100; i < 1100; ++i) c.put(i, 0);
    CHECK_EQ(c.size(), size_t(3));
    c.clear();
    CHECK(c.find(3) == nullptr);
}

// The list's picture shows a model as most of its placements on this map look.
CM_TEST(shell_map_props, the_look_most_placements_have) {
    castlemist::world::WorldScene s;
    s.models = {{10}};
    s.props.resize(5);
    s.props[1].blit[0] = 7;
    s.props[2].blit[0] = 8;
    s.props[2].color[2] = 0xFF;
    s.props[3] = s.props[2];
    s.props[3].constants = {{"prkfall", {1, 1, 0, 0}, 0}};   // no matter to a picture
    const auto look = sh::map_prop_look(s, {0, 1, 2, 3, 99});
    CHECK_EQ(look.blit[0], 8u);
    CHECK_EQ(int(look.color[2]), 0xFF);
    CHECK(sh::map_prop_look(s, {4, 1}) == castlemist::world::PropSwap{});   // the first of equals
    CHECK(sh::map_prop_look(s, {}) == castlemist::world::PropSwap{});
}

CM_TEST(shell_map_props, pictures_are_made_off_thread_and_the_last_wish_counts) {
    struct Gate {
        std::mutex m;
        std::condition_variable cv;
        bool open = false;
        std::vector<uint32_t> made;
        std::thread::id thread;
    };
    auto g = std::make_shared<Gate>();
    sh::MapPropPictures::Make make = [g](const sh::MapPropWant& w) {
        std::unique_lock<std::mutex> l(g->m);
        g->made.push_back(w.model);
        g->thread = std::this_thread::get_id();
        g->cv.notify_all();
        g->cv.wait(l, [&] { return g->open; });
        if (w.model == 3) throw std::runtime_error("bad model");
        sh::MapPropPicture p;
        p.size = 1;
        p.rgba = {1, 2, 3, 4};
        return p;
    };
    auto pics = std::make_unique<sh::MapPropPictures>(std::move(make));
    // Models 1 and 4 are one file with two material sets: a picture each.
    pics->want({{1, 90, nullptr, 7}, {2, 91, nullptr}});
    CHECK(wait_for([&] { const std::lock_guard<std::mutex> l(g->m); return g->made.size() == 1; }));
    // The list scrolled on: 2 is no longer wanted; 1 is in hand and not asked for twice.
    pics->want({{3, 92, nullptr}, {1, 90, nullptr, 7}, {4, 90, nullptr, 8}, {4, 90, nullptr, 8}});
    CHECK_EQ(pics->waiting(), size_t(3));
    {
        const std::lock_guard<std::mutex> l(g->m);
        g->open = true;
    }
    g->cv.notify_all();
    CHECK(wait_for([&] { return pics->waiting() == 0; }));
    const std::vector<sh::MapPropPicture> done = pics->take();
    CHECK_EQ(done.size(), size_t(3));
    if (done.size() != 3) return;
    CHECK_EQ(done[0].model, 1u);
    CHECK_EQ(done[1].model, 3u);
    CHECK_EQ(done[1].size, 0);   // it failed: nothing to show, and the worker lives on
    CHECK_EQ(done[2].model, 4u);
    CHECK_EQ(done[2].size, 1);
    CHECK(pics->take().empty());
    CHECK(g->thread != std::this_thread::get_id());

    // Closed while a picture is in hand: no wait, and the worker ends by itself.
    {
        const std::lock_guard<std::mutex> l(g->m);
        g->open = false;
        g->made.clear();
    }
    pics->want({{5, 93, nullptr}, {6, 94, nullptr}});
    CHECK(wait_for([&] { const std::lock_guard<std::mutex> l(g->m); return g->made.size() == 1; }));
    const auto t0 = std::chrono::steady_clock::now();
    pics.reset();
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(1));
    {
        const std::lock_guard<std::mutex> l(g->m);
        g->open = true;
    }
    g->cv.notify_all();
    CHECK(wait_for([&] { return g.use_count() == 1; }));   // the thread let go of all it held
    CHECK_EQ(g->made.size(), size_t(1));                   // 6 was never started
}

CM_TEST(shell_map_props, without_a_window_there_is_nothing) {
    CHECK_EQ(sh::map_props_stamp(), uint64_t(0));
    CHECK_EQ(sh::map_props_window(), uint64_t(0));
    CHECK(sh::map_props_of_window().empty());
    CHECK(sh::map_props_pictures(96) == nullptr);
    CHECK_FALSE(sh::map_prop_show(0, 0));
    CHECK_FALSE(sh::map_prop_model_of(0).has_value());
    sh::map_prop_clear();
}

CM_TEST(shell_map_props, camera_looks_at_the_prop_from_an_open_side) {
    using castlemist::ui::mapwin_prop_camera;
    castlemist::render::WorldCamera from;   // looking along +X
    const float c[3] = {1000, 2000, -300};
    auto dist = [&](const castlemist::render::WorldCamera& k) {
        return std::hypot(k.pos[0] - c[0], k.pos[1] - c[1], k.pos[2] - c[2]);
    };
    const auto free = mapwin_prop_camera(from, c, 100, {});
    CHECK(free.pos[0] < c[0]);        // the side it already faced
    CHECK(free.pos[2] < c[2]);        // above it (up is -Z)
    CHECK(dist(free) > 100 / std::sin(from.fovY / 2));   // all of it in view
    for (int k = 0; k < 3; ++k) CHECK_NEAR(free.pos[k] + free.fwd[k] * dist(free), c[k], 0.5f);
    // A wall on that side: another side is taken.
    const auto round = mapwin_prop_camera(from, c, 100, [&](const float eye[3], const float centre[3], float) {
        return eye[0] < centre[0] - 1 ? 0.5f : 1.0f;
    });
    CHECK(round.pos[0] >= c[0] - 1);
    // Closed all round: the most open.
    const auto best = mapwin_prop_camera(from, c, 100, [&](const float eye[3], const float centre[3], float) {
        return eye[1] > centre[1] + 100 ? 0.9f : 0.1f;
    });
    CHECK(best.pos[1] > c[1] + 100);
    // Map-sized and broken sizes stay in view of the far plane.
    CHECK(dist(mapwin_prop_camera(from, c, 1e7f, {})) <= from.farDist * 0.51f);
    CHECK(std::isfinite(mapwin_prop_camera(from, c, std::nanf(""), {}).pos[0]));
}

CM_TEST(shell_map_props, real_prop_has_a_picture) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    // Prop\Architecture\Valley\Divinitystands\Breadbasket2.amdl2 (gw2-collision-manifest.md)
    const auto t0 = std::chrono::steady_clock::now();
    const sh::MapPropPicture p = sh::make_map_prop_picture(dat, {0, 91409, nullptr}, 96);
    std::printf("    %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    CHECK_EQ(p.size, 96);
    CHECK_EQ(p.rgba.size(), size_t(96 * 96 * 4));
    size_t solid = 0, coloured = 0;
    for (size_t i = 0; i + 3 < p.rgba.size(); i += 4) {
        if (!p.rgba[i + 3]) continue;
        ++solid;
        coloured += std::abs(int(p.rgba[i]) - int(p.rgba[i + 2])) > 8 ? 1 : 0;
    }
    CHECK(solid > 96 * 96 / 20);
    CHECK(solid < 96 * 96);
    CHECK(coloured > solid / 4);   // textured, not the plain grey of a missing texture
    CHECK_EQ(sh::make_map_prop_picture(dat, {0, 4294967295u, nullptr}, 96).size, 0);
}

CM_TEST(shell_map_props, what_a_stand_holds_is_no_prop_of_its_own) {
    world::WorldScene s = scene_of({2, 1});
    s.models.push_back(world::PropModel{0, 0, 0});
    world::PropInstance held = s.props[1];
    held.model = 2;
    held.on = 1;
    s.props.push_back(held);
    const std::vector<sh::MapPropModel> all = sh::map_prop_models(s, nullptr);
    CHECK_EQ(all.size(), size_t{2});
    for (const sh::MapPropModel& m : all) CHECK(m.file_id != 0);
}
