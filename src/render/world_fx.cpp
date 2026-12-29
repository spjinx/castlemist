/// @file
/// @brief The props' particles in WorldView (world_fx.h).

#include "world_fx.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/world/anim.h"
#include "detail/game_uniforms.h"
#include "detail/shaders.h"
#include "world_camera.h"
#include "world_materials.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

namespace {

constexpr float kRunInStep = 1.0f / 30;
constexpr int kRunInSteps = 120;            // four seconds
constexpr int kMaxRunInSteps = 450;         // a long clip: fifteen
constexpr size_t kMaxMotions = 8;           // clips of one model; past them, the resting effects
constexpr float kFadeFrom = 0.8f;           // of the reach

bool finite16(const Mat4& m) {
    for (float v : m.m)
        if (!std::isfinite(v)) return false;
    return true;
}

/// How much of @p limit is left after @p used, as a fade over its last fifth.
float room(float used, float limit) { return std::clamp((limit - used) / (limit * (1 - kFadeFrom)), 0.0f, 1.0f); }

uint32_t texture_of(const ModelPreview& m, size_t material) {
    if (material >= m.materials.size()) return 0;
    const int t = m.materials[material].diffuseTex;
    return t >= 0 && static_cast<size_t>(t) < m.textures.size() ? m.textures[static_cast<size_t>(t)].fileId : 0;
}

} // namespace

float fx_reach(float radius, const FxLimits& l) {
    return std::isfinite(radius) ? std::clamp(radius * l.reachPerRadius, l.reachMin, l.reachMax) : 0.0f;
}

std::vector<FxPick> pick_effects(const std::vector<FxPlace>& places, const float eye[3], const float planes[6][4],
                                 float farDist, const std::vector<uint32_t>& liveOf, const FxLimits& limits, const FxKinds& kinds) {
    std::vector<FxPick> found;
    for (size_t i = 0; i < places.size(); ++i) {
        const FxPlace& p = places[i];
        if (!(p.on == FxPlace::On::Prop ? kinds.props : p.on == FxPlace::On::Plant ? kinds.plants : kinds.plants && kinds.loosePlants)) continue;
        const float d[3] = {p.centre[0] - eye[0], p.centre[1] - eye[1], p.centre[2] - eye[2]};
        const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float edge = dist - p.radius;   // from inside the smoke it is at hand
        const float reach = p.fadeAway > 0 ? std::min(fx_reach(p.radius, limits), p.fadeAway * kinds.plantScale) : fx_reach(p.radius, limits);
        if (!(edge < reach) || !(edge < farDist)) continue;   // and what is not a number
        bool in = true;
        for (int k = 0; k < 6 && in; ++k)
            in = planes[k][0] * p.centre[0] + planes[k][1] * p.centre[1] + planes[k][2] * p.centre[2] + planes[k][3] > -p.radius;
        if (!in) continue;
        found.push_back({static_cast<uint32_t>(i), dist, std::clamp((reach - edge) / (reach * (1 - kFadeFrom)), 0.0f, 1.0f)});
    }
    std::sort(found.begin(), found.end(), [](const FxPick& a, const FxPick& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.place < b.place;
    });
    std::vector<FxPick> out;
    size_t total = 0;
    for (FxPick f : found) {
        if (out.size() >= limits.places) break;
        const size_t n = f.place < liveOf.size() ? liveOf[f.place] : 0;
        if (!out.empty()) {
            if (total + n > limits.particles) continue;
            f.fade *= std::min(room(static_cast<float>(out.size()), static_cast<float>(limits.places)),
                               room(static_cast<float>(total + n), static_cast<float>(limits.particles)));
        }
        total += n;
        out.push_back(f);
    }
    return out;
}

