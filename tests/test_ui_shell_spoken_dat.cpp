/// @file
/// @brief The spoken lines (castlemist/ui/shell_spoken.h) on the real archive. Prints counts and
///        times, never a text of the game; the checks are what every game version must keep.
///        Needs GW2_TEST_DAT; with GW2_TEST_INDEX_DB the cutscenes are read too.

#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/shell_spoken.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>

namespace shell = castlemist::ui::shell;

namespace {
using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }
bool never() { return false; }

// The cutscenes of the archive, as the window asks for them; none without a usable index.
std::vector<uint32_t> cutscenes(const char* dat_path) {
    std::vector<uint32_t> out;
    const char* index = std::getenv("GW2_TEST_INDEX_DB");
    if (!index || !std::filesystem::exists(index)) return out;
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    std::string error;
    if (!castlemist::db::open(std::filesystem::path(index).wstring(), error)) return out;
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    if (castlemist::db::usable_for_archive(nullptr))
        for (const uint32_t b : castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000)) {
            const std::vector<uint32_t> f = get_by_file_id(dat, b);
            if (!f.empty()) out.push_back(*std::min_element(f.begin(), f.end()));
        }
    castlemist::db::close();
    return out;
}

bool pump_until(const std::function<bool()>& done, int budget_ms) {
    const auto start = Clock::now();
    while (!done()) {
        if (ms_since(start) > budget_ms) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}
} // namespace

CM_TEST(ui_shell_spoken_dat, every_voiced_line_is_listed_and_the_window_opens_them_from_its_cache) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    const std::vector<uint32_t> files = cutscenes(dat_path);

    auto t0 = Clock::now();
    shell::PackBrowser pack;
    pack.open_all_voices(dat_path, never);
    const shell::SpokenScenes scenes = shell::read_spoken_scenes(pack, files, never);
    auto facts = std::make_shared<shell::SpokenFacts>(shell::spoken_rows(pack, scenes));
    std::fprintf(stderr, "  rows: %zu in %.0f ms, %zu of %zu cutscenes\n", facts->rows.size(), ms_since(t0), scenes.lines.size(), files.size());
    CHECK(facts->rows.size() == pack.lines().size() + scenes.lines.size());
    CHECK(facts->rows.size() > 200000);
    if (!files.empty()) CHECK(scenes.lines.size() > 500);

    t0 = Clock::now();
    pack.load_speakers(never);
    shell::add_speakers(*facts, pack);
    std::fprintf(stderr, "  speakers: %.0f ms, %zu\n", ms_since(t0), facts->speakers.size());

    // Every 40th line's sound; the others stay "no sound".
    t0 = Clock::now();
    std::vector<uint32_t> voices;
    for (size_t i = 0; i < facts->rows.size(); i += 40) voices.push_back(facts->rows[i].voice);
    const auto sounds = pack.sounds(voices, pack.sound_language(), 6, never);
    std::fprintf(stderr, "  sounds: %zu voices in %.0f ms\n", voices.size(), ms_since(t0));
    CHECK(sounds.size() == voices.size());
    size_t plays = 0, wrong = 0;
    for (size_t i = 0; i < sounds.size(); ++i) {
        facts->rows[i * 40].sound = sounds[i];
        if (sounds[i].state != shell::PackVoice::Play) continue;
        wrong += !sounds[i].file;
        if (++plays % 200 == 1) {   // what the list says plays does decode, to about the length it says
            castlemist::snd::Pcm pcm;
            CHECK(pack.voice_state(voices[i]) == shell::PackVoice::Play);
            CHECK(pack.decode(voices[i], pcm));
            if (sounds[i].seconds > 0) CHECK(std::abs(pcm.seconds() - sounds[i].seconds) < 0.2);
        }
    }
    CHECK(plays > 0 && wrong == 0);
    facts->sounds = true;
    facts->revision = "test";
    facts->language = pack.sound_language();
    facts->unread = 0;

    const auto texts = shell::read_spoken_texts(pack, *facts, scenes, never, 6);
    const shell::SpokenList list(facts, texts, shell::read_spoken_names(pack, *facts, never));
    const shell::SpokenCounts c = list.count();
    std::fprintf(stderr, "  %zu lines, %zu with text, %zu with a known speaker\n", c.lines, c.text, c.who);
    CHECK(c.lines == facts->rows.size() && c.lines == c.plays + c.locked + c.silent);
    CHECK(c.text >= scenes.lines.size());
    CHECK(c.who > 50000);
    // A search finds a line by its own words, and only lines that hold them.
    size_t asked = 0;
    for (uint32_t i = 0; i < list.size() && asked < 40; i += 1) {
        if (!list.open(i) || list.line(i).find('"') != std::string::npos) continue;
        ++asked;
        shell::SpokenQuery q;
        q.words = "\"" + list.line(i) + "\"";
        const auto found = list.find(q);
        CHECK(std::find(found.begin(), found.end(), i) != found.end());
    }
    shell::SpokenQuery q;
    q.words = "the";
    t0 = Clock::now();
    const auto found = list.find(q);
    std::fprintf(stderr, "  a search: %.1f ms, %zu lines\n", ms_since(t0), found.size());
    for (const uint32_t i : found) CHECK(list.open(i));

    // The window, over that cache.
    const auto cache = std::filesystem::current_path() / ("cm_ui_spoken_dat_" + std::to_string(Clock::now().time_since_epoch().count()) + ".bin");
    CHECK(shell::save_spoken_facts(*facts, cache));
    shell::SpokenTool::Host host;
    host.dat_path = [&] { return std::string(dat_path); };
    host.revision = [] { return std::string("test"); };
    host.archive = [] { return uint64_t(1); };
    host.scenes = [&] { return files; };
    host.cache = [&](uint32_t) { return cache; };
    host.player = [] { return uint64_t(1); };
    {
        shell::SpokenTool tool(host);
        t0 = Clock::now();
        tool.start();
        CHECK(ms_since(t0) < 100);   // the window is not kept waiting
        CHECK(pump_until([&] { return !tool.reading(); }, 60000));
        std::fprintf(stderr, "  the window: all lines after %.0f ms, %zu languages\n", ms_since(t0), tool.languages().size());
        CHECK(!tool.failed() && tool.list().count() == c);
        CHECK(tool.count() == c.lines);
        t0 = Clock::now();
        for (int i = 0; i < 2000; ++i) CHECK(!tool.row(static_cast<int>(static_cast<size_t>(i) * tool.count() / 2000)).line.empty());
        std::fprintf(stderr, "  2000 rows made in %.1f ms\n", ms_since(t0));

        // The sounds of a few lines, saved as files.
        const auto folder = std::filesystem::path(cache).replace_extension(L".sounds");
        std::filesystem::create_directory(folder);
        for (uint32_t i = 0; i < list.size(); ++i) {
            if (list.fact(i).sound.state != shell::PackVoice::Play) continue;
            shell::SpokenQuery one;
            one.words = std::to_string(list.fact(i).voice);
            one.plays = true;
            tool.search(one);
            break;
        }
        const size_t to_save = tool.can_save();
        CHECK(to_save > 0 && to_save == tool.count());
        tool.save_all(folder);
        CHECK(pump_until([&] { return tool.status().starts_with("Saved "); }, 20000));
        size_t files_there = 0;
        for (const auto& f : std::filesystem::directory_iterator(folder)) files_there += f.path().extension() == ".mp3" && f.file_size() > 500;
        CHECK(files_there == to_save);
        tool.pick(0);
        CHECK(tool.save_name().ends_with(".mp3"));
        tool.save_picked(folder / "one.mp3");
        CHECK(pump_until([&] { return std::filesystem::exists(folder / "one.mp3") && tool.status().find("one.mp3") != std::string::npos; }, 20000));
        std::error_code gone;
        std::filesystem::remove_all(folder, gone);

        // Another language: the same lines, and what is known of them stays.
        tool.search({});
        for (int l = 1; l < static_cast<int>(tool.languages().size()); ++l) tool.set_language(l);   // the last one counts
        CHECK(pump_until([&] { return !tool.reading(); }, 60000));
        CHECK(tool.count() == c.lines && tool.list().count().plays == c.plays && tool.list().count().who > 50000);
    }
    std::error_code ec;
    std::filesystem::remove(cache, ec);
}

