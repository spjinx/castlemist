/// @file
/// @brief Tests for what the sound script viewer shows and plays of the fields read
///        since 2026-12-22: the bone on a sound's row, the names of the modes
///        with their guess mark, and the shape a sound plays with in the preview (the
///        loop, the fades, the start offset).

#include "test_framework.h"

#include "echo_fixture.h"
#include "sound_code_fixture.h"
#include "sound_fields_fixture.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/ui/shell_audio.h"

#include <nlohmann/json.hpp>

#include <cmath>

using namespace sound_fixture;
namespace ex = castlemist::extract;
namespace shell = castlemist::ui::shell;

namespace {

ex::SoundScriptView full_view() { return ex::read_sound_script(full_script(33), soundTemplate(33)); }

/// Two sounds: "step" (no loop, fades 0.2 / 0.5, start 0 .. 0.05) and "hum" (a loop
/// counted once, fades 1 / 2, start 0 .. 9).
ex::SoundScriptView two_sounds() {
    Script s(33, 2);
    s.token(0, "name", "step");
    s.f32(0, "fadeInTime", 0.2f);
    s.f32(0, "fadeOutTime", 0.5f);
    s.range(0, "startTimeOffset", 0.0f, 0.05f, 0);
    s.files(0, {11});
    s.token(1, "name", "hum");
    s.u8(1, "loopMode", 1);
    s.f32(1, "fadeInTime", 1.0f);
    s.f32(1, "fadeOutTime", 2.0f);
    s.range(1, "startTimeOffset", 0.0f, 9.0f, 0);
    s.files(1, {12});
    return ex::read_sound_script(s.finish(), soundTemplate(33));
}

} // namespace

CM_TEST(shell_sound_fields, a_sound_on_a_bone_says_so_on_its_row) {
    const ex::SoundScriptView v = full_view();
    CHECK(v.ok);
    const auto rows = shell::script_rows(v, shell::ScriptRowOptions{});
    CHECK_EQ(rows.size(), size_t(1));
    if (rows.size() != 1) return;
    CHECK_EQ(rows[0].a, std::string("2 files  on mouth"));
    CHECK(rows[0].tip.find("On bone mouth.") != std::string::npos);
}

CM_TEST(shell_sound_fields, a_sound_without_a_bone_shows_none) {
    const auto rows = shell::script_rows(two_sounds(), shell::ScriptRowOptions{});
    CHECK_EQ(rows.size(), size_t(2));
    if (rows.size() != 2) return;
    CHECK_EQ(rows[0].a, std::string("1 file"));
    CHECK(rows[0].tip.find("bone") == std::string::npos);
}

CM_TEST(shell_sound_fields, the_filter_finds_a_sound_by_its_bone) {
    shell::ScriptRowOptions o;
    o.filter = "mouth";
    CHECK_EQ(shell::script_rows(full_view(), o).size(), size_t(1));
    o.filter = "saddle";
    CHECK(shell::script_rows(full_view(), o).empty());
}

CM_TEST(shell_sound_fields, the_note_names_the_modes) {
    const auto rows = shell::script_rows(full_view(), shell::ScriptRowOptions{});
    if (rows.size() != 1) { CHECK(false); return; }
    const std::string& tip = rows[0].tip;
    CHECK(tip.find("Loops 4 times") != std::string::npos);
    CHECK(tip.find("High priority. At most 2 at once.") != std::string::npos);
    CHECK(tip.find("Random spot around the listener.") != std::string::npos);
    CHECK(tip.find("Starts 0.5 \xE2\x80\x93 2 s into the file.") != std::string::npos);
    CHECK(tip.find("Fades in over 0.1 s, out over 0.5 s.") != std::string::npos);
    CHECK(tip.find("Channel fade 0.25 s in, 0.75 s out.") != std::string::npos);
    CHECK(tip.find("New volume every 2 \xE2\x80\x93 3 s.") != std::string::npos);
    CHECK(tip.find("Changes with distance.") != std::string::npos);
    // Numbers with no meaning known stay in the opened row.
    CHECK(tip.find("UNPROVEN") == std::string::npos);
    CHECK(tip.find("Playback mode") == std::string::npos);
    const auto plain = shell::script_rows(two_sounds(), shell::ScriptRowOptions{});
    if (plain.size() != 2) { CHECK(false); return; }
    CHECK(plain[0].tip.find("Does not loop. Lowest priority. Any number at once.") == 0);
}