float fx_fill(const SpriteSet& s, const Mat4& w, const float eye[3], const Vec3& fwd, float height, float aspect) {
    float total = 0;
    const auto at = [&](const PartVtx& v) { return transformPoint({v.x, v.y, v.z}, w); };
    for (size_t i = 0; i + 5 < s.vtx.size(); i += 6) {   // two triangles: a b c, a c d
        const Vec3 a = at(s.vtx[i]), b = at(s.vtx[i + 1]), c = at(s.vtx[i + 2]);
        const Vec3 n = cross(sub(b, a), sub(c, a));      // the first one's length: the area of both
        const float depth = 0.5f * dot(Vec3{a.x + c.x - 2 * eye[0], a.y + c.y - 2 * eye[1], a.z + c.z - 2 * eye[2]}, fwd);
        const float area = std::sqrt(dot(n, n));
        if (depth <= 0 || !std::isfinite(area)) continue;
        total += std::min(1.0f, area / (depth * depth * height * height * aspect));
    }
    return total;
}

void append_bolts(const fxsim::Lightning& bolts, fx::Vec3 toEye, const std::function<float(uint32_t)>& gain, SpriteSet& out) {
    bolts.ribbons(toEye, [&](uint32_t material, const std::vector<fxsim::BoltCorner>& corners) {
        const float g = gain(material);
        if (g < 0) return;   // a distortion
        const auto start = static_cast<uint32_t>(out.vtx.size()), count = static_cast<uint32_t>(corners.size());
        for (const fxsim::BoltCorner& c : corners)   // lu, lv 0: no soft rim
            out.vtx.push_back({c.pos.x, c.pos.y, c.pos.z, c.u, c.v, 0, 0, c.colour[0] * g, c.colour[1] * g, c.colour[2] * g, c.colour[3] * kSpriteIntensity});
        if (!out.spans.empty() && out.spans.back().material == static_cast<int>(material)) out.spans.back().count += count;
        else out.spans.push_back({static_cast<int>(material), start, count});
    });
}

void append_sprites(const SpriteSet& s, const Mat4& w, float fade, std::vector<PartVtx>& out) {
    out.reserve(out.size() + s.vtx.size());
    for (const PartVtx& v : s.vtx) {
        PartVtx o = v;
        o.x = v.x * w.m[0] + v.y * w.m[4] + v.z * w.m[8] + w.m[12];
        o.y = v.x * w.m[1] + v.y * w.m[5] + v.z * w.m[9] + w.m[13];
        o.z = v.x * w.m[2] + v.y * w.m[6] + v.z * w.m[10] + w.m[14];
        o.a *= fade;
        out.push_back(o);
    }
}

Vec3 fx_to_model(const Vec3& v, const Mat4& w) {
    float c[3];
    for (int i = 0; i < 3; ++i) {
        const Vec3 axis{w.m[4 * i], w.m[4 * i + 1], w.m[4 * i + 2]};   // where the model's axis i goes
        const float l = std::sqrt(dot(axis, axis));
        c[i] = l > 1e-12f ? dot(v, axis) / l : 0.0f;
    }
    const float l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    return l > 1e-6f ? Vec3{c[0] / l, c[1] / l, c[2] / l} : v;
}

