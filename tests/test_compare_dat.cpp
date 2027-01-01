/// @file
/// @brief Real files against each other (extract/compare_files.h): look-alike models, a texture and
///        its half-size copy, and the fields of two models.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT) or the struct template.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/compare_files.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

namespace ex = castlemist::extract;
using Side = std::shared_ptr<const ex::CompareSide>;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

Gw2Dat& compare_dat() {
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
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    return dat;
}

Side read(Gw2Dat& dat, uint32_t file_id) {
    std::string error;
    Side s = ex::read_compare_side(dat, get_by_base_id(dat, file_id), {}, error);
    if (!s) castlemist::test::fail(__FILE__, __LINE__, "file " + std::to_string(file_id) + ": " + error);
    return s;
}

} // namespace

CM_TEST(compare_dat, look_alike_models) {
    Gw2Dat& dat = compare_dat();
    const Side a = read(dat, 68380), b = read(dat, 65238), c = read(dat, 74906), d = read(dat, 242241);
    const ex::FileCompare same = ex::compare_sides(*a, *b), some = ex::compare_sides(*c, *d);
    std::printf("  %s | %s\n", same.words.c_str(), some.words.c_str());
    CHECK(same.view == ex::CompareView::Model && same.fields);
    CHECK(same.model->shared_shapes > 0);
    CHECK_EQ(same.model->shared_shapes, same.model->left_shapes);
    CHECK(some.model->shared_shapes > 0);
    CHECK_FALSE(some.model->same_shapes);
    CHECK(ex::compare_sides(*a, *a).same_file);
    CHECK_EQ(ex::compare_sides(*a, *c).words.find("Same"), std::string::npos);
}

CM_TEST(compare_dat, fields_of_two_models) {
    Gw2Dat& dat = compare_dat();
    const Side a = read(dat, 74906), b = read(dat, 242241);
    std::string error;
    const auto self = ex::compare_fields(*a, *a, error);
    CHECK(self != nullptr);
    CHECK_EQ(self->root.differ, uint64_t{0});
    const auto t = std::chrono::steady_clock::now();
    const auto two = ex::compare_fields(*a, *b, error);
    CHECK(two != nullptr);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    std::printf("  %s, %.0f ms\n", ex::field_words(*two).c_str(), ms);
    CHECK(two->root.differ > 0 && two->root.differ < two->root.fields);
    CHECK_FALSE(two->too_big);
    CHECK_FALSE(ex::list_changes(*two, 20).empty());

    // Every row the window would show can be read, and the jumps end.
    ex::FieldRows rows(two);
    int at = -1, jumps = 0;
    while (jumps < 2000 && (at = rows.next_change(at)) >= 0) ++jumps, (void)rows.text(static_cast<size_t>(at));
    CHECK(jumps > 0);
}

CM_TEST(compare_dat, a_texture_and_its_half_size_copy) {
    Gw2Dat& dat = compare_dat();
    const Side model = read(dat, 68380);
    int found = 0;
    for (const uint32_t file : model->facts.textures) {
        // The game keeps the smaller copy under the file id before or after it.
        for (const uint32_t next : {file - 1, file + 1}) {
            const uint32_t base = get_by_base_id(dat, next);
            std::string error;
            const Side a = read(dat, file), b = base ? ex::read_compare_side(dat, base, {}, error) : nullptr;
            if (!b || a->view != ex::CompareView::Picture || b->view != a->view || a->picture.width == b->picture.width) continue;
            const ex::FileCompare r = ex::compare_sides(*a, *b);
            std::printf("  %u (%d) and %u (%d): %s, mean %.2f\n", file, a->picture.width, next, b->picture.width, r.words.c_str(), r.picture->mean);
            CHECK(r.picture->resized);
            CHECK(r.words.ends_with("other size"));
            ++found;
        }
    }
    CHECK(found > 0);
}
