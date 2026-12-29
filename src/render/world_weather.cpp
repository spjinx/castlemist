/// @file
/// @brief A map's rain and snow (world_weather.h).

#include "world_weather.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "castlemist/render/world_prep.h"
#include "castlemist/world/world_scene.h"
#include "detail/math.h"
#include "world_camera.h"
#include "world_materials.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr size_t kMaxFields = 16, kMaxParticles = 20000;   // the most of a named field on any map: 6,782
constexpr int kMaxCuts = 6;                                // the client's

struct FieldCB {
    float viewProj[16];
    float eye[4], right[4], up[4];
    float camTile[4];                 // the camera in tiles, the tile ahead of it; time
    float tile[4];                    // size, visibility, deviation / size, type
    float direction[4];
    float frames[4];                  // columns, rows, frames a second, cutouts
    float speed[4];                   // min, max; deviationSpeed min, max
    float cycle[4];                   // period min, max; lifetime min, max
    float depth[4];                   // near, far
    float cuts[kMaxCuts * 3][4];
};

// The client's vertex shaders for types 0, 1 and 2 (0x141d78280, 0x141d7c230, 0x141d74130) and their pixel shader.
constexpr const char* kField = R"(
cbuffer Field : register(b0) {
    row_major float4x4 uVP;
    float4 uEye, uRight, uUp, uCam, uTile, uDir, uFrames, uSpeed, uCycle, uDepth;
    float4 uCuts[18];
};
Texture2D tMap : register(t0);
Texture2D<float> tDepth : register(t1);
SamplerState sMap : register(s0);
struct VSIn { float4 pos : POSITION; float3 look : TEXCOORD0; float3 turn : TEXCOORD1; uint id : SV_VertexID; };
struct VSOut { float4 pos : SV_POSITION; float4 uv : TEXCOORD0; float3 fade : TEXCOORD1; };
float3 wave(float3 x) { float3 w = abs(frac(x) * 2 - 1); return w * w * (3 - 2 * w); }
VSOut VSMain(VSIn i) {
    float t = uCam.w, T = uTile.x, seed = i.pos.w;
    float3 p = i.pos.xyz, q;
    float h = dot(p, p) * seed, twinkle;
    if (uTile.w < 0.5) {
        q = p + uDir.xyz * (lerp(uSpeed.x, uSpeed.y, seed) * t * (2000 / T));
        twinkle = min(wave(h.xxx).x * uTile.y * 4, 1);
    } else if (uTile.w < 1.5) {
        q = p + uDir.xyz * (lerp(uSpeed.x, uSpeed.y, frac(h)) * t * (100 / T));
        float x = h + lerp(uSpeed.z, uSpeed.w, seed) * t * (100 / T), a = x + 0.5;
        float3 w1 = wave(float3(a, x * 0.5, h)), w2 = wave(float3(x - w1.x, a * 2.223, a * 3.223 + 0.1234));
        q.xy += float2(w1.y * w2.x, w2.y + w2.z) * uTile.z;
        twinkle = min(w1.z * uTile.y * 4, 1);
    } else {
        q = p + uDir.xyz * (lerp(uSpeed.x, uSpeed.y, seed) * t * 0.025);
        float n = lerp(uSpeed.z, uSpeed.w, frac(h)) * t * (100 / T), x = h + n;
        q += wave(float3(x + 0.5, x * 0.5, 2 * x + 0.5)) * uTile.z;
        twinkle = wave((h * 100 + n * 4).xxx).x;
        twinkle *= twinkle; twinkle *= twinkle * uTile.y;
    }
    float3 at = frac(q - uCam.xyz), g = (at + uCam.xyz) * T;
    float2 corner = float2(i.id & 1, (i.id >> 1) ^ 1), c = corner * 2 - 1;
    float sn, cs;
    sincos(i.turn.x + i.turn.y * t, sn, cs);
    float3 right = uRight.xyz, up = uUp.xyz;
    if (uTile.w < 0.5) {   // rain: along its fall, turned to the eye
        right = cross(normalize(g - uEye.xyz), uDir.xyz);
        up = -uDir.xyz;
    }
    float3 world = g + (cs * right + sn * up) * i.look.y * c.x + (cs * up - sn * right) * i.look.z * c.y;
    float3 e = at * 2 - 1;
    e = 1 - e * e * e * e;
    float alpha = min(min(e.x, e.y), e.z) * twinkle * i.look.x;
    // on for a while, off for a while; both 0: always on (the client's divide by 0 saturates to it)
    float off = lerp(uCycle.x, uCycle.y, seed), on = lerp(uCycle.z, uCycle.w, seed), whole = (on + off) * 0.999995;
    if (whole > 0) alpha *= 1 - ceil(saturate(frac((seed * whole + t) / whole) * whole - on));
    alpha = min(abs(g.z) * 0.01, alpha);
    float clear = 1;
    for (int k = 0; k < (int)uFrames.w; ++k) {
        float4 h1 = float4(g, 1);
        float3 b = min(abs(float3(dot(uCuts[k * 3], h1), dot(uCuts[k * 3 + 1], h1), dot(uCuts[k * 3 + 2], h1)) * 0.85), 1);
        clear *= any(b >= 1) ? 1 : max(max(b.x, b.y), b.z);
    }
    alpha *= pow(abs(clear), 16);
    VSOut o;
    o.pos = alpha > 0 ? mul(float4(world, 1), uVP) : float4(0, 0, 0, 0);
    float play = uFrames.z > 0 ? t * uFrames.z : 0;
    float2 f = i.turn.z + floor(play) + float2(0, 1), size = uFrames.xy;
    float2 col = frac(f / size.x) * size.x, row = frac(floor(f / size.x) / size.y) * size.y;
    o.uv = float4((col.x + corner.x) / size.x, (row.x + corner.y) / size.y, (col.y + corner.x) / size.x, (row.y + corner.y) / size.y);
    o.fade = float3(alpha, o.pos.w, frac(play));
    return o;
}
float4 PSMain(VSOut i) : SV_Target {
    float d = tDepth.Load(int3(i.pos.xy, 0));
    float scene = uDepth.x * uDepth.y / (uDepth.y - d * (uDepth.y - uDepth.x));
    float soft = saturate((scene - i.fade.y) / 120);
    soft = soft * soft * (3 - 2 * soft);
    float4 c = lerp(tMap.Sample(sMap, i.uv.xy), tMap.Sample(sMap, i.uv.zw), i.fade.z);
    return float4(c.rgb * 2, c.a * i.fade.x * soft * soft);
}
)";

