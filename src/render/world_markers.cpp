/// @file
/// @brief Signs over the world view (castlemist/render/world_markers.h).

#include "castlemist/render/world_markers.h"

#include <windows.h>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kStem = 110;                      // map units from the place up to the icon
constexpr float kIconNear = 38, kIconFar = 22;    // pixels
constexpr float kNearNames = 5000;                // map units: names of icons show closer than this
constexpr int kMostNearNames = 12;
constexpr float kWideFrom = 3500, kWideFull = 6000;   // a name alone (an area) comes in with the distance
constexpr float kFlatNone = 0.03f, kFlatFull = 0.10f; // and goes where the ground is seen this flat (the sine), as lines do

struct Box {
    float x0, y0, x1, y1;
    bool hits(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

/// {pixel x, pixel y, depth along the view}; depth 0: behind the camera.
std::array<float, 3> on_screen(const float m[16], const float p[3], int w, int h) {
    float c[4];
    for (int k = 0; k < 4; ++k) c[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
    if (!(c[3] > 1.0f)) return {0, 0, 0};
    return {(c[0] / c[3] * 0.5f + 0.5f) * static_cast<float>(w), (0.5f - c[1] / c[3] * 0.5f) * static_cast<float>(h), c[3]};
}

} // namespace

std::vector<WorldMarkerSpot> lay_out_markers(const WorldMarkerSet& set, const float viewProj[16], const float eye[3], int width, int height,
                                             const WorldMarkerLook& look, const std::function<std::array<float, 2>(const std::wstring&)>& measure) {
    struct Want {
        WorldMarkerSpot spot;
        float order;      // the smaller goes first
        float dist;
        bool must;
    };
    std::vector<Want> want;
    const float W = static_cast<float>(width), H = static_cast<float>(height);
    for (size_t i = 0; i < set.markers.size(); ++i) {
        const WorldMarker& m = set.markers[i];
        const bool must = static_cast<int>(i) == look.hover || static_cast<int>(i) == look.chosen;
        if (!must && (m.quiet || !(look.kinds >> m.kind & 1u))) continue;
        const bool pictured = m.icon >= 0 && static_cast<size_t>(m.icon) < set.icons.size() && !set.icons[static_cast<size_t>(m.icon)].rgba.empty();
        const float top[3] = {m.pos[0], m.pos[1], m.pos[2] - (m.near_too ? 0 : kStem)};
        const auto foot = on_screen(viewProj, m.pos, width, height), head = on_screen(viewProj, top, width, height);
        if (head[2] <= 0) continue;
        if (head[0] < -40 || head[0] > W + 40 || head[1] < -40 || head[1] > H + 40) continue;
        const float dist = std::hypot(m.pos[0] - eye[0], m.pos[1] - eye[1], m.pos[2] - eye[2]);
        Want w{};
        w.must = must;
        w.dist = dist;
        w.order = static_cast<int>(i) == look.chosen ? -2.0f : must ? -1.0f : dist / std::max(m.weight, 0.01f);
        WorldMarkerSpot& s = w.spot;
        s.marker = static_cast<int>(i);
        s.x = head[0], s.y = head[1], s.depth = head[2];
        s.foot_x = foot[2] > 0 ? foot[0] : head[0];
        s.foot_y = foot[2] > 0 ? foot[1] : head[1];
        if (pictured) {
            s.size = std::clamp(kIconNear * std::sqrt(2500.0f / std::max(dist, 1.0f)), kIconFar, kIconNear) * look.scale;
            if (must) s.size *= 1.25f;
        } else if (m.icon < 0) {
            const float steep = (m.pos[2] - eye[2]) / std::max(dist, 1.0f);   // up is -Z
            if (m.near_too) s.y -= 14 * look.scale;
            const float far_too = std::clamp((dist - kWideFrom) / (kWideFull - kWideFrom), 0.0f, 1.0f) *
                                  std::clamp((std::abs(steep) - kFlatNone) / (kFlatFull - kFlatNone), 0.0f, 1.0f);
            s.alpha = must || m.near_too ? 1.0f : far_too;
            if (s.alpha <= 0) continue;
        }
        if (s.size <= 0 && m.label.empty()) continue;
        want.push_back(w);
    }
    std::stable_sort(want.begin(), want.end(), [](const Want& a, const Want& b) { return a.order < b.order; });

    std::vector<Box> icons, names;
    std::vector<Want> kept;
    for (const Want& w : want) {
        const WorldMarkerSpot& s = w.spot;
        if (s.size > 0) {
            const float r = s.size * 0.4f;   // the pictures have empty corners: a little overlap reads well
            const Box b{s.x - r, s.y - r, s.x + r, s.y + r};
            if (!w.must && std::any_of(icons.begin(), icons.end(), [&](const Box& o) { return b.hits(o); })) continue;
            icons.push_back(b);
        }
        kept.push_back(w);
    }
    std::vector<WorldMarkerSpot> out;
    int near_names = 0;
    for (Want& w : kept) {
        WorldMarkerSpot& s = w.spot;
        const std::wstring& text = set.markers[static_cast<size_t>(s.marker)].label;
        const bool alone = s.size <= 0;
        if (!text.empty() && (w.must || alone || (w.dist < kNearNames && near_names < kMostNearNames))) {
            const std::array<float, 2> size = measure(text);
            const auto try_at = [&](float top, bool force) {
                // A place at the edge of the view keeps its whole name in it.
                const bool in = s.x >= 0 && s.x < W && size[0] < W;
                const float left = in ? std::clamp(s.x - size[0] / 2, 0.0f, W - size[0]) : s.x - size[0] / 2;
                const Box b{left, top, left + size[0], top + size[1]};
                const auto taken = [&](const Box& o) { return b.hits(o); };
                if (!force && (std::any_of(names.begin(), names.end(), taken) || std::any_of(icons.begin(), icons.end(), taken))) return false;
                names.push_back(b);
                s.label = true;
                s.lx = b.x0, s.ly = b.y0, s.lw = size[0], s.lh = size[1];
                return true;
            };
            if (alone) {
                const float mid = s.y - size[1] / 2;
                for (const float by : {0.0f, 1.1f, -1.1f, 2.2f, -2.2f})
                    if (try_at(mid + by * size[1], false)) break;
                if (!s.label && w.must) try_at(mid, true);
            } else if (try_at(s.y + s.size / 2, w.must) && !w.must) {
                ++near_names;
            }
        }
        if (s.size > 0 || s.label) out.push_back(s);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

int marker_at(const std::vector<WorldMarkerSpot>& spots, float x, float y) {
    const auto on = [&](float x0, float y0, float x1, float y1) { return x >= x0 && x < x1 && y >= y0 && y < y1; };
    for (auto it = spots.rbegin(); it != spots.rend(); ++it) {   // an icon before any name
        const float r = it->size / 2 + 2;
        if (it->size > 0 && on(it->x - r, it->y - r, it->x + r, it->y + r)) return it->marker;
    }
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (it->label && on(it->lx, it->ly, it->lx + it->lw, it->ly + it->lh)) return it->marker;
    return -1;
}

int line_at(const WorldMarkerSet& set, const float m[16], const float eye[3], int width, int height, const WorldMarkerLook& look, float x, float y) {
    constexpr float kReach = 7, kDotLead = 4, kNearest = 1;   // pixels, pixels, depth
    using Clip = std::array<float, 3>;                        // x and y before the division, depth
    const auto clip = [&](const std::array<float, 3>& p) {
        return Clip{p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12], p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
                    p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15]};
    };
    int best = -1;
    float score = kReach * look.scale;
    for (const WorldMarkerLine& l : set.lines) {
        if (!l.quiet || l.marker < 0 || !(look.kinds >> l.kind & 1u)) continue;
        for (size_t k = 0; k + 1 < l.points.size(); k += l.apart ? 2 : 1) {
            Clip a = clip(l.points[k]), b = clip(l.points[k + 1]);
            if (a[2] < kNearest && b[2] < kNearest) continue;
            const auto cut = [&](const Clip& from, const Clip& to) {
                const float t = (kNearest - from[2]) / (to[2] - from[2]);
                return Clip{from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, kNearest};
            };
            if (a[2] < kNearest) a = cut(a, b);
            else if (b[2] < kNearest) b = cut(b, a);
            const float W = static_cast<float>(width), H = static_cast<float>(height);
            const float ax = (a[0] / a[2] * 0.5f + 0.5f) * W, ay = (0.5f - a[1] / a[2] * 0.5f) * H;
            const float dx = (b[0] / b[2] * 0.5f + 0.5f) * W - ax, dy = (0.5f - b[1] / b[2] * 0.5f) * H - ay, len = dx * dx + dy * dy;
            const float t = len > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len, 0.0f, 1.0f) : 0.0f;
            const float off = std::hypot(ax + dx * t - x, ay + dy * t - y);
            if (off >= kReach * look.scale) continue;
            // What is drawn too faintly to see, far off near the horizon, is not there to point at.
            const auto& p = l.points[t < 0.5f ? k : k + 1];
            const float dist = std::max(std::hypot(p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]), 1.0f);
            if (std::abs(p[2] - eye[2]) / dist < (kFlatNone + kFlatFull) / 2) continue;
            const float s = off - (len > 0 ? 0 : kDotLead * look.scale) + dist * 1e-5f;
            if (s < score) score = s, best = l.marker;
        }
    }
    return best;
}

