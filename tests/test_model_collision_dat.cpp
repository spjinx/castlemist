/// @file
/// @brief Model collision files (hvkC) on the real archive: the entry of the
///        reference picture, files with states and blockers, how the collision sits on
///        its model, a census of every file, and the glTF export.

#include "collision_shot.h"
#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/collision_preview.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/model_collision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace fmt = castlemist::format;
namespace fixture = castlemist::test::gw2;

/// The archive and its index, opened for one test.
struct Archive {
    Gw2Dat dat;
    bool ok = false;
    Archive() {
        const char* dat_path = std::getenv("GW2_TEST_DAT");
        const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
        if (!dat_path || !index_path || !std::filesystem::exists(dat_path) || !std::filesystem::exists(index_path)) return;
        if (!fixture::ensure_template()) return;
        load_dat_file(dat, dat_path);
        std::string error;
        if (!db::open(std::filesystem::path(index_path).wstring(), error)) {
            castlemist::test::fail(__FILE__, __LINE__, error);
            return;
        }
        db::bind_archive(db::archive_identity_of(dat).to_string());
        ok = db::usable_for_archive();
    }
    ~Archive() {
        db::close();
        db::bind_archive({});
    }
    std::vector<uint8_t> file(uint32_t file_id) {
        uint32_t base = 0, row = 0;
        if (!mft_row_of_file_id(dat, file_id, base, row)) return {};
        return fixture::row_bytes(dat, row);
    }
    fmt::ModelCollision collision(uint32_t file_id) {
        fmt::ModelCollision c;
        std::string error;
        const auto r = fmt::read_model_collision(file(file_id), c, &error);
        if (r != fmt::ModelCollisionRead::Ok) castlemist::test::fail(__FILE__, __LINE__, std::to_string(file_id) + ": " + error);
        return c;
    }
};

#define NEED_ARCHIVE(a)                                                                              \
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat, an index and a struct template"); \
    Archive a;                                                                                       \
    if (!a.ok) SKIP_NO_DATA("set GW2_TEST_DAT, GW2_TEST_INDEX_DB and GW2_TEST_TEMPLATE")

struct Box {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    bool any = false;
    void add(float x, float y, float z) {
        const float p[3] = {x, y, z};
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
        any = true;
    }
};

double box_iou(const Box& a, const Box& b) {
    double inter = 1, va = 1, vb = 1;
    for (int k = 0; k < 3; ++k) {
        // A flat box still has a thickness to compare.
        const double pad = 0.5;
        const double alo = a.lo[k] - pad, ahi = a.hi[k] + pad, blo = b.lo[k] - pad, bhi = b.hi[k] + pad;
        inter *= std::max(0.0, std::min(ahi, bhi) - std::max(alo, blo));
        va *= ahi - alo;
        vb *= bhi - blo;
    }
    return inter / (va + vb - inter);
}

/// The collision's box with each axis scaled by +-32: bit k of @p signs negates axis k.
Box collision_box(const fmt::ModelCollision& c, int signs) {
    Box b;
    for (const fmt::CollisionPart& p : c.parts)
        for (size_t i = 0; i + 2 < p.vertices.size(); i += 3)
            b.add(p.vertices[i] * (signs & 1 ? -32.0f : 32.0f), p.vertices[i + 1] * (signs & 2 ? -32.0f : 32.0f),
                  p.vertices[i + 2] * (signs & 4 ? -32.0f : 32.0f));
    return b;
}

Box model_box(const ModelPreview& m) {
    Box b;
    for (const ModelMeshCPU& mesh : m.meshes)
        for (const GVertex& v : mesh.vertices) b.add(v.px, v.py, v.pz);
    return b;
}

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

std::vector<std::string> state_names(const fmt::ModelCollision& c) {
    std::vector<std::string> v;
    for (size_t i = 0; i < c.states.size(); ++i) {
        const std::string label = ex::collision_state_label(c, i);
        v.push_back(label.substr(0, label.find(' ')));
    }
    return v;
}

