/// @file
/// @brief The volume lights of a map (world_volume_lights.h).

#include "world_volume_lights.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "castlemist/native/gw2_atex_inflate.hpp"
#include "detail/shader_compile.h"
#include "world_camera.h"
#include "world_lights.h"

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kLongest = 9216;   ///< a box side the game goes up to

struct VolumeCB {
    LightRays rays;
    float start[4];     ///< w: side of a cell
    float cells[4];     ///< w: strength
    float slice[4];     ///< cells a side of a layer, layers beside each other
    float sizes[4];     ///< Light::sizes
    float pass[4];      ///< near, far, encode
};
static_assert(sizeof(VolumeCB) == 9 * 16);

/// A brick is 7 x 7 cells of the grid and 8 x 8 points of the two light pictures. Which brick a place has stands in the
/// brick picture; the last picture says where there is none. Two layers are mixed; the light comes with the way it goes.
constexpr const char* kVolume = R"(
cbuffer VolumeCB : register(b0) {
    float4 uEye; float4 uRay; float4 uRayX; float4 uRayY;
    float4 uStart; float4 uCells; float4 uSlice; float4 uSizes; float4 uPass;
};
Texture2D tNormal : register(t0);
Texture2D<float> tDepth : register(t1);
Texture2D tColor  : register(t2);
Texture2D tWay    : register(t3);
Texture2D tBricks : register(t4);
Texture2D tThere  : register(t5);
SamplerState sSmooth : register(s0);
SamplerState sPoint  : register(s1);
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
/// Where cell @p p of layer @p z is in the pictures, in bricks.
float2 brickAt(float2 p, int z) {
    int columns = (int)uSlice.y;
    float2 layer = float2(z % columns, z / columns);
    return (p + layer * uSlice.x + 0.5) / 7.0;
}
bool lightThere(float2 b) { return tThere.SampleLevel(sPoint, (floor(b) + 0.5) / uSizes.zw, 0).r > 0.5; }
float2 lightAt(float2 b) {
    float2 t = tBricks.SampleLevel(sPoint, b / uSizes.y, 0).rg * 255.0 + b;
    return (floor(t) * 8.0 + frac(t) * 7.0 + 0.5) / uSizes.x;
}
float4 PSMain(float4 sv : SV_Position) : SV_Target {
    int3 at = int3(sv.xy, 0);
    float3 n = tNormal.Load(at).rgb * 2.0 - 1.0;
    if (dot(n, n) < 0.01) discard;   // the sky
    float depth = uPass.x * uPass.y / (uPass.y - tDepth.Load(at) * (uPass.y - uPass.x));
    float3 P = uEye.xyz + (uRay.xyz + sv.x * uRayX.xyz + sv.y * uRayY.xyz) * depth;
    float3 p = (P - uStart.xyz) / uStart.w;
    float3 low = p * 0.5, high = (uCells.xyz - p) * 0.5;
    float edge = min(1.0, min(min(min(low.x, low.y), low.z), min(min(high.x, high.y), high.z)));
    if (edge <= 0) discard;
    float z = max(p.z - 0.75, 0.0);
    float2 b0 = brickAt(p.xy, (int)z), b1 = brickAt(p.xy, (int)z + 1);
    if (!lightThere(b0) || !lightThere(b1)) discard;
    float2 u0 = lightAt(b0), u1 = lightAt(b1);
    float4 way = lerp(tWay.SampleLevel(sSmooth, u0, 0), tWay.SampleLevel(sSmooth, u1, 0), frac(z));
    float4 c = lerp(tColor.SampleLevel(sSmooth, u0, 0), tColor.SampleLevel(sSmooth, u1, 0), frac(z));
    way = way * float4(2, 2, 2, 1) - float4(1, 1, 1, 0);
    float k = max(dot(way, float4(normalize(n), 1)), 0.0);
    return float4(c.rgb * (c.a * 4.0 * k * uCells.w * edge * uPass.z), 0);
}
)";

