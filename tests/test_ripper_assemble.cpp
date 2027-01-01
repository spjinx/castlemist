/// @file
/// @brief Live test for whole-character assembly (ripper/assemble.h). Needs a
///        real Gw2.dat in GW2_TEST_DAT; skips without one (ripper_real_data.h).

#include "test_framework.h"

#include "internal.h"
#include "ripper_real_data.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/sky_project.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/piece_export.h"
#include "castlemist/ripper/skeleton_merge.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/vrchat.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <optional>
#include <string>
#include <thread>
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
    opt.hide_covered_body = true;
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

// Bit 15 of a helm's hideFlags leaves the ears out in the in-game look; a helm with the hair bit alone keeps them, and
// a file with the whole body has them under any helm.
CM_TEST(assemble, a_helm_hides_the_ears_its_flags_name) {
    const char* dat = castlemist::test_ripper::real_dat();
    constexpr uint64_t closed = 0x4250C7B0F471241ull, open = 0x109A050573C61ull;
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto composite = load_composite(archive);
    CHECK(composite.has_value());
    const auto& pieces = composite->race("CharrFemale")->file_data;
    CHECK_EQ(pieces.at(closed).hide_flags, kHideFlagHair | kHideFlagEars);
    CHECK_EQ(pieces.at(open).hide_flags, kHideFlagHair);
    const auto ears = [&](uint64_t helm, bool whole_body) {
        ch::CharacterManifest m;
        m.race = "Charr";
        m.gender = "Female";
        m.pieces.push_back(armor("Helm", "Helm", helm));
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.vrchat = whole_body;
        opt.hide_covered_body = !whole_body;
        ModelPreview model;
        const auto rep = assemble_character_model(m, dat, model, opt);
        CHECK(rep.ok);
        CHECK(part(rep, "Helm") && part(rep, "Helm")->status == "used");
        CHECK(part(rep, "ears") != nullptr);
        return part(rep, "ears")->status;
    };
    CHECK_EQ(ears(closed, false), std::string("hidden"));
    CHECK(ears(open, false) != "hidden");
    CHECK(ears(closed, true) != "hidden");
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

CM_TEST(assemble, a_cloth_only_norn_beard_follows_the_head_and_jaw) {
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
    std::map<std::string, float> use;
    for (const GVertex& v : mesh->vertices)
        for (int k = 0; k < 4; ++k) if (v.bwt[k] > 0) use[model.joints.at(v.bidx[k]).name] += v.bwt[k];
    // 2026-12-21: the file's own weights. The beard moves with the jaw and the face bones, as
    // every other beard does; it used to be pinned whole to the head.
    for (const GVertex& v : mesh->vertices) CHECK_NEAR(v.bwt[0] + v.bwt[1] + v.bwt[2] + v.bwt[3], 1.0f, 1e-4f);
    CHECK(use["bone:Head"] > 90.0f);
    CHECK(use["bone:Jaw"] > 40.0f);
    CHECK(use["bone:Chin"] > 1.0f);
    CHECK(rep.warnings.empty());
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
    AssemblyOptions opt;
    opt.hide_covered_body = true;
    AssemblyReport r = assemble_character(m, dat, out.string(), opt);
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

// The Ripper's preview: armor off and on again changes the part list, and the body's meshes are there both
// times -- under armor marked for the view's UV discard, bare otherwise. An export with "Hide body under armor"
// leaves them out.
CM_TEST(assemble, preview_armor_off_and_on_changes_the_parts_and_keeps_the_body) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest worn;
    worn.name = "Test Character";
    worn.race = "Sylvari";
    worn.gender = "Female";
    ch::CharacterManifest bare = worn;
    worn.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    worn.pieces.push_back(armor("Leggings", "Chainmail Leggings", 0x0031220DA8E48503ull));
    AssemblyOptions opt;
    opt.keep_covered_body = true;
    opt.face_morphs = false;

    struct Body {
        size_t meshes = 0, vertices = 0, discarded = 0;
        size_t under = 0, under_discarded = 0;  // the undergarments: kept under armor too, on tile (1,1)
    };
    const auto body = [](const ModelPreview& m) {
        Body b;
        for (const ModelMeshCPU& mesh : m.meshes) {
            if (mesh.meshName == "Undergarments") {
                ++b.under;
                b.under_discarded += mesh.uvDiscarded;
                if (mesh.uvDiscarded)
                    for (const GVertex& v : mesh.vertices)
                        CHECK(v.uv1[0][0] > 1.0f && v.uv1[0][0] < 2.0f && v.uv1[0][1] > -1.0f && v.uv1[0][1] < 0.0f);
                continue;
            }
            if (mesh.meshName != "Body") {
                CHECK(!mesh.uvDiscarded);
                continue;
            }
            ++b.meshes;
            b.vertices += mesh.vertices.size();
            b.discarded += mesh.uvDiscarded;
            if (!mesh.uvDiscarded) continue;
            for (const GVertex& v : mesh.vertices)   // the chest's tile (1,0) or the legs' (2,0)
                CHECK(v.uv1[0][0] > 1.0f && v.uv1[0][0] < 3.0f && v.uv1[0][1] > 0.0f && v.uv1[0][1] < 1.0f);
        }
        return b;
    };
    ModelPreview on, off, again, exported;
    const AssemblyReport r_on = assemble_character_model(worn, dat, on, opt);
    const AssemblyReport r_off = assemble_character_model(bare, dat, off, opt);
    const AssemblyReport r_again = assemble_character_model(worn, dat, again, opt);
    CHECK(r_on.ok && r_off.ok && r_again.ok);

    CHECK(part(r_on, "Coat") && part(r_on, "Leggings"));
    CHECK(!part(r_off, "Coat") && !part(r_off, "Leggings"));
    CHECK_EQ(part(r_on, "body chest")->status, std::string("hidden"));
    CHECK_EQ(part(r_off, "body chest")->status, std::string("hidden"));
    // Bare: the underwear stands in for the chest and the legs, and has skin of its own; the hands stay.
    CHECK_EQ(part(r_off, "body legs")->reason, std::string("under the underwear (mesh kept, UV discard)"));
    CHECK_EQ(part(r_off, "body hands")->status, std::string("used"));
    CHECK_EQ(r_again.parts.size(), r_on.parts.size());

    const Body b_on = body(on), b_off = body(off), b_again = body(again);
    CHECK(b_on.discarded >= 2);
    CHECK(b_off.discarded >= 2);
    CHECK_EQ(b_on.meshes, b_off.meshes);
    CHECK_EQ(b_on.vertices, b_off.vertices);
    CHECK_EQ(b_again.meshes, b_on.meshes);
    CHECK_EQ(b_again.discarded, b_on.discarded);
    // 2026-12-21: the top and bottom undergarments stay under the coat and leggings, to be discarded.
    CHECK(b_off.under >= 2 && b_off.under_discarded == 0);
    CHECK_EQ(b_on.under, b_off.under);
    CHECK_EQ(b_on.under_discarded, b_on.under);
    CHECK(part(r_on, "undergarment top") && part(r_on, "undergarment top")->status == "hidden");

    opt.keep_covered_body = false;   // the export with "Hide body under armor"
    opt.hide_covered_body = true;
    CHECK(assemble_character_model(worn, dat, exported, opt).ok);
    CHECK_EQ(body(exported).meshes, b_on.meshes - b_on.discarded);
    CHECK_EQ(body(exported).under, size_t{0});
    CHECK(assemble_character_model(bare, dat, exported, opt).ok);   // under the underwear it stays, on its UV tile
    CHECK_EQ(body(exported).meshes, b_off.meshes);
    CHECK_EQ(body(exported).discarded, b_off.discarded);
}

// A whole-body coat, an outfit's (the hideFlags of chest, feet, hands and legs), drops no body mesh:
// all four are there, on their UV tiles: marked for the discard in the preview, named and in view in the file.
CM_TEST(assemble, a_whole_body_coat_keeps_the_four_body_meshes) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Human";
    m.gender = "Female";
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto composite = load_composite(archive);
    CHECK(composite.has_value());
    for (const auto& fd : composite->race("HumanFemale")->file_data_entries)
        if (m.pieces.empty() && fd.type == 9 && fd.mesh_base && (fd.hide_flags & 0x7800) == 0x7800)
            m.pieces.push_back(armor("Coat", "whole-body coat", fd.token));
    CHECK(!m.pieces.empty());
    for (const bool preview : {false, true}) {
        AssemblyOptions opt;
        opt.keep_covered_body = preview;
        ModelPreview model;
        const AssemblyReport r = assemble_character_model(m, dat, model, opt);
        CHECK(r.ok);
        std::set<std::pair<int, int>> tiles;
        for (const ModelMeshCPU& mesh : model.meshes)
            if (mesh.meshName.rfind("Body", 0) == 0 && mesh.uvDiscarded == preview && !mesh.vertices.empty()) {
                CHECK(mesh.partNote.has_value() && mesh.partNote->coveredBy == "Coat");
                tiles.insert({static_cast<int>(std::floor(mesh.vertices[0].uv1[0][0])), static_cast<int>(std::floor(mesh.vertices[0].uv1[0][1]))});
            }
        CHECK(tiles == (std::set<std::pair<int, int>>{{1, 0}, {2, 0}, {3, 0}, {0, -1}}));   // chest, legs, hands, feet
        for (const char* name : {"body chest", "body feet", "body hands", "body legs"}) {
            CHECK(part(r, name) != nullptr);
            if (part(r, name)) CHECK_EQ(part(r, name)->reason, std::string(preview ? "under the Coat (mesh kept, UV discard)"
                                                                           : "whole in the file; in game it is under the Coat"));
        }
    }
}

// A helm's paint on the face (the demon masquerade mask is nothing but that; the Mad Prince's horns) is an NPC's look:
// a character's face stays its own, in the views and in the files.
CM_TEST(assemble, a_worn_helm_does_not_paint_a_characters_face) {
    const char* dat = castlemist::test_ripper::real_dat();
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto composite = load_composite(archive);
    CHECK(composite.has_value());
    // The atlas's colours where the face's own mesh reads it.
    const auto face = [&](const char* gender, uint64_t helm, bool painted) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = gender;
        if (helm) m.pieces.push_back(armor("Helm", "helm", helm));
        AssemblyOptions opt;
        opt.painted_skin = painted;
        opt.hide_covered_body = true;   // one atlas; the file with the whole body has the paint on a material of its own
        opt.face_morphs = false;
        ModelPreview model;
        CHECK(assemble_character_model(m, dat, model, opt).ok);
        const ModelTextureCPU* atlas = nullptr;
        for (const ModelTextureCPU& t : model.textures)
            if (t.fileId == 0 && !t.isNormal && t.width == 1024 && t.height == 1024 && !atlas) atlas = &t;
        const auto* race = composite->race(std::string("Human") + gender);
        const auto& fd = race->file_data.at(race->faces[0]);
        const auto own = load_model_by_fileid(archive, fd.mesh_base, false);
        std::vector<uint8_t> out;
        CHECK(atlas && own);
        if (!atlas || !own) return out;
        for (const ModelMeshCPU& mesh : own->meshes)
            for (const GVertex& v : mesh.vertices) {
                const int x = std::min(1023, static_cast<int>(wrap_uv(v.u) * 1024)), y = std::min(1023, static_cast<int>(wrap_uv(v.v) * 1024));
                const uint8_t* p = &atlas->rgba[(static_cast<size_t>(y) * 1024 + static_cast<size_t>(x)) * 4];
                out.insert(out.end(), p, p + 3);
            }
        return out;
    };
    const auto changed = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        CHECK_EQ(a.size(), b.size());
        size_t n = 0;
        for (size_t i = 0; i + 2 < a.size() && i + 2 < b.size(); i += 3)
            n += std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]) > 6;
        return a.empty() ? size_t{0} : 1000 * n / (a.size() / 3);
    };
    for (const auto& [gender, name] : {std::pair{"Female", "demonmasquih"}, std::pair{"Female", "onimaskmih"},
                                        std::pair{"Male", "madprinceih"}, std::pair{"Male", "harbingmih"}}) {
        uint64_t named = 0, helm = 0;   // five bits a letter; the top ones are no part of the name
        for (size_t i = 0; name[i]; ++i) named |= static_cast<uint64_t>(name[i] - 'a' + 1) << (5 * i);
        for (const auto& [t, fd] : composite->race(std::string("Human") + gender)->file_data)
            if ((t & 0x0FFFFFFFFFFFFFFFull) == named) helm = t;
        CHECK(helm != 0);
        const std::vector<uint8_t> bare = face(gender, 0, false);
        const size_t character = changed(bare, face(gender, helm, false)), npc = changed(bare, face(gender, helm, true));
        std::printf("  %s %s: %zu of 1000 face texels painted, an NPC's %zu\n", gender, name, character, npc);
        CHECK(character <= 5);
        CHECK(npc >= 20);
    }
}

// What Game 1:1 paints of a helm on a character's face (ArmorPreviewTextures::skin_layer): the art the helm's own
// meshes read there, and nothing of a mask that is only paint.
CM_TEST(assemble, a_helms_own_art_on_the_face_comes_as_a_layer) {
    const char* dat = castlemist::test_ripper::real_dat();
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto comp = load_composite(archive);
    CHECK(comp.has_value());
    const auto* race = comp->race("HumanMale");
    const uint32_t body = race->file_data.at(race->skin_styles[0][0]).mesh_base;
    const auto texels = [&](const char* name, uint32_t with) {
        uint64_t named = 0;
        for (size_t i = 0; name[i]; ++i) named |= static_cast<uint64_t>(name[i] - 'a' + 1) << (5 * i);
        const castlemist::composite::CompositeFileData* fd = nullptr;
        for (const auto& [t, f] : race->file_data)
            if ((t & 0x0FFFFFFFFFFFFFFFull) == named) fd = &f;
        CHECK(fd != nullptr);
        const auto model = load_model_by_fileid(archive, fd->mesh_base, false);
        CHECK(model != nullptr);
        const auto tex = build_part_preview(archive, get_by_base_id(archive, fd->mesh_base) - 1, *model, default_preview_dyes(), std::nullopt, with);
        CHECK(tex.has_value());
        size_t n = 0;
        if (tex->skin_layer)
            for (const castlemist::composite::BlitRect& r : slot_rects(comp->blit_sets[fd->blit_set], kFaceSlot))
                for (uint32_t y = r.y0; y < r.y1; ++y)
                    for (uint32_t x = r.x0; x < r.x1; ++x) n += tex->skin_layer->rgba[(size_t{y} * 1024 + x) * 4 + 3] > 0;
        std::printf("  %s: %zu texels of the face\n", name, n);
        return n;
    };
    CHECK(texels("shathih", body) > 200);
    CHECK_EQ(texels("rlhelmhih", body), size_t{0});   // its flames have UVs there, but read no atlas
    CHECK_EQ(texels("shathih", 0), size_t{0});   // its own cannot be told from the skin
    CHECK_EQ(texels("madprinceih", body), size_t{0});
}

// Balthazar's outfit covers the hands and a charr's feet with burnt, near-black skin of its own, solid at alpha 128:
// blended by that alpha it let half of the character's skin through, a pale pink.
CM_TEST(assemble, an_outfits_own_hands_let_no_skin_through) {
    const char* dat = castlemist::test_ripper::real_dat();
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto comp = load_composite(archive);
    CHECK(comp.has_value());
    const auto hands = [&](const char* race, const char* gender, uint32_t coat, castlemist::composite::BlitRect r) {
        ch::CharacterManifest m;
        m.race = race;
        m.gender = gender;
        for (const auto& [token, fd] : comp->race(m.race + m.gender)->file_data)
            if (fd.mesh_base == coat) m.pieces.push_back(armor("Coat", "balthazar", token));
        CHECK_EQ(m.pieces.size(), size_t{1});
        ModelPreview model;
        CHECK(assemble_character_model(m, dat, model).ok);
        for (const ModelTextureCPU& t : model.textures) {
            if (t.isNormal || t.width != 1024 || t.height != 1024) continue;
            size_t sum = 0, n = 0;
            for (uint32_t y = r.y0 + 8; y < r.y1 - 8; ++y)
                for (uint32_t x = r.x0 + 8; x < r.x1 - 8; ++x, ++n) {
                    const uint8_t* c = &t.rgba[(size_t{y} * 1024 + x) * 4];
                    sum += (c[0] + c[1] + c[2]) / 3;
                }
            std::printf("  %s%s: hands at %zu of 255\n", race, gender, sum / n);
            return sum / n;
        }
        return size_t{255};
    };
    CHECK(hands("Human", "Female", 951298, {896, 960, 1024, 1024}) < 45);
    CHECK(hands("Charr", "Male", 951259, {704, 896, 896, 1024}) < 45);
}

// The underwear's texture is filler over the skin (white on a human man's calves), and hair dyed black is still
// painted: neither may change where or what the atlas shows.
CM_TEST(assemble, underwear_and_black_hair_leave_the_atlas_right) {
    const char* dat = castlemist::test_ripper::real_dat();
    const auto atlas = [&](const char* gender, const AssemblyOptions& opt) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = gender;
        ModelPreview model;
        CHECK(assemble_character_model(m, dat, model, opt).ok);
        for (const ModelTextureCPU& t : model.textures)
            if (!t.isNormal && t.width == 1024 && t.height == 1024) return t.rgba;
        return std::vector<uint8_t>{};
    };
    AssemblyOptions opt;
    opt.hair = 1;
    opt.face_morphs = false;
    const auto man = atlas("Male", opt);
    CHECK_EQ(man.size(), size_t{1024} * 1024 * 4);
    size_t white = 0;
    for (size_t y = 768; y < 896; ++y)   // the calves (slot 15's second rect)
        for (size_t x = 896; x < 1024; ++x) {
            const uint8_t* p = &man[(y * 1024 + x) * 4];
            white += p[0] > 235 && p[1] > 235 && p[2] > 235;
        }
    CHECK_EQ(white, size_t{0});

    const auto plain = atlas("Female", opt);
    opt.hair_tint = opt.hair_tint2 = ch::DyeShift{-46, 0.7578125f, 257, 0.140625f, 1.5234375f};
    const auto black = atlas("Female", opt);
    size_t moved = 0, dyed = 0;
    for (size_t y = 0; y < 256; ++y)   // the hair's rects
        for (size_t x = 0; x < 512; ++x) {
            const size_t at = (y * 1024 + x) * 4;
            moved += plain[at + 3] != black[at + 3];
            dyed += plain[at] != black[at];
        }
    CHECK_EQ(moved, size_t{0});
    CHECK(dyed > 10000);
}

// The game names a skin for each body type: another one than the first is other muscles, not another body.
CM_TEST(assemble, a_body_type_brings_its_muscles) {
    const char* dat = castlemist::test_ripper::real_dat();
    const auto types = [&](const char* race, const char* gender) {
        ch::CharacterManifest m;
        m.race = race;
        m.gender = gender;
        return body_types(m, dat);
    };
    // Every size once, then the ones there are with a second skin too.
    const std::vector<BodyType> man = types("Human", "Male"), sylvari = types("Sylvari", "Female");
    CHECK_EQ(sylvari.size(), size_t{12});
    CHECK(sylvari[5] == (BodyType{5, -1}));
    CHECK_EQ(std::count_if(sylvari.begin(), sylvari.end(), [](const BodyType& t) { return t.skin_style == 1; }), 6);
    CHECK_EQ(std::count_if(man.begin(), man.end(), [](const BodyType& t) { return t.skin_style == 3; }), 2);

    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto comp = load_composite(archive);
    CHECK(comp.has_value());
    const auto& sizes = comp->race("HumanMale")->body_bone_scale_files;
    const auto size_of = [&](const char* name) { return static_cast<int>(std::find(sizes.begin(), sizes.end(), name) - sizes.begin()); };
    const auto picture = [&](int physique, int style) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = "Male";
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.physique = physique;
        opt.skin_style = style;
        ModelPreview model;
        CHECK(assemble_character_model(m, dat, model, opt).ok);
        std::vector<uint8_t> out;
        for (const ModelTextureCPU& t : model.textures)
            if (t.width == 1024 && t.height == 1024) out.insert(out.end(), t.rgba.begin(), t.rgba.end());
        CHECK(!out.empty());
        return out;
    };
    const int hero = size_of("Hero"), average = size_of("Average");
    CHECK(picture(hero, -1) == picture(hero, 2));
    CHECK(picture(hero, -1) != picture(hero, 0));
    CHECK(picture(average, -1) == picture(average, 0));
}

