/// @file
/// @brief castlemist/extract/portrait_camera.h: the points by name, the camera from the pose.

#include "castlemist/extract/portrait_camera.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>

#include "castlemist/extract/model_types.h"

namespace castlemist::extract {
namespace {

using Vec = std::array<float, 3>;

std::string lower(const std::string& s) {
    std::string out;
    for (const char c : s) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (!out.empty() && (out.back() == ' ' || out.back() == '\0')) out.pop_back();
    return out;
}

/// What stands behind @p stem in a bone's name: a letter and a number, either first, or neither.
bool read_tail(const std::string& name, const std::string& stem, char& side, int& set) {
    if (!name.starts_with(stem)) return false;
    side = 0;
    set = 0;
    for (size_t i = stem.size(); i < name.size(); ++i) {
        const char c = name[i];
        if ((c == 'l' || c == 'r') && !side) side = static_cast<char>(c - 'a' + 'A');
        else if (c >= '0' && c <= '9' && set < 100) set = set * 10 + (c - '0');
        else if (c != '_') return false;
    }
    return true;
}

float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
bool unit(Vec& v) {
    const float l = std::sqrt(dot(v, v));
    if (!(l > 1e-6f) || !std::isfinite(l)) return false;
    for (float& c : v) c /= l;
    return true;
}

/// The axes for an eye that looks along @p look, upright as far as it can be.
bool aim(PortraitCamera& c, Vec look) {
    if (!unit(look)) return false;
    const Vec top{0, 0, -1};
    Vec up{};
    const float along = dot(top, look);
    for (size_t i = 0; i < 3; ++i) up[i] = top[i] - along * look[i];
    if (!unit(up)) return false;   // straight up or down: no portrait looks like that
    const Vec right = cross(up, look);
    std::copy(look.begin(), look.end(), c.look);
    std::copy(up.begin(), up.end(), c.up);
    std::copy(right.begin(), right.end(), c.right);
    return true;
}

Vec place(const std::vector<castlemist::granny::PoseXform>& pose, int bone) {
    const float* p = pose[static_cast<size_t>(bone)].pos;
    return {p[0], p[1], p[2]};
}

} // namespace

std::optional<PortraitCamera> look_from(const float eye[3], const float at[3], bool own) {
    PortraitCamera c;
    const Vec look{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    if (!aim(c, look)) return std::nullopt;
    std::copy_n(eye, 3, c.eye);
    c.distance = std::sqrt(dot(look, look));
    c.own = own;
    return c;
}

float portrait_half_tan() { return std::tan(0.5f * kPortraitDiagonal) / std::sqrt(2.0f); }

PortraitBones portrait_bones(const std::vector<std::string>& names) {
    struct Point {
        char side;
        int set, bone;
    };
    std::vector<Point> eyes, aims;
    PortraitBones out;
    bool true_head = false;
    for (size_t i = 0; i < names.size(); ++i) {
        // "actionpoint:PortraitCamL", "bone:Head"; a scene of several bodies puts a name before that.
        const std::string full = lower(names[i]);
        const size_t colon = full.rfind(':');
        const std::string n = colon == std::string::npos ? full : full.substr(colon + 1);
        const int bone = static_cast<int>(i);
        char side = 0;
        int set = 0;
        if (read_tail(n, "portraitcam", side, set)) eyes.push_back({side, set, bone});
        else if (read_tail(n, "portraitaim", side, set)) aims.push_back({side, set, bone});
        else if (n == "head" && (out.head < 0 || !true_head)) {   // a mesh's own node may be called that too
            const bool now = full.ends_with("bone:head");
            if (out.head < 0 || now) out.head = bone;
            true_head = now;
        }
    }
    for (const Point& e : eyes)
        for (const Point& a : aims)
            if (a.side == e.side && a.set == e.set) {
                if (std::none_of(out.spots.begin(), out.spots.end(), [&](const PortraitSpot& s) { return s.side == e.side && s.set == e.set; }))
                    out.spots.push_back({e.bone, a.bone, e.side, e.set});   // of two bodies: the first
                break;
            }
    // The game only asks for the ones with a letter: one without is for a set that has no other.
    std::vector<int> with;
    for (const PortraitSpot& s : out.spots)
        if (s.side) with.push_back(s.set);
    std::erase_if(out.spots, [&](const PortraitSpot& s) { return !s.side && std::find(with.begin(), with.end(), s.set) != with.end(); });
    std::stable_sort(out.spots.begin(), out.spots.end(), [](const PortraitSpot& a, const PortraitSpot& b) {
        return a.set != b.set ? a.set < b.set : a.side < b.side;
    });
    return out;
}

PortraitBones portrait_bones(const ModelPreview& model) {
    std::vector<std::string> names;
    names.reserve(model.joints.size());
    for (const ModelJoint& j : model.joints) names.push_back(j.name);
    return portrait_bones(names);
}

std::optional<PortraitCamera> portrait_camera(const PortraitBones& bones, int index,
                                              const std::vector<castlemist::granny::PoseXform>& pose, float height,
                                              const float middle[3]) {
    const auto there = [&](int bone) { return bone >= 0 && static_cast<size_t>(bone) < pose.size(); };
    if (index < 0 || index >= bones.count()) return std::nullopt;
    PortraitCamera c;
    if (!bones.spots.empty()) {
        const PortraitSpot& s = bones.spots[static_cast<size_t>(index)];
        if (!there(s.eye) || !there(s.aim)) return std::nullopt;
        const Vec eye = place(pose, s.eye), to = place(pose, s.aim);
        if (!aim(c, {to[0] - eye[0], to[1] - eye[1], to[2] - eye[2]})) return std::nullopt;
        std::copy(eye.begin(), eye.end(), c.eye);
        const Vec head = there(bones.head) ? place(pose, bones.head) : Vec{middle[0], middle[1], middle[2]};
        const Vec look{c.look[0], c.look[1], c.look[2]};
        c.distance = dot({head[0] - eye[0], head[1] - eye[1], head[2] - eye[2]}, look);
        const float far = std::sqrt(dot({head[0] - eye[0], head[1] - eye[1], head[2] - eye[2]}, {head[0] - eye[0], head[1] - eye[1], head[2] - eye[2]}));
        if (!(c.distance > 0.2f * far) || !(c.distance > 0)) c.distance = std::max(far, 1.0f);
        c.own = true;
        return c;
    }
    if (!there(bones.head) || !(height > 0)) return std::nullopt;
    const Vec head = place(pose, bones.head);
    constexpr float kSide = 24.0f * 0.017453292f, kWide = 0.32f;
    const float x = index == 0 ? -std::sin(kSide) : std::sin(kSide), y = -std::cos(kSide);   // models face -Y
    c.distance = kWide * height / (2.0f * portrait_half_tan());
    if (!aim(c, {-x, -y, 0})) return std::nullopt;
    c.eye[0] = head[0] + x * c.distance;
    c.eye[1] = head[1] + y * c.distance;
    c.eye[2] = head[2];
    return c;
}

int portrait_clip(const std::vector<std::string>& names, bool dressed) {
    int stand = -1, idle = -1;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string n = lower(names[i]);
        const int clip = static_cast<int>(i);
        if (dressed && n == "zeropose") return clip;
        if (stand < 0 && n == "ugmidle") stand = clip;
        if (idle < 0 && n.find("idle") != std::string::npos) idle = clip;
    }
    return stand >= 0 ? stand : idle;
}

int portrait_clip(const ModelPreview& model, bool dressed) {
    std::vector<std::string> names;
    names.reserve(model.animClips.size());
    for (const castlemist::granny::Anim& a : model.animClips) names.push_back(a.name);
    return portrait_clip(names, dressed);
}

std::vector<castlemist::granny::PoseXform> pose_of(const ModelPreview& model, int clip, float seconds) {
    std::vector<castlemist::granny::PoseBone> bones;
    bones.reserve(model.joints.size());
    for (const ModelJoint& j : model.joints)
        bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    const bool on = clip >= 0 && static_cast<size_t>(clip) < model.animClips.size();
    std::vector<castlemist::granny::PoseXform> pose;
    castlemist::granny::composePose(bones, on ? &model.animClips[static_cast<size_t>(clip)] : nullptr, seconds, pose);
    return pose;
}

float body_height(const ModelPreview& model) {
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (const ModelMeshCPU& m : model.meshes)
        for (const GVertex& v : m.vertices) {
            if (!std::isfinite(v.pz)) continue;
            lo = std::min(lo, v.pz);
            hi = std::max(hi, v.pz);
        }
    return hi > lo ? hi - lo : 0;
}

} // namespace castlemist::extract
