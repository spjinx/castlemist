/// @file
/// @brief castlemist/extract/foot_pose.h: hips, legs and soles.

#include "castlemist/extract/foot_pose.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "castlemist/native/gw2model.hpp"
#include "solver_math.h"

namespace castlemist::extract {
namespace {

using namespace solver_math;

constexpr float kDegree = 0.017453293f;
constexpr V3 kUp{0, 0, -1};

/// Uphill, as a direction on the ground.
V3 uphill(const SlopedGround& g) { return {std::sin(g.turn * kDegree), -std::cos(g.turn * kDegree), 0}; }
float steepness(const SlopedGround& g) { return std::tan(std::clamp(g.slope, 0.0f, SlopedGround::kSteepest) * kDegree); }

/// The shortest turn from one direction to another.
struct Turn {
    V3 axis{0, 0, 1};
    float angle = 0;
    V3 operator()(V3 v) const { return angle != 0.0f ? turned(v, axis, angle) : v; }
};
Turn between(V3 a, V3 b) {
    Turn t;
    if (!turn_between(a, b, t.axis, t.angle)) t = {};
    return t;
}

/// The knee of a leg from @p hip to @p foot with bones of @p upper and @p lower: on the side
/// `hinge` says, and never quite straight (the client's 0x140fcfea0).
bool place_knee(V3 hip, V3 foot, float upper, float lower, V3 hinge, float bend_from, float bend_part, V3& knee) {
    const V3 way = foot - hip;
    const float d2 = dot(way, way), u2 = upper * upper;
    V3 out = cross(way, hinge);
    if (!(d2 > 1e-6f) || !unit(out)) return false;
    const float along = ((u2 - lower * lower) / d2 + 1) * 0.5f;
    float off = u2 - along * along * d2;
    if (const float soft = bend_from * u2; off < soft) off = std::max(0.0f, soft + bend_part * (off - soft));
    knee = hip + way * along + out * std::sqrt(off);
    return finite(knee);
}

/// Bends hip and knee of @p pose so that the foot comes to @p goal; what hangs on them follows. The
/// foot's own bone turns by @p sole from how it lay before. No bone gets longer or shorter.
template <class Limb, class Sole>
void bend(std::vector<PoseXform>& pose, const Limb& l, V3 goal, V3 hinge, float bend_from, float bend_part, Sole&& sole) {
    const V3 hip = at(pose[static_cast<size_t>(l.hip)]), knee = at(pose[static_cast<size_t>(l.knee)]),
             foot = at(pose[static_cast<size_t>(l.foot)]);
    const V3 upper = knee - hip, lower = foot - knee;
    V3 to;
    if (!place_knee(hip, goal, length(upper), length(lower), hinge, bend_from, bend_part, to)) return;
    const Turn first = between(upper, to - hip);
    const V3 knee_now = hip + first(upper);
    const Turn second = between(first(lower), goal - knee_now);
    const auto shin = [&](V3 v) { return second(first(v)); };
    const V3 foot_now = knee_now + shin(lower);
    const auto on_foot = sole(shin);
    if (!finite(foot_now)) return;
    for (size_t i = 0; i < pose.size(); ++i) {
        const int on = l.hangs_on[i];
        if (on < 0) continue;
        PoseXform& b = pose[i];
        const auto turn = [&](V3 v) { return on == 0 ? first(v) : on == 1 ? shin(v) : on_foot(v); };
        const V3 was = on == 0 ? hip : on == 1 ? knee : foot, now = on == 0 ? hip : on == 1 ? knee_now : foot_now;
        put(b, now + turn(at(b) - was));
        for (int c = 0; c < 3; ++c) put_column(b, c, turn(column(b, c)));
    }
}

/// `zplus`, `xminus` and so on. An unknown word is `zplus`.
void hinge_of(uint64_t word, float out[3]) {
    static constexpr struct { const char* name; float axis[3]; } kWords[] = {
        {"xplus", {1, 0, 0}}, {"yplus", {0, 1, 0}}, {"zplus", {0, 0, 1}}, {"xminus", {-1, 0, 0}}, {"yminus", {0, -1, 0}}, {"zminus", {0, 0, -1}}};
    for (const auto& w : kWords)
        if (word == castlemist::model::tokenizeBoneName(w.name)) {
            std::copy(w.axis, w.axis + 3, out);
            return;
        }
    out[0] = out[1] = 0;
    out[2] = 1;
}

} // namespace

float SlopedGround::height(float x, float y) const {
    return dot({x, y, 0}, uphill(*this)) * steepness(*this) + (x > 0 ? std::clamp(step, 0.0f, kHighestStep) : 0.0f);
}

GroundAt SlopedGround::at(float x, float y) const {
    GroundAt g;
    g.there = true;
    g.height = height(x, y);
    V3 n = kUp - uphill(*this) * steepness(*this);
    if (unit(n)) g.normal[0] = n.x, g.normal[1] = n.y, g.normal[2] = n.z;
    return g;
}

bool FootPose::limb(Limb& out, int foot, int knee, int hip, const std::vector<int>& parents) const {
    out.foot = foot;
    out.knee = knee;
    out.hip = hip;
    if (foot < 0 || knee < 0 || hip < 0 || foot == knee || knee == hip) return false;
    out.hangs_on.assign(parents.size(), -1);
    for (size_t i = 0; i < parents.size(); ++i) {   // a parent comes before its children
        const int p = parents[i], me = static_cast<int>(i);
        out.hangs_on[i] = static_cast<int8_t>(me == hip ? 0 : me == knee ? 1 : me == foot ? 2 : p >= 0 && p < me ? out.hangs_on[static_cast<size_t>(p)] : -1);
    }
    // The knee has to hang on the hip and the foot on the knee.
    const auto above = [&](int bone, int8_t want) {
        const int p = parents[static_cast<size_t>(bone)];
        return p >= 0 && p < bone && out.hangs_on[static_cast<size_t>(p)] == want;
    };
    return above(knee, 0) && above(foot, 1);
}

void FootPose::set_rig(const RigProps& props, std::shared_ptr<const AimIkDoc> groups, const std::vector<uint64_t>& joints,
                       std::vector<int> parents, const Pose& rest) {
    clear();
    if (joints.size() != rest.size()) return;
    joints_ = joints.size();
    parents.resize(joints_, -1);
    const auto place = [&](uint64_t bone) {
        const auto it = bone ? std::find(joints.begin(), joints.end(), bone) : joints.end();
        return it == joints.end() ? -1 : static_cast<int>(it - joints.begin());
    };
    const auto up = [&](int bone) { return bone >= 0 ? parents[static_cast<size_t>(bone)] : -1; };
    // Feet named by the rig: exactly two, or it is no two-legged one.
    if (props.foot_ik && !props.feet[2] && !props.feet[3]) {
        for (int i = 0; i < 2; ++i) {
            const int foot = place(props.feet[0] ? props.feet[i] : castlemist::model::tokenizeBoneName(i ? "ankler" : "anklel"));
            Leg leg;
            if (!limb(leg, foot, up(foot), up(up(foot)), parents)) break;
            hinge_of(props.hinges[i], leg.hinge);
            leg.rest = -rest[static_cast<size_t>(foot)].pos[2];
            legs_.push_back(std::move(leg));
        }
        if (legs_.size() != 2) legs_.clear();
    }
    if (!props.chain_group || !groups || !groups->ok) return;
    for (const IkChainGroup& g : groups->groups) {
        if (g.name != props.chain_group) continue;
        for (const IkChain& c : g.chains) {
            // Three bones that look for the ground straight below: all there is in the archive.
            if (c.type != 0 || c.target_mode != 1 || !c.ray || c.bones.size() != 3 || c.ray_direction[2] < 0.99f) continue;
            Chain chain;
            if (!limb(chain, place(c.bones[0]), place(c.bones[1]), place(c.bones[2]), parents)) continue;
            chain.speed = (1 - std::clamp(c.smooth[2], 0.0f, 1.0f)) * 54 + 6;
            chain.bend_from = std::clamp(c.hyper_start, 0.0f, 1.0f);
            chain.bend_part = std::clamp(c.hyper_scale, 0.0f, 1.0f);
            chain.keep_sole = (c.ray_flags & 1) != 0;
            chains_.push_back(std::move(chain));
        }
    }
}

void FootPose::release_feet() {
    hips_ = 0;
    for (Leg& l : legs_) {
        l.ground = false;
        l.need = l.left = 0;
        std::fill(l.sole, l.sole + 3, 0.0f);
    }
    feet_active_ = false;
}

void FootPose::release() {
    release_feet();
    for (Chain& c : chains_) c.need = 0;
    fresh_ = true;
    moving_ = chains_active_ = false;
}

bool FootPose::advance(const Pose& clip, const GroundFn& ground, float seconds, bool at_once, bool chains, bool feet) {
    return advance(clip, ground ? GroundRayFn([&ground](float x, float y, float, float) { return ground(x, y); }) : GroundRayFn{}, seconds, at_once, chains, feet);
}

bool FootPose::advance(const Pose& clip, const GroundRayFn& ground, float seconds, bool at_once, bool chains, bool feet) {
    if (!can_stand() || !ground || clip.size() != joints_) return false;
    seconds = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 1.0f) : 0.0f;
    at_once |= fresh_;
    fresh_ = false;
    bool changed = false, rest = true;
    // The same way in the same time at any frame rate; the last thousandth in one go.
    const auto go = [&](float& now, float to, float part) {
        const float next = at_once || std::fabs(to - now) < 1e-3f ? to : now + (to - now) * part;
        changed |= next != now;
        rest &= next == to;
        now = next;
    };
    const auto under = [&](int bone, float over, float below) {
        const V3 p = at(clip[static_cast<size_t>(bone)]);
        GroundAt g = finite(p) ? ground(p.x, p.y, over, below) : GroundAt{};
        if (!std::isfinite(g.height) || !finite({g.normal[0], g.normal[1], g.normal[2]})) g.there = false;
        return g;
    };
    const float part = 1 - std::pow(limits_.smooth, 10 * seconds);

