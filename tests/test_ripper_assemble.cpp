/// @file
/// @brief Live test for whole-character assembly (ripper/assemble.h). Needs a
///        real Gw2.dat in GW2_TEST_DAT; skips without one (ripper_real_data.h).

#include "test_framework.h"

#include "ripper_real_data.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/vrchat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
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

CM_TEST(assemble, selected_beards_keep_their_authored_head_and_jaw_weights) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto check_beard = [&](const char* race, int index, uint32_t file_id, size_t vertices) {
        ch::CharacterManifest m;
        m.race = race;
        m.gender = "Male";
        ch::CharacterLook look;
        look.beard = index;
        AssemblyOptions opt;
        apply_look(opt, look, m.race, m.gender);
        opt.face_morphs = false;
        ModelPreview model;
        const auto rep = assemble_character_model(m, path, model, opt);
        CHECK(rep.ok);
        const auto* beard = part(rep, "beard");
        CHECK(beard != nullptr);
        CHECK_EQ(beard->status, std::string("used"));
        CHECK_EQ(beard->mesh, file_id);
        const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                                       [](const ModelMeshCPU& m) { return m.meshName == "Beard"; });
        CHECK(mesh != model.meshes.end());
        CHECK(mesh->hasSkin);
        CHECK_EQ(mesh->vertices.size(), vertices);

        const auto source = load_model_by_fileid(dat, file_id, false);
        CHECK(source && source->meshes.size() == 1);
        const auto& original = source->meshes.front();
        CHECK_EQ(original.vertices.size(), mesh->vertices.size());
        size_t head = 0, jaw = 0;
        for (size_t v = 0; v < mesh->vertices.size(); ++v) {
            const GVertex& dst = mesh->vertices[v];
            const GVertex& src = original.vertices[v];
            for (int w = 0; w < 4; ++w) {
                CHECK_EQ(dst.bwt[w], src.bwt[w]);
                if (dst.bwt[w] <= 0) continue;
                const auto& joint = model.joints.at(dst.bidx[w]);
                CHECK_EQ(joint.name, source->joints.at(src.bidx[w]).name);
                head += joint.name == "bone:Head";
                jaw += joint.name == "bone:Jaw";
            }
        }
        CHECK(head > 0 && jaw > 0);
        std::printf("%s beard index %d: MODL %u, %zu vertices, %zu Head and %zu Jaw influences\n",
                    race, index, file_id, vertices, head, jaw);
    };
    check_beard("Human", 0, 36674u, 328);
    check_beard("Norn", 14, 3118945u, 422);
}

CM_TEST(assemble, a_helm_hides_the_selected_beard_in_combined_mode) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Human";
    m.gender = "Male";
    m.pieces.push_back(armor("Helm", "Ascalon", 0x109439EC08E61ull));
    AssemblyOptions opt;
    opt.beard = 0;
    opt.face_morphs = false;
    ModelPreview model;
    const auto rep = assemble_character_model(m, dat, model, opt);
    CHECK(rep.ok);
    CHECK(part(rep, "Helm") != nullptr);
    CHECK_EQ(part(rep, "Helm")->status, std::string("used"));
    CHECK(part(rep, "beard") != nullptr);
    CHECK_EQ(part(rep, "beard")->status, std::string("hidden"));
    CHECK(std::none_of(model.meshes.begin(), model.meshes.end(),
                       [](const ModelMeshCPU& m) { return m.meshName == "Beard"; }));
}

CM_TEST(assemble, a_hair_only_helm_keeps_the_beard_in_combined_mode) {
    const char* dat = castlemist::test_ripper::real_dat();
    constexpr uint64_t helm = 9110748380826ull;
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto composite = load_composite(archive);
    CHECK(composite.has_value());
    CHECK_EQ(composite->race("HumanMale")->file_data.at(helm).hide_flags, kHideFlagHair);

    ch::CharacterManifest m;
    m.race = "Human";
    m.gender = "Male";
    m.pieces.push_back(armor("Helm", "Hair-only Helm", helm));
    AssemblyOptions opt;
    opt.beard = 0;
    opt.face_morphs = false;
    ModelPreview model;
    const auto rep = assemble_character_model(m, dat, model, opt);
    CHECK(rep.ok);
    CHECK(part(rep, "Helm") && part(rep, "Helm")->status == "used");
    CHECK(part(rep, "beard") && part(rep, "beard")->status == "used");
    CHECK(std::any_of(model.meshes.begin(), model.meshes.end(),
                      [](const ModelMeshCPU& mesh) { return mesh.meshName == "Beard"; }));
}

