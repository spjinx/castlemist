/// @file
/// @brief Tests for merging models onto one skeleton and attaching weapons
///        (ripper/skeleton_merge.h), on small hand-built ModelPreviews.

#include "test_framework.h"

#include "castlemist/extract/back_item.h"
#include "castlemist/ripper/skeleton_merge.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/thumbnail.h"
#include "internal.h"

#include <array>
#include <string>

using namespace castlemist::ripper;

namespace {

// A joint at world translation (x,y,z): row-vector invWorld = translate(-x,-y,-z).
ModelJoint joint(const char* name, int parent, float x, float y, float z) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    j.pos[0] = x; j.pos[1] = y; j.pos[2] = z;
    j.invWorld[12] = -x; j.invWorld[13] = -y; j.invWorld[14] = -z;
    return j;
}

GVertex vertex(float x, float y, float z, uint32_t bone) {
    GVertex v{};
    v.px = x; v.py = y; v.pz = z;
    v.nx = 0; v.ny = 0; v.nz = 1;
    v.bidx[0] = bone;
    v.bwt[0] = 1;
    return v;
}

ModelPreview model_with(std::vector<ModelJoint> joints, std::vector<GVertex> verts) {
    ModelPreview m;
    m.joints = std::move(joints);
    ModelMeshCPU mesh;
    mesh.vertices = std::move(verts);
    mesh.indices = {0, 0, 0};
    mesh.hasSkin = true;
    mesh.materialIndex = 0;
    m.meshes.push_back(mesh);
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    m.materials.push_back(mat);
    ModelTextureCPU tex;
    tex.width = tex.height = 1;
    tex.rgba = {1, 2, 3, 4};
    m.textures.push_back(tex);
    return m;
}

} // namespace

CM_TEST(skeleton, merge_remaps_bones_by_name) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Spine01", 0, 0, 0, 5)},
                                   {vertex(0, 0, 0, 1)});
    // The coat lists the same bones in another order.
    ModelPreview coat = model_with({joint("bone:Spine01", 1, 0, 0, 5), joint("bone:root", -1, 0, 0, 0)},
                                   {vertex(1, 1, 1, 0)});  // bound to its bone 0 = Spine01
    size_t first = merge_into(body, coat);
    CHECK_EQ(first, size_t{1});
    CHECK_EQ(body.meshes.size(), size_t{2});
    CHECK_EQ(body.joints.size(), size_t{2});
    CHECK_EQ(body.meshes[1].vertices[0].bidx[0], 1u);   // Spine01 in the body's numbering
    CHECK_EQ(body.meshes[1].materialIndex, 1u);         // materials appended
    CHECK_EQ(body.materials[1].diffuseTex, 1);          // textures appended
    CHECK_EQ(body.textures.size(), size_t{2});
}

CM_TEST(skeleton, merge_shifts_every_texture_index_of_the_appended_materials) {
    // Body: two textured materials. Hair after it: its own diffuse, normal, glow and metal map (self-textured,
    // glowing sylvari hair). Every index must land on the hair's own textures, not the body's.
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0)}, {vertex(0, 0, 0, 0)});
    body.textures.push_back(body.textures[0]);
    ModelMaterialCPU second;
    second.diffuseTex = 1;
    body.materials.push_back(second);
    ModelPreview hair = model_with({joint("bone:root", -1, 0, 0, 0)}, {vertex(0, 0, 1, 0)});
    hair.textures[0].rgba = {10, 20, 30, 255};    // diffuse
    ModelTextureCPU normal = hair.textures[0];
    normal.rgba = {128, 128, 255, 255};
    ModelTextureCPU glow = hair.textures[0];
    glow.rgba = {0, 200, 0, 255};
    ModelTextureCPU metal = hair.textures[0];
    metal.rgba = {0, 90, 0, 255};
    hair.textures.push_back(normal);
    hair.textures.push_back(glow);
    hair.textures.push_back(metal);
    hair.materials[0].normalTex = 1;
    hair.materials[0].emissiveTex = 2;
    hair.materials[0].metalRoughTex = 3;

    merge_into(body, hair);
    CHECK_EQ(body.materials.size(), size_t{3});
    const ModelMaterialCPU& m = body.materials[2];
    CHECK_EQ(m.diffuseTex, 2);
    CHECK_EQ(m.normalTex, 3);
    CHECK_EQ(m.emissiveTex, 4);
    CHECK_EQ(m.metalRoughTex, 5);
    CHECK(body.textures[static_cast<size_t>(m.emissiveTex)].rgba == glow.rgba);

    // The preview's glow then lights the hair with its own glow: 10+0, 20+200, 30+0.
    CHECK_EQ(glow_into_diffuse(body), 1);
    const ModelTextureCPU& lit = body.textures[static_cast<size_t>(body.materials[2].diffuseTex)];
    CHECK_EQ(lit.rgba.size(), size_t{4});
    CHECK_EQ(int(lit.rgba[0]), 10);
    CHECK_EQ(int(lit.rgba[1]), 220);
    CHECK_EQ(int(lit.rgba[2]), 30);
}

