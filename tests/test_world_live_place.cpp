/// @file
/// @brief The running game's position (castlemist/world/live_place.h), from made-up blocks.

#include "test_framework.h"

#include "made_up_game.h"

#include "castlemist/world/live_place.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <limits>
#include <thread>
#include <vector>

namespace cw = castlemist::world;

namespace {
cw::LivePlace read(const made_up::Game& g) {
    cw::LivePlace p;
    CHECK(cw::read_live_place(&g.b, sizeof g.b, p));
    return p;
}
bool near_to(float a, float b, float by = 0.05f) { return std::fabs(a - b) <= by; }
} // namespace

CM_TEST(live_place, metres_with_y_up_become_map_units_with_z_down) {
    made_up::Game g(15, 4242);
    // 10 m east, 3 m up, 20 m north; the character looks north, the camera east and down.
    const float at[3] = {10, 3, 20}, to[3] = {0, 0, 1}, cam[3] = {-1, 5, 2}, see[3] = {0.8f, -0.6f, 0};
    std::memcpy(g.b.avatar, at, sizeof at);
    std::memcpy(g.b.avatar_front, to, sizeof to);
    std::memcpy(g.b.camera, cam, sizeof cam);
    std::memcpy(g.b.camera_front, see, sizeof see);
    g.b.ui_state = 0x08;
    const cw::LivePlace p = read(g);
    CHECK_EQ(p.map_id, 15u);
    CHECK_EQ(p.process, 4242u);
    CHECK(p.front);
    CHECK(near_to(p.pos[0], 393.7f) && near_to(p.pos[1], 787.4f) && near_to(p.pos[2], -118.11f));
    CHECK(near_to(p.dir[0], 0) && near_to(p.dir[1], 1) && near_to(p.dir[2], 0));
    CHECK(near_to(p.eye[0], -39.37f) && near_to(p.eye[1], 78.74f) && near_to(p.eye[2], -196.85f));
    CHECK(near_to(p.look[0], 0.8f) && near_to(p.look[1], 0) && near_to(p.look[2], 0.6f));   // down is +Z
}

CM_TEST(live_place, what_is_no_place_is_refused) {
    cw::LivePlace p;
    made_up::Game g;
    CHECK(cw::read_live_place(&g.b, sizeof g.b, p));
    CHECK(!cw::read_live_place(nullptr, sizeof g.b, p));
    CHECK(!cw::read_live_place(&g.b, sizeof g.b - 1, p));
    made_up::Game none;
    none.b = {};   // nobody has written yet
    CHECK(!cw::read_live_place(&none.b, sizeof none.b, p));
    made_up::Game other;
    wcscpy(other.b.name, L"Another Game");   // other games fill the same block
    CHECK(!cw::read_live_place(&other.b, sizeof other.b, p));
    made_up::Game no_map(0);
    CHECK(!cw::read_live_place(&no_map.b, sizeof no_map.b, p));
    made_up::Game broken;
    broken.b.avatar[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!cw::read_live_place(&broken.b, sizeof broken.b, p));
}

CM_TEST(live_place, the_field_of_view_is_found_in_the_identity) {
    made_up::Game g;
    CHECK(near_to(read(g).fov, 0.873f, 0.0005f));
    g.zoom(L"1.222");
    CHECK(near_to(read(g).fov, 1.222f, 0.0005f));
    // What follows the end of the text is left from a longer one.
    wcscpy(g.b.identity, L"{\"name\":\"fov\"}");
    CHECK(read(g).fov == 0);
    for (const wchar_t* bad : {L"0.000", L"", L"-1.000", L"nan", L"50.000", L"99999999999"}) {
        g.zoom(bad);
        CHECK(read(g).fov == 0);   // no field of view, but a place all the same
    }
    // No end, and the key in the very last letters: nothing behind the text is read.
    std::fill(std::begin(g.b.identity), std::end(g.b.identity), L'x');
    CHECK(read(g).fov == 0);
    std::memcpy(g.b.identity + 250, L"\"fov\":", 6 * sizeof(wchar_t));
    CHECK(read(g).fov == 0);
}

CM_TEST(live_place, a_reading_is_never_half_of_two_writes) {
    // A game that writes without a pause: x, y and z are always the same number.
    made_up::Block b = made_up::Game().b;
    std::atomic<bool> stop{false};
    std::thread game([&] {
        volatile made_up::Block* v = &b;
        for (int n = 1; !stop; ++n) {
            const float at = static_cast<float>(n % 1000);
            v->tick = static_cast<uint32_t>(n);
            v->avatar[0] = at;
            v->avatar[1] = -at;
            v->avatar[2] = at;
            for (int k = 0; k < 400; ++k) YieldProcessor();
        }
    });
    int got = 0, torn = 0;
    for (int k = 0; k < 20000; ++k) {
        cw::LivePlace p;
        if (!cw::read_live_place(&b, sizeof b, p)) continue;
        ++got;
        if (p.pos[0] != p.pos[1] || p.pos[1] != p.pos[2]) ++torn;
    }
    stop = true;
    game.join();
    CHECK(got > 1000);
    CHECK(torn <= got / 100);   // the game's thread can lose its turn in the middle of a write
}

