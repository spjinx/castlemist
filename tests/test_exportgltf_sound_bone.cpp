/// @file
/// @brief Tests for sounds on bones in the model sounds sidecar (2026-12-22): the
///        offset-bone word matched against the skeleton's `bone:` and `actionpoint:`
///        names, the fallback for a word that matches nothing, what a sound without a
///        bone is written as, and the data carried under `more`.

#include "test_framework.h"

#include "sound_code_fixture.h"
#include "sound_fields_fixture.h"

#include "castlemist/exportgltf/sound_export.h"

#include <filesystem>
#include <fstream>

using castlemist::exportgltf::sound_bone_joint;
using castlemist::exportgltf::sound_footsteps_json;
using castlemist::exportgltf::sound_sidecar_json;
namespace cm = castlemist::model;
using cm::json;

namespace {

/// A rig with the names a GW2 skeleton carries: the Maya export tags and all.
ModelPreview rig() {
    ModelPreview m;
    for (const char* n : {"ArenaExport", "bone:root", "bone:COG", "bone:Spine03", "bone:Neck02", "actionpoint:Mouth",
                          "bone:Saddle", "actionpoint:RightHand", "Rig1:bone:Chin", "bone:Wing01", "bone:Wing02"}) {
        ModelJoint j;
        j.name = n;
        m.joints.push_back(j);
    }
    return m;
}

cm::MetaSound sound(const char* name, const char* bone) {
    cm::MetaSound s;
    s.name = cm::tokenizeBoneName(name);
    s.category = cm::tokenizeBoneName("voicegut");
    s.files = {{53604, 1.0f, 1.0f, 0, 0}};
    if (bone) s.offsetBone = cm::tokenizeBoneName(bone);
    return s;
}

std::string joint_name(const ModelPreview& m, const char* word) {
    const int j = sound_bone_joint(m, cm::tokenizeBoneName(word));
    return j < 0 ? std::string("(none)") : m.joints[static_cast<size_t>(j)].name;
}

} // namespace

// The script stores the word in lower case with no prefix; the skeleton says
// "actionpoint:Mouth". The engine keys both on the leaf name's token.
CM_TEST(sound_bone, the_bone_word_matches_bone_and_actionpoint_names) {
    const ModelPreview m = rig();
    CHECK_EQ(joint_name(m, "mouth"), std::string("actionpoint:Mouth"));
    CHECK_EQ(joint_name(m, "saddle"), std::string("bone:Saddle"));
    CHECK_EQ(joint_name(m, "cog"), std::string("bone:COG"));
    CHECK_EQ(joint_name(m, "righthand"), std::string("actionpoint:RightHand"));
    CHECK_EQ(joint_name(m, "chin"), std::string("Rig1:bone:Chin"));       // a merged rig's prefix
    CHECK_EQ(joint_name(m, "arenaexport"), std::string("ArenaExport"));   // 271 real sounds name it
}

// The two digits at the end of a name are part of it: spine03 is not spine, wing01 is not wing02.
CM_TEST(sound_bone, the_digits_of_a_bone_name_count) {
    const ModelPreview m = rig();
    CHECK_EQ(joint_name(m, "spine03"), std::string("bone:Spine03"));
    CHECK_EQ(joint_name(m, "neck02"), std::string("bone:Neck02"));
    CHECK_EQ(joint_name(m, "wing02"), std::string("bone:Wing02"));
    CHECK_EQ(joint_name(m, "wing01"), std::string("bone:Wing01"));
    CHECK_EQ(joint_name(m, "spine"), std::string("(none)"));
}

CM_TEST(sound_bone, a_bone_wins_over_an_action_point_of_the_same_name) {
    ModelPreview m;
    for (const char* n : {"actionpoint:Head", "bone:Head"}) {
        ModelJoint j;
        j.name = n;
        m.joints.push_back(j);
    }
    CHECK_EQ(joint_name(m, "head"), std::string("bone:Head"));
}