CM_TEST(skeleton, merge_appends_missing_joints_under_their_named_parent) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Spine03", 0, 0, 0, 9)}, {});
    ModelPreview cape = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Spine03", 0, 0, 0, 9),
                                    joint("bone:Cape01", 1, 0, -1, 9)},
                                   {vertex(0, -1, 9, 2)});
    merge_into(body, cape);
    CHECK_EQ(body.joints.size(), size_t{3});
    CHECK_EQ(body.joints[2].name, std::string("bone:Cape01"));
    CHECK_EQ(body.joints[2].parent, 1);  // Spine03
    CHECK_EQ(body.meshes.back().vertices[0].bidx[0], 2u);
}

namespace {

// Where a joint's locals put a point of the model at rest, as an exported skin does: model -> bone
// by invWorld, then up the chain of locals.
std::array<double, 3> at_rest(const ModelPreview& m, int joint, std::array<double, 3> p) {
    const auto through = [&](const float* t) {   // row vectors
        std::array<double, 3> q{};
        for (int c = 0; c < 3; ++c) q[c] = p[0] * t[c] + p[1] * t[4 + c] + p[2] * t[8 + c] + t[12 + c];
        p = q;
    };
    through(m.joints[static_cast<size_t>(joint)].invWorld);
    for (int j = joint; j >= 0; j = m.joints[static_cast<size_t>(j)].parent) {
        const ModelJoint& b = m.joints[static_cast<size_t>(j)];
        const double v[3] = {p[0] * b.localScale[0], p[1] * b.localScale[4], p[2] * b.localScale[8]};
        const double x = b.localQuat[0], y = b.localQuat[1], z = b.localQuat[2], w = b.localQuat[3];
        const double t[3] = {2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])};
        p = {v[0] + w * t[0] + y * t[2] - z * t[1] + b.localPos[0], v[1] + w * t[1] + z * t[0] - x * t[2] + b.localPos[1],
             v[2] + w * t[2] + x * t[1] - y * t[0] + b.localPos[2]};
    }
    return p;
}

// joint() with its place among its parents', and its size in the model.
ModelJoint sized(const char* name, int parent, std::array<float, 3> world, std::array<float, 3> local, float size,
                 float local_size) {
    ModelJoint j = joint(name, parent, world[0], world[1], world[2]);
    for (int k = 0; k < 16; ++k)
        if (k % 4 != 3) j.invWorld[k] /= size;
    for (int k = 0; k < 3; ++k) {
        j.localPos[k] = local[static_cast<size_t>(k)];
        j.localScale[k * 4] = local_size;
    }
    return j;
}

} // namespace

