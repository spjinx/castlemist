/// @file
/// @brief The Map window's colour filter: which slot and which zone count and how much, the colour table, and
///        (device tests) the picture it makes against the same sums done by hand.

#include "test_framework.h"
#include "render_view_device.h"
#include "gw2_fixture.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "world_filter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

using Extractor = castlemist::model::Extractor;
using Effect = Extractor::MapEnvEffect;
using Zone = Extractor::MapEnvZone;
using Rgb = std::array<float, 3>;

/// An effect that changes nothing, all its fields stored.
Effect none() {
    Effect e;
    e.has = 0xffff;
    e.saturation = 1;
    return e;
}
Effect tinted(float r, float g, float b, float amount) {
    Effect e = none();
    e.tintColor[0] = r; e.tintColor[1] = g; e.tintColor[2] = b;
    e.tintAmount = amount;
    return e;
}
Effect with_table(uint32_t file) {
    Effect e = none();
    e.clutFile = file;
    return e;
}
Zone shaped(uint32_t type, float height, float inner, float outer) {
    Zone z;
    Zone::ShapeInfo s;
    s.type = type;
    s.height = height;
    s.fadeInner = inner;
    s.fadeOuter = outer;
    z.shapeInfo.push_back(s);
    z.shapes.emplace_back();   // as in the maps, only an outline has corners
    if (type == 2) z.shapes.back() = {{-100, -100}, {100, -100}, {100, 100}, {-100, 100}};
    return z;
}
float at(const Zone& z, float x, float y, float up) {
    const float p[3] = {x, y, up};
    return env_zone_weight(z, p);
}

constexpr Rgb kLuma = {0.2125f, 0.7154f, 0.0721f};
float grey(const Rgb& c) { return c[0] * kLuma[0] + c[1] * kLuma[1] + c[2] * kLuma[2]; }

/// The client's sums for one pixel of an even picture @p c (every blur tap then reads the same colour), 0 .. 255.
Rgb by_hand(Rgb c, const FilterMix& m) {
    const auto eighth = [](float v) { return std::round(std::clamp(v, 0.0f, 1.0f) * 255) / 255; };   // an 8-bit target
    Rgb glow{};
    for (size_t k = 0; k < 3; ++k) {
        glow[k] = eighth(c[k] * grey(c) - m.glowLevel[k]);
        for (int pass = 0; pass < 4; ++pass) glow[k] = eighth(glow[k] * (1 + m.glowAmplify));
    }
    const float g = grey(c), mean = (c[0] + c[1] + c[2]) / 3;
    Rgb out = c;
    if (m.tints()) {
        float target[3], sum = 0, off = 0;
        for (int k = 0; k < 3; ++k) sum += target[k] = std::max(m.tintTarget[k], 0.004f);
        for (size_t k = 0; k < 3; ++k) off += std::fabs(c[k] / mean - target[k] * 3 / sum) / 3;
        const float share = std::pow((1 - std::min(off, 1.0f)) * 0.99999f + 0.00001f, std::clamp(m.tintFocus, 0.0f, 1.0f)) * m.tintAmount;
        for (size_t k = 0; k < 3; ++k) {
            if (m.saturation != 1) out[k] = g + (c[k] - g) * (0.98f * m.saturation + 0.008f);
            out[k] += (m.tint[k] * g - out[k]) * share;
        }
    }
    for (size_t k = 0; k < 3; ++k) {
        const float g2 = m.glows() ? 2 * m.glow[k] * glow[k] : 0.0f;
        out[k] = m.added ? out[k] + g2 : 1 - (1 - out[k]) * (1 - g2);
        out[k] = std::clamp(out[k], 0.0f, 1.0f) * 255;
    }
    return out;
}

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

