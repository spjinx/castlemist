/// @file
/// @brief The baked particle/effect system: capture, simulation and billboard rendering.

#include "detail/state.h"
#include "castlemist/render/plant_view.h"

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/render/riders.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace castlemist::render {


// The playback state (generation, seed, speed, pause, solo) is in detail/state.h with the
// rest of the view's state: every model view has its own (castlemist/render/model_view.h).

void set_show_effects(bool on) {
    g_show_effects = on;
    if (!on && g_fxSim) g_fxSim = std::make_unique<fxsim::Sim>(g_fxSim->input(), g_fxSeed, false);   // start over when shown again
}
const fxsim::Sim* effect_sim() { return g_fxSim.get(); }
uint64_t effect_generation() { return g_fxGeneration; }
void restart_effects(uint32_t seed) {
    g_fxSeed = seed;
    if (!g_fxSim) return;
    g_fxSim = std::make_unique<fxsim::Sim>(g_fxSim->input(), seed, false);
    g_fxSim->set_luck(fxsim::Luck::UntilSeen, seed);
}
void set_effect_solo(const std::vector<bool>& mask) { g_fxSolo = mask; }
void set_effect_time(float seconds) {
    if (g_fxSim) { const fxsim::SimInput in = g_fxSim->input(); fxsim::seek(*g_fxSim, in, g_fxSeed, 1.0f / 60.0f, seconds, false); }
}
void set_effect_speed(float factor) { g_fxSpeed = std::clamp(factor, 0.05f, 8.0f); }
void set_effects_paused(bool paused) { g_fxPaused = paused; }
bool show_effects() { return g_show_effects; }
bool has_effects() { return effects_present(); }
bool has_windy_effects() {
    if (!g_fxSim) return false;
    const auto& all = g_fxSim->input().emitters;
    return std::any_of(all.begin(), all.end(), [](const fxsim::EmitterIn& e) { return !e.undrawn && fxsim::goes_by_wind(e.e); });
}
// The effect lights are still discs: only the particles move.
static bool effects_moving() {
    return g_show_effects && !g_fxPaused && g_fxSim &&
           g_fxSim->moving([](uint64_t bone) { return g_parts.bone_visible(bone); });
}
bool is_animating() { return g_anim_playing && (g_clip_run.more() || animation_has_motion(g_clip_index)); }
bool moves_by_itself() {
    if (g_scene_mode && g_scene_shown) return has_scrolling_materials();
    return is_animating() || g_aim_at_once || g_aim.moving() || g_stand.moving() || (springs_shown() && g_spring_state.moving()) || riders_move_alone() || worn_moving() || plants_moving() || cloth_enabled() || effects_moving() || has_scrolling_materials();
}
void effect_stats(int& clouds, int& emitters, int& lights, int& live) {
    clouds = (int)g_fxClouds.size(); emitters = (int)g_fxEmitters.size();
    lights = (int)g_fxLights.size(); live = g_fxSim ? (int)g_fxSim->frame().particles.size() : 0;
}
void set_show_skeleton(bool show) {
    g_show_skeleton = show;
    if (show && (g_mix.on() || springs_shown())) rebuild_skel_lines();   // these leave the hidden lines alone
}
bool has_skeleton() { return g_has_skeleton; }


// ---- particle system: capture, simulate, render ----------------------------
void clear_effects() {
    g_fxClouds.clear(); g_fxEmitters.clear(); g_fxLights.clear();
    g_fxSim.reset();
    g_fxBones.clear();
    g_fxPosed = false;
    g_fxLate = true;
    g_fx_qpc_init = false;
}

void capture_effects(const ModelPreview& model) {
    clear_effects();
    ++g_fxGeneration;
    if (!model.hasEffects()) return;
    // At rest: the bones the zeropose clip hides spawn nothing.
    fxsim::SimInput in = fxsim::make_input(model, fxsim::Bones::AtRest);
    g_fxClouds = in.clouds;
    for (const auto& e : in.emitters) g_fxEmitters.push_back(e.e);
    g_fxLights = model.effectLights;
    // Which bone each emitter rides, by token, once: a clip's pose moves it (update_particles).
    g_fxBones = fxsim::emitter_bones(in, model.joints.size(), [&](size_t i) { return model.joints[i].name.c_str(); });
    g_fxSim = std::make_unique<fxsim::Sim>(std::move(in), g_fxSeed, false);
    g_fxSim->set_luck(fxsim::Luck::UntilSeen, g_fxSeed);
    g_fxSolo.clear();
}

bool effects_present() { return !g_fxClouds.empty() || !g_fxLights.empty(); }

// Each emitter on a bone goes where the clip has that bone now: what it spawns from here on
// starts there. With no clip the emitters are on their bind-pose joints, as make_input put them.
// A sim made anew (restart, seek, show) starts on the bind pose and is posed again here.
static void pose_effects() {
    if (!rig_posed() || g_fxBones.size() != g_fxSim->input().emitters.size()) {
        if (g_fxPosed) g_fxSim->reset_joints();
        g_fxPosed = false;
        return;
    }
    std::vector<castlemist::granny::PoseXform> world;
    compute_world(world);
    for (size_t i = 0; i < g_fxBones.size(); ++i) {
        const int b = g_fxBones[i];
        if (b < 0 || static_cast<size_t>(b) >= world.size()) continue;
        const castlemist::granny::PoseXform& w = world[static_cast<size_t>(b)];
        g_fxSim->set_joint(i, {w.pos[0], w.pos[1], w.pos[2]}, w.lin);
    }
    g_fxPosed = true;
}

void update_particles(float dt) {
    if (!g_show_effects || !g_fxSim || g_fxPaused) return void(g_fxLate = true);
    if (dt <= 0) return;
    // An emitter whose bone the clip hides at the playhead (with no clip: the rest clip) spawns nothing.
    const std::vector<fxsim::EmitterIn>& emitters = g_fxSim->input().emitters;
    for (size_t i = 0; i < emitters.size(); ++i) g_fxSim->set_hidden(i, !g_parts.bone_visible(emitters[i].bone));
    pose_effects();
    g_fxSim->set_wind(effects_wind(g_fxSim->frame().time));
    g_fxSim->set_filled(g_clip_index < 0 && !g_mix.on());
    const float speed = g_fxSpeed * g_playback_speed;
    g_fxSim->step(std::min(dt, 0.05f) * speed, // clamp big frame gaps (paused/minimized)
                  std::exchange(g_fxLate, false) ? fxsim::Came::Put : g_came, dt * speed);
}

void render_particles(const Mat4& mvp) {
    if (!g_show_effects || !g_partVs || !g_partIl) return;
    static const std::vector<fxsim::Particle> kNone;
    const std::vector<fxsim::Particle>& parts = g_fxSim ? g_fxSim->frame().particles : kNone;
    if (parts.empty() && g_fxLights.empty()) return;

    // Camera basis in model space (billboards face the camera): world right/up
    // are +X/+Y (fixed lookAt); the trackball model rotation g_rot maps model->
    // world for directions, so model-space basis = columns 0/1 of g_rot.
    Vec3 right{g_rot.m[0], g_rot.m[4], g_rot.m[8]};
    Vec3 up{g_rot.m[1], g_rot.m[5], g_rot.m[9]};

    const auto ink = [](int material) {
        return material >= 0 && material < (int)g_mats.size() ? g_mats[material].partInk : SpriteInk();
    };
    const SpriteSet sprites = build_sprites(g_fxSim.get(), g_fxLights, {right.x, right.y, right.z}, {up.x, up.y, up.z},
                                            ink, g_fxSolo, g_fxIntensity,
                                            g_subs.empty() ? 0.0f : g_radius * 0.5f);   // lights: see build_sprites
    draw_sprites(sprites, mvp, !g_subs.empty());
}

void draw_sprites(const SpriteSet& sprites, const Mat4& mvp, bool solid) {
    if (!g_partVs || !g_partIl) return;
    const std::vector<PartVtx>& vtx = sprites.vtx;
    if (vtx.empty()) return;

    // (re)alloc the dynamic VB
    if (g_partVbCap < vtx.size()) {
        g_partVb.Reset();
        D3D11_BUFFER_DESC vbd{};
        vbd.Usage = D3D11_USAGE_DYNAMIC; vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        vbd.ByteWidth = (UINT)(vtx.size() * sizeof(PartVtx) * 3 / 2 + 256);
        if (FAILED(g_dev->CreateBuffer(&vbd, nullptr, &g_partVb))) return;
        g_partVbCap = vbd.ByteWidth / sizeof(PartVtx);
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(g_partVb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, vtx.data(), vtx.size() * sizeof(PartVtx));
    g_ctx->Unmap(g_partVb.Get(), 0);
    // The depth of the model, for the sprites that fade out before it.
    const auto soft_of = [](int material) {
        return material >= 0 && material < (int)g_mats.size() ? g_mats[material].partSoft : 0.0f;
    };
    float planes[2] = {0, 0};
    bool deep = solid && std::any_of(sprites.spans.begin(), sprites.spans.end(),
                                               [&](const SpriteSpan& s) { return s.count && soft_of(s.material) > 0; });
    if (deep) deep = copy_depth();
    if (deep) {
        Vec3 eye; Mat4 view, proj;
        main_camera(eye, view, proj, planes);
    }
    float uploaded = -1;   // the soft edge and the law in g_partCb
    SpriteRule told;
    const auto upload = [&](float soft, const SpriteRule& rule) {   // mvp, soft edge and law
        if ((soft == uploaded && rule == told) || FAILED(g_ctx->Map(g_partCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
        const std::array<float, 16> edge = sprite_constants(rule, soft, planes[0], planes[1]);
        std::memcpy(ms.pData, mvp.m, 64);
        std::memcpy(static_cast<uint8_t*>(ms.pData) + 64, edge.data(), sizeof edge);
        g_ctx->Unmap(g_partCb.Get(), 0);
        uploaded = soft, told = rule;
    };

    // pipeline state: additive, depth-test on / write off, particle shaders
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->OMSetBlendState(g_blendAdd.Get(), bf, 0xffffffff);
    g_ctx->OMSetDepthStencilState(g_dssNoWrite.Get(), 0);
    g_ctx->RSSetState(g_rsSolid.Get());
    UINT stride = sizeof(PartVtx), off = 0;
    ID3D11Buffer* vbs[] = {g_partVb.Get()};
    g_ctx->IASetInputLayout(g_partIl.Get());
    g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &off);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_partVs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_partPs.Get(), nullptr, 0);
    ID3D11Buffer* cbs[] = {g_partCb.Get()};
    g_ctx->VSSetConstantBuffers(0, 1, cbs);
    g_ctx->PSSetConstantBuffers(0, 1, cbs);
    ID3D11ShaderResourceView* depth[] = {deep ? g_nvDepthSRV.Get() : nullptr};
    g_ctx->PSSetShaderResources(1, 1, depth);
    ID3D11SamplerState* samps[] = {g_samp.Get()};
    g_ctx->PSSetSamplers(0, 1, samps);

    for (const SpriteSpan& s : sprites.spans) {
        if (s.count == 0) continue;
        ID3D11ShaderResourceView* srv = g_softDisc.Get();
        if (s.material >= 0 && s.material < (int)g_mats.size() && g_mats[s.material].srv)
            srv = g_mats[s.material].srv.Get();
        ID3D11ShaderResourceView* srvs[] = {srv};
        g_ctx->PSSetShaderResources(0, 1, srvs);
        // The cloud material's own blend (its AMAT renderState: additive One/InvSrcColor,
        // premultiplied One/InvSrcAlpha, ...); additive when the material has none.
        ID3D11BlendState* blend = g_blendAdd.Get();
        if (s.material >= 0 && s.material < (int)g_mats.size() && g_mats[s.material].blend)
            blend = g_mats[s.material].blend.Get();
        g_ctx->OMSetBlendState(blend, bf, 0xffffffff);
        // A SrcAlpha source blend applies the alpha itself: give it unmultiplied colour.
        const bool straight = blend != g_blendAdd.Get() && g_mats[s.material].partStraight && g_partPsStraight;
        g_ctx->PSSetShader(straight ? g_partPsStraight.Get() : g_partPs.Get(), nullptr, 0);
        upload(deep ? soft_of(s.material) : 0.0f, s.rule);
        g_ctx->Draw(s.count, s.start);
    }
    // restore sane defaults for any following passes
    depth[0] = nullptr;
    g_ctx->PSSetShaderResources(1, 1, depth);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
}

// ==========================================================================
// Blender-style interactive transform gizmo
// ==========================================================================

} // namespace castlemist::render
