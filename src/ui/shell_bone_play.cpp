/// @file
/// @brief The bone scale sliders' values and pose (castlemist/ui/shell_bone_play.h).

#include "castlemist/ui/shell_bone_play.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::ui::shell {
namespace {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;

constexpr float kMaxTurn = 180.0f;     // degrees
constexpr float kLeastFactor = 0.01f;  // a scale of 0 has no inverse for the child bones

std::string token_name(uint64_t tok) {
    std::string s = cm::labelName64(tok);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

float finite(float v) { return std::isfinite(v) ? v : 0.0f; }

/// A region's share for a bone. Bounds that do not hold (min > max, not a number) count as none.
float share(const BoneTweak& b, float region) {
    region = finite(region);
    return b.min <= b.max ? std::clamp(region, b.min, b.max) : region;
}

// ---- affine maths: column vectors, v' = m * v + t --

struct Xform {
    double m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double t[3] = {0, 0, 0};
};

Xform operator*(const Xform& a, const Xform& b) {  // b first
    Xform o;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) o.m[r * 3 + c] = a.m[r * 3] * b.m[c] + a.m[r * 3 + 1] * b.m[3 + c] + a.m[r * 3 + 2] * b.m[6 + c];
        o.t[r] = a.t[r] + a.m[r * 3] * b.t[0] + a.m[r * 3 + 1] * b.t[1] + a.m[r * 3 + 2] * b.t[2];
    }
    return o;
}

Xform scaling(const double s[3]) {
    Xform o;
    o.m[0] = s[0], o.m[4] = s[1], o.m[8] = s[2];
    return o;
}

/// Turns about x, then y, then z, as ripper::apply_physique (there in row vectors).
Xform turn(double ax, double ay, double az) {
    const double k = 3.14159265358979323846 / 180.0;
    const double ca = std::cos(ax * k), sa = std::sin(ax * k), cb = std::cos(ay * k), sb = std::sin(ay * k),
                 cc = std::cos(az * k), sc = std::sin(az * k);
    Xform x, y, z;
    x.m[4] = ca, x.m[5] = -sa, x.m[7] = sa, x.m[8] = ca;
    y.m[0] = cb, y.m[2] = sb, y.m[6] = -sb, y.m[8] = cb;
    z.m[0] = cc, z.m[1] = -sc, z.m[3] = sc, z.m[4] = cc;
    return z * y * x;
}

/// A joint's bind transform in its parent, as granny::composePose builds it.
Xform bind_local(const ModelJoint& j) {
    float rot[9], lin[9];
    castlemist::granny::detail::poseQuatToM3(j.localQuat, rot);
    castlemist::granny::detail::poseM3Mul(rot, j.localScale, lin);
    Xform o;
    for (int i = 0; i < 9; ++i) o.m[i] = lin[i];
    for (int i = 0; i < 3; ++i) o.t[i] = j.localPos[i];
    return o;
}

/// "bone:ClavicleL" <-> "bone:ClavicleR"; "" when the name has no side.
std::string twin(const std::string& name) {
    if (name.empty()) return {};
    const char c = name.back();
    const char other = c == 'L' ? 'R' : c == 'R' ? 'L' : '\0';
    return other ? name.substr(0, name.size() - 1) + other : std::string();
}

struct Delta {
    double rotate[3] = {0, 0, 0}, scale[3] = {0, 0, 0}, move[3] = {0, 0, 0};
    double carried[3] = {0, 0, 0};  ///< the part of the scale that reaches the child bones
    bool any = false;
};

castlemist::granny::Curve constant(int dim, std::vector<float> values) {
    castlemist::granny::Curve c;
    c.fmt = castlemist::granny::F_Constant32f;
    c.dim = dim;
    c.knots = {0.0f};
    c.controls = std::move(values);
    return c;
}

} // namespace

// ---------------------------------------------------------------- values --

BoneScaleEdit::BoneScaleEdit(const ex::BoneScaleDoc& doc) {
    if (!doc.ok) return;
    for (const ex::BoneScaleRegion& r : doc.regions) {
        BoneRegionTweak g;
        g.name = r.name ? token_name(r.name) : std::string();
        if (g.name.empty()) g.name = "Region " + std::to_string(regions_.size() + 1);
        g.value = g.file_value = finite(r.value);
        for (const ex::BoneScaleBone& s : r.bones) {
            BoneTweak b;
            b.token = s.name;
            b.name = token_name(s.name);
            b.region = static_cast<int>(regions_.size());
            b.flags = s.flags;
            b.min = finite(s.min);
            b.max = finite(s.max);
            for (size_t k = 0; k < 3; ++k) {
                b.values[k] = finite(s.rotate[k]);
                b.values[3 + k] = finite(s.scale[k]);
                b.values[6 + k] = finite(s.translate[k]);
            }
            b.amount = share(b, g.value);
            b.file_amount = b.amount;
            b.file_values = b.values;
            g.bones.push_back(bones_.size());
            bones_.push_back(std::move(b));
        }
        regions_.push_back(std::move(g));
    }
}

