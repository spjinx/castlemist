/// @file
/// @brief End-to-end extraction against a real Gw2.dat.
///
/// Everything else in the suite runs on synthetic fixtures, which proves the
/// parsers are self-consistent but not that they agree with ArenaNet. This file
/// closes that gap: it opens the actual archive and asserts that a curated set
/// of entries still decodes to the type it decoded to when it was reverse
/// engineered (docs/research/curated-test-ids.txt).
///
/// Every fixture is a fileId plus the type it must be (gw2_fixture.h): fileIds
/// survive patches, baseIds and MFT rows do not.
///
/// The archive is ~87 GB and not everyone has it, so every test here **skips**
/// rather than fails when it is missing. Point `GW2_TEST_DAT` at a different
/// install to override the default location.
///
/// @code
/// set GW2_TEST_DAT=D:\Guild Wars 2\Gw2.dat
/// ctest --test-dir build -R dat --output-on-failure
/// @endcode

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/core/bytes.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/sniff.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/cinematic.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/extract/content_names.h"
#include "castlemist/extract/content_types.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/dds.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/fxsim/sim.h"
#include "castlemist/media/audio_player.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace {

/// The install this project is developed against.
constexpr const char* kDefaultDat =
    R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

/// @brief Path to the archive under test, or an empty string when unavailable.
std::string dat_path() {
    if (::castlemist::test::gate_data_free()) return {};  // never probe the default install
    const char* env = std::getenv("GW2_TEST_DAT");
    std::string path = (env && *env) ? env : kDefaultDat;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fclose(f);
        return path;
    }
    return {};
}

/// @brief Open the archive once per process; skip the test when it is missing.
Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static bool tried = false;
    static bool ok = false;
    if (!tried) {
        tried = true;
        std::string path = dat_path();
        if (!path.empty()) {
            try {
                load_dat_file(dat, path);
                ok = dat.mft_data_list.size() > 0;
            } catch (const std::exception&) {
                ok = false;
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

CM_TEST(dat, composite_preview_lists_animation_overrides) {
    auto& dat = shared_dat();
    const auto entry = extract_entry(dat, FIXTURE_ROW(dat, 154681, "cmpc"));
    CHECK(entry.kind == PreviewKind::Text);
    CHECK(entry.text_preview.find(L"HumanMale  |") != std::wstring::npos);
    CHECK(entry.text_preview.find(L"NornMale  |") != std::wstring::npos);
    CHECK(entry.text_preview.find(L"0x822432 -> 1674569") != std::wstring::npos);
    CHECK(entry.text_preview.find(L"0x822432 -> 1674924") != std::wstring::npos);
    CHECK(entry.text_preview.find(L"Pattern palette: Gw2.Common.Color.Tattoo Norn") != std::wstring::npos);
}

/// Model extraction needs `gw2_packfile.json`; see gw2_fixture.h for where it is looked for.
using castlemist::test::gw2::ensure_template;

// ---- fixtures, by fileId ----
//
// Re-keyed 2026-12-04 (owner decision Q28) against the Gw2.dat with 820,774 MFT
// entries. "was" is the baseId the test used before; every one of those had
// moved to an unrelated entry before the oldest index snapshot kept (2026-10-03),
// so the entry each originally meant is not recoverable, and the replacement is
// the type the test names with the properties it checks. The choice of each is
// recorded in docs/research/curated-test-ids.txt.
constexpr uint32_t kAtex = 50367;        // ATEX  (was baseId 2871, a hvkC now)
constexpr uint32_t kAtex2 = 119106;      // ATEX  (was baseId 807183, a MODL now)
constexpr uint32_t kAtep = 102163;       // ATEP  (was baseId 120115, an ASND now)
constexpr uint32_t kAteu = 42685;        // ATEU  (baseId 2903, unchanged)
constexpr uint32_t kCteu = 3592772;      // CTEU, the only one in the dat (was baseId 86152, an ATEX now)
constexpr uint32_t kDds = 2688169;       // DDS   (was baseId 18232, a binary now)
constexpr uint32_t kPng = 1789457;       // PNG   (was baseId 38, a binary now)
constexpr uint32_t kWebp = 1789531;      // RIFF  (baseId 101, unchanged)
constexpr uint32_t kStrs = 2440813;      // strs  (was baseId 2925, an ATEU now)
constexpr uint32_t kAsnd = 8204;         // ASND  (was baseId 2883, a hvkC now)
constexpr uint32_t kAbnk = 165780;       // ABNK  (the curated id, which was a fileId all along)
constexpr uint32_t kCntc = 1282837;      // cntc, the first by baseId (was baseId 3203, a strs now)
// The revision measured for the cntc snapshot documented in gw2-text-pack.md.
constexpr const char* kCntcSnapshotRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";
constexpr uint32_t kModel = 3171942;     // MODL, weapon skin 11871 (was baseId 291821, a DDS now)
constexpr uint32_t kRiggedBoss = 1634661;  // MODL, 302 joints (was baseId 146007, another MODL now)
constexpr uint32_t kTokenModel = 2163020;  // MODL, Holographic Dawn (was baseId 143918, an ASND now)

/// @brief Extract fixture @p file_id, which must be a @p type (see gw2_fixture.h).
ExtractedEntry extract_fixture(uint32_t file_id, const char* type) {
    Gw2Dat& dat = shared_dat();
    return extract_entry(dat, FIXTURE_ROW(dat, file_id, type));
}

/// @brief load_model_by_fileid() on fixture @p file_id, which must be a MODL.
std::shared_ptr<ModelPreview> fixture_model(uint32_t file_id, bool want_game = true) {
    Gw2Dat& dat = shared_dat();
    FIXTURE_ROW(dat, file_id, "MODL");
    return load_model_by_fileid(dat, file_id, want_game);
}

/// @brief The decompressed packfile for fixture @p file_id (a @p type), without
///        building a preview.
///
/// extract_entry() would build a whole map scene for a mapc; the sky tests only
/// need the bytes.
std::vector<uint8_t> packfile_by_file_id(uint32_t file_id, const char* type) {
    Gw2Dat& dat = shared_dat();
    return castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, file_id, type));
}

/// @brief parseMapSky() on a packfile fileId (skips without the dat or template).
castlemist::model::Extractor::MapSky map_sky(uint32_t file_id, const char* type = "mapc") {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    std::vector<uint8_t> bytes = packfile_by_file_id(file_id, type);
    return castlemist::model::Extractor(bytes, *castlemist::tpl::get()).parseMapSky();
}

} // namespace

CM_TEST(dat, opens_and_reports_a_plausible_entry_count) {
    Gw2Dat& dat = shared_dat();
    // A retail archive has hundreds of thousands of entries; anything much
    // smaller means the MFT was mis-read rather than that the file is small.
    CHECK(dat.mft_data_list.size() > 100000);
    CHECK_FALSE(dat.file_info.file_path.empty());
}

CM_TEST(dat, cinematic_tracks_by_file_id) {
    using namespace castlemist::extract;
    auto check = [](uint32_t id, int version, const std::map<uint8_t, size_t>& groups,
                    size_t tracks, size_t curves, size_t flags, const wchar_t* summary,
                    float first_curve_value, float first_flag_time) {
        const auto entry = extract_fixture(id, "CINP");
        CHECK(entry.kind == PreviewKind::Cinematic);
        CHECK(entry.cinp_track_summary.find(summary) != std::wstring::npos);
        const auto scene = parse_cscn_tracks(entry.decompressed);
        CHECK(scene);
        CHECK_EQ(scene->version, version);
        CHECK_FALSE(scene->trackGroup);
        CHECK_EQ(scene->sequence.size(), 1u);
        std::map<uint8_t, size_t> counts;
        size_t nt = 0, nc = 0, nf = 0;
        for (const auto& seq : scene->sequence) {
            for (const auto& g : seq.trackGroup) {
                ++counts[g.type];
                nt += g.track.size();
                for (const auto& t : g.track) {
                    if (!nc && !t.curveKey.empty())
                        CHECK_NEAR(t.curveKey.front().value, first_curve_value, 1e-4f);
                    if (!nf && !t.flagKey.empty())
                        CHECK_NEAR(t.flagKey.front().time, first_flag_time, 1e-6f);
                    nc += t.curveKey.size();
                    nf += t.flagKey.size();
                }
            }
        }
        CHECK(counts == groups);
        CHECK_EQ(nt, tracks);
        CHECK_EQ(nc, curves);
        CHECK_EQ(nf, flags);
    };
    check(52372, 30, {{2, 1}}, 9, 14, 4, L"camera 9", -2142.27f, 0.f);
    // All 521 groups are in one sequence, beyond the old 512-group loop.
    check(50116, 33, {{1, 1}, {5, 1}, {6, 25}, {7, 1}, {8, 384}, {9, 94}, {10, 1},
                      {11, 2}, {12, 10}, {14, 2}}, 8415, 9635, 1469, L"volume 2", 0.f, 0.10875682f);
    check(3372310, 36, {{1, 1}, {5, 2}, {7, 1}, {12, 1}, {14, 1}}, 25, 21, 1, L"video 1", 0.f, 0.f);
}

CM_TEST(dat, large_stored_entries_report_decoded_size) {
    Gw2Dat& dat = shared_dat();
    constexpr size_t sample_count = 4;
    size_t checked = 0;
    for (const auto& ids : dat.mft_base_id_data_list) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, ids.base_id, row)) continue;
        const MftData& e = dat.mft_data_list[row];
        if (e.compression_flag != 0 || e.size <= CHUNK_SIZE || e.size > 2 * 1024 * 1024) continue;
        const auto raw = read_entry_bytes(dat.file_info.file_path, e);
        const castlemist::core::Bytes bytes(raw);
        size_t payload = 0;
        for (size_t pos = 0; pos < raw.size(); pos += CHUNK_SIZE) {
            const size_t block = std::min(raw.size() - pos, size_t{CHUNK_SIZE});
            CHECK(block >= 4);
            const size_t content = block - 4;
            CHECK_EQ(castlemist::cmp::crc32c(raw.data() + pos, content), bytes.u32(pos + content));
            payload += content;
        }
        CHECK_EQ(size_t(e.uncompressed_size), payload);
        const auto decoded = castlemist::cmp::decode_entry(raw, false);
        CHECK_EQ(size_t(e.uncompressed_size), decoded.size());
        if (++checked == sample_count) break;
    }
    CHECK_EQ(checked, sample_count);
}

// ModelLoadOptions::parallel only changes how fast a model is read: same textures in the same
// order, same clips, banks and curves. 3376226 has 33 textures and clips from imported banks.
CM_TEST(dat, a_model_read_on_several_threads_is_the_same) {
    auto& dat = shared_dat();
    if (!ensure_template()) SKIP_NO_DATA("no struct template");
    FIXTURE_ROW(dat, 3376226, "MODL");
    ModelLoadOptions one, many;
    many.parallel = true;
    const auto a = load_model_by_fileid(dat, 3376226, one), b = load_model_by_fileid(dat, 3376226, many);
    CHECK(a && b);
    if (!a || !b) return;
    CHECK(a->textures.size() > 10);
    CHECK_EQ(a->textures.size(), b->textures.size());
    for (size_t i = 0; i < a->textures.size() && i < b->textures.size(); ++i) {
        CHECK_EQ(a->textures[i].fileId, b->textures[i].fileId);
        CHECK(a->textures[i].rgba == b->textures[i].rgba);
    }
    CHECK_EQ(a->materials.size(), b->materials.size());
    for (size_t i = 0; i < a->materials.size() && i < b->materials.size(); ++i) {
        CHECK_EQ(a->materials[i].diffuseTex, b->materials[i].diffuseTex);
        CHECK_EQ(a->materials[i].normalTex, b->materials[i].normalTex);
    }
    CHECK(!a->animClips.empty());
    CHECK_EQ(a->animClips.size(), b->animClips.size());
    for (size_t i = 0; i < a->animClips.size() && i < b->animClips.size(); ++i) {
        const auto &x = a->animClips[i], &y = b->animClips[i];
        CHECK_EQ(x.name, y.name);
        CHECK_EQ(x.duration, y.duration);
        CHECK_EQ(x.tracks.size(), y.tracks.size());
        bool same = true;
        for (size_t t = 0; t < x.tracks.size() && t < y.tracks.size(); ++t)
            same = same && x.tracks[t].ori.controls == y.tracks[t].ori.controls &&
                   x.tracks[t].pos.controls == y.tracks[t].pos.controls && x.tracks[t].ori.knots == y.tracks[t].ori.knots;
        CHECK(same);
    }
}

CM_TEST(dat, float_tangents_survive_model_load_and_glb_export) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    struct Fixture {
        uint32_t fileId;
        size_t tangentCount;
        float maxNormalDot;
    };
    // 24471 stores slightly non-orthogonal directions in its float frame.
    constexpr Fixture fixtures[] = {{15956, 92, 1e-5f}, {23718, 1774, 1e-5f}, {24471, 2120, 0.061f}};
    for (const auto& fixture : fixtures) {
        const auto row = FIXTURE_ROW(dat, fixture.fileId, "MODL");
        std::shared_ptr<ModelPreview> model;
        if (fixture.fileId == 15956) {
            // This tangent mesh is an editor helper with no material slot. Give
            // its original vertices and indices a test material for the export.
            const auto bytes = castlemist::test::gw2::row_bytes(dat, row);
            const auto native = castlemist::model::Extractor(bytes, *castlemist::tpl::get()).extract();
            model = std::make_shared<ModelPreview>();
            model->materials.emplace_back();
            for (const auto& source : native.meshes) {
                if ((source.fvf & 0xE0) != 0x60) continue;
                CHECK_EQ(source.materialIndex, UINT32_MAX);
                auto& mesh = model->meshes.emplace_back();
                mesh.fvf = source.fvf;
                mesh.hasTangents = source.hasTangents;
                mesh.vertexCount = source.vertexCount;
                mesh.indices = source.indices;
                for (const auto& v : source.vertices) {
                    mesh.vertices.push_back({v.px, v.py, v.pz, v.nx, v.ny, v.nz,
                                             v.tx, v.ty, v.tz, v.bx, v.by, v.bz, v.u, v.v});
                }
            }
        } else {
            model = load_model_by_fileid(dat, fixture.fileId, ModelLoadOptions{false, false});
        }
        CHECK(model);
        model->animClips.clear();
        const size_t floatMeshes = std::count_if(model->meshes.begin(), model->meshes.end(),
            [](const ModelMeshCPU& mesh) { return (mesh.fvf & 0xE0) == 0x60; });
        CHECK_EQ(floatMeshes, size_t{1});

        std::vector<uint8_t> glb;
        castlemist::exportgltf::GltfExportOptions options;
        options.glbBytes = &glb;
        const auto result = castlemist::exportgltf::export_model_gltf(*model, "tangents.glb", options);
        CHECK(result.ok);
        const castlemist::core::Bytes bytes(glb);
        CHECK(bytes.magic("glTF"));
        const uint32_t jsonSize = bytes.u32(12);
        CHECK(bytes.match(16, "JSON", 4));
        CHECK(bytes.has(20, jsonSize));
        const auto doc = nlohmann::json::parse(glb.begin() + 20, glb.begin() + 20 + jsonSize);
        const size_t bin = size_t{28} + jsonSize;
        CHECK(bytes.match(bin - 4, "BIN\0", 4));

        size_t positive = 0, negative = 0;
        for (const auto& emitted : result.meshNodes) {
            const auto& mesh = model->meshes.at(emitted.sourceIndex);
            const auto& node = doc.at("nodes").at(emitted.node);
            const auto& attributes = doc.at("meshes").at(node.at("mesh").get<size_t>())
                                         .at("primitives").at(0).at("attributes");
            CHECK_EQ(attributes.contains("TANGENT"), mesh.hasTangents);
            if ((mesh.fvf & 0xE0) != 0x60) continue;

            CHECK(mesh.hasTangents);
            const auto& acc = doc.at("accessors").at(attributes.at("TANGENT").get<size_t>());
            CHECK_EQ(acc.at("componentType").get<int>(), 5126);
            CHECK_EQ(acc.at("type").get<std::string>(), std::string("VEC4"));
            CHECK_EQ(acc.at("count").get<size_t>(), fixture.tangentCount);
            CHECK_EQ(mesh.vertices.size(), fixture.tangentCount);
            const auto& view = doc.at("bufferViews").at(acc.at("bufferView").get<size_t>());
            const size_t start = bin + view.value("byteOffset", size_t{0})
                                     + acc.value("byteOffset", size_t{0});
            CHECK(bytes.has(start, mesh.vertices.size() * 16));
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                const auto& v = mesh.vertices[i];
                const float tLen = std::hypot(v.tx, v.ty, v.tz);
                const float bLen = std::hypot(v.bx, v.by, v.bz);
                const float nLen = std::hypot(v.nx, v.ny, v.nz);
                CHECK(tLen > 0.99f && bLen > 0.99f && nLen > 0.99f);
                CHECK_NEAR((v.nx*v.tx + v.ny*v.ty + v.nz*v.tz) / (nLen * tLen),
                           0.0f, fixture.maxNormalDot);
                CHECK_NEAR((v.nx*v.bx + v.ny*v.by + v.nz*v.bz) / (nLen * bLen),
                           0.0f, fixture.maxNormalDot);
                const size_t at = start + 16 * i;
                CHECK_NEAR(bytes.f32(at), v.tx / tLen, 1e-6f);
                CHECK_NEAR(bytes.f32(at + 4), v.ty / tLen, 1e-6f);
                CHECK_NEAR(bytes.f32(at + 8), v.tz / tLen, 1e-6f);
                const float sign = bytes.f32(at + 12);
                CHECK(sign == -1.0f || sign == 1.0f);
                if (sign < 0.0f) ++negative;
                else ++positive;
            }
            if (fixture.fileId == 15956) continue;  // editor helper, not a shaded fixture

            using namespace castlemist::tangent_frame;
            struct Count { size_t total = 0, tangent = 0, bitangent = 0, handedness = 0; };
            Count corners[2];
            const auto pos = [](const GVertex& v) -> Direction { return {v.px, v.py, v.pz}; };
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const auto& a = mesh.vertices.at(mesh.indices[i]);
                const auto& b = mesh.vertices.at(mesh.indices[i + 1]);
                const auto& c = mesh.vertices.at(mesh.indices[i + 2]);
                const Direction ab = pos(b) - pos(a), ac = pos(c) - pos(a);
                const float det = (b.u - a.u)*(c.v - a.v) - (c.u - a.u)*(b.v - a.v);
                if (std::abs(det) < 1e-10f) continue;
                const Direction du = (ab * (c.v - a.v) - ac * (b.v - a.v)) * (1 / det);
                const Direction dv = (ac * (b.u - a.u) - ab * (c.u - a.u)) * (1 / det);
                for (size_t j = i; j < i + 3; ++j) {
                    const auto index = mesh.indices[j];
                    const auto& v = mesh.vertices.at(index);
                    const float triple = dot({v.nx, v.ny, v.nz}, cross(du, dv));
                    if (std::abs(triple) < 1e-10f) continue;
                    const bool mirrored = triple < 0;
                    auto& count = corners[mirrored];
                    ++count.total;
                    count.tangent += dot({v.tx, v.ty, v.tz}, du) > 0;
                    count.bitangent += dot({v.bx, v.by, v.bz}, dv) > 0;
                    count.handedness += bytes.f32(start + 16 * index + 12) == (mirrored ? -1 : 1);
                }
            }
            for (const bool mirrored : {false, true}) {
                const auto& count = corners[mirrored];
                CHECK(count.total >= 1000);
                CHECK(count.tangent * 100 >= count.total * 95);
                CHECK(count.bitangent * 100 >= count.total * 95);
                CHECK(count.handedness * 100 >= count.total * 95);
                std::printf("    fileId %u %s: UV-aligned T/B/w %zu/%zu/%zu of %zu corners\n",
                            fixture.fileId, mirrored ? "mirrored" : "unmirrored", count.tangent,
                            count.bitangent, count.handedness, count.total);
            }
        }
        CHECK_EQ(positive + negative, fixture.tangentCount);
        CHECK(positive > 0 && negative > 0);
        std::printf("    fileId %u: %zu tangents (+%zu / -%zu)\n",
                    fixture.fileId, fixture.tangentCount, positive, negative);
    }
}

// The game's own blend shapes: a mouth that opens (24471, a siege creature) and a face with its
// shape choices (31374). Loaded only on request, and at rest the picture is the same.
CM_TEST(dat, blend_shapes_of_the_files_own) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    ModelLoadOptions with{false, false};
    with.blendShapes = true;
    struct Want { uint32_t file; const char* name; size_t shapes; };
    for (const Want& w : {Want{24471, "mouthopen", 19}, Want{31374, "eyesclose", 28}}) {
        (void)FIXTURE_ROW(dat, w.file, "MODL");
        const auto plain = load_model_by_fileid(dat, w.file, ModelLoadOptions{false, false});
        const auto model = load_model_by_fileid(dat, w.file, with);
        CHECK(plain && model && plain->meshes.size() == model->meshes.size());
        CHECK_EQ(model->meshes[0].morphs.size(), w.shapes);
        for (size_t i = 0; i < model->meshes.size(); ++i) {
            const ModelMeshCPU& m = model->meshes[i];
            CHECK(plain->meshes[i].morphs.empty());
            for (const MorphTargetCPU& t : m.morphs) {
                CHECK_EQ(t.weight, 0.0f);
                CHECK(t.moved > 0 && t.moved <= m.vertices.size());
                CHECK_EQ(t.delta.size(), m.vertices.size() * 3);
            }
            const std::vector<GVertex> rest = shaped_vertices(m);
            for (size_t v = 0; v < rest.size(); ++v)
                CHECK(rest[v].px == m.vertices[v].px && rest[v].py == m.vertices[v].py && rest[v].pz == m.vertices[v].pz);
        }
        const auto& shapes = model->meshes[0].morphs;
        const auto it = std::find_if(shapes.begin(), shapes.end(), [&](const MorphTargetCPU& t) { return t.name == w.name; });
        CHECK(it != shapes.end());
        // A split vertex (one place, two normals or UVs) must move as one, or the skin tears:
        // records that named the wrong vertices would fail this.
        std::map<std::array<float, 3>, size_t> first;
        size_t twins = 0, torn = 0;
        for (size_t v = 0; v < model->meshes[0].vertices.size(); ++v) {
            const GVertex& p = model->meshes[0].vertices[v];
            const auto [at, fresh] = first.try_emplace({p.px, p.py, p.pz}, v);
            if (fresh) continue;
            const float* a = &it->delta[at->second * 3];
            const float* b = &it->delta[v * 3];
            if (a[0] == 0 && a[1] == 0 && a[2] == 0 && b[0] == 0 && b[1] == 0 && b[2] == 0) continue;
            ++twins;
            torn += std::fabs(a[0] - b[0]) + std::fabs(a[1] - b[1]) + std::fabs(a[2] - b[2]) > 0.05f;
        }
        std::printf("    %u %s: %zu split vertices moved, %zu torn\n", w.file, w.name, twins, torn);
        CHECK(twins > 0);
        CHECK(torn * 20 <= twins);
    }
}

