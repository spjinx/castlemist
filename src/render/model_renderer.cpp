/// @file
/// @brief The single-model render entry point and the orbit camera.

#include "detail/state.h"
#include "detail/effect_alpha.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/native/gw2model_types.hpp"

#include "castlemist/render/model_view.h"
#include "castlemist/render/plant_view.h"
#include "world_plants.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <d3dcompiler.h>

namespace castlemist::render {

namespace {
// Every Present here uses sync interval 0: no wait for the vertical blank. This
// surface paints from WM_PAINT on the UI thread, per screen refresh while anything moves,
// and Present(1, 0) held that thread for a whole refresh each time (16.6 ms, 32 ms
// off-screen; UI2 audit F2), so the list and the keyboard only ran between frames.
// The swap chain is windowed, so DWM composes it (no tearing) and the frame
// pacer (castlemist/ui/frame_pacer.h) sets the rate.
constexpr UINT kPresentSync = 0;

// The reconstruction shaders' vertex layout, with the UV set the material's picture is on.
ID3D11InputLayout* layout_of(const MaterialGPU* m) {
    return m && m->uvSet > 0 && m->uvSet < 8 ? g_ilUv.set[m->uvSet - 1].Get() : g_il.Get();
}

// Full: a material whose constants a clip animates (its fades, its colours, `opacity`) takes the
// selected clip's values at the playhead, or the rest values with no clip
// (clip_material_anim.h); re-read only when the clip or the playhead changed. The haunted door
// 499261's energy planes are black at rest, and 3769589's shadow fades in.
void update_clip_materials() {
    const int clipNow = (g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size())) ? g_clip_index : -1;
    const float clipT = clipNow >= 0 ? g_anim_time : 0.0f;
    static castlemist::extract::ClipMaterialFrame frame;   // reused scratch
    static LiveConstants now;
    for (MaterialGPU& g : g_mats) {
        if (!g.watched || (g.watchClip == clipNow && g.watchTime == clipT)) continue;
        g.watchClip = clipNow;
        g.watchTime = clipT;
        frame.clear();
        castlemist::extract::eval_clip_material(g.watched->plan, g_clip_uvs, g_clip_consts, clipNow, clipT, frame);
        now.clear();
        for (const auto& c : frame.consts)
            now.push_back({castlemist::model::decodeToken23(c.token), {c.value[0], c.value[1], c.value[2], c.value[3]}});
        const EffectLook look = effect_look(g.watched->material, &now);
        std::copy_n(look.tint, 4, g.tint);
        g.hidden = look.hidden;
        g.gateBlack = look.gateBlack;
        set_gate_colours(g.glass.cb, g.watched->material, &now);
    }
}
} // namespace

void orbit(float dyaw, float dpitch) {
    // Free trackball: compose the drag as world-space rotations (yaw about Y,
    // pitch about X) applied *after* the current orientation. No clamped axis
    // and no gimbal lock, so the model tumbles freely in every direction.
    Mat4 inc = mul(rotY(dyaw), rotX(dpitch));
    g_rot = mul(g_rot, inc);
}

void zoom(float factor) {
    if (g_fov_y == kMainFovY) {
        g_dist = std::clamp(g_dist * factor, 0.2f, 20.0f);
        return;
    }
    // Before a character (place_character) the lens narrows, about the middle of the frame.
    const float now = std::tan(0.5f * g_fov_y), then = std::clamp(now * factor, 0.004f, 0.8f);
    g_fov_y = 2.0f * std::atan(then);
    g_shift_y *= now / then;
}

void reset_view() {
    g_portrait = {};
    g_rot = identity();
    reset_focus();
    g_dist = g_home_dist = kDefaultViewDist;
    g_fov_y = kMainFovY;
    g_shift_y = 0.0f;
    g_home_fitted = false;
}

void home_view(float aspect) {
    reset_view();
    orbit(0.0f, 1.5707963f);   // -Z up becomes the screen's up
    const float x = g_half_extent[0], y = g_half_extent[1], up = g_half_extent[2];
    const bool side_on = g_has_model && opens_on_its_side(2.0f * x, 2.0f * y, 2.0f * up);
    const float down = g_has_model ? home_look_down(2.0f * x, 2.0f * y, 2.0f * up) : 0.0f;
    orbit(kHomeTurn + (side_on ? 1.5707963f : 0.0f), 0.0f);
    orbit(0.0f, -down);
    g_home_rot = g_rot;
    g_home_fitted = true;
    const float side = std::sqrt(x * x + y * y);   // to any side once turned
    if (!g_has_model || up + side <= 1e-3f) return;
    // Far enough that the nearest part of it still fits the frame's height and width.
    const float t = std::tan(0.5f * kMainFovY);
    float need = side + std::max((up * std::cos(down) + side * std::sin(down)) / t, side / (t * std::max(aspect, 0.1f)));
    // A rig alone has no box, only the sphere about its bones: that sphere, whole in a narrow view
    // too (a dragon's wings are wider than it is tall).
    if (g_subs.empty()) need = g_radius / std::sin(std::atan(t * std::clamp(aspect, 0.1f, 1.0f)));
    g_dist = g_home_dist = std::clamp(1.06f * need / g_radius, 0.2f, 20.0f);   // zoom()'s own range
}

void frame_box(const float lo[3], const float hi[3]) {
    if (!g_has_model) return;
    float* const centre[3] = {&g_center.x, &g_center.y, &g_center.z};
    float squares = 0.0f;
    for (int i = 0; i < 3; ++i) {
        *centre[i] = 0.5f * (lo[i] + hi[i]);
        g_half_extent[i] = 0.5f * (hi[i] - lo[i]);
        squares += g_half_extent[i] * g_half_extent[i];
    }
    g_radius = squares > 1e-6f ? std::sqrt(squares) : 1.0f;
}

bool refit_home_view(float aspect) {
    if (refit_portrait(aspect)) return true;
    if (!at_home_view()) return false;
    home_view(aspect);
    return true;
}

// Draws every scene instance at its world transform. Orbit camera around the
// scene center (reusing g_rot/g_dist so the existing drag/zoom controls work).

