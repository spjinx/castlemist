/// @file
/// @brief The sounds of a model's clips (castlemist/ui/model_sounds.h): which clip has which cues,
///        which of them the playhead passed, and that the right number of sounds plays.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/creature_steps.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/world/homestead_lookup.h"
#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include "sound_code_fixture.h"

#include <set>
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

// A decoration's script goes by what the piece shows: its loops are given out for the state, and only what is heard
// once plays with the clip.
CM_TEST(model_sounds, a_decoration_hums_while_it_is_on) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const castlemist::cschema::DecorationTable table = castlemist::world::read_decoration_table(dat);
    std::vector<const castlemist::cschema::Decoration*> all;
    for (const auto& [id, d] : table.homestead)
        if (d.sound) all.push_back(&d);
    std::sort(all.begin(), all.end(), [](const auto* a, const auto* b) { return a->id < b->id; });
    size_t tried = 0, differ = 0;
    for (const castlemist::cschema::Decoration* d : all) {
        if (tried >= 6) break;
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, d->model, false);
        const auto states = m ? ex::gadget_states(*m) : std::vector<ex::GadgetState>();
        if (states.size() < 2) continue;
        ++tried;
        int plays = 0;
        ui::ModelSounds::Env env;
        env.open = [path] { return ui::shell::audio_dat_source(path); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.play = [&](snd::Pcm&&) { ++plays; };
        env.piece = 1.0f;
        ui::ModelSounds sounds(env, d->sound, m->animClipTokens);
        for (int i = 0; i < 3000 && sounds.state() == ui::ModelSounds::State::Reading; ++i) Sleep(10);
        CHECK(sounds.state() == ui::ModelSounds::State::Ready);
        std::printf("  piece %u, at rest %zu:", d->id, sounds.lasting_count(0));
        std::set<size_t> counts;
        for (const ex::GadgetState& s : states) {
            const size_t want = sounds.lasting_count(s.token);
            counts.insert(want);
            std::vector<uint32_t> files;   // all of them, as if each were due
            for (const auto& v : sounds.lasting(s.token))
                for (const auto& t : v.takes) files.push_back(t.id);
            sounds.lasting(s.token, files);
            for (int i = 0; i < 3000 && !sounds.lasting_ready(files); ++i) Sleep(10);
            const auto voices = sounds.lasting(s.token, files);
            std::printf(" %s %zu/%zu", s.name.c_str(), voices.size(), want);
            CHECK(sounds.lasting_ready(files) && voices.size() <= want);
            for (const auto& v : voices)
                for (const auto& t : v.takes) CHECK(t.pcm != nullptr);
            for (const auto& v : voices) CHECK(!v.takes.empty() && v.gain >= 0 && v.gain <= 1 && (v.loop || v.waitMax >= v.waitMin));
            // Its start, from the first frame on: the sounds wait until they are read.
            if (s.start < 0) continue;
            const auto clip = static_cast<size_t>(s.start);
            const float dur = m->animClips[clip].duration;
            const int before = plays;
            sounds.follow_token(m->animClipTokens[clip], 0.0f, dur, true, 1.0f);
            for (int i = 0; i < 3000 && sounds.cues_of(m->animClipTokens[clip]) && !sounds.clip_ready_of(m->animClipTokens[clip]); ++i) Sleep(10);
            for (float at = 0.02f; at < dur; at += 0.02f) sounds.follow_token(m->animClipTokens[clip], at, dur, true, 1.0f);
            std::printf(" (+%d once)", plays - before);
            sounds.follow_token(0, 0, 0, false, 1.0f);
        }
        std::printf("\n");
        differ += counts.size() > 1;
    }
    CHECK_EQ(tried, size_t{6});
    CHECK(differ > 0);
}