uint32_t dword(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

} // namespace

bool volume_grid(const MapVolumeLight& v, VolumeGrid& o) {
    o = {};
    const float size = std::floor(v.pack[2]);
    float longest = 0;
    for (int k = 0; k < 3; ++k) {
        const float half = std::min(v.extents[k], kLongest / 2);
        if (!std::isfinite(v.position[k]) || !(half > 0)) return false;
        o.lo[k] = v.position[k] - half;
        o.hi[k] = v.position[k] + half;
        longest = std::max(longest, 2 * half);
    }
    if (!(size > 2 && size < 4096) || !(v.pack[0] >= size && v.pack[0] < 65536)) return false;
    o.slice = size;
    o.columns = std::floor(v.pack[0] / size);
    o.cell = std::floor(longest / (size - 2) + 0.5f);
    if (!(o.cell > 0)) return false;
    const float all = longest + 2 * o.cell;
    for (int k = 0; k < 3; ++k) {
        o.start[k] = o.lo[k] - o.cell;
        o.cells[k] = size * ((o.hi[k] - o.lo[k] + 2 * o.cell) / all);
    }
    return true;
}

bool read_volume_picture(const std::vector<uint8_t>& f, VolumePicture& o, std::string& why) {
    o = {};
    if (f.size() >= 128 && std::memcmp(f.data(), "DDS ", 4) == 0) {
        const uint32_t h = dword(f, 12), w = dword(f, 16), kind = dword(f, 80), bits = dword(f, 88);
        const bool four = bits == 32 && dword(f, 92) == 0xff0000 && dword(f, 96) == 0xff00 && dword(f, 100) == 0xff;
        if ((kind & 4) || !(four || (bits == 8 && dword(f, 92) == 0xff))) return why = "another color format", false;
        const uint32_t each = bits / 8;
        if (!w || !h || w > 16384 || h > 16384 || f.size() - 128 < static_cast<size_t>(w) * h * each) return why = "cut short", false;
        o = {four ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8_UNORM, w, h, w * each, {}};
        o.bytes.assign(f.begin() + 128, f.begin() + 128 + static_cast<std::ptrdiff_t>(static_cast<size_t>(w) * h * each));
        return true;
    }
    try {
        gw2atex::Texture t = gw2atex::inflate(f.data(), f.size(), nullptr, nullptr, 1);
        const uint32_t each = t.format == 22 ? 8 : 16;
        o.format = t.format == 22 ? DXGI_FORMAT_BC1_UNORM : t.format == 26 ? DXGI_FORMAT_BC3_UNORM : t.format == 32 ? DXGI_FORMAT_BC7_UNORM : DXGI_FORMAT_UNKNOWN;
        if (o.format == DXGI_FORMAT_UNKNOWN) return why = "another block format", false;
        if (t.levels.empty()) return why = "empty", false;
        o.width = t.levels[0].width;
        o.height = t.levels[0].height;
        o.pitch = (o.width + 3) / 4 * each;
        o.bytes = std::move(t.levels[0].data);
        if ((o.width | o.height) % 4 || o.bytes.size() < static_cast<size_t>(o.pitch) * (o.height / 4)) return why = "cut short", false;
        return true;
    } catch (const std::exception& e) {
        why = e.what();
        return false;
    }
}

struct WorldVolumeLights::Job {
    size_t light = 0;
    uint32_t files[4] = {};
    std::mutex m;
    bool done = false;
    std::shared_ptr<const Pictures> pictures;   ///< null when done: one could not be read
};

