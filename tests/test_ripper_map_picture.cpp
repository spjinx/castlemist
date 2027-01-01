/// @file
/// @brief The picture of a whole map (castlemist/ripper/map_picture.h) from a made-up one, and what
///        a model without a texture or without real holes looks like in render_thumbnail.

#include "test_framework.h"

#include "castlemist/ripper/map_picture.h"
#include "castlemist/ripper/thumbnail.h"

#include <algorithm>
#include <array>

using namespace castlemist;
using namespace castlemist::ripper;

namespace {

/// One flat chunk of 1000 x 1000 with a red and a blue box on it, and a small one.
world::WorldScene scene() {
    world::WorldScene s;
    s.hasBounds = true;
    s.bounds[2] = s.bounds[3] = 1000;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 1;
    world::TerrainChunk c;
    c.rect[2] = c.rect[3] = 1000;
    c.samples = 5;
    c.heights.assign(25, 0.0f);
    s.terrain.chunks.push_back(c);
    s.models.resize(3);
    s.models[0].fileId = 1, s.models[1].fileId = 2, s.models[2].fileId = 3;
    const auto put = [&](uint32_t model, float x, float y) {
        world::PropInstance p;
        p.model = model;
        p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
        p.world[12] = x, p.world[13] = y;
        s.props.push_back(p);
    };
    put(0, 300, 500), put(1, 700, 500), put(2, 500, 200);
    put(0, 5000, 5000);   // outside the map
    return s;
}

ModelMeshCPU box(float r) {
    ModelMeshCPU m;
    for (int i = 0; i < 8; ++i) {
        GVertex v{};
        v.px = i & 1 ? r : -r, v.py = i & 2 ? r : -r, v.pz = i & 4 ? 0 : -2 * r;   // up is -z
        v.nx = v.px, v.ny = v.py, v.nz = i & 4 ? r : -r;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 2, 1, 3, 4, 6, 5, 5, 6, 7, 0, 4, 1, 1, 4, 5, 2, 3, 6, 6, 3, 7, 0, 2, 4, 4, 2, 6, 1, 5, 3, 3, 5, 7};
    return m;
}
std::shared_ptr<ModelPreview> boxed(float r, std::array<float, 3> tint) {
    auto m = std::make_shared<ModelPreview>();
    m->meshes.push_back(box(r));
    ModelMaterialCPU mat;
    std::copy(tint.begin(), tint.end(), mat.tint);
    m->materials.push_back(mat);
    return m;
}
MapPictureSource source() {
    MapPictureSource from;
    from.model = [](const world::PropModel& m) -> std::shared_ptr<const ModelPreview> {
        if (m.fileId == 1) return boxed(100, {1, 0, 0});
        if (m.fileId == 2) return boxed(100, {0, 0, 1});
        if (m.fileId == 3) return boxed(0.5f, {0, 1, 0});
        return nullptr;
    };
    from.texture = [](uint32_t, int) { return std::shared_ptr<const CappedTexture>(); };
    return from;
}
/// Pixels where one colour is far above the others.
size_t pure(const ImageRgba& p, size_t channel) {
    size_t n = 0;
    for (size_t i = 0; i + 3 < p.px.size(); i += 4)
        n += p.px[i + channel] > 60 && p.px[i + (channel + 1) % 3] < 20 && p.px[i + (channel + 2) % 3] < 20;
    return n;
}

} // namespace

CM_TEST(map_picture, ground_and_the_larger_props) {
    const world::WorldScene s = scene();
    const ModelPreview m = map_model(s, source(), 200);
    CHECK_EQ(m.meshes.size(), size_t(3));   // the ground and two boxes: one is too small, one outside
    const ImageRgba p = render_map_model(m, 200);
    CHECK_EQ(p.w, 200);
    CHECK(p.h > 40 && p.h < 200);           // the empty rows are gone
    CHECK_EQ(p.px.size(), static_cast<size_t>(p.w) * p.h * 4);
    CHECK(pure(p, 0) > 100);
    CHECK(pure(p, 2) > 100);
}

CM_TEST(map_picture, water_lies_over_deep_ground) {
    world::WorldScene s = scene();
    s.props.clear();
    const ImageRgba dry = render_map_model(map_model(s, source(), 100), 100);
    s.water.hasPlane = true;
    s.water.planeZ = -200;   // above the ground: up is -z
    const ImageRgba wet = render_map_model(map_model(s, source(), 100), 100);
    const auto middle = [](const ImageRgba& p) { return &p.px[(static_cast<size_t>(p.h / 2) * p.w + p.w / 2) * 4]; };
    CHECK(middle(dry)[0] > middle(dry)[2]);
    CHECK(middle(wet)[2] > middle(wet)[0]);
}

CM_TEST(map_picture, nothing_to_draw_and_giving_up) {
    CHECK(render_map_model(map_model(world::WorldScene{}, source(), 100), 100).px.empty());
    CHECK(render_map_model({}, 100).px.empty());
    size_t asked = 0;
    const world::WorldScene s = scene();
    const ModelPreview m = map_model(s, source(), 100, [&] { return ++asked > 0; });
    CHECK(m.meshes.size() < 3);
}

CM_TEST(map_picture, a_model_without_a_texture_has_its_own_colour) {
    const ImageRgba grey = render_thumbnail(*boxed(1, {1, 1, 1}), 64), red = render_thumbnail(*boxed(1, {1, 0, 0}), 64);
    CHECK_EQ(pure(grey, 0), size_t(0));
    CHECK(pure(red, 0) > 300);
}

CM_TEST(map_picture, of_two_boxes_in_one_place_the_later_is_seen) {
    ModelPreview m = *boxed(1, {1, 0, 0});   // a thing's states often share their place: the last is the whole one
    const ModelPreview blue = *boxed(1, {0, 0, 1});
    m.meshes.push_back(blue.meshes[0]);
    m.meshes[1].materialIndex = 1;
    m.materials.push_back(blue.materials[0]);
    const ImageRgba p = render_thumbnail(m, 64);
    CHECK_EQ(pure(p, 0), size_t(0));
    CHECK(pure(p, 2) > 300);
}

CM_TEST(map_picture, only_real_holes_are_cut) {
    ModelPreview m = *boxed(1, {1, 1, 1});
    ModelTextureCPU t;
    t.width = t.height = 1;
    t.rgba = {255, 0, 0, 0};   // red, its alpha is something else
    m.textures.push_back(t);
    m.materials[0].diffuseTex = 0;
    CHECK_EQ(pure(render_thumbnail(m, 64), 0), size_t(0));
    m.materials[0].neverCut = true;
    CHECK(pure(render_thumbnail(m, 64), 0) > 300);
}
