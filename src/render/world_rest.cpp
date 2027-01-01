/// @file
/// @brief What a model's rest clip changes (castlemist/render/world_rest.h).

#include "castlemist/render/world_rest.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/world/anim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include "world_lights.h"

namespace castlemist::render {

namespace {

namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

constexpr float kStep = 0.25f;       // game units: a quarter of an inch is not seen
constexpr float kTurn = 0.02f;
constexpr int kMostTimes = 48;       // looks at a clip

struct Box {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    void add(float x, float y, float z) {
        const float p[3] = {x, y, z};
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    }
};

/// Where matrix @p m (16 floats, row vectors) takes corner @p c of @p b.
std::array<float, 3> corner(const Box& b, int c, const float* m) {
    const float p[3] = {c & 1 ? b.hi[0] : b.lo[0], c & 2 ? b.hi[1] : b.lo[1], c & 4 ? b.hi[2] : b.lo[2]};
    std::array<float, 3> o{};
    for (int k = 0; k < 3; ++k) o[static_cast<size_t>(k)] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
    return o;
}

bool apart(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    for (size_t k = 0; k < 3; ++k)
        if (!(std::fabs(a[k] - b[k]) <= kStep)) return true;
    return false;
}

bool apart(const gr::PoseXform& a, const gr::PoseXform& b) {
    for (int k = 0; k < 3; ++k)
        if (!(std::fabs(a.pos[k] - b.pos[k]) <= kStep)) return true;
    for (int k = 0; k < 9; ++k)
        if (!(std::fabs(a.lin[k] - b.lin[k]) <= kTurn)) return true;
    return false;
}

/// The times to look at: a clip whose bones all stand still needs one. Uneven, so that a wave is not met at its beat.
std::vector<float> times_of(const gr::Anim& clip) {
    std::vector<float> t{0.0f};
    const float d = clip.duration;
    if (!std::isfinite(d) || d <= 0) return t;
    if (std::none_of(clip.tracks.begin(), clip.tracks.end(),
                     [](const gr::Track& k) { return k.pos.knots.size() > 1 || k.ori.knots.size() > 1 || k.sca.knots.size() > 1; }))
        return t;
    const int n = std::clamp(static_cast<int>(std::ceil(d * 4)), 8, kMostTimes);
    for (int i = 0; i < n; ++i) {
        const float part = static_cast<float>(i) * 0.618f;
        t.push_back(d * (static_cast<float>(i) + part - std::floor(part)) / static_cast<float>(n));
    }
    return t;
}

/// Whether @p u moves a picture along one of its two sides.
bool slides(const ModelUvAnimCPU& u) { return u.type == ex::kUvAnimTypeU || u.type == ex::kUvAnimTypeV; }

/// Whether clip @p c gives material @p mat values it does not have by itself, and with @p moves whether they change.
bool drives(const ModelPreview& m, size_t c, const ModelMaterialCPU& mat, bool& moves) {
    bool any = false;
    if (c < m.animClipUvs.size())
        for (const ModelUvAnimCPU& u : m.animClipUvs[c]) {
            if (!slides(u)) continue;   // not applied
            if (std::none_of(mat.uvAnimBindings.begin(), mat.uvAnimBindings.end(), [&](const ModelUvAnimBinding& b) { return b.uvAnimId == u.uvAnimId; })) continue;
            const bool goes = ex::clip_material_has_motion({u}, {});
            float at[4];
            ex::sample_clip_track(u.hasTrack, u.curve, u.initial, 0, at);
            any = any || goes || std::fabs(at[0] - std::round(at[0])) > 1e-3f;   // a whole length looks the same
            moves = moves || goes;
        }
    if (c < m.animClipConsts.size())
        for (const ModelMatConstAnimCPU& k : m.animClipConsts[c]) {
            if (k.materialId != mat.materialId) continue;
            const bool goes = ex::clip_material_has_motion({}, {k});
            float at[4];
            ex::sample_clip_track(k.hasTrack, k.curve, k.initial, 0, at);
            const std::string name = castlemist::model::decodeToken23(k.constToken);
            const auto own = std::find_if(mat.namedConstantVectors.begin(), mat.namedConstantVectors.end(),
                                          [&](const auto& v) { return v.first == name; });
            const bool same = own != mat.namedConstantVectors.end() &&
                              std::equal(own->second.begin(), own->second.end(), at, [](float a, float b) { return std::fabs(a - b) < 1e-3f; });
            any = any || goes || !same;
            moves = moves || goes;
        }
    return any;
}

/// What clip @p c does to the materials @p used, and with @p moves whether they change as it runs.
WorldClipLook look_of(const ModelPreview& m, size_t c, const std::set<uint32_t>& used, bool& moves) {
    WorldClipLook out;
    for (const uint32_t i : used) {
        if (i >= m.materials.size() || !drives(m, c, m.materials[i], moves)) continue;
        out.materials = true;
        const uint8_t id = m.materials[i].diffuseUvAnim;
        out.slides = out.slides || (id != 0 && c < m.animClipUvs.size() && std::any_of(m.animClipUvs[c].begin(), m.animClipUvs[c].end(), [&](const ModelUvAnimCPU& u) {
            return u.uvAnimId == id && slides(u);
        }));
    }
    return out;
}

} // namespace

WorldClipLook world_clip_look(const ModelPreview& m, uint64_t sequence) {
    WorldClipLook out;
    if (m.animClipUvs.empty() && m.animClipConsts.empty()) return out;
    std::set<uint32_t> used;
    for (const ModelMeshCPU& mesh : m.meshes) used.insert(mesh.materialIndex);
    bool moves = false;
    for (const int c : castlemist::world::resolve_prop_sequence(m.animClipTokens, sequence)) {
        const WorldClipLook one = look_of(m, static_cast<size_t>(c), used, moves);
        out.materials = out.materials || one.materials;
        out.slides = out.slides || one.slides;
    }
    return out;
}

WorldRest world_rest(const ModelPreview& m) {
    WorldRest out;
    std::vector<int> clips = castlemist::world::resolve_prop_sequence(m.animClipTokens, castlemist::world::rest_clip_token());
    std::erase_if(clips, [&](int c) { return static_cast<size_t>(c) >= m.animClips.size(); });
    if (clips.empty()) return out;

    std::map<int, Box> drawn;   // by joint: what hangs on it
    std::set<uint32_t> used;    // materials
    for (const ModelMeshCPU& mesh : m.meshes) {
        used.insert(mesh.materialIndex);
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0.004f && v.bidx[k] < m.joints.size()) drawn[static_cast<int>(v.bidx[k])].add(v.px, v.py, v.pz);
    }
    std::set<int> carriers;     // of effects
    std::set<uint64_t> bones;   // the same, by name
    const auto carry = [&](int joint) {
        if (joint < 0 || static_cast<size_t>(joint) >= m.joints.size()) return;
        carriers.insert(joint);
        bones.insert(castlemist::model::tokenizeBoneName(m.joints[static_cast<size_t>(joint)].name));
    };
    if (!m.clouds.empty()) {
        const fxsim::SimInput in = fxsim::make_input(m);
        for (const int j : fxsim::emitter_bones(in, m.joints.size(), [&](size_t i) { return m.joints[i].name.c_str(); })) carry(j);
    }
    for (const LightningBoltCPU& b : m.lightning) {
        carry(b.boneJoint);
        for (const LightningNodeCPU& n : b.nodes) carry(n.joint);
    }
    for (const StreakCPU& s : m.streaks) {
        carry(s.boneJoint);
        for (const uint32_t a : s.anchorIndices)
            if (a < m.streakAnchors.size()) carry(m.streakAnchors[a].boneJoint);
    }