CM_TEST(sound_bone, no_word_no_rig_or_no_such_joint_gives_none) {
    const ModelPreview m = rig();
    CHECK_EQ(sound_bone_joint(m, 0), -1);
    CHECK_EQ(sound_bone_joint(m, cm::tokenizeBoneName("ropes")), -1);
    CHECK_EQ(sound_bone_joint(ModelPreview{}, cm::tokenizeBoneName("mouth")), -1);
    ModelPreview unnamed;
    unnamed.joints.resize(3);   // joints without names never match, not even a zero token
    CHECK_EQ(sound_bone_joint(unnamed, cm::tokenizeBoneName("mouth")), -1);
}

CM_TEST(sound_bone, the_sidecar_names_the_joint_a_sound_sits_on) {
    const ModelPreview m = rig();
    cm::SoundScript s;
    s.present = true;
    s.sounds = {sound("voxidle", "mouth"), sound("creak", "saddle")};
    std::vector<std::string> warnings;
    const json j = sound_sidecar_json(m, s, 2140829, {}, &warnings);
    CHECK(warnings.empty());
    CHECK(j["sounds"][0]["boneWord"] == "mouth");
    CHECK(j["sounds"][0]["bone"] == "actionpoint:Mouth");
    CHECK(j["sounds"][1]["bone"] == "bone:Saddle");
}

// A word that matches nothing: the sound stays where every sound was before (no joint),
// and the export says so once per sound.
CM_TEST(sound_bone, a_word_that_matches_nothing_falls_back_and_is_reported) {
    const ModelPreview m = rig();
    cm::SoundScript s;
    s.present = true;
    s.sounds = {sound("fabric", "ropes"), sound("voxidle", "mouth")};
    std::vector<std::string> warnings;
    const json j = sound_sidecar_json(m, s, 84846, {}, &warnings);
    CHECK(j["sounds"][0]["boneWord"] == "ropes");
    CHECK(j["sounds"][0]["bone"].is_null());
    CHECK(j["sounds"][1]["bone"] == "actionpoint:Mouth");
    CHECK_EQ(warnings.size(), size_t(1));
    if (warnings.size() == 1) {
        CHECK(warnings[0].find("fabric") != std::string::npos);
        CHECK(warnings[0].find("ropes") != std::string::npos);
    }
    // Without a place for warnings the fallback is the same.
    CHECK(sound_sidecar_json(m, s, 84846, {})["sounds"][0]["bone"].is_null());
}

// A sound with no offset bone: no bone keys, and every key written before 2026-12-22
// with the value it had.
CM_TEST(sound_bone, a_sound_without_a_bone_keeps_what_was_written) {
    const ModelPreview m = rig();
    cm::SoundScript s;
    s.present = true;
    cm::MetaSound snd = sound("creak", nullptr);
    snd.loopMode = 1;
    snd.loopCount = 2;
    snd.fadeIn = 0.1f;
    snd.fadeOut = 0.5f;
    snd.volume.type = 1;
    snd.volume.randomMin = 0.4f;
    snd.volume.randomMax = 0.7f;
    s.sounds = {snd};
    std::vector<std::string> warnings;
    const json j = sound_sidecar_json(m, s, 57185, {{53604, "sounds/53604.mp3"}}, &warnings);
    const json& so = j["sounds"][0];
    CHECK(warnings.empty());
    CHECK_FALSE(so.contains("bone"));
    CHECK_FALSE(so.contains("boneWord"));
    const json before = {{"id", std::to_string(snd.name)}, {"name", "creak"}, {"category", "voicegut"},
                         {"files", json::array({{{"fileId", 53604}, {"path", "sounds/53604.mp3"}, {"weight", 1.0f}, {"volume", 1.0f}, {"language", "0"}}})},
                         {"volume", {{"value", 0.0f}, {"type", 1}, {"random", {0.4f, 0.7f}}, {"envelope", nullptr}}},
                         {"pitch", {{"value", 0.0f}, {"type", 0}, {"random", nullptr}, {"envelope", nullptr}}},
                         {"rolloff", nullptr}, {"fadeIn", 0.1f}, {"fadeOut", 0.5f},
                         {"playLength", {0.0f, 0.0f}}, {"replayDelay", {0.0f, 0.0f}}, {"initialDelay", {0.0f, 0.0f}},
                         {"loopMode", 1}, {"loopCount", 2}, {"playbackMode", 0}, {"fileIterateMode", 0}, {"flags", 0}};
    json now = so;
    now.erase("more");
    CHECK(now == before);
    CHECK(so.contains("more"));
}

