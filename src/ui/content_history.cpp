/// @file
/// @brief Items and skins in the history beside the index (detail/content_history.h).

#include "detail/content_history.h"

#include "castlemist/db/asset_age.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/content_snapshot.h"
#include "castlemist/format/content_map.h"

#include <exception>

namespace castlemist::ui {

std::filesystem::path open_index_history() {
    if (!castlemist::db::is_open() || !castlemist::db::usable_for_archive()) return {};
    return castlemist::db::ArchiveHistory::default_path(castlemist::db::path());
}

void note_content(const std::filesystem::path& history) {
    std::error_code ec;
    if (history.empty() || !castlemist::cmap::built() || !std::filesystem::exists(history, ec)) return;
    try {
        std::string error;
        const auto store = castlemist::db::ArchiveHistory::open(history, error);
        if (store) store->record_content(castlemist::extract::content_snapshot(), error);
    } catch (const std::exception&) {
        // Out of memory: the content map matters more than its history.
    }
}

void note_old_content(const std::filesystem::path& history, const std::wstring& old_cache) {
    std::error_code ec;
    if (history.empty() || !std::filesystem::exists(history, ec) || !std::filesystem::exists(old_cache, ec)) return;
    {
        std::string error;
        const auto store = castlemist::db::ArchiveHistory::open(history, error);
        if (!store || !store->content_revision(error).empty() || !error.empty()) return;
    }
    if (castlemist::cmap::load(old_cache)) note_content(history);
    castlemist::cmap::clear();
}

} // namespace castlemist::ui
