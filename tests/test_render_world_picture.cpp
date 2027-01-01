/// @file
/// @brief The In-game look's last picture steps: the map's numbers for them, the shadow in corners, the lift of dark places
///        and the shine in the light buffer, and the light adjustment, light rays and smooth edges over the picture.
///        The whole view with them is in test_render_world_picture_view.cpp.

#include "test_framework.h"
#include "anim_view_fixture.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"

#include "world_camera.h"
#include "world_filter.h"
#include "world_game_light.h"
#include "world_last_steps.h"
#include "world_picture_numbers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

using Extractor = castlemist::model::Extractor;
using Effect = Extractor::MapEnvEffect;
using Zone = Extractor::MapEnvZone;
using nlohmann::json;

const std::vector<EnvPart> kMapOnly = {{nullptr, 1.0f}};
constexpr uint32_t kAll = kStepCorners | kStepLift | kStepShine | kStepRays | kStepEdges | kStepEye | kStepLive | kStepTouch | kStepLamps;

struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
};
Device device() {
    Device d;
    const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &d.dev, nullptr, &d.ctx))) return d;
    SKIP_NO_DEVICE("no D3D11 device");
    return d;
}
template <class T>
void put(const Device& d, const ScreenTarget& t, const std::vector<T>& px) {
    d.ctx->UpdateSubresource(t.tex.Get(), 0, nullptr, px.data(), static_cast<UINT>(px.size() / static_cast<size_t>(t.h) * sizeof(T)), 0);
}
template <class T>
std::vector<T> get(const Device& d, const ScreenTarget& t, size_t channels) {
    D3D11_TEXTURE2D_DESC td{};
    t.tex->GetDesc(&td);
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> s;
    std::vector<T> out(static_cast<size_t>(t.w * t.h) * channels);
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &s)));
    if (!s) return out;
    d.ctx->CopyResource(s.Get(), t.tex.Get());
    D3D11_MAPPED_SUBRESOURCE m;
    CHECK(SUCCEEDED(d.ctx->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m)));
    const size_t row = static_cast<size_t>(t.w) * channels;
    for (size_t y = 0; y < static_cast<size_t>(t.h); ++y)
        std::memcpy(&out[y * row], static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, row * sizeof(T));
    d.ctx->Unmap(s.Get(), 0);
    return out;
}

/// A picture of one grey; its alpha is 77.
struct Picture : ScreenTarget {
    std::vector<uint8_t> px;
    Picture(const Device& d, int width, int height, uint8_t v) {
        CHECK(fit(d.dev.Get(), width, height, DXGI_FORMAT_R8G8B8A8_UNORM));
        for (int i = 0; i < width * height; ++i) px.insert(px.end(), {v, v, v, 77});
        put(d, *this, px);
    }
    uint8_t* at(int x, int y) { return &px[static_cast<size_t>(y * w + x) * 4]; }
};
WorldLastSteps::Frame frame(const Device& d, const Picture& p, uint32_t steps) {
    WorldLastSteps::Frame f;
    f.dev = d.dev.Get();
    f.ctx = d.ctx.Get();
    f.target = p.rtv.Get();
    f.steps = steps;
    return f;
}
/// What grey @p v becomes for an eye that is used to a picture of just that.
float settled(int v) {
    const EyeNumbers n;
    const float s = static_cast<float>(v) / 255;
    return std::sqrt(eye_brightness(s * s, eye_shares(s, n), n)) * 255;
}

} // namespace

CM_TEST(world_picture, each_choice_has_its_steps) {
    CHECK_EQ(picture_steps(PictureLook::Low, 0), 0u);
    CHECK_EQ(picture_steps(PictureLook::High, 0), kAll);
    CHECK_EQ(picture_steps(PictureLook::Medium, 0), kAll & ~(kStepRays | kStepEye));
    CHECK_EQ(picture_steps(PictureLook::High, kStepRays), kAll & ~kStepRays);
    CHECK_EQ(picture_steps(PictureLook::Medium, kAll), 0u);
    CHECK(WorldMaterialSettings{}.picture == PictureLook::Low);   // other users of the view see no change
}

