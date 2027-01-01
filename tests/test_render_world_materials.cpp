/// @file
/// @brief Tests for WorldView's texture cache (src/render/world_materials.h)
///        and the texture list world_texture_ids builds from a scene.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/zone_tint.h"
#include "castlemist/world/terrain_bake.h"
#include "castlemist/world/terrain_blend.h"

#include "detail/mesh_bake.h"
#include "world_layers.h"
#include "world_materials.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace castlemist::render;
using Microsoft::WRL::ComPtr;

namespace {

CappedTexture solid_texture(uint32_t fileId, int w, int h, int mipCount) {
    CappedTexture t;
    t.fileId = fileId;
    t.width = w;
    t.height = h;
    for (int i = 0; i < mipCount; ++i) {
        const int mw = std::max(1, w >> i), mh = std::max(1, h >> i);
        t.mips.emplace_back(static_cast<size_t>(mw) * mh * 4, static_cast<uint8_t>(40 * (i + 1)));
    }
    return t;
}

ComPtr<ID3D11Device> warp_device() {
    ComPtr<ID3D11Device> dev;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 1, D3D11_SDK_VERSION, &dev,
                                 nullptr, nullptr)))
        dev.Reset();
    return dev;
}

HWND hidden_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_materials";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "world_materials test", WS_POPUP, 0, 0, w, h, nullptr, nullptr,
                           wc.hInstance, nullptr);
}

float srgb_to_linear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

/// One mip of w x h RGBA8 from @p px(x, y, rgba).
template <class F>
std::shared_ptr<const CappedTexture> image(uint32_t fileId, int w, int h, F px) {
    auto t = std::make_shared<CappedTexture>();
    t->fileId = fileId;
    t->width = w;
    t->height = h;
    t->mips.emplace_back(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) px(x, y, &t->mips[0][(static_cast<size_t>(y) * w + x) * 4]);
    return t;
}

/// The four 1x1 ground textures 101-104: distinct RGB, alpha 0, 64, 128, 255.
constexpr uint8_t kGround[4][4] = {{200, 60, 40, 0}, {40, 180, 60, 64}, {50, 70, 210, 128}, {230, 220, 90, 255}};

std::vector<std::shared_ptr<const CappedTexture>> ground_textures() {
    std::vector<std::shared_ptr<const CappedTexture>> v;
    for (int k = 0; k < 4; ++k)
        v.push_back(image(101u + k, 1, 1, [k](int, int, uint8_t* o) { std::copy(kGround[k], kGround[k] + 4, o); }));
    return v;
}

/// One flat 17x17 chunk over (0,0)-(1600,1600), material resolved, grounds 101-104.
castlemist::world::WorldScene material_scene() {
    castlemist::world::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    castlemist::world::TerrainChunk c;
    c.rect[0] = 0; c.rect[1] = 0; c.rect[2] = 1600; c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    c.material.resolved = true;
    c.material.textureFileIds = {101, 102, 103, 104};
    c.material.normalFileIds = {0, 0, 0, 0};
    c.material.pickerFileId = 201;
    c.material.picker2FileId = 202;
    c.material.pickerOffset[0] = 0.25f;
    c.material.pickerOffset[1] = 0.75f;
    c.material.pickerScale = 0.25f;
    s.terrain.chunks.push_back(std::move(c));
    return s;
}

castlemist::world::BlendTexel texel(const uint8_t b[4], bool srgb) {
    castlemist::world::BlendTexel t{};
    for (int c = 0; c < 4; ++c) {
        const float v = b[c] / 255.0f;
        t.rgba[c] = (srgb && c < 3) ? srgb_to_linear(v) : v;
    }
    return t;
}

} // namespace

CM_TEST(world_materials, texture_cache_counts_bytes_and_failures) {
    ComPtr<ID3D11Device> dev = warp_device();
    if (!dev) SKIP_NO_DEVICE("no WARP device");
    TextureCache c;
    CHECK(c.state(1) == TextureCache::State::Unknown);
    c.add(dev.Get(), solid_texture(1, 8, 8, 2));   // 8x8 + 4x4
    CHECK_EQ(c.ready(), 1);
    CHECK_EQ(c.failed(), 0);
    CHECK_EQ(c.bytes(), size_t(320));
    CHECK(c.state(1) == TextureCache::State::Ready);
    ID3D11ShaderResourceView* srgb = c.srv(1, true);
    ID3D11ShaderResourceView* lin = c.srv(1, false);
    CHECK(srgb != nullptr);
    CHECK(lin != nullptr);
    CHECK(srgb != lin);

    c.add(dev.Get(), solid_texture(1, 8, 8, 2));   // once per fileId
    CHECK_EQ(c.ready(), 1);
    CHECK_EQ(c.bytes(), size_t(320));

    // The same picture small and large, in either order, ends large: a map looks the same each time.
    TextureCache d;
    d.add(dev.Get(), solid_texture(1, 2, 2, 1));
    const uint64_t small = d.changed();
    d.add(dev.Get(), solid_texture(1, 8, 8, 2));
    CHECK(d.changed() != small);
    d.add(dev.Get(), solid_texture(1, 4, 4, 1));
    CHECK_EQ(d.ready(), 1);
    CHECK_EQ(d.bytes(), size_t(320));

    CappedTexture bad;
    bad.fileId = 2;   // empty mips: the decode failed
    d.add(dev.Get(), bad);
    bad.fileId = 1;   // a failed one does not take the picture that is there
    d.add(dev.Get(), bad);
    CHECK(d.state(1) == TextureCache::State::Ready);
    bad.fileId = 2;
    c.add(dev.Get(), bad);
    CHECK_EQ(c.failed(), 1);
    CHECK_EQ(c.ready(), 1);
    CHECK(c.state(2) == TextureCache::State::Failed);
    CHECK(c.srv(2, true) == nullptr);
    CHECK(c.srv(2, false) == nullptr);
    CHECK(c.srv(3, false) == nullptr);   // never added

    c.add(dev.Get(), solid_texture(3, 8, 8, 1));
    c.drop(2, 3);   // the failed one: the end is not part of it
    CHECK_EQ(c.failed(), 0);
    CHECK_EQ(c.ready(), 2);
    const uint64_t before = c.changed();
    c.drop(3, 9);
    CHECK(c.changed() != before);   // whoever keeps a view asks for it again
    CHECK_EQ(c.ready(), 1);
    CHECK_EQ(c.bytes(), size_t(320));
    CHECK(c.state(3) == TextureCache::State::Unknown);
    CHECK(c.state(1) == TextureCache::State::Ready);

    c.clear();
    CHECK_EQ(c.ready(), 0);
    CHECK_EQ(c.failed(), 0);
    CHECK_EQ(c.bytes(), size_t(0));
    CHECK(c.state(1) == TextureCache::State::Unknown);
    CHECK(c.srv(1, true) == nullptr);
}

// Full-size textures: the nearest that fit, drawn in place of the small ones, and given back when others need the room.
CM_TEST(world_materials, sharp_textures_stay_in_their_budget) {
    ComPtr<ID3D11Device> dev = warp_device();
    if (!dev) SKIP_NO_DEVICE("no WARP device");
    TextureCache c;
    for (uint32_t id : {1u, 2u, 3u}) c.add(dev.Get(), solid_texture(id, 8, 8, 1));   // 256 bytes, 1024 at twice the size
    ID3D11ShaderResourceView* small = c.srv(1, true);
    CHECK(c.plan_sharp({1, 1, 9, 2, 3}, 2048) == std::vector<uint32_t>({1, 2}));   // 9 is not in the cache
    c.add_sharp(dev.Get(), solid_texture(1, 16, 16, 1), 2048);
    c.add_sharp(dev.Get(), solid_texture(2, 8, 8, 1), 2048);   // the archive has none larger
    CHECK_EQ(c.sharp(), 1);
    CHECK_EQ(c.sharp_bytes(), size_t(1024));
    CHECK(c.srv(1, true) != small);
    CHECK_EQ(c.bytes(), size_t(768));   // the small ones stay
    CHECK(c.plan_sharp({1, 2, 3}, 2048) == std::vector<uint32_t>({3}));   // 2 is not asked for again
    CHECK(c.srv(1, true) != small);
    CHECK(c.plan_sharp({3}, 1024) == std::vector<uint32_t>({3}));   // room for one: 1 goes back
    CHECK_EQ(c.sharp(), 0);
    CHECK_EQ(c.sharp_bytes(), size_t(0));
    CHECK(c.srv(1, true) == small);
    c.add_sharp(dev.Get(), CappedTexture{}, 2048);   // unknown: nothing
    CHECK_EQ(c.sharp(), 0);
}

// One that turns out larger than was reckoned with never passes the limit, and is not decoded over and over.
CM_TEST(world_materials, a_sharp_texture_past_the_limit_is_left_out) {
    ComPtr<ID3D11Device> dev = warp_device();
    if (!dev) SKIP_NO_DEVICE("no WARP device");
    TextureCache c;
    for (uint32_t id : {1u, 2u}) c.add(dev.Get(), solid_texture(id, 8, 8, 1));
    CHECK(c.plan_sharp({1, 2}, 4096) == std::vector<uint32_t>({1, 2}));   // reckoned at 1024 each
    c.add_sharp(dev.Get(), solid_texture(1, 32, 32, 1), 4096);            // really 4096: just fits
    c.add_sharp(dev.Get(), solid_texture(2, 32, 32, 1), 4096);
    CHECK_EQ(c.sharp(), 1);
    CHECK_EQ(c.sharp_bytes(), size_t(4096));
    CHECK(c.plan_sharp({1, 2}, 4096).empty());                            // its size is known now
    CHECK(c.plan_sharp({2, 1}, 4096) == std::vector<uint32_t>({2}));      // nearer now: 1 makes room
    CHECK_EQ(c.sharp_bytes(), size_t(0));
    c.add_sharp(dev.Get(), solid_texture(2, 32, 32, 1), 4096);
    CHECK_EQ(c.sharp(), 1);
    CHECK(c.plan_sharp({}, 0).empty());                                   // Geometry gives them all back
    CHECK_EQ(c.sharp_bytes(), size_t(0));
}

CM_TEST(world_materials, texture_ids_cover_terrain_and_water) {
    castlemist::world::WorldScene s;
    s.terrain.present = true;
    castlemist::world::TerrainChunk c0;
    c0.material.textureFileIds = {11, 12, 0, 0};
    c0.material.normalFileIds = {21, 0, 0, 0};
    c0.material.pickerFileId = 31;
    c0.material.picker2FileId = 32;
    castlemist::world::TerrainChunk c1;
    c1.material.textureFileIds = {11, 13, 0, 0};
    c1.material.normalFileIds = {21, 0, 0, 0};
    c1.material.pickerFileId = 0;   // solid page
    c1.material.picker2FileId = 33;
    s.terrain.chunks.push_back(c0);
    s.terrain.chunks.push_back(c1);
    s.environment.water.resize(2);
    s.environment.water[1].textureFileIds = {0, 186359};
    s.environment.light.presetIndex = 1;
    const std::vector<uint32_t> ids = world_texture_ids(s, WorldMaterialSettings{});
    const std::vector<uint32_t> want = {11, 12, 21, 31, 32, 13, 33, 186359};
    CHECK(ids == want);

    // The pictures in the light of the map's spot lamps, each once.
    castlemist::world::WorldScene spots = s;
    spots.environment.lights.lights.resize(4);
    spots.environment.lights.lights[1].textureFile = spots.environment.lights.lights[2].textureFile = 77;
    spots.environment.lights.lights[3].textureFile = 11;   // the ground has it already
    CHECK_EQ(world_texture_ids(spots, WorldMaterialSettings{}).size(), want.size() + 1);
    CHECK_EQ(world_texture_ids(spots, WorldMaterialSettings{}).back(), 77u);

    // No water preset at presetIndex (or no bump texture there): terrain only.
    s.environment.light.presetIndex = 5;
    CHECK_EQ(world_texture_ids(s, WorldMaterialSettings{}).size(), size_t(7));
    s.environment.light.presetIndex = -1;
    CHECK_EQ(world_texture_ids(s, WorldMaterialSettings{}).size(), size_t(7));
    s.environment.light.presetIndex = 1;
    WorldMaterialSettings cfg;
    cfg.waterBumpTextureIndex = 2;   // past the preset's list
    CHECK_EQ(world_texture_ids(s, cfg).size(), size_t(7));
}