void draw_game_geometry(const SubMesh& s, uint32_t passFlags) {
    const size_t lod = static_cast<size_t>(std::max(0, s.lod));
    const UINT paired = g_ibTwins && lod < s.lodPaired.size() ? s.lodPaired[lod] : 0;
    // The client's cull (BgfxShader_BuildPassCull): bit 1 = CULL_CCW, bit 2 = CULL_CW.
    if (paired == 0 || !(passFlags & 3u)) {
        g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
        return;
    }
    g_ctx->IASetIndexBuffer(g_ibTwins.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_ctx->RSSetState((passFlags & 1u) ? g_rsCullBack.Get() : g_rsCullFront.Get());
    g_ctx->DrawIndexed(paired, s.indexStart, 0);
    g_ctx->RSSetState(g_rsSolid.Get());
    if (s.indexCount > paired) g_ctx->DrawIndexed(s.indexCount - paired, s.indexStart + paired, 0);
    g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
}

// One copy of the model (render_game draws one per for_each_lod_copy).
// @p normals: the material's normal map in place of its shading (normal_view.cpp).
static void render_game_copy(ID3D11Buffer* vbUse, bool normals = false) {
    g_ctx->RSSetState(g_rsSolid.Get());

    Vec3 eye; Mat4 view, proj;
    float planes[2];
    main_camera(eye, view, proj, planes); // shared with the light pre-pass and the grid
    // Include the editable object (gizmo) transform so the game-shader mesh
    // follows the gizmo just like the reconstruction path and skeleton overlay
    // (and, side by side, this copy's offset).
    Mat4 model = model_matrix();
    Mat4 vp = mul(view, proj);
    Mat4 mvp = mul(model, vp);
    Mat4 wv = mul(model, view);

    // Park the model where the game parks its own preview: 10 000 units down Z,
    // away from the map (gw2-preview-render.md, `translate(0, y, z*0.85 - 10000)`).
    // The view takes the inverse, so WorldView, WVP and every pixel of a
    // position-independent shader are unchanged. What it fixes is the shaders that
    // read ABSOLUTE world position: AMAT 543769's hologram fades out within ~24
    // units of z = 0 (sea level), and at the origin that was the whole blade.
    // Game-shader uniforms only: the reconstruction fallback below keeps `model`.
    // A plant in the wind takes its own moment from where it stands, so that stays put while the view turns.
    const bool sway = plants_sway();
    Vec3 park = kPreviewPark;
    if (sway) park = {kPlantPlace[0] - model.m[12], kPlantPlace[1] - model.m[13], kPlantPlace[2] - model.m[14]};
    Mat4 gWorld = mul(model, translate(park));
    if (sway) std::copy_n(kPlantPlace, 3, gWorld.m + 12);
    const Mat4 gView = mul(translate({-park.x, -park.y, -park.z}), view);
    const Mat4 gVp = mul(gView, proj);
    const Vec3 gEye = {eye.x + park.x, eye.y + park.y, eye.z + park.z};

    // bgfx uniforms are column-major -> store the transpose of each row-major matrix.
    // Written in place under keys made once: this runs once per side-by-side copy, and
    // neither a fresh vector nor a fresh long key string is allocated per call.
    static const std::string kWorld = "World", kVp = "ViewProjection", kWvp = "WorldViewProjection",
                             kWv = "WorldView", kView = "View", kEye = "CameraPosition", kDims = "ScreenDims",
                             kTime = "Time";
    auto pM = [&](const std::string& n, const Mat4& m) {
        std::vector<float>& t = g_game_vals[n];
        t.resize(16);
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t[i * 4 + j] = m.m[j * 4 + i];
    };
    pM(kWorld, gWorld); pM(kVp, gVp); pM(kWvp, mvp); pM(kWv, wv);
    // GW2's SKINNED vertex shaders declare `View` where the plain ones declare
    // `World` (same cbuffer offset). This path prefers a variant that does not
    // read `grbones`, so it normally binds the plain one -- but a material whose
    // every variant is skinned falls back to one that does, and then `View` was
    // simply never supplied. Feeding it costs nothing and removes the hole.
    pM(kView, gView);
    // What a skin's footprint is laid on the ground with, from the scene's depth: from a point of the
    // picture back into its box. Not transposed, as the program hands it over (shader_standin_values.cpp).
    float ground[4];
    const bool on_ground = ground_shown(ground);
    static const std::string kBack = "WorldViewProjectionInv", kTexel = "TexelOffset";
    if (!on_ground) g_game_vals.erase(kBack);
    g_game_vals[kTexel].assign({0, 0, on_ground ? 1.0f : 0.0f, 0});
    g_game_vals[kEye].assign({gEye.x, gEye.y, gEye.z, 1});
    // ScreenDims = (1/w, 1/h, near, far) -- RECIPROCALS FIRST. Measured directly in the
    // capture: a 1344x756 frame binds (0.000744, 0.001323, 1344, 756) (sample1 eid
    // 1650, cb0[3]). That pass reads x and y alone; the ones that read z and w (role 35, the
    // scene's depth) take them for the near and far planes: gw2-engine-uniform-values.md.
    //
    // The order is not cosmetic. Every DEFERRED material -- which is what GW2 uses
    // for ordinary world geometry -- fetches its lighting with
    //     uv = (screenPos.xy + TexelOffset.x) * ScreenDims.xy
    //     light = tex2D(gSs14, uv)
    // so .xy MUST be the reciprocals that turn a pixel coordinate into a [0,1] UV.
    // With (w, h) there instead, uv came out around 1344x the correct value, so every
    // pixel of every deferred material sampled a clamped corner texel of the light
    // buffer -- one constant value for the whole model. That is what made these
    // materials render dark and flat, and it is the reason a 1.9x post exposure used
    // to be needed to make anything visible at all.
    g_game_vals[kDims].assign({1.0f / std::max(1, g_w), 1.0f / std::max(1, g_h), planes[0], planes[1]});
    // Wall-clock time for animated material effects (scrolling lava/energy, etc.).
    // set_time_pin replaces it with a fixed time, for shots that must match pixel for pixel.
    double tsec = g_qpc_freq.QuadPart ? double(now_qpc() - g_qpc_start.QuadPart) / g_qpc_freq.QuadPart : 0.0;
    if (g_time_pin >= 0.0f) tsec = g_time_pin;
    g_game_vals[kTime] = game_time(tsec);
    static const std::string kWind = "Wind", kGust = "WindGust";
    const PlantCB wind = sway ? plant_now() : PlantCB{};
    float windTime = wind.seconds;
    g_game_vals[kWind].assign(wind.wind, wind.wind + 4);
    g_game_vals[kGust].assign(wind.gust, wind.gust + 4);

    // A material the clips animate takes the selected clip's state at the playhead, or the
    // rest state with no clip selected (clip_material_anim.h). Its plan was resolved at load;
    // the frame is re-evaluated only when the clip or the playhead changed (orbiting, effects
    // and the LOD row's copies redraw at the same playhead).
    const int clipNow = (g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size())) ? g_clip_index : -1;
    const float clipT = clipNow >= 0 ? g_anim_time : 0.0f;
    for (auto& g : g_game_mats) {
        if (!g.ok) continue;
        if (g.clipAnimated && (g.clipFrameClip != clipNow || g.clipFrameTime != clipT)) {
            castlemist::extract::eval_clip_material(g.clipPlan, g_clip_uvs, g_clip_consts, clipNow, clipT, g.clipFrame);
            g.clipFrameClip = clipNow;
            g.clipFrameTime = clipT;
        }
        if (on_ground && g.depthSlots) {   // the box as the file has it: before its bone moved it
            const size_t mat = static_cast<size_t>(&g - g_game_mats.data());
            const auto box = std::find_if(g_subs.begin(), g_subs.end(), [&](const SubMesh& s) { return s.matIndex == mat; });
            const Mat4 back = inverse(box != g_subs.end() ? mul(posed_by_bone(box->firstVertex), mvp) : mvp);
            g_game_vals[kBack].assign(back.m, back.m + 16);
        }
        const size_t at = static_cast<size_t>(&g - g_game_mats.data());
        const bool plant = sway && at < g_mats.size() && g_mats[at].plant;   // it goes by the wind's clock, which can stop
        if (plant) std::swap(g_game_vals[kTime][0], windTime);
        game_update_mat_cbs(g, g_game_vals, tsec, g.clipAnimated ? &g.clipFrame : nullptr);   // scrolls its UV sets by Time
        if (plant) std::swap(g_game_vals[kTime][0], windTime);
    }
    if (sway)   // these values serve other pictures too (material_preview.cpp), where nothing sways
        for (const std::string& n : {kWind, kGust}) std::fill(g_game_vals[n].begin(), g_game_vals[n].end(), 0.0f);

    if (normals) {
        draw_normal_maps(vbUse, model, mvp);
        return;
    }

    const float bf[4] = {0, 0, 0, 0};

    // Not every material yields a game shader. Its AMAT may be missing, its BGFX
    // chunk may hold nothing but depth-only and prepass effects, or the DXBC may
    // fail to create. Those submeshes used to be skipped outright, so the geometry
    // simply WAS NOT THERE -- a model rendered with holes, or (when every material
    // failed) not at all. Draw them with the reconstruction material instead: a
    // textured approximation is the right answer for "this material has no game
    // shader", an invisible mesh never is. A mesh with no material at all is an editor
    // helper the game never draws (mesh_export.cpp leaves it out too): 17797's covered its
    // hair, 506639's the whole model. Nor is there one for a material that paints nothing
    // (material_draws_nothing): its hull stood solid around 224 weapons and back items.
    const auto draw_stand_ins = [&] {
        // Reused scratch (cleared per copy), so a side-by-side frame allocates nothing here.
        static std::vector<const SubMesh*> fallback;
        fallback.clear();
        for (const auto& s : g_subs)
            if (s.drawn() && (s.matIndex < g_mats.size() || g_mats.empty()) &&
                (s.matIndex >= g_game_mats.size() || !g_game_mats[s.matIndex].ok) &&
                !(s.matIndex < g_mats.size() && g_mats[s.matIndex].hidden))
                fallback.push_back(&s);
        if (!fallback.empty() && g_vs && g_ps && g_il) {
            UINT rstride = sizeof(GVertex), roff = 0;
            ID3D11Buffer* rvbs[] = {vbUse};
            g_ctx->IASetInputLayout(g_il.Get());
            g_ctx->IASetVertexBuffers(0, 1, rvbs, &rstride, &roff);
            g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
            g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
            ID3D11Buffer* rcbs[] = {g_cb.Get()};
            g_ctx->VSSetConstantBuffers(0, 1, rcbs);
            g_ctx->PSSetConstantBuffers(0, 1, rcbs);
            ID3D11SamplerState* rsamp[] = {g_samp.Get()};
            g_ctx->PSSetSamplers(0, 1, rsamp);
            g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
            Vec3 L = recon_light_dir();
            for (const SubMesh* s : fallback) {
                const MaterialGPU* mat = (s->matIndex < g_mats.size()) ? &g_mats[s->matIndex] : nullptr;
                // vbUse is already CPU-skinned for the game VS, so the reconstruction
                // VS must NOT skin it a second time.
                CB cb{};
                cb.exposure = g_light_intensity;
                cb.lightMode = g_light_follow ? 1.0f : 0.0f; cb.cbpad2 = ambient_cb();
                cb.model = model; cb.mvp = mvp;
                cb.lx = L.x; cb.ly = L.y; cb.lz = L.z;
                cb.hasSkin = 0.0f;
                cb.hasTex = (mat && mat->srv) ? 1.0f : 0.0f;
                cb.hasNormal = (mat && mat->srvNormal) ? 1.0f : 0.0f;
                cb.isEffect = (mat && mat->isEffect) ? mat->effectMode : 0.0f;
                cb.cutout = (mat && mat->cutout) ? 1.0f : 0.0f;
                cb.tintR = mat ? mat->tint[0] : 1.0f; cb.tintG = mat ? mat->tint[1] : 1.0f;
                cb.tintB = mat ? mat->tint[2] : 1.0f; cb.tintA = mat ? mat->tint[3] : 1.0f;
                D3D11_MAPPED_SUBRESOURCE ms;
                if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    std::memcpy(ms.pData, &cb, sizeof cb);
                    g_ctx->Unmap(g_cb.Get(), 0);
                }
                bool eff = mat && mat->isEffect;
                g_ctx->OMSetBlendState(eff ? (mat->blend ? mat->blend.Get() : g_blendAlpha.Get())
                                           : g_blendOpaque.Get(), bf, 0xffffffff);
                ID3D11ShaderResourceView* rsrv[2] = {mat ? mat->srv.Get() : nullptr,
                                                     mat ? mat->srvNormal.Get() : nullptr};
                g_ctx->PSSetShaderResources(0, 2, rsrv);
                g_ctx->IASetInputLayout(layout_of(mat));
                g_ctx->DrawIndexed(s->indexCount, s->indexStart, 0);
            }
        }
    };
    // Glass and soft edges read how far the solid parts are; only when one is on show. The
    // stand-ins then come after that copy: the game draws nothing there for soft edges to fade
    // at (2870591: one lies right on the glowing feathers).
    const bool reads_depth = std::any_of(g_subs.begin(), g_subs.end(), [](const SubMesh& s) {
        return s.drawn() && s.matIndex < g_game_mats.size() && g_game_mats[s.matIndex].ok && g_game_mats[s.matIndex].depthSlots;
    });
    if (!reads_depth) draw_stand_ins();

    // The game VS wants pre-skinned vertices (it has no bone inputs). `vbUse` was
    // chosen by render() (CPU-skinned when a rig is posed) and shared with the
    // light pre-pass so both see identical geometry.
    UINT stride = sizeof(GVertex), off = 0;
    ID3D11Buffer* vbs[] = {vbUse};
    const auto bind_game = [&] {
        g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &off);
        g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        bind_game_samplers(nullptr);
        bind_cutoff();
    };
    bind_game();

    bool behind = false, tried = false;   // g_behindSRV holds the solid parts
    bool depth = false;                   // g_sceneDepthSRV holds how far they are
    auto drawSub = [&](const SubMesh& s) {
        if (s.matIndex >= g_game_mats.size()) return;
        GameMatGPU& g = g_game_mats[s.matIndex];
        if (!g.ok) return;
        g_ctx->IASetInputLayout(g.layout.Get());
        g_ctx->VSSetShader(g.vs.Get(), nullptr, 0);
        g_ctx->PSSetShader(game_ps(g), nullptr, 0);
        ID3D11Buffer* vcb[] = {g.vcb.Get()};
        ID3D11Buffer* pcb[] = {g.pcb.Get()};
        g_ctx->VSSetConstantBuffers(0, 1, vcb);
        g_ctx->PSSetConstantBuffers(0, 1, pcb);
        ID3D11ShaderResourceView* srvs[16];
        for (int i = 0; i < 16; i++) srvs[i] = g.srv[i].Get();
        // Bind our reconstructed light buffer at the deferred light-buffer slot(s)
        // so `albedo * light` gets real directional shading instead of a flat grey.
        if (g_lightprepass_on && g_lightSRV && g.lightSlots) {
            for (int i = 0; i < 16; i++)
                if (g.lightSlots & (1u << i)) srvs[i] = g_lightSRV.Get();
        }
        if (behind)
            for (int i = 0; i < 16; i++)
                if (g.sceneSlots & (1u << i)) srvs[i] = g_behindSRV.Get();
        if (on_ground)
            for (int i = 0; i < 16; i++)
                if (g.eyeSlots & (1u << i)) srvs[i] = nullptr;
        bind_game_samplers(&g);
        const uint16_t deep = depth ? g.depthSlots : uint16_t(0);
        for (UINT i = 0; i < 16; i++)
            if (deep & (1u << i)) {
                srvs[i] = g_sceneDepthSRV.Get();
                g_ctx->PSSetSamplers(i, 1, g_sampPoint.GetAddressOf());
            }
        g_ctx->PSSetShaderResources(0, 16, srvs);
        draw_game_geometry(s, g.passFlags);
        for (UINT i = 0; i < 16; i++)
            if (deep & (1u << i)) g_ctx->PSSetSamplers(i, 1, g_samp.GetAddressOf());
    };

    // Opaque first, each with its own effect's write mask (see make_opaque_blend_state).
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    for (const auto& s : g_subs) {
        if (!s.drawn() || s.matIndex >= g_game_mats.size()) continue;
        const GameMatGPU& gm = g_game_mats[s.matIndex];
        if (!gm.ok || gm.blend || gm.sceneSlots) continue;
        set_solid_blend(gm.opaqueBlend ? gm.opaqueBlend.Get() : g_blendOpaque.Get());
        drawSub(s);
    }

    if (reads_depth) {
        depth = capture_scene_depth(planes[0], planes[1]);   // without it they keep their far stand-in
        draw_stand_ins();
        bind_game();
    }

    // Then what shows the scene behind it, blended or not: after the solids that scene is made
    // of and before the see-through parts, which can be in front (gw2bgfx_order_rank).
    for (const auto& s : g_subs) {
        if (!s.drawn() || s.matIndex >= g_game_mats.size()) continue;
        const GameMatGPU& gm = g_game_mats[s.matIndex];
        if (!gm.ok || !gm.sceneSlots) continue;
        if (!tried) {   // no copy: they keep their grey stand-in
            tried = true;
            behind = copy_scene_behind();
            g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &off);
            bind_cutoff();
        }
        g_ctx->OMSetDepthStencilState(gm.depthWrite ? g_dss.Get() : g_dssNoWrite.Get(), 0);
        g_ctx->OMSetBlendState(gm.blend ? gm.blend.Get() : gm.opaqueBlend ? gm.opaqueBlend.Get() : g_blendOpaque.Get(), bf,
                               0xffffffff);
        drawSub(s);
    }
    // Translucent back-to-front (blend from the AMAT bgfx state), depth read-only.
    static std::vector<const SubMesh*> tsubs;   // reused scratch, like `fallback`
    tsubs.clear();
    for (const auto& s : g_subs)
        if (s.drawn() && s.matIndex < g_game_mats.size() && g_game_mats[s.matIndex].ok &&
            g_game_mats[s.matIndex].blend && !g_game_mats[s.matIndex].sceneSlots)
            tsubs.push_back(&s);
    if (!tsubs.empty()) {
        auto worldZ = [&](const SubMesh* s) {
            const float* p = s->center;
            float wx = p[0] * model.m[0] + p[1] * model.m[4] + p[2] * model.m[8] + model.m[12];
            float wy = p[0] * model.m[1] + p[1] * model.m[5] + p[2] * model.m[9] + model.m[13];
            float wz = p[0] * model.m[2] + p[1] * model.m[6] + p[2] * model.m[10] + model.m[14];
            float dx = wx - eye.x, dy = wy - eye.y, dz = wz - eye.z;
            return dx * dx + dy * dy + dz * dz;
        };
        std::sort(tsubs.begin(), tsubs.end(),
                  [&](const SubMesh* a, const SubMesh* b) { return worldZ(a) > worldZ(b); });
        // Depth write per material, from its effect's shaderPassFlags (0x40 = off).
        // Glass/energy panes (AMAT 57224) clear it; an alpha-blended CUTOUT material
        // like AMAT 511755's eff13 keeps it and must still write depth.
        for (const SubMesh* s : tsubs) {
            const GameMatGPU& gm = g_game_mats[s->matIndex];
            g_ctx->OMSetDepthStencilState(gm.depthWrite ? g_dss.Get() : g_dssNoWrite.Get(), 0);
            g_ctx->OMSetBlendState(gm.blend.Get(), bf, 0xffffffff);
            drawSub(*s);
        }
        g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
        g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    }
    if (behind || depth) {
        ID3D11ShaderResourceView* none[16] = {};
        g_ctx->PSSetShaderResources(0, 16, none);   // the copies are targets again next time
    }
}