CM_TEST(sound_bone, the_sidecar_carries_fades_ranges_and_curves) {
    const std::vector<uint8_t> file = sound_fixture::full_script(33);
    const cm::SoundScript s = cm::Extractor(file, sound_fixture::soundTemplate(33)).parseSoundScript();
    CHECK_EQ(s.sounds.size(), size_t(1));
    const json j = sound_sidecar_json(rig(), s, 1, {});
    const json& so = j["sounds"][0];
    CHECK(so["bone"] == "actionpoint:Mouth");
    CHECK_EQ(so["loopMode"].get<int>(), 1);
    CHECK_EQ(so["loopCount"].get<int>(), 4);
    const json& more = so["more"];
    CHECK_EQ(more["channel"]["priority"].get<int>(), 3);
    CHECK_EQ(more["channel"]["max"].get<int>(), 2);
    CHECK_EQ(more["channel"]["fadeIn"].get<float>(), 0.25f);
    CHECK_EQ(more["channel"]["fadeOut"].get<float>(), 0.75f);
    CHECK(more["startOffset"] == json({0.5f, 2.0f, 4}));
    CHECK(more["position"]["mode"] == 2);
    CHECK(more["position"]["offset"] == json({1.0f, 2.0f, 3.0f}));
    CHECK(more["position"]["range"] == json({40.0f, 60.0f, 3}));
    CHECK(more["position"]["angle"] == json({-45.0f, 45.0f, 2}));
    CHECK(more["repeat"]["time"] == json({6.0f, 10.0f, 4}));
    CHECK(more["bias"]["replayDelay"] == 3);
    CHECK(more["volume"]["randomTime"] == json({2.0f, 3.0f, 2}));
    CHECK(more["volume"]["randomBias"] == 1);
    const json& c = more["curves"];
    CHECK_EQ(c["doppler"].get<float>(), 1.0f);
    for (const char* k : {"lowPass", "highPass", "pan3D", "reverb", "spread3D", "volumeA", "volumeB", "lfe"}) CHECK(c.contains(k));
    CHECK(c["pan3D"]["envelope"]["inputParameter"] == "timeofday");
    CHECK(c["volumeA"]["envelope"]["inputParameter"].is_null());
    CHECK_EQ(c["volumeA"]["envelope"]["points"].size(), size_t(3));
    CHECK_EQ(c["highPass"]["randomTime"][2].get<int>(), 3);
    // The old falloff key is the same curve.
    CHECK_EQ(so["rolloff"]["points"].size(), size_t(3));
}

// An older file has fewer curves: only those its version stores are written.
CM_TEST(sound_bone, an_old_version_writes_only_the_curves_it_has) {
    const std::vector<uint8_t> file = sound_fixture::full_script(6);
    const cm::SoundScript s = cm::Extractor(file, sound_fixture::soundTemplate(6)).parseSoundScript();
    const json j = sound_sidecar_json(rig(), s, 1, {});
    const json& so = j["sounds"][0];
    CHECK_FALSE(so.contains("bone"));   // version 6 has no offset bone
    const json& c = so["more"]["curves"];
    CHECK_FALSE(c.contains("doppler"));
    CHECK_FALSE(c.contains("volumeB"));
    CHECK_FALSE(c.contains("highPass"));
    CHECK(c.contains("volumeA"));
    CHECK(c["pan3D"]["envelope"]["legacy"] == true);
}

