/// @file
/// @brief The shell's own dialogs (ui/dialogs.slint): Set up castlemist with its
///        Locations editor, Data status and Decode Chat Link.
///
/// Each is a Slint window over the classic dialog of the same name, which is
/// never shown and stays the model (castlemist/ui/shell_dialogs.h): this file
/// shows the window when the classic code asks (the DialogHost it registers),
/// copies every control's state into it ten times a second and after each click,
/// and sends each click back to the control it stands for. A question the classic
/// dialog asked with a message box is drawn over the window and answered later.
///
/// Every Slint call is made from Slint's loop (a callback, a timer, or
/// slint::invoke_from_event_loop): the host's functions are called from classic
/// code and only queue.

#pragma once

#include <windows.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint, which exports ui/dialogs.slint

#include "castlemist/ui/shell_dialogs.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class Dialogs {
public:
    explicit Dialogs(App& app);
    ~Dialogs();
    Dialogs(const Dialogs&) = delete;
    Dialogs& operator=(const Dialogs&) = delete;

    /// The three windows (the Locations editor is a page of the setup window).
    static constexpr int kWindows = 3;
    /// The window @p d is drawn in.
    static int window_of(cm::Dialog d) { return d == cm::Dialog::Locations ? 0 : static_cast<int>(d); }

    /// The colours and the title bar, after View > Theme changed them.
    void apply_palette();
    /// Copies every open dialog's controls into its window.
    void refresh();

    // What the screenshot tour reads (shell_tour_dialogs.cpp).
    /// The window of @p d, or null while it is not on show.
    HWND window(cm::Dialog d) const;
    bool prompt_open(cm::Dialog d) const { return !prompts_[static_cast<size_t>(window_of(d))].empty(); }
    std::wstring prompt_text(cm::Dialog d) const;
    /// Answers the question on show in @p d's window, as a click on its button does.
    void answer(cm::Dialog d, int button);
    /// Types @p link into the decoder's link box.
    void set_link(const std::string& link);
    /// How many windows were shown since the start (the tour's log).
    int presented = 0;

private:
    struct Prompt {
        std::wstring text;
        unsigned type = 0;
        std::function<void(int)> answer;
    };

    void present(cm::Dialog d);
    void dismissed(cm::Dialog d);
    void ask(cm::Dialog d, std::wstring text, unsigned type, std::function<void(int)> answer);
    void search(const std::wstring& text);
    /// A click on the element of control @p id.
    void click(cm::Dialog d, int id);
    /// The title bar's close button, or Escape.
    slint::CloseRequestResponse close_requested(int window);
    void show_window(int window);
    void hide_window(int window);
    /// Once the window has its HWND: its owner, icon, title bar and place.
    void dress(int window);
    void show_prompt(int window);
    void refresh_setup();
    void refresh_data();
    void refresh_chat();

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::optional<slint::ComponentHandle<SetupDialog>> setup_;
    std::optional<slint::ComponentHandle<DataStatusDialog>> data_;
    std::optional<slint::ComponentHandle<ChatLinkDialog>> chat_;
    std::array<bool, kWindows> shown_{};
    std::array<HWND, kWindows> hwnd_{};
    std::array<std::vector<Prompt>, kWindows> prompts_;  ///< the last one is on show
    std::shared_ptr<slint::VectorModel<DlgStep>> steps_ = std::make_shared<slint::VectorModel<DlgStep>>();
    std::shared_ptr<slint::VectorModel<DlgLocation>> locations_ = std::make_shared<slint::VectorModel<DlgLocation>>();
    std::shared_ptr<slint::VectorModel<DlgRow>> rows_ = std::make_shared<slint::VectorModel<DlgRow>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> columns_ =
        std::make_shared<slint::VectorModel<slint::SharedString>>();
    std::vector<std::vector<std::wstring>> row_cells_;  ///< what rows_ shows, to change only what changed
    std::vector<int> row_tones_;
    slint::Timer timer_, copied_timer_;
};

/// CASTLEMIST_SHELL_TOUR_SET=dialogs or =scroll with CASTLEMIST_SHELL_TOUR=<dir>: a
/// screenshot tour of the dialogs in each of their states, or of every scroll bar of
/// the preview pane, into <dir> with a tour.txt (shell_tour_dialogs.cpp). Null when
/// the variable names neither; the shell's own tour runs then.
std::shared_ptr<void> make_dialog_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
