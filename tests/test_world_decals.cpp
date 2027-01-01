/// @file
/// @brief Map decals (dcal): the box's axes, the projection on ground and props, the UVs, and what a
///        material's recipe says about colour, opacity and blend.

#include "test_framework.h"

#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/world/decal_look.h"
#include "castlemist/world/decal_mesh.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace castlemist::world;
using castlemist::extract::RecipeSampler;
using castlemist::extract::RecipeUniform;
using castlemist::extract::ShaderRecipe;

namespace {

MapDecal box(float x, float y, float z, float ex, float ey, float ez) {
    MapDecal d;
    d.position[0] = x; d.position[1] = y; d.position[2] = z;
    d.extents[0] = ex; d.extents[1] = ey; d.extents[2] = ez;
    return d;
}

/// One flat chunk over (0,0)-(1600,1600) at height 0, 100 units a tile.
Terrain flat_ground() {
    Terrain t;
    t.present = true;
    t.chunksX = t.chunksY = 1;
    TerrainChunk c;
    c.rect[2] = c.rect[3] = 1600;
    c.samples = 17;
    c.heights.assign(17 * 17, 0.0f);
    t.chunks.push_back(std::move(c));
    return t;
}

double area(const DecalMesh& m) {
    double a = 0;
    for (size_t i = 0; i + 3 <= m.idx.size(); i += 3) {
        const float *p = &m.pos[m.idx[i] * 3], *q = &m.pos[m.idx[i + 1] * 3], *r = &m.pos[m.idx[i + 2] * 3];
        a += std::fabs((q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])) / 2;
    }
    return a;
}

RecipeSampler sampler(int texture, std::vector<int> uv, std::vector<std::string> rgb, std::vector<std::string> a,
                      std::vector<std::string> aCurves = {}) {
    RecipeSampler s;
    s.textureIndex = texture;
    s.uvSets = std::move(uv);
    for (int k = 0; k < 3; ++k) s.channels[k].uses = rgb;
    s.channels[3].uses = std::move(a);
    s.channels[3].curves = std::move(aCurves);
    return s;
}

constexpr uint64_t kAlpha = 0x65000, kAdd = 0x25000, kOnePlusOne = 0x22000;   // bgfx blend words

} // namespace

// With no turn the picture's U runs west, its V north, and it prints on ground that faces up (-Z).
CM_TEST(world_decals, axes) {
    const DecalAxes a = decal_axes(box(0, 0, 0, 1, 1, 1));
    const float want[9] = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
    const float got[9] = {a.u[0], a.u[1], a.u[2], a.v[0], a.v[1], a.v[2], a.n[0], a.n[1], a.n[2]};
    for (int k = 0; k < 9; ++k) CHECK_NEAR(got[k], want[k], 1e-6f);
    MapDecal d = box(0, 0, 0, 1, 1, 1);
    d.rotation[0] = 0.3f; d.rotation[1] = -0.7f; d.rotation[2] = 2.0f;
    const DecalAxes t = decal_axes(d);   // still square and right-handed: n = u x v
    const float n[3] = {t.u[1] * t.v[2] - t.u[2] * t.v[1], t.u[2] * t.v[0] - t.u[0] * t.v[2], t.u[0] * t.v[1] - t.u[1] * t.v[0]};
    for (int r = 0; r < 3; ++r) CHECK_NEAR(n[r], t.n[r], 1e-5f);
}

CM_TEST(world_decals, prints_once_on_flat_ground) {
    const Terrain t = flat_ground();
    const MapDecal d = box(800, 730, 5, 150, 90, 40);
    std::vector<float> tris;
    decal_terrain_triangles(t, d, tris);
    CHECK(!tris.empty());
    DecalMesh m;
    project_decal(d, tris, m);
    CHECK_NEAR(area(m), 300.0 * 180.0, 1.0);
    float lo[2] = {9, 9}, hi[2] = {-9, -9};
    for (size_t v = 0; v < m.vertices(); ++v) {
        CHECK_NEAR(m.pos[v * 3 + 2], -1.0f, 1e-3f);   // one unit off the ground
        CHECK_NEAR(m.nrm[v * 3 + 2], -1.0f, 1e-6f);
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], m.raw[v * 2 + k]), hi[k] = std::max(hi[k], m.raw[v * 2 + k]);
        CHECK_NEAR(m.raw[v * 2], (d.position[0] - m.pos[v * 3]) / 300 + 0.5f, 1e-4f);
        CHECK_NEAR(m.raw[v * 2 + 1], (m.pos[v * 3 + 1] - d.position[1]) / 180 + 0.5f, 1e-4f);
    }
    for (int k = 0; k < 2; ++k) {
        CHECK_NEAR(lo[k], 0.0f, 1e-5f);
        CHECK_NEAR(hi[k], 1.0f, 1e-5f);
    }
    // Shared corners are one vertex: 4 x 3 tiles touched, so far fewer than 3 per triangle.
    CHECK(m.vertices() * 2 < m.idx.size());
}

