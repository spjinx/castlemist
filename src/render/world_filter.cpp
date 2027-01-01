/// @file
/// @brief The Map window's colour filter (see world_filter.h; the client's addresses are in gw2-colour-filter.md).

#include "world_filter.h"
#include "world_under_water.h"

#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace castlemist::render {

namespace {

using Extractor = castlemist::model::Extractor;
using Effect = Extractor::MapEnvEffect;
using Zone = Extractor::MapEnvZone;

constexpr float kSmall = 1.0f / 512.0f;   // the client's "nothing" (0x140d6d820)

float square(float v) { return v * v; }

/// The squared distance of (x, y) from the segment a-b.
float to_segment2(float x, float y, const std::array<float, 2>& a, const std::array<float, 2>& b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
    const float t = l2 > 0 ? std::clamp(((x - a[0]) * dx + (y - a[1]) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    return square(x - a[0] - t * dx) + square(y - a[1] - t * dy);
}

bool inside(const std::vector<std::array<float, 2>>& poly, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const auto &a = poly[i], &b = poly[j];
        if ((a[1] > y) != (b[1] > y) && x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

/// From 1 at the inner radius to 0 at the outer one, straight in the squared distance.
float ring(float d2, float inner, float outer) {
    if (d2 <= square(inner)) return 1;
    if (d2 >= square(outer)) return 0;
    return (square(outer) - d2) / (square(outer) - square(inner));
}

float shape_weight(const Zone& z, size_t k, const float p[3]) {
    const auto& s = z.shapeInfo[k];
    const float dx = p[0] - s.center[0], dy = p[1] - s.center[1], dz = std::fabs(p[2] - s.center[2]);
    const float half = s.height * 0.5f;
    float w = 0;
    switch (s.type & 0xff) {
        case 0: w = ring(dx * dx + dy * dy + dz * dz, s.fadeInner, s.fadeOuter); break;   // a ball
        case 1: w = dz <= s.height ? ring(dx * dx + dy * dy, s.fadeInner, s.fadeOuter) : 0.0f; break;   // a drum
        case 2: {   // an outline: from 0 at its edge, its floor and its ceiling to 1 inside
            if (k >= z.shapes.size() || z.shapes[k].size() < 3 || !(dz <= half) || !inside(z.shapes[k], p[0], p[1])) return 0;
            w = 1;
            if (s.fadeInner == 0) break;
            const auto& poly = z.shapes[k];
            float d2 = 3.4e38f;
            for (size_t i = 0; i < poly.size(); ++i) d2 = std::min(d2, to_segment2(p[0], p[1], poly[i], poly[(i + 1) % poly.size()]));
            w = std::min(1.0f, d2 / square(s.fadeInner));
            if (s.fadeOuter > 0) w = std::min(w, (half - dz) / s.fadeOuter);
            break;
        }
        default: break;
    }
    return std::isfinite(w) ? w : 0.0f;
}

/// @p effects at the three slots' weights, times @p w. A slot the block does not store reads as its first one.
void add_slots(FilterMix& mix, const std::vector<Effect>& effects, const std::array<float, 3>& slots, float w) {
    for (size_t k = 0; k < slots.size(); ++k)
        if (slots[k] > 0) mix.add(effects[k < effects.size() ? k : 0], slots[k] * w);
}

const char* const kFilter = R"(
cbuffer Filter : register(b0) {
    float4 gGlow;     // rgb, how much each blur pass adds
    float4 gLevel;    // rgb: what the brightness must be above to glow; w: a colour table is bound
    float4 gTint;     // rgb, amount
    float4 gTarget;   // rgb: the colour the tint looks for, over its own mean; w: how strictly
    float4 gStep;     // xy: one texel (down) or one blur step; z: the saturation; w: 1 the glow is screened, 2 added
};
Texture2D gA : register(t0);
Texture2D gB : register(t1);
Texture2D gTable : register(t2);
SamplerState gClamp : register(s0);
static const float3 kLuma = float3(0.2125, 0.7154, 0.0721);

struct Out { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Out VSMain(uint id : SV_VertexID) {
    Out o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 PSDown(Out i) : SV_Target {
    float3 c = 0.25 * (gA.SampleLevel(gClamp, i.uv + gStep.xy * float2(-1, -1), 0).rgb +
                       gA.SampleLevel(gClamp, i.uv + gStep.xy * float2( 1, -1), 0).rgb +
                       gA.SampleLevel(gClamp, i.uv + gStep.xy * float2(-1,  1), 0).rgb +
                       gA.SampleLevel(gClamp, i.uv + gStep.xy * float2( 1,  1), 0).rgb);
    return float4(saturate(c * dot(c, kLuma) - gLevel.rgb), 1);
}
float4 PSBlur(Out i) : SV_Target {
    float3 c = 0.147914 * gA.SampleLevel(gClamp, i.uv - 2.247664 * gStep.xy, 0).rgb +
               0.487427 * gA.SampleLevel(gClamp, i.uv - 0.444672 * gStep.xy, 0).rgb +
               0.328026 * gA.SampleLevel(gClamp, i.uv + 1.339244 * gStep.xy, 0).rgb +
               0.036633 * gA.SampleLevel(gClamp, i.uv + 3.0 * gStep.xy, 0).rgb;
    return float4(c * (1 + gGlow.w), 1);
}
float3 table(float3 c) {
    c = saturate(c);
    float slice = c.b * 15;
    float2 at = float2(c.r * 0.05859375 + 0.001953125 + floor(slice) * 0.0625, c.g * 0.9375 + 0.03125);
    return lerp(gTable.SampleLevel(gClamp, at, 0).rgb, gTable.SampleLevel(gClamp, at + float2(0.0625, 0), 0).rgb, frac(slice));
}
float4 PSCombine(Out i) : SV_Target {
    float3 scene = gA.SampleLevel(gClamp, i.uv, 0).rgb, c = scene;
    float grey = dot(scene, kLuma);
    if (gStep.z != 1) c = lerp(grey.xxx, scene, 0.98 * gStep.z + 0.008);
    if (gTint.w != 0) {
        float off = min(1, dot(abs(scene / max(dot(scene, 1.0 / 3), 1e-5) - gTarget.rgb), 1.0 / 3));
        c = lerp(c, gTint.rgb * grey, pow((1 - off) * 0.99999 + 0.00001, gTarget.w) * gTint.w);
    }
    if (gStep.w != 0) {
        float3 glow = 2 * gGlow.rgb * gB.SampleLevel(gClamp, i.uv, 0).rgb;
        c = gStep.w > 1 ? c + glow : 1 - (1 - c) * (1 - glow);
    }
    if (gLevel.w != 0) c = table(c);
    return float4(c, 1);
}
)";

struct FilterCB {
    float glow[4], level[4], tint[4], target[4], step[4];
};

} // namespace

std::array<float, 3> filter_slot_weights(float day, bool underWater) {
    if (underWater) return {0, 0, 1};
    day = std::clamp(day, 0.0f, 1.0f);
    return {day, 1 - day, 0};
}

float env_zone_weight(const Zone& z, const float p[3]) {
    float w = 0;
    for (size_t k = 0; k < z.shapeInfo.size(); ++k) w = std::max(w, shape_weight(z, k, p));
    return w;
}

void FilterMix::add(const Effect& e, float w) {
    for (int k = 0; k < 3; ++k) {
        glow[k] += e.glow[k] * w;
        glowLevel[k] += e.glowLevel[k] * w;
        tint[k] += e.tintColor[k] * w;
        tintTarget[k] += e.tintTargetColor[k] * w;
    }
    glowAmplify += e.glowAmplify * w;
    saturation += ((e.has & Effect::Saturation) ? e.saturation : 1.0f) * w;
    tintAmount += e.tintAmount * w;
    tintFocus += e.tintFocus * w;
    if (e.clutFile) tables[e.clutFile] += w;
    else noTable += w;
}

bool FilterMix::glows() const { return std::max({glow[0], glow[1], glow[2]}) > kSmall; }
bool FilterMix::tints() const { return std::fabs(tintAmount) > kSmall || saturation < 0.98f || saturation > 1.02f; }

std::vector<EnvPart> env_parts(const Extractor::MapSky& sky, const float p[3]) {
    std::vector<EnvPart> parts;
    bool only = false;   // a zone with flag bit 0 leaves out the zones without it
    for (const Zone& z : sky.zones) {
        if (z.type == 3 || z.type == 4) continue;   // the game switches these on by the hour or in a homestead
        const float w = env_zone_weight(z, p);
        if (!(w > 0)) continue;
        parts.push_back({&z, w});
        only = only || (z.flags & 1);
    }
    if (only) std::erase_if(parts, [](const EnvPart& q) { return !(q.zone->flags & 1); });
    float sum = 0;
    for (const EnvPart& q : parts) sum += q.w;
    if (sum > 1)
        for (EnvPart& q : parts) q.w /= sum;
    else if (sum < 1)
        parts.push_back({nullptr, 1 - sum});
    return parts;
}

FilterMix mix_filter(const Extractor::MapSky& sky, const float p[3], float day, bool underWater) {
    return mix_filter(sky, env_parts(sky, p), day, underWater);
}

FilterMix mix_filter(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, bool underWater) {
    const std::array<float, 3> slots = filter_slot_weights(day, underWater);
    FilterMix mix;
    mix.added = (sky.mapFlags & 2) != 0;
    float kept = 0;   // what the blocks' night bytes leave of the glow under water
    float map = 0;    // what the zones leave, and those without an effect of their own
    for (const EnvPart& q : parts) {
        kept += q.w * night_water_factor(q.zone ? q.zone->nightMods : sky.nightMods, 1, day);
        if (!q.zone || q.zone->effect.empty()) map += q.w;
        else add_slots(mix, q.zone->effect, slots, q.w);
    }
    if (map > 0) add_slots(mix, sky.effect.empty() ? std::vector<Effect>(1) : sky.effect, slots, map);
    if (underWater) {
        for (float& g : mix.glow) g *= kept;
        mix.glowAmplify *= kept;
    }
    return mix;
}

FilterTable plain_filter_table() {
    FilterTable t(static_cast<size_t>(kFilterTableW) * kFilterTableH * 4);
    for (int y = 0; y < kFilterTableH; ++y)
        for (int x = 0; x < kFilterTableW; ++x) {
            uint8_t* c = &t[static_cast<size_t>(y * kFilterTableW + x) * 4];
            c[0] = static_cast<uint8_t>(x % 16 * 17);
            c[1] = static_cast<uint8_t>(y * 17);
            c[2] = static_cast<uint8_t>(x / 16 * 17);
            c[3] = 255;
        }
    return t;
}

FilterTable mix_filter_tables(const FilterMix& mix, const std::map<uint32_t, FilterTable>& loaded) {
    const FilterTable plain = plain_filter_table();
    std::vector<float> sum(plain.size(), 0.0f);
    const auto add = [&](const FilterTable& t, float w) {
        for (size_t i = 0; i < sum.size(); ++i) sum[i] += static_cast<float>(t[i]) * w;
    };
    float rest = mix.noTable;
    bool any = false;
    for (const auto& [file, w] : mix.tables) {
        const auto it = loaded.find(file);
        if (it == loaded.end() || it->second.size() != plain.size()) { rest += w; continue; }
        add(it->second, w);
        any = true;
    }
    if (!any) return {};
    if (rest > 0) add(plain, rest);
    FilterTable out(plain.size());
    for (size_t i = 0; i < sum.size(); ++i) out[i] = static_cast<uint8_t>(std::clamp(sum[i] + 0.5f, 0.0f, 255.0f));
    return out;
}

std::vector<uint32_t> filter_table_ids(const Extractor::MapSky& sky) {
    std::vector<uint32_t> out;
    const auto take = [&](const std::vector<Effect>& effects) {
        for (const Effect& e : effects)
            if (e.clutFile && std::find(out.begin(), out.end(), e.clutFile) == out.end()) out.push_back(e.clutFile);
    };
    take(sky.effect);
    for (const Zone& z : sky.zones) take(z.effect);
    return out;
}

std::vector<uint32_t> world_filter_table_ids(const castlemist::world::WorldScene& s) { return filter_table_ids(s.environment.sky); }

std::vector<ShaderText> WorldFilter::shader_texts() {
    return {{kFilter, "VSMain", "vs_5_0"}, {kFilter, "PSDown", "ps_5_0"}, {kFilter, "PSBlur", "ps_5_0"}, {kFilter, "PSCombine", "ps_5_0"}};
}

void WorldFilter::set(const Extractor::MapSky& sky) {
    sky_ = {};
    sky_.effect = sky.effect;
    sky_.mapFlags = sky.mapFlags;
    sky_.nightMods = sky.nightMods;
    wanted_ = filter_table_ids(sky);
    tables_.clear();
    tableMix_.clear();
    tableCount_ = 0;
}

void WorldFilter::reset() {
    made_ = nullptr;   // the next device may have the same address
    failed_ = false;
    scene_ = small_[0] = small_[1] = {};
    tableTex_.Reset();
    tableSrv_.Reset();
    tableMix_.clear();
    w_ = h_ = 0;
}

void WorldFilter::take_table(const CappedTexture& t) {
    if (std::find(wanted_.begin(), wanted_.end(), t.fileId) == wanted_.end() || t.mips.empty()) return;
    if (t.width != kFilterTableW || t.height != kFilterTableH || t.mips[0].size() != plain_filter_table().size()) return;
    tables_[t.fileId] = t.mips[0];
}

bool WorldFilter::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    reset();
    made_ = dev;
    failed_ = true;
    ComPtr<ID3DBlob> vs;
    if (FAILED(compile_shader(kFilter, "VSMain", "vs_5_0", &vs)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)))
        return false;
    const auto pixel = [&](const char* entry, ComPtr<ID3D11PixelShader>& to) {
        ComPtr<ID3DBlob> ps;
        return SUCCEEDED(compile_shader(kFilter, entry, "ps_5_0", &ps)) &&
               SUCCEEDED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &to));
    };
    if (!pixel("PSDown", psDown_) || !pixel("PSBlur", psBlur_) || !pixel("PSCombine", psCombine_)) return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(FilterCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, &clamp_))) return false;
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask =
        D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (FAILED(dev->CreateBlendState(&bl, &rgbOnly_))) return false;
    D3D11_DEPTH_STENCIL_DESC dd{};
    if (FAILED(dev->CreateDepthStencilState(&dd, &noDepth_))) return false;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(dev->CreateRasterizerState(&rd, &raster_))) return false;
    failed_ = false;
    return true;
}

