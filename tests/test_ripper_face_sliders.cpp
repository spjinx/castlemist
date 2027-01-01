/// @file
/// @brief The game's face sliders (ripper/face_morphs.h): the preview's vertices under a set of
///        slider values are the ones a .glb exported with those values shows. Data-free on a
///        small face rig, and on real faces of the playable races (skips without GW2_TEST_DAT).

#include "test_framework.h"

#include "ripper_real_data.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/clip_rebase.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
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
Points shown_by_preview(const ModelPreview& model, const FaceRig& rig, const Values& values) {
    Points all;
    for (const ModelMeshCPU& m : model.meshes) {
        if (m.uvDiscarded) continue;
        const std::vector<float> weights = face_morph_weights(m, rig, values);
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

/// The model an export with `values` writes: the slider keys' default weights are the preview's.
ModelPreview exported_with(ModelPreview model, const FaceRig& rig, const Values& values) {
    for (ModelMeshCPU& m : model.meshes) {
        const std::vector<float> w = face_morph_weights(m, rig, values);
        for (size_t k = 0; k < w.size(); ++k) m.morphs[k].weight = w[k];
    }
    return model;
}

ModelJoint joint(const char* name, int parent, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.pos[0] = x, j.pos[1] = y, j.pos[2] = z;
    j.invWorld[12] = -x, j.invWorld[13] = -y, j.invWorld[14] = -z;
    return j;
}

castlemist::face::Slider slider(const char* name, float low, float high, const char* region, const char* negative, const char* positive = "") {
    using castlemist::face::name_token;
    castlemist::face::Slider s;
    s.name = s.label = name, s.low = low, s.high = high;
    s.region = name_token(region), s.negative = name_token(negative), s.positive = name_token(positive);
    return s;
}

/// Four sliders: two bone regions, a shape that goes both ways, and a pair of shapes.
FaceRig small_rig() {
    FaceRig rig;
    rig.set.sliders = {slider("Jaw Width", -1, 1, "jaw", ""), slider("Head Size", -1, 1, "head size", ""),
                       slider("Brow", -0.5f, 1, "", "brow"), slider("Lip", -1, 0.5f, "", "lipthin", "lipfull")};
    const auto region = [&](const char* name, const char* bone, float min, float max, std::array<float, 3> scale, std::array<float, 3> place) {
        castlemist::composite::BoneScaleSub s{};
        s.bone = castlemist::model::tokenizeBoneName(bone), s.min = min, s.max = max;
        for (size_t k = 0; k < 3; ++k) s.values[3 + k] = scale[k], s.values[6 + k] = place[k];
        castlemist::composite::BoneScaleGroup g;
        g.token = castlemist::face::name_token(name);
        g.subs.push_back(s);
        rig.regions.push_back(g);
    };
    region("jaw", "bone:Jaw", -0.35f, 1, {0.5f, 0, 0}, {0, 0.25f, 0});
    region("head size", "bone:Head", -1, 1, {0.1f, 0.1f, 0.1f}, {0, 0, 0});
    return rig;
}

MorphTargetCPU shape(const char* name, float each) {
    MorphTargetCPU t{name, std::vector<float>(9, each), 0};
    t.token = castlemist::face::name_token(name);
    return t;
}

/// A head and a jaw: one triangle on each, and a third mesh on neither. The head has the file's shapes.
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
    m.meshes[0].morphs = {shape("brow", 0.4f), shape("lipthin", 0.2f), shape("lipfull", 0.6f)};
    return m;
}

const MorphTargetCPU* key(const ModelMeshCPU& mesh, const char* name) {
    for (const MorphTargetCPU& t : mesh.morphs)
        if (t.name == name) return &t;
    return nullptr;
}

JointMatrix times(const JointMatrix& a, const JointMatrix& b) {
    JointMatrix r{};
    for (size_t i = 0; i < 16; ++i)
        for (size_t k = 0; k < 4; ++k) r[i] += a[i / 4 * 4 + k] * b[k * 4 + i % 4];
    return r;
}

/// A bind matrix's inverse, by elimination.
JointMatrix inverted(JointMatrix a) {
    JointMatrix out{};
    for (size_t k = 0; k < 4; ++k) out[k * 5] = 1;
    for (size_t c = 0; c < 4; ++c) {
        size_t pivot = c;
        for (size_t r = c + 1; r < 4; ++r)
            if (std::fabs(a[r * 4 + c]) > std::fabs(a[pivot * 4 + c])) pivot = r;
        for (size_t k = 0; k < 4; ++k) std::swap(a[c * 4 + k], a[pivot * 4 + k]), std::swap(out[c * 4 + k], out[pivot * 4 + k]);
        const double d = a[c * 4 + c];
        for (size_t k = 0; k < 4; ++k) a[c * 4 + k] /= d, out[c * 4 + k] /= d;
        for (size_t r = 0; r < 4; ++r) {
            const double f = r == c ? 0.0 : a[r * 4 + c];
            for (size_t k = 0; k < 4; ++k) a[r * 4 + k] -= f * a[c * 4 + k], out[r * 4 + k] -= f * out[c * 4 + k];
        }
    }
    return out;
}

} // namespace