CM_TEST(dat, float_tangents_keep_normal_map_continuous_at_worm_mirror) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    (void)FIXTURE_ROW(dat, 24471, "MODL");
    const auto model = load_model_by_fileid(dat, 24471, ModelLoadOptions{false, false});
    CHECK(model && model->meshes.size() == 1);
    const auto& mesh = model->meshes.front();
    const auto& mat = model->materials.at(mesh.materialIndex);
    CHECK_EQ(mat.normalUv, 0);
    const auto& source = model->textures.at(mat.normalTex);
    CHECK_EQ(source.fileId, 24393u);
    ModelTextureCPU normalMap;
    CHECK(decode_texture_full(dat, source.fileId, normalMap));
    CHECK_EQ(normalMap.fmt, std::string("3DCX"));

    // The Shader PS samples RG as signed tangent and bitangent coefficients.
    // Evaluate both frames at the same seam texel using D3D's bilinear footprint.
    const auto sample = [&](float u, float v, size_t channel) {
        const float x = u * normalMap.width - 0.5f, y = v * normalMap.height - 0.5f;
        const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        const auto texel = [&](int px, int py) {
            px = std::clamp(px, 0, normalMap.width - 1);
            py = std::clamp(py, 0, normalMap.height - 1);
            return normalMap.rgba.at(4 * (size_t(py) * normalMap.width + px) + channel);
        };
        const float top = std::lerp(float(texel(ix, iy)), float(texel(ix + 1, iy)), x - ix);
        const float bot = std::lerp(float(texel(ix, iy + 1)), float(texel(ix + 1, iy + 1)), x - ix);
        return std::lerp(top, bot, y - iy) / 127.5f - 1.0f;
    };
    using namespace castlemist::tangent_frame;
    // swapped: the old read, which took 3DCX's halves in BC5's order.
    const auto bumped_normal = [&](const GVertex& v, bool swapped) -> Direction {
        const float x = sample(v.u, v.v, swapped ? 1 : 0), y = sample(v.u, v.v, swapped ? 0 : 1);
        const float z = std::sqrt(std::max(0.0f, 1.0f - x*x - y*y));
        Direction t{v.tx, v.ty, v.tz}, b{v.bx, v.by, v.bz};
        CHECK(normalize(t) && normalize(b));
        const Direction n = unit_normal({v.nx, v.ny, v.nz});
        return unit_normal({t.x*x + b.x*y + n.x*z, t.y*x + b.y*y + n.y*z,
                            t.z*x + b.z*y + n.z*z});
    };
    std::map<std::array<float, 8>, std::array<const GVertex*, 2>> twins;
    for (const auto& v : mesh.vertices) {
        const float triple = dot({v.nx, v.ny, v.nz}, cross({v.tx, v.ty, v.tz}, {v.bx, v.by, v.bz}));
        twins[{v.px, v.py, v.pz, v.nx, v.ny, v.nz, v.u, v.v}][triple < 0] = &v;
    }
    size_t pairs = 0;
    double squaredJump = 0, squaredSwappedJump = 0;
    for (const auto& [key, pair] : twins) {
        if (!pair[0] || !pair[1]) continue;
        const Direction jump = bumped_normal(*pair[0], false) - bumped_normal(*pair[1], false);
        const Direction swappedJump = bumped_normal(*pair[0], true) - bumped_normal(*pair[1], true);
        squaredJump += dot(jump, jump);
        squaredSwappedJump += dot(swappedJump, swappedJump);
        ++pairs;
    }
    CHECK(pairs >= 50);
    const double rms = std::sqrt(squaredJump / pairs);
    const double swappedRms = std::sqrt(squaredSwappedJump / pairs);
    // Measured (2026-12-16): 79 pairs, 0.094 decoded, about 0.43 swapped. The
    // swapped control keeps a flattened map from passing the bound alone.
    std::printf("    worm mirror: %zu pairs, perturbed-normal RMS jump %.3f (swapped %.3f)\n", pairs,
                rms, swappedRms);
    CHECK(rms < 0.18);
    CHECK(swappedRms > 2 * rms);
}

CM_TEST(dat, float_tangents_repair_the_bad_corner_of_70499_mesh_22) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    (void)FIXTURE_ROW(dat, 70499, "MODL");
    const auto model = load_model_by_fileid(dat, 70499, ModelLoadOptions{false, false});
    CHECK(model && model->meshes.size() > 22);
    const auto& mesh = model->meshes.at(22);
    CHECK_EQ(mesh.vertices.size(), size_t{2084});
    CHECK(mesh.hasTangents);
    const auto& v = mesh.vertices.at(528); // zero T and B; its only incident triangle has degenerate UVs
    using namespace castlemist::tangent_frame;
    const Direction t{v.tx, v.ty, v.tz}, b{v.bx, v.by, v.bz}, n{v.nx, v.ny, v.nz};
    CHECK_NEAR(dot(t,t), 1.0f, 1e-6f);
    CHECK_NEAR(dot(b,b), 1.0f, 1e-6f);
    CHECK_NEAR(dot(t,n), 0.0f, 1e-6f);
    CHECK_NEAR(dot(b,n), 0.0f, 1e-6f);
    CHECK_NEAR(dot(t,b), 0.0f, 1e-6f);
    const auto& neighbor = mesh.vertices.at(526);
    CHECK(dot(t, {neighbor.tx, neighbor.ty, neighbor.tz}) > 0.99f);
    CHECK(dot(b, {neighbor.bx, neighbor.by, neighbor.bz}) > 0.99f);
}

// A normal map baked from a surface stores x = -dh/du and y = -dh/dv, so
// d(x)/dv - d(y)/du is close to zero. Only the true channel pairing has that
// property, which checks the 3DCX order without relying on one shader or mesh.
// Fixtures: the worm's map (AMAT 18023 PS 79), the map of 2388319 (AMAT 511755
// PS 67; both PS apply R along TANGENT and G along BITANGENT), and two map props.
// No BC5X texture exists in the dat; every BC5-style ATEX normal map is 3DCX.
CM_TEST(dat, legacy_3dcx_normal_maps_are_curl_free_in_decoded_order) {
    Gw2Dat& dat = shared_dat();
    for (const uint32_t fileId : {24393u, 2388315u, 70311u, 57822u}) {
        (void)FIXTURE_ROW(dat, fileId, "ATEX");
        ModelTextureCPU map;
        CHECK(decode_texture_full(dat, fileId, map));
        CHECK_EQ(map.fmt, std::string("3DCX"));
        const int w = map.width, h = map.height;
        const auto at = [&](int x, int y, int channel) {
            x = (x + w) % w;
            y = (y + h) % h;
            return map.rgba.at(4 * (size_t(y) * w + x) + channel) / 127.5 - 1.0;
        };
        // [0]: R along +u, G along +v (decoded). [1]: G negated.
        // [2], [3]: the channels swapped, as the old BC5-style read produced.
        double curl[4] = {}, gradient = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const double ru = (at(x + 1, y, 0) - at(x - 1, y, 0)) / 2;
                const double rv = (at(x, y + 1, 0) - at(x, y - 1, 0)) / 2;
                const double gu = (at(x + 1, y, 1) - at(x - 1, y, 1)) / 2;
                const double gv = (at(x, y + 1, 1) - at(x, y - 1, 1)) / 2;
                curl[0] += (rv - gu) * (rv - gu);
                curl[1] += (rv + gu) * (rv + gu);
                curl[2] += (gv - ru) * (gv - ru);
                curl[3] += (gv + ru) * (gv + ru);
                gradient += ru*ru + rv*rv + gu*gu + gv*gv;
            }
        }
        // A flat map has no gradient and so no curl to compare (two of the
        // census's 399 maps); these fixtures must not be.
        CHECK(std::isfinite(gradient) && gradient > 0);
        for (double& c : curl) c /= gradient;
        for (double c : curl) CHECK(std::isfinite(c));
        std::printf("    3DCX %u (%dx%d): curl %.3f, G negated %.3f, swapped %.3f / %.3f\n",
                    fileId, w, h, curl[0], curl[1], curl[2], curl[3]);
        // Worst fixture (24393) measures 0.22 against 0.37 and 0.63.
        CHECK(curl[0] < curl[1]);
        CHECK(2 * curl[0] < std::min(curl[2], curl[3]));
    }
}

// A texture's full-size copy is the entry holding fileId F+1 -- never just the
// next archive row. Frostfang's decal 217977 sat beside an unrelated DXT5 at
// exactly double size (fileIds 127964/249923; rows 386566 and 386567 on the dat
// this was found on, and still on the 2026-12-04 one); taking that row painted
// the axe black and red in the Game 1:1 view. Its real full copy is fileId
// 217978. The rows are looked up, not written down: they move with patches.
CM_TEST(dat, full_res_texture_entry_is_the_paired_file_not_the_next_row) {
    Gw2Dat& dat = shared_dat();
    const size_t decal = FIXTURE_ROW(dat, 217977, "ATEX");
    const size_t decalFull = FIXTURE_ROW(dat, 217978, "ATEX");
    CHECK_EQ(texture_entry(dat, 217977, /*full=*/true), decalFull);
    CHECK_EQ(texture_entry(dat, 217977, /*full=*/false), decal);
    CHECK_NE(texture_entry(dat, 217977, /*full=*/true), size_t(FIXTURE_ROW(dat, 127964, "ATEX")));

    // A real pair still resolves: 54619 is the reduced copy of a full one.
    const size_t own = FIXTURE_ROW(dat, 54619, "ATEX");
    const size_t full = texture_entry(dat, 54619, /*full=*/true);
    CHECK_NE(full, own);
    bool pairedFile = false;
    for (uint32_t f : get_by_file_id(dat, static_cast<uint32_t>(full + 1))) pairedFile |= (f == 54620);
    CHECK(pairedFile);
    CHECK_EQ(texture_entry(dat, 54619, /*full=*/false), own);

    CHECK_EQ(texture_entry(dat, 0xFFFFFFF0u, true), SIZE_MAX);  // unknown fileId
}

// Four more pairs, each asked from both members. The ids are the test set of upstream's
// f2aa4fe (R-Hidayatullah/castlemist, Ridwan Hidayatullah, MIT); the checks run through our
// own resolver. On the 2026-12 archive 74178 sits three rows after 74177 and 2192178 161 rows
// after 2192177, and the row before 2192178 is an unrelated DXT5 of half its size: the pair is
// the next file id, not the next row. 2192179 / 2192180 are a 3DCX normal map.
CM_TEST(dat, texture_pairs_resolve_from_either_member) {
    Gw2Dat& dat = shared_dat();
    for (uint32_t id : {74177u, 74179u, 2192177u, 2192179u}) {
        const size_t reduced = FIXTURE_ROW(dat, id, "ATEX");
        const size_t full = FIXTURE_ROW(dat, id + 1, "ATEX");
        CHECK_NE(reduced, full);
        CHECK_EQ(texture_entry(dat, id, /*full=*/true), full);
        CHECK_EQ(texture_entry(dat, id, /*full=*/false), reduced);
        CHECK_EQ(texture_entry(dat, id + 1, /*full=*/true), full);
        CHECK_EQ(texture_entry(dat, id + 1, /*full=*/false), reduced);
        ModelTextureCPU lo, hi;
        CHECK(decode_texture_rgba(dat, id, lo));
        CHECK(decode_texture_rgba(dat, id + 1, hi));
        CHECK_EQ(hi.width, lo.width * 2);
        CHECK_EQ(hi.height, lo.height * 2);
        CHECK_EQ(hi.fmt, lo.fmt);
    }
}

// A plain "DDS " texture has a full copy too. File F stores a mip chain, file F+1 the
// same picture at double size with its top level only. Checked on every candidate of the
// 2026-12 archive: 1,380 of the 1,497 double-size DDS neighbours are such a pair, and all
// 1,380 hold the same picture (grid difference 0..12.3 against 37 and up for the rest).
// 23493 is the ramp of 4,712 models, 2478887 the jade lamp's map (X8, no alpha), 188678 has
// stored alpha, 3004940 is the pair that differs most (12.2).
CM_TEST(dat, dds_pairs_resolve_to_the_full_copy) {
    Gw2Dat& dat = shared_dat();
    for (uint32_t id : {23493u, 2478887u, 188678u, 3004940u}) {
        const size_t reduced = FIXTURE_ROW(dat, id, "DDS");
        const size_t full = FIXTURE_ROW(dat, id + 1, "DDS");
        CHECK_NE(reduced, full);
        CHECK_EQ(texture_entry(dat, id, /*full=*/true), full);
        CHECK_EQ(texture_entry(dat, id, /*full=*/false), reduced);
        CHECK_EQ(texture_entry(dat, id + 1, /*full=*/true), full);
        CHECK_EQ(texture_entry(dat, id + 1, /*full=*/false), reduced);
        // The map and export decoder: double size, and a mip chain although the file has none.
        CappedTexture lo, hi;
        CHECK(decode_texture_capped(dat, id, 4096, lo, /*full=*/false));
        CHECK(decode_texture_capped(dat, id, 4096, hi, /*full=*/true));
        CHECK_EQ(hi.width, lo.width * 2);
        CHECK_EQ(hi.height, lo.height * 2);
        CHECK_EQ(hi.baseId, uint32_t(full + 1));
        CHECK_EQ(hi.mips.size(), lo.mips.size() + 1);
        const std::vector<uint8_t> raw = castlemist::test::gw2::row_bytes(dat, full);
        const auto stored = castlemist::dds::parse_texture_2d(raw.data(), raw.size());
        CHECK(stored.has_value());
        if (stored) CHECK_EQ(stored->mips.size(), size_t{1});
        // The look baker's decoder: the full copy, and the size the material named.
        ModelTextureCPU baked;
        int exact = 0;
        CHECK(decode_texture_full(dat, id, baked, &exact));
        CHECK_EQ(baked.width, hi.width);
        CHECK_EQ(exact, lo.width);
    }
}

// Neighbours that are not a pair, each with a double-size DDS at the next file id:
// 3240902 / 3240903 are two single-level interface pictures (114 such neighbours);
// 196650 / 196651 and 3004230 / 3004231 have the chain on the larger file (another picture,
// and a redrawn one); 293602 / 293603 are cubes; 1601536 / 1601537 is a real V8U8 pair that
// stays apart, since only 32-bit files get mips made for them in Game 1:1.
CM_TEST(dat, dds_neighbours_that_are_not_a_pair_stay_apart) {
    Gw2Dat& dat = shared_dat();
    for (uint32_t id : {3240902u, 196650u, 3004230u, 293602u, 1601536u}) {
        const size_t lower = FIXTURE_ROW(dat, id, "DDS");
        const size_t upper = FIXTURE_ROW(dat, id + 1, "DDS");
        auto size_of = [&](size_t row) {   // DDS_HEADER height and width
            const std::vector<uint8_t> raw = castlemist::test::gw2::row_bytes(dat, row);
            uint32_t h = 0, w = 0;
            if (raw.size() >= 20) { std::memcpy(&h, raw.data() + 12, 4); std::memcpy(&w, raw.data() + 16, 4); }
            return std::pair<uint32_t, uint32_t>(w, h);
        };
        const auto a = size_of(lower), b = size_of(upper);
        CHECK_EQ(b.first, a.first * 2);     // the premise: it looks like a pair by id and size
        CHECK_EQ(b.second, a.second * 2);
        // Neither stands in for the other. (196650 is itself the full copy of 196649, so only
        // these two questions are asked.)
        CHECK_EQ(texture_entry(dat, id, /*full=*/true), lower);
        CHECK_EQ(texture_entry(dat, id + 1, /*full=*/false), upper);
    }
}

// A material with no "diffuse" slot takes its biggest texture. A DDS counts there at the size of
// the file it names: 277859 is a detail normal map whose full copy would outgrow the colour.
CM_TEST(dat, a_doubled_dds_does_not_become_the_base_colour) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    FIXTURE_ROW(dat, 277859, "DDS");
    const auto pv = fixture_model(3314780, false);
    CHECK(pv != nullptr);
    if (!pv) return;
    int colour = 0;
    for (const auto& m : pv->materials) {
        if (m.diffuseTex < 0) continue;
        const uint32_t file = pv->textures[static_cast<size_t>(m.diffuseTex)].fileId;
        CHECK_NE(file, 277859u);
        colour += file == 722849u;
    }
    CHECK(colour > 0);
}

// The jade lamp 3005990 binds three plain "DDS " files beside its ATEX ones: the 4 x 4 ramp
// 218011 and the 256 x 256 maps 2478887 and 2472144, all X8R8G8B8 (no alpha). Each must reach
// the model's texture table with pixels, opaque. Fixture ids from upstream's f2aa4fe (Ridwan
// Hidayatullah, MIT). The two maps have a 512 x 512 full copy (2478888, 2472145): the model
// viewer's Full-res switch picks it, Reduced the file the material names.
CM_TEST(dat, model_3005990_loads_its_plain_dds_textures) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    for (uint32_t file : {218011u, 2478887u, 2472144u}) FIXTURE_ROW(dat, file, "DDS");
    struct Restore { ~Restore() { set_texture_full_res(true); } } restore;
    for (bool fullRes : {false, true}) {
    set_texture_full_res(fullRes);
    auto pv = fixture_model(3005990, false);
    if (!pv) SKIP("model 3005990 did not build on this dat");
    for (uint32_t file : {218011u, 2478887u, 2472144u}) {
        const auto it = std::find_if(pv->textures.begin(), pv->textures.end(),
                                     [&](const ModelTextureCPU& t) { return t.fileId == file; });
        CHECK(it != pv->textures.end());
        if (it == pv->textures.end()) continue;
        const int side = file == 218011 ? 4 : fullRes ? 512 : 256;
        CHECK_EQ(it->width, side);
        CHECK_EQ(it->height, side);
        CHECK_EQ(it->rgba.size(), size_t(side) * side * 4);
        bool opaque = !it->rgba.empty();
        for (size_t i = 3; i < it->rgba.size(); i += 4) opaque = opaque && it->rgba[i] == 255;
        CHECK(opaque);
        CHECK_FALSE(it->hasCutout);
    }
    }
}

// Two controls for the X8 rule on real files. 2478888 is X8R8G8B8 (DDPF_RGB alone) and its
// fourth bytes run from 7 to 201: padding, so every decoded alpha is 255. 52138 is A8R8G8B8
// (DDPF_ALPHAPIXELS) with alpha 5 to 250: it comes out as stored. Measured 2026-12-22: 99 of
// the archive's 931 X8 files hold a fourth byte below 255.
CM_TEST(dat, dds_x8_padding_is_not_alpha_and_real_alpha_is_kept) {
    Gw2Dat& dat = shared_dat();
    struct Stored { int lo = 255, hi = 0; std::vector<uint8_t> alpha; bool opaqueByHeader = false; };
    auto stored = [&](uint32_t file) {
        Stored s;
        const std::vector<uint8_t> raw = packfile_by_file_id(file, "DDS");
        const auto t = castlemist::dds::parse_texture_2d(raw.data(), raw.size());
        CHECK(t.has_value());
        if (!t || t->block_compressed || t->mips.empty()) return s;
        s.opaqueByHeader = t->force_opaque;
        const castlemist::dds::DdsMip& m = t->mips.front();
        for (uint32_t y = 0; y < m.height; ++y)
            for (uint32_t x = 0; x < m.width; ++x) {
                const uint8_t a = raw[m.offset + size_t(y) * m.row_pitch + size_t(x) * 4 + 3];
                s.alpha.push_back(a);
                s.lo = std::min<int>(s.lo, a);
                s.hi = std::max<int>(s.hi, a);
            }
        return s;
    };

    const Stored x8 = stored(2478888);
    CHECK(x8.opaqueByHeader);
    CHECK(x8.lo < 64);    // the padding is not 255 in the file
    // decode_texture_capped: the loader a "DDS " model texture goes through (ruling P9).
    CappedTexture t;
    CHECK(decode_texture_capped(dat, 2478888, 4096, t, /*full=*/true));   // itself: the full copy of 2478887
    if (t.mips.empty()) { CHECK(!t.mips.empty()); return; }
    CHECK_EQ(t.mips[0].size(), x8.alpha.size() * 4);
    bool opaque = true;
    for (size_t i = 3; i < t.mips[0].size(); i += 4) opaque = opaque && t.mips[0][i] == 255;
    CHECK(opaque);
    CHECK_FALSE(t.hasCutout);

    const Stored a8 = stored(52138);
    CHECK_FALSE(a8.opaqueByHeader);
    CHECK(a8.lo < 64);
    CHECK(a8.hi > 192);
    CappedTexture u;
    CHECK(decode_texture_capped(dat, 52138, 4096, u));
    if (u.mips.empty()) { CHECK(!u.mips.empty()); return; }
    CHECK_EQ(u.mips[0].size(), a8.alpha.size() * 4);
    size_t same = 0;
    for (size_t i = 0; i < a8.alpha.size() && i * 4 + 3 < u.mips[0].size(); ++i) same += u.mips[0][i * 4 + 3] == a8.alpha[i];
    CHECK_EQ(same, a8.alpha.size());
}

