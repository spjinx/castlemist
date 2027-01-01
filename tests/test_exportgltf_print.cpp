/// @file
/// @brief The export for 3D printers (print_export.h): open, crossing, thin and loose shapes come
///        out as one closed body with the wall asked for; the stand is touched; the .stl reads back.

#include "test_framework.h"

#include "castlemist/exportgltf/print_export.h"
#include "castlemist/native/gw2model_types.hpp"
#include "pose_model_fixture.h"
#include "print_internal.h"

#include "castlemist/extract/pose_edit.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

using namespace castlemist::exportgltf;

namespace {

using P = std::array<float, 3>;

void quad(PrintSoup& s, P a, P b, P c, P d, bool both_sides = false, int mask = -1) {   // counter-clockwise from outside
    const auto i = static_cast<uint32_t>(s.points.size());
    s.points.insert(s.points.end(), {a, b, c, d});
    PrintSoup::Triangle t;
    t.both_sides = both_sides;
    t.mask = mask;
    t.point = {i, i + 1, i + 2};
    t.uv = {{{0, 0}, {1, 0}, {1, 1}}};
    s.triangles.push_back(t);
    t.point = {i, i + 2, i + 3};
    t.uv = {{{0, 0}, {1, 1}, {0, 1}}};
    s.triangles.push_back(t);
}

/// A box, without the sides whose bit is set in @p open (-x +x -y +y -z +z).
void box(PrintSoup& s, P lo, P hi, unsigned open = 0) {
    const auto [x, y, z] = lo;
    const auto [X, Y, Z] = hi;
    if (!(open & 1)) quad(s, {x, y, z}, {x, y, Z}, {x, Y, Z}, {x, Y, z});
    if (!(open & 2)) quad(s, {X, y, z}, {X, Y, z}, {X, Y, Z}, {X, y, Z});
    if (!(open & 4)) quad(s, {x, y, z}, {X, y, z}, {X, y, Z}, {x, y, Z});
    if (!(open & 8)) quad(s, {x, Y, z}, {x, Y, Z}, {X, Y, Z}, {X, Y, z});
    if (!(open & 16)) quad(s, {x, y, z}, {x, Y, z}, {X, Y, z}, {X, y, z});
    if (!(open & 32)) quad(s, {x, y, Z}, {X, y, Z}, {X, Y, Z}, {x, Y, Z});
}

PrintOptions quick(double height, double wall = 1.0) {
    PrintOptions o;
    o.height_mm = height;
    o.wall_mm = wall;
    o.threads = 4;
    return o;
}

/// make_print(), with what every body must be.
PrintResult made(const PrintSoup& s, const PrintOptions& o) {
    PrintResult r = make_print(s, o);
    CHECK(r.ok);
    CHECK_EQ(r.error, std::string());
    CHECK(r.check.closed());
    CHECK_EQ(r.check.bad_edges, size_t{0});
    CHECK_EQ(r.check.turned_edges, size_t{0});
    CHECK_EQ(r.check.flat_triangles, size_t{0});
    CHECK_EQ(r.check.inside_out, 0);
    CHECK(r.check.volume_mm3 > 0);
    float low = 1e30f;
    for (const auto& p : r.mesh.points) low = std::min(low, p[2]);
    CHECK_NEAR(low, 0.0f, 1e-4f);
    return r;
}

bool has_note(const PrintResult& r, const char* text) {
    return std::any_of(r.notes.begin(), r.notes.end(), [&](const std::string& n) { return n.find(text) != std::string::npos; });
}

/// How much of the body lies on the upright line through x, y (millimetres).
double through(const PrintMesh& m, double x, double y) {
    double sum = 0;
    for (const auto& t : m.triangles) {
        const auto &a = m.points[t[0]], &b = m.points[t[1]], &c = m.points[t[2]];
        const double area = (double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(b[1]) - a[1]) * (double(c[0]) - a[0]);
        if (area == 0) continue;
        const double u = ((b[0] - x) * (c[1] - y) - (b[1] - y) * (c[0] - x)) / area, v = ((c[0] - x) * (a[1] - y) - (c[1] - y) * (a[0] - x)) / area;
        const double w = 1 - u - v;
        if (u < 0 || v < 0 || w < 0) continue;
        sum += (area > 0 ? 1 : -1) * (u * a[2] + v * b[2] + w * c[2]);
    }
    return sum;
}

} // namespace

CM_TEST(print, a_solid_box_keeps_its_size) {
    PrintSoup s;
    box(s, {0, 0, 0}, {10, 20, 30});
    const PrintResult r = made(s, quick(30));
    CHECK_EQ(r.check.pieces, 1);
    CHECK_NEAR(r.check.size_mm[0], 10.0, 0.1);
    CHECK_NEAR(r.check.size_mm[1], 20.0, 0.1);
    CHECK_NEAR(r.check.size_mm[2], 30.0, 0.1);
    CHECK_NEAR(r.check.volume_mm3, 6000.0, 60.0);
    CHECK(r.thickened < 0.02);
}

CM_TEST(print, a_box_without_a_floor_is_solid) {
    PrintSoup s;
    box(s, {0, 0, 0}, {20, 20, 30}, 16);
    const PrintResult r = made(s, quick(30));
    CHECK_EQ(r.check.pieces, 1);
    CHECK_NEAR(r.check.volume_mm3, 12000.0, 1800.0);   // the open side bulges a little
}