namespace {

/// A ModelSounds of the archive that plays nothing and keeps what would be heard.
struct Ears {
    struct Sound {
        std::string name;
        float gain = 0.0f, silence = 0.0f, peak = 0.0f;   ///< seconds before it is heard; 1 = as loud as a file can be
    };
    std::vector<Sound> heard;
    int stops = 0;
    ui::ModelSounds::Env env;
    explicit Ears(const char* path) {
        env.open = [path] { return ui::shell::audio_dat_source(path); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.heard = [this](const ui::ModelSounds::Env::Heard& h) { heard.push_back({h.sound, h.gain}); };
        env.play = [this](snd::Pcm&& pcm) {
            size_t first = 0;
            while (first < pcm.samples.size() && pcm.samples[first] == 0) ++first;
            heard.back().silence = static_cast<float>(first / std::max(1u, pcm.channels)) / static_cast<float>(std::max(1u, pcm.sampleRate));
            for (const int16_t s : pcm.samples) heard.back().peak = std::max(heard.back().peak, std::fabs(static_cast<float>(s)) / 32768.0f);
        };
        env.stop = [this] { ++stops; };
    }
    void print(const char* what) const {
        std::printf("  %s:", what);
        for (const Sound& s : heard) std::printf(" %s (gain %.2f, peak %.2f, after %.2f s)", s.name.c_str(), static_cast<double>(s.gain), static_cast<double>(s.peak), static_cast<double>(s.silence));
        std::printf("\n");
    }
    bool has(const char* name) const {
        return std::any_of(heard.begin(), heard.end(), [&](const Sound& s) { return s.name == name; });
    }
};
void wait_ready(const ui::ModelSounds& sounds) {
    for (int i = 0; i < 3000 && sounds.state() == ui::ModelSounds::State::Reading; ++i) Sleep(10);
    CHECK(sounds.state() == ui::ModelSounds::State::Ready);
}

} // namespace

// Skin 10702 (script 2596929) by its clips' markers, and one that only has handlers for the game's cues.
CM_TEST(model_sounds, a_weapon_skins_own_sounds) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const uint64_t drawing = castlemist::model::tokenizeBoneName("drawinga"), stowing = castlemist::model::tokenizeBoneName("stowinga");
    for (const uint32_t script : {2596929u, 1484833u}) {
        Ears ears(path);
        ears.env.gear = true;
        ui::ModelSounds sounds(ears.env, script, {drawing, stowing});
        sounds.draw_weapon(true);   // not read yet: silent
        CHECK(ears.heard.empty());
        wait_ready(sounds);
        CHECK(sounds.cues(0) > 0 && sounds.cues(1) > 0);
        Sleep(2000);                // its files are read ahead, without a clip that plays
        sounds.draw_weapon(true);
        ears.print("drawn");
        const size_t drawn = ears.heard.size();
        CHECK(drawn > 0);
        CHECK_EQ(ears.stops, 0);
        if (script == 2596929) CHECK(ears.has("lgnddraw"));
        for (const Ears::Sound& s : ears.heard) CHECK(s.peak > 0.005f && s.peak < 1.0f);
        sounds.draw_weapon(true);   // it still sounds: not a second time on top
        CHECK_EQ(ears.heard.size(), drawn);
        ears.heard.clear();
        sounds.draw_weapon(false);
        ears.print("put away");
        CHECK_EQ(ears.stops, 1);
        CHECK(!ears.heard.empty());
        if (script == 2596929) CHECK(ears.has("lgndstow") && !ears.has("lgnddraw"));
        // The same in the model's own player, where the clip goes round.
        ears.heard.clear();
        sounds.follow(0, 0.0f, 0.17f, false, 1.0f);
        for (int i = 0; i < 500 && !sounds.clip_ready(0); ++i) Sleep(10);
        CHECK(ears.heard.empty());
        sounds.follow(0, 0.0f, 0.17f, true, 1.0f);
        for (int f = 1; f < 40; ++f) sounds.follow(0, std::fmod(static_cast<float>(f) / 60.0f, 0.17f), 0.17f, true, 1.0f);
        ears.print("the clip, four times round");
        CHECK(!ears.heard.empty() && ears.heard.size() <= drawn);
    }
}

// A character's clips say when, and which hand: that is when the skin's own sound comes on top of the usual one.
CM_TEST(model_sounds, a_character_draws_its_weapon) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Ears ears(path);
    std::vector<std::pair<bool, int>> weapons;
    ears.env.weapon = [&](bool draw, int hand) { weapons.emplace_back(draw, hand); };
    const ex::CharacterBody* body = ex::character_body("human", "male");
    ui::ModelSounds sounds(ears.env, body->script, {}, {.body = body, .mainHand = "sword", .offHand = "axe"});
    wait_ready(sounds);
    const auto play = [&](const char* name) {
        const uint64_t clip = castlemist::model::tokenizeBoneName(name);
        ears.heard.clear();
        weapons.clear();
        sounds.follow_token(clip, 0.0f, 3.0f, false, 1.0f);
        for (int i = 0; i < 500 && !sounds.clip_ready_of(clip); ++i) Sleep(10);
        for (int f = 0; f < 179; ++f) sounds.follow_token(clip, static_cast<float>(f) / 60.0f, 3.0f, true, 1.0f);
        sounds.follow_token(clip, 0.0f, 3.0f, false, 1.0f);
        ears.print(name);
        for (const auto& [draw, hand] : weapons) std::printf("    %s, hand %d\n", draw ? "drawn" : "put away", hand);
    };
    play("wgmdraw");
    CHECK(!weapons.empty() && weapons[0].first);
    CHECK(ears.has("drawsword"));   // the usual sound is there as before
    play("wgmstow");
    CHECK(!weapons.empty() && !weapons[0].first);
    play("wgmrun    f");
    CHECK(weapons.empty());
}