constexpr uint32_t kPictureCollision = 2141258;   // "Crashedkralkatorric", the reference picture
constexpr uint32_t kPictureAlias = 2908172;       // the same entry's other fileId
constexpr uint32_t kPictureModel = 2141348;
constexpr int kZFlip = 4;

} // namespace

// The entry in the reference picture (2026-12-19): the other browser shows
// "6 meshes - 143,224 triangles", a state list and model 2141348.
CM_TEST(model_collision_dat, the_reference_picture_entry_reads_as_shown) {
    NEED_ARCHIVE(a);
    const fmt::ModelCollision c = a.collision(kPictureCollision);
    CHECK_EQ(c.version, 16);
    CHECK_EQ(c.parts.size(), size_t{6});
    CHECK_EQ(c.triangles(), size_t{143224});
    CHECK_EQ(c.blockers.size(), size_t{0});
    CHECK_EQ(c.states.size(), size_t{3});
    CHECK(state_names(c) == std::vector<std::string>({"tail", "crashed", "zeropose"}));
    for (const fmt::CollisionState& s : c.states) CHECK(s.parts == std::vector<uint32_t>({0, 1, 2, 3, 4, 5}));
    CHECK_EQ(c.flags, 0u);
    CHECK_EQ(c.bad_references, size_t{0});
    for (const fmt::CollisionPart& p : c.parts) CHECK_EQ(p.dropped_triangles, size_t{0});
    std::printf("\n");
    for (const ex::CollisionFact& f : ex::collision_facts(c)) std::printf("    %-22s %s\n", f.name.c_str(), f.value.c_str());

    // Both fileIds of the entry are the same bytes.
    CHECK(a.file(kPictureAlias) == a.file(kPictureCollision));

    // The view: six meshes, six colours, framed.
    const auto m = ex::build_collision_preview(c, {});
    CHECK_EQ(m->meshes.size(), size_t{6});
    CHECK_EQ(m->totalTris, 143224u);
    CHECK(m->radius > 100.0f && std::isfinite(m->radius));
    for (size_t i = 0; i < m->meshes.size(); ++i) CHECK_EQ(m->meshes[i].meshName, "part " + std::to_string(i));
}

CM_TEST(model_collision_dat, the_index_names_the_model_from_either_file_id) {
    NEED_ARCHIVE(a);
    if (!db::status().clue_tables) SKIP_NO_DATA("the index has no manifest rows");
    for (uint32_t id : {kPictureCollision, kPictureAlias}) {
        const auto link = db::collision_model_link(id);
        CHECK(link.has_value());
        if (!link) continue;
        CHECK_EQ(link->model_file_id, kPictureModel);
        CHECK(link->asset_path.ends_with("Crashedkralkatorric.amdl2"));
    }
    // And back again: the model's collision is this entry.
    const auto back = db::model_collision_file_id(kPictureModel);
    CHECK(back.has_value() && *back == kPictureCollision);
    CHECK(!db::collision_model_link(0));
    CHECK(!db::collision_model_link(kPictureModel));   // a model is no collision file
}

// The extraction the browser runs on a click: the entry arrives as a model, with the
// collision kept for the state list.
CM_TEST(model_collision_dat, the_browser_extraction_gives_a_model_to_draw) {
    NEED_ARCHIVE(a);
    uint32_t base = 0, row = 0;
    CHECK(mft_row_of_file_id(a.dat, kPictureCollision, base, row));
    const ExtractedEntry e = extract_entry_indexed(a.dat.file_info.file_path, a.dat.mft_data_list[row], row);
    CHECK(e.kind == PreviewKind::Model);
    CHECK(e.collision != nullptr && e.model != nullptr);
    if (!e.collision || !e.model) return;
    CHECK_EQ(e.collision->data.triangles(), size_t{143224});
    CHECK_EQ(e.model->meshes.size(), size_t{6});

    // The existing glTF export takes it as it is: six meshes, each material in its colour.
    const std::filesystem::path out = std::filesystem::temp_directory_path() / "cm_test_model_collision_dat" / "picture.glb";
    std::filesystem::create_directories(out.parent_path());
    std::filesystem::remove(out);
    const auto r = castlemist::exportgltf::export_model_gltf(*e.model, out.string(), {});
    CHECK(r.ok);
    if (!r.ok) std::printf("    export: %s\n", r.error.c_str());
    CHECK(std::filesystem::exists(out) && std::filesystem::file_size(out) > 1000000);
    std::printf("\n    glTF export: %llu bytes\n", static_cast<unsigned long long>(std::filesystem::file_size(out)));
    std::filesystem::remove_all(out.parent_path());
}

