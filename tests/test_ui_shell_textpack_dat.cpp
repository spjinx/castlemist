/// @file
/// @brief Real-data checks for the TextPack browser (castlemist/ui/shell_textpack.h)
///        on the three files it shows: the variant table (file 198298), the voice
///        table (198300) and the manifest (110865).
///
/// They print how many lines resolve a speaker and how many resolve a sound. The
/// checks are what every archive revision must keep, not this revision's counts.
/// Needs GW2_TEST_DAT only; skips without it.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/core/packfile.h"
#include "castlemist/format/text_variants.h"
#include "castlemist/ui/shell_textpack.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;

namespace {

constexpr uint32_t kVariantsFile = 198298;
constexpr uint32_t kVoicesFile = 198300;

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

std::vector<uint8_t> file_bytes(Gw2Dat& dat, uint32_t file_id, const char* type) {
    return castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, file_id, type));
}

bool never() { return false; }

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::string narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += c < 128 ? static_cast<char>(c) : '?';
    return s;
}

/// Opens @p file_id, prints its counts (every @p stride-th line's bank is read) and
/// the first rows, and checks what must hold.
shell::PackCounts report(shell::PackBrowser& b, const char* what, uint32_t file_id, const char* type, size_t stride) {
    Gw2Dat& dat = shared_dat();
    const std::vector<uint8_t> bytes = file_bytes(dat, file_id, type);
    auto t0 = std::chrono::steady_clock::now();
    b.open(bytes, dat.file_info.file_path, never);
    const double open_ms = ms_since(t0);
    t0 = std::chrono::steady_clock::now();
    shell::PackPage p = b.page({}, never);
    const double page_ms = ms_since(t0);
    // Before the speakers are read the page says so, and guesses none.
    CHECK_FALSE(b.speakers_ready());
    for (const shell::PackRow& r : p.rows) CHECK_EQ(r.speaker, std::string("Loading..."));
    t0 = std::chrono::steady_clock::now();
    b.load_speakers(never);
    const double speakers_ms = ms_since(t0);
    CHECK(b.speakers_ready());
    p = b.page({}, never);
    t0 = std::chrono::steady_clock::now();
    const shell::PackCounts c = b.count(stride, never);
    const double count_ms = ms_since(t0);
    std::printf("[textpack] %s (file %u): %zu lines over %zu text ids\n", what, file_id, c.lines, c.texts);
    std::printf("[textpack]   speaker known: %zu (player %zu, object %zu, creature %zu, a scene's name only %zu); "
                "not known but in a line group: %zu; nothing linked: %zu\n",
                c.speaker, c.player, c.object, c.creature - c.player - c.object, c.speaker - c.creature, c.grouped,
                c.lines - c.speaker - c.grouped);
    std::printf("[textpack]   of the known: the player %zu, a name that reads %zu, an encrypted name %zu, "
                "only a number %zu; rows that show who speaks: %zu\n",
                c.player, c.name_reads, c.name_locked, c.number_only, c.shown);
    std::printf("[textpack]   of the not known: voice role told %zu (race and sex told %zu), more than one name %zu\n",
                c.voice, c.described, c.several);
    std::printf("[textpack]   voice id: %zu; sound file in the archive: %zu\n", c.voiced, c.banked);
    std::printf("[textpack]   banks read for every %zu-th line: %zu lines -> %zu play, %zu encrypted, %zu no sound "
                "(%zu no sound file, %zu not in its sound file)\n",
                stride, c.checked, c.playable, c.locked, c.absent, c.no_bank, c.not_in_bank);
    std::printf("[textpack]   open %.0f ms, first page %.0f ms, speakers %.0f ms, count %.0f ms\n", open_ms, page_ms,
                speakers_ms, count_ms);
    size_t encrypted = 0, plays = 0;
    for (size_t i = 0; i < p.rows.size(); ++i) {
        const shell::PackRow& r = p.rows[i];
        if (r.line == L"Text is encrypted") {
            ++encrypted;
            CHECK(r.dim);   // encrypted text is marked, never shown as text
        }
        if (r.enabled) ++plays;
        CHECK_EQ(r.enabled, r.reason.empty());
        CHECK_FALSE(r.speaker.empty());
        if (i < 8)
            std::printf("[textpack]     %u  voice %u  [%s]  %s  |  %s\n", r.id, r.voice, r.action.c_str(),
                        r.speaker.c_str(), narrow(r.line).c_str());
    }
    std::printf("[textpack]   first page: %zu rows, %zu encrypted, %zu play\n", p.rows.size(), encrypted, plays);
    CHECK_EQ(p.rows.size(), shell::kPackPage);
    CHECK(p.languages.size() >= 1);
    CHECK(c.lines > 0);
    CHECK_EQ(c.voiced, c.lines);       // every line of both tables has a voice id
    CHECK(c.banked > c.lines / 2);     // and most have a sound file
    CHECK(c.playable > 0);
    CHECK(c.speaker > 0);
    CHECK(c.speaker <= c.lines);
    CHECK(c.voice <= c.grouped);
    CHECK(c.described <= c.voice);
    // A line that plays decodes to sound, whatever its text.
    for (const shell::PackRow& r : p.rows) {
        if (!r.enabled) continue;
        castlemist::snd::Pcm pcm;
        CHECK(b.decode(r.voice, pcm));
        CHECK(pcm.seconds() > 0.0);
        std::printf("[textpack]   voice %u of text %u decodes: %.2f s (%s)\n", r.voice, r.id, pcm.seconds(),
                    narrow(r.line).c_str());
        break;
    }
    // Go to the last id of the page: it is found where it stands.
    shell::PackRequest go;
    go.target = std::to_string(p.rows.back().id);
    const shell::PackPage at = b.page(go, never);
    CHECK(at.note.empty() || at.note.find("English") != std::string::npos);
    CHECK(!at.rows.empty() && at.rows[0].id == p.rows.back().id);
    // Lines by who says them: a search finds speakers too. Printed to be read.
    for (const wchar_t* who : {L"Creature ", L"Object ", L"Player character"}) {
        shell::PackRequest find;
        find.search = who;
        const shell::PackPage hits = b.page(find, never);
        std::printf("[textpack]   search \"%s\": %zu lines\n", narrow(who).c_str(), hits.total);
        size_t shown = 0;
        for (const shell::PackRow& r : hits.rows) {
            if (r.dim && shown >= 2) continue;   // prefer lines whose text reads
            if (shown++ >= 5) break;
            std::printf("[textpack]     %u  voice %u  [%s]  %s  |  %s\n", r.id, r.voice, r.action.c_str(),
                        r.speaker.c_str(), narrow(r.line).substr(0, 90).c_str());
        }
    }
    return c;
}

} // namespace

