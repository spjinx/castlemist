/// @file
/// @brief The clip-rebase report's R11 fields (a singular new parent, non-finite values, the
///        linear residual) and the warning's path through the assembler's last steps
///        (finish_combined_character, as assemble_character runs them), data-free on small rigs
///        and the synthetic humanoid of test_ripper_clip_rebase.cpp.

#include "test_framework.h"

#include "research_synthetic.h"

#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/clip_rebase.h"

#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace tr = castlemist::test_research;
namespace gr = castlemist::granny;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

ModelJoint joint(const char* name, int parent, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.localPos[0] = x, j.localPos[1] = y, j.localPos[2] = z;
    return j;
}

gr::Track track(const ModelJoint& j, std::array<float, 3> scale = {1, 1, 1}) {
    gr::Track t;
    t.name = j.name;
    t.pos = tr::const_curve({j.localPos[0], j.localPos[1], j.localPos[2]});
    t.ori = tr::const_curve({j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]});
    t.sca = tr::const_curve({scale[0], 0, 0, 0, scale[1], 0, 0, 0, scale[2]});
    return t;
}

ModelPreview rig(std::vector<ModelJoint> joints, std::vector<gr::Track> tracks) {
    ModelPreview mp;
    mp.joints = std::move(joints);
    gr::Anim a;
    a.valid = true;
    a.name = "clip";
    a.duration = 1.0f;
    a.tracks = std::move(tracks);
    mp.animClips = {a};
    mp.hasAnimation = true;
    return mp;
}

// The synthetic humanoid: tr's research model is not foldable, so build a small one here -- a
// root, Hips (bone:COG), Spine01 > Spine02 (folded) > Spine03, skinned, with one moving clip.
ModelPreview spine(bool shear) {
    struct J {
        const char* name;
        int parent;
        float pos[3];
        double deg;
    };
    const J js[] = {{"bone:root", -1, {0, 0, 0}, 0},       {"bone:COG", 0, {0, 0, -38}, 5},
                    {"bone:Spine01", 1, {0, 0, -4}, -5},   {"bone:Spine02", 2, {0, 0.3f, -5}, 8},
                    {"bone:Spine03", 3, {0, 0, -6}, 12},   {"bone:Neck01", 4, {0, 0, -8}, -10},
                    {"bone:Head", 5, {0, 0, -4}, 4}};
    ModelPreview mp;
    std::vector<tr::M4> worlds;
    for (const J& x : js) {
        ModelJoint j = joint(x.name, x.parent, x.pos[0], x.pos[1], x.pos[2]);
        tr::quat_axis_angle(j.localQuat, 1, 0, 0, x.deg);
        const tr::M4 l = tr::m4_local(j.localPos, j.localQuat);
        worlds.push_back(x.parent < 0 ? l : tr::m4_mul(l, worlds[static_cast<size_t>(x.parent)]));
        const tr::M4 inv = tr::m4_rigid_inverse(worlds.back());
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv[static_cast<size_t>(k)]);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(worlds.back()[12 + static_cast<size_t>(k)]);
        mp.joints.push_back(j);
    }
    for (uint32_t j : {1u, 3u, 4u, 6u}) mp.meshes.push_back(tr::syn_box(worlds, j, 1.5, "Body"));
    mp.textures.push_back(tr::syn_texture(1001, 200, 150, 120, false));
    ModelMaterialCPU mat;
    mat.index = 0;
    mat.materialFile = 5001;
    mat.materialName = "CharacterAtlas";
    mat.diffuseTex = 0;
    mp.materials.push_back(mat);
    gr::Anim move;
    move.valid = true;
    move.name = "move";
    move.duration = 0.95f;
    gr::Track s2 = track(mp.joints[3]);  // Spine02 turns about Y while the clip runs
    std::vector<float> ctl;
    for (double deg : {0.0, 20.0}) {
        float q[4];
        tr::quat_axis_angle(q, 0, 1, 0, deg);
        ctl.insert(ctl.end(), q, q + 4);
    }
    s2.ori.degree = 1;
    s2.ori.knots = {0.0f, 0.95f};
    s2.ori.controls = ctl;
    if (shear) s2.sca = tr::const_curve({1, 0, 0, 0, 1.6f, 0, 0, 0, 1});  // under a turned Spine03: a shear
    move.tracks.push_back(s2);
    mp.animClips = {move};
    mp.animClipTokens = {7};
    mp.animationTokens = mp.animClipTokens;
    mp.animClipBank = {0};
    mp.animClipMoveSpeed = {0.0f};
    mp.hasAnimation = true;
    return mp;
}

AssemblyReport finish(const ModelPreview& m, const char* name, std::vector<std::string> changes) {
    AssemblyReport rep;
    for (size_t i = 0; i < m.animClips.size(); ++i) rep.clips.push_back({m.animClips[i].name, m.animClips[i].duration, m.animClipTokens[i]});
    AssemblyOptions opt;
    opt.animations = true;
    opt.vrchat = true;
    const fs::path dir = fs::temp_directory_path() / "cm_test_clip_rebase_warning" / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    finish_combined_character(m, (dir / "avatar.glb").string(), opt, std::move(changes), rep);
    return rep;
}