// The map window sets a map's ground first, then the whole map: its chunks and the textures
// that came in between stay.
CM_TEST(world_materials, whole_map_after_its_ground_keeps_it) {
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(material_scene());
    v.add_textures(ground_textures());
    const int ready = v.stats().textures;
    CHECK(ready > 0);
    float speed[2] = {0, 0};
    const WorldCamera before = v.frame_all(&speed[0]);
    v.set_world(material_scene(), nullptr, nullptr, true);
    const WorldCamera after = v.frame_all(&speed[1]);
    for (int k = 0; k < 3; ++k) CHECK_EQ(after.pos[k], before.pos[k]);
    CHECK_EQ(speed[1], speed[0]);
    v.render(after);
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().textures, ready);
    CHECK_EQ(v.stats().chunks, 1);
    v.add_textures(ground_textures());   // once per file id, as ever
    CHECK_EQ(v.stats().textures, ready);
    v.set_world(material_scene());       // another map
    CHECK_EQ(v.stats().textures, 0);
}

CM_TEST(world_materials, chunk_albedo_matches_cpu_bake) {
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    CHECK(v.shading() == WorldShading::Materials);
    v.set_world(material_scene());
    std::vector<std::shared_ptr<const CappedTexture>> tex = ground_textures();
    tex.push_back(image(201, 64, 64, [](int x, int y, uint8_t* o) {
        o[0] = static_cast<uint8_t>(4 * x); o[1] = static_cast<uint8_t>(4 * y);
        o[2] = static_cast<uint8_t>(255 - 4 * x); o[3] = static_cast<uint8_t>(2 * (x + y));
    }));
    tex.push_back(image(202, 64, 64, [](int x, int y, uint8_t* o) {
        o[0] = static_cast<uint8_t>(128 + x); o[1] = static_cast<uint8_t>(128 - y); o[2] = 0; o[3] = 0;
    }));
    v.add_textures(tex);

    std::vector<uint8_t> out;
    CHECK(v.capture_chunk_albedo(0, 16, out));
    CHECK_EQ(out.size(), size_t(16 * 16 * 4));
    if (out.size() != 16 * 16 * 4) return;
    int maxErr = 0;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            const int X = 16 + x, Y = 48 + y;
            const uint8_t pk[4] = {static_cast<uint8_t>(4 * X), static_cast<uint8_t>(4 * Y),
                                   static_cast<uint8_t>(255 - 4 * X), static_cast<uint8_t>(2 * (X + Y))};
            const uint8_t mx[4] = {static_cast<uint8_t>(128 + X), static_cast<uint8_t>(128 - Y), 0, 0};
            castlemist::world::TerrainBlendInput in;
            in.picker = texel(pk, false);
            in.modx = texel(mx, false);
            for (int k = 0; k < 4; ++k) in.ground[k] = texel(kGround[k], true);
            float alb[3], w[4];
            castlemist::world::terrain_blend(in, alb, w);
            for (int c = 0; c < 3; ++c) {
                const int want = static_cast<int>(std::lround(std::clamp(alb[c], 0.0f, 1.0f) * 255.0f));
                const int got = out[(static_cast<size_t>(y) * 16 + x) * 4 + c];
                maxErr = std::max(maxErr, std::abs(want - got));
            }
        }
    std::printf("    chunk_albedo_matches_cpu_bake: max per-channel error %d/255\n", maxErr);
    CHECK(maxErr <= 2);

    // Capturing leaves the swap chain's frame alone: a normal render still works.
    v.render(v.frame_all(nullptr));
    CHECK_FALSE(v.device_lost());
    CHECK_EQ(v.stats().chunksUntextured, 0);
    CHECK_EQ(v.stats().visible, 1);

    // Geometry shading: the AO look, no capture.
    v.set_shading(WorldShading::Geometry);
    CHECK(v.shading() == WorldShading::Geometry);
    CHECK_FALSE(v.capture_chunk_albedo(0, 16, out));
    v.render(v.frame_all(nullptr));
    CHECK_EQ(v.stats().chunksUntextured, 1);
    v.set_shading(WorldShading::Materials);
    CHECK_FALSE(v.capture_chunk_albedo(1, 16, out));   // no such chunk
    CHECK_FALSE(v.capture_chunk_albedo(0, 0, out));    // no size
}

CM_TEST(world_materials, terrain_amats_and_positional_textures) {
    castlemist::world::WorldScene s;
    auto chunk = [](bool resolved, uint32_t amat, std::vector<uint32_t> pos) {
        castlemist::world::TerrainChunk c;
        c.material.resolved = resolved;
        c.material.materialFileId = amat;
        c.material.texIndexFileIds = std::move(pos);
        return c;
    };
    s.terrain.chunks.push_back(chunk(true, 187795, {11, 0, 12}));
    s.terrain.chunks.push_back(chunk(true, 187795, {11, 0, 12, 13, 14}));   // more positions: 5
    s.terrain.chunks.push_back(chunk(true, 1151160, {15}));
    s.terrain.chunks.push_back(chunk(false, 999, {16}));                    // unresolved: neither
    s.terrain.chunks.push_back(chunk(true, 0, {17}));                       // no AMAT: not traced
    s.terrain.chunks.push_back(chunk(true, 188000, {}));                    // no positions: not traced
    const auto amats = world_terrain_amats(s);
    CHECK_EQ(amats.size(), size_t(2));
    CHECK(amats[0] == (std::pair<uint32_t, size_t>(187795, 5)));
    CHECK(amats[1] == (std::pair<uint32_t, size_t>(1151160, 1)));
    // The positional textures: resolved chunks' nonzero entries, once each, in chunk order.
    const std::vector<uint32_t> want = {11, 12, 13, 14, 15, 17};
    CHECK(world_terrain_game_texture_ids(s) == want);
    // The Materials texture list does not take them (In-game decodes its own).
    for (uint32_t id : world_texture_ids(s, WorldMaterialSettings{})) CHECK(id != 13 && id != 14);
}

CM_TEST(world_materials, unresolved_chunk_draws_ao_look) {
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = material_scene();
    s.terrain.chunks[0].material.resolved = false;
    v.set_world(s);
    v.add_textures(ground_textures());
    v.render(v.frame_all(nullptr));
    CHECK_FALSE(v.device_lost());
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().chunksUntextured, 1);
    std::vector<uint8_t> out;
    CHECK_FALSE(v.capture_chunk_albedo(0, 16, out));

    // Resolved, but the pages 201/202 never arrived: still the AO look.
    v.set_world(material_scene());
    v.add_textures(ground_textures());
    v.render(v.frame_all(nullptr));
    CHECK_EQ(v.stats().chunksUntextured, 1);
    CHECK_FALSE(v.capture_chunk_albedo(0, 16, out));
}

CM_TEST(world_materials, chunk_albedo_repeat_one_matches_bake) {
    // A chunk that stores one repeat (tiling 1, 1): the map view and the export's CPU bake must put
    // the same ground texel on the same spot. The grounds are 16x16 ramps, so a wrong repeat count,
    // shift or row order shows at once.
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = material_scene();
    auto& m = s.terrain.chunks[0].material;
    m.tilingCount = 3;
    m.tiling[0] = 0; m.tiling[1] = 1; m.tiling[2] = 1;
    m.uvScale = 1;
    std::vector<std::shared_ptr<const CappedTexture>> tex;
    for (int k = 0; k < 4; ++k)
        tex.push_back(image(101u + k, 16, 16, [k](int x, int y, uint8_t* o) {
            o[0] = static_cast<uint8_t>(20 + 14 * x);
            o[1] = static_cast<uint8_t>(230 - 13 * y);
            o[2] = static_cast<uint8_t>(40 + 50 * k);
            o[3] = static_cast<uint8_t>(60 * k + 4 * (x + y));
        }));
    tex.push_back(image(201, 64, 64, [](int x, int y, uint8_t* o) {
        o[0] = static_cast<uint8_t>(4 * x); o[1] = static_cast<uint8_t>(4 * y);
        o[2] = static_cast<uint8_t>(255 - 4 * x); o[3] = static_cast<uint8_t>(2 * (x + y));
    }));
    tex.push_back(image(202, 64, 64, [](int x, int y, uint8_t* o) {
        o[0] = static_cast<uint8_t>(128 + x); o[1] = static_cast<uint8_t>(128 - y); o[2] = 0; o[3] = 0;
    }));
    v.set_world(s);
    v.add_textures(tex);
    std::vector<uint8_t> out;
    CHECK(v.capture_chunk_albedo(0, 16, out));
    CHECK_EQ(out.size(), size_t(16 * 16 * 4));
    if (out.size() != 16 * 16 * 4) return;

    const castlemist::world::TextureLookup lookup = [&](uint32_t id) -> const CappedTexture* {
        for (const auto& t : tex)
            if (t->fileId == id) return t.get();
        return nullptr;
    };
    castlemist::world::BakeSettings bs;
    bs.texelsPerChunk = 16;
    auto worst = [&](const castlemist::world::TerrainChunk& c) {
        std::vector<uint8_t> baked;
        if (!castlemist::world::bake_chunk_albedo(c, lookup, bs, baked) || baked.size() != 16 * 16 * 3) return 255;
        int e = 0;
        for (size_t p = 0; p < 16 * 16; ++p)
            for (int ch = 0; ch < 3; ++ch) {
                // The bake writes sRGB bytes, the capture linear ones.
                const int want = static_cast<int>(std::lround(srgb_to_linear(baked[p * 3 + ch] / 255.0f) * 255.0f));
                e = std::max(e, std::abs(want - static_cast<int>(out[p * 4 + ch])));
            }
        return e;
    };
    const int maxErr = worst(s.terrain.chunks[0]);
    std::printf("    chunk_albedo_repeat_one_matches_bake: max per-channel error %d/255\n", maxErr);
    CHECK(maxErr <= 4);   // 2 for the GPU, 2 for the bake's sRGB bytes
    // The test can tell the repeats apart: the same chunk baked with 8 repeats is far off.
    castlemist::world::TerrainChunk eight = s.terrain.chunks[0];
    eight.material.tiling[1] = eight.material.tiling[2] = 8;
    eight.material.uvScale = 8;
    CHECK(worst(eight) > 20);
}

CM_TEST(world_materials, solid_page_is_one_texel) {
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = material_scene();
    auto& m = s.terrain.chunks[0].material;
    m.pickerFileId = 0;
    m.picker2FileId = 0;
    const uint8_t solid2[4] = {128, 128, 0, 0};
    std::fill(m.pickerSolid, m.pickerSolid + 4, uint8_t(0));
    std::copy(solid2, solid2 + 4, m.picker2Solid);
    v.set_world(s);
    v.add_textures(ground_textures());
    std::vector<uint8_t> out;
    CHECK(v.capture_chunk_albedo(0, 16, out));
    CHECK_EQ(out.size(), size_t(16 * 16 * 4));
    if (out.size() != 16 * 16 * 4) return;
    int maxErr = 0;
    for (size_t p = 0; p < 16 * 16; ++p)
        for (int c = 0; c < 3; ++c) {
            const int want = static_cast<int>(std::lround(srgb_to_linear(kGround[0][c] / 255.0f) * 255.0f));
            maxErr = std::max(maxErr, std::abs(want - static_cast<int>(out[p * 4 + c])));
        }
    CHECK(maxErr <= 2);
}

CM_TEST(world_materials, setting_warnings_name_note_sections) {
    const std::vector<std::string> w = material_setting_warnings(WorldMaterialSettings{});
    auto has = [&](const char* a, const char* b) {
        for (const std::string& l : w)
            if (l.find(a) != std::string::npos && l.find(b) != std::string::npos) return true;
        return false;
    };
    CHECK(has("groundRepeatsPerChunk = 8", "\xc2\xa7" "1.6"));
    CHECK(has("uvScrollUnitSeconds", "\xc2\xa7" "3"));
    CHECK(has("terrainNormalMaps", "UNPROVEN"));
    CHECK(has("waterTileUnit", "\xc2\xa7" "1"));

    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    WorldMaterialSettings cfg;
    cfg.groundRepeatsPerChunk = 4;
    v.set_material_settings(cfg);
    CHECK_EQ(v.material_settings().groundRepeatsPerChunk, 4.0f);
    bool found = false;
    for (const std::string& l : v.warnings()) found = found || l.find("groundRepeatsPerChunk = 4") != std::string::npos;
    CHECK(found);
}