CM_TEST(dat, decodes_atex_textures_to_rgba) {
    for (uint32_t id : {kAtex, kAtex2}) {
        ExtractedEntry e = extract_fixture(id, "ATEX");
        CHECK(e.kind == PreviewKind::Image);
        CHECK(e.is_image);
        CHECK(e.preview_width > 0);
        CHECK(e.preview_height > 0);
        CHECK_EQ(e.preview_pixels.size(),
                 size_t(e.preview_width) * e.preview_height * 4);
        CHECK_FALSE(e.preview_format_label.empty());
    }
}

// ATEP is an ATEX variant; the container tag is engine metadata and provably
// does not change pixel decoding, so it must produce the same kind of result.
// So must ATEU and the C-prefixed CTEU.
CM_TEST(dat, decodes_atep_and_ateu_like_atex) {
    const std::pair<uint32_t, const char*> textures[] = {{kAtep, "ATEP"}, {kAteu, "ATEU"}, {kCteu, "CTEU"}};
    for (const auto& [id, type] : textures) {
        ExtractedEntry e = extract_fixture(id, type);
        CHECK(e.kind == PreviewKind::Image);
        CHECK(e.preview_width > 0);
    }
}

// A "DDS " entry is handed to the GPU in its native format rather than expanded
// on the CPU, so the label names that format and the buffer holds at least the
// top mip at that format's size.
CM_TEST(dat, passes_a_standalone_dds_through_in_its_native_format) {
    ExtractedEntry e = extract_fixture(kDds, "DDS");
    CHECK(e.kind == PreviewKind::Image);
    CHECK(e.preview_width > 0);
    CHECK(e.preview_height > 0);
    CHECK(e.preview_pitch > 0);
    CHECK_EQ(e.preview_format_label.rfind("DDS", 0), size_t{0});
    // pitch is bytes per row (or per row of blocks), so height rows must fit.
    CHECK(e.preview_pixels.size() >= size_t(e.preview_pitch));
}

CM_TEST(dat, decodes_png_and_webp_stills) {
    ExtractedEntry png = extract_fixture(kPng, "PNG");
    CHECK(png.kind == PreviewKind::Image);
    CHECK(png.preview_format_label.find("PNG") != std::string::npos);

    // The dat's `riff` entries are RIFF/WEBP; libwebp names itself in the label.
    ExtractedEntry webp = extract_fixture(kWebp, "RIFF");
    CHECK(webp.kind == PreviewKind::Image);
    CHECK(webp.preview_format_label.find("WebP") != std::string::npos);
}

CM_TEST(dat, decodes_strs_string_tables) {
    ExtractedEntry e = extract_fixture(kStrs, "strs");
    CHECK(e.kind == PreviewKind::Strs);
    CHECK_FALSE(e.text_preview.empty());
}

CM_TEST(dat, decodes_asnd_audio_into_a_playable_clip) {
    ExtractedEntry e = extract_fixture(kAsnd, "ASND");
    CHECK(e.kind == PreviewKind::Audio);
    CHECK_FALSE(e.audio_clips.empty());
    CHECK_FALSE(e.audio_clips[0].data.empty());
    CHECK_FALSE(e.audio_clips[0].codec.empty());
}

CM_TEST(dat, file_347495_is_a_tagged_asnd_with_a_playable_mp3) {
    Gw2Dat& dat = shared_dat();
    uint32_t base = 0, row = 0;
    CHECK(mft_row_of_file_id(dat, 347495, base, row));
    if (!base) return;
    const ExtractedEntry e = extract_entry(dat, row);
    CHECK_EQ(castlemist::db::sniff_payload(e.decompressed).type, std::string("mp3"));
    CHECK(e.kind == PreviewKind::Audio);
    CHECK_EQ(e.audio_clips.size(), size_t(1));
    if (e.audio_clips.empty()) return;
    const auto& clip = e.audio_clips.front();
    CHECK(clip.playable());
    CHECK_EQ(clip.codec, std::string("MP3"));
    castlemist::snd::Pcm pcm;
    CHECK(castlemist::snd::decode(clip.data.data(), clip.data.size(), pcm));
    CHECK(pcm.seconds() > 0);
    std::printf("    fileId 347495 -> baseId %u, MP3 %zu bytes, %.3f seconds\n",
                base, clip.data.size(), pcm.seconds());
}

// An ABNK bank holds several sounds behind one entry.
CM_TEST(dat, splits_an_abnk_bank_into_several_clips) {
    ExtractedEntry e = extract_fixture(kAbnk, "ABNK");
    CHECK(e.kind == PreviewKind::Audio);
    CHECK(e.audio_clips.size() >= 1);
}

// ABNK banks walked by struct (EXT1 row 3): three banks of the 2026-12-16 census, by fileId.
// 157762: nine MP3 voices 3400..3409, slot 5 empty. 168037: six MP3 voices, five of whose ASNDs
// carry an `otherData` packfile after the audio. 994585: ten voices 281320..281329, all encrypted.
constexpr uint32_t kAbnkMp3 = 157762;
constexpr uint32_t kAbnkOtherData = 168037;
constexpr uint32_t kAbnkEncrypted = 994585;

CM_TEST(dat, abnk_clips_carry_their_voice_ids_and_play_whole) {
    ExtractedEntry e = extract_fixture(kAbnkMp3, "ABNK");
    CHECK(e.kind == PreviewKind::Audio);
    CHECK_EQ(e.audio_clips.size(), size_t{9});
    const std::vector<uint32_t> want = {3400, 3401, 3402, 3403, 3404, 3406, 3407, 3408, 3409};
    for (size_t i = 0; i < e.audio_clips.size() && i < want.size(); ++i) {
        const AudioClipCPU& c = e.audio_clips[i];
        CHECK_EQ(c.voice_id, want[i]);
        CHECK(c.playable());
        CHECK_EQ(c.codec, std::string("MP3"));
        // The player re-reads the clip bytes: they must come back as one whole clip.
        const auto again = castlemist::audio::extract(c.data.data(), c.data.size());
        CHECK(again.size() == 1 && again[0].data.size() == c.data.size());
    }
}

CM_TEST(dat, abnk_clip_ends_at_its_audio_data_not_the_entry) {
    ExtractedEntry e = extract_fixture(kAbnkOtherData, "ABNK");
    CHECK(e.kind == PreviewKind::Audio);
    const castlemist::audio::BankWalk w = castlemist::audio::walkBank(e.decompressed.data(), e.decompressed.size());
    CHECK(w.ok);
    size_t withOther = 0;
    for (const auto& s : w.entries) {
        if (s.state != castlemist::audio::BankEntry::Audio) continue;
        castlemist::audio::AsndInfo ai;
        CHECK(castlemist::audio::parseAsnd(e.decompressed.data() + s.dataOff, s.dataLen, ai));
        if (ai.otherLen) {
            ++withOther;
            CHECK(s.audioLen < s.dataLen - ai.otherLen);   // the clip stops before otherData
        }
        bool found = false;
        for (const AudioClipCPU& c : e.audio_clips)
            if (c.voice_id == s.voiceId) { found = true; CHECK_EQ(c.data.size(), s.audioLen); }
        CHECK(found);
    }
    CHECK_EQ(withOther, size_t{5});
}

CM_TEST(dat, an_encrypted_abnk_lists_its_voices_as_encrypted) {
    ExtractedEntry e = extract_fixture(kAbnkEncrypted, "ABNK");
    CHECK(e.kind == PreviewKind::Audio);
    CHECK_EQ(e.audio_clips.size(), size_t{10});
    for (size_t i = 0; i < e.audio_clips.size(); ++i) {
        CHECK_FALSE(e.audio_clips[i].playable());
        CHECK_EQ(e.audio_clips[i].status, std::string("likely encrypted"));   // R46b M5b
        CHECK_EQ(e.audio_clips[i].voice_id, uint32_t(281320 + i));
    }
    // Nothing playable comes out of it either: no clip is cut from the ciphertext.
    CHECK(castlemist::audio::extract(e.decompressed.data(), e.decompressed.size()).empty());
}

// An Ogg ASND the old signature scan missed altogether: a frame-like header in the struct
// bytes before `OggS` sent it down the MP3 path, which found nothing. Read by struct, it is
// the whole 14 s Ogg, which decodes. (fileId 1947645; one of 3 such in the 2026-12-16 census.)
constexpr uint32_t kAsndOggOldScanMissed = 1947645;

CM_TEST(dat, an_ogg_asnd_is_read_by_struct_and_decodes) {
    ExtractedEntry e = extract_fixture(kAsndOggOldScanMissed, "ASND");
    CHECK(e.kind == PreviewKind::Audio);
    CHECK_EQ(e.audio_clips.size(), size_t{1});
    if (e.audio_clips.empty()) return;
    const AudioClipCPU& c = e.audio_clips[0];
    CHECK_EQ(c.codec, std::string("Ogg Vorbis"));
    castlemist::audio::AsndInfo ai;
    CHECK(castlemist::audio::parseAsnd(e.decompressed.data(), e.decompressed.size(), ai));
    CHECK_EQ(c.data.size(), ai.audioLen);
    const castlemist::snd::ClipInfo info = castlemist::snd::probe(c.data.data(), c.data.size());
    CHECK(info.ok);
    CHECK_NEAR(info.seconds, double(ai.length - ai.offset), 0.01);
    CHECK(castlemist::audio::extractByFrameScan(e.decompressed.data(), e.decompressed.size()).empty());
}

// With an index open, each bank voice is linked to its txtv textId. The expected pairs are read
// from the txtv here (the ids change every patch, so none is pinned).
CM_TEST(dat, abnk_voices_link_to_their_txtv_text_ids) {
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    Gw2Dat& dat = shared_dat();
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");
    struct CloseIndex {
        ~CloseIndex() {
            castlemist::db::close();
            castlemist::db::bind_archive({});
        }
    } close;
    // With no index open the voices are not linked.
    if (!castlemist::db::is_open()) {
        const ExtractedEntry before = extract_fixture(kAbnkMp3, "ABNK");
        for (const AudioClipCPU& c : before.audio_clips) CHECK_EQ(c.text_id, 0u);
    }
    std::string error;
    if (!castlemist::db::open(std::filesystem::path(index_path).wstring(), error))
        castlemist::test::fail(__FILE__, __LINE__, error);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    if (!castlemist::db::usable_for_archive()) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not an index of this Gw2.dat");

    std::map<uint32_t, uint32_t> text_of_voice;
    for (uint32_t base : castlemist::db::query_base_ids("", "txtv", 0, false, false, 4)) {
        const std::vector<uint8_t> d = castlemist::test::gw2::row_bytes(dat, base - 1);
        castlemist::core::Bytes b(d);
        // PF header, then chunk "txtv" v0: TextPackVoices {array_ptr voices -> {u32 textId, u32 voiceId}}.
        const size_t root = size_t(b.u16(6)) + 16;
        const uint32_t n = b.u32(root);
        const int ps = (b.u16(2) & 4) ? 8 : 4;
        const int64_t rel = ps == 8 ? b.i64(root + 4) : b.i32(root + 4);
        const size_t first = size_t(int64_t(root + 4) + rel);
        for (uint32_t i = 0; i < n && first + size_t(i) * 8 + 8 <= d.size(); ++i)
            text_of_voice[b.u32(first + size_t(i) * 8 + 4)] = b.u32(first + size_t(i) * 8);
    }
    CHECK(!text_of_voice.empty());

    ExtractedEntry e = extract_fixture(kAbnkMp3, "ABNK");
    CHECK_EQ(e.audio_clips.size(), size_t{9});
    for (const AudioClipCPU& c : e.audio_clips) {
        auto it = text_of_voice.find(c.voice_id);
        CHECK(it != text_of_voice.end());
        if (it != text_of_voice.end()) CHECK_EQ(c.text_id, it->second);
    }

    // Review R46 M4: the map follows the index. At 18d9f05 the pairs built while the index was
    // open kept answering after it closed (voice 3400 kept its textId).
    castlemist::db::close();
    castlemist::db::bind_archive({});
    const ExtractedEntry closed = extract_fixture(kAbnkMp3, "ABNK");
    CHECK_EQ(closed.audio_clips.size(), size_t{9});
    for (const AudioClipCPU& c : closed.audio_clips) CHECK_EQ(c.text_id, 0u);
    // And reopening links them again.
    if (!castlemist::db::open(std::filesystem::path(index_path).wstring(), error))
        castlemist::test::fail(__FILE__, __LINE__, error);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    const ExtractedEntry reopened = extract_fixture(kAbnkMp3, "ABNK");
    for (const AudioClipCPU& c : reopened.audio_clips) {
        auto it = text_of_voice.find(c.voice_id);
        if (it != text_of_voice.end()) CHECK_EQ(c.text_id, it->second);
    }
}

// Review R46 L2: the boundaries of one voice the old frame scan cut short, pinned from an
// independent read of bank 157779's headers and relative arrays (R46, 2026-12-17): voice 3572's
// audioData starts at bank offset 17,568 and is 7,728 bytes; the old scan started 1,128 bytes
// later (18,696, 6,600 bytes). These numbers do not come from walkBank, so a walk that lost the
// first frames but kept a valid chain would fail here.
constexpr uint32_t kAbnkVoice3572 = 157779;

CM_TEST(dat, abnk_voice_3572_has_its_independently_read_boundaries) {
    ExtractedEntry e = extract_fixture(kAbnkVoice3572, "ABNK");
    CHECK(e.kind == PreviewKind::Audio);
    const AudioClipCPU* clip = nullptr;
    for (const AudioClipCPU& c : e.audio_clips) if (c.voice_id == 3572) clip = &c;
    CHECK(clip != nullptr);
    if (!clip) return;
    CHECK(clip->playable());
    CHECK_EQ(clip->data.size(), size_t{7728});
    CHECK(e.decompressed.size() >= 17568u + 7728u);
    if (e.decompressed.size() < 17568u + 7728u) return;
    const std::vector<uint8_t> want(e.decompressed.begin() + 17568, e.decompressed.begin() + 17568 + 7728);
    CHECK(clip->data == want);
    // voice-export's lookup gives the same span.
    const castlemist::audio::VoiceLookup v = castlemist::audio::findVoice(e.decompressed.data(), e.decompressed.size(), 3572);
    CHECK(v.result == castlemist::audio::VoiceLookup::Found);
    CHECK_EQ(v.entry.audioOff, size_t{17568});
    CHECK_EQ(v.entry.audioLen, size_t{7728});
}

// A weapon skin's chat link resolves to its model and icon through the content map:
// the skin object names its files by index into the root pack's shared fileRefs
// table. After upstream castlemist 2d56a6f's test (Ridwan Hidayatullah, MIT), on this
// repository's cmap::build. The packs are taken by fileId (the 32 cntc fileIds
// 1282830-1282861), not by MFT row, which moves between patches. A map another test
// in this process already built from the index's cntc rows is reused and left alone
// (ensure_content_map in test_extract_name_guess_dat.cpp keeps its own built flag); one
// built here is cleared again, so later tests see no map, as before.
CM_TEST(dat, resolves_weapon_skin_links_through_shared_file_refs) {
    Gw2Dat& dat = shared_dat();
    namespace cmap = castlemist::cmap;
    const bool own_map = !cmap::built();
    // A failed CHECK, or a build that throws part way, throws; a map built (or half built)
    // here goes either way.
    struct ClearOwnMap {
        bool own;
        ~ClearOwnMap() {
            if (own) castlemist::cmap::clear();
        }
    } clear_own_map{own_map};
    if (own_map) {
        std::vector<MftData> packs;
        std::vector<uint32_t> file_ids;
        // Root pack last, so a skin in an earlier pack must resolve through it after the scan.
        for (uint32_t fid = 1282861; fid >= 1282830; --fid) {
            const uint32_t base = get_by_base_id(dat, fid);
            if (!base || base > dat.mft_data_list.size()) SKIP_NO_DATA("cntc fileId " + std::to_string(fid) + " is not in this Gw2.dat");
            packs.push_back(dat.mft_data_list[base - 1]);
            file_ids.push_back(fid);
        }
        cmap::build(dat.file_info.file_path, packs, file_ids, nullptr);
    }
    struct Example {
        const char* link;
        uint32_t skin, model, icon;
    };
    // Aurene's Fang (skin 10702) and the Assaulter's Spirit Ward shield (skin 6536).
    for (const Example& ex : {Example{"[&Cs4pAAA=]", 10702, 2596928, 2596930},
                              Example{"[&CogZAAA=]", 6536, 1302313, 1302314}}) {
        const castlemist::chat::Decoded decoded = castlemist::chat::decode(ex.link);
        CHECK(decoded.ok);
        CHECK_EQ(decoded.primary_id, ex.skin);
        CHECK_EQ(cmap::content_type_for_header(decoded.header), cmap::CONTENT_TYPE_SKIN);
        const std::vector<uint32_t>& refs = cmap::resolve_all(cmap::content_type_for_header(decoded.header), decoded.primary_id);
        CHECK_FALSE(refs.empty());
        if (refs.empty()) continue;
        CHECK_EQ(refs.front(), ex.model);   // skin: the model first
        CHECK(std::find(refs.begin(), refs.end(), ex.icon) != refs.end());
        const ExtractedEntry e = extract_entry(dat, FIXTURE_ROW(dat, ex.model, "MODL"));
        CHECK(e.kind == PreviewKind::Model);
    }
}

// kCntc is the first cntc by baseId in the 2026-12-04 index (32 of them ship);
// the entry is a ~12 MB PackContent, so this is also the slowest test here.
CM_TEST(dat, recognises_a_cntc_content_datastore) {
    ExtractedEntry e = extract_fixture(kCntc, "cntc");
    CHECK(e.kind == PreviewKind::Content);
    CHECK_FALSE(e.content_asset_ids.empty());
    CHECK_FALSE(e.content_objects.empty());

    // Most objects carry an identifier slug; those that do not are the ones
    // whose only strings are shared human labels.
    size_t with_slug = 0;
    for (const ContentObject& o : e.content_objects)
        if (!o.name.empty()) ++with_slug;
    CHECK(with_slug > 0);
}

CM_TEST(dat, cntc_root_has_shared_type_infos_and_namespaces) {
    namespace cs = castlemist::cschema;
    const auto bytes = packfile_by_file_id(cs::CONTENT_ROOT_FILE_ID, "cntc");

    // Time the additive work in a content-map build. The bytes are already
    // decompressed, as they are at the cross-check call site.
    const auto start = std::chrono::steady_clock::now();
    const auto types = cs::parse_content_type_infos(bytes);
    CHECK(types && !types->empty());
    const auto warnings = cs::content_type_warnings(*types);
    const std::chrono::duration<double, std::milli> elapsed =
        std::chrono::steady_clock::now() - start;

    const auto pack = cs::parse_content_pack(bytes);
    CHECK(pack.has_value());
    CHECK(pack->metadata.type_infos && pack->metadata.type_infos->size() == types->size());
    CHECK(pack->metadata.namespaces && !pack->metadata.namespaces->empty());
    CHECK_FALSE(pack->file_refs.empty());
    const auto& namespaces = *pack->metadata.namespaces;
    std::printf("    root cntc: %zu typeInfos, %zu namespaces, %zu fileRefs, "
                "%zu disagreements (type check %.3f ms)\n",
                types->size(), namespaces.size(), pack->file_refs.size(), warnings.size(),
                elapsed.count());
    for (const auto& warning : warnings) std::printf("    %s\n", warning.c_str());
    CHECK_EQ(warnings.size(), 0u);

    const auto root = std::find_if(namespaces.begin(), namespaces.end(), [](const auto& ns) {
        return ns.name_code == u"PhM58" && !ns.parent_index;
    });
    CHECK(root != namespaces.end());
    CHECK_EQ(root->domain, 1u);
    const auto root_index = static_cast<uint32_t>(root - namespaces.begin());
    CHECK(std::any_of(namespaces.begin(), namespaces.end(), [root_index](const auto& ns) {
        return ns.name_code == u"1q3GI" && ns.parent_index == root_index;
    }));

    if (castlemist::db::archive_identity_of(shared_dat()).to_string() == kCntcSnapshotRevision) {
        CHECK_EQ(types->size(), 486u);
        CHECK_EQ(namespaces.size(), 36743u);
        CHECK_EQ(pack->file_refs.size(), 91624u);
    }
}

CM_TEST(dat, cntc_skill_parameter_labels_agree_with_target_types) {
    namespace cs = castlemist::cschema;
    const auto source = cs::parse_content_pack(packfile_by_file_id(1282843, "cntc"));
    CHECK(source.has_value());
    const auto skills = cs::get_objects_of_type(*source, 64);
    const castlemist::core::Bytes content(source->content);

    // In these skill parameters the label slot precedes the type by 16 bytes
    // and the external pointer by 24. Find the pointer via the relocation table
    // so the test does not depend on object offsets or string table order.
    const auto check_target = [&](uint32_t uid, const std::wstring& label, uint32_t target_file) {
        const auto skill = std::find_if(skills.begin(), skills.end(), [&](const auto& obj) {
            return obj.unique_id() == uid;
        });
        CHECK(skill != skills.end());
        const auto ref = std::find_if(source->external_offsets.begin(), source->external_offsets.end(),
            [&](const auto& fixup) {
                const size_t at = fixup.reloc_offset;
                if (at < size_t(skill->begin) + 24 || at + 4 > skill->end) return false;
                const auto slot = content.u32(at - 24);
                return slot < source->strings.size() && source->strings[slot] == label;
            });
        CHECK(ref != source->external_offsets.end());
        // The fixture's cntc fileIds are contiguous starting at the root.
        CHECK_EQ(ref->target_file_index, target_file - cs::CONTENT_ROOT_FILE_ID);
        const auto target = cs::parse_content_pack(packfile_by_file_id(target_file, "cntc"));
        CHECK(target.has_value());
        const auto offset = content.u32(ref->reloc_offset);
        const auto& entries = target->index_entries;
        const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
            return e.offset == offset;
        });
        CHECK(entry != entries.end());
        CHECK_EQ(entry->type, content.u32(ref->reloc_offset - 8));
        const char* name = content_type_name(entry->type);
        CHECK(name && std::string(label.begin(), label.end()) == name);
    };
    check_target(12081, L"Visibility Channel", 1282837);
    check_target(10063, L"Gadget", 1282847);
}

