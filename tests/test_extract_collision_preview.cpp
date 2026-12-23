/// @file
/// @brief The collision view (extract/collision_preview.h) on the hand-built gate of
///        model_collision_fixture.h: colours, states, blockers, the model overlay,
///        the frame and the facts.

#include "test_framework.h"

#include "model_collision_fixture.h"

#include "castlemist/extract/collision_preview.h"
#include "castlemist/extract/entry_extractor.h"

#include <cmath>
#include <limits>
#include <set>
#include <string>

namespace {

namespace ex = castlemist::extract;
namespace fmt = castlemist::format;
namespace cf = collision_fixture;

fmt::ModelCollision read(const cf::File& f) {
    fmt::ModelCollision c;
    CHECK(fmt::read_model_collision(cf::Writer(8).write(f), c) == fmt::ModelCollisionRead::Ok);
    return c;
}

const fmt::ModelCollision& gate() {
    static const fmt::ModelCollision c = read(cf::gate());
    return c;
}

std::vector<std::string> names(const ModelPreview& m) {
    std::vector<std::string> v;
    for (const ModelMeshCPU& x : m.meshes) v.push_back(x.meshName);
    return v;
}

bool same_color(const ModelMaterialCPU& m, ex::CollisionColor c) {
    // The tint is the colour as a light value (the swatch byte to the power 2.2).
    const auto lin = [](uint8_t v) { return std::pow(v / 255.0f, 2.2f); };
    return std::fabs(m.tint[0] - lin(c.r)) < 1e-5f && std::fabs(m.tint[1] - lin(c.g)) < 1e-5f &&
           std::fabs(m.tint[2] - lin(c.b)) < 1e-5f && m.tint[3] == 1.0f;
}

const ModelMaterialCPU& material_of(const ModelPreview& m, const std::string& mesh) {
    for (const ModelMeshCPU& x : m.meshes)
        if (x.meshName == mesh) return m.materials.at(x.materialIndex);
    castlemist::test::fail(__FILE__, __LINE__, "no mesh " + mesh);
    return m.materials.at(0);
}

std::string fact(const fmt::ModelCollision& c, const std::string& name) {
    for (const ex::CollisionFact& f : ex::collision_facts(c))
        if (f.name == name) return f.value;
    return "(missing)";
}

} // namespace

CM_TEST(collision_preview, every_part_is_a_mesh_in_its_own_colour) {
    const auto m = ex::build_collision_preview(gate(), {});
    CHECK(names(*m) == std::vector<std::string>({"part 0", "part 1", "blocker 0"}));
    CHECK(same_color(material_of(*m, "part 0"), ex::collision_part_color(0)));
    CHECK(same_color(material_of(*m, "part 1"), ex::collision_part_color(1)));
    CHECK(same_color(material_of(*m, "blocker 0"), ex::kCollisionBlockerColor));
    // The renderer finds a material by its index: each sits at its own.
    for (size_t i = 0; i < m->materials.size(); ++i) CHECK_EQ(m->materials[i].index, static_cast<uint32_t>(i));
    // No two neighbours of the list share a colour, and none is the blockers' red or the model's grey.
    std::set<uint32_t> seen;
    for (size_t i = 0; i < 12; ++i) {
        const ex::CollisionColor c = ex::collision_part_color(i);
        CHECK(seen.insert(static_cast<uint32_t>(c.r << 16 | c.g << 8 | c.b)).second);
        CHECK(!(c.r == ex::kCollisionBlockerColor.r && c.g == ex::kCollisionBlockerColor.g));
    }
    const ex::CollisionColor again = ex::collision_part_color(12), first = ex::collision_part_color(0);
    CHECK(again.r == first.r && again.g == first.g && again.b == first.b);
    CHECK_EQ(m->meshes[0].indices.size(), size_t{36});
    CHECK_EQ(m->meshes[0].vertices.size(), size_t{8});
    CHECK_EQ(m->totalTris, static_cast<uint32_t>((m->meshes[0].indices.size() + m->meshes[1].indices.size() +
                                                  m->meshes[2].indices.size()) / 3));
}