// write_model_sounds passes the fallback on to the export's warnings.
CM_TEST(sound_bone, the_export_reports_a_bone_the_model_lacks) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(CM_TEST_SCRATCH_DIR) / "sound_bone";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    ModelPreview m;   // no joints: an external skeleton, or none
    m.soundScript = 77;
    const std::vector<uint8_t> file = sound_fixture::full_script(33);
    std::vector<std::string> warnings;
    const std::string name = castlemist::exportgltf::write_model_sounds(
        m, [&](uint32_t id) { return id == 77 ? file : std::vector<uint8_t>(); }, sound_fixture::soundTemplate(33), dir.string(),
        "77", warnings);
    CHECK_EQ(name, std::string("77_sounds.json"));
    bool said = false;
    for (const std::string& w : warnings) said = said || (w.find("mouth") != std::string::npos && w.find("bark") != std::string::npos);
    CHECK(said);
    std::ifstream in(dir / name);
    json doc;
    in >> doc;
    CHECK(doc["sounds"][0]["boneWord"] == "mouth");
    CHECK(doc["sounds"][0]["bone"].is_null());
    fs::remove_all(dir, ec);
}

// A model whose own script is empty gets the sounds of the scripts it shares, down the chain.
CM_TEST(sound_bone, the_export_carries_the_shared_scripts_apart) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(CM_TEST_SCRATCH_DIR) / "sound_shared";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const auto script = [](const char* name, const std::vector<std::pair<const char*, uint32_t>>& refs) {
        sound_fixture::Script s(33, name ? 1u : 0u);
        if (name) s.token(0, "name", name);
        if (!refs.empty()) s.refs(refs);
        return s.finish();
    };
    std::map<uint32_t, std::vector<uint8_t>> files;
    files[77] = script(nullptr, {{"catroot", 78}, {"subskill", 80}});
    files[78] = script("bark", {{"rootanims", 79}});
    files[79] = script("growl", {{"catroot", 78}, {"root", 77}});   // back up the chain
    files[80] = script("slash", {});
    ModelPreview m;
    m.soundScript = 77;
    std::vector<std::string> warnings;
    const std::string name = castlemist::exportgltf::write_model_sounds(
        m, [&](uint32_t id) { return files.count(id) ? files[id] : std::vector<uint8_t>(); }, sound_fixture::soundTemplate(33),
        dir.string(), "77", warnings);
    CHECK_EQ(name, std::string("77_sounds.json"));
    std::ifstream in(dir / "77_sounds.json");
    json doc;
    if (in) in >> doc;
    in.close();
    CHECK(doc["sounds"].empty());   // a library's loops are not the model's own
    CHECK_EQ(doc["shared"].size(), size_t(2));
    if (doc["shared"].size() == 2) {
        CHECK(doc["shared"][0]["name"] == "catroot");
        CHECK(doc["shared"][0]["script"] == 78);
        CHECK(doc["shared"][0]["sounds"][0]["name"] == "bark");
        CHECK(doc["shared"][1]["script"] == 79);
        CHECK(doc["shared"][1]["sounds"][0]["name"] == "growl");
    }
    fs::remove_all(dir, ec);
}

