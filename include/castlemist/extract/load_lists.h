/// @file
/// @brief The game's load lists out of its Local.dat, and what of them the open Gw2.dat has.
/// @ingroup extract
///
/// Local.dat is a small archive the game keeps in %APPDATA%\Guild Wars 2. It also holds the
/// player's account and settings entries, so this reads the archive's table of contents, the
/// directory (file id 4101) and the lists that directory names, and no other entry. The file is
/// opened for reading only, while it is read, and nothing of it is kept on disk.
///
/// The rule for a language that is not installed is upstream's: Ridwan Hidayatullah (MIT),
/// commit d171297, src/ui/detail/manifest_lookup.h.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "castlemist/format/asset_manifest.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::extract {

/// The directory's file id in Local.dat.
inline constexpr uint32_t kLoadListDirectory = 4101;
/// The most files read over all lists (2.5 million in December 2026).
inline constexpr size_t kLoadListMaxFiles = size_t(1) << 24;

enum class LoadListsStatus {
    Ok,
    NotFound,     ///< there is no such file
    InUse,        ///< another program holds it closed to readers
    NotArchive,   ///< not a data file of the game, or cut short
    NoDirectory,  ///< an archive without the directory (Gw2.dat was picked, or the game never ran)
    Newer,        ///< the directory is of a version this program does not know
    Damaged,      ///< the directory, or every list, does not read
    Stopped,
};

struct LoadGroup {
    format::ManifestGroup head;
    bool ok = false;                              ///< its list was read
    uint64_t bytes = 0;                           ///< the sum of its files' sizes
    std::vector<format::ManifestFile> files;      ///< as the list has them
    std::vector<format::ManifestStream> streams;  ///< by asset id
};

struct LoadLists {
    LoadListsStatus status = LoadListsStatus::NotFound;
    uint32_t build = 0;
    std::vector<LoadGroup> groups;   ///< in the directory's order
    size_t unread = 0;               ///< groups whose list did not read
    size_t file_count = 0;           ///< over all groups; a file in two groups counts twice
};

/// Reads all of it. Any thread; @p stop ends it early. Never throws.
LoadLists read_load_lists(const std::filesystem::path& local_dat, const std::atomic<bool>* stop = nullptr);
/// What went wrong, for a person: plain words, no path. "" for Ok.
std::string load_lists_message(LoadListsStatus status);
/// Where the game keeps the file: %APPDATA%\Guild Wars 2\Local.dat. Empty when Windows has no such folder.
std::filesystem::path default_local_dat();

/// File id to base id, for the millions of lookups a coverage needs.
class FileTable {
public:
    FileTable() = default;
    /// @p ids: an archive's file-id table, sorted by file id; @p rows: how many entries it has.
    FileTable(std::span<const MftFileIdData> ids, size_t rows);
    /// 0 when the archive has no such file.
    uint32_t base(uint32_t file_id) const { return file_id < base_.size() ? base_[file_id] : beyond(file_id); }

private:
    uint32_t beyond(uint32_t file_id) const;
    std::vector<uint32_t> base_;        // by file id
    std::vector<MftFileIdData> beyond_;    // ids too high for a table
};

struct Coverage {
    size_t found = 0;          ///< files the archive has
    size_t other_version = 0;  ///< not that file, but the same asset in another version
};
/// One per group.
std::vector<Coverage> load_list_coverage(const LoadLists& lists, const FileTable& table);
/// Whether group @p at is a language that is not installed: a language group none of whose files
/// are there, while another with the very same flags is there whole. (The small text groups every
/// install has carry other flags, so they prove nothing about the large ones.)
bool language_not_installed(const LoadLists& lists, const std::vector<Coverage>& coverage, size_t at);

/// The groups that hold one of the files @p file_ids, by file id or by asset id, in the directory's order.
std::vector<size_t> groups_with(const LoadLists& lists, std::span<const uint32_t> file_ids);

} // namespace castlemist::extract