// Shader mode on the assembled character: every part's own game material, its atlas samplers on one atlas that keeps
// the textures' alpha, and nothing of it without the option.
CM_TEST(assemble, preview_parts_keep_their_game_materials_on_the_atlas) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    AssemblyOptions opt;
    opt.keep_covered_body = opt.game_materials = true;
    opt.face_morphs = false;
    ModelPreview model;
    CHECK(assemble_character_model(m, dat, model, opt).ok);
    std::map<uint32_t, const GameMaterial*> game;
    for (const GameMaterial& g : model.gameMaterials) game[g.index] = &g;
    CHECK_EQ(game.size(), model.gameMaterials.size());   // no two parts share an index
    for (size_t i = 0; i < model.materials.size(); ++i) CHECK_EQ(size_t(model.materials[i].index), i);
    std::set<int> atlases;
    size_t drawn = 0;
    for (const ModelMeshCPU& mesh : model.meshes) {
        const auto it = game.find(mesh.materialIndex);
        CHECK(it != game.end());
        if (it == game.end()) continue;
        drawn += it->second->ok;
        for (const GameSamplerCPU& s : it->second->samplers) {
            CHECK_EQ(s.atlas, 0);   // none left waiting for the runtime atlas
            CHECK(s.gameTex < static_cast<int>(model.textures.size()));
            if (s.gameTex >= 0 && s.role == "diffuse" && model.textures[size_t(s.gameTex)].width == 1024)
                atlases.insert(s.gameTex);
        }
        CHECK(model.materials[mesh.materialIndex].diffuseTex >= 0);   // Full mode has the atlas as before
    }
    CHECK_EQ(drawn, model.meshes.size());
    CHECK_EQ(atlases.size(), size_t{1});
    // The shine in the alpha, which the exports' atlas makes opaque.
    size_t partial = 0;
    if (!atlases.empty()) {
        const ModelTextureCPU& atlas = model.textures[size_t(*atlases.begin())];
        for (size_t i = 3; i < atlas.rgba.size(); i += 4) partial += atlas.rgba[i] > 16 && atlas.rgba[i] < 250;
    }
    CHECK(partial > 1000);

    ModelPreview plain;
    opt.game_materials = false;
    CHECK(assemble_character_model(m, dat, plain, opt).ok);
    CHECK(plain.gameMaterials.empty());
}

// Drawn by the game's shaders, a cape was wide grey planks and a greatsword a few black scraps (2026-12-31).
CM_TEST(assemble, a_back_item_and_a_weapon_keep_their_own_game_materials) {
    ch::CharacterManifest m;
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    ch::ManifestPiece back;
    back.slot = "Backpack";
    back.skin_id = 11400;
    back.skin_type = "Back";
    back.file_ids = {3023839};
    back.status = ch::PieceStatus::Ok;
    m.pieces.push_back(back);
    ch::ManifestPiece sword;
    sword.slot = "WeaponA1";
    sword.skin_id = 8550;
    sword.skin_type = "Weapon";
    sword.file_ids = {2075642};
    sword.status = ch::PieceStatus::Ok;
    m.pieces.push_back(sword);
    AssemblyOptions opt;
    opt.keep_covered_body = opt.game_materials = true;
    opt.face_morphs = false;
    ModelPreview model;
    CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt).ok);
    for (size_t i = 0; i < model.gameMaterials.size(); ++i) CHECK_EQ(size_t(model.gameMaterials[i].index), i);
    size_t worn = 0;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if ((mesh.meshName != "Backpack" && mesh.meshName != "WeaponA1") || mesh.materialIndex >= model.materials.size()) continue;
        CHECK(mesh.materialIndex < model.gameMaterials.size());
        if (mesh.materialIndex >= model.gameMaterials.size()) continue;
        const ModelMaterialCPU& mat = model.materials[mesh.materialIndex];
        // Its own diffuse is among the pictures its game shader reads.
        for (const GameSamplerCPU& s : model.gameMaterials[mesh.materialIndex].samplers)
            if (mat.diffuseTex >= 0 && s.gameTex == mat.diffuseTex) {
                ++worn;
                break;
            }
    }
    std::printf("    %zu meshes of the back item and the weapon read their own texture\n", worn);
    CHECK(worn >= 6);
}

// The holographic helm's trims are white textures coloured by a point of the character's atlas.
CM_TEST(assemble, holographic_trims_take_the_atlas_colour_once_and_only_where_drawn) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Helm", "Holographic Dragon Helm", 0x0425089844F38644ull));
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    AssemblyOptions opt;
    opt.face_morphs = false;
    ModelPreview model;
    CHECK(assemble_character_model(m, dat, model, opt).ok);
    std::set<int> drawn;
    for (const ModelMeshCPU& mesh : model.meshes) drawn.insert(model.materials[mesh.materialIndex].diffuseTex);
    std::set<uint32_t> ids;
    size_t baked = 0;
    for (size_t i = 0; i < model.textures.size(); ++i) {
        const ModelTextureCPU& t = model.textures[i];
        if (t.fmt != "baked dyedot") continue;
        ++baked;
        CHECK(drawn.count(static_cast<int>(i)) == 1);   // none for a part nobody sees
        CHECK(ids.insert(t.fileId).second);
        double mean = 0;
        for (size_t p = 0; p + 3 < t.rgba.size(); p += 4) mean += t.rgba[p] + t.rgba[p + 1] + t.rgba[p + 2];
        CHECK(mean / (t.rgba.size() / 4 * 3) < 200.0);   // not the authored white
    }
    CHECK(baked > 0);
}

// What stays of each hair style under a helm. Half of the scalps have a material without a telling
// name; a charr's mane, a hair of snakes and a flower draw with the skin's material and are hair.
CM_TEST(assemble, scalp_of_every_hair_style) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto comp = load_composite(dat, nullptr);
    CHECK(comp.has_value());
    static const std::pair<const char*, int> kWithScalp[] = {
        {"AsuraMale", 32}, {"AsuraFemale", 32}, {"CharrMale", 0}, {"CharrFemale", 0},   {"HumanMale", 68},
        {"HumanFemale", 80}, {"NornMale", 39},  {"NornFemale", 39}, {"SylvariMale", 27}, {"SylvariFemale", 27}};
    for (const auto& [name, expected] : kWithScalp) {
        const auto race = std::find_if(comp->races.begin(), comp->races.end(),
                                       [&, n = std::string(name)](const auto& r) { return r.name == n; });
        CHECK(race != comp->races.end());
        const auto body = load_model_by_fileid(dat, race->file_data.at(race->skin_styles[0][0]).mesh_base, false);
        CHECK(body != nullptr);
        const std::set<uint32_t> skin = skin_material_files(*body);
        int styles = 0, with_scalp = 0, named = 0;
        for (uint64_t token : race->hair_styles) {
            const auto fd = race->file_data.find(token);
            if (fd == race->file_data.end() || !fd->second.mesh_base) continue;
            const auto hair = load_model_by_fileid(dat, fd->second.mesh_base, false);
            if (!hair) continue;
            ++styles;
            const auto face = slot_rects(comp->blit_sets[fd->second.blit_set], kFaceSlot);
            bool any = false, any_named = false;
            for (const ModelMeshCPU& mesh : hair->meshes) {
                const bool scalp = is_scalp_mesh(*hair, mesh, skin, face);
                any |= scalp;
                std::string material = hair->materials[mesh.materialIndex].materialName;
                for (char& c : material) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool says_so = material.find("skin") != std::string::npos || material.find("scalp") != std::string::npos ||
                                     material.find("headshader") != std::string::npos;
                any_named |= says_so && scalp;
                // The snakes of the asura's snake hair.
                if (std::string(name).rfind("Asura", 0) == 0 && mesh.vertices.size() == 660) CHECK_FALSE(scalp);
            }
            with_scalp += any;
            named += any_named;
        }
        std::printf("  %s: %d styles, %d with a scalp, %d of them by name\n", name, styles, with_scalp, named);
        CHECK_EQ(with_scalp, expected);
    }
}

// Where the preview of one armor piece starts its texture: at the corner of its blit slots, whatever corner a few
// UVs would fit better. Boots without an overlap mesh do not have its slot.
CM_TEST(assemble, armor_preview_lays_a_piece_out_by_its_slots) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto comp = load_composite(dat, nullptr);
    CHECK(comp.has_value());
    struct Want {
        const char *race, *token;
        uint8_t type;
        bool overlap;
        std::array<uint32_t, 2> at;
    };
    static const Want kWant[] = {
        {"AsuraMale", "ghastlymib", 8, true, {640, 256}},   {"AsuraMale", "ghastlymib", 8, false, {640, 256}},
        {"AsuraMale", "tatdmil", 12, false, {512, 0}},      {"AsuraMale", "iceghelmlih", 11, false, {0, 0}},
        {"NornMale", "wardenis", 14, false, {0, 256}},      {"AsuraMale", "gunslingerib", 8, false, {704, 256}},
        {"AsuraMale", "guildlig", 10, false, {384, 384}},
    };
    for (const Want& w : kWant) {
        const auto race = std::find_if(comp->races.begin(), comp->races.end(), [&](const auto& r) { return r.name == w.race; });
        CHECK(race != comp->races.end());
        bool found = false;
        for (const auto& [token, fd] : race->file_data) {
            std::string name;
            for (uint64_t t = token; t; t >>= 5) name += static_cast<char>('a' + (t & 31) - 1);
            const uint32_t mesh = w.overlap ? fd.mesh_overlap : fd.mesh_base;
            if (name != w.token || !mesh) continue;
            found = true;
            const auto model = load_model_by_fileid(dat, mesh, false);
            CHECK(model != nullptr);
            const auto tex = build_armor_preview(dat, get_by_base_id(dat, mesh) - 1, *model, default_preview_dyes());
            CHECK(tex.has_value());
            std::printf("  %s %s %u (type %d): texture at %u,%u\n", w.race, w.token, mesh, fd.type, tex->anchor[0], tex->anchor[1]);
            CHECK_EQ(tex->anchor[0], w.at[0]);
            CHECK_EQ(tex->anchor[1], w.at[1]);
        }
        CHECK(found);
    }
}

// Gauze, crystals and glass: the piece and the character wearing it have their surface with its own opacity, and
// the .glb blends it. A solid piece keeps its materials as they are.
CM_TEST(assemble, see_through_armor_keeps_its_opacity) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat, nullptr);
    CHECK(comp.has_value());
    const auto surfaces = [](const ModelPreview& m) {
        std::set<uint32_t> drawn;
        for (const auto& mesh : m.meshes) drawn.insert(mesh.materialIndex);
        int n = 0;
        for (uint32_t i : drawn) {
            const auto& mat = m.materials.at(i);
            if (mat.surfaceTex < 0) continue;
            ++n;
            size_t between = 0;
            const auto& px = m.textures.at(static_cast<size_t>(mat.surfaceTex)).rgba;
            for (size_t k = 3; k < px.size(); k += 4) between += px[k] > 25 && px[k] < 230;
            CHECK(between > 500);
        }
        return n;
    };
    const auto blended = [](const fs::path& glb) {
        std::ifstream f(glb, std::ios::binary);
        const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(b.size() > 28);
        uint32_t size = 0;
        std::memcpy(&size, b.data() + 12, sizeof size);
        int n = 0;
        const json doc = json::parse(b.begin() + 20, b.begin() + 20 + size);
        for (const json& m : doc.at("materials")) n += m.value("alphaMode", "") == "BLEND";
        return n;
    };
    const fs::path dir = fs::temp_directory_path() / "cm_test_see_through";
    fs::remove_all(dir);
    fs::create_directories(dir);
    struct Want { uint32_t mesh; int surfaces; };
    for (const Want& w : {Want{3785484, 1}, Want{3287882, 3}, Want{2331864, 1}, Want{573768, 0}}) {
        const auto model = load_model_by_fileid(dat, w.mesh);
        CHECK(model != nullptr);
        const auto tex = build_armor_preview(dat, get_by_base_id(dat, w.mesh) - 1, *model, default_preview_dyes());
        CHECK(tex.has_value());
        apply_armor_preview(*model, *tex);
        std::printf("  %u: %d see-through surfaces\n", w.mesh, surfaces(*model));
        CHECK_EQ(surfaces(*model), w.surfaces);
        const fs::path glb = dir / (std::to_string(w.mesh) + ".glb");
        CHECK(castlemist::exportgltf::export_model_gltf(*model, glb.string()).ok);
        CHECK_EQ(blended(glb), w.surfaces);
    }
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Asura";
    m.gender = "Male";
    ch::ManifestPiece p;
    for (const auto& race : comp->races)
        if (race.name == "AsuraMale")
            for (const auto& [token, fd] : race.file_data)
                if (fd.mesh_base == 3785484) p.skin_token = token;
    CHECK(p.skin_token != 0);
    p.skin_id = 1;
    p.skin_type = "Armor";
    p.slot = "Coat";
    p.status = ch::PieceStatus::Ok;
    m.pieces.push_back(p);
    ModelPreview whole;
    AssemblyOptions opt;
    opt.hide_covered_body = true;
    CHECK(assemble_character_model(m, path, whole, opt).ok);
    CHECK_EQ(surfaces(whole), 1);
    fs::remove_all(dir);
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
    opt.hide_covered_body = true;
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

CM_TEST(assemble, a_cancelled_export_stops_and_saves_no_character) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Test Character";
    m.race = "Sylvari";
    m.gender = "Female";
    m.pieces.push_back(armor("Coat", "Angler Vest", 0x0000694226933823ull));
    const std::atomic<bool> stop{true};
    AssemblyOptions opt;
    opt.cancel = &stop;
    const fs::path dir = fs::temp_directory_path() / "cm_test_assemble_cancel";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto text = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    std::ofstream(dir / "one.glb", std::ios::binary) << "saved before";
    const AssemblyReport one = assemble_character(m, dat, (dir / "one.glb").string(), opt);
    CHECK_EQ(text(dir / "one.glb"), std::string("saved before"));
    fs::remove(dir / "one.glb");
    CHECK_FALSE(one.ok);
    CHECK_EQ(one.error, std::string("export cancelled"));
    const AssemblyReport separate = assemble_character_separate(m, dat, dir.string(), opt);
    CHECK_FALSE(separate.ok);
    CHECK_EQ(separate.error, std::string("export cancelled"));
    CHECK(fs::is_empty(dir));

    // Cancelled once a file is there: after the body the rest is left out and the body stays; after the last
    // file the export is whole.
    const auto files = [&] { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); };
    for (const int after : {1, 2}) {
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::atomic<bool> click{false}, over{false};
        std::thread user([&] {
            while (!over && files() < after) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            click = true;
        });
        opt.cancel = &click;
        const AssemblyReport r = assemble_character_separate(m, dat, dir.string(), opt);
        over = true;
        user.join();
        CHECK_EQ(r.ok, after == 2);
        CHECK_EQ(files(), after);
        CHECK(fs::file_size(dir / "body.glb") > 100000);
    }
    fs::remove_all(dir);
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
    // A hideFlags kit is no layout collision: one atlas page, no warning.
    CHECK(std::none_of(out.materials.begin(), out.materials.end(),
                       [](const ModelMaterialCPU& mat) { return mat.materialName == "CharacterAtlas2"; }));
    CHECK(std::none_of(r.warnings.begin(), r.warnings.end(),
                       [](const std::string& w) { return w.find("atlas page") != std::string::npos; }));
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
    opt.hide_covered_body = true;  // the in-game look: one "Body"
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

// Claws, lips, palms and teeth keep the colour of their texture (the cut masks 124071, 124077 and 123971 of a Charr man).
// Until 2026-12-30 they took the skin's: white claws on white fur, black ones on black.
CM_TEST(assemble, claws_and_lips_do_not_take_the_skin_colour) {
    AssemblyOptions light, dark;
    light.skin_tint = ch::DyeShift{60.0f, 1.0f, 0.0f, 0.1f, 1.4f};
    dark.skin_tint = ch::DyeShift{-60.0f, 1.0f, 0.0f, 0.1f, 0.6f};
    // The first charr man's eyes are named by their shader alone.
    light.eye_tint = dark.eye_tint = ch::DyeShift{0, 1.0f, 80, 0.125f, 0.71875f};
    const ModelPreview la = bare("Charr", "Male", light), da = bare("Charr", "Male", dark);
    const ModelTextureCPU &a = body_atlas(la), &b = body_atlas(da);
    CHECK(a.width == 1024 && a.rgba.size() == b.rgba.size());
    const auto apart = [&](size_t x, size_t y) {
        const size_t i = (y * 1024 + x) * 4;
        std::printf("  %zu %zu: %d %d %d on white, %d %d %d on black\n", x, y, a.rgba[i], a.rgba[i + 1], a.rgba[i + 2], b.rgba[i], b.rgba[i + 1], b.rgba[i + 2]);
        int most = 0;
        for (size_t c = 0; c < 3; ++c) most = std::max(most, std::abs(int(a.rgba[i + c]) - int(b.rgba[i + c])));
        return most;
    };
    CHECK(apart(900, 650) > 100);   // the fur
    CHECK(apart(742, 797) < 3);     // a pad of the paw
    CHECK(apart(563, 614) < 3);     // the gums
    CHECK(apart(549, 745) < 3);     // the eye
    const size_t eye = (745 * 1024 + 549) * 4;
    CHECK(a.rgba[eye] < a.rgba[eye + 1] + 30);   // red in the texture, and green now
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
    // Up to 2, as the game's own looks can have it.
    bright.glow_intensity = 2.0f;
    ModelPreview c = bare("Sylvari", "Female", bright);
    CHECK(glow_into_diffuse(c) > 0);
    CHECK(mean_diff(body_atlas(b), body_atlas(c)) > 0.5);
}

// The list of the Character Ripper draws them one by one, those on show first.
CM_TEST(assemble, look_pictures_are_the_same_in_any_order_and_as_large_as_asked) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.race = "Norn";
    m.gender = "Female";
    LookPictures hair(m, dat, LookPart::Hair, AssemblyOptions{});
    CHECK(hair.error().empty());
    CHECK(hair.count() > 25);
    CHECK(hair.has_model(0) && !hair.has_model(22));
    const auto all = look_thumbnails(m, dat, LookPart::Hair, AssemblyOptions{}, 48);
    CHECK_EQ(all.size(), hair.count());
    for (const size_t i : {size_t{24}, size_t{5}, size_t{0}, size_t{5}}) CHECK(hair.draw(i, 48).px == all[i].px);
    const ImageRgba large = hair.draw(0, 168);
    CHECK_EQ(large.w, 168);
    CHECK_EQ(large.h, 168);
    CHECK(hair.draw(hair.count(), 48).px.empty());

    LookPictures patterns(m, dat, {200, 170, 130}, {40, 80, 40});
    const auto swatches = pattern_thumbnails(m, dat, {200, 170, 130}, {40, 80, 40}, 96);
    CHECK(patterns.count() > 1);
    CHECK_EQ(swatches.size(), patterns.count());
    CHECK(patterns.draw(1, 96).px == swatches[1].px);
    CHECK_EQ(patterns.draw(1, 336).w, 336);
    CHECK_EQ(patterns.draw(1, 336).h, 168);

    m.race = "Nobody";
    CHECK(!LookPictures(m, dat, LookPart::Face, AssemblyOptions{}).error().empty());
    CHECK_EQ(LookPictures(m, dat, LookPart::Face, AssemblyOptions{}).count(), size_t{0});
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
    CHECK_EQ(warnings_naming(rep, "hair left out: style 23 has no model"), size_t{1});
    ch::CharacterManifest m;
    m.race = "Norn";
    m.gender = "Female";
    const auto thumbs = look_thumbnails(m, castlemist::test_ripper::real_dat(), LookPart::Hair, AssemblyOptions{}, 48);
    CHECK(thumbs.size() > 25);
    CHECK(thumbs[22].px == missing_thumbnail(48).px);
    CHECK(thumbs[0].px != missing_thumbnail(48).px);
}

// ---- hanging hair (2026-12-21: "black hair blobs", "female Charr hair partly black") --------

// The reader makes the normals from the faces and takes the pinned ones from the file: nothing turns them after it.
CM_TEST(cloth_meshes, a_piece_keeps_the_frame_it_was_read_with) {
    ModelPreview m;
    ClothPieceCPU cp;
    GVertex v{};
    v.nz = -1.0f;  // a pinned normal, against the face below (+z)
    v.tx = 1.0f;   // +u
    v.by = 1.0f;   // +v
    cp.vertices = {v, v, v};
    cp.vertices[1].px = 1.0f;
    cp.vertices[2].py = 1.0f;
    cp.indices = {0, 1, 2};
    m.clothPieces.push_back(cp);
    detail::add_cloth_meshes(m);
    CHECK_EQ(m.meshes.size(), size_t{1});
    CHECK(m.meshes[0].hasTangents);
    for (const GVertex& g : m.meshes[0].vertices) {
        CHECK_EQ(g.nz, -1.0f);
        CHECK_EQ(g.tx, 1.0f);
        CHECK_EQ(g.by, 1.0f);
    }
}

// ---- cloth on the file's own bones (2026-12-21; docs/research/gw2-cloth-weights.md) ----

CM_TEST(cloth_meshes, a_piece_with_its_own_weights_keeps_them) {
    // The body's only skinned vertex sits on joint 0; the cloth names joint 1. The old guess
    // (nearest skinned vertex) would have put the cloth on joint 0.
    ModelPreview m;
    m.joints.resize(2);
    ModelMeshCPU body;
    body.hasSkin = true;
    body.vertices.resize(1);
    m.meshes.push_back(body);
    ClothPieceCPU cp;
    cp.hasWeights = true;
    GVertex v{};
    v.nz = 1.0f;
    v.bidx[0] = 1; v.bwt[0] = 0.75f;
    v.bidx[1] = 0; v.bwt[1] = 0.25f;
    cp.vertices = {v, v, v};
    cp.vertices[1].px = 1.0f;
    cp.vertices[2].py = 1.0f;
    cp.indices = {0, 1, 2};
    m.clothPieces.push_back(cp);
    detail::add_cloth_meshes(m);
    CHECK_EQ(m.meshes.size(), size_t{2});
    const ModelMeshCPU& cloth = m.meshes[1];
    CHECK(cloth.hasSkin);
    CHECK_EQ(cloth.meshName, std::string("cloth"));
    CHECK(cloth.meshLabel != detail::kGuessedCloth);
    CHECK_EQ(detail::guessed_cloth(m), size_t{0});
    for (const GVertex& g : cloth.vertices) {
        CHECK_EQ(g.bidx[0], 1u);
        CHECK_EQ(g.bwt[0], 0.75f);
        CHECK_EQ(g.bwt[1], 0.25f);
    }
}