CM_TEST(print, a_sheet_gets_the_wall_asked_for) {
    for (const double wall : {0.8, 1.2, 2.0}) {
        PrintSoup s;
        quad(s, {0, 0, 0}, {30, 0, 0}, {30, 0, 30}, {0, 0, 30}, true);
        const PrintResult r = made(s, quick(30, wall));
        CHECK_EQ(r.check.pieces, 1);
        CHECK(r.check.size_mm[1] > 0.98 * wall && r.check.size_mm[1] < 1.15 * wall);
        CHECK(r.smallest_wall_mm > 0.9 * wall);
        CHECK(r.thickened > 0.95);
    }
}

CM_TEST(print, a_sharp_edge_stays_sharp) {
    // A bar with a three-sided section, 60 degrees at each edge: thin only right at the edges.
    PrintSoup s;
    const std::array<float, 3> a{0, 0, 0}, b{10, 0, 0}, c{5, 8.66f, 0}, d{0, 0, 30}, e{10, 0, 30}, f{5, 8.66f, 30};
    quad(s, a, b, e, d);
    quad(s, b, c, f, e);
    quad(s, c, a, d, f);
    quad(s, a, c, b, b);
    quad(s, d, e, f, f);
    const PrintResult r = made(s, quick(30, 0.8));
    CHECK_NEAR(r.check.size_mm[0], 10.0, 0.2);
    CHECK_NEAR(r.check.size_mm[1], 8.66, 0.2);   // the grid rounds a tip by a voxel or two
    CHECK_NEAR(r.check.volume_mm3, 43.3 * 30, 26);
    CHECK(r.thickened < 0.02);
}

CM_TEST(print, crossing_pieces_become_one) {
    PrintSoup s;
    box(s, {0, 0, 0}, {10, 10, 30});
    box(s, {-10, 2, 10}, {20, 8, 16});
    box(s, {3, 3, 5}, {6, 6, 9});   // wholly inside the first
    const PrintResult r = made(s, quick(30));
    CHECK_EQ(r.check.pieces, 1);
    CHECK_NEAR(r.check.volume_mm3, 3000.0 + 20 * 6 * 6, 60.0);
}

CM_TEST(print, a_closed_hollow_is_filled) {
    PrintSoup s;   // both skins of a hollow box, as a slicer would see a cavity
    box(s, {0, 0, 0}, {20, 20, 20});
    box(s, {5, 5, 5}, {15, 15, 15});
    const PrintResult r = made(s, quick(20));
    CHECK_EQ(r.check.pieces, 1);
    CHECK_NEAR(r.check.volume_mm3, 8000.0, 80.0);
}

CM_TEST(print, what_a_texture_cuts_away_is_gone) {
    PrintSoup s;
    PrintSoup::Mask m{64, 64, std::vector<uint8_t>(64 * 64, 255)};
    for (int y = 16; y < 48; ++y)
        for (int x = 16; x < 48; ++x) m.cover[static_cast<size_t>(y * 64 + x)] = 0;   // a window in the middle
    s.masks.push_back(m);
    quad(s, {0, 0, 0}, {40, 0, 0}, {40, 40, 0}, {0, 40, 0}, true, 0);
    quad(s, {0, 0, 0}, {40, 0, 0}, {40, 0, 40}, {0, 0, 40}, true);   // stands on it, whole: gives the height
    const PrintResult r = made(s, quick(40));
    CHECK_EQ(r.check.pieces, 1);
    CHECK_NEAR(through(r.mesh, 0.013, 0.017), 0.0, 1e-3);        // through the window
    CHECK_NEAR(through(r.mesh, -16.013, 0.017), 1.0, 0.15);      // beside it
}

CM_TEST(print, loose_pieces_are_joined_dropped_or_kept) {
    PrintSoup s;
    box(s, {0, 0, 0}, {10, 10, 40});
    box(s, {13, 0, 10}, {20, 10, 20});
    PrintOptions o = quick(40);
    PrintResult r = made(s, o);
    CHECK_EQ(r.check.pieces, 1);
    CHECK_EQ(r.pins, 1);
    CHECK(has_note(r, "got a pin"));
    CHECK_NEAR(r.check.size_mm[0], 20.0, 0.1);

    o.loose = PrintLoose::Drop;
    r = made(s, o);
    CHECK_EQ(r.check.pieces, 1);
    CHECK_EQ(r.dropped, 1);
    CHECK(has_note(r, "left out"));
    CHECK_NEAR(r.check.size_mm[0], 10.0, 0.1);
    CHECK_NEAR(r.check.volume_mm3, 4000.0, 40.0);

    o.loose = PrintLoose::Keep;
    r = made(s, o);
    CHECK_EQ(r.check.pieces, 2);
    CHECK(has_note(r, "2 separate pieces"));
}

