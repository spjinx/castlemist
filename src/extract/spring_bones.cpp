/// @file
/// @brief castlemist/extract/spring_bones.h: the client's pendulums, one step of 1/60 second at a time.

#include "castlemist/extract/spring_bones.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <unordered_map>

namespace castlemist::extract {
namespace {

using castlemist::granny::PoseXform;
using castlemist::granny::detail::poseM3Mul;
using castlemist::granny::detail::poseM3Vec;
using castlemist::model::SpringBone;
using castlemist::model::SpringValue;
using castlemist::model::kSpringValues;
using namespace castlemist::model;   // the flags

constexpr float kStep = 1.0f / 60;       ///< the client's own numbers are made for this
constexpr float kLongest = 0.5f;
constexpr float kGravity = 384;          ///< units a second, for gravity 1
constexpr float kFastest = 10000;
constexpr float kJump = 100;             ///< a bone above that moves further in one step was put elsewhere
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kStillTurn = 0.012f;     ///< radians a second nobody sees
constexpr float kStillFor = 0.4f;

struct V {
    float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(V a) { return std::sqrt(dot(a, a)); }
/// Of length 1; nothing stays nothing.
V unit(V a) {
    const float d = dot(a, a);
    return d >= 1e-12f ? a * (1 / std::sqrt(d)) : V{};
}
/// The part of @p a along @p b.
V along(V a, V b) {
    const float d = dot(b, b);
    return d >= 1e-12f ? b * (dot(a, b) / d) : V{};
}
V load(const float p[3]) { return {p[0], p[1], p[2]}; }
void store(V a, float p[3]) { p[0] = a.x, p[1] = a.y, p[2] = a.z; }
bool finite(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

/// About @p axis (length 1), right-handed.
V turned(V a, V axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return a * c + cross(axis, a) * s + axis * (dot(axis, a) * (1 - c));
}

/// The turn that takes @p a to @p b: an axis of length 1 and 0 to pi.
struct Turn {
    V axis{1, 0, 0};
    float angle = 0;
};
Turn between(V a, V b) {
    a = unit(a), b = unit(b);
    if (dot(a, a) == 0 || dot(b, b) == 0) return {};
    const V n = cross(a, b);
    const float s = length(n), c = dot(a, b);
    if (s >= 1e-6f) return {n * (1 / s), std::atan2(s, c)};
    if (c > 0) return {};
    const V side = std::fabs(a.x) <= 0.999f ? cross(a, {1, 0, 0}) : V{0, 0, 1};
    return {unit(side), kPi};
}

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
Quat quat(Turn t) {
    const float s = std::sin(t.angle * 0.5f);
    return {t.axis.x * s, t.axis.y * s, t.axis.z * s, std::cos(t.angle * 0.5f)};
}
/// @p b first, then @p a.
Quat operator*(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
            a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
/// @p part of the way from no turn to @p q, the short way round.
Quat share(Quat q, float part) {
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    const float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-7f) return {};
    const float half = std::atan2(s, q.w) * part, k = std::sin(half) / s;
    return {q.x * k, q.y * k, q.z * k, std::cos(half)};
}
void matrix(Quat q, float m[9]) {
    const float v[4] = {q.x, q.y, q.z, q.w};
    castlemist::granny::detail::poseQuatToM3(v, m);
}

V apply3(const float m[9], V a) {
    const float v[3] = {a.x, a.y, a.z};
    float o[3];
    poseM3Vec(m, v, o);
    return load(o);
}

/// False, and @p out nothing, when @p m has no way back.
bool inverse(const float m[9], float out[9]) {
    const V a{m[0], m[1], m[2]}, b{m[3], m[4], m[5]}, c{m[6], m[7], m[8]};
    const V bc = cross(b, c), ca = cross(c, a), ab = cross(a, b);
    const float det = dot(a, bc);
    if (!(std::fabs(det) > 1e-18f) || !std::isfinite(det)) {
        std::fill(out, out + 9, 0.0f);
        return false;
    }
    const V cols[3] = {bc * (1 / det), ca * (1 / det), ab * (1 / det)};
    for (int k = 0; k < 3; ++k) store({cols[k].x, cols[k].y, cols[k].z}, out + 3 * k);
    std::swap(out[1], out[3]), std::swap(out[2], out[6]), std::swap(out[5], out[7]);
    return true;
}

/// How far into a limit's soft part, shaped by its curve.
float shaped(uint8_t curve, float t) {
    switch (curve) {
    case 0: return t;
    case 2: return std::sqrt(std::max(t, 0.0f));
    case 3: return t * t;
    case 4: t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t);
    default: return 1;
    }
}

} // namespace

std::vector<SpringClip> spring_clips(const castlemist::granny::PoseMixer& mix) {
    std::vector<SpringClip> out;
    if (!mix.on()) return out;
    for (const castlemist::granny::MixLayer& l : mix.layers())
        if (!l.additive && l.clip >= 0 && static_cast<size_t>(l.clip) < mix.clips().size())
            out.push_back({&mix.clips()[static_cast<size_t>(l.clip)], l.time, l.weight});
    return out;
}

struct SpringRig::Work {
    std::vector<Place> given;    ///< a slot's place in its parent when it moves, else in the model
    std::vector<Place> world;    ///< in the model, moved so far
};

SpringRig::SpringRig(const std::vector<Bone>& bones) : rig_(bones.size()) {
    const auto parent = [&](size_t b) {   // the parent of a bone comes before it
        const int p = bones[b].parent;
        return p >= 0 && p < static_cast<int>(b) ? p : -1;
    };
    std::vector<char> moves(bones.size()), used(bones.size());
    std::vector<size_t> sprung;
    std::unordered_map<uint64_t, int> byToken;
    for (size_t b = 0; b < bones.size(); ++b) {
        byToken.try_emplace(bones[b].token, static_cast<int>(b));
        const int p = parent(b);
        if (!bones[b].spring || !bones[b].spring->active() || p < 0) continue;   // a root hangs on nothing
        sprung.push_back(b);
        moves[b] = 1;
        if (bones[b].spring->flags & kSpringTurnsParent) moves[static_cast<size_t>(p)] = 1;
        wind_ = wind_ || (*bones[b].spring)[SpringValue::Wind] != 0;
    }
    if (sprung.empty()) return;
    for (size_t b = 0; b < bones.size(); ++b)
        if (const int p = parent(b); p >= 0 && moves[static_cast<size_t>(p)]) moves[b] = 1;
    for (const size_t b : sprung) {
        used[static_cast<size_t>(parent(b))] = 1;
        for (const SpringLink& l : bones[b].spring->links)
            if (const auto it = byToken.find(l.bone); it != byToken.end()) {
                used[static_cast<size_t>(it->second)] = 1;
                if (const int p = parent(static_cast<size_t>(it->second)); p >= 0) used[static_cast<size_t>(p)] = 1;
            }
    }
    for (size_t b = 0; b < bones.size(); ++b)
        if (const int p = parent(b); p >= 0 && moves[b]) used[static_cast<size_t>(p)] = 1;

    std::vector<int> slotOf(bones.size(), -1);
    for (size_t b = 0; b < bones.size(); ++b) {
        if (!moves[b] && !used[b]) continue;
        slotOf[b] = static_cast<int>(slots_.size());
        const int p = parent(b);
        slots_.push_back({static_cast<int>(b), p >= 0 ? slotOf[static_cast<size_t>(p)] : -1, moves[b] != 0});
    }

    // As made, in the model: the inverse of the bind matrix, for column vectors.
    const auto made = [&](size_t b) {
        Place out{{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
        const float* m = bones[b].inv_world;
        if (!m) return out;
        const float lin[9] = {m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]};
        if (!inverse(lin, out.lin)) return Place{{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
        store(apply3(out.lin, load(m + 12)) * -1, out.pos);
        return out;
    };
    for (const size_t b : sprung) {
        const SpringBone& file = *bones[b].spring;
        Spring s;
        s.file = bones[b].spring;
        s.slot = slotOf[b];
        s.above = slotOf[static_cast<size_t>(parent(b))];
        s.turned = file.flags & kSpringTurnsParent ? s.above : s.slot;
        std::vector<char> hangs(slots_.size());
        for (size_t k = static_cast<size_t>(s.turned) + 1; k < slots_.size(); ++k) {
            const int up = slots_[k].above;
            if (up < 0 || (up != s.turned && !hangs[static_cast<size_t>(up)])) continue;
            hangs[k] = 1;
            s.below.push_back(static_cast<int>(k));
        }
        if (bones[b].local_pos) std::copy_n(bones[b].local_pos, 3, s.rest);
        // Any direction across the bone will do, as long as it is always the same one (the client's 0x140d24ce0).
        const V n = unit(load(s.rest));
        const V side = std::fabs(n.z) > 0.999999f ? V{0, -n.z, n.y} : V{n.y, -n.x, 0};
        const V tangent = cross(n, side);
        store(tangent, s.tangent);
        const Place m = made(b), p = made(static_cast<size_t>(parent(b)));
        std::copy_n(m.pos, 3, s.made);
        store(apply3(p.lin, tangent), s.made_side);
        for (const SpringLink& l : file.links) {
            const auto it = byToken.find(l.bone);
            if (it == byToken.end()) continue;
            const int p2 = parent(static_cast<size_t>(it->second));
            if (p2 < 0) continue;
            // Up in the model, tipped by `angle` about -X and turned by `azimuth` about -Z, kept in the parent's axes.
            constexpr float kRad = kPi / 180;
            V dir = turned({0, -1, 0}, {-1, 0, 0}, -l.angle * kRad);
            dir = turned(dir, {0, 0, -1}, -l.azimuth * kRad);
            const float* m2 = bones[static_cast<size_t>(p2)].inv_world;
            if (m2) dir = {dir.x * m2[0] + dir.y * m2[4] + dir.z * m2[8], dir.x * m2[1] + dir.y * m2[5] + dir.z * m2[9],
                           dir.x * m2[2] + dir.y * m2[6] + dir.z * m2[10]};
            Link link{slotOf[static_cast<size_t>(it->second)], slotOf[static_cast<size_t>(p2)], {}, l.distance[0], l.distance[1]};
            store(dir, link.dir);
            s.links.push_back(link);
        }
        springs_.push_back(std::move(s));
    }
}

void SpringRig::take(const Pose& pose, std::vector<Place>& out) const {
    out.resize(slots_.size());
    for (size_t k = 0; k < slots_.size(); ++k) {
        const PoseXform& b = pose[static_cast<size_t>(slots_[k].bone)];
        std::copy_n(b.lin, 9, out[k].lin);
        std::copy_n(b.pos, 3, out[k].pos);
        if (!slots_[k].moves || slots_[k].above < 0) continue;
        const PoseXform& p = pose[static_cast<size_t>(slots_[static_cast<size_t>(slots_[k].above)].bone)];
        float back[9];
        inverse(p.lin, back);
        poseM3Mul(back, b.lin, out[k].lin);
        store(apply3(back, load(b.pos) - load(p.pos)), out[k].pos);
    }
}

void SpringRig::values(const SpringFrame& frame, std::vector<float>& out) const {
    out.resize(springs_.size() * kSpringValues);
    for (size_t i = 0; i < springs_.size(); ++i) std::copy_n(springs_[i].file->value, kSpringValues, out.begin() + static_cast<std::ptrdiff_t>(i * kSpringValues));
    bool any = false;
    for (size_t c = 0; c < frame.clip_count; ++c) any = any || (frame.clips[c].clip && !frame.clips[c].clip->springTracks.empty());
    if (!any) return;
    // Clips that play together: the mean by strength, of those that have a say.
    std::vector<float> sum(out.size()), weight(out.size());
    std::unordered_map<uint64_t, size_t> byToken;
    for (size_t i = 0; i < springs_.size(); ++i) byToken.try_emplace(springs_[i].file->bone, i);
    for (size_t c = 0; c < frame.clip_count; ++c) {
        const SpringClip& now = frame.clips[c];
        if (!now.clip || !(now.strength > 0)) continue;
        for (const castlemist::granny::SpringTrack& t : now.clip->springTracks) {
            const auto it = byToken.find(t.bone);
            if (it == byToken.end() || t.value >= kSpringValues) continue;
            float v[4] = {t.initial, 0, 0, 0};
            if (t.track >= 0 && static_cast<size_t>(t.track) < now.clip->vectorTracks.size())
                castlemist::granny::sample(now.clip->vectorTracks[static_cast<size_t>(t.track)].curve, now.seconds, v, 4);
            if (!std::isfinite(v[0])) continue;
            const size_t at = it->second * kSpringValues + t.value;
            sum[at] += v[0] * now.strength;
            weight[at] += now.strength;
        }
    }
    for (size_t k = 0; k < out.size(); ++k)
        if (weight[k] > 0) out[k] = sum[k] / weight[k];
}

void SpringRig::start(SpringState& state, const Place& model) const {
    state.bobs_.assign(springs_.size(), {});
    for (size_t i = 0; i < springs_.size(); ++i) {
        SpringState::Bob& b = state.bobs_[i];
        const V at = apply3(model.lin, load(springs_[i].made)) + load(model.pos);
        store(at, b.at);
        store(at, b.pivot);
        store(at, b.parent);
        store(apply3(model.lin, load(springs_[i].made_side)), b.tangent);
    }
}

template <bool Live>
float SpringRig::step(SpringState& state, Work& work, const Place& model, const Place& before, float h) const {
    const auto& slots = slots_;
    work.world.resize(slots.size());
    const auto hang = [&](size_t k) {
        const Place &p = work.world[static_cast<size_t>(slots[k].above)], &l = work.given[k];
        Place& w = work.world[k];
        poseM3Mul(p.lin, l.lin, w.lin);
        store(apply3(p.lin, load(l.pos)) + load(p.pos), w.pos);
    };
    for (size_t k = 0; k < slots.size(); ++k) {
        if (slots[k].moves && slots[k].above >= 0) hang(k);
        else work.world[k] = work.given[k];
    }

    // How the model itself moved: about its old place, and along.
    float modelTurn[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const V modelWas = load(before.pos), modelMoved = load(model.pos) - modelWas;
    if constexpr (Live) {
        float back[9];
        if (std::memcmp(model.lin, before.lin, sizeof model.lin) != 0 && inverse(before.lin, back)) poseM3Mul(model.lin, back, modelTurn);
    }

    const float kick = h / kStep;    // what pulls once a step in the client
    float fastest = 0;
    int cached = -1;                 // the client keeps the matrix of the bone above while the next spring has the same one
    float up[9], down[9];
    V origin;
    bool upright = false;
    for (size_t i = 0; i < springs_.size(); ++i) {
        const Spring& s = springs_[i];
        const uint32_t flags = s.file->flags;
        const float* value = &state.values_[i * kSpringValues];
        const auto of = [&](SpringValue v) { return value[static_cast<size_t>(v)]; };
        float blend = of(SpringValue::AnimBlend);
        if (!(flags & kSpringNoFade) && state.fade_ > 0) blend += (1 - blend) * std::min(state.fade_, 1.0f);
        if (cached != s.above) {
            const Place& p = work.world[static_cast<size_t>(s.above)];
            poseM3Mul(model.lin, p.lin, up);
            origin = apply3(model.lin, load(p.pos)) + load(model.pos);
            upright = inverse(up, down);
            cached = s.above;
        }
        if (!upright) continue;      // hidden: no size
        const auto out = [&](V a) { return apply3(up, a) + origin; };
        const auto in = [&](V a) { return apply3(down, a - origin); };

        SpringState::Bob bob = state.bobs_[i];
        V at = load(bob.at), pivot = load(bob.pivot);
        const V was = at;
        if constexpr (Live) {
            const V moved = origin - load(bob.parent);
            store(origin, bob.parent);
            if (dot(moved, moved) > kJump * kJump * std::max(kick * kick, 1e-6f)) {
                at = at + moved;
                pivot = pivot + moved;
            } else if (flags & (kSpringMovesAlong | kSpringMovesPartly)) {
                const V arm = at - modelWas;
                V d = apply3(modelTurn, arm) - arm + modelMoved;
                if (!(flags & kSpringMovesAlong)) d = d * std::clamp(1 - blend, 0.0f, 1.0f);
                at = at + d;
                pivot = pivot + d;
            }
        }
        V from = at;                 // where it would be with no speed
        bool stopped = false;        // a limit held it: no speed left into it
        V to = at;
        if constexpr (Live) {
            const bool keepsSpeed = (flags & (kSpringCone | kSpringStretch)) != 0;
            const float pull = keepsSpeed ? kick : 1.0f;
            V v = load(bob.slide);
            v.z += of(SpringValue::Gravity) * kGravity * pull;
            v = v + load(state.wind_) * (of(SpringValue::Wind) * kStep * pull);
            to = turned(at - pivot, load(bob.axis), bob.turn * h) + pivot + v * h;
        }

        V local = in(to);
        float len = length(local);
        if (len < 1e-6f) continue;
        V dir = local * (1 / len);
        Place& own = work.given[static_cast<size_t>(s.slot)];
        if (flags & kSpringRigRest) std::copy_n(s.rest, 3, own.pos);
        const V clip = load(own.pos);
        const float restLen = length(clip);
        if (restLen < 1e-6f) continue;
        const V rest = clip * (1 / restLen);
        V tangent = apply3(down, load(bob.tangent));
        tangent = tangent - along(tangent, rest);
        const V tangent0 = load(s.tangent);
        // Its side points along it: the client leaves such a bone to the clip, and for good if that stands still.
        if (dot(tangent, tangent) < 1e-6f) tangent = tangent0 - along(tangent0, rest);
        if (dot(tangent, tangent) < 1e-6f) continue;
        tangent = unit(tangent);
        const bool free = blend < 1;

        // Twist.
        Quat twist;
        if ((flags & kSpringTwist) && free) {
            Turn t = between(tangent0, tangent);
            const float side = dot(rest, cross(tangent0, tangent));
            if (t.angle > kPi / 2 && ((bob.side > 1e-6f && side < 1e-6f) || (bob.side < 1e-6f && side > 1e-6f)))
                t = {t.axis * -1, 2 * kPi - t.angle};     // it went on past half a turn
            else bob.side = side;
            const float start = of(SpringValue::TwistStart), stop = of(SpringValue::TwistStop);
            if (t.angle > start) {
                float k = start == stop ? 1 : (t.angle - start) / (stop - start), back = 0;
                if (!(k < 1)) k = 1, back = t.angle - stop;
                back += shaped(s.file->twistCurve, k) * of(SpringValue::TwistStrength) * h;
                back = std::min(back, t.angle - start);
                tangent = turned(tangent, t.axis, -back);
                t.angle -= back;
            }
            twist = quat(t);
        }

        // Cone.
        Quat lean;
        const auto rested = [&] { local = rest * len, dir = rest, lean = {}; };
        if (!(flags & kSpringCone) || !free) rested();
        else {
            float start = of(SpringValue::AngleStart), stop = of(SpringValue::AngleStop);
            bool gone = false;
            if (flags & kSpringEllipse) {
                const Turn t = between(dir - along(dir, rest), tangent);
                const float wide = std::fabs(std::sin(t.angle + of(SpringValue::TwistOffset))) * (of(SpringValue::EllipseRatio) - 1) + 1;
                start *= wide, stop *= wide;
            } else if (flags & kSpringHinge) {
                const V across = turned(tangent0, rest, -(of(SpringValue::TwistOffset) + kPi / 2));
                const V flat = dir - along(dir, across);
                if (dot(flat, flat) < 1e-6f) rested(), gone = true;
                else dir = unit(flat), local = dir * len;
            }
            if (!gone) {
                const Turn t = between(rest, dir);
                if (start < kPi && t.angle > start) {
                    const float k = start == stop ? 1 : (t.angle - start) / (stop - start);
                    float back = shaped(s.file->angleCurve, k) * of(SpringValue::AngleStrength) * h * kick;
                    const bool hard = t.angle - back > stop;
                    if (hard) back = t.angle - stop;
                    back = std::min(back, t.angle);
                    if (back != 0) dir = turned(dir, t.axis, -back), local = dir * len;
                    if (hard) from = out(local), stopped = true;
                    lean = quat({t.axis, t.angle - back});
                } else lean = quat(t);
            }
        }

        // Links: push it to the right side of the bones it is tied to, no further than the longest push.
        if (!s.links.empty()) {
            V sum, pushes[4];
            size_t n = 0;
            for (const Link& l : s.links) {
                const V d = unit(apply3(down, apply3(model.lin, apply3(work.world[static_cast<size_t>(l.from)].lin, load(l.dir)))));
                const V other = in(apply3(model.lin, load(work.world[static_cast<size_t>(l.at)].pos)) + load(model.pos));
                const float far = dot(local - other, d);
                const float want = far < l.least ? l.least : far > l.most ? l.most : far;
                if (want == far || n >= 4) continue;
                pushes[n] = d * (want - far);
                sum = sum + pushes[n++];
            }
            if (n) {
                float most = 0;
                for (size_t k = 0; k < n; ++k) {
                    const V p = along(pushes[k], sum);
                    most = std::max(most, dot(p, p));
                }
                if (const float all = dot(sum, sum); all > 1e-6f && most < all) sum = sum * std::sqrt(most / all);
                local = local + sum;
                len = length(local);
                dir = len > 1e-6f ? local * (1 / len) : V{};
                from = from + apply3(up, sum);
                stopped = true;
                if ((flags & kSpringCone) && free) lean = quat(between(rest, dir));
            }
        }

        // Longer and shorter.
        const auto onto = [&](float want) {   // `from` at that distance
            from = out(unit(stopped ? local : in(from)) * want);
            stopped = true;
        };
        if (!(flags & kSpringStretch) || !free) {
            local = dir * restLen;
            if (stopped) from = out(unit(in(from)) * restLen);
        } else {
            const float off = restLen - len, way = off < 0 ? -1.0f : 1.0f, much = std::fabs(off);
            const bool inner = off > 0;
            const float start = of(inner ? SpringValue::InnerStart : SpringValue::OuterStart);
            const float stop = of(inner ? SpringValue::InnerStop : SpringValue::OuterStop);
            if (stop < 1e-6f) local = dir * restLen;
            else if (much > start) {
                const float k = start == stop ? 1 : (much - start) / (stop - start);
                float back = shaped(inner ? s.file->innerCurve : s.file->outerCurve, k) *
                             of(inner ? SpringValue::InnerStrength : SpringValue::OuterStrength) * h * kick;
                if (much - back > stop) {
                    back = much - stop;
                    onto(restLen - stop * way);
                }
                local = local + dir * (std::min(back, much) * way);
            }
        }

        // Into the pose.
        const float localLen = length(local);
        const Quat all = share(lean * twist, blend <= 1e-6f ? 1.0f : 1 - std::min(blend, 1.0f));
        float m[9];
        matrix(all, m);
        const bool ok = finite(local) && std::isfinite(m[0]) && std::isfinite(m[4]) && std::isfinite(m[8]) && finite(tangent);
        if (!ok) {   // start this one again from where the clip has it
            if constexpr (Live) {
                bob = {};
                store(out(clip), bob.at);
                store(origin, bob.pivot);
                store(origin, bob.parent);
                store(apply3(up, tangent0), bob.tangent);
                state.bobs_[i] = bob;
            }
            continue;
        }
        const float mixedLen = blend <= 1e-6f ? localLen : localLen + (restLen - localLen) * std::min(blend, 1.0f);
        float turnedLin[9];
        if (flags & kSpringTurnsParent) {
            Place &p = work.world[static_cast<size_t>(s.turned)], &g = work.given[static_cast<size_t>(s.turned)];
            poseM3Mul(p.lin, m, turnedLin);
            std::copy_n(turnedLin, 9, p.lin);
            poseM3Mul(g.lin, m, turnedLin);
            std::copy_n(turnedLin, 9, g.lin);
            store(rest * mixedLen, own.pos);
        } else {
            poseM3Mul(m, own.lin, turnedLin);
            std::copy_n(turnedLin, 9, own.lin);
            V place = local;
            if (blend > 1e-6f) {
                const Turn t = between(local, clip);
                place = unit(turned(local, t.axis, t.angle * std::min(blend, 1.0f))) * mixedLen;
            }
            store(place, own.pos);
            hang(static_cast<size_t>(s.slot));
        }
        for (const int k : s.below) hang(static_cast<size_t>(k));

        if constexpr (Live) {
            const V end = out(local), side = apply3(up, tangent);
            fastest = std::max(fastest, length(end - was) / std::max(length(end - origin), 1e-3f) / h);
            fastest = std::max(fastest, length(unit(side) - unit(load(bob.tangent))) / h);
            store(end, bob.at);
            store(side, bob.tangent);
            store(origin, bob.pivot);
            V slide;
            if (flags & kSpringStretch) slide = along(end - from, end - origin) * (1 / h);
            bob.turn = 0;
            store({1, 0, 0}, bob.axis);
            if (flags & kSpringCone) {
                const V a = from - origin, b = end - origin;
                if (dot(a, a) >= 1e-6f && dot(b, b) >= 1e-6f) {
                    const Turn t = between(a, b);
                    store(t.axis, bob.axis);
                    bob.turn = t.angle / h;
                }
            }
            if (const float drag = of(SpringValue::Drag); drag > 1e-6f) {
                const float keep = std::max(1 - drag * h, 0.0f);
                slide = slide * keep;
                bob.turn *= keep;
            }
            const auto held = [](float v) { return std::clamp(v, -kFastest, kFastest); };
            store({held(slide.x), held(slide.y), held(slide.z)}, bob.slide);
            state.bobs_[i] = bob;
        }
    }
    return fastest;
}

void SpringRig::put(const Work& work, Pose& pose) const {
    for (size_t k = 0; k < slots_.size(); ++k) {
        if (!slots_[k].moves) continue;
        PoseXform& b = pose[static_cast<size_t>(slots_[k].bone)];
        std::copy_n(work.world[k].lin, 9, b.lin);
        std::copy_n(work.world[k].pos, 3, b.pos);
    }
}

bool SpringRig::advance(SpringState& state, const Pose& pose, const SpringFrame& frame) const {
    if (!any() || pose.size() < rig_) return false;
    std::vector<Place> given;
    take(pose, given);
    std::vector<float> values_now;
    values(frame, values_now);
    Place model{{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
    if (const float* m = frame.placement) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) model.lin[r * 3 + c] = m[c * 4 + r];
        std::copy_n(m + 12, 3, model.pos);
    }
    if (state.bobs_.size() != springs_.size()) {
        state.clear();
        start(state, model);
        state.given_ = given;
        state.model_ = model;
        state.values_ = std::move(values_now);
        state.fade_ = frame.fade;
        std::copy_n(frame.wind, 3, state.wind_);
        settle(state, pose, frame);
        return true;
    }
    const auto same_places = [](const Place* a, const Place* b, size_t n) {
        const auto *x = reinterpret_cast<const float*>(a), *y = reinterpret_cast<const float*>(b);
        for (size_t k = 0; k < n * 12; ++k)
            if (!(std::fabs(x[k] - y[k]) <= 1e-5f * std::max(1.0f, std::fabs(x[k])))) return false;
        return true;
    };
    static_assert(sizeof(Place) == 12 * sizeof(float));
    const bool blowing = wind_ && std::memcmp(state.wind_, frame.wind, sizeof state.wind_) != 0;
    const bool same = !blowing && state.fade_ == frame.fade && state.values_ == values_now && given.size() == state.given_.size() &&
                      same_places(&model, &state.model_, 1) && same_places(given.data(), state.given_.data(), given.size());
    if (same && state.resting_) return false;
    state.values_ = std::move(values_now);
    state.fade_ = frame.fade;
    std::copy_n(frame.wind, 3, state.wind_);
    if (!same) state.resting_ = false;
    const float seconds = std::isfinite(frame.seconds) ? std::clamp(frame.seconds, 0.0f, kLongest) : 0.0f;
    if (seconds < 1e-6f) return !same;

    const int steps = std::max(1, static_cast<int>(std::ceil(seconds / kStep - 0.01f)));
    const float h = seconds / static_cast<float>(steps);
    Work work;
    float fastest = 0;
    Place before = state.model_;
    const bool mixes = steps > 1 && given.size() == state.given_.size();
    for (int n = 1; n <= steps; ++n) {
        const float part = static_cast<float>(n) / static_cast<float>(steps);
        const auto mix = [&](const Place& a, const Place& b) {
            Place o;
            for (int k = 0; k < 9; ++k) o.lin[k] = a.lin[k] + (b.lin[k] - a.lin[k]) * part;
            for (int k = 0; k < 3; ++k) o.pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * part;
            return o;
        };
        const bool last = n == steps;
        work.given = given;
        if (mixes && !last && !same)
            for (size_t k = 0; k < given.size(); ++k) work.given[k] = mix(state.given_[k], given[k]);
        const Place now = last ? model : mix(state.model_, model);
        fastest = std::max(fastest, step<true>(state, work, now, before, h));
        before = now;
    }
    state.given_ = std::move(given);
    state.model_ = model;
    state.calm_ = same && fastest < kStillTurn ? state.calm_ + seconds : 0;
    if (state.calm_ >= kStillFor) state.resting_ = true;
    return true;
}

void SpringRig::settle(SpringState& state, const Pose& pose, const SpringFrame& frame, float seconds) const {
    if (!any() || pose.size() < rig_) return;
    SpringFrame next = frame;
    next.seconds = kStep;
    if (!state.started()) {
        advance(state, pose, frame);
        return;
    }
    for (float t = 0; t < seconds && !state.resting_; t += kStep) advance(state, pose, next);
}

void SpringRig::apply(const SpringState& state, Pose& pose) const {
    if (!state.started() || state.bobs_.size() != springs_.size() || pose.size() < rig_) return;
    Work work;
    take(pose, work.given);
    step<false>(const_cast<SpringState&>(state), work, state.model_, state.model_, 0);   // reads only: Live is off
    put(work, pose);
}

SpringRig spring_rig(const ModelPreview& model) {
    return SpringRig::of(model.joints, [](const auto& name) { return castlemist::model::tokenizeBoneName(name); });
}

bool springs_show(const ModelPreview& model) {
    const SpringRig rig = spring_rig(model);
    if (!rig.any()) return false;
    std::vector<char> moved(model.joints.size(), 0);
    rig.each_moved([&](size_t b) { moved[b] = 1; });
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < moved.size() && moved[v.bidx[k]]) return true;
    }
    return false;
}

} // namespace castlemist::extract