CM_TEST(cloth_meshes, a_piece_without_weights_follows_the_nearest_body_vertex_and_says_so) {
    ModelPreview m;
    m.joints.resize(3);
    ModelMeshCPU body;
    body.hasSkin = true;
    body.vertices.resize(2);
    body.vertices[0].bidx[0] = 1;                       // at the origin, on joint 1
    body.vertices[1].px = 10.0f;
    body.vertices[1].bidx[0] = 2;                       // far away, on joint 2
    m.meshes.push_back(body);
    ClothPieceCPU cp;                                   // hasWeights = false
    GVertex v{};
    v.nz = 1.0f;
    cp.vertices = {v, v, v};
    cp.vertices[1].px = 1.0f;
    cp.vertices[2].px = 9.0f;
    cp.vertices[2].py = 1.0f;
    cp.indices = {0, 1, 2};
    m.clothPieces.push_back(cp);
    detail::add_cloth_meshes(m);
    CHECK_EQ(m.meshes.size(), size_t{2});
    const ModelMeshCPU& cloth = m.meshes[1];
    CHECK(cloth.hasSkin);
    CHECK_EQ(cloth.meshLabel, std::string(detail::kGuessedCloth));
    CHECK_EQ(cloth.vertices[0].bidx[0], 1u);
    CHECK_EQ(cloth.vertices[2].bidx[0], 2u);
    CHECK_EQ(detail::guessed_cloth(m), size_t{1});
    CHECK_EQ(detail::guessed_cloth_warning("hair", 1),
             std::string("hair: 1 cloth piece has no bone weights of its own in the file; "
                         "each point follows the nearest body point instead"));
}

namespace {

struct HairLook {
    size_t verts = 0;
    double black = 0;                  // share of the vertices the preview's Full mode draws black
    std::array<double, 3> colour{};    // mean of the texels they sample
};

// The Hair meshes as the preview's Full shader reads them at each vertex (render/detail/shaders.h, kModel): the
// normal map through the vertex's tangent frame, normalized. A frame of length zero makes that NaN, and the
// light, max(NaN, 0), black.
HairLook hair_look(const ModelPreview& m) {
    HairLook out;
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.meshName != "Hair" || mesh.materialIndex >= m.materials.size()) continue;
        const ModelMaterialCPU& mat = m.materials[mesh.materialIndex];
        CHECK(mat.diffuseTex >= 0 && mat.normalTex >= 0);
        const ModelTextureCPU& d = m.textures[static_cast<size_t>(mat.diffuseTex)];
        const ModelTextureCPU& n = m.textures[static_cast<size_t>(mat.normalTex)];
        auto texel = [](const ModelTextureCPU& t, const GVertex& v) {
            const int x = std::clamp(static_cast<int>(wrap_uv(v.u) * t.width), 0, t.width - 1);
            const int y = std::clamp(static_cast<int>(wrap_uv(v.v) * t.height), 0, t.height - 1);
            return t.rgba.data() + (static_cast<size_t>(y) * t.width + x) * 4;
        };
        for (const GVertex& v : mesh.vertices) {
            const uint8_t* nt = texel(n, v);
            const float nx = nt[0] / 127.5f - 1, ny = nt[1] / 127.5f - 1;
            const float nz = std::sqrt(std::max(0.0f, 1 - nx * nx - ny * ny));
            const float lt = std::sqrt(v.tx * v.tx + v.ty * v.ty + v.tz * v.tz);
            const float lb = std::sqrt(v.bx * v.bx + v.by * v.by + v.bz * v.bz);
            const float x = nx * v.tx / lt + ny * v.bx / lb + nz * v.nx;
            const float y = nx * v.ty / lt + ny * v.by / lb + nz * v.ny;
            const float z = nx * v.tz / lt + ny * v.bz / lb + nz * v.nz;
            out.black += !(x * x + y * y + z * z > 1e-6f);
            const uint8_t* dt = texel(d, v);
            for (size_t c = 0; c < 3; ++c) out.colour[c] += dt[c];
            ++out.verts;
        }
    }
    if (out.verts) {
        out.black /= static_cast<double>(out.verts);
        for (double& c : out.colour) c /= static_cast<double>(out.verts);
    }
    return out;
}

} // namespace

CM_TEST(assemble, hanging_hair_is_lit_and_takes_its_colour) {
    // Styles that are all or mostly cloth. The preview drew each of them 90-98% black.
    struct Style { const char* race; const char* gender; int number; };
    const Style styles[] = {{"Charr", "Female", 1}, {"Charr", "Female", 9},  {"Charr", "Female", 27},
                            {"Charr", "Male", 4},   {"Charr", "Male", 20},   {"Norn", "Female", 8},
                            {"Norn", "Female", 13}, {"Norn", "Male", 10},    {"Norn", "Male", 15},
                            {"Human", "Female", 7}, {"Human", "Female", 16}};
    std::vector<std::string> bad;
    for (const Style& s : styles) {
        AssemblyOptions opt, tinted;
        opt.hair = tinted.hair = s.number - 1;
        tinted.hair_tint = tinted.hair_tint2 = ch::DyeShift{10.0f, 1.1f, 200.0f, 0.8f, 1.2f};
        const HairLook a = hair_look(bare(s.race, s.gender, opt)), b = hair_look(bare(s.race, s.gender, tinted));
        double change = 0;
        for (size_t c = 0; c < 3; ++c) change += std::fabs(a.colour[c] - b.colour[c]);
        std::printf("%s %s hair %d: %zu vertices, %.1f%% black, colour change %.1f\n", s.race, s.gender, s.number,
                    a.verts, 100 * a.black, change);
        if (a.verts == 0 || a.black > 0 || b.black > 0 || change < 10)
            bad.push_back(std::string(s.race) + " " + s.gender + " hair " + std::to_string(s.number));
    }
    for (const std::string& b : bad) std::printf("black, or without its colour: %s\n", b.c_str());
    CHECK_EQ(bad.size(), size_t{0});
}

// Hanging hair (cloth) meets the fixed hair it hangs on: at their seam both face one way and their strands run one way,
// so the light does not jump there. The file names no normals for cloth.
CM_TEST(assemble, hanging_hair_goes_on_from_the_fixed_hair) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat);
    ModelLoadOptions with;
    with.wantGame = with.decodeTextures = false;
    with.clothMeshes = true;
    const auto along = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    for (const char* name : {"HumanFemale", "HumanMale", "NornFemale", "NornMale"}) {
        const auto* race = comp->race(name);
        size_t seams = 0, points = 0, facing = 0, same_uv = 0, strands = 0;
        for (const uint64_t token : race->hair_styles) {
            const auto* part = comp->piece(*race, token);
            const auto m = part ? ::load_model_by_fileid(dat, part->mesh_base, with) : nullptr;
            if (!m) continue;
            const size_t before = points;
            for (const ModelMeshCPU& cloth : m->meshes) {
                if (!castlemist::extract::is_cloth_mesh(cloth)) continue;
                for (const GVertex& v : cloth.vertices) {
                    const GVertex* on = nullptr;   // the vertex of the fixed hair in its place, of a like material
                    bool faces = false, uv = false, runs = false;
                    for (const ModelMeshCPU& fixed : m->meshes) {
                        if (castlemist::extract::is_cloth_mesh(fixed) || fixed.materialIndex != cloth.materialIndex) continue;
                        for (const GVertex& w : fixed.vertices) {
                            if (std::hypot(v.px - w.px, v.py - w.py, v.pz - w.pz) > 0.01f) continue;
                            on = &w;
                            faces |= along(&v.nx, &w.nx) > 0.9f;
                            if (std::hypot(v.u - w.u, v.v - w.v) > 0.002f) continue;
                            uv = true;
                            runs |= along(&v.tx, &w.tx) > 0.9f && along(&v.bx, &w.bx) > 0.9f;
                        }
                    }
                    points += on != nullptr, facing += faces, same_uv += uv, strands += runs;
                }
            }
            seams += points > before;
        }
        std::printf("    %s: %zu styles with a seam, %zu points, %zu facing one way; %zu with the same UV, %zu with the same directions\n", name,
                    seams, points, facing, same_uv, strands);
        CHECK(seams > 5 && points > 50);
        CHECK(facing * 10 > points * 9);
        CHECK(strands * 10 > same_uv * 9);
    }
}

// Hair and underwear are painted over the skin, and their normal maps used to be left out: the hair's shaders found one
// strand direction everywhere, and each part of the hair was lit from another side. Strand maps are for those shaders
// only: any other reader takes them for a normal map, so there the hair stays flat. The face keeps its own normals.
CM_TEST(assemble, hair_and_underwear_have_their_own_normals) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    const auto normal_of = [](const ModelPreview& m, bool game) -> const std::vector<uint8_t>& {
        static const std::vector<uint8_t> none;
        for (const ModelMeshCPU& mesh : m.meshes) {
            if (mesh.meshName.rfind("Body", 0) != 0) continue;
            int t = m.materials[mesh.materialIndex].normalTex;
            if (game)
                for (const GameMaterial& g : m.gameMaterials)
                    if (g.index == mesh.materialIndex)
                        for (const GameSamplerCPU& s : g.samplers)
                            if (s.role == "normal") t = s.gameTex;
            if (t >= 0 && m.textures[size_t(t)].width == 1024) return m.textures[size_t(t)].rgba;
        }
        return none;
    };
    // The texels in the middle of a part's triangles, inside an atlas rect, that differ from `want`: what no triangle samples is filled in.
    const auto off_at = [](const ModelPreview& m, const char* part, std::array<size_t, 4> r, const std::vector<uint8_t>& have,
                           const std::vector<uint8_t>& want) {
        std::set<size_t> at;
        for (const ModelMeshCPU& mesh : m.meshes)
            if (mesh.meshName == part)
                for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    float u = 0, v = 0;
                    for (size_t k = i; k < i + 3; ++k) u += mesh.vertices[mesh.indices[k]].u, v += mesh.vertices[mesh.indices[k]].v;
                    u *= 1024.0f / 3, v *= 1024.0f / 3;
                    if (u >= float(r[0]) && v >= float(r[1]) && u < float(r[2]) && v < float(r[3])) at.insert((size_t(v) * 1024 + size_t(u)) * 4);
                }
        CHECK(at.size() > 50);
        size_t n = 0;
        for (const size_t i : at) n += std::abs(have[i] - want[i]) > 1 || std::abs(have[i + 1] - want[i + 1]) > 1;   // rounding
        return n;
    };
    // Texels of the atlas rect that differ from `want`.
    const auto off = [](const std::vector<uint8_t>& have, const std::vector<uint8_t>& want, std::array<size_t, 4> r) {
        CHECK_EQ(have.size(), size_t{1024} * 1024 * 4);
        CHECK_EQ(want.size(), have.size());
        size_t n = 0;
        for (size_t y = r[1]; y < r[3]; ++y)
            for (size_t x = r[0]; x < r[2]; ++x) {
                const size_t i = (y * 1024 + x) * 4;
                n += have[i] != want[i] || have[i + 1] != want[i + 1];
            }
        return n;
    };
    constexpr std::array<size_t, 4> kHair{0, 0, 384, 256}, kFace{384, 512, 704, 768}, kLegs{640, 0, 1024, 256};
    const std::vector<uint8_t> flat = [] {
        std::vector<uint8_t> v(size_t{1024} * 1024 * 4, 255);
        for (size_t i = 0; i < v.size(); i += 4) v[i] = v[i + 1] = 128;
        return v;
    }();
    struct Style { const char* race; const char* gender; int hair; bool strands; };
    for (const Style& s : {Style{"Human", "Female", 2, true}, Style{"Norn", "Male", 8, true}, Style{"Asura", "Female", 3, true},
                           Style{"Charr", "Male", 2, false}, Style{"Sylvari", "Female", 3, false}}) {
        const std::string key = std::string(s.race) + s.gender;
        const auto* race = comp->race(key);
        ModelTextureCPU own;
        CHECK(decode_texture_full(dat, comp->piece(*race, race->hair_styles[size_t(s.hair)])->texture_normal, own));
        CHECK_EQ(own.width, 1024);
        ch::CharacterManifest m;
        m.race = s.race;
        m.gender = s.gender;
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.keep_covered_body = opt.game_materials = true;
        opt.hair = s.hair;
        ModelPreview with, bald, file;
        CHECK(assemble_character_model(m, path, with, opt).ok);
        opt.hair = -1;
        CHECK(assemble_character_model(m, path, bald, opt).ok);
        opt = {};
        opt.face_morphs = false;
        opt.hair = s.hair;
        CHECK(assemble_character_model(m, path, file, opt).ok);
        const auto &game = normal_of(with, true), &shown = normal_of(with, false), &exported = normal_of(file, false);
        const size_t raw = off_at(with, "Hair", kHair, game, own.rgba), lit = off(shown, flat, kHair);
        std::printf("%s hair %d: %zu points do not read the hair's own for the game's shaders, %zu not flat for others\n",
                    key.c_str(), s.hair, raw, lit);
        CHECK_EQ(raw, size_t{0});
        CHECK(off(own.rgba, flat, kHair) > 20000);
        if (s.strands) CHECK(lit < 1000);   // what a scalp or a ribbon reads
        else CHECK(lit > 10000);
        CHECK_EQ(off_at(with, "Body", kFace, game, normal_of(bald, true)), size_t{0});
        CHECK_EQ(off(exported, shown, kHair), size_t{0});
        CHECK(off(game, flat, kLegs) > 10000);   // the underwear's
        CHECK_EQ(off(game, shown, kLegs), size_t{0});
    }
}

// A sylvari's body names no file for its glow mask: grey there lit the whole body. It glows where the skin pattern does,
// in the glow colour, and nowhere without either; the face and the hair, which have masks of their own, go by the same colour.
CM_TEST(assemble, a_sylvari_body_glows_only_where_its_pattern_does) {
    const char* path = castlemist::test_ripper::real_dat();
    for (const char* gender : {"Female", "Male"})
        for (const bool pattern : {false, true})
            for (const bool glow : {false, true}) {
                ch::CharacterManifest m;
                m.race = "Sylvari";
                m.gender = gender;
                AssemblyOptions opt;
                opt.face_morphs = false;
                opt.keep_covered_body = opt.game_materials = true;
                opt.pattern = pattern ? 0 : -1;
                if (glow) opt.glow_rgb = std::array<uint8_t, 3>{255, 90, 0};
                opt.glow_intensity = 0.5f;
                ModelPreview out;
                CHECK(assemble_character_model(m, path, out, opt).ok);
                size_t empty = 0, own = 0, texels = 0, lit = 0;
                for (const ModelMeshCPU& mesh : out.meshes) {
                    if (mesh.materialIndex >= out.gameMaterials.size()) continue;
                    const GameMaterial& g = out.gameMaterials[mesh.materialIndex];
                    for (const GameShaderUniform& u : g.psUniforms) {
                        if (u.name != "sylglow") continue;
                        bool set = false;
                        for (const GameConstOverride& c : g.psConsts)
                            if (c.byteOff == u.byteOff) set = std::equal(c.value, c.value + 4, shader_glow(opt).begin());
                        CHECK(set);
                    }
                    for (const GameSamplerCPU& s : g.samplers) {
                        if (s.role != "mask") continue;
                        own += s.fileId != 0;
                        if (s.fileId) continue;
                        ++empty;
                        CHECK(s.glowMask);
                        CHECK_EQ(s.gameTex >= 0, pattern && glow);
                        if (s.gameTex < 0) continue;
                        const ModelTextureCPU& t = out.textures[size_t(s.gameTex)];
                        CHECK_EQ(t.width, kGlowMaskSide);
                        CHECK_EQ(t.height, kGlowMaskSide);
                        for (const GVertex& v : mesh.vertices) {
                            const int x = int((v.u - 0.375488f) * 1.601251f * float(t.width)), y = int((v.v - 0.375488f) * 1.601251f * float(t.height));
                            if (x < 0 || y < 0 || x >= t.width || y >= t.height) continue;
                            ++texels;
                            lit += t.rgba[(size_t(y) * size_t(t.width) + size_t(x)) * 4] > 60;
                        }
                    }
                }
                std::printf("Sylvari %s, pattern %d, glow %d: %zu empty masks, %zu of their own, lit at %zu of %zu points\n",
                            gender, pattern, glow, empty, own, lit, texels);
                CHECK(empty >= 4);   // chest, feet, hands, legs
                CHECK(own >= 2);     // the face and the hair
                if (pattern && glow) CHECK(lit > texels / 50 && lit < texels * 3 / 4);
            }
}

CM_TEST(assemble, every_hair_model_has_a_tangent_frame_on_every_vertex) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    std::string err;
    std::optional<castlemist::composite::Composite> read = load_composite(dat, &err);
    CHECK(read.has_value());
    size_t models = 0, cloth = 0;
    std::vector<uint32_t> seen, bad;
    for (const char* race : {"Norn", "Charr", "Human", "Asura", "Sylvari"})
        for (const char* gender : {"Female", "Male"}) {
            const auto* r = read->race(std::string(race) + gender);
            CHECK(r != nullptr);
            for (const uint64_t token : r->hair_styles) {
                const auto it = r->file_data.find(token);
                if (it == r->file_data.end()) continue;
                const uint32_t file = it->second.mesh_base;
                if (std::find(seen.begin(), seen.end(), file) != seen.end()) continue;
                seen.push_back(file);
                const auto m = detail::load_model(dat, file);
                CHECK(m.has_value());
                ++models;
                bool ok = true;
                for (const ModelMeshCPU& mesh : m->meshes) {
                    cloth += mesh.meshName == "cloth";
                    // Cloth: unit length. A static mesh may store a packed zero (128 a byte, 0.004: 13 models have
                    // a few such corners), which still has a direction and draws lit.
                    const float least = mesh.meshName == "cloth" ? 0.98f : 1e-6f;
                    for (const GVertex& v : mesh.vertices) {
                        const float t = v.tx * v.tx + v.ty * v.ty + v.tz * v.tz;
                        const float b = v.bx * v.bx + v.by * v.by + v.bz * v.bz;
                        ok = ok && t > least && t < 1.5f && b > least && b < 1.5f;
                    }
                }
                if (!ok) bad.push_back(file);
            }
        }
    std::printf("%zu hair models, %zu cloth meshes, %zu with a vertex without a frame\n", models, cloth, bad.size());
    CHECK_EQ(bad.size(), size_t{0});
    CHECK(cloth > 200);
}

// ---- masks beside an empty `diffuse` slot (2026-12-21) -------------------------------------

CM_TEST(own_texture, an_empty_diffuse_slot_is_the_atlas_whatever_else_is_listed) {
    ModelPreview m;
    m.materials.resize(3);
    m.materials[0].diffuseTex = 0;      // a texture of its own
    m.materials[1].diffuseTex = 0;      // a mask picked for want of a base colour
    m.materials[1].atlasDiffuseUv = 0;  // its `diffuse` slot names file 0
    ModelMeshCPU mesh;
    CHECK(detail::own_texture(m, mesh));
    mesh.materialIndex = 1;
    CHECK(!detail::own_texture(m, mesh));
    mesh.materialIndex = 2;
    CHECK(!detail::own_texture(m, mesh));
}

CM_TEST(assemble, hair_that_lists_masks_is_drawn_from_the_atlas) {
    // 75 and 62 drew white with a black band, 86 and 69 as grey and red blocks: a mask as the colour.
    struct Style { const char* gender; int number; };
    for (const Style& s : {Style{"Female", 75}, Style{"Female", 86}, Style{"Male", 62}, Style{"Male", 69}}) {
        AssemblyOptions opt;
        opt.hair = s.number - 1;
        const ModelPreview m = bare("Human", s.gender, opt);
        size_t hair = 0, off_atlas = 0;
        for (const ModelMeshCPU& mesh : m.meshes) {
            if (mesh.meshName != "Hair") continue;
            ++hair;
            off_atlas += m.materials[mesh.materialIndex].materialName != "CharacterAtlas";
        }
        std::printf("Human %s hair %d: %zu meshes, %zu off the atlas\n", s.gender, s.number, hair, off_atlas);
        CHECK(hair > 0);
        CHECK_EQ(off_atlas, size_t{0});
    }
}