bool WorldFilter::resize(ID3D11Device* dev, ID3D11Texture2D* picture) {
    D3D11_TEXTURE2D_DESC td{};
    picture->GetDesc(&td);
    if (td.SampleDesc.Count != 1) return false;
    const int w = static_cast<int>(td.Width), h = static_cast<int>(td.Height);
    if (w == w_ && h == h_ && scene_.srv) return true;
    scene_ = small_[0] = small_[1] = {};
    w_ = w;
    h_ = h;
    const auto make = [&](Target& t, bool drawn) {
        td.MipLevels = td.ArraySize = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.CPUAccessFlags = td.MiscFlags = 0;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (drawn ? D3D11_BIND_RENDER_TARGET : 0u);
        return SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &t.tex)) &&
               SUCCEEDED(dev->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv)) &&
               (!drawn || SUCCEEDED(dev->CreateRenderTargetView(t.tex.Get(), nullptr, &t.rtv)));
    };
    bool ok = make(scene_, false);
    td.Width = static_cast<UINT>(std::max(1, w / 4));
    td.Height = static_cast<UINT>(std::max(1, h / 4));
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ok = ok && make(small_[0], true) && make(small_[1], true);
    if (!ok) scene_ = small_[0] = small_[1] = {};
    return ok;
}

bool WorldFilter::upload_table(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FilterMix& mix) {
    if (mix.tables.empty() || tables_.empty()) return false;
    if (tableSrv_ && tableMix_ == mix.tables && tableCount_ == tables_.size()) return true;
    const FilterTable t = mix_filter_tables(mix, tables_);
    if (t.empty()) return false;
    if (!tableSrv_) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = kFilterTableW;
        td.Height = kFilterTableH;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tableTex_)) ||
            FAILED(dev->CreateShaderResourceView(tableTex_.Get(), nullptr, &tableSrv_)))
            return false;
    }
    ctx->UpdateSubresource(tableTex_.Get(), 0, nullptr, t.data(), kFilterTableW * 4, 0);
    tableMix_ = mix.tables;
    tableCount_ = tables_.size();
    return true;
}