// Files whose states differ: a gate (open / close, with a blocker) and a lever (on / off).
CM_TEST(model_collision_dat, states_pick_different_parts_and_blockers) {
    NEED_ARCHIVE(a);
    const fmt::ModelCollision gate = a.collision(107745);   // Charrgiantgeargate
    CHECK_EQ(gate.parts.size(), size_t{2});
    CHECK_EQ(gate.blockers.size(), size_t{1});
    CHECK(state_names(gate) == std::vector<std::string>({"open", "close", "navmesh", "zeropose"}));
    CHECK(ex::collision_view_parts(gate, 0) == std::vector<uint32_t>({0}));
    CHECK(ex::collision_view_parts(gate, 1) == std::vector<uint32_t>({0, 1}));
    CHECK(ex::collision_view_blockers(gate, 0).empty());
    CHECK(ex::collision_view_blockers(gate, 1) == std::vector<uint32_t>({0}));
    ex::CollisionView closed;
    closed.state = 1;
    const auto m = ex::build_collision_preview(gate, closed);
    CHECK_EQ(m->meshes.size(), size_t{3});
    if (m->meshes.size() == 3) {
        CHECK_EQ(m->meshes[2].meshName, std::string("blocker 0"));
        // Sixteen points, an eight-sided prism: 24 edges.
        CHECK_EQ(gate.blockers[0].vertices.size(), size_t{48});
        CHECK_EQ(m->meshes[2].vertices.size(), size_t{24 * 6});
    }

    const fmt::ModelCollision lever = a.collision(1228149);   // Wvwlever
    CHECK(state_names(lever) == std::vector<std::string>({"on", "off", "zeropose"}));
    CHECK(ex::collision_view_parts(lever, 0) == std::vector<uint32_t>({0}));
    CHECK(ex::collision_view_parts(lever, 1).empty());
    CHECK(ex::collision_view_parts(lever, 2) == std::vector<uint32_t>({1}));

    // A file with no shapes at all reads, and draws nothing.
    const fmt::ModelCollision none = a.collision(3762077);
    CHECK(none.parts.empty() && none.states.empty());
    CHECK(ex::build_collision_preview(none, {})->meshes.empty());
}