// The row in plain words: only what is not normal.
CM_TEST(shell_sound_fields, a_row_says_how_a_sound_plays_in_plain_words) {
    ex::ScriptSound s;
    s.loopMode = 0;
    s.loopCount = 1;
    s.channelPriority = 2;
    s.channelMax = 1;
    s.fadeIn = s.fadeOut = 0.0f;
    CHECK_EQ(shell::script_sound_words(s), std::string());   // a quiet row; the limit does not count without its flag
    s.fadeIn = 0.05f;
    CHECK_EQ(shell::script_sound_words(s), std::string());   // too short to hear as a fade
    s.fadeIn = 0.0f;
    s.fadeOut = 0.5f;
    CHECK_EQ(shell::script_sound_words(s), std::string("Fades out over 0.5 s"));
    s.fadeIn = 0.1f;
    CHECK_EQ(shell::script_sound_words(s), std::string("Fades in over 0.1 s, out over 0.5 s"));
    s.fadeOut = 0.0f;
    CHECK_EQ(shell::script_sound_words(s), std::string("Fades in over 0.1 s"));
    s.fadeIn = 0.0f;
    s.repeatTime.lo = 5.0f;
    s.repeatTime.hi = 12.0f;
    s.repeatTime.bias = 2;
    CHECK_EQ(shell::script_sound_words(s), std::string("Plays again 5 \xE2\x80\x93 12 s after its start"));
    s.repeatTimeFrom = 1;
    s.flags = 8;                                         // for ever: the count does not matter
    s.repeatCount.lo = 2.0f;
    s.repeatCount.hi = 5.0f;
    CHECK_EQ(shell::script_sound_words(s), std::string("Plays again 5 \xE2\x80\x93 12 s after its end"));
    s.flags = 0;
    CHECK_EQ(shell::script_sound_words(s), std::string("Plays again 2 \xE2\x80\x93 5 times, 5 \xE2\x80\x93 12 s after its end"));
    s.repeatCount = {};
    s.repeatTime = {};
    s.loopMode = 1;
    s.channelPriority = 3;
    s.channelMax = 2;
    s.flags = 0x4000;
    const std::string dot = "  \xC2\xB7  ";
    CHECK_EQ(shell::script_sound_words(s), "Loops" + dot + "High priority" + dot + "At most 2 at once");
    s.loopCount = 5;
    s.channelPriority = 2;
    s.channelMax = 1;
    CHECK_EQ(shell::script_sound_words(s), "Loops 5 times" + dot + "One at a time");
    s.flags = 0x10;                                      // endless: neither the count nor the limit counts
    CHECK_EQ(shell::script_sound_words(s), std::string("Loops"));
    s.loopMode = 7;
    CHECK_EQ(shell::script_sound_words(s), std::string("Loop mode 7 (meaning unknown)"));
}

