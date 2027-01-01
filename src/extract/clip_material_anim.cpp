/// @file
/// @brief Clip-driven material animation (clip_material_anim.h).

#include "castlemist/extract/clip_material_anim.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/native/granny_anim.hpp"

namespace castlemist::extract {

namespace {

// One animated target's value: a uvAnim (uvAnimId, type) or a constant (token).
struct UvValue {
    uint32_t uvAnimId = 0, type = 0;
    float x = 0;
};
struct ConstValue {
    uint32_t token = 0;
    float v[4] = {0, 0, 0, 0};
};

bool bound(const std::vector<ModelUvAnimBinding>& bindings, uint32_t uvAnimId) {
    for (const ModelUvAnimBinding& b : bindings)
        if (b.uvAnimId == uvAnimId) return true;
    return false;
}

UvValue* find_uv(std::vector<UvValue>& vals, uint32_t id, uint32_t type) {
    for (UvValue& u : vals)
        if (u.uvAnimId == id && u.type == type) return &u;
    return nullptr;
}
ConstValue* find_const(std::vector<ConstValue>& vals, uint32_t token) {
    for (ConstValue& c : vals)
        if (c.token == token) return &c;
    return nullptr;
}

// A curve whose stored values vary: the same test render/skeleton.cpp applies to bone tracks.
bool curve_varies(const castlemist::granny::Curve& c) {
    if (c.knots.size() <= 1 || c.dim <= 0) return false;
    const size_t nk = c.controls.size() / static_cast<size_t>(c.dim);
    if (nk <= 1) return false;
    for (int d = 0; d < c.dim; ++d) {
        float mn = c.controls[static_cast<size_t>(d)], mx = mn;
        for (size_t k = 1; k < nk; ++k) {
            const float v = c.controls[k * static_cast<size_t>(c.dim) + static_cast<size_t>(d)];
            mn = std::min(mn, v);
            mx = std::max(mx, v);
        }
        if (mx - mn > 1e-4f) return true;
    }
    return false;
}

} // namespace

void sample_clip_track(bool hasTrack, const castlemist::granny::Curve& curve, const float initial[4], float seconds,
                       float out[4]) {
    // The four floats the exporter reads too (vrchat_export.cpp const_anims_json); granny::sample
    // writes min(curve.dim, 4) of them, the rest keep `initial`.
    float v[16] = {initial[0], initial[1], initial[2], initial[3]};
    if (hasTrack && !curve.knots.empty()) seconds = std::min(seconds, curve.knots.back());
    if (hasTrack) castlemist::granny::sample(curve, seconds, v, curve.dim > 0 ? std::min(curve.dim, 4) : 4);
    for (int k = 0; k < 4; ++k) out[k] = v[k];
}

bool clips_touch_materials(const std::vector<castlemist::model::AnimClip>& clips) {
    for (const castlemist::model::AnimClip& c : clips)
        if (!c.uvAnims.empty() || !c.matConstAnims.empty()) return true;
    return false;
}

const ModelMatConstAnimCPU* clip_constant(const std::vector<ModelMatConstAnimCPU>& consts, uint32_t materialId, std::string_view name) {
    for (const ModelMatConstAnimCPU& k : consts)
        if (k.materialId == materialId && castlemist::model::decodeToken23(k.constToken) == name) return &k;
    return nullptr;
}

std::vector<ModelUvAnimBinding> uv_anim_bindings(const castlemist::model::Material& m) {
    std::vector<ModelUvAnimBinding> out;
    for (const auto& t : m.textures)
        if (t.uvAnimId != 0) out.push_back({t.uvIndex, t.uvAnimId});
    return out;
}

void clip_material_tracks(const castlemist::model::AnimClip& src, const castlemist::granny::Anim& decoded,
                          std::vector<ModelUvAnimCPU>& uvs, std::vector<ModelMatConstAnimCPU>& consts) {
    for (const auto& m : src.matConstAnims) {
        ModelMatConstAnimCPU k;
        k.materialId = m.materialId;
        k.constToken = m.constToken;
        for (int q = 0; q < 4; ++q) k.initial[q] = m.initial[q];
        if (const castlemist::granny::VectorTrack* vt = decoded.vectorTrack(m.trackGroup, m.vectorTrack)) {
            k.hasTrack = true;
            k.curve = vt->curve;
        }
        consts.push_back(std::move(k));
    }
    for (const auto& u : src.uvAnims) {
        ModelUvAnimCPU k;
        k.uvAnimId = u.uvAnimId;
        k.type = u.type;
        for (int q = 0; q < 4; ++q) k.initial[q] = u.initial[q];
        if (const castlemist::granny::VectorTrack* vt = decoded.vectorTrack(u.trackGroup, u.vectorTrack)) {
            k.hasTrack = true;
            k.curve = vt->curve;
        }
        uvs.push_back(std::move(k));
    }
}

bool material_has_clip_anims(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                             const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts,
                             uint32_t materialId, const std::vector<ModelUvAnimBinding>& bindings) {
    for (const auto& list : clipConsts)
        for (const ModelMatConstAnimCPU& k : list)
            if (k.materialId == materialId) return true;
    if (bindings.empty()) return false;
    for (const auto& list : clipUvs)
        for (const ModelUvAnimCPU& k : list)
            if (bound(bindings, k.uvAnimId)) return true;
    return false;
}

bool clip_material_has_motion(const std::vector<ModelUvAnimCPU>& uvs, const std::vector<ModelMatConstAnimCPU>& consts) {
    for (const ModelUvAnimCPU& k : uvs)
        if (k.hasTrack && curve_varies(k.curve)) return true;
    for (const ModelMatConstAnimCPU& k : consts)
        if (k.hasTrack && curve_varies(k.curve)) return true;
    return false;
}

int rest_clip_index(const std::vector<castlemist::granny::Anim>& clips) {
    for (size_t i = 0; i < clips.size(); ++i) {
        std::string n = clips[i].name;
        for (char& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (n == "zeropose") return static_cast<int>(i);
    }
    return -1;
}

ClipMaterialPlan build_clip_material_plan(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                                          const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts,
                                          int restClip, uint32_t materialId,
                                          const std::vector<ModelUvAnimBinding>& bindings) {
    ClipMaterialPlan plan;
    ClipMaterialFrame& out = plan.rest;
    std::vector<UvValue> uv;
    std::vector<ConstValue> cv;

    // Rest: the rest clip, then the others in file order; the first that lists a target
    // gives its initial value.
    auto restUvs = [&](const std::vector<ModelUvAnimCPU>& list) {
        for (const ModelUvAnimCPU& k : list)
            if (bound(bindings, k.uvAnimId) && !find_uv(uv, k.uvAnimId, k.type))
                uv.push_back({k.uvAnimId, k.type, k.initial[0]});
    };
    auto restConsts = [&](const std::vector<ModelMatConstAnimCPU>& list) {
        for (const ModelMatConstAnimCPU& k : list)
            if (k.materialId == materialId && !find_const(cv, k.constToken)) {
                ConstValue c;
                c.token = k.constToken;
                for (int q = 0; q < 4; ++q) c.v[q] = k.initial[q];
                cv.push_back(c);
            }
    };
    if (restClip >= 0 && static_cast<size_t>(restClip) < clipUvs.size()) restUvs(clipUvs[static_cast<size_t>(restClip)]);
    if (restClip >= 0 && static_cast<size_t>(restClip) < clipConsts.size())
        restConsts(clipConsts[static_cast<size_t>(restClip)]);
    for (const auto& list : clipUvs) restUvs(list);
    for (const auto& list : clipConsts) restConsts(list);

    for (const ConstValue& c : cv) {
        ClipMaterialFrame::Const o;
        o.token = c.token;
        for (int q = 0; q < 4; ++q) o.value[q] = c.v[q];
        out.consts.push_back(o);
    }

    // UV targets -> the UV sets of the textures carrying their id. claimedBy[n]: the
    // animated uvAnimId that drives set n (0 = none yet). Which sets a target drives does
    // not depend on the clip, only its value does, so it is resolved here once.
    for (const UvValue& u : uv)
        if (u.type != kUvAnimTypeU && u.type != kUvAnimTypeV) ++out.unknownTypes;
    // uvTarget[i]: uv[i]'s plan.uvTargets index, -1 while it drives no set.
    std::vector<int> uvTarget(uv.size(), -1);
    auto target_of = [&](size_t i) -> ClipMaterialPlan::UvTarget& {
        if (uvTarget[i] < 0) {
            uvTarget[i] = static_cast<int>(plan.uvTargets.size());
            plan.uvTargets.push_back({uv[i].uvAnimId, uv[i].type, uv[i].type == kUvAnimTypeV ? 1 : 0, 0});
        }
        return plan.uvTargets[static_cast<size_t>(uvTarget[i])];
    };
    uint32_t claimedBy[kClipUvSets] = {};
    for (const ModelUvAnimBinding& b : bindings) {
        if (b.uvIndex >= kClipUvSets) continue;
        int ui = -1, vi = -1;
        for (size_t i = 0; i < uv.size(); ++i) {
            if (uv[i].uvAnimId != b.uvAnimId) continue;
            if (uv[i].type == kUvAnimTypeU) ui = static_cast<int>(i);
            else if (uv[i].type == kUvAnimTypeV) vi = static_cast<int>(i);
        }
        if (ui < 0 && vi < 0) continue;
        uint32_t& owner = claimedBy[b.uvIndex];
        if (owner != 0 && owner != b.uvAnimId) { ++out.uvConflicts; continue; }
        owner = b.uvAnimId;
        const uint8_t bit = static_cast<uint8_t>(1u << b.uvIndex);
        out.uvDriven = static_cast<uint8_t>(out.uvDriven | bit);
        if (ui >= 0) {
            out.uvOffset[b.uvIndex][0] = uv[static_cast<size_t>(ui)].x;
            ClipMaterialPlan::UvTarget& t = target_of(static_cast<size_t>(ui));
            t.sets = static_cast<uint8_t>(t.sets | bit);
        }
        if (vi >= 0) {
            out.uvOffset[b.uvIndex][1] = uv[static_cast<size_t>(vi)].x;
            ClipMaterialPlan::UvTarget& t = target_of(static_cast<size_t>(vi));
            t.sets = static_cast<uint8_t>(t.sets | bit);
        }
    }

    // Per clip: the entries that overwrite a target when that clip is selected.
    plan.uvRefs.resize(clipUvs.size());
    for (size_t c = 0; c < clipUvs.size(); ++c)
        for (size_t e = 0; e < clipUvs[c].size(); ++e) {
            const ModelUvAnimCPU& k = clipUvs[c][e];
            for (size_t i = 0; i < plan.uvTargets.size(); ++i)
                if (plan.uvTargets[i].uvAnimId == k.uvAnimId && plan.uvTargets[i].type == k.type) {
                    plan.uvRefs[c].push_back({static_cast<uint32_t>(e), static_cast<uint32_t>(i)});
                    break;
                }
        }
    plan.constRefs.resize(clipConsts.size());
    for (size_t c = 0; c < clipConsts.size(); ++c)
        for (size_t e = 0; e < clipConsts[c].size(); ++e) {
            const ModelMatConstAnimCPU& k = clipConsts[c][e];
            if (k.materialId != materialId) continue;
            for (size_t i = 0; i < out.consts.size(); ++i)
                if (out.consts[i].token == k.constToken) {
                    plan.constRefs[c].push_back({static_cast<uint32_t>(e), static_cast<uint32_t>(i)});
                    break;
                }
        }
    return plan;
}

void eval_clip_material(const ClipMaterialPlan& plan, const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                        const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts, int clip, float seconds,
                        ClipMaterialFrame& out) {
    out = plan.rest;   // copy-assignment: `consts` keeps its capacity
    if (clip < 0) return;
    const size_t c = static_cast<size_t>(clip);
    if (c < plan.uvRefs.size() && c < clipUvs.size())
        for (const ClipMaterialPlan::Ref& r : plan.uvRefs[c]) {
            if (r.entry >= clipUvs[c].size() || r.target >= plan.uvTargets.size()) continue;
            const ModelUvAnimCPU& k = clipUvs[c][r.entry];
            const ClipMaterialPlan::UvTarget& t = plan.uvTargets[r.target];
            float v[4];
            sample_clip_track(k.hasTrack, k.curve, k.initial, seconds, v);
            for (int n = 0; n < kClipUvSets; ++n)
                if (t.sets >> n & 1u) out.uvOffset[n][t.axis] = v[0];
        }
    if (c < plan.constRefs.size() && c < clipConsts.size())
        for (const ClipMaterialPlan::Ref& r : plan.constRefs[c]) {
            if (r.entry >= clipConsts[c].size() || r.target >= out.consts.size()) continue;
            const ModelMatConstAnimCPU& k = clipConsts[c][r.entry];
            sample_clip_track(k.hasTrack, k.curve, k.initial, seconds, out.consts[r.target].value);
        }
}

void eval_clip_material(const std::vector<std::vector<ModelUvAnimCPU>>& clipUvs,
                        const std::vector<std::vector<ModelMatConstAnimCPU>>& clipConsts, int restClip, int clip,
                        float seconds, uint32_t materialId, const std::vector<ModelUvAnimBinding>& bindings,
                        ClipMaterialFrame& out) {
    const ClipMaterialPlan plan = build_clip_material_plan(clipUvs, clipConsts, restClip, materialId, bindings);
    eval_clip_material(plan, clipUvs, clipConsts, clip, seconds, out);
}

} // namespace castlemist::extract