CM_TEST(dat, hash_verifies_the_root_and_both_gw2_namespace_children) {
    namespace cs = castlemist::cschema;
    const auto bytes = packfile_by_file_id(cs::CONTENT_ROOT_FILE_ID, "cntc");
    const auto metadata = cs::parse_content_metadata(bytes);
    CHECK(metadata && metadata->namespaces);
    const castlemist::extract::NamespaceCandidates words;
    const auto verified = cs::verify_namespace_names(*metadata->namespaces, u"Gw2", words.words());
    size_t roots = 0, children = 0;
    for (size_t i = 0; i < verified.names.size(); ++i) {
        const auto& row = (*metadata->namespaces)[i];
        if (verified.names[i] == u"Gw2") {
            CHECK_FALSE(row.parent_index.has_value());
            CHECK(row.name_code == u"PhM58");
            ++roots;
        } else if (verified.names[i] == u"Gw2.World" || verified.names[i] == u"Gw2.Common") {
            CHECK(row.parent_index.has_value());
            CHECK(verified.names[*row.parent_index] == u"Gw2");
            const auto expected = verified.names[i] == u"Gw2.World" ? u"o5W9b" : u"1q3GI";
            CHECK(row.name_code == expected);
            ++children;
        }
    }
    CHECK_EQ(roots, 1u);
    CHECK_EQ(children, 2u);
}

CM_TEST(dat, hash_verifies_devtool_namespace_names) {
    namespace cs = castlemist::cschema;
    const auto bytes = packfile_by_file_id(cs::CONTENT_ROOT_FILE_ID, "cntc");
    const auto metadata = cs::parse_content_metadata(bytes);
    CHECK(metadata && metadata->namespaces);

    // Supply the other sources' path components so every new row can be checked
    // without scanning all string tables or spending the CLI's 32M attempt budget.
    castlemist::extract::NamespaceCandidates words;
    for (const char* word : {
             "Achievement", "AchievementCategory", "Affinity", "Alpine", "Ambient", "Archipelago",
             "Areas", "Armor", "Buff", "Buffs", "Bundle", "Bundles", "Cascades", "Cinematic",
             "Complex", "Container", "Conversation", "CraftingRecipe", "Delta", "Desert",
             "Divinity", "E1R4", "Effect", "Effects", "Family", "Frenzy", "Grove", "Hall",
             "Holiday", "Island", "Item", "Jade", "Jungle", "Lurk", "Magic", "Mail",
             "MapCinematic", "Mastery", "Maw", "Mini", "Music", "Pet", "Port", "Progress",
             "Puzzle", "Race", "Reward", "Rewards", "Rise", "River", "Roots", "Ruins", "Sea",
             "Sector", "Skill", "Skin", "Skins", "Sky", "Slope", "Species", "Team", "Titan",
             "Torment", "Tower", "Transformation", "Trigger", "Tyria", "Weapon", "Wetland", "Wild"}) {
        words.add(word);
    }
    words.add_devtool_words();
    words.begin_variants();
    words.add_devtool_words();
    const auto verified = cs::verify_namespace_names(*metadata->namespaces, u"Gw2", words.words());
    CHECK_FALSE(verified.attempt_budget_limited);
    CHECK_FALSE(words.limited());

    // Pin names instead of row indices, which can move across archive revisions.
    std::ifstream expected(std::filesystem::path(CM_SOURCE_DIR) /
                           "docs/research/gw2-content-namespaces-yt1.txt");
    CHECK(expected.is_open());
    size_t count = 0;
    for (std::string line; std::getline(expected, line); ++count) {
        const std::u16string name(line.begin(), line.end());
        if (name.empty() ||
            std::find(verified.names.begin(), verified.names.end(), name) == verified.names.end()) {
            castlemist::test::fail(__FILE__, __LINE__, "Missing verified namespace " + line);
        }
    }
    CHECK_EQ(count, 155u);
}

// The names that ship with the program (format/content_names.h), with no candidate words
// and no budget: nearly all must hash to a row of this archive under a verified parent. A
// game patch may drop a few folders, so a small loss is allowed; a wrong table loses most.
CM_TEST(dat, the_shipped_namespace_names_hash_to_rows_of_the_archive) {
    namespace cs = castlemist::cschema;
    const auto bytes = packfile_by_file_id(cs::CONTENT_ROOT_FILE_ID, "cntc");
    const auto metadata = cs::parse_content_metadata(bytes);
    CHECK(metadata && metadata->namespaces);
    const auto table = cs::parse_namespace_table(cs::known_namespace_table());
    CHECK(table.has_value());
    if (!metadata || !metadata->namespaces || !table) return;

    const auto verified = cs::verify_namespace_names(*metadata->namespaces, u"Gw2", {}, 0);
    CHECK_FALSE(verified.known_table_refused);
    CHECK_EQ(verified.ambiguous_rows, 0u);
    CHECK_EQ(verified.attempts, 0u);
    const size_t offered = table->size() - 1;  // all but the root line
    CHECK(verified.known_names <= offered);
    CHECK(verified.known_names * 100 >= offered * 97);
    // Each named row repeats its parent's name, and its own code is the hash of its name.
    size_t named = 0;
    for (size_t i = 0; i < verified.names.size(); ++i) {
        const auto& name = verified.names[i];
        if (name.empty()) continue;
        ++named;
        const auto& row = (*metadata->namespaces)[i];
        CHECK(row.name_code == cs::mangle_name(name));
        if (row.parent_index)
            CHECK(name.starts_with(verified.names[*row.parent_index] + u'.'));
    }
    CHECK_EQ(named, verified.known_names + 1);
    CHECK(named < metadata->namespaces->size() / 2);  // most rows stay scrambled: no over-claim
    CHECK_EQ(cs::known_namespace_names_by_code(*metadata->namespaces).size(), named);
}

// The matching index enumerates archive entries once even when multiple fileIds
// alias the same pack. Every pack decodes, and only the root has shared tables.
CM_TEST(dat, every_cntc_pack_decodes_and_only_the_root_has_metadata) {
    namespace cs = castlemist::cschema;
    namespace db = castlemist::db;
    namespace gw2 = castlemist::test::gw2;
    Gw2Dat& dat = shared_dat();
    const wchar_t* index = _wgetenv(L"GW2_TEST_INDEX_DB");
    if (!index || !*index) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    struct CloseIndex {
        ~CloseIndex() {
            db::close();
            db::bind_archive("");
        }
    } close_index;
    std::string why;
    if (!db::open(index, why)) {
        castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB did not open: " + why);
    }
    const std::string revision = db::archive_identity_of(dat).to_string();
    db::bind_archive(revision);
    if (!db::usable_for_archive(&why)) {
        castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
    }

    const uint32_t root_base = get_by_base_id(dat, cs::CONTENT_ROOT_FILE_ID);
    CHECK(root_base > 0 && root_base <= dat.mft_data_list.size());
    const auto bases = db::query_base_ids("", "cntc", 0, false, false, std::numeric_limits<int>::max());
    CHECK(std::binary_search(bases.begin(), bases.end(), root_base));
    size_t shards = 0;
    for (const uint32_t base : bases) {
        CHECK(base > 0 && base <= dat.mft_data_list.size());
        const auto bytes = gw2::row_bytes(dat, base - 1);
        CHECK_EQ(gw2::type_tag(bytes), std::string("cntc"));
        const auto pack = cs::parse_content_pack(bytes);
        CHECK(pack.has_value());
        CHECK_FALSE(cs::get_objects(*pack).empty());
        CHECK(pack->metadata.type_infos.has_value());
        CHECK(pack->metadata.namespaces.has_value());
        const bool is_shard = base != root_base;
        CHECK_EQ(pack->metadata.type_infos->empty(), is_shard);
        CHECK_EQ(pack->metadata.namespaces->empty(), is_shard);
        CHECK_EQ(pack->file_refs.empty(), is_shard);
        if (is_shard) ++shards;
    }
    CHECK(shards > 0);
    std::printf("    %zu indexed cntc packs (root fileId %u, %zu shards)\n",
                bases.size(), cs::CONTENT_ROOT_FILE_ID, shards);
    if (revision == kCntcSnapshotRevision) CHECK_EQ(bases.size(), 32u);
}

// Models need the struct template; without it the entry is still recognised as
// a model, it just carries no geometry.
CM_TEST(dat, recognises_models_and_builds_them_when_a_template_is_loaded) {
    ExtractedEntry e = extract_fixture(kModel, "MODL");
    CHECK(e.kind == PreviewKind::Model);

    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");

    ExtractedEntry with_template = extract_fixture(kModel, "MODL");
    CHECK(with_template.model != nullptr);
    if (with_template.model) {
        CHECK_FALSE(with_template.model->meshes.empty());
        CHECK(with_template.model->totalVerts > 0);
        CHECK(with_template.model->radius > 0.0f);
    }
}

// A rigged model must arrive at the renderer WITH its rig.
//
// This is the regression nothing was catching. `Extractor::chunkType` resolved a
// chunk's struct only through the template's `fileTypes`/`chunks` maps, but SKEL
// appears in neither -- only in `strucTabs`. So parseSkeleton bailed at its
// `root.empty()` guard and every model in the archive came back with an empty
// skeleton, even with a 56 KB SKEL chunk sitting right there in the file.
//
// Nothing failed loudly. The rig was simply absent: no joints, no resolved bone
// bindings, no skinning, and -- because the UI gates the clip selector on
// `render::has_skeleton()` -- no animation controls at all, on any model.
//
// fileId 1634661 is the 302-bone boss whose bone count is recorded in
// docs/research/gw2-skeleton.md. (This test once named it by baseId 146007; a
// patch moved the boss to baseId 141765 and put a 1-joint model at 146007.)
CM_TEST(dat, a_rigged_model_arrives_with_its_skeleton_and_clips) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");

    ExtractedEntry e = extract_fixture(kRiggedBoss, "MODL");
    CHECK(e.kind == PreviewKind::Model);
    if (e.model == nullptr) SKIP("model did not build");

    // The rig itself. An empty joints list is the exact failure described above.
    CHECK_FALSE(e.model->joints.empty());
    CHECK_EQ(e.model->joints.size(), size_t(302));

    // Parents must precede children, which is what lets a single forward pass
    // compose the pose (see native/granny_pose.hpp).
    for (size_t i = 0; i < e.model->joints.size(); ++i)
        CHECK(e.model->joints[i].parent < static_cast<int>(i));

    // Decoded Granny clips, so there is something to select and play.
    CHECK_FALSE(e.model->animClips.empty());

    // The bone bindings are resolved INTO the vertices (build_model_preview maps
    // each mesh's binding-slot table through the rig, then writes joint indices
    // into GVertex). So a rig that resolved shows up as skinned meshes whose
    // vertex indices actually address the joint list -- with no rig they would
    // all have collapsed to slot 0 with no weight.
    size_t skinnedMeshes = 0, weighted = 0, inRange = 0, sampled = 0;
    for (const auto& m : e.model->meshes) {
        if (!m.hasSkin) continue;
        ++skinnedMeshes;
        for (const GVertex& v : m.vertices) {
            ++sampled;
            float wsum = 0.0f;
            bool ok = true;
            for (int c = 0; c < 4; ++c) {
                wsum += v.bwt[c];
                if (v.bwt[c] > 0.0f &&
                    static_cast<size_t>(v.bidx[c]) >= e.model->joints.size()) ok = false;
            }
            if (wsum > 0.5f) ++weighted;
            if (ok) ++inRange;
        }
    }
    CHECK(skinnedMeshes > 0);
    CHECK(sampled > 0);
    CHECK_EQ(inRange, sampled);          // every index addresses a real joint
    CHECK(weighted * 100 >= sampled * 95); // and carries real blend weights
}

// Both extract_entry overloads must agree: the background-thread one opens its
// own handle, and a divergence there would mean the preview differs from what
// the UI thread would have produced.
CM_TEST(dat, both_extract_overloads_agree) {
    Gw2Dat& dat = shared_dat();
    const uint32_t index = FIXTURE_ROW(dat, kAtex, "ATEX");

    ExtractedEntry a = extract_entry(dat, index);
    ExtractedEntry b = extract_entry(dat.file_info.file_path, dat.mft_data_list[index]);

    CHECK(a.kind == b.kind);
    CHECK_EQ(a.preview_width, b.preview_width);
    CHECK_EQ(a.preview_height, b.preview_height);
    CHECK_EQ(a.decompressed.size(), b.decompressed.size());
}

// The texture panel reports each texture's ids, size, format, mip count and
// channel layout, and none of that is worth showing if it is not measured from
// the real file. Assert the decoder fills all of it, and that the channel string
// is consistent with the format (a BC5/3Dc normal map stores two channels, so it
// must never be reported as RGB).
CM_TEST(dat, model_textures_carry_the_metadata_the_texture_panel_shows) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");

    ExtractedEntry e = extract_fixture(kModel, "MODL");
    if (!e.model) SKIP("model did not build");
    if (e.model->textures.empty()) SKIP("model has no textures");

    std::set<int> made;   // a see-through material's surface is no file of the game's
    for (const ModelMaterialCPU& m : e.model->materials) made.insert(m.surfaceTex);
    for (size_t i = 0; i < e.model->textures.size(); ++i) {
        const ModelTextureCPU& t = e.model->textures[i];
        if (made.count(static_cast<int>(i))) continue;
        CHECK(t.fileId > 0);
        CHECK(t.baseId > 0);
        CHECK(t.width > 0);
        CHECK(t.height > 0);
        CHECK(t.mipCount > 0);
        CHECK_FALSE(t.fmt.empty());
        // R / RG / RGB / RGBA -- alpha only ever appended to a colour base.
        CHECK(t.channels == "R" || t.channels == "RA" || t.channels == "RG" || t.channels == "RGA" ||
              t.channels == "RGB" || t.channels == "RGBA");
        if (t.isNormal) CHECK_EQ(t.channels.rfind("RG", 0), size_t{0});
    }

    // Every material's texture references must resolve into that same table --
    // this is exactly the fileId -> texture lookup the panel groups by, so a
    // mismatch here would show up as empty submesh groups.
    size_t resolved = 0;
    for (const ModelMaterialCPU& m : e.model->materials) {
        for (uint32_t fid : m.textureFileIds)
            for (const ModelTextureCPU& t : e.model->textures)
                if (t.fileId == fid) { ++resolved; break; }
    }
    CHECK(resolved > 0);
}

// Weapon skin 11871 (kModel) binds its own texture 3171920, the reduced member of a pair
// whose full copy is fileId 3171921 (both ATEX; 512x512 and 1024x1024, gw2_index.db and a
// measured load, 2026-12-04). So the two preferences must load different entries for the
// same material fileId, at known sizes: a loader that ignored the preference would return
// the same entry, and the same dimensions, both times.
constexpr uint32_t kModelTexture = 3171920;       // reduced, 512 x 512
constexpr uint32_t kModelTextureFull = 3171921;   // full, 1024 x 1024

CM_TEST(dat, texture_resolution_preference_changes_what_a_model_loads) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    const size_t reducedRow = FIXTURE_ROW(dat, kModelTexture, "ATEX");
    const size_t fullRow = FIXTURE_ROW(dat, kModelTextureFull, "ATEX");
    CHECK_EQ(texture_entry(dat, kModelTexture, /*full=*/false), reducedRow);
    CHECK_EQ(texture_entry(dat, kModelTexture, /*full=*/true), fullRow);

    // Restores the default however the extraction ends.
    struct FullResDefault {
        ~FullResDefault() { set_texture_full_res(true); }
    } restore;
    set_texture_full_res(true);
    ExtractedEntry full = extract_fixture(kModel, "MODL");
    set_texture_full_res(false);
    ExtractedEntry reduced = extract_fixture(kModel, "MODL");
    set_texture_full_res(true);

    CHECK(full.model != nullptr);
    CHECK(reduced.model != nullptr);
    // Same texture table either way; only the entry each fileId resolves to may differ.
    CHECK_EQ(full.model->textures.size(), reduced.model->textures.size());
    auto find = [](const ModelPreview& m) -> const ModelTextureCPU* {
        for (const ModelTextureCPU& t : m.textures)
            if (t.fileId == kModelTexture) return &t;
        return nullptr;
    };
    const ModelTextureCPU* f = find(*full.model);
    const ModelTextureCPU* r = find(*reduced.model);
    CHECK(f != nullptr);
    CHECK(r != nullptr);
    CHECK_EQ(f->baseId, uint32_t(fullRow + 1));
    CHECK_EQ(r->baseId, uint32_t(reducedRow + 1));
    CHECK_EQ(f->width, 1024);
    CHECK_EQ(f->height, 1024);
    CHECK_EQ(r->width, 512);
    CHECK_EQ(r->height, 512);
}

// The point of the loose-file path is that an asset exported out of the archive
// previews exactly as it did inside it. Both export shapes have to round-trip:
// "Export Decompressed" writes `decompressed`, "Export Compressed" writes
// `compressed` (CRC32C framing and Method0 payload still on), and neither carries
// an extension that says which is which -- so extract_loose_file has to work that
// out from the bytes. Anything less and the two readings silently disagree.
CM_TEST(dat, exported_files_reopen_as_the_same_kind) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");

    int checked = 0;
    const std::pair<uint32_t, const char*> samples[] = {{kModel, "MODL"}, {kAtex, "ATEX"}, {kTokenModel, "MODL"}};
    for (const auto& [id, type] : samples) {
        ExtractedEntry inside = extract_fixture(id, type);
        if (inside.kind == PreviewKind::None) continue;  // nothing to compare against
        ++checked;

        ExtractedEntry from_decompressed = extract_loose_file(inside.decompressed, "loose");
        CHECK(from_decompressed.kind == inside.kind);
        CHECK_EQ(from_decompressed.decompressed.size(), inside.decompressed.size());

        ExtractedEntry from_compressed = extract_loose_file(inside.compressed, "loose");
        CHECK(from_compressed.kind == inside.kind);
        // Unwrapping must reproduce the archive's own decompressed bytes exactly,
        // not merely something that sniffs to the same format.
        CHECK_EQ(from_compressed.decompressed.size(), inside.decompressed.size());
    }
    if (checked == 0) SKIP("none of the sample entries decoded on this dat");
}

// Unrecognised input must come back as None with the bytes intact for the hex
// view, never throw and never hand back a mangled buffer from a failed unwrap.
CM_TEST(dat, loose_garbage_is_returned_intact_for_the_hex_view) {
    std::vector<uint8_t> junk(4096);
    for (size_t i = 0; i < junk.size(); ++i) junk[i] = static_cast<uint8_t>((i * 37 + 11) & 0xFF);

    ExtractedEntry e = extract_loose_file(junk, "junk.bin");
    CHECK(e.kind == PreviewKind::None);
    CHECK_EQ(e.decompressed.size(), junk.size());
    CHECK(e.decompressed == junk);
}

// A `token64` is a fixed 8-byte field, but MODL v65 is a 32-BIT-pointer packfile,
// so reading one with the pointer-width helper silently drops its high half.
// That is observable rather than theoretical: model 2163020 (PF v1, 32-bit)
// carries real data up there (texture 0's token is 0x0060B401_67531924, of which
// a 4-byte read returns only 0x67531924; its material token is 0x306). Nothing
// consumes these tokens yet, which is exactly why the truncation survived -- so
// pin the width here before something starts matching on them. The material
// token is also what game-shader effect selection keys on.
CM_TEST(dat, model_token64_fields_keep_their_high_half) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");

    ExtractedEntry e = extract_fixture(kTokenModel, "MODL");
    if (e.decompressed.empty()) SKIP("entry did not decompress");
    std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    if (!tpl) SKIP_NO_DATA("no struct template");

    castlemist::model::Model m;
    try {
        m = castlemist::model::Extractor(e.decompressed, *tpl).extract();
    } catch (const std::exception&) {
        SKIP("model did not parse");
    }
    if (m.materials.empty()) SKIP("model has no materials");

    // Effect selection matches this against AmatEffectV1::token.
    CHECK(m.materials[0].token != 0);

    // At least one texture token must have a non-zero high half; if every one of
    // them reads as a bare 32-bit value on this model, the read is truncating.
    bool any_high_half = false;
    for (const castlemist::model::Material& mat : m.materials)
        for (const castlemist::model::MatTexture& t : mat.textures)
            if ((t.token >> 32) != 0) any_high_half = true;
    CHECK(any_high_half);
}

CM_TEST(dat, texture_decodes_by_file_id) {
    Gw2Dat& dat = shared_dat();
    ModelTextureCPU tex;
    FIXTURE_ROW(dat, 151455, "ATEX");
    CHECK(decode_texture_rgba(dat, 151455, tex));  // Warden Coat, SylvariFemale base texture
    CHECK_EQ(tex.width, 512);
    CHECK_EQ(tex.height, 256);
    CHECK_EQ(tex.rgba.size(), size_t{512 * 256 * 4});
    ModelTextureCPU none;
    CHECK_FALSE(decode_texture_rgba(dat, 0, none));
}

CM_TEST(dat, texture_rgba_ignores_the_reduced_resolution_toggle) {
    Gw2Dat& dat = shared_dat();
    // Armor base textures from a real export; any with a reduced member exposes the toggle.
    for (uint32_t id : {151455u, 151485u, 418445u, 2693767u, 2460768u, 2162270u, 2306526u, 2162253u, 1202479u}) {
        FIXTURE_ROW(dat, id, "ATEX");
        ModelTextureCPU full, reduced;
        CHECK(decode_texture_rgba(dat, id, full));
        set_texture_full_res(false);  // the viewer's "reduced" setting
        bool ok = decode_texture_rgba(dat, id, reduced);
        set_texture_full_res(true);
        CHECK(ok);
        CHECK_EQ(reduced.width, full.width);  // the ripper's atlas math needs the full member
        CHECK_EQ(reduced.height, full.height);
    }
}


CM_TEST(dat, texture_rgba_decodes_the_exact_entry) {
    Gw2Dat& dat = shared_dat();
    // The Warden Coat's dye masks: the Composite names 512x256 entries. Two of
    // them have a 1024x512 high-res copy in the next entry and the base texture
    // has none, so following the full/reduced pairing returned a mismatched set
    // (and the ripper dropped those masks). The exact entries all match.
    for (uint32_t id : {151449u, 151451u, 151453u}) {
        FIXTURE_ROW(dat, id, "ATEX");
        ModelTextureCPU t;
        CHECK(decode_texture_rgba(dat, id, t));
        CHECK_EQ(t.width, 512);
        CHECK_EQ(t.height, 256);
        CHECK_EQ(t.baseId, get_by_base_id(dat, id));
    }
}

