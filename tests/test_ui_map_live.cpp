/// @file
/// @brief The Map window's Follow me (src/ui/detail/map_window_live.h), with a made-up game.

#include "test_framework.h"

#include "made_up_game.h"

#include "detail/map_window_live.h"

#include <cmath>
#include <memory>

namespace cu = castlemist::ui;
namespace cr = castlemist::render;
namespace fmt = castlemist::format;
using cu::MapWinFollow;
using cu::MapWinLiveState;

namespace {

constexpr uint32_t kOpen = 192711, kOther = 191000;

fmt::MapNames names() {
    return fmt::MapNames({{15, kOpen, 5, "Queensdale", "ValleyHill"}, {50, kOther, 5, "Lion's Arch", "City"}, {900, kOpen, 4, "A story", "Story"}});
}

/// A window with a game beside it, 50 frames a second.
struct Bench {
    fmt::MapNames maps = names();
    std::wstring block;
    cu::MapWinLive live;
    cr::WorldMarkers signs;
    cu::FlyState fly;
    std::unique_ptr<made_up::Writer> game;
    double now = 100;
    int behind = 0;

    explicit Bench(const wchar_t* what, MapWinFollow follow = MapWinFollow::Along) : block(made_up::block_name(what)), live(kOpen, follow, block) {}

    bool frame() {
        now += 0.02;
        cu::MapWinLive::Frame f;
        f.now = now;
        f.names = &maps;
        f.behind = [this](const float c[3], const float dir[3]) {
            ++behind;
            cu::FlyState s;
            for (int k = 0; k < 3; ++k) s.pos[k] = c[k] - dir[k] * 500, s.fwd[k] = dir[k];
            return s;
        };
        return live.tick(signs, fly, f);
    }
    /// The game writes @p g each frame, for @p n frames.
    void run(made_up::Game& g, int n) {
        if (!game) game = std::make_unique<made_up::Writer>(block);
        for (int k = 0; k < n; ++k) {
            ++g.b.tick;
            game->write(g);
            frame();
        }
    }
};

} // namespace

CM_TEST(map_live, no_game_then_a_game_then_none) {
    Bench b(L"states");
    CHECK(!b.frame());
    CHECK(b.live.state() == MapWinLiveState::Never);
    CHECK(b.live.words().find(L"Start Guild Wars 2") == 0);
    CHECK(!b.signs.shown());
    made_up::Game g;
    g.stand(1000, 2000, -100);
    b.run(g, 10);
    CHECK(b.live.state() == MapWinLiveState::Here);
    CHECK(b.signs.shown());
    // Nothing new: nothing to draw. And a loading screen takes the sign away.
    ++g.b.tick;
    b.game->write(g);
    CHECK(!b.frame());
    for (int k = 0; k < 60; ++k) b.frame();
    CHECK(b.live.state() == MapWinLiveState::Quiet);
    CHECK(!b.signs.shown());
    // The button off: the block goes, and with it all that is left of the game here.
    b.game.reset();
    b.live.stop(b.signs);
    CHECK(!made_up::Writer(b.block).ok());
}

CM_TEST(map_live, the_view_goes_along_and_lets_go) {
    Bench b(L"along");
    b.frame();
    made_up::Game g;
    g.stand(1000, 2000, -100);
    b.run(g, 10);
    CHECK_EQ(b.behind, 1);   // it was far off: put behind the character once
    CHECK(std::fabs(b.fly.pos[0] - 500) < 1 && std::fabs(b.fly.pos[1] - 2000) < 1);
    const cu::FlyState before = b.fly;
    for (int k = 1; k <= 25; ++k) {
        g.stand(1000 + 12.0f * static_cast<float>(k), 2000, -100, 1.0f);
        b.run(g, 2);
    }
    b.run(g, 10);
    CHECK(std::fabs(b.fly.pos[0] - before.pos[0] - 300) < 1);
    CHECK(b.fly.fwd[0] == before.fwd[0] && b.fly.fwd[1] == before.fwd[1]);   // the character turned, the view did not
    CHECK_EQ(b.behind, 1);
    // Looked round by hand: the view stays, the sign too.
    cu::fly_mouse(b.fly, 40, 0);
    const cu::FlyState mine = b.fly;
    g.stand(1500, 2000, -100);
    b.run(g, 10);
    CHECK(b.live.follow() == MapWinFollow::Show && b.live.let_go());
    CHECK(b.fly.pos[0] == mine.pos[0] && b.fly.fwd[0] == mine.fwd[0]);
    CHECK(b.signs.shown());
    CHECK(b.live.words().find(L"Move along") != std::wstring::npos);
    // Again: from where it looks now, since the character is in front of it and near.
    b.live.set_follow(MapWinFollow::Along);
    b.run(g, 3);
    CHECK(!b.live.let_go());
    CHECK_EQ(b.behind, 1);
    CHECK(std::fabs(b.fly.pos[0] - mine.pos[0]) < 1);
}

CM_TEST(map_live, only_showing_leaves_the_view_alone) {
    Bench b(L"show", MapWinFollow::Show);
    b.fly.pos[2] = -9000;
    b.frame();
    made_up::Game g;
    g.stand(1000, 2000, -100);
    b.run(g, 20);
    CHECK(b.signs.shown());
    CHECK(b.fly.pos[0] == 0 && b.fly.pos[1] == 0 && b.fly.pos[2] == -9000);
    CHECK(!b.live.let_go());
}

