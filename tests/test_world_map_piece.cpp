/// @file
/// @brief A map cut down to a rectangle (world/map_piece.h), on a small made-up map.

#include "test_framework.h"

#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/map_piece.h"
#include "castlemist/world/terrain.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

using namespace castlemist::world;

namespace {

/// 3 x 3 ground chunks of 400 units, 4 tiles of 100 a side, from (0, 0) to (1200, 1200). The height is x + y / 1000.
WorldScene small_map() {
    WorldScene s;
    s.hasBounds = true;
    s.bounds[2] = s.bounds[3] = 1200;
    s.terrain.present = true;
    s.terrain.chunksX = s.terrain.chunksY = 3;
    s.terrain.chunkFlags.assign(9, 0);
    for (int cy = 0; cy < 3; ++cy)
        for (int cx = 0; cx < 3; ++cx) {
            TerrainChunk c;
            c.cx = cx; c.cy = cy; c.samples = 5;
            c.rect[0] = cx * 400.f; c.rect[2] = c.rect[0] + 400;
            c.rect[3] = 1200 - cy * 400.f; c.rect[1] = c.rect[3] - 400;
            for (int j = 0; j < 5; ++j)
                for (int i = 0; i < 5; ++i) c.heights.push_back(c.rect[0] + i * 100 + (c.rect[3] - j * 100) / 1000);
            s.terrain.chunks.push_back(c);
        }
    s.models = {PropModel{11}, PropModel{22}, PropModel{33}, PropModel{44}};
    return s;
}

void put_prop(WorldScene& s, uint32_t model, float x, float y, uint64_t own = 0) {
    PropInstance p;
    p.model = model;
    p.own = own;
    p.guid = own;
    p.world[0] = p.world[5] = p.world[10] = p.world[15] = 1;
    p.world[12] = p.pos[0] = x;
    p.world[13] = p.pos[1] = y;
    p.world[14] = p.pos[2] = -5;
    s.props.push_back(p);
}

void put_wall(WorldScene& s, const char* group, std::vector<float> verts, float x, float y, uint64_t token = 0) {
    CollisionMesh m;
    m.verts = std::move(verts);
    for (uint32_t i = 0; i < m.verts.size() / 3; ++i) m.indices.push_back(i);
    CollisionInstance c;
    c.mesh = static_cast<uint32_t>(s.collision.meshes.size());
    c.group = group;
    c.token = token;
    c.world[0] = c.world[5] = c.world[10] = c.world[15] = 1;
    c.world[12] = x;
    c.world[13] = y;
    s.collision.meshes.push_back(std::move(m));
    s.collision.instances.push_back(std::move(c));
}

double area_of(const std::vector<float>& pos, const std::vector<uint32_t>& idx) {
    double a = 0;
    for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const float *p = &pos[idx[i] * 3], *q = &pos[idx[i + 1] * 3], *r = &pos[idx[i + 2] * 3];
        a += std::fabs((double(q[0]) - p[0]) * (double(r[1]) - p[1]) - (double(r[0]) - p[0]) * (double(q[1]) - p[1])) / 2;
    }
    return a;
}

size_t open_tiles(const WorldScene& s) {
    size_t n = 0;
    for (const TerrainChunk& c : s.terrain.chunks)
        for (int j = 0; j + 1 < c.samples; ++j)
            for (int i = 0; i + 1 < c.samples; ++i) n += !terrain_tile_is_hole(c, i, j);
    return n;
}

} // namespace

CM_TEST(map_piece, reads_what_was_typed) {
    PieceRect r;
    std::string why;
    CHECK(parse_piece("-1200,340, 2800,-60.5", r, why));
    CHECK(r == (PieceRect{-1200, -60.5f, 2800, 340}));
    CHECK(piece_name(r) == "piece_-1200_-61_4000x401" || piece_name(r) == "piece_-1200_-60_4000x401");
    for (const char* bad : {"", "1,2,3", "1,2,3,4,5", "1,2,1,9", "a,b,c,d", "1,2,3,nan", "1;2;3;4", "1,2,3,4x"}) {
        why.clear();
        CHECK_FALSE(parse_piece(bad, r, why));
        CHECK_FALSE(why.empty());
    }
    CHECK(parse_piece_around("100,-200,50", r, why));
    CHECK(r == (PieceRect{75, -225, 125, -175}));
    CHECK_FALSE(parse_piece_around("100,200,0", r, why));
    CHECK_FALSE(parse_piece_around("100,200,-5", r, why));
    CHECK_FALSE(parse_piece_around("100,200", r, why));
}

