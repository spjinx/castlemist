/// @file
/// @brief The shadows of spot lamps (world_lamp_shadows.h).

#include "world_lamp_shadows.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "detail/mesh_bake.h"
#include "world_plants.h"

namespace castlemist::render {

namespace {

/// Mixes @p bytes into one number, eight at a time.
uint64_t mix(uint64_t h, const void* data, size_t bytes) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (; bytes; ) {
        uint64_t v = 0;
        const size_t n = std::min<size_t>(bytes, 8);
        std::memcpy(&v, p, n);
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
        p += n;
        bytes -= n;
    }
    return h;
}
template <class T>
uint64_t mix(uint64_t h, const T& v) { return mix(h, &v, sizeof v); }

} // namespace

float lamp_shadow_near(float farDistance) {
    return std::max(std::min(std::max(10.0f, farDistance / 1024), farDistance - 0.1f), 0.01f);
}

Mat4 lamp_shadow_view(const ShownLight& l) {
    Vec3 right, up;
    light_picture_axes(l, right, up);
    const Vec3 way{l.dir[0], l.dir[1], l.dir[2]}, at{l.pos[0], l.pos[1], l.pos[2]};
    const float wide = 1.0f / light_picture_half(l), n = lamp_shadow_near(l.farDistance), f = l.farDistance;
    const float deep = f / (f - n);
    Mat4 m{};
    const float r[3] = {right.x, right.y, right.z}, u[3] = {up.x, up.y, up.z};
    for (int k = 0; k < 3; ++k) {
        m.m[k * 4] = r[k] * wide;
        m.m[k * 4 + 1] = u[k] * wide;
        m.m[k * 4 + 2] = l.dir[k] * deep;
        m.m[k * 4 + 3] = l.dir[k];
    }
    m.m[12] = -dot(at, right) * wide;
    m.m[13] = -dot(at, up) * wide;
    m.m[14] = -(dot(at, way) + n) * deep;
    m.m[15] = -dot(at, way);
    return m;
}

bool WorldLampShadows::create(ID3D11Device* dev) {
    if (made_ == dev) return ok_;
    reset();
    made_ = dev;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = kLampShadowSize;
    td.MipLevels = 1;
    td.ArraySize = kShadowLamps;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &t))) return false;
    for (UINT k = 0; k < kShadowLamps; ++k) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dd{};
        dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dd.Texture2DArray.FirstArraySlice = k;
        dd.Texture2DArray.ArraySize = 1;
        if (FAILED(dev->CreateDepthStencilView(t.Get(), &dd, &dsv_[k]))) return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    vd.Texture2DArray.MipLevels = 1;
    vd.Texture2DArray.ArraySize = kShadowLamps;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;   // lit beside the picture
    for (float& b : sd.BorderColor) b = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    return ok_ = SUCCEEDED(dev->CreateShaderResourceView(t.Get(), &vd, &srv_)) && SUCCEEDED(dev->CreateSamplerState(&sd, &sampler_));
}

int WorldLampShadows::lamps() const {
    return static_cast<int>(std::count_if(std::begin(now_), std::end(now_), [](const Lamp& l) { return l.on; }));
}

size_t WorldLampShadows::size() const {
    size_t n = 0;
    for (const Lamp& l : now_) n += l.added;
    return n;
}

void WorldLampShadows::begin(ID3D11DeviceContext* ctx, const LampShade (&shades)[kShadowLamps], bool more) {
    unbind(ctx);
    wanted_ = false;
    drawn_ = 0;
    for (int k = 0; k < kShadowLamps; ++k) {
        Lamp& l = now_[k];
        l.list.clear();
        l.added = 0;
        l.on = ok_ && shades[k].shines;
        l.asks = false;
        if (!l.on) continue;
        wanted_ = true;
        l.light = shades[k].light;
        l.view = lamp_shadow_view(l.light);
        frustum_planes(l.view, l.planes);
        l.point = 2 * light_picture_half(l.light) / kLampShadowSize;
        l.seen = mix(1, l.view);
        l.asks = !more || l.has == 0 || l.viewed != l.seen;
        l.viewed = l.seen;
    }
    if (!more || !wanted_) return;
    do turn_ = (turn_ + 1) % kShadowLamps;
    while (!now_[turn_].on);
    now_[turn_].asks = true;
}

void WorldLampShadows::planes(int k, float out[6][4]) const { std::memcpy(out, now_[k].planes, sizeof now_[k].planes); }

bool WorldLampShadows::reaches(int k, const float at[3], float radius) const {
    if (!draws(k)) return false;
    const Lamp& l = now_[k];
    float ahead = 0, away = 0;
    for (int a = 0; a < 3; ++a) {
        const float d = at[a] - l.light.pos[a];
        ahead += d * l.light.dir[a];
        away += d * d;
    }
    const float reach = l.light.farDistance + radius;
    if (away > reach * reach || radius * 2 < ahead * l.point) return false;
    for (const float (&p)[4] : l.planes)
        if (p[0] * at[0] + p[1] * at[1] + p[2] * at[2] + p[3] < -radius) return false;
    return true;
}

void WorldLampShadows::add(int k, const ShadowCaster& c) {
    if (!c.world) return;
    Lamp& l = now_[k];
    l.list.add(c);
    uint64_t h = mix(mix(mix(mix(static_cast<uint64_t>(c.of) << 32 | c.slot, c.game), c.mesh), c.lod), *c.world);
    if (c.pose && !c.pose->empty()) h = mix(h, c.pose->data(), c.pose->size() * sizeof(float));
    l.seen += h;
    ++l.added;
}

void WorldLampShadows::add(int k, const ShadowGround& g) {
    now_[k].list.add(g);
    now_[k].seen += mix(mix(mix(2, g.vb), g.ib), g.count);
    ++now_[k].added;
}

int WorldLampShadows::draw(ID3D11DeviceContext* ctx, ShadowCasterPass& pass, const TextureCache& textures, const PlantCB* wind) {
    if (!wanted_) return 0;
    // A texture that arrives may make holes in what casts.
    const uint64_t there = mix(mix(3, textures.ready()), textures.failed());
    ShadowCasterPass::View views[kShadowLamps];
    size_t n = 0;
    for (int k = 0; k < kShadowLamps; ++k) {
        Lamp& l = now_[k];
        if (!l.asks) continue;
        uint64_t seen = mix(l.seen, there);
        if (wind && ShadowCasterPass::has_plants(l.list)) seen = mix(seen, *wind);
        if (seen == 0) seen = 1;
        if (seen == l.has) continue;
        l.has = seen;
        views[n++] = {&l.list, dsv_[k].Get(), kLampShadowSize, l.view, true};
    }
    const int draws = n ? pass.draw({made_, ctx, &textures, wind}, views, n) : 0;
    drawn_ = static_cast<int>(n);
    for (Lamp& l : now_) l.list.clear();   // what they borrow does not outlive the frame
    ctx->PSSetShaderResources(kLampShadowTexture, 1, srv_.GetAddressOf());
    shown_ = true;
    bind_sampler(ctx);
    return draws;
}

void WorldLampShadows::unbind(ID3D11DeviceContext* ctx) {
    shown_ = false;
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(kLampShadowTexture, 1, &none);
}

} // namespace castlemist::render
