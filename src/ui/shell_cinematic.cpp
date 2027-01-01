/// @file
/// @brief The cinematic viewer's reach into the classic preview pane
///        (castlemist/ui/shell_cinematic.h, "bridge"): whether a cinematic is on show,
///        whether it has a movie, and the switch between timeline and movie.

#include "castlemist/ui/shell_cinematic.h"

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/index_db.h"
#include "castlemist/media/video_player.h"

#include <algorithm>
#include <optional>

namespace castlemist::ui::shell {
namespace {

const wchar_t* const kMoviePref = L"ShellCinematicMovie";

// The Movie choice: read from the store the first time it is asked for, then kept here.
bool g_movie = false;
bool g_movie_read = false;
bool g_store_set = false;
bool g_store_given = false;  // set_cinematic_movie_store() replaced the application's own
CineMovieStore g_store;

const CineMovieStore& movie_store() {
    if (!g_store_set) {
        g_store = cinematic_movie_registry_store();
        g_store_set = true;
    }
    return g_store;
}

bool movie_choice() {
    if (!g_movie_read) {
        const CineMovieStore& store = movie_store();
        // The application's store cannot answer before the application exists: ask again
        // later instead of taking "nothing saved" for the answer.
        if (!g_store_given && !g_app) return g_movie;
        g_movie_read = true;
        if (store.read) g_movie = store.read();
    }
    return g_movie;
}

const wchar_t* const kLookPref = L"ShellCinematicLook";

castlemist::render::WorldShading g_look = castlemist::render::WorldShading::Materials;
bool g_look_read = false;
bool g_look_given = false;   // set_cinematic_look_store() replaced the application's own
CineLookStore g_look_store;

CineLookStore& look_store() {
    if (!g_look_given && !g_look_store.read) g_look_store = cinematic_look_registry_store();
    return g_look_store;
}

bool cinematic_loaded() {
    if (!g_app || !g_app->has_loaded_entry) return false;
    if (g_app->current_entry().kind != PreviewKind::Cinematic) return false;
    const std::vector<uint8_t>& b = g_app->current_entry().decompressed;
    return castlemist::core::is_packfile(b, "CINP") && castlemist::core::has_chunk(b, "CSCN");
}

/// The voice bank index: the largest ABIX the index lists (the game has one that names
/// banks; the archive of 2026-12 also holds 45 of 132 bytes that name none).
uint32_t bank_index_base() {
    if (!castlemist::db::usable_for_archive()) return 0;
    uint32_t best = 0;
    long long size = -1;
    for (uint32_t base : castlemist::db::query_base_ids("", "ABIX", 0, false, false, 256)) {
        const castlemist::db::EntryInfo e = castlemist::db::lookup(base);
        if (e.found && e.size > size) {
            size = e.size;
            best = base;
        }
    }
    return best;
}

} // namespace

bool cinematic_has_movie() { return cinematic_loaded() && !g_app->current_entry().cinp_video_ids.empty(); }

bool cinematic_doc() { return cinematic_loaded() && !(movie_choice() && !g_app->current_entry().cinp_video_ids.empty()); }

void set_cinematic_movie(bool movie) {
    const bool changed = movie_choice() != movie;
    g_movie = movie;
    if (changed && movie_store().write) movie_store().write(movie);
}

bool cinematic_movie() { return movie_choice(); }

CineMovieStore set_cinematic_movie_store(CineMovieStore store) {
    CineMovieStore old = movie_store();
    g_store = std::move(store);
    g_store_given = true;
    g_movie = false;
    g_movie_read = false;
    return old;
}

CineMovieStore cinematic_movie_registry_store() {
    CineMovieStore s;
    s.read = [] { return g_app && read_ui_pref_dword(kMoviePref).value_or(0) != 0; };
    s.write = [](bool movie) {
        if (g_app) write_ui_pref_dword(kMoviePref, movie ? 1 : 0);
    };
    return s;
}

castlemist::render::WorldShading cinematic_look_from(int n) {
    using castlemist::render::WorldShading;
    return n >= 0 && n <= static_cast<int>(WorldShading::InGame) ? static_cast<WorldShading>(n) : WorldShading::Materials;
}

castlemist::render::WorldShading cinematic_look() {
    if (!g_look_read) {
        const CineLookStore& store = look_store();
        if (!g_look_given && !g_app) return g_look;   // as movie_choice()
        g_look_read = true;
        if (store.read) g_look = cinematic_look_from(store.read());
    }
    return g_look;
}

void set_cinematic_look(castlemist::render::WorldShading look) {
    const bool changed = cinematic_look() != look;
    g_look = look;
    if (changed && look_store().write) look_store().write(static_cast<int>(look));
}

CineLookStore set_cinematic_look_store(CineLookStore store) {
    CineLookStore old = look_store();
    g_look_store = std::move(store);
    g_look_given = true;
    g_look = castlemist::render::WorldShading::Materials;
    g_look_read = false;
    return old;
}

CineLookStore cinematic_look_registry_store() {
    CineLookStore s;
    s.read = [] {
        const std::optional<DWORD> v = g_app ? read_ui_pref_dword(kLookPref) : std::nullopt;
        return v ? static_cast<int>(std::min<DWORD>(*v, 1000)) : -1;
    };
    s.write = [](int look) {
        if (g_app) write_ui_pref_dword(kLookPref, static_cast<DWORD>(look));
    };
    return s;
}

void cinematic_pause_movie() {
    if (castlemist::vid::is_open() && castlemist::vid::playing()) castlemist::vid::pause();
}

CinematicDocEntry cinematic_doc_entry() {
    CinematicDocEntry e;
    if (!cinematic_doc()) return e;
    e.ok = true;
    e.base = g_app->current_mft_index + 1;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.dat_path = g_app->data_gw2.file_info.file_path;
    static uint32_t cached = 0;
    static uint64_t cached_for = ~0ull;
    // Asked once per index connection state: a new archive or index asks again.
    const uint64_t key = castlemist::db::usable_for_archive() ? std::hash<std::string>{}(e.dat_path) : 0;
    if (key != cached_for) {
        cached = bank_index_base();
        cached_for = key;
    }
    e.bank_index_base = cached;
    return e;
}

} // namespace castlemist::ui::shell