// (x, y, z) as stored is drawn at (32x, 32y, -32z); the mirror turns each triangle round.
CM_TEST(collision_preview, stored_points_land_in_the_models_space) {
    const auto m = ex::build_collision_preview(gate(), {});
    const GVertex& v = m->meshes[0].vertices[7];   // the frame's corner (4, 1, 6)
    CHECK(v.px == 128.0f && v.py == 32.0f && v.pz == -192.0f);
    CHECK_EQ(m->meshes[0].indices[0], 0u);
    CHECK_EQ(m->meshes[0].indices[1], 1u);   // stored 0, 2, 1
    CHECK_EQ(m->meshes[0].indices[2], 2u);
    for (const ModelMeshCPU& mesh : m->meshes)
        for (const GVertex& g : mesh.vertices) {
            const float len = std::sqrt(g.nx * g.nx + g.ny * g.ny + g.nz * g.nz);
            CHECK(std::fabs(len - 1.0f) < 1e-3f);
        }
}

CM_TEST(collision_preview, a_state_shows_only_its_parts_and_blockers) {
    CHECK(ex::collision_view_parts(gate(), -1) == std::vector<uint32_t>({0, 1}));
    CHECK(ex::collision_view_parts(gate(), 0) == std::vector<uint32_t>({0}));
    CHECK(ex::collision_view_parts(gate(), 1) == std::vector<uint32_t>({0, 1}));   // file order, stored as 1, 0
    CHECK(ex::collision_view_blockers(gate(), 0).empty());
    CHECK(ex::collision_view_blockers(gate(), 1) == std::vector<uint32_t>({0}));
    CHECK(ex::collision_view_parts(gate(), 99) == std::vector<uint32_t>({0, 1}));  // no such state: everything

    ex::CollisionView open;
    open.state = 0;
    const auto a = ex::build_collision_preview(gate(), open);
    CHECK(names(*a) == std::vector<std::string>({"part 0"}));
    ex::CollisionView close;
    close.state = 1;
    const auto b = ex::build_collision_preview(gate(), close);
    CHECK(names(*b) == std::vector<std::string>({"part 0", "part 1", "blocker 0"}));
    // A part keeps its colour whatever else is shown.
    CHECK(same_color(material_of(*b, "part 1"), ex::collision_part_color(1)));
    close.blockers = false;
    CHECK(names(*ex::build_collision_preview(gate(), close)) == std::vector<std::string>({"part 0", "part 1"}));

    // The frame is the whole file's in every state: picking one does not move the view.
    const auto all = ex::build_collision_preview(gate(), {});
    for (int k = 0; k < 3; ++k) CHECK(a->center[k] == all->center[k] && b->center[k] == all->center[k]);
    CHECK(a->radius == all->radius);
    CHECK(all->radius > 100.0f && all->radius < 200.0f);   // half the frame's diagonal: 8 x 2 x 6, times 32
}

CM_TEST(collision_preview, bad_state_entries_and_repeats_are_left_out) {
    cf::File f = cf::gate();
    f.states[0].parts = {1, 7, 1, 0, 4000000000u};
    f.states[0].blockers = {5};
    const fmt::ModelCollision c = read(f);
    CHECK(ex::collision_view_parts(c, 0) == std::vector<uint32_t>({0, 1}));
    CHECK(ex::collision_view_blockers(c, 0).empty());
    ex::CollisionView v;
    v.state = 0;
    CHECK(names(*ex::build_collision_preview(c, v)) == std::vector<std::string>({"part 0", "part 1"}));
}