CM_TEST(face_sliders, the_preview_shows_what_the_file_carries) {
    const FaceRig rig = small_rig();
    ModelPreview preview = small_face();
    CHECK_EQ(add_face_morphs(preview, rig), size_t{2});
    const Points rest = shown_by_preview(preview, rig, {});
    for (const Values& v : {Values{{"Jaw Width", 1.0f}}, Values{{"Jaw Width", 0.0f}}, Values{{"Jaw Width", 0.7f}, {"Brow", 0.2f}},
                            Values{{"Lip", 9.0f}, {"no such slider", 1.0f}}}) {
        const Points drawn = shown_by_preview(preview, rig, v);
        CHECK(apart(drawn, rest) > 0.01);
        ModelPreview exported = small_face();
        add_face_morphs(exported, rig, v);
        CHECK(apart(drawn, shown_by_viewer(glb_of(exported))) < 1e-5);
        for (size_t i = 0; i < preview.meshes.size(); ++i) {
            const std::vector<float> w = face_morph_weights(preview.meshes[i], rig, v);
            CHECK_EQ(w.size(), exported.meshes[i].morphs.size());
            for (size_t k = 0; k < w.size(); ++k) CHECK_EQ(w[k], exported.meshes[i].morphs[k].weight);
        }
    }
}

CM_TEST(face_sliders, a_shape_goes_as_far_as_the_game_each_way) {
    const FaceRig rig = small_rig();
    ModelPreview m = small_face();
    add_face_morphs(m, rig, {{"Brow", 0.0f}, {"Lip", 1.0f}});
    const ModelMeshCPU& head = m.meshes[0];
    for (const MorphTargetCPU& t : head.morphs) CHECK_EQ(t.token, uint64_t{0});   // the file's own became keys
    const MorphTargetCPU *up = key(head, "Brow+"), *down = key(head, "Brow-"), *full = key(head, "Lip+"), *thin = key(head, "Lip-");
    CHECK(up && down && full && thin);
    if (!up || !down || !full || !thin) return;
    CHECK_NEAR(up->delta[0], 0.4f, 1e-6f);
    CHECK_NEAR(down->delta[0], -0.2f, 1e-6f);   // half of it, the other way
    CHECK_NEAR(full->delta[0], 0.3f, 1e-6f);    // the second shape of the pair, at 0.5
    CHECK_NEAR(thin->delta[0], 0.2f, 1e-6f);    // the first, never turned round
    CHECK_EQ(up->weight, 0.0f);
    CHECK_NEAR(down->weight, 1.0f, 1e-6f);
    CHECK_NEAR(full->weight, 1.0f, 1e-6f);
    CHECK_EQ(thin->weight, 0.0f);
    // The middle of an uneven range is not the bare model: the game leaves it there too.
    ModelPreview mid = small_face(), made = small_face();
    add_face_morphs(mid, rig);
    CHECK_NEAR(key(mid.meshes[0], "Brow+")->weight, 0.25f, 1e-6f);
    CHECK_NEAR(key(mid.meshes[0], "Lip-")->weight, 0.25f, 1e-6f);
    add_face_morphs(made, rig, {}, true);   // an NPC's face: as it is made
    for (const ModelMeshCPU& mesh : made.meshes)
        for (const MorphTargetCPU& t : mesh.morphs) CHECK_EQ(t.weight, 0.0f);
    // The same for a view that has the shapes itself.
    const auto w = face_shape_weights(rig, {{"Brow", 0.0f}, {"Lip", 1.0f}});
    CHECK_EQ(w.size(), size_t{2});
    if (w.size() != 2) return;
    CHECK(w[0].first == castlemist::face::name_token("brow") && std::fabs(w[0].second + 0.5f) < 1e-6f);
    CHECK(w[1].first == castlemist::face::name_token("lipfull") && std::fabs(w[1].second - 0.5f) < 1e-6f);
}