// Where the collision sits on its model: a stored point (x, y, z) at (32x, 32y, -32z),
// as on a map (gw2-world-frame.md 7.2-7.3). Measured on the picture's pair and on a
// spread of manifest pairs, against every other choice of axis signs.
CM_TEST(model_collision_dat, the_collision_fits_its_model_at_32x_with_z_flipped) {
    NEED_ARCHIVE(a);
    if (!db::status().clue_tables) SKIP_NO_DATA("the index has no manifest rows");
    ModelLoadOptions opts;
    opts.wantGame = false;
    opts.decodeTextures = false;
    opts.resolveAnimImports = false;

    {
        const fmt::ModelCollision c = a.collision(kPictureCollision);
        const auto model = load_model_by_fileid(a.dat, kPictureModel, opts);
        CHECK(model != nullptr && !model->meshes.empty());
        if (!model) return;
        const Box vis = model_box(*model);
        std::printf("\n    picture pair: box IoU by axis signs (x y z):");
        double best = 0;
        int best_signs = -1;
        for (int signs = 0; signs < 8; ++signs) {
            const double v = box_iou(vis, collision_box(c, signs));
            std::printf(" %c%c%c %.3f", signs & 1 ? '-' : '+', signs & 2 ? '-' : '+', signs & 4 ? '-' : '+', v);
            if (v > best) { best = v; best_signs = signs; }
        }
        std::printf("\n");
        const Box hull = collision_box(c, kZFlip);
        std::printf("    model box      (%.0f %.0f %.0f) .. (%.0f %.0f %.0f)\n", vis.lo[0], vis.lo[1], vis.lo[2], vis.hi[0],
                    vis.hi[1], vis.hi[2]);
        std::printf("    collision box  (%.0f %.0f %.0f) .. (%.0f %.0f %.0f)\n", hull.lo[0], hull.lo[1], hull.lo[2],
                    hull.hi[0], hull.hi[1], hull.hi[2]);
        CHECK_EQ(best_signs, kZFlip);
    }

    // Every 40th hvkC that has shapes and a model.
    std::vector<double> iou[8], ratio[3];
    size_t tried = 0, flip_best = 0, n = 0;
    for (uint32_t base : db::packfiles_with_chunk("havk", 16)) {
        if (n++ % 40 != 0) continue;
        uint32_t row = 0;
        if (!mft_row_of_base_id(a.dat, base, row)) continue;
        const std::vector<uint8_t> bytes = fixture::row_bytes(a.dat, row);
        if (!castlemist::core::is_packfile(bytes, "hvkC")) continue;
        fmt::ModelCollision c;
        if (fmt::read_model_collision(bytes, c) != fmt::ModelCollisionRead::Ok || c.triangles() == 0) continue;
        std::optional<db::CollisionModelLink> link;
        for (uint32_t id : get_by_file_id(a.dat, base))
            if ((link = db::collision_model_link(id))) break;
        if (!link) continue;
        std::shared_ptr<ModelPreview> model;
        try {
            model = load_model_by_fileid(a.dat, link->model_file_id, opts);
        } catch (const std::exception&) {
        }
        if (!model || model->meshes.empty()) continue;
        const Box vis = model_box(*model);
        if (!vis.any) continue;
        ++tried;
        double best = -1;
        int best_signs = 0;
        for (int signs = 0; signs < 8; ++signs) {
            const double v = box_iou(vis, collision_box(c, signs));
            iou[signs].push_back(v);
            if (v > best) { best = v; best_signs = signs; }
        }
        if (best_signs == kZFlip) ++flip_best;
        const Box hull = collision_box(c, 0);
        for (int k = 0; k < 3; ++k)
            if (hull.hi[k] - hull.lo[k] > 1.0f) ratio[k].push_back((vis.hi[k] - vis.lo[k]) / ((hull.hi[k] - hull.lo[k]) / 32.0));
    }
    std::printf("    %zu model and collision pairs measured\n", tried);
    std::printf("    model extent / stored collision extent, median: x %.2f  y %.2f  z %.2f\n", median(ratio[0]),
                median(ratio[1]), median(ratio[2]));
    std::printf("    box IoU at 32x, median, by axis signs (x y z):");
    for (int signs = 0; signs < 8; ++signs)
        std::printf(" %c%c%c %.3f", signs & 1 ? '-' : '+', signs & 2 ? '-' : '+', signs & 4 ? '-' : '+', median(iou[signs]));
    std::printf("\n    z flipped fits best in %zu of %zu pairs\n", flip_best, tried);
    CHECK(tried >= 30);
    for (int signs = 0; signs < 8; ++signs)
        if (signs != kZFlip) CHECK(median(iou[signs]) <= median(iou[kZFlip]));
    CHECK(median(iou[kZFlip]) >= 0.3);
}

