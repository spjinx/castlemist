/// @file
/// @brief The cinematic player without a window (castlemist/ui/cinematic_player.h): the
///        clip clock, the plain words for what is missing, and threads that always end.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/render/cine_view.h"
#include "castlemist/ui/cinematic_player.h"
#include "detail/cinematic_scene.h"
#include "removable_device.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>

using namespace castlemist::ui::shell;
namespace ex = castlemist::extract;

namespace {

ex::CinematicTrackView curve(int type, float v) {
    ex::CinematicTrackView t;
    t.type = static_cast<uint8_t>(type);
    t.curveKey = {{0, v, 0, 0}};
    return t;
}

/// One camera, one model with a file and one without, a picture.
std::shared_ptr<ex::CinematicView> a_scene(bool map = true) {
    auto v = std::make_shared<ex::CinematicView>();
    v->ok = true;
    v->version = 36;
    auto& s = v->sequence.emplace_back();
    s.length = 5;
    if (map) s.map = L"Map\\Kryta\\ValleyHill.amap2";
    ex::CinematicGroupView g;
    g.kind = ex::CinematicGroupKind::Camera;
    g.track = {curve(24, 1), curve(25, 2), curve(26, 3)};
    s.trackGroup.push_back(g);
    g.kind = ex::CinematicGroupKind::Model;
    s.trackGroup.push_back(g);
    g.kind = ex::CinematicGroupKind::Image;
    s.trackGroup.push_back(g);
    return v;
}

/// The UI thread's queue, run by hand.
struct Queue {
    std::mutex m;
    std::deque<std::function<void()>> jobs;
    void post(std::function<void()> f) {
        std::lock_guard<std::mutex> lock(m);
        jobs.push_back(std::move(f));
    }
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::lock_guard<std::mutex> lock(m);
                if (jobs.empty()) return;
                f = std::move(jobs.front());
                jobs.pop_front();
            }
            f();
        }
    }
    template <class Done>
    bool until(Done done, int ms = 20000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!done()) {
            if (std::chrono::steady_clock::now() > end) return false;
            run();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return true;
    }
};

} // namespace

CM_TEST(cinematic_player, clip_clock) {
    CHECK_EQ(cine_clip_pose({}, 1, false).clip, -1);
    // One clip: around and around, or once and held.
    CHECK_NEAR(cine_clip_pose({2.0}, 5.0, false).seconds, 1.0, 1e-9);
    CHECK_NEAR(cine_clip_pose({2.0}, 5.0, true).seconds, 2.0, 1e-9);
    // A way in, then the loop.
    CHECK_EQ(cine_clip_pose({1.0, 2.0}, 0.5, false).clip, 0);
    const CineClipPose p = cine_clip_pose({1.0, 2.0}, 4.5, false);
    CHECK_EQ(p.clip, 1);
    CHECK_NEAR(p.seconds, 1.5, 1e-9);
    // Damaged numbers.
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    for (const double t : {nan, inf, -inf, -3.0})
        for (const double d : {nan, inf, -1.0, 0.0}) {
            const CineClipPose q = cine_clip_pose({d, d}, t, false);
            CHECK(q.clip == 0 || q.clip == 1);
            CHECK(std::isfinite(q.seconds));
        }
}

CM_TEST(cinematic_player, an_editor_helper_is_not_drawn) {
    ModelPreview m;
    m.materials.resize(2);
    m.meshes.resize(3);
    m.meshes[1].materialIndex = 1;
    m.meshes[2].materialIndex = 2;   // no such material: `actionpoint`, `scaleref`
    cine_drop_standins(m);
    CHECK_EQ(m.meshes.size(), size_t{2});
    if (m.meshes.size() != 2) return;
    CHECK(m.meshes[1].materialIndex == 1);
    m.materials.clear();             // a model without any keeps its shape
    cine_drop_standins(m);
    CHECK(m.meshes.size() == 2);
}

CM_TEST(cinematic_player, a_models_own_clips_come_first) {
    // Names of the letters a, b and c, the last without its way in (04) and loop (08).
    const uint64_t a = 1, b = 2, c = 3, c_in = c | (4ull << 60), c_loop = c | (8ull << 60);
    const std::vector<uint64_t> names = {a, b, /* the other file's: */ b, c_in, c_loop};
    CHECK(cine_find_clips(names, 2, a) == std::vector<int>{0});
    CHECK(cine_find_clips(names, 2, b) == std::vector<int>{1});
    CHECK(cine_find_clips(names, 1, b) == std::vector<int>{1});
    CHECK(cine_find_clips(names, 0, b) == std::vector<int>{1});
    CHECK((cine_find_clips(names, 2, c) == std::vector<int>{3, 4}));
    CHECK(cine_find_clips(names, 2, 99).empty());
    CHECK(cine_find_clips(names, 99, b) == std::vector<int>{1});
    CHECK(cine_find_clips({}, 0, a).empty());
}