CM_TEST(face_sliders, a_bone_region_sizes_and_places_bones_as_the_game) {
    const FaceRig rig = small_rig();
    ModelPreview m = small_face();
    std::vector<JointMatrix> world;
    for (const ModelJoint& j : m.joints) {
        JointMatrix w{};
        for (size_t k = 0; k < 4; ++k) w[k * 5] = 1;
        for (size_t k = 0; k < 3; ++k) w[12 + k] = j.pos[k];
        world.push_back(w);
    }
    // The jaw's place on the head is (0, -2, 2): a factor on it, not a step.
    const auto high = face_worlds(m.joints, world, rig, {{"Jaw Width", 1.0f}});
    CHECK_NEAR(high[2][0], 1.5, 1e-6);
    CHECK_NEAR(high[2][13], -2.5, 1e-6);
    CHECK_NEAR(high[2][14], -58, 1e-6);
    CHECK(high[1] == world[1]);
    const auto low = face_worlds(m.joints, world, rig, {{"Jaw Width", 0.0f}});   // the low side's own strength
    CHECK_NEAR(low[2][0], 1 - 0.35 * 0.5, 1e-6);
    CHECK_NEAR(low[2][13], -2 * (1 - 0.35 * 0.25), 1e-6);
    // A bigger head carries the jaw with it.
    const auto both = face_worlds(m.joints, world, rig, {{"Jaw Width", 1.0f}, {"Head Size", 1.0f}});
    CHECK_NEAR(both[1][0], 1.1, 1e-6);
    CHECK_NEAR(both[2][0], 1.5 * 1.1, 1e-6);
    CHECK_NEAR(both[2][13], -2.5 * 1.1, 1e-6);
    CHECK_NEAR(both[2][14], -60 + 2 * 1.1, 1e-6);
    // The key is that, baked: the jaw's vertices at the high end.
    add_face_morphs(m, rig);
    const MorphTargetCPU* k = key(m.meshes[1], "Jaw Width+");
    CHECK(k != nullptr);
    if (k) {   // a vertex at (-2, -3, -61), a unit before the jaw's own (0, -2, -58)
        CHECK_NEAR(k->delta[0], -1.0f, 1e-5f);
        CHECK_NEAR(k->delta[1], -0.5f, 1e-5f);
        CHECK_NEAR(k->delta[2], 0.0f, 1e-5f);
    }
    CHECK(!key(m.meshes[0], "Jaw Width+") && key(m.meshes[0], "Head Size-"));
    // The same in the shape a view poses (physique.h), with the place's factors apart.
    const std::vector<JointShape> shape = body_shape(m, nullptr, &rig, {{"Jaw Width", 1.0f}});
    CHECK_EQ(shape.size(), m.joints.size());
    if (shape.size() == 3) {
        CHECK_NEAR(shape[2].local[0], 1.5f, 1e-5f);
        CHECK_NEAR(shape[2].local[13], 0.0f, 1e-5f);
        CHECK_NEAR(shape[2].place[1], 1.25f, 1e-5f);
        CHECK_NEAR(shape[2].skin[0], 1.0f, 1e-5f);
    }
    CHECK(body_shape(m, nullptr, &rig, {}).empty());   // even ranges: the middle is the model
}

