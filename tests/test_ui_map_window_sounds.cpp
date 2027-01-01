/// @file
/// @brief The Map window's sounds from the map's list to the samples (detail/map_window_sounds.h): near and far, ahead and
///        behind, behind a wall. The mixer is rendered into memory: no device is opened.

#include "test_framework.h"

#include "castlemist/world/frame.h"
#include "detail/map_window_sounds.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <vector>

namespace cw = castlemist::world;
namespace snd = castlemist::snd;
using namespace castlemist::ui;

namespace {

constexpr unsigned kRate = 48000;
constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);

std::shared_ptr<const snd::Pcm> tone(double hz) {
    auto p = std::make_shared<snd::Pcm>();
    p->channels = 1;
    p->sampleRate = kRate;
    for (unsigned i = 0; i < kRate; ++i) p->samples.push_back(static_cast<int16_t>(std::lround(10000 * std::sin(6.283185307 * hz * i / kRate))));
    return p;
}

/// A prop's sound as many are in the files: quieter by distance and behind the camera, and both filters by distance and by angle.
cw::MapSoundSet one_sound(cw::MapSoundDriven::By by) {
    cw::MapSoundSet s;
    cw::MapSoundDef d;
    d.byDistance.points = {{2, 1}, {40, 0}};
    d.byAngle.points = {{0, 1}, {180, 0.6f}};
    if (by == cw::MapSoundDriven::By::Metres) {
        d.dull = {{{{2, 0}, {40, 0.13f}}}, by, 0};
        d.thin = {{{{2, 0}, {40, 0.15f}}}, by, 0};
    } else d.dull = {{{{0, 0}, {180, 0.5f}}}, by, 0};
    d.reach = 40;
    s.sounds.push_back(d);
    s.spots.push_back({});
    return s;
}

/// The loudness of a tone from the sound of @p s, @p x metres ahead, in both ears.
double heard(const cw::MapSoundSet& s, double hz, float x, float wall = 0) {
    const float ear[3] = {-x * kMetre, 0, 0}, right[3] = {0, 1, 0}, ahead[3] = {1, 0, 0};
    const auto voices = mapwin_voices(s, cw::hear_spots(s, ear, right, ahead, 12), {}, {}, {}, 12);
    if (voices.size() != 1) return 0;
    snd::LoopVoice v = mapwin_loop_voice(s, voices[0], wall, false);
    v.takes = {{tone(hz), 1, 1, 1}};
    snd::LoopMix m(kRate, 3);
    m.set({v});
    std::vector<int16_t> out(kRate);
    m.render(out.data(), kRate / 2);
    m.render(out.data(), kRate / 2);
    double sum = 0;
    for (const int16_t a : out) sum += static_cast<double>(a) * a;
    return std::sqrt(sum / static_cast<double>(out.size()));
}

double db(double a, double b) { return 20 * std::log10(a / b); }

} // namespace

CM_TEST(map_window_sounds, a_sound_is_duller_far_away_behind_you_and_behind_a_wall) {
    const cw::MapSoundSet distant = one_sound(cw::MapSoundDriven::By::Metres), turn = one_sound(cw::MapSoundDriven::By::Angle);
    double level[2][4];
    int i = 0;
    for (const double hz : {300.0, 6000.0}) {
        const double close = heard(distant, hz, 2);
        level[i][0] = db(heard(distant, hz, 30), close);
        level[i][1] = db(heard(turn, hz, -2), heard(turn, hz, 2));
        level[i][2] = db(heard(distant, hz, 10, 0.31f), heard(distant, hz, 10));
        level[i][3] = db(heard(distant, hz, 10, 0.8f), heard(distant, hz, 10));
        std::printf("  %.0f Hz: 30 m against 2 m %.1f dB, behind against ahead %.1f dB, behind a wall in the same room %.1f dB, in another %.1f dB\n", hz,
                    level[i][0], level[i][1], level[i][2], level[i][3]);
        ++i;
    }
    CHECK(level[1][1] < level[0][1] - 10);                // behind: the treble goes, the rest only gets quieter
    CHECK_NEAR(level[0][1], 20 * std::log10(0.6), 0.5);
    CHECK(level[1][2] < level[0][2] - 3);
    CHECK(level[1][3] < level[0][3] - 20);
    CHECK_NEAR(level[0][2], 0, 0.3);
    CHECK_NEAR(level[0][0], 20 * std::log10(10.0 / 38) - 6.4, 0.5);   // far: quieter, and the high filter cuts below 407 Hz
    CHECK_NEAR(level[1][0], 20 * std::log10(10.0 / 38) - 1.1, 0.5);   // ... the low one above 8.2 kHz
}

