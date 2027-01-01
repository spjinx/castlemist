/// @file
/// @brief The guild emblem on what is worn (ripper/worn_emblem.h): the meshes it is laid on, and
///        the guild gear of the real Gw2.dat.

#include "test_framework.h"

#include "castlemist/ripper/guild_emblem.h"
#include "castlemist/ripper/worn_emblem.h"

#include "castlemist/exportgltf/print_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2dat.h"

#include "ripper_real_data.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace castlemist::ripper;

namespace {

std::vector<uint8_t> flat(std::array<uint8_t, 4> c) {
    std::vector<uint8_t> out;
    for (int i = 0; i < kEmblemSize * kEmblemSize; ++i) out.insert(out.end(), c.begin(), c.end());
    return out;
}

/// Two squares side by side facing +z; the emblem's UVs (set 1) run 0 to 1 over the first and 1 to 2 over the second.
ModelPreview two_squares() {
    ModelPreview m;
    m.textures.resize(1);
    m.textures[0].width = m.textures[0].height = 1;
    m.textures[0].rgba = {9, 8, 7, 255};
    m.materials.resize(1);
    m.materials[0].emblemUv = 1;
    m.materials[0].diffuseTex = 0;
    m.gameMaterials.resize(1);
    GameSamplerCPU s;
    s.role = "emblemtex";
    s.gameTex = -1;
    m.gameMaterials[0].samplers = {s};
    ModelMeshCPU mesh;
    for (int q = 0; q < 2; ++q)
        for (int i = 0; i < 4; ++i) {
            GVertex v{};
            const float x = static_cast<float>(i & 1), y = static_cast<float>(i >> 1);
            v.px = 10 * (static_cast<float>(q) * 2 + x), v.py = 10 * y;
            v.nz = 1;
            v.u = 0.25f, v.v = 0.75f;
            v.uv1[0][0] = static_cast<float>(q) * 1.5f + x, v.uv1[0][1] = y;
            v.bidx[0] = static_cast<uint32_t>(3 + i), v.bwt[0] = 1;
            mesh.vertices.push_back(v);
        }
    mesh.indices = {0, 1, 2, 1, 3, 2, 4, 5, 6, 5, 7, 6};
    mesh.hasSkin = true;
    mesh.vertexCount = 8;
    MorphTargetCPU morph;
    morph.name = "wide";
    for (int i = 0; i < 24; ++i) morph.delta.push_back(static_cast<float>(i));
    mesh.morphs = {morph};
    m.meshes = {mesh};
    m.totalVerts = 8, m.totalTris = 4;
    return m;
}

} // namespace

CM_TEST(worn_emblem, it_is_laid_on_the_triangles_that_show_it) {
    ModelPreview m = two_squares();
    CHECK(takes_emblem(m));
    CHECK(wear_emblem(m, flat({200, 100, 50, 64})));
    CHECK_EQ(m.meshes.size(), 2u);
    CHECK_EQ(m.materials.size(), 2u);
    CHECK_EQ(m.gameMaterials.size(), 2u);   // side by side with the materials
    CHECK(m.materials[1].overlay);
    CHECK_FALSE(m.materials[0].overlay);
    if (m.meshes.size() != 2) return;
    const ModelMeshCPU& e = m.meshes[1];
    CHECK_EQ(e.materialIndex, 1u);
    CHECK_EQ(e.vertices.size(), 4u);        // the first square alone
    CHECK_EQ(e.indices.size(), 6u);
    CHECK_EQ(m.totalVerts, 12u);
    CHECK_EQ(m.totalTris, 6u);
    CHECK(e.hasSkin);
    for (const GVertex& v : e.vertices) {
        CHECK(v.pz > 0 && v.pz < 0.1f);     // just in front of the cloth
        CHECK(v.bidx[0] >= 3 && v.bidx[0] <= 6 && v.bwt[0] == 1.0f);   // moved by the same bones
        CHECK(std::abs(v.u - v.px / 10) < 1e-5f && std::abs(v.v - v.py / 10) < 1e-5f);
    }
    CHECK_EQ(e.morphs.size(), 1u);
    if (!e.morphs.empty()) CHECK_EQ(e.morphs[0].delta.size(), 12u);
    const ModelTextureCPU& t = m.textures[static_cast<size_t>(m.materials[1].surfaceTex)];
    CHECK_EQ(t.width, kEmblemSize);
    const size_t mid = (static_cast<size_t>(t.width) * static_cast<size_t>(t.height) / 2 + static_cast<size_t>(t.width) / 2) * 4;
    CHECK((std::vector<uint8_t>(&t.rgba[mid], &t.rgba[mid] + 4) == std::vector<uint8_t>{200, 100, 50, 128}));   // twice as solid
}

