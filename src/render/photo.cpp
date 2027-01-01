/// @file
/// @brief Photo mode's part of the model renderer (castlemist/render/photo.h).

#include "castlemist/render/photo.h"
#include "castlemist/render/aim_view.h"
#include "castlemist/render/ground_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

#include "castlemist/render/soft_light.h"

#include "detail/shader_compile.h"
#include "detail/state.h"

namespace castlemist::render {

// ---- the backdrop -----------------------------------------------------------------------

namespace {

// Behind kPost's fullscreen triangle. The gradient is dithered by half a step of the 8-bit
// target, so a soft one has no bands.
const char* const kBackdrop = R"(
cbuffer B : register(b0) { float4 gTop; float4 gBottom; };   // gTop.w: 1 = checker
struct VO { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
float4 PSBack(VO i):SV_Target {
    if (gTop.w > 0.5) {
        float2 c = floor(i.pos.xy / 12.0);
        return float4(frac((c.x + c.y) * 0.5) > 0.25 ? 0.30.xxx : 0.38.xxx, 1);
    }
    float t = smoothstep(0.0, 1.0, i.uv.y);
    float n = frac(52.9829189 * frac(dot(i.pos.xy, float2(0.06711056, 0.00583715)))) - 0.5;
    return float4(lerp(gTop.rgb, gBottom.rgb, t) + n / 255.0, 1);
}
)";

bool backdrop_ready() {
    if (g_backPS && g_backCB) return true;
    if (!g_postVS) return false;
    ComPtr<ID3DBlob> ps;
    if (FAILED(compile_shader(kBackdrop, "PSBack", "ps_5_0", &ps)) ||
        FAILED(g_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, g_backPS.ReleaseAndGetAddressOf())))
        return false;
    D3D11_BUFFER_DESC d{};
    d.Usage = D3D11_USAGE_DYNAMIC;
    d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    d.ByteWidth = 32;
    return SUCCEEDED(g_dev->CreateBuffer(&d, nullptr, g_backCB.ReleaseAndGetAddressOf()));
}

} // namespace

void clear_to_backdrop(ID3D11RenderTargetView* target) {
    const Backdrop& b = g_backdrop;
    const float clear[4] = {b.top[0], b.top[1], b.top[2], 1.0f};
    g_ctx->ClearRenderTargetView(target, clear);
    if (b.kind == Backdrop::Kind::Flat || !backdrop_ready()) return;

    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_backCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    const float cb[8] = {b.top[0],    b.top[1],    b.top[2],    b.kind == Backdrop::Kind::Checker ? 1.0f : 0.0f,
                         b.bottom[0], b.bottom[1], b.bottom[2], 0.0f};
    std::memcpy(m.pData, cb, sizeof cb);
    g_ctx->Unmap(g_backCB.Get(), 0);

    g_ctx->OMSetRenderTargets(1, &target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(g_w), static_cast<float>(g_h), 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_rsSolid.Get());
    g_ctx->OMSetDepthStencilState(g_dssNoDepth.Get(), 0);
    const float bf[4] = {0, 0, 0, 0};
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_postVS.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_backPS.Get(), nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, g_backCB.GetAddressOf());
    g_ctx->Draw(3, 0);
}

void set_backdrop(const Backdrop& backdrop) {
    g_backdrop = backdrop;
    for (float* c : {g_backdrop.top, g_backdrop.bottom})
        for (int i = 0; i < 3; ++i) c[i] = std::isfinite(c[i]) ? std::clamp(c[i], 0.0f, 1.0f) : 0.0f;
}
Backdrop backdrop() { return g_backdrop; }

// ---- the camera -------------------------------------------------------------------------

void move_view(float right, float up) {
    if (!std::isfinite(right) || !std::isfinite(up)) return;
    const float frame = 2.0f * std::tan(0.5f * g_fov_y) * g_dist;   // the frame's height there, in radii
    g_focus[0] = std::clamp(g_focus[0] - right * frame, -3.0f, 3.0f);
    g_focus[1] = std::clamp(g_focus[1] - up * frame, -3.0f, 3.0f);
}

void orbit_in_focus(float yaw, float pitch) {
    orbit(yaw, pitch);
    const Mat4 inc = mul(rotY(yaw), rotX(pitch));   // what orbit() added
    const float off = g_shift_y * std::tan(0.5f * g_fov_y) * g_dist;   // from the frame's middle to the point looked at
    const Vec3 p = transformPoint({g_focus[0], g_focus[1] - off, g_focus[2]}, inc);
    g_focus[0] = p.x; g_focus[1] = p.y + off; g_focus[2] = p.z;
}