namespace {
/// A character wearing nothing but the piece whose model is @p file, on the race that has it.
ModelPreview wearing(const char* slot, uint32_t file) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto composite = load_composite(dat);
    CHECK(composite.has_value());
    for (const char* race : {"Norn", "Charr", "Human", "Asura", "Sylvari"})
        for (const char* gender : {"Female", "Male"})
            for (const auto& [token, fd] : composite->race(std::string(race) + gender)->file_data) {
                if (fd.mesh_base != file) continue;
                ch::CharacterManifest m;
                m.race = race;
                m.gender = gender;
                m.pieces.push_back(armor(slot, "Piece", token));
                AssemblyOptions opt;
                opt.face_morphs = false;
                ModelPreview model;
                const auto rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
                CHECK(rep.ok);
                CHECK(part(rep, slot) && part(rep, slot)->status == "used");
                return model;
            }
    CHECK(false);   // no race has it
    return {};
}
} // namespace

CM_TEST(own_texture, a_dyedot_material_keeps_its_own_detail_texture) {
    // It reads the atlas at fixed points only; its UVs are its detail texture's.
    ModelPreview m;
    m.materials.resize(1);
    m.materials[0].diffuseTex = 0;
    m.materials[0].atlasDiffuseUv = 0;
    m.materials[0].namedConstantVectors.push_back({"dyedot", {}});
    CHECK(detail::own_texture(m, ModelMeshCPU{}));
}

CM_TEST(assemble, a_helms_flames_stay_off_the_atlas) {
    const ModelPreview m = wearing("Helm", 1691424);
    size_t own = 0;
    for (const ModelMeshCPU& mesh : m.meshes)
        if (mesh.meshName == "Helm") own += detail::is_dyedot(m.materials[mesh.materialIndex]);
    std::printf("helm 1691424: %zu meshes on a dyedot material of their own\n", own);
    CHECK(own > 0);
}

CM_TEST(assemble, boots_on_the_atlas_keep_their_glow) {
    const ModelPreview m = wearing("Boots", 1932573);
    size_t lit = 0;
    for (const ModelMeshCPU& mesh : m.meshes) {
        const ModelMaterialCPU& mat = m.materials[mesh.materialIndex];
        if (mesh.meshName != "Boots" || mat.materialName.rfind("CharacterAtlasGlow", 0) != 0) continue;
        lit += std::any_of(mat.extraTextures.begin(), mat.extraTextures.end(),
                           [](const auto& ex) { return ex.role.rfind("glow", 0) == 0; });
    }
    std::printf("boots 1932573: %zu glowing meshes\n", lit);
    CHECK(lit > 0);
}

// ---- real cloth on its own bones, capes on the right back (2026-12-21) ------------------
// docs/research/gw2-cloth-weights.md has the measurements these stand on.

namespace {

int joint_named(const ModelPreview& m, const std::string& name) {
    for (size_t i = 0; i < m.joints.size(); ++i)
        if (m.joints[i].name == name) return static_cast<int>(i);
    return -1;
}

// How far vertex `v` goes when joint `bone` and every joint under it move one unit: the sum of
// its weights on that part of the skeleton (linear blend skinning, a pure translation).
float follows(const ModelPreview& m, const GVertex& v, int bone) {
    float sum = 0;
    for (int k = 0; k < 4; ++k) {
        if (v.bwt[k] <= 0) continue;
        for (int j = static_cast<int>(v.bidx[k]); j >= 0; j = m.joints[static_cast<size_t>(j)].parent)
            if (j == bone) { sum += v.bwt[k]; break; }
    }
    return sum;
}

// Every cloth mesh of the model is on the file's own bones, weights summing to 1 on real joints.
// Returns the cloth mesh with the most vertices.
const ModelMeshCPU* checked_cloth(const ModelPreview& m) {
    const ModelMeshCPU* biggest = nullptr;
    CHECK_EQ(detail::guessed_cloth(m), size_t{0});
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (mesh.meshName != "cloth") continue;
        CHECK(mesh.hasSkin);
        if (!biggest || mesh.vertices.size() > biggest->vertices.size()) biggest = &mesh;
        for (const GVertex& v : mesh.vertices) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) {
                CHECK(v.bwt[k] >= 0.0f);
                if (v.bwt[k] > 0) CHECK(v.bidx[k] < m.joints.size());
                sum += v.bwt[k];
            }
            CHECK_NEAR(sum, 1.0f, 1e-4f);
        }
    }
    CHECK(biggest != nullptr);
    return biggest;
}

// The model's lowest and highest cloth vertex (GW2 up is -Z).
std::pair<const GVertex*, const GVertex*> low_and_high(const ModelMeshCPU& mesh) {
    const auto [hi, lo] = std::minmax_element(mesh.vertices.begin(), mesh.vertices.end(),
                                              [](const GVertex& a, const GVertex& b) { return a.pz < b.pz; });
    return {&*lo, &*hi};
}

} // namespace

CM_TEST(cloth_meshes, a_real_cape_hangs_from_its_cape_bones) {
    // 3826868: the human female's file of cape skin 14278. Its cloth names Cape01..Cape10.
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto m = detail::load_model(dat, 3826868);
    CHECK(m.has_value());
    if (!m) return;
    const ModelMeshCPU* cloth = checked_cloth(*m);
    if (!cloth) return;
    const int tip = joint_named(*m, "bone:Cape08"), root = joint_named(*m, "bone:Cape01"), knee = joint_named(*m, "bone:KneeL");
    CHECK(tip >= 0 && root >= 0 && knee >= 0);
    if (tip < 0 || root < 0 || knee < 0) return;
    const auto [low, high] = low_and_high(*cloth);
    // The hem follows the end of the cape chain, the collar does not; neither follows a leg.
    CHECK(follows(*m, *low, tip) > 0.9f);
    CHECK(follows(*m, *high, tip) < 0.1f);
    CHECK(follows(*m, *low, root) > 0.99f);
    CHECK_EQ(follows(*m, *low, knee), 0.0f);
}

CM_TEST(cloth_meshes, a_real_skirt_and_real_hair_follow_their_own_bones) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    // 2348328: a skirt on the FCCloth / BLCloth ... chains (skeleton in another file).
    {
        const auto m = detail::load_model(dat, 2348328);
        CHECK(m.has_value());
        if (!m) return;
        const ModelMeshCPU* cloth = checked_cloth(*m);
        if (!cloth) return;
        const auto [low, high] = low_and_high(*cloth);
        float on_skirt = 0;
        for (int k = 0; k < 4; ++k)
            if (low->bwt[k] > 0 && m->joints[low->bidx[k]].name.find("Cloth") != std::string::npos) on_skirt += low->bwt[k];
        CHECK(on_skirt > 0.9f);   // the hem is on skirt bones, not on a leg
        // The hem swings with the second link of the back chain; the waistband never does.
        const int link = joint_named(*m, "bone:BCCloth02");
        CHECK(link >= 0);
        if (link >= 0) {
            CHECK(follows(*m, *low, link) > 0.9f);
            CHECK_EQ(follows(*m, *high, link), 0.0f);
        }
    }
    // 35498: hanging hair on Hair01..Hair03 under the head.
    {
        const auto m = detail::load_model(dat, 35498);
        CHECK(m.has_value());
        if (!m) return;
        const ModelMeshCPU* cloth = checked_cloth(*m);
        if (!cloth) return;
        const auto [low, high] = low_and_high(*cloth);
        const int hair = joint_named(*m, "bone:Hair01"), head = joint_named(*m, "bone:Head");
        CHECK(hair >= 0 && head >= 0);
        if (hair < 0 || head < 0) return;
        CHECK(follows(*m, *low, hair) > 0.5f);     // the tip swings with the hair chain
        CHECK(follows(*m, *high, head) > 0.9f);    // the roots stay on the head
    }
}

namespace {

// Three cape skins' files as the content map lists them (2026-12-21): the human male's model,
// the icon, then one model per race and sex in an order that says nothing.
const std::vector<uint32_t> kCape14278 = {3826869, 3826870, 3826865, 3826865, 3826867, 3826866,
                                          3826869, 3826868, 3826872, 3826871, 3826874, 3826873};

// The real dat's content map, built once: a back item's models by race and sex come from it.
void real_cmap() {
    namespace cmap = castlemist::cmap;
    const char* path = castlemist::test_ripper::real_dat();
    if (!cmap::back_models(10084).empty()) return;
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::vector<MftData> entries;
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < 32; ++i) {
        const uint32_t id = castlemist::cschema::CONTENT_ROOT_FILE_ID + i;
        const uint32_t base = get_by_base_id(dat, id);
        if (base == 0 || base > dat.mft_data_list.size()) continue;
        entries.push_back(dat.mft_data_list[base - 1]);
        ids.push_back(id);
    }
    cmap::clear();
    cmap::build(dat.file_info.file_path, entries, ids, nullptr);
}

ch::ManifestPiece back_piece(uint32_t skin, std::vector<uint32_t> files = {}) {
    ch::ManifestPiece p;
    p.slot = "Backpack";
    p.skin_id = skin;
    p.skin_name = "Back";
    p.skin_type = "Back";
    if (files.empty()) {
        real_cmap();
        files = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, skin);
    }
    p.file_ids = std::move(files);
    p.status = ch::PieceStatus::Ok;
    return p;
}

struct BackFit {
    uint32_t file = 0;       // the model the assembly took
    float top_gap = 0;       // its top minus the chest's top, model units (up is -Z: negative = above)
    float width = 0;         // its extent along x
    float rest_off = 0;      // how far its skeleton at rest, as an export has it, takes a vertex from there
    float centre = 0;        // the middle of that extent (0 = on the spine)
    std::array<float, 3> lo{}, hi{};  // its corners, against the back holster's place
    bool on_holster = false;
    size_t warnings = 0;
};

// How far the joints' locals put a vertex from where it is (its heaviest bone; the bind pose is 0).
float off_at_rest(const ModelPreview& m, const GVertex& v) {
    int k = 0;
    for (int i = 1; i < 4; ++i)
        if (v.bwt[i] > v.bwt[k]) k = i;
    const float* t = m.joints[v.bidx[k]].invWorld;
    double p[3];
    for (int c = 0; c < 3; ++c) p[c] = v.px * t[c] + v.py * t[4 + c] + v.pz * t[8 + c] + t[12 + c];
    for (int j = static_cast<int>(v.bidx[k]); j >= 0; j = m.joints[static_cast<size_t>(j)].parent) {
        const ModelJoint& b = m.joints[static_cast<size_t>(j)];
        const double s[3] = {p[0] * b.localScale[0], p[1] * b.localScale[4], p[2] * b.localScale[8]};
        const double x = b.localQuat[0], y = b.localQuat[1], z = b.localQuat[2], w = b.localQuat[3];
        const double c[3] = {2 * (y * s[2] - z * s[1]), 2 * (z * s[0] - x * s[2]), 2 * (x * s[1] - y * s[0])};
        p[0] = s[0] + w * c[0] + y * c[2] - z * c[1] + b.localPos[0];
        p[1] = s[1] + w * c[1] + z * c[0] - x * c[2] + b.localPos[1];
        p[2] = s[2] + w * c[2] + x * c[1] - y * c[0] + b.localPos[2];
    }
    return static_cast<float>(std::sqrt((p[0] - v.px) * (p[0] - v.px) + (p[1] - v.py) * (p[1] - v.py) + (p[2] - v.pz) * (p[2] - v.pz)));
}

ch::ManifestPiece weapon_piece(const char* slot, uint32_t skin) {
    ch::ManifestPiece p = back_piece(skin);
    p.slot = slot;
    p.skin_name = slot;
    p.skin_type = "Weapon";
    return p;
}

// A character with these pieces and nothing else on: its model, and what became of each.
AssemblyReport wear(const char* race, const char* gender, std::vector<ch::ManifestPiece> pieces, WeaponPlacement weapons,
                    ModelPreview& model) {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = gender;
    m.pieces = std::move(pieces);
    AssemblyOptions opt;
    opt.face_morphs = false;
    opt.weapons = weapons;
    AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    return rep;
}

// What the report says of a piece: "on <bone>", or why it is not there.
std::string where(const AssemblyReport& rep, const char* slot) {
    const AssemblyPart* p = part(rep, slot);
    return p ? p->status + ": " + p->reason : "no word";
}

// `skin` 0: a piece that knows only `files` (no tags to go by).
BackFit wear_back(const char* race, const char* gender, uint32_t skin, std::vector<uint32_t> files = {}) {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = gender;
    m.pieces.push_back(back_piece(skin, std::move(files)));
    AssemblyOptions opt;
    opt.hide_covered_body = true;  // the in-game look: one "Body", its chest first
    opt.face_morphs = false;
    opt.weapons = WeaponPlacement::None;
    ModelPreview model;
    const AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    BackFit out;
    const AssemblyPart* back = part(rep, "Backpack");
    CHECK(back && back->status == "used");
    if (back) out.file = back->mesh;
    out.on_holster = back && back->reason.find("actionpoint:CHolsterBack") != std::string::npos;
    out.lo = {1e9f, 1e9f, 1e9f};
    out.hi = {-1e9f, -1e9f, -1e9f};
    out.warnings = warnings_naming(rep, "cloth piece");
    float top = 1e9f, chest = 1e9f, lo = 1e9f, hi = -1e9f;
    bool seen_chest = false;
    for (const ModelMeshCPU& mesh : model.meshes) {
        const bool is_back = mesh.meshName == "Backpack";
        const bool is_chest = !seen_chest && mesh.meshName == "Body";   // the chest is the first body part
        seen_chest = seen_chest || is_chest;
        if (!is_back && !is_chest) continue;
        for (const GVertex& v : mesh.vertices) {
            (is_back ? top : chest) = std::min(is_back ? top : chest, v.pz);
            if (!is_back) continue;
            lo = std::min(lo, v.px);
            hi = std::max(hi, v.px);
            out.rest_off = std::max(out.rest_off, off_at_rest(model, v));
            const float p[3] = {v.px, v.py, v.pz};
            for (size_t k = 0; k < 3; ++k) {
                out.lo[k] = std::min(out.lo[k], p[k]);
                out.hi[k] = std::max(out.hi[k], p[k]);
            }
        }
    }
    for (const ModelJoint& j : model.joints)
        if (j.name == "actionpoint:CHolsterBack")
            for (size_t k = 0; k < 3; ++k) {
                out.lo[k] -= j.pos[k];
                out.hi[k] -= j.pos[k];
            }
    out.top_gap = top - chest;
    out.width = hi - lo;
    out.centre = (hi + lo) / 2;
    return out;
}

} // namespace

// Shields have a grip of their own and hang on the middle of the back: until 2026-12-30 they were left out.
CM_TEST(assemble, a_shield_is_on_the_arm_or_the_back) {
    ModelPreview model;
    AssemblyReport rep = wear("Human", "Female", {weapon_piece("WeaponA2", 4501)}, WeaponPlacement::Hands, model);
    CHECK_EQ(where(rep, "WeaponA2"), std::string("used: on actionpoint:Shield"));
    CHECK(std::any_of(model.meshes.begin(), model.meshes.end(), [](const ModelMeshCPU& m) { return m.meshName == "WeaponA2"; }));
    rep = wear("Human", "Female", {weapon_piece("WeaponA2", 4501)}, WeaponPlacement::Stowed, model);
    CHECK_EQ(where(rep, "WeaponA2"), std::string("used: on actionpoint:CHolsterBack"));
}

// One file can hold a pistol in four colors, or a thing as it lies about and as it is held. All of it was in the hand.
CM_TEST(assemble, a_weapon_of_several_versions_shows_one) {
    // Red, green, blue and plain, for the teams of World versus World: the plain one, as at rest. Of three colors the
    // red one, and of day and night the day.
    struct Sample { const char* slot; uint32_t skin; const char* part; size_t meshes; };
    for (const Sample& s : {Sample{"WeaponA1", 8070, "pistolbase", 3}, {"WeaponA1", 7974, "daggerbase", 3}, {"WeaponA1", 7951, "swordbase", 3},
                            {"WeaponA1", 14377, "red", 2}, {"WeaponA1", 4360, "axeday", 1}}) {
        const auto weapon = weapon_piece(s.slot, s.skin);
        for (const WeaponPlacement how : {WeaponPlacement::Hands, WeaponPlacement::Stowed}) {
            ModelPreview model;
            wear("Human", "Female", {weapon}, how, model);
            size_t meshes = 0;
            for (const ModelMeshCPU& m : model.meshes)
                if (m.meshName == s.slot) {
                    ++meshes;
                    CHECK_EQ(m.meshLabel, std::string(s.part));
                }
            CHECK_EQ(meshes, s.meshes);
        }
    }
}

CM_TEST(assemble, a_weapon_comes_in_the_version_that_was_chosen) {
    struct Sample { uint32_t skin; char version; const char* part; };
    for (const Sample& s : {Sample{7951, 'a', "swordred"}, {7951, 'b', "swordgreen"}, {7951, 0, "swordbase"}}) {
        ch::ManifestPiece weapon = weapon_piece("WeaponA1", s.skin);
        weapon.version = s.version;
        for (const WeaponPlacement how : {WeaponPlacement::Hands, WeaponPlacement::Stowed}) {
            ModelPreview model;
            wear("Human", "Female", {weapon}, how, model);
            size_t meshes = 0;
            for (const ModelMeshCPU& m : model.meshes)
                if (m.meshName == "WeaponA1") {
                    ++meshes;
                    CHECK_EQ(m.meshLabel, std::string(s.part));
                }
            CHECK(meshes >= 1);
        }
    }
    // The file on disk: the plain sword has three meshes, the red one five.
    const fs::path dir = fs::temp_directory_path() / "cm_test_weapon_version";
    fs::remove_all(dir);
    fs::create_directories(dir);
    for (const char version : {'\0', 'a'}) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = "Female";
        m.pieces = {weapon_piece("WeaponA1", 7951)};
        m.pieces[0].version = version;
        const fs::path sub = dir / (version ? "red" : "plain");
        const AssemblyReport r = assemble_character_separate(m, castlemist::test_ripper::real_dat(), sub.string());
        CHECK(r.ok);
        const AssemblyPart* p = part(r, "WeaponA1");
        CHECK(p && !p->file.empty());
        CHECK_EQ(glb_json(sub / p->file)["meshes"].size(), size_t(version ? 5 : 3));
    }
    fs::remove_all(dir);
}

// By the kind of weapon, as the client has it: bows in the left hand, a main hand weapon on the left hip, an off hand
// one on the right. Until 2026-12-30 bows were in the right hand and the hips the other way round.
CM_TEST(assemble, each_kind_of_weapon_has_its_place) {
    struct Sample { const char* slot; uint32_t skin; const char *in_use, *put_away; };
    for (const Sample& s : {Sample{"WeaponA1", 4518, "RightHand", "LHolsterHip"},     // sword
                            {"WeaponA2", 4518, "LeftHand", "RHolsterHip"},
                            {"WeaponA1", 4546, "LeftHand", "RHolsterBack"},           // longbow
                            {"WeaponA1", 4542, "LeftHand", "RHolsterBack"},           // short bow
                            {"WeaponA1", 4523, "RightHand", "RHolsterBack"},          // greatsword
                            {"WeaponA1", 4544, "RightHand", "RHolsterBack"},          // rifle
                            {"WeaponA1", 4502, "RightHand", "LHolsterBack"},          // staff
                            {"WeaponA1", 4506, "RightHand", "LHolsterBack"},          // hammer
                            {"WeaponA2", 4558, "LeftHand", "RHolsterHip"},            // focus
                            {"WeaponA2", 4550, "LeftHand", "RHolsterHip"},            // torch
                            {"WeaponA2", 4501, "Shield", "CHolsterBack"}}) {
        ModelPreview model;
        const auto on = [](const char* place) { return "used: on actionpoint:" + std::string(place); };
        CHECK_EQ(where(wear("Norn", "Male", {weapon_piece(s.slot, s.skin)}, WeaponPlacement::Hands, model), s.slot), on(s.in_use));
        CHECK_EQ(where(wear("Norn", "Male", {weapon_piece(s.slot, s.skin)}, WeaponPlacement::Stowed, model), s.slot), on(s.put_away));
    }
    // Eight skins name a place of their own for when they are put away.
    for (const auto& [slot, skin, place] : {std::tuple{"WeaponA1", 14421u, "RHolsterHip"}, {"WeaponA1", 14425u, "LHolsterHip"}, {"WeaponA1", 14426u, "LHolsterBack"},
                                            {"WeaponA2", 14361u, "RHolsterHip"}, {"WeaponA1", 14158u, "RightHand"}}) {
        ModelPreview model;
        CHECK_EQ(where(wear("Human", "Male", {weapon_piece(slot, skin)}, WeaponPlacement::Stowed, model), slot), "used: on actionpoint:" + std::string(place));
    }
    size_t own = 0;
    for (const auto& [id, facts] : castlemist::cmap::skin_facts()) own += facts.place != 0;
    CHECK_EQ(own, size_t{8});
    // A model can serve several kinds (one file is a longbow and a short bow), so by the model alone some have no answer.
    for (const auto& [skin, type] : {std::pair{4546u, 2}, {4542u, 3}, {4523u, 6}, {4501u, 16}})
        CHECK_EQ(int{castlemist::cmap::weapon_facts(skin, 0).value_or(castlemist::cmap::SkinFacts{}).part}, type);
    CHECK_EQ(weapon_piece("WeaponA1", 4546).file_ids[0], weapon_piece("WeaponA1", 4542).file_ids[0]);
    CHECK(!castlemist::cmap::weapon_facts(0, weapon_piece("WeaponA1", 4546).file_ids[0]));
    CHECK_EQ(int{castlemist::cmap::weapon_facts(0, weapon_piece("WeaponA1", 4523).file_ids[0]).value_or(castlemist::cmap::SkinFacts{}).part}, 6);
}

