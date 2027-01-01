/// @file
/// @brief The dots and rings that bend a model by hand (detail/pose_handles.h).

#include "detail/pose_handles.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {
namespace {

using castlemist::extract::PoseEditor;
using castlemist::extract::PoseJoint;
using castlemist::extract::PosePart;
using castlemist::extract::PoseRig;
using castlemist::extract::PoseTurn;
using castlemist::extract::PoseVec;

constexpr float kPi = 3.14159265f;
constexpr int kRingSteps = 72;
constexpr float kRing = 58, kDot = 5.5f, kSmallDot = 3.8f;   // pixels at 96 dpi
constexpr float kStart = 4;                                   // a click that shakes is no drag
constexpr float kFaces = 0.4f;                                // a ring seen flatter than this is pulled, not turned

Vec3 v3(PoseVec p) { return {p.x, p.y, p.z}; }
Vec3 add(Vec3 a, Vec3 b, float s = 1) { return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s}; }
Vec3 place_of(const PoseEditor& pose, int joint) {
    const float* p = pose.world()[static_cast<size_t>(joint)].pos;
    return {p[0], p[1], p[2]};
}
bool in(const PoseEditor& pose, int joint) { return joint >= 0 && static_cast<size_t>(joint) < pose.world().size(); }

float& part(PoseTurn& t, int ring) { return ring == 0 ? t.bend : ring == 1 ? t.side : t.turn; }

/// A ring's points on the screen.
struct RingPoint { float x = 0, y = 0; bool front = false, ok = false; };
struct Ring {
    std::vector<RingPoint> points;   // the first one again at the end
    bool ok = false;
};
Ring ring_of(const HandleCamera& c, const PoseEditor& pose, int joint, int ring) {
    Ring r;
    float x, y, per_unit = 0;
    const Vec3 at = place_of(pose, joint);
    if (!c.place(at, x, y, &per_unit) || !(per_unit > 0)) return r;
    const float radius = kRing * c.scale / per_unit;
    const Vec3 axis = norm(v3(pose.axis(joint, ring)));
    const Vec3 u = norm(cross(axis, std::fabs(axis.x) < 0.8f ? Vec3{1, 0, 0} : Vec3{0, 1, 0})), w = cross(axis, u);
    const bool flat = std::fabs(dot(axis, c.ahead)) > 0.94f;   // faces us: no half of it is behind
    for (int i = 0; i <= kRingSteps; ++i) {
        const float a = static_cast<float>(i) / kRingSteps * 2 * kPi;
        const Vec3 off = add({u.x * std::cos(a), u.y * std::cos(a), u.z * std::cos(a)}, w, std::sin(a));
        RingPoint p;
        p.ok = c.place(add(at, off, radius), p.x, p.y);
        p.front = flat || dot(off, c.ahead) < 0.05f;
        r.points.push_back(p);
    }
    r.ok = true;
    return r;
}