size_t naming(const AssemblyReport& r, const std::string& what) {
    size_t n = 0;
    for (const std::string& w : r.warnings) n += w.find(what) != std::string::npos;
    return n;
}

} // namespace

// R11-3: a new parent whose own side must be inverted (a sibling branch, not an ancestor) and has a
// zero scale cannot give the joint a local: reported as singular, never written non-finite.
CM_TEST(clip_rebase_report, a_singular_new_parent_is_reported_and_stays_finite) {
    const std::vector<ModelJoint> joints = {joint("root", -1, 0, 0, 0), joint("arm", 0, 1, 0, 0), joint("hand", 1, 0, 1, 0),
                                            joint("other", 0, 0, 5, 0)};
    const ModelPreview authored = rig(joints, {track(joints[3], {0, 1, 1})});
    ModelPreview m = rig({joints[0], joints[3], joints[2]}, authored.animClips[0].tracks);
    m.joints[2].parent = 1;  // the hand now hangs from "other"
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.singular > 0);
    CHECK_FALSE(r.non_finite);
    CHECK_FALSE(r.holds());
    for (const gr::Track& t : m.animClips[0].tracks)
        for (const gr::Curve* c : {&t.pos, &t.ori, &t.sca})
            for (float v : c->controls) CHECK(std::isfinite(v));
}

// R11-1: the report names what failed: the linear residual for a sign the old angle check missed,
// non_finite for a NaN.
CM_TEST(clip_rebase_report, the_linear_residual_and_non_finite_values_are_reported) {
    std::vector<ModelJoint> joints = {joint("root", -1, 0, 0, 0), joint("fold", 0, 0, 0, 0), joint("leaf", 1, 0, 0, 0)};
    tr::quat_axis_angle(joints[1].localQuat, 0, 0, 1, -45);
    tr::quat_axis_angle(joints[2].localQuat, 0, 0, 1, 45);
    const ModelPreview authored = rig(joints, {track(joints[1], {2, 1, 1})});
    ModelPreview m = rig({joints[0], joints[2]}, authored.animClips[0].tracks);
    m.joints[1].parent = 0;
    ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK(r.max_linear_error > kClipRebaseLinearTolerance);
    CHECK_FALSE(r.non_finite);

    gr::Track bad = track(joints[1]);
    bad.ori = tr::const_curve({0, 0, NAN, 1});
    const ModelPreview nan_authored = rig(joints, {bad});
    m = rig({joints[0], joints[2]}, nan_authored.animClips[0].tracks);
    m.joints[1].parent = 0;
    r = rebase_clips(m, nan_authored.joints);
    CHECK(r.non_finite);
    CHECK_FALSE(r.holds());
}

// R11-7: a pose the rebase cannot carry reaches the export's report as exactly one warning, through
// the same last steps assemble_character runs (the VRChat fold, the warning, the .glb); a change
// noted earlier (the physique) is named in that same one warning; nothing failed, nothing warns.
CM_TEST(clip_rebase_report, an_unrepresentable_pose_reaches_the_report_as_one_warning) {
    AssemblyReport r = finish(spine(true), "shear", {});
    CHECK_EQ(r.error, std::string());
    CHECK(r.ok);
    CHECK_EQ(r.warnings.size(), size_t{1});
    CHECK_EQ(naming(r, "VRChat joint folding"), size_t{1});
    CHECK_EQ(naming(r, "T05-F01"), size_t{1});
    {  // and the .glb still carries the clip
        std::ifstream f(fs::temp_directory_path() / "cm_test_clip_rebase_warning" / "shear" / "avatar.glb", std::ios::binary);
        const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(b.size() > 20);
        uint32_t jlen = 0;
        std::memcpy(&jlen, b.data() + 12, 4);
        const json j = json::parse(std::string(b.begin() + 20, b.begin() + 20 + jlen));
        CHECK(j.contains("animations"));
        if (!j.contains("animations")) return;
        CHECK_EQ(j["animations"].size(), size_t{1});
        CHECK_EQ(j["animations"][0]["name"].get<std::string>(), std::string("move"));
    }

    r = finish(spine(false), "physique", {"the physique"});
    CHECK(r.ok);
    CHECK_EQ(r.warnings.size(), size_t{1});
    CHECK_EQ(naming(r, "the physique changed"), size_t{1});
    CHECK_EQ(naming(r, "VRChat"), size_t{0});

    r = finish(spine(false), "clean", {});
    CHECK(r.ok);
    CHECK(r.warnings.empty());
}

// A prune alone changes no joint's relation to its parent, but its tracks are still counted.
CM_TEST(clip_rebase_report, a_prune_alone_counts_its_orphaned_tracks) {
    const std::vector<ModelJoint> joints = {joint("root", -1, 0, 0, 0), joint("kept", 0, 1, 0, 0), joint("gone", 0, 0, 1, 0)};
    const ModelPreview authored = rig(joints, {track(joints[1]), track(joints[2])});
    ModelPreview m = rig({joints[0], joints[1]}, authored.animClips[0].tracks);
    const ClipRebaseReport r = rebase_clips(m, authored.joints);
    CHECK_EQ(r.orphaned, size_t{1});
    CHECK_EQ(r.clips, size_t{0});
    CHECK(r.holds());
}