CM_TEST(assemble, invalid_beard_indices_are_reported) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Human";
    AssemblyOptions opt;
    opt.face_morphs = false;
    const auto dropped = [&](const char* gender, int index, const char* reason) {
        m.gender = gender;
        opt.beard = index;
        ModelPreview model;
        const auto rep = assemble_character_model(m, dat, model, opt);
        CHECK(rep.ok);
        const auto* beard = part(rep, "beard");
        CHECK(beard != nullptr);
        CHECK_EQ(beard->status, std::string("dropped"));
        CHECK_EQ(beard->reason, std::string(reason));
        CHECK(std::none_of(model.meshes.begin(), model.meshes.end(),
                           [](const ModelMeshCPU& mesh) { return mesh.meshName == "Beard"; }));
    };
    dropped("Male", 99, "index 99 of 24");
    dropped("Male", -7, "index -7 of 24");
    dropped("Female", 0, "index 0 of 0");
}

CM_TEST(assemble, vrchat_body_drives_the_beard_face_keys_under_a_helm) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Bearded Avatar";
    m.race = "Human";
    m.gender = "Male";
    m.pieces.push_back(armor("Helm", "Ascalon", 0x109439EC08E61ull));  // hides both hair and beard
    m.pieces.push_back(armor("Coat", "Test Coat", 113399488994ull));
    AssemblyOptions opt;
    opt.beard = 0;  // hoganfb, with authored jaw weights
    opt.face_morphs = true;
    opt.face_sliders["Jaw Width"] = 0.75f;
    const fs::path dir = fs::temp_directory_path() / "cm_test_assemble_vrchat_beard";
    fs::create_directories(dir);
    // Exercise the GLB, manifest and notes without requiring Blender.
    const VrchatReport r = export_vrchat(m, dat, dir.string(), opt,
                                        {"unused", (dir / "no_blender_script.py").string()});
    CHECK(r.ok);
    CHECK(part(r.assembly, "beard") && part(r.assembly, "beard")->status == "used");
    CHECK(part(r.assembly, "hair") && part(r.assembly, "hair")->status == "used");
    CHECK(part(r.assembly, "body chest") && part(r.assembly, "body chest")->status == "used");
    CHECK(part(r.assembly, "Helm") && part(r.assembly, "Helm")->status == "used");
    CHECK(part(r.assembly, "Coat") && part(r.assembly, "Coat")->status == "used");

    std::ifstream manifest_file(r.avatar_manifest);
    const json face = json::parse(manifest_file).at("face");
    CHECK_EQ(face.at("mesh").get<std::string>(), std::string("Body"));
    const auto visemes = face.at("visemes").get<std::vector<std::string>>();
    CHECK(std::find(visemes.begin(), visemes.end(), "vrc.v_aa") != visemes.end());

    std::ifstream f(r.glb, std::ios::binary);
    const std::vector<uint8_t> glb((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(glb.size() > 28);
    uint32_t json_size = 0;
    std::memcpy(&json_size, glb.data() + 12, sizeof(json_size));
    CHECK(json_size <= glb.size() - 28);
    const json j = json::parse(glb.begin() + 20, glb.begin() + 20 + json_size);
    const auto& nodes = j.at("nodes");
    const auto& body = nodes.at(face.at("gltfNodeIndex").get<size_t>());
    for (const auto& node : nodes)
        CHECK(node.value("name", "").rfind("Beard", 0) != 0);

    const auto& mesh = j["meshes"].at(body.at("mesh").get<size_t>());
    const auto& prim = mesh.at("primitives").at(0);
    const auto& material = j["materials"].at(prim.at("material").get<size_t>());
    CHECK_EQ(material.at("name").get<std::string>(), std::string("BodyAtlas"));
    auto read_floats = [&](size_t index, size_t components) {
        const auto& acc = j["accessors"].at(index);
        const auto& view = j["bufferViews"].at(acc.at("bufferView").get<size_t>());
        CHECK_EQ(acc.at("componentType").get<int>(), 5126);  // FLOAT
        std::vector<float> values(acc.at("count").get<size_t>() * components);
        const size_t offset = 28 + json_size + view.value("byteOffset", size_t{0}) +
                              acc.value("byteOffset", size_t{0});
        CHECK(offset + values.size() * sizeof(float) <= glb.size());
        std::memcpy(values.data(), glb.data() + offset, values.size() * sizeof(float));
        return values;
    };
    const auto uv = read_floats(prim.at("attributes").at("TEXCOORD_1").get<size_t>(), 2);
    std::vector<size_t> beard_vertices;
    for (size_t v = 0; v < uv.size() / 2; ++v)
        if (uv[2 * v] > 3 && uv[2 * v] < 4 && uv[2 * v + 1] > -3 && uv[2 * v + 1] < -2)
            beard_vertices.push_back(v);
    CHECK_EQ(beard_vertices.size(), size_t{328});

    const auto keys = mesh.at("extras").at("targetNames").get<std::vector<std::string>>();
    for (const std::string key : {"Jaw Width+", "vrc.v_aa"}) {
        const auto it = std::find(keys.begin(), keys.end(), key);
        CHECK(it != keys.end());
        const size_t index = static_cast<size_t>(it - keys.begin());
        const auto delta = read_floats(prim.at("targets").at(index).at("POSITION").get<size_t>(), 3);
        auto moves = [&](size_t v) {
            return std::abs(delta[3 * v]) + std::abs(delta[3 * v + 1]) + std::abs(delta[3 * v + 2]) > 1e-7f;
        };
        CHECK(std::any_of(beard_vertices.begin(), beard_vertices.end(), moves));
        bool moves_face = false;
        for (size_t v = 0; v < uv.size() / 2; ++v)
            if (uv[2 * v] > 0 && uv[2 * v] < 1 && uv[2 * v + 1] > 0 && uv[2 * v + 1] < 1 && moves(v))
                moves_face = true;
        CHECK(moves_face);
    }
    std::ifstream notes_file(r.notes);
    const std::string notes((std::istreambuf_iterator<char>(notes_file)), std::istreambuf_iterator<char>());
    CHECK(notes.find("beard geometry = (3,3)") != std::string::npos);
}

CM_TEST(assemble, a_cloth_only_norn_beard_is_bound_to_the_head) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Norn";
    m.gender = "Male";
    AssemblyOptions opt;
    opt.beard = 0;  // santafb
    opt.face_morphs = false;
    ModelPreview model;
    auto rep = assemble_character_model(m, dat, model, opt);
    CHECK(rep.ok);
    const auto* beard = part(rep, "beard");
    CHECK(beard != nullptr);
    CHECK_EQ(beard->mesh, 39593u);
    CHECK_EQ(beard->status, std::string("used"));
    const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                                   [](const ModelMeshCPU& m) { return m.meshName == "Beard"; });
    CHECK(mesh != model.meshes.end());
    CHECK(mesh->hasSkin);
    CHECK_EQ(mesh->vertices.size(), size_t{217});
    for (const GVertex& v : mesh->vertices) {
        CHECK_EQ(v.bwt[0], 1.0f);
        CHECK_EQ(model.joints.at(v.bidx[0]).name, std::string("bone:Head"));
        for (int k = 1; k < 4; ++k) {
            CHECK_EQ(v.bwt[k], 0.0f);
            CHECK_EQ(v.bidx[k], 0u);
        }
    }
}

