/// @file
/// @brief What one game update brought: the files, items and skins that are new, changed or
///        gone, from the observation history (castlemist/db/asset_age.h).
///
/// The history stores events per fileId. A file has two ids: one it keeps, and one that is
/// new each time its content changes. So an update of one file is a Retargeted, a Removed and
/// an Added event; here that is one Changed entry. A file that only moved inside the archive,
/// and a new id for bytes that were there before, are counted and not listed.
///
/// No Win32, no UI: the window (castlemist/ui/shell_whats_new.h) and `gw2dat_cli whats-new`
/// show the same list.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/db/asset_age.h"

namespace castlemist::db {

enum class Change : uint8_t { New, Changed, Gone };
constexpr size_t kChanges = 3;
/// "new", "changed", "gone".
const char* change_name(Change c);

enum class NewsCategory : uint8_t { Skins, Items, Models, Textures, Maps, Sounds, Text, Other };
constexpr size_t kNewsCategories = 8;
/// "Skins", "Items", ...
const char* news_category_name(NewsCategory c);

/// One line of the list.
struct NewsEntry {
    Change change = Change::New;
    NewsCategory category = NewsCategory::Other;
    /// A file: the id it keeps. An item or skin: 0.
    uint32_t file_id = 0;
    /// The archive entry just after the update, and before it; 0 = none.
    uint32_t base_id = 0, old_base_id = 0;
    std::string kind, old_kind;           ///< "Model", "UI Textures"; empty when not known
    uint64_t size = 0, old_size = 0;      ///< unpacked bytes; 0 when not known
    /// Where the old bytes were (castlemist/extract/old_file.h can check them); 0 = not known.
    uint64_t old_offset = 0;
    uint32_t old_stored = 0, old_crc = 0;
    uint16_t old_flag = 0;
    /// An item or skin: its two sides. A file that is gone: the names of what used it.
    uint32_t content_type = 0, content_id = 0;
    std::string name, old_name;           ///< in the game's own text; empty when that is locked
    std::array<uint32_t, 3> files{}, old_files{};

    bool is_content() const { return content_type != 0; }
};

struct WhatsNew {
    int revision = 0;               ///< ArchiveRevision::index
    int64_t seen_utc = 0;           ///< when this version was first seen here
    int64_t before_utc = 0;         ///< when the one before it was
    std::vector<NewsEntry> entries; ///< by category, then change, then id
    size_t moved = 0;               ///< files that only moved
    size_t copies = 0;              ///< new ids of bytes that were there before
    bool content_known = false;     ///< items and skins were compared
    int64_t content_since_utc = 0;  ///< ... with the version seen then (0: not known)
    /// Entries by [category][change].
    std::array<std::array<size_t, kChanges>, kNewsCategories> counts{};
    size_t count(NewsCategory c) const;
    size_t count(Change c) const;
};

/// The files of @p events (all of one revision) as list entries. @p facts by fileId.
void add_file_news(const std::vector<FileEvent>& events, const std::vector<ChangeFacts>& facts, WhatsNew& out);
/// Items and skins; and, for the files that are gone, the name of what used them.
void add_content_news(const ContentChanges& content, WhatsNew& out);

/// Everything the history holds about revision @p revision (1 or more). False and @p error
/// when it cannot be read or has no such revision; @p out is empty then.
bool load_whats_new(const ArchiveHistory& history, int revision, WhatsNew& out, std::string& error);

/// What to tell the user when there is nothing to compare: with no version recorded, or only
/// the first. Empty when there is an update to show.
std::string nothing_to_compare(const std::vector<ArchiveRevision>& revisions);
/// Why the items and skins of @p news are missing or cover more than this update. Empty: neither.
std::string content_note(const WhatsNew& news);

/// "2026-12-08", UTC; empty for 0.
std::string utc_day(int64_t utc_seconds);

} // namespace castlemist::db