namespace {

struct ViewCB {
    float viewProj[16];
    float screen[4];   // width, height, near, far
    float color[4];
    float line[4];     // width in pixels, how flat a view hides it, how flat one starts to
    float eye[4];
};

constexpr const char* kShader = R"(
cbuffer View : register(b0) {
    row_major float4x4 uVP;
    float4 uScreen, uColor, uLine, uEye;
};
Texture2D tPicture : register(t0);
Texture2D<float> tDepth : register(t1);
SamplerState sPicture : register(s0);

struct SignIn { float2 at : POSITION; float2 uv : TEXCOORD0; float3 place : TEXCOORD1; float4 color : COLOR; };
struct SignOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float4 color : COLOR; };

// How much of the place is in view: four looks into the scene's depth around it.
float seen(float3 place) {
    float sum = 0;
    for (int k = 0; k < 4; ++k) {
        int2 p = clamp(int2(place.xy + float2((k & 1) ? 4 : -4, (k & 2) ? 4 : -4)), int2(0, 0), int2(uScreen.xy) - 1);
        float d = tDepth.Load(int3(p, 0));
        float scene = d >= 1 ? 1e9 : uScreen.z * uScreen.w / (uScreen.w - d * (uScreen.w - uScreen.z));
        sum += scene > place.z * 0.995 - 20 ? 0.25 : 0;
    }
    return sum;
}
SignOut SignVS(SignIn i) {
    SignOut o;
    o.pos = float4(i.at.x / uScreen.x * 2 - 1, 1 - i.at.y / uScreen.y * 2, 0, 1);
    o.uv = i.uv;
    float a = i.color.a * (i.place.z > 0 ? lerp(0.45, 1, seen(i.place)) : 1);
    o.color = float4(i.color.rgb * a, a);
    return o;
}
float4 SignPS(SignOut i) : SV_Target { return tPicture.Sample(sPicture, i.uv) * i.color; }