CM_TEST(ui_shell_spoken_dat, closing_it_ends_the_reading) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    // The slow part, stopped soon after it began.
    shell::PackBrowser pack;
    pack.open_all_voices(dat_path, never);
    std::vector<uint32_t> voices;
    for (const auto& l : pack.lines()) voices.push_back(l.voice_id);
    const auto t0 = Clock::now();
    const auto sounds = pack.sounds(voices, pack.sound_language(), 6, [&] { return ms_since(t0) > 300; });
    std::fprintf(stderr, "  stopped after %.0f ms\n", ms_since(t0));
    CHECK(sounds.empty() && ms_since(t0) < 3000);

    // And the window, at three moments of its reading.
    const auto cache = std::filesystem::current_path() / ("cm_ui_spoken_dat_" + std::to_string(Clock::now().time_since_epoch().count()) + ".bin");
    for (const int wait : {0, 400, 2500}) {
        shell::SpokenTool::Host host;
        host.dat_path = [&] { return std::string(dat_path); };
        host.revision = [] { return std::string("test"); };
        host.archive = [] { return uint64_t(1); };
        host.scenes = [] { return std::vector<uint32_t>(); };
        host.cache = [&](uint32_t) { return cache; };
        host.player = [] { return uint64_t(1); };
        auto tool = std::make_unique<shell::SpokenTool>(host);
        tool->start();
        pump_until([] { return false; }, wait);
        CHECK(tool->reading());
        const auto closed = Clock::now();
        tool.reset();
        CHECK(ms_since(closed) < 200);
    }
    pump_until([] { return false; }, 1000);
    CHECK(!std::filesystem::exists(cache));   // a reading cut short is not kept
}