bool finite2(const float v[2]) { return std::isfinite(v[0]) && std::isfinite(v[1]); }

} // namespace

bool is_weather_name(const std::string& name) {
    std::string s;
    for (char c : name) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"snow", "blizzard", "sleet", "hail"})
        if (s.find(w) != std::string::npos) return true;
    for (size_t at = s.find("rain"); at != std::string::npos; at = s.find("rain", at + 1))
        if (s.compare(at, 7, "rainbow") != 0 && (at == 0 || !std::strchr("dtbg", s[at - 1]))) return true;   // drain, train, brain, grain
    return false;
}

bool weather_field_ok(const MapField& f) {
    // 0x10: another shader table, not read. 0x20 adds, 0x40 lies over; 0x80 darkens (its blend is not read).
    return is_weather_name(f.name) && f.particleCount > 0 && f.texFile != 0 && f.extent > 0 && f.type <= 2 && !(f.flags & 0x10) &&
           (f.flags & 0x60) && std::isfinite(f.deviation) && std::isfinite(f.texFPS) && finite2(f.angle) && finite2(f.clustering) &&
           finite2(f.deviationSpeed) && finite2(f.lifetime) && finite2(f.opacity) && finite2(f.period) && finite2(f.rotation) &&
           finite2(f.scaleX) && finite2(f.scaleY) && finite2(f.speed) &&
           std::isfinite(f.fieldDirection[0] + f.fieldDirection[1] + f.fieldDirection[2]);
}

std::vector<uint32_t> world_weather_texture_ids(const castlemist::world::WorldScene& s) {
    std::vector<uint32_t> out;
    for (const MapField& f : s.environment.sky.particleFields)
        if (weather_field_ok(f) && std::find(out.begin(), out.end(), f.texFile) == out.end() && out.size() < kMaxFields) out.push_back(f.texFile);
    return out;
}