std::vector<uint32_t> world_effect_texture_ids(const ModelPreview& model) {
    std::vector<uint32_t> out;
    const auto add = [&](size_t material) {
        if (const uint32_t t = texture_of(model, material); t && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    };
    for (const ParticleCloudCPU& c : model.clouds) add(c.materialIndex);
    for (const LightningBoltCPU& b : model.lightning) add(b.materialIndex);
    return out;
}

namespace {

const auto kAnyBone = [](uint64_t) { return true; };

FxRun make_run(const ModelPreview& model, const fxsim::SimInput& in, uint32_t seed) {
    FxRun r;
    if (!model.clouds.empty()) {
        r.sim.emplace(in, seed, false);
        if (!r.sim->moving(kAnyBone)) r.sim.reset();
    }
    r.bolts = fxsim::Lightning(model, seed * 7919);
    return r;
}

/// Runs @p r in, and measures where its effects go. @p pose is called before each step with its time. False when
/// nothing shows: a burst that is over by now is never seen, for nothing starts it again.
template <class Pose>
bool run_in(FxRun& r, int steps, FxSphere& sphere, Pose pose) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < steps; ++i) {
        pose(i * kRunInStep);
        r.step(kRunInStep);
        if (i % 4) continue;
        r.bolts.grow_box(lo, hi);
        if (!r.sim) continue;
        const auto& emitters = r.sim->input().emitters;
        for (const fxsim::Particle& p : r.sim->frame().particles) {
            if (emitters[p.emitter].undrawn) continue;
            const float s = std::hypot(p.size[0], p.size[1]), at[3] = {p.pos.x, p.pos.y, p.pos.z};
            if (!std::isfinite(s + at[0] + at[1] + at[2])) continue;
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], at[k] - s);
                hi[k] = std::max(hi[k], at[k] + s);
            }
        }
    }
    if (r.sim && !r.sim->moving(kAnyBone)) r.sim.reset();
    if ((!r.sim && r.bolts.empty()) || !(lo[0] <= hi[0])) return false;
    float r2 = 0;
    for (int k = 0; k < 3; ++k) {
        sphere.centre[k] = 0.5f * (lo[k] + hi[k]);
        r2 += 0.25f * (hi[k] - lo[k]) * (hi[k] - lo[k]);
    }
    sphere.radius = std::sqrt(r2);
    return std::isfinite(sphere.radius);
}

} // namespace