float to_segment(float px, float py, const RingPoint& a, const RingPoint& b) {
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    const float t = l2 > 1e-6f ? std::clamp(((px - a.x) * dx + (py - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - (a.x + t * dx), py - (a.y + t * dy));
}

// ---- triangles --------------------------------------------------------------------------

struct Colour { float r, g, b, a; };
Colour faded(Colour c, float a) { return {c.r, c.g, c.b, c.a * a}; }

void corner(std::vector<HandleVtx>& out, float x, float y, Colour c) { out.push_back({x, y, c.r, c.g, c.b, c.a}); }

/// Filled up to @p radius, gone one pixel further out.
void disc(std::vector<HandleVtx>& out, float x, float y, float radius, Colour c) {
    constexpr int n = 20;
    const Colour none = faded(c, 0);
    for (int i = 0; i < n; ++i) {
        const float a = 2 * kPi * static_cast<float>(i) / n, b = 2 * kPi * static_cast<float>(i + 1) / n;
        const float ax = std::cos(a), ay = std::sin(a), bx = std::cos(b), by = std::sin(b);
        const float in = std::max(0.0f, radius - 0.5f), far = radius + 0.5f;
        corner(out, x, y, c);
        corner(out, x + ax * in, y + ay * in, c);
        corner(out, x + bx * in, y + by * in, c);
        corner(out, x + ax * in, y + ay * in, c);
        corner(out, x + ax * far, y + ay * far, none);
        corner(out, x + bx * far, y + by * far, none);
        corner(out, x + ax * in, y + ay * in, c);
        corner(out, x + bx * far, y + by * far, none);
        corner(out, x + bx * in, y + by * in, c);
    }
}

/// A line @p half wide on both sides, with soft edges.
void stroke(std::vector<HandleVtx>& out, float ax, float ay, float bx, float by, float half, Colour c) {
    const float dx = bx - ax, dy = by - ay, l = std::hypot(dx, dy);
    if (l < 1e-3f) return;
    const float nx = -dy / l, ny = dx / l, in = std::max(0.0f, half - 0.5f), far = half + 0.5f;
    const Colour none = faded(c, 0);
    const auto band = [&](float from, Colour cf, float to, Colour ct) {
        corner(out, ax + nx * from, ay + ny * from, cf);
        corner(out, ax + nx * to, ay + ny * to, ct);
        corner(out, bx + nx * to, by + ny * to, ct);
        corner(out, ax + nx * from, ay + ny * from, cf);
        corner(out, bx + nx * to, by + ny * to, ct);
        corner(out, bx + nx * from, by + ny * from, cf);
    };
    band(-far, none, -in, c);
    band(-in, c, in, c);
    band(in, c, far, none);
}

constexpr Colour kDark{0.05f, 0.06f, 0.08f, 0.85f}, kWhite{0.90f, 0.94f, 1.0f, 0.95f}, kYellow{1.0f, 0.86f, 0.20f, 1.0f},
    kOrange{1.0f, 0.56f, 0.12f, 1.0f}, kBone{0.90f, 0.94f, 1.0f, 0.30f};
constexpr Colour kRings[3] = {{0.95f, 0.33f, 0.36f, 1.0f}, {0.42f, 0.80f, 0.32f, 1.0f}, {0.36f, 0.62f, 1.0f, 1.0f}};

} // namespace

HandleCamera::HandleCamera(const Mat4& model, const Mat4& view, const Mat4& proj, float w, float h, float dpi)
    : to_clip(mul(model, mul(view, proj))), width(w), height(h), scale(dpi) {
    const Mat4 seen = mul(model, view);
    const Vec3 x{seen.m[0], seen.m[4], seen.m[8]};
    right = norm(x);
    up = norm({seen.m[1], seen.m[5], seen.m[9]});
    ahead = norm({seen.m[2], seen.m[6], seen.m[10]});
    focal = std::sqrt(dot(x, x)) * proj.m[5] * h * 0.5f;
}

bool HandleCamera::place(Vec3 p, float& x, float& y, float* per_unit) const {
    const float (&m)[16] = to_clip.m;
    const float w = p.x * m[3] + p.y * m[7] + p.z * m[11] + m[15];
    if (!(w > 1e-5f)) return false;
    x = ((p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12]) / w * 0.5f + 0.5f) * width;
    y = (0.5f - (p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13]) / w * 0.5f) * height;
    if (per_unit) *per_unit = focal / w;
    return true;
}

std::vector<int> joints_shown(const PoseRig& rig, const PoseDots& dots, int picked) {
    std::vector<int> out;
    for (size_t i = 0; i < rig.joints.size(); ++i) {
        const PoseJoint& j = rig.joints[i];
        const bool shown = j.part == PosePart::Body ? dots.body : j.part == PosePart::Hands ? dots.fingers : dots.more;
        if (j.handle && (shown || static_cast<int>(i) == picked)) out.push_back(static_cast<int>(i));
    }
    return out;
}

bool ring_shown(const PoseEditor& pose, int joint, int ring) {
    float low, high;
    pose.range(joint, ring, low, high);
    return high - low > 1;
}

HandleHit hit_handles(const HandleCamera& c, const PoseEditor& pose, const PoseDots& dots, int picked, float x, float y) {
    HandleHit near_dot;
    float best = 11 * c.scale;
    float best_dot = best;
    for (const int i : joints_shown(pose.rig(), dots, picked)) {
        float px, py, per_unit;
        if (!c.place(place_of(pose, i), px, py, &per_unit)) continue;
        const float d = std::hypot(px - x, py - y);
        if (d < best_dot) best_dot = d, near_dot = {i, -1};
    }
    if (best_dot < 6.5f * c.scale || !in(pose, picked)) return near_dot;
    HandleHit near_ring;
    best = 7 * c.scale;
    for (int k = 0; k < 3; ++k) {
        if (!ring_shown(pose, picked, k)) continue;
        const Ring r = ring_of(c, pose, picked, k);
        for (size_t i = 0; r.ok && i + 1 < r.points.size(); ++i) {
            const RingPoint &a = r.points[i], &b = r.points[i + 1];
            if (!a.ok || !b.ok || !a.front || !b.front) continue;
            if (const float d = to_segment(x, y, a, b); d < best) best = d, near_ring = {picked, k};
        }
    }
    return near_ring.joint >= 0 ? near_ring : near_dot;
}

HandleDrag::HandleDrag(const HandleCamera&, const PoseEditor& pose, HandleHit what, float x, float y)
    : what_(what), down_x_(x), down_y_(y), last_x_(x), last_y_(y) {
    if (!in(pose, what.joint)) {
        what_ = {};
        return;
    }
    at_ = place_of(pose, what.joint);
    if (what.ring >= 0) axis_ = norm(v3(pose.axis(what.joint, what.ring)));
    turn_ = pose.turn(what.joint);
    start_ = pose.state();
}

