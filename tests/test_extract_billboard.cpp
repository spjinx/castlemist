/// @file
/// @brief Bones that turn to the camera (castlemist/extract/billboard_pose.h): the client's two turns, a pose
///        turned by them, and the list of such bones in a made-up model file.

#include "test_framework.h"

#include "anim_view_fixture.h"

#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

using namespace anim_fixture;
namespace ex = castlemist::extract;
using castlemist::granny::PoseXform;
using V3 = std::array<float, 3>;

namespace {

constexpr float kUp[3] = {0, 0, -1};
constexpr float kEps = 1e-5f;

V3 column(const float m[9], int c) { return {m[c], m[3 + c], m[6 + c]}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 unit(V3 a) {
    const float n = std::sqrt(dot(a, a));
    return {a[0] / n, a[1] / n, a[2] / n};
}
bool near3(const V3& a, const V3& b, float eps = kEps) {
    return std::fabs(a[0] - b[0]) < eps && std::fabs(a[1] - b[1]) < eps && std::fabs(a[2] - b[2]) < eps;
}
bool near9(const float a[9], const float b[9], float eps = kEps) {
    for (int i = 0; i < 9; ++i)
        if (!(std::fabs(a[i] - b[i]) < eps)) return false;
    return true;
}
/// A turn and nothing else: level sides of length 1, no mirror.
bool is_turn(const float m[9]) {
    const V3 x = column(m, 0), y = column(m, 1), z = column(m, 2);
    return near3(cross(x, y), z) && std::fabs(dot(x, x) - 1) < kEps && std::fabs(dot(y, y) - 1) < kEps && std::fabs(dot(x, y)) < kEps;
}

PoseXform at(float x, float y, float z, float size = 1) {
    PoseXform p{};
    p.pos[0] = x; p.pos[1] = y; p.pos[2] = z;
    p.lin[0] = p.lin[4] = p.lin[8] = size;
    return p;
}

/// Row-vector placement: @p size, then @p degrees about Z, then the step.
std::array<float, 16> placement(float degrees, float size, V3 to) {
    const float a = degrees * 3.14159265f / 180, c = std::cos(a) * size, s = std::sin(a) * size;
    return {c, s, 0, 0, -s, c, 0, 0, 0, 0, size, 0, to[0], to[1], to[2], 1};
}

} // namespace

CM_TEST(billboard, a_bone_with_both_bits_is_upright) {
    CHECK_EQ(ex::billboard_kind(0), 0);
    CHECK_EQ(ex::billboard_kind(1), ex::kBillboardUpright);
    CHECK_EQ(ex::billboard_kind(2), ex::kBillboardFull);
    CHECK_EQ(ex::billboard_kind(3), ex::kBillboardUpright);
    CHECK_EQ(ex::billboard_kind(4), 0);
}

// Both turns point the bone's Y to the viewer and keep its X level; the upright one stays upright.
CM_TEST(billboard, both_turns_from_all_sides) {
    for (const V3 look : {V3{1, 0, 0}, V3{-1, 0, 0}, V3{0, 1, 0}, V3{0, -1, 0}, V3{3, 4, 5}, V3{-2, 1, -9}, V3{0.2f, -0.1f, 0.01f}}) {
        const ex::BillboardView v = ex::billboard_view(look.data(), kUp);
        CHECK(is_turn(v.full));
        CHECK(is_turn(v.upright));
        const V3 back = unit({-look[0], -look[1], -look[2]});
        CHECK(near3(column(v.full, 1), back));
        CHECK_NEAR(column(v.full, 0)[2], 0.0f, kEps);
        CHECK(column(v.full, 2)[2] >= 0);   // never upside down
        CHECK(near3(column(v.upright, 2), {0, 0, 1}));
        CHECK(near3(column(v.upright, 1), unit({-look[0], -look[1], 0})));
        CHECK(near3(column(v.upright, 0), column(v.full, 0)));
    }
    // By hand: looking along +X.
    const float x[3] = {1, 0, 0}, want[9] = {0, -1, 0, 1, 0, 0, 0, 0, 1};
    CHECK(near9(ex::billboard_view(x, kUp).full, want));
    CHECK(near9(ex::billboard_view(x, kUp).upright, want));
}

// Straight down or up, "level" comes from the picture itself: the turn a small tilt away gives.
CM_TEST(billboard, straight_down_and_up_follow_the_picture) {
    for (const float z : {1.0f, -1.0f}) {
        for (const V3 side : {V3{1, 0, 0}, V3{0, 1, 0}, V3{-0.6f, 0.8f, 0}}) {
            // Tilted by a hair towards `side`; the camera's up is what is left of the world's.
            const V3 tilted = {side[0] * 1e-3f, side[1] * 1e-3f, z};
            const V3 look = {0, 0, z}, up = {side[0] * z, side[1] * z, 0};
            const ex::BillboardView a = ex::billboard_view(look.data(), up.data()), b = ex::billboard_view(tilted.data(), kUp);
            CHECK(is_turn(a.full));
            CHECK(near9(a.full, b.full, 3e-3f));
            CHECK(near9(a.upright, b.upright, 3e-3f));
        }
    }
    const float none[3] = {0, 0, 0}, down[3] = {0, 0, 1};
    CHECK(is_turn(ex::billboard_view(none, kUp).full));
    CHECK(is_turn(ex::billboard_view(down, none).upright));
}

CM_TEST(billboard, a_bone_turns_in_its_place_and_its_child_follows) {
    const ex::BillboardRig rig({0, ex::kBillboardFull, 0, 0}, {-1, 0, 1, 0});
    CHECK(rig.any());
    const float look[3] = {1, 0, 0};
    const ex::BillboardView v = ex::billboard_view(look, kUp);
    ex::BillboardRig::Pose pose = {at(0, 0, 0), at(10, 0, -5), at(10, 2, -5), at(7, 7, 7)};
    const ex::BillboardRig::Pose before = pose;
    rig.turn(pose, v);
    CHECK(std::memcmp(&pose[0], &before[0], sizeof(PoseXform)) == 0);
    CHECK(std::memcmp(&pose[3], &before[3], sizeof(PoseXform)) == 0);
    CHECK(near3({pose[1].pos[0], pose[1].pos[1], pose[1].pos[2]}, {10, 0, -5}));
    CHECK(near9(pose[1].lin, v.full));
    // The child sat 2 along the bone's Y, which now points to the viewer, at -X.
    CHECK(near3({pose[2].pos[0], pose[2].pos[1], pose[2].pos[2]}, {8, 0, -5}));
    CHECK(near9(pose[2].lin, v.full));
}

// A turning bone under another: the outer one moves its place, its turn is the camera's all the same.
CM_TEST(billboard, one_turning_bone_under_another) {
    const ex::BillboardRig rig({ex::kBillboardFull, 0, ex::kBillboardUpright, 0}, {-1, 0, 1, 2});
    const float look[3] = {1, 0, 1};
    const ex::BillboardView v = ex::billboard_view(look, kUp);
    ex::BillboardRig::Pose pose = {at(0, 0, 0), at(0, 1, 0), at(0, 3, 0), at(0, 3, 4)};
    rig.turn(pose, v);
    const V3 y = column(v.full, 1);
    CHECK(near3({pose[2].pos[0], pose[2].pos[1], pose[2].pos[2]}, {3 * y[0], 3 * y[1], 3 * y[2]}));
    CHECK(near9(pose[2].lin, v.upright));
    // Its own child hangs on the upright one: 4 along Z, which stays Z.
    CHECK(near3({pose[3].pos[0], pose[3].pos[1], pose[3].pos[2]}, {3 * y[0], 3 * y[1], 3 * y[2] + 4}));
    CHECK(near9(pose[3].lin, v.upright));
}

// Size is the bone's own: along its axes, also when they differ, whatever way it was turned before.
CM_TEST(billboard, a_scaled_bone_keeps_its_size) {
    const ex::BillboardRig rig({ex::kBillboardFull}, {-1});
    const float look[3] = {-2, 1, 1};
    const ex::BillboardView v = ex::billboard_view(look, kUp);
    PoseXform p = at(1, 2, 3);
    // Turned a quarter about Z, then 2, 3 and 0.5 long along its own X, Y and Z.
    const float lin[9] = {0, -3, 0, 2, 0, 0, 0, 0, 0.5f};
    std::memcpy(p.lin, lin, sizeof lin);
    ex::BillboardRig::Pose pose = {p};
    rig.turn(pose, v);
    const float size[3] = {2, 3, 0.5f};
    float want[9];
    for (int i = 0; i < 9; ++i) want[i] = v.full[i] * size[i % 3];
    CHECK(near9(pose[0].lin, want));
    CHECK(near3({pose[0].pos[0], pose[0].pos[1], pose[0].pos[2]}, {1, 2, 3}));

    // A clip can shrink a bone to a card or to nothing: no NaN, and nothing grows.
    pose = {at(0, 0, 0)};
    pose[0].lin[4] = 0;
    rig.turn(pose, v);
    CHECK(near3(column(pose[0].lin, 0), column(v.full, 0)));
    CHECK(near3(column(pose[0].lin, 1), {0, 0, 0}));
    pose = {at(0, 0, 0, 0)};
    rig.turn(pose, v);
    for (const float f : pose[0].lin) CHECK_EQ(f, 0.0f);
}

// A prop turned and scaled on the map: seen in the world, its bone faces the camera as any other does.
CM_TEST(billboard, a_turned_prop_faces_the_same_camera) {
    const ex::BillboardRig rig({ex::kBillboardFull, ex::kBillboardUpright}, {-1, -1});
    const float look[3] = {1, 2, 0.5f};
    const ex::BillboardView v = ex::billboard_view(look, kUp);
    for (const float degrees : {0.0f, 90.0f, 200.0f, -35.0f}) {
        const float size = 0.05f;
        const auto m = placement(degrees, size, {500, -20, 7});
        ex::BillboardRig::Pose pose = {at(3, 0, 0), at(0, 0, 0)};
        rig.turn(pose, ex::billboard_in(v, m.data()));
        for (int b = 0; b < 2; ++b) {
            float world[9];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) {
                    world[r * 3 + c] = 0;
                    for (int k = 0; k < 3; ++k) world[r * 3 + c] += m[k * 4 + r] * pose[b].lin[k * 3 + c] / size;
                }
            CHECK(near9(world, b ? v.upright : v.full));
        }
    }
    // Lying on its side: "upright" is the world's up, not the prop's.
    const float fallen[16] = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1};
    ex::BillboardRig::Pose pose = {at(0, 0, 0), at(0, 0, 0)};
    rig.turn(pose, ex::billboard_in(v, fallen));
    const V3 z = column(pose[1].lin, 2);
    CHECK(near3({z[0], -z[2], z[1]}, {0, 0, 1}));
}