float field_visibility(uint32_t flags, bool night, float camera_z) {
    if (!(flags & (night ? 4u : 2u))) return 0.0f;
    const float height = std::min(std::fabs(camera_z) / 10.0f, 1.0f);
    return height * height;
}

std::vector<FieldParticle> field_tile(const MapField& f) {
    uint32_t state = f.seed % 2147483646u + 1;
    const auto u = [&] {
        state = static_cast<uint32_t>(static_cast<uint64_t>(state) * 48271u % 2147483647u);
        return static_cast<float>(static_cast<double>(state) / 2147483647.0);
    };
    const auto in = [&](const float r[2]) { return r[0] + (r[1] - r[0]) * u(); };
    const uint32_t centres = std::clamp(f.clusterCount, 1u, 4096u);
    std::vector<float> centre(centres * 3);
    for (float& c : centre) c = u();
    const float frames = static_cast<float>(std::clamp(f.texColRow[0], 1u, 64u) * std::clamp(f.texColRow[1], 1u, 64u));
    std::vector<FieldParticle> out(std::min<size_t>(f.particleCount, kMaxParticles));
    for (FieldParticle& p : out) {
        for (float& v : p.pos) v = u();
        if (const float pull = in(f.clustering); pull != 0) {   // toward a centre, the short way round the tile
            const uint32_t c = std::min(static_cast<uint32_t>(u() * static_cast<float>(centres)), centres - 1);
            for (int k = 0; k < 3; ++k) {
                float d = centre[c * 3 + static_cast<uint32_t>(k)] - p.pos[k];
                if (std::fabs(d) > 0.5f) d -= std::copysign(1.0f, d);
                if (k == 2 && (f.flags & 0x100)) d = 0;
                p.pos[k] += d * pull;
                p.pos[k] -= std::floor(p.pos[k]);
            }
        }
        p.seed = std::floor(u() * 255) / 255;
        p.opacity = std::clamp(in(f.opacity), 0.0f, 1.0f);
        p.sizeY = in(f.scaleY);
        p.sizeX = in(f.scaleX);
        if (f.flags & 1) p.sizeY = p.sizeX;
        p.spin = in(f.rotation);
        p.angle = in(f.angle);
        p.frame = std::min(std::floor(u() * frames), frames - 1);
    }
    return out;
}

void WorldWeather::reset() {
    fields_.clear();
    cuts_.clear();
    shown_ = 0;
    made_ = nullptr;   // the next device may have the same address
}

void WorldWeather::set(const castlemist::model::Extractor::MapSky& sky) {
    reset();
    for (const MapField& f : sky.particleFields)
        if (weather_field_ok(f) && fields_.size() < kMaxFields) fields_.push_back({f, nullptr, 0});
    for (const auto& c : sky.particleFieldCutouts) {
        float sum = 0;
        for (int k = 0; k < 4; ++k) sum += c.x[k] + c.y[k] + c.z[k];
        if (std::isfinite(sum) && cuts_.size() < static_cast<size_t>(kMaxCuts)) cuts_.push_back(c);
    }
}

bool WorldWeather::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(kField, std::strlen(kField), "world_weather", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vs, &err)) ||
        FAILED(D3DCompile(kField, std::strlen(kField), "world_weather", nullptr, nullptr, "PSMain", "ps_5_0", 0, 0, &ps, &err)))
        return false;
    const D3D11_INPUT_ELEMENT_DESC el[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    static_assert(sizeof(FieldParticle) == 40);
    if (FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)) ||
        FAILED(dev->CreateInputLayout(el, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &il_)))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(FieldCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb_))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    t.DestBlend = D3D11_BLEND_ONE;
    t.SrcBlendAlpha = D3D11_BLEND_ZERO;
    t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, &add_))) return false;
    t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    if (FAILED(dev->CreateBlendState(&bl, &over_))) return false;
    D3D11_DEPTH_STENCIL_DESC dd{};   // the pixel shader compares with the scene itself
    if (FAILED(dev->CreateDepthStencilState(&dd, &noDepth_))) return false;
    for (Field& f : fields_) {
        const std::vector<FieldParticle> tile = field_tile(f.f);
        bd = {};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.ByteWidth = static_cast<UINT>(tile.size() * sizeof(FieldParticle));
        const D3D11_SUBRESOURCE_DATA sd{tile.data(), 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &f.vb))) return false;
        f.count = static_cast<uint32_t>(tile.size());
    }
    failed_ = false;
    return true;
}