FxMotion::FxMotion(const ModelPreview& model, size_t clip, uint64_t seq)
    : sequence(seq), joints_(model.joints), clip_(model.animClips[clip]) {
    rig_.resize(joints_.size());
    tokens_.resize(joints_.size());
    for (size_t i = 0; i < joints_.size(); ++i) {   // as WorldView's PoseRig
        const ModelJoint& j = joints_[i];
        rig_[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
        if (!j.name.empty()) tokens_[i] = castlemist::model::tokenizeBoneName(j.name);
    }
    tracks_ = castlemist::granny::trackIndexByName(clip_);
    if (clip < model.animClipVis.size()) shown_ = model.animClipVis[clip];
    const fxsim::SimInput in = fxsim::make_input(model);   // the clip says what is hidden, not the rest pose
    emitterBones_ = fxsim::emitter_bones(in, joints_.size(), [&](size_t i) { return joints_[i].name.c_str(); });
    run = make_run(model, in, 1);
}

void FxMotion::pose(double seconds) {
    const float t = static_cast<float>(clip_time(seconds, clip_.duration));
    castlemist::granny::composePose(rig_, &clip_, t, world_, &tracks_);
    if (run.sim) {
        const auto& emitters = run.sim->input().emitters;
        for (size_t i = 0; i < emitters.size(); ++i) {
            run.sim->set_hidden(i, !castlemist::extract::bone_visible_at(shown_, emitters[i].bone, t));
            const int b = i < emitterBones_.size() ? emitterBones_[i] : -1;
            if (b < 0 || static_cast<size_t>(b) >= world_.size()) continue;
            const auto& w = world_[static_cast<size_t>(b)];
            run.sim->set_joint(i, {w.pos[0], w.pos[1], w.pos[2]}, w.lin);
        }
    }
    if (run.bolts.empty()) return;
    run.bolts.set_joints(world_);
    run.bolts.set_hidden([&](int j) { return !castlemist::extract::bone_visible_at(shown_, tokens_[static_cast<size_t>(j)], t); });
}

std::shared_ptr<PreparedEffects> prepare_world_effects(const ModelPreview& model, size_t placements,
                                                       const std::vector<uint64_t>& sequences) {
    if (placements == 0) return nullptr;
    auto fx = std::make_shared<PreparedEffects>();
    for (const EffectLightCPU& l : model.effectLights)
        if (l.intensity > 0) fx->lights.push_back(l);
    if (model.clouds.empty() && model.lightning.empty()) return fx->lights.empty() ? nullptr : fx;
    PreparedEffects& out = *fx;
    // The placements that play a clip, one motion for each clip; the others share the resting runs.
    size_t still = 0;
    std::vector<uint64_t> none;
    for (size_t i = 0; i < placements; ++i) {
        const uint64_t seq = i < sequences.size() ? sequences[i] : 0;
        const auto has = [&](uint64_t s) { return std::any_of(out.motions.begin(), out.motions.end(), [&](const auto& m) { return m->sequence == s; }); };
        if (seq == 0 || std::find(none.begin(), none.end(), seq) != none.end()) { ++still; continue; }
        if (has(seq)) continue;
        const int c = castlemist::world::resolve_prop_clip(model.animClipTokens, seq);
        if (c >= 0 && static_cast<size_t>(c) < model.animClips.size() && out.motions.size() < kMaxMotions) {
            auto m = std::make_unique<FxMotion>(model, static_cast<size_t>(c), seq);
            const float length = std::isfinite(model.animClips[static_cast<size_t>(c)].duration) ? model.animClips[static_cast<size_t>(c)].duration : 0.0f;
            const int steps = std::clamp(static_cast<int>(std::min(length, 60.0f) / kRunInStep), kRunInSteps, kMaxRunInSteps);
            if (!run_in(m->run, steps, m->sphere, [&](double t) { m->pose(t); })) m->run = {};
            out.motions.push_back(std::move(m));
            continue;
        }
        none.push_back(seq);
        ++still;
    }
    if (still > 0) {
        const fxsim::SimInput in = fxsim::make_input(model, fxsim::Bones::AtRest);
        const size_t variants = std::min<size_t>(still, kFxVariants);
        for (size_t v = 0; v < variants; ++v) {
            FxRun r = make_run(model, in, static_cast<uint32_t>(v + 1));
            FxSphere sphere;
            if (!run_in(r, kRunInSteps, sphere, [](double) {})) break;
            if (v == 0) out.sphere = sphere;
            out.runs.push_back(std::move(r));
        }
    }
    const bool moves = std::any_of(out.motions.begin(), out.motions.end(), [](const auto& m) { return m->run.sim || !m->run.bolts.empty(); });
    if (out.runs.empty() && !moves) {
        out.motions.clear();
        return out.lights.empty() ? nullptr : fx;
    }
    for (size_t i = 0; i < model.materials.size(); ++i) {   // as geometry.cpp fills GpuMaterial's particle half
        const ModelMaterialCPU& m = model.materials[i];
        FxMaterial o;
        o.texture = texture_of(model, i);
        if (m.hasRenderState) {
            o.hasRenderState = true;
            o.renderState = m.renderState;
            o.straight = ((m.renderState >> 12) & 0xf) == 5;
            o.gain = m.sceneDistortion ? -1.0f : m.colourTimesTwo ? 2.0f : 1.0f;
        }
        out.materials.push_back(o);
    }
    return fx;
}

// ---- the models --------------------------------------------------------------

void WorldFx::reset() {
    live_.clear();
    places_.clear();
    variant_.clear();
    clock_ = -1;
    stats_ = {};
    made_ = nullptr;   // the next device may have the same address
}

void WorldFx::add(uint32_t m, std::shared_ptr<PreparedEffects> fx, const std::vector<FxAt>& placements) {
    if (!fx || (fx->runs.empty() && fx->motions.empty())) return;
    if (live_.count(m)) {
        std::vector<FxPlace> places;
        std::vector<uint32_t> variants;
        for (size_t i = 0; i < places_.size(); ++i) {
            if (places_[i].model == m) continue;
            places.push_back(places_[i]);
            variants.push_back(variant_[i]);
        }
        places_ = std::move(places);
        variant_ = std::move(variants);
    }
    uint32_t n = 0;
    for (const FxAt& at : placements) {
        const Mat4& world = at.world;
        if (!finite16(world)) continue;
        size_t run = fx->runs.size();
        for (size_t i = 0; at.sequence != 0 && i < fx->motions.size(); ++i)
            if (fx->motions[i]->sequence == at.sequence) run = fx->runs.size() + i;
        const bool moves = at.sequence != 0 && run < fx->runs.size() + fx->motions.size() && !fx->motions.empty() &&
                           fx->motions[run - fx->runs.size()]->sequence == at.sequence;
        if (moves) {
            const FxRun& r = fx->motions[run - fx->runs.size()]->run;
            if (!r.sim && r.bolts.empty()) continue;   // its clip shows none
        } else {
            if (fx->runs.empty()) continue;
            run = n++ % fx->runs.size();
        }
        const FxSphere& sphere = moves ? fx->motions[run - fx->runs.size()]->sphere : fx->sphere;
        FxPlace p;
        p.model = m;
        p.world = world;
        const Vec3 c = transformPoint({sphere.centre[0], sphere.centre[1], sphere.centre[2]}, world);
        p.centre[0] = c.x; p.centre[1] = c.y; p.centre[2] = c.z;
        float scale = 0;
        for (int i = 0; i < 3; ++i)
            scale = std::max(scale, std::sqrt(world.m[4 * i] * world.m[4 * i] + world.m[4 * i + 1] * world.m[4 * i + 1] +
                                              world.m[4 * i + 2] * world.m[4 * i + 2]));
        p.radius = sphere.radius * scale;
        p.on = at.on;
        p.fadeAway = at.fadeAway;
        places_.push_back(p);
        variant_.push_back(static_cast<uint32_t>(run));
    }
    live_.insert_or_assign(m, std::move(fx));
    stats_.emitters = static_cast<int>(places_.size());
}

FxRun& WorldFx::run_of(size_t place) {
    PreparedEffects& l = *live_.at(places_[place].model);
    const size_t v = variant_[place];
    return v < l.runs.size() ? l.runs[v] : l.motions[v - l.runs.size()]->run;
}

bool WorldFx::nearest(const float from[3], int model, float centre[3], float& radius) const {
    const FxPlace* best = nullptr;
    float bestD = 0;
    for (const FxPlace& p : places_) {
        if (model >= 0 && p.model != static_cast<uint32_t>(model)) continue;
        const float d = std::hypot(p.centre[0] - from[0], p.centre[1] - from[1], p.centre[2] - from[2]);
        if (!best || d < bestD) { best = &p; bestD = d; }
    }
    if (!best) return false;
    for (int k = 0; k < 3; ++k) centre[k] = best->centre[k];
    radius = best->radius;
    return true;
}

// ---- drawing -----------------------------------------------------------------

bool WorldFx::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    vb_.Reset();
    vbCap_ = 0;
    blends_.clear();
    const char* src = shaders::kParticle;
    ComPtr<ID3DBlob> vs, ps, straight, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "world_fx", nullptr, nullptr, "VSPart", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(src, std::strlen(src), "world_fx", nullptr, nullptr, "PSPart", "ps_5_0", 0, 0, &ps, &err)) ||
        FAILED(D3DCompile(src, std::strlen(src), "world_fx", nullptr, nullptr, "PSPartStraight", "ps_5_0", 0, 0, &straight, &err)))
        return false;
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    static_assert(sizeof(PartVtx) == 44);
    if (FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreatePixelShader(straight->GetBufferPointer(), straight->GetBufferSize(), nullptr, &psStraight_)) ||
        FAILED(dev->CreateInputLayout(el, 4, vs->GetBufferPointer(), vs->GetBufferSize(), &il_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(Mat4);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    // Additive; the shader has multiplied by the alpha. Only the colour is written.
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &add_))) return false;
    // The soft disc a cloud without a texture draws with (device.cpp, g_softDisc).
    constexpr int S = 64;
    std::vector<uint8_t> px(S * S * 4, 255);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            const float a = std::clamp(1.0f - std::hypot((x + 0.5f) / S * 2 - 1, (y + 0.5f) / S * 2 - 1), 0.0f, 1.0f);
            px[static_cast<size_t>(y * S + x) * 4 + 3] = static_cast<uint8_t>(a * a * 255);
        }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = S;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA sd{px.data(), S * 4, 0};
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(dev->CreateTexture2D(&td, &sd, &tex)) || FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &disc_))) return false;
    failed_ = false;
    return true;
}

