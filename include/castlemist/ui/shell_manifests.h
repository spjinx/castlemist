/// @file
/// @brief Tools > Manifests: the game's own load lists behind the shell's window -- the groups,
///        the files of the group picked, their filters and order, and the file picked.
/// @ingroup ui
///
/// The lists come out of Local.dat when the window opens (castlemist/extract/load_lists.h), all
/// of them at once, and stay in memory while it is open: nothing is written to the index. Files
/// are matched with the open Gw2.dat by file id, and their kinds and names are the main list's.
/// Reading, matching, filtering and sorting run on workers; the names, which only the window's
/// thread may read, in slices. The window (src/shell/manifests_window.cpp) reads the state after
/// each on_change and calls the actions. No Slint here. UI thread only.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/extract/load_lists.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/sliced.h"

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_manifests.cpp

/// The tabs over the file list: the top names of the category tree ("Models", "Textures", ...).
const std::vector<std::string>& manifest_categories();
/// The place of @p k's category in manifest_categories().
uint8_t manifest_category(Kind k);
inline constexpr uint8_t kNoCategory = 0xff;    ///< no index says what the file is
inline constexpr int kAllFiles = -1;
inline constexpr int kMissingFiles = -2;

/// What a search box asks for.
struct ManifestSearch {
    enum class By { Nothing, Any, Asset, File, Base, Text, Invalid };
    By by = By::Nothing;
    uint32_t id = 0;
    std::string text;   ///< lower case
};
/// "12345" is any id that starts so; "file:12345", "asset:12345" and "base:12345" that very id;
/// anything else a part of a name.
ManifestSearch parse_manifest_search(std::string_view typed);
/// Whether an id of the file is the one asked for.
bool manifest_id_matches(const ManifestSearch& s, uint32_t asset, uint32_t file, uint32_t base);

/// One group's files, matched with the archive and the catalogue.
struct GroupFiles {
    struct File {
        uint32_t asset_id = 0, file_id = 0;
        uint32_t base_id = 0;         ///< 0: not in the open archive
        uint32_t size = 0;
        uint32_t catalog_row = UINT32_MAX;
        uint32_t larger = UINT32_MAX;   ///< the place of the file with its larger picture
        uint32_t smaller = UINT32_MAX;  ///< the place of the texture this is the larger picture of
        uint8_t category = kNoCategory;
        bool other_version = false;   ///< the archive has the asset in another version
    };
    size_t group = 0;
    std::shared_ptr<const Catalog> catalog;   ///< catalog_row is of this one; null without an archive
    std::vector<File> files;
};
GroupFiles match_group(const extract::LoadGroup& group, const extract::FileTable& table, std::shared_ptr<const Catalog> catalog);

enum class FileColumn : int { Name = 0, Type = 1, FileId = 2, AssetId = 3, Size = 4 };

/// What the Name column sorts by: empty for a file without a name, which comes last both ways.
struct NameKey {
    std::string text;   ///< lower case
    uint8_t tier = 0;   ///< 0 a name, 1 a guess, 2 only a folder
};
struct FileQuery {
    int category = kAllFiles;
    ManifestSearch search;
    std::vector<uint32_t> name_hits;   ///< sorted base ids the main list's name search found
    FileColumn column = FileColumn::FileId;
    bool ascending = true;
    std::shared_ptr<const std::vector<NameKey>> names;   ///< per file; needed for FileColumn::Name only
};
struct FileList {
    std::vector<uint32_t> rows;     ///< places in GroupFiles::files
    std::vector<size_t> counts;     ///< per category: files the search leaves
    size_t all = 0, missing = 0;    ///< the same for all, and for those not in the archive
    uint64_t bytes = 0;             ///< of the rows
};
FileList list_files(const GroupFiles& g, const FileQuery& q);

// ---- the window's model

class ManifestTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Groups = 1, Files = 2, Detail = 4, Status = 8, Boxes = 16 };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::filesystem::path()> local_dat;
        std::function<void(const std::filesystem::path&)> keep_local_dat;   ///< the user chose this one
        std::function<std::string()> dat_path;                              ///< "" when none is open
        std::function<uint64_t()> archive;                                  ///< moves when another one is opened
        std::function<std::vector<MftFileIdData>(size_t& rows)> file_ids;   ///< a copy of the archive's table
        std::function<std::shared_ptr<const Catalog>()> catalog;            ///< of the open archive; null: none yet
        std::function<std::vector<std::pair<uint32_t, std::string>>()> maps;  ///< the map files that have a name
        std::function<uint64_t()> maps_serial;                              ///< moves when those change
        std::function<RowName(uint32_t base, bool fetch)> name;
        std::function<Sliced(std::vector<uint32_t>& bases)> named;          ///< every base id name() may know
        std::function<Sliced(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses)> search;
        std::function<uint64_t()> names_epoch;
        std::function<void(uint32_t base)> open;                            ///< in the main window's viewer
    };
    /// Everything but catalog, which the shell's window has.
    static Host app_host();

    struct GroupRow {
        std::string name, note, files, size;
        bool dim = false;   ///< nothing of it can be shown
    };
    struct FileRow {
        std::string name, type, file_id, asset_id, size;
        int tone = 0;
        bool guess = false, missing = false, link = false;
    };
    struct Tab {
        int category = kAllFiles;
        std::string label;
        size_t count = 0;
    };
    enum class PictureState { None = 0, Loading = 1, Ready = 2, Failed = 3 };
    struct Picked {
        bool any = false, can_open = false, can_open_larger = false, can_play = false;
        std::string title, line, ids;
        std::string note;      ///< why it is missing, or what its link is
        std::string groups;    ///< "Global, MapX and 3 more"
        PictureState state = PictureState::None;
        ripper::ImageRgba picture;
        std::string caption;   ///< "512 x 512", "MP3, 2.4 seconds"
        std::string text;      ///< a text file's first lines
    };
    static constexpr int kPicture = 320;   ///< the picture's side, pixels

    explicit ManifestTool(Host host);
    ~ManifestTool();
    ManifestTool(const ManifestTool&) = delete;
    ManifestTool& operator=(const ManifestTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_named;   ///< that file row may have its name now

    /// Reads Local.dat, again when it was read before.
    void start();
    /// Reads this file instead, and remembers it once it reads.
    void choose(const std::filesystem::path& local_dat);
    /// Lists the groups that hold the archive's entry @p base_id, and that file in the first of them.
    void find(uint32_t base_id);

    size_t group_count() const { return group_view_.size(); }
    GroupRow group_row(size_t at) const;
    int group_at() const;                        ///< the row of the group picked, -1
    void pick_group(int row);
    const std::string& group_filter() const { return group_filter_; }
    void filter_groups(const std::string& typed);
    enum class GroupOrder : int { Name = 0, Files = 1, Size = 2 };
    GroupOrder group_order() const { return group_order_; }
    void order_groups(GroupOrder by);
    /// The group picked, as the game writes it; "" for none.
    std::string group_name() const;

    std::vector<Tab> tabs() const;
    int category() const { return query_.category; }
    void pick_category(int category);
    const std::string& file_filter() const { return file_filter_; }
    void filter_files(const std::string& typed);
    FileColumn column() const { return query_.column; }
    bool ascending() const { return query_.ascending; }
    void sort_by(FileColumn column);

    size_t file_count() const { return list_.rows.size(); }
    FileRow file_row(size_t at);
    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    void open_picked();
    void open_larger();
    void play();

    /// The line under the tabs: "12,345 files, 1.2 GB".
    std::string files_line() const;
    std::string status() const;
    std::string groups_empty_text() const;
    std::string files_empty_text() const;
    /// Local.dat was not read: load_status() and the message say why.
    bool failed() const { return lists_ && lists_->status != extract::LoadListsStatus::Ok; }
    extract::LoadListsStatus load_status() const { return lists_ ? lists_->status : extract::LoadListsStatus::Stopped; }
    bool busy() const { return reading_ || matching_ || listing_; }
    /// How long the last of each took, in milliseconds (the tour's log).
    struct Times {
        double read = 0, match = 0, group = 0, list = 0;
    };
    const Times& times() const { return times_; }

private:
    struct Impl;
    struct Matched {
        extract::FileTable table;
        std::vector<std::string> notes;   ///< per group
        std::vector<uint8_t> dim;
        std::vector<uint8_t> absent;      ///< a language that is not installed
    };
    void emit(unsigned changed);
    void read(std::filesystem::path path, bool keep);
    void match();
    void fill_groups();
    void open_group(size_t group);
    void open_place(uint32_t place);
    void list();
    Sliced gather(bool search, bool names);
    void step();
    void post_list();
    void timer(UINT_PTR id);
    void show_picked();
    std::string missing_reason(const GroupFiles::File& f) const;

    Host host_;
    std::shared_ptr<const extract::LoadLists> lists_;
    std::shared_ptr<const Matched> matched_;
    std::shared_ptr<const GroupFiles> files_;
    std::vector<size_t> group_view_;
    std::string group_filter_, file_filter_;
    GroupOrder group_order_ = GroupOrder::Name;
    int group_ = -1;                       ///< place in lists_->groups
    FileQuery query_;
    FileList list_;
    int picked_row_ = -1;
    int picked_file_ = -1;                 ///< place in files_->files
    Picked picked_;
    snd::Pcm sound_;
    std::optional<uint32_t> find_;         ///< find() waits for the lists
    Times times_;
    uint64_t archive_ = 0, maps_ = 0;
    std::shared_ptr<const Catalog> catalog_;
    // The names' slices, for a search by text and for the Name order.
    std::vector<uint32_t> hits_, guesses_, named_;
    Sliced work_;
    std::shared_ptr<std::vector<NameKey>> keys_;
    uint64_t work_epoch_ = 0, keys_epoch_ = 0;
    std::shared_ptr<const GroupFiles> keys_of_;   ///< what keys_ are of
    std::unordered_map<uint32_t, int> name_tries_;   ///< by base id: names that are on their way
    std::vector<size_t> name_rows_;
    double list_started_ = 0;
    unsigned read_gen_ = 0, match_gen_ = 0, group_gen_ = 0, list_gen_ = 0, pick_gen_ = 0;
    bool reading_ = false, matching_ = false, listing_ = false;
    std::unique_ptr<Impl> impl_;           // last: its results use the rest
};

} // namespace castlemist::ui::shell