// A body type that makes the head bigger: the shapes grow with it.
CM_TEST(face_sliders, a_slider_grows_with_the_head) {
    const FaceRig rig = small_rig();
    ModelPreview plain = small_face(), big = small_face();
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
    add_face_morphs(plain, rig);
    add_face_morphs(big, rig);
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
    const FaceRig rig = small_rig();
    ModelPreview m = small_face();
    add_face_morphs(m, rig, {{"Jaw Width", 1.0f}});
    ModelMeshCPU& jaw = m.meshes[1];
    jaw.morphs.push_back({"Blink", std::vector<float>(9, 1.0f), 0.25f});
    jaw.morphs.push_back({"Jaw Width", std::vector<float>(9, 1.0f), 0.5f});   // no sign: not a slider's key
    jaw.morphs.push_back({"short", std::vector<float>(3, 9.0f), 1.0f});       // the writer drops it, so does the view
    const std::vector<float> w = face_morph_weights(jaw, rig, {});
    CHECK_EQ(w[w.size() - 3], 0.25f);
    CHECK_EQ(w[w.size() - 2], 0.5f);
    CHECK_EQ(w[0], 0.0f);
    const auto v = shaped_vertices(jaw, &w);
    CHECK_NEAR(v[0].pz, jaw.vertices[0].pz + 0.75f, 1e-5f);
    CHECK_EQ(v[0].ny, jaw.vertices[0].ny);
}

CM_TEST(face_sliders, a_shape_no_slider_drives_is_no_key) {
    const FaceRig rig = small_rig();
    ModelPreview m = small_face();
    m.meshes[0].morphs.push_back(shape("breaking", 1.0f));
    ModelPreview none = m;
    keep_face_shapes(m, &rig);
    CHECK_EQ(m.meshes[0].morphs.size(), size_t{3});
    keep_face_shapes(none, nullptr);
    CHECK(none.meshes[0].morphs.empty());
}

CM_TEST(face_sliders, a_slider_with_nothing_to_move_is_known) {
    FaceRig rig = small_rig();
    rig.set.sliders.push_back(slider("Horn Length", -1, 1, "", "hornlong"));
    ModelPreview m = small_face();
    CHECK_EQ(face_slider_reach(m, rig).at("Jaw Width"), 0.0f);   // no keys yet
    add_face_morphs(m, rig);
    const std::map<std::string, float> reach = face_slider_reach(m, rig);
    CHECK_EQ(reach.size(), rig.set.sliders.size());
    CHECK(reach.at("Jaw Width") > 0.1f && reach.at("Head Size") > 0.1f && reach.at("Brow") > 0.1f);
    CHECK_EQ(reach.at("Horn Length"), 0.0f);   // no horns
    m.meshes[1].uvDiscarded = true;            // the jaw is under armor: not drawn
    CHECK_EQ(face_slider_reach(m, rig).at("Jaw Width"), 0.0f);
    m.meshes[1].uvDiscarded = false;
    m.meshes[1].indices.clear();
    CHECK_EQ(face_slider_reach(m, rig).at("Jaw Width"), 0.0f);
}