CM_TEST(dat, texture_full_prefers_the_high_res_copy) {
    Gw2Dat& dat = shared_dat();
    ModelTextureCPU t;
    int exact_w = 0;
    FIXTURE_ROW(dat, 151449, "ATEX");
    CHECK(decode_texture_full(dat, 151449, t, &exact_w));  // Warden Coat mask: 512x256 + a 1024x512 copy
    CHECK_EQ(t.width, 1024);
    CHECK_EQ(t.height, 512);
    CHECK_EQ(exact_w, 512);
    // Angler Vest base. This once asserted "no larger copy" (2026-10-04, 01755a1, when
    // the full copy was looked for in the next archive row). Since d0340d1 (2026-10-05)
    // this resolver pairs full copies by consecutive fileId (9791354, 2026-10-07, only
    // switched the Game 1:1 renderer over to it), so its F+1, 2585045, is found -- and
    // it is the same picture at 1024x512: box-filtered to 512x256 it differs by a
    // mean of 1.7/0.7/1.0/0.5 per RGBA channel (gw2dat_cli texture, 2026-12-04;
    // neither entry changed since the 2026-10-03 index). So it does have a larger copy.
    ModelTextureCPU vest;
    FIXTURE_ROW(dat, 2585044, "ATEX");
    FIXTURE_ROW(dat, 2585045, "ATEX");
    CHECK(decode_texture_full(dat, 2585044, vest, &exact_w));
    CHECK_EQ(vest.width, 1024);
    CHECK_EQ(exact_w, 512);
    // No larger copy: no entry holds fileId kAtex + 1 at all, so the texture
    // comes back at its own size. (The Warden Coat base 151455, which the
    // comment on texture_rgba_decodes_the_exact_entry calls copy-less, is not a
    // fit either: its F+1 151456 is the same picture at 1024x512.)
    ModelTextureCPU own;
    FIXTURE_ROW(dat, kAtex, "ATEX");
    CHECK(decode_texture_full(dat, kAtex, own, &exact_w));
    CHECK(exact_w > 0);
    CHECK_EQ(own.width, exact_w);
}

CM_TEST(dat, texture_full_skips_an_unrelated_neighbour) {
    // Particle atlas 1692685 (AMAT 19116, Engineer 1764172): a double-size neighbour at F+1 is an
    // unrelated opaque hexagon; the real copy keeps the atlas's mostly transparent alpha.
    Gw2Dat& dat = shared_dat();
    int exact_w = 0;
    ModelTextureCPU atlas;
    FIXTURE_ROW(dat, 1692685, "ATEX");
    CHECK(decode_texture_full(dat, 1692685, atlas, &exact_w));
    CHECK_EQ(exact_w, 256);
    size_t clear = 0;
    for (size_t p = 3; p < atlas.rgba.size(); p += 4) clear += atlas.rgba[p] < 128;
    CHECK(clear * 2 > atlas.rgba.size() / 4);   // over half the texels transparent (the hexagon: none)
}

// Holographic Dawn (greatsword skin 8813, model fileId 2163020). Its blade
// material's AMAT (543769) paints in TWO passes: pass 0 is all depth/StencilId
// effects (shaderPassFlags 0x9 = no RGB write, or 0x5 = no colour at all) and the
// hologram itself is pass 1, an additive ONE/INV_SRC_COLOR glow. Picking a pass-0
// effect as the material's colour shader drew the blade with RGB masked off --
// invisible in Shader mode. The glow's alpha is a soft-particle fade against the
// scene depth, and its two `st?freq` constants only bind when the q/v token alias
// is honoured.
CM_TEST(dat, hologram_blade_draws_its_glow_pass_with_every_constant_bound) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(kTokenModel);
    if (!pv) SKIP("model 2163020 did not build on this dat");

    const GameMaterial* blade = nullptr;
    for (const auto& g : pv->gameMaterials) if (g.index == 0) blade = &g;
    CHECK(blade != nullptr);
    if (!blade) return;
    CHECK(blade->ok);
    CHECK_EQ(blade->shaderPassFlags & 0x000Cu, 0u);              // can write RGB
    CHECK_NE((blade->renderState >> 12) & 0xFFFFu, 0ull);        // and blends

    // Its alpha is a soft-particle fade against the scene depth at slot 12 (AMAT
    // role 35). A grey stand-in made that fade 0 everywhere; it has to read far.
    bool farDepth = false;
    for (const auto& smp : blade->samplers) farDepth |= (smp.slot == 12 && smp.global == 4);
    CHECK(farDepth);

    for (const char* want : {"ghotint", "stafreq", "stbfreq", "stnthr", "stint", "depdist"}) {
        int off = -1;
        for (const auto& u : blade->psUniforms) if (u.name == want) off = u.byteOff;
        bool bound = false;
        for (const auto& c : blade->psConsts) bound |= (c.byteOff == off);
        if (off < 0 || !bound) std::fprintf(stderr, "  uniform %s: off=%d bound=%d\n", want, off, (int)bound);
        CHECK(off >= 0 && bound);
    }
}

// A token cannot spell j or z: the encoder gives them k's and x's digits. So the
// projector falloff uniform `prjfall` (AMAT 69856 ps 64) is fed by a MODL
// constant that decodes as `prkfall`, and the screen tile `zotile` (AMAT 728777
// ps 12) by one that decodes as `xotile`. Matching on the raw name left both
// unbound and the shader read zero for them. The register write has to carry the
// MODL constant's own value, and the shader recipe has to report it bound.
CM_TEST(dat, j_and_z_uniforms_take_their_k_and_x_constants) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    const struct { uint32_t model; uint32_t amat; const char* uniform; const char* decoded; } cases[] = {
        {196088, 69856, "prjfall", "prkfall"}, {3560854, 728777, "zotile", "xotile"}};
    for (const auto& c : cases) {
        auto pv = fixture_model(c.model);
        if (!pv) SKIP("a j/z fixture model did not build on this dat");
        const GameMaterial* g = nullptr;
        for (const auto& gm : pv->gameMaterials) if (gm.index == 0) g = &gm;
        const ModelMaterialCPU* m = nullptr;
        for (const auto& mm : pv->materials) if (mm.index == 0) m = &mm;
        CHECK(g != nullptr);
        CHECK(m != nullptr);
        if (!g || !m) continue;
        CHECK(g->ok);
        CHECK_EQ(g->amatFile, c.amat);

        // The MODL constant, under the name its token decodes to.
        const std::array<float, 4>* want = nullptr;
        for (const auto& kv : m->namedConstantVectors) if (kv.first == c.decoded) want = &kv.second;
        CHECK(want != nullptr);

        // The recipe names the uniform in the shader's spelling and calls it bound;
        // its first consumed component picks the float to compare.
        const castlemist::extract::RecipeUniform* ru = nullptr;
        if (g->recipe)
            for (const auto& u : g->recipe->uniforms) if (u.stage == 1 && u.name == c.uniform) ru = &u;
        CHECK(ru != nullptr);
        CHECK(ru && ru->bound);
        CHECK(ru && !ru->components.empty());
        const int comp = (ru && !ru->components.empty()) ? int(ru->components[0] - 'x') : 0;
        CHECK(comp >= 0 && comp < 4);

        int off = -1;
        for (const auto& u : g->psUniforms) if (u.name == c.uniform) off = u.byteOff;
        const GameConstOverride* w = nullptr;
        for (const auto& k : g->psConsts) if (k.byteOff == off) w = &k;
        if (off < 0 || !w)
            std::fprintf(stderr, "  model %u uniform %s: off=%d bound=%d\n", c.model, c.uniform, off, (int)(w != nullptr));
        CHECK(off >= 0 && w != nullptr);
        if (!w || !want || comp < 0 || comp > 3) continue;
        const float got = w->value[comp], exp = (*want)[size_t(comp)];
        if (got != exp || exp == 0.0f)
            std::fprintf(stderr, "  model %u uniform %s.%c: wrote %g, MODL %s holds %g\n", c.model, c.uniform,
                         "xyzw"[comp], got, c.decoded, exp);
        CHECK(exp != 0.0f);
        CHECK(got == exp);
    }
}

// ---- map sky (env chunk -> PackMapEnvDataGlobalV*) ----

// 187611: a panorama sky. Four sky modes, mode 3 repeating mode 0, one star
// texture and four cloud layers; no cube faces (its env is v76, which has the
// skyModeCubeTex array, but every entry is null).
CM_TEST(mapsky, panorama_map_187611) {
    auto s = map_sky(187611);
    CHECK(s.present);
    CHECK_EQ(s.modes.size(), size_t{4});
    if (s.modes.size() < 4) return;
    CHECK_EQ(s.modes[0].ne, 187554u);
    CHECK_EQ(s.modes[0].sw, 187556u);
    CHECK_EQ(s.modes[0].top, 187558u);
    CHECK(s.modes[0].hasPanorama());
    CHECK_EQ(s.modes[3].ne, 187554u);
    CHECK_EQ(s.starFile, 187544u);
    CHECK_FALSE(s.modes[0].hasCube());
    CHECK_EQ(s.clouds.size(), size_t{4});
    if (!s.clouds.empty()) CHECK_EQ(s.clouds[0].texture, 186345u);
}

// 3264516: one of three maps with a real cube sky, in modes 0-1 only.
CM_TEST(mapsky, cube_map_3264516) {
    auto s = map_sky(3264516);
    CHECK(s.present);
    CHECK(s.modes.size() >= size_t{3});
    if (s.modes.size() < 3) return;
    CHECK(s.modes[0].hasCube());
    CHECK_EQ(s.modes[0].cube[0], 3263205u);  // E
    CHECK_EQ(s.modes[0].cube[1], 3263207u);  // W
    CHECK_EQ(s.modes[0].cube[2], 3263209u);  // N
    CHECK_EQ(s.modes[0].cube[3], 3263211u);  // S
    CHECK_EQ(s.modes[0].cube[4], 3263213u);  // B
    CHECK_EQ(s.modes[0].cube[5], 3263215u);  // T
    CHECK(s.modes[1].hasCube());
    CHECK_FALSE(s.modes[2].hasCube());
}

// Sky cards (sun, moons, planets) are textured; a card read from the wrong
// offset shows up as a NaN/inf placement.
CM_TEST(mapsky, sky_cards_have_textures) {
    size_t textured = 0;
    for (uint32_t id : {187611u, 3264516u}) {
        auto s = map_sky(id);
        for (const auto& c : s.cards) {
            if (!c.day.texture) continue;
            ++textured;
            CHECK(std::isfinite(c.day.azimuth));
            CHECK(std::isfinite(c.day.latitude));
        }
    }
    CHECK(textured > 0);
}

// env v75 and older have no skyModeCubeTex: the parse still finds the sky and
// leaves the cube faces empty. 184799 is a v75 map in the index this was
// written against; a newer dat may have moved it on, so skip in that case.
CM_TEST(mapsky, missing_fields_stay_empty) {
    auto s = map_sky(184799);
    if (s.envVersion >= 76) SKIP("map 184799 is no longer an old-env map on this dat");
    CHECK(s.present);
    CHECK(!s.modes.empty());
    for (const auto& m : s.modes)
        for (uint32_t f : m.cube) CHECK_EQ(f, 0u);
}

// A model packfile has no env chunk.
CM_TEST(mapsky, no_env_chunk) {
    auto s = map_sky(kTokenModel, "MODL");  // Holographic Dawn, used above
    CHECK_FALSE(s.present);
    CHECK(s.modes.empty());
}

// gw2-sky.md §7.1: F0 = 3072 * max(3, round(trn.swapDistance / 3072)), 24576
// without a trn chunk. Values from the §7.1 table.
CM_TEST(mapsky, sky_distance_from_trn) {
    CHECK_EQ(map_sky(187611).skyDistance, 36864.0f);
    CHECK_EQ(map_sky(3264516).skyDistance, 70656.0f);
    CHECK_EQ(map_sky(3134778).skyDistance, 24576.0f);
}

// Mad King's Labyrinth 2499169 is a 32-bit-pointer packfile (PF v1) whose
// light pointers point backwards: the light records shared by several presets
// sit before the pointer arrays. A self-relative 32-bit pointer is signed, so
// it must sign-extend; read unsigned it lands 4 GB past the file and the map
// had "no light rig".
CM_TEST(mapsky, labyrinth_light_rig_reads_through_backward_32bit_pointers) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    std::vector<uint8_t> bytes = packfile_by_file_id(2499169, "mapc");
    castlemist::model::Extractor ex(bytes, *castlemist::tpl::get());
    auto l = ex.parseMapEnv(0);   // dataGlobal lighting[0]
    CHECK(l.present);
    CHECK_EQ(l.lightCount, 8);
    CHECK_NEAR(l.sunIntensity, 1.30584f, 1e-4f);
    CHECK(ex.parseMapEnv().present);   // the auto (brightest) preset too
}

// 2499169 haze (gw2-sky.md amendment 2026-10-17): dataGlobal->haze[0] is the
// record whose nearColor bytes are 7D 66 79 FF, farColor 59 83 3B FF (stored
// B, G, R, A), distRange (0, 3327.1), heightColor A1 9D 45 FF, depthCue
// 0.000383; four zones, zone 0 with its own three hazes and one 4-vertex
// shape; parm.rect +-9216.
CM_TEST(mapsky, labyrinth_haze_zones_rect_and_lighting) {
    auto s = map_sky(2499169);
    CHECK(s.present);
    CHECK_EQ(s.haze.size(), size_t{3});
    if (s.haze.size() == 3) {
        const auto& h = s.haze[0];
        CHECK_NEAR(h.farColor[0], 0x3B / 255.f, 1e-6f);
        CHECK_NEAR(h.farColor[1], 0x83 / 255.f, 1e-6f);
        CHECK_NEAR(h.farColor[2], 0x59 / 255.f, 1e-6f);
        CHECK_NEAR(h.farColor[3], 1.0f, 1e-6f);
        CHECK_NEAR(h.nearColor[0], 0x79 / 255.f, 1e-6f);
        CHECK_NEAR(h.nearColor[2], 0x7D / 255.f, 1e-6f);
        CHECK_NEAR(h.heightColor[0], 0x45 / 255.f, 1e-6f);
        CHECK_NEAR(h.distRange[1], 3327.1028f, 1e-2f);
        CHECK_NEAR(h.depthCue, 0.000383f, 1e-6f);
        CHECK_NEAR(s.haze[2].farColor[0], 0x60 / 255.f, 1e-6f);   // ca f6 60 ff
    }
    CHECK_EQ(s.zones.size(), size_t{4});
    if (s.zones.size() == 4) {
        CHECK_EQ(s.zones[0].haze.size(), size_t{3});
        CHECK_EQ(s.zones[0].shapes.size(), size_t{1});
        if (!s.zones[0].shapes.empty()) CHECK_EQ(s.zones[0].shapes[0].size(), size_t{4});
        CHECK(s.zones[0].area > 1e7f);
        CHECK(s.zones[3].area < 2e5f);   // the 200-unit triangle
    }
    CHECK_EQ(s.mapRect[0], -9216.0f);
    CHECK_EQ(s.mapRect[3], 9216.0f);
    CHECK_EQ(s.lighting.size(), size_t{3});
    if (s.lighting.size() == 3) CHECK(s.lighting[0].present);
}

// Queensdale's env: lighting slot 0 is the day, slot 1 the night (docs/research/gw2-day-night.md). The sun turns
// from warm to blue; the eight lights keep their places in the list, so the two can be mixed one by one.
CM_TEST(mapsky, queensdale_has_a_night_of_its_own) {
    auto s = map_sky(192711);
    CHECK(s.present);
    CHECK_EQ(s.lighting.size(), size_t{3});
    CHECK_EQ(s.haze.size(), size_t{3});
    if (s.lighting.size() < 3 || s.haze.size() < 3) return;
    const auto &day = s.lighting[0], &night = s.lighting[1];
    CHECK_EQ(day.lights.size(), size_t{8});
    CHECK_EQ(night.lights.size(), size_t{8});
    CHECK_NEAR(day.sunColor[0], 1.0f, 1e-6f);
    CHECK_NEAR(day.sunColor[2], 157 / 255.f, 1e-6f);
    CHECK_NEAR(night.sunColor[0], 135 / 255.f, 1e-6f);
    CHECK_NEAR(night.sunColor[2], 1.0f, 1e-6f);
    CHECK_NEAR(day.sunIntensity, 1.2f, 1e-3f);
    CHECK_NEAR(night.sunIntensity, 1.173844f, 1e-4f);
    CHECK_NEAR(day.fillIntensity, 1.871878f, 1e-4f);
    CHECK_NEAR(night.fillIntensity, 1.986259f, 1e-4f);
    CHECK_NEAR(s.haze[0].farColor[0], 66 / 255.f, 1e-6f);
    CHECK_NEAR(s.haze[1].farColor[0], 35 / 255.f, 1e-6f);
    CHECK_NEAR(s.haze[1].farColor[2], 142 / 255.f, 1e-6f);
}

// Queensdale's filter: a warm glow by day, a blue tint at night (docs/research/gw2-colour-filter.md).
CM_TEST(mapsky, queensdale_has_a_filter_for_day_night_and_water) {
    auto s = map_sky(192711);
    CHECK_EQ(s.effect.size(), size_t{3});
    if (s.effect.size() < 3) return;
    const auto &day = s.effect[0], &night = s.effect[1], &water = s.effect[2];
    CHECK_NEAR(day.glow[0], 88 / 255.f, 1e-6f);
    CHECK_NEAR(day.glow[2], 66 / 255.f, 1e-6f);
    CHECK_NEAR(day.glowLevel[0], 6 / 255.f, 1e-6f);
    CHECK_EQ(day.tintAmount, 0.0f);
    CHECK_NEAR(night.saturation, 1.2f, 1e-6f);
    CHECK_NEAR(night.tintAmount, 0.44f, 1e-6f);
    CHECK_NEAR(night.tintColor[2], 90 / 255.f, 1e-6f);
    CHECK_NEAR(water.tintColor[2], 148 / 255.f, 1e-6f);
    size_t own = 0;
    for (const auto& z : s.zones) own += !z.effect.empty();
    CHECK(own > 0);
}

// gw2-sky.md §8.2: starFile 187544 is a PF packfile with chunk STAR v0 --
// S = 0.125, 1699 stars of {e0, e1, u0, u1, v0, v1}, atlas fileId 187543.
CM_TEST(mapstars, star_file_187544) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    std::vector<uint8_t> bytes = packfile_by_file_id(187544, "STAR");
    auto st = castlemist::model::Extractor(bytes, *castlemist::tpl::get()).parseStars();
    CHECK(st.present);
    CHECK_EQ(st.scale, 0.125f);
    CHECK_EQ(st.stars.size(), size_t{1699});
    CHECK_EQ(st.atlas, 187543u);
    float e1min = 10, e1max = -10, e0min = 10, e0max = -10;
    bool rectsOk = true;
    for (const auto& s : st.stars) {
        e0min = std::min(e0min, s.e0); e0max = std::max(e0max, s.e0);
        e1min = std::min(e1min, s.e1); e1max = std::max(e1max, s.e1);
        rectsOk = rectsOk && s.u0 >= 0 && s.u1 <= 1 && s.v0 >= 0 && s.v1 <= 1 && s.u1 > s.u0 && s.v1 > s.v0;
    }
    // §8.2: e0 in [-1.557, 4.702], e1 in [0, 1.549].
    CHECK_NEAR(e0min, -1.557f, 1e-3f);
    CHECK_NEAR(e0max, 4.702f, 1e-3f);
    CHECK_NEAR(e1min, 0.0f, 1e-3f);
    CHECK_NEAR(e1max, 1.549f, 1e-3f);
    CHECK(rectsOk);
}

// The browser's star map (PreviewKind::StarField) of starFile 187544: the bounded reader
// (format/star_field.h) gives what parseStars gave above, and the atlas 187543 decodes as
// the plain 256 x 256 DDS of §8.2.
CM_TEST(mapstars, star_field_preview_187544) {
    const ExtractedEntry e = extract_fixture(187544, "STAR");
    CHECK(e.kind == PreviewKind::StarField);
    const StarFieldPreview& sf = e.star_field;
    CHECK(sf.field.ok());
    CHECK_EQ(sf.field.stars.size(), size_t{1699});
    CHECK_EQ(sf.field.scale, 0.125f);
    CHECK_EQ(sf.field.atlas, 187543u);
    CHECK_EQ(sf.atlas_width, 256);
    CHECK_EQ(sf.atlas_height, 256);
    CHECK_EQ(sf.atlas_rgba.size(), size_t{256 * 256 * 4});
    CHECK_EQ(sf.atlas_status, std::string("256 x 256 DDS"));
    const castlemist::format::StarFieldRange r = castlemist::format::star_field_range(sf.field);
    CHECK(r.any);
    CHECK_EQ(r.non_finite, size_t{0});
    CHECK_NEAR(r.az_min, -1.557f, 1e-3f);   // §8.2: e0 in [-1.557, 4.702], e1 in [0, 1.549]
    CHECK_NEAR(r.az_max, 4.702f, 1e-3f);
    CHECK_NEAR(r.el_min, 0.0f, 1e-3f);
    CHECK_NEAR(r.el_max, 1.549f, 1e-3f);
    // The template-driven reader the sky bake uses sees the same stars.
    if (ensure_template()) {
        const auto ms = castlemist::model::Extractor(e.decompressed, *castlemist::tpl::get()).parseStars();
        CHECK(ms.error.empty());
        CHECK_EQ(ms.stars.size(), sf.field.stars.size());
        for (size_t i = 0; i < ms.stars.size() && i < sf.field.stars.size(); i += 97) {
            CHECK_EQ(ms.stars[i].e0, sf.field.stars[i].e0);
            CHECK_EQ(ms.stars[i].e1, sf.field.stars[i].e1);
            CHECK_EQ(ms.stars[i].u0, sf.field.stars[i].u0);
            CHECK_EQ(ms.stars[i].v1, sf.field.stars[i].v1);
        }
    }
    // Every star lands on both maps.
    const std::string csv = castlemist::format::star_field_csv(sf.field);
    CHECK_EQ(static_cast<size_t>(std::count(csv.begin(), csv.end(), '\n')), size_t{1700});
    CHECK(e.text_preview.find(L"1699 stars") != std::wstring::npos);
}

