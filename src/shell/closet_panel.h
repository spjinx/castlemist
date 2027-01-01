/// @file
/// @brief The Closet page of Character Creation: ui/closet.slint over the closet's file
///        (castlemist/character/closet_store.h), its pictures and the comparison (castlemist/ui/char_closet_view.h).
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <slint.h>

#include "tools.h"  // generated from ui/tools.slint, in namespace cmtools

#include "castlemist/character/closet_store.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/char_closet_view.h"

namespace castlemist::shell {

/// What the page needs of its window (CharEditWin in tool_windows.cpp).
struct ClosetHost {
    HWND top = nullptr;
    Gw2Dat* dat = nullptr;
    castlemist::ui::char_editor::CharCreator* tool = nullptr;
    std::function<void(const std::string&)> say;   ///< the status line; everything on show is read again
    /// Builds it; @p said is for when it is there.
    std::function<void(const castlemist::ui::char_editor::ClosetChange&, const std::string& said)> wear;
    std::function<void()> place;                   ///< the 3D view has another place
};

class ClosetPanel {
public:
    /// @p ui: the window's, which lives longer than this.
    ClosetPanel(const slint::ComponentHandle<cmtools::CharEditorWindow>& ui, ClosetHost host);
    ~ClosetPanel();

    /// The character on show, or whether there is one, may be another now.
    void character_changed();
    /// Its display mode, clip or moment is another.
    void pose_changed();

    /// @name Two side by side
    /// @{
    bool comparing() const { return side_ != nullptr; }
    void place(const RECT& r);   ///< both views over @p r, the names over them
    void hide();
    std::string note() const { return side_ ? side_->note() : std::string(); }
    castlemist::ui::char_editor::SideBySide* side() { return side_.get(); }
    /// @}

    /// @name The page's buttons; also for the picture tour
    /// @{
    void ask_name();   ///< for the look on show, on the page's name line
    void save_as(const std::string& name);
    bool pick(const std::string& name);
    void wear();
    void clothes();
    void compare();
    void compare_with(const std::string& left_id, const std::string& right_id);   ///< "": the character on show
    void stop();
    void rescaled() { fill(); }   ///< the window went to a screen of another scale
    bool busy() const { return waiting_ || (pictures_ && pictures_->busy()) || (side_ && side_->busy()); }
    const castlemist::character::ClosetStore& store() const { return store_; }
    /// @}
    /// The file has changed: the Character Ripper put a look in.
    void refresh() { load(); }

private:
    void wire();
    void later(std::function<void()> fn);
    void when_ready(std::function<void()> fn, bool needed);
    void load();
    void list();
    void fill();
    cmtools::ClosetCell cell(size_t at);
    const castlemist::character::ClosetLook* current() const { return store_.find(current_); }
    void select(const std::string& id);
    void show_added(const std::string& id);
    void name_given(const std::string& name);
    void open_file();
    void save_file();
    void ask_delete();
    void menu(bool left, float x, float y);
    void lines();
    std::string name_of(const std::string& id) const;
    bool live() const;

    const slint::ComponentHandle<cmtools::CharEditorWindow>& ui_;
    ClosetHost host_;
    castlemist::character::ClosetStore store_;
    std::string load_error_;
    std::vector<std::string> found_;   // ids, as listed
    std::string current_, left_, right_;
    std::shared_ptr<slint::VectorModel<cmtools::ClosetCell>> cells_ = std::make_shared<slint::VectorModel<cmtools::ClosetCell>>();
    std::shared_ptr<slint::VectorModel<cmtools::ClosetLine>> lines_ = std::make_shared<slint::VectorModel<cmtools::ClosetLine>>();
    slint::Timer wait_timer_, fill_timer_, lines_timer_, search_timer_;
    bool waiting_ = false, was_free_ = false;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<castlemist::ui::char_editor::ClosetPictures> pictures_;
    std::unique_ptr<castlemist::ui::char_editor::SideBySide> side_;
};

} // namespace castlemist::shell