namespace {

struct RealFace {
    ModelPreview model;
    std::shared_ptr<const FaceRig> rig;
};

RealFace real_face(const char* race, const char* gender, const Values& values, bool preview, int face = 0, bool sliders = true) {
    ch::CharacterManifest m;
    m.race = race;
    m.gender = gender;
    AssemblyOptions opt;
    opt.face = face;
    opt.weapons = WeaponPlacement::None;
    opt.face_sliders = values;
    opt.keep_covered_body = opt.game_materials = preview;   // as RipperTool::preview_options
    opt.face_morphs = sliders;
    RealFace out;
    const AssemblyReport rep = assemble_character_model(m, castlemist::test_ripper::real_dat(), out.model, opt);
    CHECK(rep.ok);
    out.rig = rep.face_rig;
    CHECK_EQ(out.rig != nullptr, sliders);
    return out;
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
    for (const auto& [race, gender] : {std::pair{"Human", "Female"}, {"Asura", "Female"}, {"Charr", "Male"}, {"Sylvari", "Male"}}) {
        // Composed once with the sliders in the middle, as the Ripper's preview is.
        const RealFace face = real_face(race, gender, {}, true);
        if (!face.rig) continue;
        const FaceRig& rig = *face.rig;
        const ModelPreview preview = without_textures(face.model);
        const Points rest = shown_by_preview(preview, rig, {});
        const std::map<std::string, float> reach = face_slider_reach(preview, rig);
        size_t working = 0, verts = 0;
        for (const ModelMeshCPU& m : preview.meshes) verts += m.vertices.size();
        double slowest = 0;
        for (const castlemist::face::Slider& s : rig.set.sliders)
            for (const float value : {0.0f, 1.0f}) {
                const Values v{{s.name, value}};
                const auto t0 = std::chrono::steady_clock::now();
                const Points drawn = shown_by_preview(preview, rig, v);
                slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                const double moved = apart(drawn, rest);
                const double off = apart(drawn, shown_by_viewer(glb_of(exported_with(preview, rig, v))));
                std::printf("%s %s, %s at %g%%: moves %.4f, off the export by %.6f\n", race, gender, s.name.c_str(), value * 100, moved, off);
                CHECK(off < 1e-3);
                CHECK_EQ(moved > 0.0, reach.at(s.name) > 0.0f);
                working += value == 1.0f && moved > 0.0;
            }
        std::printf("%s %s: %zu of %zu sliders move it; %zu vertices, slowest mix %.2f ms\n", race, gender, working, rig.set.sliders.size(), verts, slowest);
        CHECK_EQ(working, rig.set.sliders.size());

        // End to end: the export assembled on its own with every slider moved.
        Values all;
        for (size_t i = 0; i < rig.set.sliders.size(); ++i) all[rig.set.sliders[i].name] = i % 2 ? 0.15f : 0.9f;
        const double off = apart(shown_by_preview(preview, rig, all),
                                 shown_by_viewer(glb_of(without_textures(real_face(race, gender, all, false).model))));
        std::printf("%s %s, all sliders, exported on its own: off by %.6f\n", race, gender, off);
        CHECK(off < 1e-3);
    }
}

// The bone regions are one shape key each in a file, and keys add up where the game's bones
// multiply (a head sized and widened, the jaw under it): how far apart the two are.
CM_TEST(face_sliders, keys_added_up_stay_near_the_games_bones) {
    castlemist::test_ripper::real_dat();
    for (const auto& [race, gender] : {std::pair{"Human", "Female"}, {"Norn", "Male"}, {"Asura", "Male"}, {"Charr", "Female"}, {"Sylvari", "Female"}}) {
        const RealFace face = real_face(race, gender, {}, false);
        if (!face.rig) continue;
        const ModelPreview model = without_textures(face.model);
        std::vector<JointMatrix> world, back;
        for (const ModelJoint& j : model.joints) {
            JointMatrix m;
            std::copy(std::begin(j.invWorld), std::end(j.invWorld), m.begin());
            back.push_back(m);
            world.push_back(inverted(m));
        }
        double worst = 0;
        for (const float end : {0.0f, 1.0f}) {
            Values v;
            for (const castlemist::face::Slider& s : face.rig->set.sliders)
                v[s.name] = s.region ? end : -s.low / (s.high - s.low);   // the shapes off
            const std::vector<JointMatrix> now = face_worlds(model.joints, world, *face.rig, v);
            std::vector<JointMatrix> skin;
            for (size_t j = 0; j < now.size(); ++j) skin.push_back(times(back[j], now[j]));
            Points exact;
            for (const ModelMeshCPU& m : model.meshes) {
                if (m.uvDiscarded) continue;
                std::vector<float> p;
                for (const GVertex& g : m.vertices) {
                    double q[3] = {0, 0, 0}, sum = 0;
                    for (int b = 0; b < 4; ++b) {
                        if (g.bwt[b] <= 0 || g.bidx[b] >= skin.size()) continue;
                        const JointMatrix& s = skin[g.bidx[b]];
                        for (size_t c = 0; c < 3; ++c) q[c] += g.bwt[b] * (g.px * s[c] + g.py * s[4 + c] + g.pz * s[8 + c] + s[12 + c]);
                        sum += g.bwt[b];
                    }
                    if (sum <= 0) p.insert(p.end(), {g.px, g.py, g.pz});
                    else for (const double c : q) p.push_back(static_cast<float>(c / sum));
                }
                exact.push_back(std::move(p));
            }
            worst = std::max(worst, apart(shown_by_preview(model, *face.rig, v), exact));
        }
        std::printf("%s %s: every bone slider at one end, keys against bones: %.4f in\n", race, gender, worst);
        CHECK(worst < 0.1);
    }
}

/// Whether the creator has this face (the top four bits of a token are its variant).
static bool offered(const castlemist::face::SliderSet& set, uint64_t face) {
    return std::any_of(set.faces.begin(), set.faces.end(), [&](uint64_t f) { return ((f ^ face) << 4) == 0; });
}

CM_TEST(face_sliders, the_game_has_a_set_for_every_race_and_sex) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto sets = face_slider_sets(dat);
    CHECK_EQ(sets->size(), size_t{10});
    std::string why;
    const auto comp = load_composite(dat, &why);
    CHECK(comp.has_value());
    if (!comp) return;
    std::set<std::string> races;
    for (const castlemist::face::SliderSet& s : *sets) {
        races.insert(s.race);
        const castlemist::composite::CompositeRace* race = comp->race(s.race);
        CHECK(race != nullptr);
        if (!race) continue;
        // The record's faces are this race's: the race read from its looks is the right one.
        CHECK(!s.faces.empty());
        size_t known = 0;
        for (const uint64_t f : s.faces) known += race->file_data.contains(f);
        CHECK_EQ(known, s.faces.size());
        CHECK(s.sliders.size() >= 17 && s.sliders.size() <= 26);
        for (const castlemist::face::Slider& x : s.sliders) {
            CHECK_EQ(x.steps, 255u);
            CHECK(!x.group.empty() && castlemist::face::known_slider_name(x.name));   // the texts are all known
            if (!x.region) continue;
            for (size_t f = 0; f < race->faces.size() && f < race->face_bone_scales.size(); ++f) {
                if (!offered(s, race->faces[f])) continue;   // the face of a named character has no regions
                const auto& groups = race->face_bone_scales[f].groups;
                CHECK(std::any_of(groups.begin(), groups.end(), [&](const auto& g) { return g.token == x.region; }));
            }
        }
        std::printf("%s: %zu sliders, %zu faces\n", s.race.c_str(), s.sliders.size(), s.faces.size());
    }
    CHECK_EQ(races.size(), size_t{10});
}