CM_TEST(ui_shell_textpack_dat, the_variant_table_names_speakers_and_sounds) {
    shell::PackBrowser b;
    const shell::PackCounts c = report(b, "txtV variants", kVariantsFile, "txtV", 16);
    CHECK(c.lines >= c.texts);
}

CM_TEST(ui_shell_textpack_dat, the_voice_table_plays_lines_whose_text_is_encrypted) {
    shell::PackBrowser b;
    const shell::PackCounts c = report(b, "txtv voices", kVoicesFile, "txtv", 64);
    CHECK_EQ(c.lines, c.texts);   // one voice per line
    // An encrypted line that plays: the point of the view.
    size_t found = 0;
    shell::PackRequest r;
    for (r.start = 0; r.start < 2000 && !found; r.start += shell::kPackPage)
        for (const shell::PackRow& row : b.page(r, never).rows)
            if (row.line == L"Text is encrypted" && row.enabled) ++found;
    std::printf("[textpack]   encrypted lines that play on the first page that has one: %zu\n", found);
    CHECK(found > 0);
}

CM_TEST(ui_shell_textpack_dat, the_manifest_pages_searches_and_goes_to_an_id) {
    Gw2Dat& dat = shared_dat();
    shell::PackBrowser b;
    auto t0 = std::chrono::steady_clock::now();
    b.open(file_bytes(dat, shell::kTextManifestFile, "txtm"), dat.file_info.file_path, never);
    shell::PackPage p = b.page({}, never);
    std::printf("[textpack] txtm manifest: %zu languages, %zu text ids in the first; open and first page %.0f ms\n",
                p.languages.size(), p.total, ms_since(t0));
    CHECK(p.manifest);
    CHECK(p.languages.size() >= 4);
    CHECK(p.total > 1000000);
    CHECK_EQ(p.rows.size(), shell::kPackPage);
    size_t encrypted = 0, text = 0, other = 0;
    for (const shell::PackRow& r : p.rows) {
        if (r.line == L"Text is encrypted") ++encrypted;
        else if (!r.dim) ++text;
        else ++other;
        CHECK(r.enabled);   // every id of the first block has its text file
    }
    std::printf("[textpack]   ids 0-99: %zu encrypted, %zu readable, %zu empty\n", encrypted, text, other);
    CHECK(encrypted > 0);
    CHECK(text > 0);
    for (const shell::PackRow& r : p.rows)
        if (!r.dim) {
            std::printf("[textpack]   first readable: %u  %s\n", r.id, narrow(r.line).c_str());
            break;
        }

    shell::PackRequest go;
    go.target = "700000";
    p = b.page(go, never);
    CHECK_EQ(p.start, size_t{700000});
    CHECK(!p.rows.empty() && p.rows[0].id == 700000u);
    go.target = std::to_string(p.total);
    p = b.page(go, never);
    CHECK_FALSE(p.note.empty());
    go.target.clear();
    p = b.page(go, never);

    // A search over every id of the language: each hit holds the word.
    shell::PackRequest find;
    find.search = L"karma";
    t0 = std::chrono::steady_clock::now();
    p = b.page(find, never);
    std::printf("[textpack]   search \"karma\": %zu of %zu ids, %.0f ms\n", p.total, p.all, ms_since(t0));
    CHECK(p.searched);
    CHECK(p.total > 0);
    CHECK(p.total < p.all);
    for (const shell::PackRow& r : p.rows) CHECK(shell::pack_matches(r.line, L"karma"));

    // Another language has its own files.
    shell::PackRequest lang;
    lang.language = 1;
    const shell::PackPage q = b.page(lang, never);
    CHECK_EQ(q.language, 1);
    CHECK(!q.rows.empty());
    std::printf("[textpack]   language 2 is %s: %zu text ids\n", narrow(q.languages[1]).c_str(), q.total);
}

