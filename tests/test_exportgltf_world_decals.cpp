/// @file
/// @brief The world export's decals: the baked picture, the order, and the stage on a small scene.

#include "test_framework.h"

#include "castlemist/exportgltf/world_decals.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/world/world_scene.h"

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

namespace eg = castlemist::exportgltf;
namespace cw = castlemist::world;

namespace {

std::shared_ptr<CappedTexture> texture(uint32_t id, int w, int h, const std::vector<uint8_t>& px) {
    auto t = std::make_shared<CappedTexture>();
    t->fileId = id;
    t->width = w;
    t->height = h;
    t->mips.push_back(px);
    return t;
}

cw::MapDecal box(float x, float y, float e, float depth) {
    cw::MapDecal d;
    d.position[0] = x; d.position[1] = y;
    d.extents[0] = d.extents[1] = e;
    d.extents[2] = depth;
    return d;
}

cw::DecalLook look(uint32_t colour, uint32_t mask) {
    cw::DecalLook l;
    l.ok = true;
    l.colour = colour;
    l.mask = mask;
    return l;
}

struct Source : eg::ModelSource {
    std::shared_ptr<ModelPreview> model;
    std::shared_ptr<ModelPreview> load(uint32_t, uint32_t) override { return model; }
    std::shared_ptr<const CappedTexture> texture(uint32_t id, int) override {
        return id == 900 ? ::texture(900, 1, 1, {200, 100, 50, 64}) : nullptr;
    }
};

} // namespace

CM_TEST(exportgltf_world_decals, picture_in_the_colours_own_uvs) {
    cw::DecalLook l = look(1, 2);
    l.alpha = cw::DecalAlpha::Twice;
    l.tint[0] = 2;
    l.tint[1] = 0.5f;
    l.fade = 0.5f;
    const auto colour = texture(1, 2, 1, {100, 100, 100, 64, 200, 100, 100, 255});
    const auto mask = texture(2, 1, 1, {255, 0, 0, 0});
    const eg::DecalPicture p = eg::bake_decal_picture(box(0, 0, 1, 1), l, colour.get(), mask.get(), 0);
    CHECK_EQ(p.width, 2);
    CHECK_EQ(p.height, 1);
    CHECK_EQ(int(p.rgba[0]), 200);
    CHECK_EQ(int(p.rgba[1]), 50);
    CHECK_EQ(int(p.rgba[3]), 64);    // 2 x 64/255 x 0.5
    CHECK_EQ(int(p.rgba[4]), 255);   // 2 x 200 stops at white
    CHECK_EQ(int(p.rgba[7]), 128);
    CHECK_FALSE(eg::decal_picture_across(l));
    CHECK(eg::bake_decal_picture(box(0, 0, 1, 1), l, colour.get(), nullptr, 0).rgba.empty());
    l.blend = cw::DecalBlend::Relief;
    CHECK(eg::bake_decal_picture(box(0, 0, 1, 1), l, colour.get(), mask.get(), 0).rgba.empty());
}

// Colour repeats four times over the box while the mask lies on it once: one picture of the whole box.
CM_TEST(exportgltf_world_decals, picture_across_the_box) {
    cw::DecalLook l = look(1, 2);
    l.colourUv = 1;
    cw::MapDecal d = box(0, 0, 1, 1);
    d.uvScale1[0] = 4;
    const auto colour = texture(1, 4, 4, std::vector<uint8_t>(64, 80));
    std::vector<uint8_t> half(4 * 4 * 4, 0);   // red (the opacity) on the left half
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 2; ++x) half[(y * 4 + x) * 4] = 255;
    const auto mask = texture(2, 4, 4, half);
    CHECK(eg::decal_picture_across(l));
    const eg::DecalPicture p = eg::bake_decal_picture(d, l, colour.get(), mask.get(), 0);
    CHECK_EQ(p.width, 16);
    CHECK_EQ(p.height, 4);
    CHECK_EQ(int(p.rgba[4 * 4 + 3]), 255);
    CHECK_EQ(int(p.rgba[12 * 4 + 3]), 0);
    CHECK_EQ(eg::bake_decal_picture(d, l, colour.get(), mask.get(), 8).width, 8);
    // Another scale is another picture; without the second UV set it would not be.
    cw::MapDecal e = d;
    e.uvScale1[0] = 3;
    CHECK(eg::decal_picture_key(d, l) != eg::decal_picture_key(e, l));
    l.maskUv = 1;
    CHECK_EQ(eg::decal_picture_key(d, l), eg::decal_picture_key(e, l));
}

// An additive picture over black: no black patch where there is no "add"; colour x opacity stays the light added.
CM_TEST(exportgltf_world_decals, additive_black_is_clear) {
    cw::DecalLook l = look(1, 0);
    l.blend = cw::DecalBlend::Additive;
    const auto colour = texture(1, 3, 1, {0, 0, 0, 255, 100, 50, 0, 255, 255, 128, 0, 255});
    const eg::DecalPicture p = eg::bake_decal_picture(box(0, 0, 1, 1), l, colour.get(), nullptr, 0);
    CHECK_EQ(p.rgba.size(), size_t(12));
    CHECK_EQ(int(p.rgba[3]), 0);
    CHECK_EQ(int(p.rgba[4]), 255);
    CHECK_EQ(int(p.rgba[5]), 128);
    CHECK_EQ(int(p.rgba[7]), 100);
    CHECK_EQ(int(p.rgba[11]), 255);
    l.blend = cw::DecalBlend::Alpha;
    CHECK_EQ(int(eg::bake_decal_picture(box(0, 0, 1, 1), l, colour.get(), nullptr, 0).rgba[3]), 255);
}