CM_TEST(print, the_stand_holds_what_is_lowest) {
    PrintSoup s;   // two legs, one a little shorter, and a body on them
    box(s, {0, 0, 0}, {4, 4, 20});
    box(s, {12, 0, 0.3f}, {16, 4, 20});
    box(s, {0, 0, 20}, {16, 4, 40});
    for (const PrintStand kind : {PrintStand::Round, PrintStand::Square}) {
        PrintOptions o = quick(40);
        o.stand = kind;
        o.stand_height_mm = 4;
        o.stand_size_mm = 30;
        const PrintResult r = made(s, o);
        CHECK_EQ(r.check.pieces, 1);
        CHECK(r.contact_mm2 > 14);          // at least one whole leg
        CHECK_NEAR(r.check.size_mm[0], 30.0, 0.4);
        CHECK_NEAR(r.check.size_mm[1], 30.0, 0.4);
        CHECK(r.check.size_mm[2] > 42 && r.check.size_mm[2] < 44.1);   // the feet go into it
        const double stand = (kind == PrintStand::Round ? 3.14159 / 4 : 1.0) * 30 * 30 * 4;
        CHECK_NEAR(r.check.volume_mm3, stand + 2 * 4 * 4 * 20 + 16 * 4 * 20, 120.0);
        CHECK(r.notes.empty());
    }
}

CM_TEST(print, a_stand_of_its_own_width_reaches_under_the_weight) {
    PrintSoup s;   // leans far over
    box(s, {0, 0, 0}, {6, 6, 30});
    box(s, {6, 0, 24}, {40, 6, 30});
    PrintOptions o = quick(60);
    o.stand = PrintStand::Round;
    CHECK(!has_note(made(s, o), "fall over"));
    o.stand_size_mm = 14;
    CHECK(has_note(made(s, o), "fall over"));
}

CM_TEST(print, something_that_lies_can_stand) {
    PrintSoup s;   // 40 long, with a mark at its far end
    box(s, {0, 0, 0}, {40, 4, 2});
    box(s, {36, -4, 0}, {40, 8, 2});
    CHECK_NEAR(print_start_height(s.size()), 7.5, 1e-9);
    const auto middle = [](const PrintResult& r) {   // of the material: which end is heavy
        double sum = 0, volume = 0;
        for (const auto& t : r.mesh.triangles) {
            const auto &a = r.mesh.points[t[0]], &b = r.mesh.points[t[1]], &c = r.mesh.points[t[2]];
            const double v = a[0] * (double(b[1]) * c[2] - double(b[2]) * c[1]) + a[1] * (double(b[2]) * c[0] - double(b[0]) * c[2]) +
                             a[2] * (double(b[0]) * c[1] - double(b[1]) * c[0]);
            sum += v * (a[2] + b[2] + c[2]) / 4, volume += v;
        }
        return sum / volume;
    };
    const PrintSoup up = turned(s, PrintTurn::Upright), over = turned(s, PrintTurn::OtherEnd);
    CHECK_NEAR(up.size()[2], 40.0, 1e-4);
    const PrintResult a = made(up, quick(40)), b = made(over, quick(40));
    CHECK_NEAR(a.check.volume_mm3, 40 * 4 * 2 + 4 * 8 * 2, 12.0);
    CHECK_NEAR(b.check.volume_mm3, a.check.volume_mm3, 2.0);
    CHECK(middle(a) > 21);
    CHECK(middle(b) < 19);
}

CM_TEST(print, wrong_options_say_why) {
    PrintSoup s;
    box(s, {0, 0, 0}, {10, 10, 10});
    const auto error = [&](auto change) {
        PrintOptions o = quick(50);
        change(o);
        const PrintResult r = make_print(s, o);
        CHECK(!r.ok);
        CHECK_EQ(r.error, print_options_error(o, s.size()));
        return r.error;
    };
    CHECK(error([](PrintOptions& o) { o.height_mm = 5; }).find("needs 10 mm") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.height_mm = 1100; }).find("1000 mm is the most") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.height_mm = NAN; }).find("more than 0") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.wall_mm = 0; }).find("0.2 to 10") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.wall_mm = NAN; }).find("0.2 to 10") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.detail_mm = 1; }).find("smallest wall is 2.2") != std::string::npos);
    CHECK(error([](PrintOptions& o) { o.stand = PrintStand::Round, o.stand_height_mm = 0; }).find("stand's height") != std::string::npos);
    CHECK(!make_print(PrintSoup{}, quick(50)).error.empty());
    PrintSoup flat;
    quad(flat, {0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0});
    CHECK(make_print(flat, quick(50)).error.find("flat") != std::string::npos);
}

CM_TEST(print, it_can_be_cancelled) {
    PrintSoup s;
    box(s, {0, 0, 0}, {40, 40, 100});
    castlemist::core::JobProgress job;
    PrintOptions o = quick(200, 0.6);
    std::thread stopper([&] {
        while (job.state().step < 2 && !job.finished()) std::this_thread::yield();
        job.cancel();
    });
    const PrintResult r = make_print(s, o, &job);
    job.finish();
    stopper.join();
    CHECK(!r.ok);
    CHECK_EQ(r.error, std::string());
    CHECK(r.mesh.triangles.empty());
}

CM_TEST(print, any_values_give_a_closed_surface) {
    // Noise is the hardest case for marching cubes: every kind of cell, next to every other.
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> any(-1, 1);
    for (int round = 0; round < 4; ++round) {
        print::Grid grid;
        grid.reset({4, 4, 4});
        std::vector<float> value;
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) {
                    grid.add(x, y, z);
                    for (int v = 0; v < print::kBlock; ++v) {
                        const int p[3] = {x * 8 + (v & 7), y * 8 + (v >> 3 & 7), z * 8 + (v >> 6)};
                        const bool edge = *std::min_element(p, p + 3) == 0 || *std::max_element(p, p + 3) == 31;
                        value.push_back(edge ? 1.0f : any(rng) + (round == 3 ? 0.0f : 0.3f * static_cast<float>(round)));
                    }
                }
        const print::Mesh mesh = print::surface_of(grid, value, 1, print::Crew{4, nullptr});
        PrintMesh out;
        for (const print::V3& p : mesh.points) out.points.push_back({p.x, p.y, p.z});
        out.triangles = mesh.triangles;
        const PrintCheck c = check_print(out);
        CHECK(c.triangles > 10000);
        CHECK_EQ(c.bad_edges, size_t{0});
        CHECK_EQ(c.turned_edges, size_t{0});
        CHECK_EQ(c.flat_triangles, size_t{0});
    }
}