// The player's lines of the voice table come once per race and sex (the type 175
// script slots). A check that could fail: every one of the ten must be there, in
// numbers of one size, and no line may be the player's in two of them.
CM_TEST(ui_shell_textpack_dat, the_players_lines_come_in_all_five_races_and_both_sexes) {
    Gw2Dat& dat = shared_dat();
    shell::PackBrowser b;
    b.open(file_bytes(dat, kVoicesFile, "txtv"), dat.file_info.file_path, never);
    b.load_speakers(never);
    const shell::PackCounts c = b.count(0, never);
    size_t least = SIZE_MAX, most = 0, sum = 0;
    for (const wchar_t* race : {L"asura", L"charr", L"human", L"norn", L"sylvari"})
        for (const wchar_t* sex : {L" male)", L" female)"}) {
            shell::PackRequest find;
            find.search = std::wstring(L"Player character (") + race + sex;
            const shell::PackPage hits = b.page(find, never);
            size_t named = 0;
            for (const shell::PackRow& r : hits.rows)
                if (r.speaker == narrow(find.search)) ++named;
            std::printf("[textpack]   \"%s\": %zu lines\n", narrow(find.search).c_str(), hits.total);
            // A search also reads the text: nearly every hit is one by its speaker.
            CHECK(named * 10 >= hits.rows.size() * 9);
            least = std::min(least, hits.total);
            most = std::max(most, hits.total);
            sum += hits.total;
        }
    std::printf("[textpack]   the player's lines: %zu of %zu; by race and sex between %zu and %zu\n", c.player, c.lines,
                least, most);
    CHECK(least > 1000);
    CHECK(most < least * 2);
    // Each of the player's lines has one race and sex (a few have a role that tells none).
    CHECK(sum <= c.player + c.player / 100);
    CHECK(sum >= c.player - c.player / 20);
}

