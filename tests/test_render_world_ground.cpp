/// @file
/// @brief The Map window's collision by kind of ground, and its walls you can not see (render/world_view.h,
///        src/render/world_ground_look.h).

#include "render_view_device.h"

#include "castlemist/world/ground_kinds.h"
#include "world_ground_look.h"

#include <cstdlib>

using namespace castlemist::render;
namespace cw = castlemist::world;

namespace {

/// A square on the ground half of stone and half of water, a square of grass west of it, and a
/// wall you can not see standing over the first.
cw::WorldScene ground_scene() {
    cw::WorldScene s;
    s.hasBounds = true;
    s.bounds[0] = s.bounds[1] = -600;
    s.bounds[2] = s.bounds[3] = 600;
    s.extras.surfaces.attributes.resize(3);
    const auto token = [](const char* n) {
        uint64_t t = 0;
        for (int i = 0; n[i]; ++i) t |= static_cast<uint64_t>(n[i] - 'a' + 1) << (5 * i);
        return t;
    };
    s.extras.surfaces.attributes[0].id = token("stone");
    s.extras.surfaces.attributes[1].id = token("water");
    s.extras.surfaces.attributes[2].id = token("grass");
    cw::CollisionMesh m;
    m.verts = {-100, -100, 0, 100, -100, 0, -100, 100, 0, 100, 100, 0};
    m.indices = {0, 1, 2, 1, 3, 2};
    m.surfaces = {0, 1};
    s.collision.meshes.push_back(m);
    m.surfaces = {2};
    s.collision.meshes.push_back(m);
    const auto put = [&](uint32_t mesh, const char* group, float x, float z) {
        cw::CollisionInstance i;
        i.mesh = mesh;
        i.group = group;
        i.world[0] = i.world[5] = i.world[10] = i.world[15] = 1;
        i.world[12] = x;
        i.world[14] = z;
        s.collision.instances.push_back(i);
    };
    put(0, "prop", 0, 0);
    put(1, "prop", -250, 0);
    put(0, "obs", 250, -50);
    return s;
}

struct Rgb { int r, g, b; };
Rgb at(WorldView& v, int x, int y) {
    std::vector<uint8_t> px;
    CHECK(v.read_pixels(px));
    const size_t i = static_cast<size_t>(y * 320 + x) * 4;
    return {px[i], px[i + 1], px[i + 2]};
}
bool near_color(const Rgb& c, uint32_t want, int off) {
    return std::abs(c.r - static_cast<int>(want >> 16)) <= off && std::abs(c.g - static_cast<int>((want >> 8) & 255)) <= off &&
           std::abs(c.b - static_cast<int>(want & 255)) <= off;
}
bool same(const Rgb& a, const Rgb& b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

} // namespace

CM_TEST(world_ground, each_triangle_has_the_colour_of_its_kind) {
    HWND wnd = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    const cw::WorldScene s = ground_scene();
    v.set_world(s);
    WorldCamera down;   // north up, 1.0 of field of view: 320 x 240 pixels show about 1165 x 874 units from 800 up
    down.pos[0] = down.pos[1] = 0;
    down.pos[2] = -800;
    down.fwd[0] = down.fwd[1] = 0;
    down.fwd[2] = 1;
    down.up[0] = 0;
    down.up[1] = 1;
    down.up[2] = 0;
    // The pixel over a place, from the view's own ray.
    const auto pixel = [&](float x, float y) {
        int bx = 0, by = 0;
        float best = 1e9f;
        for (int py = 0; py < 240; ++py)
            for (int px = 0; px < 320; ++px) {
                float o[3], d[3];
                v.ray(px, py, down, o, d);
                const float t = -o[2] / d[2], off = std::hypot(o[0] + d[0] * t - x, o[1] + d[1] * t - y);
                if (off < best) best = off, bx = px, by = py;
            }
        return std::pair{bx, by};
    };
    const auto stone = pixel(-40, -40), water = pixel(40, 40), grass = pixel(-250, 0), wall = pixel(235, -20);
    const Rgb clear = [&] { v.render(down); return at(v, wall.first, wall.second); }();

    // Plain: one colour, and the wall is not among it.
    v.set_layer(WorldLayer::Collision, true);
    v.render(down);
    const Rgb plain = at(v, stone.first, stone.second);
    CHECK(same(plain, at(v, water.first, water.second)));
    CHECK(same(at(v, wall.first, wall.second), clear));
    CHECK_EQ(v.stats().visible, 2);
    const int draws = v.stats().draws;

    // By kind: the colours of the legend, a little darker.
    v.set_ground_kinds(true);
    v.render(down);
    const cw::GroundTable t = cw::ground_table(s);
    CHECK(near_color(at(v, stone.first, stone.second), t.kinds[t.of(0)].color, 24));
    CHECK(near_color(at(v, water.first, water.second), t.kinds[t.of(1)].color, 24));
    CHECK(near_color(at(v, grass.first, grass.second), t.kinds[t.of(2)].color, 24));
    CHECK_EQ(v.stats().visible, 2);
    CHECK_EQ(v.stats().draws, draws);
    CHECK(same(at(v, wall.first, wall.second), clear));

    // One kind alone, then plain as it was.
    v.set_ground_kinds(true, t.of(1));
    v.render(down);
    CHECK(same(at(v, stone.first, stone.second), clear) && same(at(v, grass.first, grass.second), clear));
    CHECK(near_color(at(v, water.first, water.second), t.kinds[t.of(1)].color, 24));
    v.set_ground_kinds(false);
    v.render(down);
    CHECK(same(at(v, stone.first, stone.second), plain));

    // The wall: its own look, with or without the collision, and see-through.
    v.set_layer(WorldLayer::Collision, false);
    v.set_unseen_walls(true);
    v.render(down);
    const Rgb through = at(v, wall.first, wall.second);
    CHECK(!same(through, clear) && through.b < 200);
    CHECK(same(at(v, stone.first, stone.second), clear));
    CHECK_EQ(v.stats().draws, 1);
    v.set_unseen_walls(false);
    v.render(down);
    CHECK_EQ(v.stats().draws, 0);
    // A new map keeps the choice; one without walls draws none.
    v.set_unseen_walls(true);
    v.set_world(cw::WorldScene{});
    v.render(down);
    CHECK_EQ(v.stats().draws, 0);
}

CM_TEST(world_ground, a_wall_has_edges_only_where_it_bends) {
    const std::vector<WallVtx> flat = unseen_wall_mesh(ground_scene().collision);
    CHECK_EQ(flat.size(), size_t(6));   // the props' squares are no walls
    int inside = 0;
    for (const WallVtx& v : flat)
        for (const float e : v.edge) inside += e >= 1.0f;
    // Two triangles: at each corner its own number is 1, and the shared side is 1 more at all three.
    CHECK_EQ(inside, 2 * 5);
    cw::WorldScene bent = ground_scene();
    bent.collision.meshes[0].verts[11] = 150;   // the fourth corner up: the fold shows
    inside = 0;
    for (const WallVtx& v : unseen_wall_mesh(bent.collision))
        for (const float e : v.edge) inside += e >= 1.0f;
    CHECK_EQ(inside, 2 * 3);
}