CM_TEST(print, the_check_finds_what_is_wrong) {
    PrintMesh m;
    m.points = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {0, 0, 10}};
    m.triangles = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    CHECK(check_print(m).closed());
    CHECK_NEAR(check_print(m).volume_mm3, 1000.0 / 6, 1e-3);
    PrintMesh bad = m;
    bad.triangles.pop_back();
    CHECK_EQ(check_print(bad).bad_edges, size_t{3});
    bad = m;
    std::swap(bad.triangles[0][0], bad.triangles[0][1]);
    CHECK_EQ(check_print(bad).turned_edges, size_t{3});
    bad = m;
    for (auto& t : bad.triangles) std::swap(t[0], t[1]);
    CHECK_EQ(check_print(bad).inside_out, 1);
    bad = m;
    bad.triangles.push_back({0, 0, 1});
    CHECK_EQ(check_print(bad).flat_triangles, size_t{1});
    CHECK(!check_print(PrintMesh{}).closed());
}

CM_TEST(print, the_file_is_a_binary_stl_and_reads_back) {
    PrintSoup s;
    box(s, {0, 0, 0}, {10, 10, 20});
    const PrintResult r = made(s, quick(20));
    const std::vector<uint8_t> bytes = stl_bytes(r.mesh);
    CHECK_EQ(bytes.size(), 84 + 50 * r.mesh.triangles.size());
    CHECK(std::memcmp(bytes.data(), "solid", 5) != 0);   // a reader would take it for the text kind
    uint32_t n = 0;
    std::memcpy(&n, &bytes[80], 4);
    CHECK_EQ(size_t{n}, r.mesh.triangles.size());
    PrintMesh back;
    CHECK(read_stl(bytes, back));
    const PrintCheck c = check_print(back);
    CHECK(c.closed());
    CHECK_EQ(c.triangles, r.check.triangles);
    CHECK_NEAR(c.volume_mm3, r.check.volume_mm3, 1e-6);
    std::vector<uint8_t> shorter = bytes;
    shorter.pop_back();
    CHECK(!read_stl(shorter, back));

    const std::filesystem::path dir = std::filesystem::path(CM_TEST_SCRATCH_DIR) / "print";
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / u8"Gr\u00f6\u00dfe.stl";
    const std::u8string u8 = file.u8string();
    std::string error;
    CHECK(write_stl(r.mesh, std::string(u8.begin(), u8.end()), &error));
    CHECK_EQ(std::filesystem::file_size(file), std::uintmax_t{bytes.size()});
    std::filesystem::remove_all(dir);
    CHECK(!write_stl(r.mesh, std::string(u8.begin(), u8.end()) + "/no/such.stl", &error));
    CHECK(!error.empty());
}

// ---- out of a model ---------------------------------------------------------------------

namespace {

/// A mesh of the box, in the game's space (Z down), wound @p wound the other way round.
ModelMeshCPU model_box(P lo, P hi, bool wound) {
    PrintSoup s;
    box(s, lo, hi);
    ModelMeshCPU m;
    for (const auto& t : s.triangles) {
        const auto &a = s.points[t.point[0]], &b = s.points[t.point[1]], &c = s.points[t.point[2]];
        float n[3] = {(b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]), (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                      (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])};
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        const auto first = static_cast<uint32_t>(m.vertices.size());
        for (const P& p : {a, b, c}) {
            GVertex v{};
            v.px = p[0], v.py = p[1], v.pz = -p[2];
            v.nx = n[0] / l, v.ny = n[1] / l, v.nz = -n[2] / l;
            m.vertices.push_back(v);
        }
        if (wound) m.indices.insert(m.indices.end(), {first, first + 2, first + 1});
        else m.indices.insert(m.indices.end(), {first, first + 1, first + 2});
    }
    return m;
}

} // namespace

CM_TEST(print, a_model_faces_out_however_it_is_wound) {
    for (const bool wound : {false, true}) {
        ModelPreview model;
        model.materials.resize(1);
        model.meshes.push_back(model_box({0, 0, 0}, {10, 10, 30}, wound));
        const PrintSoup s = print_soup(model);
        CHECK_EQ(s.triangles.size(), size_t{12});
        CHECK(s.left_out.empty());
        double volume = 0;
        for (const auto& t : s.triangles) {
            const auto &a = s.points[t.point[0]], &b = s.points[t.point[1]], &c = s.points[t.point[2]];
            volume += a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
        }
        CHECK_NEAR(volume / 6, 3000.0, 1.0);
        CHECK_NEAR(s.size()[2], 30.0, 1e-3);
    }
}