CM_TEST(world_materials, chunk_without_colour_textures_draws_ao_look) {
    // Controller ruling P5: resolved, pages present, but all four colour
    // fileIds 0 -- drawing textured would sample null SRVs (black).
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = material_scene();
    s.terrain.chunks[0].material.textureFileIds = {0, 0, 0, 0};
    v.set_world(s);
    std::vector<std::shared_ptr<const CappedTexture>> tex;
    tex.push_back(image(201, 4, 4, [](int, int, uint8_t* o) { o[0] = o[1] = o[2] = o[3] = 128; }));
    tex.push_back(image(202, 4, 4, [](int, int, uint8_t* o) { o[0] = o[1] = o[2] = o[3] = 128; }));
    v.add_textures(tex);
    v.render(v.frame_all(nullptr));
    CHECK_FALSE(v.device_lost());
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().chunksUntextured, 1);
    std::vector<uint8_t> out;
    CHECK_FALSE(v.capture_chunk_albedo(0, 16, out));
}

// ---- Task 10: prop material pass ----

CM_TEST(world_materials, alpha_mode_rules) {
    ModelMaterialCPU plain;
    CHECK(world_alpha_mode(plain, false, false) == WorldAlpha::Opaque);
    CHECK(world_alpha_mode(plain, true, false) == WorldAlpha::Clip);          // cutout
    CHECK(world_alpha_mode(plain, false, true) == WorldAlpha::Additive);      // looksLikeEffect
    CHECK(world_alpha_mode(plain, true, true) == WorldAlpha::Clip);           // cutout first (export order)
    ModelMaterialCPU fx;
    fx.isEffect = true;
    CHECK(world_alpha_mode(fx, false, false) == WorldAlpha::Additive);

    // DstColor / SrcColor of a normal map is light and shade, not a blue surface (AMAT 157432).
    ModelMaterialCPU bump;
    bump.materialFile = 157432;
    bump.blendWord = 60002304;
    for (int f = 0; f < 8; ++f) CHECK(world_alpha_mode(bump, f & 1, f & 2, f & 4) == WorldAlpha::Relief);
    bump.materialFile = 1;   // a colour under the same blend
    CHECK(world_alpha_mode(bump, false, false) == WorldAlpha::Multiply2x);

    // The state word alone (the Map window's load) settles what the pixels get wrong.
    ModelMaterialCPU word;
    word.blendWord = 0;   // solid: a dark grey rock is not a glow (AMAT 69856)
    CHECK(world_alpha_mode(word, false, true) == WorldAlpha::Opaque);
    CHECK(world_alpha_mode(word, true, true) == WorldAlpha::Clip);
    CHECK(world_alpha_mode(word, true, false, true) == WorldAlpha::Blend);
    word.isEffect = true;
    CHECK(world_alpha_mode(word, false, false) == WorldAlpha::Opaque);
    word.isEffect = false;
    word.neverCut = true;   // roof tiles with a mask in the alpha
    CHECK(world_alpha_mode(word, true, false) == WorldAlpha::Opaque);
    word.neverCut = false;
    for (uint64_t w : {0x4242000ull, 0x2222000ull, 0x2225000ull}) {   // One/InvSrcColor, One/One, SrcAlpha/One
        word.blendWord = w;   // adds light: a coloured glow on black (AMAT 71203)
        CHECK(world_alpha_mode(word, false, false) == WorldAlpha::Additive);
        CHECK(world_alpha_mode(word, true, false) == WorldAlpha::Additive);
    }
    for (uint64_t w : {0x10006565000ull, 0x6262000ull}) {   // SrcAlpha or One / InvSrcAlpha: soft edges, no clip
        word.blendWord = w;
        CHECK(world_alpha_mode(word, false, false) == WorldAlpha::Opaque);
        CHECK(world_alpha_mode(word, true, false) == (w == 0x6262000ull ? WorldAlpha::Premultiplied : WorldAlpha::Blend));
        CHECK(world_alpha_mode(word, false, true) == WorldAlpha::Additive);
        CHECK(word_blends(word));
    }
    word.blendWord = 0;
    CHECK(!word_blends(word));
    word.blendWord.reset();
    CHECK(!word_blends(word));

    ModelMaterialCPU blend;
    blend.hasRenderState = true;
    blend.renderState = (5ull << 12) | (6ull << 16);   // SrcAlpha / InvSrcAlpha
    CHECK(world_alpha_mode(blend, false, false) == WorldAlpha::Blend);
    // With a render state, looksLikeEffect does not make it an effect.
    CHECK(world_alpha_mode(blend, false, true) == WorldAlpha::Blend);

    ModelMaterialCPU clip;
    clip.hasRenderState = true;
    clip.renderState = 0;
    clip.materialFile = 512093;   // prop-projector, clips (shader_profiles.cpp)
    CHECK(world_alpha_mode(clip, false, false) == WorldAlpha::Clip);
    ModelMaterialCPU opaque = clip;
    opaque.materialFile = 0;
    CHECK(world_alpha_mode(opaque, false, false) == WorldAlpha::Opaque);
    ModelMaterialCPU add;
    add.hasRenderState = true;
    add.renderState = (5ull << 12) | (2ull << 16);   // SrcAlpha / One
    CHECK(world_alpha_mode(add, false, false) == WorldAlpha::Additive);

    // Ruling P7: each preset's exact factors (bgfx ids: 1 Zero, 2 One,
    // 3 SrcColor, 4 InvSrcColor, 5 SrcAlpha, 6 InvSrcAlpha, 9 DstColor).
    auto with_rs = [](uint64_t src, uint64_t dst) {
        ModelMaterialCPU m;
        m.hasRenderState = true;
        m.renderState = (src << 12) | (dst << 16);
        return m;
    };
    CHECK(world_alpha_mode(with_rs(2, 2), false, false) == WorldAlpha::AdditiveOne);     // One / One
    CHECK(world_alpha_mode(with_rs(2, 6), false, false) == WorldAlpha::Premultiplied);   // Transparent
    CHECK(world_alpha_mode(with_rs(9, 1), false, false) == WorldAlpha::Multiply);        // Multiplicative
    CHECK(world_alpha_mode(with_rs(9, 3), false, false) == WorldAlpha::Multiply2x);      // Multiplicative2x
    CHECK(world_alpha_mode(with_rs(2, 4), false, false) == WorldAlpha::Unmapped);        // SoftAdditive
    CHECK(world_alpha_mode(with_rs(5, 4), false, false) == WorldAlpha::Unmapped);        // Custom
    ModelMaterialCPU transClip = with_rs(5, 6);
    transClip.materialFile = 512093;   // clips: TransClipping
    CHECK(world_alpha_mode(transClip, false, false) == WorldAlpha::Blend);
    // With a render state the texture's flags do not change the blend word's mode.
    CHECK(world_alpha_mode(with_rs(9, 1), true, true, true) == WorldAlpha::Multiply);

    // No render state: a cutout whose surviving texels are all black blends.
    CHECK(world_alpha_mode(plain, true, true, true) == WorldAlpha::Blend);
    CHECK(world_alpha_mode(plain, true, false, true) == WorldAlpha::Blend);
    CHECK(world_alpha_mode(plain, false, false, true) == WorldAlpha::Opaque);   // no cutout: unchanged
    CHECK(world_alpha_mode(plain, false, true, true) == WorldAlpha::Additive);
}

CM_TEST(world_materials, dark_coverage_is_black_where_alpha_passes) {
    auto px = [](std::initializer_list<uint8_t> v) { return std::vector<uint8_t>(v); };
    // Black under alpha 200, anything under alpha < 64 (clipped away).
    CHECK(dark_coverage(px({0, 0, 0, 200, 250, 30, 30, 10, 12, 16, 3, 64})));
    CHECK_FALSE(dark_coverage(px({0, 0, 0, 200, 40, 0, 0, 64})));   // a coloured texel survives
    CHECK_FALSE(dark_coverage(px({0, 0, 0, 10, 0, 0, 0, 63})));      // nothing survives
    CHECK_FALSE(dark_coverage(px({})));
}

CM_TEST(world_materials, prop_materials_pick_uv_and_fileid) {
    ModelPreview m;
    m.textures.resize(1);
    m.textures[0].fileId = 77;
    m.materials.resize(4);
    m.materials[0].diffuseTex = 0;
    m.materials[0].diffuseUv = 0;
    m.materials[1].diffuseTex = 0;
    m.materials[1].diffuseUv = 1;
    m.materials[2].diffuseTex = 0;
    m.materials[2].diffuseUv = 2;
    m.materials[3].diffuseTex = -1;
    const std::vector<PropMaterial> p = prop_materials(m);
    CHECK_EQ(p.size(), size_t(4));
    if (p.size() != 4) return;
    CHECK(p[0].textured);
    CHECK_EQ(p[0].diffuseFileId, 77u);
    CHECK_EQ(int(p[0].uvSet), 0);
    CHECK(p[1].textured);
    CHECK_EQ(p[1].diffuseFileId, 77u);
    CHECK_EQ(int(p[1].uvSet), 1);
    CHECK_FALSE(p[2].textured);
    CHECK_FALSE(p[3].textured);
    CHECK_EQ(p[0].scroll, -1);
}

CM_TEST(world_materials, blend_back_to_front) {
    CHECK(blend_back_to_front({10, 30, 20}) == (std::vector<size_t>{1, 2, 0}));
    CHECK(blend_back_to_front({5, 5}) == (std::vector<size_t>{0, 1}));
    CHECK(blend_back_to_front({}).empty());
}

namespace {

/// A cube (half-size 50) split into two meshes of three faces each: mesh 0
/// uses material 0 (diffuse 501), mesh 1 material 1 (diffuse 502), both UV0.
std::shared_ptr<const ModelPreview> split_cube() {
    auto mp = std::make_shared<ModelPreview>();
    const float h = 50;
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    mp->meshes.resize(2);
    for (int f = 0; f < 6; ++f) {
        ModelMeshCPU& m = mp->meshes[static_cast<size_t>(f % 2)];
        const int a = (f / 2 + 1) % 3, b = (f / 2 + 2) % 3;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int c = 0; c < 4; ++c) {
            GVertex v{};
            float p[3] = {n[f][0] * h, n[f][1] * h, n[f][2] * h};
            p[a] = (c & 1) ? h : -h;
            p[b] = (c & 2) ? h : -h;
            v.px = p[0]; v.py = p[1]; v.pz = p[2];
            v.nx = n[f][0]; v.ny = n[f][1]; v.nz = n[f][2];
            v.u = (c & 1) ? 1.0f : 0.0f;
            v.v = (c & 2) ? 1.0f : 0.0f;
            m.vertices.push_back(v);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
    }
    for (size_t k = 0; k < 2; ++k) {
        mp->meshes[k].materialIndex = static_cast<uint32_t>(k);
        mp->meshes[k].vertexCount = static_cast<uint32_t>(mp->meshes[k].vertices.size());
    }
    mp->textures.resize(2);
    mp->textures[0].fileId = 501;
    mp->textures[1].fileId = 502;
    mp->materials.resize(2);
    for (size_t k = 0; k < 2; ++k) {
        mp->materials[k].index = static_cast<uint32_t>(k);
        mp->materials[k].diffuseTex = static_cast<int>(k);
    }
    mp->radius = h * std::sqrt(3.0f);
    return mp;
}

/// One split_cube at (0, 0, -500) (up = -Z), no terrain.
castlemist::world::WorldScene cube_scene() {
    castlemist::world::WorldScene s;
    s.models.push_back({4321});
    castlemist::world::PropInstance p;
    p.model = 0;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[14] = -500;
    s.props.push_back(p);
    return s;
}

/// From the west, south and a little above, looking at the cube.
WorldCamera cube_camera() {
    WorldCamera c;
    c.pos[0] = -300; c.pos[1] = -120; c.pos[2] = -620;
    c.fwd[0] = 300; c.fwd[1] = 120; c.fwd[2] = 120;
    c.farDist = 5000;
    return c;
}

/// Opaque 4x4 diffuse textures 501 (orange) and 502 (blue).
std::vector<std::shared_ptr<const CappedTexture>> cube_textures() {
    std::vector<std::shared_ptr<const CappedTexture>> v;
    v.push_back(image(501, 4, 4, [](int, int, uint8_t* o) { o[0] = 230; o[1] = 120; o[2] = 20; o[3] = 255; }));
    v.push_back(image(502, 4, 4, [](int, int, uint8_t* o) { o[0] = 20; o[1] = 60; o[2] = 220; o[3] = 255; }));
    return v;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::vector<uint8_t> b;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return b;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    return b;
}

std::string temp_path(const char* name) {
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    return std::string(tmp) + name;
}

} // namespace

