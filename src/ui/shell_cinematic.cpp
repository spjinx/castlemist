/// @file
/// @brief The cinematic viewer's reach into the classic preview pane
///        (castlemist/ui/shell_cinematic.h, "bridge"): whether a cinematic is on show,
///        whether it has a movie, and the switch between timeline and movie.

#include "castlemist/ui/shell_cinematic.h"

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/index_db.h"
#include "castlemist/media/video_player.h"

namespace castlemist::ui::shell {
namespace {

bool g_movie = false;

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

bool cinematic_doc() { return cinematic_loaded() && !(g_movie && !g_app->current_entry().cinp_video_ids.empty()); }

void set_cinematic_movie(bool movie) { g_movie = movie; }

bool cinematic_movie() { return g_movie; }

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