void render_game(ID3D11Buffer* vbUse) {
    for_each_lod_copy([&](int) { render_game_copy(vbUse); });
}

void render_game_normals(ID3D11Buffer* vbUse) {
    for_each_lod_copy([&](int) { render_game_copy(vbUse, true); });
}

// Scene-wide world-normal light pre-pass for the map GameShader mode. Same idea
// as render_light_prepass but iterating every visible opaque instance so the
// screen-space light buffer (gSs14) covers the whole map. Fills g_lightTex.

void render() {
    if (!g_ctx || !g_rtv || device_lost()) return;
    if (draw_still()) {
        if (g_swap) g_swap->Present(kPresentSync, 0);
        return;
    }

    // Advance playback (real time via QPC, so it's frame-rate independent) and
    // re-pose the rig. A WM_TIMER in the host keeps invalidating us while playing.
    bool clipActive = (g_clip_index >= 0 && g_clip_index < static_cast<int>(g_clips.size()));
    const bool clipRuns = g_anim_playing && clipActive;   // its last frame ends it
    if (clipRuns) {
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        double dt = g_qpc_freq.QuadPart ? double(now.QuadPart - g_qpc_last.QuadPart) / g_qpc_freq.QuadPart : 0.0;
        g_qpc_last = now;
        if (g_time_pin >= 0.0f) dt = 0.0;   // set_time_pin: time stands still
        // Real clips wrap at their duration.
        pass_ground_by_clip(dt * g_playback_speed);
        float dur = g_clips[g_clip_index].duration;
        if (dur > 1e-4f) {
            g_anim_time += static_cast<float>(dt) * g_playback_speed;
            if (!g_clip_run.on() && g_anim_time > dur) g_anim_time = std::fmod(g_anim_time, dur);
        }
        if (g_clip_run.on()) {
            const ClipStep s = step_clip_run(g_clip_run, g_anim_time, animation_duration);
            g_clip_index = s.clip;
            g_anim_time = s.time;
            if (s.ended) g_anim_playing = false;
        }
        rebuild_skel_lines();
    }
    step_worn();
    step_stand();
    step_aim();
    step_springs();
    step_plants();
    if (g_show_skeleton && g_billboards.any()) rebuild_skel_lines();   // the camera turns them, with no clip too
    update_parts();
    update_shapes();
    step_riders();
    if (const auto by = g_ground_pass.take(); by[0] != 0.0f || by[1] != 0.0f) {   // what effects left behind stays with the ground
        if (g_fxSim) g_fxSim->drift({by[0], by[1], 0.0f});
        drift_worn(by[0], by[1]);
    }

    // Advance the particle simulation every frame (independent of anim playback)
    // so baked fire/glow effects animate even on an idle model. dt from a
    // dedicated QPC anchor so it isn't disturbed by anim scrubbing.
    float fdt = 0;
    {
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        if (g_fx_qpc_init && g_qpc_freq.QuadPart)
            fdt = static_cast<float>(double(now.QuadPart - g_fx_qpc_last.QuadPart) / g_qpc_freq.QuadPart);
        g_fx_qpc_last = now; g_fx_qpc_init = true;
        if (g_time_pin >= 0.0f) fdt = 0.0f;   // set_time_pin: time stands still
    }
    g_came = g_clip_way.at(g_clip_index, g_anim_time, clipRuns ? fdt * g_playback_speed : 0.0f);
    if (g_mix.on()) g_came = fdt > 0.25f ? castlemist::fxsim::Came::Put : castlemist::fxsim::Came::Moving;   // it has no one playhead
    place_worn();
    update_particles(fdt);

    clear_to_backdrop(g_rtv.Get());
    if (g_dsv) g_ctx->ClearDepthStencilView(g_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    ID3D11RenderTargetView* rtvs[] = {g_rtv.Get()};
    g_ctx->OMSetRenderTargets(1, rtvs, g_dsv.Get());
    D3D11_VIEWPORT vp{0, 0, static_cast<float>(g_w), static_cast<float>(g_h), 0, 1};
    g_ctx->RSSetViewports(1, &vp);

    // A map and a single model can be loaded at once; g_scene_shown is the single
    // authority on which of the two owns the surface.
    if (g_scene_mode && g_scene_shown) {
        // GameShader map mode: draw with the real bgfx materials (+ relight) when
        // any scene model has game shaders built; otherwise the reconstruction path.
        if (g_mode == RenderMode::GameShader && scene_game_ready())
            render_scene_game();
        else
            render_scene();
        render_focus_inset(); // small preview of the picked prop (no-op if none)
        if (g_swap) g_swap->Present(kPresentSync, 0);
        return;
    }

    // An anim-only MODL (no GEOM chunk, see set_model()) has a skeleton but no
    // mesh -- g_vb/g_ib stay null, so there's nothing for the mesh-draw block
    // below to touch, but the skeleton overlay further down doesn't need them.
    if (!g_has_model) {
        if (g_swap) g_swap->Present(kPresentSync, 0);
        return;
    }
    bool hasMesh = g_vb && g_ib;

    // GameShader mode draws each submesh with its own game bgfx VS+PS; the
    // reconstruction (Full/Plain/Wireframe) path is skipped. Falls back to the
    // reconstruction draw if no material had usable game shaders.
    bool useGame = hasMesh && (g_mode == RenderMode::GameShader) && g_game_any_ok;
    bool wire = (g_mode == RenderMode::Wireframe);
    bool textured = (g_mode == RenderMode::Full);
    if (!useGame) g_ctx->RSSetState(wire ? g_rsWire.Get() : g_rsSolid.Get());

    // Fixed camera looking at the model center; all rotation lives in the model
    // matrix (free trackball) so there is no locked axis or pole to stall at.
    // main_camera is shared with render_game / render_light_prepass / the grid, so
    // every pass sharing g_dsv writes comparable depth (see main_camera).
    Vec3 eye; Mat4 view, proj;
    main_camera(eye, view, proj);
    // View transform (centering + orbit); the gizmo/grid draw with just this,
    // the model additionally with its editable object transform on top.
    Mat4 vt = mul(translate({-g_center.x, -g_center.y, -g_center.z}), mul(g_rot, translate(g_center)));
    Mat4 gizMVP = mul(vt, mul(view, proj));
    // `model` is the copy the single-copy overlays (particles) belong to:
    // side by side the middle copy's (lod_primary_copy), otherwise the model's own. The skeleton is drawn
    // on every copy. Each
    // level's mesh draw takes its own (for_each_lod_copy, model_matrix).
    g_copy_offset_x = lod_primary_offset();
    Mat4 model = model_matrix();
    g_copy_offset_x = 0.0f;
    Mat4 mvp = mul(model, mul(view, proj));
    Vec3 L = recon_light_dir();                       // headlight travel dir (or fixed world)
    float lightMode = g_light_follow ? 1.0f : 0.0f;   // 1 => envLight uses the camera headlight
    const float bf[4] = {0, 0, 0, 0};

    // The colour-by debug view replaces the mesh draw in every display mode, straight to
    // the backbuffer: the Shader path's HDR target and relight would shift its colours
    // off the legend's. Off (the default) this is one comparison a frame. Shaders that do
    // not compile, or UV islands that cannot be built, leave the ordinary draw, and the
    // legend says the colouring is unavailable.
    if (hasMesh && g_color_by != ColorBy::Off && color_by_drawable()) {
        if (normal_mode(g_color_by)) render_normal_view(view, proj);
        else render_color_by(view, proj, L, wire);
    } else if (hasMesh) {
    if (useGame) {
        // CPU-skin once (the game VS take pre-skinned verts); the same buffer feeds
        // both the light pre-pass and the material draw so their geometry matches.
        ID3D11Buffer* vbUse = g_vb.Get();
        if (g_skin_ok && g_vb_skinned && rig_posed() && cpu_skin_into(g_vb_skinned.Get())) vbUse = g_vb_skinned.Get();

        // Reconstruct the screen-space light-accumulation buffer (Option 2) so the
        // deferred materials get real directional shading. Renders to its own
        // targets; render_game's scene target/depth are (re)bound right after.
        if (g_lightprepass_on) render_light_prepass(vbUse);

        // Game shaders render correct-but-dark (no offline deferred light buffer):
        // draw them into the offscreen HDR target, then relight onto the backbuffer.
        if (g_post_ready && g_sceneRTV && g_sceneSRV) {
            clear_to_backdrop(g_sceneRTV.Get());
            if (g_dsv) g_ctx->ClearDepthStencilView(g_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
            ID3D11RenderTargetView* srt[] = {g_sceneRTV.Get()};
            g_ctx->OMSetRenderTargets(1, srt, g_dsv.Get());
            g_ctx->RSSetViewports(1, &vp);
            for_each_rider(render_game);   // first: what of the model is see-through goes over them
            render_game(vbUse);
            for_each_worn(render_game);
            post_process_relight();
        } else {
            // No post target: the prepass left its own RT/depth bound -- restore the
            // backbuffer (and re-clear the depth the prepass overwrote) before drawing.
            clear_to_backdrop(g_rtv.Get());
            if (g_dsv) g_ctx->ClearDepthStencilView(g_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
            ID3D11RenderTargetView* brt[] = {g_rtv.Get()};
            g_ctx->OMSetRenderTargets(1, brt, g_dsv.Get());
            g_ctx->RSSetViewports(1, &vp);
            for_each_rider(render_game);   // first: what of the model is see-through goes over them
            render_game(vbUse);
            for_each_worn(render_game);
        }
    } else {
    const auto draw_full = [&] {   // the model, or a rider standing in for it
    g_ctx->RSSetState(wire ? g_rsWire.Get() : g_rsSolid.Get());
    UINT stride = sizeof(GVertex), off = 0;
    // Live cloth: step the sim + stream deformed verts, and draw those instead of
    // the static rest mesh (falls back to g_vb if the sim isn't running).
    ID3D11Buffer* vbRecon = g_vb.Get();
    if (g_cloth_enabled) { ID3D11Buffer* c = cloth_step_and_upload(); if (c) vbRecon = c; }
    ID3D11Buffer* vbs[] = {vbRecon};
    g_ctx->IASetInputLayout(g_il.Get());
    g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &off);
    g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
    update_bone_palette();
    ID3D11Buffer* cbs[] = {g_cb.Get()};
    g_ctx->VSSetConstantBuffers(0, 1, cbs);
    g_ctx->PSSetConstantBuffers(0, 1, cbs);
    ID3D11ShaderResourceView* bsrv[] = {g_bonePaletteSRV.Get()};
    g_ctx->VSSetShaderResources(2, 1, bsrv); // bone palette StructuredBuffer (t2)
    ID3D11SamplerState* samps[] = {g_samp.Get()};
    g_ctx->PSSetSamplers(0, 1, samps);

    // Full mode does the two-pass opaque/effect split; Plain/Wireframe draw
    // everything once, opaque and untextured. The effect pass is gathered and
    // sorted back-to-front (by distance from the camera) before drawing, and
    // each material draws with its OWN resolved blend state when known --
    // drawing translucent submeshes in raw storage order with one hardcoded
    // blend mode is what made overlapping transparent textures look
    // "berantakan" (out of order).
    struct EffectDraw {
        const SubMesh* sub;
        const MaterialGPU* mat;
        float viewDepthSq;
    };
    using Flat = ModelMaterialCPU::Flat;
    int passes = textured ? 2 : 1;
    if (textured) update_clip_materials();
    // Side by side: the passes below once per level, each at its offset (one copy otherwise).
    const int clothCopy = lod_primary_copy();
    for_each_lod_copy([&](int copy) {
        const Mat4 model = model_matrix();
        const Mat4 mvp = mul(model, mul(view, proj));
        // The file's cloth moves on one copy; side by side, the others show it at rest.
        const bool moving = g_cloth_file_active && copy == clothCopy;
        ID3D11Buffer* vb = g_cloth_file_active && !moving ? g_vb.Get() : vbRecon;
        g_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &off);
        for (int pass = 0; pass < passes; ++pass) {
            bool effectPass = textured && (pass == 1);
            g_ctx->OMSetDepthStencilState(effectPass ? g_dssNoWrite.Get() : g_dss.Get(), 0);
            if (!effectPass) set_solid_blend(g_blendOpaque.Get());

            // Reused scratch, one per copy and pass. glassDraws: see-through materials the game
            // draws among its solid ones, with depth; here after them, far ones first.
            static std::vector<EffectDraw> effectDraws, glassDraws;
            static std::vector<std::pair<const SubMesh*, const MaterialGPU*>> layers;   // second pictures, over the solids
            effectDraws.clear();
            glassDraws.clear();
            layers.clear();
            for (const auto& s : g_subs) {
                if (!s.drawn()) continue;   // not at the LOD view's level, or a hidden part
                if (moving && s.underCloth) continue;
                const MaterialGPU* mat = (s.matIndex < g_mats.size()) ? &g_mats[s.matIndex] : nullptr;
                // What draws, and when. Solid submeshes in file order; then glass the game draws among
                // its solids, far ones first (depth on); then, sorted far to near with no depth write,
                // the effects, blended glass and see-through flat colours; OnTop colours last of all,
                // with no depth test. A flat colour is never an effect, glass or hidden: build_materials
                // leaves those off, so a tool's colour shows whatever material is behind it.
                if (textured && !mat && !g_mats.empty()) continue;   // an editor helper, as in the Shader view
                const bool glass = textured && mat && mat->glass.on;
                // Draws nothing in the game now (state.h). Glass is drawn all the same: a pane with no
                // diffuse of its own counts as drawing nothing only where there is no glass pass.
                if (textured && mat && (mat->gateBlack || (mat->hidden && !glass))) continue;
                if (g_mode == RenderMode::GameShader && mat && mat->hidden) continue;   // a model without any game shader
                const bool isEffect = mat && (glass ? mat->glass.blended : mat->isEffect);
                const bool later = isEffect || (mat && mat->flat >= Flat::SeeThrough);
                if (textured && later != effectPass) continue;
                if (effectPass || glass) {
                    Vec3 wp = transformPoint({s.center[0], s.center[1], s.center[2]}, model);
                    Vec3 d = sub(wp, eye);
                    (effectPass ? effectDraws : glassDraws).push_back({&s, mat, dot(d, d)});
                    continue;
                }

                CB cb{}; cb.exposure = g_light_intensity; cb.lightMode = lightMode; cb.cbpad2 = ambient_cb();
                cb.model = model;
                cb.mvp = mvp;
                cb.lx = L.x; cb.ly = L.y; cb.lz = L.z;
                cb.hasSkin = (s.hasSkin && g_skin_ok) ? 1.0f : 0.0f;
                if (textured) {
                    cb.hasTex = (mat && mat->srv) ? 1.0f : 0.0f;
                    cb.hasNormal = (mat && mat->srvNormal) ? 1.0f : 0.0f;
                    cb.isEffect = isEffect ? mat->effectMode : 0.0f;
                    cb.cutout = (mat && mat->cutout) ? 1.0f : 0.0f;
                    cb.tintR = mat ? mat->tint[0] : 1.0f;
                    cb.tintG = mat ? mat->tint[1] : 1.0f;
                    cb.tintB = mat ? mat->tint[2] : 1.0f;
                    cb.tintA = mat ? mat->tint[3] : 1.0f;
                } else {
                    cb.hasTex = 0.0f; cb.hasNormal = 0.0f; cb.isEffect = 0.0f; cb.cutout = 0.0f;
                    const bool keep = mat && mat->flat != Flat::None;   // its colour says what it is
                    cb.tintR = keep ? mat->tint[0] : 1.0f;
                    cb.tintG = keep ? mat->tint[1] : 1.0f;
                    cb.tintB = keep ? mat->tint[2] : 1.0f;
                    cb.tintA = 1.0f;
                }
                D3D11_MAPPED_SUBRESOURCE ms;
                if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    std::memcpy(ms.pData, &cb, sizeof cb);
                    g_ctx->Unmap(g_cb.Get(), 0);
                }
                auto diff = mat ? (s.texReduced && mat->srvReduced ? mat->srvReduced.Get() : mat->srv.Get()) : nullptr;
                auto nrm = mat ? (s.texReduced && mat->srvNormalReduced ? mat->srvNormalReduced.Get() : mat->srvNormal.Get()) : nullptr;
                ID3D11ShaderResourceView* srvs[2] = {textured ? diff : nullptr, textured ? nrm : nullptr};
                g_ctx->PSSetShaderResources(0, 2, srvs);
                const bool sways = bind_plant(PlantPass::Model, s.matIndex);
                g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
                if (sways) {
                    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
                    g_ctx->IASetInputLayout(g_il.Get());
                } else if (textured && mat && mat->layer.on) {   // it lies on the same points: not on moving leaves
                    layers.emplace_back(&s, mat);
                }
            }

            const auto farFirst = [](const EffectDraw& a, const EffectDraw& b) { return a.viewDepthSq > b.viewDepthSq; };
            const auto fill = [&](const SubMesh& s) {
                CB cb{}; cb.exposure = g_light_intensity; cb.lightMode = lightMode; cb.cbpad2 = ambient_cb();
                cb.model = model;
                cb.mvp = mvp;
                cb.lx = L.x; cb.ly = L.y; cb.lz = L.z;
                cb.hasSkin = (s.hasSkin && g_skin_ok) ? 1.0f : 0.0f;
                D3D11_MAPPED_SUBRESOURCE ms;
                if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    std::memcpy(ms.pData, &cb, sizeof cb);
                    g_ctx->Unmap(g_cb.Get(), 0);
                }
            };
            const auto drawGlass = [&](const EffectDraw& d) {
                fill(*d.sub);
                draw_glass(*d.sub, *d.mat, eye);
            };
            if (!effectPass) {
                for (const auto& [sub, mat] : layers) {
                    fill(*sub);
                    draw_layer(*sub, *mat, eye);
                }
                std::sort(glassDraws.begin(), glassDraws.end(), farFirst);
                // Each pane hides the farther ones, but most of them write no depth in the game: the glow
                // inside a shell of heat haze shows. So the depth they leave is taken out again.
                const bool passing = std::any_of(glassDraws.begin(), glassDraws.end(), [](const EffectDraw& d) { return !d.mat->glass.depth; }) && copy_depth();
                for (const auto& d : glassDraws) drawGlass(d);
                if (passing) {
                    restore_depth();
                    for (const auto& d : glassDraws) {
                        if (!d.mat->glass.depth) continue;
                        fill(*d.sub);
                        draw_glass_depth(*d.sub, *d.mat, eye);
                    }
                }
                continue;
            }

            std::sort(effectDraws.begin(), effectDraws.end(), [&](const EffectDraw& a, const EffectDraw& b) {
                const bool ta = a.mat && a.mat->flat == Flat::OnTop, tb = b.mat && b.mat->flat == Flat::OnTop;
                return ta != tb ? tb : farFirst(a, b);
            });

            for (const auto& d : effectDraws) {
                const MaterialGPU* mat = d.mat;
                if (mat && mat->glass.on) {
                    drawGlass(d);
                    continue;
                }
                g_ctx->OMSetBlendState(mat && mat->blend ? mat->blend.Get() : g_blendAlpha.Get(), bf, 0xffffffff);
                g_ctx->OMSetDepthStencilState(mat && mat->flat == Flat::OnTop ? g_dssNoDepth.Get() : g_dssNoWrite.Get(), 0);
                CB cb{}; cb.exposure = g_light_intensity; cb.lightMode = lightMode; cb.cbpad2 = ambient_cb();
                cb.model = model;
                cb.mvp = mvp;
                cb.lx = L.x; cb.ly = L.y; cb.lz = L.z;
                cb.hasSkin = (d.sub->hasSkin && g_skin_ok) ? 1.0f : 0.0f;
                cb.hasTex = (mat && mat->srv) ? 1.0f : 0.0f;
                cb.hasNormal = (mat && mat->srvNormal) ? 1.0f : 0.0f;
                cb.isEffect = (mat && mat->isEffect) ? mat->effectMode : 0.0f;
                cb.cutout = (mat && mat->cutout) ? 1.0f : 0.0f;
                cb.tintR = mat ? mat->tint[0] : 1.0f;
                cb.tintG = mat ? mat->tint[1] : 1.0f;
                cb.tintB = mat ? mat->tint[2] : 1.0f;
                cb.tintA = mat ? mat->tint[3] : 1.0f;
                if (mat && mat->flat == Flat::SeeThrough) {
                    cb.matKind = -1.0f;
                    cb.tintA = 0.4f;
                }
                D3D11_MAPPED_SUBRESOURCE ms;
                if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    std::memcpy(ms.pData, &cb, sizeof cb);
                    g_ctx->Unmap(g_cb.Get(), 0);
                }
                auto diff = mat ? (d.sub->texReduced && mat->srvReduced ? mat->srvReduced.Get() : mat->srv.Get()) : nullptr;
                auto nrm = mat ? (d.sub->texReduced && mat->srvNormalReduced ? mat->srvNormalReduced.Get() : mat->srvNormal.Get()) : nullptr;
                ID3D11ShaderResourceView* srvs[2] = {diff, nrm};
                g_ctx->PSSetShaderResources(0, 2, srvs);
                const bool sways = bind_plant(PlantPass::Model, d.sub->matIndex);
                if (!sways) g_ctx->IASetInputLayout(layout_of(mat));
                // Two-pass draw: far (back) facets first, then near (front) facets on
                // top -> the near side layers over the far side instead of both smearing
                // together (fixes "depan-belakang jadi satu"). Same triangles total as
                // the old CULL_NONE draw, just ordered; harmless for additive materials.
                g_ctx->RSSetState(g_rsCullFront.Get());
                g_ctx->DrawIndexed(d.sub->indexCount, d.sub->indexStart, 0);
                g_ctx->RSSetState(g_rsCullBack.Get());
                g_ctx->DrawIndexed(d.sub->indexCount, d.sub->indexStart, 0);
                if (sways) g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
            }
            g_ctx->RSSetState(g_rsSolid.Get()); // restore two-sided for later passes
            g_ctx->IASetInputLayout(g_il.Get());
        }
    });
    };
    for_each_rider([&](ID3D11Buffer*) { draw_full(); });
    draw_full();
    for_each_worn([&](ID3D11Buffer*) { draw_full(); });
    } // end reconstruction path (!useGame)
    } // end hasMesh

    // "Which submesh is selected" overlay: the picked submesh's own triangles,
    // redrawn as a bright wireframe over whatever was already drawn (either
    // render path). Depth test off, like the skeleton overlay just below, so
    // the highlight stays visible regardless of orientation -- you want to see
    // WHICH submesh is selected even from an angle where it is partly behind
    // something else, not have it disappear exactly when it would be most
    // useful to check. Reuses g_il: kHighlight's input signature matches
    // kModel's exactly (see shaders.h), and rest-pose g_vb + the bone palette
    // (not g_vb_skinned) mirror the reconstruction path's own GPU skinning, so
    // this works the same whether the game-shader or reconstruction path just
    // drew the frame.
    //
    // Only where its submesh is drawn: at the shown level, or side by side in each level
    // that draws it. A submesh the LOD view hides (a stand-in at LOD 0) is not outlined
    // over the meshes that are -- pick its level to see it.
    if (g_highlight_submesh >= 0 && g_highlight_submesh < static_cast<int>(g_subs.size()) && g_hiVs && g_hiPs)
        for_each_lod_copy([&](int copy) {
            const SubMesh& hs = g_subs[static_cast<size_t>(g_highlight_submesh)];
            if (!hs.drawn()) return;
            // Cloth that moves is outlined where it is now.
            const bool moving = g_cloth_file_active && !useGame && g_color_by == ColorBy::Off && copy == lod_primary_copy();
            UINT hstride = sizeof(GVertex), hoff = 0;
            ID3D11Buffer* hvbs[] = {moving ? g_vb_cloth.Get() : g_vb.Get()};
            g_ctx->IASetInputLayout(g_il.Get());
            g_ctx->IASetVertexBuffers(0, 1, hvbs, &hstride, &hoff);
            g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            if (!bind_plant(PlantPass::Outline, hs.matIndex)) g_ctx->VSSetShader(g_hiVs.Get(), nullptr, 0);
            g_ctx->PSSetShader(g_hiPs.Get(), nullptr, 0);
            CB cb{};
            cb.model = model_matrix();
            cb.mvp = mul(cb.model, mul(view, proj));
            cb.hasSkin = (hs.hasSkin && g_skin_ok) ? 1.0f : 0.0f;
            cb.tintR = 1.0f; cb.tintG = 0.65f; cb.tintB = 0.0f; cb.tintA = 1.0f; // bright orange
            D3D11_MAPPED_SUBRESOURCE ms;
            if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                std::memcpy(ms.pData, &cb, sizeof cb);
                g_ctx->Unmap(g_cb.Get(), 0);
            }
            ID3D11Buffer* hcbs[] = {g_cb.Get()};
            g_ctx->VSSetConstantBuffers(0, 1, hcbs);
            ID3D11ShaderResourceView* hbsrv[] = {g_bonePaletteSRV.Get()};
            g_ctx->VSSetShaderResources(2, 1, hbsrv);
            g_ctx->OMSetDepthStencilState(g_dssNoDepth.Get(), 0);
            g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
            g_ctx->RSSetState(g_rsWire.Get());
            g_ctx->DrawIndexed(hs.indexCount, hs.indexStart, 0);
            g_ctx->RSSetState(g_rsSolid.Get());
        });

    if (has_ground_picture()) draw_ground_picture(mvp);

    // Skeleton overlay: bind-pose bones as green lines, drawn over the mesh with
    // depth test off so the rig stays visible regardless of orientation. Reuses
    // g_cb (uMVP is its leading field). Side by side, on every copy: every level
    // shares the one rig, and on the first copy alone it read as if only LOD 0 had one.
    if (g_show_skeleton && g_has_skeleton && g_skelVb && g_lineVs && g_linePs && g_lineIl) {
        g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
        g_ctx->OMSetDepthStencilState(g_dssNoDepth.Get(), 0);
        g_ctx->RSSetState(g_rsSolid.Get());
        UINT lstride = sizeof(LineVtx), loff = 0;
        ID3D11Buffer* lvbs[] = {g_skelVb.Get()};
        g_ctx->IASetInputLayout(g_lineIl.Get());
        g_ctx->IASetVertexBuffers(0, 1, lvbs, &lstride, &loff);
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        g_ctx->VSSetShader(g_lineVs.Get(), nullptr, 0);
        g_ctx->PSSetShader(g_linePs.Get(), nullptr, 0);
        ID3D11Buffer* lcbs[] = {g_cb.Get()};
        g_ctx->VSSetConstantBuffers(0, 1, lcbs);
        for_each_lod_copy([&](int) {
            D3D11_MAPPED_SUBRESOURCE ms;
            if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                CB cb{}; cb.exposure = g_light_intensity;
                cb.mvp = mul(model_matrix(), mul(view, proj));   // this copy's (the model's alone: mvp)
                std::memcpy(ms.pData, &cb, sizeof cb);
                g_ctx->Unmap(g_cb.Get(), 0);
            }
            g_ctx->Draw(g_skel_vert_count, 0);
        });
    }

    // Baked particle effects (fire/glow/infusion) + effect lights, drawn on top
    // with additive blending. Bind the backbuffer + the model's depth so they are
    // correctly occluded by geometry in front of them.
    if (g_show_effects && effects_present()) {
        ID3D11RenderTargetView* frt[] = {g_rtv.Get()};
        g_ctx->OMSetRenderTargets(1, frt, g_dsv.Get());
        g_ctx->RSSetViewports(1, &vp);
        render_particles(mvp);
    }
    if (worn_has_sprites()) {
        ID3D11RenderTargetView* frt[] = {g_rtv.Get()};
        g_ctx->OMSetRenderTargets(1, frt, g_dsv.Get());
        g_ctx->RSSetViewports(1, &vp);
        draw_worn_sprites(mvp);
    }

    // Blender-style gizmo + ground grid overlay (single-model path only).
    if (g_gizmo_mode != GizmoMode::None || g_show_grid) {
        ID3D11RenderTargetView* grt[] = {g_rtv.Get()};
        g_ctx->OMSetRenderTargets(1, grt, g_dsv.Get());
        g_ctx->RSSetViewports(1, &vp);
        draw_gizmo(gizMVP);
    }
    if (g_swap) draw_pose_handles();   // over a window only: never on a picture

    if (g_swap) g_swap->Present(kPresentSync, 0);
}