CM_TEST(world_materials, textured_props_draw_per_submesh) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(cube_scene());
    v.add_models({{0u, split_cube()}});
    CHECK_EQ(v.stats().modelsLoaded, 1);
    const WorldCamera cam = cube_camera();
    v.render(cam);
    CHECK_FALSE(v.device_lost());
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().draws, 2);   // one bucket, two sub-ranges
    CHECK_EQ(v.stats().materialsUntextured, 2);

    v.add_textures(cube_textures());
    CHECK_EQ(v.stats().textures, 2);
    v.render(cam);
    CHECK_EQ(v.stats().visible, 1);
    CHECK_EQ(v.stats().draws, 2);
    CHECK_EQ(v.stats().materialsUntextured, 0);

    // A failed texture draws its sub-range in the AO look.
    HWND wnd2 = hidden_window(160, 120);
    CHECK(wnd2 != nullptr);
    Closer closer2{wnd2};
    WorldView v2;
    RECREATE_VIEW(v2, wnd2);
    v2.set_world(cube_scene());
    v2.add_models({{0u, split_cube()}});
    std::vector<std::shared_ptr<const CappedTexture>> tex = cube_textures();
    auto bad = std::make_shared<CappedTexture>();
    bad->fileId = 502;   // empty mips: the decode failed
    tex[1] = bad;
    v2.add_textures(tex);
    CHECK_EQ(v2.stats().texturesFailed, 1);
    v2.render(cam);
    CHECK_EQ(v2.stats().draws, 2);
    CHECK_EQ(v2.stats().materialsUntextured, 1);
}

CM_TEST(world_materials, dark_decal_blends_not_black) {
    // Ruling P7: Queensdale's AMAT 58246 decals (rgb 0 under a soft alpha,
    // hasCutout) drew as solid black splats when clipped.
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(cube_scene());
    v.add_models({{0u, split_cube()}});
    std::vector<std::shared_ptr<const CappedTexture>> tex = cube_textures();
    // 502 (the faces the camera sees): black, alpha 96 on the left half, 0 on the right.
    auto decal = std::make_shared<CappedTexture>(*image(502, 4, 4, [](int x, int, uint8_t* o) {
        o[0] = o[1] = o[2] = 0;
        o[3] = x < 2 ? 96 : 0;
    }));
    decal->hasCutout = true;
    tex[1] = decal;
    v.add_textures(tex);
    const WorldCamera cam = cube_camera();
    v.render(cam);
    CHECK_EQ(v.stats().draws, 2);
    CHECK_EQ(v.stats().materialsUntextured, 0);
    const std::string path = temp_path("cm_wm_dark_decal.bmp");
    CHECK(v.save_screenshot(path.c_str()));
    const std::vector<uint8_t> bmp = read_file(path);
    CHECK(bmp.size() > 54);
    // Clipped, the decal's texels are rgb 0 at full coverage: pure black.
    // Blended, it darkens the cube's far (orange) faces behind it.
    long black = 0, cube = 0;
    for (size_t i = 54; i + 2 < bmp.size(); i += 3) {
        const int b = bmp[i], g = bmp[i + 1], r = bmp[i + 2];
        if (r + g + b < 6) ++black;
        if (std::abs(r - 26) + std::abs(g - 28) + std::abs(b - 33) > 6) ++cube;   // not the clear colour
    }
    std::printf("    dark_decal_blends_not_black: %ld black px, %ld cube px\n", black, cube);
    CHECK_EQ(black, 0L);
    CHECK(cube > 100);
}

CM_TEST(world_materials, geometry_shading_is_subproject2_look) {
    HWND wa = hidden_window(160, 120);
    HWND wb = hidden_window(160, 120);
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } ca{wa}, cb{wb};
    if (!wa || !wb) SKIP_NO_DEVICE("no window");
    WorldView a, b;
    CREATE_VIEW_OR_SKIP(a, wa);
    RECREATE_VIEW(b, wb);
    const WorldCamera cam = cube_camera();

    a.set_world(cube_scene());
    a.add_models({{0u, split_cube()}});
    a.add_textures(cube_textures());
    a.set_shading(WorldShading::Geometry);
    a.render(cam);
    const std::string pa = temp_path("cm_wm_geometry_a.bmp");
    CHECK(a.save_screenshot(pa.c_str()));

    b.set_world(cube_scene());   // Materials, but no textures: every sub-range in the AO look
    b.add_models({{0u, split_cube()}});
    b.render(cam);
    CHECK_EQ(b.stats().materialsUntextured, 2);
    const std::string pb = temp_path("cm_wm_geometry_b.bmp");
    CHECK(b.save_screenshot(pb.c_str()));

    a.set_shading(WorldShading::Materials);
    a.render(cam);
    CHECK_EQ(a.stats().materialsUntextured, 0);
    const std::string pm = temp_path("cm_wm_materials_a.bmp");
    CHECK(a.save_screenshot(pm.c_str()));

    const std::vector<uint8_t> ia = read_file(pa), ib = read_file(pb), im = read_file(pm);
    CHECK(!ia.empty());
    CHECK(ia == ib);
    CHECK(ia.size() == im.size());
    CHECK(ia != im);
}

CM_TEST(world_materials, scroll_offset_is_frac) {
    ModelTexTransformCPU t;
    t.columns = t.rows = t.count = 1;
    float o[2];
    t.scroll[0] = 0; t.scroll[1] = 0.2f;
    uv_scroll_offset(t, 2.5, 1.0f, o);
    CHECK(std::fabs(o[0]) < 1e-5f && std::fabs(o[1] - 0.5f) < 1e-5f);
    uv_scroll_offset(t, 6.0, 1.0f, o);
    CHECK(std::fabs(o[1] - 0.2f) < 1e-5f);
    t.scroll[1] = -0.1f;
    uv_scroll_offset(t, 1.0, 1.0f, o);
    CHECK(std::fabs(o[1] - 0.9f) < 1e-5f);
    t.scroll[1] = 0.2f;
    uv_scroll_offset(t, 2.5, 2.0f, o);
    CHECK(std::fabs(o[1] - 0.25f) < 1e-5f);
}

CM_TEST(world_materials, only_scroll_only_entries_animate) {
    ModelTexTransformCPU t;
    t.uvIndex = 1; t.columns = t.rows = t.count = 1;
    t.scroll[1] = 0.2f;
    CHECK(tex_transform_animates(t));
    ModelTexTransformCPU a = t; a.columns = 2;
    CHECK(!tex_transform_animates(a));
    a = t; a.count = 0;
    CHECK(!tex_transform_animates(a));
    a = t; a.scale[0] = a.scale[1] = 1;
    CHECK(!tex_transform_animates(a));
    a = t; a.rotate = 0.1f;
    CHECK(!tex_transform_animates(a));
    a = t; a.scroll[0] = a.scroll[1] = 0;   // nothing scrolls: not an animating entry
    CHECK(!tex_transform_animates(a));
}

CM_TEST(world_materials, scroll_entry_matches_diffuse_uv) {
    ModelPreview m;
    m.textures.resize(1);
    m.textures[0].fileId = 7;
    m.materials.resize(1);
    ModelMaterialCPU& mat = m.materials[0];
    mat.diffuseTex = 0;
    mat.diffuseUv = 0;
    ModelTexTransformCPU e;
    e.columns = e.rows = e.count = 1;
    e.scroll[1] = 0.2f;
    e.uvIndex = 1; mat.texTransforms.push_back(e);
    e.uvIndex = 0; mat.texTransforms.push_back(e);
    const std::vector<PropMaterial> pm = prop_materials(m);
    CHECK_EQ(pm[0].scroll, 1);
    CHECK_EQ(pm[0].motion.scroll[1], 0.2f);
}

// The game's own formula (gw2-proofs-maps.md section 3), by hand for each part.
CM_TEST(world_materials, tex_transform_rows_as_the_game) {
    const auto rows = [](const ModelTexTransformCPU& t, double s) {
        std::array<float, 6> m{};
        tex_transform_rows(t, s, m.data());
        return m;
    };
    const auto same = [](const std::array<float, 6>& a, const std::array<float, 6>& b) {
        for (int i = 0; i < 6; ++i)
            if (std::fabs(a[i] - b[i]) > 1e-4f) return false;
        return true;
    };
    ModelTexTransformCPU t;
    t.columns = t.rows = t.count = 1;
    CHECK_FALSE(tex_transform_moves(t));
    t.scroll[0] = 0.25f;
    CHECK(tex_transform_moves(t));
    CHECK((same(rows(t, 6), {1, 0, 0.5f, 0, 1, 0})));
    t.scrollFreq[0] = 2;                               // a swing
    CHECK((same(rows(t, 1), {1, 0, 0.25f * std::sin(2.0f), 0, 1, 0})));
    ModelTexTransformCPU book;                         // 4 x 2 pictures, 7 used, 10 a second
    book.columns = 4; book.rows = 2; book.count = 7; book.fps = 10;
    CHECK((same(rows(book, 0.55), {1, 0, 0.25f, 0, 1, 0.5f})));
    CHECK((same(rows(book, 0.75), {1, 0, 0, 0, 1, 0})));  // frame 7 is frame 0
    ModelTexTransformCPU turn;                         // a quarter turn about the middle
    turn.columns = turn.rows = turn.count = 1; turn.rotate = 1.57079633f;
    CHECK((same(rows(turn, 1), {0, -1, 1, 1, 0, 0})));
    ModelTexTransformCPU grow;
    grow.columns = grow.rows = grow.count = 1; grow.scale[0] = 0.5f; grow.scaleFreq[0] = 1.57079633f;
    CHECK((same(rows(grow, 1), {1.5f, 0, -0.25f, 0, 1, 0})));
    ModelTexTransformCPU range;                        // flag 4: from 0.5 to 1.5 wide, scrolling
    range.columns = range.rows = range.count = 1; range.flags = 4;
    range.scroll[1] = 0.1f; range.scaleFreq[0] = 0.5f; range.scaleFreq[1] = 1.5f;
    range.scrollFreq[0] = range.scrollFreq[1] = 0.25f;  // an empty range leaves the height alone
    CHECK((same(rows(range, 12), {1.5f, 0, -0.25f, 0, 1, 0.2f})));
    range.flags = 12;                                   // with 8 it goes there and back, and an empty range holds
    range.scale[0] = 0.25f;
    CHECK((same(rows(range, 4), {1.0f, 0, 0, 0, 0.25f, 0.375f + 0.4f})));
}

CM_TEST(world_materials, setting_warnings_name_dark_decal_rule) {
    bool found = false;
    for (const std::string& l : material_setting_warnings(WorldMaterialSettings{}))
        found = found || (l.find("dark decals") != std::string::npos && l.find("58246") != std::string::npos &&
                          l.find("castlemist's choice") != std::string::npos &&
                          l.find("research note") != std::string::npos && l.find("\xc2\xa7" "3") == std::string::npos);
    CHECK(found);
}

CM_TEST(world_materials, setting_warnings_name_water_alpha) {
    bool found = false;
    for (const std::string& l : material_setting_warnings(WorldMaterialSettings{}))
        found = found || (l.find("water alpha") != std::string::npos && l.find("0.45") != std::string::npos &&
                          l.find("castlemist's choice") != std::string::npos);
    CHECK(found);
}

CM_TEST(world_view, motion_off_freezes_time) {
    HWND wnd = hidden_window(64, 64);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    CHECK(v.motion());
    v.set_time(2.5);
    v.set_motion(false);
    CHECK_EQ(v.time(), 2.5);   // frozen where it was, not rewound to 0
    CHECK(!v.animating());
    v.set_motion(true);
    CHECK_EQ(v.time(), 2.5);   // resumes from there
    v.set_time(3.0);
    CHECK_EQ(v.time(), 3.0);
}

// ---------------------------------------------------------------------------
// Task 12: skinned props (spec SkinnedPropPass, note §5)
// ---------------------------------------------------------------------------

