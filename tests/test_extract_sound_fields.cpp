/// @file
/// @brief Tests for the sound fields read since 2026-12-22: the offset bone, the
///        position and channel fields, the ranges with their Bias byte, every attenuation
///        curve, the random time range and the envelope's named input; older versions of
///        the struct; damaged files; the names of the enum values.
///
/// Over the hand-built scripts of sound_fields_fixture.h.

#include "test_framework.h"

#include "sound_fields_fixture.h"

#include "castlemist/extract/audio_view.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>

using namespace sound_fixture;
namespace ex = castlemist::extract;

namespace {

bool near(float a, float b) { return a > b - 1e-4f && a < b + 1e-4f; }

bool is_range(const cm::SoundRange& r, float lo, float hi, int bias) { return near(r.min, lo) && near(r.max, hi) && r.bias == bias; }
bool is_range(const ex::ScriptRange& r, float lo, float hi, int bias) { return near(r.lo, lo) && near(r.hi, hi) && r.bias == bias; }

cm::SoundScript parse(const std::vector<uint8_t>& file, int version) { return cm::Extractor(file, soundTemplate(version)).parseSoundScript(); }

const ex::ScriptCurve* curve(const ex::ScriptSound& s, const char* name) {
    for (const ex::ScriptCurve& c : s.curves)
        if (c.name == name) return &c;
    return nullptr;
}

} // namespace

// ------------------------------------------------------------ the fields, v33 --

CM_TEST(sound_fields, the_offset_bone_and_the_position_fields_are_read) {
    const cm::SoundScript s = parse(full_script(33), 33);
    CHECK(s.present);
    CHECK_EQ(s.sounds.size(), size_t(1));
    if (s.sounds.size() != 1) return;
    const cm::MetaSound& m = s.sounds[0];
    CHECK(m.hasOffsetBone);
    CHECK(m.offsetBone == tok("mouth"));
    CHECK_EQ(int(m.positionMode), 2);
    CHECK(near(m.positionOffset[0], 1.0f) && near(m.positionOffset[1], 2.0f) && near(m.positionOffset[2], 3.0f));
    CHECK(is_range(m.positionOffsetAngle, -45.0f, 45.0f, 2));
    CHECK(is_range(m.positionRange, 40.0f, 60.0f, 3));
}

CM_TEST(sound_fields, the_channel_and_loop_fields_are_read) {
    const cm::SoundScript s = parse(full_script(33), 33);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK(m.hasChannelLimit);
    CHECK_EQ(int(m.channelPriority), 3);
    CHECK_EQ(int(m.channelMode), 1);
    CHECK_EQ(m.channelMax, 2u);
    CHECK(near(m.channelFadeIn, 0.25f));
    CHECK(near(m.channelFadeOut, 0.75f));
    CHECK_EQ(int(m.loopMode), 1);
    CHECK_EQ(m.loopCount, 4u);
    CHECK(near(m.fadeIn, 0.1f));
    CHECK(near(m.fadeOut, 0.5f));
    CHECK_EQ(int(m.repeatTimeFrom), 1);
}

// The template names two fields of a range `min`: a float, then a byte. The byte is the
// tool's "Bias"; the float before it must still read as the minimum.
CM_TEST(sound_fields, every_range_carries_its_third_value_the_bias) {
    const cm::SoundScript s = parse(full_script(33), 33);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK(is_range(m.startTimeOffset, 0.5f, 2.0f, 4));
    CHECK(is_range(m.repeatCount, 2.0f, 5.0f, 1));
    CHECK(is_range(m.repeatTime, 6.0f, 10.0f, 4));
    CHECK(near(m.playLength[0], 3.0f) && near(m.playLength[1], 5.0f));
    CHECK_EQ(int(m.playLengthBias), 1);
    CHECK(m.hasReplayDelay);
    CHECK(near(m.replayDelay[0], 0.1f) && near(m.replayDelay[1], 0.2f));
    CHECK_EQ(int(m.replayDelayBias), 3);
    CHECK(near(m.initialDelay[0], 1.0f) && near(m.initialDelay[1], 2.0f));
    CHECK_EQ(int(m.initialDelayBias), 2);
}