CM_TEST(skeleton, a_piece_whose_rig_has_another_size_stands_where_its_geometry_is) {
    // The Holographic Dragon Wings (skin 2351): their spine is 0.36 of the body's, and their own bones
    // hang from it. In the export they were 1 / 0.36 too big.
    const float k = 0.36f;
    const auto wings = [&](bool own_root) {
        ModelPreview m = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, k, k), sized("bone:Spine03", 0, {0, 0, 3.6f}, {0, 0, 10}, k, 1),
                                     sized("bone:wing", 1, {3.6f, 0, 3.6f}, {10, 0, 0}, k, 1),
                                     sized("bone:tip", 2, {7.2f, 0, 3.6f}, {10, 0, 0}, k, 1),
                                     sized("CloudSparkle", 2, {3.6f, 3.6f, 3.6f}, {0, 10, 0}, k, 1)},
                                    {vertex(3, 0, 4, 2), vertex(9, 1, 4, 3), vertex(0, 0, 3, 1)});
        if (own_root) m.joints[1].name = "other:Spine";
        return m;
    };
    const ModelPreview man = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1),
                                         sized("bone:Spine03", 0, {0, 0, 9}, {0, 0, 9}, 1, 1)}, {});
    for (const bool own_root : {false, true}) {
        ModelPreview body = man;
        merge_into(body, wings(own_root));
        for (const GVertex& v : body.meshes.back().vertices) {
            const std::array<double, 3> p = at_rest(body, static_cast<int>(v.bidx[0]), {v.px, v.py, v.pz});
            CHECK_NEAR(p[0], double(v.px), 1e-4);
            CHECK_NEAR(p[1], double(v.py), 1e-4);
            CHECK_NEAR(p[2], double(v.pz), 1e-4);
        }
        for (const ModelJoint& j : body.joints) {
            // Blender's rest bones have no size, so a skinned bone has none here; one with only an
            // effect on it keeps its own, for the effect.
            const bool effect = j.name == "CloudSparkle";
            CHECK_NEAR(std::fabs(j.invWorld[0]), effect ? 1 / k : 1.0f, 1e-4f);
            CHECK_NEAR(j.localScale[0], effect ? k : 1.0f, 1e-4f);
        }
    }
}

CM_TEST(skeleton, a_piece_on_the_same_rig_keeps_its_bones_as_the_file_has_them) {
    ModelPreview body = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1)}, {});
    ModelPreview piece = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1),
                                     sized("bone:Cape01", 0, {0, 2, 4}, {0, 2.0004f, 4}, 1, 1)}, {vertex(0, 2, 4, 1)});
    merge_into(body, piece);
    CHECK_EQ(body.joints[1].localPos[1], 2.0004f);   // rounding in the file is no reason to touch it
}

CM_TEST(skeleton, a_bone_with_its_own_size_keeps_it_when_vrchat_folds_its_parent) {
    ModelPreview m = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1), sized("bone:Pelvis", 0, {0, 0, 9}, {0, 0, 9}, 1, 1),
                                 sized("bone:tail", 1, {0, 2, 9}, {0, 2, 0}, 0.36f, 0.36f), sized("bone:hip", 1, {1, 0, 9}, {1, 0, 0}, 1, 1)},
                                {vertex(0, 3, 9, 2), vertex(1, 0, 9, 3)});
    make_vrchat_ready(m);
    int tail = -1, hip = -1;
    for (size_t i = 0; i < m.joints.size(); ++i) {
        CHECK(m.joints[i].name != "bone:Pelvis");
        if (m.joints[i].name.find("tail") != std::string::npos) tail = static_cast<int>(i);
        if (m.joints[i].name.find("hip") != std::string::npos) hip = static_cast<int>(i);
    }
    CHECK(tail >= 0 && hip >= 0);
    if (tail < 0 || hip < 0) return;
    CHECK_NEAR(m.joints[static_cast<size_t>(tail)].localScale[0], 0.36f, 1e-5f);
    CHECK_EQ(m.joints[static_cast<size_t>(hip)].localScale[0], 1.0f);
}

