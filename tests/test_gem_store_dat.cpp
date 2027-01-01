/// @file
/// @brief Real-data checks for the Gem Store (castlemist/format/gem_store.h): how many offers there
///        are, that packages join up, and some that everybody can look up.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/gem_store.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::gems;

namespace {

struct Loaded {
    GemStore got;
    Names names;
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
        l.got = load_gem_store([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long read = ms();
        l.names = name_gem_store(l.got, cmap::text_source_of(dat));
        std::printf("  read in %lld ms, named in %lld ms\n", read, ms() - read);
        return l;
    }();
    if (all.got.offers.empty() && all.got.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

template <class Fn>
size_t many(const Fn& is) {
    return static_cast<size_t>(std::ranges::count_if(loaded().got.offers, is));
}
const Offer& offer(uint32_t item) {
    static const Offer none;
    const uint32_t at = loaded().got.find_item(item);
    CHECK(at != kNone);
    return at == kNone ? none : loaded().got.offers[at];
}
const std::string& name(uint32_t item) { return loaded().names.offers.at(loaded().got.find_item(item)).text; }

} // namespace

CM_TEST(gem_store_dat, every_entry_becomes_an_offer) {
    const GemStore& g = loaded().got;
    std::printf("  %zu entries, %zu offers, %zu things\n", g.entries, g.offers.size(), g.things.size());
    CHECK(g.entries >= 3162 + 669 + 74 + 10);
    CHECK(many([](const Offer& o) { return o.kind == Offer::Kind::Item; }) >= 1699);
    CHECK(many([](const Offer& o) { return o.kind == Offer::Kind::Package; }) >= 375);
    CHECK(many([](const Offer& o) { return o.kind == Offer::Kind::Story; }) >= 37);
    CHECK(many([](const Offer& o) { return o.shops == (kMainShop | kOtherShop); }) >= 1700);
    CHECK_EQ(many([](const Offer& o) { return o.shops == 0; }), 0u);
    CHECK(std::ranges::all_of(g.offers, [](const Offer& o) { return o.kind != Offer::Kind::Item || (o.id && o.thing != kNone); }));
}

CM_TEST(gem_store_dat, packages_have_all_their_parts) {
    const GemStore& g = loaded().got;
    for (const Offer& o : g.offers) {
        if (o.kind != Offer::Kind::Package) continue;
        CHECK(!o.parts.empty());
        for (const Many& m : o.parts) {
            CHECK(g.offers[m.at].kind != Offer::Kind::Package);
            CHECK(!g.offers[m.at].packages.empty());
        }
    }
}

CM_TEST(gem_store_dat, groups_hold_what_they_say) {
    std::array<size_t, kGroups> n{};
    for (const Offer& o : loaded().got.offers) ++n[static_cast<size_t>(o.group)];
    for (size_t i = 0; i < kGroups; ++i) std::printf("  %-10s %zu\n", group_key(static_cast<Group>(i)), n[i]);
    const auto at_least = [&](Group g, size_t least) { CHECK(n[static_cast<size_t>(g)] >= least); };
    at_least(Group::Outfits, 111), at_least(Group::Armor, 296), at_least(Group::Backs, 135), at_least(Group::Weapons, 143);
    at_least(Group::Gliders, 113), at_least(Group::Mounts, 216), at_least(Group::Minis, 106), at_least(Group::Toys, 79);
    at_least(Group::Tools, 125), at_least(Group::Finishers, 45), at_least(Group::MailCarriers, 13), at_least(Group::Emotes, 8);
    at_least(Group::Home, 25), at_least(Group::Boosts, 18), at_least(Group::Services, 39), at_least(Group::Upgrades, 20);
}

CM_TEST(gem_store_dat, known_ones_are_what_they_are) {
    const GemStore& g = loaded().got;
    CHECK(offer(19980).group == Group::Supplies);
    const Offer& helm = offer(89104);
    CHECK(helm.group == Group::Armor);
    CHECK(helm.headline_text != 0);
    CHECK(g.things[g.things[helm.thing].opens].kind == Thing::Kind::Skin);
    CHECK_EQ(g.worn_skins(helm).size(), 1u);
    CHECK(offer(103707).group == Group::Outfits);
    CHECK(g.outfit(offer(103707)) != kNone);
    CHECK(offer(80725).group == Group::Gliders);
    // Six pieces of light armor in one box.
    CHECK(offer(63909).group == Group::Armor);
    CHECK_EQ(g.worn_skins(offer(63909)).size(), 6u);
    CHECK(offer(98914).group == Group::Mounts);
    CHECK(g.things[offer(98914).thing].inside.size() >= 5);
    size_t licences = 0, boxes = 0, worn = 0;
    for (const Offer& o : g.offers) {
        if (o.thing == kNone) continue;
        const Thing& t = g.things[o.thing];
        licences += o.group == Group::Mounts && t.some && !t.inside.empty();
        boxes += !t.some && !t.inside.empty();
        worn += !g.worn_skins(o).empty();
        if (o.group == Group::Outfits && t.opens != kNone) CHECK(g.things[t.opens].kind == Thing::Kind::Outfit);
    }
    std::printf("  %zu mount licences and choices, %zu boxes, %zu to wear\n", licences, boxes, worn);
    CHECK(licences >= 40);
    CHECK(boxes >= 130);
    CHECK(worn >= 400);
}

CM_TEST(gem_store_dat, open_names_read) {
    const Loaded& l = loaded();
    size_t open = 0, locked = 0;
    for (const Name& n : l.names.offers) open += !n.text.empty(), locked += n.locked != 0;
    std::printf("  %zu open names, %zu locked, %zu offers\n", open, locked, l.names.offers.size());
    CHECK(open * 10 >= l.names.offers.size() * 9);
    CHECK_EQ(name(19980), "Black Lion Chest Key");
    CHECK_EQ(name(89104), "Raven Helm Skin");
}