// A marker whose cue is a handler carries the sounds that handler starts, for someone else's
// character on dirt; a marker that names a sound stays as it was.
CM_TEST(sound_bone, the_export_says_what_a_handler_starts) {
    using namespace sound_code_fixture;
    Code who;
    who.word("chartype").call(GetScriptProperty).word("localplayer").equal();
    const size_t other = who.jump_if_not();
    who.play("lbark");
    const size_t done = who.jump();
    who.to_here(other);
    who.num(0.5f).word("nbark").call(SetCue);
    who.to_here(done);
    who.end();
    ex::SoundScriptView v = script({"lbark", "nbark"}, {{"hbark", who}}, {}, {{"root", 9}});
    const ex::SoundScriptView shared = script({"growl"}, {});
    ex::ScriptTrigger t;
    for (const char* cue : {"hbark", "lbark", "growl", "nowhere"}) {
        ex::ScriptMarker m;
        m.cue = tok(cue);
        m.time = 1.0f;
        if (std::string(cue) == "hbark") m.handler = 0;
        if (std::string(cue) == "lbark") m.sound = 0;
        t.markers.push_back(m);
    }
    v.triggers.push_back(t);
    json doc = {{"triggers", {{{"markers", {{{"time", 1.0}}, {{"time", 1.0}}, {{"time", 1.0}}, {{"time", 1.0}}}}}}}};
    castlemist::exportgltf::add_sound_plays(doc, v, ex::sound_run_set(v, {{9, &shared}}));
    const json& m = doc["triggers"][0]["markers"];
    CHECK(m[0]["plays"].size() == 1);
    if (m[0]["plays"].size() == 1) {
        CHECK(m[0]["plays"][0]["name"] == "nbark");
        CHECK(m[0]["plays"][0]["time"] == 1.5);
        CHECK_FALSE(m[0]["plays"][0].contains("script"));
    }
    CHECK_FALSE(m[1].contains("plays"));
    CHECK(m[2]["plays"].size() == 1 && m[2]["plays"][0]["script"] == 9);
    CHECK_FALSE(m[3].contains("plays"));
}

// ------------------------------------------------------ footsteps --

CM_TEST(sound_bone, a_script_with_steps_writes_them_by_ground) {
    cm::SoundScript script;
    for (const char* n : {"voxroar", "lfootlgsnd", "nfootlgsnd", "lfootlgcrm", "nfootlgcrm"}) script.sounds.push_back(sound(n, nullptr));
    // One handler with the line "terrain sand01 picks the ground snd".
    std::vector<uint8_t> code = {0x01, 0x01, 0x04, 0x02};
    auto word = [&](const char* w) {
        const uint64_t t = cm::tokenizeBoneName(w);
        for (int i = 0; i < 8; ++i) code.push_back(static_cast<uint8_t>(t >> (8 * i)));
    };
    word("sand01");
    for (int b : {0x0b, 0x0f, 0x20, 0x00, 0x04, 0x02}) code.push_back(static_cast<uint8_t>(b));
    word("snd");
    for (int b : {0x02, 0x01, 0x05}) code.push_back(static_cast<uint8_t>(b));
    const json f = sound_footsteps_json(script, {code});
    CHECK(f.is_object());
    if (!f.is_object()) return;
    CHECK_EQ(f["grounds"].size(), size_t(2));
    CHECK_EQ(f["grounds"][0]["word"].get<std::string>(), std::string("snd"));
    CHECK_EQ(f["grounds"][0]["name"].get<std::string>(), std::string("Sand"));
    CHECK(f["grounds"][1]["name"].is_null());   // "crm": no sure name
    CHECK_EQ(f["steps"].size(), size_t(4));
    const json& st = f["steps"][1];
    CHECK_EQ(st["name"].get<std::string>(), std::string("nfootlgsnd"));
    CHECK_EQ(st["sound"].get<std::string>(), std::to_string(cm::tokenizeBoneName("nfootlgsnd")));
    CHECK_EQ(st["ground"].get<std::string>(), std::string("snd"));
    CHECK_EQ(st["size"].get<std::string>(), std::string("lg"));
    CHECK_EQ(st["part"].get<std::string>(), std::string());
    CHECK_EQ(st["who"].get<std::string>(), std::string("others"));
    CHECK_EQ(f["terrain"].size(), size_t(1));
    CHECK_EQ(f["terrain"][0]["terrain"].get<std::string>(), std::string("sand01"));
    CHECK_EQ(f["terrain"][0]["ground"].get<std::string>(), std::string("snd"));
}

CM_TEST(sound_bone, a_script_without_steps_writes_no_footsteps) {
    cm::SoundScript script;
    script.sounds = {sound("bark", "mouth"), sound("growl", nullptr)};
    CHECK(sound_footsteps_json(script, {}).is_null());
    CHECK(sound_footsteps_json(cm::SoundScript{}, {}).is_null());
}