// The game has only the weapon set in use on the body, and a shield on the back in front of a back item, but not of a cape.
CM_TEST(assemble, only_the_weapon_set_in_use_is_on_the_body) {
    const auto sword = weapon_piece("WeaponA1", 4518), shield = weapon_piece("WeaponA2", 4501), bow = weapon_piece("WeaponB1", 4546),
               trident = weapon_piece("WeaponAquaticA", 4552);
    const auto wings = back_piece(2351), cape = back_piece(14278);
    const auto drawn = [](const ModelPreview& m, const char* name) {
        return std::any_of(m.meshes.begin(), m.meshes.end(), [&](const ModelMeshCPU& mesh) { return mesh.meshName == name; });
    };
    ModelPreview model;
    AssemblyReport rep = wear("Human", "Female", {sword, shield, bow, trident, wings}, WeaponPlacement::Stowed, model);
    CHECK_EQ(where(rep, "WeaponA1"), std::string("used: on actionpoint:LHolsterHip"));
    CHECK_EQ(where(rep, "WeaponA2"), std::string("used: on actionpoint:CHolsterBack"));
    CHECK_EQ(part(rep, "WeaponB1")->status, std::string("dropped"));
    CHECK_EQ(part(rep, "WeaponAquaticA")->status, std::string("dropped"));
    CHECK_EQ(part(rep, "Backpack")->status, std::string("dropped"));
    CHECK(drawn(model, "WeaponA1") && drawn(model, "WeaponA2") && !drawn(model, "WeaponB1") && !drawn(model, "Backpack"));
    rep = wear("Human", "Female", {sword, shield, cape}, WeaponPlacement::Stowed, model);
    CHECK(part(rep, "Backpack")->status == "used" && drawn(model, "Backpack"));
    rep = wear("Human", "Female", {sword, shield, wings}, WeaponPlacement::Hands, model);   // the shield is on the arm
    CHECK(part(rep, "Backpack")->status == "used" && drawn(model, "Backpack"));
    // Nothing in the first set: the second is the one in use.
    rep = wear("Human", "Female", {bow}, WeaponPlacement::Hands, model);
    CHECK_EQ(where(rep, "WeaponB1"), std::string("used: on actionpoint:LeftHand"));
}

// How big a body carries a weapon: the size of its bone times the skeleton file's `masterscale`. Until 2026-12-30 a
// greatsword was as long on an asura as on a norn.
CM_TEST(assemble, weapons_are_as_big_as_the_body_carries_them) {
    struct Sample { const char *race, *gender; double hand; };
    for (const Sample& s : {Sample{"Human", "Female", 1}, {"Norn", "Male", 1.5}, {"Charr", "Male", 1.77}, {"Asura", "Male", 0.75}}) {
        ModelPreview model;
        const AssemblyReport rep = wear(s.race, s.gender, {weapon_piece("WeaponA1", 4523), back_piece(8319)}, WeaponPlacement::Hands, model);
        CHECK_EQ(where(rep, "WeaponA1"), std::string("used: on actionpoint:RightHand"));
        Gw2Dat dat;
        load_dat_file(dat, castlemist::test_ripper::real_dat());
        const std::optional<ModelPreview> own = detail::load_model(dat, weapon_piece("WeaponA1", 4523).file_ids[0]);
        CHECK(own.has_value());
        if (!own) return;
        const auto length = [](const ModelPreview& m, const std::string& name) {
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (const ModelMeshCPU& mesh : m.meshes)
                if (name.empty() || mesh.meshName == name)
                    for (const GVertex& v : mesh.vertices) {
                        const float p[3] = {v.px, v.py, v.pz};
                        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
                    }
            return std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
        };
        // The hand turns the box, so the size is read off the socket; the box is only close to it.
        double socket = 0;
        for (const ModelJoint& j : model.joints)
            if (j.name == "actionpoint:RightHand")
                socket = 1 / std::sqrt(j.invWorld[0] * j.invWorld[0] + j.invWorld[1] * j.invWorld[1] + j.invWorld[2] * j.invWorld[2]);
        std::printf("  %s %s: the hand carries at %.3f, box %.1f of %.1f\n", s.race, s.gender, socket, length(model, "WeaponA1"), length(*own, ""));
        CHECK_NEAR(socket, s.hand, 0.02);
        CHECK(length(model, "WeaponA1") > 0.6 * s.hand * length(*own, "") && length(model, "WeaponA1") < 1.6 * s.hand * length(*own, ""));
    }
}

// Thick coats push the sockets out. The files say the move twice: in the axes of the bone the socket hangs on, and, to
// take it back, in the model's, measured in the socket's size. Read the first way, the second comes out as long, and it goes straight back from the
// back and straight out from the hip; in any other axes it would go up or sideways.
CM_TEST(assemble, thick_armor_pushes_the_sockets_out) {
    const char* dat = castlemist::test_ripper::real_dat();
    struct Sample {
        const char *race, *gender;
        uint64_t coat;
        const char* socket;
        float back;                 // how long the file's own way back is, in the socket's size
        std::array<float, 3> out;   // where it goes: z is up when negative, y is backwards, x is to the left
    };
    const Sample samples[] = {
        {"Human", "Female", 0x69834a349c2d, "actionpoint:CHolsterBack", 4.756181f, {0, 1, 0}},
        {"Human", "Female", 0x69834a349c2d, "actionpoint:RHolsterBack", 4.687492f, {0, 1, 0}},
        {"Human", "Female", 0x69834a349c2d, "actionpoint:RHolsterHip", 1.799996f, {-1, 0, 0}},
        {"Charr", "Male", 0xd2d2b9e2, "actionpoint:CHolsterBack", 6.653090f, {0, 1, 0}},     // Perfected Envoy Jerkin
        {"Charr", "Male", 0xd2d2b9e2, "actionpoint:LHolsterBack", 11.021839f, {0, 1, 0}},
        {"Charr", "Male", 0x348dc524837, "actionpoint:LHolsterHip", 9.599983f, {1, 0, 0}},   // Mist Walker Coat
        {"Norn", "Male", 0xd2c9c8b09a517, "actionpoint:RHolsterHip", 14.378105f, {0, 0, 1}},   // Whisper's Secret Robes
    };
    for (const Sample& s : samples) {
        ch::CharacterManifest m;
        m.race = s.race;
        m.gender = s.gender;
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.weapons = WeaponPlacement::None;
        ModelPreview bare, worn;
        CHECK(assemble_character_model(m, dat, bare, opt).ok);
        m.pieces.push_back(armor("Coat", "coat", s.coat));
        CHECK(assemble_character_model(m, dat, worn, opt).ok);
        const auto joint = [&](const ModelPreview& model) -> const ModelJoint& {
            for (const ModelJoint& j : model.joints)
                if (j.name == s.socket) return j;
            throw std::runtime_error(s.socket);
        };
        const ModelJoint &was = joint(bare), &now = joint(worn);
        std::array<float, 3> own{};
        for (size_t c = 0; c < 3; ++c)
            for (size_t k = 0; k < 3; ++k) own[c] += (now.pos[k] - was.pos[k]) * was.invWorld[k * 4 + c];
        std::printf("  %s %s %s: %.2f %.2f %.2f further out\n", s.race, s.gender, s.socket, now.pos[0] - was.pos[0], now.pos[1] - was.pos[1],
                    now.pos[2] - was.pos[2]);
        const std::string race = s.race;
        const float gear = race == "Norn" ? 1.5f : race == "Charr" ? 1.33f : 1.0f;   // the sockets have it on top: size_sockets()
        const float far_out = std::sqrt(own[0] * own[0] + own[1] * own[1] + own[2] * own[2]);
        CHECK(std::fabs(far_out * gear - s.back) < 2e-3f);
        float along = 0, length = 0;
        for (size_t k = 0; k < 3; ++k) along += (now.pos[k] - was.pos[k]) * s.out[k], length += (now.pos[k] - was.pos[k]) * (now.pos[k] - was.pos[k]);
        CHECK(along > 0.999f * std::sqrt(length));
        // The bones the skin hangs on stay.
        for (const ModelJoint& j : bare.joints)
            if (j.name.starts_with("bone:"))
                for (const ModelJoint& k : worn.joints)
                    if (k.name == j.name)
                        for (size_t c = 0; c < 3; ++c) CHECK(std::fabs(k.pos[c] - j.pos[c]) < 1e-3f);
    }
}

// Some leggings also turn the hip sockets. Their way back holds the whole motion in the model's axes: only a turn about
// the socket's own axes gives it. The Human's sword tip swings outward; about the parent's axes it would swing round her.
CM_TEST(assemble, leggings_turn_the_hip_sockets_about_their_own_axes) {
    struct Sample {
        const char* race;
        uint32_t skin;
        std::array<float, 9> back;   // the file's own way back, by rows
    };
    const Sample samples[] = {
        {"Human", 132, {0.965926f, 0, 0.258819f, 0, 1, 0, -0.258819f, 0, 0.965926f}},
        {"Sylvari", 512, {0.965926f, 0, 0.258819f, 0.066987f, 0.965926f, -0.25f, -0.25f, 0.258819f, 0.933013f}},
    };
    real_cmap();
    for (const Sample& s : samples) {
        ch::CharacterManifest m;
        m.race = s.race;
        m.gender = "Female";
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.weapons = WeaponPlacement::None;
        ModelPreview bare, worn;
        CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), bare, opt).ok);
        m.pieces.push_back(armor("Leggings", "leggings", castlemist::cmap::skin_token(s.skin)));
        CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), worn, opt).ok);
        const auto joint = [&](const ModelPreview& model) -> const ModelJoint& {
            for (const ModelJoint& j : model.joints)
                if (j.name == "actionpoint:RHolsterHip") return j;
            throw std::runtime_error("no hip socket");
        };
        const float *was = joint(bare).invWorld, *now = joint(worn).invWorld;
        float size2 = 0;   // of the socket: the columns of its inverse are its axes over its size
        for (int k = 0; k < 3; ++k) size2 += was[k * 4] * was[k * 4];
        std::printf("  %s %u:", s.race, s.skin);
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 3; ++col) {
                float v = 0;
                for (size_t j = 0; j < 3; ++j) v += now[col * 4 + j] * was[row * 4 + j] / size2;
                std::printf(" %.4f", v);
                CHECK_NEAR(v, s.back[row * 3 + col], 2e-3f);
            }
        std::printf("\n");
    }
}

CM_TEST(assemble, a_back_item_wears_the_model_its_skin_tags_for_the_race_and_sex) {
    // Until 2026-12-21 every race wore the first file, the human male's, where his back is:
    // 34.5 above an Asura's chest top, 25.3 below a Charr's, 17.2 below a Norn woman's.
    const BackFit asura = wear_back("Asura", "Female", 14278);
    CHECK_EQ(asura.file, 3826865u);
    CHECK(std::fabs(asura.top_gap) < 6.0f);
    // The two sexes of a race share a rig, so only the tag tells their capes apart.
    const BackFit charr = wear_back("Charr", "Male", 14278);
    CHECK_EQ(charr.file, 3826867u);
    CHECK(std::fabs(charr.top_gap) < 6.0f);
    CHECK_EQ(wear_back("Charr", "Female", 14278).file, 3826866u);
    const BackFit norn = wear_back("Norn", "Female", 14278);
    CHECK_EQ(norn.file, 3826871u);
    CHECK(std::fabs(norn.top_gap) < 6.0f);
    CHECK_EQ(wear_back("Sylvari", "Female", 14278).file, 3826873u);
    // Two capes the nearest rig got wrong on a Charr man (it took the woman's).
    CHECK_EQ(wear_back("Charr", "Male", 12646).file, 3436592u);
    const BackFit third = wear_back("Charr", "Male", 12047);
    CHECK_EQ(third.file, 3255270u);
    CHECK(std::fabs(third.top_gap) < 6.0f);                    // was +29.4 on the human file
    // 12646 has a high collar: its top is above the chest's, never below.
    const BackFit collar = wear_back("Norn", "Female", 12646);
    CHECK_EQ(collar.file, 3436595u);
    CHECK(collar.top_gap < 0.0f && collar.top_gap > -32.0f);   // was +6.2
    // The owner's cape (2026-12-21): the first file put it at a human's shoulders.
    const BackFit alita = wear_back("Norn", "Female", 10084);
    CHECK_EQ(alita.file, 2478809u);
    CHECK(std::fabs(alita.centre) < 3.0f);
    // All of them on the file's own cloth weights.
    CHECK_EQ(asura.warnings + charr.warnings + norn.warnings + collar.warnings + third.warnings + alita.warnings, size_t{0});
}

CM_TEST(assemble, a_pack_or_pet_on_the_back_keeps_its_size_and_its_own_model) {
    // Not capes: 49ba59f moved and resized them as if they were (the Springer Kit 12.5 -> 271 wide)
    // and gave them the nearest rig's file.
    const BackFit kit = wear_back("Asura", "Female", 8319);
    CHECK(kit.width > 5.0f && kit.width < 30.0f);
    const std::vector<uint32_t> griffon = castlemist::cmap::resolve_all(castlemist::cmap::CONTENT_TYPE_SKIN, 7996);
    CHECK(!griffon.empty());
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"}) {
        const std::string key = std::string(race) + "Male";
        const uint32_t tagged = castlemist::cmap::back_model(7996, key);
        CHECK_EQ(wear_back(race, "Male", 7996).file, tagged ? tagged : griffon[0]);
    }
}

CM_TEST(assemble, back_items_on_a_rig_of_another_size_are_exported_as_big_as_they_are) {
    // Their own bones kept the size their file's spine has: the wings came out 2.78 times too big (89 off),
    // the Springer Kit 7 times (117 off). 81.7 in the pose they are worn in, and her back holster is 0.9.
    const BackFit wings = wear_back("Sylvari", "Female", 2351);
    CHECK_NEAR(wings.width, 73.6f, 0.5f);
    CHECK(wings.rest_off < 0.05f);
    for (const char* race : {"Sylvari", "Asura"}) {
        const BackFit kit = wear_back(race, "Female", 8319);
        CHECK(kit.width > 5.0f && kit.width < 30.0f);
        CHECK(kit.rest_off < 0.05f);
    }
}

CM_TEST(assemble, packs_pets_and_wings_hang_on_the_back_not_at_the_feet) {
    // Bones named like the body's (a pet's own spine) took these for a cape, and left them where their file
    // has them: at the feet, the Jackal Pup as big as a pony. The boxes are worked out apart from the assembly
    // (vertex in its stowed pose * inverse stow point * holster), against the holster: z is up when negative, y is backwards.
    struct Want { const char* race; const char* gender; uint32_t skin; std::array<float, 3> lo, hi; };
    const Want want[] = {
        {"Sylvari", "Female", 7996, {-6.4f, -4.3f, -13.0f}, {6.5f, 12.3f, 22.3f}},      // Griffon Hatchling
        {"Sylvari", "Female", 2350, {-19.8f, -3.9f, -27.0f}, {13.2f, 22.5f, 15.7f}},    // Zephyr Rucksack
        {"Sylvari", "Female", 7755, {-5.5f, -3.4f, -11.2f}, {5.5f, 9.8f, 14.6f}},       // Jackal Pup
        {"Sylvari", "Female", 8319, {-4.8f, -3.1f, -11.4f}, {5.5f, 7.8f, 8.3f}},        // Springer Kit
        {"Sylvari", "Female", 2351, {-37.5f, -8.3f, -21.2f}, {36.1f, 18.7f, -0.7f}},    // Holographic Dragon Wings
        {"Sylvari", "Female", 2375, {-7.0f, -3.9f, -11.7f}, {7.7f, 8.1f, 9.1f}},        // Toymaker's Bag: no stow point
        {"Asura", "Male", 7755, {-3.5f, -2.1f, -7.1f}, {3.5f, 6.1f, 9.1f}},             // times 0.75, as an asura carries things
        {"Asura", "Male", 2350, {-12.4f, -2.4f, -16.9f}, {8.3f, 14.0f, 9.8f}},
    };
    for (const Want& w : want) {
        const BackFit fit = wear_back(w.race, w.gender, w.skin);
        CHECK(fit.on_holster);
        for (size_t k = 0; k < 3; ++k) {
            CHECK_NEAR(fit.lo[k], w.lo[k], 1.0f);
            CHECK_NEAR(fit.hi[k], w.hi[k], 1.0f);
        }
        CHECK(fit.rest_off < 0.05f);
    }
    // A cape stays on the body's own bones.
    const BackFit cape = wear_back("Norn", "Female", 10084);
    CHECK(!cape.on_holster);
    CHECK(std::fabs(cape.centre) < 3.0f);
}

CM_TEST(assemble, a_back_item_is_worn_as_its_skin_says) {
    // Four whose bones say little or the wrong thing: the game hangs them (docs/research/gw2-engine-body-and-gear.md, 5).
    for (const uint32_t skin : {8431u, 7288u, 11297u, 2373u}) {
        const BackFit fit = wear_back("Human", "Female", skin);
        std::printf("  %u (%u): %.1f %.1f %.1f to %.1f %.1f %.1f from the holster\n", skin, fit.file, fit.lo[0], fit.lo[1], fit.lo[2],
                    fit.hi[0], fit.hi[1], fit.hi[2]);
        CHECK(castlemist::cmap::back_on_body(skin, 0) == false);
        CHECK(fit.on_holster);
        CHECK(fit.rest_off < 0.05f);
    }
    size_t backs = 0, on_body = 0, unlike = 0, with_file = 0;
    for (const auto& [id, facts] : castlemist::cmap::skin_facts()) {
        if (facts.type != castlemist::cmap::SkinFacts::kBack) continue;
        const std::optional<bool> says = castlemist::cmap::back_on_body(id, 0);
        ++backs;
        on_body += says == true;
        // Game 1:1 knows the model, not the skin.
        for (const castlemist::cmap::BackModel& m : castlemist::cmap::back_models(id)) {
            ++with_file;
            if (castlemist::cmap::back_on_body(0, m.file) == says) continue;
            ++unlike;
            std::printf("  skin %u, model %u: its skins do not agree\n", id, m.file);
        }
    }
    std::printf("  %zu back skins, %zu on the body's bones, %zu models, %zu unlike\n", backs, on_body, with_file, unlike);
    CHECK(backs >= 458);
    CHECK(on_body >= 84 && on_body < backs / 3);
    CHECK_EQ(unlike, size_t{0});
}