CM_TEST(live_watch, a_block_left_behind_is_not_a_game) {
    cw::LiveWatch w;
    cw::LivePlace p;
    CHECK(!w.feed(nullptr, 0));
    CHECK(w.state(0) == cw::LiveState::Never);
    p.tick = 77;
    for (int k = 0; k < 100; ++k) CHECK(!w.feed(&p, k * 0.1));
    CHECK(w.state(10) == cw::LiveState::Never);
    p.tick = 78;
    CHECK(w.feed(&p, 10.0));
    CHECK(w.state(10.5) == cw::LiveState::Live);
    CHECK(!w.feed(&p, 11.0));
    CHECK(w.state(11.1) == cw::LiveState::Quiet);   // a loading screen
    p.tick = 79;
    CHECK(w.feed(&p, 20.0));
    CHECK(w.state(20.0) == cw::LiveState::Live);
}

CM_TEST(live_watch, two_games_on_one_block) {
    cw::LiveWatch w;
    cw::LivePlace a, b;
    a.process = 1, b.process = 2;
    a.tick = 1;
    w.feed(&a, 0);
    a.tick = 2;
    CHECK(w.feed(&a, 0.02));
    b.tick = 900;
    CHECK(!w.feed(&b, 0.03));   // the first one goes on
    a.tick = 3;
    CHECK(w.feed(&a, 0.04));
    b.tick = 901, b.front = true;
    CHECK(w.feed(&b, 0.05));    // the player went to the other window
    a.tick = 4;
    CHECK(!w.feed(&a, 0.06));
    CHECK(w.feed(&a, 2.0));     // that one was closed
}

CM_TEST(live_track, even_steps_between_the_games_places) {
    // 25 places a second, 300 map units a second; read and drawn 60 times a second.
    cw::LiveTrack t;
    cw::LivePlace p;
    float last = -1, least = 1e9f, most = 0;
    for (int k = 0; k < 240; ++k) {
        const double now = k / 60.0;
        p.pos[0] = static_cast<float>(std::floor(now * 25) / 25 * 300);
        t.add(p, now);
        cw::LivePlace at;
        CHECK(t.at(now, at));
        if (k > 30) {
            least = std::min(least, at.pos[0] - last);
            most = std::max(most, at.pos[0] - last);
        }
        last = at.pos[0];
    }
    // 5 units a frame if it were perfect; the places themselves go 0 or 12 a frame.
    CHECK(least > 2.5f);
    CHECK(most < 7.6f);
    // It stands still: the last place, exactly, and no more change.
    cw::LivePlace a, b;
    CHECK(t.at(5.0, a) && t.at(6.0, b));
    CHECK(a.pos[0] == p.pos[0] && b.pos[0] == p.pos[0]);
}

CM_TEST(live_track, it_sets_off_when_the_character_does) {
    cw::LiveTrack t;
    cw::LivePlace p, at;
    t.add(p, 0);
    p.pos[0] = 12;
    t.add(p, 10);   // it stood for ten seconds: no slow slide over that time
    CHECK(t.at(10.0, at) && at.pos[0] == 0);
    CHECK(t.at(10.06, at) && at.pos[0] > 2 && at.pos[0] < 10);
    CHECK(t.at(10.2, at) && at.pos[0] == 12);
}

CM_TEST(live_track, a_waypoint_is_a_jump) {
    cw::LiveTrack t;
    cw::LivePlace p, at;
    t.add(p, 0);
    p.pos[0] = 30000;
    t.add(p, 0.04);
    CHECK(t.at(0.05, at) && at.pos[0] == 30000);
    p.map_id = 50, p.pos[0] = 30100;   // another map
    t.add(p, 0.08);
    CHECK(t.at(0.09, at) && at.pos[0] == 30100);
}

CM_TEST(live_track, it_turns_the_short_way) {
    cw::LiveTrack t;
    cw::LivePlace p, at;
    p.dir[0] = 0, p.dir[1] = 1;
    t.add(p, 0);
    p.dir[0] = 1, p.dir[1] = 0;
    t.add(p, 0.04);
    CHECK(t.at(0.02 + cw::kLiveDelay, at));
    CHECK(near_to(at.dir[0], 0.7071f, 0.01f) && near_to(at.dir[1], 0.7071f, 0.01f));
    p.dir[0] = -1;   // right round: a direction all the same
    t.add(p, 0.08);
    CHECK(t.at(0.06 + cw::kLiveDelay, at));
    CHECK(near_to(std::hypot(at.dir[0], at.dir[1], at.dir[2]), 1, 0.001f));
}

CM_TEST(live_link, the_reader_makes_the_block_and_the_game_fills_it) {
    const std::wstring name = made_up::block_name(L"link");
    CHECK(!made_up::Writer(name).ok());   // as with the game: nothing to write to yet
    {
        cw::LiveLink link(name);
        CHECK(link.ok());
        cw::LivePlace p;
        CHECK(!link.read(p));
        made_up::Writer game(name);
        CHECK(game.ok());
        made_up::Game g(50);
        g.stand(100, 200, -300);
        game.write(g);
        CHECK(link.read(p));
        CHECK_EQ(p.map_id, 50u);
        CHECK(near_to(p.pos[0], 100) && near_to(p.pos[1], 200) && near_to(p.pos[2], -300));
        // Another reader finds the same block.
        cw::LiveLink second(name);
        CHECK(second.ok() && second.read(p));
    }
    CHECK(!made_up::Writer(name).ok());   // and it is gone with the last one
}

CM_TEST(live_link, a_block_that_is_too_small_is_refused) {
    const std::wstring name = made_up::block_name(L"small");
    const HANDLE small = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 1024, name.c_str());
    CHECK(small != nullptr);
    const cw::LiveLink link(name);
    cw::LivePlace p;
    CHECK(!link.ok() && !link.read(p));
    CloseHandle(small);
}