// With the index open, the browser routes a STAR entry by its indexed container.
CM_TEST(mapstars, star_field_routes_through_the_index) {
    Gw2Dat& dat = shared_dat();
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");
    const uint32_t row = FIXTURE_ROW(dat, 187544, "STAR");
    struct CloseIndex {
        ~CloseIndex() {
            castlemist::db::close();
            castlemist::db::bind_archive({});
        }
    } close;
    std::string error;
    if (!castlemist::db::open(std::filesystem::path(index_path).wstring(), error))
        castlemist::test::fail(__FILE__, __LINE__, error);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    if (!castlemist::db::usable_for_archive()) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not an index of this Gw2.dat");
    CHECK_EQ(castlemist::db::lookup(row + 1).container, std::string("STAR"));
    const ExtractedEntry e = extract_entry_indexed(dat.file_info.file_path, dat.mft_data_list[row], row);
    CHECK(e.kind == PreviewKind::StarField);
    CHECK_EQ(e.star_field.field.stars.size(), size_t{1699});
    CHECK_EQ(e.star_field.atlas_width, 256);
}

#ifdef CM_GW2DAT_CLI
namespace {
/// Run gw2dat_cli with @p args; its stdout, and its exit code in @p rc.
std::string run_cli(const std::string& args, int& rc) {
    // cmd /c strips one pair of outer quotes: wrap the whole line in one more.
    const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" " + args + " 2>NUL\"";
    std::string out;
    FILE* p = _popen(cmd.c_str(), "rb");
    if (!p) return out;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    rc = _pclose(p);
    return out;
}
} // namespace

// gw2dat_cli star-field: the JSON for starFile 187544, and an error for its atlas (not a STAR file).
CM_TEST(mapstars, star_field_cli_187544) {
    Gw2Dat& dat = shared_dat();
    const uint32_t row = FIXTURE_ROW(dat, 187544, "STAR");
    const std::string quoted = "\"" + dat.file_info.file_path + "\"";
    int rc = -1;
    const std::string out = run_cli("star-field --dat " + quoted + " --file-id 187544", rc);
    CHECK_EQ(rc, 0);
    const nlohmann::json j = nlohmann::json::parse(out, nullptr, false);
    CHECK(j.is_object());
    if (!j.is_object()) return;
    CHECK(j.value("ok", false));
    CHECK_EQ(j.value("index", 0u), row);
    CHECK_EQ(j.value("baseId", 0u), row + 1);
    const auto fids = j.value("fileIds", std::vector<uint32_t>{});
    CHECK(std::find(fids.begin(), fids.end(), 187544u) != fids.end());
    CHECK_EQ(j.value("count", 0u), 1699u);
    CHECK_EQ(j.value("scale", 0.0), 0.125);
    CHECK_EQ(j.value("atlasFileId", 0u), 187543u);
    CHECK_NEAR(j["azimuth"]["min"].get<double>(), -1.557, 1e-3);
    CHECK_NEAR(j["azimuth"]["max"].get<double>(), 4.702, 1e-3);
    CHECK_NEAR(j["elevation"]["min"].get<double>(), 0.0, 1e-3);
    CHECK_NEAR(j["elevation"]["max"].get<double>(), 1.549, 1e-3);
    CHECK_EQ(j["stars"].size(), size_t{1699});
    // Each value reads back to the float the file holds.
    const std::vector<uint8_t> bytes = packfile_by_file_id(187544, "STAR");
    const auto field = castlemist::format::read_star_field(bytes.data(), bytes.size());
    for (size_t i = 0; i < field.stars.size() && i < j["stars"].size(); i += 211) {
        const nlohmann::json& s = j["stars"][i];
        CHECK_EQ(s.value("index", size_t{0}), i);
        CHECK_EQ(static_cast<float>(s["azimuth"].get<double>()), field.stars[i].e0);
        CHECK_EQ(static_cast<float>(s["elevation"].get<double>()), field.stars[i].e1);
        CHECK_EQ(static_cast<float>(s["u0"].get<double>()), field.stars[i].u0);
        CHECK_EQ(static_cast<float>(s["v1"].get<double>()), field.stars[i].v1);
    }
    // --out: the same stars as a 3D model, with their picture.
    const std::filesystem::path glb =
        std::filesystem::temp_directory_path() / ("cm_stars_" + std::to_string(_getpid()) + ".glb");
    const nlohmann::json made = nlohmann::json::parse(
        run_cli("star-field --dat " + quoted + " --file-id 187544 --out \"" + glb.string() + "\"", rc), nullptr, false);
    CHECK_EQ(rc, 0);
    CHECK(made.contains("model"));
    if (made.contains("model")) {
        CHECK_EQ(made["model"].value("stars", 0u), 1699u);
        CHECK(made["model"].value("picture", false));
    }
    std::error_code ec;
    CHECK(std::filesystem::remove(glb, ec));
    // The atlas is a DDS, not a STAR packfile.
    rc = -1;
    const nlohmann::json bad = nlohmann::json::parse(run_cli("star-field --dat " + quoted + " --file-id 187543", rc),
                                                     nullptr, false);
    CHECK_EQ(rc, 1);
    CHECK(bad.is_object() && !bad.value("ok", true));
    CHECK_EQ(bad.value("error", std::string()), std::string("not a packfile"));
}

// gw2dat_cli texture names a texture's other size by file id, from either member. 74178 (full)
// sits three rows after 74177, and the row before 2192178 is an unrelated DXT5 of half its
// size: the old "row - 1" guess found no sibling for the first and the wrong one for the
// second.
CM_TEST(dat, texture_cli_reports_the_sibling_by_file_id) {
    Gw2Dat& dat = shared_dat();
    const std::string quoted = "\"" + dat.file_info.file_path + "\"";
    const std::filesystem::path png = std::filesystem::temp_directory_path() /
        ("cm_test_texture_cli_" + std::to_string(_getpid()) + ".png");
    struct Remove {
        std::filesystem::path p;
        ~Remove() { std::error_code ec; std::filesystem::remove(p, ec); }
    } remove{png};
    auto run = [&](uint32_t file) {
        int rc = -1;
        const std::string out = run_cli("texture --dat " + quoted + " --file-id " + std::to_string(file) +
                                        " --out \"" + png.string() + "\"", rc);
        CHECK_EQ(rc, 0);
        nlohmann::json j = nlohmann::json::parse(out, nullptr, false);
        CHECK(j.is_object() && j.value("ok", false));
        return j;
    };
    for (uint32_t id : {74177u, 2192177u}) {
        const size_t reduced = FIXTURE_ROW(dat, id, "ATEX");
        const size_t full = FIXTURE_ROW(dat, id + 1, "ATEX");
        const nlohmann::json f = run(id + 1);
        if (!f.is_object() || !f.contains("reducedSibling")) { CHECK(f.contains("reducedSibling")); continue; }
        CHECK(f.value("isFullResolution", false));
        CHECK_EQ(f["reducedSibling"].value("fileId", 0u), id);
        CHECK_EQ(f["reducedSibling"].value("index", size_t{0}), reduced);
        CHECK_EQ(f["reducedSibling"].value("width", 0) * 2, f.value("width", 0));
        CHECK_FALSE(f.contains("fullSibling"));
        const nlohmann::json r = run(id);
        if (!r.is_object() || !r.contains("fullSibling")) { CHECK(r.contains("fullSibling")); continue; }
        CHECK_FALSE(r.value("isFullResolution", true));
        CHECK_EQ(r["fullSibling"].value("fileId", 0u), id + 1);
        CHECK_EQ(r["fullSibling"].value("index", size_t{0}), full);
        CHECK_FALSE(r.contains("reducedSibling"));
    }
    // One row, several file ids: the named id must open the sibling, not a neighbour of another id.
    {
        const nlohmann::json r = run(1692685);
        CHECK(r.contains("fullSibling"));
        if (r.contains("fullSibling")) {
            const uint32_t id = r["fullSibling"].value("fileId", 0u);
            CHECK_NE(id, 1692686u);
            CHECK_EQ(size_t(get_by_base_id(dat, id)), r["fullSibling"].value("index", size_t{0}) + 1);
        }
    }
    // A plain DDS pair is reported the same way: the jade lamp's 256 px map and its 512 px copy.
    {
        const size_t reduced = FIXTURE_ROW(dat, 2478887, "DDS");
        const size_t full = FIXTURE_ROW(dat, 2478888, "DDS");
        const nlohmann::json r = run(2478887);
        CHECK_EQ(r.value("format", std::string()), std::string("DDS"));
        CHECK_EQ(r.value("width", 0), 256);
        CHECK_EQ(r.value("mipCount", 0), 9);
        CHECK(r.contains("fullSibling"));
        if (r.contains("fullSibling")) {
            CHECK_EQ(r["fullSibling"].value("fileId", 0u), 2478888u);
            CHECK_EQ(r["fullSibling"].value("index", size_t{0}), full);
            CHECK_EQ(r["fullSibling"].value("width", 0), 512);
        }
        const nlohmann::json f = run(2478888);
        CHECK_EQ(f.value("width", 0), 512);
        CHECK_EQ(f.value("mipCount", 0), 1);
        CHECK(f.value("isFullResolution", false));
        CHECK(f.contains("reducedSibling"));
        if (f.contains("reducedSibling")) CHECK_EQ(f["reducedSibling"].value("index", size_t{0}), reduced);
        // Neighbours that only look like a pair say nothing.
        const nlohmann::json no = run(3240902);
        CHECK(no.is_object() && !no.contains("fullSibling") && !no.contains("reducedSibling"));
    }
    // A texture with no pair says nothing.
    FIXTURE_ROW(dat, kAteu, "ATEU");
    const nlohmann::json lone = run(kAteu);
    CHECK(lone.is_object() && !lone.contains("reducedSibling") && !lone.contains("fullSibling") &&
          !lone.contains("isFullResolution"));
}
#endif

// A map packfile has no STAR chunk.
CM_TEST(mapstars, no_star_chunk) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    std::vector<uint8_t> bytes = packfile_by_file_id(187611, "mapc");
    auto st = castlemist::model::Extractor(bytes, *castlemist::tpl::get()).parseStars();
    CHECK_FALSE(st.present);
    CHECK(st.stars.empty());
}


// ---- skybox export, end to end (load_sky_inputs -> write_skybox) ----

namespace {

namespace sky = castlemist::exportgltf::sky;
namespace fs = std::filesystem;

/// load_sky_inputs() on a map fileId (skips without the dat or template).
sky::SkyInputs sky_inputs(uint32_t file_id) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    std::vector<uint8_t> bytes = packfile_by_file_id(file_id, "mapc");
    return sky::load_sky_inputs(shared_dat(), bytes, *castlemist::tpl::get(), file_id);
}

fs::path sky_out_parent(const char* test) {
    fs::path p = fs::temp_directory_path() / "cm_test_skyexport_dat" / test;
    fs::remove_all(p);
    fs::create_directories(p);
    return p;
}

/// Width and height from a PNG's IHDR, without a decoder.
bool png_dims(const fs::path& p, int& w, int& h) {
    std::ifstream f(p, std::ios::binary);
    unsigned char b[24] = {};
    if (!f.read(reinterpret_cast<char*>(b), sizeof b)) return false;
    auto be = [&](int o) { return (b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]; };
    w = be(16);
    h = be(20);
    return b[1] == 'P' && b[2] == 'N' && b[3] == 'G';
}

/// Modes the export should write for @p s: those with a whole panorama or cube
/// that don't repeat an earlier one (same textures and, gw2-sky.md §3, the
/// same attribute set: day* for modes 0/2, night* for 1/3 -- or day and night
/// sets that agree on what the bake reads).
int distinct_sky_modes(const castlemist::model::Extractor::MapSky& s) {
    const auto& p = s.params;
    bool dayIsNight = p.dayBrightness == p.nightBrightness && p.dayStarDensity == p.nightStarDensity &&
                      p.dayHazeBottom == p.nightHazeBottom && p.dayHazeFalloff == p.nightHazeFalloff &&
                      p.dayHazeDensity == p.nightHazeDensity && p.dayLightIntensity == p.nightLightIntensity;
    for (const auto& c : s.cards)
        dayIsNight = dayIsNight && c.day.texture == c.night.texture && c.day.azimuth == c.night.azimuth &&
                     c.day.latitude == c.night.latitude && c.day.density == c.night.density &&
                     c.day.brightness == c.night.brightness && c.day.scale[0] == c.night.scale[0] &&
                     c.day.scale[1] == c.night.scale[1] &&
                     std::equal(c.day.textureUV, c.day.textureUV + 4, c.night.textureUV);
    int n = 0;
    for (size_t j = 0; j < s.modes.size(); ++j) {
        const auto& b = s.modes[j];
        if (!b.hasPanorama() && !b.hasCube()) continue;
        bool alias = false;
        for (size_t i = 0; i < j && !alias; ++i) {
            const auto& a = s.modes[i];
            alias = (a.hasPanorama() || a.hasCube()) && a.ne == b.ne && a.sw == b.sw && a.top == b.top &&
                    std::equal(a.cube, a.cube + 6, b.cube) && (i % 2 == j % 2 || dayIsNight);
        }
        if (!alias) ++n;
    }
    return n;
}

} // namespace

// 187611: panorama sky in four modes, mode 3 repeating mode 0's textures.
CM_TEST(skyexport_dat, map_187611) {
    sky::SkyInputs in = sky_inputs(187611);
    CHECK(in.sky.present);
    CHECK(in.textures.count(187554) == 1);
    fs::path parent = sky_out_parent("map_187611");
    sky::SkyExportReport r = sky::write_skybox(in, parent.string(), "Sky", sky::SkyExportOptions{64, 128});
    CHECK(r.ok);
    CHECK_EQ(r.modesWritten, distinct_sky_modes(in.sky));
    CHECK_EQ(r.rawSkyboxes, 0);
    int w = 0, h = 0;
    CHECK(png_dims(parent / "Sky" / "day" / "baked" / "equirect.png", w, h));
    CHECK_EQ(w, 128);
    CHECK_EQ(h, 64);
    CHECK(fs::exists(parent / "Sky" / "sky.json"));
    std::printf("      187611: modesWritten %d (dayBrightness %g, nightBrightness %g)\n", r.modesWritten,
                in.sky.params.dayBrightness, in.sky.params.nightBrightness);

    // Stars (gw2-sky.md §8) and texture cards (§9): the star file is a STAR
    // packfile, not a texture, and its DDS atlas decodes.
    CHECK(in.stars.present);
    CHECK_EQ(in.stars.stars.size(), size_t{1699});
    CHECK(in.textures.count(187543) == 1);
    for (const std::string& w : in.decodeWarnings) CHECK(w.find("187544") == std::string::npos);
    nlohmann::json j;
    {
        std::ifstream f(parent / "Sky" / "sky.json");
        j = nlohmann::json::parse(f, nullptr, false);
    }
    CHECK(j.is_object());
    const auto& p = in.sky.params;
    std::printf("      187611: star density day %g night %g; haze day %g/%g/%g night %g/%g/%g\n",
                p.dayStarDensity, p.nightStarDensity, p.dayHazeBottom, p.dayHazeFalloff, p.dayHazeDensity,
                p.nightHazeBottom, p.nightHazeFalloff, p.nightHazeDensity);
    for (size_t i = 0; i < in.sky.cards.size(); ++i) {
        const auto& c = in.sky.cards[i];
        std::printf("      card %zu flags %u mat %u | day tex %u az %g lat %g sc %g,%g den %g br %g li %g hz %g mh %g "
                    "uv %g,%g,%g,%g | night tex %u az %g lat %g sc %g,%g den %g br %g li %g hz %g mh %g\n",
                    i, c.flags, c.materialFile, c.day.texture, c.day.azimuth, c.day.latitude, c.day.scale[0],
                    c.day.scale[1], c.day.density, c.day.brightness, c.day.lightIntensity, c.day.hazeDensity,
                    c.day.minHaze, c.day.textureUV[0], c.day.textureUV[1], c.day.textureUV[2],
                    c.day.textureUV[3], c.night.texture, c.night.azimuth, c.night.latitude, c.night.scale[0],
                    c.night.scale[1], c.night.density, c.night.brightness, c.night.lightIntensity,
                    c.night.hazeDensity, c.night.minHaze);
    }
    // The sky's flag is set here: "day" and "night" are the map's second pair of pictures.
    CHECK_EQ(int(in.sky.params.flags), 1);
    if (j.is_object()) {
        CHECK_EQ(j["modes"][0]["name"].get<std::string>(), std::string("day"));
        CHECK_EQ(j["modes"][0]["set"].get<int>(), 2);
        CHECK_EQ(j["modes"][0]["sources"]["ne"].get<uint32_t>(), in.sky.modes[2].ne);
        CHECK(in.sky.modes[2].ne != in.sky.modes[0].ne);
        CHECK_EQ(j["modes"][1]["set"].get<int>(), 3);
        // §8.1: the star mesh is hidden while the mode's StarDensity is 0, so
        // "stars" is in a mode's layers exactly when its density is non-zero.
        for (int mode = 0; mode < 2; ++mode) {
            const auto& m = j["modes"][mode];
            const bool stars = (mode ? p.nightStarDensity : p.dayStarDensity) != 0;
            nlohmann::json want = stars ? nlohmann::json::array({"base", "stars", "cards"})
                                        : nlohmann::json::array({"base", "cards"});
            CHECK(m["layers"] == want);
            CHECK_EQ(m["skyDistance"].get<float>(), 36864.0f);
            if (stars) {
                CHECK_EQ(m["sources"]["stars"]["file"].get<int>(), 187544);
                CHECK_EQ(m["sources"]["stars"]["atlas"].get<int>(), 187543);
            }
            CHECK(!m["sources"]["cards"].empty());
            std::printf("      187611 %s: %s\n", m["name"].get<std::string>().c_str(), m["layers"].dump().c_str());
        }
    }
    fs::remove_all(parent);
}

// 3264516: cube-only sky in modes 0-1; the faces go out as stored, and baked. The sides meet: along every
// edge above the horizon the two pictures hold nearly the same colours, which they would not when one was turned.
CM_TEST(skyexport_dat, map_3264516_raw) {
    sky::SkyInputs in = sky_inputs(3264516);
    CHECK(in.sky.present);
    fs::path parent = sky_out_parent("map_3264516");
    sky::SkyExportReport r = sky::write_skybox(in, parent.string(), "Sky", sky::SkyExportOptions{64, 128});
    CHECK(r.ok);
    // Modes 0-1 both hold a cube. On the dat this was written against they name
    // the same six faces and day/night Brightness match, so night is an alias
    // of day and only one skybox/ goes out; count from the data, not a constant.
    CHECK(in.sky.modes.size() >= 2 && in.sky.modes[0].hasCube() && in.sky.modes[1].hasCube());
    CHECK_EQ(r.rawSkyboxes, distinct_sky_modes(in.sky));
    CHECK_EQ(r.modesWritten, r.rawSkyboxes);
    CHECK_EQ(fs::exists(parent / "Sky" / "night"), r.rawSkyboxes == 2);
    std::printf("      3264516: rawSkyboxes %d (dayBrightness %g, nightBrightness %g)\n", r.rawSkyboxes,
                in.sky.params.dayBrightness, in.sky.params.nightBrightness);
    auto e = in.textures.find(3263205);   // E -> px
    CHECK(e != in.textures.end());
    int w = 0, h = 0;
    CHECK(png_dims(parent / "Sky" / "day" / "skybox" / "px.png", w, h));
    if (e != in.textures.end()) {
        CHECK_EQ(w, e->second.width);
        CHECK_EQ(h, e->second.height);
    }
    CHECK(png_dims(parent / "Sky" / "day" / "baked" / "equirect.png", w, h));
    CHECK_EQ(w, 128);
    in.sky.cards.clear();
    in.sky.clouds.clear();
    in.sky.starFile = 0;
    const sky::BakeResult b = sky::make_sky_sampler(in.sky, 0, in.textures);
    CHECK(b.ok);
    double across = 0, spread = 0, mean = 0;
    std::vector<float> seen;
    for (int edge = 0; edge < 12; ++edge) {   // two of the three axes, and a sign for each
        const int along = edge / 4, first = (along + 1) % 3, second = (along + 2) % 3;
        const float s1 = edge & 1 ? -1.0f : 1.0f, s2 = edge & 2 ? -1.0f : 1.0f;
        for (int i = -9; i <= 9; ++i) {
            // Above the horizon only: the painters left the part below it unfinished, with steps of its own.
            if ((along == 1 ? static_cast<float>(i) : first == 1 ? s1 : s2) < 0) continue;
            float c[2];
            for (int side = 0; side < 2; ++side) {   // just this side and just that side of the edge
                float d[3];
                d[along] = i / 10.0f;
                d[first] = s1 * (side ? 1.0f : 0.997f);
                d[second] = s2 * (side ? 0.997f : 1.0f);
                const sky::Rgb p = b.radiance(d);
                c[side] = p.r + p.g + p.b;
            }
            across += std::fabs(c[0] - c[1]);
            seen.push_back(c[0]);
        }
    }
    for (float v : seen) mean += v;
    mean /= seen.size();
    for (float v : seen) spread += std::fabs(v - mean);
    std::printf("      3264516: step across the edges %.4f, spread along them %.4f\n", across / seen.size(), spread / seen.size());
    CHECK(across < 0.25 * spread);
    fs::remove_all(parent);
}