struct LineIn { float3 a : POSITION; float3 b : TEXCOORD0; float2 corner : TEXCOORD1; };
struct LineOut { float4 pos : SV_POSITION; float fade : TEXCOORD0; };
// Seen flat from near the ground, the lines of a whole map would run together at the horizon.
float steep(float3 p) {
    float3 d = p - uEye.xyz;
    return saturate((abs(d.z) / max(length(d), 1) - uLine.y) / (uLine.z - uLine.y));
}
LineOut LineVS(LineIn i) {
    LineOut o;
    o.fade = steep(i.corner.x < 0.5 ? i.a : i.b);
    float4 a = mul(float4(i.a, 1), uVP), b = mul(float4(i.b, 1), uVP);
    float n = uScreen.z;
    if (a.w < n && b.w < n) { o.pos = float4(0, 0, -1, 1); return o; }
    if (a.w < n) a = lerp(a, b, (n - a.w) / (b.w - a.w));
    else if (b.w < n) b = lerp(b, a, (n - b.w) / (a.w - b.w));
    float2 d = (b.xy / b.w - a.xy / a.w) * uScreen.xy;
    float l = length(d);
    d = l > 1e-4 ? d / l : float2(1, 0);
    float4 p = i.corner.x < 0.5 ? a : b;
    float2 off = float2(-d.y, d.x) * i.corner.y + d * (i.corner.x < 0.5 ? -0.5 : 0.5) * (l > 1e-4 ? 1 : 2);   // the ends meet; a dot is square
    p.xy += off * uLine.x / uScreen.xy * p.w;
    o.pos = p;
    return o;
}
float4 LinePS(LineOut i) : SV_Target { return float4(uColor.rgb, 1) * (uColor.a * i.fade); }
)";