CM_TEST(billboard, nothing_to_do_changes_nothing) {
    const float look[3] = {1, 0, 0};
    const ex::BillboardView v = ex::billboard_view(look, kUp);
    CHECK_FALSE(ex::BillboardRig().any());
    CHECK_FALSE(ex::BillboardRig({0, 4}, {-1, 0}).any());
    ex::BillboardRig::Pose pose = {at(1, 0, 0), at(2, 0, 0)};
    const ex::BillboardRig::Pose before = pose;
    ex::BillboardRig({0, 0}, {-1, 0}).turn(pose, v);
    ex::BillboardRig({ex::kBillboardFull}, {-1}).turn(pose, v);   // the pose of another rig
    CHECK(std::memcmp(pose.data(), before.data(), 2 * sizeof(PoseXform)) == 0);
    // Parents that make no sense are no parents.
    ex::BillboardRig({ex::kBillboardFull, 0}, {5, 1}).turn(pose, v);
    CHECK(std::memcmp(&pose[1], &before[1], sizeof(PoseXform)) == 0);
}

CM_TEST(billboard, a_model_shows_it_only_with_skin_on_such_a_bone) {
    ModelPreview m;
    m.joints.resize(3);
    m.joints[1].parent = 0;
    m.joints[2].parent = 1;
    m.meshes.resize(1);
    m.meshes[0].hasSkin = true;
    GVertex v{};
    v.bidx[0] = 2;
    v.bwt[0] = 1;
    m.meshes[0].vertices = {v};
    CHECK_FALSE(ex::billboards_show(m));
    m.joints[1].billboard = ex::kBillboardFull;
    CHECK(ex::billboards_show(m));               // by the bone above it
    m.meshes[0].vertices[0].bidx[0] = 0;
    CHECK_FALSE(ex::billboards_show(m));
    m.meshes[0].vertices[0].bidx[1] = 1;         // named, but with no weight
    CHECK_FALSE(ex::billboards_show(m));
    m.meshes[0].hasSkin = false;
    m.meshes[0].vertices[0].bidx[0] = 1;
    CHECK_FALSE(ex::billboards_show(m));
}