CM_TEST(sound_fields, a_random_parameter_carries_its_time_range_and_both_biases) {
    const cm::SoundScript s = parse(full_script(33), 33);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK_EQ(int(m.volume.type), 1);
    CHECK(m.volume.hasRandom);
    CHECK(is_range(m.volume.randomValue, 0.45f, 0.7f, 1));
    CHECK(is_range(m.volume.randomTime, 2.0f, 3.0f, 2));
    // The pair read before stays what it was.
    CHECK(near(m.volume.randomMin, 0.45f) && near(m.volume.randomMax, 0.7f));
    CHECK(is_range(m.pitch.randomValue, 0.6f, 0.75f, 0));
    CHECK(is_range(m.pitch.randomTime, 0.0f, 0.0f, 0));
    CHECK_EQ(int(m.pan.type), 0);
    CHECK(near(m.pan.value, 0.5f));
}

CM_TEST(sound_fields, every_attenuation_curve_is_read) {
    const cm::SoundScript s = parse(full_script(33), 33);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK(m.hasAttenuation);
    const cm::SoundAttenuation& a = m.attenuationData;
    CHECK(a.hasDoppler);
    CHECK(near(a.doppler, 1.0f));
    CHECK_FALSE(a.hasCone);
    for (int c = 0; c < cm::kSoundCurveCount; ++c) CHECK(a.has[c]);
    CHECK(near(a.curve[cm::kCurveLowPass].value, 0.33f));
    CHECK_EQ(int(a.curve[cm::kCurveHighPass].type), 1);
    CHECK(is_range(a.curve[cm::kCurveHighPass].randomValue, 0.1f, 0.2f, 0));
    CHECK(is_range(a.curve[cm::kCurveHighPass].randomTime, 4.0f, 8.0f, 3));
    CHECK(near(a.curve[cm::kCurveReverb].value, 0.2f));
    CHECK(near(a.curve[cm::kCurveSpread3D].value, 0.3f));
    CHECK(near(a.curve[cm::kCurveVolumeB].value, 1.0f));
    CHECK(near(a.curve[cm::kCurveLfe].value, 0.4f));
    const cm::SoundParam& va = a.curve[cm::kCurveVolumeA];
    CHECK_EQ(int(va.type), 2);
    CHECK(va.hasEnvelope);
    CHECK_EQ(int(va.envelope.inputType), 1);
    CHECK(near(va.envelope.inputScale, 125.0f));
    CHECK_EQ(va.envelope.points.size(), size_t(3));
    CHECK_EQ(va.envelope.inputParameter, uint64_t(0));
    // The falloff the exports already used is the same curve.
    CHECK_EQ(m.attenuationVolume.envelope.points.size(), size_t(3));
}

CM_TEST(sound_fields, an_envelope_names_the_value_that_drives_it) {
    const cm::SoundScript s = parse(full_script(33), 33);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::SoundParam& pan = s.sounds[0].attenuationData.curve[cm::kCurvePan3D];
    CHECK(pan.hasEnvelope);
    CHECK_EQ(int(pan.envelope.inputType), 4);
    CHECK(pan.envelope.inputParameter == tok("timeofday"));
    CHECK_FALSE(pan.envelope.legacy);
}

// ------------------------------------------------------------- older versions --

// Version 16: no channel limit, no replay delay, no high pass, no LFE, and the envelope
// still has `offsetType` / `offsetParameter`. What is there reads at its own offset.
CM_TEST(sound_fields, version_16_reads_by_its_own_layout) {
    const cm::SoundScript s = parse(full_script(16), 16);
    CHECK(s.present);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK(m.name == tok("bark"));
    CHECK(m.hasOffsetBone);
    CHECK(m.offsetBone == tok("mouth"));
    CHECK_FALSE(m.hasChannelLimit);
    CHECK_EQ(m.channelMax, 0u);
    CHECK(near(m.channelFadeIn, 0.0f));
    CHECK_FALSE(m.hasReplayDelay);
    CHECK(near(m.replayDelay[1], 0.0f));
    CHECK(is_range(m.startTimeOffset, 0.5f, 2.0f, 4));
    CHECK(is_range(m.positionRange, 40.0f, 60.0f, 3));
    CHECK_EQ(int(m.channelPriority), 3);
    CHECK_EQ(m.loopCount, 4u);
    const cm::SoundAttenuation& a = m.attenuationData;
    CHECK(a.hasDoppler);
    CHECK_FALSE(a.has[cm::kCurveHighPass]);
    CHECK_FALSE(a.has[cm::kCurveLfe]);
    CHECK(a.has[cm::kCurveReverb]);
    CHECK(near(a.curve[cm::kCurveReverb].value, 0.2f));
    CHECK(near(a.curve[cm::kCurveLowPass].value, 0.33f));
    // The old envelope: its type and its named value, flagged as read from the old pair.
    const cm::SoundParam& pan = a.curve[cm::kCurvePan3D];
    CHECK(pan.hasEnvelope);
    CHECK(pan.envelope.legacy);
    CHECK_EQ(int(pan.envelope.inputType), 4);
    CHECK(pan.envelope.inputParameter == tok("timeofday"));
    CHECK(near(pan.envelope.inputScale, 1.0f));   // the default: the old struct has no scale
    CHECK_EQ(m.files.size(), size_t(2));
}