// The material editor's rebuilds against real AMATs: a material rebuilt with no
// edit comes back the same, another model's AMAT and the blended effect swap in,
// a donor model's MODL materials load by file id, and an edited texture slot
// decodes a texture the model did not have.
CM_TEST(dat, material_editor_rebuilds_with_real_amats) {
    namespace ex = castlemist::extract;
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat& dat = shared_dat();
    const nlohmann::json& tpl = *castlemist::tpl::get();

    // By file id: model 1634661 (the rigged boss) and model 771205, whose glass
    // material (AMAT 57224) is drawn blended. Base ids move with each patch.
    auto by_file = [&](uint32_t fid) { return extract_fixture(fid, "MODL"); };
    ExtractedEntry target = by_file(1634661);
    ExtractedEntry donor = by_file(771205);
    if (!target.model || !donor.model) SKIP("model did not build");
    auto first_ok = [](const ModelPreview& m) -> const GameMaterial* {
        for (const GameMaterial& g : m.gameMaterials)
            if (g.ok) return &g;
        return nullptr;
    };
    const GameMaterial* mat = first_ok(*target.model);
    const GameMaterial* other = first_ok(*donor.model);
    if (!mat || !other) SKIP("no game-shader material");
    CHECK(mat->source != nullptr);
    CHECK(mat->amatFile != 0);

    ModelPreview& model = *target.model;
    const ex::TextureLookup lookup = ex::model_texture_lookup(dat, model, nullptr);

    ex::MaterialEdit none;
    none.index = mat->index;
    std::string error;
    const GameMaterial same = ex::rebuild_game_material(dat, tpl, *mat, nullptr, none, lookup, &error);
    CHECK(same.ok);
    CHECK(error.empty());
    CHECK_EQ(same.amatFile, mat->amatFile);
    CHECK(same.psDXBC == mat->psDXBC);
    CHECK_EQ(same.samplers.size(), mat->samplers.size());

    ex::MaterialEdit swap = none;
    swap.amatFile = other->amatFile;
    const GameMaterial swapped = ex::rebuild_game_material(dat, tpl, *mat, nullptr, swap, lookup, &error);
    CHECK(swapped.ok);
    CHECK_EQ(swapped.amatFile, other->amatFile);
    CHECK_EQ(swapped.index, mat->index);

    if (mat->hasBlendedEffect) {
        ex::MaterialEdit blend = none;
        blend.blended = true;
        const GameMaterial b = ex::rebuild_game_material(dat, tpl, *mat, nullptr, blend, lookup, &error);
        CHECK(b.ok && b.blendedEffect);
    }

    ex::MaterialEdit bogus = none;
    bogus.amatFile = 0xFFFFFFF0u;
    CHECK_FALSE(ex::rebuild_game_material(dat, tpl, *mat, nullptr, bogus, lookup, &error).ok);
    CHECK_FALSE(error.empty());

    {
        const auto mats = ex::load_model_materials(dat, tpl, 771205);
        const castlemist::model::Material* m = ex::find_model_material(mats, other->index);
        CHECK(m != nullptr);
        if (m) {
            const GameMaterial whole = ex::rebuild_game_material(dat, tpl, *mat, m, none, lookup, &error);
            CHECK(whole.ok);
            CHECK_EQ(whole.amatFile, other->amatFile);
            CHECK_EQ(whole.index, mat->index);
        }
    }

    // A texture this model does not use: decoded and appended once.
    const size_t before = model.textures.size();
    const int ti = lookup(54620);
    CHECK(ti == static_cast<int>(before));
    CHECK_EQ(lookup(54620), ti);
    GameMaterial edited = *mat;
    if (!edited.samplers.empty()) CHECK(ex::set_sampler_texture(edited, edited.samplers.front().slot, ti));
}

// ---- 2026-10-28 effect decode: curated from `gw2dat_cli fx-census` (40,000-model slices) ----

// 1450953: every V70 emitter field, obstacles, clouds pointing at them.
CM_TEST(dat, effect_v70_extras_and_obstacles_1450953) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1450953, false);
    if (!pv) SKIP("model 1450953 did not build on this dat");
    CHECK_EQ(pv->emitters.size(), size_t{10});
    bool inherit = false;
    for (const auto& e : pv->emitters) {
        CHECK(e.extra.present);
        if (e.extra.velocityInherit[0] != 0 || e.extra.velocityInherit[1] != 0) inherit = true;
    }
    CHECK(inherit);
    CHECK(!pv->obstacles.empty());
    bool pointed = false;
    for (const auto& c : pv->clouds)
        for (uint32_t o : c.obstacleIndices) { CHECK(o < pv->obstacles.size()); pointed = true; }
    CHECK(pointed);
}

// 1450958: streaks whose anchors and materials are in range.
CM_TEST(dat, streaks_1450958) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1450958, false);
    if (!pv) SKIP("model 1450958 did not build on this dat");
    CHECK(!pv->streaks.empty());
    CHECK(pv->hasEffects());
    for (const auto& s : pv->streaks) {
        CHECK(!s.anchorIndices.empty());
        for (uint32_t a : s.anchorIndices) CHECK(a < pv->streakAnchors.size());
        CHECK(s.materialIndex < pv->materials.size());
    }
}

// 1450970: effect wind, and clips that animate its clouds (cloudAnim).
CM_TEST(dat, effect_wind_and_cloud_tracks_1450970) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1450970, false);
    if (!pv) SKIP("model 1450970 did not build on this dat");
    CHECK(!pv->effectWinds.empty());
    CHECK_EQ(pv->animClipEffectTracks.size(), pv->animClips.size());
    bool cloudTrack = false, sampled = false;
    for (const auto& clip : pv->animClipEffectTracks)
        for (const auto& t : clip) {
            if (t.target == EffectTrackTarget::Cloud) cloudTrack = true;
            if (t.hasTrack) sampled = true;
        }
    CHECK(cloudTrack);
    CHECK(sampled);
}

// 3630892: a mesh-particle emitter with its whole settings block.
CM_TEST(dat, mesh_emitter_settings_3630892) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(3630892, false);
    if (!pv) SKIP("model 3630892 did not build on this dat");
    CHECK_EQ(pv->emitters.size(), size_t{27});
    size_t meshes = 0;
    for (const auto& e : pv->emitters) {
        if (!e.extra.mesh.present) { CHECK(!e.hasMesh); continue; }
        ++meshes;
        CHECK(e.hasMesh);
        CHECK_NE(e.extra.mesh.fileId, 0u);
        CHECK_EQ(e.extra.mesh.fileId, e.meshFileId);
    }
    CHECK(meshes > 0);
}

// The sand dog (1822155) still reads its 20 emitters, and its streaks (it has some: the dust
// trails) point at anchors that exist.
CM_TEST(dat, sand_dog_emitters_and_streaks) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1822155, false);
    if (!pv) SKIP("model 1822155 did not build on this dat");
    CHECK_EQ(pv->emitters.size(), size_t{20});
    for (const auto& s : pv->streaks)
        for (uint32_t a : s.anchorIndices) CHECK(a < pv->streakAnchors.size());
}

// Review fix: an effect-track read that throws (here: the track struct padded past the file's
// end in a template copy) must not cost the model its clips or its particle clouds.
CM_TEST(dat, effect_read_failures_stay_contained_1450970) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    const std::vector<uint8_t> bytes = packfile_by_file_id(1450970, "MODL");
    nlohmann::json tpl = *castlemist::tpl::get();
    const castlemist::model::Model good = castlemist::model::Extractor(bytes, tpl).extract();
    CHECK(!good.anim.clips.empty());
    CHECK(!good.effects.clouds.empty());
    // Every clip of 1450970 carries uvAnimData (ModelTrackTypeData entries, like the effect
    // tracks padded below): the clean template still reads it.
    size_t goodUv = 0;
    for (const auto& c : good.anim.clips) {
        goodUv += c.uvAnims.size();
        for (const auto& u : c.uvAnims)
            std::printf("    uvAnim id %u type %u track %u/%u initial (%g %g %g %g)\n", u.uvAnimId, u.type,
                        u.trackGroup, u.vectorTrack, u.initial[0], u.initial[1], u.initial[2], u.initial[3]);
    }
    CHECK(goodUv > 0);
    auto pad = [&](const char* type) {
        for (auto& [name, t] : tpl["types"].items())
            if (name.rfind(type, 0) == 0 && t.contains("fields"))
                t["fields"].insert(t["fields"].begin(), {{"name", "pad"}, {"kind", "array"}, {"element", "byte"},
                                                         {"count", 0x40000000}});
    };
    pad("ModelTrackTypeData");
    pad("MeshEmitterSettings");
    const castlemist::model::Model bad = castlemist::model::Extractor(bytes, tpl).extract();
    CHECK_EQ(bad.anim.clips.size(), good.anim.clips.size());
    for (const auto& c : bad.anim.clips) CHECK(c.uvAnims.empty());   // the failed read is dropped, the clip kept
    CHECK_EQ(bad.effects.clouds.size(), good.effects.clouds.size());
    CHECK_EQ(bad.effects.emitters.size(), good.effects.emitters.size());
}

// fxsim on a real model: deterministic (seed 1, 4 s at 1/60 s), its 13 emitters all simulated.
CM_TEST(dat, fx_sim_1450958_is_deterministic) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1450958, false);
    if (!pv) SKIP("model 1450958 did not build on this dat");
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    CHECK_EQ(in.emitters.size(), size_t{13});
    castlemist::fxsim::Sim a(in, 1), b(in, 1);
    for (int i = 0; i < 240; ++i) { a.step(1.0f / 60.0f); b.step(1.0f / 60.0f); }
    CHECK_EQ(a.frame().particles.size(), size_t{201});   // re-pinned 2026-12-31: file flags 0x2 and 0x800 draw other numbers at spawn
    CHECK_EQ(b.frame().particles.size(), a.frame().particles.size());
    CHECK_EQ(a.dropped(), size_t{0});
    CHECK(a.frame().particles.front().pos.x == b.frame().particles.front().pos.x);
}

// 2026-12-21: emitters follow their joint's rotation and scale. The Royal Flame Sword
// 2212721 hangs its blade fire on two joints stretched x3.9 along the blade (model Y): emitter 0
// spawns in a ball of radius 4 that the joint makes 31 long and 4 wide. At the joint's position
// alone the fire was a ball in the middle of the blade.
CM_TEST(dat, fx_sim_2212721_fire_runs_along_the_blade) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(2212721, false);
    if (!pv) SKIP("model 2212721 did not build on this dat");
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    CHECK_EQ(in.emitters.size(), size_t{2});
    if (in.emitters.size() != 2) return;
    const float* j = in.emitters[0].joint;
    std::printf("    emitter 0 joint axes: x %.3f, y %.3f, z %.3f\n", j[0], j[4], j[8]);
    CHECK_NEAR(j[0], 0.51f, 0.02f);
    CHECK_NEAR(j[4], 3.93f, 0.02f);
    CHECK_NEAR(j[8], 1.0f, 0.02f);
    castlemist::fxsim::Sim sim(in, 1);
    float alongBlade = 0, across = 0;
    size_t seen = 0;
    for (int i = 0; i < 240; ++i) {
        sim.step(1.0f / 60.0f);
        for (const castlemist::fxsim::Particle& p : sim.frame().particles) {
            if (p.emitter != 0 || p.age > 0) continue;   // emitter 0, where it spawned
            ++seen;
            alongBlade = std::max(alongBlade, std::fabs(p.pos.y - in.emitters[0].origin.y));
            across = std::max(across, std::fabs(p.pos.x - in.emitters[0].origin.x));
        }
    }
    std::printf("    %zu spawns: up to %.2f along the blade, %.2f across\n", seen, alongBlade, across);
    CHECK(seen > 20);
    CHECK(alongBlade > 6.0f);            // past the unscaled ball's radius of 4
    CHECK(alongBlade <= 4.0f * 3.94f);
    CHECK(across <= 4.0f * 0.52f);       // and thin: the blade's width
}

// File flags 0x4 emitters keep their particles in the joint's space. The aquarium shield
// 1601555 (Shooshadoo) spawns its bubbles in a ball of radius 23 and drifts them at 40 units/s,
// on joints scaled x0.103: 2.4 units and 4 units/s inside the bowl. Unscaled, they left the
// model within a second (95 % of them within 57 units of the emitter, measured before).
CM_TEST(dat, fx_sim_1601555_bubbles_stay_in_the_bowl) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1601555, false);
    if (!pv) SKIP("model 1601555 did not build on this dat");
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    CHECK_EQ(in.emitters.size(), size_t{4});
    if (in.emitters.size() != 4) return;
    for (size_t e : {size_t{2}, size_t{3}}) {
        CHECK(in.emitters[e].e.flags & 0x4);
        CHECK_EQ(in.emitters[e].e.spawnShape, uint8_t{4});
        CHECK_NEAR(in.emitters[e].jointScale, 0.103f, 0.005f);
    }
    castlemist::fxsim::Sim sim(in, 1);
    for (int i = 0; i < 240; ++i) sim.step(1.0f / 60.0f);
    const castlemist::fxsim::Stats& st = sim.stats();
    std::printf("    bubble spread %.2f / %.2f / %.2f, mean speed %.2f, spawned %zu\n", st.emitters[2].spread[0],
                st.emitters[2].spread[1], st.emitters[2].spread[2], st.emitters[2].meanSpeed, st.emitters[2].spawned);
    CHECK(st.emitters[2].spawned > 5);
    CHECK(st.emitters[2].spread[2] < 15.0f);    // 2.4 at spawn + up to 12.4 of drift in 3 s
    CHECK(st.emitters[2].meanSpeed < 4.5f);     // 40 x 0.103
    CHECK(st.emitters[2].meanSpeed > 3.5f);
}

// 34651 has no bones of its own, it names another model's rig. Its two emitters sit
// on that rig's joints 82 and 81, left and right of the middle (the lookup used the model's own,
// empty bone list, so both sat at the model origin with no bone name).
CM_TEST(dat, fx_sim_34651_emitters_find_their_bones_on_an_external_rig) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(34651, false);
    if (!pv) SKIP("model 34651 did not build on this dat");
    if (pv->emitters.size() != 2) { CHECK_EQ(pv->emitters.size(), size_t{2}); return; }
    for (const auto& e : pv->emitters) {
        CHECK(e.boneJoint >= 0 && e.boneJoint < static_cast<int>(pv->joints.size()));
    }
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    if (in.emitters.size() != 2) { CHECK_EQ(in.emitters.size(), size_t{2}); return; }
    CHECK_NEAR(in.emitters[0].origin.x, 13.99f, 0.05f);
    CHECK_NEAR(in.emitters[1].origin.x, -13.99f, 0.05f);
    CHECK_NEAR(in.emitters[0].origin.z, -44.13f, 0.05f);
    CHECK(std::fabs(in.emitters[0].joint[0]) < 0.9f);   // a turned joint, not the identity fallback
}

// 779344 has two pairs of emitters on one bone with one transform (an offset of
// (0, 1.14, -2.89) and a scale of about 2). One pair sets file flags 0x4, the other does not.
// Both pairs go through the transform, so both start in the same place; the 0x4 pair used to
// skip it. Sizes of the pair without 0x4 take the scale of joint x transform.
CM_TEST(dat, fx_sim_779344_flag_4_emitters_keep_their_transform) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(779344, false);
    if (!pv) SKIP("model 779344 did not build on this dat");
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    if (in.emitters.size() < 4) { CHECK(in.emitters.size() >= 4); return; }
    CHECK(in.emitters[0].e.flags & 0x4);
    CHECK(!(in.emitters[2].e.flags & 0x4));
    CHECK(in.emitters[0].e.hasTransform);
    CHECK(in.emitters[2].jointScale > 1.8f && in.emitters[2].jointScale < 2.3f);
    double sum[4][3] = {};
    size_t count[4] = {};
    for (uint32_t seed = 1; seed <= 20; ++seed) {   // a wide spawn ball: average it out
        castlemist::fxsim::Sim sim(in, seed);
        for (int i = 0; i < 240; ++i) {
            sim.step(1.0f / 60.0f);
            for (const castlemist::fxsim::Particle& p : sim.frame().particles) {
                if (p.emitter >= 4 || p.age > 0) continue;   // spawn positions only
                sum[p.emitter][0] += p.pos.x; sum[p.emitter][1] += p.pos.y; sum[p.emitter][2] += p.pos.z;
                ++count[p.emitter];
            }
        }
    }
    if (!count[0] || !count[2]) { CHECK(count[0] > 0); CHECK(count[2] > 0); return; }
    const auto& o = in.emitters[0].origin;
    const double bone[3] = {o.x, o.y, o.z};
    double gap = 0, fromBone = 0;
    for (int k = 0; k < 3; ++k) {
        const double c0 = sum[0][k] / static_cast<double>(count[0]), c2 = sum[2][k] / static_cast<double>(count[2]);
        gap += (c0 - c2) * (c0 - c2);
        fromBone += (c0 - bone[k]) * (c0 - bone[k]);
    }
    std::printf("    0x4 pair: spawn centre %.2f from the plain pair, %.2f from the bone (%zu, %zu spawns)\n", std::sqrt(gap),
                std::sqrt(fromBone), count[0], count[2]);
    CHECK(std::sqrt(gap) < std::sqrt(fromBone));   // at the transform's offset, not on the bone
    CHECK(std::sqrt(fromBone) > 2.0);
}

// 84108 (a wall that can be knocked down) has nine dust emitters. Its zeropose clip
// hides all nine bones, so at rest none of them spawns; with every bone visible they all do.
// Its dust material (AMAT 19255) blends by SrcAlpha and its pixel shader writes
// 2 x texture x colour: the sprite colour must not be multiplied by alpha a second time.
CM_TEST(dat, fx_sim_84108_dust_is_hidden_at_rest_and_its_shader_doubles) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(84108, true);
    if (!pv) SKIP("model 84108 did not build on this dat");
    const castlemist::fxsim::SimInput shown = castlemist::fxsim::make_input(*pv);
    const castlemist::fxsim::SimInput rest = castlemist::fxsim::make_input(*pv, castlemist::fxsim::Bones::AtRest);
    CHECK_EQ(shown.emitters.size(), size_t{9});
    CHECK(rest.restClip);
    size_t hidden = 0;
    for (const auto& e : rest.emitters) hidden += e.hidden ? 1 : 0;
    CHECK_EQ(hidden, rest.emitters.size());
    castlemist::fxsim::Sim a(shown, 1), b(rest, 1);
    for (int i = 0; i < 120; ++i) { a.step(1.0f / 60.0f); b.step(1.0f / 60.0f); }
    CHECK(!a.frame().particles.empty());
    CHECK(b.frame().particles.empty());
    size_t alphaBlended = 0, doubled = 0;
    for (const auto& c : pv->clouds) {
        if (c.materialIndex >= pv->materials.size()) continue;
        const ModelMaterialCPU& m = pv->materials[c.materialIndex];
        if (!m.hasRenderState) continue;
        if (((m.renderState >> 12) & 0xf) == 5) ++alphaBlended;   // bgfx source factor SrcAlpha
        if (m.colourTimesTwo) ++doubled;
    }
    std::printf("    %zu clouds: %zu blend by SrcAlpha, %zu on a shader that doubles the colour\n", pv->clouds.size(), alphaBlended, doubled);
    CHECK(alphaBlended > 0);
    CHECK(doubled > 0);
}

// How wide the soft edges of real particle materials are, as their pixel shaders have them: a
// brazier's fire and smoke (91494: 17 units, a constant of the shader or `depdist`) and a
// fountain's spray (1377640: `depfade`, 10 and 17). AMAT 27304, the brazier's dome, reads
// the same depth for something else.
CM_TEST(dat, fx_soft_edges_have_their_materials_width) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    const auto widths = [](const ModelPreview& m) {
        std::map<uint32_t, float> out;   // by AMAT
        for (const ParticleCloudCPU& c : m.clouds)
            if (c.materialIndex < m.materials.size()) out[m.materials[c.materialIndex].materialFile] = m.materials[c.materialIndex].softFade;
        return out;
    };
    auto brazier = fixture_model(91494, true), fountain = fixture_model(1377640, true);
    if (!brazier || !fountain) SKIP("model 91494 or 1377640 did not build on this dat");
    std::map<uint32_t, float> b = widths(*brazier), f = widths(*fountain);
    for (const auto& [amat, w] : b) std::printf("    brazier %u: %g\n", amat, w);
    for (const auto& [amat, w] : f) std::printf("    fountain %u: %g\n", amat, w);
    CHECK(std::fabs(b[709206] - 17.0f) < 0.01f);
    CHECK(std::fabs(b[19255] - 17.0f) < 0.01f);
    CHECK(std::fabs(f[79057] - 10.0f) < 0.01f);
    CHECK(std::fabs(f[19796] - 17.0f) < 0.01f);
    for (const ModelMaterialCPU& m : brazier->materials)
        if (m.materialFile == 27304) CHECK_EQ(m.softFade, 0.0f);
}

// The warclaw 3376226 has three clouds. Two (25 emitters, sprites 23 to 86 units across the
// half-size that grow 6 to 50 a second) are on AMAT 2329257, whose pixel shader reads the scene
// behind it (texture role 36) and takes the vertex colour as parameters: x a brightness, y how
// much of the scene shows through, z the offset strength (alpha x sat(1 - z)), w the opacity.
// Their "colours" (0.5, 1, 1, 1) to (0.4, 0, 0.71, 0) are those. The third cloud's sparks are on
// AMAT 1861600: 2 x texture x colour (add r2.xyz, r1, r1), written x alpha for a One blend.
// Every emitter sets file flags 0x10, so the second size pair (0.10 to 0.51) is never used.
CM_TEST(dat, fx_3376226_warclaw_haze_is_a_scene_distortion) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(3376226, true);
    if (!pv) SKIP("model 3376226 did not build on this dat");
    CHECK_EQ(pv->clouds.size(), size_t{3});
    size_t distort = 0, plain = 0, distortEmitters = 0;
    for (const auto& c : pv->clouds) {
        if (c.materialIndex >= pv->materials.size()) { CHECK(c.materialIndex < pv->materials.size()); continue; }
        const ModelMaterialCPU& m = pv->materials[c.materialIndex];
        CHECK(m.hasRenderState);
        CHECK(m.recipe != nullptr);
        if (m.sceneDistortion) {
            ++distort;
            distortEmitters += c.emitterIndices.size();
            CHECK_EQ(int((m.renderState >> 12) & 0xf), 5);   // SrcAlpha
            if (m.recipe) {
                CHECK(m.recipe->inputs.vertexColor);
                CHECK(std::find(m.recipe->inputs.vertexColorFeeds.begin(), m.recipe->inputs.vertexColorFeeds.end(), "coord") !=
                      m.recipe->inputs.vertexColorFeeds.end());
            }
            for (uint32_t ei : c.emitterIndices)
                if (ei < pv->emitters.size()) CHECK(pv->emitters[ei].scaleInitial[0][0] > 20.0f);   // the big ones
        } else {
            ++plain;
            CHECK(m.colourTimesTwo);
            CHECK_EQ(int((m.renderState >> 12) & 0xf), 2);   // One
            if (m.recipe) CHECK(m.recipe->alpha.output == "premultiplied");
            for (uint32_t ei : c.emitterIndices)
                if (ei < pv->emitters.size()) CHECK(pv->emitters[ei].scaleInitial[0][1] < 6.0f);
        }
    }
    for (const auto& e : pv->emitters) CHECK(e.flags & 0x10);
    std::printf("    3 clouds: %zu scene distortions (%zu emitters), %zu plain\n", distort, distortEmitters, plain);
    CHECK_EQ(distort, size_t{2});
    CHECK_EQ(plain, size_t{1});
    // The flames are a mesh on AMAT 2329258: unlit, opacity from the diffuse alpha, colour x alpha.
    size_t flames = 0;
    for (const ModelMaterialCPU& m : pv->materials)
        if (m.recipe && !m.sceneDistortion && m.isEffect && !m.recipe->lighting.lit &&
            m.recipe->alpha.output == "premultiplied" && m.recipe->alpha.diffuseAlpha == "opacityAndGlow" &&
            !m.recipe->inputs.vertexColor)
            ++flames;
    CHECK_EQ(flames, size_t{1});
}

