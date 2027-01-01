/// @file
/// @brief The research export (G2-T10) on the synthetic character
///        (tests/research_synthetic.h), no dat needed:
///        - the default writer is byte-identical to the one before G2-T10
///          (golden hashes recorded from assemble.cpp at 135d054's write_glb);
///        - research mode writes the same .glb (for the same input model) plus a
///          version-2 sidecar bound to it by SHA-256: joints, clips and maps by
///          the glTF index the writer gave them, stance and loop from the
///          animator's clip uses, a privacy projection of the manifest and the
///          command line, and the combined policy's intentional differences.

#include "test_framework.h"

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/research.h"

#include "research_synthetic.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <nlohmann/json.hpp>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace castlemist::ripper;
namespace fs = std::filesystem;
namespace tr = castlemist::test_research;
using nlohmann::json;

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), {});
}

uint64_t fnv1a(const std::string& b) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : b) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

fs::path scratch(const char* name) {
    const fs::path d = fs::temp_directory_path() / "cm_test_research" / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}

// The .glb the default (non-research) writer makes, as bytes.
std::string default_glb(const fs::path& dir, const char* file, bool animations, bool metres) {
    AssemblyOptions o;
    o.animations = animations;
    o.metres = metres;
    std::string err;
    const fs::path p = dir / file;
    CHECK(write_character_glb(tr::research_model(), p.string(), o, &err));
    return slurp(p);
}

// The JSON chunk of a .glb.
json glb_json(const std::string& b) {
    auto u32 = [&](size_t at) {
        return uint32_t(uint8_t(b[at])) | uint32_t(uint8_t(b[at + 1])) << 8 | uint32_t(uint8_t(b[at + 2])) << 16 |
               uint32_t(uint8_t(b[at + 3])) << 24;
    };
    return json::parse(b.substr(20, u32(12)));
}

std::string text_of(const json& j) { return j.dump(); }

}  // namespace

// The clips' first and last time stand in the file since 0.7, so the .glb files with clips were recorded again.
// Recorded at 135d054 (before G2-T10) by compiling src/ripper/assemble.cpp into a scratch program
// and calling its write_glb on tr::research_model() with these options; deterministic over two runs.
// A change here means the default character .glb changed: re-record only on purpose.
CM_TEST(research, default_glb_is_byte_identical_to_before) {
    const fs::path d = scratch("golden");
    const std::string plain = default_glb(d, "static.glb", false, false);
    CHECK_EQ(plain.size(), size_t{8964});
    CHECK_EQ(fnv1a(plain), uint64_t{0x6a1cfcdc535425f9ull});
    const std::string anim = default_glb(d, "anim.glb", true, false);
    CHECK_EQ(anim.size(), size_t{28088});
    CHECK_EQ(fnv1a(anim), uint64_t{0xa8d6e24df6f65541ull});
    const std::string metres = default_glb(d, "anim_metres.glb", true, true);
    CHECK_EQ(metres.size(), size_t{28120});
    CHECK_EQ(fnv1a(metres), uint64_t{0x1974abd316c8d1c0ull});
}

// The edge-case character (duplicate and empty joint names, duplicate clip names, a clip that
// animates no joint, extra maps without a glTF slot) through the same default writer. Recorded at
// 09986b7, before the R3 fixes touched exportgltf, so the shared clip predicate and the export
// result plumbing provably leave the default bytes alone.
CM_TEST(research, default_glb_of_the_edge_model_is_byte_identical_to_before) {
    const fs::path d = scratch("golden_edge");
    AssemblyOptions o;
    o.animations = true;
    std::string err;
    const fs::path p = d / "edge.glb";
    CHECK(write_character_glb(tr::research_model_edge(), p.string(), o, &err));
    const std::string bytes = slurp(p);
    CHECK_EQ(bytes.size(), size_t{47952});
    CHECK_EQ(fnv1a(bytes), uint64_t{0x009daf38fc49c1c7ull});
}

