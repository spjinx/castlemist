/// @file
/// @brief Live test for whole-character assembly (ripper/assemble.h). Needs a
///        real Gw2.dat in GW2_TEST_DAT; skips without one (ripper_real_data.h).

#include "test_framework.h"

#include "ripper_real_data.h"
#include "castlemist/ripper/assemble.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

using namespace castlemist::ripper;
namespace ch = castlemist::character;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

ch::ManifestPiece armor(const char* slot, const char* name, uint64_t token) {
    ch::ManifestPiece p;
    p.slot = slot;
    p.skin_id = 1;
    p.skin_name = name;
    p.skin_type = "Armor";
    p.weight_class = "Heavy";
    p.skin_token = token;
    p.status = ch::PieceStatus::Ok;
    return p;
}

const AssemblyPart* part(const AssemblyReport& r, const std::string& name) {
    for (const AssemblyPart& p : r.parts)
        if (p.name == name) return &p;
    return nullptr;
}

} // namespace

CM_TEST(assemble, sylvari_female_with_vest_leggings_and_greatsword) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    m.pieces.push_back(armor("Leggings", "Chainmail Leggings", 0x0031220DA8E48503ull));
    ch::ManifestPiece sword;
    sword.slot = "WeaponA1";
    sword.skin_id = 8813;
    sword.skin_name = "Holographic Dawn";
    sword.skin_type = "Weapon";
    sword.file_ids = {2163020};
    sword.status = ch::PieceStatus::Ok;
    m.pieces.push_back(sword);

    fs::path dir = fs::temp_directory_path() / "cm_test_assemble";
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::path out = dir / "character.glb";
    AssemblyReport r = assemble_character(m, dat, out.string());
    CHECK(r.error.empty());
    CHECK(r.ok);
    CHECK(fs::exists(out));
    CHECK(r.joints >= 153);

    CHECK(part(r, "body chest") && part(r, "body chest")->status == "hidden");  // under the Coat
    CHECK(part(r, "body legs") && part(r, "body legs")->status == "hidden");    // under the Leggings
    CHECK(part(r, "body hands") && part(r, "body hands")->status == "used");    // no Gloves
    CHECK(part(r, "face") && part(r, "face")->status == "used");
    CHECK(part(r, "hair") && part(r, "hair")->status == "used");                // no Helm
    CHECK(part(r, "Coat") && part(r, "Coat")->status == "used");
    CHECK(part(r, "WeaponA1") && part(r, "WeaponA1")->status == "used");

    std::ifstream f(out, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t jlen;
    std::memcpy(&jlen, b.data() + 12, 4);
    json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
    CHECK_EQ(j["skins"].size(), size_t{1});
    bool atlas_material = false;
    for (const auto& mat : j["materials"]) atlas_material |= mat.value("name", std::string()) == "CharacterAtlas";
    CHECK(atlas_material);

    // Upright, and in the same GW2 units as castlemist's other exports.
    bool upright_unscaled = false;
    for (const auto& node : j["nodes"])
        if (node.value("name", std::string()) == "GW2_ZupToYup")
            upright_unscaled = !node.contains("scale") && std::abs(node["rotation"][2].get<double>() - 0.70710678) < 1e-6;
    CHECK(upright_unscaled);

    // The face must survive the hair/scalp layer drawn over it (it used to go black).
    std::vector<uint8_t> bin(b.begin() + 20 + jlen + 8, b.end());
    for (const auto& mat : j["materials"]) {
        if (mat.value("name", std::string()) != "CharacterAtlas") continue;
        size_t img = j["textures"][mat["pbrMetallicRoughness"]["baseColorTexture"]["index"].get<size_t>()]["source"];
        const auto& bv = j["bufferViews"][j["images"][img]["bufferView"].get<size_t>()];
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load_from_memory(bin.data() + bv.value("byteOffset", size_t{0}),
                                                  static_cast<int>(bv["byteLength"].get<size_t>()), &w, &h, &n, 4);
        CHECK(px != nullptr);
        if (!px) break;
        double red = 0;
        size_t count = 0;
        for (int y = 512; y < 768; ++y)
            for (int x = 384; x < 768; ++x) {
                red += px[(static_cast<size_t>(y) * w + x) * 4];
                ++count;
            }
        stbi_image_free(px);
        CHECK(red / count > 30.0);  // the face's own colour, not black
    }
}