// The numbers of docs/research/gw2-face-morphs.md: a human woman's first face.
CM_TEST(face_sliders, the_worked_examples_come_out) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    std::string why;
    const auto comp = load_composite(dat, &why);
    CHECK(comp.has_value());
    if (!comp) return;
    const castlemist::composite::CompositeRace* race = comp->race("HumanFemale");
    const auto rig = load_face_rig(dat, *race, 0);
    CHECK(rig != nullptr);
    if (!rig) return;
    const auto target = [&](const char* token) {
        const uint64_t t = castlemist::face::name_token(token);
        for (const auto& s : rig->set.sliders)
            if (s.region == t || s.negative == t || s.positive == t) return s;
        return castlemist::face::Slider{};
    };
    CHECK_EQ(target("eyesup").name, std::string("Eye Angle"));
    CHECK_EQ(target("jaw").name, std::string("Jaw Width"));
    CHECK_EQ(target("lowjaw").name, std::string("Lower Jaw"));
    CHECK_NEAR(target("eyessize").value(107.0f / 255), -0.015686f, 1e-5f);

    // Bytes 6 (eyesup) and 35 (lowjaw) at 255: each vertex takes the file's own offset.
    const RealFace face = real_face("Human", "Female", {}, false);
    ModelLoadOptions lo;
    lo.blendShapes = true;
    const std::shared_ptr<ModelPreview> raw = load_model_by_fileid(dat, race->file_data.at(race->faces[0]).mesh_base, lo);
    CHECK(raw != nullptr);
    if (!raw) return;
    for (const char* name : {"eyesup", "lowjaw"}) {
        const castlemist::face::Slider s = target(name);
        size_t same = 0, moved = 0;
        for (const ModelMeshCPU& m : raw->meshes)
            for (const MorphTargetCPU& t : m.morphs) {
                if (t.token != s.negative) continue;
                float most = 0;
                for (const float d : t.delta) most = std::max(most, std::fabs(d));
                if (most == 0) continue;
                ++moved;
                double best = INFINITY;
                for (const ModelMeshCPU& c : face.model.meshes)
                    if (const MorphTargetCPU* k = key(c, (s.name + "+").c_str()); k && k->delta.size() == t.delta.size()) {
                        double off = 0;
                        for (size_t i = 0; i < t.delta.size(); ++i) off = std::max(off, std::fabs(double(k->delta[i]) - s.high * t.delta[i]));
                        best = std::min(best, off);
                    }
                same += best < 1e-6;
                std::printf("%s: %zu vertices, moves up to %.6f in, off the file by %.8f\n", name, m.vertices.size(), most, best);
            }
        CHECK(moved > 0);
        CHECK_EQ(same, moved);
    }
    for (const MorphTargetCPU& t : raw->meshes.at(0).morphs)
        if (t.token == castlemist::face::name_token("eyesup")) {
            CHECK_NEAR(t.delta.at(12 * 3), 0.029399f, 1e-5f);
            CHECK_NEAR(t.delta.at(12 * 3 + 2), 0.015175f, 1e-5f);
        }
    // Byte 18 (the jaw region): the bone's size along its own Y at 0 and 255.
    size_t jaw = 0;
    while (jaw < face.model.joints.size() && face.model.joints[jaw].name != "bone:Jaw") ++jaw;
    CHECK(jaw < face.model.joints.size());
    if (jaw == face.model.joints.size()) return;
    for (const auto& [position, want] : {std::pair{0.0f, 0.9405f}, {1.0f, 1.17f}}) {
        const std::vector<JointShape> shape = body_shape(face.model, nullptr, rig.get(), {{"Jaw Width", position}});
        const auto& l = shape.at(jaw).local;
        std::printf("jaw at %g: scale %.4f %.4f %.4f\n", position, l[0], l[5], l[10]);
        CHECK_NEAR(l[0], 1.0f, 1e-3f);
        CHECK_NEAR(l[5], want, 1e-3f);
        CHECK_NEAR(l[10], 1.0f, 1e-3f);
    }
}

