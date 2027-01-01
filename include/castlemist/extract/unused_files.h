/// @file
/// @brief Which files of the archive nothing we can read uses: from the links between the
///        files (file_links.h), what the game's program asks for by number, and the pairs of a
///        small and a larger picture.
/// @ingroup extract
///
/// Used is a file that a chain of links reaches from a file the game asks for itself. What is
/// left is not proof that the game never uses it: the game's server can name a file, and so can
/// a part nobody can read yet. A list of what to load (a map's start points, a load list of
/// Local.dat) is no use either; the window shows those apart.
///
/// Files that only unused files use stand under the file at the top: an unused model holds
/// its materials and pictures. A ring of files that only use each other has the one with the
/// lowest file id at the top.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/entry_kind.h"
#include "castlemist/extract/file_links.h"
#include "castlemist/extract/load_lists.h"

namespace castlemist::extract {

// ---- what the game's program asks for by number

struct ProgramFiles {
    bool read = false;               ///< the program was there and is a Windows program
    std::vector<uint32_t> files;     ///< file ids, sorted, each once
    size_t by_reference = 0;         ///< of them: written as a file reference
    size_t by_path = 0;              ///< of them: the web pages' table, a path and a file id
};
/// The file ids kept in the constants of the program @p exe (Gw2-64.exe, read as a file; it is
/// never run). Two forms count, both checked over the whole program
/// (docs/research/gw2-file-links.md): a file reference in 8 bytes, and a row of a pointer to a
/// path and a file id. A bare number in the program's code says nothing: it is as often there
/// for files that are used as chance allows.
ProgramFiles read_program_files(std::span<const uint8_t> exe, const FileTable& table);
/// The same of the file at @p exe; read stays false when it does not open.
ProgramFiles read_program_files(const std::filesystem::path& exe, const FileTable& table);

/// The game's list of its own small web windows (books, decorations, guild hall, loading screens,
/// PvP timeline): a name and a file id each. The game's program names this file.
inline constexpr uint32_t kWebWindowsFile = 968347;
/// The files those windows are made of, sorted, each once, with @p first itself: the list names a
/// window's description, that names its pages and pictures, and a page, its style and its script
/// name more files as coui://file/<file id>. @p read gives a file by its id, nothing when it is
/// not there; such ids are left out.
std::vector<uint32_t> read_web_windows(const std::function<std::vector<uint8_t>(uint32_t file)>& read, uint32_t first = kWebWindowsFile);

/// Whether the game asks for files of kind @p k itself: its content packs, text lists,
/// animation and character tables, programs and fonts. Used also without the program.
bool asked_for_by_kind(db::Kind k);

// ---- the pairs of a small and a larger picture, as base ids (small, larger)

/// Out of the load lists.
std::vector<std::pair<uint32_t, uint32_t>> larger_pictures(const LoadLists& lists, const FileTable& table);
/// Without them: a picture and the one with the next file id, twice as wide and as high. It
/// finds every pair the lists have, and a few that are none.
std::vector<std::pair<uint32_t, uint32_t>> larger_pictures(std::span<const MftFileIdData> ids, std::span<const db::CatalogInput> rows);

// ---- the files

/// How the window sorts them into tabs.
enum class UnusedGroup : uint8_t { Models, Effects, Pictures, Sounds, Animations, Movies, Maps, Texts, Other, Count };
inline constexpr size_t kUnusedGroups = static_cast<size_t>(UnusedGroup::Count);
const char* unused_group_name(UnusedGroup g);   ///< "Models"
UnusedGroup unused_group(db::Kind k);

struct UnusedInput {
    const LinkGraph* links = nullptr;
    std::span<const uint32_t> file_ids;          ///< per entry its lowest file id, 0: none (the archive's own parts)
    std::span<const db::Kind> kinds;             ///< per entry
    std::span<const uint32_t> asked;             ///< base ids the game's program asks for
    std::span<const std::pair<uint32_t, uint32_t>> larger;   ///< larger_pictures()
};

struct UnusedFiles {
    /// A file nothing uses, and what only it and other unused files use.
    struct Top {
        uint32_t base = 0;
        std::vector<uint32_t> members;   ///< base ids by file id, without the top; each file is under one top only
        uint32_t shared = 0;             ///< files it uses too that stand under another top
        uint32_t ring = 0;               ///< more than 1: so many files use each other, and nothing else uses one of them
    };
    std::vector<Top> tops;                ///< by file id
    std::vector<uint32_t> start_lists;    ///< the unused ones a map's start points name, sorted base ids
    size_t files = 0;                     ///< tops and members
    size_t used = 0;                      ///< entries a chain of links reaches
};
UnusedFiles find_unused(const UnusedInput& in);

/// How the pass read the files, per kind of packfile, for the numbers beside the list.
struct ReadCount {
    size_t read = 0, no_packfile = 0, damaged = 0, unreadable = 0, not_opened = 0;
    size_t failed() const { return damaged + unreadable; }
};
ReadCount count_reads(const LinkGraph& g);

/// Per file of @p bases (sorted) the names of the load lists that hold it, the shortest list
/// first: "Ui, Global".
std::vector<std::string> load_list_names(const LoadLists& lists, const FileTable& table, std::span<const uint32_t> bases);

// ---- all of it together, as the window and `gw2dat_cli unused-files` show it

struct UnusedSources {
    const LinkGraph* links = nullptr;
    std::string dat_path;                        ///< read again for the effects
    std::span<const MftData> entries;
    std::span<const MftFileIdData> ids;          ///< sorted by file id
    std::vector<db::CatalogInput> rows;          ///< db::load_catalog_inputs()
    std::filesystem::path program;               ///< Gw2-64.exe beside the archive
    std::filesystem::path local_dat;             ///< for the load lists; may be missing
    const nlohmann::json* struct_template = nullptr;   ///< tells effects from other models; may be null
};
struct UnusedReport {
    struct Item {
        uint32_t base = 0, file_id = 0;
        uint64_t size = 0;
        db::Kind kind = db::Kind::Unknown;
        UnusedGroup group = UnusedGroup::Other;
        uint32_t label = 0;                      ///< in @ref labels
        std::string lists;                       ///< "Global", "Ui, Minimal"; "" without Local.dat
        bool start_list = false;                 ///< a map's start points name it, and nothing else does
    };
    struct Top {
        uint32_t first = 0, count = 0;           ///< its items: the file itself, then what stands under it
        uint32_t shared = 0, ring = 0;           ///< as in UnusedFiles::Top
        uint64_t bytes = 0;                      ///< of all its items
    };
    std::vector<Item> items;
    std::vector<Top> tops;                       ///< by file id
    std::vector<std::string> labels;             ///< Castlemist's word for a file's type
    size_t used = 0;
    ReadCount reads;
    bool program = false;                        ///< the game's program was read
    size_t program_files = 0;
    LoadListsStatus lists = LoadListsStatus::NotFound;
    uint32_t build = 0;                          ///< the game's build, from the lists
    double seconds = 0;                          ///< the pass over the archive
};
/// Nothing when @p stop was set.
UnusedReport make_unused_report(UnusedSources in, const std::atomic<bool>* stop = nullptr);
/// What the scan leaves closed, from the same rows (LinkScanInput::closed).
std::vector<uint8_t> closed_entries(size_t entries, std::span<const db::CatalogInput> rows);

// ---- the saved list

struct UnusedRow {
    uint32_t file_id = 0, top_file_id = 0;   ///< top_file_id: of the file it stands under; its own for a top
    uint32_t base_id = 0;
    std::string group, type, name;
    uint64_t size = 0;
    std::string lists;
};
/// The report's rows for unused_list_text(); @p name: a file's name, "" for none;
/// @p tops: only these places in its tops, in this order.
std::vector<UnusedRow> unused_rows(const UnusedReport& r, const std::function<std::string(uint32_t base)>& name = {},
                                   const std::vector<uint32_t>* tops = nullptr);
/// @p csv: comma separated with a line of titles, for a spreadsheet; else plain lines, members
/// indented under their top file. UTF-8 with a byte order mark, so Excel reads the names.
std::string unused_list_text(std::span<const UnusedRow> rows, bool csv, std::string_view about);

} // namespace castlemist::extract