CM_TEST(research, sha256_known_answers) {
    auto h = [](const std::string& s) { return sha256_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
    CHECK_EQ(h(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(h("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(h("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    CHECK_EQ(h(std::string(1000000, 'a')), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

// Same input model: the research .glb is the default .glb, byte for byte; the sidecar names it by SHA-256.
CM_TEST(research, research_glb_equals_the_default_glb_and_the_sidecar_is_bound_to_it) {
    const fs::path d = scratch("research");
    AssemblyOptions o;
    o.animations = true;
    o.research = true;
    std::string err;
    const fs::path glb = d / "char.glb";
    for (int pass = 0; pass < 2; ++pass) {  // the second pass replaces both files in place
        CHECK(write_research_export(tr::research_model(), glb.string(), o, json{{"race", "Human"}}, &err));
        const std::string bytes = slurp(glb);
        CHECK_EQ(fnv1a(bytes), uint64_t{0xa8d6e24df6f65541ull});
        CHECK_EQ(research_sidecar_path(glb.string()), (d / "char.research.json").string());
        const json s = json::parse(slurp(d / "char.research.json"));
        CHECK_EQ(s["version"].get<int>(), kResearchSidecarVersion);
        CHECK_EQ(s["glb"]["sha256"].get<std::string>(),
                 sha256_hex(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
        CHECK_EQ(s["glb"]["bytes"].get<size_t>(), bytes.size());
        CHECK_FALSE(s["glb"].contains("file"));
        size_t files = 0;  // the .glb and the sidecar: no staging file left behind
        for (const auto& e : fs::directory_iterator(d)) files += e.is_regular_file();
        CHECK_EQ(files, size_t{2});
    }
    // In memory, the same bytes the file gets.
    CharacterGlb g;
    CHECK(render_character_glb(tr::research_model_edge(), (d / "edge.glb").string(), o, g, &err));
    CHECK(write_character_glb(tr::research_model_edge(), (d / "edge.glb").string(), o, &err));
    CHECK(std::string(g.bytes.begin(), g.bytes.end()) == slurp(d / "edge.glb"));
}

// Every joint row carries its own glTF node; duplicate, sanitised-colliding and empty names included.
CM_TEST(research, sidecar_joints_by_gltf_node) {
    const fs::path d = scratch("joints");
    AssemblyOptions o;
    o.animations = true;
    o.research = true;
    const ModelPreview m = tr::research_model_edge();
    const fs::path glb = d / "edge.glb";
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(m, glb.string(), o, g, &err));
    const json doc = glb_json(std::string(g.bytes.begin(), g.bytes.end()));
    const json s = research_sidecar(m, o, g, glb.string(), json::object());
    CHECK_EQ(s["joints"].size(), tr::kEdgeJointCount);
    std::set<int> nodes;
    for (size_t i = 0; i < s["joints"].size(); ++i) {
        const json& j = s["joints"][i];
        CHECK_EQ(j["index"].get<size_t>(), i);
        const int node = j["gltfNode"].get<int>();
        nodes.insert(node);
        CHECK_EQ(node, doc["skins"][0]["joints"][i].get<int>());  // the skin's joint i
        if (!j["gltfNameWithheld"].get<bool>())
            CHECK_EQ(j["gltfName"].get<std::string>(), doc["nodes"][static_cast<size_t>(node)]["name"].get<std::string>());
    }
    CHECK_EQ(nodes.size(), tr::kEdgeJointCount);  // all distinct
    CHECK_EQ(s["joints"][7]["gltfName"].get<std::string>(), std::string("bone:Dup"));
    CHECK_EQ(s["joints"][8]["gltfName"].get<std::string>(), std::string("bone:Dup"));
    CHECK_EQ(s["joints"][9]["gltfName"].get<std::string>(), std::string("bone:Ctl"));  // \x01 dropped
    CHECK_EQ(s["joints"][9]["name"].get<std::string>(), std::string("bone:Ctl\x01", 9));
    CHECK_EQ(s["joints"][10]["gltfName"].get<std::string>(), std::string("bone:Ctl"));
    CHECK_EQ(s["joints"][11]["name"].get<std::string>(), std::string());
    // The writer names an unnamed joint "<file stem>_joint11"; without identity the sidecar withholds the stem.
    CHECK_EQ(doc["nodes"][s["joints"][11]["gltfNode"].get<size_t>()]["name"].get<std::string>(), std::string("edge_joint11"));
    CHECK_EQ(s["joints"][11]["gltfName"].get<std::string>(), std::string("joint_11"));
    CHECK(s["joints"][11]["gltfNameWithheld"].get<bool>());
    CHECK_FALSE(s["joints"][10]["gltfNameWithheld"].get<bool>());
    AssemblyOptions who = o;
    who.research_identity = true;
    CHECK_EQ(research_sidecar(m, who, g, glb.string(), json::object())["joints"][11]["gltfName"].get<std::string>(),
             std::string("edge_joint11"));
    CHECK_EQ(s["joints"][13]["gltfName"].get<std::string>(), tr::kLongJoint);
    // Actionpoints by joint index: the two "actionpoint:RGripHand" rows stay apart.
    CHECK_EQ(s["actionpoints"].size(), size_t{3});
    CHECK_EQ(s["actionpoints"][1]["joint"].get<int>(), 6);
    CHECK_EQ(s["actionpoints"][2]["joint"].get<int>(), 12);
    CHECK_EQ(s["actionpoints"][2]["name"].get<std::string>(), std::string("actionpoint:RGripHand"));
    // GW2 values, not mirrored.
    for (int k = 0; k < 3; ++k) CHECK_NEAR(s["joints"][4]["localPos"][k].get<double>(), tr::kJoints[4].pos[k], 1e-6);
    CHECK_EQ(s["joints"][4]["token"].get<std::string>(), std::string("0x0000000001223828"));  // "HandR" packed
}

// Clips by glTF animation: the writer's own list (exportgltf::clip_emits_animation), so duplicate
// names, a clip that animates no joint and the missing-animation flag cannot shift the indices.
CM_TEST(research, sidecar_clips_by_gltf_animation) {
    const fs::path d = scratch("clips");
    AssemblyOptions o;
    o.animations = true;
    o.research = true;
    ModelPreview m = tr::research_model_edge();
    m.hasAnimation = false;  // the writer re-enables it with clips selected; the sidecar must follow the writer
    const fs::path glb = d / "edge.glb";
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(m, glb.string(), o, g, &err));
    const json doc = glb_json(std::string(g.bytes.begin(), g.bytes.end()));
    const json s = research_sidecar(m, o, g, glb.string(), json::object());
    CHECK_EQ(doc["animations"].size(), size_t{5});
    CHECK_EQ(s["animations"].size(), size_t{5});
    const int want[] = {0, 1, 2, 3, -1, 4};  // zeropose, run, wave, wave (again), nojoint (none), long
    for (size_t i = 0; i < 6; ++i) {
        const json& c = s["clips"][i];
        if (want[i] < 0) {
            CHECK(c["gltfAnimation"].is_null());
            CHECK(c["gltfName"].is_null());
            continue;
        }
        CHECK_EQ(c["gltfAnimation"].get<int>(), want[i]);
        CHECK_EQ(c["gltfName"].get<std::string>(), doc["animations"][static_cast<size_t>(want[i])]["name"].get<std::string>());
        CHECK_EQ(s["animations"][static_cast<size_t>(want[i])]["clip"].get<size_t>(), i);
    }
    CHECK_EQ(s["clips"][2]["gltfName"].get<std::string>(), std::string("wave"));
    CHECK_EQ(s["clips"][3]["gltfName"].get<std::string>(), std::string("wave"));
    CHECK_EQ(s["clips"][3]["token"].get<std::string>(), std::string("0x0a0b0c0d0e0f1012"));
    CHECK_EQ(s["clips"][5]["gltfName"].get<std::string>(), tr::kLongClip);
    // The shared predicate itself.
    const ModelPreview e = tr::research_model_edge();
    CHECK(castlemist::exportgltf::clip_emits_animation(e, 3));
    CHECK_FALSE(castlemist::exportgltf::clip_emits_animation(e, 4));
    // Without animations nothing is written and nothing claims a glTF animation.
    AssemblyOptions still = o;
    still.animations = false;
    CharacterGlb g2;
    CHECK(render_character_glb(e, glb.string(), still, g2, &err));
    const json s2 = research_sidecar(e, still, g2, glb.string(), json::object());
    CHECK_EQ(s2["animations"].size(), size_t{0});
    CHECK(s2["clips"][1]["gltfAnimation"].is_null());
}

// Every map by its glTF image, role and UV set, wired or not.
CM_TEST(research, sidecar_maps_by_gltf_image) {
    const fs::path d = scratch("maps");
    AssemblyOptions o;
    o.research = true;
    const ModelPreview m = tr::research_model_edge();
    const fs::path glb = d / "edge.glb";
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(m, glb.string(), o, g, &err));
    const json doc = glb_json(std::string(g.bytes.begin(), g.bytes.end()));
    const json s = research_sidecar(m, o, g, glb.string(), json::object());
    const json& maps = s["materials"][0]["maps"];
    CHECK_EQ(maps.size(), size_t{7});
    std::set<int> images;
    std::map<std::string, json> by_role;
    for (const json& mp : maps) {
        images.insert(mp["image"].get<int>());
        by_role[mp["role"].get<std::string>()] = mp;
        CHECK(mp["image"].get<size_t>() < doc["images"].size());
        // The image is the texture's: the writer names a dat texture's image by its fileId.
        CHECK_EQ(doc["images"][mp["image"].get<size_t>()]["name"].get<std::string>(),
                 std::to_string(mp["fileId"].get<uint32_t>()));
    }
    CHECK_EQ(images.size(), size_t{7});
    CHECK_EQ(by_role["baseColor"]["gltfSlots"][0].get<std::string>(), std::string("baseColor"));
    CHECK_EQ(by_role["decal"]["uv"].get<int>(), 1);
    CHECK_EQ(by_role["decal"]["gltfSlots"][0].get<std::string>(), std::string("occlusion"));
    CHECK_EQ(by_role["mask"]["gltfSlots"].size(), size_t{0});  // embedded, but no glTF slot
    CHECK_EQ(by_role["detail"]["gltfSlots"].size(), size_t{0});
    CHECK_EQ(by_role["detail"]["fileId"].get<uint32_t>(), 1007u);
    CHECK_EQ(s["materials"][0]["gltfMaterial"].get<int>(), 0);
    CHECK_EQ(s["images"].get<size_t>(), doc["images"].size());
    CHECK_EQ(s["meshes"][0]["node"].get<std::string>(), std::string("Body_0"));
    CHECK_EQ(s["meshes"][0]["shapeKeys"][0]["name"].get<std::string>(), std::string("Jaw Width+"));
}

// Stance and loop come from the plan's uses of the clip; a value nothing backs is null with its reason.
CM_TEST(research, clip_playback_from_animator_uses) {
    using castlemist::model::tokenizeBoneName;
    const uint64_t run = tokenizeBoneName("ugmrun"), wrun = tokenizeBoneName("wgmrun"), jump = tokenizeBoneName("ugmjump");
    AnimatorPlan u;
    u.stance = 'u';
    AnimatorState st;
    st.name = "Ground Run Forward";
    st.sequence = tokenizeBoneName("_gmrun");
    st.clip = 0;
    st.flags = 0;
    u.states.push_back(st);
    AnimatorState j = st;
    j.name = "Air Jump";
    j.sequence = tokenizeBoneName("_gmjump");
    j.clip = 2;
    j.flags = 0x10;  // plays once
    u.states.push_back(j);
    AnimatorPlan w = u;
    w.stance = 'w';
    w.states.resize(1);  // the run only; its 'u' clip is find_clip's fallback for 'w'
    std::vector<uint64_t> tokens{run, wrun, jump};
    std::vector<AnimatorClipUse> uses = animator_clip_uses(u, tokens);
    for (AnimatorClipUse& x : animator_clip_uses(w, tokens)) uses.push_back(x);
    CHECK_EQ(uses.size(), size_t{3});
    CHECK(uses[0].exactStance);
    CHECK_EQ(uses[0].loop, 1);
    CHECK_EQ(uses[1].loop, 0);
    CHECK_FALSE(uses[2].exactStance);  // plan 'w' playing the 'u' clip

    json p = research_clip_playback(run, uses, "uw", "");
    CHECK_EQ(p["stance"].get<std::string>(), std::string("u"));  // not 'w': that is only a fallback
    CHECK_EQ(p["loop"].get<bool>(), true);
    CHECK(p["loopSource"].get<std::string>().find("0x10") != std::string::npos);
    CHECK_FALSE(p["ambiguous"].get<bool>());  // one state, two stances
    CHECK_EQ(p["uses"].size(), size_t{2});
    p = research_clip_playback(jump, uses, "uw", "");
    CHECK_EQ(p["loop"].get<bool>(), false);
    // Played as a looping state and as a one-shot emote part: ambiguous, loop null with both named.
    AnimatorClipUse emote;
    emote.token = jump;
    emote.role = "emote intro";
    emote.name = "Wave";
    emote.loop = 1;
    emote.loopSource = "emote table";
    uses.push_back(emote);
    p = research_clip_playback(jump, uses, "uw", "");
    CHECK(p["ambiguous"].get<bool>());
    CHECK(p["loop"].is_null());
    CHECK(p["loopReason"].get<std::string>().find("Air Jump") != std::string::npos);
    CHECK(p["loopReason"].get<std::string>().find("Wave") != std::string::npos);
    // A transition's loop is the playing action's flags, not those of a later SetAnimationOptions.
    AnimatorPlan tp;
    tp.stance = 'u';
    AnimatorTransition tr;
    tr.from = "Air Fall";
    tr.to = "Ground Idle";
    tr.sequence = tokenizeBoneName("_gmjump");
    tr.clip = tr.flagClip = 2;
    tr.playFlags = 0x10;  // the PlayAnimation: plays once
    tr.flags = 0;         // what a SetAnimationOptions after it left in `flags`
    tp.transitions.push_back(tr);
    const std::vector<AnimatorClipUse> tu = animator_clip_uses(tp, tokens);
    CHECK_EQ(tu.size(), size_t{1});
    CHECK_EQ(tu[0].role, std::string("transition"));
    CHECK_EQ(tu[0].loop, 0);
    CHECK(tu[0].exactStance);
    // Fallback only: no stance.
    AnimatorPlan only_w = w;
    p = research_clip_playback(run, animator_clip_uses(only_w, tokens), "w", "");
    CHECK(p["stance"].is_null());
    CHECK(p["stanceReason"].get<std::string>().find("fallback") != std::string::npos);
    // Planned, but nothing plays it.
    p = research_clip_playback(wrun, uses, "uw", "");
    CHECK(p["stance"].is_null());
    CHECK(p["loop"].is_null());
    CHECK(p.contains("stanceReason") && p.contains("loopReason"));
    // No plan at all.
    p = research_clip_playback(run, {}, "", "no animator plan: no anic");
    CHECK(p["stance"].is_null());
    CHECK_EQ(p["loopReason"].get<std::string>(), std::string("no animator plan: no anic"));
    // Through the sidecar, independent of any clip selection: every clip gets a playback block.
    AssemblyOptions o;
    o.animations = true;
    o.research = true;
    o.clip_uses = uses;
    o.clip_uses_stances = "uw";
    const fs::path d = scratch("playback");
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(tr::research_model(), (d / "c.glb").string(), o, g, &err));
    const json s = research_sidecar(tr::research_model(), o, g, (d / "c.glb").string(), json::object());
    for (const json& c : s["clips"]) CHECK(c.contains("playback") && c["playback"].contains("stance") && c["playback"].contains("loop"));
}

namespace {

castlemist::character::CharacterManifest sentinel_manifest() {
    castlemist::character::CharacterManifest m;
    m.name = "SentinelCharName";
    m.race = "Human";
    m.gender = "Female";
    m.profession = "Guardian";
    m.level = 80;
    m.tab_id = 3;
    m.tab_name = "SentinelTabName";
    castlemist::character::ManifestPiece coat;
    coat.slot = "Coat";
    coat.item_id = 77;
    coat.item_name = "SentinelItemName";
    coat.skin_id = 4242;
    coat.skin_name = "Synthetic Coat";
    coat.file_ids = {9001, 9002};
    castlemist::character::ManifestDye dye;
    dye.color_id = 473;
    dye.color_name = "Abyss";
    coat.dyes = {dye};
    coat.status = castlemist::character::PieceStatus::Ok;
    m.pieces.push_back(coat);
    return m;
}

std::map<std::string, std::string> sentinel_args() {
    return {{"manifest", "C:\\Users\\SentinelUser\\sentinel-private-alt.json"},
            {"dat", "D:\\SentinelGames\\Gw2.dat"},
            {"out", "C:\\Users\\SentinelUser\\out\\sentinel-out.glb"},
            {"notes", "C:\\Users\\SentinelUser\\SentinelNotes.txt"},
            {"research", "true"},
            {"animations", "true"},
            {"clips", "ugm,uem,C:\\Users\\SentinelUser\\private.txt"},
            {"stance", "u,w"},
            {"face", "3"},
            {"glow-intensity", "0.5"},
            {"sliders", "Jaw Width=0.25, Cheeks=1,C:\\Users\\SentinelUser\\private.txt=0.5"},
            {"weapons", "hands"}};
}

}  // namespace

// Default: a research projection with no names and no files; --record-identity adds names and base names only.
CM_TEST(research, privacy_projection_and_cli_record) {
    const json m0 = research_manifest(sentinel_manifest(), false);
    const std::string t0 = text_of(m0);
    for (const char* s : {"SentinelCharName", "SentinelTabName", "SentinelItemName"}) CHECK(t0.find(s) == std::string::npos);
    CHECK_EQ(m0["race"].get<std::string>(), std::string("Human"));
    CHECK_EQ(m0["profession"].get<std::string>(), std::string("Guardian"));
    CHECK_EQ(m0["pieces"][0]["skin_id"].get<uint32_t>(), 4242u);
    CHECK_EQ(m0["pieces"][0]["file_ids"][1].get<uint32_t>(), 9002u);
    CHECK_EQ(m0["pieces"][0]["dyes"][0]["color_name"].get<std::string>(), std::string("Abyss"));
    CHECK_FALSE(m0.contains("level"));
    CHECK_FALSE(m0.contains("professionReason"));
    const std::string t1 = text_of(research_manifest(sentinel_manifest(), true));
    for (const char* s : {"SentinelCharName", "SentinelTabName", "SentinelItemName"}) CHECK(t1.find(s) != std::string::npos);

    const json c0 = research_cli_record(sentinel_args(), false);
    const std::string u0 = text_of(c0);
    CHECK(u0.find("Sentinel") == std::string::npos);
    CHECK(u0.find("sentinel") == std::string::npos);
    CHECK(u0.find("notes") == std::string::npos);  // unknown flags are dropped
    const json& a = c0["args"];
    CHECK_EQ(a["face"].get<int>(), 3);
    CHECK_NEAR(a["glow-intensity"].get<double>(), 0.5, 1e-9);
    CHECK_NEAR(a["sliders"]["Jaw Width"].get<double>(), 0.25, 1e-9);
    CHECK_EQ(a["sliders"].size(), size_t{2});              // the typed path is no slider: counted, not named
    CHECK_EQ(a["slidersWithheld"].get<size_t>(), size_t{1});
    CHECK_EQ(a["clips"]["prefixes"].get<size_t>(), size_t{3});  // free text: the count only
    CHECK_EQ(a["stance"].get<std::string>(), std::string("uw"));
    CHECK(a["research"].get<bool>());
    CHECK_EQ(a["weapons"].get<std::string>(), std::string("hands"));
    const json c1 = research_cli_record(sentinel_args(), true);
    const std::string u1 = text_of(c1);
    CHECK_EQ(c1["args"]["manifest"].get<std::string>(), std::string("sentinel-private-alt.json"));
    CHECK_EQ(c1["args"]["out"].get<std::string>(), std::string("sentinel-out.glb"));
    CHECK(u1.find("SentinelUser") == std::string::npos);  // never the path
    CHECK(u1.find("SentinelGames") == std::string::npos);
    CHECK(u1.find("Users") == std::string::npos);
    CHECK(u1.find("notes") == std::string::npos);
    CHECK(u1.find("private.txt") == std::string::npos);  // free text projected with identity too

    // Through the real write path: the sidecar file holds none of it, the .glb name included.
    const fs::path d = scratch("privacy") / "sentinel-out-dir";
    fs::create_directories(d);
    // The raw look and options the CLI hands over: a typed path as a slider key and a clip prefix.
    castlemist::character::CharacterLook look;
    look.sliders = {{"Jaw Width", 0.25f}, {"C:\\Users\\SentinelUser\\private.txt", 0.5f}};
    const json l0 = research_look_record(look, true);
    CHECK(text_of(l0).find("Sentinel") == std::string::npos);
    CHECK_EQ(l0["slidersWithheld"].get<size_t>(), size_t{1});
    CHECK_NEAR(l0["sliders"]["Jaw Width"].get<double>(), 0.25, 1e-6);
    AssemblyOptions o;
    o.research = true;
    o.animations = true;
    o.face_sliders = look.sliders;
    o.clip_prefixes = {"run", "C:\\Users\\SentinelUser\\private.txt"};
    o.research_source = {{"cli", c0}, {"look", l0}};
    const json source{{"manifest", m0}, {"raceKey", "HumanFemale"}};
    std::string err;
    CHECK(write_research_export(tr::research_model(), (d / "SentinelFileStem.glb").string(), o, source, &err));
    const std::string side = slurp(d / "SentinelFileStem.research.json");
    for (const char* s : {"Sentinel", "sentinel", "notes", "Users", "private.txt"}) CHECK(side.find(s) == std::string::npos);
    const json sj = json::parse(side);
    CHECK_EQ(sj["options"]["clipPrefixes"].get<size_t>(), size_t{2});
    CHECK_EQ(sj["options"]["faceSlidersWithheld"].get<size_t>(), size_t{1});
    CHECK(sj["options"]["faceSliders"].contains("Jaw Width"));
    o.research_identity = true;
    o.research_source = {{"cli", c1}, {"look", l0}};
    CHECK(write_research_export(tr::research_model(), (d / "SentinelFileStem.glb").string(), o,
                                json{{"manifest", research_manifest(sentinel_manifest(), true)}}, &err));
    const std::string side1 = slurp(d / "SentinelFileStem.research.json");
    CHECK(side1.find("SentinelCharName") != std::string::npos);
    CHECK(side1.find("SentinelFileStem.glb") != std::string::npos);
    CHECK(side1.find("sentinel-out-dir") == std::string::npos);  // base names only
    CHECK(side1.find("Users") == std::string::npos);
    CHECK(side1.find("private.txt") == std::string::npos);  // typed free text: projected with identity too
}

// R6 BR5: a manifest edited to carry a path in "profession" does not carry it into the sidecar:
// only a known GW2 profession name is recorded, anything else is null with the reason.
CM_TEST(research, profession_must_be_a_known_name) {
    for (const char* known : {"Guardian", "Revenant", "Warrior", "Engineer", "Ranger", "Thief", "Elementalist",
                              "Mesmer", "Necromancer"})
        CHECK(is_gw2_profession(known));
    CHECK_FALSE(is_gw2_profession("guardian"));
    CHECK_FALSE(is_gw2_profession(""));
    castlemist::character::CharacterManifest m = sentinel_manifest();
    m.profession = "C:\\Users\\SentinelUser\\SentinelProfession.txt";
    for (bool identity : {false, true}) {
        const json pm = research_manifest(m, identity);
        CHECK(pm["profession"].is_null());
        CHECK(pm["professionReason"].get<std::string>().find("not a known GW2 profession") != std::string::npos);
        CHECK(text_of(pm).find("SentinelProfession") == std::string::npos);
        CHECK(text_of(pm).find("Users") == std::string::npos);
    }
    // Through the real write path, as assemble_character hands it over.
    const fs::path d = scratch("profession");
    AssemblyOptions o;
    o.research = true;
    std::string err;
    CHECK(write_research_export(tr::research_model(), (d / "p.glb").string(), o,
                                json{{"manifest", research_manifest(m, false)}}, &err));
    const std::string side = slurp(d / "p.research.json");
    CHECK(side.find("SentinelProfession") == std::string::npos);
    CHECK(side.find("Users") == std::string::npos);
    CHECK(json::parse(side)["source"]["manifest"]["profession"].is_null());
}

// A mesh with no group name: the writer's node is "<file stem>_mesh<i>"; the sidecar says "mesh_<i>"
// without identity, and gives the node index the importer renames.
CM_TEST(research, unnamed_mesh_node_withholds_the_file_stem) {
    const fs::path d = scratch("meshname");
    AssemblyOptions o;
    o.research = true;
    ModelPreview m = tr::research_model_edge();
    m.meshes[0].meshName.clear();
    const fs::path glb = d / "SentinelStem.glb";
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(m, glb.string(), o, g, &err));
    const json doc = glb_json(std::string(g.bytes.begin(), g.bytes.end()));
    const json s = research_sidecar(m, o, g, glb.string(), json::object());
    CHECK_EQ(s["meshes"][0]["node"].get<std::string>(), std::string("mesh_0"));
    CHECK(s["meshes"][0]["nodeWithheld"].get<bool>());
    const size_t node = s["meshes"][0]["gltfNode"].get<size_t>();
    CHECK_EQ(doc["nodes"][node]["name"].get<std::string>(), std::string("SentinelStem_mesh0"));
    CHECK(s.dump().find("SentinelStem") == std::string::npos);
    for (size_t i = 1; i < s["meshes"].size(); ++i) {  // named meshes keep their node name
        CHECK_FALSE(s["meshes"][i]["nodeWithheld"].get<bool>());
        CHECK_EQ(doc["nodes"][s["meshes"][i]["gltfNode"].get<size_t>()]["name"].get<std::string>(),
                 s["meshes"][i]["node"].get<std::string>());
    }
    AssemblyOptions who = o;
    who.research_identity = true;
    CHECK_EQ(research_sidecar(m, who, g, glb.string(), json::object())["meshes"][0]["node"].get<std::string>(),
             std::string("SentinelStem_mesh0"));
}

// The intentional research differences, checked on the policy assemble_character's selection and
// build read (combined_selection, the pre-armor atlas, the clip names), not on a writer copy.
CM_TEST(research, combined_policy_keeps_what_research_needs) {
    AssemblyOptions plain;
    const CombinedPolicy p = combined_policy(plain);
    CHECK_FALSE(p.hide_body_under_armor);  // the whole body, in named meshes on its own atlas
    CHECK_FALSE(p.hair_under_helm_scalp_only);
    CHECK(p.pre_armor_body_atlas);
    CHECK(p.named_body_parts);
    CHECK(p.only_worn_set);
    CHECK_FALSE(p.dat_clip_names);
    CHECK_FALSE(p.vrchat_prepare);
    plain.hide_covered_body = true;  // the in-game look
    const CombinedPolicy h = combined_policy(plain);
    CHECK(h.hide_body_under_armor);
    CHECK(h.hair_under_helm_scalp_only);
    CHECK(h.only_worn_set);
    CHECK_FALSE(h.pre_armor_body_atlas);
    CHECK_FALSE(h.named_body_parts);
    AssemblyOptions research;
    research.research = true;
    research.hide_covered_body = true;  // no say here, nor for VRChat
    const CombinedPolicy r = combined_policy(research);
    CHECK_FALSE(r.named_body_parts);
    CHECK_FALSE(r.hide_body_under_armor);       // the hidden body kept
    CHECK_FALSE(r.hair_under_helm_scalp_only);  // the full hair kept
    CHECK_FALSE(r.only_worn_set);               // every weapon of the kit kept
    CHECK(r.pre_armor_body_atlas);
    CHECK(r.dat_clip_names);
    CHECK_FALSE(r.vrchat_prepare);
    AssemblyOptions vr;
    vr.vrchat = true;
    vr.hide_covered_body = true;
    const CombinedPolicy v = combined_policy(vr);
    CHECK_FALSE(v.named_body_parts);
    CHECK_FALSE(v.hide_body_under_armor);
    CHECK(v.only_worn_set);
    CHECK(v.vrchat_prepare);
    CHECK_FALSE(v.dat_clip_names);
}

// The assembly API's own guards (the CLI checks the same before opening anything).
CM_TEST(research, assembly_refuses_invalid_research_modes_before_the_dat) {
    AssemblyOptions o;
    o.research = true;
    o.animations = true;
    o.physique = 0;
    castlemist::character::CharacterManifest m = sentinel_manifest();
    // Q35: a physique with animations is no longer refused; it fails here only on the missing dat.
    AssemblyReport r = assemble_character(m, "Z:/no/such/research.dat", (scratch("guard") / "x.glb").string(), o);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("T05-F01") == std::string::npos);
    CHECK(r.warnings.empty());
    o.physique = -1;
    r = assemble_character_separate(m, "Z:/no/such/research.dat", scratch("guard2").string(), o);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("one combined file") != std::string::npos);
}

// Q35: one warning naming every change, in order; none when nothing changed the bind pose.
CM_TEST(research, clip_bind_warning_names_every_change_once) {
    CHECK(clip_bind_warning({}).empty());
    const std::string one = clip_bind_warning({"the physique"});
    CHECK(one.find("the physique changed the skeleton's bind pose") != std::string::npos);
    CHECK(one.find("best-effort") != std::string::npos);
    CHECK(one.find("T05-F01") != std::string::npos);
    const std::string two = clip_bind_warning({"the physique", "VRChat joint folding"});
    CHECK(two.find("the physique and VRChat joint folding changed") != std::string::npos);
    CHECK(clip_bind_warning({"a", "b", "c"}).find("a, b and c changed") != std::string::npos);
}

// The emote table's parts: exact timed variants are their parts; a fallback to the table's own
// token claims a one-shot only when an intro alone is timed on the plain clip, else loop unknown.
CM_TEST(research, emote_parts_fallback_is_not_a_timed_part) {
    const uint64_t base = castlemist::model::tokenizeBoneName("ugewave");
    auto v = [&](uint64_t variant) { return (base & ~(0xFull << 60)) | (variant << 60); };
    // Exact 4 / 8 / 12, all timed.
    std::vector<uint64_t> tokens{v(4), v(8), v(12)};
    EmoteParts p = resolve_emote_parts(base, 500, 1000, 300, tokens);
    CHECK_EQ(p.intro, 0);
    CHECK_EQ(p.loop, 1);
    CHECK_EQ(p.outro, 2);
    CHECK_EQ(p.fallback, -1);
    std::vector<AnimatorClipUse> u = emote_clip_uses(p, "Wave", tokens);
    CHECK_EQ(u.size(), size_t{3});
    CHECK_EQ(u[0].loop, 0);
    CHECK_EQ(u[1].loop, 1);
    CHECK_EQ(u[2].loop, 0);
    // Loop timing only, the loop clip absent, a variant-0 clip: no part can be told.
    tokens = {v(0)};
    p = resolve_emote_parts(base, 0, 1000, 0, tokens);
    CHECK_EQ(p.fallback, 0);
    CHECK(p.fallbackRole.empty());
    u = emote_clip_uses(p, "Wave", tokens);
    CHECK_EQ(u.size(), size_t{1});
    CHECK_EQ(u[0].role, std::string("emote fallback"));
    CHECK_EQ(u[0].loop, -1);
    CHECK(u[0].loopSource.empty());
    CHECK(u[0].loopReason.find("fallback") != std::string::npos);
    json pb = research_clip_playback(v(0), u, "", "no plan");
    CHECK(pb["loop"].is_null());
    CHECK(pb["loopReason"].get<std::string>().find("emote fallback") != std::string::npos);
    CHECK(pb["uses"][0]["loopReason"].is_string());
    // Intro timed alone on the plain clip: a one-shot, said to be inferred.
    p = resolve_emote_parts(base, 700, 0, 0, tokens);
    CHECK_EQ(p.fallbackRole, std::string("intro"));
    u = emote_clip_uses(p, "Wave", tokens);
    CHECK_EQ(u.size(), size_t{1});
    CHECK_EQ(u[0].role, std::string("emote intro"));
    CHECK_EQ(u[0].loop, 0);
    CHECK(u[0].loopSource.find("inferred") != std::string::npos);
    // Intro and loop timed but neither clip there: unknown, not a one-shot.
    p = resolve_emote_parts(base, 700, 900, 0, tokens);
    CHECK(p.fallbackRole.empty());
    CHECK_EQ(emote_clip_uses(p, "Wave", tokens)[0].loop, -1);
    // The table's token is the outro variant (timed): one clip, one role.
    const uint64_t outro_token = v(12);
    tokens = {v(12)};
    p = resolve_emote_parts(outro_token, 700, 900, 300, tokens);
    CHECK_EQ(p.outro, 0);
    CHECK_EQ(p.fallback, 0);
    CHECK(p.fallbackDuplicate);
    u = emote_clip_uses(p, "Wave", tokens);
    CHECK_EQ(u.size(), size_t{1});
    CHECK_EQ(u[0].role, std::string("emote outro"));
}

// A transition's research use takes the variant its own PlayAnimation flag asks for; the plan's
// clip (what the ordinary exports select) stays plan_animator's one-shot choice.
CM_TEST(research, transition_use_follows_its_play_flag) {
    using castlemist::model::tokenizeBoneName;
    using Action = castlemist::model::AnimMachineAction;
    const uint64_t seq = tokenizeBoneName("_gmland");
    const uint64_t name = fill_stance(seq, 'u');
    const uint64_t intro = (name & ~(0xFull << 60)) | (4ull << 60), loop = (name & ~(0xFull << 60)) | (8ull << 60);
    const std::vector<uint64_t> tokens{intro, loop};  // no variant 0
    for (uint32_t flags : {0u, 0x10u}) {
        castlemist::model::AnimMachine machine;
        castlemist::model::AnimMachineState a, b;
        a.name = "Air Fall";
        b.name = "Ground Idle";
        castlemist::model::AnimMachineTransition t;
        t.targetStateName = b.name;
        Action play;
        play.kind = Action::PlayAnimation;
        play.sequence = seq;
        play.flags = flags;
        t.actions.push_back(play);
        a.transitions.push_back(t);
        machine.states = {a, b};
        const AnimatorPlan plan = plan_animator(machine, tokens, 'u');
        CHECK_EQ(plan.transitions.size(), size_t{1});
        CHECK_EQ(plan.transitions[0].clip, 0);  // unchanged: the intro, whatever the flag
        // R6 BR4: the research export adds the variant the flag prefers when the plan does not
        // select it (the loop here), so the clip the metadata names is in the file.
        CHECK(research_extra_clips(plan) == (flags ? std::vector<int>{} : std::vector<int>{1}));
        const std::vector<AnimatorClipUse> uses = animator_clip_uses(plan, tokens);
        CHECK_EQ(uses.size(), flags ? size_t{1} : size_t{2});
        CHECK_EQ(uses[0].loop, flags ? 0 : 1);
        CHECK_EQ(uses[0].token, flags ? intro : loop);  // the variant the label describes
        if (!flags) {  // the plan's own intro: played there too, its loop unknown and said why
            CHECK_EQ(uses[1].token, intro);
            CHECK_EQ(uses[1].loop, -1);
            const json pb = research_clip_playback(intro, uses, "u", "");
            CHECK(pb["loop"].is_null());
            CHECK(pb["loopReason"].get<std::string>().find("animator plan plays this one-shot") != std::string::npos);
            CHECK(research_clip_playback(loop, uses, "u", "")["loop"].get<bool>());
        }
    }
}

// One image on a wired map (diffuse, UV0) and on a distinct unwired layer (UV1): only the map the
// writer selected claims the slot.
CM_TEST(research, shared_image_wires_only_the_selected_map) {
    const fs::path d = scratch("shared_image");
    AssemblyOptions o;
    o.research = true;
    ModelPreview m = tr::research_model_edge();
    m.materials[0].extraTextures[2].texIndex = m.materials[0].diffuseTex;  // "detail": the diffuse's texture
    m.materials[0].extraTextures[2].uvIndex = 1;
    CharacterGlb g;
    std::string err;
    CHECK(render_character_glb(m, (d / "s.glb").string(), o, g, &err));
    const json s = research_sidecar(m, o, g, (d / "s.glb").string(), json::object());
    json diffuse, detail;
    for (const json& mp : s["materials"][0]["maps"]) {
        if (mp["slot"] == "diffuse") diffuse = mp;
        if (mp["role"] == "detail") detail = mp;
    }
    CHECK_EQ(diffuse["image"].get<int>(), detail["image"].get<int>());  // the same glTF image
    CHECK_EQ(diffuse["gltfSlots"].size(), size_t{1});
    CHECK_EQ(diffuse["gltfSlots"][0].get<std::string>(), std::string("baseColor"));
    CHECK_EQ(detail["uv"].get<int>(), 1);
    CHECK_EQ(detail["gltfSlots"].size(), size_t{0});
    // The writer's record itself: the occlusion slot is the decal (extra0).
    CHECK_EQ(g.materialSlotMaps[0].at("baseColor"), std::string("diffuse"));
    CHECK_EQ(g.materialSlotMaps[0].at("occlusion"), std::string("extra0"));
}

namespace {

// The sidecar names exactly this .glb (what castlemist_research.py's load_verified checks).
bool pair_verifies(const fs::path& glb) {
    std::error_code ec;
    const fs::path side = research_sidecar_path(glb.string());
    if (!fs::exists(glb, ec) || !fs::exists(side, ec)) return false;
    const std::string bytes = slurp(glb);
    const json s = json::parse(slurp(side), nullptr, false);
    return !s.is_discarded() && s["glb"]["bytes"].get<size_t>() == bytes.size() &&
           s["glb"]["sha256"].get<std::string>() ==
               sha256_hex(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

// Regular files in `d`. The lock file ("<stem>.research.lock") goes with its writer on every
// platform (R6 BR1: deleted with its handle on Windows, unlinked by its creator elsewhere), so a
// lock left behind is counted.
size_t files_in(const fs::path& d) {
    size_t n = 0;
    for (const auto& e : fs::directory_iterator(d)) n += e.is_regular_file();
    return n;
}

struct HookReset {
    ~HookReset() { set_research_publish_test_hooks({}); }
};

}  // namespace

// The publication: a sidecar held open, a sidecar that cannot be placed after the .glb was, and a
// second writer on the same path. A reader never finds a pair the binding would accept but is wrong.
CM_TEST(research, publication_keeps_or_restores_a_verified_pair) {
    HookReset reset;
    const fs::path d = scratch("publish");
    const fs::path glb = d / "c.glb";
    const fs::path side = research_sidecar_path(glb.string());
    AssemblyOptions o;
    o.research = true;
    std::string err;
    CHECK(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
    CHECK(pair_verifies(glb));
    const std::string old_glb = slurp(glb);
    AssemblyOptions o2 = o;
    o2.animations = true;  // a different .glb
#ifdef _WIN32
    {  // A viewer holds the sidecar open without delete sharing: nothing changes.
        HANDLE h = CreateFileW(side.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        err.clear();
        CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o2, json::object(), &err));
        CloseHandle(h);
        CHECK(err.find("nothing was changed") != std::string::npos);
        CHECK(slurp(glb) == old_glb);
        CHECK(pair_verifies(glb));
        CHECK_EQ(files_in(d), size_t{2});  // no staged, kept or lock file left
    }
#endif
    // The sidecar cannot be placed after the new .glb was (a stray file took its name, which the
    // old sidecar had already left): the old pair comes back, nothing of the attempt stays.
    ResearchPublishTestHooks block;
    block.between_renames = [&](const std::string&) { std::ofstream(side) << "stray"; };
    set_research_publish_test_hooks(block);
    err.clear();
    CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o2, json::object(), &err));
    CHECK(err.find("the old pair was restored") != std::string::npos);
    CHECK(slurp(glb) == old_glb);
    CHECK(pair_verifies(glb));
    CHECK_EQ(files_in(d), size_t{2});
    // With no old pair, a failed sidecar takes the new .glb with it.
    const fs::path lone = d / "lone.glb";
    const fs::path lone_side = research_sidecar_path(lone.string());
    block.between_renames = [&](const std::string&) { std::ofstream(lone_side) << "stray"; };
    set_research_publish_test_hooks(block);
    err.clear();
    CHECK_FALSE(write_research_export(tr::research_model(), lone.string(), o2, json::object(), &err));
    CHECK(err.find("no old pair") != std::string::npos);
    std::error_code ec;
    CHECK_FALSE(fs::exists(lone, ec));
    fs::remove(lone_side, ec);  // the stray file is the test's own
    // A second writer while the first holds the lock: busy, and it changes nothing.
    ResearchPublishTestHooks nested;
    nested.lock_wait_ms = 0;
    std::string inner_err;
    bool inner_ok = true;
    std::string glb_seen_by_second;
    nested.between_renames = [&](const std::string& path) {
        ResearchPublishTestHooks quiet;
        quiet.lock_wait_ms = 0;
        set_research_publish_test_hooks(quiet);  // the nested call must not recurse
        glb_seen_by_second = slurp(path);
        inner_ok = write_research_export(tr::research_model(), path, o, json::object(), &inner_err);
    };
    set_research_publish_test_hooks(nested);
    err.clear();
    CHECK(write_research_export(tr::research_model(), glb.string(), o2, json::object(), &err));
    CHECK_FALSE(inner_ok);
    CHECK(inner_err.find("busy") != std::string::npos);
    CHECK(inner_err.find("nothing was changed") != std::string::npos);
    CHECK(slurp(glb) == glb_seen_by_second);  // the first writer's .glb, untouched by the second
    CHECK(slurp(glb) != old_glb);
    CHECK(pair_verifies(glb));
    CHECK_EQ(files_in(d), size_t{2});  // the lock file goes with its handle
    // R6 BR1: a directory at the lock name never goes away by itself: refused at once, left alone.
    set_research_publish_test_hooks({});  // the default wait
    fs::create_directory(d / "c.research.lock");
    const auto t0 = std::chrono::steady_clock::now();
    err.clear();
    CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2));
    CHECK(err.find("busy or stale lock: ") != std::string::npos);
    CHECK(err.find("c.research.lock") != std::string::npos);
    CHECK(fs::is_directory(d / "c.research.lock"));
    CHECK(pair_verifies(glb));
    CHECK_EQ(files_in(d), size_t{2});
    fs::remove(d / "c.research.lock", ec);
}

