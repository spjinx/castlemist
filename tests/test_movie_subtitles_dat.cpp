/// @file
/// @brief Movie subtitles against a real Gw2.dat: named videos for each case (readable,
///        locked, none), the player's own band over a playing movie, and a count over
///        every Bink of the archive.
///
/// Skips without GW2_TEST_DAT. The searches over every scene also need GW2_TEST_INDEX_DB (a
/// scratch copy of the index), and the player case GW2's bink2w64.dll (GW2_BINK_DLL).
/// Loads a textbase made from the archive itself and no text key, so it has a process of
/// its own (dat_movie_subtitles).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/movie_subtitles.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/media/video_player.h"
#include "ui/detail/app_state.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
namespace ui = castlemist::ui;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            load_dat_file(dat, path);
            if (!dat.mft_data_list.empty()) state = 1;
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// The index for one scope, bound to the archive.
struct Index {
    explicit Index(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB (a scratch copy of the index)");
        std::string err, why;
        const std::string s = idx;
        if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
        if (!castlemist::db::usable_for_archive(&why)) {
            shut();
            SKIP_NO_DATA("GW2_TEST_INDEX_DB is not an index of this Gw2.dat: " + why);
        }
        cinps = castlemist::db::query_base_ids("", "CINP", 0, false, false, 100000);
    }
    ~Index() { shut(); }
    static void shut() {
        castlemist::db::bind_archive("");
        castlemist::db::close();
    }
    std::vector<uint32_t> cinps;
};

/// The English textbase, from the archive's text manifest (fileId 110865), as
/// `gw2dat_cli text-base` writes it. No key is loaded.
void load_english_textbase(Gw2Dat& dat) {
    if (castlemist::skeys::textbase_ready()) return;
    const std::vector<uint8_t> d = gw2::row_bytes(dat, get_by_base_id(dat, 110865) - 1);
    castlemist::core::PackfileReader r;
    size_t root = 0, langs = 0, files = 0;
    CHECK(castlemist::core::open_chunk(d, "txtm", r, root));
    const uint32_t per = r.u32(root);
    CHECK(r.array(root + 4, langs) > 0u);
    const uint32_t n = r.array(langs, files);  // language 0
    const auto path = std::filesystem::temp_directory_path() / ("cm_movie_subtitles_textbase_" + std::to_string(GetCurrentProcessId()) + ".csv");
    {
        std::ofstream out(path);
        for (uint32_t i = 0; i < n; ++i)
            if (const uint32_t f = r.fileref(files + size_t(i) * r.pointer_size())) out << f << "," << uint64_t(i) * per << "\n";
    }
    castlemist::skeys::load_textbase(path.wstring());
    std::filesystem::remove(path);
    CHECK(castlemist::skeys::textbase_ready());
}

/// The scene's own copy of its lines emptied: what is left is the string tables.
std::vector<uint8_t> without_inline_text(std::vector<uint8_t> cinp) {
    size_t cleared = 0;
    for (const auto& t : ex::read_cinematic(cinp).text)
        for (const auto& e : t.entries) {
            if (e.text.empty()) continue;
            std::vector<uint8_t> utf16;
            for (wchar_t c : e.text) {
                utf16.push_back(uint8_t(c));
                utf16.push_back(uint8_t(c >> 8));
            }
            const auto at = std::search(cinp.begin(), cinp.end(), utf16.begin(), utf16.end());
            CHECK(at != cinp.end());
            at[0] = at[1] = 0;
            ++cleared;
        }
    CHECK(cleared > 0);
    return cinp;
}

constexpr uint32_t kTrailer = 930214;       // the Heart of Thorns trailer
constexpr uint32_t kTrailerScene = 930218;  // the scene that plays it, one movie a sequence

} // namespace