bool HandleDrag::move(const HandleCamera& c, PoseEditor& pose, float x, float y) {
    if (!held() || !in(pose, what_.joint)) return false;
    if (!moved_) {
        if (std::hypot(x - down_x_, y - down_y_) < kStart * c.scale) return false;
        moved_ = true;
        pose.begin_step();
    }
    float cx, cy, per_unit = 0;
    if (!c.place(at_, cx, cy, &per_unit) || !(per_unit > 0)) return false;
    if (what_.ring < 0) {
        // In the plane that faces us, through where the joint was.
        const Vec3 to = add(add(at_, c.right, (x - down_x_) / per_unit), c.up, (down_y_ - y) / per_unit);
        pose.set_state(start_);
        pose.pull(what_.joint, {to.x, to.y, to.z});
        return true;
    }
    const float faces = dot(axis_, c.ahead);
    if (std::fabs(faces) > kFaces) {
        // Around the middle. Right goes to up with a turn about "ahead", and the screen's y goes down.
        const float was = std::atan2(cy - last_y_, last_x_ - cx), is = std::atan2(cy - y, x - cx);
        turned_ += std::remainder(is - was, 2 * kPi) * (faces > 0 ? 1.0f : -1.0f);
    } else {
        // Along the ring where it is nearest to us.
        const Vec3 front = norm(add({-c.ahead.x, -c.ahead.y, -c.ahead.z}, axis_, faces));
        const Vec3 way = cross(axis_, front);
        const float wx = dot(way, c.right), wy = -dot(way, c.up), l2 = std::max(0.2f, wx * wx + wy * wy);
        turned_ += ((x - last_x_) * wx + (y - last_y_) * wy) / l2 / (kRing * c.scale);
    }
    last_x_ = x;
    last_y_ = y;
    PoseTurn t = turn_;
    part(t, what_.ring) += turned_ * 180 / kPi;
    return pose.set_turn(what_.joint, t);
}

void draw_handles(const HandleCamera& c, const PoseEditor& pose, const PoseDots& dots, int picked, HandleHit under,
                  std::vector<HandleVtx>& out) {
    const PoseRig& rig = pose.rig();
    const std::vector<int> shown = joints_shown(rig, dots, picked);
    std::vector<char> has(rig.joints.size(), 0);
    for (const int i : shown) has[static_cast<size_t>(i)] = 1;
    for (const int i : shown) {   // a faint line to the dot above it
        int up = rig.joints[static_cast<size_t>(i)].parent;
        while (up >= 0 && !has[static_cast<size_t>(up)]) up = rig.joints[static_cast<size_t>(up)].parent;
        float ax, ay, bx, by;
        if (up >= 0 && c.place(place_of(pose, i), ax, ay) && c.place(place_of(pose, up), bx, by))
            stroke(out, ax, ay, bx, by, 0.8f * c.scale, kBone);
    }
    if (in(pose, picked))
        for (int pass = 0; pass < 2; ++pass)   // what is behind the joint first
            for (int k = 0; k < 3; ++k) {
                if (!ring_shown(pose, picked, k)) continue;
                const Ring r = ring_of(c, pose, picked, k);
                const bool lit = under.joint == picked && under.ring == k;
                const Colour colour = lit ? kYellow : kRings[k];
                for (size_t i = 0; r.ok && i + 1 < r.points.size(); ++i) {
                    const RingPoint &a = r.points[i], &b = r.points[i + 1];
                    if (!a.ok || !b.ok || (a.front && b.front) != (pass == 1)) continue;
                    if (pass) stroke(out, a.x, a.y, b.x, b.y, 2.2f * c.scale, faded(kDark, 0.45f));
                    stroke(out, a.x, a.y, b.x, b.y, (lit ? 1.8f : pass ? 1.3f : 0.7f) * c.scale, faded(colour, pass ? 1.0f : 0.35f));
                }
            }
    struct Dot { int joint; float x, y; Vec3 at; };
    std::vector<Dot> seen;
    for (const int i : shown)
        if (Dot d{i, 0, 0, place_of(pose, i)}; c.place(d.at, d.x, d.y)) seen.push_back(d);
    const float twins = rig.height * rig.height * 1e-4f;
    // The one in use goes over its neighbours.
    const auto on_top = [&](const Dot& d) { return d.joint == picked || (d.joint == under.joint && under.ring < 0); };
    std::stable_partition(seen.begin(), seen.end(), [&](const Dot& d) { return !on_top(d); });
    for (const Dot& d : seen) {
        const bool lit = under.joint == d.joint && under.ring < 0;
        float r = rig.joints[static_cast<size_t>(d.joint)].part == PosePart::Body ? kDot : kSmallDot;
        if (on_top(d)) {
            r *= 1.2f;
        } else {   // close together they get smaller, so that fingers and a model far away stay clear
            float gap = 1e9f;
            for (const Dot& o : seen) {
                const Vec3 to = add(o.at, d.at, -1);
                if (dot(to, to) < twins) continue;   // itself, or one at the same place: they are one dot
                gap = std::min(gap, std::hypot(o.x - d.x, o.y - d.y));
            }
            r = std::clamp(gap / c.scale * 0.36f, 1.5f, r);
        }
        disc(out, d.x, d.y, (r + std::min(1.4f, r * 0.4f)) * c.scale, kDark);
        disc(out, d.x, d.y, r * c.scale, lit ? kYellow : d.joint == picked ? kOrange : kWhite);
    }
}

} // namespace castlemist::render