namespace {

/// Two joints: a root at the origin and a child at (0, 0, 10) whose
/// InverseWorld translates by -10 (row-vector, translation in the last row).
void two_joints(std::vector<ModelJoint>& j) {
    j.resize(2);
    j[1].parent = 0;
    j[1].pos[2] = 10;
    j[1].localPos[2] = 10;
    j[1].invWorld[14] = -10;
    j[0].name = "root";
    j[1].name = "child";
}

/// PoseRig over @p j with @p a, as add_models builds it.
PoseRig rig_of(const std::vector<ModelJoint>& j, const castlemist::granny::Anim& a) {
    PoseRig rig;
    for (const ModelJoint& b : j)
        rig.bones.push_back({b.name.c_str(), b.parent, b.localPos, b.localQuat, b.localScale, b.invWorld});
    rig.clip = &a;
    rig.trackByName = castlemist::granny::trackIndexByName(a);
    return rig;
}

/// The child's position: (0, 0, 10) before t = 0.5, (0, 3000, 10) after
/// (degree 0: held from each knot).
castlemist::granny::Track jump_track() {
    castlemist::granny::Track t;
    t.name = "child";
    t.pos.fmt = castlemist::granny::F_Constant32f;
    t.pos.degree = 0;
    t.pos.dim = 3;
    t.pos.knots = {0.0f, 0.5f};
    t.pos.controls = {0, 0, 10, 0, 3000, 10};
    return t;
}

/// split_cube rigid-bound to joint 1 (weight 1, model_preview.cpp:329-333),
/// @p joints joints (two_joints, then identity roots), clip "on" (463) of
/// duration 1 with the child's track @p track (none when null).
std::shared_ptr<const ModelPreview> rigged_cube(size_t joints, const castlemist::granny::Track* track = nullptr) {
    auto mp = std::make_shared<ModelPreview>(*split_cube());
    two_joints(mp->joints);
    for (size_t k = 2; k < joints; ++k) {
        ModelJoint e;
        e.name = "extra" + std::to_string(k);
        mp->joints.push_back(e);
    }
    for (ModelMeshCPU& m : mp->meshes) {
        m.hasSkin = true;
        for (GVertex& g : m.vertices) {
            g.bidx[0] = 1; g.bidx[1] = g.bidx[2] = g.bidx[3] = 0;
            g.bwt[0] = 1; g.bwt[1] = g.bwt[2] = g.bwt[3] = 0;
        }
    }
    castlemist::granny::Anim a;
    a.valid = true;
    a.name = "on";
    a.duration = 1;
    if (track) a.tracks.push_back(*track);
    mp->animClips = {a};
    mp->animClipTokens = {463};
    return mp;
}

WorldModelLoad skinned_load(std::shared_ptr<const ModelPreview> p) {
    auto prep = prepare_world_model_shared(*p, true);
    return WorldModelLoad(0u, std::move(p), std::move(prep));
}

/// Pixels of @p bmp (a save_screenshot BMP) that are not the clear colour.
long non_clear(const std::vector<uint8_t>& bmp) {
    long n = 0;
    for (size_t i = 54; i + 2 < bmp.size(); i += 3) {
        const int b = bmp[i], g = bmp[i + 1], r = bmp[i + 2];
        if (std::abs(r - 26) + std::abs(g - 28) + std::abs(b - 33) > 6) ++n;
    }
    return n;
}

} // namespace

CM_TEST(world_materials, pose_palette_bind_is_identity) {
    std::vector<ModelJoint> j;
    two_joints(j);
    castlemist::granny::Anim a;
    a.valid = true;
    a.duration = 1;
    const PoseRig rig = rig_of(j, a);
    std::vector<float> pal;
    pose_palette(rig, 0.3, pal);
    CHECK_EQ(pal.size(), size_t{32});
    for (size_t b = 0; b < 2 && pal.size() == 32; ++b)
        for (int k = 0; k < 16; ++k) CHECK_NEAR(pal[b * 16 + k], (k % 5 == 0) ? 1.0f : 0.0f, 1e-5f);
}

CM_TEST(world_materials, pose_palette_zero_duration_no_nan) {
    std::vector<ModelJoint> j;
    two_joints(j);
    castlemist::granny::Anim a;
    a.valid = true;
    a.duration = 0;
    a.tracks.push_back(jump_track());
    const PoseRig rig = rig_of(j, a);
    std::vector<float> pal;
    pose_palette(rig, 7.3, pal);
    CHECK_EQ(pal.size(), size_t{32});
    for (float f : pal) CHECK(std::isfinite(f));
}

CM_TEST(world_materials, clip_time_wraps) {
    CHECK_NEAR(clip_time(2.5, 1.0f), 0.5, 1e-9);
    CHECK_EQ(clip_time(3.0, 0.0f), 0.0);
    CHECK_EQ(clip_time(0.0, 2.0f), 0.0);
    CHECK_NEAR(clip_time(-0.25, 1.0f), 0.75, 1e-9);
    CHECK_EQ(clip_time(std::nan(""), 1.0f), 0.0);
}

CM_TEST(world_materials, decode_failed_clip_is_not_a_miss) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = cube_scene();
    s.props[0].animSequence = 463;   // a clip the model has but that failed to decode
    s.props.push_back(s.props[0]);
    s.props[1].animSequence = 6351;  // a clip the model does not have at all
    s.props[1].world[13] = 300;
    v.set_world(s);
    auto mp = std::const_pointer_cast<ModelPreview>(rigged_cube(2));
    mp->animationTokens = {463};
    mp->animClips.clear();
    mp->animClipTokens.clear();
    v.add_models({skinned_load(mp)});
    CHECK_EQ(v.stats().animated, 0);
    CHECK_EQ(v.stats().unresolvedClips, 2);
    CHECK_EQ(v.stats().clipsFailedDecode, 1);
    bool failed = false, miss = false;
    for (const std::string& l : v.warnings()) {
        failed = failed || (l.find("1 animated placements name a clip that failed to decode") != std::string::npos);
        miss = miss || (l.find("1 animated placements name no clip") != std::string::npos);
    }
    CHECK(failed);
    CHECK(miss);
}

CM_TEST(world_materials, animated_instances_counted) {
    for (const size_t joints : {size_t{2}, size_t{300}, size_t{kSkinMaxJoints + 1}}) {   // the last cannot be posed
        HWND wnd = hidden_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        castlemist::world::WorldScene s = cube_scene();
        s.props[0].animSequence = 463;    // "on": the model's clip
        s.props.push_back(s.props[0]);
        s.props[1].animSequence = 6351;   // "off": not in the bank
        s.props[1].world[13] = 300;
        s.props.push_back(s.props[0]);
        s.props[2].animSequence = 0;      // propArray: no clip
        s.props[2].world[13] = -300;
        v.set_world(s);
        v.add_models({skinned_load(rigged_cube(joints))});
        CHECK_EQ(v.stats().modelsLoaded, 1);
        v.render(cube_camera());
        CHECK_FALSE(v.device_lost());
        bool warned = false;
        for (const std::string& l : v.warnings())
            warned = warned || l.find("1 animated placement") != std::string::npos;
        CHECK(warned);
        WorldCamera cam = cube_camera();
        int rect[4] = {0, 0, 0, 0};
        if (joints <= kSkinMaxJoints) {
            CHECK_EQ(v.stats().animated, 1);
            CHECK_EQ(v.stats().unresolvedClips, 1);
            CHECK(v.animating());
            CHECK(v.focus_animated(cam));
            // 4x the padded radius (1.5 x 50 sqrt 3) back along the view direction from the cube's centre.
            const float dx = cam.pos[0], dy = cam.pos[1], dz = cam.pos[2] + 500;
            CHECK_NEAR(std::sqrt(dx * dx + dy * dy + dz * dz), 4.0f * 1.5f * 50.0f * std::sqrt(3.0f), 0.5f);
            CHECK(v.animated_screen_rect(cam, rect));
            CHECK(rect[2] > rect[0] && rect[3] > rect[1]);
            v.set_motion(false);
            CHECK_FALSE(v.animating());
        } else {
            CHECK_EQ(v.stats().animated, 0);
            CHECK_EQ(v.stats().unresolvedClips, 2);
            CHECK_FALSE(v.animating());
            CHECK_FALSE(v.focus_animated(cam));
            CHECK_FALSE(v.animated_screen_rect(cam, rect));
        }
    }
}

CM_TEST(world_materials, skinned_prop_follows_its_clip) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = cube_scene();
    s.props[0].animSequence = 463;
    v.set_world(s);
    const castlemist::granny::Track jump = jump_track();
    v.add_models({skinned_load(rigged_cube(2, &jump))});
    CHECK_EQ(v.stats().animated, 1);
    const WorldCamera cam = cube_camera();
    auto shot = [&](const char* name) {
        v.render(cam);
        const std::string p = temp_path(name);
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };
    v.set_time(0.1);   // bind pose: the cube where it stands
    const std::vector<uint8_t> bind = shot("cm_wm_skin_bind.bmp");
    v.set_time(1.7);   // wraps to 0.7: the child has jumped 3000 along +Y, out of view
    const std::vector<uint8_t> moved = shot("cm_wm_skin_moved.bmp");
    v.set_time(0.1);
    v.set_motion(false);   // frozen at the time it had: bind pose again
    const std::vector<uint8_t> frozen = shot("cm_wm_skin_frozen.bmp");
    v.set_motion(true);
    v.set_shading(WorldShading::Geometry);   // Geometry draws everything static
    const std::vector<uint8_t> geo = shot("cm_wm_skin_geometry.bmp");
    std::printf("    skinned_prop_follows_its_clip: bind %ld, moved %ld, frozen %ld, geometry %ld px\n",
                non_clear(bind), non_clear(moved), non_clear(frozen), non_clear(geo));
    CHECK(non_clear(bind) > 100);
    CHECK_EQ(non_clear(moved), 0L);
    CHECK(bind == frozen);
    CHECK(non_clear(geo) > 100);

    // Textured: kPropSkinned's PSMain, one draw per sub-range, same motion.
    v.set_shading(WorldShading::Materials);
    v.add_textures(cube_textures());
    v.set_time(0.1);
    const long texBind = non_clear(shot("cm_wm_skin_tex_bind.bmp"));
    CHECK_EQ(v.stats().draws, 2);
    CHECK_EQ(v.stats().materialsUntextured, 0);
    v.set_time(0.7);
    const long texMoved = non_clear(shot("cm_wm_skin_tex_moved.bmp"));
    CHECK(texBind > 100);
    CHECK_EQ(texMoved, 0L);

    // In bind pose the skinned AO look is the static one, byte for byte.
    HWND w2 = hidden_window(160, 120);
    CHECK(w2 != nullptr);
    Closer c2{w2};
    WorldView st;
    RECREATE_VIEW(st, w2);
    st.set_world(cube_scene());
    st.add_models({{0u, split_cube()}});
    st.render(cam);
    const std::string ps = temp_path("cm_wm_skin_static.bmp");
    CHECK(st.save_screenshot(ps.c_str()));
    CHECK(read_file(ps) == bind);
}

// ---------------------------------------------------------------------------
// Task 13: water from the env preset (spec WaterPass, note §6)
// ---------------------------------------------------------------------------

CM_TEST(world_materials, water_colour_stored_order) {
    const uint8_t stored[4] = {0xA5, 0xDF, 0x5C, 0};
    float rgb[3];
    water_colour(stored, rgb);   // B, G, R (2026-10-25)
    CHECK(std::fabs(rgb[0] - 92.0f / 255.0f) < 1e-6f);
    CHECK(std::fabs(rgb[1] - 223.0f / 255.0f) < 1e-6f);
    CHECK(std::fabs(rgb[2] - 165.0f / 255.0f) < 1e-6f);
}

CM_TEST(world_materials, water_bump_uv_units) {
    float uv[2];
    water_bump_uv(1000, 0, 1, 0, 0, 0, 1000, uv);
    CHECK(std::fabs(uv[0] - 1) < 1e-5f && std::fabs(uv[1]) < 1e-5f);
    // The angle steers the movement only: 32 units a second at speed 1.
    water_bump_uv(1000, 0, 1, 0, 3.14159265f, 0, 1000, uv);
    CHECK(std::fabs(uv[0] - 1) < 1e-5f && std::fabs(uv[1]) < 1e-5f);
    water_bump_uv(1000, 0, 1, 0.5f, 0, 2, 1000, uv);
    CHECK(std::fabs(uv[0] - 1.032f) < 1e-5f && std::fabs(uv[1]) < 1e-5f);
    water_bump_uv(1000, 0, 2, 0.5f, 3.14159265f / 2, 2, 1000, uv);
    CHECK(std::fabs(uv[0] - 2) < 1e-5f && std::fabs(uv[1] - 0.064f) < 1e-5f);
    CHECK_EQ(WorldMaterialSettings{}.waterTileUnit, 3072.0f);
}

CM_TEST(world_materials, water_bump_angle_and_strength_settings) {
    WorldMaterialSettings cfg;
    CHECK(cfg.waterBumpAngleDegrees);
    CHECK_EQ(cfg.waterBumpStrengthScale, 0.02f);
    CHECK(std::fabs(water_bump_angle(180.0f, true) - 3.14159265f) < 1e-5f);
    CHECK(std::fabs(water_bump_angle(143.324f, true) - 2.50148f) < 1e-4f);
    CHECK_EQ(water_bump_angle(1.5f, false), 1.5f);
    CHECK(std::fabs(water_bump_strength(23.7268f, 0.02f) - 0.474536f) < 1e-5f);
    CHECK_EQ(water_bump_strength(23.7268f, 0.0f), 0.0f);
    CHECK_EQ(water_bump_strength(-1.0f, 0.02f), 0.0f);   // a negative amount flips no normals
    bool scale = false, sign = false;
    for (const std::string& l : material_setting_warnings(cfg)) {
        sign = sign || (l.find("water bump: castlemist's choice") != std::string::npos &&
                        l.find("sign UNPROVEN") != std::string::npos && l.find("§" "6") != std::string::npos);
        scale = scale || (l.find("waterBumpStrengthScale = 0.02") != std::string::npos &&
                          l.find("castlemist's choice") != std::string::npos &&
                          l.find("\xc2\xa7" "6") != std::string::npos);
    }
    CHECK(scale);
    CHECK(sign);
}

