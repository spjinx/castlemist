/// @file
/// @brief The cinematic player without a window (castlemist/ui/cinematic_player.h): the
///        clip clock, the plain words for what is missing, and threads that always end.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/render/cine_view.h"
#include "castlemist/ui/cinematic_player.h"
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
