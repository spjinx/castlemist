/// @file
/// @brief The last picture steps (world_last_steps.h). The rules and numbers were read in the client's shaders and are
///        written out here in our own words; the smooth edges follow the published FXAA method with the client's settings
///        (docs/research/gw2-engine-last-picture.md).

#include "world_last_steps.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

struct StepCB {
    float size[4];     // the picture's width and height, one pixel of it
    float share[4];    // the eye: dark, plain, bright; the dark curve's factor
    float curve[4];    // x: the dark curve's exponent
    float sun[4];      // xy: where the rays come from
};

constexpr const char* kSteps = CM_SCREEN_PASS_HLSL R"(
cbuffer StepCB : register(b0) { float4 uSize; float4 uShare; float4 uCurve; float4 uSun; };
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
SamplerState sClamp : register(s0);

float3 At(float2 uv) { return t0.SampleLevel(sClamp, uv, 0).rgb; }

// A quarter of the size, each way: four looks between the pixels.
float4 PSQuarter(Screen i) : SV_Target {
    uint w, h;
    t0.GetDimensions(w, h);
    float2 px = 1 / float2(w, h);
    return float4(0.25 * (At(i.uv + px * float2(-1, -1)) + At(i.uv + px * float2(1, -1)) + At(i.uv + px * float2(-1, 1)) + At(i.uv + px)), 1);
}
// How bright the picture is: 11 x 11 looks, from edge to edge.
float4 PSMean(Screen i) : SV_Target {
    float3 sum = 0;
    [loop] for (int y = 0; y < 11; ++y)
        [loop] for (int x = 0; x < 11; ++x) sum += At(float2(x, y) * 0.1);
    return dot(sum / 121, float3(0.2126, 0.7152, 0.0722));
}
// The picture for an eye used to that: its brightness changes, its colours stay.
float4 PSEye(Screen i) : SV_Target {
    float3 c = t0.Load(int3(i.pos.xy, 0)).rgb;
    c *= c;
    float3 xyz = float3(dot(c, float3(0.4124, 0.3576, 0.1805)), dot(c, float3(0.2126, 0.7152, 0.0722)), dot(c, float3(0.0193, 0.1192, 0.9505)));
    float2 kind = xyz.xy / (xyz.x + xyz.y + xyz.z + 1e-5);
    float y = xyz.y, four = 4 * y;
    y = saturate(uShare.y * y + uShare.x * uShare.w * pow(max(y, 1e-9), uCurve.x) + uShare.z * min(y, four * four / 6));
    float each = y / (kind.y + 1e-5);
    xyz = float3(kind.x * each, y, (1 - kind.x - kind.y) * each);
    c = float3(dot(xyz, float3(3.2405, -1.5371, -0.4985)), dot(xyz, float3(-0.9693, 1.8760, 0.0416)), dot(xyz, float3(0.0556, -0.2040, 1.0572)));
    // Half a step of noise against bands, the same in every picture.
    float2 p = floor(i.pos.xy);
    float noise = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
    return float4(sqrt(max(c, 0)) + (noise - 0.5) / 255, 1);
}

// t0: the sun card's marks at full size.
float4 PSMask(Screen i) : SV_Target {
    float2 px = uSize.zw;
    return 0.2 * (At(i.uv).r + At(i.uv + px * float2(-1, -1)).r + At(i.uv + px * float2(1, -1)).r + At(i.uv + px * float2(-1, 1)).r + At(i.uv + px).r);
}
// t0 the picture, t1 the mask: light carried from the marked places away from the sun.
float4 PSRays(Screen i) : SV_Target {
    float2 step = (i.uv - uSun.xy) * (0.81977 / 32), at = i.uv;
    float3 sum = 0;
    float strength = 0.3;
    [loop] for (int k = 0; k < 32; ++k) {
        at -= step;
        float m = t1.SampleLevel(sClamp, at, 0).r;
        sum += At(at) * (m * strength);
        strength *= 0.91;
    }
    return float4(t0.Load(int3(i.pos.xy, 0)).rgb + sum, 1);
}

