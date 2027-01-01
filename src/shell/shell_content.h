/// @file
/// @brief The shell's Game Content viewer (view kind 65, ui/content.slint).
///
/// One ContentViewer per App. It owns the content session (castlemist/ui/shell_content.h:
/// two workers, one reads the packs, one lists), turns its state into the ContentView
/// global, and keeps the place in the viewer for the window's Back and Forward. The
/// object and field lists are models of their own: a row's text is made when it is drawn.
///
/// A file link goes through App::open_base, as a click in the main list does: the file
/// is then the selected entry and gets its own viewer. There is no viewer of files here.
///
/// UI thread throughout.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (ContentView and its structs)

#include "castlemist/ui/shell_content.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class ContentObjectModel;
class ContentFieldModel;

class ContentViewer {
public:
    explicit ContentViewer(App& app);
    ~ContentViewer();

    /// Another entry starts loading: the place in the viewer is kept for Back.
    void entry_opened();
    /// The classic pane applied an entry and the shell picked view kind @p kind.
    void entry_applied(uint32_t base, int kind);
    void index_changed();
    void names_changed();
    void shutdown();

    // ---- the window's Back and Forward ----
    /// The window's history lost its steps from @p at on.
    void history_cut(size_t at) { history_.cut(at); }
    bool can_step(int by) const { return open_ && history_.can_step(by); }
    /// Goes to the object seen before (or after) a followed link; false: there is none here.
    bool step(int by);

    // ---- what the ContentView callbacks do ----
    void click_type(int row);
    void click_object(int row);
    void click_field(int row);
    void open_field(int row);
    void toggle_scope();
    void toggle_sort();
    void edit_search(const std::string& text);
    void copy_picked();
    /// Shows @p k as a followed link does.
    void go_to(const cm::ContentKey& k);

    // ---- state, for the tour ----
    bool settled() const;
    const cm::ContentDb* db() const { return db_.get(); }

private:
    friend class ContentObjectModel;
    friend class ContentFieldModel;

    void ensure_session(uint32_t base);
    void retire();          ///< lets the session and all it read go, off the UI thread
    void sync();
    void save_place();
    void show_place();
    void rebuild_types();
    void run_list();
    void push_list_head();
    void push_objects();
    void show_object();
    void push_title();
    void push_picked();
    /// Puts the lists named at the place's scroll offsets.
    void set_scrolls(bool types, bool list, bool fields);
    int own_pack() const;   ///< the entry on show, in db_->packs; -1
    cm::ContentTitle title_of(const cm::ContentKey& k) const;
    ContentObjectItem object_item(size_t i) const;
    ContentFieldItem field_item(size_t i) const;

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<cm::ContentSession> session_;
    std::vector<std::thread> closing_;       ///< each ends a retired session
    uint64_t session_archive_ = 0;           ///< cm::archive_generation() the session was made for
    std::vector<uint32_t> session_bases_;    ///< the packs it reads, without a file from disk
    bool session_listed_ = false;            ///< the index gave every pack

    cm::ContentHistory history_;
    bool open_ = false;       ///< the viewer is on show
    bool fresh_ = false;      ///< the place is new: not set to this entry's file yet
    bool restoring_ = false;  ///< the lists may still be too short for the place's scroll offsets
    bool reveal_ = false;     ///< bring the picked object's row into view when the list comes
    uint32_t base_ = 0;

    uint64_t db_seen_ = 0, list_seen_ = 0, text_seen_ = 0;
    std::shared_ptr<const cm::ContentDb> db_;
    std::shared_ptr<const std::vector<cm::ContentKey>> objects_;
    int listed_type_ = -1;    ///< the type objects_ was listed for
    std::vector<cm::ContentTypeRow> types_;
    std::vector<cm::ContentFieldRow> fields_;
    std::shared_ptr<slint::VectorModel<ContentTypeItem>> type_items_ = std::make_shared<slint::VectorModel<ContentTypeItem>>();
    std::shared_ptr<ContentObjectModel> object_model_;
    std::shared_ptr<ContentFieldModel> field_model_;

    slint::Timer search_timer_, scroll_timer_, free_timer_;
    int scroll_ticks_ = 0;
    bool scroll_types_ = false, scroll_list_ = false, scroll_fields_ = false;
};

} // namespace castlemist::shell