    if (!legs_.empty() && !feet) {
        changed = feet_active_;
        release_feet();
    } else if (!legs_.empty()) {
        float hips = 0;
        bool any = false;
        for (Leg& l : legs_) {
            const V3 foot = at(clip[static_cast<size_t>(l.foot)]), knee = at(clip[static_cast<size_t>(l.knee)]);
            const float leg = length(foot - knee) + length(knee - at(clip[static_cast<size_t>(l.hip)])), high = -foot.z;
            const float over = std::max((limits_.ray - 1) * leg + (limits_.ray + 1) * l.rest, high + leg * 0.5f);
            const float below = limits_.ray * leg + (limits_.ray + 1) * l.rest;
            const GroundAt g = under(l.foot, over, below);
            const bool there = g.there && g.height <= over && g.height >= -below;
            changed |= there != l.ground;
            l.ground = there;
            if (!there) continue;
            const float need = -g.height;
            go(l.need, need, part);
            hips = any ? std::max(hips, std::min(need, leg * 0.5f)) : std::clamp(need, leg * -0.5f, leg * 0.5f);
            any = true;
            // Turned less the higher the clip lifts the foot over its place at rest.
            V3 normal{g.normal[0], g.normal[1], g.normal[2]}, axis;
            float angle = 0;
            if (!unit(normal) || !turn_between(kUp, normal, axis, angle)) angle = 0;
            const V3 sole = axis * std::min(angle, limits_.sole);
            go(l.sole[0], sole.x, part);
            go(l.sole[1], sole.y, part);
            go(l.sole[2], sole.z, part);
        }
        go(hips_, hips, part);
        for (Leg& l : legs_) {
            const float left = l.ground ? l.need - hips : 0.0f;
            changed |= left != l.left;
            l.left = left;
        }
        feet_active_ = hips_ != 0.0f || std::any_of(legs_.begin(), legs_.end(), [](const Leg& l) {
            return l.ground && (l.left != 0.0f || l.sole[0] != 0.0f || l.sole[1] != 0.0f || l.sole[2] != 0.0f);
        });
    }