/// A picture of W x H, @p left on its left half and @p right on its right one.
constexpr int W = 128, H = 64;
struct Picture {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    std::vector<uint8_t> px;
};
Picture picture(const Device& d, const std::array<uint8_t, 3>& left, const std::array<uint8_t, 3>& right) {
    Picture p;
    p.px.resize(W * H * 4);
    for (size_t i = 0; i < W * H; ++i) {
        const auto& c = i % W < W / 2 ? left : right;
        std::copy(c.begin(), c.end(), &p.px[i * 4]);
        p.px[i * 4 + 3] = 77;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W; td.Height = H;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    const D3D11_SUBRESOURCE_DATA sd{p.px.data(), W * 4, 0};
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, &sd, &p.tex)));
    CHECK(SUCCEEDED(d.dev->CreateRenderTargetView(p.tex.Get(), nullptr, &p.rtv)));
    return p;
}
void read_back(const Device& d, Picture& p) {
    D3D11_TEXTURE2D_DESC td{};
    p.tex->GetDesc(&td);
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> s;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &s)));
    if (!s) return;
    d.ctx->CopyResource(s.Get(), p.tex.Get());
    D3D11_MAPPED_SUBRESOURCE m;
    CHECK(SUCCEEDED(d.ctx->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m)));
    for (size_t y = 0; y < H; ++y) std::copy_n(static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, W * 4, &p.px[y * W * 4]);
    d.ctx->Unmap(s.Get(), 0);
}
Extractor::MapSky sky_of(const Effect& day, const Effect& night, const Effect& water) {
    Extractor::MapSky s;
    s.present = true;
    s.effect = {day, night, water};
    return s;
}
const float kHere[3] = {0, 0, 0};
const std::vector<EnvPart> kMapOnly = {{nullptr, 1.0f}};   // no zone counts

} // namespace

CM_TEST(world_filter, the_hour_picks_the_slots) {
    const auto sky = sky_of(tinted(1, 0, 0, 0.4f), tinted(0, 0, 1, 0.2f), tinted(0, 1, 0, 0.8f));
    CHECK_NEAR(mix_filter(sky, kHere, 1, false).tint[0], 1.0f, 1e-6f);
    CHECK_NEAR(mix_filter(sky, kHere, 0, false).tint[2], 1.0f, 1e-6f);
    const FilterMix dusk = mix_filter(sky, kHere, 0.5f, false);
    CHECK_NEAR(dusk.tint[0], 0.5f, 1e-6f);
    CHECK_NEAR(dusk.tint[2], 0.5f, 1e-6f);
    CHECK_NEAR(dusk.tintAmount, 0.3f, 1e-6f);
    CHECK_NEAR(dusk.saturation, 1.0f, 1e-6f);
    for (float day : {0.0f, 0.5f, 1.0f}) {   // under water the hour does not count
        const FilterMix wet = mix_filter(sky, kHere, day, true);
        CHECK_NEAR(wet.tint[1], 1.0f, 1e-6f);
        CHECK_NEAR(wet.tintAmount, 0.8f, 1e-6f);
    }
    // A map without effects changes nothing.
    const FilterMix plain = mix_filter({}, kHere, 1, false);
    CHECK_FALSE(plain.glows());
    CHECK_FALSE(plain.tints());
    CHECK(plain.tables.empty());
}

CM_TEST(world_filter, a_zone_fades_by_its_shape) {
    const Zone ball = shaped(0, 0, 10, 20), drum = shaped(1, 50, 10, 20), sharp = shaped(2, 50, 0, 0), soft = shaped(2, 50, 40, 10);
    CHECK_EQ(at(ball, 10, 0, 0), 1.0f);
    CHECK_NEAR(at(ball, 0, 0, 15), (400 - 225) / 300.0f, 1e-6f);   // straight in the squared distance
    CHECK_EQ(at(ball, 0, 0, 20), 0.0f);
    CHECK_EQ(at(drum, 0, 0, 50), 1.0f);   // its height counts to each side
    CHECK_EQ(at(drum, 0, 0, 51), 0.0f);
    CHECK_NEAR(at(drum, 15, 0, 50), (400 - 225) / 300.0f, 1e-6f);
    CHECK_EQ(at(sharp, 99, 0, 25), 1.0f);   // half its height to each side
    CHECK_EQ(at(sharp, 99, 0, 26), 0.0f);
    CHECK_EQ(at(sharp, 101, 0, 0), 0.0f);
    CHECK_NEAR(at(soft, 80, 0, 0), 0.25f, 1e-6f);   // 20 of 40 from the edge, squared
    CHECK_NEAR(at(soft, 0, 0, 20), 0.5f, 1e-6f);    // 5 of 10 from the ceiling
    CHECK_EQ(at(soft, 0, 0, 0), 1.0f);
}