int WorldWeather::draw(const Frame& f) {
    shown_ = 0;
    if (fields_.empty() || !f.depth || !create(f.dev)) return 0;
    Vec3 fwd, right, up;
    world_camera_basis(*f.cam, fwd, right, up);
    const float ahead[3] = {fwd.x, fwd.y, fwd.z};
    FieldCB c{};
    std::memcpy(c.viewProj, f.viewProj, sizeof c.viewProj);
    std::copy_n(f.cam->pos, 3, c.eye);
    c.right[0] = right.x; c.right[1] = right.y; c.right[2] = right.z;
    c.up[0] = up.x; c.up[1] = up.y; c.up[2] = up.z;
    c.depth[0] = f.nearDist;
    c.depth[1] = f.farDist;
    for (size_t i = 0; i < cuts_.size(); ++i) {
        std::copy_n(cuts_[i].x, 4, c.cuts[i * 3]);
        std::copy_n(cuts_[i].y, 4, c.cuts[i * 3 + 1]);
        std::copy_n(cuts_[i].z, 4, c.cuts[i * 3 + 2]);
    }
    bool bound = false;
    for (const Field& it : fields_) {
        const MapField& p = it.f;
        const float seen = field_visibility(p.flags, f.night, f.cam->pos[2]);
        ID3D11ShaderResourceView* tex = f.textures->srv(p.texFile, false);
        if (!(seen > 0) || !tex) continue;
        const float T = static_cast<float>(p.extent);
        for (int k = 0; k < 3; ++k) c.camTile[k] = (f.cam->pos[k] - T / 2 + (T / 2 + 65.05f) * ahead[k]) / T;
        c.camTile[3] = static_cast<float>(f.clock);
        const float tile[4] = {T, seen, p.deviation / T, static_cast<float>(p.type)};
        std::copy_n(tile, 4, c.tile);
        const float l = std::hypot(p.fieldDirection[0], p.fieldDirection[1], p.fieldDirection[2]);
        for (int k = 0; k < 3; ++k) c.direction[k] = l > 1e-6f ? p.fieldDirection[k] / l : 0.0f;
        const float frames[4] = {static_cast<float>(std::clamp(p.texColRow[0], 1u, 64u)), static_cast<float>(std::clamp(p.texColRow[1], 1u, 64u)),
                                 (p.flags & 0x200) ? p.texFPS : 0.0f, static_cast<float>(cuts_.size())};
        std::copy_n(frames, 4, c.frames);
        const float speed[4] = {p.speed[0], p.speed[1], p.deviationSpeed[0], p.deviationSpeed[1]},
                    cycle[4] = {p.period[0], p.period[1], p.lifetime[0], p.lifetime[1]};
        std::copy_n(speed, 4, c.speed);
        std::copy_n(cycle, 4, c.cycle);
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) break;
        std::memcpy(ms.pData, &c, sizeof c);
        f.ctx->Unmap(cb_.Get(), 0);
        if (!bound) {
            bound = true;
            f.ctx->IASetInputLayout(il_.Get());
            f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
            f.ctx->VSSetConstantBuffers(0, 1, cb_.GetAddressOf());
            f.ctx->PSSetShader(ps_.Get(), nullptr, 0);
            f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
            f.ctx->PSSetSamplers(0, 1, &f.sampler);
            f.ctx->OMSetDepthStencilState(noDepth_.Get(), 0);
            f.ctx->RSSetState(f.raster);
        }
        ID3D11ShaderResourceView* srvs[2] = {tex, f.depth};
        f.ctx->PSSetShaderResources(0, 2, srvs);
        f.ctx->OMSetBlendState((p.flags & 0x20) ? add_.Get() : over_.Get(), nullptr, 0xffffffff);
        const UINT stride = sizeof(FieldParticle), zero = 0;
        f.ctx->IASetVertexBuffers(0, 1, it.vb.GetAddressOf(), &stride, &zero);
        f.ctx->DrawInstanced(4, it.count, 0, 0);
        ++shown_;
    }
    if (bound) {
        ID3D11ShaderResourceView* none[2] = {};
        f.ctx->PSSetShaderResources(0, 2, none);
        f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
    return shown_;
}

} // namespace castlemist::render