/// The cloud material's own blend (its render state), else additive.
ID3D11BlendState* WorldFx::blend_of(ID3D11Device* dev, const FxMaterial* m) {
    if (!m || !m->hasRenderState) return add_.Get();
    const auto it = blends_.find(m->renderState);
    if (it != blends_.end()) return it->second ? it->second.Get() : add_.Get();
    ComPtr<ID3D11BlendState> b;
    D3D11_BLEND_DESC bd;
    if (game_blend_desc(m->renderState, 0x4000u, bd)) dev->CreateBlendState(&bd, &b);
    return blends_.emplace(m->renderState, b).first->second ? b.Get() : add_.Get();
}

int WorldFx::draw(const Frame& f) {
    if (!on_) return 0;
    const auto t0 = Clock::now();
    stats_.places = stats_.particles = 0;
    stats_.ms = 0;
    const float dt = clock_ < 0 ? 0.0f : static_cast<float>(std::clamp(f.clock - clock_, 0.0, 0.05));
    clock_ = f.clock;
    if (places_.empty() || !create(f.dev)) return 0;

    std::vector<uint32_t> liveOf(places_.size());   // before this step: a frame old at most
    for (size_t i = 0; i < places_.size(); ++i)
        liveOf[i] = static_cast<uint32_t>(run_of(i).live());
    std::vector<FxPick> picks = pick_effects(places_, f.cam->pos, f.planes, f.cam->farDist, liveOf, limits_, f.kinds);
    if (picks.empty()) return 0;

    // One step for each simulation that is shown.
    if (dt > 0) {
        std::vector<std::pair<uint32_t, uint32_t>> stepped;
        for (const FxPick& p : picks) stepped.emplace_back(places_[p.place].model, variant_[p.place]);
        std::sort(stepped.begin(), stepped.end());
        stepped.erase(std::unique(stepped.begin(), stepped.end()), stepped.end());
        for (const auto& [m, v] : stepped) {
            PreparedEffects& l = *live_.at(m);
            if (v < l.runs.size()) { l.runs[v].step(dt); continue; }
            FxMotion& moving = *l.motions[v - l.runs.size()];
            moving.pose(f.clock);
            moving.run.step(dt);
        }
    }

    struct Span { const FxMaterial* material; uint32_t start, count; };
    std::vector<Span> spans;
    vtx_.clear();
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    static const std::vector<EffectLightCPU> kNoLights;
    const auto material_of = [](const PreparedEffects& l, int i) {
        return i >= 0 && static_cast<size_t>(i) < l.materials.size() ? &l.materials[static_cast<size_t>(i)] : nullptr;
    };
    // The sprites, nearest first, as long as they do not cover the screen too often.
    struct Shown { const FxPlace* place; SpriteSet sprites; float fade; };
    std::vector<Shown> shown;
    stats_.fill = 0;
    const float height = 2 * std::tan(0.5f * f.cam->fovY);
    for (const FxPick& pick : picks) {
        const FxPlace& p = places_[pick.place];
        const PreparedEffects& l = *live_.at(p.model);
        const Vec3 r = fx_to_model(right, p.world), u = fx_to_model(up, p.world);
        // Fog: a particle has no colour of its own to turn to the fog's, so it thins out.
        const float fog = f.fogEnd > f.fogStart ? std::clamp((f.fogEnd - pick.distance) / (f.fogEnd - f.fogStart), 0.0f, 1.0f) : 1.0f;
        float fade = pick.fade * fog;
        if (fade <= 0.004f) continue;
        const FxRun& run = run_of(pick.place);
        SpriteSet s = build_sprites(run.sim ? &*run.sim : nullptr, kNoLights, {r.x, r.y, r.z}, {u.x, u.y, u.z},
                                          [&](int i) { const FxMaterial* m = material_of(l, i); return m ? m->gain : 1.0f; }, {}, kSpriteIntensity);
        const Vec3 eye = fx_to_model(Vec3{-fwd.x, -fwd.y, -fwd.z}, p.world);
        append_bolts(run.bolts, {eye.x, eye.y, eye.z}, [&](uint32_t i) { const FxMaterial* m = material_of(l, static_cast<int>(i)); return m ? m->gain : 1.0f; }, s);
        if (s.vtx.empty()) continue;
        const float fill = fx_fill(s, p.world, f.cam->pos, fwd, height, f.aspect);
        if (!shown.empty()) {
            if (stats_.fill + fill > limits_.fill) continue;
            fade *= room(stats_.fill + fill, limits_.fill);
        }
        stats_.fill += fill;
        shown.push_back({&p, std::move(s), fade});
    }
    // Far ones first: a near smoke lies over what is behind it.
    for (auto it = shown.rbegin(); it != shown.rend(); ++it) {
        const SpriteSet& s = it->sprites;
        const uint32_t base = static_cast<uint32_t>(vtx_.size());
        append_sprites(s, it->place->world, it->fade, vtx_);
        for (const SpriteSpan& sp : s.spans) {
            const FxMaterial* m = material_of(*live_.at(it->place->model), sp.material);
            if (!spans.empty() && spans.back().material == m && spans.back().start + spans.back().count == base + sp.start) spans.back().count += sp.count;
            else spans.push_back({m, base + sp.start, sp.count});
        }
        ++stats_.places;
        stats_.particles += static_cast<int>(s.vtx.size() / 6);
    }
    int draws = 0;
    if (!vtx_.empty()) {
        if (vbCap_ < vtx_.size()) {
            vb_.Reset();
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            vbCap_ = vtx_.size() * 3 / 2;
            bd.ByteWidth = static_cast<UINT>(vbCap_ * sizeof(PartVtx));
            if (FAILED(f.dev->CreateBuffer(&bd, nullptr, &vb_))) { vbCap_ = 0; return 0; }
        }
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(f.ctx->Map(vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
        std::memcpy(ms.pData, vtx_.data(), vtx_.size() * sizeof(PartVtx));
        f.ctx->Unmap(vb_.Get(), 0);
        if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
        std::memcpy(ms.pData, f.viewProj.m, sizeof(Mat4));
        f.ctx->Unmap(cb_.Get(), 0);
        const UINT stride = sizeof(PartVtx), zero = 0;
        f.ctx->IASetInputLayout(il_.Get());
        f.ctx->IASetVertexBuffers(0, 1, vb_.GetAddressOf(), &stride, &zero);
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
        f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
        f.ctx->PSSetSamplers(0, 1, &f.sampler);
        f.ctx->OMSetDepthStencilState(f.depth, 0);
        f.ctx->RSSetState(f.raster);
        for (const Span& s : spans) {
            ID3D11ShaderResourceView* srv = disc_.Get();
            if (s.material && s.material->texture) {
                // As the model view samples them: the stored values, not turned linear.
                const TextureCache::State st = f.textures->state(s.material->texture);
                if (st == TextureCache::State::Unknown) continue;   // still on its way
                if (ID3D11ShaderResourceView* t = f.textures->srv(s.material->texture, false)) srv = t;
            }
            ID3D11BlendState* blend = blend_of(f.dev, s.material);
            f.ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
            // A SrcAlpha blend multiplies by the alpha itself.
            f.ctx->PSSetShader(blend != add_.Get() && s.material->straight ? psStraight_.Get() : ps_.Get(), nullptr, 0);
            f.ctx->PSSetShaderResources(0, 1, &srv);
            f.ctx->Draw(s.count, s.start);
            ++draws;
        }
        ID3D11ShaderResourceView* none = nullptr;
        f.ctx->PSSetShaderResources(0, 1, &none);
        f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    }
    stats_.ms = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
    return draws;
}

} // namespace castlemist::render