// Readable: the trailer's seven lines, at the times its flag track stores.
CM_TEST(movie_subtitles_dat, readable_the_heart_of_thorns_trailer) {
    Gw2Dat& dat = shared_dat();
    const auto cinp = gw2::row_bytes(dat, FIXTURE_ROW(dat, kTrailerScene, "CINP"));
    const ex::MovieSubtitles m = ex::scene_movie_subtitles(dat.file_info.file_path, cinp, {kTrailer});
    CHECK(m.complete);
    CHECK_EQ(m.lines.size(), size_t{7});
    CHECK_EQ(m.locked + m.missing, size_t{0});
    const double times[7][2] = {{5.70, 7.10},   {11.80, 15.20}, {26.80, 29.40}, {30.60, 35.60},
                                {37.80, 41.70}, {47.70, 51.30}, {84.30, 86.59}};
    for (size_t i = 0; i < 7; ++i) {
        CHECK_NEAR(m.lines[i].time, times[i][0], 0.02);
        CHECK_NEAR(m.lines[i].end_time, times[i][1], 0.02);
    }
    CHECK(m.lines[0].text.find(L"The dragon is rising.") != std::wstring::npos);
}

// Locked: a festival movie whose six lines are encrypted in the string tables. The scene's
// own English copy is what makes them readable; without it, and with no key, they are
// locked and no text comes back.
CM_TEST(movie_subtitles_dat, locked_without_the_scenes_own_text) {
    Gw2Dat& dat = shared_dat();
    const Index index(dat);  // voice -> text id
    load_english_textbase(dat);
    const auto cinp = gw2::row_bytes(dat, FIXTURE_ROW(dat, 674703, "CINP"));
    const std::string path = dat.file_info.file_path;
    const ex::MovieSubtitles open = ex::scene_movie_subtitles(path, cinp, {674702});
    CHECK_EQ(open.lines.size(), size_t{6});
    CHECK_EQ(open.locked, size_t{0});
    const ex::MovieSubtitles locked = ex::scene_movie_subtitles(path, without_inline_text(cinp), {674702});
    CHECK_EQ(locked.lines.size(), size_t{0});
    CHECK_EQ(locked.locked, size_t{6});
    CHECK_EQ(locked.missing, size_t{0});
}

// None: a movie whose scene has no line, and one no scene plays. And a movie that starts
// 38 s into its scene, timed from its own first frame.
CM_TEST(movie_subtitles_dat, none_and_late_starting_movies) {
    Gw2Dat& dat = shared_dat();
    const Index index(dat);
    const std::string path = dat.file_info.file_path;
    const ex::MovieSubtitles silent = ex::find_movie_subtitles(path, index.cinps, {698990});
    CHECK(silent.complete);
    CHECK(silent.cinp != 0);
    CHECK_EQ(silent.lines.size() + silent.locked + silent.missing, size_t{0});
    const ex::MovieSubtitles unlinked = ex::find_movie_subtitles(path, index.cinps, {921124});
    CHECK(unlinked.complete);
    CHECK_EQ(unlinked.cinp, 0u);
    CHECK(unlinked.lines.empty());

    // One scene, 136 s, cut into one clip a shot. Its line at 57.5 s is 4.13 s into the
    // clip that starts at 53.37 s, and the clip that starts at 78.13 s has none.
    const auto cinp = gw2::row_bytes(dat, FIXTURE_ROW(dat, 2138169, "CINP"));
    const ex::MovieSubtitles late = ex::scene_movie_subtitles(path, cinp, {2138162});
    CHECK_EQ(late.lines.size(), size_t{1});
    CHECK_NEAR(late.lines[0].time, 4.13, 0.02);
    CHECK(ex::scene_movie_subtitles(path, cinp, {2138071}).lines.empty());

    // A search told to stop says so instead of "no subtitles".
    CHECK_FALSE(ex::find_movie_subtitles(path, index.cinps, {kTrailer}, [] { return true; }).complete);
}