CM_TEST(map_piece, takes_what_stands_in_it) {
    WorldScene s = small_map();
    put_prop(s, 0, 100, 100, 1);      // out
    put_prop(s, 1, 450, 650, 2);      // in
    put_prop(s, 2, 800, 800, 3);      // on the corner: in, whole
    put_prop(s, 0, 801, 700, 4);      // out by one unit
    put_prop(s, 1, 500, 500, 5);      // in
    s.motion.animatedProps = {0, 1, 4};
    ZoneInstance z;
    z.world[12] = 600; z.world[13] = 600; z.model = 3;
    s.zones.instances.push_back(z);
    z.world[12] = 200; z.model = 0;
    s.zones.instances.push_back(z);
    const std::vector<float> tri = {-10, -10, 0, 10, -10, 0, 0, 10, 0};
    put_wall(s, "prop", tri, 5000, 5000, 2);    // belongs to the prop at 450, 650
    put_wall(s, "prop", tri, 600, 600, 1);      // belongs to one outside
    put_wall(s, "zone", tri, 600, 600);
    put_wall(s, "zone", tri, 60, 60);

    const PieceRect r = {400, 400, 800, 800};
    const PieceCounts n = count_piece(s, r);
    CHECK_EQ(n.props, size_t(3));
    CHECK_EQ(n.plants, size_t(1));
    CHECK_EQ(n.models, size_t(3));
    CHECK_EQ(n.propModels, size_t(2));
    CHECK_EQ(n.collision, size_t(2));
    CHECK_EQ(n.chunks, size_t(1));   // an edge that lies on a chunk's edge does not take the next chunk
    CHECK_EQ(n.tiles, size_t(16));

    const PieceCut cut = cut_to_piece(s, r, true);
    CHECK(cut.ok);
    CHECK(cut.propNow == (std::vector<uint32_t>{UINT32_MAX, 0, 1, UINT32_MAX, 2}));
    CHECK_EQ(s.props.size(), n.props);
    CHECK_EQ(s.zones.instances.size(), n.plants);
    CHECK_EQ(s.collision.instances.size(), n.collision);
    CHECK_EQ(s.collision.meshes.size(), size_t(2));
    CHECK(s.motion.animatedProps == (std::vector<uint32_t>{0, 2}));
    CHECK_EQ(s.models.size(), n.models);
    CHECK_EQ(s.models[s.props[0].model].fileId, 22u);
    CHECK_EQ(s.models[s.props[1].model].fileId, 33u);
    CHECK_EQ(s.models[s.zones.instances[0].model].fileId, 44u);
    CHECK_EQ(s.terrain.chunks.size(), size_t(1));
    CHECK_EQ(s.terrain.chunks[0].cx, 0);
    CHECK_EQ(s.terrain.chunks[0].cy, 0);
    CHECK_EQ(open_tiles(s), n.tiles);
    // The middle of the piece is at 0, 0, and the note says where it was.
    CHECK(s.piece.has_value());
    CHECK_EQ(s.piece->shift[0], 600.f);
    CHECK_EQ(s.piece->shift[1], 600.f);
    CHECK_EQ(s.piece->mapBounds[2], 1200.f);
    CHECK_EQ(s.props[0].world[12], -150.f);
    CHECK_EQ(s.props[0].world[13], 50.f);
    CHECK_EQ(s.props[0].world[14], -5.f);   // never up or down
    CHECK_EQ(s.props[0].pos[0], -150.f);
    CHECK_EQ(s.terrain.chunks[0].rect[0], -200.f);
    CHECK_EQ(s.bounds[0], -200.f);
    CHECK_EQ(s.bounds[3], 200.f);
}

CM_TEST(map_piece, can_stay_in_its_place) {
    WorldScene s = small_map();
    put_prop(s, 0, 450, 650);
    CHECK(cut_to_piece(s, {400, 400, 800, 800}, false).ok);
    CHECK_EQ(s.props[0].world[12], 450.f);
    CHECK_EQ(s.terrain.chunks[0].rect[0], 400.f);
    CHECK_EQ(s.piece->shift[0], 0.f);
}