CM_TEST(assemble, a_back_item_is_exported_in_the_pose_the_game_wears_it_in) {
    // Each vertex against the pose worked out apart from the assembly: the start of the clip, by the file's own
    // skin, then the file's stow point onto the holster, as the game view does it.
    namespace granny = castlemist::granny;
    struct Want { uint32_t skin; const char* clip; float moved; };
    const Want want[] = {{7996, "StowedA", 10.0f},      // Griffon Hatchling: clings, was stretched out
                         {13040, "stoweda08", 30.0f},   // Stellar Dragon Wings: folded, not the way in
                         {2356, "stoweda08", 0.0f}};    // Toxic Spore: worn as it is in its file
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    for (const Want& w : want) {
        ch::CharacterManifest man;
        man.race = "Sylvari";
        man.gender = "Female";
        man.pieces.push_back(back_piece(w.skin));
        AssemblyOptions opt;
        opt.hide_covered_body = true;
        opt.face_morphs = false;
        opt.weapons = WeaponPlacement::None;
        ModelPreview model;
        CHECK(assemble_character_model(man, castlemist::test_ripper::real_dat(), model, opt).ok);
        uint32_t file = 0;
        const std::optional<ModelPreview> own = detail::load_piece_model(man.pieces[0], "SylvariFemale", file,
                                                                         [&](uint32_t id) { return detail::load_model(dat, id); });
        CHECK(own.has_value());
        if (!own) return;
        const granny::Anim* clip = nullptr;
        for (const granny::Anim& a : own->animClips)
            if (a.name == w.clip) clip = &a;
        CHECK(clip != nullptr);
        const ModelJoint *stow = nullptr, *holster = nullptr;
        for (const ModelJoint& j : own->joints)
            if (j.name == "actionpoint:CStowBack") stow = &j;
        for (const ModelJoint& j : model.joints)
            if (j.name == "actionpoint:CHolsterBack") holster = &j;
        CHECK(stow && holster);
        if (!clip || !stow || !holster) return;
        std::vector<granny::PoseBone> bones;
        for (const ModelJoint& j : own->joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
        std::vector<granny::PoseXform> pose, rest;
        granny::composePose(bones, clip, 0, pose);
        granny::composePose(bones, nullptr, 0, rest);
        // model -> bone, then compared there: the exported vertex measured from the holster.
        const auto in = [](const ModelJoint& j, const std::array<double, 3>& p) {
            std::array<double, 3> o{};
            for (size_t c = 0; c < 3; ++c) o[c] = p[0] * j.invWorld[c] + p[1] * j.invWorld[4 + c] + p[2] * j.invWorld[8 + c] + j.invWorld[12 + c];
            return o;
        };
        std::vector<GVertex> worn;
        for (const ModelMeshCPU& mesh : model.meshes)
            if (mesh.meshName == "Backpack") worn.insert(worn.end(), mesh.vertices.begin(), mesh.vertices.end());
        size_t at = 0;
        double worst = 0, moved = 0;
        float off = 0;
        for (const ModelMeshCPU& mesh : own->meshes)
            for (const GVertex& v : mesh.vertices) {
                if (at >= worn.size()) break;
                std::array<double, 3> p{};
                double total = 0;
                for (int k = 0; k < 4; ++k) {
                    if (v.bwt[k] <= 0) continue;
                    float m[16];
                    granny::skinMatrix(bones[v.bidx[k]], pose[v.bidx[k]], m);
                    for (size_t c = 0; c < 3; ++c) p[c] += v.bwt[k] * (v.px * m[c] + v.py * m[4 + c] + v.pz * m[8 + c] + m[12 + c]);
                    total += v.bwt[k];
                }
                for (double& c : p) c /= total;
                const std::array<double, 3> game = in(*stow, p), was = in(*stow, {v.px, v.py, v.pz});
                const GVertex& e = worn[at++];
                const std::array<double, 3> got = in(*holster, {e.px, e.py, e.pz});
                double d = 0, m = 0;
                for (size_t c = 0; c < 3; ++c) d += (got[c] - game[c]) * (got[c] - game[c]), m += (got[c] - was[c]) * (got[c] - was[c]);
                worst = std::max(worst, std::sqrt(d));
                moved = std::max(moved, std::sqrt(m));
                off = std::max(off, off_at_rest(model, e));
            }
        CHECK_EQ(at, worn.size());
        CHECK(worst < 0.02);
        CHECK(w.moved > 0 ? moved > w.moved : moved < 0.02);
        CHECK(off < 0.05f);   // the exported bones stand where the geometry is
    }
}

CM_TEST(assemble, what_the_game_hides_of_a_worn_back_item_is_left_out_unless_asked_for) {
    const auto wear = [](uint32_t skin, const std::set<uint64_t>& asked, ModelPreview& model) {
        ch::CharacterManifest man;
        man.race = "Sylvari";
        man.gender = "Female";
        man.pieces.push_back(back_piece(skin));
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.weapons = WeaponPlacement::None;
        opt.back_parts = asked;
        AssemblyReport rep = assemble_character_model(man, castlemist::test_ripper::real_dat(), model, opt);
        CHECK(rep.ok);
        return rep;
    };
    const auto back = [](const ModelPreview& m) {
        std::vector<size_t> vertices;
        for (const ModelMeshCPU& mesh : m.meshes)
            if (mesh.meshName == "Backpack") vertices.push_back(mesh.vertices.size());
        return vertices;
    };
    // Forged Backpack: its glider and the fire of its jets, nine meshes of ten.
    ModelPreview plain, asked;
    const AssemblyReport rep = wear(8038, {}, plain);
    CHECK_EQ(rep.back_parts.size(), size_t{9});
    CHECK(back(plain) == std::vector<size_t>{3925});
    CHECK(rep.back_note.find("gliderDye") != std::string::npos);
    CHECK(rep.back_note.ends_with("and 3 more."));
    const AssemblyPart* row = part(rep, "Backpack parts");
    CHECK(row && row->status == "dropped" && row->reason == rep.back_note);
    if (rep.back_parts.empty()) return;
    CHECK_EQ(rep.back_parts[0].name, std::string("gliderDye"));
    const AssemblyReport with = wear(8038, {rep.back_parts[0].bone}, asked);
    CHECK((back(asked) == std::vector<size_t>{2918, 3925}));
    CHECK(with.back_parts.size() == 9 && with.back_parts[0].shown && !with.back_parts[1].shown);
    CHECK(with.back_note.find("gliderDye") == std::string::npos);
    // The body and what the back item shows are as they were.
    size_t same = 0;
    for (const ModelMeshCPU& a : plain.meshes)
        for (const ModelMeshCPU& b : asked.meshes) {
            if (a.meshName != b.meshName || a.vertices.size() != b.vertices.size()) continue;
            bool equal = true;
            for (size_t i = 0; i < a.vertices.size() && equal; ++i)
                equal = a.vertices[i].px == b.vertices[i].px && a.vertices[i].py == b.vertices[i].py && a.vertices[i].pz == b.vertices[i].pz;
            same += equal;
            if (equal) break;
        }
    CHECK_EQ(same, plain.meshes.size());
    // One the game shows whole says nothing.
    ModelPreview whole;
    const AssemblyReport none = wear(2350, {}, whole);
    CHECK(none.back_parts.empty() && none.back_note.empty() && !part(none, "Backpack parts"));
}

CM_TEST(assemble, a_cape_is_posed_by_its_own_worn_clip_too) {
    // 13090 curls, where its file has it straight: against its file posed apart (it was made where this body is).
    ch::CharacterManifest man;
    man.race = "Human";
    man.gender = "Male";
    man.pieces.push_back(back_piece(13090));
    AssemblyOptions opt;
    opt.face_morphs = false;
    opt.weapons = WeaponPlacement::None;
    ModelPreview model;
    CHECK(assemble_character_model(man, castlemist::test_ripper::real_dat(), model, opt).ok);
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    uint32_t file = 0;
    std::optional<ModelPreview> own = detail::load_piece_model(man.pieces[0], "HumanMale", file, [&](uint32_t id) { return detail::load_model(dat, id); });
    CHECK(own.has_value());
    if (!own) return;
    const ModelPreview before = *own;
    const auto clip = std::find_if(own->animClips.begin(), own->animClips.end(), [](const auto& a) { return a.name == "StowedA"; });
    CHECK(clip != own->animClips.end());
    if (clip == own->animClips.end()) return;
    const castlemist::granny::Anim worn = *clip;
    CHECK(pose_at_rest(*own, worn, 0));
    double moved = 0, worst = 0;
    float off = 0;
    size_t at = 0;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.meshName != "Backpack") continue;
        CHECK(at < own->meshes.size() && own->meshes[at].vertices.size() == mesh.vertices.size());
        if (at >= own->meshes.size()) return;
        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            const GVertex &e = mesh.vertices[i], &w = own->meshes[at].vertices[i], &b = before.meshes[at].vertices[i];
            worst = std::max(worst, std::hypot(double(e.px) - w.px, double(e.py) - w.py, double(e.pz) - w.pz));
            moved = std::max(moved, std::hypot(double(b.px) - w.px, double(b.py) - w.py, double(b.pz) - w.pz));
            off = std::max(off, off_at_rest(model, e));
        }
        ++at;
    }
    std::printf("  moved %.1f, off by %.4f\n", moved, worst);
    CHECK_EQ(at, own->meshes.size());
    CHECK(moved > 5.0);
    CHECK(worst < 0.02);
    CHECK(off < 0.05f);
    // Flowing Silk: its pose sizes its bones unevenly, which came apart in a file (82 off).
    CHECK(wear_back("Human", "Male", 12625).rest_off < 0.05f);
}

CM_TEST(assemble, a_cape_with_no_file_for_the_race_is_moved_to_this_back) {
    // A piece that knows one file only: the human male's cape on an Asura hangs from her
    // back holster (it floated 34.5 above her chest top), turned and moved but not resized.
    const BackFit human = wear_back("Human", "Male", 0, {kCape14278[0]});
    const BackFit fit = wear_back("Asura", "Female", 0, {kCape14278[0]});
    CHECK_EQ(fit.file, 3826869u);
    CHECK(std::fabs(fit.top_gap) < 6.0f);
    CHECK_NEAR(fit.width, human.width, human.width * 0.1f);   // turned with her holster, same size
}

CM_TEST(assemble, the_piece_export_and_open_model_take_the_same_file_as_the_character) {
    // Exporting only the cape, and "Open model", gave the human male's file (2026-12-21).
    const ch::ManifestPiece cape = back_piece(10084);
    CHECK_EQ(piece_model_file(cape, "NornFemale"), 2478809u);
    CHECK_EQ(piece_model_file(cape, "NornFemale"), wear_back("Norn", "Female", 10084).file);
    CHECK_EQ(piece_model_file(back_piece(14278), "CharrFemale"), 3826866u);
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const fs::path out = fs::temp_directory_path() / "cm_test_t44_cape_piece.glb";
    const PieceExportResult r = export_piece(PieceContext{&dat, nullptr, "NornFemale"}, cape, out.string());
    CHECK(r.ok);
    CHECK_EQ(r.mesh, 2478809u);
    fs::remove(out);
}

CM_TEST(assemble, a_piece_whose_file_does_not_load_takes_the_first_listed_one_that_does) {
    ch::ManifestPiece p;
    p.slot = "Backpack";
    p.file_ids = {11, 12, 11, 13, 14};
    std::vector<uint32_t> asked;
    const auto load = [&](uint32_t id) -> std::optional<ModelPreview> {
        asked.push_back(id);
        if (id == 11) return std::nullopt;            // damaged
        ModelPreview m;
        if (id != 12) m.meshes.emplace_back();        // 12 is the icon: nothing to show
        return m;
    };
    uint32_t file = 0;
    const std::optional<ModelPreview> m = detail::load_piece_model(p, "HumanMale", file, load);
    CHECK(m && m->meshes.size() == 1);
    CHECK_EQ(file, 13u);
    CHECK(asked == (std::vector<uint32_t>{11, 12, 13}));
    // None loads: it says which one it wanted.
    p.file_ids = {11};
    CHECK(!detail::load_piece_model(p, "HumanMale", file, load));
    CHECK_EQ(file, 11u);
    // No skin id, or a slot that is no back item: the first listed file, with no look at the tags.
    p.file_ids = {13, 14};
    CHECK_EQ(piece_model_file(p, "NornFemale"), 13u);
    p.slot = "Coat";
    p.skin_id = 10084;
    CHECK_EQ(piece_model_file(p, "NornFemale"), 13u);
    CHECK_EQ(piece_model_file(ch::ManifestPiece{}, "NornFemale"), 0u);
}

CM_TEST(assemble, every_back_models_tags_are_a_race_a_sex_and_a_listed_file) {
    // The layout the chooser trusts, over every back skin (2026-12-22: 151 skins with tags).
    real_cmap();
    namespace cmap = castlemist::cmap;
    size_t skins = 0, models = 0;
    for (const cmap::ContentRef& ref : cmap::objects()) {
        if (ref.type != cmap::CONTENT_TYPE_SKIN) continue;
        const std::vector<cmap::BackModel>& tagged = cmap::back_models(ref.id);
        if (tagged.empty()) continue;
        ++skins;
        const std::vector<uint32_t>& files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, ref.id);
        for (const cmap::BackModel& b : tagged) {
            ++models;
            CHECK(b.race <= 4);
            CHECK(b.sex == 0 || b.sex == 1 || b.sex == 3);
            CHECK(std::find(files.begin(), files.end(), b.file) != files.end());
        }
    }
    CHECK(skins >= 100);
    CHECK(models >= skins);
}

namespace {

// A piece's atlas footprint in an assembled model: every atlas pixel whose centre
// lies strictly inside a triangle of one of its meshes (and inside `within`, x0 y0 x1 y1,
// if given), with the RGBA of the atlas texture that mesh's material samples there.
struct AtlasFootprint {
    std::map<size_t, std::array<uint8_t, 4>> px;  // pixel index -> colour
    std::set<std::string> materials;              // atlas materials its meshes are on, without their lit copies
    std::set<int> normals;                        // the normal textures of all of them: one per page
};

AtlasFootprint atlas_footprint(const ModelPreview& model, const std::string& slot,
                               std::optional<std::array<int, 4>> within = std::nullopt) {
    auto inside = [&](int x, int y) {
        return !within || (x >= (*within)[0] && y >= (*within)[1] && x < (*within)[2] && y < (*within)[3]);
    };
    AtlasFootprint fp;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.meshName != slot || mesh.materialIndex >= model.materials.size()) continue;
        const ModelMaterialCPU& mat = model.materials[mesh.materialIndex];
        if (mat.materialName.rfind("CharacterAtlas", 0) != 0 || mat.diffuseTex < 0) continue;
        if (mat.materialName.rfind("CharacterAtlasGlow", 0) != 0) fp.materials.insert(mat.materialName);
        fp.normals.insert(mat.normalTex);
        const ModelTextureCPU& tex = model.textures.at(static_cast<size_t>(mat.diffuseTex));
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            float px[3], py[3];
            for (int k = 0; k < 3; ++k) {
                const GVertex& v = mesh.vertices.at(mesh.indices[t + static_cast<size_t>(k)]);
                px[k] = v.u * tex.width;
                py[k] = v.v * tex.height;
            }
            const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
            if (std::fabs(area) < 1e-6f) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({px[0], px[1], px[2]}))));
            const int x1 = std::min(tex.width - 1, static_cast<int>(std::ceil(std::max({px[0], px[1], px[2]}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({py[0], py[1], py[2]}))));
            const int y1 = std::min(tex.height - 1, static_cast<int>(std::ceil(std::max({py[0], py[1], py[2]}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float cx = x + 0.5f, cy = y + 0.5f;
                    const float a = ((px[1] - cx) * (py[2] - cy) - (px[2] - cx) * (py[1] - cy)) / area;
                    const float b = ((px[2] - cx) * (py[0] - cy) - (px[0] - cx) * (py[2] - cy)) / area;
                    if (a <= 0 || b <= 0 || 1 - a - b <= 0) continue;
                    const size_t i = static_cast<size_t>(y) * static_cast<size_t>(tex.width) + static_cast<size_t>(x);
                    const uint8_t* p = tex.rgba.data() + i * 4;
                    if (inside(x, y)) fp.px[i] = {p[0], p[1], p[2], p[3]};
                }
        }
    }
    return fp;
}

// With CM_ATLAS_SHOT_DIR set: the model's atlas diffuse textures as <dir>/<stem>[_<material>].png.
void write_atlas_shots(const ModelPreview& model, const std::string& stem) {
    const char* dir = std::getenv("CM_ATLAS_SHOT_DIR");
    if (!dir || !*dir) return;
    for (const ModelMaterialCPU& mat : model.materials) {
        if (mat.materialName.rfind("CharacterAtlas", 0) != 0 || mat.materialName.rfind("CharacterAtlasGlow", 0) == 0 ||
            mat.diffuseTex < 0)
            continue;
        const ModelTextureCPU& tex = model.textures.at(static_cast<size_t>(mat.diffuseTex));
        castlemist::exportgltf::sky::Image img{tex.width, tex.height, tex.rgba};
        for (size_t i = 3; i < img.rgba.size(); i += 4) img.rgba[i] = 255;  // RGB only: alpha cut-outs hide colour
        const std::string suffix = mat.materialName == "CharacterAtlas" ? "" : "_" + mat.materialName;
        std::string error;
        CHECK(castlemist::exportgltf::sky::write_png(img, (fs::path(dir) / (stem + suffix + ".png")).string(), error));
    }
}

// The in-game look of a HumanMale (face morphs off) wearing archive armor tokens as Light pieces, in this order; every piece used.
// Its atlas shots go out as `stem`.
ModelPreview human_male_kit(const std::vector<std::pair<const char*, uint64_t>>& pieces, const std::string& stem,
                            const char* race = "Human") {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = "Male";
    for (const auto& [slot, token] : pieces) {
        ch::ManifestPiece p = armor(slot, slot, token);
        p.weight_class = "Light";
        m.pieces.push_back(p);
    }
    AssemblyOptions opt;
    opt.face_morphs = false;
    opt.hide_covered_body = true;
    ModelPreview model;
    const AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    for (const auto& [slot, token] : pieces) CHECK(part(rep, slot) && part(rep, slot)->status == "used");
    write_atlas_shots(model, stem);
    return model;
}

// How many of `alone`'s pixels `mixed` lacks or has in another colour.
size_t differing(const AtlasFootprint& alone, const AtlasFootprint& mixed) {
    size_t n = 0;
    for (const auto& [i, c] : alone.px)
        if (auto it = mixed.px.find(i); it == mixed.px.end() || it->second != c) ++n;
    return n;
}

} // namespace

// docs/research/gw2-armor-atlas.md "Mixed layouts": every FileData names its own blit set,
// and a piece's mesh UVs are laid out on that set. HumanMale Light boots (ArmorLight, set 3:
// the boot overlap is slot 2 at (512,256)-(768,512)) and gloves on ArmorHeavy (set 2: slot 4
// at (512,384)-(640,512)) sample the same atlas pixels. Painted into one atlas the later
// piece overwrote the earlier one's texels (5,753 shared pixels, 2026-12-21 review). Each
// piece's atlas texels must be what it shows alone, whatever the order.
CM_TEST(assemble, pieces_on_different_layouts_never_overwrite_each_other) {
    const char* dat = castlemist::test_ripper::real_dat();
    constexpr uint64_t kBoots = 0x24D1C525693ull;     // Light item 551, skin 53: ArmorLight (set 3)
    constexpr uint64_t kGloves = 0x1D283BB144D1C1ull;  // Light item 98964, skin 11046: ArmorHeavy (set 2)
    {
        Gw2Dat archive;
        load_dat_file(archive, dat);
        const auto composite = load_composite(archive);
        CHECK(composite.has_value());
        if (!composite) return;
        const auto& fds = composite->race("HumanMale")->file_data;
        CHECK_EQ(int(fds.at(kBoots).blit_set), 3);
        CHECK_EQ(int(fds.at(kGloves).blit_set), 2);
    }
    auto build = [&](std::vector<std::pair<const char*, uint64_t>> pieces, const std::string& stem) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = "Male";
        for (const auto& [slot, token] : pieces) {
            ch::ManifestPiece p = armor(slot, slot, token);
            p.weight_class = "Light";
            m.pieces.push_back(p);
        }
        AssemblyOptions opt;
        opt.face_morphs = false;
        ModelPreview model;
        const AssemblyReport rep = assemble_character_model(m, dat, model, opt);
        CHECK(rep.ok);
        for (const auto& [slot, token] : pieces) CHECK(part(rep, slot) && part(rep, slot)->status == "used");
        // The collision is reported: one extra page, one warning, only when both pieces are worn.
        CHECK_EQ(warnings_naming(rep, "1 extra atlas page"), pieces.size() > 1 ? size_t{1} : size_t{0});
        write_atlas_shots(model, stem);
        return std::make_pair(std::move(model), rep);
    };
    const auto boots_alone = build({{"Boots", kBoots}}, "boots_alone");
    const auto gloves_alone = build({{"Gloves", kGloves}}, "gloves_alone");
    const AtlasFootprint boots0 = atlas_footprint(boots_alone.first, "Boots");
    const AtlasFootprint gloves0 = atlas_footprint(gloves_alone.first, "Gloves");
    size_t shared = 0;
    for (const auto& [i, c] : boots0.px) shared += gloves0.px.count(i);
    std::printf("boots %zu px, gloves %zu px, %zu shared\n", boots0.px.size(), gloves0.px.size(), shared);
    CHECK(shared > 5000);  // the two layouts really do collide

    std::vector<size_t> sizes, differs;  // checked once every build has run (and written its shots)
    for (bool boots_first : {true, false}) {
        const auto mixed = boots_first ? build({{"Boots", kBoots}, {"Gloves", kGloves}}, "boots_then_gloves")
                                       : build({{"Gloves", kGloves}, {"Boots", kBoots}}, "gloves_then_boots");
        for (const auto& [slot, alone] : {std::pair{"Boots", &boots0}, std::pair{"Gloves", &gloves0}}) {
            const AtlasFootprint fp = atlas_footprint(mixed.first, slot);
            size_t differ = 0;
            for (const auto& [i, c] : alone->px)
                if (auto it = fp.px.find(i); it == fp.px.end() || it->second != c) ++differ;
            std::printf("%s: %s %zu of %zu px differ from alone (materials:", boots_first ? "boots, gloves" : "gloves, boots",
                        slot, differ, alone->px.size());
            for (const std::string& name : fp.materials) std::printf(" %s", name.c_str());
            std::printf(")\n");
            CHECK_EQ(fp.materials.size(), size_t{1});  // each piece samples one atlas page
            CHECK_EQ(fp.normals.size(), size_t{1});    // its lit copies too
            sizes.push_back(fp.px.size() - alone->px.size());
            differs.push_back(differ);
        }
    }
    CHECK(std::all_of(sizes.begin(), sizes.end(), [](size_t n) { return n == 0; }));
    CHECK(std::all_of(differs.begin(), differs.end(), [](size_t n) { return n == 0; }));
}