CM_TEST(face_sliders, what_each_race_and_face_lets_a_slider_move) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    std::string why;
    const auto comp = load_composite(dat, &why);
    CHECK(comp.has_value());
    if (!comp) return;
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        for (const char* gender : {"Male", "Female"}) {
            // The first and the last face of the creator.
            const std::string name = std::string(race) + gender;
            const auto& faces = comp->race(name)->faces;
            std::vector<int> ats;
            for (const castlemist::face::SliderSet& set : *face_slider_sets(dat))
                for (size_t f = 0; set.race == name && f < faces.size(); ++f)
                    if (offered(set, faces[f])) ats.push_back(static_cast<int>(f));
            CHECK(ats.size() >= 10);
            if (ats.empty()) continue;
            for (const int at : {ats.front(), ats.back()}) {
                const RealFace face = real_face(race, gender, {}, true, at);
                if (!face.rig) continue;
                const std::map<std::string, float> reach = face_slider_reach(face.model, *face.rig);
                std::printf("%s %s face %d:", race, gender, at + 1);
                size_t still = 0;
                for (const auto& [name, far] : reach) {
                    if (far < 0.02f) std::printf(" [%s %.4f]", name.c_str(), far);
                    still += far < 0.005f;
                }
                std::printf("\n");
                CHECK(still <= 1);
                CHECK(reach.at("Head Size") > 0.1f);
                // The character stays whole: the same meshes as without sliders, which has no key.
                const RealFace bare = real_face(race, gender, {}, true, at, false);
                CHECK_EQ(bare.model.meshes.size(), face.model.meshes.size());
                for (const ModelMeshCPU& m : bare.model.meshes) CHECK(m.morphs.empty());
            }
        }
}

// Some faces belong to a named character: no shape, no region. Every slider is still there, and still.
CM_TEST(face_sliders, a_named_characters_face_stays_as_it_is) {
    castlemist::test_ripper::real_dat();
    const RealFace face = real_face("Human", "Male", {{"Jaw Width", 1.0f}, {"Head Size", 0.0f}}, true, 5);
    CHECK(face.rig != nullptr);
    if (!face.rig) return;
    for (const auto& [name, moves] : face_slider_reach(face.model, *face.rig)) CHECK_EQ(moves, 0.0f);
    CHECK_EQ(real_face("Human", "Male", {}, true, 5, false).model.meshes.size(), face.model.meshes.size());
}