CM_TEST(world_filter, zones_share_the_picture_by_weight) {
    auto sky = sky_of(tinted(0, 0, 0, 0), none(), none());
    Zone a = shaped(2, 50, 40, 0), b = shaped(2, 50, 0, 0);
    a.effect = {tinted(0, 0, 0, 1), none(), none()};
    b.effect = {tinted(0, 0, 0, 0.5f), none(), none()};
    const float edge[3] = {80, 0, 0};   // a counts a quarter here
    sky.zones = {a};
    CHECK_NEAR(mix_filter(sky, edge, 1, false).tintAmount, 0.25f, 1e-6f);   // the map keeps the other three
    CHECK_NEAR(mix_filter(sky, kHere, 1, false).tintAmount, 1.0f, 1e-6f);
    sky.zones = {a, b};   // together more than one: shared out, nothing left for the map
    CHECK_NEAR(mix_filter(sky, edge, 1, false).tintAmount, (0.25f + 0.5f) / 1.25f, 1e-6f);
    sky.zones[1].effect.clear();   // a zone without an effect of its own shows the map's
    CHECK_NEAR(mix_filter(sky, edge, 1, false).tintAmount, 0.25f / 1.25f, 1e-6f);
    sky.zones = {a, b};
    sky.zones[0].flags = 1;   // where a zone with this flag counts, only such zones do
    CHECK_NEAR(mix_filter(sky, edge, 1, false).tintAmount, 0.25f, 1e-6f);
    const float outside[3] = {200, 0, 0};
    CHECK_NEAR(mix_filter(sky, outside, 1, false).tintAmount, 0.0f, 1e-6f);
    sky.zones = {b};
    sky.zones[0].type = 3;   // the game switches these on itself
    CHECK_NEAR(mix_filter(sky, kHere, 1, false).tintAmount, 0.0f, 1e-6f);
}

CM_TEST(world_filter, colour_tables_add_up_by_weight) {
    const FilterTable plain = plain_filter_table();
    CHECK_EQ(plain.size(), size_t{256 * 16 * 4});
    const auto cell = [](const FilterTable& t, int r, int g, int b) { return &t[static_cast<size_t>(g * 256 + b * 16 + r) * 4]; };
    CHECK_EQ(int(cell(plain, 15, 0, 3)[0]), 255);
    CHECK_EQ(int(cell(plain, 15, 0, 3)[1]), 0);
    CHECK_EQ(int(cell(plain, 15, 0, 3)[2]), 51);

    auto sky = sky_of(with_table(5), none(), with_table(6));
    CHECK_EQ(filter_table_ids(sky).size(), size_t{2});
    const FilterMix day = mix_filter(sky, kHere, 1, false), dusk = mix_filter(sky, kHere, 0.5f, false);
    CHECK(mix_filter_tables(day, {}).empty());   // not here yet: the picture stays
    const std::map<uint32_t, FilterTable> loaded = {{5u, FilterTable(256 * 16 * 4, uint8_t(100))}};
    CHECK_EQ(int(mix_filter_tables(day, loaded)[0]), 100);
    // At dusk the night's slot, which has no table, keeps its half of the colours as they are.
    const FilterTable half = mix_filter_tables(dusk, loaded);
    CHECK_EQ(int(cell(half, 15, 15, 15)[0]), 178);
    CHECK_EQ(int(cell(half, 0, 0, 0)[0]), 50);
}