CM_TEST(assemble, helm_keeps_the_scalp_and_metres_option_scales) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Helm", "Holographic Dragon Helm", 0x0425089844F38644ull));
    fs::path dir = fs::temp_directory_path() / "cm_test_assemble_helm";
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::path out = dir / "character.glb";
    AssemblyOptions opt;
    opt.metres = true;
    AssemblyReport r = assemble_character(m, dat, out.string(), opt);
    CHECK(r.ok);
    const AssemblyPart* hair = part(r, "hair");
    CHECK(hair != nullptr);
    CHECK_EQ(hair->status, std::string("used"));
    CHECK(hair->reason.rfind("scalp only", 0) == 0);  // strands hidden under the Helm, scalp kept

    std::ifstream f(out, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t jlen;
    std::memcpy(&jlen, b.data() + 12, 4);
    json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
    bool metres = false;
    for (const auto& node : j["nodes"])
        if (node.value("name", std::string()) == "GW2_ZupToYup")
            metres = node.contains("scale") && std::abs(node["scale"][1].get<double>() - 0.0254) < 1e-9;
    CHECK(metres);
}

namespace {

json glb_json(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t jlen;
    std::memcpy(&jlen, b.data() + 12, 4);
    return json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
}

std::vector<std::string> joint_names(const json& j) {
    std::vector<std::string> out;
    for (const auto& i : j["skins"][0]["joints"]) out.push_back(j["nodes"][i.get<size_t>()].value("name", std::string()));
    return out;
}

} // namespace

CM_TEST(assemble, separate_mode_writes_a_body_and_pieces_on_one_skeleton) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    m.pieces.push_back(armor("Helm", "Holographic Dragon Helm", 0x0425089844F38644ull));
    ch::ManifestPiece sword;
    sword.slot = "WeaponA1";
    sword.skin_id = 8813;
    sword.skin_name = "Holographic Dawn";
    sword.skin_type = "Weapon";
    sword.file_ids = {2163020};
    sword.status = ch::PieceStatus::Ok;
    m.pieces.push_back(sword);

    fs::path dir = fs::temp_directory_path() / "cm_test_assemble_separate";
    fs::remove_all(dir);
    AssemblyReport r = assemble_character_separate(m, dat, dir.string());
    CHECK(r.ok);
    CHECK(r.error.empty());

    CHECK(fs::exists(dir / "body.glb"));
    CHECK(fs::exists(dir / "01_Coat_Angler_Vest.glb"));
    CHECK(fs::exists(dir / "02_Helm_Holographic_Dragon_Helm.glb"));
    CHECK(fs::exists(dir / "03_WeaponA1_Holographic_Dawn.glb"));

    // The body keeps everything: the chest under the vest and the hair under the helm.
    CHECK(part(r, "body chest") && part(r, "body chest")->status == "used");
    CHECK(part(r, "hair") && part(r, "hair")->status == "used" && part(r, "hair")->reason.empty());
    CHECK_EQ(part(r, "Coat")->file, std::string("01_Coat_Angler_Vest.glb"));

    // Every file on the same full skeleton, in the same order.
    std::vector<std::string> body = joint_names(glb_json(dir / "body.glb"));
    CHECK(body.size() >= 153);
    CHECK(joint_names(glb_json(dir / "01_Coat_Angler_Vest.glb")) == body);
    CHECK(joint_names(glb_json(dir / "03_WeaponA1_Holographic_Dawn.glb")) == body);
}