CM_TEST(world_decals, leaves_out_holes_far_ground_and_backs) {
    Terrain t = flat_ground();
    MapDecal d = box(800, 800, 0, 100, 100, 10);
    DecalMesh m;
    std::vector<float> tris;
    d.position[2] = 50;   // the ground is past the box's depth
    decal_terrain_triangles(t, d, tris);
    project_decal(d, tris, m);
    CHECK(m.idx.empty());
    d.position[2] = 0;
    d.rotation[0] = 3.14159265f;   // upside down: the ground faces away from it
    project_decal(d, tris, m);
    CHECK(m.idx.empty());
    d.rotation[0] = 0;
    t.chunks[0].holes.assign(16 * 16, 1);
    tris.clear();
    decal_terrain_triangles(t, d, tris);
    CHECK(tris.empty());
}

CM_TEST(world_decals, prints_on_a_prop_whichever_way_it_is_wound) {
    for (int wound = 0; wound < 2; ++wound) {
        ModelPreview m;
        ModelMeshCPU mesh;
        for (int k = 0; k < 4; ++k) {
            GVertex g{};
            g.px = k & 1 ? 10.0f : -10.0f;
            g.py = k & 2 ? 10.0f : -10.0f;
            g.nz = -1;
            mesh.vertices.push_back(g);
        }
        mesh.indices = wound ? std::vector<uint32_t>{0, 1, 2, 1, 3, 2} : std::vector<uint32_t>{0, 2, 1, 1, 2, 3};
        m.meshes.push_back(std::move(mesh));
        const float world[16] = {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 500, 600, 7, 1};   // twice as big, moved
        const MapDecal d = box(500, 600, 0, 15, 15, 10);
        std::vector<float> tris;
        decal_model_triangles(m, world, d, tris);
        DecalMesh out;
        project_decal(d, tris, out);
        CHECK_NEAR(area(out), 30.0 * 30.0, 0.1);
        CHECK_NEAR(out.pos[2], 6.0f, 1e-4f);
    }
}

CM_TEST(world_decals, smooth_flag_takes_the_surface_normals) {
    // A roof ridge along Y: two slopes that share the edge x = 0.
    const std::vector<float> tris = {0, -50, 0, 0, 50, 0, 50, 0, 50, 0, 50, 0, 0, -50, 0, -50, 0, 50};
    MapDecal d = box(0, 0, 0, 100, 100, 100);
    DecalMesh flat, smooth;
    project_decal(d, tris, flat);
    d.flags = kDecalSmoothNormals;
    project_decal(d, tris, smooth);
    CHECK_EQ(flat.vertices(), size_t(4));
    CHECK_EQ(smooth.vertices(), size_t(4));
    for (size_t v = 0; v < 4; ++v) {
        CHECK_NEAR(flat.nrm[v * 3 + 2], -1.0f, 1e-6f);
        const float x = smooth.pos[v * 3], side = x > 1 ? 1.0f : x < -1 ? -1.0f : 0.0f;
        CHECK_NEAR(smooth.nrm[v * 3], side * std::sqrt(0.5f), 1e-5f);
    }
}

CM_TEST(world_decals, uv_scale_offset_and_mirror) {
    MapDecal d = box(0, 0, 0, 1, 1, 1);
    d.uvScale0[0] = 2; d.uvScale0[1] = 3;
    d.uvOffset0[0] = 0.25f; d.uvOffset0[1] = -1;
    const float raw[2] = {0.5f, 0.2f};
    float uv[2];
    decal_uv(d, 0, raw, uv);
    CHECK_NEAR(uv[0], 1.5f, 1e-6f);
    CHECK_NEAR(uv[1], -0.6f, 1e-6f);   // (1 - 0.2 - 1) x 3: a negative offset mirrors
    decal_uv(d, 2, raw, uv);
    CHECK_NEAR(uv[0], 0.5f, 1e-6f);
}

