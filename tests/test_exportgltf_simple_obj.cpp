/// @file
/// @brief Tests for the simple .obj (exportgltf/simple_obj.h): the file read back with the rules of the
///        addon it is for, the axes and the size, the detail level taken, and what simplifying keeps.

#include "test_framework.h"

#include "castlemist/exportgltf/simple_obj.h"
#include "castlemist/extract/model_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace castlemist::exportgltf;

namespace {

using P3 = std::array<double, 3>;
P3 minus(const P3& a, const P3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
P3 cross(const P3& a, const P3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double dot(const P3& a, const P3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/// The file as the addon RefOBJ takes it: `v` and `f` lines only; of a corner the number before a
/// slash; a number below 0 counts from the last point so far; a corner that names no point is
/// skipped; more than three corners are a fan. The rules are the addon's, the code is ours.
struct AddonModel {
    std::vector<P3> points;                       ///< in the world: metres, Y up, x turned over
    std::vector<std::array<int, 3>> faces;
    int skipped = 0, other_lines = 0;
    bool loads() const { return !points.empty() && !faces.empty(); }
};
AddonModel addon_read(const std::string& text) {
    AddonModel m;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string kind;
        words >> kind;
        if (kind == "v") {
            float x = 0, y = 0, z = 0;
            words >> x >> y >> z;
            m.points.push_back({-double(x), double(y), double(z)});
        } else if (kind == "f") {
            std::vector<int> at;
            for (std::string w; words >> w;) {
                const int n = std::atoi(w.substr(0, w.find('/')).c_str()), count = static_cast<int>(m.points.size());
                const int i = n > 0 ? n - 1 : n < 0 ? count + n : -1;
                if (i >= 0 && i < count) at.push_back(i);
                else ++m.skipped;
            }
            for (size_t k = 2; k < at.size(); ++k) m.faces.push_back({at[0], at[k - 1], at[k]});
        } else if (!kind.empty() && kind[0] != '#') {
            ++m.other_lines;
        }
    }
    return m;
}
/// Whether the addon draws the face with "Backface culling" on, seen from @p eye.
bool addon_draws(const AddonModel& m, const std::array<int, 3>& f, const P3& eye) {
    const P3 &a = m.points[size_t(f[0])], &b = m.points[size_t(f[1])], &c = m.points[size_t(f[2])];
    return dot(cross(minus(c, a), minus(b, a)), minus(eye, a)) > 0;
}

/// A ball in the game's space (Z down, left-handed), each corner a point of its own, as the seams of a
/// real model have it. @p step: every how many-th ring and slice.
std::vector<uint32_t> ball_faces(int n, int step) {
    std::vector<uint32_t> out;
    const auto at = [n](int r, int s) { return static_cast<uint32_t>(r * (n + 1) + s); };
    for (int r = 0; r < n; r += step)
        for (int s = 0; s < n; s += step) {
            const uint32_t a = at(r, s), b = at(r, s + step), c = at(r + step, s + step), d = at(r + step, s);
            for (const uint32_t i : {a, b, c, a, c, d}) out.push_back(i);
        }
    return out;
}
ModelMeshCPU ball(int n, float radius, float cx = 0) {
    ModelMeshCPU m;
    for (int r = 0; r <= n; ++r)
        for (int s = 0; s <= n; ++s) {
            const double t = 3.14159265358979 * r / n, p = 2 * 3.14159265358979 * (s % n) / n;
            GVertex v{};
            v.px = cx + radius * float(r % n ? std::sin(t) * std::cos(p) : 0), v.py = radius * float(r % n ? std::sin(t) * std::sin(p) : 0);
            v.pz = -radius * float(std::cos(t));
            m.vertices.push_back(v);
        }
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    m.indices = ball_faces(n, 1);
    return m;
}
ModelMeshCPU quad(float x0, float x1, float y, float top) {
    ModelMeshCPU m;
    for (const auto& c : {std::array<float, 2>{x0, 0}, {x1, 0}, {x1, -top}, {x0, -top}}) {
        GVertex v{};
        v.px = c[0], v.py = y, v.pz = c[1];
        m.vertices.push_back(v);
    }
    m.vertexCount = 4;
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

/// Edges with a triangle on one side only.
size_t open_edges(const SimpleMesh& m) {
    std::map<std::pair<uint32_t, uint32_t>, int> n;
    for (const auto& f : m.faces)
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t a = f[k], b = f[(k + 1) % 3];
            n[{std::min(a, b), std::max(a, b)}] += a < b ? 1 : -1;
        }
    return static_cast<size_t>(std::count_if(n.begin(), n.end(), [](const auto& e) { return e.second != 0; }));
}
double volume(const SimpleMesh& m) {
    double v = 0;
    for (const auto& f : m.faces) {
        const auto p = [&](size_t k) { return P3{m.points[f[k]][0], m.points[f[k]][1], m.points[f[k]][2]}; };
        v += dot(p(0), cross(p(1), p(2))) / 6;
    }
    return v;
}
double area(const SimpleMesh& m) {
    double sum = 0;
    for (const auto& f : m.faces) {
        const auto p = [&](size_t k) { return P3{m.points[f[k]][0], m.points[f[k]][1], m.points[f[k]][2]}; };
        const P3 n = cross(minus(p(1), p(0)), minus(p(2), p(0)));
        sum += std::sqrt(dot(n, n)) / 2;
    }
    return sum;
}

} // namespace

CM_TEST(exportgltf_simple_obj, the_addon_reads_the_file_in_metres_and_the_right_way_up) {
    ModelPreview m;
    // A tetrahedron with a corner 39.37 units east, one as far up and one as far north.
    ModelMeshCPU t;
    for (const auto& p : {std::array<float, 3>{0, 0, 0}, {39.37f, 0, 0}, {0, 39.37f, 0}, {0, 0, -39.37f}}) {
        GVertex v{};
        v.px = p[0], v.py = p[1], v.pz = p[2];
        t.vertices.push_back(v);
    }
    t.vertexCount = 4;
    t.indices = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    const auto outward = [&](size_t i) {   // away from the middle in the game's space, whose hand is the left
        const auto p = [&](size_t k) { const GVertex& v = t.vertices[t.indices[i + k]]; return P3{v.px, v.py, v.pz}; };
        return dot(cross(minus(p(1), p(0)), minus(p(2), p(0))), minus(p(0), P3{9.8, 9.8, -9.8}));
    };
    for (size_t i = 3; i < t.indices.size(); i += 3) CHECK((outward(i) > 0) == (outward(0) > 0));
    if (outward(0) < 0)
        for (size_t i = 0; i < t.indices.size(); i += 3) std::swap(t.indices[i + 1], t.indices[i + 2]);
    m.meshes.push_back(t);

    const SimpleResult r = make_simple(simple_source(m), kSimpleFaces);
    CHECK_EQ(r.mesh.faces.size(), size_t{4});
    const AddonModel a = addon_read(simple_obj_text(r.mesh));
    CHECK(a.loads());
    CHECK_EQ(a.skipped, 0);
    CHECK_EQ(a.other_lines, 0);
    CHECK_EQ(a.points.size(), size_t{4});
    CHECK_EQ(a.faces.size(), size_t{4});
    // The game's own position: x east, y up, z north, in metres.
    std::set<std::array<long, 3>> at;
    for (const P3& p : a.points) at.insert({std::lround(p[0] * 1000), std::lround(p[1] * 1000), std::lround(p[2] * 1000)});
    const std::set<std::array<long, 3>> want{{0, 0, 0}, {1000, 0, 0}, {0, 1000, 0}, {0, 0, 1000}};
    CHECK(at == want);
    // Seen from far out on the slanted side only that side is drawn; from below, west and south the other three.
    const auto drawn = [&](const P3& eye) { return std::count_if(a.faces.begin(), a.faces.end(), [&](const auto& f) { return addon_draws(a, f, eye); }); };
    CHECK_EQ(drawn({9, 9, 9}), 1);
    CHECK_EQ(drawn({-9, -9, -9}), 3);
}

CM_TEST(exportgltf_simple_obj, a_ball_keeps_its_shape_without_holes) {
    ModelPreview m;
    m.meshes.push_back(ball(48, 39.37f));
    const SimpleSource s = simple_source(m);
    CHECK_EQ(s.levels.size(), size_t{1});
    CHECK_EQ(open_edges(s.levels[0]), size_t{0});   // the seams are joined
    CHECK(volume(s.levels[0]) > 4.1);               // and the outside is out
    for (const int want : {1000, 300, 100}) {
        const SimpleResult r = make_simple(s, want);
        CHECK(r.mesh.faces.size() <= size_t(want));
        CHECK(r.mesh.faces.size() >= size_t(want) - 2);
        CHECK_EQ(open_edges(r.mesh), size_t{0});
        CHECK(volume(r.mesh) > (want >= 300 ? 4.0 : 3.7) && volume(r.mesh) < 4.4);
        for (const double d : r.mesh.size()) CHECK_NEAR(d, 2.0, want >= 300 ? 0.05 : 0.15);
        CHECK_EQ(r.model_faces, static_cast<int>(s.levels[0].faces.size()));
        const AddonModel a = addon_read(simple_obj_text(r.mesh));
        CHECK_EQ(a.faces.size(), r.mesh.faces.size());
        CHECK_EQ(a.skipped, 0);
        // From any side, what faces the eye is drawn: about half.
        const auto n = std::count_if(a.faces.begin(), a.faces.end(), [&](const auto& f) { return addon_draws(a, f, {0, 0, 50}); });
        CHECK(n > want / 4 && n < want * 3 / 4);
    }
}

CM_TEST(exportgltf_simple_obj, a_flat_sheet_costs_no_corner_and_a_thin_board_does_not_go) {
    SimpleMesh sheet, both;
    constexpr uint32_t n = 20;
    for (uint32_t y = 0; y <= n; ++y)
        for (uint32_t x = 0; x <= n; ++x) sheet.points.push_back({float(x) / n, float(y) / n, 0});
    for (uint32_t y = 0; y < n; ++y)
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t a = y * (n + 1) + x;
            sheet.faces.push_back({a, a + 1, a + n + 2});
            sheet.faces.push_back({a, a + n + 2, a + n + 1});
        }
    const SimpleMesh one = simplify_mesh(sheet, 20);
    CHECK(!one.empty() && one.faces.size() <= 20);
    CHECK_NEAR(area(one), 1.0, 1e-4);
    // Two sides back to back have no rim: only the area tells that a board shrinks.
    both = sheet;
    for (const auto& f : sheet.faces) both.faces.push_back({f[0], f[2], f[1]});
    const SimpleMesh two = simplify_mesh(both, 20);
    CHECK(!two.empty() && two.faces.size() <= 20);
    CHECK_NEAR(area(two), 2.0, 0.02);
}

CM_TEST(exportgltf_simple_obj, the_games_own_level_comes_first) {
    ModelPreview m;
    m.meshes.push_back(ball(32, 100));
    m.meshes[0].lodIndices = {ball_faces(32, 2), ball_faces(32, 4)};
    const SimpleSource s = simple_source(m);
    CHECK_EQ(s.levels.size(), size_t{3});
    if (s.levels.size() != 3) return;
    const auto faces = [&](size_t i) { return static_cast<int>(s.levels[i].faces.size()); };
    CHECK(faces(0) > faces(1) && faces(1) > faces(2));
    // Just as many as a level has: that level as it is.
    SimpleResult r = make_simple(s, faces(1));
    CHECK_EQ(r.level, 1);
    CHECK_EQ(r.mesh.faces.size(), size_t(faces(1)));
    CHECK(r.mesh.points == s.levels[1].points);
    // Between two: the finer of them, made simpler.
    r = make_simple(s, faces(1) + 10);
    CHECK_EQ(r.level, 0);
    CHECK(r.mesh.faces.size() <= size_t(faces(1) + 10));
    // Fewer than the last has: from the last.
    r = make_simple(s, 30);
    CHECK_EQ(r.level, 2);
    CHECK_EQ(r.level_faces, faces(2));
    CHECK(!r.mesh.empty() && r.mesh.faces.size() <= 30);
    // More than all: the model itself.
    r = make_simple(s, kSimpleFacesMax);
    CHECK_EQ(r.level, 0);
    CHECK_EQ(r.mesh.faces.size(), size_t(faces(0)));
}

CM_TEST(exportgltf_simple_obj, only_the_parts_on_show_and_no_light) {
    ModelPreview m;
    m.materials.resize(2);
    m.materials[1].isEffect = true;   // light added to what is behind it
    m.meshes.push_back(quad(0, 10, 0, 10));
    m.meshes.push_back(quad(20, 30, 0, 10));
    m.meshes.push_back(quad(40, 50, 0, 10));
    m.meshes[2].materialIndex = 1;
    SimpleSource s = simple_source(m);
    CHECK_EQ(s.levels[0].faces.size(), size_t{4});
    CHECK_EQ(s.light_parts, 1);
    const std::vector<int8_t> second_hidden{0, -1, 0}, none{-1, -1, -1}, glow{-1, -1, 1};
    s = simple_source(m, &second_hidden);
    CHECK_EQ(s.levels[0].faces.size(), size_t{2});
    CHECK_NEAR(s.levels[0].size()[0], 10 / kGameUnitsPerMetre, 1e-3);
    CHECK(simple_source(m, &none).empty());
    CHECK(make_simple(simple_source(m, &none), 1000).mesh.empty());
    // A model that is only light is better than no file.
    s = simple_source(m, &glow);
    CHECK_EQ(s.light_parts, 0);
    CHECK_EQ(s.levels.empty() ? size_t{0} : s.levels[0].faces.size(), size_t{2});
}

CM_TEST(exportgltf_simple_obj, bad_corners_are_left_out) {
    ModelPreview m;
    m.meshes.push_back(quad(0, 10, 0, 10));
    m.meshes[0].vertices[3].px = std::nanf("");
    m.meshes[0].indices.insert(m.meshes[0].indices.end(), {0, 1, 99, 1, 1, 2, 0});
    const SimpleSource s = simple_source(m);
    CHECK_EQ(s.levels.size(), size_t{1});
    CHECK_EQ(s.levels[0].faces.size(), size_t{1});
    CHECK(simple_source(ModelPreview{}).empty());
}

CM_TEST(exportgltf_simple_obj, it_stops_when_it_is_not_wanted_any_more) {
    ModelPreview m;
    m.meshes.push_back(ball(48, 39.37f));
    CHECK(make_simple(simple_source(m), 100, [] { return true; }).mesh.empty());
}

CM_TEST(exportgltf_simple_obj, names_the_addon_can_open_and_the_file_on_disk) {
    CHECK_EQ(simple_obj_name("Oak Chair 12"), std::string("Oak Chair 12"));
    CHECK_EQ(simple_obj_name("a/b\\c:d"), std::string("a_b_c_d"));
    CHECK_EQ(simple_obj_name("St\xC3\xBChle"), std::string("St_hle"));
    CHECK_EQ(simple_obj_name(" ..x.. "), std::string("x"));
    CHECK_EQ(simple_obj_name("\xE6\xA4\x85"), std::string("model"));
    CHECK_EQ(simple_obj_name(""), std::string("model"));
    CHECK_EQ(simple_obj_name(std::string(300, 'a')).size(), size_t{80});

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cm_test_simple_obj";
    fs::create_directories(dir);
    ModelPreview m;
    m.meshes.push_back(quad(0, 10, 0, 10));
    const SimpleMesh mesh = simple_source(m).levels.at(0);
    std::string error;
    CHECK(write_simple_obj(mesh, (dir / "a.obj").string(), &error));
    std::ifstream f(dir / "a.obj", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(f), {}};
    f.close();
    CHECK_EQ(text, simple_obj_text(mesh));
    CHECK(addon_read(text).loads());
    CHECK(!write_simple_obj(SimpleMesh{}, (dir / "b.obj").string(), &error));
    CHECK(!error.empty());
    CHECK(!fs::exists(dir / "b.obj"));
    CHECK(!write_simple_obj(mesh, (dir / "none" / "b.obj").string(), &error));
    std::error_code ec;
    fs::remove_all(dir, ec);
}