// The colliding pair through the real exports: the .glb carries both atlas pages with their own images,
// and the VRChat export (without Blender) writes both pages' maps and lists them in its avatar manifest.
CM_TEST(assemble, a_second_atlas_page_reaches_the_glb_and_the_vrchat_maps) {
    const char* dat = castlemist::test_ripper::real_dat();
    ch::CharacterManifest m;
    m.name = "Mixed Layouts";
    m.race = "Human";
    m.gender = "Male";
    for (const auto& [slot, token] : {std::pair{"Boots", 0x24D1C525693ull}, std::pair{"Gloves", 0x1D283BB144D1C1ull}}) {
        ch::ManifestPiece p = armor(slot, slot, token);
        p.weight_class = "Light";
        m.pieces.push_back(p);
    }
    AssemblyOptions opt;
    opt.face_morphs = false;
    const fs::path dir = fs::temp_directory_path() / "cm_test_assemble_atlas_pages";
    fs::remove_all(dir);
    fs::create_directories(dir);

    const AssemblyReport rep = assemble_character(m, dat, (dir / "mixed.glb").string(), opt);
    CHECK(rep.ok);
    std::ifstream f(dir / "mixed.glb", std::ios::binary);
    const std::vector<uint8_t> glb((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(glb.size() > 28);
    if (glb.size() <= 28) return;
    uint32_t json_size = 0;
    std::memcpy(&json_size, glb.data() + 12, sizeof(json_size));
    const json j = json::parse(glb.begin() + 20, glb.begin() + 20 + json_size);
    std::map<std::string, int> image_of;  // atlas material -> its base colour image
    for (const auto& mat : j.at("materials")) {
        const std::string name = mat.value("name", std::string());
        if (name != "CharacterAtlas" && name != "CharacterAtlas2") continue;
        const int tex = mat.at("pbrMetallicRoughness").at("baseColorTexture").at("index").get<int>();
        image_of[name] = j.at("textures").at(static_cast<size_t>(tex)).at("source").get<int>();
    }
    CHECK_EQ(image_of.size(), size_t{2});
    if (image_of.size() == 2) CHECK(image_of["CharacterAtlas"] != image_of["CharacterAtlas2"]);

    const VrchatReport r = export_vrchat(m, dat, dir.string(), opt, {"unused", (dir / "no_blender_script.py").string()});
    CHECK(r.ok);
    std::ifstream manifest_file(r.avatar_manifest);
    const json manifest = json::parse(manifest_file);
    std::set<std::string> listed;
    for (const auto& mat : manifest.at("materials")) {
        const std::string name = mat.at("name").get<std::string>();
        for (const auto& map : mat.at("maps")) {
            listed.insert(map.get<std::string>());
            CHECK(fs::is_regular_file(fs::path(r.glb).parent_path() / manifest.at("files").at("textures").get<std::string>() /
                                      map.get<std::string>()));
        }
    }
    CHECK(listed.count("CharacterAtlas - BaseColor.png"));
    CHECK(listed.count("CharacterAtlas2 - BaseColor.png"));
    // The setup note names the extra pages only when there are some: the boots alone leave it as it was.
    auto notes = [](const std::string& path) {
        std::ifstream in(fs::path(std::u8string(path.begin(), path.end())), std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const std::string mixed_notes = notes(r.notes);
    CHECK(mixed_notes.find("the armor uses CharacterAtlas (CharacterAtlas2, ...") != std::string::npos);
    m.name = "Boots Only";
    m.pieces.pop_back();
    const VrchatReport single =
        export_vrchat(m, dat, dir.string(), opt, {"unused", (dir / "no_blender_script.py").string()});
    CHECK(single.ok);
    const std::string single_notes = notes(single.notes);
    CHECK(single_notes.find("the armor uses CharacterAtlas.\n") != std::string::npos);
    CHECK(single_notes.find("CharacterAtlas2") == std::string::npos);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// 2026-12-22: a character's face stays bare, also when a collision moves the helm that would
// paint it to another atlas page; an NPC's keeps the paint. HumanMale land helm 0x1096D12D6D673 (set 2, hideFlags 165504: the face,
// and the aquatic helm slot 7, where ArmorLight boots 0x24D1C525693 sample) paints the face over the skin by
// its alpha (56,444 sampled pixels). Helm 0x425C14CA4F paints it through its cut mask (skinFlags). Both move after the boots; the face, the helm and the boots must each be what
// they are without the other piece.
CM_TEST(assemble, a_helm_on_another_atlas_page_leaves_the_face_bare) {
    constexpr uint64_t kBoots = 0x24D1C525693ull;
    const std::array<int, 4> kFace{384, 512, 768, 768};  // ArmorHeavy's face slot
    const ModelPreview boots = human_male_kit({{"Boots", kBoots}}, "face_boots_alone");
    const AtlasFootprint boots0 = atlas_footprint(boots, "Boots");
    const AtlasFootprint bare_face = atlas_footprint(boots, "Body", kFace);
    for (const auto& [helm, name] : {std::pair{0x1096D12D6D673ull, "helm_over"}, std::pair{0x425C14CA4Full, "helm_cut"}}) {
        const ModelPreview alone = human_male_kit({{"Helm", helm}}, std::string(name) + "_alone");
        const ModelPreview mixed = human_male_kit({{"Boots", kBoots}, {"Helm", helm}}, std::string("boots_then_") + name);
        const AtlasFootprint face0 = atlas_footprint(alone, "Body", kFace);
        const AtlasFootprint helm0 = atlas_footprint(alone, "Helm");
        const AtlasFootprint face = atlas_footprint(mixed, "Body", kFace), on = atlas_footprint(mixed, "Helm");
        // The helms hide the ears, which sample the face: its pixels, not the bare head's.
        const size_t painted = differing(face0, bare_face), face_differ = differing(face0, face);
        const size_t helm_differ = differing(helm0, on), boots_differ = differing(boots0, atlas_footprint(mixed, "Boots"));
        std::printf("%s: face %zu px (%zu painted by the helm), %zu differ; helm %zu of %zu; boots %zu of %zu\n", name,
                    face0.px.size(), painted, face_differ, helm_differ, helm0.px.size(), boots_differ, boots0.px.size());
        CHECK(face0.px.size() > 50000);
        CHECK_EQ(painted, size_t{0});
        // Moved off the first page. The first helm's one plain mesh is see-through: a material of its own.
        CHECK(on.materials == (helm == 0x1096D12D6D673ull ? std::set<std::string>{} : std::set<std::string>{"CharacterAtlas2"}));
        CHECK(on.normals != face.normals);
        CHECK_EQ(on.normals.size(), size_t{1});                           // its lit copies too
        CHECK(face.materials == std::set<std::string>{"CharacterAtlas"});
        CHECK_EQ(face_differ, size_t{0});
        CHECK_EQ(helm_differ, size_t{0});
        CHECK_EQ(boots_differ, size_t{0});
    }
}

// 2026-12-21 review: a piece can also sample another set's paint where it paints nothing itself. CharrMale coat
// 0x1A6722E1E2 then gloves 0x74B0EE2D832 shared a page and 3,281 glove pixels showed the coat; the gloves first
// were right. Both orders must show each piece as it is alone.
CM_TEST(assemble, a_piece_never_shows_another_layouts_paint) {
    constexpr uint64_t kCoat = 0x1A6722E1E2ull, kGloves = 0x74B0EE2D832ull;
    const AtlasFootprint coat0 = atlas_footprint(human_male_kit({{"Coat", kCoat}}, "charr_coat_alone", "Charr"), "Coat");
    const AtlasFootprint gloves0 = atlas_footprint(human_male_kit({{"Gloves", kGloves}}, "charr_gloves_alone", "Charr"), "Gloves");
    CHECK(coat0.px.size() > 10000);
    CHECK(gloves0.px.size() > 10000);
    for (bool coat_first : {true, false}) {
        const ModelPreview mixed =
            coat_first ? human_male_kit({{"Coat", kCoat}, {"Gloves", kGloves}}, "charr_coat_then_gloves", "Charr")
                       : human_male_kit({{"Gloves", kGloves}, {"Coat", kCoat}}, "charr_gloves_then_coat", "Charr");
        const size_t coat_differ = differing(coat0, atlas_footprint(mixed, "Coat"));
        const size_t gloves_differ = differing(gloves0, atlas_footprint(mixed, "Gloves"));
        std::printf("%s first: coat %zu of %zu px differ, gloves %zu of %zu\n", coat_first ? "coat" : "gloves", coat_differ,
                    coat0.px.size(), gloves_differ, gloves0.px.size());
        CHECK_EQ(coat_differ, size_t{0});
        CHECK_EQ(gloves_differ, size_t{0});
    }
}

// 2026-12-21 recheck: leggings that cannot be laid out by the slots keep their UV placement when another piece
// takes a slot they do not name. HumanMale leggings 0x625A36A6F3 (set 2, skinFlags chest and legs: their
// 512x1024 texture at x = 384 cannot reach x = 1024) lost all their paint once ArmorLight boots 0x24D1C525693
// took the feet skin (109,818 of 109,860 pixels wrong), and as the first piece still moved the boots. Leggings
// 0x31220DA8E48503, laid out by the slots, collide with the boots and move: the control. Both orders.
CM_TEST(assemble, leggings_off_the_slots_keep_their_texture_beside_boots) {
    constexpr uint64_t kBoots = 0x24D1C525693ull;
    const AtlasFootprint boots0 = atlas_footprint(human_male_kit({{"Boots", kBoots}}, "legs_boots_alone"), "Boots");
    for (const auto& [legs, name] : {std::pair{0x625A36A6F3ull, "legs_uv"}, std::pair{0x31220DA8E48503ull, "legs_slots"}}) {
        const AtlasFootprint legs0 = atlas_footprint(human_male_kit({{"Leggings", legs}}, std::string(name) + "_alone"), "Leggings");
        CHECK(legs0.px.size() > 100000);
        for (bool boots_first : {true, false}) {
            const ModelPreview mixed =
                boots_first ? human_male_kit({{"Boots", kBoots}, {"Leggings", legs}}, std::string("boots_then_") + name)
                            : human_male_kit({{"Leggings", legs}, {"Boots", kBoots}}, std::string(name) + "_then_boots");
            const AtlasFootprint on = atlas_footprint(mixed, "Leggings"), boots = atlas_footprint(mixed, "Boots");
            const size_t legs_differ = differing(legs0, on), boots_differ = differing(boots0, boots);
            std::printf("%s %s: leggings %zu of %zu px differ (%s), boots %zu of %zu (%s)\n", name,
                        boots_first ? "after boots" : "before boots", legs_differ, legs0.px.size(),
                        on.materials.empty() ? "-" : on.materials.begin()->c_str(), boots_differ, boots0.px.size(),
                        boots.materials.empty() ? "-" : boots.materials.begin()->c_str());
            CHECK_EQ(on.materials.size(), size_t{1});
            CHECK_EQ(boots.materials.size(), size_t{1});
            CHECK_EQ(legs_differ, size_t{0});
            CHECK_EQ(boots_differ, size_t{0});
        }
    }
    // The same without any collision: gloves 0x1D283BB144D1C1 on the leggings' own set take a slot they do not name. One
    // page, and before 2026-12-21 every leggings pixel was wrong (the gloves and body were not touched).
    const AtlasFootprint legs0 = atlas_footprint(human_male_kit({{"Leggings", 0x625A36A6F3ull}}, "legs_uv_alone"), "Leggings");
    const AtlasFootprint gloves0 = atlas_footprint(human_male_kit({{"Gloves", 0x1D283BB144D1C1ull}}, "gloves_alone"), "Gloves");
    const ModelPreview same =
        human_male_kit({{"Gloves", 0x1D283BB144D1C1ull}, {"Leggings", 0x625A36A6F3ull}}, "gloves_then_legs_uv");
    const size_t legs_differ = differing(legs0, atlas_footprint(same, "Leggings"));
    std::printf("gloves then legs_uv: leggings %zu of %zu px differ\n", legs_differ, legs0.px.size());
    CHECK_EQ(legs_differ, size_t{0});
    CHECK_EQ(differing(gloves0, atlas_footprint(same, "Gloves")), size_t{0});
    CHECK(std::none_of(same.materials.begin(), same.materials.end(),
                       [](const ModelMaterialCPU& mat) { return mat.materialName == "CharacterAtlas2"; }));
}

// A piece whose slots another piece's hideFlags all take paints nothing, even where the slots cannot place its
// texture (it then must not fall back to its UVs): the Mad Prince's coat (hideFlags 31038) keeps its texels
// with the gloves, boots, leggings and shoulders it hides worn after it.
CM_TEST(assemble, pieces_under_a_coat_paint_nothing_over_it) {
    auto kit = [](bool hidden_too) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = "Male";
        m.pieces.push_back(armor("Coat", "madprinceic", 0xd251b9328102dull));
        if (hidden_too) {
            m.pieces.push_back(armor("Gloves", "villacig", 0x3a46163136ull));
            m.pieces.push_back(armor("Boots", "carnieacib", 0x49184a974823ull));
            m.pieces.push_back(armor("Leggings", "zscholarabil", 0x624419058f40e7aull));
            m.pieces.push_back(armor("Shoulders", "zwizardacis", 0x4d2309241d26faull));
        }
        AssemblyOptions opt;
        opt.face_morphs = false;
        ModelPreview model;
        CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt).ok);
        return atlas_footprint(model, "Coat");
    };
    const AtlasFootprint alone = kit(false), under = kit(true);
    const size_t differ = differing(alone, under);
    std::printf("coat %zu px, %zu differ with the hidden pieces\n", alone.px.size(), differ);
    CHECK(alone.px.size() > 100000);
    CHECK_EQ(differ, size_t{0});
}

// 2026-12-21: a piece the slots cannot place also keeps its UV placement when another piece takes a slot it
// does name. Leggings 0x625A36A6F3 name the chest skin, which nearly every coat takes (772 of 783 HumanMale
// coats): under Angler Vest 0x694226933823 all 109,860 of their pixels were wrong. Leggings 0x31220DA8E48503,
// placed by their slots, are the control. Both orders.
CM_TEST(assemble, leggings_off_the_slots_keep_their_texture_under_a_coat) {
    constexpr uint64_t kCoat = 0x694226933823ull;
    const AtlasFootprint coat0 = atlas_footprint(human_male_kit({{"Coat", kCoat}}, "coat_alone"), "Coat");
    CHECK(coat0.px.size() > 100000);
    for (uint64_t legs : {0x625A36A6F3ull, 0x31220DA8E48503ull}) {
        const std::string name = legs == 0x625A36A6F3ull ? "legs_uv" : "legs_slots";
        const AtlasFootprint legs0 = atlas_footprint(human_male_kit({{"Leggings", legs}}, name + "_alone"), "Leggings");
        CHECK(legs0.px.size() > 100000);
        for (bool coat_first : {true, false}) {
            const ModelPreview mixed =
                coat_first ? human_male_kit({{"Coat", kCoat}, {"Leggings", legs}}, "coat_then_" + name)
                           : human_male_kit({{"Leggings", legs}, {"Coat", kCoat}}, name + "_then_coat");
            const size_t legs_differ = differing(legs0, atlas_footprint(mixed, "Leggings"));
            const size_t coat_differ = differing(coat0, atlas_footprint(mixed, "Coat"));
            std::printf("%s %s: leggings %zu of %zu px differ, coat %zu of %zu\n", name.c_str(),
                        coat_first ? "after the coat" : "before the coat", legs_differ, legs0.px.size(), coat_differ,
                        coat0.px.size());
            CHECK_EQ(legs_differ, size_t{0});
            CHECK_EQ(coat_differ, size_t{0});
        }
    }
}

// The same for gloves 0xE9466549B9ED (hands skin; 512x1024 does not reach it) under coat 0xD2DA15630AB34, whose
// hideFlags (0x820) take their cuff slot: the hands keep the gloves' texture, the cuff slot stays the coat's.
CM_TEST(assemble, gloves_off_the_slots_keep_the_hands_under_a_cuffed_coat) {
    constexpr uint64_t kCoat = 0xD2DA15630AB34ull, kGloves = 0xE9466549B9EDull;
    const std::array<int, 4> kHands{512, 384, 640, 512};  // ArmorHeavy's gloves slot
    const AtlasFootprint hands0 = atlas_footprint(human_male_kit({{"Gloves", kGloves}}, "gloves_uv_alone"), "Gloves", kHands);
    const AtlasFootprint coat0 = atlas_footprint(human_male_kit({{"Coat", kCoat}}, "cuffed_coat_alone"), "Coat");
    CHECK(hands0.px.size() > 1000);
    CHECK(coat0.px.size() > 100000);
    for (bool coat_first : {true, false}) {
        const ModelPreview mixed = coat_first
                                       ? human_male_kit({{"Coat", kCoat}, {"Gloves", kGloves}}, "cuffed_coat_then_gloves_uv")
                                       : human_male_kit({{"Gloves", kGloves}, {"Coat", kCoat}}, "gloves_uv_then_cuffed_coat");
        const size_t hands_differ = differing(hands0, atlas_footprint(mixed, "Gloves", kHands));
        const size_t coat_differ = differing(coat0, atlas_footprint(mixed, "Coat"));
        std::printf("gloves %s: hands %zu of %zu px differ, coat %zu of %zu\n",
                    coat_first ? "after the coat" : "before the coat", hands_differ, hands0.px.size(), coat_differ,
                    coat0.px.size());
        CHECK_EQ(hands_differ, size_t{0});
        CHECK_EQ(coat_differ, size_t{0});
    }
}

// A UV-placed piece leaves the slots other pieces take: gloves 0x3A5889958B18513 (21,490 pixels in the cuff slot)
// with the same coat draw no cuff in either order. The game leaves out that mesh when a worn piece's hideFlags name
// its place (gw2-armor-atlas.md).
CM_TEST(assemble, gloves_off_the_slots_leave_the_cuff_slot_to_the_coat) {
    constexpr uint64_t kCoat = 0xD2DA15630AB34ull, kGloves = 0x3A5889958B18513ull;
    const std::array<int, 4> kCuff{256, 256, 384, 512};  // ArmorHeavy's glove overlap slot, first rect
    const AtlasFootprint alone = atlas_footprint(human_male_kit({{"Gloves", kGloves}}, "cuff_alone"), "Gloves", kCuff);
    const AtlasFootprint after = atlas_footprint(
        human_male_kit({{"Coat", kCoat}, {"Gloves", kGloves}}, "coat_then_cuff"), "Gloves", kCuff);
    const AtlasFootprint before = atlas_footprint(
        human_male_kit({{"Gloves", kGloves}, {"Coat", kCoat}}, "cuff_then_coat"), "Gloves", kCuff);
    std::printf("cuff alone %zu px, under the coat %zu and %zu\n", alone.px.size(), after.px.size(), before.px.size());
    CHECK(alone.px.size() > 10000);
    CHECK(after.px.size() < alone.px.size() / 20);   // what the hands' own mesh has at the slot's edge
    CHECK_EQ(before.px.size(), after.px.size());
}

// VRChat (armor toggles in game): the body under the armor is all there, on BodyAtlas as it is without armor,
// so a helm's face paint does not show on it (gw2-armor-atlas.md, "VRChat"). The armor keeps its own texture.
CM_TEST(assemble, the_vrchat_body_is_whole_and_bare_under_armor) {
    auto kit = [](const std::vector<std::pair<const char*, uint64_t>>& pieces) {
        ch::CharacterManifest m;
        m.race = "Human";
        m.gender = "Male";
        for (const auto& [slot, token] : pieces) m.pieces.push_back(armor(slot, slot, token));
        AssemblyOptions opt;
        opt.face_morphs = false;
        opt.vrchat = true;
        ModelPreview model;
        CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt).ok);
        return model;
    };
    auto body = [](ModelPreview& model) {  // the body's triangles, and its footprint on BodyAtlas
        size_t tris = 0;
        for (const ModelMeshCPU& mesh : model.meshes) {
            if (mesh.meshName != "Body") continue;
            tris += mesh.indices.size() / 3;
            CHECK_EQ(model.materials.at(mesh.materialIndex).materialName, std::string("BodyAtlas"));
        }
        for (ModelMaterialCPU& mat : model.materials)  // atlas_footprint reads CharacterAtlas* only
            if (mat.materialName == "BodyAtlas") mat.materialName = "CharacterAtlas";
        return std::pair{tris, atlas_footprint(model, "Body")};
    };
    constexpr uint64_t kLegs = 0x625A36A6F3ull;
    ModelPreview bare = kit({}), legs = kit({{"Leggings", kLegs}});
    ModelPreview full = kit({{"Boots", 0x24D1C525693ull}, {"Coat", 0x694226933823ull}, {"Leggings", kLegs},
                             {"Helm", 0x1096D12D6D673ull}});
    const AtlasFootprint legs0 = atlas_footprint(legs, "Leggings"), legs1 = atlas_footprint(full, "Leggings");
    const auto [bare_tris, bare_px] = body(bare);
    const auto [full_tris, full_px] = body(full);
    std::printf("body %zu / %zu triangles, %zu of %zu px differ; leggings %zu of %zu\n", bare_tris, full_tris,
                differing(bare_px, full_px), bare_px.px.size(), differing(legs0, legs1), legs0.px.size());
    CHECK(bare_tris > 1000);
    CHECK_EQ(full_tris, bare_tris);
    CHECK_EQ(differing(bare_px, full_px), size_t{0});
    CHECK(legs0.px.size() > 100000);
    CHECK_EQ(differing(legs0, legs1), size_t{0});
}

namespace {

struct WholeBodyKit {
    const char *name, *race, *gender;
    int beard;
    std::vector<std::pair<const char*, uint64_t>> pieces;
    std::map<std::string, std::string> covered;  // every bare mesh name the file must have -> what covers it
    int hair = 0;  // most first styles are a scalp and no strands
};

using MeshKey = std::pair<std::string, std::vector<float>>;

// Every armor mesh: its name with its positions, normals and UVs.
std::vector<MeshKey> armor_meshes(const ModelPreview& model, const std::vector<std::pair<const char*, uint64_t>>& pieces) {
    std::vector<MeshKey> out;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (std::none_of(pieces.begin(), pieces.end(), [&](const auto& p) { return mesh.meshName == p.first; })) continue;
        MeshKey key{mesh.meshName, {}};
        for (const GVertex& v : mesh.vertices) key.second.insert(key.second.end(), {v.px, v.py, v.pz, v.nx, v.ny, v.nz, v.u, v.v});
        out.push_back(std::move(key));
    }
    return out;
}