CM_TEST(print, glow_hidden_and_covered_parts_stay_out) {
    ModelPreview model;
    model.materials.resize(2);
    model.materials[1].isEffect = true;
    model.meshes.push_back(model_box({0, 0, 0}, {10, 10, 30}, false));
    model.meshes.push_back(model_box({20, 0, 0}, {30, 10, 30}, false));
    model.meshes.back().materialIndex = 1;
    model.meshes.push_back(model_box({40, 0, 0}, {50, 10, 30}, false));
    model.meshes.back().uvDiscarded = true;
    model.meshes.push_back(model_box({60, 0, 0}, {70, 10, 30}, false));
    PrintSoup s = print_soup(model);
    CHECK_EQ(s.triangles.size(), size_t{24});
    CHECK_EQ(s.left_out.size(), size_t{1});
    CHECK_EQ(s.left_out[0], std::string("Soft glow without a clear shape (1)"));
    const std::vector<int8_t> picked = {0, 0, 0, -1};
    s = print_soup(model, {}, &picked);
    CHECK_EQ(s.triangles.size(), size_t{12});
    CHECK_NEAR(s.size()[0], 10.0, 1e-3);
}

namespace {

/// A solid block, 40 wide and 40 tall, and a card 40 x 40 that stands beside it with a picture on it.
/// @p of(x, y) in -1..1, Y up: how much the picture shows there, 0..255.
template <class F>
ModelPreview block_with_card(bool glow, F&& of, float from = 10, int cards = 1) {
    constexpr int kSide = 128;
    ModelPreview m;
    m.materials.resize(2);
    ModelMaterialCPU& mat = m.materials[1];
    mat.diffuseTex = 0;
    if (glow) mat.isEffect = true;
    else mat.hasRenderState = true, mat.renderState = 0x6262000;   // One / InvSrcAlpha
    ModelTextureCPU t;
    t.width = t.height = kSide;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            const double v = of((x + 0.5) / kSide * 2 - 1, 1 - (y + 0.5) / kSide * 2);
            const auto c = static_cast<uint8_t>(std::clamp(v, 0.0, 255.0));
            for (int k = 0; k < 3; ++k) t.rgba.push_back(glow ? c : 200);
            t.rgba.push_back(glow ? 255 : c);
        }
    m.textures.push_back(std::move(t));
    m.meshes.push_back(model_box({0, 0, 0}, {10, 40, 40}, false));
    for (int i = 0; i < cards; ++i) {
        ModelMeshCPU card;
        card.materialIndex = 1;
        const float y = 20 + 0.4f * static_cast<float>(i);
        for (const std::array<float, 2>& at : {std::array<float, 2>{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
            GVertex v{};
            v.px = from + 40 * at[0], v.py = y, v.pz = -40 * at[1];
            v.ny = -1;
            v.u = at[0], v.v = 1 - at[1];
            card.vertices.push_back(v);
        }
        card.indices = {0, 1, 2, 0, 2, 3};
        m.meshes.push_back(std::move(card));
    }
    return m;
}

/// The points of @p mesh whose place on the card is @p in (its x, y in -1..1); the block is 40 mm tall.
template <class F>
size_t on_card(const PrintMesh& mesh, const PrintResult& r, F&& in) {
    const double left = -r.check.size_mm[0] / 2;
    return static_cast<size_t>(std::count_if(mesh.points.begin(), mesh.points.end(), [&](const auto& p) {
        const double x = (p[0] - left - 10) / 20 - 1, y = p[2] / 20 - 1;
        return x > -0.9 && in(x, y);
    }));
}

double soft_circle(double x, double y) { return 255 * std::clamp((0.7 - std::hypot(x, y)) / 0.1 + 0.5, 0.0, 1.0); }

} // namespace

CM_TEST(print, a_picture_that_glows_is_cut_out_round) {
    // The circle hangs beside the block: a bar in the picture holds it.
    const auto picture = [](double x, double y) { return std::max(soft_circle(x, y), std::abs(y) < 0.1 && x < 0 ? 255.0 : 0.0); };
    for (const bool glow : {true, false}) {
        const PrintSoup s = print_soup(block_with_card(glow, picture));
        CHECK_EQ(s.glow, glow ? 1 : 0);
        CHECK(s.left_out.empty() || !glow);
        const PrintResult r = made(s, quick(40));
        CHECK_EQ(r.check.pieces, 1);
        CHECK(r.smallest_wall_mm > 0.9);
        CHECK(on_card(r.mesh, r, [](double x, double y) { return std::hypot(x, y) < 0.85; }) > 100);
        CHECK_EQ(on_card(r.mesh, r, [](double x, double y) { return std::hypot(x, y) > 0.85 && x > -0.5; }), size_t{0});
        // Round, no steps: the rim is everywhere as far from the middle.
        double least = 9, most = 0;
        for (int i = 0; i < 36; ++i) {
            const double a = (i - 13.5) * 0.1;   // the side away from the bar
            double rim = 0;
            for (const auto& p : r.mesh.points) {
                const double x = (p[0] + r.check.size_mm[0] / 2 - 10) / 20 - 1, y = p[2] / 20 - 1;
                if (x > -0.4 && std::abs(std::remainder(std::atan2(y, x) - a, 6.2831853)) < 0.06) rim = std::max(rim, std::hypot(x, y));
            }
            if (i < 27) least = std::min(least, rim), most = std::max(most, rim);
        }
        CHECK(least > 0.68);
        CHECK(most - least < 0.03);
    }
}

CM_TEST(print, stripes_stand_apart_and_what_shows_more_is_thicker) {
    // Two bars, one half as bright as the other.
    const auto stripes = [](double, double y) { return std::abs(y - 0.5) < 0.2 ? 250.0 : std::abs(y + 0.5) < 0.2 ? 120.0 : 0.0; };
    const PrintSoup s = print_soup(block_with_card(true, stripes));
    const PrintResult r = made(s, quick(40));
    CHECK_EQ(on_card(r.mesh, r, [](double x, double y) { return x > -0.8 && std::abs(y) < 0.2; }), size_t{0});
    const auto thick = [&](double low, double high) {
        float a = 1e9f, b = -1e9f;
        for (const auto& p : r.mesh.points)
            if (const double y = p[2] / 20 - 1; p[0] > 0 && y > low && y < high) a = std::min(a, p[1]), b = std::max(b, p[1]);
        return b - a;
    };
    CHECK(thick(-0.8, -0.2) >= 0.9f);
    CHECK(thick(0.2, 0.8) > thick(-0.8, -0.2) + 0.2f);
}

CM_TEST(print, a_halo_without_a_shape_stays_out_and_is_named) {
    const PrintSoup s = print_soup(block_with_card(true, [](double x, double y) { return 200 * std::pow(std::max(0.0, 1 - std::hypot(x, y)), 1.5); }));
    CHECK_EQ(s.glow, 0);
    CHECK_EQ(s.triangles.size(), size_t{12});
    CHECK_EQ(print_left_out(s, {}).size(), size_t{1});
    CHECK_EQ(print_left_out(s, {})[0], std::string("Soft glow without a clear shape (1)"));
    // Nor something that shows nothing.
    const PrintSoup none = print_soup(block_with_card(true, [](double, double) { return 2.0; }));
    CHECK_EQ(none.triangles.size(), size_t{12});
    CHECK_EQ(print_left_out(none, {})[0], std::string("Parts that cannot be seen at this moment (1)"));
}

CM_TEST(print, layers_close_together_are_one_closed_sheet) {
    for (const int cards : {2, 5}) {
        const PrintResult r = made(print_soup(block_with_card(false, soft_circle, 0, cards)), quick(40));
        CHECK_EQ(r.check.pieces, 1);
        CHECK(r.smallest_wall_mm > 0.9);
        // No lump: as thick as the layers and a wall with its relief.
        float back = -1e9f, front = 1e9f;
        for (const auto& p : r.mesh.points)
            if (p[0] > 0) back = std::max(back, p[1]), front = std::min(front, p[1]);
        CHECK(back - front < 0.4f * static_cast<float>(cards - 1) + 2.4f);
    }
}

CM_TEST(print, left_out_parts_are_named_and_change_the_size) {
    const PrintSoup s = print_soup(block_with_card(true, soft_circle));
    PrintOptions o = quick(40);
    CHECK(print_left_out(s, o).empty());
    CHECK_NEAR(s.size(o)[0], 44.5, 1.0);
    o.glow = PrintExtra::LeaveOut;
    CHECK_NEAR(s.size(o)[0], 10.0, 1e-3);
    CHECK_EQ(print_left_out(s, o).size(), size_t{1});
    CHECK_EQ(print_left_out(s, o)[0], std::string("Glowing parts (1)"));
    CHECK_NEAR(made(s, o).check.volume_mm3, 16000, 100);

    PrintSoup only = s;
    std::erase_if(only.triangles, [](const PrintSoup::Triangle& t) { return t.kind == PrintKind::Body; });
    const PrintResult r = make_print(only, o);
    CHECK(!r.ok);
    CHECK(r.error.find("Nothing of it is solid") != std::string::npos);
}

CM_TEST(print, a_separate_file_fits_beside_the_first_with_a_gap) {
    // The card goes 6 mm into the block.
    const PrintSoup s = print_soup(block_with_card(true, [](double, double y) { return std::abs(y) < 0.6 ? 255.0 : 0.0; }, 4));
    PrintOptions o = quick(40);
    o.glow = PrintExtra::Separate;
    for (const double gap : {0.2, 0.6}) {
        o.gap_mm = gap;
        const PrintResult r = made(s, o);
        CHECK(r.extra_check.closed());
        CHECK_EQ(r.extra_check.pieces, 1);
        CHECK_EQ(r.check.pieces, 1);
        CHECK_NEAR(r.check.volume_mm3, 16000, 100);   // the first is only the block
        CHECK_NEAR(r.gap_mm, gap, 1e-6);
        // The same place and size: the block's side is at 10, the card starts a gap further and ends at 44.
        float wall = -1e9f, start = 1e9f, end = -1e9f, left = 1e9f;
        for (const auto& p : r.mesh.points) wall = std::max(wall, p[0]), left = std::min(left, p[0]);
        for (const auto& p : r.extra.points) start = std::min(start, p[0]), end = std::max(end, p[0]);
        CHECK_NEAR(wall - left, 10.0f, 0.1f);
        CHECK_NEAR(start - wall, static_cast<float>(gap), 0.08f);
        CHECK(end - left > 44.0f && end - left < 45.2f);   // its rim and its relief go a little further
        for (const PrintKind k : r.extra.kind) CHECK(k == PrintKind::Glow);
    }
    o.gap_mm = 5;
    CHECK(!print_options_error(o, s.size()).empty());
    o.gap_mm = 0.2;

    // Nothing solid: one file is all there is.
    PrintSoup only = s;
    std::erase_if(only.triangles, [](const PrintSoup::Triangle& t) { return t.kind == PrintKind::Body; });
    const PrintResult one = made(only, o);
    CHECK(one.extra.triangles.empty());
    CHECK(has_note(one, "all of it is in one file"));
    CHECK_EQ(print_second_path("C:/a.b/sword.stl"), std::string("C:/a.b/sword-separate.stl"));
    CHECK_EQ(print_second_path("a.b/sword"), std::string("a.b/sword-separate"));
}

CM_TEST(print, the_picture_before_is_as_big_as_the_print) {
    const PrintSoup s = print_soup(block_with_card(true, soft_circle));
    const PrintOptions o = quick(40);
    const PrintMesh before = print_outline(s, o);
    CHECK_EQ(before.kind.size(), before.triangles.size());
    CHECK(std::count(before.kind.begin(), before.kind.end(), PrintKind::Glow) > 20);
    CHECK_EQ(std::count(before.kind.begin(), before.kind.end(), PrintKind::Body), std::ptrdiff_t{12});
    P lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const P& p : before.points)
        for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    CHECK_NEAR(hi[2] - lo[2], 40.0f, 0.01f);
    CHECK_NEAR(hi[0] - lo[0], 44.5f, 1.0f);
}