CM_TEST(assemble, holsters_spread_the_whole_kit) {
    // Musa Blossom's kit: greatsword, axe, torch, spear, trident.
    const std::vector<std::string> slots = {"WeaponA1", "WeaponB1", "WeaponB2", "WeaponAquaticA", "WeaponAquaticB"};
    const std::vector<std::vector<std::string>> stows = {
        {"actionpoint:RStowBack"},
        {"actionpoint:LStowHip", "actionpoint:RStowHip"},
        {"actionpoint:RStowHip"},
        {"actionpoint:LStowBack", "actionpoint:RStowBack"},
        {"actionpoint:LStowBack", "actionpoint:RStowBack"}};
    const std::vector<std::string> h = choose_holsters(slots, stows);
    CHECK_EQ(h[0], std::string("actionpoint:RStowBack"));
    CHECK_EQ(h[1], std::string("actionpoint:LStowHip"));  // the torch can only go right
    CHECK_EQ(h[2], std::string("actionpoint:RStowHip"));
    CHECK_EQ(h[3], std::string("actionpoint:LStowBack"));
    CHECK(!h[4].empty());  // no holster left: shares one
}

CM_TEST(assemble, holsters_main_hand_right_off_hand_left) {
    const std::vector<std::string> both = {"actionpoint:LStowHip", "actionpoint:RStowHip"};
    const std::vector<std::string> h = choose_holsters({"WeaponA1", "WeaponA2"}, {both, both});
    CHECK_EQ(h[0], std::string("actionpoint:RStowHip"));
    CHECK_EQ(h[1], std::string("actionpoint:LStowHip"));
    CHECK(choose_holsters({"WeaponB1"}, {{}})[0].empty());  // no stow point
}

// 2026-11-02: the Mad Prince (NPC 23542). His long coat's hideFlags (31038) take every slot of the gloves, boots,
// leggings and shoulders worn with it: those are not drawn (the coat has his hands and boots); his horned helm
// (hideFlags 0) leaves his hair; his ears (no texture of their own) stay, drawn by the face in the atlas.
CM_TEST(assemble, a_coats_hide_flags_hide_the_pieces_whose_slots_it_takes) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Mad Prince";
    m.race = "Human";
    m.gender = "Male";
    m.pieces.push_back(armor("Coat", "madprinceic", 0xd251b9328102dull));
    m.pieces.push_back(armor("Helm", "madprinceih", 0x21251b9328102dull));
    m.pieces.push_back(armor("Gloves", "villacig", 0x3a46163136ull));
    m.pieces.push_back(armor("Boots", "carnieacib", 0x49184a974823ull));
    m.pieces.push_back(armor("Leggings", "zscholarabil", 0x624419058f40e7aull));
    m.pieces.push_back(armor("Shoulders", "zwizardacis", 0x4d2309241d26faull));
    AssemblyOptions opt;
    opt.face = 31;   // princefa
    opt.hair = 27;   // gothicha
    ModelPreview out;
    AssemblyReport r = assemble_character_model(m, dat, out, opt);
    CHECK(r.ok);
    for (const char* hidden : {"Gloves", "Boots", "Leggings", "Shoulders"}) {
        const AssemblyPart* p = part(r, hidden);
        CHECK(p != nullptr);
        if (p) CHECK_EQ(p->status, std::string("hidden"));
    }
    for (const char* used : {"Coat", "Helm", "ears", "hair"}) {
        const AssemblyPart* p = part(r, used);
        CHECK(p != nullptr);
        if (p) CHECK_EQ(p->status, std::string("used"));
    }
}