// Version 6: no offset bone at all, no second volume curve, a cone instead of doppler.
CM_TEST(sound_fields, version_6_has_no_bone_and_a_cone) {
    const cm::SoundScript s = parse(full_script(6), 6);
    CHECK(s.present);
    if (s.sounds.size() != 1) { CHECK(false); return; }
    const cm::MetaSound& m = s.sounds[0];
    CHECK(m.name == tok("bark"));
    CHECK_FALSE(m.hasOffsetBone);
    CHECK_EQ(m.offsetBone, uint64_t(0));
    CHECK_EQ(int(m.positionMode), 2);
    const cm::SoundAttenuation& a = m.attenuationData;
    CHECK_FALSE(a.hasDoppler);
    CHECK(a.hasCone);
    CHECK(near(a.coneInsideAngle, 30.0f));
    CHECK(near(a.coneOutsideAngle, 90.0f));
    CHECK(near(a.coneOutsideVolume, 0.25f));
    CHECK_FALSE(a.has[cm::kCurveVolumeB]);
    CHECK_FALSE(a.has[cm::kCurveReverb]);
    CHECK(a.has[cm::kCurveVolumeA]);
    CHECK_EQ(a.curve[cm::kCurveVolumeA].envelope.points.size(), size_t(3));
}

// A version the template has no layout for is said, not guessed at.
CM_TEST(sound_fields, a_version_without_a_layout_is_not_read) {
    const ex::SoundScriptView v = ex::read_sound_script(full_script(16), soundTemplate(33));
    CHECK_FALSE(v.ok);
    CHECK(v.error.find("16") != std::string::npos);
}

// ------------------------------------------------------------------- the view --

CM_TEST(sound_fields, the_view_carries_the_new_fields_with_names) {
    const ex::SoundScriptView v = ex::read_sound_script(full_script(33), soundTemplate(33));
    CHECK(v.ok);
    if (v.sounds.size() != 1) { CHECK(false); return; }
    const ex::ScriptSound& s = v.sounds[0];
    CHECK_EQ(s.boneLabel, std::string("mouth"));
    CHECK(s.bone == tok("mouth"));
    CHECK_EQ(s.positionMode, 2);
    CHECK_EQ(s.channelPriority, 3);
    CHECK_EQ(s.channelMax, 2u);
    CHECK(is_range(s.startOffset, 0.5f, 2.0f, 4));
    CHECK(is_range(s.positionRange, 40.0f, 60.0f, 3));
    CHECK(is_range(s.positionAngle, -45.0f, 45.0f, 2));
    CHECK(is_range(s.replayDelay, 0.1f, 0.2f, 3));
    CHECK(is_range(s.volume.time, 2.0f, 3.0f, 2));
    CHECK_EQ(s.volume.bias, 1);
    CHECK(s.volume.random);
    CHECK(near(s.doppler, 1.0f));
    CHECK_EQ(s.curves.size(), size_t(8));
    const ex::ScriptCurve* pan = curve(s, "pan3D");
    CHECK(pan != nullptr);
    if (pan) {
        CHECK(pan->param.envelope);
        CHECK_EQ(pan->param.env.input, std::string("timeofday"));
        CHECK_EQ(pan->param.env.inputType, 4);
    }
    const ex::ScriptCurve* va = curve(s, "volumeA");
    CHECK(va != nullptr);
    if (va) {
        CHECK_EQ(va->param.env.points.size(), size_t(3));
        CHECK(near(va->param.env.inputScale, 125.0f));
    }
    const ex::ScriptCurve* hp = curve(s, "highPass");
    CHECK(hp != nullptr);
    if (hp) CHECK(is_range(hp->param.time, 4.0f, 8.0f, 3));
}

CM_TEST(sound_fields, a_sound_without_attenuation_has_no_curves) {
    Script s(33);
    s.token(0, "name", "plain");
    const ex::SoundScriptView v = ex::read_sound_script(s.finish(), soundTemplate(33));
    CHECK(v.ok);
    if (v.sounds.size() != 1) { CHECK(false); return; }
    CHECK(v.sounds[0].curves.empty());
    CHECK_EQ(v.sounds[0].bone, uint64_t(0));
    CHECK(v.sounds[0].boneLabel.empty());
}

