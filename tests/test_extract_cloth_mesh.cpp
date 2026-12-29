/// @file
/// @brief A model's cloth as meshes at rest (castlemist/extract/cloth_mesh.h): what each mesh holds,
///        that none comes twice, and on the archive's own models that a load that asks for it has it.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdlib>

namespace ex = castlemist::extract;

namespace {

/// A triangle that faces +z, its normals the other way, pinned at vertex 0.
ClothPieceCPU piece() {
    ClothPieceCPU p;
    p.vertices.resize(3);
    p.vertices[1].px = p.vertices[2].py = 1.0f;
    for (GVertex& v : p.vertices) v.nz = -1.0f, v.tx = 1.0f, v.bidx[0] = 4, v.bwt[0] = 1.0f;
    p.indices = {0, 1, 2};
    p.materialIndex = 2;
    p.materialToken = 77;
    p.visBone = 9;
    p.fvf = 0x101;
    p.lockCount = 1;
    p.hasWeights = true;
    return p;
}

Gw2Dat& cloth_dat() {
    static Gw2Dat dat;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    if (dat.mft_data_list.empty()) load_dat_file(dat, path);
    return dat;
}

std::shared_ptr<ModelPreview> load(uint32_t fileId, bool cloth) {
    Gw2Dat& dat = cloth_dat();
    (void)FIXTURE_ROW(dat, fileId, "MODL");
    ModelLoadOptions o{/*wantGame=*/false, /*decodeTextures=*/false};
    o.clothMeshes = cloth;
    auto m = load_model_by_fileid(dat, fileId, o);
    CHECK(m != nullptr);
    return m;
}

const ModelMeshCPU* part(const ModelPreview& m, int k) {
    for (const ModelMeshCPU& x : m.meshes)
        if (x.sourceIndex == ex::kClothPart + k) return &x;
    return nullptr;
}

} // namespace

CM_TEST(cloth_mesh, a_piece_is_a_part_of_its_own_with_its_bones) {
    const ModelMeshCPU m = ex::cloth_mesh(piece(), 3);
    CHECK_EQ(m.sourceIndex, ex::kClothPart + 3);
    CHECK(ex::is_cloth_mesh(m));
    CHECK_EQ(m.meshName, std::string("cloth"));
    CHECK_EQ(m.materialIndex, 2u);
    CHECK_EQ(m.materialToken, uint64_t(77));
    CHECK_EQ(m.visBone, uint64_t(9));
    CHECK_EQ(m.vertexCount, 3u);
    CHECK_EQ(m.fvf, 0x101u);
    CHECK(m.hasSkin && m.hasTangents && !m.hasColor);
    CHECK_EQ(m.vertices[1].bidx[0], 4u);
    CHECK_EQ(m.vertices[0].nz, 1.0f);   // turned to the side the triangle faces
    CHECK_EQ(m.vertices[0].tx, 1.0f);   // the tangent follows the UVs: it stays

    ClothPieceCPU odd = piece();
    odd.hasWeights = false;
    odd.indices = {0, 1, 9, 0, 1, 2, 0};   // a corner past the vertices, and a loose end
    const ModelMeshCPU o = ex::cloth_mesh(odd, 0);
    CHECK(!o.hasSkin);
    CHECK(o.indices == std::vector<uint32_t>({0, 1, 2}));
    odd.indices = {0, 1, 9};
    CHECK(ex::cloth_mesh(odd, 0).vertices.empty());   // nothing to draw
}

CM_TEST(cloth_mesh, no_piece_is_added_twice) {
    ModelPreview m;
    m.clothPieces = {piece(), ClothPieceCPU{}, piece()};
    CHECK_EQ(ex::append_rest_cloth(m), 2);
    CHECK_EQ(m.meshes.size(), size_t(2));
    CHECK(part(m, 0) && !part(m, 1) && part(m, 2));
    CHECK_EQ(m.totalVerts, 6u);
    CHECK_EQ(m.totalTris, 2u);
    CHECK_EQ(ex::append_rest_cloth(m), 0);
    m.meshes.erase(m.meshes.begin());
    CHECK_EQ(ex::append_rest_cloth(m), 1);   // only the one that is gone
    CHECK_EQ(m.meshes.size(), size_t(2));
}