// R6 BR1: a file at the lock name that this writer did not create -- a stale lock, or someone's own
// file -- is never taken over or deleted: the export stops with "busy or stale lock" and the file
// keeps its bytes. With it gone, the export runs and leaves no lock behind.
CM_TEST(research, publication_never_takes_over_a_lock_it_did_not_create) {
    HookReset reset;
    const fs::path d = scratch("stale_lock");
    const fs::path glb = d / "c.glb";
    const fs::path lock = d / "c.research.lock";
    { std::ofstream(lock, std::ios::binary) << "user-owned"; }
    ResearchPublishTestHooks quick;
    quick.lock_wait_ms = 0;
    set_research_publish_test_hooks(quick);
    AssemblyOptions o;
    o.research = true;
    std::string err;
    CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
    CHECK(err.find("busy or stale lock: ") != std::string::npos);
    CHECK(err.find("nothing was changed") != std::string::npos);
    CHECK(slurp(lock) == "user-owned");
    std::error_code ec;
    CHECK_FALSE(fs::exists(glb, ec));
    CHECK_EQ(files_in(d), size_t{1});  // only the user's file: nothing staged is left
    fs::remove(lock, ec);
    err.clear();
    CHECK(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
    CHECK(pair_verifies(glb));
    CHECK_FALSE(fs::exists(lock, ec));
    CHECK_EQ(files_in(d), size_t{2});
}

// R6 BR2: a directory (or a link) at the sidecar or .glb name is not an old export: refused before
// anything moves, and left exactly as it was.
CM_TEST(research, publication_refuses_directory_or_link_targets) {
    HookReset reset;
    const fs::path d = scratch("odd_targets");
    AssemblyOptions o;
    o.research = true;
    std::error_code ec;
    {  // a directory named like the sidecar, with a file inside
        const fs::path glb = d / "dside.glb";
        const fs::path side = research_sidecar_path(glb.string());
        fs::create_directory(side);
        { std::ofstream(side / "keep.txt") << "keep"; }
        std::string err;
        CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
        CHECK(err.find("refusing to publish") != std::string::npos);
        CHECK(err.find("is a directory") != std::string::npos);
        CHECK(fs::is_directory(side));
        CHECK(slurp(side / "keep.txt") == "keep");
        CHECK_FALSE(fs::exists(glb, ec));
    }
    {  // a directory named like the .glb
        const fs::path glb = d / "dglb.glb";
        fs::create_directory(glb);
        std::string err;
        CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
        CHECK(err.find("refusing to publish") != std::string::npos);
        CHECK(fs::is_directory(glb));
        CHECK_FALSE(fs::exists(research_sidecar_path(glb.string()), ec));
    }
    {  // a link named like the sidecar (needs symlink rights: skipped where they are missing)
        const fs::path target = d / "linked";
        fs::create_directory(target);
        const fs::path glb = d / "lnk.glb";
        const fs::path side = research_sidecar_path(glb.string());
#ifdef _WIN32  // MinGW's create_directory_symlink is not implemented; unprivileged needs Developer Mode
        RemoveDirectoryW(side.c_str());  // a link an interrupted run left (remove_all does not take it)
        if (!CreateSymbolicLinkW(side.c_str(), target.c_str(), 0x1 /*DIRECTORY*/ | 0x2 /*ALLOW_UNPRIVILEGED_CREATE*/))
            ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
        fs::create_directory_symlink(target, side, ec);
#endif
        if (!ec) {
            std::string err;
            CHECK_FALSE(write_research_export(tr::research_model(), glb.string(), o, json::object(), &err));
            CHECK(err.find("refusing to publish") != std::string::npos);
            CHECK(err.find("reparse point") != std::string::npos);
            CHECK(fs::is_directory(target));
#ifdef _WIN32  // MinGW's symlink_status / remove do not see a directory link as one
            const DWORD attrs = GetFileAttributesW(side.c_str());
            CHECK(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT));
            CHECK(RemoveDirectoryW(side.c_str()));
#else
            CHECK(fs::is_symlink(fs::symlink_status(side, ec)));
            fs::remove(side, ec);
#endif
        } else {
            std::fprintf(stderr, "  (link case skipped: %s)\n", ec.message().c_str());
        }
    }
    CHECK_EQ(files_in(d), size_t{0});  // nothing staged is left anywhere
}

// R6 BR3: only a .glb pairs with "<stem>.research.json"; "c.bin" would share c.glb's sidecar.
CM_TEST(research, publication_needs_a_glb_path) {
    HookReset reset;
    const fs::path d = scratch("glb_only");
    AssemblyOptions o;
    o.research = true;
    std::string err;
    CHECK(write_research_export(tr::research_model(), (d / "c.glb").string(), o, json::object(), &err));
    const std::string side_before = slurp(d / "c.research.json");
    err.clear();
    CHECK_FALSE(write_research_export(tr::research_model(), (d / "c.bin").string(), o, json::object(), &err));
    CHECK(err.find("writes a .glb") != std::string::npos);
    std::error_code ec;
    CHECK_FALSE(fs::exists(d / "c.bin", ec));
    CHECK(slurp(d / "c.research.json") == side_before);
    CHECK(pair_verifies(d / "c.glb"));
    err.clear();
    CHECK(write_research_export(tr::research_model(), (d / "u.GLB").string(), o, json::object(), &err));  // any case
    CHECK_EQ(files_in(d), size_t{4});
}