void save_screenshot(const char* path) {
    if (!g_swap || !g_dev || !g_ctx) return;
    render(); // ensure the latest frame is drawn
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC td; back->GetDesc(&td);
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> stg;
    if (FAILED(g_dev->CreateTexture2D(&sd, nullptr, &stg))) return;
    g_ctx->CopyResource(stg.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &ms))) return;
    int w = (int)td.Width, h = (int)td.Height;
    int rowBytes = w * 3, pad = (4 - (rowBytes & 3)) & 3, stride = rowBytes + pad;
    uint32_t dataSize = stride * h, fileSize = 54 + dataSize;
    std::vector<uint8_t> bmp(fileSize, 0);
    uint8_t hdr[54] = {'B','M'};
    std::memcpy(hdr + 2, &fileSize, 4); uint32_t off = 54; std::memcpy(hdr + 10, &off, 4);
    uint32_t ih = 40; std::memcpy(hdr + 14, &ih, 4); std::memcpy(hdr + 18, &w, 4); std::memcpy(hdr + 22, &h, 4);
    uint16_t planes = 1, bpp = 24; std::memcpy(hdr + 26, &planes, 2); std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(bmp.data(), hdr, 54);
    const uint8_t* src = static_cast<const uint8_t*>(ms.pData);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = src + (size_t)(h - 1 - y) * ms.RowPitch; // BMP is bottom-up
        uint8_t* dst = bmp.data() + 54 + (size_t)y * stride;
        for (int x = 0; x < w; ++x) { dst[x*3+0] = row[x*4+2]; dst[x*3+1] = row[x*4+1]; dst[x*3+2] = row[x*4+0]; }
    }
    g_ctx->Unmap(stg.Get(), 0);
    FILE* f = std::fopen(path, "wb");
    if (f) { std::fwrite(bmp.data(), 1, bmp.size(), f); std::fclose(f); }
}

void set_time_pin(float seconds) { g_time_pin = seconds < 0.0f ? -1.0f : seconds; }

// ==========================================================================
// Gizmo public API
// ==========================================================================

} // namespace castlemist::render
