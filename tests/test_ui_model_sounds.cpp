/// @file
/// @brief The sounds of a model's clips (castlemist/ui/model_sounds.h): which clip has which cues,
///        which of them the playhead passed, and that the right number of sounds plays.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_model_info.h"
#include "detail/app_state.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace ui = castlemist::ui;
namespace ex = castlemist::extract;
namespace snd = castlemist::snd;

namespace {

std::shared_ptr<ex::SoundScriptView> script(std::vector<uint64_t> sounds) {
    auto s = std::make_shared<ex::SoundScriptView>();
    s->ok = true;
    for (const uint64_t n : sounds) {
        ex::ScriptSound x;
        x.name = n;
        s->sounds.push_back(x);
    }
    return s;
}
ex::ScriptMarker marker(uint64_t cue, float time, int sound) {
    ex::ScriptMarker m;
    m.cue = cue;
    m.time = time;
    m.sound = sound;
    return m;
}
std::vector<int> passed(float from, float to) {
    static const std::vector<ui::ClipCue> cues = {{0.0f, 0, 0}, {0.5f, 0, 1}, {0.99f, 0, 2}};
    return ui::cues_passed(cues, from, to, 1.0f, 0.25f);
}
using I = std::vector<int>;

} // namespace

CM_TEST(model_sounds, a_clips_cues_come_from_the_trigger_with_its_token) {
    auto own = script({100, 101}), shared = script({200, 101});
    own->triggers = {{7, "open", {marker(101, 0.8f, 1), marker(100, 0.2f, 0), marker(200, 0.4f, -1), marker(999, 0.5f, -1),
                                  marker(100, -1.0f, 0)}}};
    shared->triggers = {{7, "open", {marker(101, 0.8f, 1), marker(200, 0.9f, 0)}}, {0, "", {marker(200, 0.1f, 0)}}};
    const auto cues = ui::clip_cues({5, 7, 0}, {own, shared});
    CHECK_EQ(cues.size(), size_t{3});
    CHECK(cues[0].empty() && cues[2].empty());
    // In time order; 200 from the shared script; 999 is no sound; 101 at 0.8 s once.
    CHECK(cues[1] == (std::vector<ui::ClipCue>{{0.2f, 0, 0}, {0.4f, 1, 0}, {0.8f, 0, 1}, {0.9f, 1, 0}}));
}

CM_TEST(model_sounds, the_playhead_passes_each_cue_once_a_loop) {
    CHECK(passed(-1.0f, 0.02f) == I({0}));        // the clip begins
    CHECK(passed(0.0f, 0.02f).empty());           // that one played
    CHECK(passed(0.49f, 0.5f) == I({1}));
    CHECK(passed(0.5f, 0.52f).empty());
    CHECK(passed(0.98f, 0.01f) == I({2, 0}));     // round the end
    CHECK(passed(0.2f, 0.9f).empty());            // a jump on
    CHECK(passed(0.6f, 0.4f).empty());            // a scrub back
    CHECK(passed(-1.0f, 0.6f).empty());           // begun in the middle
}

// A real model: played for three loops at 60 frames a second, paused, and at double speed.
CM_TEST(model_sounds, a_models_clip_plays_its_sounds) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    size_t tried = 0;
    for (const uint32_t file : {499261u, 84108u, 74329u, 2192199u, 3376226u}) {
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, file, false);
        if (!m || !m->soundScript) continue;
        int plays = 0;
        bool heard = false;
        ui::ModelSounds::Env env;
        env.open = [path] { return ui::shell::audio_dat_source(path); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.play = [&](snd::Pcm&& pcm) {
            ++plays;
            for (const int16_t s : pcm.samples) heard = heard || s > 500 || s < -500;
        };
        ui::ModelSounds sounds(env, m->soundScript, m->animClipTokens);
        for (int i = 0; i < 3000 && sounds.state() == ui::ModelSounds::State::Reading; ++i) Sleep(10);
        std::printf("  file %u script %u state %d:", file, m->soundScript, static_cast<int>(sounds.state()));
        int clip = -1;
        for (size_t c = 0; c < m->animClips.size(); ++c) {
            const size_t n = sounds.cues(static_cast<int>(c));
            if (n) std::printf(" %s %.2fs %zu", m->animClips[c].name.c_str(), static_cast<double>(m->animClips[c].duration), n);
            if (n && clip < 0 && m->animClips[c].duration > 0.5f) clip = static_cast<int>(c);
        }
        std::printf("\n");
        if (clip < 0) continue;
        ++tried;
        const float dur = m->animClips[static_cast<size_t>(clip)].duration;
        const int cues = static_cast<int>(sounds.cues(clip));
        sounds.follow(clip, 0.0f, dur, false, 1.0f);   // picked, not playing: its files are read
        for (int i = 0; i < 3000 && !sounds.clip_ready(clip); ++i) Sleep(10);
        CHECK(sounds.clip_ready(clip));
        CHECK_EQ(plays, 0);
        sounds.follow(-1, 0.0f, 0.0f, false, 1.0f);
        const auto run = [&](int loops, float speed) {
            const int frames = static_cast<int>(dur * static_cast<float>(loops) * 60.0f / speed);
            for (int f = 0; f < frames; ++f)
                sounds.follow(clip, std::fmod(static_cast<float>(f) / 60.0f * speed, dur), dur, true, speed);
        };
        run(1, 1.0f);
        const int one = plays;
        std::printf("  %s: %d cues, %d played in a loop\n", m->animClips[static_cast<size_t>(clip)].name.c_str(), cues, one);
        CHECK(one > 0 && one <= cues);
        CHECK(heard);
        for (int f = 0; f < 60; ++f) sounds.follow(clip, dur * 0.5f, dur, false, 1.0f);
        CHECK_EQ(plays, one);    // paused: nothing
        sounds.follow(-1, 0.0f, 0.0f, false, 1.0f);
        run(1, 2.0f);
        CHECK(plays - one >= one - 1 && plays - one <= cues);
    }
    CHECK(tried > 0);
}

CM_TEST(model_sounds, off_until_turned_on) {
    const ui::shell::ModelSoundState s = ui::shell::model_sound_state();
    CHECK(!s.on && !s.available);
    CHECK(s.note.empty());
}