CM_TEST(assemble, painted_human_beards_use_the_face_mask_without_placeholder_meshes) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Human";
    m.gender = "Male";
    auto atlas = [&](int beard) {
        AssemblyOptions opt;
        opt.beard = beard;
        opt.face_morphs = false;
        ModelPreview model;
        const auto rep = assemble_character_model(m, dat, model, opt);
        CHECK(rep.ok);
        if (beard >= 0) {
            CHECK(part(rep, "beard") != nullptr);
            CHECK_EQ(part(rep, "beard")->status, std::string("used"));
            CHECK_EQ(part(rep, "beard")->reason, std::string("face layer only (placeholder geometry)"));
            CHECK(std::none_of(model.meshes.begin(), model.meshes.end(),
                               [](const ModelMeshCPU& mesh) { return mesh.meshName == "Beard"; }));
        }
        const auto mat = std::find_if(model.materials.begin(), model.materials.end(),
                                      [](const ModelMaterialCPU& m) { return m.materialName == "CharacterAtlas"; });
        CHECK(mat != model.materials.end());
        auto& texture = model.textures.at(mat->diffuseTex);
        CHECK_EQ(texture.width, 1024);
        CHECK_EQ(texture.height, 1024);
        return std::move(texture.rgba);
    };
    const auto clean = atlas(-1);
    auto pixel = [](const std::vector<uint8_t>& rgba, size_t x, size_t y) {
        const uint8_t* p = rgba.data() + (y * 1024 + x) * 4;
        return std::array<uint8_t, 4>{p[0], p[1], p[2], p[3]};
    };
    // Four triangles in the beard slot, then eight quads with UVs in the coat slot.
    for (int beard : {2, 3, 4, 5, 6, 7, 8, 9, 10, 13, 22, 23}) {
        const auto painted = atlas(beard);
        for (size_t y = 520; y < 1016; ++y) {
            const size_t start = (y * 1024 + 8) * 4;
            CHECK(std::equal(clean.data() + start, clean.data() + start + 368 * 4,
                             painted.data() + start));
        }
        if (beard == 2) {  // gogofb: chin in the mask, cheek outside it
            CHECK(pixel(clean, 607, 715) == (std::array<uint8_t, 4>{140, 98, 74, 255}));
            CHECK(pixel(painted, 607, 715) == (std::array<uint8_t, 4>{107, 63, 41, 255}));
            // The beard texture has alpha 137 here, but the cut mask is zero.
            CHECK(pixel(painted, 477, 545) == pixel(clean, 477, 545));
        }
        if (beard == 6) {  // stubbledfb: the quad is skipped, its chin texture stays
            CHECK(pixel(clean, 564, 684) == (std::array<uint8_t, 4>{150, 109, 82, 255}));
            CHECK(pixel(painted, 564, 684) == (std::array<uint8_t, 4>{134, 95, 71, 255}));
        }
    }
}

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