namespace {

// The Sylvari female of the first test, bare (no armor to bake), for the idle clip (Q35 / T05-F01).
ch::CharacterManifest sylvari_idle_manifest() {
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    return m;
}

AssemblyOptions idle_clip_options() {
    AssemblyOptions opt;
    opt.weapons = WeaponPlacement::None;
    opt.animations = true;
    opt.clip_prefixes = {"ugmidle"};
    return opt;
}

size_t warnings_naming(const AssemblyReport& r, const std::string& what) {
    size_t n = 0;
    for (const std::string& w : r.warnings) n += w.find(what) != std::string::npos;
    return n;
}

// The idle clip as the .glb at `path` carries it (R11-7): one animation named `clip`, its
// sampler inputs strictly increasing from 0 to one shared end, and the names of the nodes its
// rotation channels drive.
std::vector<std::string> idle_rotation_nodes(const fs::path& path, const std::string& clip) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(b.size() > 20);
    if (b.size() <= 20) return {};
    uint32_t jlen = 0;
    std::memcpy(&jlen, b.data() + 12, 4);
    const json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
    const uint8_t* bin = b.data() + 20 + jlen + 8;
    const json* anim = nullptr;
    if (j.contains("animations"))
        for (const json& a : j["animations"])
            if (a.value("name", std::string()) == clip) anim = &a;
    CHECK(anim != nullptr);
    if (!anim) return {};
    std::vector<std::string> nodes;
    float end = -1;
    for (const json& s : (*anim)["samplers"]) {
        const json& a = j["accessors"][s["input"].get<size_t>()];
        const json& v = j["bufferViews"][a["bufferView"].get<size_t>()];
        std::vector<float> t(a["count"].get<size_t>());
        std::memcpy(t.data(), bin + v.value("byteOffset", size_t{0}) + a.value("byteOffset", size_t{0}), t.size() * 4);
        CHECK(t.size() >= 2);
        CHECK_EQ(t.front(), 0.0f);
        for (size_t i = 1; i < t.size(); ++i) CHECK(t[i] > t[i - 1]);
        if (end < 0) end = t.back();
        CHECK_EQ(t.back(), end);
    }
    for (const json& ch : (*anim)["channels"])
        if (ch["target"]["path"] == "rotation")
            nodes.push_back(j["nodes"][ch["target"]["node"].get<size_t>()].value("name", std::string()));
    return nodes;
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

} // namespace

// Q35 and T05-F01: animations with a physique and with VRChat's joint folding are exported (never
// refused); the clips are rebased onto the changed skeleton (ripper/clip_rebase.h), so the contract
// holds and no warning fires. (While it did not hold, each export carried one warning naming both.)
CM_TEST(assemble, animations_with_physique_or_folding_are_rebased_without_a_warning) {
    const char* dat = castlemist::test_ripper::real_dat();
    const fs::path dir = fs::temp_directory_path() / "cm_test_assemble_clip_bind";
    fs::remove_all(dir);
    fs::create_directories(dir);

    AssemblyOptions research = idle_clip_options();
    research.research = true;
    research.physique = 4;
    AssemblyReport r = assemble_character(sylvari_idle_manifest(), dat, (dir / "research.glb").string(), research);
    CHECK_EQ(r.error, std::string());
    CHECK(r.ok);
    CHECK_EQ(r.clips.size(), size_t{1});
    CHECK(r.warnings.empty());
    CHECK_EQ(warnings_naming(r, "T05-F01"), size_t{0});
    CHECK(idle_rotation_nodes(dir / "research.glb", r.clips[0].name).size() > 20);

    AssemblyOptions vrchat = idle_clip_options();  // folding and a physique
    vrchat.vrchat = true;
    vrchat.metres = true;
    vrchat.physique = 4;
    r = assemble_character(sylvari_idle_manifest(), dat, (dir / "vrchat_physique.glb").string(), vrchat);
    CHECK(r.ok);
    CHECK(r.warnings.empty());
    CHECK_EQ(r.clips.size(), size_t{1});
    if (r.clips.empty()) return;
    // The rebased joints (Chest under the folded Spine02, the legs under the folded Pelvis) and
    // the ones that kept their tracks all still animate, under their VRChat names.
    const std::vector<std::string> nodes = idle_rotation_nodes(dir / "vrchat_physique.glb", r.clips[0].name);
    for (const char* joint : {"Hips", "Spine", "Chest", "Neck", "Head", "LeftUpperLeg", "RightUpperLeg", "LeftUpperArm",
                              "RightLowerArm", "LeftHand"})
        CHECK(has(nodes, joint));
}