CM_TEST(world_picture, corner_numbers_come_from_the_map) {
    Extractor::MapSky sky;
    const CornerNumbers own = mix_corners(sky, kMapOnly, 1, false);   // a map without any
    CHECK_EQ(own.amount, 3.0f);
    CHECK_EQ(own.brighten, 0.2f);
    CHECK_EQ(own.contrast, 1.0f);
    CHECK_EQ(own.sunScale, 0.5f);
    Effect day, night, wet;
    day.has = night.has = Effect::SsaoAmount | Effect::SsaoContrast;
    day.ssaoAmount = 1; day.ssaoContrast = 9;
    night.ssaoAmount = 2; night.ssaoContrast = 0.7f;
    wet.has = Effect::SsaoAmount;
    wet.ssaoAmount = 40;
    sky.effect = {day, night, wet};
    CHECK_NEAR(mix_corners(sky, kMapOnly, 1, false).amount, 1.0f, 1e-5f);
    CHECK_NEAR(mix_corners(sky, kMapOnly, 1, false).contrast, 1.5f, 1e-5f);   // held to the client's range
    CHECK_NEAR(mix_corners(sky, kMapOnly, 0, false).amount, 2.0f, 1e-5f);
    CHECK_NEAR(mix_corners(sky, kMapOnly, 1, true).amount, 5.0f, 1e-5f);
    CHECK_NEAR(mix_corners(sky, kMapOnly, 1, false).brighten, 0.2f, 1e-5f);   // not stored: the game's own
    Zone z;
    Effect in;
    in.has = Effect::SsaoAmount;
    in.ssaoAmount = 3;
    z.effect = {in, in, in};
    CHECK_NEAR(mix_corners(sky, {{nullptr, 0.5f}, {&z, 0.5f}}, 1, false).amount, 2.0f, 1e-5f);
    CHECK_EQ(mix_corners(sky, {}, 1, false).amount, 3.0f);
}

CM_TEST(world_picture, eye_numbers_come_from_the_map) {
    Extractor::MapSky sky;
    CHECK_EQ(mix_eye(sky, kMapOnly).brightTime, 2.5f);
    CHECK_EQ(mix_eye(sky, {}).dimTime, 5.0f);
    sky.eye.present = true;
    sky.eye.darkMax = 0.6f;
    Zone own, none;
    own.eye.present = true;
    own.eye.darkMax = 0.2f;
    CHECK_NEAR(mix_eye(sky, {{&own, 0.5f}, {&none, 0.5f}}).darkMax, 0.4f, 1e-5f);   // a zone without any has the map's
    sky.eye.darkExp = NAN;
    CHECK_EQ(mix_eye(sky, kMapOnly).darkExp, 0.8f);
}

CM_TEST(world_picture, the_eye_moves_slowly) {
    const EyeNumbers n;   // half the range in 2.5 s to bright, in 5 s to dark
    CHECK_EQ(eye_after(-1, 0.4f, n, 0), 0.4f);
    CHECK_NEAR(eye_after(0.1f, 0.9f, n, 1), 0.3f, 1e-5f);
    CHECK_NEAR(eye_after(0.9f, 0.1f, n, 1), 0.8f, 1e-5f);
    CHECK_NEAR(eye_after(0.1f, 0.15f, n, 1), 0.15f, 1e-5f);   // never past it
    CHECK_EQ(eye_after(0.1f, 0.9f, n, 0), 0.1f);
    CHECK_EQ(eye_after(0.1f, 0.9f, n, 11), 0.9f);             // nobody looked for a while
    EyeNumbers atOnce = n;
    atOnce.brightTime = 0;
    CHECK_EQ(eye_after(0.1f, 0.9f, atOnce, 0.01), 0.9f);
    // In the middle nothing changes, in the dark it gets lighter, in the bright darker.
    CHECK_NEAR(eye_brightness(0.05f, eye_shares(0.4f, n), n), 0.05f, 1e-6f);
    CHECK(eye_brightness(0.05f, eye_shares(0.02f, n), n) > 0.08f);
    CHECK(eye_brightness(0.05f, eye_shares(0.7f, n), n) < 0.05f);
    CHECK_NEAR(eye_shares(0.2f, n).dark, 0.5f, 1e-5f);
}