// ---------------------------------------------------------------- enum names --

// Proven: the label ArenaNet's tool shows for a sound whose shipped script (84846) holds
// that number. Everything else that has a name is marked as a guess.
CM_TEST(sound_fields, proven_enum_names_are_not_marked_as_guesses) {
    CHECK_EQ(ex::script_position_mode(0).text, std::string("World relative"));
    CHECK_FALSE(ex::script_position_mode(0).guess);
    CHECK_EQ(ex::script_channel_priority(2).text, std::string("Normal priority"));
    CHECK_FALSE(ex::script_channel_priority(2).guess);
    CHECK_EQ(ex::script_envelope_input(1).text, std::string("Target distance"));
    CHECK_FALSE(ex::script_envelope_input(1).guess);
    for (int t = 0; t < 3; ++t) CHECK_FALSE(ex::script_param_type(t).guess);
    CHECK_EQ(ex::script_param_type(1).text, std::string("Randomized"));
}

CM_TEST(sound_fields, guessed_enum_names_are_marked) {
    // Loop mode 0: the tool says "No Looping" of "fabric" and "Looping" of "sails", and
    // the shipped script stores 0 for both.
    CHECK(ex::script_loop_mode(0).guess);
    CHECK_EQ(ex::script_loop_mode(0).text, std::string("No looping"));
    CHECK_FALSE(ex::script_loop_mode(1).guess);   // proven by count
    CHECK(ex::script_loop_mode(1).named);
    CHECK_EQ(ex::script_loop_mode(1).text, std::string("Looping"));
    for (int v : {1, 2}) CHECK(ex::script_position_mode(v).guess);
    for (int v : {0, 1, 3, 4}) CHECK(ex::script_channel_priority(v).guess);
    for (int v : {3, 4}) CHECK(ex::script_envelope_input(v).guess && ex::script_envelope_input(v).named);
}

CM_TEST(sound_fields, a_value_with_no_name_reads_as_its_number) {
    const ex::ScriptEnum e = ex::script_envelope_input(2);
    CHECK_FALSE(e.named);
    CHECK(e.guess);
    CHECK_EQ(e.text, std::string("2"));
    CHECK_EQ(ex::script_loop_mode(7).text, std::string("7"));
    CHECK_FALSE(ex::script_loop_mode(7).named);
    // No bias value has a name.
    for (int b = 0; b < 5; ++b) CHECK_FALSE(ex::script_bias(b).named);
}

// ----------------------------------------------------------- shared scripts --

CM_TEST(sound_fields, a_shared_script_is_known_by_its_references_name) {
    for (const char* n : {"rootanims", "rootanim", "root", "catroot", "rootsanim", "trexroot"}) CHECK(ex::script_shared_name(n));
    for (const char* n : {"", "roo", "subcombat", "subskill", "subfootstep", "script", "fallback", "myrootsub"}) CHECK_FALSE(ex::script_shared_name(n));
    Script s(33);
    s.token(0, "name", "bark");
    s.refs({{"subskill", 700}, {"rootanims", 701}, {"root", 702}, {"catroot", 701}, {"rootanim", 0}});
    const ex::SoundScriptView v = ex::read_sound_script(s.finish(), soundTemplate(33));
    CHECK(v.ok);
    CHECK_EQ(v.references.size(), size_t(5));
    const std::vector<ex::ScriptReference> r = ex::script_shared_refs(v);
    CHECK_EQ(r.size(), size_t(2));   // each file once, none without a file
    if (r.size() != 2) return;
    CHECK_EQ(r[0].label, std::string("rootanims"));
    CHECK_EQ(r[0].fileId, 701u);
    CHECK_EQ(r[1].fileId, 702u);
    CHECK(ex::script_shared_refs(ex::read_sound_script(full_script(33), soundTemplate(33))).empty());
}

// --------------------------------------------------------------- damaged data --

// Cut anywhere, the script reads as far as it reaches or is refused; it never reads
// outside the bytes it was given and never throws out of the view's reader.
CM_TEST(sound_fields, a_script_cut_anywhere_reads_safely) {
    const std::vector<uint8_t> whole = full_script(33);
    const json tpl = soundTemplate(33);
    size_t read = 0;
    for (size_t n = 0; n < whole.size(); ++n) {
        // An exact-size copy, so the address sanitizer of a checked build sees an overrun.
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        const ex::SoundScriptView v = ex::read_sound_script(cut, tpl);
        if (v.ok) ++read;
        CHECK(v.sounds.size() <= 1);
        for (const ex::ScriptSound& s : v.sounds) {
            CHECK(s.files.size() <= 2);
            CHECK(s.curves.size() <= 8);
            for (const ex::ScriptCurve& c : s.curves) CHECK(c.param.env.points.size() <= 3);
        }
    }
    CHECK(read > 0);   // some cuts still read: the fields past the cut stay at their defaults
}

