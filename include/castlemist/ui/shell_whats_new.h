/// @file
/// @brief Tools > What's new: the list behind the shell's window -- the updates seen, what
///        each brought, the filters, the pictures and the entry picked.
/// @ingroup ui
///
/// The list is castlemist/db/whats_new.h's, read from the history beside the index. Reading
/// it, comparing items and skins and drawing the pictures run on workers; the window
/// (src/shell/tool_windows.cpp) reads the state after each on_change and calls the actions.
/// No Slint here. UI thread only.
#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/db/whats_new.h"
#include "castlemist/ripper/atlas.h"

namespace castlemist::ui::shell {

class WhatsNewTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Updates = 1, List = 2, Status = 4, Detail = 8 };
    enum class Map { Ready, Building, Missing };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;               ///< "" when none is open
        std::function<std::filesystem::path()> history;      ///< empty when no index of the open archive is
        std::function<Map(HWND notify)> ensure_map;          ///< the content map; tells @p notify when built
        std::function<void(const std::filesystem::path&)> note_content;  ///< a worker: records the map's items and skins
        std::function<std::string(const db::NewsEntry&)> name;           ///< what the lists call it; "" = nothing
        std::function<bool(uint32_t file_id)> open_file;     ///< in the viewer; false when it is not in the archive
        std::function<std::filesystem::path()> map_notes;    ///< what the maps were like before (db/map_note_store.h)
        std::function<std::string()> maps_line;              ///< what to say of those notes; "" = nothing
        std::function<void(uint32_t file_id, const std::string& revision)> show_map;  ///< in the Map window, against that version
    };
    static Host app_host();

    struct Row {
        std::string name, detail;
        db::Change change = db::Change::New;
        db::NewsCategory category = db::NewsCategory::Other;
    };
    enum class PictureState { None, Loading, Ready, Failed };
    struct Side {
        PictureState state = PictureState::None;
        ripper::ImageRgba picture;
        std::string caption;   ///< "512 x 512, Texture, 341 KB"
    };
    struct Picked {
        bool any = false, can_open = false;
        bool can_show = false;   ///< a map, and what changed on it can be shown
        std::string title, line, note;
        Side before, now;      ///< before: only for what changed or is gone
    };

    static constexpr int kLarge = 256;   ///< the sides of the picked one's pictures, pixels

    explicit WhatsNewTool(Host host = app_host());
    ~WhatsNewTool();
    WhatsNewTool(const WhatsNewTool&) = delete;
    WhatsNewTool& operator=(const WhatsNewTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_picture;   ///< that row's picture came

    /// Reads the history of the open index. Again when the index, its history or the archive
    /// changed: what was still being read is dropped, and the update, the filters and the
    /// entry picked stay where the new list has them.
    void start();

    /// The updates, newest first: "2026-12-20".
    const std::vector<std::string>& updates() const { return updates_; }
    int update() const { return update_; }   ///< -1: none, or it could not be read
    void pick_update(int at);

    /// Entries of a category under the change filter; -1: all categories.
    size_t count(int category) const;
    /// Entries of a change under the category filter; -1: all changes.
    size_t change_count(int change) const;
    int category() const { return category_; }
    void pick_category(int category);
    int change() const { return change_; }
    void pick_change(int change);

    size_t row_count() const { return rows_.size(); }
    Row row(size_t at) const;
    const db::NewsEntry& entry(size_t at) const { return news_.entries[rows_[at]]; }
    /// The row's small picture, or null: none yet (it is asked for), or none at all.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const ripper::ImageRgba* picture(size_t at, int side);
    /// Pictures asked for and not drawn yet.
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }

    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    void open_picked();
    /// The map picked, in the Map window with what changed on it.
    void show_picked();

    const std::string& status() const { return status_; }
    /// Why the list is empty.
    const std::string& empty_text() const { return empty_; }
    bool busy() const { return busy_; }

private:
    struct Impl;
    void new_worker();
    void clear_list();
    void emit(unsigned changed);
    void compare_content();
    void load();
    void fill();
    void next_picture();
    void tell_map(const db::NewsEntry& n);

    Host host_;
    std::vector<db::ArchiveRevision> revisions_;
    std::vector<std::string> updates_;
    db::WhatsNew news_;
    std::vector<size_t> rows_;
    int side_ = 0;                                             // of the rows' pictures
    std::unordered_map<size_t, ripper::ImageRgba> pictures_;   // by entry; an empty one: none
    std::vector<size_t> wanted_;                               // the newest wish last
    Picked picked_;
    std::string status_, empty_, map_note_;
    std::string error_;                                        // why news_ could not be read
    std::string source_;                                       // the archive and history news_ is of
    int update_ = -1, category_ = -1, change_ = -1, picked_row_ = -1;
    unsigned generation_ = 0;                                  // of load(): the newest one counts
    unsigned list_ = 0;                                        // of news_: what an entry's number is of
    unsigned pick_generation_ = 0;
    bool busy_ = false, drawing_ = false, map_wait_ = false;
    std::unique_ptr<Impl> impl_;                               // last: its results use the rest
};

/// "341 KB", "1.2 MB"; empty for 0.
std::string file_size_text(uint64_t bytes);

} // namespace castlemist::ui::shell