// The opened row keeps every raw number, with the name beside the ones that have one.
CM_TEST(shell_sound_fields, the_stored_fields_keep_the_raw_numbers) {
    shell::ScriptRowOptions o;
    o.expanded = {shell::script_row_key(shell::ScriptRowKind::Sound, 0), shell::script_row_key(shell::ScriptRowKind::Fields, 0)};
    const auto rows = shell::script_rows(full_view(), o);
    int seen = 0;
    for (const shell::ScriptRow& r : rows) {
        if (r.kind != shell::ScriptRowKind::Field) continue;
        if (r.name == "loopMode") { ++seen; CHECK_EQ(r.a, std::string("1")); CHECK_EQ(r.b, std::string("Looping")); }
        if (r.name == "channelPriority") { ++seen; CHECK_EQ(r.a, std::string("3")); CHECK_EQ(r.b, std::string("High priority")); }
        if (r.name == "positionMode") { ++seen; CHECK_EQ(r.a, std::string("2")); CHECK_EQ(r.b, std::string("Random spot around the listener")); }
        if (r.name == "playbackMode" || r.name == "fileIterateMode" || r.name == "flags") ++seen;
        if (r.name == "startTimeOffset") { ++seen; CHECK_EQ(r.a, std::string("0.5 \xE2\x80\x93 2 (bias 4)")); }
    }
    CHECK_EQ(seen, 7);
}

CM_TEST(shell_sound_fields, an_enum_label_says_guess_or_no_name) {
    CHECK_EQ(shell::script_enum_label(ex::script_loop_mode(0)), std::string("No looping"));
    CHECK_EQ(shell::script_enum_label(ex::script_loop_mode(1)), std::string("Looping"));
    CHECK_EQ(shell::script_enum_label(ex::script_position_mode(9)), std::string("mode 9 (no name known)"));
}

// ------------------------------------------------------------ the play shape --

// A sound that does not loop: its fade in, one play, and no fade out (the script's fade
// out is for a sound the engine stops, not for a file's own end).
CM_TEST(shell_sound_fields, a_one_shot_plays_once_with_its_fade_in) {
    const ex::SoundScriptView v = two_sounds();
    const shell::AudioTuning t = shell::sound_tuning(v, 0);
    CHECK_EQ(t.plays, 1);
    CHECK_EQ(t.fadeIn, 0.2f);
    CHECK_EQ(t.fadeOut, 0.0f);
    CHECK_EQ(t.start, 0.0f);
}

CM_TEST(shell_sound_fields, a_loop_plays_a_few_times_and_fades_out) {
    const ex::SoundScriptView v = two_sounds();
    const shell::AudioTuning t = shell::sound_tuning(v, 1);
    CHECK_EQ(t.plays, shell::kPreviewLoops);
    CHECK_EQ(t.fadeIn, 1.0f);
    CHECK_EQ(t.fadeOut, 2.0f);
    // A stored loop count above 1 is played that often, within the preview's limit.
    CHECK_EQ(shell::sound_tuning(full_view(), 0).plays, 4);
    Script many(33);
    many.u8(0, "loopMode", 1);
    many.u32(0, "loopCount", 4000000000u);
    CHECK_EQ(shell::sound_tuning(ex::read_sound_script(many.finish(), soundTemplate(33)), 0).plays, shell::kPreviewLoopsMax);
    // No such sound: nothing.
    CHECK_EQ(shell::sound_tuning(v, 7).plays, 1);
}

CM_TEST(shell_sound_fields, the_start_offset_is_drawn_from_its_range) {
    const ex::SoundScriptView v = two_sounds();
    CHECK_EQ(shell::sound_start_offset(v, 1, 0.0f), 0.0f);
    CHECK_EQ(shell::sound_start_offset(v, 1, 1.0f), 9.0f);
    CHECK_EQ(shell::sound_start_offset(v, 1, 0.5f), 4.5f);
    // A draw outside 0 .. 1, or a NaN, stays inside the range.
    CHECK_EQ(shell::sound_start_offset(v, 1, 7.0f), 9.0f);
    CHECK_EQ(shell::sound_start_offset(v, 1, -3.0f), 0.0f);
    CHECK_EQ(shell::sound_start_offset(v, 1, std::nanf("")), 0.0f);
    CHECK_EQ(shell::sound_start_offset(v, 5, 0.5f), 0.0f);
    CHECK_EQ(shell::sound_start_offset(full_view(), 0, 0.0f), 0.5f);
}