CM_TEST(map_piece, across_chunks_and_past_the_edge_of_the_map) {
    // 350 .. 1500 east: chunks 0 to 2, and 300 units past the map. 350 .. 450 north: rows 1 and 2.
    WorldScene s = small_map();
    const PieceRect r = {350, 350, 1500, 450};
    const PieceCounts n = count_piece(s, r);
    CHECK_EQ(n.chunks, size_t(6));
    CHECK_EQ(n.tiles, size_t(9 * 2));
    CHECK(cut_to_piece(s, r, false).ok);
    CHECK_EQ(s.terrain.chunksX, 3);
    CHECK_EQ(s.terrain.chunksY, 2);
    CHECK_EQ(s.terrain.chunkFlags.size(), size_t(6));
    CHECK_EQ(s.terrain.chunks.size(), size_t(6));
    CHECK_EQ(open_tiles(s), size_t(18));
    // The ground outside keeps no height of its own.
    const TerrainChunk& first = s.terrain.chunks[0];   // x 0..400, y 400..800: only its last tile row and column is in
    CHECK_EQ(first.heights[4 * 5 + 4], 400.f + 0.4f);
    CHECK_EQ(first.heights[4 * 5 + 0], first.heights[4 * 5 + 1]);
}

CM_TEST(map_piece, smaller_than_one_ground_tile) {
    WorldScene s = small_map();
    const PieceRect r = {520, 530, 540, 560};
    const PieceCounts n = count_piece(s, r);
    CHECK_EQ(n.tiles, size_t(1));
    CHECK_FALSE(n.empty());
    CHECK(cut_to_piece(s, r, true).ok);
    CHECK_EQ(open_tiles(s), size_t(1));
    CHECK_EQ(s.bounds[0], -10.f);
    CHECK_EQ(s.bounds[2], 10.f);
}

CM_TEST(map_piece, an_empty_one_changes_nothing) {
    WorldScene s = small_map();
    put_prop(s, 0, 450, 650);
    const PieceCut cut = cut_to_piece(s, {5000, 5000, 6000, 6000}, true);
    CHECK_FALSE(cut.ok);
    CHECK(cut.why == "There is nothing in this piece of the map.");
    CHECK_EQ(s.props.size(), size_t(1));
    CHECK_EQ(s.terrain.chunks.size(), size_t(9));
    CHECK_FALSE(s.piece.has_value());
}

CM_TEST(map_piece, long_walls_are_cut_at_the_edge) {
    WorldScene s = small_map();
    // One wall through the whole map, one far away, one inside.
    put_wall(s, "obs", {0, 600, 0, 1200, 600, 0, 1200, 600, -100}, 0, 0);
    put_wall(s, "obs", {0, 0, 0, 10, 0, 0, 10, 10, 0}, 0, 0);
    put_wall(s, "obs", {500, 500, 0, 510, 500, 0, 510, 510, 0}, 0, 0);
    s.collision.meshes[0].surfaces = {7};
    CHECK(cut_to_piece(s, {400, 400, 800, 800}, true).ok);
    CHECK_EQ(s.collision.instances.size(), size_t(2));
    const CollisionInstance& wall = s.collision.instances[0];
    const CollisionMesh& m = s.collision.meshes[wall.mesh];
    CHECK(m.surfaces == (std::vector<uint16_t>{7}));
    float lo = 1e9f, hi = -1e9f;
    for (size_t i = 0; i < m.verts.size(); i += 3) {
        lo = std::min(lo, m.verts[i] + wall.world[12]);
        hi = std::max(hi, m.verts[i] + wall.world[12]);
        CHECK_NEAR(m.verts[i + 1] + wall.world[13], 0.f, 1e-3f);
    }
    CHECK_NEAR(lo, -200.f, 1e-3f);
    CHECK_NEAR(hi, 200.f, 1e-3f);
}

CM_TEST(map_piece, rivers_and_water_are_cut) {
    WorldScene s = small_map();
    River v;
    v.points = {0, 600, 0, 300, 600, 0, 700, 600, 0, 1000, 600, 0, 1200, 600, 0, 1200, 0, 0, 600, 0, 0, 600, 500, 0};
    s.water.rivers.push_back(v);
    s.water.surfaces.resize(2);
    s.water.surfaces[0].points = {500, 500, 1100, 500, 1100, 700, 500, 700};
    s.water.surfaces[1].points = {900, 900, 1100, 900, 1100, 1100};
    CHECK(cut_to_piece(s, {400, 400, 800, 800}, false).ok);
    CHECK_EQ(s.water.rivers.size(), size_t(2));   // it comes back in from the south
    CHECK_EQ(s.water.rivers[0].points.size(), size_t(9));   // 300, 700 and 1000: the steps that touch the piece
    CHECK_EQ(s.water.surfaces.size(), size_t(1));
    float hi = 0;
    for (size_t i = 0; i < s.water.surfaces[0].points.size(); i += 2) hi = std::max(hi, s.water.surfaces[0].points[i]);
    CHECK_EQ(hi, 800.f);
}