CM_TEST(world_picture, the_eye_numbers_are_read_from_an_env_chunk) {
    const auto ptr = [](const char* n, const char* s) {
        return json{{"name", n}, {"kind", "ptr"}, {"target", {{"kind", "struct"}, {"struct", s}}}};
    };
    const char* const names[] = {"brightTime", "dimTime", "darkCoeff", "darkExp", "darkMin", "darkMax", "brightMin", "brightMax", "brightScale", "darkScale"};
    json t;
    t["chunks"]["env"]["76"] = "TEnv";
    t["types"]["TEnv"]["fields"] = json::array({ptr("dataGlobal", "PackMapEnvDataGlobalV76")});
    t["types"]["PackMapEnvDataGlobalV76"]["fields"] = json::array({ptr("ext", "TExt")});
    t["types"]["TExt"]["fields"] = json::array();
    for (const char* n : names) t["types"]["TExt"]["fields"].push_back(json{{"name", n}, {"kind", "float"}});
    for (const bool stored : {true, false}) {
        anim_fixture::Payload p;
        const size_t root = p.alloc(4), g = p.alloc(4);
        p.ptr(root, g);
        if (stored) {
            const size_t x = p.alloc(40);
            p.ptr(g, x);
            for (size_t k = 0; k < 10; ++k) p.f32(x + k * 4, 0.5f + static_cast<float>(k));
        }
        const auto bytes = anim_fixture::make_packfile("mapc", {{"env", 76, p.b}});
        const Extractor::MapSky s = Extractor(bytes, t).parseMapSky();
        CHECK_EQ(s.eye.present, stored);
        CHECK_NEAR(s.eye.brightTime, stored ? 0.5f : 2.5f, 1e-6f);
        CHECK_NEAR(s.eye.darkMin, stored ? 4.5f : 0.1f, 1e-6f);
        CHECK_NEAR(s.eye.darkScale, stored ? 9.5f : 1.0f, 1e-6f);
    }
}

// ---------------------------------------------------------------------------
// The light buffer, over a floor that meets a wall.
// ---------------------------------------------------------------------------

namespace {

constexpr int W = 640, H = 480;
constexpr float kWall = 200, kFloor = 80;   // the wall stands across +x, the floor is this far below the eye

struct Corner {
    Device d;
    WorldCamera cam;
    ScreenTarget normals, depth, light;
    GameVals vals;
    WorldGameLight pass;

    explicit Corner(const Device& dev) : d(dev) {
        cam.farDist = 5000;
        const float n = world_camera_near(cam.farDist), f = cam.farDist;
        std::vector<uint8_t> nrm;
        std::vector<float> dep;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                float at[3], to[3];
                world_camera_ray(cam, W, H, x, y, at, to);
                const float wall = kWall / to[0], floor = to[2] > 0 ? kFloor / to[2] : 1e9f;
                const bool sky = y < 10;
                const float z = std::min(wall, floor) * to[0];   // the camera looks along +x
                dep.push_back(sky ? 1.0f : (f - n * f / z) / (f - n));
                const std::array<uint8_t, 4> c = sky            ? std::array<uint8_t, 4>{128, 128, 128, 0}
                                                 : wall < floor ? std::array<uint8_t, 4>{0, 128, 128, 32}
                                                                : std::array<uint8_t, 4>{128, 128, 0, 32};
                nrm.insert(nrm.end(), c.begin(), c.end());
            }
        CHECK(normals.fit(d.dev.Get(), W, H, DXGI_FORMAT_R8G8B8A8_UNORM) && depth.fit(d.dev.Get(), W, H, DXGI_FORMAT_R32_FLOAT) &&
              light.fit(d.dev.Get(), W, H, DXGI_FORMAT_R32G32B32A32_FLOAT));
        put(d, normals, nrm);
        put(d, depth, dep);
        // From all around 0.25, a little more from above; the sun from high behind the eye.
        for (const char* c : {"shRed", "shGreen", "shBlue"}) vals[c] = {0, 0, -0.05f, 0.25f};
        const float s = std::sqrt(0.5f);
        vals["shSun"] = {-s, 0, -s, 0};
        vals["shSunColor"] = {0.6f, 0.4f, 0.2f, 0.3f};
    }
    std::vector<float> draw(uint32_t steps, const CornerNumbers& c = {}) {
        WorldGameLight::Frame f;
        f.dev = d.dev.Get(); f.ctx = d.ctx.Get(); f.cam = &cam; f.w = W; f.h = H;
        f.target = light.rtv.Get(); f.normals = normals.srv.Get(); f.depth = depth.srv.Get();
        f.vals = &vals; f.steps = steps; f.corners = c;
        CHECK_EQ(pass.draw(f), steps & kStepCorners ? 4 : 1);
        return get<float>(d, light, 4);
    }
    /// The first row of the floor under the wall, in the middle of the picture.
    int seam() const {
        for (int y = H / 2; y < H; ++y) {
            float at[3], to[3];
            world_camera_ray(cam, W, H, W / 2, y, at, to);
            if (to[2] > 0 && kFloor / to[2] < kWall / to[0]) return y;
        }
        return H;
    }
};
float value(const std::vector<float>& px, int x, int y, size_t k = 0) { return px[static_cast<size_t>(y * W + x) * 4 + k]; }

} // namespace