void WorldVolumeLights::set(const std::vector<MapVolumeLight>& in) {
    lights_.clear();
    reading_.reset();   // a thread still reading keeps its own
    shown_ = 0;
    bytes_ = 0;
    busy_ = started_ = false;
    made_ = nullptr;    // the device can be another one
    for (const MapVolumeLight& v : in) {
        Light l;
        if (v.images.size() < 4 || !volume_grid(v, l.grid)) continue;
        bool files = true;
        for (size_t k = 0; k < 4; ++k) files &= (l.files[k] = v.images[k].file) != 0;
        for (int k = 0; k < 2; ++k) l.strength[k] = std::isfinite(v.intensities[k]) ? std::clamp(v.intensities[k], 0.0f, 50.0f) : 0.0f;
        if (files && (l.strength[0] > 0 || l.strength[1] > 0)) lights_.push_back(std::move(l));
    }
}

bool WorldVolumeLights::wants(const Light& l, const float at[2]) const {
    return !l.failed && l.grid.lo[0] <= at[0] + kLightsAround && l.grid.hi[0] >= at[0] - kLightsAround &&
           l.grid.lo[1] <= at[1] + kLightsAround && l.grid.hi[1] >= at[1] - kLightsAround;
}

std::shared_ptr<WorldVolumeLights::Job> WorldVolumeLights::job_of(size_t i) const {
    auto job = std::make_shared<Job>();
    job->light = i;
    std::copy_n(lights_[i].files, 4, job->files);
    return job;
}

void WorldVolumeLights::read_job(Job& job, const Read& read) {
    auto p = std::make_shared<Pictures>();
    VolumePicture* const to[4] = {&p->color, &p->way, &p->bricks, &p->there};
    bool ok = true;
    for (int k = 0; k < 4 && ok; ++k) {
        std::string why;
        try {
            ok = read_volume_picture(read(job.files[k]), *to[k], why);
        } catch (const std::exception& e) {
            ok = false;
            why = e.what();
        }
        if (!ok) std::fprintf(stderr, "[map] volume light picture %u: %s\n", job.files[k], why.c_str());
    }
    std::lock_guard<std::mutex> lock(job.m);
    if (ok) job.pictures = std::move(p);
    job.done = true;
}

void WorldVolumeLights::take_job() {
    if (!reading_) return;
    {
        std::lock_guard<std::mutex> lock(reading_->m);
        if (!reading_->done) return;
        Light& l = lights_[reading_->light];
        l.read = reading_->pictures;
        l.failed = !l.read;
    }
    reading_.reset();
}

void WorldVolumeLights::settle(const float at[2]) {
    if (!read_) return;
    reading_.reset();
    for (size_t i = 0; i < lights_.size(); ++i) {
        if (!wants(lights_[i], at) || lights_[i].read || lights_[i].srv[0]) continue;
        reading_ = job_of(i);
        read_job(*reading_, read_);
        take_job();
    }
    started_ = false;
}

bool WorldVolumeLights::create(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    made_ = dev;
    failed_ = true;
    bytes_ = 0;
    for (Light& l : lights_)
        for (auto& s : l.srv) s.Reset();
    ComPtr<ID3DBlob> vs, ps;
    if (FAILED(compile_shader(kVolume, "VSMain", "vs_5_0", &vs)) || FAILED(compile_shader(kVolume, "PSMain", "ps_5_0", &ps)) ||
        FAILED(dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, vs_.ReleaseAndGetAddressOf())) ||
        FAILED(dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, ps_.ReleaseAndGetAddressOf())))
        return false;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(VolumeCB);
    if (FAILED(dev->CreateBuffer(&bd, nullptr, cb_.ReleaseAndGetAddressOf()))) return false;
    D3D11_BLEND_DESC bl{};
    auto& t = bl.RenderTarget[0];
    t.BlendEnable = TRUE;
    t.SrcBlend = t.DestBlend = t.SrcBlendAlpha = t.DestBlendAlpha = D3D11_BLEND_ONE;
    t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(dev->CreateBlendState(&bl, add_.ReleaseAndGetAddressOf()))) return false;
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    if (FAILED(dev->CreateSamplerState(&sd, smooth_.ReleaseAndGetAddressOf()))) return false;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (FAILED(dev->CreateSamplerState(&sd, point_.ReleaseAndGetAddressOf()))) return false;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(dev->CreateRasterizerState(&rd, raster_.ReleaseAndGetAddressOf()))) return false;
    failed_ = false;
    return true;
}

