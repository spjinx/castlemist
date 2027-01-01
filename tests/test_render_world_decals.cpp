/// @file
/// @brief The map window's decals: the parts it makes, and (device test) one drawn on the ground.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/world_decals.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/decal_mesh.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;
namespace cw = castlemist::world;

namespace {

/// Flat ground with one 200 x 200 decal on it in the middle; its colour is texture 900.
cw::WorldScene decal_scene() {
    cw::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    cw::TerrainChunk c;
    c.rect[2] = c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    s.terrain.chunks.push_back(std::move(c));
    cw::MapDecal d;
    d.position[0] = d.position[1] = 800;
    d.extents[0] = d.extents[1] = 100;
    d.extents[2] = 50;
    s.extras.decals.decals.push_back(d);
    cw::DecalLook l;
    l.ok = true;
    l.colour = 900;
    l.lit = false;
    s.extras.decalLooks.push_back(l);
    return s;
}

std::shared_ptr<const CappedTexture> red() {
    auto t = std::make_shared<CappedTexture>();
    t->fileId = 900;
    t->width = t->height = 4;
    std::vector<uint8_t> px;
    for (int k = 0; k < 16; ++k) px.insert(px.end(), {255, 0, 0, 255});
    t->mips.push_back(std::move(px));
    return t;
}

/// RGB at (x, y) of the last frame.
bool pixel(WorldView& v, int w, int h, int x, int y, int rgb[3]) {
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_decals.bmp";
    if (!v.save_screenshot(path.c_str())) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t b[3] = {};
    std::fseek(f, 54 + (h - 1 - y) * ((w * 3 + 3) & ~3) + x * 3, SEEK_SET);
    const bool ok = std::fread(b, 1, 3, f) == 3;
    std::fclose(f);
    std::remove(path.c_str());
    for (int k = 0; k < 3; ++k) rgb[k] = b[2 - k];
    return ok;
}

} // namespace

CM_TEST(world_decals_view, parts_and_textures) {
    cw::WorldScene s = decal_scene();
    const auto parts = terrain_decal_parts(s);
    CHECK_EQ(parts.size(), size_t(1));
    CHECK(parts[0].terrain && !parts[0].verts.empty());
    CHECK_EQ(decal_texture_ids(s).size(), size_t(1));
    s.extras.decals.decals[0].flags = cw::kDecalNoTerrain;
    CHECK(terrain_decal_parts(s).empty());
    s.extras.decals.decals[0].flags = cw::kDecalNoTerrain | cw::kDecalNoProps;   // never shown: nothing to load
    CHECK(decal_texture_ids(s).empty());
}

CM_TEST(world_decals_view, draws_on_the_ground) {
    const int W = 160, H = 120;
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_decals";
    RegisterClassA(&wc);
    HWND wnd = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP, 0, 0, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) SKIP_NO_DEVICE("no window");
    struct Closer { HWND h; ~Closer() { DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    v.set_world(decal_scene());
    WorldCamera cam;   // straight down on the decal from 400 units
    cam.pos[0] = cam.pos[1] = 800;
    cam.pos[2] = -400;
    cam.fwd[0] = 0; cam.fwd[2] = 1;
    cam.up[1] = 1; cam.up[2] = 0;
    v.render(cam);
    CHECK_EQ(v.stats().decals, 0);   // its picture is not in yet
    v.add_textures({red()});
    v.render(cam);
    CHECK_EQ(v.stats().decals, 1);
    CHECK_EQ(v.stats().decalDraws, 1);
    // Close by, its picture is asked for at full size; far off it is not.
    CHECK(v.sharpen(cam.pos) == std::vector<uint32_t>({900}));
    const float away[3] = {800, 800, -9000};
    CHECK(v.sharpen(away).empty());
    int in[3], out[3];
    CHECK(pixel(v, W, H, W / 2, H / 2, in));
    CHECK(pixel(v, W, H, 4, 4, out));
    CHECK(in[0] > 200 && in[1] < 40 && in[2] < 40);
    CHECK_FALSE(out[0] > 200 && out[1] < 40);
    // Parts made on the loader are taken as they are.
    v.set_world(decal_scene(), nullptr, std::make_unique<std::vector<DecalPart>>());
    v.render(cam);
    CHECK_EQ(v.stats().decalParts, 0);
    v.set_world(decal_scene(), nullptr, std::make_unique<std::vector<DecalPart>>(terrain_decal_parts(decal_scene())));
    v.add_textures({red()});
    v.render(cam);
    CHECK_EQ(v.stats().decals, 1);
    CHECK_FALSE(v.animating());
    // One that slides half its picture a second: left red, right black.
    cw::WorldScene s = decal_scene();
    s.extras.decalLooks[0].motion.colour = true;
    s.extras.decalLooks[0].motion.slide[0] = 0.5f;
    auto half = std::make_shared<CappedTexture>(*red());
    for (int k = 0; k < 16; ++k)
        if (k % 4 >= 2) half->mips[0][static_cast<size_t>(k) * 4] = 0;
    v.set_world(s);
    v.add_textures({half});
    int left[2][3], right[2][3];
    for (int k = 0; k < 2; ++k) {
        v.set_time(k);
        v.render(cam);
        CHECK(pixel(v, W, H, W / 2 - 12, H / 2, left[k]));
        CHECK(pixel(v, W, H, W / 2 + 12, H / 2, right[k]));
    }
    CHECK(v.animating());
    CHECK((left[0][0] > 200) != (right[0][0] > 200));
    CHECK((left[0][0] > 200) == (right[1][0] > 200) && (left[1][0] > 200) == (right[0][0] > 200));
    v.set_world(decal_scene());
    v.add_textures({red()});
    // Not without the ground it lies on, and not in the plain shape view.
    v.set_layer(WorldLayer::Terrain, false);
    v.render(cam);
    CHECK_EQ(v.stats().decals, 0);
    v.set_layer(WorldLayer::Terrain, true);
    v.set_shading(WorldShading::Geometry);
    v.render(cam);
    CHECK_EQ(v.stats().decals, 0);
}