// Model 2198743 names no sound script, nor does its creature; its clips have foot marks. 499261 has a script.
CM_TEST(model_sounds, a_silent_creature_gets_steps_only_when_asked) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, 2198743, false);
    CHECK(m != nullptr);
    if (!m) return;
    CHECK_EQ(m->soundScript, 0u);
    CHECK(!m->clipFootDowns.empty());
    int walk = -1, run = -1;
    for (size_t c = 0; c < m->animClips.size(); ++c) {
        if (!m->clipFootDowns.contains(m->animClipTokens[c])) continue;
        const float speed = ex::sound_speed(m->animClipMoveSpeed[c]);
        if (speed > 0.05f && speed < 0.5f && walk < 0) walk = static_cast<int>(c);
        if (speed > 0.8f && run < 0) run = static_cast<int>(c);
    }
    std::printf("  radius %.0f, %zu clips with marks, walk %d, run %d\n", static_cast<double>(m->radius), m->clipFootDowns.size(), walk, run);
    CHECK(run >= 0);
    if (run < 0) return;
    const auto play = [&](ui::ModelSounds& sounds, int clip) {
        const float dur = m->animClips[static_cast<size_t>(clip)].duration, speed = ex::sound_speed(m->animClipMoveSpeed[static_cast<size_t>(clip)]);
        sounds.set_speed(speed, speed);
        sounds.follow(clip, 0.0f, dur, false, 1.0f);
        for (int i = 0; i < 500 && !sounds.clip_ready(clip); ++i) Sleep(10);
        for (int f = 0; f < static_cast<int>(dur * 2.0f * 60.0f) - 1; ++f) sounds.follow(clip, std::fmod(static_cast<float>(f) / 60.0f, dur), dur, true, 1.0f);
        sounds.follow(clip, 0.0f, dur, false, 1.0f);
    };
    Ears ears(path);
    ears.env.steps = m->radius;
    ui::ModelSounds sounds(ears.env, 0, m->animClipTokens);
    sounds.add_foot_downs(m->clipFootDowns);
    wait_ready(sounds);
    CHECK(sounds.silent_feet());
    for (const int clip : {walk, run}) {
        if (clip < 0) continue;
        ears.heard.clear();
        play(sounds, clip);
        ears.print(clip == run ? "runs" : "walks");
        const size_t marks = ex::step_times(m->clipFootDowns.at(m->animClipTokens[static_cast<size_t>(clip)])).size();
        CHECK(ears.heard.size() >= marks && ears.heard.size() <= 2 * marks);
        for (const Ears::Sound& s : ears.heard) {
            CHECK(s.name.starts_with("crtfoot"));
            CHECK(s.gain > 0.01f && s.gain < 0.5f);   // quieter than the game's own creatures
            CHECK(s.peak < 1.0f);
        }
    }

    // Its clips' marks change nothing for one whose script has steps.
    const uint64_t clip = m->animClipTokens[static_cast<size_t>(run)];
    Ears own(path);
    own.env.steps = 60.0f;
    ui::ModelSounds steps(own.env, 17836, {clip});
    wait_ready(steps);
    const size_t before = steps.cues_of(clip);
    steps.add_foot_downs({{clip, {0.1f, 0.4f, 0.7f}}});
    CHECK(!steps.silent_feet());
    CHECK_EQ(steps.cues_of(clip), before);
}

CM_TEST(model_sounds, off_until_turned_on) {
    const ui::shell::ModelSoundState s = ui::shell::model_sound_state();
    CHECK(!s.on && !s.available);
    CHECK(!s.steps_on && !s.steps && !s.weapon);
    ui::shell::set_creature_steps(true);
    CHECK(ui::shell::model_sound_state().steps_on && !ui::shell::model_sound_state().on);   // the sounds stay off
    ui::shell::set_creature_steps(false);
    CHECK(s.note.empty());
}

// A cue that runs a handler plays what the handler starts, at its own times; a cue with no
// handler plays its sound as before.
CM_TEST(model_sounds, a_cue_runs_the_handler_of_its_name) {
    using namespace sound_code_fixture;
    Code step = step_handler();
    step.bytes.pop_back();
    step.num(0.25f).word("cloth").call(SetCue).end();
    ex::SoundScriptView own = sound_code_fixture::script({"footdrt", "cloth", "voice"}, {{"hstep", step}});
    own.triggers = {{7, "walk", {marker(tok("hstep"), 0.5f, -1), marker(tok("voice"), 0.1f, 2), marker(tok("nothing"), 0.2f, -1)}}};
    const ex::SoundRunSet set = ex::sound_run_set(own);
    const auto cues = ui::clip_cues({7}, {std::make_shared<ex::SoundScriptView>(own)}, &set);
    CHECK_EQ(cues.size(), size_t{1});
    CHECK(cues[0] == (std::vector<ui::ClipCue>{{0.1f, 0, 2}, {0.5f, 0, 0}, {0.75f, 0, 1}}));
    // Without the programs only the names count.
    CHECK_EQ(ui::clip_cues({7}, {std::make_shared<ex::SoundScriptView>(own)})[0].size(), size_t{1});
}