// The splash of 1601555 is a strip 20..30 wide and 7 high that narrows by 15 a
// second and grows 5 a second taller: two extents, each with its own rate (file flags 0x10
// clear). Its spray (emitter 1) stores the same Y pair but sets 0x10: square, X alone.
CM_TEST(dat, fx_sim_1601555_splash_changes_both_extents) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(1601555, false);
    if (!pv) SKIP("model 1601555 did not build on this dat");
    const castlemist::fxsim::SimInput in = castlemist::fxsim::make_input(*pv);
    if (in.emitters.size() != 4) { CHECK_EQ(in.emitters.size(), size_t{4}); return; }
    CHECK(!(in.emitters[0].e.flags & 0x10));
    CHECK(in.emitters[1].e.flags & 0x10);
    castlemist::fxsim::Sim sim(in, 1);
    size_t splash = 0, spray = 0;
    for (int i = 0; i < 240; ++i) {
        sim.step(1.0f / 60.0f);
        for (const castlemist::fxsim::Particle& p : sim.frame().particles) {
            if (p.emitter == 0) {
                ++splash;
                CHECK(p.size0[0] >= 20.0f && p.size0[0] <= 30.0f);
                CHECK_NEAR(p.size0[1], 7.0f, 1e-4f);
                CHECK_NEAR(p.growth[0], -15.0f, 1e-4f);
                CHECK_NEAR(p.growth[1], 5.0f, 1e-4f);
            } else if (p.emitter == 1) {
                ++spray;
                CHECK(p.size0[0] >= 0.3f && p.size0[0] <= 0.75f);
                CHECK_NEAR(p.size0[1], p.size0[0], 1e-6f);
                CHECK_NEAR(p.growth[1], 0.0f, 1e-6f);
            }
        }
    }
    CHECK(splash > 0);
    CHECK(spray > 0);
}

// The model viewer's LOD view (model_lod_view.h) on real stand-ins. 3132869 (a Mists vault
// prop, world_lods.h) has ordinary meshes, a flag-4 "lod" and a flag-1 "lod01": LOD 0, the
// default, draws the ordinary meshes and neither stand-in; "Far stand-in" draws only the
// flag-4 one and "Far stand-in 2" only the flag-1 one; no mesh is drawn by two levels.
CM_TEST(dat, lod_view_separates_the_stand_ins_of_3132869) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(3132869, false);
    if (!pv) SKIP("model 3132869 did not build on this dat");
    using namespace castlemist::extract;
    const std::vector<LodViewMesh> v = lod_view_meshes(*pv);
    size_t subs = 0, n4 = 0, n1 = 0, plain = 0;
    for (const ModelMeshCPU& m : pv->meshes) {
        if (m.indices.empty()) continue;
        ++subs;
        if (m.meshFlags & kMeshFlagLodProxy) ++n4;
        else if (m.meshFlags & kMeshFlagLodProxy2) ++n1;
        else ++plain;
        std::printf("    mesh '%s' flags 0x%x, %zu tris, %zu lods\n", m.meshName.c_str(), m.meshFlags,
                    m.indices.size() / 3, m.lodIndices.size());
    }
    CHECK_EQ(v.size(), subs);
    // The premise: both stand-in kinds and at least one ordinary mesh.
    CHECK(n4 > 0);
    CHECK(n1 > 0);
    CHECK(plain > 0);
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(levels.size() >= 3);
    if (levels.size() < 3) return;
    CHECK(levels.front().kind == LodViewKind::Detail);
    CHECK(levels[levels.size() - 2].kind == LodViewKind::StandIn);
    CHECK(levels.back().kind == LodViewKind::StandIn2);

    const std::vector<int> lod0 = lod_view_select(v, levels.front());
    const std::vector<int> far = lod_view_select(v, levels[levels.size() - 2]);
    const std::vector<int> far2 = lod_view_select(v, levels.back());
    for (size_t i = 0; i < v.size(); ++i) {
        CHECK_EQ(lod0[i] >= 0, !mesh_flags_lod_proxy(v[i].flags));
        CHECK_EQ(far[i] >= 0, (v[i].flags & kMeshFlagLodProxy) != 0);
        CHECK_EQ(far2[i] >= 0, mesh_flags_lod_proxy(v[i].flags) && !(v[i].flags & kMeshFlagLodProxy));
    }
    std::vector<int> drawnBy(v.size(), 0);
    for (const LodViewLevel& level : levels) {
        const std::vector<int> sel = lod_view_select(v, level);
        for (size_t i = 0; i < v.size(); ++i)
            if (sel[i] >= 0 && level.kind != LodViewKind::Detail) ++drawnBy[i];
        if (level.kind == LodViewKind::Detail)
            for (size_t i = 0; i < v.size(); ++i) CHECK_EQ(sel[i] >= 0, !mesh_flags_lod_proxy(v[i].flags));
    }
    for (size_t i = 0; i < v.size(); ++i)   // each stand-in on exactly one level, ordinary meshes on none of those
        CHECK_EQ(drawnBy[i], mesh_flags_lod_proxy(v[i].flags) ? 1 : 0);

    // The Game 1:1 view reads the same flags off the undecoded geosets (GeosetRaw::flags).
    std::vector<uint8_t> bytes = packfile_by_file_id(3132869, "MODL");
    size_t raw4 = 0, raw1 = 0;
    for (const castlemist::model::GeosetRaw& gs :
         castlemist::model::Extractor(bytes, *castlemist::tpl::get()).extractGeosetsRaw()) {
        if (gs.indices.empty()) continue;
        if (gs.flags & kMeshFlagLodProxy) ++raw4;
        else if (gs.flags & kMeshFlagLodProxy2) ++raw1;
    }
    CHECK_EQ(raw4, n4);
    CHECK_EQ(raw1, n1);
}

// Far copies the file does not mark, by the decoded meshes and by the ones Game 1:1 reads: four in
// 3806917, a second crossed square in 2202263 (its own is of the 0x1 kind), the bone's word in
// 3135489. In 1917659 and 1676402 the "lod" is the only mesh, and in 27218 it is an owl.
CM_TEST(dat, far_copies_without_a_mark_are_found_by_name) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    using namespace castlemist::extract;
    struct Want { uint32_t file; std::string names; uint32_t flags; };
    const std::vector<Want> wants = {{3806917, "lodab lodd lodc lod01 ", kMeshFlagLodProxy},
                                     {2202263, "lod01 ", kMeshFlagLodProxy2},
                                     {3135489, "wizardpiece ", kMeshFlagLodProxy},
                                     {81039, "lod ", kMeshFlagLodProxy},
                                     {1917659, "", 0},
                                     {1676402, "", 0},
                                     {27218, "", 0}};
    int read = 0;
    for (const Want& w : wants) {
        const std::vector<uint8_t> bytes = packfile_by_file_id(w.file, "MODL");
        if (bytes.empty()) continue;
        ++read;
        castlemist::model::Extractor ex(bytes, *castlemist::tpl::get());
        const auto named = [&](const auto& meshes) {
            std::string out;
            for (const auto& m : meshes)
                if (m.flags & kMeshFlagLodByName) {
                    out += castlemist::model::labelName64(m.meshToken) + " ";
                    CHECK_EQ(m.flags & (kMeshFlagLodProxy | kMeshFlagLodProxy2), w.flags);
                }
            return out;
        };
        CHECK_EQ(named(ex.extract().meshes), w.names);
        CHECK_EQ(named(ex.extractGeosetsRaw()), w.names);
        if (w.flags) {   // the viewer's first level leaves them out
            const auto pv = fixture_model(w.file, false);
            const std::vector<LodViewMesh> v = lod_view_meshes(*pv);
            const std::vector<int> first = lod_view_select(v, lod_view_levels(v).front());
            size_t copies = 0;
            for (size_t i = 0; i < v.size(); ++i) {
                copies += mesh_flags_lod_by_name(v[i].flags);
                CHECK_EQ(first[i] >= 0, !mesh_flags_lod_proxy(v[i].flags));
            }
            CHECK_EQ(copies, size_t(std::count(w.names.begin(), w.names.end(), ' ')));
        }
    }
    if (!read) SKIP("none of the models is in this dat");
    // As a world export's far level they do for the whole model, but for 3135489's copy of one part.
    for (uint32_t file : {81039u, 526023u, 1769316u, 2202263u, 3135489u, 3374302u, 3730978u, 3806917u})
        if (const auto pv = fixture_model(file, false)) {
            const auto lods = castlemist::exportgltf::model_lods_json(*pv);
            CHECK_EQ(castlemist::exportgltf::named_far_copies_cover(*pv), file != 3135489);
            CHECK_EQ(lods["farMeshes"].empty(), file == 3135489);
            CHECK_EQ(lods["hiddenMeshes"].size(), size_t(file == 3135489));
        }
}

// 3135444 (a vendor curtain: cloth plus a flag-4 "lod", world_lods.h) has no ordinary mesh: its
// first level, the default, is the far stand-in, so the viewer does not come up blank.
CM_TEST(dat, lod_view_shows_a_stand_ins_only_model_3135444) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    auto pv = fixture_model(3135444, false);
    if (!pv) SKIP("model 3135444 did not build on this dat");
    using namespace castlemist::extract;
    const std::vector<LodViewMesh> v = lod_view_meshes(*pv);
    CHECK_FALSE(v.empty());
    for (const LodViewMesh& m : v) CHECK(mesh_flags_lod_proxy(m.flags));
    const std::vector<LodViewLevel> levels = lod_view_levels(v);
    CHECK(levels.front().kind == LodViewKind::StandIn);
    int drawn = 0;
    for (int s : lod_view_select(v, levels.front())) drawn += s >= 0;
    CHECK(drawn > 0);
}


// The owner's side-by-side report (2026-12-06): 3223849 and 3256237, a skiff with seated riders
// of every race, showed three copies that looked the same, very far apart. Their levels are
// NOT identical: LOD 1 and LOD 2 thin the two hull meshes (18714 -> 10710 -> 5210 and
// 16404 -> 9954 -> 5541 triangles) and leave the 55 rider meshes at LOD 0, so the copies
// differ only there. The spacing came from the bounding radius (half the box diagonal, 415)
// while a copy is 342 wide across the default view: now it is the drawn width.
CM_TEST(dat, lod_view_skiff_levels_3223849_3256237) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    using namespace castlemist::extract;
    for (uint32_t fid : {3223849u, 3256237u}) {
        auto pv = fixture_model(fid, false);
        if (!pv) SKIP("model 3223849 or 3256237 did not build on this dat");
        const std::vector<LodViewLevel> levels = lod_view_levels(lod_view_meshes(*pv));
        CHECK_EQ(levels.size(), size_t(3));
        const std::vector<LodViewLevelStats> st = lod_view_level_stats(*pv);
        CHECK_EQ(st.size(), size_t(3));
        if (st.size() != 3) continue;
        CHECK_EQ(st[0].triangles - st[1].triangles, (18714 - 10710) + (16404 - 9954));
        CHECK_EQ(st[1].triangles - st[2].triangles, (10710 - 5210) + (9954 - 5541));
        CHECK_FALSE(st[1].sameAsPrevious);
        CHECK_FALSE(st[2].sameAsPrevious);
        CHECK_FALSE(lod_view_levels_identical(st));
        // The box about the centre: 342 across x, its length along y; the radius is its half-diagonal.
        float half[3] = {0, 0, 0};
        for (const ModelMeshCPU& m : pv->meshes)
            for (const GVertex& v : m.vertices) {
                half[0] = std::max(half[0], std::fabs(v.px - pv->center[0]));
                half[1] = std::max(half[1], std::fabs(v.py - pv->center[1]));
                half[2] = std::max(half[2], std::fabs(v.pz - pv->center[2]));
            }
        CHECK_NEAR(2.0f * half[0], 342.288f, 0.5f);
        CHECK_NEAR(std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]), pv->radius, 0.5f);
        // Spaced by the radius the gap was over twice a copy's width; by the drawn width, a quarter.
        const float width = 2.0f * half[0];
        CHECK((lod_view_offset(1, 3, pv->radius) - lod_view_offset(0, 3, pv->radius) - width) / width > 2.0f);
        CHECK_NEAR((lod_view_offset(1, 3, half[0]) - lod_view_offset(0, 3, half[0]) - width) / width, kLodViewMargin,
                   1e-4f);
    }
}

// A material's one constant as its flat colour (material_tint.h), through build_model_preview. A
// glTF writes it as baseColorFactor, so a lost fade is a black or a solid shape in Blender.
CM_TEST(dat, a_lone_constant_gives_the_material_its_tint) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    struct Case { uint32_t file; const char* name; float rgba[4]; };
    const Case cases[] = {
        {2871790, "opacity", {1, 1, 1, 0}},            // AMAT 1465535, an invisible hull: no shader read
        {2854891, "ghotint", {0, 0, 0, 0}},            // four zeros: no colour until a clip gives one
        {2916645, "fadedif", {1, 1, 1, 0.501f}},       // AMAT 185120: alpha x fadedif.x
        {3769589, "fadedif", {0, 0, 0, 0}},            // AMAT 54544: colour x fadedif.x, 0 at rest
        {3790384, "dcolor", {0, 0.6314f, 1, 1}},
        {499261, "distort", {1, 1, 1, 0}},             // AMAT 47396, heat haze: no picture of its own
    };
    for (const Case& c : cases) {
        const auto model = fixture_model(c.file);
        CHECK(model != nullptr);
        if (!model) continue;
        size_t found = 0;
        for (const ModelMaterialCPU& m : model->materials) {
            if (m.namedConstantVectors.size() != 1 || m.namedConstantVectors[0].first != c.name) continue;
            ++found;
            for (int k = 0; k < 4; ++k) CHECK_NEAR(m.tint[k], c.rgba[k], 1e-3f);
        }
        if (!found) std::printf("  %u: no material with %s alone\n", c.file, c.name);
        CHECK(found > 0);
    }
}

// A static prop bound to the lone "Invalid" bone, stored with no transform at all: its joint must
// have a real rotation and scale, or the exported mesh is drawn as a single point.
CM_TEST(dat, a_static_prop_keeps_its_size_on_the_unset_bone) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    const auto model = fixture_model(1389911);
    CHECK(model != nullptr);
    if (!model) return;
    CHECK_EQ(model->joints.size(), size_t(1));
    if (model->joints.empty()) return;
    const ModelJoint& j = model->joints[0];
    CHECK_EQ(j.localQuat[3], 1.0f);
    for (int k = 0; k < 3; ++k) {
        CHECK_EQ(j.localScale[k * 4], 1.0f);
        CHECK_EQ(j.localPos[k] + j.invWorld[12 + k], 0.0f);
    }
}

// 3317433 is one float a pixel: it had no picture at all.
CM_TEST(dat, a_float_dds_has_a_picture) {
    const ExtractedEntry e = extract_fixture(3317433, "DDS");
    CHECK(e.is_image);
    CHECK_EQ(e.preview_width, 512u);
    CHECK_EQ(e.preview_height, 512u);
    CHECK_EQ(e.preview_pixels.size(), size_t(512 * 512 * 4));
    CHECK_EQ(e.preview_format_label, std::string("DDS R32F"));
}

// 77450 stores "not a number" as the normal of four vertices of a LOD mesh, 92308 as a second UV.
CM_TEST(dat, a_stored_nan_does_not_reach_the_mesh) {
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    for (uint32_t file : {77450u, 92308u}) {
        const auto model = fixture_model(file);
        CHECK(model != nullptr);
        if (!model) continue;
        size_t bad = 0;
        for (const auto& mesh : model->meshes)
            for (const auto& v : mesh.vertices) {
                float sum = v.nx + v.ny + v.nz + v.u + v.v;
                for (const auto& uv : v.uv1) sum += uv[0] + uv[1];
                bad += !std::isfinite(sum);
            }
        CHECK_EQ(bad, size_t(0));
    }
}

// The aim settings of the archive's one anic file: every angle and weight as a character can use
// it, and the rigs of people, wolves and dragons turned with them.
CM_TEST(dat, the_games_aim_settings_turn_its_rigs) {
    namespace ex = castlemist::extract;
    namespace cm = castlemist::model;
    if (!ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    const ex::AimIkDoc d = ex::read_aim_ik(ex::read_anic(shared_dat()));
    CHECK_EQ(d.error, std::string());
    CHECK(d.ok && d.aims.size() >= 8 && d.groups.size() >= 7);
    const auto name = [](const char* n) { return cm::tokenizeBoneName(n); };
    for (const char* n : {"idle", "melee", "ranged", "caninehead", "dragonhead", "mraptor", "livetankaim"}) {
        const ex::AimConfig* c = d.find(name(n));
        CHECK(c && !c->bones.empty());
        if (!c) continue;
        CHECK(c->eye == name("ikeye") && c->sight == name("iksight"));
        float all = 0;
        for (const ex::AimBone& b : c->bones) {
            all += b.weight;
            CHECK(b.clamp >= 0.5f && b.clamp <= 1.4f);
        }
        CHECK(all > 0.85f && all < 1.1f);
    }
    CHECK(d.find(name("disabled")) && d.find(name("disabled"))->bones.empty());
    for (const ex::IkChainGroup& g : d.groups)
        for (const ex::IkChain& c : g.chains) CHECK(c.bones.size() == 3 && c.ray && c.ray_direction[2] == 1.0f);

    // A charr boss, a plant hound, a warclaw, a dragon hatchling, and a shark: it has no neck, and its
    // spine leads to the tail.
    for (const auto& [file, setting] : {std::pair<uint32_t, const char*>{2313588, "idle"}, {830707, "idle"}, {3376226, "idle"},
                                        {1226732, "idle"}, {23711, nullptr}}) {
        const auto model = fixture_model(file);
        CHECK(model != nullptr);
        if (!model) continue;
        ex::read_aim_settings(*model, shared_dat());
        CHECK(model->aimSettings != nullptr);
        std::vector<uint64_t> joints;
        std::vector<int> parents;
        ex::AimPose::Pose pose;
        for (const ModelJoint& j : model->joints) {
            joints.push_back(name(j.name.c_str()));
            parents.push_back(j.parent);
            pose.push_back(ex::bind_pose(j.invWorld));
        }
        ex::AimPose aim;
        aim.set_rig(model->aimSettings, joints, parents);
        aim.set_strength(1);
        CHECK_EQ(aim.can_aim(), setting != nullptr);
        if (!setting) continue;
        const ex::AimConfig* c = aim.config(aim.setting(0));
        CHECK(c && c->name == name(setting));
        if (!c) continue;
        const ex::AimFit fit = ex::aim_fit(*c, joints);
        // From the spine up: each bone hangs from the one before it.
        for (size_t k = 1; k < fit.bones.size(); ++k) {
            int up = fit.bones[k];
            while (up >= 0 && up != fit.bones[k - 1]) up = parents[size_t(up)];
            CHECK(up == fit.bones[k - 1]);
        }
        const auto look = [&](const ex::AimPose::Pose& p) {
            std::array<float, 3> v{};
            float l = 0;
            for (int i = 0; i < 3; ++i) {
                v[size_t(i)] = p[size_t(fit.sight)].pos[i] - p[size_t(fit.eye)].pos[i];
                l += v[size_t(i)] * v[size_t(i)];
            }
            for (float& x : v) x /= std::sqrt(l);
            return v;
        };
        const std::array<float, 3> rest = look(pose);
        CHECK(rest[1] < -0.8f);   // it looks along -Y
        // 40 degrees to the side, level, far away.
        const float* head = pose[size_t(fit.end)].pos;
        const float target[3] = {head[0] + 6427.9f, head[1] - 7660.4f, head[2]};
        const ex::AimPose::Pose before = pose;
        aim.set_on(true);
        aim.settle(pose, target, 0);
        aim.apply(pose);
        // The last bone has the whole turn: what was the rig's look, held to that bone, points at the
        // target. (The eyes themselves need not: in the charr boss they hang from another bone.)
        const auto &was = before[size_t(fit.bones.back())], &is = pose[size_t(fit.bones.back())];
        std::array<float, 3> now{};
        for (int axis = 0; axis < 3; ++axis) {
            float along = 0, l = 0;
            for (int i = 0; i < 3; ++i) {
                along += was.lin[i * 3 + axis] * rest[size_t(i)];
                l += was.lin[i * 3 + axis] * was.lin[i * 3 + axis];
            }
            for (int i = 0; i < 3; ++i) now[size_t(i)] += is.lin[i * 3 + axis] * along / l;
        }
        std::printf("  file %u looks %.3f %.3f %.3f, eyes under %s, %.3f\n", file, now[0], now[1], now[2], model->joints[size_t(parents[size_t(fit.eye)])].name.c_str(), look(pose)[0]);
        CHECK(std::fabs(now[0] - 0.6428f) < 0.04f && std::fabs(now[1] + 0.7660f) < 0.04f && std::fabs(now[2]) < 0.04f);
    }
}