CM_TEST(cinematic_player, an_actor_brings_its_lamps) {
    ModelPreview m;
    std::vector<castlemist::render::CineLamp> out;
    std::array<float, 16> world{2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 100, 0, 0, 1};
    cine_add_lamps(m, -1, 0, {}, world, 1, out);
    CHECK(out.empty());
    EffectLightCPU l;
    l.pos[0] = 1, l.pos[1] = 2, l.pos[2] = 3;
    l.color[0] = 1, l.color[1] = 0.5f, l.color[2] = 0;
    l.intensity = 4;
    l.nearDistance = 10;
    l.farDistance = 50;
    l.boneJoint = 1;
    m.effectLights = {l};
    // The second bone lifts by ten; the actor is twice as large and stands at 100.
    std::vector<float> palette(32, 0.0f);
    for (const size_t i : {0, 5, 10, 15, 16, 21, 26, 31}) palette[i] = 1;
    palette[16 + 14] = 10;
    cine_add_lamps(m, -1, 0, palette, world, 0.5f, out);
    CHECK_EQ(out.size(), size_t{1});
    if (out.size() != 1) return;
    CHECK_NEAR(out[0].pos[0], 102, 1e-4);
    CHECK_NEAR(out[0].pos[1], 4, 1e-4);
    CHECK_NEAR(out[0].pos[2], 26, 1e-4);
    CHECK_NEAR(out[0].color[0], 2, 1e-5);   // half faded: half the light
    CHECK_NEAR(out[0].color[1], 1, 1e-5);
    CHECK_NEAR(out[0].full, 10, 1e-5);
    CHECK_NEAR(out[0].reach, 50, 1e-5);
    // A bone the palette does not have: the resting place.
    out.clear();
    m.effectLights[0].boneJoint = 7;
    cine_add_lamps(m, -1, 0, palette, world, 1, out);
    CHECK_EQ(out.size(), size_t{1});
    if (!out.empty()) CHECK_NEAR(out[0].pos[2], 6, 1e-4);
}

CM_TEST(cinematic_player, says_what_is_missing) {
    const auto play = ex::make_cinematic_play(*a_scene(), 0);
    CHECK(play.ok);
    CineLoadFacts f;
    f.map_wanted = f.map_loaded = true;
    f.clips_missing = 2;
    f.props_left = 40;
    CHECK_EQ(cine_missing(play, f),
             std::string("Not shown: 1 actor (your character, or one the game picks); 2 animations the "
                         "models do not have; 1 picture laid over the screen; 40 map models far away."));
    f = {};
    f.map_wanted = true;
    f.map_why = "it did not load";
    CHECK(cine_missing(play, f).find("the map (it did not load; a plain floor stands in)") != std::string::npos);
    CHECK_EQ(cine_nothing_to_show(play), std::string());
    CHECK(cine_nothing_to_show(play, "you stopped the loading").find("missing: you stopped the loading.") != std::string::npos);
    CHECK_FALSE(cine_nothing_to_show(ex::make_cinematic_play(*a_scene(false), 0)).empty());
    CHECK_FALSE(cine_nothing_to_show(ex::CinematicPlay{}).empty());
}

CM_TEST(cinematic_player, no_archive_ends_in_words_and_no_thread_stays) {
    Queue q;
    {
        CinematicPlayer::Env env;
        env.dat_path = "there/is/no/such.dat";
        env.post = [&q](std::function<void()> f) { q.post(std::move(f)); };
        CinematicPlayer p(std::move(env));
        p.open(a_scene(), 0);
        CHECK(p.state().open);
        CHECK(p.state().loading);
        CHECK(q.until([&] { return !p.state().loading; }));
        CHECK_FALSE(p.state().error.empty());
        // Nothing to load at all.
        p.open(nullptr, 0);
        CHECK_FALSE(p.state().loading);
        CHECK_FALSE(p.state().error.empty());
        // Opened, cancelled and dropped again and again: late results reach nobody.
        for (int i = 0; i < 6; ++i) {
            p.open(a_scene(), 0);
            if (i % 2) p.cancel();
            p.want({});
        }
        p.close();
        CHECK_FALSE(p.state().open);
        q.run();
        CHECK_FALSE(p.state().open);
    }
    q.run();
    CHECK(CinematicPlayer::wait_idle(std::chrono::seconds(20)));
}