int WorldFilter::draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h,
                      const std::vector<EnvPart>& parts, float day, bool underWater, ID3D11ShaderResourceView* glowOf) {
    if (!target || w <= 0 || h <= 0) return 0;
    const FilterMix mix = mix_filter(sky_, parts, day, underWater);
    const bool glow = mix.glows(), tint = mix.tints();
    if ((!glow && !tint && (mix.tables.empty() || tables_.empty())) || !create(dev)) return 0;
    ComPtr<ID3D11Resource> res;
    ComPtr<ID3D11Texture2D> picture;
    target->GetResource(&res);
    if (FAILED(res.As(&picture)) || !resize(dev, picture.Get())) return 0;
    const bool table = upload_table(dev, ctx, mix);
    if (!glow && !tint && !table) return 0;

    FilterCB c{};
    std::copy_n(mix.glow, 3, c.glow);
    c.glow[3] = mix.glowAmplify;
    std::copy_n(mix.glowLevel, 3, c.level);
    c.level[3] = table ? 1.0f : 0.0f;
    std::copy_n(mix.tint, 3, c.tint);
    c.tint[3] = tint ? mix.tintAmount : 0.0f;
    float mean = 0;
    for (int k = 0; k < 3; ++k) mean += (c.target[k] = std::max(mix.tintTarget[k], 0.004f)) / 3;
    for (int k = 0; k < 3; ++k) c.target[k] /= mean;
    c.target[3] = std::clamp(mix.tintFocus, 0.0f, 1.0f);

    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->CopyResource(scene_.tex.Get(), picture.Get());
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
    ctx->PSSetSamplers(0, 1, clamp_.GetAddressOf());
    ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
    ctx->OMSetBlendState(rgbOnly_.Get(), nullptr, 0xffffffff);
    ctx->RSSetState(raster_.Get());
    int draws = 0;
    const auto pass = [&](ID3D11PixelShader* ps, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, ID3D11RenderTargetView* to,
                          int tw, int th) {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
        std::memcpy(ms.pData, &c, sizeof c);
        ctx->Unmap(cb_.Get(), 0);
        ID3D11ShaderResourceView* none[3] = {};
        ctx->PSSetShaderResources(0, 3, none);
        ctx->OMSetRenderTargets(1, &to, nullptr);
        ID3D11ShaderResourceView* in[3] = {a, b, table ? tableSrv_.Get() : nullptr};
        ctx->PSSetShaderResources(0, 3, in);
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(tw), static_cast<float>(th), 0, 1};
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
        ++draws;
    };
    if (glow) {
        const int sw = std::max(1, w_ / 4), sh = std::max(1, h_ / 4);
        c.step[0] = 1.0f / static_cast<float>(w_);
        c.step[1] = 1.0f / static_cast<float>(h_);
        pass(psDown_.Get(), glowOf ? glowOf : scene_.srv.Get(), nullptr, small_[0].rtv.Get(), sw, sh);
        for (int k = 0; k < 4; ++k) {   // across, down, then both again twice as wide
            const float wide = k < 2 ? 1.0f : 2.0f;
            c.step[0] = k % 2 == 0 ? wide / static_cast<float>(sw) : 0.0f;
            c.step[1] = k % 2 == 0 ? 0.0f : wide / static_cast<float>(sh);
            pass(psBlur_.Get(), small_[k % 2].srv.Get(), nullptr, small_[1 - k % 2].rtv.Get(), sw, sh);
        }
    }
    c.step[2] = tint ? mix.saturation : 1.0f;
    c.step[3] = !glow ? 0.0f : mix.added ? 2.0f : 1.0f;
    pass(psCombine_.Get(), scene_.srv.Get(), small_[0].srv.Get(), target, w_, h_);
    ID3D11ShaderResourceView* none[3] = {};
    ctx->PSSetShaderResources(0, 3, none);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    return draws;
}

} // namespace castlemist::render