// With none of its steps it is the light as it was: from all around, the sun by its angle, a wide shine.
CM_TEST(world_picture, the_light_without_steps_is_the_old_one) {
    const Device d = device();
    if (!d.dev) return;
    Corner c(d);
    const std::vector<float> px = c.draw(0);
    const float s = std::sqrt(0.5f);
    CHECK_NEAR(value(px, W / 2, H / 3), 0.25f + 0.6f * s, 0.01f);          // the wall
    CHECK_NEAR(value(px, W / 2, H / 3, 1), 0.25f + 0.4f * s, 0.01f);
    CHECK_NEAR(value(px, W / 2, H - 3), 0.30f + 0.6f * s, 0.01f);       // the floor looks up
    CHECK_NEAR(value(px, W / 2, H / 3, 3), 0.3f * std::pow(s, 8.0f), 0.01f);
    CHECK_NEAR(value(px, W / 2, 3), 0.25f, 1e-5f);                       // no surface: no sun
    CHECK_NEAR(value(px, W / 2, 3, 3), 0.0f, 1e-6f);
}

CM_TEST(world_picture, corners_are_darker_and_open_places_are_not) {
    const Device d = device();
    if (!d.dev) return;
    Corner c(d);
    CHECK(c.pass.corners() == nullptr);
    const std::vector<float> plain = c.draw(0), with = c.draw(kStepCorners);
    CHECK(c.pass.corners() != nullptr);
    const int seam = c.seam(), x = W / 2;
    CHECK(seam > H / 2 + 20 && seam < H - 60);
    CHECK(value(with, x, seam - 5) < value(plain, x, seam - 5) * 0.95f);
    CHECK(value(with, x, seam + 3) < value(plain, x, seam + 3) * 0.95f);
    CHECK_NEAR(value(with, x, H / 5), value(plain, x, H / 5), 0.012f);          // the open wall
    CHECK_NEAR(value(with, x, H - 2), value(plain, x, H - 2), 0.012f);    // the open floor
    CHECK_NEAR(value(with, x, 3), value(plain, x, 3), 1e-5f);             // no surface
    // The map's numbers: more is darker, none is the plain light, and the sun loses its own share.
    CornerNumbers n;
    n.amount = 0;
    CHECK_NEAR(value(c.draw(kStepCorners, n), x, seam - 5), value(plain, x, seam - 5), 1e-4f);
    n.amount = 5;
    CHECK(value(c.draw(kStepCorners, n), x, seam - 5) < value(with, x, seam - 5) - 0.01f);
    n = {};
    n.sunScale = 0;
    const float noSun = value(c.draw(kStepCorners, n), x, seam - 5);
    n.sunScale = 1;
    CHECK(value(c.draw(kStepCorners, n), x, seam - 5) < noSun - 0.01f);
    c.draw(0);
    CHECK(c.pass.corners() == nullptr);
}

CM_TEST(world_picture, dark_places_are_lifted) {
    const Device d = device();
    if (!d.dev) return;
    Corner c(d);
    c.vals["shSunColor"] = {0, 0, 0, 0};
    CornerNumbers n;
    n.brighten = 0.5f;
    const std::vector<float> plain = c.draw(0, n), with = c.draw(kStepLift, n);
    const float a = value(plain, W / 2, H / 3);
    CHECK_NEAR(value(with, W / 2, H / 3), 0.5f * (a + std::sqrt(a)), 1e-3f);
    n.brighten = 0;
    CHECK_NEAR(value(c.draw(kStepLift, n), W / 2, H / 3), a, 1e-5f);
}

CM_TEST(world_picture, the_shine_follows_the_gloss) {
    const Device d = device();
    if (!d.dev) return;
    Corner c(d);
    // The wall straight ahead: the sun comes from half up, so half way between sun and eye is 22.5 degrees off.
    const float half = std::cos(3.14159265f / 8);
    const int x = W / 2, y = H / 2;
    CHECK_NEAR(value(c.draw(kStepShine), x, y, 3), 0.5f * std::pow(half, 32.0f * 128 / 255), 0.02f);
    std::vector<uint8_t> nrm = get<uint8_t>(d, c.normals, 4);
    for (size_t i = 3; i < nrm.size(); i += 4) nrm[i] = 255;
    put(d, c.normals, nrm);
    CHECK_NEAR(value(c.draw(kStepShine), x, y, 3), 0.5f * std::pow(half, 128.0f), 0.005f);
    CHECK_NEAR(value(c.draw(kStepShine), x, y), value(c.draw(0), x, y), 1e-5f);   // only the shine
}

