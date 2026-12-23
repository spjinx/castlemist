/// @file
/// @brief The face-detail sliders (ripper/face_morphs.h): the preview's vertices under a set of
///        slider values are the ones a .glb exported with those values shows. Data-free on a
///        small face rig, and on real faces of the playable races (skips without GW2_TEST_DAT).

#include "test_framework.h"

#include "ripper_real_data.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace ch = castlemist::character;
using nlohmann::json;

namespace {

using Values = std::map<std::string, float>;
using Points = std::vector<std::vector<float>>;   // per mesh, 3 floats per vertex, model space

/// What a glTF viewer draws of the written file: POSITION plus each target times its weight,
/// the meshes in node order, the writer's mirrored x turned back.
Points shown_by_viewer(const std::vector<uint8_t>& glb) {
    uint32_t len = 0;
    CHECK(glb.size() > 28);
    std::memcpy(&len, glb.data() + 12, 4);
    const json j = json::parse(glb.begin() + 20, glb.begin() + 20 + len);
    const uint8_t* bin = glb.data() + 20 + len + 8;
    const auto floats = [&](size_t acc) {
        const json& a = j["accessors"][acc];
        CHECK_EQ(a["type"].get<std::string>(), std::string("VEC3"));
        const json& v = j["bufferViews"][a["bufferView"].get<size_t>()];
        std::vector<float> out(a["count"].get<size_t>() * 3);
        std::memcpy(out.data(), bin + v.value("byteOffset", size_t{0}) + a.value("byteOffset", size_t{0}), out.size() * 4);
        return out;
    };
    Points all;
    for (const json& node : j["nodes"]) {
        if (!node.contains("mesh")) continue;
        const json& mesh = j["meshes"][node["mesh"].get<size_t>()];
        const json& prim = mesh["primitives"][0];
        std::vector<float> p = floats(prim["attributes"]["POSITION"].get<size_t>());
        if (prim.contains("targets"))
            for (size_t t = 0; t < prim["targets"].size(); ++t) {
                const float w = mesh["weights"][t].get<float>();
                if (w == 0.0f) continue;
                const std::vector<float> d = floats(prim["targets"][t]["POSITION"].get<size_t>());
                for (size_t i = 0; i < p.size(); ++i) p[i] += w * d[i];
            }
        for (size_t i = 0; i < p.size(); i += 3) p[i] = -p[i];
        all.push_back(std::move(p));
    }
    return all;
}

/// What the preview draws of `model` with the sliders at `values`, less the body under armor.
Points shown_by_preview(const ModelPreview& model, const Values& values) {
    Points all;
    for (const ModelMeshCPU& m : model.meshes) {
        if (m.uvDiscarded) continue;
        const std::vector<float> weights = face_morph_weights(m, values);
        std::vector<float> p;
        for (const GVertex& v : shaped_vertices(m, &weights)) p.insert(p.end(), {v.px, v.py, v.pz});
        all.push_back(std::move(p));
    }
    return all;
}

/// The largest distance between two of the same points; infinity when they do not pair up.
double apart(const Points& a, const Points& b) {
    if (a.size() != b.size()) {
        std::printf("%zu meshes against %zu\n", a.size(), b.size());
        return INFINITY;
    }
    double worst = 0;
    for (size_t m = 0; m < a.size(); ++m) {
        if (a[m].size() != b[m].size()) return INFINITY;
        for (size_t i = 0; i + 2 < a[m].size(); i += 3)
            worst = std::max(worst, std::sqrt(std::pow(double(a[m][i]) - b[m][i], 2) + std::pow(double(a[m][i + 1]) - b[m][i + 1], 2) +
                                              std::pow(double(a[m][i + 2]) - b[m][i + 2], 2)));
    }
    return worst;
}

std::vector<uint8_t> glb_of(const ModelPreview& model) {
    CharacterGlb g;
    std::string err;
    const bool ok = render_character_glb(model, "face.glb", AssemblyOptions{}, g, &err);
    if (!ok) ::castlemist::test::fail(__FILE__, __LINE__, err);
    return std::move(g.bytes);
}

/// The model an export with `values` writes: the character's shape keys made again as build() makes them.
ModelPreview exported_with(ModelPreview model, const Values& values) {
    for (ModelMeshCPU& m : model.meshes) m.morphs.clear();
    add_face_morphs(model, values);
    return model;
}

ModelJoint joint(const char* name, int parent, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.pos[0] = x, j.pos[1] = y, j.pos[2] = z;
    return j;
}

/// A head and a jaw: one triangle on each, and a third mesh on neither.
ModelPreview small_face() {
    ModelPreview m;
    m.joints = {joint("root", -1, 0, 0, 0), joint("bone:Head", 0, 0, 0, -60), joint("bone:Jaw", 1, 0, -2, -58)};
    m.materials.emplace_back();   // the writer drops a mesh without a material
    for (const uint32_t bone : {1u, 2u, 0u}) {
        ModelMeshCPU mesh;
        mesh.hasSkin = true;
        for (const auto& [x, z] : {std::pair{-2.0f, -61.0f}, {2.0f, -61.0f}, {0.5f, -57.0f}}) {
            GVertex v{};
            v.px = x, v.py = -3, v.pz = z, v.ny = -1;
            v.bidx[0] = bone;
            v.bwt[0] = 1;
            mesh.vertices.push_back(v);
        }
        mesh.indices = {0, 1, 2};
        m.meshes.push_back(mesh);
    }
    return m;
}

size_t index_of(const char* slider) {
    const auto& n = face_slider_names();
    return static_cast<size_t>(std::find(n.begin(), n.end(), slider) - n.begin());
}

} // namespace