float Green(float2 uv) { return t0.SampleLevel(sClamp, uv, 0).g; }
// Smooth edges: finds the ends of a step between two rows (or columns) and moves the look across it by how near the
// closer end is; single dots are taken back by the brightness around them.
float4 PSEdges(Screen i) : SV_Target {
    static const float kStride[5] = {1, 1.5, 2, 4, 12};
    float2 px = uSize.zw, uv = i.uv;
    float3 own = At(uv);
    float m = own.g;
    float n = Green(uv - float2(0, px.y)), s = Green(uv + float2(0, px.y)), w = Green(uv - float2(px.x, 0)), e = Green(uv + float2(px.x, 0));
    float high = max(m, max(max(n, s), max(w, e))), low = min(m, min(min(n, s), min(w, e))), range = high - low;
    if (range < max(0.0833, high * 0.166)) return float4(own, 1);
    float nw = Green(uv - px), se = Green(uv + px), ne = Green(uv + float2(px.x, -px.y)), sw = Green(uv + float2(-px.x, px.y));

    // `level`: the brightness changes more from row to row than from column to column.
    float rows = abs(nw + sw - 2 * w) + 2 * abs(n + s - 2 * m) + abs(ne + se - 2 * e);
    float columns = abs(nw + ne - 2 * n) + 2 * abs(w + e - 2 * m) + abs(sw + se - 2 * s);
    bool level = rows >= columns;
    float before = level ? n : w, after = level ? s : e;
    float toBefore = abs(before - m), toAfter = abs(after - m), steepest = max(toBefore, toAfter);
    float side = level ? px.y : px.x;
    float other = after;
    if (toBefore >= toAfter) {
        side = -side;
        other = before;
    }
    float middle = 0.5 * (m + other), enough = 0.25 * steepest;
    bool darker = m < middle;

    float2 along = level ? float2(px.x, 0) : float2(0, px.y);
    float2 edge = uv + (level ? float2(0, side * 0.5) : float2(side * 0.5, 0));
    float2 a = edge, b = edge;
    float endA = 0, endB = 0;
    bool doneA = false, doneB = false;
    [loop] for (int k = 0; k < 5 && !(doneA && doneB); ++k) {
        if (!doneA) {
            a -= along * kStride[k];
            endA = Green(a) - middle;
            doneA = abs(endA) >= enough;
        }
        if (!doneB) {
            b += along * kStride[k];
            endB = Green(b) - middle;
            doneB = abs(endB) >= enough;
        }
    }
    float farA = level ? uv.x - a.x : uv.y - a.y, farB = level ? b.x - uv.x : b.y - uv.y;
    bool good = ((farA < farB ? endA : endB) < 0) != darker;
    float move = good ? 0.5 - min(farA, farB) / (farA + farB) : 0;

    float around = saturate(abs((2 * (n + s + w + e) + nw + ne + sw + se) / 12 - m) / range);
    around = around * around * (3 - 2 * around);
    move = max(move, around * around * 0.75) * side;
    return float4(At(uv + (level ? float2(0, move) : float2(move, 0))), 1);
}
)";

} // namespace

std::vector<ShaderText> WorldLastSteps::shader_texts() {
    std::vector<ShaderText> out{{kSteps, "VSScreen", "vs_5_0"}};
    for (const char* entry : {"PSQuarter", "PSMean", "PSEye", "PSMask", "PSRays", "PSEdges"}) out.push_back({kSteps, entry, "ps_5_0"});
    return out;
}

bool WorldLastSteps::ready(ID3D11Device* dev) {
    if (made_ == dev) return !failed_;
    reset();
    made_ = dev;
    failed_ = !pass_.create(dev, kSteps, sizeof(StepCB)) || !pass_.pixel(dev, kSteps, "PSQuarter", psQuarter_) ||
              !pass_.pixel(dev, kSteps, "PSMean", psMean_) || !pass_.pixel(dev, kSteps, "PSEye", psEye_) ||
              !pass_.pixel(dev, kSteps, "PSMask", psMask_) || !pass_.pixel(dev, kSteps, "PSRays", psRays_) ||
              !pass_.pixel(dev, kSteps, "PSEdges", psEdges_) || !light_.fit(dev, 1, 1, DXGI_FORMAT_R32_FLOAT);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R32_FLOAT;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (auto& r : read_) failed_ = failed_ || FAILED(dev->CreateTexture2D(&td, nullptr, &r));
    return !failed_;
}

ID3D11RenderTargetView* WorldLastSteps::marks(ID3D11Device* dev, ID3D11DeviceContext* ctx, int w, int h) {
    if (!ready(dev) || !marks_.fit(dev, w, h, DXGI_FORMAT_R8_UNORM)) return nullptr;
    const float none[4] = {};
    ctx->ClearRenderTargetView(marks_.rtv.Get(), none);
    return marks_.rtv.Get();
}

/// The picture behind the target, and copies of its kind.
bool WorldLastSteps::take(const Frame& f, ID3D11Texture2D** picture) {
    ComPtr<ID3D11Resource> res;
    ComPtr<ID3D11Texture2D> tex;
    if (!f.target || !ready(f.dev)) return false;
    f.target->GetResource(&res);
    if (FAILED(res.As(&tex))) return false;
    D3D11_TEXTURE2D_DESC td{};
    tex->GetDesc(&td);
    if (td.SampleDesc.Count != 1) return false;
    for (ScreenTarget& t : copy_)
        if (!t.fit(f.dev, static_cast<int>(td.Width), static_cast<int>(td.Height), td.Format)) return false;
    *picture = tex.Detach();
    return true;
}

void WorldLastSteps::fetch(ID3D11DeviceContext* ctx, bool wait) {
    for (size_t k = 0; k < kReads; ++k) {   // the oldest first
        const size_t i = (next_ + k) % kReads;
        if (!waiting_[i]) continue;
        D3D11_MAPPED_SUBRESOURCE ms;
        const HRESULT hr = ctx->Map(read_[i].Get(), 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &ms);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
        waiting_[i] = false;
        if (FAILED(hr)) continue;
        const float v = *static_cast<const float*>(ms.pData);
        ctx->Unmap(read_[i].Get(), 0);
        if (std::isfinite(v)) seen_ = std::clamp(v, 0.0f, 1.0f);
    }
}