CM_TEST(cinematic_player, damaged_camera_keys_stay_finite) {
    auto v = a_scene();
    for (const float bad : {3.4e38f, -3.4e38f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        v->sequence[0].trackGroup[0].track.clear();
        for (const int type : {13, 24, 25, 26, 27, 28, 29}) v->sequence[0].trackGroup[0].track.push_back(curve(type, bad));
        castlemist::render::WorldCamera c;
        CHECK(cine_scene_camera(ex::make_cinematic_play(*v, 0), 1.0, c));
        for (int k = 0; k < 3; ++k) {
            CHECK(std::abs(c.pos[k]) <= 1e7f);
            CHECK(std::isfinite(c.fwd[k]) && std::isfinite(c.up[k]));
        }
        CHECK(c.fovY > 0.0f && c.fovY < 3.2f);
    }
}

/// With the real archive: an actor that is cloth and nothing else (32725) stands in the picture.
CM_TEST(cinematic_player, an_actor_made_of_cloth_is_drawn) {
    const char* dat = std::getenv("GW2_TEST_DAT");
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!dat || !tpl || !castlemist::tpl::load_from_file(tpl, err)) SKIP_NO_DATA("set GW2_TEST_DAT and GW2_TEST_TEMPLATE");
    castlemist::test::RemovableDevices devices;
    {
        castlemist::render::CineView probe;
        if (!probe.create()) SKIP_NO_DATA("no Direct3D 12 software device");
    }
    auto scene = a_scene(false);
    for (auto& g : scene->sequence[0].trackGroup)
        if (g.kind == ex::CinematicGroupKind::Model) {
            auto& p = g.prop.emplace_back();
            p.type = static_cast<uint8_t>(ex::cinematic_file_property(scene->version));
            p.fileId = 32725;
        }
    Queue q;
    struct Idle {
        ~Idle() { CinematicPlayer::wait_idle(std::chrono::seconds(20)); }
    } idle;
    CinePicture shot;
    bool answered = false;
    CinematicPlayer::Env env;
    env.dat_path = dat;
    env.post = [&q](std::function<void()> f) { q.post(std::move(f)); };
    env.picture = [&](CinePicture&& p) { shot = std::move(p), answered = true; };
    CinematicPlayer p(std::move(env));
    p.open(scene, 0);
    CHECK(q.until([&] { return p.state().ready; }, 60000));
    CHECK(p.state().missing.find("effects only") == std::string::npos);
    CineShot s;
    s.camera = p.state().front;
    s.width = 128;
    s.height = 128;
    p.want(s);
    CHECK(q.until([&] { return answered; }));
    CHECK_EQ(shot.rgba.size(), size_t{128 * 128 * 4});
    int drawn = 0;
    for (size_t i = 0; i + 3 < shot.rgba.size(); i += 4)
        drawn += std::abs(shot.rgba[i] - shot.rgba[0]) + std::abs(shot.rgba[i + 1] - shot.rgba[1]) > 8;
    CHECK(drawn > 300);
}