CM_TEST(face_sliders, the_preview_shows_what_the_file_carries) {
    ModelPreview preview = small_face();
    CHECK_EQ(add_face_morphs(preview), size_t{2});
    const Points rest = shown_by_preview(preview, {});
    CHECK(apart(rest, shown_by_viewer(glb_of(exported_with(preview, {})))) < 1e-5);
    for (const Values& v : {Values{{"Jaw Width", 1.0f}}, Values{{"Jaw Width", 0.0f}}, Values{{"Jaw Width", 0.7f}, {"Head Size", 0.2f}},
                            Values{{"Head Width", 9.0f}, {"no such slider", 1.0f}}}) {
        const Points drawn = shown_by_preview(preview, v);
        CHECK(apart(drawn, rest) > 0.01);
        const ModelPreview exported = exported_with(preview, v);
        CHECK(apart(drawn, shown_by_viewer(glb_of(exported))) < 1e-5);
        // The export's own default weights are the preview's.
        for (size_t i = 0; i < preview.meshes.size(); ++i) {
            const std::vector<float> w = face_morph_weights(preview.meshes[i], v);
            CHECK_EQ(w.size(), exported.meshes[i].morphs.size());
            for (size_t k = 0; k < w.size(); ++k) CHECK_EQ(w[k], exported.meshes[i].morphs[k].weight);
        }
    }
}