bool BoneScaleEdit::changed() const {
    return std::any_of(bones_.begin(), bones_.end(), [](const BoneTweak& b) { return b.changed(); }) ||
           std::any_of(regions_.begin(), regions_.end(), [](const BoneRegionTweak& r) { return r.value != r.file_value; });
}

void BoneScaleEdit::set_region(size_t region, float value) {
    if (region >= regions_.size() || !std::isfinite(value)) return;
    BoneRegionTweak& r = regions_[region];
    r.value = std::clamp(value, std::min(-1.0f, r.file_value), std::max(1.0f, r.file_value));
    for (size_t i : r.bones) bones_[i].amount = share(bones_[i], r.value);
}

void BoneScaleEdit::set_amount(size_t bone, float amount) {
    if (bone < bones_.size() && std::isfinite(amount)) bones_[bone].amount = share(bones_[bone], amount);
}

std::pair<float, float> BoneScaleEdit::value_limit(size_t bone, int which) const {
    if (bone >= bones_.size() || which < 0 || which > 8) return {0.0f, 0.0f};
    const float v = std::fabs(bones_[bone].file_values[static_cast<size_t>(which)]);
    if (which < 3) return {-std::max(kMaxTurn, v), std::max(kMaxTurn, v)};
    if (which < 6) return {-std::max(1.0f, v), std::max(2.0f, v)};
    return {-std::max(5.0f, 2 * v), std::max(5.0f, 2 * v)};
}

void BoneScaleEdit::set_value(size_t bone, int which, float value) {
    if (bone >= bones_.size() || which < 0 || which > 8 || !std::isfinite(value)) return;
    const auto [low, high] = value_limit(bone, which);
    bones_[bone].values[static_cast<size_t>(which)] = std::clamp(value, low, high);
}

void BoneScaleEdit::reset_bone(size_t bone) {
    if (bone >= bones_.size()) return;
    bones_[bone].amount = bones_[bone].file_amount;
    bones_[bone].values = bones_[bone].file_values;
}

void BoneScaleEdit::reset_region(size_t region) {
    if (region >= regions_.size()) return;
    regions_[region].value = regions_[region].file_value;
    for (size_t i : regions_[region].bones) reset_bone(i);
}

void BoneScaleEdit::reset_all() {
    for (size_t r = 0; r < regions_.size(); ++r) reset_region(r);
}

std::string bone_scale_json(const BoneScaleEdit& edit, uint32_t base, uint32_t file) {
    using json = nlohmann::ordered_json;
    // Two decimals and more as the user sees them, not the float's own tail (0.2 -> 0.20000000298).
    const auto num = [](float v) { return std::round(static_cast<double>(v) * 1e5) / 1e5; };
    json regions = json::array();
    for (const BoneRegionTweak& r : edit.regions()) {
        json bones = json::array();
        for (size_t i : r.bones) {
            const BoneTweak& b = edit.bones()[i];
            const auto three = [&](size_t at) { return json::array({num(b.values[at]), num(b.values[at + 1]), num(b.values[at + 2])}); };
            json o{{"bone", b.name}, {"flags", b.flags}, {"min", num(b.min)}, {"max", num(b.max)},
                   {"rotate", three(0)}, {"scale", three(3)}, {"translate", three(6)}};
            if (b.amount != share(b, r.value)) o["amount"] = num(b.amount);
            bones.push_back(std::move(o));
        }
        regions.push_back({{"name", r.name}, {"value", num(r.value)}, {"bones", std::move(bones)}});
    }
    json out{{"base_id", base}, {"file_id", file}, {"changed", edit.changed()}, {"regions", std::move(regions)}};
    return out.dump(2);
}

// ------------------------------------------------------------------ pose --

std::vector<bool> bones_on_body(const ModelPreview& body, const BoneScaleEdit& edit) {
    std::unordered_map<uint64_t, bool> have;
    for (const ModelJoint& j : body.joints) have[cm::tokenizeBoneName(j.name)] = true;
    std::vector<bool> out;
    for (const BoneTweak& b : edit.bones()) out.push_back(have.count(b.token) != 0);
    return out;
}

