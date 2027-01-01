/// @file
/// @brief Real-data checks for the achievements (castlemist/format/achievements.h): how many there
///        are, that every list joins up, and one that everybody can look up.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/achievements.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::achieve;

namespace {

struct Loaded {
    Achievements got;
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
        l.got = load_achievements([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long read = ms();
        l.names = name_achievements(l.got, cmap::text_source_of(dat));
        std::printf("  read in %lld ms, named in %lld ms\n", read, ms() - read);
        return l;
    }();
    if (all.got.list.empty() && all.got.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

template <class Fn>
size_t many(const Fn& is) {
    return static_cast<size_t>(std::ranges::count_if(loaded().got.list, is));
}
size_t open_names(const std::vector<Name>& names) {
    return static_cast<size_t>(std::ranges::count_if(names, [](const Name& n) { return !n.text.empty(); }));
}

} // namespace

CM_TEST(achievements_dat, has_every_one_with_its_parts) {
    const Achievements& a = loaded().got;
    CHECK(a.list.size() >= 10112);
    CHECK(a.titles.size() >= 658);
    CHECK(a.groups.size() >= 28);
    CHECK(a.regions.size() >= 8);
    CHECK(a.points.size() >= 958);
    CHECK(std::ranges::all_of(a.list, [](const Achievement& x) { return x.id != 0; }));
    CHECK(many([](const Achievement& x) { return !x.steps.empty(); }) >= 2700);
    CHECK(many([](const Achievement& x) { return x.daily(); }) >= 1491);
    CHECK(many([](const Achievement& x) { return x.weekly(); }) >= 101);
    CHECK(many([](const Achievement& x) { return x.repeats; }) >= 231);
    CHECK(many([](const Achievement& x) { return x.point != kNone; }) >= 918);
    CHECK(many([](const Achievement& x) { return x.before != kNone; }) >= 726);
    CHECK(many([](const Achievement& x) { return static_cast<bool>(x.daily_extra); }) >= 654);
}

CM_TEST(achievements_dat, most_are_in_a_category) {
    const Achievements& a = loaded().got;
    const size_t loose = many([](const Achievement& x) { return x.categories.empty(); });
    std::printf("  %zu achievements in %zu categories, %zu in none\n", a.list.size(), a.categories.size(), loose);
    CHECK(loose * 5 < a.list.size());
    CHECK(std::ranges::count_if(a.categories, [](const Category& c) { return c.group != kNone; }) >= 366);
}

CM_TEST(achievements_dat, masteries_have_levels_and_places) {
    const Achievements& a = loaded().got;
    CHECK(std::ranges::count_if(a.masteries, [](const Mastery& m) { return !m.levels.empty(); }) >= 42);
    CHECK(std::ranges::count_if(a.points, [](const MasteryPoint& p) { return p.on_map && p.map; }) >= 300);
    // Its first level costs 1 point and 508,000 experience, as the web API says.
    const auto exalted = std::ranges::find(a.masteries, 1u, &Mastery::id);
    CHECK(exalted != a.masteries.end());
    CHECK(exalted->levels.size() >= 2);
    CHECK_EQ(exalted->levels[0].points, 1u);
    CHECK_EQ(exalted->levels[0].experience, 508000u);
    CHECK_EQ(exalted->levels[1].points, 2u);
    CHECK_EQ(exalted->levels[1].experience, 1016000u);
}

CM_TEST(achievements_dat, open_names_read) {
    const Loaded& l = loaded();
    CHECK(open_names(l.names.list) >= 790);
    CHECK(open_names(l.names.titles) >= 620);
    CHECK(open_names(l.names.regions) >= 8);
    CHECK(std::ranges::all_of(l.got.regions, [](const MasteryRegion& r) { return r.icon != 0; }));
    const uint32_t at = l.got.find(8660);
    CHECK(at != kNone);
    CHECK_EQ(l.names.list[at].text, "Commander of Fools");
    CHECK(!l.got.list[at].steps.empty());   // other achievements
    CHECK(!l.got.list[at].categories.empty());
}