struct SignVertex { float x, y, u, v, px, py, pz, color[4]; };
struct LineVertex { float a[3], b[3], corner[2]; };

struct Picture {
    ComPtr<ID3D11ShaderResourceView> srv;
    float w = 0, h = 0;
};

/// White letters with a soft dark edge, premultiplied.
bool draw_text(const std::wstring& text, int px, std::vector<uint8_t>& out, int& w, int& h) {
    const HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    const HFONT font = CreateFontW(-px, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    const HGDIOBJ old_font = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    constexpr int kEdge = 2;
    w = std::clamp<int>(size.cx, 1, 2000) + 2 * kEdge;
    h = std::clamp<int>(size.cy, 1, 200) + 2 * kEdge;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    const HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        const HGDIOBJ old_bmp = SelectObject(dc, bmp);
        std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        TextOutW(dc, kEdge, kEdge, text.c_str(), static_cast<int>(text.size()));
        GdiFlush();
        const auto* ink_of = static_cast<const uint8_t*>(bits);
        const auto ink = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h ? 0 : static_cast<int>(ink_of[(y * w + x) * 4 + 1]); };
        out.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int edge = 0;
                for (int dy = -kEdge; dy <= kEdge; ++dy)
                    for (int dx = -kEdge; dx <= kEdge; ++dx) {
                        const int d2 = dx * dx + dy * dy;
                        if (d2 <= 5) edge = std::max(edge, ink(x + dx, y + dy) * (d2 <= 2 ? 90 : 55) / 100);
                    }
                const int t = ink(x, y), a = t + (255 - t) * edge / 255;
                uint8_t* o = out.data() + static_cast<size_t>(y * w + x) * 4;
                o[0] = o[1] = o[2] = static_cast<uint8_t>(t);
                o[3] = static_cast<uint8_t>(a);
            }
        SelectObject(dc, old_bmp);
    }
    if (bmp) DeleteObject(bmp);
    SelectObject(dc, old_font);
    DeleteObject(font);
    DeleteDC(dc);
    return !out.empty();
}

} // namespace

struct WorldMarkers::Impl {
    std::shared_ptr<const WorldMarkerSet> set;
    WorldMarkerLook look;
    std::wstring banner;
    int area = -1;   ///< the banner's marker
    bool on = false;
    std::vector<WorldMarkerSpot> spots;
    float viewProj[16] = {}, eye[3] = {};   ///< of the last frame, for the pointer
    int width = 1, height = 1;

    bool made = false, ok = false, uploaded = false;
    ComPtr<ID3D11VertexShader> vsSign, vsLine;
    ComPtr<ID3D11PixelShader> psSign, psLine;
    ComPtr<ID3D11InputLayout> ilSign, ilLine;
    ComPtr<ID3D11Buffer> cb, vbSign, vbLine;
    size_t signRoom = 0;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> dsNone, dsFront, dsBehind;
    ComPtr<ID3D11RasterizerState> rs;
    ComPtr<ID3D11SamplerState> sampler;
    std::vector<Picture> icons;
    std::shared_ptr<const WorldMarkerSet> pictured;   ///< whose pictures `icons` are: a set that only moved has the same
    Picture white;
    std::vector<std::pair<UINT, UINT>> lineAt;               ///< first vertex, count
    std::map<std::pair<int, std::wstring>, Picture> words;   ///< by pixel height and text