CM_TEST(world_decals, skips_what_the_client_never_shows) {
    MapDecal d = box(0, 0, 0, 1, 1, 1);
    CHECK(decal_skip(d) == DecalSkip::None);
    d.flags = kDecalNoTerrain | kDecalNoProps;
    CHECK(decal_skip(d) == DecalSkip::NoSurface);
    d.flags = kDecalStartsHidden;
    CHECK(decal_skip(d) == DecalSkip::Hidden);
    d.flags = kDecalNoProps;
    CHECK(decal_skip(d) == DecalSkip::None);
    d.extents[2] = 0;
    CHECK(decal_skip(d) == DecalSkip::BadNumbers);
    d.extents[2] = 1;
    d.rotation[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(decal_skip(d) == DecalSkip::BadNumbers);
}

CM_TEST(world_decals, finds_every_placement_of_a_guid) {
    WorldScene s;
    for (const auto& [guid, model] : {std::pair<uint64_t, uint32_t>{7, 2}, {8, 1}, {7, 0}, {0, 0}}) {
        PropInstance p;
        p.guid = guid;
        p.model = model;
        s.props.push_back(p);
    }
    s.extras.decals.decals.assign(2, box(0, 0, 0, 1, 1, 1));
    s.extras.decals.decals[0].propIds = {7, 0, 99};
    s.extras.decals.decals[1].propIds = {8};
    s.extras.decalLooks.resize(2);
    s.extras.decalLooks[0].ok = true;   // the second has no look: nothing to print
    const auto on = decal_props(s);
    CHECK_EQ(on.size(), size_t(2));
    CHECK_EQ(on[0].model, 0u); CHECK_EQ(on[0].prop, 2u);
    CHECK_EQ(on[1].model, 2u); CHECK_EQ(on[1].prop, 0u);
}

CM_TEST(world_decals, look_reads_colour_mask_and_uv_sets) {
    MapDecal d;
    d.textures = {11, 12, 13};
    ShaderRecipe r;
    r.decoded = true;
    RecipeSampler normal = sampler(1, {0}, {"lit"}, {});
    for (int k = 0; k < 3; ++k) normal.channels[k].curves = {"2a-1"};
    RecipeSampler mask = sampler(2, {0}, {"opacity"}, {});
    r.samplers = {normal, mask, sampler(0, {1}, {"lit"}, {})};
    DecalLook l = decal_look(d, r, kAlpha, 4);
    CHECK(l.ok);
    CHECK_EQ(l.colour, 11u);
    CHECK_EQ(l.mask, 13u);
    CHECK_EQ(int(l.colourUv), 1);
    CHECK_EQ(int(l.maskUv), 0);
    CHECK(l.lit && l.alpha == DecalAlpha::None && l.blend == DecalBlend::Alpha);
    CHECK_EQ(int(l.sortOrder), 4);

    r.samplers = {sampler(0, {0}, {"emission"}, {"opacity"}, {"sat(2a)"})};
    l = decal_look(d, r, kAdd, 0);
    CHECK(l.ok && !l.lit && l.alpha == DecalAlpha::Twice && l.blend == DecalBlend::Additive);
}

// A picture that moves slides, turns about its middle and breathes, when its material has a way to move it.
CM_TEST(world_decals, a_picture_slides_turns_and_breathes) {
    MapDecal d;
    d.textures = {11, 12};
    d.flags = kDecalMoves;
    d.animTranslation[0] = 0.25f; d.animTranslation[1] = -0.5f;
    d.animScaleRangeX[0] = d.animScaleRangeX[1] = d.animScaleRangeY[0] = d.animScaleRangeY[1] = 1;
    ShaderRecipe r;
    r.decoded = true;
    r.samplers = {sampler(0, {0}, {"lit"}, {}), sampler(1, {0}, {"opacity"}, {})};
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).motion.any());
    r.samplers[0].uvTransforms = {"TexTransform0"};
    DecalMotion m = decal_look(d, r, kAlpha, 0).motion;
    CHECK(m.colour && !m.mask);
    const auto check = [&m](double t, float u, float v, float wantU, float wantV) {
        float x[6];
        m.at(t, x);
        CHECK_NEAR(x[0] * u + x[1] * v + x[2], wantU, 1e-5);
        CHECK_NEAR(x[3] * u + x[4] * v + x[5], wantV, 1e-5);
    };
    check(0, 0.1f, 0.7f, 0.1f, 0.7f);
    check(5, 0.1f, 0.7f, 0.35f, 0.2f);           // 1.25 and -2.5 pictures: a whole one is not seen
    m.slide[0] = m.slide[1] = 0;
    m.turn = 3.14159265f / 4;
    check(2, 0.5f, 0.5f, 0.5f, 0.5f);
    check(2, 1, 0.5f, 0.5f, 1);                  // a quarter turn, from u to v
    m.turn = 0;
    m.sizeU[0] = 0.5f;                           // between 0.5 and 1.5: sin(0.5 / 0.5 x t) x 0.5 + 1
    m.sizeSpeed[0] = 0.5f;
    check(3.14159265 / 2, 1, 1, 1.25f, 1);
    d.flags = 0;
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).motion.any());
    d.flags = kDecalMoves;
    d.animRotation = NAN;
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).motion.any());
}

// What cannot be read is left out with a reason, never guessed.
CM_TEST(world_decals, look_refuses_what_it_does_not_know) {
    MapDecal d;
    d.textures = {11};
    ShaderRecipe r;
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).ok);
    r.decoded = true;
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).ok);   // no texture
    r.samplers = {sampler(0, {0}, {"lit"}, {"opacity"})};
    CHECK(decal_look(d, r, kAlpha, 0).ok);
    const DecalLook odd = decal_look(d, r, kOnePlusOne, 0);
    CHECK_FALSE(odd.ok);
    CHECK_FALSE(odd.why.empty());
    r.samplers = {sampler(5, {0}, {"lit"}, {"opacity"})};   // a texture the decal does not list
    CHECK_FALSE(decal_look(d, r, kAlpha, 0).ok);
}