void reset_focus() { std::fill(std::begin(g_focus), std::end(g_focus), 0.0f); }

bool at_home_view() {
    return g_home_fitted && g_dist == g_home_dist && g_focus[0] == 0 && g_focus[1] == 0 && g_focus[2] == 0 &&
           std::equal(std::begin(g_rot.m), std::end(g_rot.m), std::begin(g_home_rot.m));
}

// ---- the model as another view shows it --------------------------------------------------

ModelLook model_look() {
    ModelLook l;
    l.parts.reserve(g_subs.size());
    for (size_t i = 0; i < g_subs.size(); ++i)
        l.parts.push_back({g_subs[i].lod, g_subs[i].texReduced, g_parts.picked(i), g_parts.shown(i)});
    // What the clip shows comes from the clip: only a pick is the user's.
    for (ModelLook::Part& p : l.parts)
        if (!p.picked) p.shown = true;
    l.lod_level = g_lod_level;
    l.alpha_cutoff = g_alpha_cutoff;
    get_object_transform(l.position, l.rotation, l.scale);
    l.effects = g_show_effects;
    l.at_camera = looks_at_camera();
    l.ground = ground();
    l.shapes = g_shapes.model.held();
    return l;
}

void set_model_look(const ModelLook& l) {
    if (l.parts.size() == g_subs.size()) {
        set_lod_level(l.lod_level);
        g_parts.clear_picks();
        for (size_t i = 0; i < l.parts.size(); ++i) {
            const int sub = static_cast<int>(i);
            set_submesh_lod(sub, l.parts[i].lod);
            if (g_subs[i].texReduced != l.parts[i].reduced) set_submesh_tex_reduced(sub, l.parts[i].reduced);
            if (l.parts[i].picked) g_parts.pick(i, l.parts[i].shown);
        }
        update_parts();
    }
    set_alpha_cutoff(l.alpha_cutoff);
    set_object_transform(l.position, l.rotation, l.scale);
    set_show_effects(l.effects);
    set_look_at_camera(l.at_camera, true);
    set_ground(l.ground);
    g_shapes.model.set_held(l.shapes);
}

StudioLight studio_light() { return {g_preview_rig, g_lightprepass_on, g_rig_turn.turn, g_rig_turn.height, g_sun_scale}; }

void set_studio_light(const StudioLight& l) {
    set_preview_rig(l.rig);
    set_lightprepass(l.prepass);
    set_rig_turn(l.turn, l.height);
    set_sun_scale(l.sun);
}

ModelEdits model_edits() { return {g_model_generation, g_edited_materials, g_edited_clips, g_edited_vertices}; }
std::vector<GVertex> model_vertices() { return vertices_without_shapes(); }

// ---- the picture ------------------------------------------------------------------------

namespace {

const char* const kNoRoom = "There is not enough memory for a picture this big. Pick a smaller size.";

/// Which of the view's lights are on.
enum class Lit { None, Sky, Even, Back, All };

/// With so little light from all around, bounced light is drawn by a strong one (PhotoLayers::even).
bool hardly_any_sky() { return g_ambient < 0.35f; }

/// Some of the view's lights off, as long as this lives. Both ways of drawing take theirs from here:
/// the game's shaders from g_game_vals, our own from the two sliders.
class Lights {
public:
    explicit Lights(Lit on) : intensity_(g_light_intensity), ambient_(g_ambient) {
        if (on == Lit::All) return;
        const auto off = [&](const char* name) {
            const auto it = g_game_vals.find(name);
            if (it == g_game_vals.end()) return;
            values_.emplace_back(name, it->second);
            std::fill(it->second.begin(), it->second.end(), 0.0f);
        };
        off("shSunColor");
        off("SunColor");
        if (on != Lit::Back) off("BacklightColor");
        g_light_intensity = 0.00101f;   // 0 would be "not set" to the shader
        if (on == Lit::None || on == Lit::Even) {
            for (const char* const name : {"shRed", "shGreen", "shBlue"}) {
                off(name);
                if (const auto it = g_game_vals.find(name); on == Lit::Even && it != g_game_vals.end() && it->second.size() > 3)
                    it->second[3] = kEven;
            }
            off("AmbientColor");
            g_ambient = on == Lit::Even ? 1.0f : 0.0f;
        }
    }
    ~Lights() {
        g_light_intensity = intensity_;
        g_ambient = ambient_;
        for (auto& [name, value] : values_) g_game_vals[name] = std::move(value);
    }
    Lights(const Lights&) = delete;
    Lights& operator=(const Lights&) = delete;

