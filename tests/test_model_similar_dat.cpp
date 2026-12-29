/// @file
/// @brief Similar models (extract/model_similar.h) on three real groups, read from the archive
///        by file id: the same mesh twice, two models that share meshes, and two of nearly the same shape.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT) or the struct template.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/model_similar.h"
#include "castlemist/format/struct_template.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

namespace ex = castlemist::extract;
using ex::SimilarKind;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

Gw2Dat& similar_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = (env && *env) ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                load_dat_file(dat, path);
                ok = !dat.mft_data_list.empty();
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

} // namespace

CM_TEST(model_similar_dat, three_real_groups) {
    Gw2Dat& dat = similar_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    // File ids: a patch moves base ids, not these.
    struct Pair {
        uint32_t a, b;
        SimilarKind kind;
    };
    const Pair pairs[] = {
        {68380, 65238, SimilarKind::SameMesh},
        {74906, 242241, SimilarKind::SharesMeshes},
        {1213059, 3132922, SimilarKind::NearlySame},
    };
    ex::ModelPrints prints;
    for (const Pair& p : pairs)
        for (const uint32_t file : {p.a, p.b}) {
            const std::vector<uint8_t> bytes = castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, file, "MODL"));
            ex::ModelPrint print;
            CHECK(ex::read_model_print(bytes, *castlemist::tpl::get(), print) == ex::GuessRead::Ok);
            // Through the bytes the index keeps.
            CHECK(prints.add(file, ex::pack_model_print(print), 0));
        }
    for (const Pair& p : pairs) {
        // Both ways, and no model of another group.
        for (const auto& [from, to] : {std::pair{p.a, p.b}, std::pair{p.b, p.a}}) {
            const std::vector<ex::SimilarModel> found = prints.find(from);
            CHECK_EQ(found.size(), size_t{1});
            if (found.size() == 1) CHECK(found[0].base_id == to && found[0].kind == p.kind);
        }
    }
}
