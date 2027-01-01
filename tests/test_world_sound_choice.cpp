/// @file
/// @brief Tests for which sounds play when a map has too many (castlemist/world/sound_choice.h): the score,
///        the limits, the game's waiting times, and that two equal sounds never take turns.

#include "test_framework.h"

#include "castlemist/world/sound_choice.h"

#include <set>
#include <vector>

namespace cw = castlemist::world;

namespace {

constexpr float kStep = 0.1f;   // the window asks ten times a second

/// @p n loops of one kind, of which @p most may play.
cw::MapSoundSet loops(size_t n, size_t most) {
    cw::MapSoundSet s;
    s.kinds.push_back({"propsmall", 2, most});
    for (size_t i = 0; i < n; ++i) {
        cw::MapSoundDef d;
        d.kind = 1;
        s.sounds.push_back(d);
    }
    return s;
}

/// The sound of the same number for each loudness.
std::vector<cw::SoundAsk> asks(const std::vector<float>& loud) {
    std::vector<cw::SoundAsk> out;
    for (size_t i = 0; i < loud.size(); ++i) out.push_back({i, static_cast<uint32_t>(i), loud[i]});
    return out;
}

std::set<uint64_t> on(const cw::SoundChoice& c, size_t n) {
    std::set<uint64_t> out;
    for (uint64_t k = 0; k < n; ++k)
        if (c.plays(k)) out.insert(k);
    return out;
}

} // namespace

CM_TEST(sound_choice, the_score_is_importance_times_loudness) {
    cw::MapSoundSet s = loops(2, 5);
    // Kind 2, sound 0, loudness step 4, 1 for "not yours": 11 fifths, and one more.
    CHECK_NEAR(cw::sound_score(s, 0, 1), 3.2, 1e-5);
    CHECK_NEAR(cw::sound_score(s, 0, 0), 0, 1e-6);
    CHECK_NEAR(cw::sound_score(s, 0, 0.5f), (1 + (2 + 4 + 1) / 5.0) * 0.5, 1e-5);
    s.sounds[1].rank = 4;
    CHECK(cw::sound_score(s, 1, 0.5f) > cw::sound_score(s, 0, 0.5f));
    s.kinds[1].rank = 4;
    s.sounds[1].rank = 255;   // a file that says nonsense: importance ends at 4
    CHECK_NEAR(cw::sound_score(s, 1, 1), 5, 1e-5);
}

CM_TEST(sound_choice, the_strongest_of_a_kind_play_and_the_rest_wait) {
    const cw::MapSoundSet s = loops(6, 3);
    cw::SoundChoice c;
    c.step(s, asks({0.1f, 0.9f, 0.3f, 0.7f, 0.8f, 0.2f}), 0);
    CHECK((on(c, 6) == std::set<uint64_t>{1, 3, 4}));
    CHECK_EQ(c.playing(), size_t(3));
    CHECK_EQ(c.waiting(), size_t(3));
    for (uint64_t k = 0; k < 6; ++k) CHECK(!c.woke(k));   // none of them waited first
}

CM_TEST(sound_choice, a_loop_takes_a_place_after_two_seconds_from_one_that_had_five) {
    const cw::MapSoundSet s = loops(2, 1);
    cw::SoundChoice c;
    c.step(s, asks({0.5f}), 0);
    // A louder one comes after a second: it waits two, but the first keeps its place for five.
    int swapped = -1;
    for (int i = 1; i <= 100; ++i) {
        c.step(s, asks(i < 10 ? std::vector<float>{0.5f} : std::vector<float>{0.5f, 0.9f}), kStep);
        CHECK_EQ(c.playing(), size_t(1));
        if (swapped < 0 && c.plays(1)) swapped = i;
    }
    CHECK(swapped >= 49 && swapped <= 51);
    CHECK(c.woke(1));   // so it fades in

    // The first one has played for long: the wait alone counts.
    c.reset();
    for (int i = 0; i < 100; ++i) c.step(s, asks({0.5f}), kStep);
    swapped = -1;
    for (int i = 0; i < 100 && swapped < 0; ++i) {
        c.step(s, asks({0.5f, 0.9f}), kStep);
        if (c.plays(1)) swapped = i;
    }
    CHECK(swapped >= 19 && swapped <= 21);
}

CM_TEST(sound_choice, equal_sounds_never_take_turns_and_close_ones_seldom_do) {
    const cw::MapSoundSet s = loops(12, 4);
    cw::SoundChoice c;
    c.step(s, asks(std::vector<float>(12, 0.5f)), 0);
    const std::set<uint64_t> first = on(c, 12);
    for (int i = 0; i < 600; ++i) {
        c.step(s, asks(std::vector<float>(12, 0.5f)), kStep);
        CHECK(on(c, 12) == first);
    }
    // Two that are the louder one by turns, ten times a second, for a minute: a swap each five seconds at most.
    const cw::MapSoundSet two = loops(2, 1);
    c.reset();
    int swaps = 0;
    bool was = false;
    for (int i = 0; i < 600; ++i) {
        c.step(two, asks(i % 2 ? std::vector<float>{0.5f, 0.52f} : std::vector<float>{0.52f, 0.5f}), kStep);
        if (i && c.plays(1) != was) ++swaps;
        was = c.plays(1);
    }
    std::printf("  %d swaps in a minute\n", swaps);
    CHECK(swaps <= 12);
}

CM_TEST(sound_choice, a_free_place_is_taken_at_once_and_faded_into) {
    const cw::MapSoundSet s = loops(2, 1);
    cw::SoundChoice c;
    c.step(s, asks({0.9f, 0.5f}), 0);
    c.step(s, asks({0.9f, 0.5f}), kStep);
    CHECK(!c.plays(1));
    c.step(s, {{1, 1, 0.5f}}, kStep);   // the first is out of reach
    CHECK(c.plays(1) && c.woke(1));
}

CM_TEST(sound_choice, a_sound_has_its_own_limit_and_all_together_have_one) {
    cw::MapSoundSet s = loops(1, 32);
    s.sounds[0].most = 2;
    std::vector<cw::SoundAsk> many;
    for (uint64_t k = 0; k < 9; ++k) many.push_back({k, 0, 0.5f});
    cw::SoundChoice c;
    c.step(s, many, 0);
    CHECK_EQ(c.playing(), size_t(2));

    // Three kinds of 32 want more than there is.
    s = {};
    many.clear();
    for (uint32_t kind = 1; kind <= 3; ++kind) {
        s.kinds.push_back({"", 0, 32});
        for (int i = 0; i < 40; ++i) {
            cw::MapSoundDef d;
            d.kind = kind;
            many.push_back({s.sounds.size(), static_cast<uint32_t>(s.sounds.size()), 0.5f});
            s.sounds.push_back(d);
        }
    }
    c.reset();
    for (int i = 0; i < 100; ++i) {
        c.step(s, many, kStep);
        CHECK_EQ(c.playing(), cw::kMostSounds);
    }
}

CM_TEST(sound_choice, a_sound_that_comes_now_and_then_is_left_to_the_mixer) {
    cw::MapSoundSet s = loops(3, 1);
    s.sounds[1].loop = s.sounds[2].loop = false;
    cw::SoundChoice c;
    c.step(s, asks({0.9f, 0.1f, 0.1f}), 0);
    CHECK((on(c, 3) == std::set<uint64_t>{0, 1, 2}));
}