// A blocker is a handful of corners in no order: what is drawn is the outline of their hull.
CM_TEST(collision_preview, a_blocker_is_drawn_as_the_edges_of_its_hull) {
    const auto m = ex::build_collision_preview(gate(), {});
    const ModelMeshCPU& b = m->meshes[2];
    // A box has 12 edges; each is a bar of 6 vertices and 12 triangles (both windings).
    CHECK_EQ(b.vertices.size(), size_t{12 * 6});
    CHECK_EQ(b.indices.size(), size_t{12 * 12 * 3});
    for (uint32_t i : b.indices) CHECK(i < b.vertices.size());
    // Every bar stays on the box's surface, give or take its thickness.
    const float slack = m->radius * 0.01f;
    for (const GVertex& v : b.vertices) {
        CHECK(std::fabs(v.px) <= 64.0f + slack && std::fabs(v.py) <= 32.0f + slack);
        CHECK(v.pz <= slack && v.pz >= -128.0f - slack);
        const int on_faces = (std::fabs(std::fabs(v.px) - 64.0f) <= slack) + (std::fabs(std::fabs(v.py) - 32.0f) <= slack) +
                             (std::fabs(v.pz) <= slack || std::fabs(v.pz + 128.0f) <= slack);
        CHECK(on_faces >= 2);   // on an edge, not across a face
    }

    // Flat, two-point and one-point blockers do not break it.
    cf::File f = cf::gate();
    f.blockers = {{0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 0, 0, 2, 2, 2}, {1, 2, 3}, {}};
    f.states.clear();
    const fmt::ModelCollision c = read(f);
    const auto flat = ex::build_collision_preview(c, {});
    CHECK(names(*flat) == std::vector<std::string>({"part 0", "part 1", "blocker 0", "blocker 1"}));
    CHECK_EQ(flat->meshes[2].vertices.size(), size_t{4 * 6});   // a square: four edges
    CHECK_EQ(flat->meshes[3].vertices.size(), size_t{6});       // a line
}

CM_TEST(collision_preview, the_model_is_drawn_in_grey_over_it) {
    ModelPreview model;
    ModelMeshCPU body;
    body.vertices.resize(3);
    body.vertices[1].px = 500.0f;   // reaches past the collision
    body.vertices[2].py = 10.0f;
    body.vertices[0].bidx[0] = 7;
    body.vertices[0].bwt[0] = 0.25f;
    body.vertices[0].col[1] = 9;
    body.indices = {0, 1, 2};
    body.lodIndices.push_back({0, 1, 2});
    body.hasSkin = true;
    body.materialIndex = 5;
    model.meshes.push_back(body);
    model.meshes.push_back({});   // an empty mesh is skipped

    ex::CollisionView v;
    v.overlay = &model;
    const auto m = ex::build_collision_preview(gate(), v);
    CHECK(names(*m) == std::vector<std::string>({"part 0", "part 1", "blocker 0", "model"}));
    const ModelMeshCPU& over = m->meshes[3];
    CHECK(same_color(m->materials.at(over.materialIndex), ex::kCollisionOverlayColor));
    CHECK(!over.hasSkin && over.lodIndices.empty());
    CHECK(over.vertices[0].bidx[0] == 0 && over.vertices[0].bwt[0] == 1.0f && over.vertices[0].col[1] == 255);
    CHECK(over.vertices[1].px == 500.0f);
    // The frame grows to hold the model.
    const auto alone = ex::build_collision_preview(gate(), {});
    CHECK(m->radius > alone->radius);
    CHECK(m->joints.empty() && m->textures.empty());
}

CM_TEST(collision_preview, empty_and_broken_numbers_do_not_break_the_view) {
    const auto none = ex::build_collision_preview(read({}), {});
    CHECK(none != nullptr && none->meshes.empty());
    CHECK(none->radius == 1.0f);

    cf::File f = cf::gate();
    f.parts[0].vertices[0] = std::numeric_limits<float>::quiet_NaN();
    f.parts[0].vertices[4] = std::numeric_limits<float>::infinity();
    f.blockers[0][2] = std::numeric_limits<float>::quiet_NaN();
    const auto m = ex::build_collision_preview(read(f), {});
    CHECK(std::isfinite(m->radius) && std::isfinite(m->center[0]) && std::isfinite(m->center[1]) && std::isfinite(m->center[2]));
    for (const ModelMeshCPU& mesh : m->meshes)
        for (const GVertex& g : mesh.vertices) {
            CHECK(std::isfinite(g.px) && std::isfinite(g.py) && std::isfinite(g.pz));
            CHECK(std::isfinite(g.nx) && std::isfinite(g.ny) && std::isfinite(g.nz));
        }
}

