/// @file
/// @brief Tests for the footsteps of silent creatures (castlemist/extract/creature_steps.h) and for a weapon skin's own
///        sounds (castlemist/extract/weapon_sound.h). No archive needed.

#include "sound_code_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/creature_steps.h"
#include "castlemist/extract/weapon_sound.h"

#include <cmath>
#include <string>
#include <vector>

using namespace sound_code_fixture;

CM_TEST(creature_steps, the_words_of_a_step) {
    for (const char* step : {"hcrtfootmd", "hfootsm", "hrunheel", "hwalktoe", "crtslithlg", "footstepfl", "rockfoot"}) CHECK(ex::is_step_word(step));
    for (const char* other : {"hjab", "voice", "wingflap", "hwpndraw", "", "cloth"}) CHECK(!ex::is_step_word(other));
}

CM_TEST(creature_steps, the_cue_goes_by_speed_and_the_weight_by_size) {
    CHECK_EQ(std::string(ex::step_cue(0.0f)), std::string("hcrtfootsm"));
    CHECK_EQ(std::string(ex::step_cue(0.4f)), std::string("hcrtfootsm"));
    CHECK_EQ(std::string(ex::step_cue(1.0f)), std::string("hcrtfootmd"));
    CHECK_EQ(std::string(ex::step_weight(20.0f)), std::string("l"));
    CHECK_EQ(std::string(ex::step_weight(75.0f)), std::string("m"));
    CHECK_EQ(std::string(ex::step_weight(200.0f)), std::string("h"));
    CHECK_EQ(std::string(ex::step_weight(1.0f)), std::string("m"));   // no mesh: not known
}

CM_TEST(creature_steps, feet_that_come_down_together_are_one_step) {
    CHECK(ex::step_times({}).empty());
    CHECK(ex::step_times({0.5f, 0.1f, 0.52f, -1.0f, NAN, 0.8f}) == (std::vector<float>{0.1f, 0.5f, 0.8f}));
}

CM_TEST(weapon_sound, clips_and_the_games_cues) {
    Code draw, stow;
    draw.num(0.1f).word("swoosh").call(SetCue).end();
    stow.num(0.0f).word("clank").call(SetCue).end();
    ex::SoundScriptView own = script({"swoosh", "clank", "hum", "other"}, {{"ondrawing", draw}, {"stowit", stow}});
    const auto marker = [](const char* cue, float time, int sound) {
        ex::ScriptMarker m;
        m.cue = tok(cue);
        m.time = time;
        m.sound = sound;
        return m;
    };
    own.triggers = {{tok("drawna08"), "drawna08", {marker("hum", 0.0f, 2)}},
                    {tok("stowinga"), "stowinga", {marker("stowit", 0.5f, -1)}},
                    {tok("fidgeta"), "fidgeta", {marker("other", 0.0f, 3)}}};
    const std::vector<ex::WeaponSound> s = ex::weapon_sounds({&own}, ex::sound_run_set(own));
    CHECK_EQ(s.size(), size_t{3});
    if (s.size() != 3) return;
    CHECK_EQ(s[0].state, std::string("drawing"));
    CHECK(s[0].clip.empty());
    CHECK_EQ(s[0].cue, std::string("ondrawing"));
    CHECK_EQ(s[0].sound, std::string("swoosh"));
    CHECK_NEAR(s[0].time, 0.1f, 1e-5f);
    CHECK(s[0].files == std::vector<uint32_t>{100});
    CHECK_EQ(s[1].state, std::string("drawn"));
    CHECK_EQ(s[1].clip, std::string("drawna08"));
    CHECK_EQ(s[1].sound, std::string("hum"));
    CHECK_EQ(s[2].state, std::string("stowing"));
    CHECK_EQ(s[2].sound, std::string("clank"));
    CHECK_NEAR(s[2].time, 0.5f, 1e-5f);
    // Nothing for a weapon: no sounds, and no failure.
    const ex::SoundScriptView none = script({"voice"}, {});
    CHECK(ex::weapon_sounds({&none}, ex::sound_run_set(none)).empty());
}