    static constexpr float kEven = 0.6f;

private:
    float intensity_, ambient_;
    std::vector<std::pair<std::string, std::vector<float>>> values_;
};

} // namespace

struct PhotoShot::Impl {
    // The picture's own frame targets; exchanged with the view's while a frame is drawn.
    int w = 1, h = 1;
    ComPtr<IDXGISwapChain> swap;   // none: nothing is shown
    ComPtr<ID3D11RenderTargetView> rtv, sceneRTV, behindRTV, sceneDepthRTV, nrmRTV, lightRTV;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11Texture2D> sceneTex, behindTex, sceneDepthTex, depthCopy, nrmTex, lightTex;
    ComPtr<ID3D11ShaderResourceView> sceneSRV, behindSRV, sceneDepthSRV, depthCopySRV, nrmSRV, lightSRV;

    ComPtr<ID3D11Texture2D> picture, staging;
    ComPtr<ID3D11Device> device;
    float time = 0;     // the materials' clock as the picture began
    Mat4 rot;           // and the camera: the view may be turned meanwhile
    float dist = 1, focus[3] = {0, 0, 0}, fov = kMainFovY, shift = 0;
    castlemist::extract::AimPose::State aim;   // and where the model looks
    castlemist::extract::GroundedRig stand;    // and stands
    int samples = 1, drawn = 0;
    bool layered = false;
    Layered what;
    struct Layer {
        Lit lit;
        std::vector<uint16_t>* sums;
    };
    std::vector<Layer> layers;   // drawn one after the other

    void exchange() {
        std::swap(w, g_w);
        std::swap(h, g_h);
        swap.Swap(g_swap);
        rtv.Swap(g_rtv);
        dsv.Swap(g_dsv);
        sceneTex.Swap(g_sceneTex);
        sceneRTV.Swap(g_sceneRTV);
        sceneSRV.Swap(g_sceneSRV);
        behindTex.Swap(g_behindTex);
        behindRTV.Swap(g_behindRTV);
        behindSRV.Swap(g_behindSRV);
        sceneDepthTex.Swap(g_sceneDepthTex);
        sceneDepthRTV.Swap(g_sceneDepthRTV);
        sceneDepthSRV.Swap(g_sceneDepthSRV);
        depthCopy.Swap(g_nvDepth);
        depthCopySRV.Swap(g_nvDepthSRV);
        nrmTex.Swap(g_nrmTex);
        nrmRTV.Swap(g_nrmRTV);
        nrmSRV.Swap(g_nrmSRV);
        lightTex.Swap(g_lightTex);
        lightRTV.Swap(g_lightRTV);
        lightSRV.Swap(g_lightSRV);
        std::swap(rot, g_rot);
        std::swap(dist, g_dist);
        std::swap(focus, g_focus);
        std::swap(fov, g_fov_y);
        std::swap(shift, g_shift_y);
        castlemist::extract::AimPose::State now = g_aim.state();
        g_aim.set_state(aim);
        aim = std::move(now);
        std::swap(stand, g_stand);
    }

    bool make() {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = static_cast<UINT>(w);
        d.Height = static_cast<UINT>(h);
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;   // the window's own
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &picture)) ||
            FAILED(g_dev->CreateRenderTargetView(picture.Get(), nullptr, &rtv)))
            return false;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &staging))) return false;
        exchange();
        create_frame_targets();
        exchange();
        return dsv && sceneRTV && sceneSRV && nrmSRV && lightSRV;
    }

    bool add(std::vector<uint16_t>& sums) {
        g_ctx->CopyResource(staging.Get(), picture.Get());
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(g_ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        uint16_t* to = sums.data();
        for (int y = 0; y < h; ++y) {
            const uint8_t* from = static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
            for (int x = 0; x < w; ++x, from += 4, to += 3) {
                to[0] = static_cast<uint16_t>(to[0] + from[0]);
                to[1] = static_cast<uint16_t>(to[1] + from[1]);
                to[2] = static_cast<uint16_t>(to[2] + from[2]);
            }
        }
        g_ctx->Unmap(staging.Get(), 0);
        return true;
    }
};