// ---- Character Ripper looks (2026-12-19: owner's 0.6.0 report) ----------------------------

namespace {

// Of the pixels a thumbnail draws (not its background), the share that is near black.
double black_share(const ImageRgba& img) {
    const ThumbnailView v;
    size_t drawn = 0, black = 0;
    for (size_t i = 0; i + 3 < img.px.size(); i += 4) {
        int d = 0;
        for (int c = 0; c < 3; ++c) d += std::abs(int(img.px[i + c]) - int(v.background[static_cast<size_t>(c)]));
        if (d <= 6) continue;
        ++drawn;
        black += img.px[i] + img.px[i + 1] + img.px[i + 2] < 40;
    }
    return drawn ? double(black) / double(drawn) : 0.0;
}

// The mean absolute RGB difference of two same-size images, over pixels either has opaque. Images of different
// sizes fail the test (a huge "difference" would pass every lower bound).
double mean_diff(const ModelTextureCPU& a, const ModelTextureCPU& b) {
    CHECK_EQ(a.width, b.width);
    CHECK_EQ(a.height, b.height);
    CHECK_EQ(a.rgba.size(), b.rgba.size());
    double sum = 0;
    size_t n = 0;
    for (size_t i = 0; i + 3 < a.rgba.size(); i += 4) {
        if (a.rgba[i + 3] < 64 && b.rgba[i + 3] < 64) continue;
        for (int c = 0; c < 3; ++c) sum += std::abs(int(a.rgba[i + c]) - int(b.rgba[i + c]));
        ++n;
    }
    return n ? sum / double(n * 3) : 0.0;
}

// The diffuse texture the body meshes sample (the character atlas). Fails the test when there is none.
const ModelTextureCPU& body_atlas(const ModelPreview& m) {
    for (const ModelMeshCPU& mesh : m.meshes)
        if (mesh.meshName == "Body" && mesh.materialIndex < m.materials.size()) {
            const int t = m.materials[mesh.materialIndex].diffuseTex;
            if (t >= 0 && static_cast<size_t>(t) < m.textures.size()) return m.textures[static_cast<size_t>(t)];
        }
    ::castlemist::test::fail(__FILE__, __LINE__, "no Body mesh with a diffuse texture");
}

// Drawn (not background) pixels of a thumbnail: their share of the whole tile.
double drawn_share(const ImageRgba& img) {
    const ThumbnailView v;
    size_t drawn = 0;
    for (size_t i = 0; i + 3 < img.px.size(); i += 4) {
        int d = 0;
        for (size_t c = 0; c < 3; ++c) d += std::abs(int(img.px[i + c]) - int(v.background[c]));
        drawn += d > 6;
    }
    return img.px.empty() ? 0.0 : double(drawn) / double(img.px.size() / 4);
}

// The mean absolute RGB difference of two same-size thumbnails over the face's box (the middle third across,
// 40-75% down). Different sizes fail the test.
double face_box_diff(const ImageRgba& a, const ImageRgba& b) {
    CHECK_EQ(a.w, b.w);
    CHECK_EQ(a.h, b.h);
    CHECK_EQ(a.px.size(), b.px.size());
    double sum = 0;
    size_t n = 0;
    for (int y = a.h * 8 / 20; y < a.h * 15 / 20; ++y)
        for (int x = a.w / 3; x < a.w * 2 / 3; ++x) {
            const size_t i = (static_cast<size_t>(y) * a.w + x) * 4;
            for (size_t c = 0; c < 3; ++c) sum += std::abs(int(a.px[i + c]) - int(b.px[i + c]));
            ++n;
        }
    return n ? sum / double(n * 3) : 0.0;
}

ModelPreview bare(const char* race, const char* gender, const AssemblyOptions& base, AssemblyReport* out = nullptr) {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = gender;
    AssemblyOptions opt = base;
    opt.face_morphs = false;
    opt.weapons = WeaponPlacement::None;
    ModelPreview model;
    AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    if (out) *out = rep;
    return model;
}

} // namespace