std::map<std::string, std::vector<uint8_t>> armor_atlases(const ModelPreview& model) {
    std::map<std::string, std::vector<uint8_t>> out;
    for (const ModelMaterialCPU& mat : model.materials)
        if (mat.materialName.rfind("CharacterAtlas", 0) == 0 && mat.diffuseTex >= 0)
            out[mat.materialName] = model.textures.at(static_cast<size_t>(mat.diffuseTex)).rgba;
    return out;
}

} // namespace

// The one-file export is for editing: the body, hair and beard under the armor are all in it, each part a named
// mesh that says what covers it, in the colours of the character without armor. The armor is what the in-game
// look (hide_covered_body) has, and that option leaves the covered meshes out.
CM_TEST(assemble, the_one_file_export_holds_the_whole_body_under_armor) {
    const char* dat = castlemist::test_ripper::real_dat();
    constexpr uint64_t kCoat = 0x694226933823ull, kGloves = 0x1D283BB144D1C1ull, kBoots = 0x24D1C525693ull,
                       kLegs = 0x31220DA8E48503ull;
    const std::vector<WholeBodyKit> kits = {
        {"human", "Human", "Male", 0,  // its helm hides the hair and the beard
         {{"Helm", 0x109439EC08E61ull}, {"Coat", kCoat}, {"Gloves", kGloves}, {"Boots", kBoots}, {"Leggings", kLegs}},
         {{"Body_Chest", "Coat"}, {"Body_Legs", "Leggings"}, {"Body_Hands", "Gloves"}, {"Body_Feet", "Boots"}, {"Face", ""},
          {"Ears", ""}, {"Hair", "Helm"}, {"Beard", "Helm"}, {"Undergarment_Bottom", "Leggings"}}, 1},
        {"charr", "Charr", "Male", -1,
         {{"Coat", 0x1A6722E1E2ull}, {"Gloves", 0x74B0EE2D832ull}, {"Boots", kBoots}, {"Leggings", kLegs}},
         {{"Body_Chest", "Coat"}, {"Body_Legs", "Leggings"}, {"Body_Hands", "Gloves"}, {"Body_Feet", "Boots"}, {"Face", ""},
          {"Ears", ""}, {"Hair", ""}, {"Undergarment_Bottom", "Leggings"}}},
        {"sylvari", "Sylvari", "Female", -1,
         {{"Helm", 0x425089844F38644ull}, {"Coat", kCoat}, {"Gloves", kGloves}, {"Boots", kBoots}, {"Leggings", kLegs}},
         {{"Body_Chest", "Coat"}, {"Body_Legs", "Leggings"}, {"Body_Hands", "Gloves"}, {"Body_Feet", "Boots"}, {"Face", ""},
          {"Ears", "Helm"}, {"Undergarment_Top", "Coat"}, {"Undergarment_Bottom", "Leggings"}}},
        {"mad_prince", "Human", "Male", -1,  // a coat that stands in for the gloves, boots and leggings
         {{"Coat", 0xD251B9328102Dull}, {"Gloves", 0x3A46163136ull}, {"Boots", 0x49184A974823ull},
          {"Leggings", 0x624419058F40E7Aull}},
         {{"Body_Chest", "Coat"}, {"Body_Legs", "Coat"}, {"Body_Hands", "Coat"}, {"Body_Feet", "Coat"}, {"Face", ""},
          {"Ears", ""}, {"Hair", ""}, {"Undergarment_Bottom", "Coat"}}, 1},
    };
    const fs::path dir = fs::temp_directory_path() / "cm_test_assemble_whole_body";
    fs::remove_all(dir);
    fs::create_directories(dir);
    for (const WholeBodyKit& kit : kits) {
        auto build = [&](bool dressed, bool hide, AssemblyReport& rep) {
            ch::CharacterManifest m;
            m.race = kit.race;
            m.gender = kit.gender;
            if (dressed)
                for (const auto& [slot, token] : kit.pieces) m.pieces.push_back(armor(slot, slot, token));
            AssemblyOptions opt;
            opt.face_morphs = false;
            opt.beard = kit.beard;
            opt.hair = kit.hair;
            opt.hide_covered_body = hide;
            ModelPreview model;
            rep = assemble_character_model(m, dat, model, opt);
            CHECK(rep.ok);
            return model;
        };
        AssemblyReport bare_rep, whole_rep, game_rep;
        ModelPreview bare = build(false, false, bare_rep), whole = build(true, false, whole_rep);
        const ModelPreview game = build(true, true, game_rep);

        // The names, and what covers each; the scalp shows in game under any helm.
        std::map<std::string, std::string> covered;
        std::map<std::string, size_t> whole_tris, bare_tris;
        for (const ModelMeshCPU& mesh : whole.meshes) {
            if (!mesh.partNote) continue;
            whole_tris[mesh.meshName] += mesh.indices.size() / 3;
            CHECK(mesh.exportUv1);
            CHECK_EQ(whole.materials.at(mesh.materialIndex).materialName, std::string("BodyAtlas"));
            if (mesh.meshName == "Hair_Scalp") CHECK(mesh.partNote->coveredBy.empty());
            else covered[mesh.meshName] = mesh.partNote->coveredBy;
        }
        for (const ModelMeshCPU& mesh : bare.meshes)
            if (mesh.partNote) bare_tris[mesh.meshName] += mesh.indices.size() / 3;
        for (const std::map<std::string, std::string>* one : {&std::as_const(covered), &kit.covered})   // where they differ
            for (const auto& [part, by] : *one) {
                const auto& other = one == &covered ? kit.covered : covered;
                if (const auto it = other.find(part); it == other.end() || it->second != by)
                    std::printf("%s, %s: %s under '%s'\n", kit.name, one == &covered ? "the file" : "expected", part.c_str(), by.c_str());
            }
        CHECK(covered == kit.covered);
        CHECK(whole_tris == bare_tris);  // all of it, not what is left in view

        // Bare skin under the armor: the colours of the character with nothing on.
        const auto armor_whole = armor_atlases(whole), armor_game = armor_atlases(game);
        for (ModelMaterialCPU& mat : whole.materials)  // atlas_footprint reads CharacterAtlas* only
            if (mat.materialName == "BodyAtlas") mat.materialName = "CharacterAtlas";
        size_t px = 0, differ = 0;
        for (const auto& [name, tris] : bare_tris) {
            const AtlasFootprint a = atlas_footprint(bare, name), b = atlas_footprint(whole, name);
            CHECK(!a.px.empty());
            px += a.px.size();
            differ += differing(a, b);
        }
        std::printf("%s: %zu bare meshes' names, %zu of %zu px differ from the undressed body\n", kit.name, bare_tris.size(),
                    differ, px);
        CHECK(px > 100000);
        CHECK_EQ(differ, size_t{0});

        // The armor is the in-game look's, and the option leaves out exactly what is covered.
        CHECK(!armor_whole.empty());
        CHECK(armor_whole == armor_game);
        CHECK(armor_meshes(whole, kit.pieces) == armor_meshes(game, kit.pieces));
        size_t in_view = 0;
        for (const ModelMeshCPU& mesh : whole.meshes) in_view += !mesh.partNote || mesh.partNote->coveredBy.empty();
        CHECK_EQ(game.meshes.size(), in_view);
        CHECK(std::none_of(game.meshes.begin(), game.meshes.end(), [](const ModelMeshCPU& m) { return m.partNote.has_value(); }));
        CHECK_EQ(part(whole_rep, "body chest")->status, std::string("used"));
        CHECK(part(whole_rep, "body chest")->covered_by == std::vector<std::string>{"Coat"});
        CHECK_EQ(part(game_rep, "body chest")->status, std::string("hidden"));
        CHECK(part(game_rep, "body chest")->covered_by == std::vector<std::string>{"Coat"});

        // The .glb says the same in its node extras.
        CharacterGlb written;
        AssemblyOptions opt;
        const fs::path glb = dir / (std::string(kit.name) + ".glb");
        CHECK(render_character_glb(whole, glb.string(), opt, written));
        std::ofstream(glb, std::ios::binary).write(reinterpret_cast<const char*>(written.bytes.data()),
                                                   static_cast<std::streamsize>(written.bytes.size()));
        const json doc = glb_json(glb);
        std::map<std::string, std::string> in_file;
        for (const json& node : doc["nodes"]) {
            const json extras = node.value("extras", json::object());
            if (!extras.contains("castlemist_part")) continue;
            const std::string name = node["name"].get<std::string>();
            if (name.rfind("Hair_Scalp", 0) == 0) continue;
            in_file[name.substr(0, name.rfind('_'))] = extras.value("castlemist_covered_by", std::string());
            CHECK_EQ(extras["castlemist_uv_tile"].size(), size_t{2});
            CHECK(doc["meshes"][node["mesh"].get<size_t>()]["primitives"][0]["attributes"].contains("TEXCOORD_1"));
        }
        CHECK(in_file == kit.covered);
    }
}

// A character with no armor needs no second atlas: every part is still a named mesh, and only the underwear covers
// any of them (it has skin of its own there).
CM_TEST(assemble, an_undressed_character_is_named_parts_on_one_atlas) {
    ch::CharacterManifest m;
    m.race = "Human";
    m.gender = "Male";
    AssemblyOptions opt;
    opt.face_morphs = false;
    ModelPreview model;
    CHECK(assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt).ok);
    CHECK(!model.meshes.empty());
    size_t covered = 0;
    for (const ModelMeshCPU& mesh : model.meshes) {
        CHECK(mesh.partNote.has_value());
        CHECK(mesh.partNote && mesh.partNote->paintedMaterial.empty());
        CHECK_EQ(model.materials.at(mesh.materialIndex).materialName, std::string("CharacterAtlas"));
        if (!mesh.partNote || mesh.partNote->coveredBy.empty()) continue;
        ++covered;
        CHECK_EQ(mesh.partNote->coveredBy, std::string("underwear"));
        CHECK_EQ(mesh.meshName.rfind("Body_", 0), size_t{0});
    }
    CHECK(covered > 0);
}

// CharacterComposer: one piece changed after another gives what a fresh assembly gives, in less time.
CM_TEST(assemble, the_composer_builds_the_same_character_as_a_fresh_assembly) {
    const char* dat = castlemist::test_ripper::real_dat();
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto comp = load_composite(archive);
    CHECK(comp.has_value());
    std::map<unsigned, std::vector<uint64_t>> kit;   // by composite type, dyeable ones
    for (const auto& fd : comp->race("HumanFemale")->file_data_entries)
        if (fd.mesh_base && fd.texture_base && fd.mask_dye[0] && fd.mask_dye[1]) kit[fd.type].push_back(fd.token);
    CHECK(kit[8].size() > 3 && kit[9].size() > 3 && kit[11].size() > 3 && kit[12].size() > 3);
    const auto dye = [](float hue) {
        ch::ManifestDye d;
        d.slot = 0, d.color_id = 5, d.shift = ch::DyeShift{10, 1.2f, hue, 0.6f, 1};
        return d;
    };
    ch::CharacterManifest m;
    m.race = "Human", m.gender = "Female";
    m.pieces = {armor("Helm", "Helm", kit[11][1]), armor("Coat", "Coat", kit[9][1]), armor("Leggings", "Leggings", kit[12][1]),
                armor("Boots", "Boots", kit[8][1])};
    ch::ManifestPiece sword;
    sword.slot = "WeaponA1", sword.skin_type = "Weapon", sword.file_ids = {2163020};
    m.pieces.push_back(sword);
    AssemblyOptions opt;
    opt.hide_covered_body = opt.keep_covered_body = opt.game_materials = true;
    opt.animations = true;
    opt.clip_prefixes = {"ugmidle"};

    CharacterComposer composer;
    const auto step = [&](const char* what) {
        using clock = std::chrono::steady_clock;
        const auto t0 = clock::now();
        ModelPreview fresh, kept;
        const AssemblyReport a = assemble_character_model(m, dat, fresh, opt);
        const auto t1 = clock::now();
        const AssemblyReport b = composer.compose(m, dat, kept, opt);
        const auto t2 = clock::now();
        const auto ms = [](auto d) { return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()); };
        std::printf("    %s: fresh %d ms, composer %d ms\n", what, ms(t1 - t0), ms(t2 - t1));
        CHECK(a.ok && b.ok);
        CHECK_EQ(a.parts.size(), b.parts.size());
        for (size_t i = 0; i < std::min(a.parts.size(), b.parts.size()); ++i) {
            CHECK_EQ(a.parts[i].name, b.parts[i].name);
            CHECK_EQ(a.parts[i].status, b.parts[i].status);
            CHECK_EQ(a.parts[i].mesh, b.parts[i].mesh);
        }
        CHECK(a.warnings == b.warnings);
        CHECK_EQ(fresh.joints.size(), kept.joints.size());
        CHECK_EQ(fresh.animClips.size(), kept.animClips.size());
        CHECK_EQ(fresh.meshes.size(), kept.meshes.size());
        for (size_t i = 0; i < std::min(fresh.meshes.size(), kept.meshes.size()); ++i) {
            const auto &x = fresh.meshes[i], &y = kept.meshes[i];
            CHECK_EQ(x.meshName, y.meshName);
            CHECK(x.indices == y.indices);
            CHECK_EQ(x.vertices.size(), y.vertices.size());
            CHECK(std::equal(x.vertices.begin(), x.vertices.end(), y.vertices.begin(), y.vertices.end(), [](const GVertex& p, const GVertex& q) {
                return p.px == q.px && p.py == q.py && p.pz == q.pz && p.u == q.u && p.v == q.v;
            }));
        }
        CHECK_EQ(fresh.textures.size(), kept.textures.size());
        for (size_t i = 0; i < std::min(fresh.textures.size(), kept.textures.size()); ++i) CHECK(fresh.textures[i].rgba == kept.textures[i].rgba);
    };
    step("first");
    m.pieces[1] = armor("Coat", "Coat", kit[9][3]);
    step("another coat");
    m.pieces[1].dyes = {dye(120)};
    step("a dye");
    m.pieces.erase(m.pieces.begin());
    step("no helm");
    m.pieces.pop_back();
    step("no sword");
    opt.weapons = WeaponPlacement::Hands;
    m.pieces.push_back(sword);
    m.pieces[0] = armor("Coat", "Coat", kit[9][1]);
    step("the first coat, a sword in hand");
    composer.clear();
    step("after clear");
}

// Bracelets, bangles and wraps say nothing about the hands (hideFlags 0): the body's hands stay in view with them, in
// the picture and in every file, and get no UV tile to be hidden by. The same skin can differ by body: tribal bangles
// have fingers of their own on a human and none on a charr. docs/research/gw2-engine-body-and-gear.md recipe 1.
CM_TEST(assemble, a_piece_that_hides_no_skin_leaves_the_body_in_view) {
    real_cmap();
    const char* dat = castlemist::test_ripper::real_dat();
    struct Sample {
        uint32_t skin;
        const char *slot, *race, *gender, *part, *mesh;
        bool in_view;
        std::array<int, 2> tile;   // of a covered one
    };
    const Sample samples[] = {
        {9139, "Gloves", "Human", "Female", "body hands", "Body_Hands", true, {3, 0}},
        {13103, "Gloves", "Human", "Female", "body hands", "Body_Hands", true, {3, 0}},
        {10454, "Gloves", "Charr", "Male", "body hands", "Body_Hands", true, {3, 0}},
        {6487, "Gloves", "Charr", "Male", "body hands", "Body_Hands", true, {3, 0}},
        {1669, "Gloves", "Human", "Female", "body hands", "Body_Hands", false, {3, 0}},
        {1669, "Gloves", "Charr", "Male", "body hands", "Body_Hands", true, {3, 0}},
        {13618, "Boots", "Human", "Female", "body feet", "Body_Feet", true, {0, 1}},
        {10300, "Boots", "Human", "Female", "body feet", "Body_Feet", true, {0, 1}},
        {14141, "Coat", "Human", "Male", "body chest", "Body_Chest", true, {1, 0}},
    };
    for (const Sample& s : samples) {
        std::printf("  %u %s on %s%s\n", s.skin, s.slot, s.race, s.gender);
        ch::CharacterManifest m;
        m.race = s.race, m.gender = s.gender;
        const uint64_t token = castlemist::cmap::skin_token(s.skin);
        CHECK(token != 0);
        m.pieces.push_back(armor(s.slot, "piece", token));
        for (const int mode : {0, 1, 2, 3}) {   // the picture, the file as in game, the file with the whole body, VRChat
            AssemblyOptions opt;
            opt.face_morphs = false;
            opt.hide_covered_body = mode < 2;
            opt.keep_covered_body = mode == 0;
            opt.vrchat = mode == 3;
            ModelPreview model;
            const AssemblyReport r = assemble_character_model(m, dat, model, opt);
            CHECK(r.ok);
            const AssemblyPart* bare = part(r, s.part);
            const AssemblyPart* piece = part(r, s.slot);
            CHECK(bare != nullptr && piece != nullptr);
            if (!bare || !piece) continue;
            CHECK_EQ(bare->status, std::string(s.in_view || mode > 1 ? "used" : "hidden"));
            CHECK(bare->covered_by == (s.in_view ? std::vector<std::string>{} : std::vector<std::string>{s.slot}));
            CHECK_EQ(std::count(piece->hides.begin(), piece->hides.end(), s.part), s.in_view ? 0 : 1);
            size_t meshes = 0;
            for (const ModelMeshCPU& mesh : model.meshes) {
                if (mode == 2 && mesh.meshName == s.mesh) {
                    ++meshes;
                    CHECK(mesh.partNote.has_value());
                    CHECK(mesh.partNote->uvTile == (s.in_view ? std::array<int, 2>{0, 0} : s.tile));
                }
                if (mode == 0 && mesh.partNote && mesh.partNote->part == s.part) {
                    ++meshes;
                    CHECK(mesh.uvDiscarded && !s.in_view);
                }
            }
            if (mode == 2) CHECK(meshes > 0);
            if (mode == 0) CHECK_EQ(meshes > 0, !s.in_view);
        }
    }
}

// Bark and leaves of Sylvari armor have the wearer's skin colour on their first channel, and it is no dye:
// CompositeFileData::flags 2 (docs/research/gw2-engine-body-and-gear.md section 1).
CM_TEST(assemble, the_skin_channel_of_a_piece_takes_the_skin_colour) {
    real_cmap();
    const char* dat = castlemist::test_ripper::real_dat();
    Gw2Dat archive;
    load_dat_file(archive, dat);
    const auto comp = load_composite(archive);
    CHECK(comp.has_value());
    const ch::DyeShift green{0, 1, 90, 0.8f, 1}, blue{0, 1, 220, 0.8f, 1}, red{20, 1.2f, 0, 1.2f, 1};
    for (const uint32_t skin : {320u, 326u, 686u}) {
        const uint64_t token = castlemist::cmap::skin_token(skin);
        const auto* race = comp->race("SylvariFemale");
        const auto it = race->file_data.find(token);
        CHECK(it != race->file_data.end());
        if (it == race->file_data.end()) continue;
        const auto& fd = it->second;
        CHECK((fd.flags & castlemist::composite::kSkinColorChannel) != 0);
        CHECK(fd.mask_dye[0] != 0 && !fd.offers_dye(0));
        const char* slot = fd.type == 14 ? "Shoulders" : fd.type == 9 ? "Coat" : fd.type == 12 ? "Leggings" : fd.type == 8 ? "Boots" : fd.type == 10 ? "Gloves" : "Helm";
        const auto worn = [&](const ch::DyeShift& body, const std::optional<ch::DyeShift>& first) {
            ch::CharacterManifest m;
            m.race = "Sylvari", m.gender = "Female";
            m.pieces.push_back(armor(slot, "piece", token));
            if (first) {
                ch::ManifestDye d;
                d.slot = 0, d.shift = first;
                m.pieces.back().dyes.push_back(d);
            }
            AssemblyOptions opt;
            opt.face_morphs = false;
            opt.hide_covered_body = true;
            opt.skin_tint = body;
            ModelPreview model;
            CHECK(assemble_character_model(m, dat, model, opt).ok);
            return atlas_footprint(model, slot);
        };
        const AtlasFootprint a = worn(green, std::nullopt), b = worn(blue, std::nullopt), dyed = worn(green, red);
        std::printf("  %u on %s: %zu of %zu px follow the skin\n", skin, slot, differing(a, b), a.px.size());
        CHECK(differing(a, b) > 500);
        CHECK_EQ(differing(a, dyed), size_t{0});   // a dye there does nothing
        // The preview of the piece alone has the colour of a new Sylvari, and no button for the channel.
        const auto model = load_model_by_fileid(archive, fd.mesh_base, false);
        const auto tex = build_armor_preview(archive, get_by_base_id(archive, fd.mesh_base) - 1, *model, default_preview_dyes());
        CHECK(tex.has_value() && !tex->channels[0]);
    }
}
