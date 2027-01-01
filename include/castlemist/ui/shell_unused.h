/// @file
/// @brief Tools > Files nothing uses: the files no other file we can read links to -- the pass
///        over the archive behind a button, the list by kind, and the file picked.
/// @ingroup ui
///
/// The links come from castlemist/extract/file_links.h (1 to 5 minutes, kept in file_links.bin
/// beside the program until the archive changes) and the list from unused_files.h. The window
/// (src/shell/unused_window.cpp) reads the state after each on_change and calls the actions.
/// No Slint here. UI thread only.
#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/unused_files.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_manifests.h"
#include "castlemist/ui/sliced.h"

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_unused.cpp

inline constexpr int kAllGroups = -1;
enum class UnusedColumn : int { FileId = 0, Type = 1, Size = 2, Lists = 3 };

struct UnusedQuery {
    int group = kAllGroups;             ///< an extract::UnusedGroup
    ManifestSearch search;              ///< by an id, or a part of a type, a load list or a name
    std::vector<uint32_t> name_hits;    ///< sorted base ids the main list's name search found
    UnusedColumn column = UnusedColumn::Size;
    bool ascending = false;
};
struct UnusedList {
    std::vector<uint32_t> tops;         ///< places in UnusedReport::tops
    std::vector<uint32_t> inside;       ///< those the search found only by a file under them, sorted
    std::array<size_t, extract::kUnusedGroups> counts{};   ///< per group: tops the search leaves
    size_t all = 0;
    size_t files = 0;                   ///< of the tops listed, with what stands under them
    uint64_t bytes = 0;
};
UnusedList list_unused(const extract::UnusedReport& r, const UnusedQuery& q);

/// "1 minute 51 seconds"
std::string spoken_time(double seconds);

// ---- the window's model

class UnusedTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Files = 1, Detail = 2, Status = 4 };

    enum class State {
        NoArchive,   ///< open Gw2.dat first
        NoIndex,     ///< and an index of it
        Reading,     ///< the kept result, or the list after a pass
        Ask,         ///< there is none: the button
        Scanning,
        Ready,
        Failed,      ///< message() says why
    };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;               ///< "" when none is open
        std::function<uint64_t()> archive;                   ///< moves when another one is opened
        std::function<std::string()> revision;               ///< the archive's, as the index has it
        std::function<uint64_t()> index;                     ///< moves with the index; 0: none that may answer
        std::function<void(SharedList<MftData>&, SharedList<MftFileIdData>&)> tables;   ///< the open archive's
        std::function<bool(std::vector<db::CatalogInput>&)> rows;                         ///< on a worker
        std::function<std::shared_ptr<const nlohmann::json>()> struct_template;           ///< on a worker
        std::function<std::filesystem::path()> cache, program, local_dat;
        std::function<RowName(uint32_t base, bool fetch)> name;
        std::function<Sliced(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses)> search;
        std::function<void(uint32_t base)> open;             ///< in the main window's viewer
    };
    static Host app_host();

    struct Row {
        std::string name, note, type, file_id, size, lists;
        int tone = 0;
        bool guess = false;
        bool member = false;     ///< stands under the file above it
        bool can_unfold = false, unfolded = false;
        int kind = 0;            ///< its extract::UnusedGroup, for a sign where there is no picture
    };
    struct Tab {
        int group = kAllGroups;
        std::string label;
        size_t count = 0;
    };
    enum class PictureState { None = 0, Loading = 1, Ready = 2, Failed = 3 };
    struct Picked {
        bool any = false, can_play = false;
        std::string title, line, ids, note, caption, text;
        PictureState state = PictureState::None;
        ripper::ImageRgba picture;
    };
    static constexpr int kPicture = 320;      ///< the picked file's picture, pixels a side

    explicit UnusedTool(Host host);
    ~UnusedTool();
    UnusedTool(const UnusedTool&) = delete;
    UnusedTool& operator=(const UnusedTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_row;   ///< that row has its name or its picture now

    /// Shows the kept result of the open archive, or asks for a pass.
    void start();
    /// The pass over the archive, again when there is a result.
    void scan();
    void cancel();

    State state() const { return state_; }
    bool busy() const { return state_ == State::Reading || state_ == State::Scanning || listing_; }
    /// 0..1 of the pass; -1 while nothing counts.
    float progress() const;
    /// The one line about what goes on, or what the list is of.
    std::string status() const;
    /// What the middle of the window says when there is no list.
    std::string message() const;
    /// What was missing for a better answer: "" or a sentence or two.
    std::string warning() const;

    std::vector<Tab> tabs() const;
    int group() const { return query_.group; }
    void pick_group(int group);
    const std::string& filter() const { return filter_; }
    void filter_files(const std::string& typed);
    UnusedColumn column() const { return query_.column; }
    bool ascending() const { return query_.ascending; }
    void sort_by(UnusedColumn column);
    /// "945 models with 1,650 files under them, 812 MB"
    std::string files_line() const;

    size_t row_count() const { return rows_.size(); }
    Row row(size_t at);
    /// The row's small picture; null while it is not drawn, or when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const ripper::ImageRgba* small_picture(size_t at, int side);
    /// Shows or hides what stands under the file of row @p at.
    void unfold(size_t at);

    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    void open_picked();
    void play();

    /// Writes the files listed, with what stands under them: a table for .csv, else plain text.
    bool save(const std::filesystem::path& file, std::string& error) const;

    const extract::UnusedReport* report() const { return report_.get(); }

private:
    struct Impl;
    struct Line {
        uint32_t item = 0, top = 0;   ///< places in the report's items and tops
    };
    void emit(unsigned changed);
    void set_state(State s);
    void make_report(std::shared_ptr<extract::LinkGraph> links, bool from_cache);
    void clear();
    void list();
    void show_list();
    void fill_rows();
    void timer(UINT_PTR id);
    void draw_more(int lane);
    void show_picked();
    bool same_archive() const { return host_.archive() == archive_; }

    Host host_;
    State state_ = State::NoArchive;
    std::string error_;
    std::shared_ptr<const extract::UnusedReport> report_;
    UnusedQuery query_;
    std::string filter_;
    UnusedList list_;
    std::vector<Line> rows_;
    std::unordered_set<uint32_t> unfolded_;   ///< tops
    int picked_row_ = -1;
    int picked_item_ = -1;
    Picked picked_;
    snd::Pcm sound_;
    uint64_t archive_ = 0, index_ = 0;
    // The search among the names, in slices.
    std::vector<uint32_t> hits_, guesses_;
    Sliced work_;
    bool listing_ = false;
    // The rows' small pictures, by base id, the last used first.
    struct Small {
        ripper::ImageRgba picture;
        std::list<uint32_t>::iterator place;
    };
    int small_side_ = 0;
    std::unordered_map<uint32_t, Small> small_;
    std::list<uint32_t> small_order_;
    // Pictures and models are drawn apart: a large model takes seconds.
    struct Lane {
        std::vector<size_t> wanted;           ///< rows asked for, the newest last
        bool drawing = false;
    };
    std::array<Lane, 2> lanes_;
    std::unordered_map<uint32_t, int> name_tries_;
    std::vector<size_t> name_rows_;
    unsigned generation_ = 0, pick_generation_ = 0, small_generation_ = 0;
    std::unique_ptr<Impl> impl_;              // last: its results use the rest
};

} // namespace castlemist::ui::shell