CM_TEST(world_materials, water_depth_mix) {
    CHECK(std::fabs(water_depth_mix(15.66f, 0, 15.66f) - 1) < 1e-6f);
    CHECK_EQ(water_depth_mix(-5, 0, 15), 0.0f);   // terrain above the plane (up is -Z)
    CHECK(std::fabs(water_depth_mix(7.5f, 0, 15) - 0.5f) < 1e-6f);
    CHECK_EQ(water_depth_mix(30, 0, 15), 1.0f);
    CHECK_EQ(water_depth_mix(10, 0, 0), 0.0f);
    CHECK_EQ(water_depth_mix(10, 0, -1), 0.0f);
}

CM_TEST(world_view, water_preset_used_when_in_range) {
    HWND wnd = hidden_window(96, 72);
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    if (!wnd) SKIP_NO_DEVICE("no window");
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = material_scene();
    for (float& z : s.terrain.chunks[0].heights) z = 10;   // 10 below the plane at 0
    s.water.hasPlane = true;
    s.water.planeZ = 0;
    s.environment.water.resize(2);
    for (auto& w : s.environment.water) {
        const uint8_t sh[4] = {0xA5, 0xDF, 0x5C, 0}, dp[4] = {0x36, 0x4F, 0x21, 0};
        std::copy(sh, sh + 4, w.surfaceShallowColor);
        std::copy(dp, dp + 4, w.surfaceDeepColor);
        w.depthAttenuation = 15.66f;
        w.surfaceFresnel = 3.89f;
        w.bumpTile[0] = 5.01f; w.bumpTile[1] = 13.66f;
        w.bumpSpeed[0] = 1.31f; w.bumpSpeed[1] = 0.64f;
        w.textureFileIds = {0, 186359};
    }
    WorldCamera cam;
    cam.pos[0] = 800; cam.pos[1] = 800; cam.pos[2] = -900;
    cam.fwd[0] = 0; cam.fwd[1] = 0.2f; cam.fwd[2] = 1;
    cam.up[0] = 0; cam.up[1] = -1; cam.up[2] = 0;
    cam.farDist = 5000;
    auto no_preset_warning = [&] {
        for (const std::string& l : v.warnings())
            if (l.find("water: no preset for lighting preset") != std::string::npos &&
                l.find("note \xc2\xa7" "6") != std::string::npos)
                return true;
        return false;
    };

    s.environment.light.presetIndex = 1;
    v.set_world(s);
    v.set_time(1.5);
    v.render(cam);
    CHECK(v.stats().waterPreset);
    CHECK(!no_preset_warning());
    CHECK(v.animating());
    const std::string pp = temp_path("cm_wm_water_preset.bmp");
    CHECK(v.save_screenshot(pp.c_str()));

    s.environment.light.presetIndex = 5;
    v.set_world(s);
    v.render(cam);
    CHECK(!v.stats().waterPreset);
    CHECK(no_preset_warning());
    const std::string pf = temp_path("cm_wm_water_flat.bmp");
    CHECK(v.save_screenshot(pf.c_str()));
    const std::vector<uint8_t> ip = read_file(pp), ifl = read_file(pf);
    CHECK(!ip.empty() && ip.size() == ifl.size());
    CHECK(ip != ifl);

    // Geometry keeps the flat sub-project 2 water even with a preset.
    s.environment.light.presetIndex = 1;
    v.set_world(s);
    v.set_shading(WorldShading::Geometry);
    v.render(cam);
    const std::string pg = temp_path("cm_wm_water_geometry.bmp");
    CHECK(v.save_screenshot(pg.c_str()));
    WorldView f;
    HWND wf = hidden_window(96, 72);
    struct Closer2 { HWND h; ~Closer2() { if (h) DestroyWindow(h); } } cf{wf};
    RECREATE_VIEW(f, wf);
    castlemist::world::WorldScene flat = s;
    flat.environment.water.clear();
    f.set_world(flat);
    f.set_shading(WorldShading::Geometry);
    f.render(cam);
    const std::string pg2 = temp_path("cm_wm_water_geometry_ref.bmp");
    CHECK(f.save_screenshot(pg2.c_str()));
    CHECK(read_file(pg) == read_file(pg2));
}

namespace {

/// cube_scene's split_cube as a zone Collider instance instead of a prop: one
/// type-3 layer with fadeRange [n, f].
castlemist::world::WorldScene zone_cube_scene(float n, float f) {
    castlemist::world::WorldScene s;
    s.models.push_back({4321});
    castlemist::world::ZoneLayer L;
    L.type = 3;
    L.fadeRange[0] = n; L.fadeRange[1] = f;
    s.zones.present = true;
    s.zones.layers.push_back(L);
    castlemist::world::ZoneInstance z;
    z.model = 0;
    z.layer = 0;
    z.world[0] = z.world[5] = z.world[10] = z.world[15] = 1;
    z.world[14] = -500;
    s.zones.instances.push_back(z);
    return s;
}

} // namespace

// Spec D6 "Draw": textured foliage takes the material pass per sub-range,
// and the screen door drops about half its pixels at fade 0.5.
CM_TEST(world_materials, textured_foliage_draws_and_dithers) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    const WorldCamera cam = cube_camera();
    const float d = std::sqrt(300.0f * 300.0f + 120.0f * 120.0f + 120.0f * 120.0f);   // camera to the cube centre
    v.set_world(zone_cube_scene(d + 1000, d + 2000));
    v.add_models({{0u, split_cube()}});
    v.add_textures(cube_textures());
    v.render(cam);
    CHECK_EQ(v.stats().foliageVisible, 1);
    CHECK_EQ(v.stats().foliageDraws, 2);   // one bucket, two textured sub-ranges
    CHECK_EQ(v.stats().materialsUntextured, 0);
    const std::string full = temp_path("cm_wm_foliage_full.bmp");
    CHECK(v.save_screenshot(full.c_str()));

    // fade 0.5: a reach of d + 250 (whole to d - 250), with the quality factor undone.
    v.set_foliage_distance_scale(1.0f / v.foliage_fade_quality_scale());
    v.set_world(zone_cube_scene(d - 1000, d + 250));
    v.add_models({{0u, split_cube()}});
    v.add_textures(cube_textures());
    v.render(cam);
    CHECK_EQ(v.stats().foliageVisible, 1);
    const std::string half = temp_path("cm_wm_foliage_half.bmp");
    CHECK(v.save_screenshot(half.c_str()));

    // The same cube as a prop draws byte-identical pixels (the foliage PS is kPropMat's).
    v.set_world(cube_scene());
    v.add_models({{0u, split_cube()}});
    v.add_textures(cube_textures());
    v.render(cam);
    CHECK_EQ(v.stats().foliageVisible, 0);
    const std::string prop = temp_path("cm_wm_foliage_prop.bmp");
    CHECK(v.save_screenshot(prop.c_str()));

    const std::vector<uint8_t> bf = read_file(full), bh = read_file(half);
    const long nf = non_clear(bf), nh = non_clear(bh);
    std::printf("      textured foliage: %ld px, half faded %ld px\n", nf, nh);
    CHECK(nf > 500);
    CHECK(bf == read_file(prop));
    CHECK(nh > nf * 3 / 10);
    CHECK(nh < nf * 7 / 10);
}

// The zone layer's colour (world/zone_tint.h) multiplies the texture of the
// materials the model load names, and only those; a layer whose own material
// takes the colour gives it to every material.
CM_TEST(world_materials, textured_foliage_takes_the_plant_colour) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    const WorldCamera cam = cube_camera();
    auto shot = [&](bool flag, std::vector<uint8_t> tinted, int layerMaterial) {
        castlemist::world::WorldScene s = zone_cube_scene(2000, 3000);
        castlemist::world::ZoneLayer& L = s.zones.layers[0];
        L.layerFlags = flag ? castlemist::world::kZoneLayerTinted : 0;
        L.materialTakesColor = layerMaterial;
        L.hslRanges[0][0] = L.hslRanges[0][1] = 0;      // a dark grey: half the plain look before gamma
        L.hslRanges[1][0] = L.hslRanges[1][1] = 0;
        L.hslRanges[2][0] = L.hslRanges[2][1] = 0.25f;
        castlemist::world::ZonePlacement p;
        p.layer = 0;
        p.flag = layerMaterial >= 0 ? 0x11 : 0x10;
        s.zones.placements.push_back(p);
        s.zones.instances[0].placement = 0;
        v.set_world(s);
        WorldModelLoad l = skinned_load(split_cube());
        l.tinted = std::move(tinted);
        v.add_models({l});
        v.add_textures(cube_textures());
        v.render(cam);
        const std::string f = temp_path("cm_wm_foliage_tint.bmp");
        v.save_screenshot(f.c_str());
        const std::vector<uint8_t> b = read_file(f);
        long sum = 0;
        for (size_t i = 54; i < b.size(); ++i) sum += b[i];
        return std::pair{b, sum};
    };
    const auto plain = shot(false, {1, 1}, -1);
    CHECK(!plain.first.empty());
    CHECK(shot(true, {}, -1).first == plain.first);        // no material of it reads the colour
    CHECK(shot(true, {0, 0}, -1).first == plain.first);
    const auto all = shot(true, {1, 1}, -1);
    const auto one = shot(true, {1, 0}, -1);
    CHECK(shot(true, {0, 1}, -1).first == all.first);
    std::printf("      brightness: plain %ld, one material %ld, both %ld\n", plain.second, one.second, all.second);
    CHECK(all.second < plain.second);
    CHECK(one.first == plain.first);                       // the camera sees material 1's faces only
    CHECK(shot(true, {0, 0}, 1).first == all.first);       // the layer's own material reads it
    CHECK(shot(true, {1, 1}, 0).first == plain.first);     // ... or does not
}

// ---------------------------------------------------------------------------
// In-game: animated props on their game shaders (map-game-look-plan.md §8).
// A synthetic skinned VS laid out like the client's variant 1 (AMAT 75863's
// VS 9): grbones at byte 368 (from the uniform table) as 1020 float4s,
// BLENDINDICES uint4 times 4 rows, rows 0..2 dotted with (POSITION, 1) and
// weighted by BLENDWEIGHT, then ViewProjection.
// ---------------------------------------------------------------------------

namespace {

std::vector<uint8_t> compile_hlsl(const char* src, const char* entry, const char* target) {
    ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const uint8_t* q = static_cast<const uint8_t*>(b->GetBufferPointer());
    return std::vector<uint8_t>(q, q + b->GetBufferSize());
}

const char* const kSkinVS =
    "cbuffer U : register(b0) { float4x4 ViewProjection; float4 pad[19]; float4 grbones[1020]; };\n"
    "float4 VSMain(float3 p : POSITION, uint4 bi : BLENDINDICES, float4 bw : BLENDWEIGHT) : SV_Position {\n"
    "  float4 v = float4(p, 1.0); float3 w = 0;\n"
    "  [unroll] for (int k = 0; k < 4; ++k) { uint b = bi[k] << 2;\n"
    "    w += bw[k] * float3(dot(grbones[b], v), dot(grbones[b + 1], v), dot(grbones[b + 2], v)); }\n"
    "  return mul(float4(w, 1.0), ViewProjection); }\n";
const char* const kPlainVS =
    "cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n";
const char* const kRedPS = "float4 PSMain(float4 pos : SV_Position) : SV_Target { return float4(1, 0, 0, 1); }\n";
const char* const kGreenPS = "float4 PSMain(float4 pos : SV_Position) : SV_Target { return float4(0, 1, 0, 1); }\n";

enum class SkinFeed { Good, Broken, None };

/// rigged_cube with the jump: mesh 1 (the faces cube_camera sees) Smooth (FVF
/// weights and groups) on a red game material whose skinned feed is @p feed,
/// mesh 0 Rigid on a green one.
std::shared_ptr<const ModelPreview> game_rigged_cube(SkinFeed feed) {
    const castlemist::granny::Track jump = jump_track();
    auto mp = std::make_shared<ModelPreview>(*rigged_cube(2, &jump));
    mp->meshes[0].fvf = 0x70081u;
    mp->meshes[1].fvf = 0x70087u;
    for (uint32_t k = 0; k < 2; ++k) {
        GameMaterial m;
        m.index = k;
        m.ok = true;
        m.vsDXBC = compile_hlsl(kPlainVS, "VSMain", "vs_5_0");
        m.psDXBC = compile_hlsl(k == 1 ? kRedPS : kGreenPS, "PSMain", "ps_5_0");
        m.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
        if (k == 1 && feed == SkinFeed::Good) m.vsSkinDXBC = compile_hlsl(kSkinVS, "VSMain", "vs_5_0");
        if (k == 1 && feed == SkinFeed::Broken) m.vsSkinDXBC = {1, 2, 3, 4};
        if (k == 1 && feed != SkinFeed::None)
            m.vsSkinUniforms = {{"ViewProjection", 4, 0, 0, 4}, {"grbones", 4, 0, 368, 1020}};
        mp->gameMaterials.push_back(std::move(m));
    }
    return mp;
}

/// Pixels of @p bmp near pure red (@p green false) or pure green.
long pure_pixels(const std::vector<uint8_t>& bmp, bool green) {
    long n = 0;
    for (size_t i = 54; i + 2 < bmp.size(); i += 3) {
        const int b = bmp[i], g = bmp[i + 1], r = bmp[i + 2];
        if (green ? (g > 200 && r < 40 && b < 40) : (r > 200 && g < 40 && b < 40)) ++n;
    }
    return n;
}

} // namespace

