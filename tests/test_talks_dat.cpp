/// @file
/// @brief Real-data checks for the spoken dialogs (castlemist/format/talks.h): that every one reads as
///        docs/research/gw2-dialogs.md says.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-30; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/talks.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

using namespace castlemist;
using namespace castlemist::talk;

namespace {

struct Loaded {
    Talks talks;
    Words words;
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
        l.talks = load_talks([&](uint32_t id) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, id);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long packs = ms();
        l.words = read_words(l.talks, cmap::text_source_of(dat));
        std::printf("  packs in %lld ms, texts in %lld ms\n", packs, ms() - packs);
        return l;
    }();
    if (all.talks.list.empty() && all.talks.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

} // namespace

CM_TEST(talks_dat, every_dialog_reads) {
    const Talks& t = loaded().talks;
    size_t turns = 0, lines = 0, unknown = 0, no_speaker = 0, most = 0, bad_wait = 0;
    std::map<Kind, size_t> kinds;
    for (const Talk& talk : t.list) {
        ++kinds[talk.kind];
        turns += talk.turns.size(), most = std::max(most, talk.turns.size());
        bad_wait += !(talk.again_min >= 0 && talk.again_min <= talk.again_max);
        for (const Turn& turn : talk.turns)
            for (const Line& l : turn) ++lines, unknown += l.text == 0, no_speaker += l.speaker == 0;
    }
    std::printf("  %zu dialogs, %zu turns (most %zu), %zu lines, %zu without a text, %zu without a speaker, %zu speakers\n", t.list.size(), turns, most, lines, unknown,
                no_speaker, t.speakers.size());
    CHECK(t.list.size() >= 29529);
    CHECK(turns >= 72421);
    CHECK(lines >= 159695);
    CHECK(unknown <= 5);
    CHECK_EQ(no_speaker, size_t{0});
    CHECK_EQ(bad_wait, size_t{0});
    CHECK_EQ(kinds[Kind::Other], size_t{0});   // six kinds, as the game names them
    CHECK(kinds[Kind::Story] >= 21823);
}

CM_TEST(talks_dat, a_turn_has_one_kind_of_speaker) {
    const Talks& t = loaded().talks;
    size_t mixed = 0, player = 0, ten = 0;
    for (const Talk& talk : t.list)
        for (const Turn& turn : talk.turns) {
            const auto of_player = static_cast<size_t>(std::ranges::count_if(turn, [&](const Line& l) { return t.speakers[l.speaker].player; }));
            mixed += of_player && of_player != turn.size();
            if (of_player) ++player, ten += turn.size() % 10 == 0;
        }
    std::printf("  %zu turns of the player, %zu in ten voices\n", player, ten);
    CHECK_EQ(mixed, size_t{0});
    CHECK(player >= 7576);
    CHECK(ten * 100 >= player * 95);
}

CM_TEST(talks_dat, what_cannot_be_read_says_so) {
    const Loaded& l = loaded();
    size_t lines = 0, open = 0, locked = 0, named = 0, places = 0, wrong = 0;
    for (const Talk& talk : l.talks.list) {
        const Facts f = facts_of(l.talks, talk, l.words);
        lines += f.lines, open += f.open, locked += f.locked, named += f.named;
        places += !place_of(talk.folder).empty();
        const auto says = script(l.talks, talk, l.words);
        for (const Say& s : says) wrong += s.who.empty() || s.words.empty() == s.why.empty();
        // Each turn with a line has its first row.
        const auto first = static_cast<size_t>(std::ranges::count_if(says, &Say::first));
        wrong += first != static_cast<size_t>(std::ranges::count_if(talk.turns, [](const Turn& t) { return !t.empty(); }));
    }
    std::printf("  %zu lines: %zu open, %zu locked; %zu dialogs with a known speaker, %zu in a known place\n", lines, open, locked, named, places);
    CHECK_EQ(wrong, size_t{0});
    CHECK(lines - open - locked <= 5);
    CHECK(places * 10 >= l.talks.list.size() * 8);
}
