/// @file
/// @brief The sun's live shadows (world_live_shadows.h).

#include "world_live_shadows.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "detail/mesh_bake.h"
#include "world_camera.h"

namespace castlemist::render {

namespace {

struct LiveCB {
    float sun[4], ball[2][4], u[2][4], v[2][4], w[2][4], eye[4], more[4];
};
static_assert(sizeof(LiveCB) == 11 * 16);
static_assert(kLiveCascades == 2, "the shader has room for two");

Vec3 toward(const float sun[3]) { return norm({sun[0], sun[1], sun[2]}); }

/// How far @p p is from the line through @p c's middle toward the sun @p s; @p v: from the middle to it.
float beside(const LiveCascade& c, const Vec3& s, const float p[3], Vec3& v) {
    v = {p[0] - c.at[0], p[1] - c.at[1], p[2] - c.at[2]};
    const float along = dot(v, s);
    const Vec3 off{v.x - s.x * along, v.y - s.y * along, v.z - s.z * along};
    return std::sqrt(dot(off, off));
}

} // namespace

float live_split(float nearDist, float farDist, int i, int n) {
    const float t = static_cast<float>(i) / static_cast<float>(n);
    return 0.5f * (nearDist + (farDist - nearDist) * t) + 0.5f * nearDist * std::pow(farDist / nearDist, t);
}

float live_ball(float a, float b, float diagonal, float& radius) {
    const float mid = std::min(0.5f * (a + b) * (1 + diagonal * diagonal), b);
    radius = std::hypot(b - mid, b * diagonal);
    return mid;
}

void live_cascades(const WorldCamera& cam, float aspect, const float sun[3], LiveCascade (&out)[kLiveCascades]) {
    const Vec3 s = toward(sun);
    // The picture's own right and up; the light goes along -s.
    const Vec3 hint = std::abs(s.y) >= 0.95f ? Vec3{0, 0, -1} : Vec3{0, 1, 0};
    const Vec3 right = norm(cross(hint, {-s.x, -s.y, -s.z})), up = cross({-s.x, -s.y, -s.z}, right);
    Vec3 fwd, r, u;
    world_camera_basis(cam, fwd, r, u);
    const float ty = std::tan(0.5f * cam.fovY), diagonal = std::hypot(ty, ty * aspect);
    const float nearDist = world_camera_near(cam.farDist), reach = std::max(std::min(cam.farDist, kLiveReach), nearDist * 2);
    float from = nearDist;
    for (int i = 0; i < kLiveCascades; ++i) {
        LiveCascade& c = out[i];
        c.far_to = live_split(nearDist, reach, i + 1, kLiveCascades);
        const float mid = live_ball(from, c.far_to, diagonal, c.radius);
        c.radius *= 1 + 3.0f / kLiveSize;   // its middle moves by up to a point: the first places of the view stay in it
        from = c.far_to;
        c.slack = kLiveSlack * c.far_to / out[0].far_to;
        const double point = 2.0 * c.radius / kLiveSize;
        const Vec3 at{cam.pos[0] + fwd.x * mid, cam.pos[1] + fwd.y * mid, cam.pos[2] + fwd.z * mid};
        const auto along = [&](const Vec3& a) { return static_cast<double>(at.x) * a.x + static_cast<double>(at.y) * a.y + static_cast<double>(at.z) * a.z; };
        const double x = std::floor(along(right) / point) * point, y = std::floor(along(up) / point) * point, z = along(s);
        const float dx = static_cast<float>(x - along(right)), dy = static_cast<float>(y - along(up));
        c.at[0] = at.x + right.x * dx + up.x * dy;
        c.at[1] = at.y + right.y * dx + up.y * dy;
        c.at[2] = at.z + right.z * dx + up.z * dy;
        const float side = 0.5f / c.radius, deep = -1 / kLiveDepth;
        const float a[3][3] = {{right.x, right.y, right.z}, {up.x, up.y, up.z}, {s.x, s.y, s.z}};
        for (int k = 0; k < 3; ++k) {
            c.u[k] = a[0][k] * side;
            c.v[k] = -a[1][k] * side;
            c.w[k] = a[2][k] * deep;
        }
        c.u[3] = static_cast<float>(0.5 - x * side);
        c.v[3] = static_cast<float>(0.5 + y * side);
        c.w[3] = static_cast<float>(0.75 + z / kLiveDepth);
        c.viewProj = Mat4{};
        for (int k = 0; k < 4; ++k) {
            c.viewProj.m[k * 4] = c.u[k] * 2 - (k == 3 ? 1.0f : 0.0f);
            c.viewProj.m[k * 4 + 1] = (k == 3 ? 1.0f : 0.0f) - c.v[k] * 2;
            c.viewProj.m[k * 4 + 2] = c.w[k];
        }
        c.viewProj.m[15] = 1;
    }
}

LiveShare live_share(const LiveCascade (&c)[kLiveCascades], const float sun[3], const float cam[3], const float p[3]) {
    const Vec3 s = toward(sun);
    for (int i = 0; i < kLiveCascades; ++i) {
        Vec3 v;
        const float away = beside(c[i], s, p, v);
        if (away > c[i].radius) continue;
        const Vec3 eye{cam[0] - c[i].at[0], cam[1] - c[i].at[1], cam[2] - c[i].at[2]};
        if (dot(eye, v) >= 0) return {i, 1};
        const float half = c[i].radius * 0.5f, t = std::clamp((away - half) / half, 0.0f, 1.0f);
        return {i, 1 - t * t * (3 - 2 * t)};
    }
    return {};
}

bool WorldLiveShadows::create(ID3D11Device* dev) {
    if (made_ == dev) return ok_;
    reset();
    made_ = dev;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = kLiveSize;
    td.MipLevels = 1;
    td.ArraySize = kLiveCascades;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> t;
    if (!pass_.create(dev) || FAILED(dev->CreateTexture2D(&td, nullptr, &t))) return false;
    for (UINT k = 0; k < kLiveCascades; ++k) {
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
    vd.Texture2DArray.ArraySize = kLiveCascades;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;   // lit beside the picture
    for (float& b : sd.BorderColor) b = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(LiveCB);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return ok_ = SUCCEEDED(dev->CreateShaderResourceView(t.Get(), &vd, &srv_)) && SUCCEEDED(dev->CreateSamplerState(&sd, &sampler_)) &&
                 SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &cb_));
}