    chains_active_ = false;
    for (Chain& c : chains_) {
        const V3 foot = at(clip[static_cast<size_t>(c.foot)]), knee = at(clip[static_cast<size_t>(c.knee)]);
        const float leg = length(foot - knee) + length(knee - at(clip[static_cast<size_t>(c.hip)]));
        const GroundAt g = under(c.foot, leg - foot.z, leg + foot.z);
        const bool there = chains && g.there && std::fabs(g.height + foot.z) <= leg;
        go(c.need, there ? -g.height : 0.0f, 1 - std::exp(-c.speed * seconds));
        chains_active_ |= c.need != 0.0f;
    }
    moving_ = !rest;
    return changed;
}

void FootPose::apply(Pose& pose) const {
    if (!feet_active_ || pose.size() != joints_) return;
    for (PoseXform& b : pose) b.pos[2] += hips_;
    for (const Leg& l : legs_) {
        if (!l.ground) continue;
        const V3 foot = at(pose[static_cast<size_t>(l.foot)]);
        const float hip = pose[static_cast<size_t>(l.hip)].pos[2];
        V3 goal = foot;
        goal.z += l.left;
        // Lifted at most half of the way to the hip's height.
        if (foot.z > hip) goal.z = std::max(goal.z, (foot.z + hip) * 0.5f);
        const V3 hinge = [&] {
            const PoseXform& k = pose[static_cast<size_t>(l.knee)];
            return column(k, 0) * l.hinge[0] + column(k, 1) * l.hinge[1] + column(k, 2) * l.hinge[2];
        }();
        // The foot lies as the clip has it, plus the slope: the shin's turn is not its.
        Turn sole;
        sole.axis = {l.sole[0], l.sole[1], l.sole[2]};
        sole.angle = length(sole.axis);
        const float lifted = std::max(0.0f, hips_ - foot.z - l.rest);
        if (unit(sole.axis)) sole.angle /= 1 + lifted;
        else sole = {};
        bend(pose, l, goal, hinge, limits_.bend_from, limits_.bend_part, [&](const auto&) { return sole; });
    }
}

void FootPose::apply_chains(Pose& pose) const {
    if (!chains_active_ || pose.size() != joints_) return;
    for (const Chain& c : chains_) {
        const V3 foot = at(pose[static_cast<size_t>(c.foot)]), knee = at(pose[static_cast<size_t>(c.knee)]);
        // It bends the way it is bent.
        const V3 hinge = cross(foot - knee, at(pose[static_cast<size_t>(c.hip)]) - knee);
        bend(pose, c, foot + V3{0, 0, c.need}, hinge, c.bend_from, c.bend_part, [&](const auto& shin) {
            // Its underside goes on facing the way the clip has it.
            const Turn back = c.keep_sole ? between(shin(V3{0, 0, 1}), V3{0, 0, 1}) : Turn{};
            return [back, shin](V3 v) { return back(shin(v)); };
        });
    }
}

} // namespace castlemist::extract
