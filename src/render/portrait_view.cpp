/// @file
/// @brief castlemist/render/portrait_view.h: the model renderer's view at a portrait's camera.

#include "castlemist/render/portrait_view.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "detail/state.h"

namespace castlemist::render {
namespace {

namespace ex = castlemist::extract;

float lens(float aspect) { return 2.0f * std::atan(portrait_half_tan(aspect)); }

ex::PortraitBones bones_on_show() {
    std::vector<std::string> names;
    names.reserve(g_joints.size());
    for (const ModelJoint& j : g_joints) names.push_back(j.name);
    return ex::portrait_bones(names);
}

} // namespace

float portrait_half_tan(float aspect) { return ex::portrait_half_tan() / std::clamp(aspect, 0.05f, 1.0f); }

PortraitLight portrait_light(const ex::PortraitCamera& c) {
    PortraitLight l;
    l.on = 1;
    for (int axis = 0; axis < 3; ++axis) {
        l.body[axis * 3] = c.right[axis];
        l.body[axis * 3 + 1] = c.up[axis];
        l.body[axis * 3 + 2] = c.look[axis];
    }
    return l;
}

int portrait_count() { return g_has_model && !g_subs.empty() ? bones_on_show().count() : 0; }

std::optional<ex::PortraitCamera> portrait_camera(int index) {
    if (!portrait_count()) return std::nullopt;
    std::vector<castlemist::granny::PoseXform> pose;
    if (!by_hand(pose)) compute_clip_world(pose);
    const float middle[3] = {g_center.x, g_center.y, g_center.z};
    auto camera = ex::portrait_camera(bones_on_show(), index, pose, 2.0f * g_half_extent[2], middle);
    if (!camera || gizmo_identity()) return camera;
    // The user moved the model: the camera goes with it.
    const Mat4 moved = object_matrix();
    const auto put = [&](float along) {
        return transformPoint({camera->eye[0] + camera->look[0] * along, camera->eye[1] + camera->look[1] * along,
                               camera->eye[2] + camera->look[2] * along}, moved);
    };
    const Vec3 eye = put(0), at = put(camera->distance);
    const float from[3] = {eye.x, eye.y, eye.z}, to[3] = {at.x, at.y, at.z};
    return ex::look_from(from, to, camera->own);
}

void place_portrait(const ex::PortraitCamera& c) {
    if (!g_has_model || !(g_radius > 0) || !(c.distance > 0)) return;
    g_portrait = portrait_light(c);
    g_rot = identity();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) g_rot.m[row * 4 + col] = g_portrait.body[row * 3 + col];
    const Vec3 at = transformPoint({c.eye[0] + c.look[0] * c.distance - g_center.x, c.eye[1] + c.look[1] * c.distance - g_center.y,
                                    c.eye[2] + c.look[2] * c.distance - g_center.z}, g_rot);
    g_focus[0] = at.x / g_radius;
    g_focus[1] = at.y / g_radius;
    g_focus[2] = at.z / g_radius;
    g_dist = c.distance / g_radius;
    g_fov_y = lens(static_cast<float>(g_w) / static_cast<float>(std::max(1, g_h)));
    g_shift_y = 0.0f;
    g_home_fitted = false;
    g_portrait_at = camera();
}

bool at_portrait() {
    if (!g_portrait.on || g_dist != g_portrait_at.distance || g_fov_y != g_portrait_at.fov_y) return false;
    return std::equal(std::begin(g_rot.m), std::end(g_rot.m), std::begin(g_portrait_at.rotation)) &&
           std::equal(std::begin(g_focus), std::end(g_focus), std::begin(g_portrait_at.focus));
}

bool refit_portrait(float aspect) {
    if (!at_portrait()) return false;
    g_fov_y = g_portrait_at.fov_y = lens(aspect);
    return true;
}

} // namespace castlemist::render
