/// @file
/// @brief Tests for the music of a cutscene (castlemist/extract/cinematic_music.h): what the triggers of its audio
///        group start and stop, and which music is on at a time.

#include "sound_code_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/cinematic_music.h"

#include <map>
#include <vector>

namespace ex = castlemist::extract;
using namespace sound_code_fixture;

namespace {

constexpr uint16_t PlaySound = 1, PlayMusic = 14, StopMusic = 15, StopAllMusic = 20;

Code plays(const std::string& list, float rank) {
    Code c;
    c.num(rank).word(list).call(PlayMusic).end();
    return c;
}

ex::CinematicTrigger trigger(float time, const std::string& name) {
    ex::CinematicTrigger k;
    k.time = time;
    k.token1 = tok(name);
    return k;
}

/// An audio group with the script @p file, and its triggers.
ex::CinematicGroupView group(uint32_t file, std::vector<ex::CinematicTrigger> keys) {
    ex::CinematicGroupView g;
    g.kind = ex::CinematicGroupKind::Audio;
    ex::CinematicProperty p;
    p.type = 5;
    p.fileId = file;
    g.prop = {p};
    ex::CinematicTrackView t;
    t.triggerKey = std::move(keys);
    g.track = {t};
    return g;
}

} // namespace

CM_TEST(cinematic_music, the_triggers_of_an_audio_group_start_and_stop_music) {
    Code stop, all;
    stop.call(StopMusic).end();
    all.call(StopAllMusic).end();
    const ex::SoundRunSet set = ex::sound_run_set(script({"bang"}, {{"silence", plays("silence", 4)}, {"fear", plays("lcfear", 3)}, {"stop", stop}, {"all", all}}));
    ex::CinematicView v;
    v.sequence.resize(1);
    v.sequence[0].trackGroup = {group(50, {trigger(8, "stop"), trigger(0, "silence"), trigger(2, "fear"), trigger(3, "bang"), trigger(4, "nobody"), trigger(9, "all")}),
                                group(51, {trigger(1, "fear")})};
    ex::CinematicGroupView actor = group(50, {trigger(5, "fear")});   // not an audio group
    actor.kind = ex::CinematicGroupKind::Unknown;
    v.sequence[0].trackGroup.push_back(actor);
    const auto cues = ex::cinematic_music(v, 0, [&](uint32_t id) { return id == 50 ? &set : nullptr; });
    CHECK_EQ(cues.size(), size_t(4));
    if (cues.size() != 4) return;
    CHECK(cues[0].list == tok("silence") && cues[0].rank == 4 && cues[0].at == 0);
    CHECK(cues[1].list == tok("lcfear") && cues[1].rank == 3 && cues[1].at == 2);
    CHECK(cues[2].list == 0 && !cues[2].all && cues[2].at == 8);
    CHECK(cues[3].list == 0 && cues[3].all && cues[3].at == 9);
    CHECK(ex::cinematic_music(v, 1, [&](uint32_t) { return &set; }).empty());
    CHECK(ex::cinematic_music(v, -1, [&](uint32_t) { return &set; }).empty());
}

CM_TEST(cinematic_music, the_newest_of_a_group_and_the_highest_of_all_groups_is_on) {
    const std::vector<ex::CinematicMusicCue> cues = {
        {0, 1, 4, 0, false},   // 0: silence
        {1, 2, 3, 0, false},   // 1: the same group's next one takes its place, though it ranks lower
        {2, 3, 2, 1, false},   // 2: another group's, lower: not heard
        {3, 4, 3, 2, false},   // 3: an equal, newer one
        {4, 2, 3, 0, false},   // 4: the music that is on already: it goes on
        {5, 0, 0, 2, false},   // 5: that group stops
        {6, 0, 0, 1, true},    // 6: all stop
    };
    const std::vector<std::pair<double, int>> want = {{-1, -1}, {0.5, 0}, {1.5, 1}, {2.5, 1}, {3.5, 3}, {4.5, 3}, {5.5, 1}, {6.5, -1}};
    for (const auto& [time, cue] : want) CHECK_EQ(ex::cinematic_music_at(cues, time), cue);
    // One that is over lets the music below it come back.
    CHECK_EQ(ex::cinematic_music_at(cues, 2.5, [](size_t i) { return i == 1; }), 2);
}

CM_TEST(cinematic_music, a_plain_sound_can_be_the_music) {
    Code loud;
    loud.word("theme").call(PlaySound).end();
    ex::SoundScriptView own = script({"bang", "theme"}, {{"go", loud}, {"fear", plays("lcfear", 3)}});
    own.sounds[1].categoryLabel = "music";
    const ex::SoundRunSet set = ex::sound_run_set(own);
    ex::CinematicView v;
    v.sequence.resize(1);
    v.sequence[0].trackGroup = {group(50, {trigger(1, "theme"), trigger(2, "bang"), trigger(3, "fear"), trigger(6, "go")})};
    const auto cues = ex::cinematic_music(v, 0, [&](uint32_t) { return &set; });
    CHECK_EQ(cues.size(), size_t(3));
    if (cues.size() != 3) return;
    CHECK(cues[0].script == 50 && cues[0].sound == 1 && cues[0].at == 1 && cues[0].list != 0);
    CHECK_NEAR(cues[0].volume, 1, 1e-6);
    CHECK(cues[1].sound == -1 && cues[1].list == tok("lcfear"));
    CHECK(cues[2].script == 50 && cues[2].sound == 1 && cues[2].at == 6);
    CHECK_EQ(ex::cinematic_music_at(cues, 2.5), 0);
    CHECK_EQ(ex::cinematic_music_at(cues, 4), 1);   // a list goes over it
}