CM_TEST(skeleton, merge_aligned_moves_another_races_cape_onto_this_back) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Spine03", 0, 0, 0, 9),
                                    joint("actionpoint:CHolsterBack", 1, 0, 1, 10)}, {});
    // A shorter race's cape: its back is 6 lower. One vertex on its own cape bone, one on the spine.
    const ModelPreview cape = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Spine03", 0, 0, 0, 3),
                                          joint("actionpoint:CHolsterBack", 1, 0, 1, 4), joint("bone:Cape01", 1, 0, 2, 4),
                                          joint("bone:Cape02", 3, 0, 2, 2)},
                                         {vertex(0, 2, 2, 4), vertex(0, 1, 4, 1)});
    merge_aligned(body, cape, "actionpoint:CHolsterBack");
    CHECK_EQ(body.joints.size(), size_t{5});
    const ModelJoint& c1 = body.joints[3];
    const ModelJoint& c2 = body.joints[4];
    CHECK_EQ(c1.name, std::string("bone:Cape01"));
    CHECK_EQ(c1.parent, 1);
    CHECK_EQ(c2.parent, 3);
    // Geometry and the cape's own bones moved up by 6; the body's joints did not move.
    CHECK_NEAR(c1.pos[2], 10.0f, 1e-5f);
    CHECK_NEAR(c2.pos[2], 8.0f, 1e-5f);
    CHECK_NEAR(c1.invWorld[14], -10.0f, 1e-5f);
    CHECK_NEAR(body.joints[1].pos[2], 9.0f, 1e-6f);
    const auto& verts = body.meshes.back().vertices;
    CHECK_NEAR(verts[0].pz, 8.0f, 1e-5f);
    CHECK_NEAR(verts[1].pz, 10.0f, 1e-5f);
    CHECK_EQ(verts[0].bidx[0], 4u);
    CHECK_EQ(verts[1].bidx[0], 1u);
    // Cape01's local bind is now measured from this body's Spine03 (0,0,9); Cape02's is unchanged.
    CHECK_NEAR(c1.localPos[1], 2.0f, 1e-5f);
    CHECK_NEAR(c1.localPos[2], 1.0f, 1e-5f);
    const std::array<float, 7> l1 = local_from_bind(body, 3);
    CHECK_NEAR(l1[2], 1.0f, 1e-5f);
}

CM_TEST(skeleton, merge_aligned_turns_and_moves_but_never_resizes) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 0, 1, 10)}, {});
    // The piece's holster has a bind 20 times smaller (the Springer Kit, skin 8319: 12.5 wide became 271).
    ModelPreview kit = model_with({joint("bone:root", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 0, 1, 4),
                                   joint("bone:Cape01", 0, 0, 2, 4)},
                                  {vertex(0, 1, 4, 2), vertex(1, 1, 4, 2), vertex(0, 1, 2, 2)});
    for (int k = 0; k < 16; ++k)
        if (k % 4 != 3) kit.joints[1].invWorld[k] *= 20.0f;   // model -> bone: a bone 1/20 the size
    merge_aligned(body, kit, "actionpoint:CHolsterBack");
    const auto& verts = body.meshes.back().vertices;
    CHECK_NEAR(verts[0].px, 0.0f, 1e-4f);     // the holster's place lands on the body's holster
    CHECK_NEAR(verts[0].py, 1.0f, 1e-4f);
    CHECK_NEAR(verts[0].pz, 10.0f, 1e-4f);
    CHECK_NEAR(verts[1].px, 1.0f, 1e-4f);     // still 1 wide and 2 tall
    CHECK_NEAR(verts[2].pz, 8.0f, 1e-4f);
    CHECK_NEAR(body.joints[2].pos[2], 10.0f, 1e-4f);
}

CM_TEST(skeleton, merge_aligned_is_merge_into_when_the_cape_already_fits_or_has_no_such_joint) {
    const ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 0, 1, 10)}, {});
    const ModelPreview fits = model_with({joint("bone:root", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 0, 1, 10),
                                          joint("bone:Cape01", 0, 0, 2, 9)}, {vertex(0, 2, 9, 2)});
    const ModelPreview none = model_with({joint("bone:root", -1, 0, 0, 0), joint("bone:Cape01", 0, 0, 2, 9)}, {vertex(0, 2, 9, 1)});
    for (const ModelPreview* cape : {&fits, &none}) {
        ModelPreview a = body, b = body;
        merge_aligned(a, *cape, "actionpoint:CHolsterBack");
        merge_into(b, *cape);
        CHECK_EQ(a.joints.size(), b.joints.size());
        CHECK_EQ(a.meshes.back().vertices[0].pz, b.meshes.back().vertices[0].pz);
        CHECK_EQ(a.joints.back().pos[2], b.joints.back().pos[2]);
        CHECK_EQ(a.joints.back().localPos[2], b.joints.back().localPos[2]);
    }
}