CM_TEST(map_window_sounds, turning_round_in_a_tenth_of_a_second_does_not_click) {
    const cw::MapSoundSet s = one_sound(cw::MapSoundDriven::By::Angle);
    for (const double hz : {300.0, 6000.0}) {
        const auto pcm = tone(hz);
        snd::LoopMix m(kRate, 3);
        int most = 0, last = 0;
        for (int i = 0; i < 50; ++i) {
            const float a = static_cast<float>(i) * 3.0f, ear[3] = {-3 * kMetre, 0, 0};
            const float ahead[3] = {std::cos(a), std::sin(a), 0}, right[3] = {-std::sin(a), std::cos(a), 0};
            const auto voices = mapwin_voices(s, cw::hear_spots(s, ear, right, ahead, 12), {}, {}, {}, 12);
            CHECK_EQ(voices.size(), size_t(1));
            if (voices.empty()) return;
            snd::LoopVoice v = mapwin_loop_voice(s, voices[0], i % 7 == 6 ? 0.8f : 0, false);
            v.takes = {{pcm, 1, 1, 1}};
            m.set({v});
            std::vector<int16_t> out(4800 * 2);
            m.render(out.data(), 4800);
            for (size_t k = 0; k < out.size(); k += 2) most = std::max(most, std::abs(out[k] - last)), last = out[k];
        }
        const double own = 10000 * 2 * std::sin(3.14159265 * hz / kRate);
        std::printf("  %.0f Hz: the largest step is %d, the tone's own %.0f\n", hz, most, own);
        CHECK(most <= own * 1.02 + 2);
    }
}

CM_TEST(map_window_sounds, each_list_has_its_own_keys_and_a_row_has_one) {
    cw::MapSoundSet s;
    s.sounds.resize(3);
    s.sounds[1].loop = false;
    s.spots.resize(5);
    s.spots[4].sound = 2;
    s.spots[4].prop = 9;
    s.beds = {{0}, {1}};
    s.areaBeds.push_back({{1}});
    s.sources = {{2}};
    cw::HeardSpot close, row;
    close.spot = row.spot = 4;
    row.joined = true;
    cw::HeardSpot source;
    const auto v = mapwin_voices(s, {close, row}, {source}, {{0, 1}, {1, 1}}, {{0, 1}}, 12);
    CHECK_EQ(v.size(), size_t(6));
    if (v.size() != 6) return;
    CHECK(v[0].flat && !v[1].flat && !v[2].flat);     // the bed that loops is all around
    CHECK(v[3].key == 4 && v[3].prop == 9);
    CHECK(v[4].key == ((uint64_t(4) << 32) | 2));
    CHECK(v[5].key == uint64_t(3) << 32 && v[5].prop == UINT32_MAX);
    std::map<uint64_t, int> keys;
    for (const auto& x : v) CHECK_EQ(++keys[x.key], 1);
}

CM_TEST(map_window_sounds, a_voice_takes_its_numbers_from_the_sound_and_its_kind) {
    cw::MapSoundSet s;
    s.kinds.push_back({"propsmall", 1, 7});
    cw::MapSoundDef d;
    d.kind = 1;
    s.sounds.push_back(d);
    s.sounds.push_back(d);
    s.sounds[1].fadeIn = 3;
    MapWinVoice v;
    v.at.gain = 0.4f;
    v.at.dull = 0.5f;
    v.at.around = 0.25f;
    v.at.thin = 0.06f;
    snd::LoopVoice l = mapwin_loop_voice(s, v, 0.5f, false);
    CHECK_NEAR(l.gain, 0.4, 1e-6);
    CHECK_NEAR(l.dull, 0.75, 1e-6);
    CHECK_NEAR(l.thin, 0.06, 1e-6);
    CHECK_NEAR(l.around, 0.25, 1e-6);
    CHECK(l.group == 1 && l.groupMost == 7);
    CHECK_NEAR(l.fadeIn, 0, 1e-6);
    CHECK_NEAR(mapwin_loop_voice(s, v, 0, true).fadeIn, 0.5, 1e-6);   // it waited in silence
    v.sound = 1;
    CHECK_NEAR(mapwin_loop_voice(s, v, 0, true).fadeIn, 3, 1e-6);     // its own time wins
}

