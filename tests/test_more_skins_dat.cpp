/// @file
/// @brief Real-data checks for the other skins (castlemist/format/more_skins.h): how many there are,
///        how many have a model, a picture and a name.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-30; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/more_skins.h"
#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/native/gw2dat.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>

using namespace castlemist;
using namespace castlemist::collect;

namespace {

const MoreSkins& loaded() {
    static const MoreSkins all = [] {
        const char* path = std::getenv("GW2_TEST_DAT");
        if (test::gate_data_free() || !path || !std::filesystem::exists(path)) return MoreSkins{};
        Gw2Dat dat;
        load_dat_file(dat, path);
        return load_more_skins([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
    }();
    if (all.list.empty() && all.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

} // namespace

CM_TEST(more_skins_dat, has_every_one_with_its_model_and_picture) {
    loaded();
    struct Count {
        size_t all = 0, model = 0, icon = 0, name = 0;
    };
    std::array<Count, kMoreKinds> n;
    std::map<ToolUse, size_t> uses;
    for (const MoreSkin& s : loaded().list) {
        Count& k = n[static_cast<size_t>(s.kind)];
        ++k.all;
        k.model += !s.models.empty(), k.icon += s.icon != 0, k.name += s.name_text != 0 || s.item_text != 0;
        if (s.kind == MoreKind::Tool) ++uses[s.use];
    }
    for (size_t k = 0; k < kMoreKinds; ++k) std::printf("  kind %zu: %zu, model %zu, icon %zu, name %zu\n", k, n[k].all, n[k].model, n[k].icon, n[k].name);
    const auto at_least = [&](MoreKind kind, size_t all, size_t model) {
        CHECK(n[static_cast<size_t>(kind)].all >= all);
        CHECK(n[static_cast<size_t>(kind)].model >= model);
    };
    at_least(MoreKind::JadeBot, 6, 6);
    at_least(MoreKind::MailCarrier, 17, 16);
    at_least(MoreKind::Door, 7, 7);
    at_least(MoreKind::FishingRod, 15, 15);
    at_least(MoreKind::Tool, 90, 90);
    at_least(MoreKind::Finisher, 71, 60);
    // As many as the web API gives each, at least.
    CHECK(uses[ToolUse::Axe] >= 32);
    CHECK(uses[ToolUse::Sickle] >= 30);
    CHECK(uses[ToolUse::Pick] >= 28);
}

CM_TEST(more_skins_dat, gliders_hang_on_the_back) {
    loaded();
    size_t back = 0;
    for (const auto& [file, held] : loaded().gliders) back += held.bone == model::tokenizeBoneName("cholsterback");
    std::printf("  %zu glider models, %zu on the back\n", loaded().gliders.size(), back);
    CHECK(loaded().gliders.size() >= 152);
    CHECK(back >= 100);
}

CM_TEST(more_skins_dat, doors_have_dyes_of_their_own) {
    loaded();
    size_t dyed = 0;
    for (const MoreSkin& s : loaded().list)
        if (s.kind == MoreKind::Door) dyed += s.dyes[0].color != 0;
    CHECK(dyed >= 1);
}