BonePose bone_scale_pose(const ModelPreview& body, const BoneScaleEdit& edit) {
    BonePose out;
    out.carrier = std::make_shared<ModelPreview>();
    out.carrier->joints = body.joints;
    const size_t n = body.joints.size();

    std::unordered_map<uint64_t, size_t> by_token;
    std::unordered_map<std::string, size_t> by_name;
    for (size_t j = n; j-- > 0;) {  // the first of two joints with one name wins
        by_token[cm::tokenizeBoneName(body.joints[j].name)] = j;
        by_name[body.joints[j].name] = j;
    }
    std::vector<Delta> deltas(n);
    const auto add = [&](size_t j, const BoneTweak& b) {
        Delta& d = deltas[j];
        for (size_t k = 0; k < 3; ++k) {
            d.rotate[k] += double(b.amount) * b.values[k];
            d.scale[k] += double(b.amount) * b.values[3 + k];
            d.move[k] += double(b.amount) * b.values[6 + k];
            if (!(b.flags & kBoneScaleOwnOnly)) d.carried[k] += double(b.amount) * b.values[3 + k];
        }
        d.any = true;
    };
    for (const BoneTweak& b : edit.bones()) {
        if (b.amount == 0) continue;
        const auto at = by_token.find(b.token);
        if (at == by_token.end()) continue;
        add(at->second, b);
        if (!(b.flags & kBoneScaleBothSides)) continue;
        const auto other = by_name.find(twin(body.joints[at->second].name));
        if (other != by_name.end()) add(other->second, b);
    }

    // Per joint: `chain` is what its child bones hang on, `own` the part of its scale that
    // is its own. A child's track undoes its parent's `own`, so it does not see it.
    std::vector<std::array<double, 3>> own(n, {1.0, 1.0, 1.0});
    castlemist::granny::Anim clip;
    clip.name = "bone scales";
    clip.duration = 1.0f;
    for (size_t j = 0; j < n; ++j) {
        const Delta& d = deltas[j];
        const int p = body.joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < j;
        bool undo = false;
        if (child)
            for (double v : own[static_cast<size_t>(p)]) undo = undo || v != 1.0;
        if (!d.any && !undo) continue;  // it keeps its bind transform
        out.moved += d.any ? 1 : 0;

        Xform local = bind_local(body.joints[j]);
        if (undo) {
            const auto& o = own[static_cast<size_t>(p)];
            const double inverse[3] = {1 / o[0], 1 / o[1], 1 / o[2]};
            local = scaling(inverse) * local;
        }
        if (d.any) {
            Xform move = turn(d.rotate[0], d.rotate[1], d.rotate[2]);
            double all[3];
            for (size_t k = 0; k < 3; ++k) {
                move.t[k] = d.move[k];
                all[k] = std::max<double>(kLeastFactor, 1 + d.scale[k]);
                own[j][k] = all[k] / std::max<double>(kLeastFactor, 1 + d.carried[k]);
            }
            local = local * move * scaling(all);
        }
        castlemist::granny::Track track;
        track.name = body.joints[j].name;
        track.ori = constant(4, {0, 0, 0, 1});
        track.pos = constant(3, {float(local.t[0]), float(local.t[1]), float(local.t[2])});
        std::vector<float> lin(9);
        for (size_t k = 0; k < 9; ++k) lin[k] = static_cast<float>(local.m[k]);
        track.sca = constant(9, std::move(lin));
        clip.tracks.push_back(std::move(track));
    }
    out.carrier->animClips.push_back(std::move(clip));
    out.carrier->animClipUvs.resize(1);
    out.carrier->animClipConsts.resize(1);
    return out;
}

// ---------------------------------------------------------------- models --

std::vector<uint32_t> rank_bone_scale_models(const std::vector<BoneScaleUser>& users,
                                             const std::function<bool(uint32_t)>& is_model) {
    std::map<uint32_t, size_t> uses;
    for (const BoneScaleUser& u : users)
        for (uint32_t f : u)
            if (is_model && is_model(f)) {
                ++uses[f];
                break;
            }
    std::vector<uint32_t> out;
    for (const auto& u : uses) out.push_back(u.first);
    std::stable_sort(out.begin(), out.end(), [&](uint32_t a, uint32_t b) { return uses[a] > uses[b]; });
    return out;
}

std::string bone_no_model_line(BoneScaleModels::State state, bool any_model, const EmotePlay* play) {
    if (state == BoneScaleModels::Building) return "Finding the model. The first time, this reads the game's content list.";
    if (state == BoneScaleModels::NoIndex) return "No model to show: the model is found through the index, and none is open.";
    if (!any_model) return "No model to show: nothing in the game's content uses this file.";
    if (!play || play->why == EmoteWhy::Ok || play->why == EmoteWhy::Cancelled) return {};
    return "No model to show: " + play->message;
}

} // namespace castlemist::ui::shell
