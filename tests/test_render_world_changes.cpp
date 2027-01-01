/// @file
/// @brief The see-through shapes of what is another on a map (render/world_changes.h, src/render/world_change_look.h).

#include "render_view_device.h"

#include "castlemist/render/world_changes.h"

#include <memory>
#include <vector>

using namespace castlemist::render;
namespace cw = castlemist::world;

namespace {

std::vector<uint8_t> picture(WorldView& v, const WorldCamera& cam) {
    v.render(cam);
    std::vector<uint8_t> px;
    CHECK(v.read_pixels(px));
    return px;
}
struct Rgb { int r, g, b; };
Rgb middle(const std::vector<uint8_t>& px) {
    const size_t i = (120u * 320u + 160u) * 4u;
    return {px[i], px[i + 1], px[i + 2]};
}

} // namespace

CM_TEST(world_changes, shapes_come_and_go_without_a_trace) {
    HWND wnd = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    struct Closer { HWND h; ~Closer() { if (h) DestroyWindow(h); } } closer{wnd};
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd);
    cw::WorldScene s;
    s.hasBounds = true;
    s.bounds[0] = s.bounds[1] = -600;
    s.bounds[2] = s.bounds[3] = 600;
    v.set_world(s);
    WorldCamera down;
    down.pos[0] = down.pos[1] = 0;
    down.pos[2] = -800;
    down.fwd[0] = down.fwd[1] = 0;
    down.fwd[2] = 1;
    down.up[0] = 0;
    down.up[1] = 1;
    down.up[2] = 0;
    const auto clean = picture(v, down);
    const int draws = v.stats().draws;
    const Rgb empty = middle(clean);

    // A red box in the middle, and a prop the map does not have, which is no shape at all.
    auto shapes = std::make_shared<std::vector<WorldChangeShape>>(2);
    WorldChangeShape& box = (*shapes)[0];
    box.color = {1, 0, 0};
    box.solid = 0.5f;
    box.world[0] = box.world[5] = box.world[10] = 100;
    (*shapes)[1].prop = 12;
    v.set_changes(shapes);
    const auto red = picture(v, down);
    CHECK_EQ(v.stats().draws, draws + 1);
    CHECK(middle(red).r > empty.r + 40);
    CHECK(middle(red).g < empty.g);
    CHECK(middle(red).g > empty.g / 5);   // it can be seen through
    // Only where it is.
    CHECK_EQ(red[0], clean[0]);
    CHECK_EQ(red[red.size() - 3], clean[clean.size() - 3]);

    // A mesh of its own, in green: a square that hides the middle.
    auto mesh = std::make_shared<cw::CollisionMesh>();
    mesh->verts = {-50, -50, 0, 50, -50, 0, 50, 50, 0, -50, 50, 0};
    mesh->indices = {0, 1, 2, 0, 2, 3};
    shapes = std::make_shared<std::vector<WorldChangeShape>>(1);
    (*shapes)[0].color = {0, 1, 0};
    (*shapes)[0].mesh = mesh;
    v.set_changes(shapes);
    CHECK(middle(picture(v, down)).g > empty.g + 20);

    // Off: the picture of before, to the last pixel, for as many draw calls.
    v.set_changes(nullptr);
    CHECK(picture(v, down) == clean);
    CHECK_EQ(v.stats().draws, draws);
    v.set_changes(std::make_shared<std::vector<WorldChangeShape>>());
    CHECK(picture(v, down) == clean);
    // A new map has none of the last one's.
    v.set_changes(shapes);
    v.set_world(s);
    CHECK(picture(v, down) == clean);
}