CM_TEST(world_materials, ingame_animated_prop_draws_on_its_skinned_game_shader) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = cube_scene();
    s.props[0].animSequence = 463;
    v.set_world(s);
    auto mp = game_rigged_cube(SkinFeed::Good);
    v.add_models({skinned_load(mp)});
    v.add_game_materials({{0u, mp}});
    v.set_shading(WorldShading::InGame);
    const WorldCamera cam = cube_camera();
    // The other side (east, north, below): the faces of the Rigid mesh 0.
    WorldCamera back = cam;
    back.pos[0] = 300; back.pos[1] = 120; back.pos[2] = -380;
    back.fwd[0] = -300; back.fwd[1] = -120; back.fwd[2] = -120;
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    auto shot = [&](const WorldCamera& c, const char* name) {
        v.render(c);
        const std::string p = temp_path(name);
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };
    v.set_time(0.1);   // bind pose: both meshes where they stand
    const std::vector<uint8_t> bindBack = shot(back, "cm_wm_game_skin_bind_back.bmp");
    const std::vector<uint8_t> bind = shot(cam, "cm_wm_game_skin_bind.bmp");
    CHECK_EQ(v.stats().shaderSkinned, 1);
    CHECK_EQ(v.stats().shaderAnimated, 0);   // none back to Materials
    CHECK_EQ(v.stats().shaderInstances, 1);
    CHECK_EQ(v.stats().shaderSkinModelsFailed, 0);
    CHECK_EQ(v.stats().shaderSkinModelsUnskinned, 0);
    v.set_time(0.7);   // the child has jumped 3000 along +Y: both meshes leave the view
    const std::vector<uint8_t> moved = shot(cam, "cm_wm_game_skin_moved.bmp");
    const std::vector<uint8_t> movedBack = shot(back, "cm_wm_game_skin_moved_back.bmp");
    std::printf("    ingame skinned: smooth (red) bind %ld moved %ld, rigid (green) bind %ld moved %ld px\n",
                pure_pixels(bind, false), pure_pixels(moved, false), pure_pixels(bindBack, true),
                pure_pixels(movedBack, true));
    CHECK(pure_pixels(bind, false) > 100);       // Smooth: the palette reached grbones
    CHECK(pure_pixels(bindBack, true) > 100);    // Rigid: the bone folded into World
    CHECK_EQ(pure_pixels(moved, false), 0L);
    CHECK_EQ(pure_pixels(movedBack, true), 0L);
    bool named = false;
    for (const std::string& w : v.warnings()) named = named || w.find("grbones") != std::string::npos;
    CHECK(named);
}

// A cube on a bone that turns to the camera looks the same from every level direction, on its game shaders
// (one Smooth, one Rigid mesh) and on the Materials pass its broken twin falls back to.
CM_TEST(world_materials, ingame_prop_turns_to_the_camera) {
    for (const SkinFeed feed : {SkinFeed::Good, SkinFeed::Broken}) {
        HWND wnd = hidden_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        v.set_world(cube_scene());   // no clip: it is posed for the turn alone
        auto mp = std::make_shared<ModelPreview>(*game_rigged_cube(feed));
        mp->joints[1].billboard = 2;
        v.add_models({skinned_load(mp)});
        v.add_game_materials({{0u, mp}});
        for (const WorldShading look : {WorldShading::InGame, WorldShading::Shader}) {
            v.set_shading(look);
            std::vector<long> seen;
            for (const float side : {0.0f, 1.0f, 2.2f, 4.0f}) {
                WorldCamera c = cube_camera();
                c.pos[0] = -300 * std::cos(side); c.pos[1] = -300 * std::sin(side); c.pos[2] = -500;
                c.fwd[0] = std::cos(side); c.fwd[1] = std::sin(side); c.fwd[2] = 0;
                v.prepare_shader(c, 0);
                v.render(c);
                const std::string p = temp_path("cm_wm_game_turns.bmp");
                CHECK(v.save_screenshot(p.c_str()));
                const std::vector<uint8_t> b = read_file(p);
                seen.push_back(feed == SkinFeed::Good ? pure_pixels(b, false) + pure_pixels(b, true) : non_clear(b));
                CHECK_EQ(v.stats().billboards, 1);
                CHECK_EQ(v.stats().shaderInstances, feed == SkinFeed::Good ? 1 : 0);
                CHECK_EQ(v.stats().shaderAnimated, feed == SkinFeed::Good ? 0 : 1);
                CHECK_EQ(v.stats().shaderSkinned, 0);   // no clip plays
            }
            std::printf("    turning cube, look %d: %ld %ld %ld %ld px\n", int(look), seen[0], seen[1], seen[2], seen[3]);
            CHECK(seen[0] > 100);
            for (const long n : seen) CHECK(std::abs(n - seen[0]) <= seen[0] / 50 + 2);
        }
    }
}

// The clip a prop plays sets its materials too: its bones went by it, its glow stayed as the file has it.
CM_TEST(world_materials, a_prop_glows_by_its_own_clip) {
    // "glow" as the material constants name it: base 23, the first letter last.
    const uint32_t glow = 0x30000000u + 6 + 23 * (10 + 23 * (13 + 23 * 20));
    CHECK_EQ(castlemist::model::decodeToken23(glow), std::string("glow"));
    for (const bool bones : {true, false}) {
        HWND wnd = hidden_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
        auto mp = std::make_shared<ModelPreview>(*game_rigged_cube(SkinFeed::Good));
        if (!bones) {
            mp->joints.clear();
            for (ModelMeshCPU& m : mp->meshes) m.hasSkin = false;
        }
        mp->materials.resize(std::max<size_t>(mp->materials.size(), 2));
        for (uint32_t k = 0; k < 2; ++k) mp->materials[k].index = k, mp->materials[k].materialId = 70 + k;
        GameMaterial& red = mp->gameMaterials[1];
        red.psDXBC = compile_hlsl("cbuffer U : register(b0) { float4 glow; };\n"
                                  "float4 PSMain(float4 pos : SV_Position) : SV_Target { return float4(glow.r, 0, 0, 1); }\n", "PSMain", "ps_5_0");
        red.psUniforms = {{"glow", 2, 1, 0, 1}};
        ModelMatConstAnimCPU k;
        k.materialId = 71;
        k.constToken = glow;
        k.hasTrack = true;
        k.curve.fmt = 1;
        k.curve.degree = 1;
        k.curve.dim = 1;
        k.curve.knots = {0, 0.4f, 1};
        k.curve.controls = {0, 1, 1};
        mp->animClipConsts = {{k}};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        castlemist::world::WorldScene s = cube_scene();
        s.props[0].animSequence = 463;
        v.set_world(s);
        v.add_models({skinned_load(mp)});
        v.add_game_materials({{0u, mp}});
        v.set_shading(WorldShading::InGame);
        const WorldCamera cam = cube_camera();
        v.prepare_shader(cam, 0);
        const auto shot = [&](double at) {
            v.set_time(at);
            v.render(cam);
            const std::string p = temp_path("cm_wm_game_glow.bmp");
            CHECK(v.save_screenshot(p.c_str()));
            return pure_pixels(read_file(p), false);
        };
        CHECK_EQ(shot(0), 0L);
        CHECK(shot(0.45) > 100);
        CHECK_EQ(shot(1.02), 0L);   // round again
        CHECK(v.animating());
        CHECK_EQ(v.stats().unresolvedClips, 0);
    }
}

CM_TEST(world_materials, ingame_animated_prop_fallbacks) {
    // A skinned feed that cannot be built: the animated instance goes back to
    // the Materials skinned pass (it still moves), counted and warned.
    {
        HWND wnd = hidden_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        castlemist::world::WorldScene s = cube_scene();
        s.props[0].animSequence = 463;
        v.set_world(s);
        auto mp = game_rigged_cube(SkinFeed::Broken);
        v.add_models({skinned_load(mp)});
        v.add_game_materials({{0u, mp}});
        v.set_shading(WorldShading::InGame);
        const WorldCamera cam = cube_camera();
        v.prepare_shader(cam, 0);
        v.set_time(0.1);
        v.render(cam);
        CHECK_EQ(v.stats().shaderSkinned, 0);
        CHECK_EQ(v.stats().shaderAnimated, 1);
        CHECK_EQ(v.stats().shaderSkinModelsFailed, 1);
        const std::string p = temp_path("cm_wm_game_skin_failed.bmp");
        CHECK(v.save_screenshot(p.c_str()));
        CHECK(non_clear(read_file(p)) > 100);   // drawn, on the Materials skinned pass
        CHECK_EQ(pure_pixels(read_file(p), false), 0L);
        bool warned = false;
        for (const std::string& w : v.warnings())
            warned = warned || w.find("1 animated placement") != std::string::npos;
        CHECK(warned);
    }
    // No variant 1 in the AMAT: the client draws the Smooth mesh unskinned with
    // variant 0, so castlemist does too (bind pose).
    {
        HWND wnd = hidden_window(160, 120);
        if (!wnd) SKIP_NO_DEVICE("no window");
        struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
        WorldView v;
        CREATE_VIEW_OR_SKIP(v, wnd);
        castlemist::world::WorldScene s = cube_scene();
        s.props[0].animSequence = 463;
        v.set_world(s);
        auto mp = game_rigged_cube(SkinFeed::None);
        v.add_models({skinned_load(mp)});
        v.add_game_materials({{0u, mp}});
        v.set_shading(WorldShading::InGame);
        const WorldCamera cam = cube_camera();
        v.prepare_shader(cam, 0);
        v.set_time(0.7);
        v.render(cam);
        CHECK_EQ(v.stats().shaderSkinned, 1);
        CHECK_EQ(v.stats().shaderSkinModelsUnskinned, 1);
        const std::string p = temp_path("cm_wm_game_skin_unskinned.bmp");
        CHECK(v.save_screenshot(p.c_str()));
        const std::vector<uint8_t> b = read_file(p);
        CHECK(pure_pixels(b, false) > 100);   // Smooth, unskinned: still there after the jump
    }
}

// ---------------------------------------------------------------------------
// The model chosen in the Map window's prop list: its placements turn green
// ---------------------------------------------------------------------------

namespace {

/// Pixels of @p bmp that are clearly green: more green than red and blue.
long green_pixels(const std::vector<uint8_t>& bmp) {
    long n = 0;
    for (size_t i = 54; i + 2 < bmp.size(); i += 3) {
        const int b = bmp[i], g = bmp[i + 1], r = bmp[i + 2];
        if (g > 60 && g > r + 40 && g > b + 40) ++n;
    }
    return n;
}

} // namespace