// A sequence number is shown as a number; its name too, where it unpacks to letters.
CM_TEST(collision_preview, state_labels_show_the_number_and_a_name_only_when_stored) {
    CHECK_EQ(ex::collision_state_label(gate(), 0), std::string("open (464399): 1 part"));
    CHECK_EQ(ex::collision_state_label(gate(), 1), std::string("close (5881219): 2 parts, 1 blocker"));
    CHECK_EQ(ex::collision_state_label(gate(), 2), std::string("State 2 (31): 1 part"));
    CHECK(ex::collision_state_label(gate(), 3).empty());
    cf::File f = cf::gate();
    f.states = {{192720390330ull, {}, {}}, {0, {0}, {}}, {9233160238ull, {0}, {}}};
    const fmt::ModelCollision c = read(f);
    CHECK_EQ(ex::collision_state_label(c, 0), std::string("zeropose (192720390330): 0 parts"));
    CHECK_EQ(ex::collision_state_label(c, 1), std::string("State 1 (0): 1 part"));
    CHECK_EQ(ex::collision_state_label(c, 2), std::string("navmesh (9233160238): 1 part"));
}

CM_TEST(collision_preview, the_facts_list_says_what_the_file_holds) {
    cf::File f = cf::gate();
    f.flags = 6;
    f.parts[1].surfaces = {3, 3, 65535};
    const fmt::ModelCollision c = read(f);
    CHECK_EQ(fact(c, "Format"), std::string("havk version 16"));
    CHECK_EQ(fact(c, "Parts"), std::string("2"));
    CHECK_EQ(fact(c, "Triangles"), std::string("24"));
    CHECK_EQ(fact(c, "Vertices"), std::string("16"));
    CHECK_EQ(fact(c, "Blockers"), std::string("1"));
    CHECK_EQ(fact(c, "States"), std::string("3"));
    CHECK_EQ(fact(c, "Flags"), std::string("6"));   // a number: its bits have no known names
    CHECK_EQ(fact(c, "Surface numbers"), std::string("3 (x2), 65535 (x2)"));
    CHECK_EQ(fact(c, "Size (model units)"), std::string("256.0 x 64.0 x 192.0"));
    CHECK_EQ(fact(c, "State 1"), std::string("close (5881219): 2 parts, 1 blocker"));
    CHECK_EQ(fact(c, "Geometry 0"), std::string("3 states, extents 2, nav mesh 0"));
    CHECK_EQ(fact(c, "Bad triangles left out"), std::string("(missing)"));
    const auto counts = ex::collision_surface_counts(c);
    CHECK(counts == (std::vector<std::pair<uint16_t, size_t>>{{3, 2}, {65535, 2}}));
}

// The extractor's own path: an hvkC file off disk arrives as a model with its collision
// kept; a damaged one as a plain message, never an exception.
CM_TEST(collision_preview, the_extractor_shows_a_collision_file_as_a_model) {
    const ExtractedEntry e = extract_loose_file(cf::gate_bytes(), "gate.hvkc");
    CHECK(e.kind == PreviewKind::Model);
    CHECK(e.collision != nullptr && e.model != nullptr);
    if (e.collision && e.model) {
        CHECK_EQ(e.collision->data.parts.size(), size_t{2});
        CHECK(names(*e.model) == std::vector<std::string>({"part 0", "part 1", "blocker 0"}));
    }

    std::vector<uint8_t> cut = cf::gate_bytes();
    cut.resize(cut.size() / 2);
    const ExtractedEntry bad = extract_loose_file(cut, "cut.hvkc");
    CHECK(bad.kind == PreviewKind::Text);
    CHECK(bad.collision == nullptr && bad.model == nullptr);
    CHECK(bad.text_preview.find(L"could not be shown") != std::wstring::npos);
    CHECK(bad.text_preview.find(L"cut off") != std::wstring::npos);

    // A map's havk chunk is not one of these.
    const ExtractedEntry map = extract_loose_file(cf::Writer(8).write(cf::gate(), "mapc"), "map.bin");
    CHECK(map.collision == nullptr);
}