// What the face test asks of a face tile, against `control`: the same head, atlas, view and framing with the
// face's triangles not drawn.
struct FaceTile {
    double drawn, diff, black;
    bool ok() const { return drawn > 0.1 && diff > 8.0 && black < 0.15; }
};
FaceTile face_tile(const ImageRgba& tile, const ImageRgba& control) {
    return {drawn_share(tile), face_box_diff(tile, control), black_share(tile)};
}

CM_TEST(assemble, no_face_thumbnail_is_drawn_black) {
    // 18 of 23 Asura male faces, Norn female faces 4/7/13 and Charr male face 16 drew their face meshes from the
    // black part of their texture: the atlas anchor landed 128 px too high (seam vertices just above the face
    // slot) or at (0,0) (own-textured meshes counted). The same atlas feeds the export and the preview.
    // A face must also be there: not empty, and not a head of hair with nothing inside. A crossed-out tile only
    // for a face the build drops (Human female 47 and 63: "no model in this Gw2.dat", 2026-12-20 archive).
    // Every pair is checked before the test fails, so one run names every pair that broke.
    // Each tile's control is that tile's own head with the face's triangles not drawn: the same vertices (so the
    // same framing) and the same atlas. A separate faceless head was framed differently, and the change of frame
    // alone passed faces that drew nothing (2026-12-20 re-check).
    const char* dat = castlemist::test_ripper::real_dat();
    struct Race { const char* race; const char* gender; };
    const Race races[] = {{"Asura", "Male"},  {"Asura", "Female"}, {"Norn", "Male"},    {"Norn", "Female"},
                          {"Charr", "Male"},  {"Charr", "Female"}, {"Human", "Male"},   {"Human", "Female"},
                          {"Sylvari", "Male"}, {"Sylvari", "Female"}};
    std::vector<std::string> bad;
    size_t mapped = 0, headed = 0;  // headed: controls only the face box difference tells from a face
    for (const Race& r : races) {
        ch::CharacterManifest m;
        m.race = r.race;
        m.gender = r.gender;
        std::string err;
        std::vector<ImageRgba> controls;
        const std::vector<ImageRgba> faces =
            look_thumbnails(m, dat, LookPart::Face, AssemblyOptions{}, 64, &err, &controls);
        CHECK(!faces.empty());
        CHECK(err.empty());
        CHECK_EQ(controls.size(), faces.size());
        const ImageRgba missing = missing_thumbnail(64);
        size_t crossed_out = 0;
        for (size_t i = 0; i < faces.size(); ++i) {
            if (faces[i].px == missing.px) {
                // Crossed out: only for a face the build drops (no model in the archive), and said so.
                CHECK(controls[i].px == missing.px);
                AssemblyOptions opt;
                opt.face = static_cast<int>(i);
                AssemblyReport rep;
                bare(r.race, r.gender, opt, &rep);
                const AssemblyPart* face = part(rep, "face");
                std::printf("%s %s face %zu: crossed out, build says %s (%s)\n", r.race, r.gender, i + 1,
                            face ? face->status.c_str() : "nothing", face ? face->reason.c_str() : "");
                CHECK(face != nullptr);
                CHECK_EQ(face->status, std::string("dropped"));
                ++crossed_out;
                continue;
            }
            ++mapped;
            // The control is a face with its vertices and no triangles: never a face, even where it draws a head
            // (hair, ears) that only the box difference rejects.
            CHECK_EQ(controls[i].w, 64);
            const FaceTile c = face_tile(controls[i], controls[i]);
            CHECK(!c.ok());
            headed += c.drawn > 0.1 && c.black < 0.15;
            // Every real face: drawn 0.18+, box change 16.8 or more (Asura male 4 and 9), black 0.09 or less
            // (2026-12-20 archive).
            const FaceTile t = face_tile(faces[i], controls[i]);
            std::printf("%s %s face %zu: drawn %.2f, face box change %.1f, black %.2f\n", r.race, r.gender, i + 1,
                        t.drawn, t.diff, t.black);
            if (!t.ok()) bad.push_back(std::string(r.race) + " " + r.gender + " face " + std::to_string(i + 1));
        }
        CHECK(crossed_out * 10 < faces.size());   // nearly every face has a model
    }
    for (const std::string& b : bad) std::printf("not a face: %s\n", b.c_str());
    std::printf("%zu mapped faces, %zu controls with a head drawn\n", mapped, headed);
    CHECK_EQ(bad.size(), size_t{0});
    CHECK(mapped >= 250);
}