CM_TEST(skeleton, merge_into_an_empty_model_takes_the_skeleton) {
    ModelPreview empty;
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0)}, {vertex(0, 0, 0, 0)});
    merge_into(empty, body);
    CHECK_EQ(empty.joints.size(), size_t{1});
    CHECK_EQ(empty.meshes.size(), size_t{1});
}

CM_TEST(skeleton, attach_rigid_moves_the_weapon_point_onto_the_body_point) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0), joint("actionpoint:RHolsterBack", 0, 10, 0, 0)}, {});
    ModelPreview sword = model_with({joint("ArenaExport", -1, 0, 0, 0), joint("actionpoint:RStowBack", 0, 0, 2, 0)},
                                    {vertex(0, 2, 0, 0), vertex(1, 2, 0, 0)});
    CHECK(attach_rigid(body, sword, "actionpoint:RStowBack", "actionpoint:RHolsterBack"));
    const ModelMeshCPU& m = body.meshes.back();
    CHECK_NEAR(m.vertices[0].px, 10.0, 1e-4);  // the grip point lands on the holster point
    CHECK_NEAR(m.vertices[0].py, 0.0, 1e-4);
    CHECK_NEAR(m.vertices[1].px, 11.0, 1e-4);
    CHECK_EQ(m.vertices[0].bidx[0], 1u);       // rigidly skinned to the holster joint
    CHECK_NEAR(m.vertices[0].bwt[0], 1.0, 1e-6);
    CHECK_EQ(body.joints.size(), size_t{2});   // the weapon's own joints are not added
}

CM_TEST(skeleton, attach_skinned_hangs_a_self_rigged_back_item_on_the_holster) {
    ModelPreview body = model_with({joint("ArenaExport", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 10, 0, 0)}, {});
    // Mawdrey-style: its own bones hang from the shared root, not from body bones.
    ModelPreview back = model_with({joint("ArenaExport", -1, 0, 0, 0), joint("actionpoint:CStowBack", 0, 0, 2, 0),
                                    joint("Wing01", 0, 0, 2, 3), joint("Wing02", 2, 0, 2, 5)},
                                   {vertex(0, 2, 5, 3), vertex(0, 2, 0, 0)});
    back.joints[3].localPos[2] = 2;  // Wing02 sits 2 above Wing01
    CHECK(attach_skinned(body, back, "actionpoint:CStowBack", "actionpoint:CHolsterBack"));
    CHECK_EQ(body.joints.size(), size_t{5});  // CStowBack, Wing01, Wing02 appended; the root collapses
    const ModelJoint& w1 = body.joints[3];
    CHECK_EQ(w1.name, std::string("Wing01"));
    CHECK_EQ(w1.parent, 1);  // re-parented to the holster
    CHECK_NEAR(w1.localPos[0], 0.0, 1e-4);
    CHECK_NEAR(w1.localPos[2], 3.0, 1e-4);
    CHECK_NEAR(w1.localQuat[3], 1.0, 1e-6);
    CHECK_NEAR(w1.invWorld[12], -10.0, 1e-4);  // bind moved with the item
    CHECK_NEAR(w1.invWorld[14], -3.0, 1e-4);
    CHECK_EQ(body.joints[4].parent, 3);         // Wing02 keeps its parent and local bind
    CHECK_NEAR(body.joints[4].localPos[2], 2.0, 1e-6);
    const ModelMeshCPU& m = body.meshes.back();
    CHECK_NEAR(m.vertices[0].px, 10.0, 1e-4);
    CHECK_NEAR(m.vertices[0].pz, 5.0, 1e-4);
    CHECK_EQ(m.vertices[0].bidx[0], 4u);        // still on Wing02
    CHECK_EQ(m.vertices[1].bidx[0], 1u);        // root-weighted -> the holster
}