// Even pictures against the client's sums, the glow with its five passes among them.
CM_TEST(world_filter, the_picture_is_the_clients_sums) {
    const Device d = device();
    if (!d.dev) return;
    Effect glow = none(), tint = tinted(0.9f, 0.6f, 0.2f, 0.5f), all;
    glow.glow[0] = 0.4f; glow.glow[1] = 0.3f; glow.glow[2] = 0.2f;
    for (float& v : glow.glowLevel) v = 0.05f;
    glow.glowAmplify = 0.2f;
    tint.saturation = 0.7f;
    tint.tintFocus = 0.6f;
    tint.tintTargetColor[0] = 1;
    tint.tintTargetColor[1] = 0.5f;
    all = tint;
    std::copy_n(glow.glow, 3, all.glow);
    std::copy_n(glow.glowLevel, 3, all.glowLevel);
    all.glowAmplify = glow.glowAmplify;
    const std::array<uint8_t, 3> c = {200, 120, 60};
    for (int turn = 0; turn < 4; ++turn) {
        const Effect& e = turn == 0 ? glow : turn == 1 ? tint : all;
        WorldFilter f;
        auto sky = sky_of(e, none(), none());
        sky.mapFlags = turn == 3 ? 2 : 0;   // some maps add the glow
        f.set(sky);
        Picture p = picture(d, c, c);
        const int draws = f.draw(d.dev.Get(), d.ctx.Get(), p.rtv.Get(), W, H, kMapOnly, 1, false);
        CHECK_EQ(draws, e.glow[0] > 0 ? 6 : 1);
        read_back(d, p);
        const Rgb want = by_hand({c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f}, mix_filter(sky, kHere, 1, false));
        for (size_t k = 0; k < 3; ++k) CHECK_NEAR(static_cast<float>(p.px[(H / 2 * W + W / 2) * 4 + k]), want[k], 1.5f);
        CHECK_EQ(int(p.px[3]), 77);   // the alpha stays
        // At night this map changes nothing, and the picture is not touched.
        Picture q = picture(d, c, c);
        const std::vector<uint8_t> before = q.px;
        CHECK_EQ(f.draw(d.dev.Get(), d.ctx.Get(), q.rtv.Get(), W, H, kMapOnly, 0, false), 0);
        read_back(d, q);
        CHECK(q.px == before);
    }
}

CM_TEST(world_filter, light_spills_over_an_edge) {
    const Device d = device();
    if (!d.dev) return;
    Effect e = none();
    for (int k = 0; k < 3; ++k) e.glow[k] = 0.5f;
    WorldFilter f;
    f.set(sky_of(e, none(), none()));
    Picture p = picture(d, {255, 255, 255}, {0, 0, 0});
    CHECK_EQ(f.draw(d.dev.Get(), d.ctx.Get(), p.rtv.Get(), W, H, kMapOnly, 1, false), 6);
    read_back(d, p);
    const auto red = [&](size_t x) { return int(p.px[(H / 2 * W + x) * 4]); };
    CHECK(red(W / 2 + 2) > 40);
    CHECK(red(W / 2 + 2) > red(W / 2 + 12));
    CHECK_EQ(red(W - 1), 0);   // and not far
}

CM_TEST(world_filter, a_table_replaces_every_colour) {
    const Device d = device();
    if (!d.dev) return;
    WorldFilter f;
    f.set(sky_of(with_table(5), none(), none()));
    Picture p = picture(d, {10, 130, 250}, {250, 60, 90});
    const std::vector<uint8_t> before = p.px;
    CHECK_EQ(f.draw(d.dev.Get(), d.ctx.Get(), p.rtv.Get(), W, H, kMapOnly, 1, false), 0);   // still loading
    CappedTexture t;
    t.fileId = 5;
    t.width = kFilterTableW;
    t.height = kFilterTableH;
    t.mips.push_back(plain_filter_table());
    f.take_table(t);
    CHECK_EQ(f.draw(d.dev.Get(), d.ctx.Get(), p.rtv.Get(), W, H, kMapOnly, 1, false), 1);
    read_back(d, p);
    int worst = 0;
    for (size_t i = 0; i < p.px.size(); ++i) worst = std::max(worst, std::abs(int(p.px[i]) - int(before[i])));
    CHECK(worst <= 1);   // the plain table gives every colour back
    for (size_t i = 0; i < t.mips[0].size(); i += 4) std::swap(t.mips[0][i], t.mips[0][i + 2]);   // red and blue change places
    WorldFilter g;
    g.set(sky_of(with_table(5), none(), none()));
    g.take_table(t);
    Picture q = picture(d, {10, 130, 250}, {250, 60, 90});
    g.draw(d.dev.Get(), d.ctx.Get(), q.rtv.Get(), W, H, kMapOnly, 1, false);
    read_back(d, q);
    CHECK_NEAR(int(q.px[0]), 250, 1);
    CHECK_NEAR(int(q.px[1]), 130, 1);
    CHECK_NEAR(int(q.px[2]), 10, 1);
}

namespace {

HWND filter_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_filter";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "world_filter test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}
std::vector<uint8_t> shot(WorldView& v, const WorldCamera& cam) {
    v.render(cam);
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_filter_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    std::vector<uint8_t> out;
    if (!v.save_screenshot(path.c_str())) return out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.insert(out.end(), buf, buf + n);
        std::fclose(f);
    }
    DeleteFileA(path.c_str());
    return out;
}

} // namespace