// A body type that makes the head bigger: every slider does as much more, moves by inches too.
CM_TEST(face_sliders, a_slider_grows_with_the_head) {
    ModelPreview plain = small_face();
    plain.joints[2].name = "bone:Nose";
    for (ModelJoint& j : plain.joints) {
        for (int k = 0; k < 16; ++k) j.invWorld[k] = k % 5 == 0 ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) j.invWorld[12 + k] = -j.pos[k];
    }
    ModelPreview big = plain;
    castlemist::composite::BoneScalePreset p;
    p.groups.emplace_back();
    p.groups[0].weight = 1;
    castlemist::composite::BoneScaleSub s{};
    s.bone = castlemist::model::tokenizeBoneName("bone:Head");
    s.min = 0, s.max = 1;
    s.values[3] = s.values[4] = s.values[5] = 0.5f;
    p.groups[0].subs.push_back(s);
    CHECK_EQ(apply_physique(big, p), size_t{1});
    CHECK_NEAR(big.headSize, 1.5f, 1e-5f);
    add_face_morphs(plain);
    add_face_morphs(big);
    double moved = 0;
    for (size_t m = 0; m < plain.meshes.size(); ++m) {
        CHECK_EQ(plain.meshes[m].morphs.size(), big.meshes[m].morphs.size());
        for (size_t k = 0; k < plain.meshes[m].morphs.size(); ++k)
            for (size_t i = 0; i < plain.meshes[m].morphs[k].delta.size(); ++i) {
                CHECK_NEAR(big.meshes[m].morphs[k].delta[i], 1.5f * plain.meshes[m].morphs[k].delta[i], 2e-4f);
                moved = std::max(moved, double(std::fabs(plain.meshes[m].morphs[k].delta[i])));
            }
    }
    CHECK(moved > 0.1);
}

CM_TEST(face_sliders, other_shape_keys_keep_their_weight) {
    ModelPreview m = small_face();
    add_face_morphs(m, {{"Jaw Width", 1.0f}});
    ModelMeshCPU& jaw = m.meshes[1];
    jaw.morphs.push_back({"Blink", std::vector<float>(9, 1.0f), 0.25f});
    jaw.morphs.push_back({"Jaw Width", std::vector<float>(9, 1.0f), 0.5f});   // no sign: not a slider's key
    jaw.morphs.push_back({"short", std::vector<float>(3, 9.0f), 1.0f});       // the writer drops it, so does the view
    const std::vector<float> w = face_morph_weights(jaw, {});
    CHECK_EQ(w[w.size() - 3], 0.25f);
    CHECK_EQ(w[w.size() - 2], 0.5f);
    CHECK_EQ(w[0], 0.0f);
    const auto v = shaped_vertices(jaw, &w);
    CHECK_NEAR(v[0].pz, jaw.vertices[0].pz + 0.75f, 1e-5f);
    CHECK_EQ(v[0].ny, jaw.vertices[0].ny);
}

CM_TEST(face_sliders, a_slider_with_nothing_to_move_is_known) {
    ModelPreview m = small_face();
    CHECK_EQ(face_slider_reach(m)[index_of("Jaw Width")], 0.0f);   // no keys yet
    add_face_morphs(m);
    std::vector<float> reach = face_slider_reach(m);
    CHECK_EQ(reach.size(), face_slider_names().size());
    CHECK(reach[index_of("Jaw Width")] > 0.1f);
    CHECK(reach[index_of("Head Size")] > 0.1f);
    CHECK_EQ(reach[index_of("Nose Height")], 0.0f);   // no nose bone
    m.meshes[1].uvDiscarded = true;                   // the jaw is under armor: not drawn
    CHECK_EQ(face_slider_reach(m)[index_of("Jaw Width")], 0.0f);
    m.meshes[1].uvDiscarded = false;
    m.meshes[1].indices.clear();
    CHECK_EQ(face_slider_reach(m)[index_of("Jaw Width")], 0.0f);
}

namespace {

ModelPreview real_face(const char* race, const char* gender, const Values& values, bool preview, int face = 0) {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = gender;
    AssemblyOptions opt;
    opt.face = face;
    opt.weapons = WeaponPlacement::None;
    opt.face_sliders = values;
    opt.keep_covered_body = opt.game_materials = preview;   // as RipperTool::preview_options
    ModelPreview model;
    const AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt);
    CHECK(rep.ok);
    return model;
}

