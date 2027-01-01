/// @file
/// @brief Real-data checks for the collectibles (castlemist/format/collectibles.h): how many
///        there are, how many have a model and a picture, and some that everybody knows.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/npc/catalogue.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

using namespace castlemist;
using namespace castlemist::collect;

namespace {

struct Loaded {
    Collectibles got;
    std::vector<Name> names;
};

const Loaded& loaded() {
    static const Loaded all = [] {
        const char* path = std::getenv("GW2_TEST_DAT");
        Loaded l;
        if (test::gate_data_free() || !path || !std::filesystem::exists(path)) return l;
        Gw2Dat dat;
        load_dat_file(dat, path);
        const auto start = std::chrono::steady_clock::now();
        const auto ms = [&] {
            return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        };
        l.got = load_collectibles([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long read = ms();
        l.names = name_collectibles(l.got.list, cmap::text_source_of(dat));
        std::printf("  read in %lld ms, named in %lld ms\n", read, ms() - read);
        return l;
    }();
    if (all.got.list.empty() && all.got.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

const Collectible* find(Kind kind, uint32_t id) {
    for (const Collectible& c : loaded().got.list)
        if (c.kind == kind && c.id == id) return &c;
    return nullptr;
}

} // namespace

CM_TEST(collectibles_dat, has_every_one_with_its_model_and_picture) {
    loaded();
    struct Count {
        size_t all = 0, model = 0, icon = 0, link = 0;
    };
    std::array<Count, kKinds> n;
    for (const Collectible& c : loaded().got.list) {
        Count& k = n[static_cast<size_t>(c.kind)];
        ++k.all;
        k.model += !c.models.empty(), k.icon += c.icon != 0, k.link += !c.link().empty();
    }
    const auto at_least = [&](Kind kind, size_t all, size_t model, size_t icon) {
        const Count& k = n[static_cast<size_t>(kind)];
        CHECK(k.all >= all);
        CHECK(k.model >= model);
        CHECK(k.icon >= icon);
    };
    at_least(Kind::Mount, 869, 868, 825);
    at_least(Kind::Mini, 1043, 995, 1041);
    at_least(Kind::Novelty, 389, 388, 293);
    at_least(Kind::Glider, 155, 155, 155);
    at_least(Kind::Outfit, 139, 0, 138);
}

CM_TEST(collectibles_dat, mount_skins_are_on_their_mount) {
    loaded();
    std::map<Mount, size_t> n;
    for (const Collectible& c : loaded().got.list)
        if (c.kind == Kind::Mount) ++n[c.mount()];
    // As many as the web API gives each mount, at least.
    const std::map<Mount, size_t> api = {{Mount::Raptor, 77}, {Mount::Skyscale, 68}, {Mount::Jackal, 66}, {Mount::Griffon, 65}, {Mount::Springer, 59},
                                         {Mount::Warclaw, 58}, {Mount::Skimmer, 49}, {Mount::RollerBeetle, 28}, {Mount::Skiff, 21}, {Mount::SiegeTurtle, 19}};
    for (const auto& [mount, many] : api) CHECK(n[mount] >= many);
    CHECK(n[Mount::Chair] >= 257);
    CHECK(n[Mount::Other] < 80);
    const Collectible* raptor = find(Kind::Mount, 1);
    CHECK(raptor != nullptr);
    if (raptor) CHECK(raptor->mount() == Mount::Raptor);
}

CM_TEST(collectibles_dat, dressed_minis_have_a_look) {
    loaded();
    size_t dressed = 0;
    for (const Collectible& c : loaded().got.list) {
        if (c.no_model != NoModel::Dressed) continue;
        const npc::NpcRecord r = npc::character_looks(c.look);
        if (!r.race.empty() && !r.looks.empty()) ++dressed;
        else std::printf("  mini %u has no look\n", c.id);   // its character is a stand-in
    }
    CHECK(dressed >= 40);
}