// Damaged ranges (a negative or a non-number start) never give a negative or NaN offset.
CM_TEST(shell_sound_fields, a_damaged_start_range_gives_no_bad_offset) {
    for (const auto& [lo, hi] : {std::pair<float, float>{-5.0f, -1.0f}, {std::nanf(""), 2.0f}, {1.0f, INFINITY}, {3.0f, 1.0f}}) {
        Script s(33);
        s.range(0, "startTimeOffset", lo, hi, 0);
        const ex::SoundScriptView v = ex::read_sound_script(s.finish(), soundTemplate(33));
        for (float d : {0.0f, 0.5f, 1.0f}) {
            const float o = shell::sound_start_offset(v, 0, d);
            CHECK(std::isfinite(o));
            CHECK(o >= 0.0f);
        }
    }
    // min above max: still the span between the two.
    Script s(33);
    s.range(0, "startTimeOffset", 3.0f, 1.0f, 0);
    const ex::SoundScriptView v = ex::read_sound_script(s.finish(), soundTemplate(33));
    CHECK_EQ(shell::sound_start_offset(v, 0, 0.0f), 1.0f);
    CHECK_EQ(shell::sound_start_offset(v, 0, 1.0f), 3.0f);
}

// ------------------------------------------------------ footsteps --

namespace {

/// A creature's script: a voice and six step sounds on sand and on a ground with no
/// sure name ("crm").
ex::SoundScriptView steps_view() {
    const char* names[] = {"voxroar", "lfootlgsnd", "nfootlgsnd", "lfootsmsnd", "nfootsmsnd", "lfootlgcrm", "nfootlgcrm"};
    Script s(33, 7);
    for (uint32_t i = 0; i < 7; ++i) {
        s.token(i, "name", names[i]);
        s.files(i, {100 + i});
    }
    const auto tpl = soundTemplate(33);
    return ex::read_sound_script(s.finish(), tpl);
}

} // namespace

CM_TEST(shell_sound_fields, a_script_with_steps_offers_its_grounds) {
    const ex::SoundScriptView v = steps_view();
    const std::vector<shell::ScriptGroundChoice> g = shell::script_ground_choices(v);
    CHECK_EQ(g.size(), size_t(3));
    if (g.size() != 3) return;
    CHECK_EQ(g[0].label, std::string("All"));
    CHECK(g[0].word.empty());
    CHECK_EQ(g[0].count, size_t(7));   // every sound of the script, as "All" lists
    CHECK_EQ(g[1].label, std::string("Sand"));
    CHECK_EQ(g[1].word, std::string("snd"));
    CHECK_EQ(g[1].count, size_t(4));
    // The name is from the long word the game has for it, ceramic01.
    CHECK_EQ(g[2].label, std::string("Ceramic"));
    CHECK_EQ(g[2].count, size_t(2));
    // A script with no steps offers nothing.
    CHECK(shell::script_ground_choices(full_view()).empty());
}

CM_TEST(shell_sound_fields, a_chosen_ground_lists_and_plays_its_steps) {
    const ex::SoundScriptView v = steps_view();
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::Sounds;
    CHECK_EQ(shell::script_rows(v, o).size(), size_t(7));
    o.ground = "snd";
    const std::vector<shell::ScriptRow> rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(4));
    for (const shell::ScriptRow& r : rows) CHECK(r.name.find("snd") != std::string::npos);
    if (!rows.empty()) CHECK(rows[0].tip.rfind("Step on Sand, large, your own character. ", 0) == 0);
    // The filter still works inside the ground.
    o.filter = "nfoot";
    CHECK_EQ(shell::script_rows(v, o).size(), size_t(2));
    // A ground the script does not have lists nothing; the other tabs do not care.
    o.filter.clear();
    o.ground = "snw";
    CHECK(shell::script_rows(v, o).empty());
    // Play plays the player's own large step on that ground.
    const int sound = shell::script_ground_sound(v, "snd");
    CHECK(sound >= 0);
    if (sound >= 0) CHECK_EQ(v.sounds[static_cast<size_t>(sound)].label, std::string("lfootlgsnd"));
    CHECK_EQ(shell::script_ground_sound(v, "snw"), -1);
    CHECK_EQ(shell::script_step_label(v, 0), std::string());
    CHECK_EQ(shell::script_step_label(v, 6), std::string("Step on Ceramic, large, other characters"));
}