/// The files compared here need no pictures.
/// What is hidden by its UV tile (the body under the underwear) shows in neither.
ModelPreview without_textures(ModelPreview m) {
    std::erase_if(m.meshes, [](const ModelMeshCPU& mesh) {
        return mesh.uvDiscarded || (mesh.partNote && !mesh.partNote->coveredBy.empty());
    });
    m.textures.clear();
    for (ModelMaterialCPU& mat : m.materials) {   // the materials themselves stay: the writer drops a mesh without one
        ModelMaterialCPU plain;
        plain.index = mat.index;
        mat = plain;
    }
    m.gameMaterials.clear();
    return m;
}

} // namespace

CM_TEST(face_sliders, every_slider_shows_in_the_preview_as_in_the_export) {
    castlemist::test_ripper::real_dat();
    const auto& names = face_slider_names();
    for (const auto& [race, gender] : {std::pair{"Human", "Male"}, {"Asura", "Female"}, {"Charr", "Male"}, {"Sylvari", "Female"}}) {
        // Composed once with the sliders in the middle, as the Ripper's preview is.
        const ModelPreview preview = without_textures(real_face(race, gender, {}, true));
        const Points rest = shown_by_preview(preview, {});
        const std::vector<float> reach = face_slider_reach(preview);
        size_t working = 0, verts = 0;
        for (const ModelMeshCPU& m : preview.meshes) verts += m.vertices.size();
        double slowest = 0;
        for (size_t i = 0; i < names.size(); ++i)
            for (const float value : {0.0f, 1.0f}) {
                const Values v{{names[i], value}};
                const auto t0 = std::chrono::steady_clock::now();
                const Points drawn = shown_by_preview(preview, v);
                slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                const double moved = apart(drawn, rest);
                const double off = apart(drawn, shown_by_viewer(glb_of(exported_with(preview, v))));
                if (value == 1.0f) std::printf("%s %s, %s at 100%%: moves %.4f, off the export by %.6f\n", race, gender, names[i].c_str(), moved, off);
                CHECK(off < 1e-3);
                CHECK_EQ(moved > 0.0, reach[i] > 0.0f);
                working += value == 1.0f && moved > 0.0;
            }
        std::printf("%s %s: %zu of %zu sliders move it; %zu vertices, slowest mix %.2f ms\n", race, gender, working, names.size(), verts, slowest);
        CHECK(working >= 15);

        // End to end: the export assembled on its own with every slider moved.
        Values all;
        for (size_t i = 0; i < names.size(); ++i) all[names[i]] = i % 2 ? 0.15f : 0.9f;
        const double off = apart(shown_by_preview(preview, all), shown_by_viewer(glb_of(without_textures(real_face(race, gender, all, false)))));
        std::printf("%s %s, all sliders, exported on its own: off by %.6f\n", race, gender, off);
        CHECK(off < 1e-3);
    }
}

CM_TEST(face_sliders, what_each_race_and_face_lets_a_slider_move) {
    castlemist::test_ripper::real_dat();
    const auto& names = face_slider_names();
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        for (const char* gender : {"Male", "Female"})
            for (const int face : {0, 5}) {
                const std::vector<float> reach = face_slider_reach(real_face(race, gender, {}, true, face));
                std::printf("%s %s face %d:", race, gender, face + 1);
                float least = INFINITY;
                for (size_t i = 0; i < reach.size(); ++i) {
                    if (reach[i] < 0.02f) std::printf(" [%s %.4f]", names[i].c_str(), reach[i]);
                    if (reach[i] > 0) least = std::min(least, reach[i]);
                }
                std::printf(" least that moves: %.4f\n", least);
                CHECK(reach[index_of("Head Size")] > 0.1f);
                // Charr faces have no cheek, chin or mouth-corner bones of these names.
                CHECK_EQ(reach[index_of("Cheeks")] > 0.0f, std::string(race) != "Charr");
                // Every body: the men without an eye parent bone too.
                CHECK(reach[index_of("Eye Width")] > 0.02f && reach[index_of("Eye Width")] < 0.5f);
                CHECK(reach[index_of("Eye Size")] > 0.02f && reach[index_of("Eye Size")] < 0.5f);
            }
}
