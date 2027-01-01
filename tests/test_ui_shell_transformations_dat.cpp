/// @file
/// @brief Real-data checks for the models Tools > Transformations shows (src/ui/detail/transformation_model.h):
///        a creature, one that is dressed and armor on every body.
///        Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.

#include "armor_real_data.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "detail/transformation_model.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace castlemist;
using Tool = ui::shell::TransformationTool;

namespace {

struct Real {
    Gw2Dat dat;
    transform::Transformations got;
    ui::TransformationModels models;
};

Real& real() {
    static Real* ready = nullptr;
    if (ready) return *ready;
    const std::string path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    static Real r;
    load_dat_file(r.dat, path);
    r.got = transform::load_transformations([](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(r.dat, file);
        if (!base || base > r.dat.mft_data_list.size()) return {};
        const MftData& e = r.dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(r.dat.file_info.file_path, e), e.compression_flag != 0);
    });
    ready = &r;
    return r;
}

Tool::Answer load(const transform::Transformation& t, int body = 0) {
    const auto start = std::chrono::steady_clock::now();
    Tool::Answer a = real().models.load(real().dat, {t, body, true});
    std::printf("  %u: %zu meshes, %zu clips, %lld ms %s\n", t.number, a.model ? a.model->meshes.size() : 0, a.model ? a.model->animClips.size() : 0,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()),
                a.note.c_str());
    return a;
}

/// Loads up to @p most of those that @p is picks, one of every @p step; how many loaded.
template <class Is> size_t count(size_t most, size_t step, Is&& is, size_t& asked) {
    size_t loaded = 0, seen = 0;
    asked = 0;
    for (const transform::Transformation& t : real().got.list) {
        if (!is(t) || seen++ % step) continue;
        if (++asked > most) return --asked, loaded;
        const Tool::Answer a = load(t);
        if (a.model && !a.model->meshes.empty()) ++loaded;
        else CHECK(!a.note.empty());
    }
    return loaded;
}

} // namespace

CM_TEST(shell_transformations_dat, creatures_load) {
    size_t asked = 0;
    const size_t loaded = count(20, 70, [](const auto& t) { return t.body != 0; }, asked);
    CHECK_EQ(asked, size_t(20));
    CHECK(loaded >= 18);   // a few are bodies without a shape
}

CM_TEST(shell_transformations_dat, those_without_a_body_are_dressed) {
    size_t asked = 0;
    const size_t loaded = count(8, 25, [](const auto& t) { return !t.look.empty(); }, asked);
    std::printf("  %zu of %zu\n", loaded, asked);
    CHECK(loaded >= 4);
}

CM_TEST(shell_transformations_dat, armor_is_worn_by_every_body) {
    size_t asked = 0;
    const size_t loaded = count(10, 12, [](const auto& t) { return !t.creature && t.worn.size() >= 3; }, asked);
    CHECK(loaded >= 8);
    const auto& list = real().got.list;
    const auto it = std::ranges::find_if(list, [](const auto& t) { return !t.creature && t.worn.size() == 6; });
    CHECK(it != list.end());
    if (it == list.end()) return;
    for (int body = 0; body < static_cast<int>(Tool::bodies().size()); ++body) {
        const Tool::Answer a = load(*it, body);
        CHECK(a.model != nullptr);
        if (a.model) CHECK(a.clip >= 0);
    }
}