CM_TEST(map_piece, a_mesh_is_cut_exactly) {
    // A 10 x 10 grid of units, cut at an odd place: the area left is the rectangle's.
    std::vector<float> pos, nrm, uv;
    std::vector<uint32_t> idx;
    for (int y = 0; y <= 10; ++y)
        for (int x = 0; x <= 10; ++x) {
            pos.insert(pos.end(), {float(x), float(y), float(x)});
            nrm.insert(nrm.end(), {0, 0, -1});
            uv.insert(uv.end(), {x / 10.f, y / 10.f});
        }
    for (uint32_t y = 0; y < 10; ++y)
        for (uint32_t x = 0; x < 10; ++x) {
            const uint32_t a = y * 11 + x;
            idx.insert(idx.end(), {a, a + 1, a + 11, a + 1, a + 12, a + 11});
        }
    const std::vector<float> whole = pos;
    const std::vector<uint32_t> wholeIdx = idx;
    const float all[4] = {-1, -1, 11, 11};
    clip_to_rect(all, pos, nrm, uv, idx);
    CHECK(pos == whole);
    CHECK(idx == wholeIdx);
    const float r[4] = {2.25f, 3.5f, 7.125f, 3.75f};
    clip_to_rect(r, pos, nrm, uv, idx);
    CHECK_NEAR(area_of(pos, idx), 4.875 * 0.25, 1e-5);
    CHECK_EQ(nrm.size(), pos.size());
    CHECK_EQ(uv.size() / 2, pos.size() / 3);
    for (size_t i = 0; i < pos.size() / 3; ++i) {
        CHECK(pos[i * 3] >= r[0] && pos[i * 3] <= r[2] && pos[i * 3 + 1] >= r[1] && pos[i * 3 + 1] <= r[3]);
        CHECK_NEAR(pos[i * 3 + 2], pos[i * 3], 1e-5f);        // the height goes along
        CHECK_NEAR(uv[i * 2] * 10, pos[i * 3], 1e-4f);        // and the picture
    }
    const float none[4] = {20, 20, 30, 30};
    clip_to_rect(none, pos, nrm, uv, idx);
    CHECK(pos.empty() && idx.empty());
}

CM_TEST(map_piece, pictures_go_blank_outside) {
    std::vector<uint8_t> px(10 * 10 * 3, 200);
    const float cell[4] = {0, 0, 100, 100}, r[4] = {30, 0, 60, 100};
    const uint8_t fill[3] = {1, 2, 3};
    blank_outside(r, cell, 10, 10, 3, fill, px);
    for (int x = 0; x < 10; ++x) CHECK_EQ(int(px[size_t(x) * 3 + 1]), x >= 2 && x <= 6 ? 200 : 2);
    // Row 0 is the north edge.
    std::vector<uint8_t> tall(10, 9);
    const float north[4] = {0, 80, 100, 100};
    const uint8_t zero[1] = {0};
    blank_outside(north, cell, 1, 10, 1, zero, tall);
    CHECK_EQ(int(tall[0]), 9);
    CHECK_EQ(int(tall[9]), 0);
}

CM_TEST(map_piece, weather_by_place) {
    WorldScene s = small_map();
    auto& sky = s.environment.sky;
    sky.zones.resize(3);
    sky.zones[0].shapes = {{{0, 0}, {100, 0}, {100, 100}, {0, 100}}};           // outside
    sky.zones[1].shapes = {{{0, 0}, {1200, 0}, {1200, 1200}, {0, 1200}}};       // the whole map
    sky.zones[2].shapes = {{{700, 700}, {900, 700}, {900, 900}, {700, 900}}};   // a corner of it
    CHECK(cut_to_piece(s, {400, 400, 800, 800}, true).ok);
    CHECK_EQ(sky.zones.size(), size_t(2));
    CHECK_NEAR(sky.zones[0].area, 160000.f, 1.f);
    CHECK_NEAR(sky.zones[1].area, 10000.f, 1.f);
    CHECK_EQ(sky.zones[0].shapes[0][0][0], -600.f);   // a place stays whole
    CHECK_EQ(sky.mapRect[0], -200.f);
}

CM_TEST(map_piece, decorations_keep_their_numbers) {
    nlohmann::json j = {{"props", {{{"prop", 5}, {"name", "Lamp"}}, {{"prop", 6}, {"name", "Tent"}}, {{"prop", 7}, {"name", "Tree"}}}}};
    cut_homestead_json(j, {0, 1, 2, 3, 4, UINT32_MAX, 5, UINT32_MAX});
    CHECK_EQ(j["props"].size(), size_t(1));
    CHECK_EQ(j["props"][0]["prop"].get<int>(), 5);
    CHECK(j["props"][0]["name"] == "Tent");
}