namespace {

/// A model of three bones and nothing else, with @p flags beside them.
std::vector<uint8_t> rig_file(const std::vector<uint32_t>& flags) {
    Payload p;
    const size_t root = p.alloc(4), data = p.alloc(12), model = p.alloc(4), skeleton = p.alloc(8), bones = p.alloc(3 * 68);
    p.ptr(root, data);
    p.ptr(data, model);
    p.ptr(model, skeleton);
    p.arr(skeleton, 3, bones);
    for (size_t i = 0; i < 3; ++i) {
        p.u32(bones + 68 * i, uint32_t(i) - 1);
        for (int k = 0; k < 4; ++k) p.f32(bones + 68 * i + 4 + 20 * k, 1);
    }
    if (!flags.empty()) {
        const size_t f = p.alloc(4 * flags.size());
        p.arr(data + 4, uint32_t(flags.size()), f);
        for (size_t i = 0; i < flags.size(); ++i) p.u32(f + 4 * i, flags[i]);
    }
    return make_packfile("MODL", {{"SKEL", 1, p.b}});
}

json rig_template(bool with_flags) {
    json t;
    t["chunks"]["SKEL"]["1"] = "Root";
    json& y = t["types"];
    y["Root"]["fields"] = json::array({ptrTo("skeletonData", "Data")});
    y["Data"]["fields"] = json::array({ptrTo("grannyModel", "Model")});
    if (with_flags) y["Data"]["fields"].push_back(scalars("boneFlags", "dword"));
    y["Model"]["fields"] = json::array({ptrTo("Skeleton", "Skeleton")});
    y["Skeleton"]["fields"] = json::array({arrayOf("Bones", "array_ptr", "Bone")});
    y["Bone"]["fields"] = json::array({field("ParentIndex", "dword"), json{{"name", "InverseWorld4x4"}, {"kind", "array"}, {"element", "float4"}, {"count", 4}}});
    return t;
}

std::vector<uint32_t> flags_of(const std::vector<uint8_t>& file, bool with_flags = true) {
    std::vector<uint32_t> out;
    for (const auto& b : castlemist::model::Extractor(file, rig_template(with_flags)).extract().skeleton.bones) out.push_back(b.flags);
    return out;
}

} // namespace

CM_TEST(billboard, the_file_names_the_bones) {
    using List = std::vector<uint32_t>;
    CHECK(flags_of(rig_file({0, 2, 1})) == (List{0, 2, 1}));
    CHECK(flags_of(rig_file({})) == (List{0, 0, 0}));
    CHECK(flags_of(rig_file({2, 2})) == (List{0, 0, 0}));         // not a number for each bone
    CHECK(flags_of(rig_file({2, 2, 2, 2})) == (List{0, 0, 0}));
    CHECK(flags_of(rig_file({0, 2, 1}), false) == (List{0, 0, 0}));   // an older layout
    std::vector<uint8_t> cut = rig_file({0, 2, 1});
    cut.resize(cut.size() - 4);
    bool read = false;
    try { read = flags_of(cut) == List{0, 2, 1}; } catch (const std::exception&) {}
    CHECK_FALSE(read);
}