// ---- echo ----

CM_TEST(shell_sound_fields, the_settings_script_has_an_echo_tab) {
    const ex::SoundScriptView v = ex::read_sound_script(echo_fixture::settings_script("cavea"), echo_fixture::echoTemplate());
    const auto tabs = shell::script_tabs(v);
    CHECK(!tabs.empty() && tabs.back().tab == shell::ScriptTab::Echo && tabs.back().count == 2);
    CHECK(shell::script_summary(v).find("turns on the echo \xE2\x80\x9C" "Cave") != std::string::npos);
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::Echo;
    const auto rows = shell::script_rows(v, o);
    // Four headings; 2 places, 2 grounds, 2 kinds of sound, 2 groups.
    CHECK_EQ(rows.size(), size_t(12));
    if (rows.size() != 12) return;
    CHECK(rows[0].kind == shell::ScriptRowKind::Heading);
    CHECK_EQ(rows[1].name, std::string("Cave"));
    CHECK_EQ(rows[1].chip, std::string("cavea"));
    CHECK(rows[1].a.find("rings for 2.5 s") == 0);
    CHECK(rows[1].tip.find("likely does not play it") != std::string::npos);
    CHECK_EQ(rows[4].name, std::string("Stone"));
    CHECK_EQ(rows[4].a, std::string("10 %"));
    CHECK_EQ(rows[8].a, std::string("no echo"));       // music
    CHECK_EQ(rows[10].a, std::string("into master"));
    o.filter = "stone";
    CHECK_EQ(shell::script_rows(v, o).size(), size_t(2));
    // A script without them has no such tab.
    CHECK(shell::script_tabs(full_view()).back().tab != shell::ScriptTab::Echo);
}

// ---- mixes, and who makes others quieter ----

CM_TEST(shell_sound_fields, the_settings_script_has_a_mixes_tab) {
    const ex::SoundScriptView v = ex::read_sound_script(echo_fixture::settings_script("cavea"), echo_fixture::echoTemplate());
    const auto tabs = shell::script_tabs(v);
    CHECK(tabs.size() > 2 && tabs[tabs.size() - 2].tab == shell::ScriptTab::Mixes && tabs[tabs.size() - 2].count == 3);
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::Mixes;
    const auto closed = shell::script_rows(v, o);
    CHECK_EQ(closed.size(), size_t(5));   // two headings, three mixes
    if (closed.size() != 5) return;
    CHECK_EQ(closed[1].name, std::string("Normal"));
    CHECK_EQ(closed[1].a, std::string("when nothing else is on"));
    CHECK_EQ(closed[2].name, std::string("Under water"));
    CHECK_EQ(closed[2].chip, std::string("underwtr"));
    CHECK_EQ(closed[2].a, std::string("in 1.5 s, out 1.25 s"));
    CHECK_EQ(closed[2].b, std::string("when the camera is below the water"));
    CHECK_EQ(closed[2].c, std::string("1 change"));
    CHECK_EQ(closed[4].name, std::string("boss"));
    o.expanded = {closed[2].key};
    const auto open = shell::script_rows(v, o);
    CHECK_EQ(open.size(), size_t(7));
    if (open.size() != 7) return;
    CHECK(open[3].a.find("dB softer") != std::string::npos);
    CHECK(open[3].b.find("dull: little is left above 1,770 Hz") != std::string::npos);
    CHECK_EQ(open[4].name, std::string("All others"));
    o.filter = "water";
    CHECK_EQ(shell::script_rows(v, o).size(), size_t(4));   // its heading, itself and its two lines
}