namespace {

/// Boxes in one mesh: the material 0 is solid, 1 half see-through.
void add_boxes(ModelPreview& m, uint32_t material, const std::vector<std::pair<P, P>>& boxes) {
    if (m.materials.empty()) {
        m.materials.resize(2);
        m.materials[1].diffuseTex = 0;
        m.materials[1].hasRenderState = true, m.materials[1].renderState = 0x6262000;   // One / InvSrcAlpha
        ModelTextureCPU t;
        t.width = t.height = 8;
        for (int i = 0; i < 64; ++i) t.rgba.insert(t.rgba.end(), {200, 200, 200, 70});
        m.textures.push_back(std::move(t));
    }
    ModelMeshCPU mesh;
    mesh.materialIndex = material;
    for (const auto& [lo, hi] : boxes) {
        const ModelMeshCPU b = model_box(lo, hi, false);
        const auto first = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.insert(mesh.vertices.end(), b.vertices.begin(), b.vertices.end());
        for (const uint32_t i : b.indices) mesh.indices.push_back(first + i);
    }
    m.meshes.push_back(std::move(mesh));
}

/// Someone with a head, a body and two eyes who looks to -Y, and what they wear in one see-through mesh.
ModelPreview person(const std::vector<std::pair<P, P>>& worn) {
    ModelPreview m;
    add_boxes(m, 0, {{{-5, -5, 60}, {5, 5, 80}}});
    add_boxes(m, 0, {{{-10, -4, 0}, {10, 4, 60}}});
    for (const float x : {-3.0f, 1.5f}) {   // sheets, as the game has them
        ModelMeshCPU eye;
        eye.materialToken = castlemist::model::tokenizeBoneName("eye");
        for (const std::array<float, 2>& at : {std::array<float, 2>{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
            GVertex v{};
            v.px = x + 1.5f * at[0], v.py = -5.1f, v.pz = -72 - at[1];
            v.ny = -1;
            eye.vertices.push_back(v);
        }
        eye.indices = {0, 1, 2, 0, 2, 3};
        m.meshes.push_back(std::move(eye));
    }
    add_boxes(m, 1, worn);
    return m;
}

size_t hinted(const PrintSoup& s, PrintHint hint) {
    return static_cast<size_t>(std::count_if(s.triangles.begin(), s.triangles.end(), [&](const PrintSoup::Triangle& t) { return t.hint == hint; }));
}

const std::pair<P, P> kVeil{{-6, -7.2f, 58}, {6, -7, 82}}, kWing{{9, 3, 30}, {50, 3.2f, 70}};

} // namespace

CM_TEST(print, a_veil_over_a_face_goes_and_the_wings_stay) {
    const PrintSoup s = print_soup(person({kVeil, kWing}));   // one mesh, one material
    CHECK_EQ(s.see_through, 1);
    CHECK_EQ(hinted(s, PrintHint::OverFace), size_t{12});
    CHECK_EQ(hinted(s, PrintHint::RoundSomething), size_t{0});
    PrintOptions o = quick(80);
    CHECK_EQ(print_automatic(s, o).size(), size_t{1});
    CHECK(print_automatic(s, o)[0].find("veil over the face is left out") != std::string::npos);
    CHECK(print_left_out(s, o).empty());
    CHECK(!print_separates(s, o));
    const PrintResult r = made(s, o);
    CHECK(r.extra.triangles.empty());
    CHECK_NEAR(r.check.size_mm[0], 60.0, 1.5);   // with the wing
    CHECK_NEAR(r.check.size_mm[1], 10.1, 1.5);   // without the veil

    // What the user picks counts for all of them.
    o.see_through = PrintExtra::Solid;
    CHECK(print_automatic(s, o).empty());
    CHECK_NEAR(s.size(o)[1], 12.2, 0.01);
    CHECK_NEAR(s.size(o)[2], 82.0, 0.01);
    o.see_through = PrintExtra::LeaveOut;
    CHECK_NEAR(s.size(o)[0], 20.0, 0.01);
    CHECK_EQ(print_left_out(s, o).size(), size_t{1});
    o.see_through = PrintExtra::Separate;
    for (const PrintSoup::Triangle& t : s.triangles) CHECK(print_choice(t, o) == (t.kind == PrintKind::Body ? PrintExtra::Solid : PrintExtra::Separate));
}

CM_TEST(print, glasses_masks_and_bare_heads_have_no_veil) {
    // Two lenses; a sheet behind the head; one beside it.
    for (const auto& worn : {std::pair<P, P>{{-4, -6.2f, 71.3f}, {4, -6, 73.7f}}, {{-6, 7, 58}, {6, 7.2f, 82}}, {{7, -7, 58}, {19, -6.8f, 82}}})
        CHECK_EQ(hinted(print_soup(person({worn})), PrintHint::OverFace), size_t{0});
    // A solid mask over the face, with a veil on it: there is no face to see.
    ModelPreview masked = person({kVeil});
    add_boxes(masked, 0, {{{-5.5f, -6, 60}, {5.5f, -5.5f, 80}}});
    CHECK_EQ(hinted(print_soup(masked), PrintHint::OverFace), size_t{0});
    // A veil without anybody under it.
    ModelPreview alone;
    add_boxes(alone, 1, {kVeil});
    CHECK_EQ(hinted(print_soup(alone), PrintHint::OverFace), size_t{0});
    // Upside down in a move or in the export: the hint is the part's, not the pose's.
    CHECK_EQ(hinted(turned(print_soup(person({kVeil})), PrintTurn::OtherEnd), PrintHint::OverFace), size_t{12});
}

CM_TEST(print, glass_with_something_inside_gets_its_own_file) {
    const std::pair<P, P> foot{{-2, -2, -4}, {22, 22, 0}}, glass{{0, 0, 0}, {20, 20, 40}}, sand{{5, 5, 0.5f}, {15, 15, 22}};
    ModelPreview m;
    add_boxes(m, 0, {foot, sand});
    add_boxes(m, 1, {glass});
    const PrintSoup full = print_soup(m);
    CHECK_EQ(hinted(full, PrintHint::RoundSomething), size_t{12});
    PrintOptions o = quick(44);
    CHECK(print_separates(full, o));
    CHECK_EQ(print_automatic(full, o).size(), size_t{1});
    CHECK(print_automatic(full, o)[0].find("file of its own") != std::string::npos);
    const PrintResult two = made(full, o);
    CHECK(two.extra_check.closed());
    CHECK(two.extra_check.size_mm[2] > 38);
    CHECK(two.check.volume_mm3 < 24 * 24 * 4 + 10 * 10 * 22 + 60);   // the foot and the sand
    o.gap_mm = 5;   // the second file has one, whoever asked for it
    CHECK(make_print(full, o).error.find("gap") != std::string::npos);
    o.gap_mm = 0.1;
    o.see_through = PrintExtra::Solid;
    CHECK(!print_separates(full, o));
    CHECK(made(full, o).extra.triangles.empty());

    // Empty; and with something that stands beside it or on it.
    for (const std::vector<std::pair<P, P>>& solid : {std::vector<std::pair<P, P>>{foot}, {foot, {{24, 5, 0}, {34, 15, 22}}}, {foot, {{5, 5, 41}, {15, 15, 50}}}}) {
        ModelPreview e;
        add_boxes(e, 0, solid);
        add_boxes(e, 1, {glass});
        const PrintSoup empty = print_soup(e);
        CHECK_EQ(hinted(empty, PrintHint::RoundSomething), size_t{0});
        CHECK(made(empty, quick(44)).extra.triangles.empty());
    }
    // A layer of frost lies on the thing all over: there is nothing to see in it.
    ModelPreview frost;
    add_boxes(frost, 0, {{{0, 0, 0}, {20, 20, 40}}});
    add_boxes(frost, 1, {{{-0.4f, -0.4f, -0.4f}, {20.4f, 20.4f, 40.4f}}});
    CHECK_EQ(hinted(print_soup(frost), PrintHint::RoundSomething), size_t{0});
}

CM_TEST(print, a_pose_made_by_hand_is_printed) {
    const auto model = bendable_model();
    namespace ex = castlemist::extract;
    const auto rig = std::make_shared<const ex::PoseRig>(ex::pose_rig(model->joints, ex::rig_node_kinds(*model)));
    ex::PoseEditor pose(rig, ex::rest_pose(*rig));
    const PrintSoup rest = print_soup(*model);
    PrintPose mine;
    mine.by_hand = pose.world();
    const PrintSoup same = print_soup(*model, mine);
    CHECK_EQ(same.points.size(), rest.points.size());
    pose.set_turn(rig->find("ShoulderL"), {0, 90, 0});   // the arm goes out to the side
    mine.by_hand = pose.world();
    const PrintSoup out = print_soup(*model, mine);
    const auto widest = [](const PrintSoup& s) {
        float x = 0;
        for (const auto& p : s.points) x = std::max(x, std::fabs(p[0]));
        return x;
    };
    CHECK_NEAR(widest(same), widest(rest), 0.01f);
    CHECK(widest(out) > widest(rest) + 5);
    // A pose of another body is no pose of this one.
    mine.by_hand.pop_back();
    CHECK_NEAR(widest(print_soup(*model, mine)), widest(rest), 0.01f);
}
