/// @file
/// @brief The client's lightning (lightning.h).

#include "castlemist/fxsim/lightning.h"

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::fxsim {

namespace {

constexpr float kTwoPi = 6.2831855f;
constexpr int kMaxDepth = 32;          // the client's
constexpr int kMaxVisits = 512;        // nodes looked at for one strike
constexpr int kMaxStrikesPerStep = 16;
constexpr float kMaxFps = 1000;

fx::Vec3 add(fx::Vec3 a, fx::Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
fx::Vec3 sub(fx::Vec3 a, fx::Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
fx::Vec3 mul(fx::Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float length(fx::Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
fx::Vec3 unit(fx::Vec3 a) {
    const float l = length(a);
    return l > 1e-8f ? mul(a, 1 / l) : fx::Vec3{};
}
bool finite(fx::Vec3 a) { return std::isfinite(a.x + a.y + a.z); }

/// A range as the client samples it: no draw for a constant.
float sample2(const float r[2], fx::Rng& rng) { return fx::sample(fx::Range::from_min_max(r[0], r[1]), rng); }

/// Curve @p preset at t; @p back runs it from the end, @p under takes 1 - value.
float shaped(uint32_t preset, float t, bool back, bool under) {
    const float v = fx::curve_preset(preset, back ? 1 - t : t);
    return under ? 1 - v : v;
}

/// A stored colour (bytes B, G, R, A) as RGBA 0..1.
void unpack(uint32_t c, float out[4]) {
    out[0] = static_cast<float>(c >> 16 & 0xff) / 255;
    out[1] = static_cast<float>(c >> 8 & 0xff) / 255;
    out[2] = static_cast<float>(c & 0xff) / 255;
    out[3] = static_cast<float>(c >> 24) / 255;
}

bool sane(const LightningBoltCPU& b) {
    float sum = b.lifetime[0] + b.lifetime[1] + b.opacity[0] + b.opacity[1] + b.texOffset + b.texRange[0] + b.texRange[1] +
                b.texSpeed + b.thicknessRange[0] + b.thicknessRange[1] + b.variance + b.noise + b.colorPeriod + b.colorFalloff[0] +
                b.colorFalloff[1] + b.fps + b.frequency + b.probability;
    for (const LightningNodeCPU& n : b.nodes) sum += n.radius[0] + n.radius[1] + n.probability + n.updatePos;
    return std::isfinite(sum);
}

}  // namespace

float bolt_colour_weight(float frac, float perPeriod, const float falloff[2]) {
    const float x = frac * perPeriod, n = std::floor(x);
    float f = x - n;
    if (static_cast<int64_t>(n) & 1) f = 1 - f;
    const float span = falloff[1] - falloff[0];
    return span == 0 ? 0.0f : std::clamp((f - falloff[0]) / span, 0.0f, 1.0f);
}

Lightning::Lightning(const ModelPreview& model, uint32_t seed, bool from_start) : rng_{seed} {
    uint32_t system = 0;
    for (const LightningBoltCPU& b : model.lightning) {
        if (&b != model.lightning.data() && b.system != (&b - 1)->system) ++system;
        const size_t first_name = named_.size();
        for (size_t i = 0; b.system && i < b.nodes.size() && i <= 0xffff; ++i) named_.push_back({b.system, b.nodes[i].bone, -1, uint16_t(i), system});
        if (((b.flags & 0x40) && !from_start) || b.materialIndex >= model.materials.size() || b.nodes.empty() || !sane(b)) continue;
        if (!(b.probability > 0) || !(std::max(b.lifetime[0], b.lifetime[1]) > 0) || b.groupMax == 0) continue;
        Def d;
        d.b = b;
        for (size_t i = 0; i < b.nodes.size() && i <= 0xffff; ++i)
            if ((b.nodes[i].flags & 3) == 2) d.roots.push_back(static_cast<uint16_t>(i));
        d.interval = 1 / std::max(b.frequency, 0.01f);
        d.since = from_start ? d.interval : d.interval * rng_.u01();   // bolts of one map do not all strike together
        d.once = b.flags & 0x40;
        if (d.roots.empty()) continue;
        for (size_t i = first_name; i < named_.size(); ++i) named_[i].def = static_cast<int>(defs_.size());
        defs_.push_back(std::move(d));
    }
    if (defs_.empty()) return;
    std::vector<castlemist::granny::PoseBone> bones(model.joints.size());
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const ModelJoint& j = model.joints[i];
        bones[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
    }
    std::vector<castlemist::granny::PoseXform> bind;
    castlemist::granny::composePose(bones, nullptr, 0, bind);
    joints_.resize(own_joints_ = model.joints.size());
    for (size_t i = 0; i < joints_.size(); ++i) joints_[i].pos = {model.joints[i].pos[0], model.joints[i].pos[1], model.joints[i].pos[2]};
    set_joints(bind);
    const int rest = castlemist::extract::rest_visibility_clip(
        std::min(model.animClips.size(), model.animClipVis.size()), [&](size_t i) { return model.animClips[i].name; });
    if (rest >= 0)
        set_hidden([&](int j) {
            const std::string& name = model.joints[static_cast<size_t>(j)].name;
            return !name.empty() && !castlemist::extract::bone_visible_at(model.animClipVis[static_cast<size_t>(rest)],
                                                                         castlemist::model::tokenizeBoneName(name), 0.0f);
        });
}

void Lightning::set_joints(const std::vector<castlemist::granny::PoseXform>& world) {
    for (size_t i = 0; i < own_joints_ && i < world.size(); ++i) {
        const auto& w = world[i];
        if (!std::all_of(w.pos, w.pos + 3, [](float v) { return std::isfinite(v); }) ||
            !std::all_of(w.lin, w.lin + 9, [](float v) { return std::isfinite(v); }))
            continue;
        joints_[i].pos = {w.pos[0], w.pos[1], w.pos[2]};
        std::copy_n(w.lin, 9, joints_[i].lin);
    }
}

bool Lightning::tie(uint64_t system, uint64_t node, size_t slot) {
    const auto first = std::ranges::find(named_, system, &Named::system);
    const auto n = std::find_if(first, named_.end(), [&](const Named& x) { return x.system_index != first->system_index || x.node == node; });
    if (n == named_.end() || n->system_index != first->system_index) return false;
    if (n->def >= 0) defs_[static_cast<size_t>(n->def)].b.nodes[n->index].joint = static_cast<int>(own_joints_ + slot);
    if (joints_.size() <= own_joints_ + slot) joints_.resize(own_joints_ + slot + 1);
    return true;
}

void Lightning::set_tied(size_t slot, const castlemist::granny::PoseXform& at) {
    if (own_joints_ + slot >= joints_.size()) return;
    if (!std::all_of(at.pos, at.pos + 3, [](float v) { return std::isfinite(v); }) ||
        !std::all_of(at.lin, at.lin + 9, [](float v) { return std::isfinite(v); }))
        return;
    Joint& j = joints_[own_joints_ + slot];
    j.pos = {at.pos[0], at.pos[1], at.pos[2]};
    std::copy_n(at.lin, 9, j.lin);
}

void Lightning::set_hidden(const std::function<bool(int)>& hidden) {
    for (Def& d : defs_) d.hidden = d.b.boneJoint >= 0 && static_cast<size_t>(d.b.boneJoint) < joints_.size() && hidden(d.b.boneJoint);
}

fx::Vec3 Lightning::place(int joint, fx::Vec3 p) const {
    if (joint < 0 || static_cast<size_t>(joint) >= joints_.size()) return p;
    const Joint& j = joints_[static_cast<size_t>(joint)];
    const float* m = j.lin;
    return add(j.pos, {m[0] * p.x + m[1] * p.y + m[2] * p.z, m[3] * p.x + m[4] * p.y + m[5] * p.z, m[6] * p.x + m[7] * p.y + m[8] * p.z});
}

/// FUN_140b13cf0's shapes; 1 and 2 through FUN_140e1f170.
fx::Vec3 Lightning::node_offset(const LightningNodeCPU& n) {
    const float lo = n.radius[0], hi = n.radius[1];
    if (n.shape == 0) return fx::lightning_disc_offset(fx::Range::from_min_max(lo, hi), rng_);
    if (n.shape > 2) return {};
    const float r = lo == 0 ? hi : 1.0f;
    if (r == 0) return {};
    fx::Vec3 p;
    for (int i = 0; i < 64; ++i) {   // the client tries until one is inside
        p.z = 2 * r * rng_.u01() - r;
        p.y = 2 * r * rng_.u01() - r;
        p.x = 2 * r * rng_.u01() - r;
        const float l = length(p);
        if (l <= std::fabs(r) && l > 0) break;
    }
    if (lo != 0) p = mul(unit(p), lo + rng_.u01() * (hi - lo));
    if (n.shape == 1) p.z = -std::fabs(p.z);
    return p;
}

void Lightning::walk(uint32_t di, uint16_t ni, std::vector<uint16_t>& path, int& visits) {
    if (++visits > kMaxVisits || path.size() >= static_cast<size_t>(kMaxDepth) || live_.size() >= kMaxLive) return;
    const LightningBoltCPU& b = defs_[di].b;
    path.push_back(ni);
    bool leaf = true;
    for (uint16_t c : b.nodes[ni].children) {
        if (c >= b.nodes.size()) continue;
        if ((b.nodes[c].flags & 1) || !(rng_.u01() <= b.nodes[ni].probability / 100)) continue;   // its parent's chance
        leaf = false;
        walk(di, c, path, visits);
    }
    if (leaf && path.size() >= 2 && live_.size() < kMaxLive) {
        Bolt o;
        o.def = di;
        o.life = sample2(b.lifetime, rng_);
        o.texOffset = b.texOffset != 0 ? rng_.u01() * b.texOffset : 0.0f;
        o.opacity = sample2(b.opacity, rng_);
        o.seed = 1 + static_cast<uint32_t>(rng_.u01() * 2147483000.0f);
        o.thickness = sample2(b.thicknessRange, rng_);
        if (b.flipbook.present && b.flipbook.count > 0 && (b.flags & 0x100))
            o.firstFrame = static_cast<int>(rng_.u01() * static_cast<float>(b.flipbook.count));
        for (uint16_t i : path) {
            Node nd;
            nd.joint = b.nodes[i].joint;
            nd.follow = std::clamp(b.nodes[i].updatePos, 0.0f, 1.0f);
            nd.local = node_offset(b.nodes[i]);
            nd.spawned = place(nd.joint, nd.local);
            if (!finite(nd.spawned)) nd.spawned = {};
            o.nodes.push_back(nd);
        }
        if (o.life > 0) live_.push_back(std::move(o));
    }
    path.pop_back();
}

void Lightning::strike(uint32_t di) {
    const LightningBoltCPU& b = defs_[di].b;
    std::vector<uint16_t> path;
    int visits = 0;
    for (uint16_t root : defs_[di].roots) {
        if (visits > kMaxVisits || live_.size() >= kMaxLive) break;
        if (!(rng_.u01() <= b.probability / 100)) continue;
        const float lo = static_cast<float>(std::min(b.groupMin, 1000u)), hi = static_cast<float>(std::min(b.groupMax, 1000u));
        const int count = static_cast<int>(fx::sample(fx::Range::from_min_max(lo, hi), rng_));
        for (int i = 0; i < count && live_.size() < kMaxLive && visits <= kMaxVisits; ++i) walk(di, root, path, visits);
    }
}

void Lightning::step(float dt) {
    if (!(dt > 0) || defs_.empty()) return;
    for (Bolt& b : live_) {
        b.age += dt;
        const float fps = std::min(defs_[b.def].b.fps, kMaxFps);
        if (fps > 0 && (b.sinceSeed += dt) >= 1 / fps) {
            b.sinceSeed = std::fmod(b.sinceSeed, 1 / fps);
            fx::Rng next{b.seed};
            b.seed = 1 + static_cast<uint32_t>(next.u01() * 2147483000.0f);
        }
    }
    std::erase_if(live_, [](const Bolt& b) { return !(b.age < b.life); });
    for (uint32_t i = 0; i < defs_.size(); ++i) {
        Def& d = defs_[i];
        d.since += dt;
        for (int k = 0; d.since >= d.interval && k < kMaxStrikesPerStep; ++k) {
            d.since -= d.interval;
            if (d.hidden) continue;
            strike(i);
            if (d.once) d.interval = std::numeric_limits<float>::max(), d.since = 0;
        }
        d.since = std::min(d.since, d.interval);
    }
}

size_t Lightning::segments() const {
    size_t n = 0;
    for (const Bolt& b : live_) n += static_cast<size_t>(std::clamp<int>(defs_[b.def].b.numSegments, 1, kMaxPoints - 1));
    return n;
}

/// FUN_140c09ab0 (the ribbon), FUN_140c08650 (its colour), FUN_140c08c50 (the flipbook's row).
void Lightning::ribbons(fx::Vec3 toEye, const std::function<void(uint32_t, const std::vector<BoltCorner>&)>& out) const {
    std::vector<fx::Vec3> nodes;
    std::vector<BoltCorner> corners;
    struct Cut { fx::Vec3 pos, half; float along, colour[4]; };
    std::vector<Cut> cuts;
    for (const Bolt& bolt : live_) {
        const LightningBoltCPU& b = defs_[bolt.def].b;
        nodes.clear();
        for (const Node& n : bolt.nodes) {
            const fx::Vec3 now = n.follow > 0 ? place(n.joint, n.local) : n.spawned;
            nodes.push_back(add(n.spawned, mul(sub(now, n.spawned), n.follow)));
        }
        const float frac = std::clamp(bolt.age / bolt.life, 0.0f, 1.0f);
        const float opacity =
            std::clamp(shaped(b.opacityPreset, frac, (b.flags & 0x10) != 0, (b.flags & 0x20) != 0) * bolt.opacity, 0.0f, 1.0f);
        const float k = bolt_colour_weight(frac, b.colorPeriod != 0 ? 1 / b.colorPeriod : 0.0f, b.colorFalloff);
        float three[3][4];
        for (int c = 0; c < 3; ++c) {
            float from[4], to[4];
            unpack(b.colorBegin[c], from);
            unpack(b.colorEnd[c], to);
            for (int i = 0; i < 4; ++i) three[c][i] = from[i] + (to[i] - from[i]) * k;
            three[c][3] *= opacity;
        }
        float v0 = b.texRange[0], v1 = b.texRange[1];
        if (b.flipbook.present && b.flipbook.count > 0) {   // its frames are rows of the picture
            const auto& f = b.flipbook;
            const float at = std::clamp(bolt.age * f.fps, 0.0f, 1e6f);
            const int rows = std::max<int>(f.rows, 1);
            const int row = ((bolt.firstFrame + static_cast<int>(at)) % f.count + f.start) % rows;
            const float high = (v1 - v0) / static_cast<float>(rows);
            v0 += high * static_cast<float>(row);
            v1 = v0 + high;
        }
        const int points = std::clamp<int>(b.numSegments, 1, kMaxPoints - 1) + 1;
        fx::Rng rng{bolt.seed};
        float turn = rng.u01() * kTwoPi, wild = 1, along = 0;
        cuts.clear();
        for (int i = 0; i < points; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(points - 1);
            const fx::PathPoint p = fx::bolt_path_point(b.type, nodes, t);
            turn += (rng.u01() - 0.5f) * b.noise;
            wild += ((rng.u01() * b.noise + 0.5f) - wild) * 0.5f;
            const float a = wild * b.variance * shaped(b.variancePreset, t, (b.flags & 1) != 0, (b.flags & 2) != 0);
            const float cs = std::cos(turn), sn = std::sin(turn);
            const float half = bolt.thickness * shaped(b.thicknessPreset, t, (b.flags & 4) != 0, (b.flags & 8) != 0);
            const fx::Vec3 side = unit({toEye.y * p.tangent.z - toEye.z * p.tangent.y, toEye.z * p.tangent.x - toEye.x * p.tangent.z,
                                        toEye.x * p.tangent.y - toEye.y * p.tangent.x});
            Cut c{add(p.pos, {a * cs, a * sn, -a * sn * cs}), mul(side, half), 0, {}};
            if (i > 0) along += length(sub(c.pos, cuts.back().pos));
            c.along = along;
            const int part = t < 0.5f ? 0 : 1;
            const float w = t * 2 - static_cast<float>(part);
            for (int n = 0; n < 4; ++n) c.colour[n] = three[part][n] + (three[part + 1][n] - three[part][n]) * w;
            cuts.push_back(c);
        }
        if (!(along > 0) || !std::isfinite(along)) continue;
        corners.clear();
        const auto corner = [&](const Cut& c, float s, float v) {
            BoltCorner o;
            o.pos = add(c.pos, mul(c.half, s));
            o.u = b.texSpeed * bolt.age + bolt.texOffset + c.along / along;
            o.v = v;
            std::copy_n(c.colour, 4, o.colour);
            return o;
        };
        bool good = true;
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            const BoltCorner q[4] = {corner(cuts[i], -1, v0), corner(cuts[i], 1, v1), corner(cuts[i + 1], 1, v1), corner(cuts[i + 1], -1, v0)};
            for (const BoltCorner& c : q) good = good && finite(c.pos);
            for (int n : {0, 1, 2, 0, 2, 3}) corners.push_back(q[n]);
        }
        if (good) out(b.materialIndex, corners);
    }
}

void Lightning::grow_box(float lo[3], float hi[3]) const {
    for (const Def& d : defs_) {
        if (d.hidden) continue;
        const LightningBoltCPU& b = d.b;
        const float wide = std::fabs(b.variance) + std::max(std::fabs(b.thicknessRange[0]), std::fabs(b.thicknessRange[1]));
        for (const LightningNodeCPU& n : b.nodes) {
            const fx::Vec3 c = place(n.joint, {});
            float scale = 1;
            if (n.joint >= 0 && static_cast<size_t>(n.joint) < joints_.size()) {
                const float* m = joints_[static_cast<size_t>(n.joint)].lin;
                scale = 0;
                for (int i = 0; i < 3; ++i) scale = std::max(scale, length({m[i], m[3 + i], m[6 + i]}));
            }
            const float r = wide + std::max(std::fabs(n.radius[0]), std::fabs(n.radius[1])) * scale, at[3] = {c.x, c.y, c.z};
            if (!std::isfinite(r + at[0] + at[1] + at[2])) continue;
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], at[k] - r);
                hi[k] = std::max(hi[k], at[k] + r);
            }
        }
    }
}

}  // namespace castlemist::fxsim
