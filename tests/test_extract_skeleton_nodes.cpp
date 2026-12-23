/// @file
/// @brief Tests for what a skeleton's nodes are (castlemist/extract/skeleton_nodes.h).

#include "test_framework.h"

#include "castlemist/extract/skeleton_nodes.h"

#include <cmath>
#include <vector>

using namespace castlemist::extract;

namespace {

ModelJoint joint(const char* name, int parent) {
    ModelJoint j;
    j.name = name;
    j.parent = parent;
    return j;
}

} // namespace

CM_TEST(skeleton_nodes, the_tag_says_what_a_node_is) {
    CHECK(rig_node_kind("bone:Spine03") == RigNodeKind::Bone);
    CHECK(rig_node_kind("Rig10:bone:chain01") == RigNodeKind::Bone);
    CHECK(rig_node_kind("actionpoint:BodyCam") == RigNodeKind::Attach);
    CHECK(rig_node_kind("actionpoint1:Tip") == RigNodeKind::Attach);
    for (const char* n : {"ArenaExport", "group", "", "bone", "bonebone", "xbone:a", "bound:chain01"})
        CHECK(rig_node_kind(n) == RigNodeKind::Helper);
}

CM_TEST(skeleton_nodes, a_node_a_mesh_hangs_on_is_a_bone) {
    ModelPreview m;
    m.joints = {joint("ArenaExport", -1), joint("bone:Root", 0), joint("EarL01", 1), joint("group", 1), joint("actionpoint:Head", 1)};
    ModelMeshCPU mesh;
    mesh.hasSkin = true;
    mesh.vertices.resize(2);
    mesh.vertices[0].bidx[0] = 2;
    mesh.vertices[0].bwt[0] = 1.0f;
    mesh.vertices[1].bidx[0] = 0;   // a vertex without a bone: joint 0
    mesh.vertices[1].bwt[0] = 1.0f;
    m.meshes.push_back(mesh);
    const auto kinds = rig_node_kinds(m);
    CHECK_EQ(kinds.size(), size_t(5));
    CHECK(kinds[0] == RigNodeKind::Helper);
    CHECK(kinds[2] == RigNodeKind::Bone);
    CHECK(kinds[3] == RigNodeKind::Helper);
    const RigNodeCounts n = rig_node_counts(kinds);
    CHECK(n.bones == 2 && n.attach == 1 && n.helpers == 2);
    // A tagless link with a bone below it, and one an effect hangs on.
    m.joints = {joint("ArenaExport", -1), joint("link1", 0), joint("link2", 1), joint("bone:Tip", 2), joint("glow", 0), joint("spare", 0)};
    m.meshes.clear();
    ParticleCloudCPU cloud;
    cloud.boneJoint = 4;
    m.clouds.push_back(cloud);
    const auto links = rig_node_kinds(m);
    CHECK(links[0] == RigNodeKind::Helper);
    CHECK(links[1] == RigNodeKind::Bone && links[2] == RigNodeKind::Bone);
    CHECK(links[4] == RigNodeKind::Bone);
    CHECK(links[5] == RigNodeKind::Helper);
    m.clouds.clear();
    // A rig that has no tags at all shows every node.
    m.meshes.clear();
    m.joints = {joint("root", -1), joint("", 0)};
    CHECK_EQ(rig_node_counts(rig_node_kinds(m)).bones, 2);
}

CM_TEST(skeleton_nodes, a_rig_is_framed_by_its_bones) {
    const std::vector<RigNodeKind> kinds = {RigNodeKind::Helper, RigNodeKind::Bone, RigNodeKind::Bone, RigNodeKind::Attach};
    const float a[3] = {50, 50, 50}, b[3] = {0, 0, 0}, c[3] = {0, 0, -72}, cam[3] = {0, -232, 0};
    float center[3] = {}, radius = 0;
    CHECK(rig_frame(kinds, {a, b, c, cam}, center, radius));
    CHECK_NEAR(center[1], 0.0f, 1e-4f);
    CHECK_NEAR(center[2], -36.0f, 1e-4f);
    CHECK_NEAR(radius, 45.0f, 1e-3f);
    // No bone: every node counts. No node: nothing to frame.
    CHECK(rig_frame({RigNodeKind::Attach, RigNodeKind::Helper}, {b, c}, center, radius));
    CHECK_NEAR(center[2], -36.0f, 1e-4f);
    CHECK_FALSE(rig_frame({}, {}, center, radius));
}