/// Measures the picture in copy_[0] and says what brightness the eye is used to now.
float WorldLastSteps::look(const Frame& f, int& draws) {
    const int w = copy_[0].w, h = copy_[0].h;
    if (!small_[0].fit(f.dev, w / 4, h / 4, DXGI_FORMAT_R8G8B8A8_UNORM) || !small_[1].fit(f.dev, w / 16, h / 16, DXGI_FORMAT_R8G8B8A8_UNORM)) return -1;
    const StepCB none{};
    pass_.draw(f.ctx, psQuarter_.Get(), small_[0], {copy_[0].srv.Get()}, &none);
    pass_.draw(f.ctx, psQuarter_.Get(), small_[1], {small_[0].srv.Get()}, &none);
    pass_.draw(f.ctx, psMean_.Get(), light_, {small_[1].srv.Get()}, &none);
    draws += 3;
    const bool now = f.settled || memory_ < 0 || f.now - at_ > 10;
    if (now) waiting_ = {};
    if (!waiting_[next_]) {   // else the card is far behind: this one is not measured
        f.ctx->CopyResource(read_[next_].Get(), light_.tex.Get());
        waiting_[next_] = true;
        next_ = (next_ + 1) % kReads;
    }
    if (f.settled) {
        const float was = seen_;
        fetch(f.ctx, true);
        return std::exchange(seen_, was < 0 ? seen_ : was);
    }
    fetch(f.ctx, now);
    memory_ = eye_after(memory_, seen_, f.eye, f.now - at_);
    at_ = f.now;
    return memory_;
}

bool WorldLastSteps::adapting(ID3D11DeviceContext* ctx) {
    if (!eyeOn_ || memory_ < 0) return false;
    fetch(ctx, false);
    return std::fabs(seen_ - memory_) > 1e-3f;
}

int WorldLastSteps::before_filter(const Frame& f) {
    original_ = nullptr;
    eyeOn_ = false;
    const bool eye = (f.steps & kStepEye) != 0, rays = (f.steps & kStepRays) && f.sun && marks_.srv;
    ComPtr<ID3D11Texture2D> picture;
    if ((!eye && !rays) || !take(f, &picture)) return 0;
    f.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    f.ctx->CopyResource(copy_[0].tex.Get(), picture.Get());
    const int w = copy_[0].w, h = copy_[0].h;
    StepCB c{};
    c.size[0] = static_cast<float>(w);
    c.size[1] = static_cast<float>(h);
    c.size[2] = 1 / c.size[0];
    c.size[3] = 1 / c.size[1];
    int draws = 0;
    ID3D11ShaderResourceView* from = copy_[0].srv.Get();
    if (eye) {
        pass_.begin(f.ctx, false);
        const float used = look(f, draws);
        if (used >= 0) {
            eyeOn_ = !f.settled;
            const EyeShares s = eye_shares(used, f.eye);
            c.share[0] = s.dark;
            c.share[1] = s.plain;
            c.share[2] = s.bright;
            c.share[3] = f.eye.darkCoeff;
            c.curve[0] = std::max(f.eye.darkExp, 1e-5f);
            if (rays) {
                pass_.draw(f.ctx, psEye_.Get(), copy_[1], {from}, &c);
                from = copy_[1].srv.Get();
            } else {
                pass_.begin(f.ctx, true);
                pass_.draw(f.ctx, psEye_.Get(), f.target, w, h, {from}, &c);
            }
            ++draws;
        }
    }
    if (rays && mask_.fit(f.dev, w / 4, h / 4, DXGI_FORMAT_R8_UNORM)) {
        std::copy_n(f.sunAt, 2, c.sun);
        pass_.begin(f.ctx, false);
        pass_.draw(f.ctx, psMask_.Get(), mask_, {marks_.srv.Get()}, &c);
        pass_.begin(f.ctx, true);
        pass_.draw(f.ctx, psRays_.Get(), f.target, w, h, {from, mask_.srv.Get()}, &c);
        draws += 2;
    }
    pass_.end(f.ctx);
    if (draws) original_ = copy_[0].srv.Get();
    return draws;
}

int WorldLastSteps::edges(const Frame& f) {
    ComPtr<ID3D11Texture2D> picture;
    if (!(f.steps & kStepEdges) || !take(f, &picture)) return 0;
    f.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    f.ctx->CopyResource(copy_[1].tex.Get(), picture.Get());
    StepCB c{};
    c.size[0] = static_cast<float>(copy_[1].w);
    c.size[1] = static_cast<float>(copy_[1].h);
    c.size[2] = 1 / c.size[0];
    c.size[3] = 1 / c.size[1];
    pass_.begin(f.ctx, true);
    pass_.draw(f.ctx, psEdges_.Get(), f.target, copy_[1].w, copy_[1].h, {copy_[1].srv.Get()}, &c);
    pass_.end(f.ctx);
    return 1;
}

} // namespace castlemist::render
