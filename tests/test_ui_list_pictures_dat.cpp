/// @file
/// @brief Real-data checks for the pictures in the lists: a mount and a glider are drawn whole, and a
///        transformation without an icon still gets a picture.
///        Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.

#include "armor_real_data.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/portrait_camera.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/ripper/thumbnail.h"
#include "detail/collectible_model.h"
#include "detail/transformation_model.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <string>

using namespace castlemist;
using CK = collect::Kind;

namespace {

Gw2Dat& archive() {
    static Gw2Dat* ready = nullptr;
    if (ready) return *ready;
    const std::string path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    static Gw2Dat dat;
    load_dat_file(dat, path);
    return *(ready = &dat);
}

std::vector<uint8_t> pack(uint32_t file) {
    Gw2Dat& dat = archive();
    const uint32_t base = get_by_base_id(dat, file);
    if (!base || base > dat.mft_data_list.size()) return {};
    const MftData& e = dat.mft_data_list[base - 1];
    return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
}

} // namespace

CM_TEST(list_pictures_dat, mounts_and_gliders_are_drawn_whole) {
    archive();
    const auto got = collect::load_collectibles(pack);
    ripper::ThumbnailView whole = ripper::three_quarter_top_view();
    whole.frame_drawn = true;
    std::map<int, int> seen;   // a few of every mount, and gliders
    int drawn = 0, heads = 0;
    for (const collect::Collectible& c : got.list) {
        if (!c.model() || (c.kind != CK::Mount && c.kind != CK::Glider)) continue;
        if (c.kind == CK::Mount && c.mount() >= collect::Mount::Chair) continue;
        if (seen[c.kind == CK::Mount ? static_cast<int>(c.mount()) : -1]++ >= 5) continue;
        ModelLoadOptions o;
        o.wantGame = false;
        o.resolveAnimImports = false;
        o.clothMeshes = true;
        const auto m = load_model_by_fileid(archive(), c.model(), o);
        if (!m || m->meshes.empty()) continue;
        ++drawn;
        heads += !extract::portrait_bones(*m).spots.empty();
        const ripper::ImageRgba img = ripper::render_list_picture(*m, 96);
        CHECK(img.px == ripper::render_thumbnail(*m, 96, whole).px);
        size_t at_edge = 0;
        for (int i = 0; i < 96; ++i)
            for (const int at : {i, 95 * 96 + i, i * 96, i * 96 + 95})
                at_edge += !std::equal(whole.background.begin(), whole.background.end(), img.px.begin() + static_cast<std::ptrdiff_t>(at) * 4);
        if (at_edge) std::printf("model %u: %zu pixels at the edge\n", c.model(), at_edge);
        CHECK_EQ(at_edge, size_t{0});
    }
    std::printf("%d drawn, %d of them have a camera for the head\n", drawn, heads);
    CHECK(seen.size() >= 11 && drawn >= 50 && heads > 30);
}

CM_TEST(list_pictures_dat, every_transformation_that_does_something_has_a_picture) {
    archive();
    const auto got = transform::load_transformations(pack);
    size_t listed = 0, model = 0, icon = 0, dressed = 0, none = 0;
    for (const auto& t : got.list) {
        if (t.empty()) continue;   // the list leaves them out
        ++listed;
        const auto has = [](const auto& list, const auto& of) { return std::ranges::any_of(list, [&](const auto& x) { return of(x) != 0; }); };
        if (t.body) ++model;
        else if (has(t.causes, [](const auto& c) { return c.what.icon | c.item.icon; }) || (!t.buff_common && t.buff.icon) || has(t.worn, [](const auto& w) { return w.item.icon; }) ||
                 has(t.hints, [](const auto& h) { return h.icon; }) || has(t.skills, [](const auto& s) { return s.skill.icon; }) || has(t.weapons, [](const auto& w) { return w.icon; }))
            ++icon;
        else if (t.has_model()) ++dressed;
        else {
            ++none;
            std::printf("  %u %s\n", t.number, t.folder.c_str());
        }
    }
    std::printf("%zu listed: %zu a model, %zu an icon, %zu a character that is drawn, %zu nothing\n", listed, model, icon, dressed, none);
    CHECK(dressed > 100 && none * 100 < listed);
}