// The picture entry as the model renderer draws it, on a hidden window: all six parts show,
// each in its own colour, and the model in grey when it is on. Set CM_COLLISION_SHOT_DIR
// to a folder to keep the frames as .bmp files.
CM_TEST(model_collision_dat, the_reference_picture_entry_is_drawn_in_six_colours) {
    NEED_ARCHIVE(a);
    if (!collision_shot::have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    namespace r = castlemist::render;
    const char* keep = std::getenv("CM_COLLISION_SHOT_DIR");
    const std::filesystem::path dir = keep && *keep ? std::filesystem::path(keep) : std::filesystem::path();
    const fmt::ModelCollision c = a.collision(kPictureCollision);
    HWND wnd = collision_shot::window(1024, 768);
    CHECK(wnd != nullptr);
    const bool grid = r::show_grid();
    const r::GizmoMode gizmo = r::gizmo_mode();
    CHECK(r::initialize(wnd));
    r::set_show_grid(false);
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_mode(r::RenderMode::Full);

    r::set_model(*ex::build_collision_preview(c, {}));
    CHECK_EQ(r::submesh_count(), 6);
    int seen = 0;
    for (int turn = 0; turn < 2; ++turn) {   // from the front, then from a quarter turn round
        if (turn) r::orbit(1.5f, 0.3f);
        const collision_shot::Frame f = collision_shot::grab(turn ? "picture_turned" : "picture", dir);
        CHECK(f.ok());
        CHECK(collision_shot::covered(f) > 20000);
        std::printf("\n    %s: covered %d; parts", turn ? "turned" : "front", collision_shot::covered(f));
        int here = 0;
        for (size_t i = 0; i < 6; ++i) {
            const int n = collision_shot::pixels_of(f, ex::collision_part_color(i), 0.06f);
            std::printf(" %d", n);
            if (n > 150) ++here;
        }
        seen = std::max(seen, here);
    }
    std::printf("\n");
    CHECK(seen >= 4);   // some parts hide behind others from any one side

    ModelLoadOptions opts;
    opts.wantGame = false;
    opts.decodeTextures = false;
    opts.resolveAnimImports = false;
    const auto model = load_model_by_fileid(a.dat, kPictureModel, opts);
    CHECK(model != nullptr);
    if (model) {
        ex::CollisionView view;
        view.overlay = model.get();
        r::set_model(*ex::build_collision_preview(c, view));
        const collision_shot::Frame f = collision_shot::grab("picture_with_model", dir);
        const int grey = collision_shot::pixels_of(f, ex::kCollisionOverlayColor);
        std::printf("    with the model: covered %d, grey %d\n", collision_shot::covered(f), grey);
        CHECK(grey > 2000);
    }

    r::clear_model();
    r::set_show_grid(grid);
    r::set_gizmo_mode(gizmo);
    r::shutdown();
    DestroyWindow(wnd);
}

// Every model collision file in the archive: how many read, and what the others say.
CM_TEST(model_collision_dat, census_of_every_collision_file) {
    NEED_ARCHIVE(a);
    size_t files = 0, ok = 0, empty = 0, with_blockers = 0, with_states = 0, multi_state = 0, dropped = 0, bad_refs = 0;
    size_t parts = 0, triangles = 0, differing = 0, placements = 0, flagged = 0, max_tris = 0;
    uint32_t max_base = 0;
    std::map<std::string, size_t> failures, sequences;
    std::map<uint32_t, size_t> flags;
    std::map<uint16_t, size_t> surfaces;
    std::map<int, size_t> versions;
    size_t unnamed_sequences = 0, outward = 0, wound = 0;
    for (uint32_t version = 0; version <= 20; ++version) {
        for (uint32_t base : db::packfiles_with_chunk("havk", static_cast<uint16_t>(version))) {
            uint32_t row = 0;
            if (!mft_row_of_base_id(a.dat, base, row)) continue;
            const std::vector<uint8_t> bytes = fixture::row_bytes(a.dat, row);
            if (!castlemist::core::is_packfile(bytes, "hvkC")) continue;   // a map
            ++files;
            ++versions[static_cast<int>(version)];
            fmt::ModelCollision c;
            std::string error;
            if (fmt::read_model_collision(bytes, c, &error) != fmt::ModelCollisionRead::Ok) {
                if (failures[error]++ < 3) std::printf("    base %u: %s\n", base, error.c_str());
                continue;
            }
            ++ok;
            parts += c.parts.size();
            triangles += c.triangles();
            if (c.triangles() > max_tris) { max_tris = c.triangles(); max_base = base; }
            if (c.triangles() == 0 && c.blockers.empty()) ++empty;
            if (!c.blockers.empty()) ++with_blockers;
            if (!c.states.empty()) ++with_states;
            if (c.states.size() > 1) ++multi_state;
            if (c.flags) ++flagged;
            ++flags[c.flags];
            placements += c.obs_models + c.prop_models + c.zone_models + c.water_volumes;
            bad_refs += c.bad_references;
            bool differ = false;
            for (size_t i = 0; i < c.states.size(); ++i) {
                const std::string label = ex::collision_state_label(c, i);
                if (label.rfind("State ", 0) == 0) ++unnamed_sequences;
                else ++sequences[label.substr(0, label.find(' '))];
                differ = differ || ex::collision_view_parts(c, static_cast<int>(i)) != ex::collision_view_parts(c, 0) ||
                         ex::collision_view_blockers(c, static_cast<int>(i)) != ex::collision_view_blockers(c, 0);
            }
            if (differ) ++differing;
            for (const fmt::CollisionPart& p : c.parts) {
                dropped += p.dropped_triangles;
                for (uint16_t s : p.surfaces) ++surfaces[s];
            }
            // Which way the triangles face, as drawn: away from the part's middle for most
            // of a closed shape's triangles. Small parts only (it is a rule of thumb).
            const auto m = ex::build_collision_preview(c, {});
            for (const ModelMeshCPU& mesh : m->meshes) {
                if (mesh.meshName.rfind("part", 0) != 0 || mesh.indices.size() > 3000 || mesh.indices.size() < 12) continue;
                double cx = 0, cy = 0, cz = 0;
                for (const GVertex& v : mesh.vertices) { cx += v.px; cy += v.py; cz += v.pz; }
                cx /= mesh.vertices.size(); cy /= mesh.vertices.size(); cz /= mesh.vertices.size();
                size_t out = 0, total = 0;
                for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                    const GVertex& p = mesh.vertices[mesh.indices[t]];
                    const GVertex& q = mesh.vertices[mesh.indices[t + 1]];
                    const GVertex& r = mesh.vertices[mesh.indices[t + 2]];
                    const double ux = q.px - p.px, uy = q.py - p.py, uz = q.pz - p.pz;
                    const double vx = r.px - p.px, vy = r.py - p.py, vz = r.pz - p.pz;
                    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                    const double d = nx * (p.px - cx) + ny * (p.py - cy) + nz * (p.pz - cz);
                    if (d > 0) ++out;
                    ++total;
                }
                ++wound;
                if (out * 2 > total) ++outward;
            }
        }
    }
    std::printf("\n    %zu model collision files; %zu read, %zu did not\n", files, ok, files - ok);
    for (const auto& [v, n] : versions) std::printf("    havk version %d: %zu files\n", v, n);
    for (const auto& [why, n] : failures) std::printf("    %zu x %s\n", n, why.c_str());
    std::printf("    %zu with no shapes, %zu with blockers, %zu with states (%zu with two or more, %zu where states differ)\n",
                empty, with_blockers, with_states, multi_state, differing);
    std::printf("    %zu parts, %zu triangles in all; the largest file has %zu triangles (baseId %u)\n", parts, triangles,
                max_tris, max_base);
    std::printf("    bad triangles %zu, bad state entries %zu, files with map placements %zu, files with flags set %zu\n",
                dropped, bad_refs, placements, flagged);
    std::printf("    flags values:");
    for (const auto& [f, n] : flags) std::printf(" %u (x%zu)", f, n);
    std::printf("\n    surface numbers:");
    size_t shown = 0;
    for (const auto& [s, n] : surfaces)
        if (shown++ < 12) std::printf(" %u (x%zu)", static_cast<unsigned>(s), n);
    std::printf("%s\n    state names (%zu states without one):", surfaces.size() > 12 ? " ..." : "", unnamed_sequences);
    std::vector<std::pair<size_t, std::string>> top;
    for (const auto& [name, n] : sequences) top.push_back({n, name});
    std::sort(top.rbegin(), top.rend());
    for (size_t i = 0; i < top.size() && i < 14; ++i) std::printf(" %s (x%zu)", top[i].second.c_str(), top[i].first);
    std::printf("%s\n    parts whose triangles face outward as drawn: %zu of %zu small parts\n", top.size() > 14 ? " ..." : "",
                outward, wound);
    CHECK(files >= 9000);
    CHECK_EQ(ok, files);   // every file reads
    CHECK(outward * 10 >= wound * 8);
}
