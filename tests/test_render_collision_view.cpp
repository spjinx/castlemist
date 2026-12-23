/// @file
/// @brief The collision view as the model renderer really draws it: each part in its own
///        colour, blockers as red lines, the model in grey, and a state hiding what it
///        does not list. A hand-built file, drawn to a hidden window and read back.
///
/// Set CM_COLLISION_SHOT_DIR to a folder to keep the frames as .bmp files.

#include "test_framework.h"

#include "collision_shot.h"
#include "model_collision_fixture.h"

#include "castlemist/extract/collision_preview.h"
#include "castlemist/format/model_collision.h"

#include <cstdlib>

namespace r = castlemist::render;
namespace ex = castlemist::extract;
namespace fx = collision_fixture;

namespace {

/// Two boxes side by side and a blocker beside them. "one" lists the first box only.
castlemist::format::ModelCollision two_boxes() {
    fx::File f;
    f.parts.push_back(fx::box(-5, -1, 0, -1, 1, 4));
    f.parts.push_back(fx::box(1, -1, 0, 5, 1, 4));
    f.blockers.push_back({7, -1, 0, 9, -1, 0, 7, 1, 0, 9, 1, 0, 7, -1, 4, 9, -1, 4, 7, 1, 4, 9, 1, 4});
    f.states.push_back({fx::token("one"), {0}, {}});
    f.states.push_back({fx::token("both"), {0, 1}, {0}});
    const std::vector<uint8_t> bytes = fx::Writer(8).write(f);
    castlemist::format::ModelCollision c;
    std::string error;
    if (castlemist::format::read_model_collision(bytes, c, &error) != castlemist::format::ModelCollisionRead::Ok)
        std::fprintf(stderr, "fixture did not read: %s\n", error.c_str());
    return c;
}

/// A flat slab under everything, standing in for the visual model.
ModelPreview slab() {
    ModelMeshCPU m;
    const float xy[4][2] = {{-400, -100}, {400, -100}, {400, 100}, {-400, 100}};
    for (int side = 0; side < 2; ++side)
        for (const auto& p : xy) {
            GVertex v{};
            v.px = p[0];
            v.py = p[1];
            v.pz = 40.0f;
            v.nz = side ? 1.0f : -1.0f;
            m.vertices.push_back(v);
        }
    m.indices = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6};
    m.vertexCount = 8;
    ModelPreview mp;
    mp.meshes.push_back(std::move(m));
    mp.radius = 420.0f;
    return mp;
}

std::filesystem::path keep_dir() {
    const char* dir = std::getenv("CM_COLLISION_SHOT_DIR");
    return dir && *dir ? std::filesystem::path(dir) : std::filesystem::path();
}

} // namespace

CM_TEST(collision_view, parts_blockers_and_model_are_drawn_in_their_colours) {
    if (!collision_shot::have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    const castlemist::format::ModelCollision c = two_boxes();
    CHECK_EQ(c.parts.size(), size_t(2));
    HWND wnd = collision_shot::window(640, 480);
    CHECK(wnd != nullptr);

    const bool grid = r::show_grid();
    const r::GizmoMode gizmo = r::gizmo_mode();
    CHECK(r::initialize(wnd));
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_mode(r::RenderMode::Full);

    const ex::CollisionColor a = ex::collision_part_color(0), b = ex::collision_part_color(1);

    // Everything: both boxes and the blocker's red lines.
    ex::CollisionView view;
    r::set_model(*ex::build_collision_preview(c, view));
    const collision_shot::Frame all = collision_shot::grab("all", keep_dir());
    CHECK(all.ok());
    const int all_a = collision_shot::pixels_of(all, a), all_b = collision_shot::pixels_of(all, b);
    const int all_red = collision_shot::pixels_of(all, ex::kCollisionBlockerColor);
    std::printf("    all: covered %d, part 0 %d, part 1 %d, blocker red %d\n", collision_shot::covered(all), all_a, all_b,
                all_red);
    CHECK(all_a > 1000);
    CHECK(all_b > 1000);
    CHECK(all_red > 50);

    // Blockers off: the red goes, the boxes stay.
    view.blockers = false;
    r::set_model(*ex::build_collision_preview(c, view));
    const collision_shot::Frame plain = collision_shot::grab("no_blockers", keep_dir());
    CHECK(collision_shot::pixels_of(plain, ex::kCollisionBlockerColor) < all_red / 10 + 1);
    CHECK(collision_shot::pixels_of(plain, a) > 1000);

    // State "one": the second box and the blocker are gone, and the first has not moved.
    view.blockers = true;
    view.state = 0;
    r::set_model(*ex::build_collision_preview(c, view));
    const collision_shot::Frame one = collision_shot::grab("state_one", keep_dir());
    const int one_a = collision_shot::pixels_of(one, a);
    std::printf("    state one: part 0 %d, part 1 %d, red %d\n", one_a, collision_shot::pixels_of(one, b),
                collision_shot::pixels_of(one, ex::kCollisionBlockerColor));
    CHECK(one_a > 1000);
    CHECK(collision_shot::pixels_of(one, b) < all_b / 20 + 1);
    CHECK(collision_shot::pixels_of(one, ex::kCollisionBlockerColor) < all_red / 10 + 1);
    CHECK(std::abs(one_a - all_a) < all_a / 4);   // the same framing as the whole file

    // The model in grey with the collision.
    const ModelPreview model = slab();
    view.state = -1;
    view.overlay = &model;
    r::set_model(*ex::build_collision_preview(c, view));
    const collision_shot::Frame over = collision_shot::grab("with_model", keep_dir());
    const int grey = collision_shot::pixels_of(over, ex::kCollisionOverlayColor);
    std::printf("    with model: grey %d, part 0 %d, part 1 %d\n", grey, collision_shot::pixels_of(over, a),
                collision_shot::pixels_of(over, b));
    CHECK(grey > 1000);
    CHECK(collision_shot::pixels_of(over, a) > 200);
    CHECK(collision_shot::pixels_of(over, b) > 200);

    r::clear_model();
    r::set_show_grid(grid);
    r::set_gizmo_mode(gizmo);
    r::shutdown();
    DestroyWindow(wnd);
}