bool WorldLiveShadows::begin(const Frame& f) {
    unbind(f.ctx);
    const float bright = std::hypot(f.sun[0], f.sun[1], f.sun[2]);
    wanted_ = f.on && bright > 1e-4f && std::isfinite(bright) && f.influence > -0.999f && create(f.dev);
    if (!wanted_) {
        have_[0] = have_[1] = false;
        return true;
    }
    LiveCascade next[kLiveCascades];
    live_cascades(*f.cam, static_cast<float>(f.w) / static_cast<float>(std::max(1, f.h)), f.sun, next);
    // The far picture may stay one frame behind: it knows for itself what it covers. Not when nothing says that another
    // frame follows, nor after a jump.
    const LiveCascade &was = now_[1], &is = next[1];
    const float moved = std::hypot(is.at[0] - was.at[0], is.at[1] - was.at[1], is.at[2] - was.at[2]);
    const bool runs = f.clock != clock_ || !std::equal(f.cam->pos, f.cam->pos + 3, eye_) || !std::equal(f.cam->fwd, f.cam->fwd + 3, fwd_);
    draws_[0] = true;
    draws_[1] = f.every || rested_ || !have_[1] || !runs || !std::equal(f.sun, f.sun + 3, sun_) || is.radius != was.radius ||
                moved > 0.02f * is.radius;
    rested_ = !draws_[1];
    for (int k = 0; k < kLiveCascades; ++k)
        if (draws_[k]) {
            now_[k] = next[k];
            have_[k] = false;
            lists_[k].clear();
        }
    std::copy_n(f.sun, 3, sun_);
    std::copy_n(f.cam->pos, 3, eye_);
    std::copy_n(f.cam->fwd, 3, fwd_);
    influence_ = std::isfinite(f.influence) ? std::clamp(f.influence, -1.0f, 1.0f) : 0.0f;
    clock_ = f.clock;
    return draws_[1];
}

void WorldLiveShadows::planes(int k, float out[6][4]) const {
    frustum_planes(now_[k].viewProj, out);
    out[4][0] = out[4][1] = out[4][2] = 0;   // toward the sun there is no end
    out[4][3] = 1;
}

bool WorldLiveShadows::reaches(int k, const float at[3], float radius) const {
    if (!draws(k)) return false;
    const LiveCascade& c = now_[k];
    if (radius * 2 < c.point()) return false;
    const float reach = c.radius + radius;
    Vec3 v;
    const Vec3 s = toward(sun_);
    return beside(c, s, at, v) <= reach && dot(v, s) >= -reach;
}

int WorldLiveShadows::draw(ID3D11DeviceContext* ctx, const TextureCache& textures, const PlantCB* wind) {
    if (!wanted_) return 0;
    ShadowCasterPass::View views[kLiveCascades];
    size_t n = 0;
    for (int k = 0; k < kLiveCascades; ++k)
        if (draws_[k]) {
            views[n++] = {&lists_[k], dsv_[k].Get(), kLiveSize, now_[k].viewProj};
            have_[k] = true;
        }
    const int draws = pass_.draw({made_, ctx, &textures, wind}, views, n);
    for (int k = 0; k < kLiveCascades; ++k)
        if (draws_[k]) lists_[k].clear();   // what they borrow does not outlive the frame
    LiveCB c{};
    const Vec3 s = toward(sun_);
    c.sun[0] = s.x, c.sun[1] = s.y, c.sun[2] = s.z, c.sun[3] = 1;
    for (int k = 0; k < kLiveCascades; ++k) {
        std::copy_n(now_[k].at, 3, c.ball[k]);
        c.ball[k][3] = now_[k].radius;
        std::copy_n(now_[k].u, 4, c.u[k]);
        std::copy_n(now_[k].v, 4, c.v[k]);
        std::copy_n(now_[k].w, 4, c.w[k]);
        c.more[2 + k] = now_[k].slack;
    }
    std::copy_n(eye_, 3, c.eye);
    c.more[0] = 1.0f / kLiveSize;
    c.more[1] = influence_;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return draws;
    std::memcpy(ms.pData, &c, sizeof c);
    ctx->Unmap(cb_.Get(), 0);
    ctx->PSSetConstantBuffers(kLiveShadowsSlot, 1, cb_.GetAddressOf());
    ctx->PSSetShaderResources(kLiveShadowsTexture, 1, srv_.GetAddressOf());
    shown_ = true;
    bind_sampler(ctx);
    return draws;
}

void WorldLiveShadows::unbind(ID3D11DeviceContext* ctx) {
    shown_ = false;
    ID3D11Buffer* cb = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ctx->PSSetConstantBuffers(kLiveShadowsSlot, 1, &cb);
    ctx->PSSetShaderResources(kLiveShadowsTexture, 1, &srv);
}

} // namespace castlemist::render