/// With the real archive: a model of 305 bones moves, a clip nobody has is told, and the look can
/// change at any time.
CM_TEST(cinematic_player, a_big_dragon_plays_and_the_look_changes_while_it_does) {
    const char* dat = std::getenv("GW2_TEST_DAT");
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!dat || !tpl || !castlemist::tpl::load_from_file(tpl, err)) SKIP_NO_DATA("set GW2_TEST_DAT and GW2_TEST_TEMPLATE");
    castlemist::test::RemovableDevices devices;
    {
        castlemist::render::CineView probe;
        if (!probe.create()) SKIP_NO_DATA("no Direct3D 12 software device");
    }
    auto scene = a_scene(false);
    for (auto& g : scene->sequence[0].trackGroup)
        if (g.kind == ex::CinematicGroupKind::Model) {
            auto& p = g.prop.emplace_back();
            p.type = static_cast<uint8_t>(ex::cinematic_file_property(scene->version));
            p.fileId = 2586609;
            auto& t = g.track.emplace_back();
            t.type = 3;
            for (const auto& [at, name] : {std::pair{1.0f, "shotA010"}, {3.0f, "nosuchclip"}}) {
                ex::CinematicTrigger k;
                k.time = at;
                k.token1 = castlemist::model::tokenizeBoneName(name);
                t.triggerKey.push_back(k);
            }
        }
    Queue q;
    struct Idle {
        ~Idle() { CinematicPlayer::wait_idle(std::chrono::seconds(20)); }
    } idle;
    CinePicture shot;
    bool answered = false;
    CinematicPlayer::Env env;
    env.dat_path = dat;
    env.post = [&q](std::function<void()> f) { q.post(std::move(f)); };
    env.picture = [&](CinePicture&& p) { shot = std::move(p), answered = true; };
    CinematicPlayer p(std::move(env));
    using castlemist::render::WorldShading;
    p.set_look(WorldShading::Geometry);   // before any scene: kept
    p.open(scene, 0);
    CHECK(p.state().look == WorldShading::Geometry);
    CHECK(q.until([&] { return p.state().ready && !p.state().loading; }, 60000));
    CHECK(p.state().missing.find("1 animation the models do not have") != std::string::npos);
    const auto take = [&](double t) {
        CineShot s;
        s.time = t;
        s.camera = p.state().front;
        s.width = 128;
        s.height = 128;
        answered = false;
        p.want(s);
        CHECK(q.until([&] { return answered; }, 60000));
        CHECK_EQ(shot.time, t);
        CHECK_EQ(shot.rgba.size(), size_t{128 * 128 * 4});
        return shot.rgba;
    };
    const auto differ = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        int n = 0;
        for (size_t i = 0; i + 3 < std::min(a.size(), b.size()); i += 4) n += std::abs(a[i + 1] - b[i + 1]) > 12;
        return n;
    };
    const auto rest = take(0.5), plain = take(2.0);
    CHECK(differ(rest, plain) > 300);
    p.set_look(WorldShading::Materials);
    const auto materials = take(2.0);
    CHECK(p.state().look_ready);
    // The game's shaders come while pictures are asked for: none is left out, Materials shows until then.
    p.set_look(WorldShading::InGame);
    CHECK_FALSE(p.state().look_ready);
    CHECK(p.state().loading);
    CHECK(differ(take(2.0), materials) < 100);
    int pictures = 0;
    while (p.state().loading && pictures < 2000) take(1.0 + 0.001 * ++pictures);
    CHECK_FALSE(p.state().loading);
    CHECK(p.state().look_ready);
    CHECK(q.until([&, seen = uint64_t{0}]() mutable {   // its materials are on the card
        take(2.0);
        const bool same = seen == p.state().content;
        seen = p.state().content;
        return same;
    }, 60000));
    CHECK(p.state().look_note.empty());
    CHECK(differ(take(2.0), rest) > 300);
    CHECK(differ(take(2.0), materials) > 300);   // the game's own shaders, not Materials
    p.set_look(WorldShading::Materials);
    CHECK(p.state().look_ready);
    CHECK(take(2.0) == materials);
    // Picked while the scene still loads, and left again at once.
    p.set_look(WorldShading::Shader);
    p.open(scene, 0);
    CHECK_FALSE(p.state().look_ready);
    p.close();
}

