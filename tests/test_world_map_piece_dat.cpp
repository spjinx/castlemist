/// @file
/// @brief Pieces of two real maps (world/map_piece.h): what is in and what is not, counted again by hand.
///        Needs Gw2.dat and its struct template.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_piece.h"
#include "castlemist/world/terrain.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>

namespace cw = castlemist::world;

namespace {

Gw2Dat& archive() {
    static Gw2Dat dat;
    static bool open = false;
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    if (!open) {
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
        std::string err;
        if (const char* t = std::getenv("GW2_TEST_TEMPLATE")) castlemist::tpl::load_from_file(t, err);
        if (!castlemist::tpl::get_or_auto_load()) SKIP_NO_DATA("needs the struct template (GW2_TEST_TEMPLATE)");
        load_dat_file(dat, path);
        open = true;
    }
    return dat;
}

bool inside(const cw::PieceRect& r, float x, float y) { return x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3]; }

/// Cuts a copy of @p whole and checks every thing with a spot against the whole map.
void check_piece(const cw::WorldScene& whole, const cw::PieceRect& r, const char* what) {
    std::set<uint32_t> files;
    size_t props = 0, plants = 0, lamps = 0, decals = 0;
    for (const auto& p : whole.props)
        if (p.on == UINT32_MAX && inside(r, p.world[12], p.world[13])) { ++props; files.insert(whole.models[p.model].fileId); }
    for (const auto& z : whole.zones.instances)
        if (inside(r, z.world[12], z.world[13])) { ++plants; files.insert(whole.models[z.model].fileId); }
    for (const auto& l : whole.environment.lights.lights) lamps += inside(r, l.position[0], l.position[1]);
    for (const auto& d : whole.extras.decals.decals) decals += inside(r, d.position[0], d.position[1]);

    cw::WorldScene s = whole;
    const cw::PieceCounts n = cw::count_piece(s, r);
    const cw::PieceCut cut = cw::cut_to_piece(s, r, true);
    std::printf("    %s: %zu props, %zu plants, %zu models, %zu lamps, %zu decals, %zu solid, %zu ground tiles in %zu chunks\n", what,
                n.props, n.plants, n.models, n.lamps, n.decals, n.collision, n.tiles, n.chunks);
    CHECK(cut.ok);
    CHECK_EQ(n.props, props);
    CHECK_EQ(s.props.size(), props);
    CHECK_EQ(s.zones.instances.size(), plants);
    CHECK_EQ(n.plants, plants);
    CHECK_EQ(s.environment.lights.lights.size(), lamps);
    CHECK_EQ(s.extras.decals.decals.size(), decals);
    CHECK_EQ(s.collision.instances.size(), n.collision);
    std::set<uint32_t> now;
    for (const auto& m : s.models) now.insert(m.fileId);
    CHECK(now == files);
    // Everything with a spot is in, and in its old place once the move is added back.
    const float w = 0.5f * (r[2] - r[0]) + 0.6f, h = 0.5f * (r[3] - r[1]) + 0.6f;
    size_t out = 0, moved = 0;
    for (const auto& p : s.props) out += std::fabs(p.world[12]) > w || std::fabs(p.world[13]) > h;
    for (const auto& z : s.zones.instances) out += std::fabs(z.world[12]) > w || std::fabs(z.world[13]) > h;
    for (const auto& l : s.environment.lights.lights) out += std::fabs(l.position[0]) > w || std::fabs(l.position[1]) > h;
    for (size_t i = 0; i < cut.propNow.size(); ++i) {
        if (cut.propNow[i] == UINT32_MAX) continue;
        const auto& a = whole.props[i];
        const auto& b = s.props[cut.propNow[i]];
        moved += std::fabs(a.world[12] - (b.world[12] + s.piece->shift[0])) > 0.02f || std::fabs(a.world[13] - (b.world[13] + s.piece->shift[1])) > 0.02f ||
                 a.world[14] != b.world[14] || whole.models[a.model].fileId != s.models[b.model].fileId;
    }
    CHECK_EQ(out, size_t(0));
    CHECK_EQ(moved, size_t(0));
    size_t open = 0;
    for (const auto& c : s.terrain.chunks)
        for (int j = 0; j + 1 < c.samples; ++j)
            for (int i = 0; i + 1 < c.samples; ++i) open += !cw::terrain_tile_is_hole(c, i, j);
    CHECK_EQ(open, n.tiles);
}

void check_map(uint32_t file) {
    Gw2Dat& dat = archive();
    const cw::WorldScene whole = cw::load_world(dat, file, *castlemist::tpl::get());
    CHECK(whole.hasBounds);
    const float x = 0.5f * (whole.bounds[0] + whole.bounds[2]) + 333, y = 0.5f * (whole.bounds[1] + whole.bounds[3]) - 777;
    check_piece(whole, cw::piece_around(x, y, 5000), "in the middle");
    check_piece(whole, {whole.bounds[0] - 4000, whole.bounds[1] - 4000, whole.bounds[0] + 6000, whole.bounds[1] + 5000}, "past the south-west corner");
    check_piece(whole, cw::piece_around(x, y, 30), "smaller than a ground tile");
    check_piece(whole, {whole.bounds[0] - 1e5f, whole.bounds[1] - 1e5f, whole.bounds[2] + 1e5f, whole.bounds[3] + 1e5f}, "all of it");
    cw::WorldScene s = whole;
    const cw::PieceCut none = cw::cut_to_piece(s, cw::piece_around(whole.bounds[2] + 1e6f, y, 5000), true);
    CHECK_FALSE(none.ok);
    CHECK(none.why == "There is nothing in this piece of the map.");
    CHECK_EQ(s.props.size(), whole.props.size());
}

} // namespace

CM_TEST(map_piece_dat, a_small_map) { check_map(1151420); }
CM_TEST(map_piece_dat, queensdale) { check_map(192711); }