PhotoShot::PhotoShot() : impl_(std::make_unique<Impl>()) {}
PhotoShot::~PhotoShot() = default;

std::unique_ptr<PhotoShot> PhotoShot::start(int width, int height, int samples, std::string& error) {
    if (width < 16 || height < 16 || width > kMaxSide || height > kMaxSide) {
        error = "A picture can be 16 to 3840 pixels on each side.";
        return nullptr;
    }
    if (!g_dev || !g_ctx || device_lost()) {
        error = "The 3D view is not working right now. Try again.";
        return nullptr;
    }
    std::unique_ptr<PhotoShot> shot(new PhotoShot);
    Impl& im = *shot->impl_;
    im.w = width;
    im.h = height;
    im.samples = std::clamp(samples, 1, 64);
    im.device = g_dev;
    im.rot = g_rot;
    im.dist = g_dist;
    std::copy(std::begin(g_focus), std::end(g_focus), im.focus);
    im.fov = g_fov_y;
    im.shift = g_shift_y;
    im.aim = g_aim.state();
    im.stand = g_stand;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    im.time = g_time_pin >= 0.0f ? g_time_pin
              : g_qpc_freq.QuadPart ? static_cast<float>(double(now.QuadPart - g_qpc_start.QuadPart) / g_qpc_freq.QuadPart)
                                    : 0.0f;
    if (!im.make()) {
        error = kNoRoom;
        return nullptr;
    }
    return shot;
}

std::unique_ptr<PhotoShot> PhotoShot::begin(int width, int height, bool clear, int samples, std::string& error) {
    auto shot = start(width, height, samples, error);
    if (!shot) return nullptr;
    PhotoSums& s = shot->sums_;
    s.width = width;
    s.height = height;
    s.clear = clear;
    try {
        const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
        s.black.resize(n);
        if (clear) s.white.resize(n);
    } catch (const std::bad_alloc&) {
        error = kNoRoom;
        return nullptr;
    }
    return shot;
}

std::unique_ptr<PhotoShot> PhotoShot::begin_layers(int width, int height, bool clear, int samples, const Layered& what,
                                                   std::string& error) {
    if (!what.model || !soft::can_light()) {
        error = "Soft light needs a model that is drawn with its light.";
        return nullptr;
    }
    auto shot = start(width, height, samples, error);
    if (!shot) return nullptr;
    Impl& im = *shot->impl_;
    im.layered = true;
    im.what = what;
    if (im.what.width < 1 || im.what.height < 1) {
        im.what.width = width;
        im.what.height = height;
    }
    if (what.time >= 0) im.time = what.time;
    PhotoLayers& l = shot->layers_;
    l.width = width;
    l.height = height;
    l.clear = clear;
    im.layers = {{Lit::All, &l.full}, {Lit::None, &l.dark}, {Lit::None, &l.behind}, {Lit::Sky, &l.sky}};
    if (hardly_any_sky()) im.layers.push_back({Lit::Even, &l.even});
    if (g_mode == RenderMode::GameShader && g_game_any_ok) {
        const auto it = g_game_vals.find("BacklightColor");
        if (it != g_game_vals.end() && std::any_of(it->second.begin(), it->second.end(), [](float v) { return v > 0; }))
            im.layers.push_back({Lit::Back, &l.back});
    }
    try {
        for (const Impl::Layer& layer : im.layers) layer.sums->resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    } catch (const std::bad_alloc&) {
        error = kNoRoom;
        return nullptr;
    }
    return shot;
}

int PhotoShot::frames() const { return impl_->samples * (impl_->layered ? static_cast<int>(impl_->layers.size()) : sums_.clear ? 2 : 1); }
bool PhotoShot::done() const { return impl_->drawn >= frames(); }
float PhotoShot::progress() const { return static_cast<float>(impl_->drawn) / static_cast<float>(frames()); }
float PhotoShot::time() const { return impl_->time; }

