/// @file
/// @brief cm_research_fixture: writes the research export's test fixture for
///        the Blender ctests (G2-T10; tests/CMakeLists.txt).
///
///     cm_research_fixture <dir> [--metres]
///
/// `<dir>` is cleared and gets, from tests/research_synthetic.h with no dat:
///  - SentinelDir/SentinelStem.glb + SentinelStem.research.json: the edge-case
///    character (research_model_edge: duplicate, sanitised-colliding, empty and
///    over-long joint names, duplicate and over-long clip names, a clip with no
///    glTF animation, two extra maps with no glTF slot), plus two generated
///    maps with identical pixels (two glTF images, one content), through the real
///    research write path (ripper::write_research_export), with a manifest and
///    a command line full of sentinel names and paths that the default privacy
///    projection must drop, and synthetic animator clip uses for stance/loop;
///  - expected.json: what the Blender check compares against, written straight
///    from research_synthetic.h (not from the sidecar), keyed by joint and clip
///    index, with each map's colour and the sentinels that must not appear.

#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/research.h"

#include "../research_synthetic.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <nlohmann/json.hpp>

namespace tr = castlemist::test_research;
using nlohmann::json;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: cm_research_fixture <dir> [--metres]\n");
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    const bool metres = argc > 2 && std::strcmp(argv[2], "--metres") == 0;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    castlemist::character::CharacterManifest m;
    m.name = "SentinelCharName";
    m.race = "Human";
    m.gender = "Female";
    m.profession = "Guardian";
    m.level = 80;
    m.tab_name = "SentinelTabName";
    castlemist::character::ManifestPiece coat;
    coat.slot = "Coat";
    coat.item_id = 77;
    coat.item_name = "SentinelItemName";
    coat.skin_id = 4242;
    coat.skin_name = "Synthetic Coat";
    coat.skin_type = "Armor";
    coat.file_ids = {9001, 9002};
    castlemist::character::ManifestDye dye;
    dye.slot = 0;
    dye.color_id = 473;
    dye.color_name = "Abyss";
    dye.material = "cloth";
    coat.dyes = {dye};
    coat.status = castlemist::character::PieceStatus::Ok;
    m.pieces.push_back(coat);
    castlemist::character::ManifestPiece sword;
    sword.slot = "WeaponA1";
    sword.skin_id = 4343;
    sword.skin_name = "Synthetic Sword";
    sword.skin_type = "Weapon";
    sword.file_ids = {9101};
    sword.status = castlemist::character::PieceStatus::Ok;
    m.pieces.push_back(sword);

    namespace rp = castlemist::ripper;
    rp::AssemblyOptions o;
    o.research = true;
    o.animations = true;
    o.metres = metres;
    // Synthetic clip uses (what plan_character_animator would give): the run is a looping
    // ground state of stance u; the first "wave" a looping emote part and a one-shot state.
    rp::AnimatorClipUse run;
    run.token = tr::kTokWalk;
    run.stance = 'u';
    run.exactStance = true;
    run.role = "state";
    run.name = "Ground Run Forward";
    run.loop = 1;
    run.loopSource = "PlayAnimation flags (synthetic)";
    rp::AnimatorClipUse wave_emote;
    wave_emote.token = tr::kTokWave;
    wave_emote.role = "emote loop";
    wave_emote.name = "Wave";
    wave_emote.loop = 1;
    wave_emote.loopSource = "emote table (synthetic)";
    rp::AnimatorClipUse wave_state = run;
    wave_state.token = tr::kTokWave;
    wave_state.name = "Greet";
    wave_state.loop = 0;
    o.clip_uses = {run, wave_emote, wave_state};
    o.clip_uses_stances = "u";
    const std::map<std::string, std::string> args{{"manifest", "C:\\Users\\SentinelUser\\sentinel-private-alt.json"},
                                                  {"dat", "D:\\SentinelGames\\Gw2.dat"},
                                                  {"out", "C:\\Users\\SentinelUser\\SentinelOut.glb"},
                                                  {"notes", "C:\\Users\\SentinelUser\\SentinelNotes.txt"},
                                                  {"research", "true"},
                                                  {"animations", "true"},
                                                  {"clips", "ugm,C:/Users/SentinelUser/typed-prefix"},
                                                  {"sliders", "Jaw Width=0.5,C:/Users/SentinelUser/typed-slider=0.5"},
                                                  {"stance", "u"}};
    // Free text as the CLI hands it over (a typed path as a slider key and a clip prefix): the
    // sidecar's projection must keep it out of the options, the command line and the look.
    o.face_sliders = {{"C:/Users/SentinelUser/typed-slider", 0.5f}};  // no slider: no morph reads it
    o.clip_prefixes = {"ugm", "C:/Users/SentinelUser/typed-prefix"};  // only recorded: the model is given
    castlemist::character::CharacterLook look;
    look.sliders = o.face_sliders;
    o.research_source = {{"cli", rp::research_cli_record(args, false)}, {"look", rp::research_look_record(look, false)}};
    const json source{{"manifest", rp::research_manifest(m, false)}, {"raceKey", "HumanFemale"}};
    // Two generated maps (fileId 0: never shared by the writer) with the same pixels.
    ModelPreview model = tr::research_model_edge();
    for (const char* role : {"dupa", "dupb"}) {
        ModelTextureCPU gen = tr::syn_texture(0, 77, 77, 77, false);
        model.textures.push_back(gen);
        model.materials[0].extraTextures.push_back({static_cast<int>(model.textures.size() - 1), 0, 0, role, 0});
    }
    // A detail layer on the diffuse's own texture, UV1: one image, wired once (baseColor, UV0),
    // and an unwired map of its own.
    const ModelMaterialCPU& mat0 = model.materials[0];
    model.materials[0].extraTextures.push_back({mat0.diffuseTex, 1, model.textures[static_cast<size_t>(mat0.diffuseTex)].fileId,
                                                "sharedDetail", 0});
    // A mesh with no group name: the writer names its node "<file stem>_mesh3".
    ModelMeshCPU unnamed = model.meshes[1];
    unnamed.meshName.clear();
    model.meshes.push_back(unnamed);
    std::string err;
    // The output stem is a sentinel too: the writer bakes it into an unnamed joint's node name.
    const std::filesystem::path glb = dir / "SentinelDir" / "SentinelStem.glb";
    if (!rp::write_research_export(model, glb.string(), o, source, &err)) {
        std::fprintf(stderr, "research export: %s\n", err.c_str());
        return 1;
    }

    const std::vector<tr::EdgeJoint> js = tr::edge_joints();
    const std::vector<tr::M4> worlds = tr::edge_bind_worlds();
    json joints = json::array(), aps = json::array();
    for (size_t i = 0; i < js.size(); ++i) {
        joints.push_back({{"index", i}, {"name", js[i].name}, {"bindWorldPos", {worlds[i][12], worlds[i][13], worlds[i][14]}}});
        if (js[i].name.rfind("actionpoint:", 0) == 0) aps.push_back(i);
    }
    json clips = json::array();
    for (size_t i = 0; i < model.animClips.size(); ++i) {
        char tok[24];
        std::snprintf(tok, sizeof tok, "0x%016llx", static_cast<unsigned long long>(model.animClipTokens[i]));
        clips.push_back({{"index", i}, {"name", model.animClips[i].name}, {"token", tok}, {"emitted", i != 4}});
    }
    json maps = json::array();
    for (size_t i = 0; i < model.textures.size(); ++i) {
        const ModelTextureCPU& t = model.textures[i];
        maps.push_back({{"texture", i}, {"fileId", t.fileId}, {"rgba", {t.rgba[0], t.rgba[1], t.rgba[2], t.rgba[3]}}});
    }
    const json expected{{"glb", "SentinelDir/SentinelStem.glb"},
                        {"sidecar", "SentinelDir/SentinelStem.research.json"},
                        {"joints", joints},
                        {"actionpoints", aps},
                        {"clips", clips},
                        {"zeroPoseClip", 0},
                        {"movingClip", 1},
                        {"duplicateClips", {2, 3}},
                        {"longClip", 5},
                        {"maps", maps},
                        {"unwiredRoles", {"mask", "detail", "dupa"}},
                        {"sameBytesRoles", {"dupa", "dupb"}},
                        {"sharedImageUnwiredRole", "sharedDetail"},
                        {"unnamedMesh", {{"index", model.meshes.size() - 1}, {"object", "mesh_" + std::to_string(model.meshes.size() - 1)}}},
                        {"unitScale", metres ? 0.0254 : 1.0},
                        {"race", "Human"},
                        {"gender", "Female"},
                        {"sentinels", {"SentinelCharName", "SentinelTabName", "SentinelItemName", "SentinelUser",
                                       "SentinelGames", "SentinelNotes", "sentinel-private", "SentinelDir", "SentinelStem",
                                       "typed-prefix", "typed-slider"}}};
    std::ofstream f(dir / "expected.json", std::ios::binary);
    f << expected.dump(2) << '\n';
    return f ? 0 : 1;
}