    struct Batch {
        ID3D11ShaderResourceView* srv;
        UINT first, count;
    };
    std::vector<SignVertex> verts;
    std::vector<Batch> batches;

    int name_height() const { return std::max(8, static_cast<int>(std::lround(15 * look.scale))); }

    bool create(ID3D11Device* dev) {
        if (made) return ok;
        made = true;
        const auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& code) {
            ComPtr<ID3DBlob> err;
            return SUCCEEDED(D3DCompile(kShader, std::strlen(kShader), "world_markers", nullptr, nullptr, entry, target, 0, 0, &code, &err));
        };
        ComPtr<ID3DBlob> sv, sp, lv, lp;
        if (!compile("SignVS", "vs_5_0", sv) || !compile("SignPS", "ps_5_0", sp) || !compile("LineVS", "vs_5_0", lv) || !compile("LinePS", "ps_5_0", lp))
            return false;
        const D3D11_INPUT_ELEMENT_DESC sign[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        const D3D11_INPUT_ELEMENT_DESC line[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (FAILED(dev->CreateVertexShader(sv->GetBufferPointer(), sv->GetBufferSize(), nullptr, &vsSign)) ||
            FAILED(dev->CreatePixelShader(sp->GetBufferPointer(), sp->GetBufferSize(), nullptr, &psSign)) ||
            FAILED(dev->CreateVertexShader(lv->GetBufferPointer(), lv->GetBufferSize(), nullptr, &vsLine)) ||
            FAILED(dev->CreatePixelShader(lp->GetBufferPointer(), lp->GetBufferSize(), nullptr, &psLine)) ||
            FAILED(dev->CreateInputLayout(sign, 4, sv->GetBufferPointer(), sv->GetBufferSize(), &ilSign)) ||
            FAILED(dev->CreateInputLayout(line, 3, lv->GetBufferPointer(), lv->GetBufferSize(), &ilLine)))
            return false;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.ByteWidth = sizeof(ViewCB);
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &cb))) return false;
        D3D11_BLEND_DESC bl{};
        auto& t = bl.RenderTarget[0];
        t.BlendEnable = TRUE;
        t.SrcBlend = D3D11_BLEND_ONE;
        t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        t.SrcBlendAlpha = D3D11_BLEND_ZERO;
        t.DestBlendAlpha = D3D11_BLEND_ONE;
        t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bl, &blend))) return false;
        D3D11_DEPTH_STENCIL_DESC dd{};
        if (FAILED(dev->CreateDepthStencilState(&dd, &dsNone))) return false;
        dd.DepthEnable = TRUE;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dsFront))) return false;
        dd.DepthFunc = D3D11_COMPARISON_GREATER;
        if (FAILED(dev->CreateDepthStencilState(&dd, &dsBehind))) return false;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;   // a line past the far plane still shows against the sky
        if (FAILED(dev->CreateRasterizerState(&rd, &rs))) return false;
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, &sampler))) return false;
        const uint8_t dot[4] = {255, 255, 255, 255};
        white = picture(dev, nullptr, dot, 1, 1);
        return ok = white.srv != nullptr;
    }

    /// A texture of premultiplied @p rgba; with @p ctx also its smaller copies.
    static Picture picture(ID3D11Device* dev, ID3D11DeviceContext* ctx, const uint8_t* rgba, int w, int h) {
        Picture p;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w);
        td.Height = static_cast<UINT>(h);
        td.MipLevels = ctx ? 0 : 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (ctx ? D3D11_BIND_RENDER_TARGET : 0);
        td.MiscFlags = ctx ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
        const D3D11_SUBRESOURCE_DATA sd{rgba, static_cast<UINT>(w) * 4, 0};
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(dev->CreateTexture2D(&td, ctx ? nullptr : &sd, &t)) || FAILED(dev->CreateShaderResourceView(t.Get(), nullptr, &p.srv))) return {};
        if (ctx) {
            ctx->UpdateSubresource(t.Get(), 0, nullptr, rgba, static_cast<UINT>(w) * 4, 0);
            ctx->GenerateMips(p.srv.Get());
        }
        p.w = static_cast<float>(w);
        p.h = static_cast<float>(h);
        return p;
    }

    void upload(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
        if (uploaded) return;
        uploaded = true;
        lineAt.clear();
        vbLine.Reset();
        const bool same = pictured && icons.size() == set->icons.size() &&
                          std::equal(set->icons.begin(), set->icons.end(), pictured->icons.begin(), [](const WorldMarkerIcon& a, const WorldMarkerIcon& b) {
                              return a.width == b.width && a.height == b.height && a.rgba == b.rgba;
                          });
        if (!same) icons.clear();
        pictured = set;
        for (const WorldMarkerIcon& i : set->icons) {
            if (same) break;
            std::vector<uint8_t> px = i.rgba;
            const bool good = i.width > 0 && i.height > 0 && px.size() == static_cast<size_t>(i.width) * static_cast<size_t>(i.height) * 4;
            for (size_t k = 0; good && k < px.size(); k += 4)
                for (size_t c = 0; c < 3; ++c) px[k + c] = static_cast<uint8_t>(px[k + c] * px[k + 3] / 255);
            icons.push_back(good ? picture(dev, ctx, px.data(), i.width, i.height) : Picture{});
        }
        std::vector<LineVertex> v;
        for (const WorldMarkerLine& l : set->lines) {
            const UINT first = static_cast<UINT>(v.size());
            for (size_t k = 0; k + 1 < l.points.size(); k += l.apart ? 2 : 1) {
                constexpr float kCorner[6][2] = {{0, -1}, {0, 1}, {1, -1}, {1, -1}, {0, 1}, {1, 1}};
                for (const auto& c : kCorner) {
                    LineVertex x{};
                    std::copy_n(l.points[k].data(), 3, x.a);
                    std::copy_n(l.points[k + 1].data(), 3, x.b);
                    std::copy_n(c, 2, x.corner);
                    v.push_back(x);
                }
            }
            lineAt.emplace_back(first, static_cast<UINT>(v.size()) - first);
        }
        if (v.empty()) return;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.ByteWidth = static_cast<UINT>(v.size() * sizeof(LineVertex));
        const D3D11_SUBRESOURCE_DATA sd{v.data(), 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, &sd, &vbLine))) vbLine.Reset();
    }

    const Picture& word(ID3D11Device* dev, const std::wstring& text, int px) {
        const auto [it, fresh] = words.try_emplace({px, text});
        if (fresh) {
            std::vector<uint8_t> rgba;
            int w = 0, h = 0;
            if (draw_text(text, px, rgba, w, h)) it->second = picture(dev, nullptr, rgba.data(), w, h);
        }
        return it->second;
    }

    bool constants(const Frame& f, const float color[4], float width, bool lit = false) {
        ViewCB c{};
        std::memcpy(c.viewProj, f.viewProj, sizeof c.viewProj);
        const float screen[4] = {static_cast<float>(f.width), static_cast<float>(f.height), f.nearDist, f.farDist};
        std::copy_n(screen, 4, c.screen);
        std::copy_n(color, 4, c.color);
        const float line[4] = {width, lit ? 0.0f : kFlatNone, lit ? kFlatNone : kFlatFull, 0};
        std::copy_n(line, 4, c.line);
        std::copy_n(f.eye, 3, c.eye);
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(f.ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        std::memcpy(ms.pData, &c, sizeof c);
        f.ctx->Unmap(cb.Get(), 0);
        return true;
    }

    int draw_lines(const Frame& f) {
        if (!vbLine) return 0;
        ID3D11DeviceContext* ctx = f.ctx;
        ctx->OMSetRenderTargets(1, &f.target, f.depth);
        ctx->IASetInputLayout(ilLine.Get());
        const UINT stride = sizeof(LineVertex), zero = 0;
        ctx->IASetVertexBuffers(0, 1, vbLine.GetAddressOf(), &stride, &zero);
        ctx->VSSetShader(vsLine.Get(), nullptr, 0);
        ctx->PSSetShader(psLine.Get(), nullptr, 0);
        int draws = 0;
        for (const bool bright : {false, true})   // the bright ones over the others
            for (size_t k = 0; k < set->lines.size() && k < lineAt.size(); ++k) {
                const WorldMarkerLine& l = set->lines[k];
                const bool shown = look.kinds >> l.kind & 1u, picked = l.marker >= 0 && (l.marker == look.hover || l.marker == look.chosen);
                const bool lit = picked || (shown && l.marker >= 0 && l.marker == area);
                if (lit != bright || (!lit && (!shown || l.quiet)) || lineAt[k].second == 0) continue;
                for (const bool behind : {true, false}) {
                    const float color[4] = {l.color[0], l.color[1], l.color[2], (behind ? 0.25f : 1.0f) * (lit ? 0.95f : l.strength)};
                    if (!constants(f, color, (lit ? 3.0f : 2.0f) * l.width * look.scale, lit)) return draws;
                    ctx->OMSetDepthStencilState(behind ? dsBehind.Get() : dsFront.Get(), 0);
                    ctx->Draw(lineAt[k].second, lineAt[k].first);
                    ++draws;
                }
            }
        return draws;
    }

    /// @p place: {pixel, depth} of what may be behind something; depth 0: never faint.
    void quad(ID3D11ShaderResourceView* srv, float x0, float y0, float x1, float y1, const std::array<float, 3>& place, const std::array<float, 4>& color) {
        if (!srv) return;
        if (batches.empty() || batches.back().srv != srv) batches.push_back({srv, static_cast<UINT>(verts.size()), 0});
        constexpr int kCorner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
        for (const auto& c : kCorner)
            verts.push_back({c[0] ? x1 : x0, c[1] ? y1 : y0, static_cast<float>(c[0]), static_cast<float>(c[1]), place[0], place[1], place[2],
                             {color[0], color[1], color[2], color[3]}});
        batches.back().count += 6;
    }

    void gather(const Frame& f) {
        verts.clear();
        batches.clear();
        const std::array<float, 3> over{0, 0, 0};   // a name is there to be read: never faint
        for (const WorldMarkerSpot& s : spots) {
            const std::array<float, 3> place{s.x, s.y, s.depth};
            const bool lit = s.marker == look.hover || s.marker == look.chosen;
            const std::array<float, 4> plain{1, 1, 1, s.alpha}, gold{1.0f, 0.86f, 0.45f, s.alpha}, stem{1, 1, 1, 0.55f};
            if (s.size > 0) {
                const float top = s.y + s.size * 0.42f, half = 0.75f * look.scale;
                if (s.foot_y > top + 3) quad(white.srv.Get(), s.foot_x - half, top, s.foot_x + half, s.foot_y, place, stem);
                const auto icon = static_cast<size_t>(set->markers[static_cast<size_t>(s.marker)].icon);
                if (icon < icons.size()) quad(icons[icon].srv.Get(), s.x - s.size / 2, s.y - s.size / 2, s.x + s.size / 2, s.y + s.size / 2, place, plain);
            }
            if (s.label) {
                const Picture& w = word(f.dev, set->markers[static_cast<size_t>(s.marker)].label, name_height());
                const float x = std::round(s.lx), y = std::round(s.ly);
                quad(w.srv.Get(), x, y, x + w.w, y + w.h, over, lit ? gold : plain);
            }
        }
        if (banner.empty()) return;
        const Picture& w = word(f.dev, banner, std::max(10, static_cast<int>(std::lround(22 * look.scale))));
        const float x = std::round((static_cast<float>(f.width) - w.w) / 2), y = std::round(12 * look.scale);
        quad(w.srv.Get(), x, y, x + w.w, y + w.h, over, {1, 1, 1, 1});
    }

    int draw_signs(const Frame& f) {
        ID3D11DeviceContext* ctx = f.ctx;
        gather(f);
        if (verts.empty()) return 0;
        if (signRoom < verts.size()) {
            signRoom = verts.size() * 2;
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.ByteWidth = static_cast<UINT>(signRoom * sizeof(SignVertex));
            if (FAILED(f.dev->CreateBuffer(&bd, nullptr, vbSign.ReleaseAndGetAddressOf()))) {
                signRoom = 0;
                return 0;
            }
        }
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ctx->Map(vbSign.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return 0;
        std::memcpy(ms.pData, verts.data(), verts.size() * sizeof(SignVertex));
        ctx->Unmap(vbSign.Get(), 0);
        const float none[4] = {};
        if (!constants(f, none, 0)) return 0;
        ctx->OMSetRenderTargets(1, &f.target, nullptr);   // the shader reads the depth
        ctx->OMSetDepthStencilState(dsNone.Get(), 0);
        ctx->IASetInputLayout(ilSign.Get());
        const UINT stride = sizeof(SignVertex), zero = 0;
        ctx->IASetVertexBuffers(0, 1, vbSign.GetAddressOf(), &stride, &zero);
        ctx->VSSetShader(vsSign.Get(), nullptr, 0);
        ctx->VSSetShaderResources(1, 1, &f.depthView);
        ctx->PSSetShader(psSign.Get(), nullptr, 0);
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        for (const Batch& b : batches) {
            ctx->PSSetShaderResources(0, 1, &b.srv);
            ctx->Draw(b.count, b.first);
        }
        ID3D11ShaderResourceView* no = nullptr;
        ctx->VSSetShaderResources(1, 1, &no);
        ctx->PSSetShaderResources(0, 1, &no);
        return static_cast<int>(batches.size());
    }
};

WorldMarkers::WorldMarkers() : i_(std::make_unique<Impl>()) {}
WorldMarkers::~WorldMarkers() = default;

void WorldMarkers::set(std::shared_ptr<const WorldMarkerSet> set) {
    i_->set = std::move(set);
    i_->uploaded = false;
    i_->spots.clear();
    i_->area = -1;
}
void WorldMarkers::set_look(const WorldMarkerLook& look) { i_->look = look; }
void WorldMarkers::set_banner(const std::wstring& text, int marker) {
    i_->banner = text;
    i_->area = marker;
}
void WorldMarkers::show(bool on) {
    i_->on = on;
    if (!on) i_->spots.clear();
}
bool WorldMarkers::shown() const { return i_->on; }
int WorldMarkers::pick(int x, int y) const {
    if (!i_->on || !i_->set) return -1;
    const float px = static_cast<float>(x), py = static_cast<float>(y);
    const int sign = marker_at(i_->spots, px, py);
    return sign >= 0 ? sign : line_at(*i_->set, i_->viewProj, i_->eye, i_->width, i_->height, i_->look, px, py);
}
const std::vector<WorldMarkerSpot>& WorldMarkers::spots() const { return i_->spots; }

int WorldMarkers::draw(const Frame& f) {
    if (!i_->on || !i_->set || !f.depthView || !i_->create(f.dev)) return 0;
    i_->upload(f.dev, f.ctx);
    if (i_->words.size() > 600) i_->words.clear();
    std::copy_n(f.viewProj, 16, i_->viewProj);
    std::copy_n(f.eye, 3, i_->eye);
    i_->width = f.width;
    i_->height = f.height;
    i_->spots = lay_out_markers(*i_->set, f.viewProj, f.eye, f.width, f.height, i_->look, [&](const std::wstring& t) {
        const Picture& p = i_->word(f.dev, t, i_->name_height());
        return std::array<float, 2>{p.w, p.h};
    });
    f.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    f.ctx->RSSetState(i_->rs.Get());
    f.ctx->OMSetBlendState(i_->blend.Get(), nullptr, 0xffffffff);
    f.ctx->VSSetConstantBuffers(0, 1, i_->cb.GetAddressOf());
    f.ctx->PSSetConstantBuffers(0, 1, i_->cb.GetAddressOf());
    const int draws = i_->draw_lines(f) + i_->draw_signs(f);
    f.ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    f.ctx->OMSetRenderTargets(1, &f.target, f.depth);
    return draws;
}

} // namespace castlemist::render