bool PhotoShot::step() {
    if (done()) return true;
    Impl& im = *impl_;
    // The view may have a new device since begin(): its old one was taken away.
    if (im.device != g_dev || device_lost()) {
        error_ = "The graphics card was reset, so the picture was not finished. Try again.";
        return false;
    }
    const Impl::Layer* const layer = im.layered ? &im.layers[static_cast<size_t>(im.drawn / im.samples)] : nullptr;
    const bool clear = im.layered ? layers_.clear : sums_.clear;
    // Every layer is over black, but the one with what is behind the model.
    const bool backed = layer && layer->sums == &layers_.behind;
    const bool white = layer ? backed && clear : clear && im.drawn >= im.samples;
    const int i = im.drawn % im.samples;

    // What only a picture has, and what a picture never shows.
    const Backdrop shown = g_backdrop;
    const bool grid = g_show_grid, skeleton = g_show_skeleton;
    const GizmoMode gizmo = g_gizmo_mode;
    const int highlight = g_highlight_submesh;
    const float pin = g_time_pin;
    if (clear || (layer && !backed)) {
        Backdrop flat;
        std::fill(std::begin(flat.top), std::end(flat.top), white ? 1.0f : 0.0f);
        g_backdrop = flat;
    }
    g_show_grid = g_show_skeleton = false;
    g_gizmo_mode = GizmoMode::None;
    g_highlight_submesh = -1;
    g_time_pin = im.time;
    // Evenly spread over the pixel (the R2 sequence), the same places over black and white.
    const double u = 0.5 + 0.7548776662466927 * (i + 1), v = 0.5 + 0.5698402909980532 * (i + 1);
    if (im.samples > 1) {
        g_jitter[0] = static_cast<float>(2.0 * (u - std::floor(u) - 0.5) / im.w);
        g_jitter[1] = static_cast<float>(2.0 * (v - std::floor(v) - 0.5) / im.h);
    }

    ComPtr<ID3D11ShaderResourceView> still;
    still.Swap(g_stillSRV);
    im.exchange();
    {
        const Lights lights(layer ? layer->lit : Lit::All);
        render();
    }
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    if (layer && im.drawn == 0) {   // the frame has posed the model
        const auto scene = soft::capture_scene(im.what.model, im.what.width, im.what.height, im.what.floor);
        if (scene) {
            std::copy(&scene->sky[0][0], &scene->sky[0][0] + 12, &scene->even[0][0]);
            if (!layers_.even.empty()) {
                const float own = ambient_cb();
                for (int c = 0; c < 3; ++c)
                    for (int k = 0; k < 4; ++k) scene->even[c][k] = scene->tonemapped ? scene->sky[c][k] / own : k == 3 ? Lights::kEven : 0.0f;
            }
        }
        scene_ = scene;
    }
    im.exchange();
    still.Swap(g_stillSRV);

    g_jitter[0] = g_jitter[1] = 0.0f;
    g_backdrop = shown;
    g_show_grid = grid;
    g_show_skeleton = skeleton;
    g_gizmo_mode = gizmo;
    g_highlight_submesh = highlight;
    g_time_pin = pin;

    if (!im.add(layer ? *layer->sums : white ? sums_.white : sums_.black)) {
        error_ = "The graphics card did not hand over the picture. Try again.";
        return false;
    }
    ++im.drawn;
    sums_.frames = layers_.frames = im.samples;
    return true;
}

PhotoPixels resolve_photo(const PhotoSums& s) {
    PhotoPixels out;
    const size_t n = static_cast<size_t>(std::max(0, s.width)) * static_cast<size_t>(std::max(0, s.height));
    if (n == 0 || s.frames < 1 || s.black.size() != n * 3 || (s.clear && s.white.size() != n * 3)) return out;
    out.width = s.width;
    out.height = s.height;
    out.rgba.resize(n * 4);
    const uint32_t frames = static_cast<uint32_t>(s.frames), full = 255 * frames;
    for (size_t p = 0; p < n; ++p) {
        const uint16_t* b = s.black.data() + p * 3;
        uint8_t* o = out.rgba.data() + p * 4;
        if (!s.clear) {
            for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>((b[c] + frames / 2) / frames);
            o[3] = 255;
            continue;
        }
        const uint16_t* w = s.white.data() + p * 3;
        uint32_t cover = 0, light = 0;
        for (int c = 0; c < 3; ++c) {
            const uint32_t through = w[c] > b[c] ? w[c] - b[c] : 0u;   // how much of the white came through
            cover += full - std::min(full, through);
            light = std::max<uint32_t>(light, b[c]);
        }
        const uint32_t alpha = std::max((cover + 1) / 3, light);
        o[3] = static_cast<uint8_t>((alpha + frames / 2) / frames);
        if (o[3] == 0) {
            o[0] = o[1] = o[2] = 0;
            continue;
        }
        for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::min<uint32_t>(255, (b[c] * 255u + alpha / 2) / alpha));
    }
    return out;
}

} // namespace castlemist::render
