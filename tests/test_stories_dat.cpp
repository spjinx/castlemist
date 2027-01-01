/// @file
/// @brief Real-data checks for the stories (castlemist/format/stories.h): how many there are, that every
///        list joins up, and some that everybody can look up.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/stories.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::story;

namespace {

struct Loaded {
    Stories got;
    Texts texts;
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
        l.got = load_stories([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long read = ms();
        l.texts = read_texts(l.got, cmap::text_source_of(dat));
        std::printf("  read in %lld ms, texts in %lld ms\n", read, ms() - read);
        return l;
    }();
    if (all.got.quests.empty() && all.got.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}
template <class Fn>
size_t quests(const Fn& is) {
    return static_cast<size_t>(std::ranges::count_if(loaded().got.quests, is));
}
template <class Fn>
size_t with_map(const Fn& is) {
    const Stories& a = loaded().got;
    return quests([&](const Quest& q) { return std::ranges::any_of(q.own_maps, [&](uint32_t m) { return is(a.maps[m]); }); });
}
std::string name(uint32_t quest) {
    const Loaded& l = loaded();
    const uint32_t at = l.got.find_quest(quest);
    return at == kNone ? "" : shown_name(l.texts.quests[at]);
}

} // namespace

CM_TEST(stories_dat, has_every_one_with_its_parts) {
    const Stories& a = loaded().got;
    CHECK(a.seasons.size() >= 13);
    CHECK(a.stories.size() >= 174);
    CHECK(a.quests.size() >= 767);
    CHECK(std::ranges::count_if(a.stories, [](const Story& s) { return s.season != kNone; }) >= 148);
    size_t steps = 0, goals = 0;
    for (const Quest& q : a.quests) {
        steps += q.steps.size();
        for (const Step& s : q.steps) goals += s.goals.size();
    }
    CHECK(steps >= 1492);
    CHECK(goals >= 8098);
    CHECK(quests([](const Quest& q) { return q.stage != 0; }) >= 639);
    CHECK(std::ranges::all_of(a.quests, [](const Quest& q) { return q.id && (q.story != kNone); }));
}

CM_TEST(stories_dat, quests_have_maps_scenes_and_lines) {
    const Stories& a = loaded().got;
    CHECK(quests([&](const Quest& q) { return a.main_map(q) != kNone; }) >= 730);
    CHECK(quests([&](const Quest& q) { return a.picture_of(q) != 0; }) >= 700);
    CHECK(with_map([](const Map& m) { return !m.scenes.empty(); }) >= 310);
    CHECK(with_map([](const Map& m) { return !m.cutscenes.empty(); }) >= 36);
    CHECK(with_map([](const Map& m) { return !m.spoken.empty(); }) >= 220);
    CHECK(quests([](const Quest& q) { return !q.letters.empty(); }) >= 100);
    CHECK(std::ranges::count_if(a.maps, [](const Map& m) { return m.quests.size() == 1; }) >= 700);
}

CM_TEST(stories_dat, the_orders_tell_who_plays_what) {
    const Stories& a = loaded().got;
    const auto choice = [&](uint32_t id) { return a.quests.at(a.find_quest(id)).choice; };
    // Known from the game: each order has its own quests before the battle of Claw Island.
    CHECK(choice(102) == Choice::Vigil);
    CHECK(choice(105) == Choice::Whispers);
    CHECK(choice(289) == Choice::Priory);
    CHECK(choice(274) == Choice::Quaggan);
}

CM_TEST(stories_dat, some_that_everybody_can_look_up) {
    const Loaded& l = loaded();
    const auto open = [](const std::string& s) { return !s.empty(); };
    for (const Season& s : l.got.seasons) CHECK(open(l.texts.text(s.name_text)));
    // The first of Living World Season 2, by the web API: story 11, level 80, for everyone.
    const Story& gates = l.got.stories.at(l.got.find_story(11));
    CHECK_EQ(l.texts.text(gates.name_text), "1. Gates of Maguuma");
    CHECK_EQ(l.texts.text(l.got.seasons.at(gates.season).name_text), "Living World Season 2");
    CHECK_EQ(gates.level, 80u);
    CHECK_EQ(gates.race, kEveryRace);
    CHECK_EQ(l.got.seasons[gates.season].api_id, "A515A1D3-4BD7-4594-AE30-2C5D05FF5960");
    CHECK_EQ(name(102), "Ever Vigilant");
    CHECK_EQ(name(105), "Whispers of Vengeance");
    CHECK(std::ranges::count_if(l.texts.quests, [](const QuestName& n) { return !n.text.empty(); }) >= 480);
}