// ---------------------------------------------------------------------------
// The steps over the picture.
// ---------------------------------------------------------------------------

CM_TEST(world_picture, a_kept_picture_has_the_settled_eye) {
    const Device d = device();
    if (!d.dev) return;
    WorldLastSteps steps;
    for (const int v : {30, 140, 240}) {
        Picture p(d, 128, 64, static_cast<uint8_t>(v));
        auto f = frame(d, p, kStepEye);
        f.settled = true;
        CHECK_EQ(steps.before_filter(f), 4);
        CHECK(steps.original() != nullptr);
        CHECK(steps.memory() < 0);            // and it leaves the memory alone
        CHECK_FALSE(steps.adapting(d.ctx.Get()));
        const std::vector<uint8_t> px = get<uint8_t>(d, p, 4);
        for (size_t k = 0; k < 3; ++k) CHECK_NEAR(static_cast<float>(px[(32 * 128 + 64) * 4 + k]), settled(v), 3.0f);
        CHECK_EQ(int(px[3]), 77);
    }
}

CM_TEST(world_picture, the_eye_gets_used_to_a_bright_place) {
    const Device d = device();
    if (!d.dev) return;
    WorldLastSteps steps;
    Picture dark(d, 128, 64, 20), bright(d, 128, 64, 230);
    auto f = frame(d, dark, kStepEye);
    CHECK(steps.before_filter(f) > 0);
    CHECK_NEAR(steps.memory(), 20 / 255.0f, 0.01f);   // the first picture at once
    CHECK_FALSE(steps.adapting(d.ctx.Get()));
    float before = steps.memory();
    int moved = 0;
    for (int k = 1; k <= 200; ++k) {
        put(d, bright, bright.px);
        f = frame(d, bright, kStepEye);
        f.now = 0.1 * k;
        steps.before_filter(f);
        get<uint8_t>(d, bright, 4);   // the card is done with it
        const float now = steps.memory();
        CHECK(now >= before - 1e-4f);
        CHECK(now - before <= 0.5f / 2.5f * 0.1f + 1e-4f);
        moved += now > before + 1e-4f;
        if (k == 10) CHECK(steps.adapting(d.ctx.Get()));
        before = now;
    }
    CHECK(moved > 30);   // 0.82 of the way, 0.02 a picture
    CHECK_NEAR(before, 230 / 255.0f, 0.01f);
    CHECK_FALSE(steps.adapting(d.ctx.Get()));
    // A kept picture in between shows its own settled look and changes nothing for the window.
    put(d, dark, dark.px);
    f = frame(d, dark, kStepEye);
    f.now = 20.1;
    f.settled = true;
    steps.before_filter(f);
    CHECK_EQ(steps.memory(), before);
    CHECK_NEAR(static_cast<float>(get<uint8_t>(d, dark, 4)[0]), settled(20), 3.0f);
    steps.forget();
    CHECK(steps.memory() < 0);
}

CM_TEST(world_picture, light_rays_lead_away_from_the_sun) {
    const Device d = device();
    if (!d.dev) return;
    WorldLastSteps steps;
    Picture p(d, 128, 64, 0);
    for (int y = 28; y < 36; ++y)
        for (int x = 28; x < 36; ++x) p.at(x, y)[0] = p.at(x, y)[1] = 255;   // a yellow sun
    put(d, p, p.px);
    auto f = frame(d, p, kStepRays);
    f.sunAt[0] = 0.25f;
    f.sunAt[1] = 0.5f;
    CHECK_EQ(steps.before_filter(f), 0);   // nobody drew a sun
    CHECK(steps.original() == nullptr);
    CHECK(get<uint8_t>(d, p, 4) == p.px);
    ID3D11RenderTargetView* to = steps.marks(d.dev.Get(), d.ctx.Get(), 128, 64);
    CHECK(to != nullptr);
    if (!to) return;
    f.sun = true;
    steps.before_filter(f);
    CHECK(get<uint8_t>(d, p, 4) == p.px);   // and none of it is bright
    ComPtr<ID3D11Resource> marks;
    to->GetResource(&marks);
    std::vector<uint8_t> m(128 * 64, 0);
    for (size_t y = 28; y < 36; ++y) std::fill_n(&m[y * 128 + 28], 8, uint8_t{255});
    d.ctx->UpdateSubresource(marks.Get(), 0, nullptr, m.data(), 128, 0);
    CHECK_EQ(steps.before_filter(f), 2);
    const std::vector<uint8_t> px = get<uint8_t>(d, p, 4);
    const auto red = [&](int x, int y) { return int(px[static_cast<size_t>(y * 128 + x) * 4]); };
    CHECK(red(42, 32) > 20);
    CHECK(red(42, 32) > red(60, 32));
    CHECK_EQ(red(125, 32), 0);
    CHECK_NEAR(static_cast<float>(red(32, 42)), static_cast<float>(red(32, 21)), 1.0f);   // the same on both sides
    CHECK_EQ(int(px[(32 * 128 + 42) * 4 + 2]), 0);                                        // in the sun's own colour
    CHECK_EQ(int(px[3]), 77);
}