// The player itself: the band over the trailer after seeks, a pause, the switch and a close.
CM_TEST(movie_subtitles_dat, the_band_follows_the_player) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::vid::runtime_available()) SKIP_NO_DATA("no bink2w64.dll (set GW2_BINK_DLL)");
    const auto movie = gw2::row_bytes(dat, get_by_base_id(dat, kTrailer) - 1);
    const auto cinp = gw2::row_bytes(dat, FIXTURE_ROW(dat, kTrailerScene, "CINP"));
    auto app = std::make_unique<ui::AppState>();
    app->hwnd_preview = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 900, 500, nullptr, nullptr, nullptr, nullptr);
    app->hwnd_video_subtitle = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, app->hwnd_preview, nullptr, nullptr, nullptr);
    app->hwnd_video_seek = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, app->hwnd_preview, nullptr, nullptr, nullptr);
    ui::bind_app_state(app.get());
    auto band = [&app] {
        wchar_t text[256] = L"";
        GetWindowTextW(app->hwnd_video_subtitle, text, 256);
        const bool shown = (GetWindowLongW(app->hwnd_video_subtitle, GWL_STYLE) & WS_VISIBLE) != 0;
        CHECK_EQ(shown, text[0] != 0);
        return std::wstring(text);
    };
    auto seek = [&band](double seconds) {
        const auto& i = castlemist::vid::info();
        castlemist::vid::seek_frame(static_cast<uint32_t>(seconds * i.fps_num / i.fps_den + 0.5));
        ui::update_video_ui(false);
        return band();
    };
    CHECK(castlemist::vid::open(movie.data(), movie.size()));
    const uint64_t job = app->video_subs.begin();
    ui::update_video_ui(true);
    CHECK(band().empty());
    CHECK(app->video_subs.settle(job, ex::scene_movie_subtitles(dat.file_info.file_path, cinp, {kTrailer})));
    CHECK(seek(3.0).empty());
    CHECK(seek(6.0).find(L"The dragon is rising.") != std::wstring::npos);
    ui::update_video_ui(false);  // paused: the same frame, the same line
    CHECK(band().find(L"The dragon is rising.") != std::wstring::npos);
    CHECK(seek(9.0).empty());
    CHECK(seek(13.0).find(L"no one in Tyria is safe") != std::wstring::npos);
    CHECK(seek(6.5).find(L"The dragon is rising.") != std::wstring::npos);  // backwards
    app->video_subs.want(false);
    ui::update_video_ui(false);
    CHECK(band().empty());
    app->video_subs.want(true);
    ui::update_video_ui(false);
    CHECK_FALSE(band().empty());
    ui::stop_video();
    CHECK(band().empty());
    ui::bind_app_state(nullptr);
    DestroyWindow(app->hwnd_preview);
}

// Every Bink the index lists: how many have readable, locked, untraceable or no lines.
CM_TEST(movie_subtitles_dat, census_of_every_bink) {
    Gw2Dat& dat = shared_dat();
    const Index index(dat);
    std::vector<uint32_t> movies;
    castlemist::db::load_magics({"bink"}, [&movies](uint32_t base, const char*, const char*) { movies.push_back(base); });
    CHECK(!movies.empty());
    std::vector<std::vector<uint32_t>> ids;
    for (uint32_t b : movies) ids.push_back(get_by_file_id(dat, b));
    std::vector<ex::MovieSubtitles> found(movies.size());
    std::vector<bool> linked(movies.size());
    size_t no_inline = 0;  // lines the scene has no text of its own for
    for (uint32_t c : index.cinps) {
        const auto view = ex::read_cinematic(gw2::row_bytes(dat, c - 1));
        for (size_t i = 0; i < movies.size(); ++i)
            for (const auto& use : ex::movie_uses(view, ids[i])) {
                linked[i] = true;
                ex::MovieSubtitles m = ex::movie_subtitles(view, use, [&no_inline](const ex::CinematicText& t) {
                    for (const auto& e : t.entries)
                        if (!e.text.empty()) return ex::SubtitleText{ex::SubtitleText::State::Readable, e.text};
                    ++no_inline;
                    return ex::SubtitleText{};
                });
                if (m.lines.size() > found[i].lines.size()) found[i] = std::move(m);
            }
    }
    size_t readable = 0, silent = 0, unlinked = 0, lines = 0;
    for (size_t i = 0; i < movies.size(); ++i) {
        const ex::MovieSubtitles& m = found[i];
        lines += m.lines.size();
        ++(!linked[i] ? unlinked : m.lines.empty() ? silent : readable);
        for (const auto& l : m.lines) {
            CHECK(l.time >= 0.0);
            CHECK(l.end_time > l.time);
            CHECK(!l.text.empty());
        }
    }
    std::printf("    %zu Bink videos: %zu with readable lines (%zu lines), %zu whose scene shows no line, %zu no scene plays;\n"
                "    lines with no text in the scene itself: %zu\n",
                movies.size(), readable, lines, silent, unlinked, no_inline);
    CHECK(readable > 0);
    CHECK(silent + unlinked > 0);
    CHECK_EQ(no_inline, size_t{0});  // so no movie's lines need a text key
}