CM_TEST(map_live, the_players_camera) {
    Bench b(L"camera", MapWinFollow::Camera);
    b.frame();
    made_up::Game g;
    g.see({100, 200, -900}, {0, 0.8f, 0.6f});
    b.run(g, 10);
    CHECK(std::fabs(b.fly.pos[0] - 100) < 0.1f && std::fabs(b.fly.pos[1] - 200) < 0.1f && std::fabs(b.fly.pos[2] + 900) < 0.1f);
    CHECK(std::fabs(b.fly.fwd[1] - 0.8f) < 0.001f && std::fabs(b.fly.fwd[2] - 0.6f) < 0.001f);
    // As wide as the game's, until it goes back to its own.
    CHECK(std::fabs(b.live.fov() - 0.873f) < 0.001f);
    g.zoom(L"1.222");
    b.run(g, 2);
    CHECK(std::fabs(b.live.fov() - 1.222f) < 0.001f);
    // Upright: up is square to the look and has no lean.
    const float dot = b.fly.up[0] * b.fly.fwd[0] + b.fly.up[1] * b.fly.fwd[1] + b.fly.up[2] * b.fly.fwd[2];
    CHECK(std::fabs(dot) < 0.001f && b.fly.up[2] < -0.7f && std::fabs(b.fly.up[0]) < 0.001f);
    b.live.set_follow(MapWinFollow::Along);
    b.run(g, 2);
    CHECK(b.live.fov() == 0);
    b.live.set_follow(MapWinFollow::Camera);
    b.run(g, 2);
    CHECK(b.live.fov() > 1);
    cu::fly_mouse(b.fly, 40, 0);   // moved by hand
    b.run(g, 1);
    CHECK(b.live.let_go() && b.live.fov() == 0);
    b.live.set_follow(MapWinFollow::Camera);
    b.run(g, 2);
    b.live.stop(b.signs);
    CHECK(b.live.fov() == 0);
}

CM_TEST(map_live, on_another_map) {
    Bench b(L"other");
    b.frame();
    made_up::Game g(50);
    b.run(g, 5);
    CHECK(b.live.state() == MapWinLiveState::Elsewhere);
    CHECK_EQ(b.live.other_file(), kOther);
    CHECK_EQ(b.live.other_name(), std::string("Lion's Arch"));
    CHECK(b.live.words() == L"You are on another map: Lion's Arch.");
    CHECK(!b.signs.shown() && b.fly.pos[0] == 0);
    g.b.map = 900;   // another map id on the same ground
    b.run(g, 5);
    CHECK(b.live.state() == MapWinLiveState::Here && b.live.other_file() == 0);
    g.b.map = 4711;   // not in the game's files
    b.run(g, 5);
    CHECK(b.live.state() == MapWinLiveState::Elsewhere && b.live.other_file() == 0);
    CHECK(b.live.words().find(L"4711") != std::wstring::npos);
    // The names are not read yet: it does not guess.
    b.maps = fmt::MapNames();
    b.run(g, 1);
    CHECK(b.live.state() == MapWinLiveState::NoNames);
}

CM_TEST(map_live, the_characters_name_is_never_said) {
    Bench b(L"name");
    b.frame();
    for (const uint32_t map : {15u, 50u, 4711u}) {
        made_up::Game g(map);
        b.run(g, 5);
        CHECK(b.live.words().find(L"Nobody") == std::wstring::npos);
    }
}

CM_TEST(map_live, the_sign) {
    const float pos[3] = {100, 200, -50}, north[3] = {0, 1, 0};
    const cr::WorldMarkerSet s = cu::live_sign(pos, north, 1000);
    CHECK_EQ(s.markers.size(), size_t(1));
    CHECK(s.markers[0].label == L"You" && s.markers[0].icon == 0);
    CHECK_EQ(s.icons[0].rgba.size(), size_t(64 * 64 * 4));
    const auto& p = s.lines[0].points;
    CHECK(p.front() == p.back());
    CHECK(p[0][1] > 200 && std::fabs(p[0][0] - 100) < 0.01f);   // its nose points north
    CHECK(p[2][1] < 200);
    for (const auto& c : p) CHECK(c[2] < -50);                  // over the ground
    const cr::WorldMarkerSet far_off = cu::live_sign(pos, north, 40000);
    CHECK(far_off.lines[0].points[0][1] - 200 > 10 * (p[0][1] - 200));   // still to be seen from there
}

CM_TEST(map_live, the_saved_choices) {
    CHECK(!cu::mapwin_live_from_pref(std::nullopt) && !cu::mapwin_live_from_pref(0ul) && cu::mapwin_live_from_pref(1ul));
    CHECK(cu::mapwin_follow_from_pref(std::nullopt) == MapWinFollow::Along);
    CHECK(cu::mapwin_follow_from_pref(0ul) == MapWinFollow::Show);
    CHECK(cu::mapwin_follow_from_pref(99ul) == MapWinFollow::Along);
    CHECK(cu::mapwin_follow_from_text("Camera") == MapWinFollow::Camera);
    CHECK(!cu::mapwin_follow_from_text("on"));
}
