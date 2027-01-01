/// @file
/// @brief The facts of real models (name_guess.h read_model_facts()) against the model the
///        viewer loads: triangles, vertices, size, materials, effects and bones.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT) or the struct template.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/struct_template.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

namespace ex = castlemist::extract;

Gw2Dat& facts_dat() {
    static Gw2Dat dat;
    static int state = 0;
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("set GW2_TEST_DAT to a Gw2.dat");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    return dat;
}

} // namespace

CM_TEST(model_facts_dat, they_are_what_the_model_view_says) {
    Gw2Dat& dat = facts_dat();
    // By file id. A chimney whose far copy only its name gives away, a prop with a marked one, a
    // model of far copies alone, a door, two weapons that glow, and a prop with clips.
    size_t with_far = 0, with_glow = 0, with_effects = 0;
    for (const uint32_t file : {81039u, 908978u, 3135444u, 499261u, 1766522u, 2083162u, 3321621u, 84108u}) {
        const std::vector<uint8_t> bytes = castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, file, "MODL"));
        castlemist::db::ModelFactsClue f;
        CHECK(ex::read_model_facts(bytes, *castlemist::tpl::get(), f, ex::index_clue_limits()) == ex::GuessRead::Ok);
        const auto whole = load_model_by_fileid(dat, file);
        CHECK(whole != nullptr);
        if (!whole) continue;
        std::vector<const ModelMeshCPU*> meshes;
        std::vector<uint32_t> flags;
        for (const ModelMeshCPU& m : whole->meshes)
            if (!m.indices.empty()) meshes.push_back(&m), flags.push_back(m.meshFlags);
        const std::vector<bool> shown = ex::lod_view_default_shown(flags);
        int64_t parts = 0, triangles = 0, vertices = 0;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (!shown[i]) {
                ++with_far;
                continue;
            }
            ++parts;
            triangles += static_cast<int64_t>(meshes[i]->indices.size() / 3);
            std::vector<bool> used(meshes[i]->vertices.size());
            for (const uint32_t v : meshes[i]->indices) {
                if (v >= used.size() || used[v]) continue;
                used[v] = true;
                ++vertices;
                const auto& p = meshes[i]->vertices[v];
                const float at[3] = {p.px, p.py, p.pz};
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], at[k]), hi[k] = std::max(hi[k], at[k]);
            }
        }
        const std::string name = "file " + std::to_string(file);
        CHECK_MSG(f.meshes == parts, name);
        CHECK_MSG(f.triangles == triangles, name);
        CHECK_MSG(f.vertices == vertices, name);
        for (int k = 0; k < 3; ++k) CHECK_MSG(std::abs(f.size[k] - (hi[k] - lo[k])) < 0.01f, name);
        CHECK_MSG(f.materials == static_cast<int64_t>(whole->materials.size()), name);
        CHECK_MSG(f.particles == static_cast<int64_t>(whole->clouds.size()), name);
        CHECK_MSG(f.lights == static_cast<int64_t>(whole->effectLights.size()), name);
        CHECK_MSG(f.streaks == static_cast<int64_t>(whole->streaks.size()), name);
        with_glow += f.glow > 0;
        with_effects += f.particles > 0 || f.lights > 0 || f.streaks > 0;
    }
    CHECK(with_far >= 2);
    CHECK(with_glow >= 2);
    CHECK(with_effects >= 1);
}