/// With the real archive, a scene that is ready while its map is still looked for.
CM_TEST(cinematic_player, every_shot_is_answered_a_lost_card_comes_back_and_cancel_ends_the_wait) {
    const char* dat = std::getenv("GW2_TEST_DAT");
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!dat || !tpl || !castlemist::tpl::load_from_file(tpl, err)) SKIP_NO_DATA("set GW2_TEST_DAT and GW2_TEST_TEMPLATE");
    castlemist::test::RemovableDevices devices;
    {
        castlemist::render::CineView probe;
        if (!probe.create()) SKIP_NO_DATA("no Direct3D 12 software device");
    }
    devices.made = 0;
    Queue q;
    struct Idle {  // the threads use the queue, also when a check above has failed
        ~Idle() { CinematicPlayer::wait_idle(std::chrono::seconds(20)); }
    } idle;
    int drawn = 0, failed = 0, asked = 0;
    CinematicPlayer::Env env;
    env.dat_path = dat;
    env.post = [&q](std::function<void()> f) { q.post(std::move(f)); };
    env.picture = [&](CinePicture&& p) { ++(p.rgba.empty() ? failed : drawn); };
    env.map_finder = [&](std::function<bool()> quit) {
        ++asked;
        return [quit](const std::wstring&, std::string&) -> uint32_t {
            while (!quit()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return 0;
        };
    };
    {
        CinematicPlayer p(std::move(env));
        p.open(a_scene(), 0);
        CHECK(q.until([&] { return p.state().ready; }, 60000));
        CineShot s;
        s.width = 64;
        s.height = 36;
        p.want(s);
        CHECK(q.until([&] { return drawn == 1; }));
        // Numbers past every limit are put right; a size that cannot be drawn is answered too.
        s.camera.pos[0] = s.camera.fwd[1] = 3.4e38f;
        s.camera.fovY = std::numeric_limits<float>::infinity();
        p.want(s);
        CHECK(q.until([&] { return drawn == 2; }));
        s.width = 100000;
        p.want(s);
        CHECK(q.until([&] { return failed == 1; }));
        // The card goes: the scene loads again by itself, once.
        s = {};
        s.width = 64;
        s.height = 36;
        devices.remove_all();
        p.want(s);
        CHECK(q.until([&] { return failed == 2 && asked == 2; }));
        CHECK(q.until([&] { return p.state().ready; }, 60000));
        CHECK(p.state().error.empty());
        CHECK_EQ(devices.made, 2);
        CHECK_EQ(asked, 2);
        p.want(s);
        CHECK(q.until([&] { return drawn == 3; }));
        // Cancel ends the wait for the names, and says so.
        p.cancel();
        CHECK(q.until([&] { return !p.state().loading; }));
        CHECK(p.state().error.find("you stopped the loading") != std::string::npos);
        // Gone again at once: words, no endless loading.
        p.open(a_scene(), 0);
        CHECK(q.until([&] { return p.state().ready; }, 60000));
        p.want(s);
        CHECK(q.until([&] { return drawn == 4; }));
        devices.remove_all();
        p.want(s);
        CHECK(q.until([&] { return !p.state().error.empty(); }));
        CHECK(p.state().error.find("graphics card was reset") != std::string::npos);
        // Left while it waits for the names: the way out does not wait for the loader.
        p.open(a_scene(), 0);
        CHECK(q.until([&] { return p.state().ready; }, 60000));
    }
    CHECK(CinematicPlayer::wait_idle(std::chrono::seconds(5)));
    q.run();
}

/// A cut or a jump in time starts a new picture; a camera's own flight does not.
CM_TEST(cinematic_player, tells_a_cut_from_a_flight) {
    auto v = a_scene();
    auto& groups = v->sequence[0].trackGroup;
    groups[0].name = 11;
    groups[0].track[0].curveKey = {{0, 0, 0, 0}, {2, 6000, 6000, 6000}, {2.01f, 9000, 0, 0}};   // 3,000 a second, then it is elsewhere
    ex::CinematicGroupView second = groups[0];
    second.name = 22;
    second.track[0].curveKey = {{0, 9000, 0, 0}};
    groups.push_back(second);
    ex::CinematicGroupView cuts;
    cuts.kind = ex::CinematicGroupKind::CameraCuts;
    cuts.track.resize(1);
    cuts.track[0].type = 6;
    for (const auto& [time, name] : {std::pair{0.0f, 11}, {4.0f, 22}}) {
        ex::CinematicTrigger k;
        k.time = time;
        k.token1 = static_cast<uint64_t>(name);
        cuts.track[0].triggerKey.push_back(k);
    }
    groups.push_back(cuts);
    const ex::CinematicPlay play = ex::make_cinematic_play(*v, 0);
    CHECK_EQ(play.camera_at(4.5), 1);
    CHECK_FALSE(cine_jumps(play, 1.0, 1.0));
    CHECK_FALSE(cine_jumps(play, 1.0, 1.016));
    CHECK_FALSE(cine_jumps(play, 1.0, 1.9));    // a slow computer
    CHECK(cine_jumps(play, 1.99, 2.02));        // the keys cut
    CHECK(cine_jumps(play, 3.99, 4.01));        // the cut list does, though both stand in one place
    CHECK_FALSE(cine_jumps(play, 4.01, 4.03));
    CHECK(cine_jumps(play, 3.0, 2.9));          // back
    CHECK(cine_jumps(play, 0.5, 3.0));          // far on
    CHECK(cine_jumps(play, -1.0, 0.5));         // the first
}

CM_TEST(cinematic_player, a_fast_flight_is_no_cut) {
    auto v = a_scene();
    // 50,000 in four seconds, softly in and out: 18,750 a second in the middle.
    v->sequence[0].trackGroup[0].track[0].curveKey = {{0, 0, 0, 0}, {4, 50000, 0, 0}};
    const ex::CinematicPlay play = ex::make_cinematic_play(*v, 0);
    for (double t = 0; t < 4; t += 1.0 / 60) CHECK_FALSE(cine_jumps(play, t, t + 1.0 / 60));
    for (double t = 0; t < 3.5; t += 0.5) CHECK_FALSE(cine_jumps(play, t, t + 0.5));
}