CM_TEST(worn_emblem, the_piece_itself_stays_as_it_is) {
    const ModelPreview before = two_squares();
    ModelPreview m = before;
    CHECK(wear_emblem(m, flat({200, 100, 50, 255})));
    CHECK(m.textures[0].rgba == before.textures[0].rgba);
    CHECK_EQ(m.materials[0].diffuseTex, 0);
    CHECK(m.meshes[0].indices == before.meshes[0].indices);
    CHECK_EQ(m.meshes[0].vertices.size(), before.meshes[0].vertices.size());
    CHECK(m.gameMaterials[0].samplers[0].gameTex > 0);   // the game's shader has it in its own slot
}

CM_TEST(worn_emblem, cloth_shows_it_on_both_sides) {
    ModelPreview m = two_squares();
    m.meshes[0].meshName = "cloth";
    CHECK(wear_emblem(m, flat({1, 2, 3, 255})));
    CHECK_EQ(m.meshes.size(), 3u);
    if (m.meshes.size() != 3) return;
    CHECK(m.meshes[2].vertices[0].pz < 0);
    CHECK(m.meshes[2].vertices[0].nz < 0);
    CHECK_EQ(m.meshes[2].materialIndex, 1u);
}

CM_TEST(worn_emblem, nothing_is_laid_where_there_is_no_place) {
    ModelPreview m = two_squares();
    CHECK_FALSE(wear_emblem(m, {1, 2, 3}));   // no picture
    CHECK_EQ(m.meshes.size(), 1u);
    m.materials[0].emblemUv = -1;
    m.gameMaterials[0].samplers.clear();
    CHECK_FALSE(takes_emblem(m));
    CHECK_FALSE(wear_emblem(m, flat({1, 2, 3, 255})));
    CHECK_EQ(m.meshes.size(), 1u);
    // UVs that are no numbers, and corners that are not there.
    ModelPreview bad = two_squares();
    for (GVertex& v : bad.meshes[0].vertices) v.uv1[0][0] = std::nanf("");
    bad.meshes[0].indices.push_back(99), bad.meshes[0].indices.push_back(0), bad.meshes[0].indices.push_back(1);
    wear_emblem(bad, flat({1, 2, 3, 255}));
    CHECK_EQ(bad.meshes.size(), 1u);
}

CM_TEST(worn_emblem, a_print_leaves_it_out) {
    ModelPreview m = two_squares();
    CHECK(wear_emblem(m, flat({1, 2, 3, 255})));
    const auto had = castlemist::exportgltf::print_soup(two_squares()), has = castlemist::exportgltf::print_soup(m);
    CHECK(!had.triangles.empty());
    CHECK_EQ(has.triangles.size(), had.triangles.size());
}

// Guild gear of every kind, and a cape of each race: all of it has the place, and shows most of the emblem.
CM_TEST(worn_emblem, the_guild_gear_of_the_real_archive_shows_it) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::string bad;
    for (const uint32_t file : {65742u, 60348u, 65748u, 65766u, 1437948u, 882192u, 2229218u, 2229220u, 2229222u, 2229224u, 2229226u, 2229228u,
                                2229230u, 2229232u, 2229236u, 2723734u, 3690591u}) {
        ModelLoadOptions opts;
        opts.clothMeshes = true;
        const auto model = load_model_by_fileid(dat, file, opts);
        const std::string name = " " + std::to_string(file);
        if (!model) {
            bad += name + " unread";
            continue;
        }
        const size_t meshes = model->meshes.size(), textures = model->textures.size();
        const std::vector<uint8_t> first = textures ? model->textures[0].rgba : std::vector<uint8_t>{};
        if (!takes_emblem(*model) || !wear_emblem(*model, flat({255, 0, 0, 255})) || model->meshes.size() == meshes) {
            bad += name + " has no place";
            continue;
        }
        if (textures && model->textures[0].rgba != first) bad += name + " changed";
        double area = 0;   // of the picture, as the UVs show it
        for (size_t i = meshes; i < model->meshes.size(); ++i) {
            const ModelMeshCPU& e = model->meshes[i];
            if (!model->materials[e.materialIndex].overlay) bad += name + " material";
            for (size_t t = 0; t + 2 < e.indices.size(); t += 3) {
                const GVertex &a = e.vertices[e.indices[t]], &b = e.vertices[e.indices[t + 1]], &c = e.vertices[e.indices[t + 2]];
                area += std::abs((b.u - a.u) * (c.v - a.v) - (c.u - a.u) * (b.v - a.v)) / 2;
                for (const GVertex* v : {&a, &b, &c})
                    if (!(v->u > -0.001f && v->u < 1.001f && v->v > -0.001f && v->v < 1.001f)) bad += name + " uv";
            }
        }
        if (area < 0.3) bad += name + " area " + std::to_string(area);
    }
    CHECK_EQ(bad, std::string());
}
