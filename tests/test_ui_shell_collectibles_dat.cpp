/// @file
/// @brief Real-data checks for the models Tools > Collectibles shows (src/ui/detail/collectible_model.h):
///        each kind loads, wears its dyes and has a clip to stand with.
///        Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.

#include "armor_real_data.h"
#include "test_framework.h"

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/ui/preview_controls.h"
#include "detail/collectible_model.h"

#include <chrono>
#include <cstdio>

using namespace castlemist;
using CK = collect::Kind;
using Tool = ui::shell::CollectibleTool;

namespace {

struct Real {
    Gw2Dat dat;
    collect::Collectibles got;
    ui::CollectibleModels models;
};

Real& real() {
    static Real* ready = nullptr;
    if (ready) return *ready;
    const std::string path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    static Real r;
    load_dat_file(r.dat, path);
    r.got = collect::load_collectibles([](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(r.dat, file);
        if (!base || base > r.dat.mft_data_list.size()) return {};
        const MftData& e = r.dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(r.dat.file_info.file_path, e), e.compression_flag != 0);
    });
    ready = &r;
    return r;
}

const collect::Collectible& find(CK kind, uint32_t id) {
    static const collect::Collectible none;
    for (const collect::Collectible& c : real().got.list)
        if (c.kind == kind && c.id == id) return c;
    return none;
}

Tool::Answer load(const collect::Collectible& c, int body = 0, bool map = true) {
    const auto start = std::chrono::steady_clock::now();
    Tool::Answer a = real().models.load(real().dat, {c, c.model(), body, map});
    std::printf("  %s %u: %zu meshes, %zu clips, %lld ms %s\n", collect::kind_word(c.kind), c.id, a.model ? a.model->meshes.size() : 0,
                a.model ? a.model->animClips.size() : 0,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()),
                a.note.c_str());
    return a;
}

} // namespace

CM_TEST(shell_collectibles_dat, a_mount_wears_its_own_dyes) {
    const collect::Collectible& griffon = find(CK::Mount, 40);
    CHECK(griffon.mount() == collect::Mount::Griffon);
    const Tool::Answer dyed = load(griffon), plain = load(griffon, 0, false);
    CHECK(dyed.model && plain.model);
    if (!dyed.model || !plain.model) return;
    CHECK(dyed.clip >= 0);
    const auto baked = [](const ModelPreview& m) {
        size_t n = 0;
        for (const auto& material : m.materials)
            for (const auto& [name, value] : material.namedConstants) n += name == "dyebaked";
        return n;
    };
    CHECK(baked(*dyed.model) > 0);
    CHECK_EQ(baked(*plain.model), size_t(0));
}

CM_TEST(shell_collectibles_dat, minis_novelties_and_gliders_load) {
    for (const auto& [kind, id] : {std::pair{CK::Mini, 40u}, {CK::Novelty, 1u}, {CK::Glider, 1u}}) {
        const Tool::Answer a = load(find(kind, id));
        CHECK(a.model != nullptr);
        if (a.model) CHECK(!a.model->meshes.empty());
    }
}

CM_TEST(shell_collectibles_dat, a_mini_without_a_body_is_dressed) {
    for (const collect::Collectible& c : real().got.list) {
        if (c.no_model != collect::NoModel::Dressed) continue;
        const Tool::Answer a = load(c);
        CHECK(a.model != nullptr);
        if (a.model) CHECK(a.clip >= 0);
        break;
    }
}

CM_TEST(shell_collectibles_dat, an_outfit_is_worn_by_every_body) {
    for (int body = 0; body < static_cast<int>(Tool::bodies().size()); ++body) {
        const Tool::Answer a = load(find(CK::Outfit, 1), body);
        CHECK(a.model != nullptr);
        if (a.model) CHECK(a.clip >= 0);
    }
}

// Sunrise's longest clip is its hit, which hides hilt, guard and edge. Twilight, built alike, hides nothing.
CM_TEST(shell_collectibles_dat, a_legendary_sword_is_held_whole) {
    for (const uint32_t file : {543946u, 543947u}) {
        Tool::Ask ask;
        ask.file = file;
        const Tool::Answer a = real().models.load(real().dat, ask);
        CHECK(a.model != nullptr && a.clip >= 0);
        if (!a.model || a.clip < 0) continue;
        const ModelPreview& m = *a.model;
        CHECK_EQ(m.animClips[static_cast<size_t>(a.clip)].name, std::string("DrawnA"));
        extract::PartVisibility parts;
        parts.set_clips(m.animClipVis, -1);
        for (size_t i = 0; i < m.meshes.size(); ++i) parts.add(static_cast<uint32_t>(i), m.meshes[i].visBone, extract::mesh_is_lod_proxy(m.meshes[i]));
        CHECK_EQ(parts.size(), size_t(6));
        const auto shown = [&](int clip) {
            parts.update(clip, 0.5f * m.animClips[static_cast<size_t>(clip)].duration);
            size_t n = 0;
            for (size_t i = 0; i < parts.size(); ++i) n += parts.shown(i);
            return n;
        };
        CHECK_EQ(shown(a.clip), size_t(6));
        const int hit = static_cast<int>(m.animClips.size()) - 1;
        CHECK(m.animClips[static_cast<size_t>(hit)].name.starts_with("HitT"));
        CHECK_EQ(shown(hit), size_t(file == 543946u ? 2 : 6));
    }
}