CM_TEST(world_materials, chosen_model_turns_green_in_every_look) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    // Two models: model 0 stands where the camera looks, model 1 far behind it.
    castlemist::world::WorldScene s = cube_scene();
    s.models.push_back({4322});
    castlemist::world::PropInstance q = s.props[0];
    q.model = 1;
    q.world[12] = -3000;
    s.props.push_back(q);
    v.set_world(s);
    v.add_models({{0u, split_cube()}, {1u, split_cube()}});
    v.add_textures(cube_textures());
    const WorldCamera cam = cube_camera();
    auto shot = [&](const char* name) {
        v.render(cam);
        const std::string p = temp_path(name);
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };

    float c[3] = {}, radius = 0;
    CHECK(v.prop_sphere(0, c, radius));
    CHECK(std::fabs(c[2] + 500) < 1.0f);
    CHECK(radius > 49.0f && radius < 100.0f);
    CHECK_FALSE(v.prop_sphere(99, c, radius));

    for (WorldShading look : {WorldShading::Geometry, WorldShading::Materials, WorldShading::Shader, WorldShading::InGame}) {
        v.set_shading(look);
        const std::vector<uint8_t> before = shot("cm_wm_pick_off.bmp");
        CHECK_EQ(v.stats().highlighted, 0);
        CHECK_EQ(green_pixels(before), 0L);
        v.set_highlight(0, -1);
        const std::vector<uint8_t> all = shot("cm_wm_pick_all.bmp");
        CHECK_EQ(v.stats().highlighted, 1);
        v.set_highlight(0, 0);   // the one placement the camera went to: brighter
        const std::vector<uint8_t> one = shot("cm_wm_pick_one.bmp");
        CHECK_EQ(v.stats().highlighted, 1);
        v.set_highlight(1, -1);   // the other model: this one keeps its own colours
        const std::vector<uint8_t> other = shot("cm_wm_pick_other.bmp");
        v.set_highlight(-1, -1);
        const std::vector<uint8_t> after = shot("cm_wm_pick_after.bmp");
        std::printf("    look %d: green all %ld, one %ld, other model %ld, taken off %ld of %ld px\n",
                    static_cast<int>(look), green_pixels(all), green_pixels(one), green_pixels(other),
                    green_pixels(after), non_clear(before));
        // Every pixel of the cube, on both of its materials.
        CHECK(green_pixels(all) > non_clear(before) * 9 / 10);
        CHECK(green_pixels(one) > non_clear(before) * 9 / 10);
        CHECK(all != one);
        CHECK_EQ(green_pixels(other), 0L);
        CHECK(before == after);   // nothing of it stays behind
    }

    // Another map takes the choice off by itself.
    v.set_highlight(0, 0);
    v.set_world(cube_scene());
    v.add_models({{0u, split_cube()}});
    v.render(cam);
    CHECK_EQ(v.stats().highlighted, 0);
}

CM_TEST(world_materials, chosen_moving_prop_stays_green_where_it_moves) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = cube_scene();
    s.props[0].animSequence = 463;
    v.set_world(s);
    const castlemist::granny::Track jump = jump_track();
    v.add_models({skinned_load(rigged_cube(2, &jump))});
    v.set_highlight(0, 0);
    const WorldCamera cam = cube_camera();
    auto shot = [&](const char* name) {
        v.render(cam);
        const std::string p = temp_path(name);
        CHECK(v.save_screenshot(p.c_str()));
        return green_pixels(read_file(p));
    };
    v.set_time(0.1);
    const long bind = shot("cm_wm_pick_skin_bind.bmp");
    v.set_time(0.7);   // it has jumped out of view, and the green with it
    const long moved = shot("cm_wm_pick_skin_moved.bmp");
    std::printf("    moving prop: green %ld px in place, %ld after the jump\n", bind, moved);
    CHECK(bind > 100);
    CHECK_EQ(moved, 0L);
}

CM_TEST(world_materials, chosen_prop_is_green_over_its_game_shader) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    castlemist::world::WorldScene s = cube_scene();
    s.props[0].animSequence = 463;
    v.set_world(s);
    v.set_highlight(0, 0);   // chosen in the list before its model has loaded
    const WorldCamera cam = cube_camera();
    v.render(cam);
    CHECK_EQ(v.stats().highlighted, 0);
    auto mp = game_rigged_cube(SkinFeed::Good);
    v.add_models({skinned_load(mp)});
    v.add_game_materials({{0u, mp}});
    v.set_shading(WorldShading::InGame);
    CHECK_EQ(v.prepare_shader(cam, 0), 0);
    v.set_time(0.1);
    auto shot = [&](const char* name) {
        v.render(cam);
        const std::string p = temp_path(name);
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };
    const std::vector<uint8_t> on = shot("cm_wm_pick_game_on.bmp");
    CHECK_EQ(v.stats().highlighted, 1);
    CHECK_EQ(v.stats().shaderInstances, 1);   // the game's own shader still draws it
    v.set_highlight(-1);
    const std::vector<uint8_t> off = shot("cm_wm_pick_game_off.bmp");
    std::printf("    game shader (red): %ld red px; chosen: %ld green, %ld red left\n", pure_pixels(off, false),
                green_pixels(on), pure_pixels(on, false));
    CHECK(pure_pixels(off, false) > 100);
    CHECK_EQ(pure_pixels(on, false), 0L);
    CHECK(green_pixels(on) >= pure_pixels(off, false));
    CHECK_EQ(green_pixels(off), 0L);
}

// ---- the colour layers of a material (render/world_layers.h) ----

namespace {
ModelLayerTextureCPU layer_tex(int tex, uint32_t file, uint8_t uv = 0) {
    ModelLayerTextureCPU t;
    t.texIndex = tex; t.fileId = file; t.uv = uv;
    return t;
}
/// split_cube whose two materials have texture 503 over them, by its red (`uv`: the UV set it is read with).
std::shared_ptr<ModelPreview> layered_cube(uint8_t uv = 0) {
    auto m = std::make_shared<ModelPreview>(*split_cube());
    m->textures.resize(3);
    m->textures[2].fileId = 503;
    for (ModelMaterialCPU& mat : m->materials) {
        ModelColorLayerCPU base, top;
        base.tex = layer_tex(mat.diffuseTex, m->textures[static_cast<size_t>(mat.diffuseTex)].fileId);
        top.tex = layer_tex(2, 503, uv);
        top.weight.push_back({layer_tex(2, 503, uv), 3, castlemist::extract::LayerCurve::Plain});
        mat.colorLayers = {base, top};
    }
    return m;
}
std::shared_ptr<const CappedTexture> flat(uint32_t file, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return image(file, 4, 4, [=](int, int, uint8_t* o) { o[0] = r; o[1] = g; o[2] = b; o[3] = a; });
}
/// The largest difference of two shots of the same size.
int shot_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.empty() || a.size() != b.size()) return 255;
    int d = 0;
    for (size_t i = 0; i < a.size(); ++i) d = std::max(d, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    return d;
}
} // namespace

CM_TEST(world_materials, colour_layers_draw_in_one_pass) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    auto shot = [&](std::shared_ptr<const ModelPreview> m, std::vector<std::shared_ptr<const CappedTexture>> tex, bool swapped = false,
                    std::vector<castlemist::world::PropConstant> constants = {}) {
        castlemist::world::WorldScene s = cube_scene();
        s.props[0].constants = constants;
        if (swapped) { s.props[0].blit[0] = 504; s.props[0].blitCount = 1; }
        v.set_world(s);
        v.add_models({{0u, m}});
        v.add_textures(tex);
        v.render(cube_camera());
        CHECK_EQ(v.stats().draws, 2);
        CHECK_EQ(v.stats().materialsUntextured, 0);
        const std::string p = temp_path("cm_wm_layers.bmp");
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };
    const auto both = [](std::shared_ptr<const CappedTexture> t) { auto x = cube_textures(); x.push_back(std::move(t)); return x; };
    const auto as_green = [&] {   // the look when the diffuses themselves are the layer's green
        return shot(split_cube(), {flat(501, 30, 200, 60, 255), flat(502, 30, 200, 60, 255)});
    }();
    const auto plain = shot(split_cube(), cube_textures());
    CHECK(shot_diff(plain, as_green) > 50);
    // Weight 1: the layer alone. Weight 0: as without it. Each is within a rounding step.
    CHECK(shot_diff(shot(layered_cube(), both(flat(503, 30, 200, 60, 255))), as_green) <= 2);
    CHECK(shot_diff(shot(layered_cube(), both(flat(503, 30, 200, 60, 0))), plain) <= 2);
    // Not there yet: the diffuse alone.
    CHECK(shot_diff(shot(layered_cube(), cube_textures()), plain) == 0);
    // Half: the stored numbers are mixed, not the light: (230 + 30) / 2 = 130.
    const auto half = shot(split_cube(), {flat(501, 130, 160, 40, 255), flat(502, 25, 130, 140, 255)});
    CHECK(shot_diff(shot(layered_cube(), both(flat(503, 30, 200, 60, 128))), half) <= 3);
    // UV set 2 comes from its own stream: green on its left half, and the cube has u = 0 there.
    const auto uv2 = shot(layered_cube(2), both(image(503, 64, 4, [](int x, int, uint8_t* o) {
        o[0] = 30; o[1] = 200; o[2] = 60; o[3] = x < 8 || x > 55 ? 255 : 0;
    })));
    CHECK(shot_diff(uv2, as_green) <= 2);
    // A placement's own texture for the layer.
    auto swap = layered_cube();
    for (ModelMaterialCPU& mat : swap->materials) mat.blitSlots = {{503, castlemist::world::kPropBlitSlots[0]}};
    auto t = both(flat(503, 230, 230, 230, 255));
    t.push_back(flat(504, 30, 200, 60, 255));
    CHECK(shot_diff(shot(swap, t, true), as_green) <= 2);
    // Only where it faces up; a placement that sets prkfall moves that.
    auto snow = layered_cube();
    for (ModelMaterialCPU& mat : snow->materials) {
        mat.colorLayers[1].facing = true;
        mat.colorLayers[1].fall[0] = 2;
        mat.colorLayers[1].fall[1] = 3;
    }
    for (size_t k = 0; k < snow->meshes.size(); ++k) snow->meshes[k].sourceIndex = static_cast<int>(k);
    CHECK(shot_diff(shot(snow, both(flat(503, 30, 200, 60, 255))), plain) <= 2);
    castlemist::world::PropConstant fall{"prkfall", {-2, -1, 0, 0}, 0}, fall1 = fall;
    fall1.mesh = 1;
    CHECK(shot_diff(shot(snow, both(flat(503, 30, 200, 60, 255)), false, {fall, fall1}), as_green) <= 2);
}

CM_TEST(world_materials, a_relief_shades_what_is_behind_it) {
    HWND wnd = hidden_window(160, 120);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    auto shot = [&](uint32_t amat, uint8_t r, bool cube = true) {
        castlemist::world::WorldScene s = cube_scene();
        if (!cube) s.props.clear();
        auto m = std::make_shared<ModelPreview>(*split_cube());
        for (ModelMaterialCPU& mat : m->materials) { mat.materialFile = amat; mat.blendWord = 60002304; }
        v.set_world(s);
        if (cube) v.add_models({{0u, m}});
        v.add_textures({flat(501, r, 128, 255, 255), flat(502, r, 128, 255, 255)});
        v.render(cube_camera());
        const std::string p = temp_path("cm_wm_relief.bmp");
        CHECK(v.save_screenshot(p.c_str()));
        return read_file(p);
    };
    const auto nothing = shot(157432, 128, false);
    CHECK(shot_diff(shot(157432, 128), nothing) <= 3);   // a flat map changes nothing
    CHECK(shot_diff(shot(157432, 230), nothing) > 10);
    ModelPreview named = *split_cube();   // the normal map is known as one: still the one drawn
    named.materials[0].materialFile = 157432;
    named.materials[0].blendWord = 60002304;
    named.materials[0].normalTex = std::exchange(named.materials[0].diffuseTex, -1);
    CHECK_EQ(prop_materials(named)[0].diffuseFileId, 501u);
    CHECK(shot_diff(shot(3718974, 230), nothing) == 0);   // left out
}

CM_TEST(world_materials, colour_layers_that_do_not_fit_are_left_out) {
    auto m = layered_cube();
    ModelMaterialCPU& mat = m->materials[0];
    const auto l = prop_layers(*m, mat);
    CHECK(l != nullptr);
    if (l) {
        CHECK(l->files == std::vector<uint32_t>{503});
        CHECK_EQ(l->data.count[0], 2u);
        CHECK_EQ(l->data.weight[1][0], 1u | 3u << 8 | 1u << 16);
    }
    CHECK_FALSE(layers_need_more_uvs(*m));
    CHECK(layers_need_more_uvs(*layered_cube(2)));
    mat.colorLayers.resize(5, mat.colorLayers[1]);
    CHECK(prop_layers(*m, mat) == nullptr);
    mat.colorLayers.resize(2);
    mat.colorLayers[1].tex.uv = 5;
    CHECK(prop_layers(*m, mat) == nullptr);
    CHECK(layer_files(*m, m->materials[1]) == std::vector<uint32_t>{503});
}