// The most records a file may hold, all on one spot.
CM_TEST(exportgltf_world_decals, order_of_a_broken_file_ends) {
    cw::WorldScene s;
    s.extras.decals.decals.assign(200000, box(0, 0, 10, 1));
    s.extras.decalLooks.assign(200000, look(1, 0));
    const auto o = eg::decal_draw_order(s);
    CHECK_EQ(o.size(), size_t(200000));
    CHECK_EQ(o.back().over, 255);
}

CM_TEST(exportgltf_world_decals, order_and_overlap) {
    cw::WorldScene s;
    s.extras.decals.decals = {box(0, 0, 10, 1), box(5, 0, 10, 1), box(500, 0, 10, 1), box(0, 0, 10, 1)};
    s.extras.decalLooks.assign(4, look(1, 0));
    s.extras.decalLooks[0].sortOrder = 3;
    s.extras.decalLooks[3].ok = false;
    const auto o = eg::decal_draw_order(s);
    CHECK_EQ(o.size(), size_t(3));
    CHECK_EQ(o[0].decal, 1u); CHECK_EQ(o[0].over, 0);
    CHECK_EQ(o[1].decal, 2u); CHECK_EQ(o[1].over, 0);
    CHECK_EQ(o[2].decal, 0u); CHECK_EQ(o[2].over, 1);
}

CM_TEST(exportgltf_world_decals, stage_prints_on_ground_and_prop) {
    cw::WorldScene s;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    cw::TerrainChunk c;
    c.rect[2] = c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    s.terrain.chunks.push_back(std::move(c));
    s.extras.decals.present = true;
    for (int k = 0; k < 4; ++k) {
        cw::MapDecal d = box(800, 800, 100, 50);
        d.material = 77;
        d.id = 10 + static_cast<uint64_t>(k);
        s.extras.decals.decals.push_back(d);
    }
    auto& ds = s.extras.decals.decals;
    ds[0].propIds = {42};
    ds[1].flags = cw::kDecalStartsHidden;
    ds[2].flags = cw::kDecalNoTerrain | cw::kDecalNoProps;
    ds[3].position[0] = -5000;   // outside the kept cell
    s.extras.decalLooks.assign(4, look(900, 0));
    s.models.resize(1);
    cw::PropInstance p{};
    p.guid = 42;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = p.world[13] = 800;
    p.world[14] = -20;   // a slab 20 units over the ground
    s.props.push_back(p);
    s.extras.decalProps = cw::decal_props(s);
    Source src;
    src.model = std::make_shared<ModelPreview>();
    ModelMeshCPU mesh;
    for (int k = 0; k < 4; ++k) {
        GVertex g{};
        g.px = k & 1 ? 10.0f : -10.0f;
        g.py = k & 2 ? 10.0f : -10.0f;
        g.nz = -1;
        mesh.vertices.push_back(g);
    }
    mesh.indices = {0, 1, 2, 1, 3, 2};
    src.model->meshes.push_back(std::move(mesh));
    cw::Cell cell;
    cell.rect[2] = cell.rect[3] = 1600;
    cell.origin[0] = cell.origin[1] = 800;
    cell.props = {0};
    std::vector<cw::Cell> cells = {cell};
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cm_test_world_decals";
    std::error_code ec;
    fs::remove_all(dir, ec);
    for (const bool propKept : {true, false}) {   // false: the prop is outside the exported cells
        if (!propKept) cells[0].props.clear();
        eg::SharedImagePool textures(dir.string()), gen((dir / "gen").string());
        const eg::DecalExport out = eg::export_world_decals(
            {s, cells, src, textures, gen, 0,
             [](size_t n, const std::function<void(size_t)>& f) { for (size_t i = 0; i < n; ++i) f(i); },
             [](uint32_t, castlemist::extract::MissingTextureReason) {}});
        CHECK_EQ(out.nodes[0].size(), size_t(1));
        CHECK_EQ(out.hidden, size_t(1));
        CHECK_EQ(out.noSurface, size_t(1));
        CHECK_EQ(out.outside, size_t(1));
        const eg::CellDecal& d = out.nodes[0][0];
        CHECK_EQ(d.node, std::string("Decal_10"));
        CHECK(d.textureUri.rfind("../textures/gen/", 0) == 0);
        CHECK(fs::exists(dir / "gen" / d.textureUri.substr(16)));
        bool ground = false, slab = false;
        for (size_t v = 0; v < d.mesh.vertices(); ++v) {
            CHECK(std::fabs(d.mesh.pos[v * 3]) < 100.01f);   // relative to the cell
            ground = ground || std::fabs(d.mesh.pos[v * 3 + 2] + 1) < 1e-3f;
            slab = slab || std::fabs(d.mesh.pos[v * 3 + 2] + 21) < 1e-3f;
        }
        CHECK(ground);
        CHECK_EQ(slab, propKept);
    }
    fs::remove_all(dir, ec);
}
