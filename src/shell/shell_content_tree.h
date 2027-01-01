/// @file
/// @brief The shell's object tree (view kind 68, ui/content_tree.slint).
///
/// One ContentTreeViewer per App. It owns the session that reads and filters the content
/// objects (castlemist/ui/shell_content_tree.h: one worker thread), the open rows and the row
/// picked, and fills the ObjectTree global. The rows' model makes a row's text only when the
/// list draws it. The store is read the first time the page opens and is let go when the
/// archive changes. UI thread throughout.

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (ObjectTree and its structs)

#include "castlemist/ui/shell_content_tree.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class ObjectRowsModel;

class ContentTreeViewer {
public:
    explicit ContentTreeViewer(App& app);
    ~ContentTreeViewer();

    /// The classic pane applied an entry and the shell picked view kind @p kind.
    void entry_applied(int kind);
    /// Another entry opens. The tree is the archive's, not the entry's: nothing to let go of.
    /// show_file() opens the content database itself, so its filter and pending pick must stay.
    void entry_opened() {}
    /// Another archive was installed: what was read of the old one goes.
    void archive_changed();
    void shutdown();

    /// The command: shows the tree, opening the content database first when needed.
    void show();
    /// The command: the objects that use the file on show.
    void show_file();
    /// All chat links: shows this object, opening the content database first when needed.
    void show_object(const cschema::ContentObjectId& id);
    /// Whether an object uses the entry @p base; false while the objects are not read.
    bool used(uint32_t base) const;

    // ---- what the callbacks do (also driven by the tour) ----
    void set_filter(const std::string& type, const std::string& name, cm::TreeShow show);
    void pick(int row);
    void toggle(int row);
    void press(int key);
    void open_field(int i);
    void open_file(int i);

    // ---- state, for the tour ----
    const cm::ContentTreeState* state() const { return session_ ? &session_->state() : nullptr; }
    /// The newest filter's rows are on show.
    bool settled() const;
    const cm::ContentTreeRows& rows() const { return rows_; }
    const cm::TreeDetail& detail() const { return detail_; }

private:
    void ensure();
    void retire();
    void push_filter();
    void sync();
    void show_rows();
    void select(cm::TreeRow::Kind kind, uint32_t id, int row);
    /// Shows an object or folder; when the filters leave it out, they are cleared first.
    void go_to(cm::TreeRow::Kind kind, uint32_t id);
    void scroll_to_row(int row);
    void set_scroll(float y, size_t old_rows);
    void show_detail();
    void show_tooltip();
    void open_base_later(uint32_t base);

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<cm::ContentTreeSession> session_;
    /// Sessions of an earlier archive, canceled, kept until their worker ends.
    std::vector<std::unique_ptr<cm::ContentTreeSession>> retired_;
    uint64_t archive_ = 0;

    cm::TreeFilter filter_;
    cm::ContentTreeRows rows_;
    std::shared_ptr<ObjectRowsModel> model_;
    const void* view_seen_ = nullptr;
    const void* fields_seen_ = nullptr;
    /// What to show once a view without filters is there (go_to), and whether the first hit
    /// of the next view is to be picked (show_file).
    cm::TreeRow wanted_{};
    bool pick_first_ = false;
    std::optional<cschema::ContentObjectId> object_;   ///< show_object(): until a view without filters is there

    cm::TreeRow picked_{};    ///< id kNone: none
    cm::TreeDetail detail_;
    std::shared_ptr<slint::VectorModel<ObjectTreeField>> fields_ = std::make_shared<slint::VectorModel<ObjectTreeField>>();
    std::shared_ptr<slint::VectorModel<ObjectTreeFile>> files_ = std::make_shared<slint::VectorModel<ObjectTreeFile>>();

    slint::Timer type_timer_, scroll_timer_;
    float scroll_target_ = 0, scroll_old_bottom_ = 0;
    int scroll_ticks_ = 0;
};

} // namespace castlemist::shell