bool WorldVolumeLights::upload(ID3D11Device* dev, Light& l) {
    const VolumePicture* const from[4] = {&l.read->color, &l.read->way, &l.read->bricks, &l.read->there};
    for (int k = 0; k < 4; ++k) {
        const VolumePicture& p = *from[k];
        D3D11_TEXTURE2D_DESC td{};
        td.Width = p.width;
        td.Height = p.height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = p.format;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA sd{p.bytes.data(), p.pitch, 0};
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(dev->CreateTexture2D(&td, &sd, &t)) || FAILED(dev->CreateShaderResourceView(t.Get(), nullptr, l.srv[k].ReleaseAndGetAddressOf()))) {
            for (auto& s : l.srv) s.Reset();
            return false;
        }
        bytes_ += p.bytes.size();
    }
    l.sizes[0] = static_cast<float>(from[0]->width);
    l.sizes[1] = static_cast<float>(from[2]->width);
    l.sizes[2] = static_cast<float>(from[3]->width);
    l.sizes[3] = static_cast<float>(from[3]->height);
    return true;
}

int WorldVolumeLights::draw(const Frame& f) {
    shown_ = 0;
    busy_ = false;
    if (lights_.empty() || !read_ || !f.target || !f.normals || !f.depth || !create(f.dev)) return 0;
    take_job();
    const float step = started_ && !f.still ? static_cast<float>(std::clamp(f.now - now_, 0.0, 0.25) / WorldLights::kLampFade) : 0.0f;
    ComPtr<ID3D11RasterizerState> was;
    int calls = 0;
    size_t next = lights_.size();
    float nearest = 0;
    for (size_t i = 0; i < lights_.size(); ++i) {
        Light& l = lights_[i];
        const bool wanted = wants(l, f.at);
        if (l.read && !l.srv[0]) {
            l.failed = !upload(f.dev, l);
            l.read.reset();
        }
        const bool here = l.srv[0] != nullptr;
        if (wanted && !here) {   // the nearest one is read next
            float d = 0;
            for (int k = 0; k < 3; ++k) d += std::max({l.grid.lo[k] - f.cam->pos[k], f.cam->pos[k] - l.grid.hi[k], 0.0f});
            if (next == lights_.size() || d < nearest) next = i, nearest = d;
        }
        const float to = wanted && here ? 1.0f : 0.0f;
        if (!f.still) {
            l.weight = !started_ ? to : l.weight < to ? std::min(to, l.weight + step) : std::max(to, l.weight - step);
            busy_ |= l.weight != to;
        }
        const float strength = (f.still ? to : l.weight) * (l.strength[1] + (l.strength[0] - l.strength[1]) * f.day);
        if (!here || !(strength > 0)) continue;
        // In view, and where on the picture.
        bool in = true;
        for (int k = 0; k < 6 && in; ++k) {
            const float* p = f.planes[k];
            in = p[0] * (p[0] > 0 ? l.grid.hi[0] : l.grid.lo[0]) + p[1] * (p[1] > 0 ? l.grid.hi[1] : l.grid.lo[1]) +
                 p[2] * (p[2] > 0 ? l.grid.hi[2] : l.grid.lo[2]) + p[3] >= 0;
        }
        if (!in) continue;
        const Mat4 vp = world_camera_viewproj(*f.cam, static_cast<float>(f.w) / static_cast<float>(std::max(1, f.h)));
        float x0 = 1, x1 = -1, y0 = 1, y1 = -1;
        for (int c = 0; c < 8; ++c) {
            const float p[3] = {c & 1 ? l.grid.hi[0] : l.grid.lo[0], c & 2 ? l.grid.hi[1] : l.grid.lo[1], c & 4 ? l.grid.hi[2] : l.grid.lo[2]};
            float o[4];
            for (int r = 0; r < 4; ++r) o[r] = p[0] * vp.m[r] + p[1] * vp.m[4 + r] + p[2] * vp.m[8 + r] + vp.m[12 + r];
            if (o[3] <= 1e-3f) {   // it reaches behind the camera
                x0 = y0 = -1;
                x1 = y1 = 1;
                break;
            }
            x0 = std::min(x0, o[0] / o[3]);
            x1 = std::max(x1, o[0] / o[3]);
            y0 = std::min(y0, o[1] / o[3]);
            y1 = std::max(y1, o[1] / o[3]);
        }
        const auto px = [](float v, int size) { return static_cast<LONG>(std::clamp((v * 0.5f + 0.5f) * static_cast<float>(size), 0.0f, static_cast<float>(size))); };
        const D3D11_RECT rect{px(x0, f.w), px(-y1, f.h), std::min<LONG>(px(x1, f.w) + 1, f.w), std::min<LONG>(px(-y0, f.h) + 1, f.h)};
        if (rect.right <= rect.left || rect.bottom <= rect.top) continue;

        VolumeCB c{};
        c.rays = light_rays(*f.cam, f.w, f.h);
        std::copy_n(l.grid.start, 3, c.start);
        c.start[3] = l.grid.cell;
        std::copy_n(l.grid.cells, 3, c.cells);
        c.cells[3] = strength;
        c.slice[0] = l.grid.slice;
        c.slice[1] = l.grid.columns;
        std::copy_n(l.sizes, 4, c.sizes);
        c.pass[1] = std::max(f.cam->farDist, 1.0f);
        c.pass[0] = world_camera_near(f.cam->farDist);
        c.pass[2] = f.encode;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(f.ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) break;
        std::memcpy(ms.pData, &c, sizeof c);
        f.ctx->Unmap(cb_.Get(), 0);
        if (calls == 0) {
            f.ctx->RSGetState(&was);
            f.ctx->RSSetState(raster_.Get());
            f.ctx->OMSetRenderTargets(1, &f.target, nullptr);   // the depth is read now
            f.ctx->OMSetBlendState(add_.Get(), nullptr, 0xffffffff);
            f.ctx->IASetInputLayout(nullptr);
            f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            f.ctx->VSSetShader(vs_.Get(), nullptr, 0);
            f.ctx->PSSetShader(ps_.Get(), nullptr, 0);
            f.ctx->PSSetConstantBuffers(0, 1, cb_.GetAddressOf());
            ID3D11SamplerState* samplers[2] = {smooth_.Get(), point_.Get()};
            f.ctx->PSSetSamplers(0, 2, samplers);
        }
        ID3D11ShaderResourceView* in6[6] = {f.normals, f.depth, l.srv[0].Get(), l.srv[1].Get(), l.srv[2].Get(), l.srv[3].Get()};
        f.ctx->PSSetShaderResources(0, 6, in6);
        f.ctx->RSSetScissorRects(1, &rect);
        f.ctx->Draw(3, 0);
        ++calls;
        ++shown_;
    }
    if (calls) {
        ID3D11ShaderResourceView* none[6] = {};
        f.ctx->PSSetShaderResources(0, 6, none);
        f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        f.ctx->OMSetRenderTargets(0, nullptr, nullptr);
        f.ctx->RSSetState(was.Get());
    }
    if (!f.still) {
        started_ = true;
        now_ = f.now;
        if (next < lights_.size() && !reading_) {
            const std::shared_ptr<Job> job = reading_ = job_of(next);
            std::thread([job, read = read_] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                read_job(*job, read);
            }).detach();
        }
        busy_ |= reading_ != nullptr;
    }
    return calls;
}

} // namespace castlemist::render