CM_TEST(world_picture, edges_are_smooth) {
    const Device d = device();
    if (!d.dev) return;
    WorldLastSteps steps;
    Picture even(d, 128, 64, 90);
    CHECK_EQ(steps.edges(frame(d, even, kStepEdges)), 1);
    CHECK(get<uint8_t>(d, even, 4) == even.px);
    CHECK_EQ(steps.edges(frame(d, even, kAll & ~kStepEdges)), 0);
    Picture p(d, 128, 64, 0);
    const auto high = [](int x) { return 20 + x / 5; };   // a shallow slope, white below
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x)
            if (y >= high(x)) std::fill_n(p.at(x, y), 3, uint8_t{255});
    put(d, p, p.px);
    CHECK_EQ(steps.edges(frame(d, p, kStepEdges)), 1);
    const std::vector<uint8_t> px = get<uint8_t>(d, p, 4);
    int between = 0, other = 0;
    for (int y = 0; y < 64; ++y)
        for (int x = 4; x < 124; ++x) {
            const int v = px[static_cast<size_t>(y * 128 + x) * 4], was = p.at(x, y)[0];
            if (std::abs(y - high(x)) > 3) other += v != was;
            else between += v > 30 && v < 225;
        }
    CHECK(between > 80);
    CHECK_EQ(other, 0);
    CHECK_EQ(int(px[3]), 77);
}

// A window can be a single pixel, and it can change its size from one picture to the next.
CM_TEST(world_picture, any_size_will_do) {
    const Device d = device();
    if (!d.dev) return;
    WorldLastSteps steps;
    const std::array<int, 2> sizes[] = {{1, 1}, {640, 360}, {3, 200}, {17, 5}, {1, 1}, {128, 64}};
    for (const auto& [w, h] : sizes) {
        Picture p(d, w, h, 140);
        CHECK(steps.marks(d.dev.Get(), d.ctx.Get(), w, h) != nullptr);
        auto f = frame(d, p, kAll);
        f.settled = f.sun = true;
        CHECK_EQ(steps.before_filter(f), 6);
        CHECK_EQ(steps.edges(f), 1);
        const std::vector<uint8_t> px = get<uint8_t>(d, p, 4);
        CHECK_NEAR(static_cast<float>(px[0]), settled(140), 3.0f);
        CHECK_NEAR(static_cast<float>(px[px.size() - 4]), settled(140), 3.0f);
    }
}

// The filter's glow is made of the picture before these steps, as in the game.
CM_TEST(world_picture, the_glow_is_made_of_the_picture_before) {
    const Device d = device();
    if (!d.dev) return;
    Effect e;
    e.has = 0xffff;
    e.saturation = 1;
    for (float& v : e.glow) v = 0.5f;
    Extractor::MapSky sky;
    sky.present = true;
    sky.effect = {e, e, e};
    WorldFilter filter;
    filter.set(sky);
    const auto filtered = [&](ID3D11ShaderResourceView* glowOf) {
        Picture p(d, 128, 64, 150);
        CHECK_EQ(filter.draw(d.dev.Get(), d.ctx.Get(), p.rtv.Get(), 128, 64, kMapOnly, 1, false, glowOf), 6);
        return int(get<uint8_t>(d, p, 4)[(32 * 128 + 64) * 4]);
    };
    const Picture black(d, 128, 64, 0), same(d, 128, 64, 150);
    CHECK_NEAR(static_cast<float>(filtered(black.srv.Get())), 150.0f, 1.0f);
    CHECK(filtered(nullptr) > 170);
    CHECK_EQ(filtered(same.srv.Get()), filtered(nullptr));
}