CM_TEST(skeleton, a_back_item_goes_on_the_body_only_as_a_cape) {
    using castlemist::BackPlace;
    const auto body = [](std::string_view n) { return n == "ArenaExport" || n == "bone:Spine03" || n == "bone:KneeL"; };
    const auto at = [&](const std::vector<castlemist::BackJoint>& j) { return castlemist::back_place(j, body); };
    const castlemist::BackJoint root{"ArenaExport", true, true}, spine{"bone:Spine03", false, true}, cog{"bone:COGCape", false, true},
        stow{"actionpoint:CStowBack"};
    CHECK(at({root, spine, cog}) == BackPlace::Body);                                // a cape
    CHECK(at({root, spine, cog, stow}) == BackPlace::Body);                          // a pack with straps (Cuddly Cat)
    CHECK(at({root, cog, stow}) == BackPlace::Stow);                                 // fairy wings
    CHECK(at({root, spine, {"bone:KneeL", false, true}, stow}) == BackPlace::Stow);  // a griffon with a spine and knees
    CHECK(at({root, {"Wing01", false, true}, stow}) == BackPlace::Stow);             // Mawdrey
    CHECK(at({root, {"polySurface", false, true}}) == BackPlace::Origin);            // the Guild Backpack
    CHECK(at({root, spine}) == BackPlace::Body);                                     // made on the body, no cape
}

CM_TEST(skeleton, a_back_item_is_worn_in_its_stowed_loop) {
    const auto worn = [](const std::vector<std::string>& names) {
        return castlemist::back_worn_clip(names.size(), [&](size_t i) { return std::string_view(names[i]); });
    };
    CHECK_EQ(worn({"zeropose", "glider08", "stoweda04", "stoweda08"}), 3);  // 04 is the way in, 08 the loop
    CHECK_EQ(worn({"zeropose", "stoweda12", "stoweda08", "drawna08"}), 2);
    CHECK_EQ(worn({"zeropose", "StowedA", "Glider"}), 1);
    CHECK_EQ(worn({"zeropose", "StowingA", "glider08"}), -1);
    CHECK_EQ(worn({}), -1);
}