CM_TEST(map_window_sounds, the_walls_switch) {
    CHECK(mapwin_walls_from_pref(std::nullopt));
    CHECK(mapwin_walls_from_pref(1));
    CHECK(!mapwin_walls_from_pref(0));
    CHECK(mapwin_walls_tip(false) == mapwin_echo_tip(false));
    CHECK(mapwin_walls_tip(true) != mapwin_walls_tip(false));
}

CM_TEST(map_window_sounds, the_rays_run_on_their_own_thread) {
    MapWinWalls walls;
    CHECK(walls.dull().empty());
    { const auto lock = walls.hold(); }
    walls.clear();
    const float x = 5 * kMetre, h = 50 * kMetre;
    auto scene = std::make_shared<cw::WorldScene>();
    auto set = std::make_shared<cw::MapSoundSet>();
    auto place = std::make_shared<cw::CollisionIndex>(cw::CollisionIndex::from_triangles({x, -h, -h, x, h, -h, x, h, h, x, -h, -h, x, h, h, x, -h, h}, {}));
    MapWinWalls::Ask ask{scene, set, place, nullptr};
    ask.targets = {{1, {20 * kMetre, 0, 0}}};
    for (int i = 0; i < 200 && walls.dull().empty(); ++i) {
        walls.ask(ask);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(walls.dull().size(), size_t(1));
    walls.clear();
    CHECK(walls.dull().empty());
}

CM_TEST(map_window_sounds, a_step_with_fifty_sounds_is_short) {
    cw::MapSoundSet s;
    cw::SoundChoice choice;
    s.kinds.push_back({"propsmall", 2, 40});
    s.kinds.push_back({"proparch", 1, 40});
    for (uint32_t i = 0; i < 400; ++i) {
        cw::MapSoundDef d = one_sound(cw::MapSoundDriven::By::Metres).sounds[0];
        d.kind = 1 + i % 2;
        s.sounds.push_back(d);
        cw::MapSoundSpot p;
        p.sound = i;
        p.pos[0] = static_cast<float>(i % 20) * kMetre, p.pos[1] = static_cast<float>(i / 20) * kMetre;
        s.spots.push_back(p);
    }
    const auto pcm = tone(300);
    const float ear[3] = {9 * kMetre, 9 * kMetre, 0}, right[3] = {0, 1, 0}, ahead[3] = {1, 0, 0};
    snd::LoopMix m(kRate, 3);
    std::vector<int16_t> out(4800 * 2);
    double pick = 0, mix = 0;
    size_t playing = 0;
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    constexpr int kSteps = 50;
    for (int i = 0; i < kSteps; ++i) {
        const auto t0 = Clock::now();
        auto close = mapwin_voices(s, cw::hear_spots(s, ear, right, ahead, 12), {}, {}, {}, 12);
        std::vector<cw::SoundAsk> asks;
        for (const auto& v : close) asks.push_back({v.key, v.sound, v.at.gain});
        choice.step(s, asks, 0.1f);
        std::erase_if(close, [&](const MapWinVoice& v) { return !choice.plays(v.key); });
        std::vector<snd::LoopVoice> voices;
        for (const auto& v : close) voices.push_back(mapwin_loop_voice(s, v, 0.3f, false)), voices.back().takes = {{pcm, 1, 1, 1}};
        playing = voices.size();
        const auto t1 = Clock::now();
        m.set(voices);
        m.render(out.data(), 4800);
        pick += ms(t0, t1);
        mix += ms(t1, Clock::now());
    }
    std::printf("  %zu of %zu places play: %.2f ms to pick them, %.2f ms to mix a tenth of a second\n", playing, s.spots.size(), pick / kSteps, mix / kSteps);
    CHECK_EQ(playing, cw::kMostSounds);
    CHECK(pick / kSteps < 10);   // of the 100 ms between two picks
    CHECK(mix / kSteps < 50);
}