// Only In-game filters, only with the toggle on, and off is byte for byte a map without effects.
CM_TEST(world_filter, only_the_in_game_look_has_it) {
    HWND wnd = filter_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene plain, filtered;
    filtered.environment.sky = sky_of(tinted(1, 0, 0, 1), none(), none());
    WorldCamera cam;
    cam.farDist = 5000;
    WorldMaterialSettings on, off;
    off.colourFilter = false;
    CHECK(on.colourFilter);
    for (WorldShading look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_shading(look);
        v.set_material_settings(on);
        v.set_world(plain);
        const std::vector<uint8_t> without = shot(v, cam);
        v.set_world(filtered);
        const std::vector<uint8_t> with = shot(v, cam);
        const bool inGame = look == WorldShading::InGame;
        CHECK(without.size() > 54);
        CHECK_EQ(with != without, inGame);
        CHECK_EQ(v.stats().filterDraws, inGame ? 1 : 0);
        if (inGame && with.size() > 57) {   // the empty view's grey, all red now
            CHECK_EQ(int(with[54]), 0);
            CHECK(with[56] > 0);
        }
        v.set_material_settings(off);
        CHECK(shot(v, cam) == without);
        CHECK_EQ(v.stats().filterDraws, 0);
    }
}

// The real thing: Queensdale has a ball and the Ascalonian Catacombs have drums. The file gives them no corners, only a
// centre and radii, and they count like the outlines do.
CM_TEST(world_filter, the_games_round_zones_count) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    if (!std::getenv("GW2_TEST_DAT")) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    Gw2Dat dat;
    load_dat_file(dat, std::getenv("GW2_TEST_DAT"));
    const auto sky = [&dat](uint32_t map) {
        const std::vector<uint8_t> bytes = castlemist::test::gw2::row_bytes(dat, get_by_base_id(dat, map) - 1);
        Extractor x(bytes, *castlemist::tpl::get());
        return x.parseMapSky();
    };
    const Extractor::MapSky queensdale = sky(192711);
    CHECK(queensdale.zones.size() > 9);
    if (queensdale.zones.size() <= 9) return;
    const Zone& ball = queensdale.zones[9];
    CHECK_EQ(ball.shapeInfo.size(), size_t{1});
    CHECK_EQ(ball.shapes.size(), size_t{1});
    if (ball.shapeInfo.size() != 1 || ball.shapes.size() != 1) return;
    CHECK(ball.shapes[0].empty());
    CHECK_EQ(ball.area, 0.0f);
    const Zone::ShapeInfo& b = ball.shapeInfo[0];
    CHECK_EQ(b.type & 0xff, 0u);
    CHECK_NEAR(b.center[0], -1179.0f, 1.0f);
    CHECK_NEAR(b.center[1], 6224.0f, 1.0f);
    CHECK_NEAR(b.center[2], 646.0f, 1.0f);
    CHECK_NEAR(b.fadeInner, 3794.33f, 0.01f);
    CHECK_NEAR(b.fadeOuter, 6000.0f, 0.01f);
    CHECK_EQ(env_zone_weight(ball, b.center), 1.0f);
    const float edge[3] = {b.center[0] + 5000, b.center[1], b.center[2]}, out[3] = {b.center[0] + 6001, b.center[1], b.center[2]};
    CHECK(env_zone_weight(ball, edge) > 0.3f && env_zone_weight(ball, edge) < 0.6f);
    CHECK_EQ(env_zone_weight(ball, out), 0.0f);
    CHECK(mix_filter(queensdale, b.center, 1, false).tintAmount > 0.2f);   // the map's own has no tint
    CHECK_EQ(mix_filter(queensdale, out, 1, false).tintAmount, 0.0f);

    size_t drums = 0, counted = 0;
    const Extractor::MapSky catacombs = sky(189364);
    for (const Zone& z : catacombs.zones)
        for (size_t k = 0; k < z.shapeInfo.size(); ++k) {
            if ((z.shapeInfo[k].type & 0xff) != 1) continue;
            ++drums;
            counted += z.shapes[k].empty() && env_zone_weight(z, z.shapeInfo[k].center) > 0;
        }
    CHECK(drums > 0);
    CHECK_EQ(counted, drums);
}