CM_TEST(skeleton, a_pose_becomes_the_rest_and_the_bones_go_with_it) {
    // A wing half the size, turned a quarter about z; its tip follows; a part the pose hides (size 0).
    ModelPreview m = model_with({sized("root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1), sized("wing", 0, {2, 0, 0}, {2, 0, 0}, 0.5f, 0.5f),
                                 sized("tip", 1, {4, 0, 0}, {4, 0, 0}, 0.5f, 1), sized("hidden", 0, {0, 0, 3}, {0, 0, 3}, 1, 1),
                                 sized("still", 0, {0, 5, 0}, {0, 5, 0}, 1, 1)},
                                {vertex(3, 0, 0, 1), vertex(6, 0, 0, 2), vertex(1, 0, 4, 3), vertex(0, 6, 1, 4)});
    m.meshes[0].hasSkin = true;
    for (GVertex& v : m.meshes[0].vertices) v.nx = 1, v.ny = v.nz = 0;
    m.meshes[0].morphs.push_back({});
    m.meshes[0].morphs[0].delta.assign(12, 0.0f);
    m.meshes[0].morphs[0].delta[0] = 1;
    const auto still = [](std::vector<float> v) {
        castlemist::granny::Curve c;
        c.fmt = castlemist::granny::F_Constant32f;
        c.dim = static_cast<int>(v.size());
        c.knots = {0};
        c.controls = std::move(v);
        return c;
    };
    castlemist::granny::Anim clip;
    clip.duration = 1;
    clip.tracks.resize(2);
    clip.tracks[0].name = "wing";
    clip.tracks[0].ori = still({0, 0, 0.70710678f, 0.70710678f});
    clip.tracks[1].name = "hidden";
    clip.tracks[1].sca = still({0, 0, 0, 0, 0, 0, 0, 0, 0});
    const ModelPreview before = m;
    CHECK(pose_at_rest(m, clip, 0));
    const std::vector<GVertex>& v = m.meshes[0].vertices;
    CHECK_NEAR(v[0].px, 2.0, 1e-4);   // 1 along the wing: now up its y
    CHECK_NEAR(v[0].py, 1.0, 1e-4);
    CHECK_NEAR(v[1].px, 2.0, 1e-4);
    CHECK_NEAR(v[1].py, 4.0, 1e-4);
    CHECK_NEAR(v[1].ny, 1.0, 1e-4);
    CHECK_NEAR(m.meshes[0].morphs[0].delta[1], 1.0, 1e-4);
    CHECK_NEAR(v[2].px, 0.0, 1e-4);   // in its bone's place, with a normal still
    CHECK_NEAR(v[2].pz, 3.0, 1e-4);
    CHECK_NEAR(v[2].nx, 1.0, 1e-4);
    CHECK_EQ(v[3].py, before.meshes[0].vertices[3].py);
    for (size_t i = 0; i < v.size(); ++i) {
        CHECK_EQ(v[i].bidx[0], before.meshes[0].vertices[i].bidx[0]);
        const std::array<double, 3> p = at_rest(m, static_cast<int>(v[i].bidx[0]), {v[i].px, v[i].py, v[i].pz});
        CHECK_NEAR(p[0], double(v[i].px), 1e-4);
        CHECK_NEAR(p[1], double(v[i].py), 1e-4);
        CHECK_NEAR(p[2], double(v[i].pz), 1e-4);
    }
    for (size_t i = 0; i < m.joints.size(); ++i)   // each bone at the size it had, the hidden one too
        for (int k = 0; k < 9; ++k) CHECK_NEAR(m.joints[i].localScale[k], before.joints[i].localScale[k], 1e-4);
    CHECK_EQ(m.joints[4].invWorld[13], before.joints[4].invWorld[13]);

    clip.tracks.pop_back();   // the pose it has now: nothing to do, not a bit changed
    const ModelPreview posed = m;
    CHECK(!pose_at_rest(m, clip, 0));
    CHECK_EQ(m.meshes[0].vertices[1].py, posed.meshes[0].vertices[1].py);
}

CM_TEST(skeleton, a_pets_own_spine_does_not_hang_on_the_body) {
    // The pet's spine is half the size, and stands 5 from its stow point.
    ModelPreview body = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1), sized("bone:Spine03", 0, {0, 0, 9}, {0, 0, 9}, 1, 1),
                                    sized("actionpoint:CHolsterBack", 1, {0, 2, 9}, {0, 2, 0}, 1, 1)}, {});
    const ModelPreview pet = model_with({sized("bone:root", -1, {0, 0, 0}, {0, 0, 0}, 1, 1), sized("actionpoint:CStowBack", 0, {0, 1, 0}, {0, 1, 0}, 1, 1),
                                         sized("bone:Spine03", 0, {0, 6, 0}, {0, 6, 0}, 0.5f, 0.5f), sized("bone:tail", 2, {0, 8, 0}, {0, 4, 0}, 0.5f, 1)},
                                        {vertex(0, 7, 0, 2), vertex(1, 9, 0, 3)});
    CHECK(attach_skinned(body, pet, "actionpoint:CStowBack", "actionpoint:CHolsterBack"));
    const std::vector<GVertex>& v = body.meshes.back().vertices;
    CHECK_NEAR(v[0].py, 8.0, 1e-4);   // 6 behind the stow point, now behind the holster
    CHECK_NEAR(v[0].pz, 9.0, 1e-4);
    CHECK_EQ(body.joints[v[0].bidx[0]].name, std::string("back:bone:Spine03"));
    CHECK_EQ(body.joints[v[1].bidx[0]].name, std::string("bone:tail"));
    for (const GVertex& p : v) {
        const std::array<double, 3> q = at_rest(body, static_cast<int>(p.bidx[0]), {p.px, p.py, p.pz});
        CHECK_NEAR(q[0], double(p.px), 1e-4);
        CHECK_NEAR(q[1], double(p.py), 1e-4);
        CHECK_NEAR(q[2], double(p.pz), 1e-4);
        CHECK_NEAR(std::fabs(body.joints[p.bidx[0]].invWorld[0]), 1.0, 1e-4);   // Blender's rest bones have no size
    }
}

CM_TEST(skeleton, a_back_item_without_a_stow_point_hangs_by_its_origin) {
    ModelPreview body = model_with({joint("ArenaExport", -1, 0, 0, 0), joint("actionpoint:CHolsterBack", 0, 0, 2, 9)}, {});
    const ModelPreview bag = model_with({joint("ArenaExport", -1, 0, 0, 0), joint("polySurface", 0, 0, 0, 0)}, {vertex(1, 3, 0, 1)});
    CHECK(!attach_skinned(body, bag, "actionpoint:CStowBack", "actionpoint:CHolsterBack"));
    CHECK(attach_skinned(body, bag, "", "actionpoint:CHolsterBack"));
    const GVertex& v = body.meshes.back().vertices[0];
    CHECK_NEAR(v.px, 1.0, 1e-4);
    CHECK_NEAR(v.py, 5.0, 1e-4);
    CHECK_NEAR(v.pz, 9.0, 1e-4);
}