CM_TEST(shell_sound_fields, a_script_that_makes_others_quieter_says_whom) {
    using namespace sound_code_fixture;
    Code c, late;
    const auto duck = [](Code& to, const char* kind, float near_m, float far_m, float near_db, float far_db) {
        to.num(far_db).num(near_db).num(far_m).num(near_m).word(kind).call(45);
    };
    duck(c, "music", 15, 25, -9, 0);
    duck(c, "ambient", 15, 25, -4, -4);
    c.end();
    const ex::SoundScriptView v = script({"a"}, {{"voice", c}});
    CHECK(shell::script_tabs(v).back().tab == shell::ScriptTab::Quieter);
    CHECK_EQ(shell::script_tabs(v).back().count, size_t(2));
    shell::ScriptRowOptions o;
    o.tab = shell::ScriptTab::Quieter;
    const auto rows = shell::script_rows(v, o);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK_EQ(rows[1].name, std::string("Music"));
    CHECK_EQ(rows[1].a, std::string("9 dB softer"));
    CHECK_EQ(rows[1].b, std::string("up to 15 m, as usual from 25 m on"));
    CHECK_EQ(rows[1].c, std::string("in 2 s, out 2 s"));
    CHECK_EQ(rows[1].tip, std::string("Set by voice"));
    CHECK_EQ(rows[2].name, std::string("Background"));
    CHECK_EQ(rows[2].b, std::string("at any distance"));
    // Its numbers come while it plays: the tab says so.
    duck(late, "music", 15, 25, 0, 0);
    late.end();
    const auto none = shell::script_rows(script({"a"}, {{"voice", late}}), o);
    CHECK(none.size() == 2 && none[1].b.find("does not say") != std::string::npos);
    CHECK(shell::script_tabs(full_view()).back().tab != shell::ScriptTab::Quieter);
}

CM_TEST(shell_sound_fields, the_scripts_own_echo_comes_first) {
    const ex::EchoSettings e = echo_fixture::settings();
    ex::SoundScriptView v;
    auto places = shell::echo_choices(e, v);
    CHECK_EQ(places.size(), size_t(2));
    CHECK_EQ(places[0].label, std::string("Cave"));
    v.reverbOverride = echo_fixture::tok("citya");
    places = shell::echo_choices(e, v);
    CHECK_EQ(places[0].label, std::string("City (from this script)"));
    CHECK(places[0].own && !places[1].own);
}

CM_TEST(shell_sound_fields, the_echo_line_says_what_it_does) {
    const ex::EchoSettings e = echo_fixture::settings();
    ex::SoundScriptView v;
    ex::ScriptSound s;
    s.category = echo_fixture::tok("amb");
    const float send = shell::echo_send(e, s);
    CHECK_NEAR(ex::echo_listen_distance(e, s), 20, 1e-3);
    CHECK_NEAR(send, 0.75 * std::pow(10.0, -0.3), 1e-4);
    s.category = echo_fixture::tok("music");
    CHECK_NEAR(shell::echo_send(e, s), 0, 1e-6);
    const uint64_t cave = echo_fixture::tok("cavea");
    CHECK_EQ(shell::echo_note(e, v, cave, 0, true), std::string("The game plays this sound without echo"));
    CHECK(shell::echo_note(e, v, cave, send, false).find("one of the game's places") != std::string::npos);
    CHECK(shell::echo_note(e, v, cave, send, true).find("Rings for 2.5 s") == 0);
    CHECK(shell::echo_note(e, v, cave, send, true).find("not the same") != std::string::npos);
    v.reverbOverride = cave;
    CHECK(shell::echo_note(e, v, cave, send, false).find("This script turns on this echo") == 0);
}