// Why a variant voice can have a sound file with no sound in it: a line of the
// player's has ten voice ids (a pair per race), and a line only one race says was
// recorded for that pair alone. A check that could fail: where exactly two of the ten
// have a sound, they are a pair (2k, 2k+1), never two halves of different pairs.
CM_TEST(ui_shell_textpack_dat, a_one_race_line_has_sounds_for_one_pair_of_its_ten_voices) {
    Gw2Dat& dat = shared_dat();
    const std::vector<uint8_t> bytes = file_bytes(dat, kVariantsFile, "txtV");
    std::vector<castlemist::txtvari::VariantRecord> records;
    const bool read = castlemist::txtvari::read(bytes, records);
    CHECK(read);
    if (!read) return;
    shell::PackBrowser b;
    b.open(bytes, dat.file_info.file_path, never);
    size_t ten = 0, all = 0, none = 0, pair = 0, split = 0, other = 0, empty_slot = 0;
    for (const auto& r : records) {
        if (r.count != 10 || castlemist::txtvari::variant_id(bytes, r, 0) == castlemist::txtvari::variant_id(bytes, r, 2))
            continue;   // a two-voice record repeats its pair five times
        if (++ten > 60) break;
        int have[10], n = 0;
        for (uint32_t k = 0; k < 10; ++k) {
            const shell::PackVoice v = b.voice_state(castlemist::txtvari::variant_id(bytes, r, k));
            if (v == shell::PackVoice::Play || v == shell::PackVoice::Locked) have[n++] = int(k);
            else if (v == shell::PackVoice::NotInBank) ++empty_slot;
        }
        if (n == 10) ++all;
        else if (n == 0) ++none;
        else if (n == 2 && have[0] % 2 == 0 && have[1] == have[0] + 1) ++pair;
        else if (n == 2) ++split;
        else ++other;
    }
    std::printf("[textpack] txtV: of the first %zu ten-voice lines, %zu have all ten sounds, %zu one race's pair, "
                "%zu two of different pairs, %zu none, %zu something else; %zu voices have a sound file without them\n",
                ten > 60 ? size_t{60} : ten, all, pair, split, none, other, empty_slot);
    CHECK(pair > 0);
    CHECK_EQ(split, size_t{0});
}

// Named speakers without any string key: a floor, the sum of the parts, the "known
// only" list, a whole-number voice search, and one name every archive should keep.
CM_TEST(ui_shell_textpack_dat, named_speakers_have_a_floor_and_the_known_list_matches_the_count) {
    Gw2Dat& dat = shared_dat();
    shell::PackBrowser b;
    b.open(file_bytes(dat, kVoicesFile, "txtv"), dat.file_info.file_path, never);
    b.load_speakers(never);
    const shell::PackCounts c = b.count(0, never);
    std::printf("[textpack] txtv: known %zu = the player %zu + a name that reads %zu + an encrypted name %zu + "
                "only a number %zu; rows that show who speaks %zu\n",
                c.speaker, c.player, c.name_reads, c.name_locked, c.number_only, c.shown);
    CHECK_EQ(c.player + c.name_reads + c.name_locked + c.number_only, c.speaker);
    CHECK_EQ(c.player + c.name_reads + c.number_only, c.shown);
    shell::PackRequest known;
    known.known_only = true;
    shell::PackPage p = b.page(known, never);
    CHECK(p.known_only);
    CHECK_EQ(p.total, c.shown);
    CHECK_EQ(p.known, c.shown);
    for (const shell::PackRow& r : p.rows) CHECK_FALSE(r.speaker_dim);
    std::printf("[textpack]   \"%s\": %zu lines\n", shell::pack_known_label(p).c_str(), p.total);
// Names that read with no key at all: few, never none.
    CHECK(c.name_reads >= 20);
    CHECK(c.name_locked > c.name_reads);   // most linked names are encrypted
    // One name that needs no key, on the lines a script gives it.
    shell::PackRequest who;
    who.search = L"Copper-Fed Salvage-o-Matic";
    p = b.page(who, never);
    size_t named = 0;
    for (const shell::PackRow& r : p.rows)
        if (r.speaker == "Copper-Fed Salvage-o-Matic" && !r.speaker_dim) ++named;
    std::printf("[textpack]   lines of the one known name: %zu of %zu hits\n", named, p.total);
    CHECK(named > 0);
    // "voice N" is the whole number: take a voice off an unnamed row and search for it.
    p = b.page({}, never);
    std::string voice;
    for (size_t start = 0; voice.empty() && start < 5000; start += shell::kPackPage) {
        shell::PackRequest at;
        at.start = start;
        for (const shell::PackRow& r : b.page(at, never).rows) {
            const size_t v = r.speaker.rfind("voice ");
            if (r.speaker.rfind("Speaker not named (", 0) == 0 && v != std::string::npos && r.speaker.back() == ')') {
                voice = r.speaker.substr(v, r.speaker.size() - v - 1);   // "voice 123"
                break;
            }
        }
    }
    CHECK_FALSE(voice.empty());
    if (voice.empty()) return;
    shell::PackRequest by;
    by.search = std::wstring(voice.begin(), voice.end());
    p = b.page(by, never);
    std::printf("[textpack]   search \"%s\": %zu lines\n", voice.c_str(), p.total);
    CHECK(p.total > 0);
    for (const shell::PackRow& r : p.rows) {
        const size_t v = r.speaker.rfind("voice ");
        // A row that names its voice names this one, to the last digit.
        if (v != std::string::npos) CHECK_EQ(r.speaker.substr(v), voice + ")");
    }
}
