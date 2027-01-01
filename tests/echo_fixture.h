/// @file
/// @brief A hand-built audio settings script with an echo part, over the template of
///        audio_view_fixture.h with the real field names added. Nothing is copied from game data.
#pragma once

#include "audio_view_fixture.h"

#include "castlemist/extract/echo_settings.h"

#include <vector>

namespace echo_fixture {

using namespace audio_fixture;

inline json floats(std::initializer_list<const char*> names) {
    json a = json::array();
    for (const char* n : names) a.push_back(field(n, "float"));
    return a;
}

inline json echoTemplate() {
    json t = scriptTemplate();
    auto& T = t["types"];
    T["ScriptFileDataV33"]["fields"].push_back(field("reverbOverride", "qword"));   // at 60
    auto& S = T["AudioSettingsDataV31"]["fields"];                                  // from 20 on
    S.push_back(field("echoLevel", "float"));
    S.push_back(field("reverbLevel", "float"));
    S.push_back(field("defaultSnapshot", "qword"));
    S.push_back(arrayOf("reverb", "array_ptr", "ReverbDataV31"));                   // 36
    S.push_back(arrayOf("material", "array_ptr", "MaterialDataV31"));               // 44
    S.push_back(arrayOf("buss", "array_ptr", "BussDataV31"));                       // 52
    S.push_back(arrayOf("category", "array_ptr", "CategoryDataV31"));               // 60
    S.push_back(arrayOf("snapshot", "array_ptr", "SnapshotDataV31"));               // 68 .. 76
    json r = json::array({field("name", "qword"), field("flags", "dword")});
    for (const auto& f : floats({"room", "roomHF", "roomLF", "decayTime", "decayHFRatio", "reflections", "reflectionsDelay", "reverb",
                                 "reverbDelay", "referenceHF", "referenceLF", "diffusion", "density", "echoDelay", "echoDecayRatio",
                                 "echoWetMix", "echoDryMix"}))
        r.push_back(f);
    T["ReverbDataV31"]["fields"] = r;                                               // 12 + 17 * 4 = 80
    json m = json::array({field("name", "qword"), field("flags", "dword")});
    for (const auto& f : floats({"absorptionLF", "absorptionMF", "absorptionHF", "occlusion"})) m.push_back(f);
    T["MaterialDataV31"]["fields"] = m;                                             // 28
    json b = json::array({field("name", "qword"), field("output", "qword"), field("flags", "dword")});
    for (const auto& f : floats({"normalizeFadeTime", "normalizeThreshold", "normalizeMaxAmp", "compressorThreshold", "compressorAttack",
                                 "compressorRelease", "compressorGainMakeup"}))
        b.push_back(f);
    T["BussDataV31"]["fields"] = b;                                                 // 48
    T["CategoryDataV31"]["fields"] = json::array({field("name", "qword"), ptrTo("attenuation", "AttenuationDataV31")});   // 12
    T["AttenuationDataV31"]["fields"] = json::array({embed("reverb", "DynamicParamDataV31"), embed("volumeA", "DynamicParamDataV31")});   // 26
    T["SnapshotDataV31"]["fields"] = json::array({field("name", "qword"), arrayOf("category", "array_ptr", "CategoryDynamicDataV31"),
                                                  field("blendInTime", "float"), field("blendOutTime", "float"), field("priority", "byte")});   // 25
    T["CategoryDynamicDataV31"]["fields"] = json::array({field("name", "qword"), field("reverbDirect", "float"), field("reverbRoom", "float"),
                                                         field("volume", "float"), field("lowPass", "float"), field("highPass", "float"),
                                                         field("flags", "dword")});   // 32
    return t;
}

/// The settings script the tests use (file extract::kAudioSettingsFile stands for it).
///   echoes      cavea (rings 2.5 s), citya (1 s)
///   grounds     stn (0.15 / 0.1 / 0.05), drt (0.25 / 0.35 / 0.45)
///   groups      combat -> master, master
///   categories  amb: 0.5 .. 1 over 10 .. 30 m, -600 mB;  music: none, -10000 mB
/// @p override: the script itself turns this echo on.
inline std::vector<uint8_t> settings_script(const char* override_name = nullptr) {
    using audio_fixture::detail::value_param;
    Payload p;
    const size_t root = p.alloc(68);
    if (override_name) p.u64(root + 60, tok(override_name));
    const size_t s = p.alloc(76);
    p.ptr(root + 8, s);
    p.f32(s + 20, 1.0f);
    p.u64(s + 28, tok("default"));

    const size_t rooms = p.alloc(80 * 2);
    p.arr(s + 36, 2, rooms);
    const float cave[17] = {0, -500, -500, 2.5f, 0.5f, 0, 0.1f, -100, 0.1f, 4000, 100, 100, 100, 0.25f, 0.2f, 0.3f, 1};
    const float city[17] = {-500, -100, 0, 1, 0.83f, -200, 0.03f, 200, 0.011f, 5000, 250, 100, 100, 0.12f, 0.1f, 0.4f, 1};
    p.u64(rooms, tok("cavea"));
    p.u64(rooms + 80, tok("citya"));
    for (size_t k = 0; k < 17; ++k) {
        p.f32(rooms + 12 + k * 4, cave[k]);
        p.f32(rooms + 92 + k * 4, city[k]);
    }

    const size_t grounds = p.alloc(28 * 2);
    p.arr(s + 44, 2, grounds);
    const float stone[4] = {0.15f, 0.1f, 0.05f, 0.8f}, dirt[4] = {0.25f, 0.35f, 0.45f, 0.7f};
    p.u64(grounds, tok("stn"));
    p.u64(grounds + 28, tok("drt"));
    for (size_t k = 0; k < 4; ++k) {
        p.f32(grounds + 12 + k * 4, stone[k]);
        p.f32(grounds + 40 + k * 4, dirt[k]);
    }

    const size_t groups = p.alloc(48 * 2);
    p.arr(s + 52, 2, groups);
    p.u64(groups, tok("combat"));
    p.u64(groups + 8, tok("master"));
    p.f32(groups + 32, -15.5f);
    p.u64(groups + 48, tok("master"));

    const size_t kinds = p.alloc(12 * 2);
    p.arr(s + 60, 2, kinds);
    p.u64(kinds, tok("amb"));
    p.u64(kinds + 12, tok("music"));
    const size_t att = p.alloc(26);
    p.ptr(kinds + 8, att);
    const size_t env = p.alloc(25);
    p.f32(env, 10.0f);          // inputOffset
    p.f32(env + 4, 20.0f);      // inputScale
    p.f32(env + 13, 1.0f);      // outputScale
    const size_t pts = p.alloc(16);
    p.f32(pts + 4, 0.5f);
    p.f32(pts + 8, 1.0f);
    p.f32(pts + 12, 1.0f);
    p.arr(env + 17, 2, pts);
    p.ptr(att, env);
    p.u8(att + 12, 2);

    // Three mixes. For the echo only the one the settings name counts.
    //   boss      music at 0.5
    //   default   music 0.5, amb 0.7
    //   underwtr  amb 0.35 and dull (0.6); its music is stored as 1 and not set
    const size_t shots = p.alloc(25 * 3);
    p.arr(s + 68, 3, shots);
    const char* const names[3] = {"boss", "default", "underwtr"};
    const float in[3] = {3, 2, 1.5f}, out[3] = {3, 2, 1.25f}, music[3] = {0.5f, 0.5f, 1}, amb[3] = {1, 0.7f, 0.35f};
    for (size_t i = 0; i < 3; ++i) {
        const size_t at = shots + i * 25, c = p.alloc(32 * 2);
        p.u64(at, tok(names[i]));
        p.arr(at + 8, 2, c);
        p.f32(at + 16, in[i]);
        p.f32(at + 20, out[i]);
        p.u8(at + 24, static_cast<uint8_t>(i == 1 ? 0 : 2 + i));
        p.u64(c, tok("music"));
        p.f32(c + 12, i == 1 ? -10000.0f : -1000.0f);
        p.f32(c + 16, music[i]);
        p.u8(c + 28, i == 0 ? 1 : 0);
        p.u64(c + 32, tok("amb"));
        p.f32(c + 44, i == 1 ? -600.0f : 0.0f);
        p.f32(c + 48, amb[i]);
        p.f32(c + 52, i == 2 ? 0.6f : 0.0f);
        p.u8(c + 60, i == 2 ? 1 : 0);
    }
    return make_packfile("AMSP", {{"AMSP", 33, p.b}});
}

inline castlemist::extract::EchoSettings settings() {
    return castlemist::extract::read_echo_settings(settings_script(), echoTemplate());
}

} // namespace echo_fixture