CM_TEST(assemble, a_pattern_with_its_colour_left_at_default_still_shows) {
    // The pattern rode on its colour: with the colour at "default" (or no content map) it drew nothing on any race.
    for (const char* race : {"Norn", "Human"}) {
        AssemblyOptions plain, patterned;
        patterned.pattern = 0;
        const ModelPreview a = bare(race, "Male", plain), b = bare(race, "Male", patterned);
        const double d = mean_diff(body_atlas(a), body_atlas(b));
        std::printf("%s male pattern 1, default colour: mean change %.2f\n", race, d);
        CHECK(d > 0.5);
    }
}

CM_TEST(assemble, skin_colour_changes_the_atlas) {
    AssemblyOptions plain, tinted;
    tinted.skin_tint = ch::DyeShift{-30.0f, 1.0f, 30.0f, 1.2f, 0.8f};
    const ModelPreview a = bare("Human", "Female", plain), b = bare("Human", "Female", tinted);
    CHECK(mean_diff(body_atlas(a), body_atlas(b)) > 2.0);
}

CM_TEST(assemble, glow_intensity_shows_in_the_preview_diffuse) {
    // The preview draws no emissive textures, so the glow slider did nothing there; glow_into_diffuse puts it on.
    AssemblyOptions dim, bright;
    dim.pattern = bright.pattern = 0;
    dim.glow_rgb = bright.glow_rgb = std::array<uint8_t, 3>{40, 255, 120};
    dim.glow_intensity = 0.1f;
    bright.glow_intensity = 1.0f;
    ModelPreview a = bare("Sylvari", "Female", dim), b = bare("Sylvari", "Female", bright);
    CHECK(glow_into_diffuse(a) > 0);
    CHECK(glow_into_diffuse(b) > 0);
    CHECK(mean_diff(body_atlas(a), body_atlas(b)) > 1.0);
}

CM_TEST(assemble, a_hair_style_with_no_model_is_reported_and_crossed_out) {
    // NornFemale hair 23-26 (otiliaha, isaha, ponyflowrha, cristyha) have no FileData in any race: picking one
    // made the head bald with nothing said.
    AssemblyOptions opt;
    opt.hair = 22;
    AssemblyReport rep;
    bare("Norn", "Female", opt, &rep);
    const AssemblyPart* hair = part(rep, "hair");
    CHECK(hair != nullptr);
    CHECK_EQ(hair->status, std::string("dropped"));
    ch::CharacterManifest m;
    m.race = "Norn";
    m.gender = "Female";
    const auto thumbs = look_thumbnails(m, castlemist::test_ripper::real_dat(), LookPart::Hair, AssemblyOptions{}, 48);
    CHECK(thumbs.size() > 25);
    CHECK(thumbs[22].px == missing_thumbnail(48).px);
    CHECK(thumbs[0].px != missing_thumbnail(48).px);
}
