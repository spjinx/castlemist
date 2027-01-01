/// @file
/// @brief Structural tests for the binary glTF (.glb) exporter.
///
/// No Blender/Unity is available in CI, so these check structure rather than
/// pixel-perfect output. Unlike the earlier FBX writer's tests, this one can
/// lean on nlohmann::json (already vendored and used by the exporter itself)
/// to parse the JSON chunk, so there's no need for a hand-rolled tree walker --
/// the .glb container framing (12-byte header + two length-prefixed chunks) is
/// the only binary structure this file parses itself.

#include "test_framework.h"

#include "internal.h"
#include "stb_image.h"
#include "castlemist/extract/shader_recipe.h"

#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/exportgltf/world_export.h"
#include "castlemist/exportgltf/world_lods.h"

#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
using namespace castlemist::exportgltf;
using nlohmann::json;

namespace {

struct ParsedGlb {
    json doc;
    std::vector<uint8_t> bin;
};

std::vector<uint8_t> read_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

uint32_t read_u32(const std::vector<uint8_t>& b, size_t pos) {
    return static_cast<uint32_t>(b[pos]) | (static_cast<uint32_t>(b[pos + 1]) << 8) |
           (static_cast<uint32_t>(b[pos + 2]) << 16) | (static_cast<uint32_t>(b[pos + 3]) << 24);
}

ParsedGlb parse_glb(const std::vector<uint8_t>& bytes) {
    ParsedGlb out;
    if (bytes.size() < 12) throw std::runtime_error("file too small to be a .glb");
    if (read_u32(bytes, 0) != 0x46546C67u) throw std::runtime_error("bad glTF magic");
    if (read_u32(bytes, 4) != 2u) throw std::runtime_error("expected glTF version 2");
    uint32_t totalLen = read_u32(bytes, 8);
    if (totalLen != bytes.size()) throw std::runtime_error("header length does not match file size");

    size_t pos = 12;
    bool sawJson = false;
    while (pos + 8 <= bytes.size()) {
        uint32_t chunkLen = read_u32(bytes, pos);
        uint32_t chunkType = read_u32(bytes, pos + 4);
        size_t dataStart = pos + 8;
        if (dataStart + chunkLen > bytes.size()) throw std::runtime_error("chunk runs past end of file");
        if (chunkType == 0x4E4F534Au) { // "JSON"
            std::string text(reinterpret_cast<const char*>(&bytes[dataStart]), chunkLen);
            out.doc = json::parse(text);
            sawJson = true;
        } else if (chunkType == 0x004E4942u) { // "BIN\0"
            out.bin.assign(bytes.begin() + static_cast<std::ptrdiff_t>(dataStart),
                           bytes.begin() + static_cast<std::ptrdiff_t>(dataStart + chunkLen));
        }
        pos = dataStart + chunkLen;
    }
    if (!sawJson) throw std::runtime_error("no JSON chunk found");
    return out;
}

// Reads an accessor's raw values as doubles, upcasting whatever componentType
// it declares (FLOAT/UNSIGNED_SHORT/UNSIGNED_INT), for easy checking.
std::vector<double> accessor_values(const ParsedGlb& g, int accessorIndex) {
    const json& acc = g.doc["accessors"][static_cast<size_t>(accessorIndex)];
    const json& bv = g.doc["bufferViews"][acc["bufferView"].get<size_t>()];
    size_t byteOffset = bv.value("byteOffset", 0u);
    size_t count = acc["count"].get<size_t>();
    int componentType = acc["componentType"].get<int>();
    static const std::map<std::string, int> kComponents{
        {"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}, {"MAT4", 16}};
    int comps = kComponents.at(acc["type"].get<std::string>());

    std::vector<double> out;
    out.reserve(count * static_cast<size_t>(comps));
    const uint8_t* base = g.bin.data() + byteOffset;
    for (size_t i = 0; i < count * static_cast<size_t>(comps); ++i) {
        if (componentType == 5126) { // FLOAT
            float v; std::memcpy(&v, base + i * 4, 4); out.push_back(v);
        } else if (componentType == 5123) { // UNSIGNED_SHORT
            uint16_t v; std::memcpy(&v, base + i * 2, 2); out.push_back(v);
        } else if (componentType == 5125) { // UNSIGNED_INT
            uint32_t v; std::memcpy(&v, base + i * 4, 4); out.push_back(v);
        } else {
            throw std::runtime_error("unhandled componentType in test reader");
        }
    }
    return out;
}

bool starts_with_png_signature(const uint8_t* p, size_t n) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (n < 8) return false;
    for (int i = 0; i < 8; ++i)
        if (p[i] != sig[i]) return false;
    return true;
}

fs::path make_temp_dir(const char* label) {
    fs::path dir = fs::temp_directory_path() / (std::string("cm_exportgltf_") + label);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

GVertex make_vertex(float x, float y, float z, float u, float v) {
    GVertex g{};
    g.px = x; g.py = y; g.pz = z;
    g.nx = 0; g.ny = 0; g.nz = 1;
    g.tx = 1; g.ty = 0; g.tz = 0;
    g.bx = 0; g.by = 1; g.bz = 0;
    g.u = u; g.v = v;
    return g;
}

/// @brief A one-quad, one-material, one-texture model -- no skeleton.
ModelPreview make_static_quad() {
    ModelPreview mp;

    ModelMeshCPU mesh;
    mesh.vertices = {make_vertex(0, 0, 0, 0, 0), make_vertex(1, 0, 0, 1, 0),
                     make_vertex(1, 1, 0, 1, 1), make_vertex(0, 1, 0, 0, 1)};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.vertexCount = 4;
    mesh.hasTangents = true;
    mesh.materialIndex = 0;
    mp.meshes.push_back(mesh);

    ModelTextureCPU tex;
    tex.fileId = 42;
    tex.width = 2;
    tex.height = 2;
    tex.rgba.assign(2 * 2 * 4, 200);
    mp.textures.push_back(tex);

    ModelMaterialCPU mat;
    mat.index = 0;
    mat.diffuseTex = 0;
    mp.materials.push_back(mat);

    return mp;
}

/// @brief The same quad, but as an additive "effect" (glow) material.
ModelPreview make_effect_quad() {
    ModelPreview mp = make_static_quad();
    mp.materials[0].isEffect = true;
    return mp;
}

/// @brief The same quad, rigidly split across two joints and animated.
ModelPreview make_skinned_quad() {
    ModelPreview mp = make_static_quad();
    mp.meshes[0].hasSkin = true;
    mp.meshes[0].vertices[0].bidx[0] = 0; mp.meshes[0].vertices[0].bwt[0] = 1.0f;
    mp.meshes[0].vertices[1].bidx[0] = 0; mp.meshes[0].vertices[1].bwt[0] = 1.0f;
    mp.meshes[0].vertices[2].bidx[0] = 1; mp.meshes[0].vertices[2].bwt[0] = 1.0f;
    mp.meshes[0].vertices[3].bidx[0] = 1; mp.meshes[0].vertices[3].bwt[0] = 1.0f;

    auto identity16 = [](float* out) {
        static const float id[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        std::copy(std::begin(id), std::end(id), out);
    };

    ModelJoint root;
    root.name = "root";
    root.parent = -1;
    root.localQuat[3] = 1;
    root.localScale[0] = root.localScale[4] = root.localScale[8] = 1;
    identity16(root.invWorld);

    ModelJoint child;
    child.name = "child";
    child.parent = 0;
    child.localPos[0] = 1.0f;
    child.localQuat[3] = 1;
    child.localScale[0] = child.localScale[4] = child.localScale[8] = 1;
    identity16(child.invWorld);
    child.invWorld[12] = -1.0f; // model->bone translation row: bind world was translate(+1,0,0)

    mp.joints = {root, child};

    castlemist::granny::Anim clip;
    clip.valid = true;
    clip.name = "TestClip";
    clip.duration = 1.0f;

    castlemist::granny::Track track;
    track.name = "child";
    track.pos.fmt = castlemist::granny::F_K32fC32f;
    track.pos.dim = 3;
    track.pos.degree = 0;
    track.pos.knots = {0.0f, 1.0f};
    track.pos.controls = {1, 0, 0, 2, 0, 0}; // (1,0,0) at t=0 -> (2,0,0) at t=duration
    clip.tracks.push_back(track);

    mp.animClips.push_back(clip);
    mp.hasAnimation = true;
    return mp;
}

/// @brief The static quad plus one baked particle cloud with two emitters --
///        one a normal additive-colour emitter, one shaped like GW2's
///        refraction/heat-haze "flat normal as colour" encoding -- and one
///        effect light, so the sidecar writer has something of everything to
///        serialize.
ModelPreview make_quad_with_effects() {
    ModelPreview mp = make_static_quad();

    ParticleEmitterCPU visible;
    visible.spawnShape = 4;
    visible.spawnPeriod = 0.1f;
    visible.lifetime[0] = 1.5f;
    visible.colorBegin[0][0] = 1.0f; visible.colorBegin[0][1] = 0.6f; visible.colorBegin[0][2] = 0.1f;
    visible.colorBegin[0][3] = 1.0f;
    visible.texCoordRect[0] = 0.5f; visible.texCoordRect[1] = 0.0f;
    visible.texCoordRect[2] = 1.0f; visible.texCoordRect[3] = 0.5f;
    visible.flipbook.present = true;
    visible.flipbook.columns = 2; visible.flipbook.rows = 2; visible.flipbook.count = 4; visible.flipbook.fps = 12;
    visible.opacityCurve = {{0.0f, 0.0f}, {0.2f, 1.0f}, {1.0f, 0.0f}};

    ParticleEmitterCPU distortion;
    distortion.colorBegin[0][0] = 0.0f; distortion.colorBegin[0][1] = 0.0f; distortion.colorBegin[0][2] = 1.0f;
    distortion.colorEnd[0][0] = 1.0f; distortion.colorEnd[0][1] = 0.0f;

    mp.emitters = {visible, distortion};

    ParticleCloudCPU cloud;
    cloud.materialIndex = 0;
    cloud.velocity[1] = 2.0f;
    cloud.emitterIndices = {0, 1};
    mp.clouds = {cloud};

    EffectLightCPU light;
    light.color[0] = 1.0f; light.color[1] = 0.8f; light.color[2] = 0.4f;
    light.intensity = 2.0f;
    mp.effectLights = {light};

    return mp;
}

} // namespace

CM_TEST(exportgltf, a_cancelled_export_writes_no_file) {
    const fs::path dir = make_temp_dir("cancelled");
    const std::atomic<bool> stop{true};
    GltfExportOptions opts;
    opts.cancel = &stop;
    const GltfExportResult result = export_model_gltf(make_quad_with_effects(), (dir / "fx.glb").string(), opts);
    CHECK_FALSE(result.ok);
    CHECK_EQ(result.error, std::string("export cancelled"));
    CHECK(fs::is_empty(dir));
    fs::remove_all(dir);
}

// Cancelled while its textures are written: the model saved there before stays as it was.
CM_TEST(exportgltf, a_cancel_halfway_keeps_the_file_that_was_there) {
    const fs::path dir = make_temp_dir("cancelled_halfway"), images = dir / "images";
    fs::create_directories(images);
    const auto bytes = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const fs::path glb = dir / "fx.glb";
    ModelPreview model = make_quad_with_effects();
    CHECK(export_model_gltf(model, glb.string()).ok);
    const std::string before = bytes(glb), particles = bytes(dir / "fx_particles.json");
    CHECK(before.size() > 100 && !particles.empty());

    model.emitters.pop_back();   // another model now
    model.clouds[0].emitterIndices = {0};
    constexpr size_t kTextures = 60;
    for (uint32_t t = 0; t < kTextures; ++t) {
        ModelTextureCPU tex;
        tex.fileId = 900000 + t;
        tex.width = tex.height = 512;
        tex.rgba.resize(size_t{512} * 512 * 4);
        uint32_t x = t + 1;
        for (uint8_t& b : tex.rgba) b = static_cast<uint8_t>((x = x * 1664525u + 1013904223u) >> 24);
        model.textures.push_back(std::move(tex));
    }
    std::atomic<bool> stop{false}, over{false};
    std::thread user([&] {   // clicks once the first texture is there
        while (!over && fs::is_empty(images)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        stop = true;
    });
    GltfExportOptions opts;
    opts.cancel = &stop;
    opts.imageDirUtf8 = images.string();
    const GltfExportResult result = export_model_gltf(model, glb.string(), opts);
    over = true;
    user.join();
    CHECK_FALSE(result.ok);
    CHECK_EQ(result.error, std::string("export cancelled"));
    const auto written = std::distance(fs::directory_iterator(images), fs::directory_iterator());
    std::printf("  %d of %d textures written\n", static_cast<int>(written), static_cast<int>(kTextures));
    CHECK(written > 0 && written < static_cast<int>(kTextures));   // it had begun, and was not through
    CHECK(bytes(glb) == before);
    CHECK(bytes(dir / "fx_particles.json") == particles);
    fs::remove_all(dir);
}

// A write that fails (here: the old file may not be replaced) leaves it whole, and no half file.
CM_TEST(exportgltf, a_failed_write_leaves_the_old_file_and_nothing_else) {
    const fs::path dir = make_temp_dir("failed_write"), glb = dir / "fx.glb";
    std::ofstream(glb, std::ios::binary) << "the old file";
    fs::permissions(glb, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    const GltfExportResult result = export_model_gltf(make_quad_with_effects(), glb.string());
    fs::permissions(glb, fs::perms::owner_write, fs::perm_options::add);
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("fx.glb") != std::string::npos);
    CHECK_EQ(fs::file_size(glb), std::uintmax_t{12});
    CHECK_EQ(std::distance(fs::directory_iterator(dir), fs::directory_iterator()), std::ptrdiff_t{1});
    fs::remove_all(dir);
}

CM_TEST(exportgltf, particle_sidecar_written_for_model_with_effects) {
    ModelPreview model = make_quad_with_effects();
    fs::path dir = make_temp_dir("particles");
    fs::path glbPath = dir / "fx.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);
    CHECK(!result.particlesJsonPath.empty());
    CHECK(fs::exists(result.particlesJsonPath));

    std::ifstream in(result.particlesJsonPath);
    json doc = json::parse(in);

    CHECK_EQ(doc["clouds"].size(), size_t(1));
    const json& cloud = doc["clouds"][0];
    CHECK(cloud.contains("gltfMaterial"));
    CHECK_EQ(cloud["gltfMaterial"].get<int>(), 0); // the quad's one material
    CHECK_NEAR(cloud["velocity"][1].get<double>(), 2.0, 1e-9);
    CHECK_EQ(cloud["emitters"].size(), size_t(2));

    const json& visible = cloud["emitters"][0];
    CHECK_EQ(visible["isDistortion"].get<bool>(), false);
    CHECK_NEAR(visible["texCoordRect"][0].get<double>(), 0.5, 1e-9);
    CHECK_EQ(visible["flipbook"]["count"].get<int>(), 4);
    CHECK_EQ(visible["opacityCurve"].size(), size_t(3));

    const json& distortion = cloud["emitters"][1];
    CHECK_EQ(distortion["isDistortion"].get<bool>(), true);

    CHECK_EQ(doc["effectLights"].size(), size_t(1));
    CHECK_NEAR(doc["effectLights"][0]["intensity"].get<double>(), 2.0, 1e-9);
}

// A cloud on a material whose shader reads the scene behind it (ModelMaterialCPU::sceneDistortion)
// is a screen distortion whatever its emitters' colours say: the importer skips those.
CM_TEST(exportgltf, particle_sidecar_flags_a_scene_distortion_material) {
    ModelPreview model = make_quad_with_effects();
    CHECK(!model.clouds.empty());
    CHECK(model.clouds[0].materialIndex < model.materials.size());
    model.materials[model.clouds[0].materialIndex].sceneDistortion = true;
    fs::path dir = make_temp_dir("particles_distort");
    GltfExportResult result = export_model_gltf(model, (dir / "fx.glb").string());
    CHECK(result.ok);
    std::ifstream in(result.particlesJsonPath);
    json doc = json::parse(in);
    for (const json& e : doc["clouds"][0]["emitters"]) CHECK_EQ(e["isDistortion"].get<bool>(), true);
}

// Each emitter says which way its bone points and how big it is in the bind pose (`joint`,
// 3x3 row-major), so the Unity importer can send spawn offsets and speeds through it. An
// emitter on no bone has no `joint`; every older key is still there.
CM_TEST(exportgltf, particle_sidecar_carries_each_emitters_joint) {
    ModelPreview model = make_quad_with_effects();
    ModelJoint bone;
    bone.name = "fxBone";
    bone.localQuat[2] = 0.70710678f; bone.localQuat[3] = 0.70710678f;   // a quarter turn about Z
    bone.localScale[0] = bone.localScale[4] = bone.localScale[8] = 2.0f;
    model.joints = {bone};
    model.emitters[0].boneJoint = 0;
    model.emitters[1].boneJoint = -1;
    model.clouds[0].boneJoint = -1;
    fs::path dir = make_temp_dir("particles_joint");
    const std::string path = castlemist::exportgltf::write_particle_sidecar(model, {0}, (dir / "fx.glb").string());
    CHECK(!path.empty());
    if (path.empty()) return;
    std::ifstream in(path);
    json doc = json::parse(in);
    const json& onBone = doc["clouds"][0]["emitters"][0];
    CHECK_EQ(onBone["bone"].get<std::string>(), std::string("fxBone"));
    CHECK(onBone.contains("joint"));
    if (onBone.contains("joint")) {
        const float want[9] = {0, -2, 0, 2, 0, 0, 0, 0, 2};
        CHECK_EQ(onBone["joint"].size(), size_t(9));
        for (size_t k = 0; k < 9 && k < onBone["joint"].size(); ++k) CHECK_NEAR(onBone["joint"][k].get<double>(), want[k], 1e-5);
    }
    CHECK(onBone.contains("spawnRadius"));   // the old keys keep their place
    CHECK(!doc["clouds"][0]["emitters"][1].contains("joint"));
}

// D: castlemist's reference particle statistics go beside the sidecar (seed 1, 4 s at 1/60 s),
// the numbers a Unity port is measured against.
CM_TEST(exportgltf, fxstats_written_beside_the_sidecar) {
    ModelPreview model = make_quad_with_effects();
    fs::path dir = make_temp_dir("fxstats");
    GltfExportResult result = export_model_gltf(model, (dir / "fx.glb").string());
    CHECK(result.ok);
    CHECK(fs::exists(dir / "fx_fxstats.json"));
    std::ifstream in(dir / "fx_fxstats.json");
    json doc = json::parse(in);
    CHECK_EQ(doc["live"].size(), size_t(240));
    CHECK_EQ(doc["emitters"].size(), model.emitters.size());
    CHECK_EQ(doc["seed"].get<int>(), 1);
    CHECK(doc.contains("approximations"));
}

// The 2026-10-28 effect fields go out beside the old keys, which keep their meaning.
CM_TEST(exportgltf, particle_sidecar_carries_v70_mesh_streak_obstacle_wind_and_tracks) {
    ModelPreview model = make_quad_with_effects();
    ParticleEmitterCPU& e = model.emitters[0];
    e.extra.present = true;
    e.extra.velocityInherit[0] = 0.25f; e.extra.velocityInherit[1] = 0.5f;
    e.extra.velocityDistRange[1] = 3.0f;
    e.extra.affinity = 7;
    e.extra.mesh.present = true;
    e.extra.mesh.fileId = 1234;
    e.extra.mesh.spin[2][1] = 90.0f;
    model.clouds[0].obstacleIndices = {0};
    StreakCPU st; st.materialIndex = 0; st.anchorIndices = {0, 1}; st.spawnDist = 4.0f;
    model.streaks = {st};
    StreakAnchorCPU an; an.lifetime = 0.5f; an.colorStart = 0xff00ff00u;
    model.streakAnchors = {an, an};
    ObstacleCPU ob; ob.type = 2; ob.radius = 10.0f;
    model.obstacles = {ob};
    EffectWindCPU w; w.intensity = 3.0f;
    model.effectWinds = {w};
    castlemist::granny::Anim clip; clip.valid = true; clip.name = "idle"; clip.duration = 1.0f;
    model.animClips = {clip};
    EffectTrackCPU tr; tr.target = EffectTrackTarget::Light; tr.type = 3; tr.initial[0] = 0.5f;
    model.animClipEffectTracks = {{tr}};

    fs::path dir = make_temp_dir("particles_v70");
    GltfExportResult result = export_model_gltf(model, (dir / "fx.glb").string());
    CHECK(result.ok);
    std::ifstream in(result.particlesJsonPath);
    json doc = json::parse(in);

    const json& em = doc["clouds"][0]["emitters"][0];
    CHECK_NEAR(em["velocityInherit"][1].get<double>(), 0.5, 1e-9);
    CHECK_NEAR(em["velocityDistRange"][1].get<double>(), 3.0, 1e-9);
    CHECK_EQ(em["affinity"].get<int>(), 7);
    CHECK_EQ(em["mesh"]["fileId"].get<int>(), 1234);
    CHECK_NEAR(em["mesh"]["spin"][2][1].get<double>(), 90.0, 1e-9);
    CHECK(!doc["clouds"][0]["emitters"][1].contains("mesh"));
    CHECK(!doc["clouds"][0]["emitters"][1].contains("velocityInherit"));   // pre-V70: absent, not zero
    CHECK_EQ(doc["clouds"][0]["obstacleIndices"].size(), size_t(1));
    CHECK_EQ(doc["streaks"].size(), size_t(1));
    CHECK_EQ(doc["streaks"][0]["anchorIndices"].size(), size_t(2));
    CHECK_NEAR(doc["streaks"][0]["spawnDist"].get<double>(), 4.0, 1e-9);
    CHECK_EQ(doc["streakAnchors"][0]["colorStart"].get<uint32_t>(), 0xff00ff00u);
    CHECK_EQ(doc["obstacles"][0]["type"].get<int>(), 2);
    CHECK_NEAR(doc["effectWinds"][0]["intensity"].get<double>(), 3.0, 1e-9);
    const json& t = doc["clips"][0]["effectTracks"][0];
    CHECK_EQ(t["target"].get<std::string>(), std::string("light"));
    CHECK_EQ(t["type"].get<int>(), 3);
    CHECK_NEAR(t["initial"][0].get<double>(), 0.5, 1e-9);
}

// A model whose only effect is a streak still gets its sidecar.
CM_TEST(exportgltf, particle_sidecar_written_for_streak_only_model) {
    ModelPreview model = make_static_quad();
    StreakCPU st; st.anchorIndices = {0};
    model.streaks = {st};
    model.streakAnchors = {StreakAnchorCPU{}};
    fs::path dir = make_temp_dir("streak_only");
    GltfExportResult result = export_model_gltf(model, (dir / "s.glb").string());
    CHECK(result.ok);
    CHECK(!result.particlesJsonPath.empty());
}

CM_TEST(exportgltf, no_particle_sidecar_without_baked_effects) {
    ModelPreview model = make_static_quad();
    fs::path dir = make_temp_dir("no_particles");
    fs::path glbPath = dir / "plain.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);
    CHECK(result.particlesJsonPath.empty());
    CHECK(!fs::exists(dir / "plain_particles.json"));
    CHECK(!fs::exists(dir / "plain_fxstats.json"));
}

// A model with no effects but a mesh that names a visibility bone still gets its sidecar: meshVis
// (mesh node -> bone) and clips[].boneVis carry the keys that show and hide it (84108's "good" /
// "demolish" sets, 2026-10-25).
CM_TEST(exportgltf, particle_sidecar_mesh_visibility) {
    ModelPreview model = make_skinned_quad();
    model.meshes[0].meshName = "good";
    model.meshes[0].visBone = castlemist::model::tokenizeBoneName("child");
    model.animClipVis.push_back({{castlemist::model::tokenizeBoneName("child"), {0.0f}}});
    fs::path dir = make_temp_dir("mesh_vis");
    fs::path glbPath = dir / "vis.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);
    CHECK(!result.particlesJsonPath.empty());
    if (result.particlesJsonPath.empty()) return;
    std::ifstream in(result.particlesJsonPath);
    json doc;
    in >> doc;
    CHECK(doc["meshVis"]["good_0"] == "child");
    CHECK_EQ(doc["clips"].size(), size_t(1));
    CHECK(doc["clips"][0]["boneVis"]["child"] == json::array({0.0}));
    CHECK(doc["clips"][0]["vis"].empty());   // not an effect bone
}

// GV3 item 3: the exported node names stay the cut-off meshName (detokenizeName64), never the
// whole label (labelName64) that the viewer and the name guesses show. Unity prefabs and Blender
// files reference these names, so a re-export must not rename them. 0x1011854A26001D32 is a
// mesh name of fileId 44165 (GV2 census): "rig" cut off, "rig  shield01" whole.
CM_TEST(exportgltf, node_names_keep_the_cut_off_mesh_name) {
    constexpr uint64_t kTok = 0x1011854A26001D32ull;
    ModelPreview model = make_skinned_quad();
    model.meshes[0].meshName = castlemist::model::detokenizeName64(kTok);
    model.meshes[0].meshLabel = castlemist::model::labelName64(kTok);
    CHECK_EQ(model.meshes[0].meshName, std::string("rig"));
    CHECK_EQ(model.meshes[0].meshLabel, std::string("rig  shield01"));
    CHECK_EQ(mesh_node_name(model, 0, "44165"), std::string("rig_0"));
    fs::path dir = make_temp_dir("node_names");
    fs::path glbPath = dir / "rig.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);
    CHECK_EQ(result.meshNodes.size(), size_t(1));
    if (result.meshNodes.size() != 1) return;
    CHECK_EQ(result.meshNodes[0].name, std::string("rig_0"));
    ParsedGlb g = parse_glb(read_bytes(glbPath));
    int named = 0;
    for (const json& n : g.doc["nodes"]) {
        const std::string name = n.value("name", "");
        CHECK(name.find("shield") == std::string::npos);
        CHECK(name.find(' ') == std::string::npos);
        named += name == "rig_0";
    }
    CHECK_EQ(named, 1);
}

// The sounds sidecar (2026-10-25): sounds with their files and envelope, a trigger resolved to the
// model clip whose token it names, token ids as decimal strings (a double would round them).
CM_TEST(exportgltf, sound_sidecar_resolves_clip_triggers) {
    namespace cm = castlemist::model;
    ModelPreview model = make_skinned_quad();
    const uint64_t clipTok = cm::tokenizeBoneName("open");
    model.animClipTokens = {clipTok};
    cm::SoundScript s;
    s.present = true;
    s.volume = 0.5f;
    cm::MetaSound snd;
    snd.name = cm::tokenizeBoneName("creak");
    snd.category = cm::tokenizeBoneName("props");
    snd.files = {{53604, 2.0f, 0.8f, 0, 0}, {52739, 1.0f, 1.0f, 0, 0}};
    snd.hasAttenuation = true;
    snd.attenuationVolume.type = 2;
    snd.attenuationVolume.hasEnvelope = true;
    snd.attenuationVolume.envelope.inputScale = 112;
    snd.attenuationVolume.envelope.points = {{0.0f, 1.0f}, {1.0f, 0.0f}};
    snd.loopMode = 1;
    s.sounds.push_back(snd);
    s.triggers.push_back({clipTok, {{snd.name, 0.32f, 0}}});
    s.triggers.push_back({cm::tokenizeBoneName("hitt"), {}});   // no such clip
    s.handlers = {cm::tokenizeBoneName("hitt")};
    const json j = castlemist::exportgltf::sound_sidecar_json(model, s, 57185, {{53604, "sounds/53604.mp3"}});
    CHECK_EQ(j["script"].get<int>(), 57185);
    CHECK_EQ(j["sounds"].size(), size_t(1));
    const json& so = j["sounds"][0];
    CHECK(so["id"] == std::to_string(snd.name));
    CHECK(so["name"] == "creak");
    CHECK(so["files"][0]["path"] == "sounds/53604.mp3");
    CHECK(so["files"][1]["path"].is_null());
    CHECK_EQ(so["files"][0]["weight"].get<float>(), 2.0f);
    CHECK_EQ(so["rolloff"]["inputScale"].get<float>(), 112.0f);
    CHECK_EQ(so["rolloff"]["points"].size(), size_t(2));
    CHECK_EQ(so["loopMode"].get<int>(), 1);
    CHECK(j["triggers"][0]["clip"] == "TestClip");
    CHECK(j["triggers"][0]["markers"][0]["sound"] == std::to_string(snd.name));
    CHECK_EQ(j["triggers"][0]["markers"][0]["time"].get<float>(), 0.32f);
    CHECK(j["triggers"][1]["clip"].is_null());
    CHECK(j["handlers"][0] == "hitt");
}

CM_TEST(exportgltf, glb_header_and_json_are_well_formed) {
    ModelPreview model = make_static_quad();
    fs::path dir = make_temp_dir("header");
    fs::path glbPath = dir / "quad.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);
    CHECK(fs::exists(glbPath));

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    CHECK(g.doc.contains("asset"));
    CHECK_EQ(g.doc["asset"]["version"].get<std::string>(), std::string("2.0"));
    CHECK(!g.bin.empty());
}

CM_TEST(exportgltf, tangents_are_unit_length_with_stored_handedness) {
    auto model = make_static_quad();
    auto& mesh = model.meshes.front();
    mesh.vertices[0].tx = 2.0f;
    mesh.vertices[0].by = -3.0f;
    mesh.vertices[1].tx = 0.0f; // defensive fallback for an incomplete producer
    model.meshes.push_back(mesh);
    model.meshes.back().hasTangents = false;
    model.meshes.back().vertices[0].tx = 0.0f;

    std::vector<uint8_t> glb;
    GltfExportOptions options;
    options.glbBytes = &glb;
    CHECK(export_model_gltf(model, "tangents.glb", options).ok);
    const auto parsed = parse_glb(glb);
    const auto& meshes = parsed.doc.at("meshes");
    CHECK_EQ(meshes.size(), size_t{2});
    const auto& first = meshes.at(0).at("primitives").at(0).at("attributes");
    const auto& second = meshes.at(1).at("primitives").at(0).at("attributes");
    const auto tangents = accessor_values(parsed, first.at("TANGENT").get<int>());
    CHECK(tangents == (std::vector<double>{1, 0, 0, -1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1}));
    CHECK_FALSE(second.contains("TANGENT"));
}

// The game packs normals into bytes, so their length is a little off; glTF asks for length 1.
CM_TEST(exportgltf, normals_are_unit_length) {
    auto model = make_static_quad();
    auto& v = model.meshes.front().vertices;
    v[0].nx = 0; v[0].ny = 0; v[0].nz = 0.985f;
    v[1].nx = 3; v[1].ny = -4; v[1].nz = 0;
    v[2].nx = v[2].ny = v[2].nz = 0;
    v[3].nx = NAN; v[3].ny = v[3].nz = 0;
    std::vector<uint8_t> glb;
    GltfExportOptions options;
    options.glbBytes = &glb;
    CHECK(export_model_gltf(model, "normals.glb", options).ok);
    const auto parsed = parse_glb(glb);
    const auto n = accessor_values(parsed, parsed.doc.at("meshes")[0].at("primitives")[0].at("attributes").at("NORMAL").get<int>());
    const std::vector<double> want{0, 0, 1, 0.6, -0.8, 0, 0, 0, 1, 0, 0, 1};
    CHECK_EQ(n.size(), want.size());
    for (size_t i = 0; i < n.size() && i < want.size(); ++i) CHECK_NEAR(n[i], want[i], 1e-6);
}

CM_TEST(exportgltf, model_export_structure) {
    ModelPreview model = make_static_quad();
    fs::path dir = make_temp_dir("model");
    fs::path glbPath = dir / "quad.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    CHECK_EQ(g.doc["meshes"].size(), size_t(1));
    CHECK_EQ(g.doc["materials"].size(), size_t(1));
    CHECK_EQ(g.doc["textures"].size(), size_t(1));
    CHECK_EQ(g.doc["images"].size(), size_t(1));

    // The texture is embedded, not a sibling file -- prove the bytes really
    // are a PNG at the declared bufferView.
    const json& image = g.doc["images"][0];
    const json& bv = g.doc["bufferViews"][image["bufferView"].get<size_t>()];
    size_t offset = bv["byteOffset"].get<size_t>();
    CHECK(starts_with_png_signature(g.bin.data() + offset, bv["byteLength"].get<size_t>()));

    // Root node carries the turn that stands the model up and owns everything.
    // It's created last (after the mesh/joint nodes it parents), so find it
    // by name rather than assuming a position in the nodes array.
    const json* root = nullptr;
    for (const json& node : g.doc["nodes"]) {
        if (node.value("name", std::string()) == "GW2_ZupToYup") { root = &node; break; }
    }
    CHECK(root != nullptr);
    CHECK(root->contains("rotation"));
    CHECK_EQ((*root)["children"].size(), size_t(1)); // the one mesh node
}

CM_TEST(exportgltf, effect_material_gets_baked_emissive_texture) {
    ModelPreview model = make_effect_quad();
    fs::path dir = make_temp_dir("effect");
    fs::path glbPath = dir / "glow.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json& material = g.doc["materials"][0];
    CHECK(material.contains("emissiveTexture"));
    std::vector<double> emissiveFactor = material["emissiveFactor"].get<std::vector<double>>();
    CHECK_EQ(emissiveFactor.size(), size_t(3));
    CHECK_NEAR(emissiveFactor[0], 1.0, 1e-9);
    CHECK_NEAR(emissiveFactor[1], 1.0, 1e-9);
    CHECK_NEAR(emissiveFactor[2], 1.0, 1e-9);

    // A real, separate embedded image for the emissive channel -- not a
    // reused reference to the diffuse texture's own image.
    CHECK_EQ(g.doc["images"].size(), size_t(2));
    int emissiveTexIdx = material["emissiveTexture"]["index"].get<int>();
    int emissiveImageIdx = g.doc["textures"][static_cast<size_t>(emissiveTexIdx)]["source"].get<int>();
    const json& bv = g.doc["bufferViews"][g.doc["images"][static_cast<size_t>(emissiveImageIdx)]["bufferView"].get<size_t>()];
    CHECK(starts_with_png_signature(g.bin.data() + bv["byteOffset"].get<size_t>(), bv["byteLength"].get<size_t>()));
}

/// @brief The quad with a weapon-style glow: a tiling "glow" colour texture on
///        UV0 and a "glowmask" saying where it shows, on UV2 (Forged Dagger).
ModelPreview make_glowmask_quad() {
    ModelPreview mp = make_static_quad();
    ModelTextureCPU glow;  // flat orange
    glow.fileId = 7;
    glow.width = glow.height = 2;
    for (int i = 0; i < 4; ++i) glow.rgba.insert(glow.rgba.end(), {200, 100, 0, 255});
    ModelTextureCPU mask;
    mask.fileId = 8;
    mask.width = mask.height = 2;
    mask.rgba.assign(2 * 2 * 4, 255);
    mp.textures.push_back(glow);
    mp.textures.push_back(mask);
    mp.materials[0].extraTextures = {{1, 0, 7, "glow"}, {2, 2, 8, "glowmask"}};
    return mp;
}

CM_TEST(exportgltf, glowmask_is_the_emissive_map_tinted_by_the_glow) {
    ModelPreview model = make_glowmask_quad();
    fs::path dir = make_temp_dir("glowmask");
    fs::path glbPath = dir / "dagger.glb";
    CHECK(export_model_gltf(model, glbPath.string()).ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json& material = g.doc["materials"][0];
    CHECK(material.contains("emissiveTexture"));
    int texIdx = material["emissiveTexture"]["index"].get<int>();
    int imgIdx = g.doc["textures"][static_cast<size_t>(texIdx)]["source"].get<int>();
    CHECK_EQ(g.doc["images"][static_cast<size_t>(imgIdx)]["name"].get<std::string>(), std::string("8"));
    CHECK_EQ(material["emissiveTexture"]["texCoord"].get<int>(), 2);
    std::vector<double> f = material["emissiveFactor"].get<std::vector<double>>();
    CHECK_NEAR(f[0], 1.0, 1e-6);  // the glow's colour, brightest channel at 1
    CHECK_NEAR(f[1], 0.5, 1e-6);
    CHECK_NEAR(f[2], 0.0, 1e-6);
    CHECK(g.doc["meshes"][0]["primitives"][0]["attributes"].contains("TEXCOORD_2"));
}

// A hull the game never paints (AMAT 1465535, around some weapons) is clear in the file, not a solid shell.
CM_TEST(exportgltf, a_material_that_paints_nothing_is_clear) {
    ModelPreview model = make_effect_quad();
    model.materials[0].isEffect = false;
    const fs::path path = make_temp_dir("hull") / "hull.glb";
    CHECK(export_model_gltf(model, path.string()).ok);
    const json solid = parse_glb(read_bytes(path)).doc["materials"][0];
    CHECK_EQ(solid.value("alphaMode", std::string("OPAQUE")), std::string("OPAQUE"));
    model.materials[0].paintsNothing = true;
    model.materials[0].tint[3] = 0.0f;   // as the model is read
    CHECK(export_model_gltf(model, path.string()).ok);
    const json clear = parse_glb(read_bytes(path)).doc["materials"][0];
    CHECK_EQ(clear["alphaMode"].get<std::string>(), std::string("BLEND"));
    CHECK_NEAR(clear["pbrMetallicRoughness"]["baseColorFactor"][3].get<double>(), 0.0, 1e-6);
}

// A multiply (AMAT 16091, the eyelashes: DST_COLOR, ZERO) leaves what is behind white as it is:
// a see-through base colour, no white card and no glow. The face's own texture stays apart.
CM_TEST(exportgltf, multiply_becomes_a_see_through_base_colour) {
    ModelPreview model = make_effect_quad();
    ModelTextureCPU& tex = model.textures[0];
    tex.width = 4;
    tex.height = 1;
    tex.rgba = {255, 255, 255, 255, 128, 128, 128, 255, 200, 100, 50, 255, 0, 0, 0, 255};
    ModelMaterialCPU& lash = model.materials[0];
    lash.hasRenderState = true;
    lash.emissiveTex = 0;
    fs::path dir = make_temp_dir("multiply");
    auto card = [&](uint64_t state) {
        lash.renderState = state;
        const fs::path path = dir / "lash.glb";
        CHECK(export_model_gltf(model, path.string()).ok);
        ParsedGlb g = parse_glb(read_bytes(path));
        const json& m = g.doc["materials"][0];
        CHECK_EQ(m["alphaMode"].get<std::string>(), std::string("BLEND"));
        CHECK(!m.contains("emissiveTexture"));
        const size_t t = m["pbrMetallicRoughness"]["baseColorTexture"]["index"].get<size_t>();
        const json& image = g.doc["images"][g.doc["textures"][t]["source"].get<size_t>()];
        CHECK_EQ(image["name"].get<std::string>(), std::string("42_multiply"));
        const json& bv = g.doc["bufferViews"][image["bufferView"].get<size_t>()];
        int w = 0, h = 0, comp = 0;
        stbi_uc* px = stbi_load_from_memory(g.bin.data() + bv.value("byteOffset", size_t(0)),
                                            bv["byteLength"].get<int>(), &w, &h, &comp, 4);
        CHECK(px != nullptr && w == 4 && h == 1);
        std::vector<int> out(px, px + 16);
        stbi_image_free(px);
        return out;
    };
    CHECK(card(0x1919000) == (std::vector<int>{0, 0, 0, 0, 0, 0, 0, 127, 187, 62, 0, 205, 0, 0, 0, 255}));
    // Twice the product (DST_COLOR, SRC_COLOR): half grey is what changes nothing.
    CHECK(card(0x3939000) == (std::vector<int>{0, 0, 0, 0, 0, 0, 0, 0, 255, 165, 0, 155, 0, 0, 0, 255}));
    // Behind - colour (ONE, ONE, reverse subtract; no preset has it): black changes nothing.
    CHECK(card(0x22222000 | (uint64_t(2) << 31)) ==
          (std::vector<int>{0, 0, 0, 255, 0, 0, 0, 128, 0, 128, 191, 200, 0, 0, 0, 0}));
}

// Two flames, each with a see-through surface made here (no file id): each glows with its own picture. A lit one
// does not glow, and neither takes the glow of the diffuse, which it has not.
CM_TEST(exportgltf, baked_surfaces_glow_with_their_own_pictures) {
    ModelPreview model = make_effect_quad();
    auto unlit = std::make_shared<castlemist::extract::ShaderRecipe>();
    unlit->decoded = true;
    unlit->lighting.lit = false;
    auto lit = std::make_shared<castlemist::extract::ShaderRecipe>(*unlit);
    lit->lighting.lit = true;
    model.materials.resize(3, model.materials[0]);
    model.meshes.resize(3, model.meshes[0]);
    model.textures.clear();
    for (uint32_t i = 0; i < 3; ++i) {
        ModelTextureCPU t;
        t.width = t.height = 1;
        t.rgba = {uint8_t(i ? 0 : 255), 255, uint8_t(i ? 255 : 0), 200};
        model.textures.push_back(t);
        model.meshes[i].materialIndex = i;
        ModelMaterialCPU& m = model.materials[i];
        m.index = i;
        m.diffuseTex = -1;
        m.surfaceTex = int(i);
        m.recipe = i == 2 ? lit : unlit;
    }
    model.materials[1].hasRenderState = true;
    model.materials[1].renderState = 0x1919000;   // a multiply: its surface is its colour all the same
    const fs::path path = make_temp_dir("surfaces") / "flames.glb";
    CHECK(export_model_gltf(model, path.string()).ok);
    const ParsedGlb g = parse_glb(read_bytes(path));
    const json& mats = g.doc["materials"];
    const auto source = [&](const json& ref) { return g.doc["textures"][ref["index"].get<size_t>()]["source"].get<int>(); };
    CHECK(mats[0].contains("emissiveTexture") && mats[1].contains("emissiveTexture"));
    CHECK(source(mats[0]["emissiveTexture"]) != source(mats[1]["emissiveTexture"]));
    CHECK_FALSE(mats[2].contains("emissiveTexture"));
    CHECK(source(mats[0]["pbrMetallicRoughness"]["baseColorTexture"]) != source(mats[1]["pbrMetallicRoughness"]["baseColorTexture"]));
}

CM_TEST(exportgltf, embedded_images_are_named_after_their_file_id) {
    ModelPreview model = make_effect_quad();
    fs::path dir = make_temp_dir("names");
    fs::path glbPath = dir / "named.glb";
    CHECK(export_model_gltf(model, glbPath.string()).ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    CHECK_EQ(g.doc["images"][0]["name"].get<std::string>(), std::string("42"));
    CHECK_EQ(g.doc["images"][1]["name"].get<std::string>(), std::string("42_emissive"));

    model.textures[0].fileId = 0x20000009u;   // a bake's glow of material 9
    CHECK(export_model_gltf(model, glbPath.string()).ok);
    g = parse_glb(read_bytes(glbPath));
    CHECK_EQ(g.doc["images"][0]["name"].get<std::string>(), std::string("baked_glow_mat9"));
}

CM_TEST(exportgltf, skinning_weights_sum_to_vertex_count) {
    ModelPreview model = make_skinned_quad();
    fs::path dir = make_temp_dir("skin");
    fs::path glbPath = dir / "rig.glb";

    GltfExportResult result = export_model_gltf(model, glbPath.string());
    CHECK(result.ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    CHECK_EQ(g.doc["skins"].size(), size_t(1));
    CHECK_EQ(g.doc["skins"][0]["joints"].size(), size_t(2));

    // Find the mesh's WEIGHTS_0 accessor and sum it: every skinned vertex's
    // weights sum to 1 by construction (see make_skinned_quad), so the total
    // must equal the vertex count -- proof no weight was dropped or misrouted.
    const json& primitive = g.doc["meshes"][0]["primitives"][0];
    CHECK(primitive["attributes"].contains("WEIGHTS_0"));
    std::vector<double> weights = accessor_values(g, primitive["attributes"]["WEIGHTS_0"].get<int>());
    double total = 0.0;
    for (double v : weights) total += v;
    CHECK_NEAR(total, static_cast<double>(model.meshes[0].vertices.size()), 1e-3);

    // inverseBindMatrices should be GW2's own invWorld values verbatim
    // (column-major-flattened), not re-derived -- spot-check the child
    // joint's translation row lands at [12] after the transpose-flatten.
    std::vector<double> ibm = accessor_values(g, g.doc["skins"][0]["inverseBindMatrices"].get<int>());
    CHECK_EQ(ibm.size(), size_t(2 * 16));
    CHECK_NEAR(ibm[16 + 12], -1.0, 1e-6); // second joint's (child's) matrix, translation.x
}

CM_TEST(exportgltf, animation_bakes_expected_endpoints) {
    ModelPreview model = make_skinned_quad();
    fs::path dir = make_temp_dir("anim");
    fs::path glbPath = dir / "anim.glb";

    GltfExportOptions opts;
    opts.animFps = 30;
    GltfExportResult result = export_model_gltf(model, glbPath.string(), opts);
    CHECK(result.ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    CHECK_EQ(g.doc["animations"].size(), size_t(1));
    const json& anim = g.doc["animations"][0];

    int translationSampler = -1;
    for (const json& ch : anim["channels"]) {
        if (ch["target"]["path"] == "translation") { translationSampler = ch["sampler"].get<int>(); break; }
    }
    CHECK(translationSampler >= 0);
    int outputAcc = anim["samplers"][static_cast<size_t>(translationSampler)]["output"].get<int>();
    std::vector<double> values = accessor_values(g, outputAcc); // VEC3 per keyframe
    CHECK(!values.empty());
    CHECK_NEAR(values[0], 1.0, 1e-3);                      // first keyframe's X
    CHECK_NEAR(values[values.size() - 3], 2.0, 1e-3);      // last keyframe's X

    // The times say their first and last value: glTF asks for it, and strict readers refuse a file without.
    const int inputAcc = anim["samplers"][static_cast<size_t>(translationSampler)]["input"].get<int>();
    const std::vector<double> times = accessor_values(g, inputAcc);
    const json& input = g.doc["accessors"][static_cast<size_t>(inputAcc)];
    CHECK(!times.empty());
    CHECK(input.contains("min") && input["min"].size() == 1 && input["min"][0].get<double>() == times.front());
    CHECK(input.contains("max") && input["max"].size() == 1 && input["max"][0].get<double>() == times.back());
}

CM_TEST(exportgltf, root_rotation_and_scale_are_configurable) {
    ModelPreview model = make_static_quad();
    fs::path dir = make_temp_dir("rootxform");
    fs::path glbPath = dir / "quad.glb";
    GltfExportOptions opts;
    opts.rootRotation = kHangingRoot;
    opts.rootScale = 0.0254;  // GW2 inches -> metres
    GltfExportResult result = export_model_gltf(model, glbPath.string(), opts);
    CHECK(result.ok);

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json* root = nullptr;
    for (const json& node : g.doc["nodes"])
        if (node.value("name", std::string()) == "GW2_ZupToYup") root = &node;
    CHECK(root != nullptr);
    CHECK_NEAR((*root)["rotation"][0].get<double>(), -0.70710678, 1e-6);
    CHECK_NEAR((*root)["rotation"][3].get<double>(), 0.70710678, 1e-6);
    CHECK_NEAR((*root)["scale"][0].get<double>(), 0.0254, 1e-9);
    CHECK_NEAR((*root)["scale"][2].get<double>(), 0.0254, 1e-9);
}

// Plain model exports came out upside down. GW2's height is -Z and its models look
// along -Y: that must land on glTF's +Y (up) and +Z (front), the way characters stand.
CM_TEST(exportgltf, default_root_has_no_scale_and_stands_the_model_up) {
    ModelPreview model = make_static_quad();
    fs::path dir = make_temp_dir("rootdefault");
    fs::path glbPath = dir / "quad.glb";
    CHECK(export_model_gltf(model, glbPath.string()).ok);
    ParsedGlb g = parse_glb(read_bytes(glbPath));
    for (const json& node : g.doc["nodes"])
        if (node.value("name", std::string()) == "GW2_ZupToYup") {
            CHECK(!node.contains("scale"));
            const auto turned = [&](double x, double y, double z) {   // q v q*
                const double q[4] = {node["rotation"][0], node["rotation"][1], node["rotation"][2], node["rotation"][3]};
                const double t[3] = {2 * (q[1] * z - q[2] * y), 2 * (q[2] * x - q[0] * z), 2 * (q[0] * y - q[1] * x)};
                return std::array<double, 3>{x + q[3] * t[0] + q[1] * t[2] - q[2] * t[1], y + q[3] * t[1] + q[2] * t[0] - q[0] * t[2],
                                             z + q[3] * t[2] + q[0] * t[1] - q[1] * t[0]};
            };
            CHECK_NEAR(turned(0, 0, -1)[1], 1.0, 1e-6);
            CHECK_NEAR(turned(0, -1, 0)[2], 1.0, 1e-6);
        }
}

CM_TEST(exportgltf, generated_textures_are_never_merged) {
    // Two in-memory textures (fileId 0, e.g. a baked diffuse and normal atlas)
    // must stay two textures -- the normal map is not the diffuse.
    ModelPreview model = make_static_quad();
    model.textures[0].fileId = 0;
    ModelTextureCPU normal = model.textures[0];
    normal.rgba.assign(2 * 2 * 4, 128);
    normal.isNormal = true;
    model.textures.push_back(normal);
    model.materials[0].normalTex = 1;
    fs::path dir = make_temp_dir("gentex");
    fs::path glbPath = dir / "quad.glb";
    CHECK(export_model_gltf(model, glbPath.string()).ok);
    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json& mat = g.doc["materials"][0];
    CHECK(mat["pbrMetallicRoughness"]["baseColorTexture"]["index"].get<int>() !=
          mat["normalTexture"]["index"].get<int>());
}

CM_TEST(exportgltf, morph_targets_export_as_named_shape_keys) {
    ModelPreview model = make_static_quad();
    MorphTargetCPU t;
    t.name = "Jaw Width+";
    t.delta.assign(model.meshes[0].vertices.size() * 3, 0.0f);
    t.delta[0] = 0.5f;
    t.weight = 0.25f;
    model.meshes[0].morphs.push_back(t);
    fs::path dir = make_temp_dir("morphs");
    fs::path glbPath = dir / "quad.glb";
    CHECK(export_model_gltf(model, glbPath.string()).ok);
    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json& mesh = g.doc["meshes"][0];
    CHECK_EQ(mesh["primitives"][0]["targets"].size(), size_t{1});
    CHECK(mesh["primitives"][0]["targets"][0].contains("POSITION"));
    CHECK_EQ(mesh["extras"]["targetNames"][0].get<std::string>(), std::string("Jaw Width+"));
    CHECK_NEAR(mesh["weights"][0].get<double>(), 0.25, 1e-6);
}

namespace {

// A 1x1-chunk terrain (3x3 samples, flat at map z = -5, i.e. 5 up), one prop
// whose model loaded, one whose model did not, and one collision instance.
castlemist::world::WorldScene make_world() {
    castlemist::world::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    castlemist::world::TerrainChunk c;
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 10; c.rect[3] = 10;
    c.samples = 3;
    c.heights.assign(9, -5.0f);
    s.terrain.chunks.push_back(c);

    s.models = {{100}, {200}};
    castlemist::world::PropInstance p;
    p.model = 0;
    const float m[16] = {2,0,0,0, 0,2,0,0, 0,0,2,0, 3,4,5,1};
    std::copy(m, m + 16, p.world);
    s.props.push_back(p);
    p.model = 1;
    s.props.push_back(p);

    castlemist::world::CollisionMesh hull;
    hull.verts = {0,0,0, 1,0,0, 0,1,0};
    hull.indices = {0, 1, 2};
    s.collision.meshes.push_back(hull);
    castlemist::world::CollisionInstance ci;
    const float id[16] = {1,0,0,0, 0,1,0,0, 0,0,-1,0, 0,0,0,1};
    std::copy(id, id + 16, ci.world);
    ci.group = "obs";
    s.collision.instances.push_back(ci);
    return s;
}

const json* find_node(const ParsedGlb& g, const std::string& name) {
    for (const json& n : g.doc["nodes"])
        if (n.value("name", std::string()) == name) return &n;
    return nullptr;
}

} // namespace

CM_TEST(exportgltf, world_export_root_maps_map_space_to_gltf) {
    // Map (x, y, z) -> glTF (x, -z, -y): east stays +X, up (-Z) becomes +Y,
    // north (+Y) becomes -Z. Negative determinant: the handedness change.
    std::array<float, 16> r = map_to_gltf_root(1.0);
    auto apply = [&](float x, float y, float z, int row) { return r[row] * x + r[4 + row] * y + r[8 + row] * z; };
    CHECK_NEAR(apply(1, 0, 0, 0), 1.0, 1e-6);
    CHECK_NEAR(apply(0, 0, -1, 1), 1.0, 1e-6);   // up
    CHECK_NEAR(apply(0, 1, 0, 2), -1.0, 1e-6);   // north
    std::array<float, 16> half = map_to_gltf_root(0.5);
    CHECK_NEAR(half[0], 0.5, 1e-6);
    CHECK_NEAR(half[9], -0.5, 1e-6);
}

CM_TEST(exportgltf, world_export_writes_terrain_props_and_skips_unloaded) {
    castlemist::world::WorldScene s = make_world();
    std::vector<std::shared_ptr<ModelPreview>> models = {std::make_shared<ModelPreview>(make_static_quad()), nullptr};
    fs::path glbPath = make_temp_dir("world") / "map.glb";
    WorldExportReport rep = export_world_gltf(s, models, glbPath.string());
    CHECK(rep.ok);
    CHECK_EQ(rep.terrainChunks, size_t(1));
    CHECK_EQ(rep.propsWritten, size_t(1));
    CHECK_EQ(rep.propsSkipped, size_t(1));
    CHECK_EQ(rep.modelsWritten, size_t(1));
    CHECK_EQ(rep.collisionInstances, size_t(0));  // off by default

    ParsedGlb g = parse_glb(read_bytes(glbPath));
    const json* root = find_node(g, "GW2_MapToGltf");
    CHECK(root != nullptr);
    CHECK_EQ((*root)["children"].size(), size_t(2));  // Terrain, Props
    CHECK(find_node(g, "Collision") == nullptr);

    // The prop carries PropInstance::world unchanged (both column-major).
    const json* prop = find_node(g, "prop0_100");
    CHECK(prop != nullptr);
    CHECK_NEAR((*prop)["matrix"][0].get<double>(), 2.0, 1e-6);
    CHECK_NEAR((*prop)["matrix"][12].get<double>(), 3.0, 1e-6);
    CHECK_NEAR((*prop)["matrix"][14].get<double>(), 5.0, 1e-6);

    // Terrain: 9 vertices, 8 triangles, flat ground's normal is map up (-Z).
    const json* chunk = find_node(g, "chunk_0_0");
    CHECK(chunk != nullptr);
    const json& prim = g.doc["meshes"][(*chunk)["mesh"].get<size_t>()]["primitives"][0];
    std::vector<double> pos = accessor_values(g, prim["attributes"]["POSITION"].get<int>());
    std::vector<double> nrm = accessor_values(g, prim["attributes"]["NORMAL"].get<int>());
    std::vector<double> uv = accessor_values(g, prim["attributes"]["TEXCOORD_0"].get<int>());
    std::vector<double> idx = accessor_values(g, prim["indices"].get<int>());
    CHECK_EQ(pos.size(), size_t(27));
    CHECK_EQ(idx.size(), size_t(24));
    CHECK_NEAR(nrm[2], -1.0, 1e-6);
    // Row 0 is the north edge (y = rect[3]) with v = 0 there.
    CHECK_NEAR(pos[1], 10.0, 1e-6);
    CHECK_NEAR(uv[1], 0.0, 1e-6);
    CHECK_NEAR(uv[uv.size() - 1], 1.0, 1e-6);
    // Every triangle's map-space cross product points up (-Z): outward.
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        auto P = [&](size_t k, int c) { return pos[static_cast<size_t>(idx[t + k]) * 3 + c]; };
        double ax = P(1, 0) - P(0, 0), ay = P(1, 1) - P(0, 1);
        double bx = P(2, 0) - P(0, 0), by = P(2, 1) - P(0, 1);
        CHECK(ax * by - ay * bx < 0);
    }
}

CM_TEST(exportgltf, world_export_collision_and_empty_scene) {
    castlemist::world::WorldScene s = make_world();
    WorldExportOptions opt;
    opt.terrain = false;
    opt.props = false;
    opt.collision = true;
    fs::path dir = make_temp_dir("world_coll");
    WorldExportReport rep = export_world_gltf(s, {}, (dir / "c.glb").string(), opt);
    CHECK(rep.ok);
    CHECK_EQ(rep.collisionInstances, size_t(1));
    ParsedGlb g = parse_glb(read_bytes(dir / "c.glb"));
    const json* inst = find_node(g, "obs_0");
    CHECK(inst != nullptr);
    CHECK_NEAR((*inst)["matrix"][10].get<double>(), -1.0, 1e-6);

    castlemist::world::WorldScene empty;
    WorldExportReport none = export_world_gltf(empty, {}, (dir / "e.glb").string());
    CHECK(!none.ok);
    CHECK(!fs::exists(dir / "e.glb"));
}

CM_TEST(exportgltf, vertex_colours_only_when_asked) {
    // GW2's fx-flow (2591650) reads its parameters from the vertex colour; the world
    // export writes it as COLOR_0, other exports leave it out (viewers tint by it).
    ModelPreview model = make_static_quad();
    model.meshes[0].hasColor = true;
    for (GVertex& v : model.meshes[0].vertices) {
        v.col[0] = 255; v.col[1] = 51; v.col[2] = 204; v.col[3] = 102;
    }
    fs::path dir = make_temp_dir("vcol");

    fs::path plain = dir / "plain.glb";
    CHECK(export_model_gltf(model, plain.string()).ok);
    ParsedGlb a = parse_glb(read_bytes(plain));
    CHECK(!a.doc["meshes"][0]["primitives"][0]["attributes"].contains("COLOR_0"));

    GltfExportOptions opts;
    opts.vertexColors = true;
    fs::path coloured = dir / "coloured.glb";
    CHECK(export_model_gltf(model, coloured.string(), opts).ok);
    ParsedGlb b = parse_glb(read_bytes(coloured));
    const json& attrs = b.doc["meshes"][0]["primitives"][0]["attributes"];
    CHECK(attrs.contains("COLOR_0"));
    if (attrs.contains("COLOR_0")) {
        std::vector<double> c = accessor_values(b, attrs["COLOR_0"].get<int>());
        CHECK_EQ(c.size(), model.meshes[0].vertices.size() * 4);
        CHECK_NEAR(c[1], 0.2, 1e-6);
        CHECK_NEAR(c[3], 0.4, 1e-6);
    }
}

// R19 M2: every clip frame grid is sized through export_frame_count, which bounds
// the count before it becomes an int or an allocation, and leaves in-range grids
// exactly as they were.
CM_TEST(gltf_frames, export_frame_count_is_bounded) {
    CHECK_EQ(export_frame_count(0.0), size_t{1});
    CHECK_EQ(export_frame_count(-0.0), size_t{1});
    CHECK_EQ(export_frame_count(29.0), size_t{30});
    CHECK_EQ(export_frame_count(std::nan("")), size_t{0});
    CHECK_EQ(export_frame_count(INFINITY), size_t{0});
    CHECK_EQ(export_frame_count(-1.0), size_t{0});
    CHECK_EQ(export_frame_count(static_cast<double>(kMaxExportFrames - 1)), kMaxExportFrames);
    CHECK_EQ(export_frame_count(static_cast<double>(kMaxExportFrames)), size_t{0});
    CHECK_EQ(export_frame_count(1e300), size_t{0});
    // The decoder's longest clip at the top rate still exports.
    CHECK(export_frame_count(std::ceil(static_cast<double>(castlemist::granny::kMaxClipDuration) * kMaxExportFps)) > 0);
    // animation_sample_times: unchanged in range, and no int overflow or huge
    // allocation for a duration or rate outside it.
    CHECK_EQ(animation_sample_times(1.0f, 30).size(), size_t{31});
    CHECK_EQ(animation_sample_times(castlemist::granny::kMaxClipDuration, 30).size(), size_t{3600 * 30 + 1});
    const std::vector<float> zero{0.0f};
    CHECK(animation_sample_times(INFINITY, 30) == zero);
    CHECK(animation_sample_times(3e38f, 30) == zero);
    CHECK(animation_sample_times(1e9f, 30) == zero);
    CHECK(animation_sample_times(2.0f, 2147483647) == zero);
}

// Past 4 GB the 32-bit sizes in the file wrapped, and a broken .glb was written as a success.
CM_TEST(gltf_writer, a_file_past_4_gb_is_refused) {
    using castlemist::exportgltf::glb_size_error;
    CHECK(glb_size_error(100, 0).empty());
    CHECK(glb_size_error(100, UINT32_MAX - 128).empty());        // 12 + 8 + 100 + 8 + bin = exactly 2^32 - 1
    CHECK(!glb_size_error(100, UINT32_MAX - 127ull).empty());
    CHECK(glb_size_error(100, 7ull << 30).find("7168 MB") != std::string::npos);
}

namespace {

using M44 = std::array<double, 16>;   // column-major, as glTF writes a matrix

M44 mul(const M44& a, const M44& b) {
    M44 r{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t i = 0; i < 4; ++i)
            for (size_t k = 0; k < 4; ++k) r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
    return r;
}

std::array<double, 3> apply(const M44& m, const double* v, double w) {
    std::array<double, 3> r{};
    for (size_t i = 0; i < 3; ++i) r[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i] * w;
    return r;
}

/// The first mesh of a skinned .glb as a viewer shows it at key `key` of its first clip (-1 = at rest):
/// world positions with the first shape key at `shape`, world normals and bitangents, and the triangles.
struct Shown {
    std::vector<std::array<double, 3>> pos, nrm, bitangent;
    std::vector<uint32_t> idx;
    std::map<std::string, std::array<double, 3>> joints;
};

Shown show_glb(const ParsedGlb& g, int key, double shape) {
    json nodes = g.doc["nodes"];
    if (key >= 0)
        for (const json& ch : g.doc["animations"][0]["channels"]) {
            const json& smp = g.doc["animations"][0]["samplers"][ch["sampler"].get<size_t>()];
            const std::vector<double> v = accessor_values(g, smp["output"].get<int>());
            const std::string path = ch["target"]["path"];
            const size_t n = path == "rotation" ? 4 : 3;
            nodes[ch["target"]["node"].get<size_t>()][path] =
                std::vector<double>(v.begin() + static_cast<std::ptrdiff_t>(n) * key, v.begin() + static_cast<std::ptrdiff_t>(n) * (key + 1));
        }
    std::vector<M44> world(nodes.size());
    const std::function<void(size_t, const M44&)> walk = [&](size_t i, const M44& parent) {
        const json& n = nodes[i];
        M44 m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (n.contains("matrix")) m = n["matrix"].get<M44>();
        else {
            const auto t = n.value("translation", std::vector<double>{0, 0, 0}), s = n.value("scale", std::vector<double>{1, 1, 1});
            const auto q = n.value("rotation", std::vector<double>{0, 0, 0, 1});
            const double x = q[0], y = q[1], z = q[2], w = q[3];
            m = {s[0] * (1 - 2 * (y * y + z * z)), s[0] * 2 * (x * y + z * w), s[0] * 2 * (x * z - y * w), 0,
                 s[1] * 2 * (x * y - z * w), s[1] * (1 - 2 * (x * x + z * z)), s[1] * 2 * (y * z + x * w), 0,
                 s[2] * 2 * (x * z + y * w), s[2] * 2 * (y * z - x * w), s[2] * (1 - 2 * (x * x + y * y)), 0,
                 t[0], t[1], t[2], 1};
        }
        world[i] = mul(parent, m);
        for (const json& c : n.value("children", json::array())) walk(c.get<size_t>(), world[i]);
    };
    for (const json& r : g.doc["scenes"][0]["nodes"]) walk(r.get<size_t>(), {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});

    Shown out;
    const json& skin = g.doc["skins"][0];
    const std::vector<double> ibm = accessor_values(g, skin["inverseBindMatrices"].get<int>());
    std::vector<M44> bone;
    for (size_t j = 0; j < skin["joints"].size(); ++j) {
        const size_t node = skin["joints"][j].get<size_t>();
        M44 inv;
        std::copy_n(ibm.begin() + static_cast<std::ptrdiff_t>(j * 16), 16, inv.begin());
        bone.push_back(mul(world[node], inv));
        out.joints[nodes[node]["name"].get<std::string>()] = {world[node][12], world[node][13], world[node][14]};
    }
    const json& prim = g.doc["meshes"][0]["primitives"][0];
    const auto attr = [&](const char* name) { return accessor_values(g, prim["attributes"][name].get<int>()); };
    const std::vector<double> p = attr("POSITION"), n = attr("NORMAL"), t = attr("TANGENT"), js = attr("JOINTS_0"), ws = attr("WEIGHTS_0");
    const std::vector<double> d = accessor_values(g, prim["targets"][0]["POSITION"].get<int>());
    for (size_t v = 0; v * 3 < p.size(); ++v) {
        M44 m{};
        for (size_t k = 0; k < 4; ++k)
            for (size_t e = 0; e < 16; ++e) m[e] += ws[v * 4 + k] * bone[static_cast<size_t>(js[v * 4 + k])][e];
        const double q[3] = {p[v * 3] + shape * d[v * 3], p[v * 3 + 1] + shape * d[v * 3 + 1], p[v * 3 + 2] + shape * d[v * 3 + 2]};
        // A reader builds the bitangent in the mesh's own space; a mirroring matrix then carries it along.
        const double b[3] = {t[v * 4 + 3] * (n[v * 3 + 1] * t[v * 4 + 2] - n[v * 3 + 2] * t[v * 4 + 1]),
                             t[v * 4 + 3] * (n[v * 3 + 2] * t[v * 4] - n[v * 3] * t[v * 4 + 2]),
                             t[v * 4 + 3] * (n[v * 3] * t[v * 4 + 1] - n[v * 3 + 1] * t[v * 4])};
        out.pos.push_back(apply(m, q, 1));
        out.nrm.push_back(apply(m, &n[v * 3], 0));
        out.bitangent.push_back(apply(m, b, 0));
    }
    for (const double i : accessor_values(g, prim["indices"].get<int>())) out.idx.push_back(static_cast<uint32_t>(i));
    return out;
}

} // namespace

// GW2's data is left-handed, so a plain model came out as a mirror image. `unmirror` must put every
// point where the world export's reflecting root puts it (that one is right already), at rest, in a clip and
// with a shape key, with faces turned the right way out -- and by data alone: the root stays a pure rotation.
CM_TEST(exportgltf, unmirror_writes_the_model_the_right_way_round) {
    ModelPreview model = make_skinned_quad();
    ModelMeshCPU& mesh = model.meshes[0];
    // Lopsided on every axis, so no turn can make up for a mirror image.
    mesh.vertices[1].pz = 0.5f;
    mesh.vertices[2].px = 1.7f;
    MorphTargetCPU morph;
    morph.name = "Smile";
    morph.delta = {0.25f, 0, 0, 0, 0.5f, 0, 0.125f, 0, 1, 0, 0, 0};
    mesh.morphs = {morph};
    // The child turns about all three axes and slides sideways.
    const float q[4] = {0.18257419f, 0.36514837f, 0.54772256f, 0.73029674f};
    castlemist::granny::Track& track = model.animClips[0].tracks[0];
    track.pos.controls = {1, 0, 0, 2, 0.5f, 0.25f};
    track.ori.fmt = castlemist::granny::F_K32fC32f;
    track.ori.dim = 4;
    track.ori.knots = {0.0f, 1.0f};
    track.ori.controls = {0, 0, 0, 1, q[0], q[1], q[2], q[3]};

    const auto write = [&](bool unmirror, bool world) {
        std::vector<uint8_t> glb;
        GltfExportOptions opts;
        opts.glbBytes = &glb;
        opts.unmirror = unmirror;
        if (world) opts.rootMatrix = map_to_gltf_root(1.0);
        CHECK(export_model_gltf(model, "unmirror.glb", opts).ok);
        return parse_glb(glb);
    };
    const ParsedGlb fixed = write(true, false), world = write(false, true), plain = write(false, false);
    for (const json& n : fixed.doc["nodes"])
        if (n.value("name", std::string()) == "GW2_ZupToYup") CHECK(!n.contains("scale") && !n.contains("matrix"));

    const int last = fixed.doc["accessors"][fixed.doc["animations"][0]["samplers"][0]["input"].get<size_t>()]["count"].get<int>() - 1;
    bool plain_differs = false;
    for (const int key : {-1, 0, last})
        for (const double shape : {0.0, 1.0}) {
            const Shown a = show_glb(fixed, key, shape), b = show_glb(world, key, shape), c = show_glb(plain, key, shape);
            CHECK_EQ(a.pos.size(), size_t{4});
            for (size_t v = 0; v < a.pos.size(); ++v)
                for (size_t k = 0; k < 3; ++k) {
                    CHECK_NEAR(a.pos[v][k], b.pos[v][k], 1e-5);
                    CHECK_NEAR(a.nrm[v][k], b.nrm[v][k], 1e-5);
                    CHECK_NEAR(a.bitangent[v][k], b.bitangent[v][k], 1e-5);
                    plain_differs |= std::fabs(c.pos[v][k] - b.pos[v][k]) > 0.1;
                }
            for (const auto& [name, at] : a.joints)
                for (size_t k = 0; k < 3; ++k) CHECK_NEAR(at[k], b.joints.at(name)[k], 1e-5);
        }
    CHECK(plain_differs);
    // Under the reflecting root a reader flips the winding itself (glTF 3.7.4); here the data has it.
    const Shown a = show_glb(fixed, -1, 0), b = show_glb(world, -1, 0);
    CHECK_EQ(a.idx.size(), b.idx.size());
    for (size_t i = 0; i + 2 < a.idx.size(); i += 3) {
        CHECK_EQ(a.idx[i], b.idx[i]);
        CHECK_EQ(a.idx[i + 1], b.idx[i + 2]);
        CHECK_EQ(a.idx[i + 2], b.idx[i + 1]);
    }
    CHECK_EQ(model.meshes[0].vertices[2].px, 1.7f);   // the caller's model is not touched
}

// The side file keeps GW2's own coordinates, as the world export's: the same reader places the same effects.
CM_TEST(exportgltf, unmirror_leaves_the_particle_side_file_alone) {
    ModelPreview model = make_quad_with_effects();
    const ModelPreview rig = make_skinned_quad();
    model.joints = rig.joints;
    model.joints[1].invWorld[1] = 0.5f;
    model.clouds[0].boneJoint = 1;
    const fs::path dir = make_temp_dir("unmirror_fx");
    fs::create_directories(dir / "a");
    fs::create_directories(dir / "b");
    GltfExportOptions opts;
    opts.unmirror = true;
    const GltfExportResult a = export_model_gltf(model, (dir / "a" / "fx.glb").string(), opts);
    opts = {};
    opts.rootMatrix = map_to_gltf_root(1.0);
    const GltfExportResult b = export_model_gltf(model, (dir / "b" / "fx.glb").string(), opts);
    CHECK(a.ok && b.ok);
    CHECK(!read_bytes(a.particlesJsonPath).empty());
    CHECK(read_bytes(a.particlesJsonPath) == read_bytes(b.particlesJsonPath));
}
