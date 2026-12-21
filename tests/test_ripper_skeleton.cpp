/// @file
/// @brief Tests for merging models onto one skeleton and attaching weapons
///        (ripper/skeleton_merge.h), on small hand-built ModelPreviews.

#include "test_framework.h"

#include "castlemist/ripper/skeleton_merge.h"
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