CM_TEST(skeleton, local_from_bind_recovers_a_rotated_local) {
    // Child rotated 90 degrees about Z, 4 along the parent's X.
    ModelPreview m;
    m.joints.push_back(joint("root", -1, 0, 0, 0));
    ModelJoint c;
    c.name = "child";
    c.parent = 0;
    // world (row vectors): x -> y, y -> -x, origin (4,0,0); invWorld is its inverse.
    const float inv[16] = {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 4, 0, 1};
    for (int i = 0; i < 16; ++i) c.invWorld[i] = inv[i];
    m.joints.push_back(c);
    std::array<float, 7> l = local_from_bind(m, 1);
    CHECK_NEAR(l[0], 4.0, 1e-5);
    CHECK_NEAR(l[1], 0.0, 1e-5);
    CHECK_NEAR(l[5], 0.70710678, 1e-5);  // +90 about Z (glTF quaternion)
    CHECK_NEAR(l[6], 0.70710678, 1e-5);
}

CM_TEST(skeleton, attach_rigid_fails_without_the_joints) {
    ModelPreview body = model_with({joint("bone:root", -1, 0, 0, 0)}, {});
    ModelPreview sword = model_with({joint("ArenaExport", -1, 0, 0, 0)}, {vertex(0, 0, 0, 0)});
    const size_t before = body.meshes.size();
    CHECK_FALSE(attach_rigid(body, sword, "actionpoint:RStowBack", "actionpoint:RHolsterBack"));
    CHECK_EQ(body.meshes.size(), before);
}

// A clip key equal to a joint's local transform stays equal to it after both are mirrored for glTF.
CM_TEST(skeleton, mirrored_clips_match_the_mirrored_skeleton) {
    const float pos[3] = {1, 2, 3}, quat[4] = {0.1f, 0.2f, 0.3f, 0.9f};
    ModelPreview m = model_with({joint("bone:root", -1, 0, 0, 0)}, {});
    ModelJoint& j = m.joints[0];
    for (int k = 0; k < 3; ++k) j.localPos[k] = pos[k];
    for (int k = 0; k < 4; ++k) j.localQuat[k] = quat[k];
    for (int k = 0; k < 9; ++k) j.localScale[k] = static_cast<float>(k + 1);
    castlemist::granny::Track t;
    t.name = "bone:root";
    t.pos.dim = 3;
    t.pos.knots = {0};
    t.pos.controls.assign(pos, pos + 3);
    t.ori.dim = 4;
    t.ori.knots = {0};
    t.ori.controls.assign(quat, quat + 4);
    t.sca.dim = 9;
    t.sca.knots = {0};
    for (int k = 0; k < 9; ++k) t.sca.controls.push_back(static_cast<float>(k + 1));
    castlemist::granny::Track odd = t;  // a curve of unexpected width is left alone
    odd.pos.dim = 1;
    odd.pos.controls = {5};
    std::vector<castlemist::granny::Anim> clips(1);
    clips[0].tracks = {t, odd};

    detail::mirror_x(m);
    detail::mirror_x(clips);

    const castlemist::granny::Track& r = clips[0].tracks[0];
    for (int k = 0; k < 3; ++k) CHECK_NEAR(r.pos.controls[k], m.joints[0].localPos[k], 1e-6);
    for (int k = 0; k < 4; ++k) CHECK_NEAR(r.ori.controls[k], m.joints[0].localQuat[k], 1e-6);
    for (int k = 0; k < 9; ++k) CHECK_NEAR(r.sca.controls[k], m.joints[0].localScale[k], 1e-6);
    CHECK_NEAR(r.pos.controls[0], -1.0, 1e-6);
    CHECK_NEAR(r.ori.controls[1], -0.2, 1e-6);
    CHECK_NEAR(clips[0].tracks[1].pos.controls[0], 5.0, 1e-6);
}