CM_TEST(cloth_mesh, a_bone_we_cannot_find_leaves_the_piece_without_weights) {
    castlemist::model::ClothPiece from;
    from.verts.resize(1);
    from.verts[0].boneIdx[0] = 0, from.verts[0].boneIdx[1] = 1;
    from.verts[0].boneWt[0] = 0.25f, from.verts[0].boneWt[1] = 0.25f;
    from.boneBindings = {11, 22};
    from.hasWeights = true;
    from.visBone = 5;
    const ClothPieceCPU good = ex::cloth_piece(from, {7, 3});
    CHECK(good.hasWeights);
    CHECK_EQ(good.visBone, uint64_t(5));
    CHECK_EQ(good.vertices[0].bidx[0], 7u);
    CHECK_EQ(good.vertices[0].bidx[1], 3u);
    CHECK_NEAR(good.vertices[0].bwt[0], 0.5f, 1e-6f);   // they add up to 1
    CHECK(!ex::cloth_piece(from, {7, -1}).hasWeights);
    CHECK(!ex::cloth_piece(from, {7}).hasWeights);
}

// The cloth that was missing until "Cloth" was pressed (2245424, 3122017).
CM_TEST(cloth_mesh, real_cloth_is_among_the_meshes_from_the_start) {
    for (const uint32_t file : {2245424u, 3122017u}) {
        const auto with = load(file, true), without = load(file, false);
        CHECK(!with->clothPieces.empty());
        CHECK_EQ(without->clothPieces.size(), with->clothPieces.size());
        CHECK_EQ(with->meshes.size(), without->meshes.size() + with->clothPieces.size());
        uint32_t cloth = 0;
        for (size_t k = 0; k < with->clothPieces.size(); ++k) {
            const ModelMeshCPU* m = part(*with, static_cast<int>(k));
            CHECK(m != nullptr);
            if (!m) continue;
            CHECK(m->hasSkin);
            CHECK_EQ(m->vertices.size(), with->clothPieces[k].vertices.size());
            cloth += m->vertexCount;
        }
        CHECK_EQ(with->totalVerts, without->totalVerts + cloth);
        // The camera frames it: every vertex is inside the sphere.
        for (const ModelMeshCPU& m : with->meshes)
            for (const GVertex& v : m.vertices) {
                const float d[3] = {v.px - with->center[0], v.py - with->center[1], v.pz - with->center[2]};
                CHECK(d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= with->radius * with->radius * 1.0001f);
            }
    }
    CHECK_EQ(part(*load(2245424, true), 0)->vertexCount, 13320u);
}

CM_TEST(cloth_mesh, a_model_of_cloth_alone_has_a_body) {
    const auto with = load(32725, true), without = load(32725, false);
    CHECK(without->meshes.empty());
    CHECK(!with->meshes.empty());
    CHECK(with->totalVerts > 0 && with->totalTris > 0);
}

// A net and the same net ripped: the clips' keys pick one, by the bone each piece names.
CM_TEST(cloth_mesh, of_several_looks_one_is_shown_at_rest) {
    const auto m = load(2598319, true);
    ex::PartVisibility rest;
    for (const ModelMeshCPU& x : m->meshes) rest.add(static_cast<uint32_t>(x.sourceIndex), x.visBone, false);
    rest.set_clips(m->animClipVis, ex::rest_visibility_clip(m->animClips.size(), [&](size_t i) { return m->animClips[i].name; }));
    rest.update(-1, 0.0f);
    int cloth = 0, shown = 0;
    for (size_t i = 0; i < m->meshes.size(); ++i)
        if (ex::is_cloth_mesh(m->meshes[i])) ++cloth, shown += rest.shown(i);
    std::printf("    %d of %d cloth parts at rest\n", shown, cloth);
    CHECK(cloth >= 2);
    CHECK(shown >= 1 && shown < cloth);
}

// A vendor's curtain is cloth and a far stand-in, nothing else: the cloth is what is seen up close.
CM_TEST(cloth_mesh, a_curtains_cloth_replaces_its_far_stand_in) {
    const auto m = load(3135444, true);
    std::vector<uint32_t> flags;
    for (const ModelMeshCPU& x : m->meshes) flags.push_back(x.meshFlags);
    const std::vector<bool> near_ = ex::lod_view_default_shown(flags);
    CHECK_EQ(m->meshes.size(), size_t(2));
    for (size_t i = 0; i < m->meshes.size(); ++i) CHECK_EQ(near_[i], ex::is_cloth_mesh(m->meshes[i]));
}
