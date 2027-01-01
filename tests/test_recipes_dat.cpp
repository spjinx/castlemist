/// @file
/// @brief Real-data checks for the recipes (castlemist/format/recipes.h): how many there are, some
///        that everybody knows, and that each tree ends.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-30; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/recipes.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::recipes;

namespace {

struct Loaded {
    Recipes all;
    std::vector<collect::Name> names;
    std::array<size_t, 4> looked{}, textures{};   // by kind: some of the pictures, and those that are one
};

std::vector<uint8_t> bytes_of(Gw2Dat& dat, uint32_t file) {
    const uint32_t base = get_by_base_id(dat, file);
    if (!base || base > dat.mft_data_list.size()) return {};
    const MftData& e = dat.mft_data_list[base - 1];
    return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
}

const Loaded& loaded() {
    static const Loaded got = [] {
        const char* path = std::getenv("GW2_TEST_DAT");
        Loaded l;
        if (test::gate_data_free() || !path || !std::filesystem::exists(path)) return l;
        Gw2Dat dat;
        load_dat_file(dat, path);
        const auto start = std::chrono::steady_clock::now();
        const auto ms = [&] {
            return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        };
        l.all = load_recipes([&](uint32_t file) { return bytes_of(dat, file); });
        const long long read = ms();
        l.names = name_things(l.all.things(), cmap::text_source_of(dat));
        std::printf("  read in %lld ms, named in %lld ms\n", read, ms() - read);
        std::array<size_t, 4> seen{};
        for (const Thing& t : l.all.things()) {
            const auto kind = static_cast<size_t>(t.key.kind);
            if (!t.icon || seen[kind]++ % (t.key.kind == Kind::Item ? 20 : 10)) continue;
            const std::vector<uint8_t> b = bytes_of(dat, t.icon);
            ++l.looked[kind];
            l.textures[kind] += b.size() > 4 && b[0] == 'A' && b[1] == 'T';   // ATEX, ATEU, ...
        }
        return l;
    }();
    if (got.all.list().empty() && got.all.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return got;
}

std::string name(Key key) {
    const Thing* t = loaded().all.thing(key);
    return t ? collect::shown_name(loaded().names[static_cast<size_t>(t - loaded().all.things().data())]) : "nothing";
}
std::string text(const std::vector<Amount>& list) {
    std::string out;
    for (const Amount& a : list) out += std::to_string(a.count) + " " + name(a.what) + ", ";
    return out;
}
const Recipe& one(uint32_t id) {
    static const Recipe none;
    const int at = loaded().all.find(id);
    return at < 0 ? none : loaded().all.list()[static_cast<size_t>(at)];
}

} // namespace

CM_TEST(recipes_dat, has_them_all) {
    const Recipes& all = loaded().all;
    std::array<size_t, kCrafts> crafts{};
    size_t by_itself = 0, sheets = 0, taught = 0, decorations = 0, currencies = 0, guild = 0, pictures = 0;
    for (const Recipe& r : all.list()) {
        for (size_t c = 0; c < kCrafts; ++c) crafts[c] += r.crafts >> c & 1;
        by_itself += r.by_itself;
        sheets += r.from_item;
        taught += !r.sheets.empty();
        decorations += r.makes.what.kind == Kind::Decoration;
        guild += r.upgrade != 0;
        currencies += std::ranges::any_of(r.parts, [](const Amount& a) { return a.what.kind == Kind::Currency; });
        CHECK(r.makes.what.id != 0);
        CHECK(r.makes.count != 0);
        CHECK(all.thing(r.makes.what) != nullptr);
    }
    for (const Thing& t : all.things()) pictures += t.icon != 0;
    std::printf("  %zu recipes, %zu things, %zu with a picture\n", all.list().size(), all.things().size(), pictures);
    CHECK(all.list().size() >= 15625);
    CHECK(by_itself >= 2350);
    CHECK(sheets >= 6479);
    CHECK(taught >= 6433);
    CHECK(decorations >= 1290);
    CHECK(guild >= 920);
    CHECK(currencies >= 539);
    CHECK(pictures * 100 >= all.things().size() * 98);
    constexpr std::array<size_t, kCrafts> kAtLeast = {2057, 802, 1713, 2379, 679, 2047, 2047, 2653, 1129, 1270};
    for (size_t c = 0; c < kCrafts; ++c) CHECK(crafts[c] >= kAtLeast[c]);
}

CM_TEST(recipes_dat, the_pictures_are_pictures) {
    for (size_t k = 0; k < 4; ++k) {
        std::printf("  %s: %zu of %zu\n", kind_word(static_cast<Kind>(k)), loaded().textures[k], loaded().looked[k]);
        CHECK(loaded().looked[k] > 0);
        CHECK_EQ(loaded().textures[k], loaded().looked[k]);
    }
}

CM_TEST(recipes_dat, a_gift_of_metal) {
    loaded();
    const Recipe& r = one(6074);
    CHECK_EQ(name(r.makes.what), "Gift of Metal");
    CHECK_EQ(crafts_text(r), "Weaponsmith");
    CHECK_EQ(r.rating, 400u);
    CHECK_EQ(text(r.parts), "250 Orichalcum Ingot, 250 Mithril Ingot, 250 Darksteel Ingot, 250 Platinum Ingot, ");
    CHECK(r.from_item);
    CHECK(!r.sheets.empty());
    CHECK_EQ(text(one(15).parts), "2 Copper Ore, ");
    CHECK(one(15).by_itself);
    const std::vector<uint32_t> ore = loaded().all.using_it({Kind::Item, 19697});   // copper ore
    CHECK(std::ranges::any_of(ore, [](uint32_t i) { return loaded().all.list()[i].id == 15; }));
}

CM_TEST(recipes_dat, every_tree_ends) {
    const Recipes& all = loaded().all;
    size_t most = 0, circles = 0;
    uint32_t biggest = 0;
    for (uint32_t i = 0; i < all.list().size(); ++i) {
        Tree t(all, i);
        CHECK(t.open_all());
        if (t.rows().size() > most) most = t.rows().size(), biggest = all.list()[i].id;
        const RawMaterials raw = raw_materials(all, i);
        circles += raw.circle;
        CHECK(raw.list.empty() == all.list()[i].parts.empty());
    }
    std::printf("  the biggest tree has %zu rows (recipe %u), %zu with a circle\n", most, biggest, circles);
}
