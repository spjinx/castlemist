/// @file
/// @brief A finished picture shown in a view (castlemist/render/photo.h set_still), and how to tell
///        that the view has moved on from it.

#include "castlemist/render/photo.h"

#include <type_traits>

#include "castlemist/render/aim_view.h"
#include "castlemist/render/pose_view.h"
#include "castlemist/render/spring_view.h"

#include "detail/shader_compile.h"
#include "detail/state.h"

namespace castlemist::render {
namespace {

const char* const kStill = R"(
Texture2D gStill : register(t0);
SamplerState gSamp : register(s0);
struct VO { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
float4 PSStill(VO i):SV_Target { return gStill.SampleLevel(gSamp, i.uv, 0); }
)";

bool still_ready() {
    if (g_stillPS) return true;
    ComPtr<ID3DBlob> ps;
    return SUCCEEDED(compile_shader(kStill, "PSStill", "ps_5_0", &ps)) &&
           SUCCEEDED(g_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, g_stillPS.ReleaseAndGetAddressOf()));
}

} // namespace

void set_still(const PhotoPixels* picture) {
    g_stillSRV.Reset();
    if (!picture || !g_dev || picture->width < 1 || picture->height < 1 ||
        picture->rgba.size() != static_cast<size_t>(picture->width) * static_cast<size_t>(picture->height) * 4)
        return;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = static_cast<UINT>(picture->width);
    d.Height = static_cast<UINT>(picture->height);
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = picture->rgba.data();
    sd.SysMemPitch = d.Width * 4;
    ComPtr<ID3D11Texture2D> tex;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, &sd, &tex))) g_dev->CreateShaderResourceView(tex.Get(), nullptr, &g_stillSRV);
}

bool has_still() { return g_stillSRV != nullptr; }

bool draw_still() {
    if (!g_stillSRV || !g_postVS || !g_sampPoint || !still_ready()) return false;
    clear_to_backdrop(g_rtv.Get());   // seen where the picture is clear
    g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(g_w), static_cast<float>(g_h), 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_rsSolid.Get());
    g_ctx->OMSetDepthStencilState(g_dssNoDepth.Get(), 0);
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->OMSetBlendState(g_blendAlpha.Get(), bf, 0xffffffff);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_postVS.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_stillPS.Get(), nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, g_stillSRV.GetAddressOf());
    g_ctx->PSSetSamplers(0, 1, g_sampPoint.GetAddressOf());
    g_ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none[] = {nullptr};
    g_ctx->PSSetShaderResources(0, 1, none);
    return true;
}

namespace {

/// FNV-1a over plain values.
class Key {
public:
    template <class... T>
    void take(const T&... v) {
        (add(&v, sizeof v), ...);
        static_assert((std::is_arithmetic_v<std::remove_all_extents_t<T>> && ...));   // nothing between the values
    }
    void add(const void* data, size_t size) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) value_ = (value_ ^ p[i]) * 1099511628211ULL;
    }
    uint64_t value() const { return value_; }

private:
    uint64_t value_ = 1469598103934665603ULL;
};

} // namespace

uint64_t picture_key() {
    Key k;
    k.take(g_w, g_h, g_rot.m, g_dist, g_focus, g_fov_y, g_shift_y, g_center.x, g_center.y, g_center.z, g_radius);
    k.take(static_cast<int>(g_mode), static_cast<int>(g_color_by), g_clip_index, g_anim_time, g_anim_playing, hand_pose_version());
    k.take(g_light_intensity, g_light_follow, g_light_angle, g_light_turn, g_ambient, g_sun_scale, g_preview_rig, g_lightprepass_on,
           g_rig_turn.turn, g_rig_turn.height, g_portrait.on, g_env_rig_active, g_cloth_enabled);
    k.take(static_cast<int>(g_backdrop.kind), g_backdrop.top, g_backdrop.bottom);
    const ModelEdits e = model_edits();
    k.take(e.upload, e.materials, e.clips, e.vertices);
    const ModelLook l = model_look();
    for (const ModelLook::Part& p : l.parts) k.take(p.lod, p.reduced, p.picked, p.shown);
    k.take(l.lod_level, l.alpha_cutoff, l.position, l.rotation, l.scale, l.effects, l.at_camera);
    for (const auto& s : l.shapes) {
        k.add(s.name.data(), s.name.size());
        k.take(s.weight);
    }
    // Where a model that looks at the camera has turned to so far.
    const castlemist::extract::AimPose::State aim = g_aim.state();
    k.take(aim.dir, aim.has_dir, aim.moving);
    for (const auto& a : aim.in_use) k.take(a.setting, a.weight);
    // Feet on a slope and what swings: another number each time until they are at rest.
    k.take(l.ground.on, l.ground.slope, l.ground.turn, l.ground.step, springs_swing());
    if (g_stand.moving() || (springs_shown() && g_spring_state.moving())) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        k.take(now.QuadPart);
    }
    return k.value();
}

} // namespace castlemist::render