    std::vector<gr::PoseBone> rig;
    for (const ModelJoint& j : m.joints) rig.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    static const float kNoTurn[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<gr::PoseXform> stored, first, now;
    gr::composePose(rig, nullptr, 0, stored, nullptr);
    std::map<int, std::array<std::array<float, 3>, 8>> began;
    for (const int clip : clips) {
        const auto c = static_cast<size_t>(clip);
        const gr::Anim& anim = m.animClips[c];
        const auto tracks = gr::trackIndexByName(anim);
        for (const float t : rig.empty() ? std::vector<float>{} : times_of(anim)) {
            if (out.bones && out.effects && out.moves) break;
            gr::composePose(rig, &anim, t, now, &tracks);
            if (first.empty()) first = now;
            for (const auto& [j, box] : drawn) {
                float skin[16];
                gr::skinMatrix(rig[static_cast<size_t>(j)], now[static_cast<size_t>(j)], skin);
                if (!std::all_of(skin, skin + 16, [](float v) { return std::isfinite(v); })) continue;
                const auto [was, fresh] = began.try_emplace(j);
                for (int k = 0; k < 8; ++k) {
                    const std::array<float, 3> at = corner(box, k, skin);
                    if (fresh) was->second[static_cast<size_t>(k)] = at;
                    const bool moved = apart(at, was->second[static_cast<size_t>(k)]);
                    out.moves = out.moves || moved;
                    out.bones = out.bones || moved || apart(at, corner(box, k, kNoTurn));
                }
            }
            for (const int j : carriers) {
                const auto i = static_cast<size_t>(j);
                const bool moved = apart(now[i], first[i]);
                out.moves = out.moves || moved;
                out.effects = out.effects || moved || apart(now[i], stored[i]);
            }
        }
        if (c < m.animClipVis.size())
            for (const auto& [bone, keys] : m.animClipVis[c])
                if (bones.count(bone) && std::any_of(keys.begin(), keys.end(), [&](float k) { return k > ex::kVisKeyEps && k < anim.duration - ex::kVisKeyEps; }))
                    out.effects = out.moves = true;
        const WorldClipLook look = look_of(m, c, used, out.moves);
        out.materials = out.materials || look.materials;
        out.slides = out.slides || look.slides;
    }
    for (const EffectLightCPU& l : m.effectLights) {
        const LightRun run = light_run(m, l, {clips, false});
        if (!light_changes(run)) continue;
        out.lights = true;
        out.moves = out.moves || light_moves(run);
    }
    if (out.bones || out.materials || out.effects || out.lights) out.clip = castlemist::world::rest_clip_token();
    return out;
}

void clip_slide(const ModelPreview& m, size_t clip, float seconds, uint32_t material, float by[2]) {
    if (clip >= m.animClipUvs.size() || material >= m.materials.size() || m.materials[material].diffuseUvAnim == 0) return;
    for (const ModelUvAnimCPU& u : m.animClipUvs[clip]) {
        if (u.uvAnimId != m.materials[material].diffuseUvAnim || !slides(u)) continue;
        float at[4];
        ex::sample_clip_track(u.hasTrack, u.curve, u.initial, seconds, at);
        if (std::isfinite(at[0])) by[u.type == ex::kUvAnimTypeV] += at[0];
    }
}

} // namespace castlemist::render