// Every pointer of the file set to a wild value in turn: nothing is followed out of the chunk.
CM_TEST(sound_fields, wild_pointers_are_not_followed) {
    const std::vector<uint8_t> whole = full_script(33);
    const json tpl = soundTemplate(33);
    for (const uint32_t wild : {0x7FFFFFF0u, 0x80000000u, 0xFFFFFFFFu, 0x00FFFFFFu}) {
        for (size_t at = 28; at + 4 <= whole.size(); at += 4) {
            std::vector<uint8_t> bad = whole;
            std::memcpy(&bad[at], &wild, 4);
            const ex::SoundScriptView v = ex::read_sound_script(bad, tpl);
            CHECK(v.sounds.size() <= 1);
            for (const ex::ScriptSound& s : v.sounds)
                for (const ex::ScriptCurve& c : s.curves) CHECK(c.param.env.points.size() <= whole.size());
        }
    }
}

// A count of four billion points is not allocated: the array must lie inside the chunk.
CM_TEST(sound_fields, a_huge_count_allocates_nothing) {
    Script s(33);
    s.token(0, "name", "big");
    const size_t a = s.attenuation(0);
    s.envelope_at(s.curve(a, "volumeA"), 1, nullptr, 10.0f, {{0.0f, 1.0f}, {1.0f, 0.0f}});
    std::vector<uint8_t> file = s.finish();
    const json tpl = soundTemplate(33);
    // Find the envelope's point count (2, then a pointer) and blow it up.
    const cm::SoundScript ok = parse(file, 33);
    CHECK_EQ(ok.sounds.at(0).attenuationData.curve[cm::kCurveVolumeA].envelope.points.size(), size_t(2));
    int patched = 0;
    for (size_t at = 28; at + 8 <= file.size(); ++at) {
        uint32_t count = 0, rel = 0;
        std::memcpy(&count, &file[at], 4);
        std::memcpy(&rel, &file[at + 4], 4);
        if (count != 2 || rel == 0 || rel > 64) continue;
        std::vector<uint8_t> bad = file;
        const uint32_t huge = 0xFFFFFFFFu;
        std::memcpy(&bad[at], &huge, 4);
        const cm::SoundScript r = parse(bad, 33);
        for (const cm::MetaSound& m : r.sounds) CHECK(m.attenuationData.curve[cm::kCurveVolumeA].envelope.points.empty());
        ++patched;
    }
    CHECK(patched > 0);
    // The same for the sound list itself.
    {
        Script t(33);
        std::vector<uint8_t> bad = t.finish();
        const size_t field = 28 + t.root + t.L.off(t.rootT, "metaSound");
        const uint32_t huge = 0x40000000u;
        std::memcpy(&bad[field], &huge, 4);
        CHECK(parse(bad, 33).sounds.empty());
    }
}

// Many sounds that all point at one envelope: each copy is paid from the script budget,
// so the points are not copied without limit.
CM_TEST(sound_fields, shared_curves_are_held_to_the_script_budget) {
    const uint32_t count = 3000;
    Script s(33, count);
    const size_t a = s.attenuation(0);
    std::vector<std::pair<float, float>> pts(400, {0.5f, 0.5f});
    for (const char* c : {"lowPass", "highPass", "pan3D", "reverb", "spread3D", "volumeA", "volumeB", "lfe"})
        s.envelope_at(s.curve(a, c), 1, nullptr, 10.0f, pts);
    const size_t field = s.L.off(s.soundT, "attenuation");
    for (uint32_t i = 1; i < count; ++i) s.p.ptr(s.sound(i) + field, a);
    const std::vector<uint8_t> file = s.finish();
    const auto tpl = soundTemplate(33);   // the reader keeps a reference to it
    cm::Extractor exr(file, tpl);
    const cm::SoundScript r = exr.parseSoundScript();
    CHECK(r.sounds.size() == count);
    size_t copied = 0;
    for (const cm::MetaSound& m : r.sounds)
        for (int c = 0; c < cm::kSoundCurveCount; ++c) copied += m.attenuationData.curve[c].envelope.points.size();
    // 3000 sounds x 8 curves x 400 points would be 9.6 million points (77 MB).
    CHECK(exr.scriptBudgetHit());
    CHECK(copied * 8 <= 4 * file.size() + 65536);
}
