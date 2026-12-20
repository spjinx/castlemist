/// @file
/// @brief The dialogs the browser shell draws itself: Set up castlemist (with its
///        Locations editor), Data status and Decode Chat Link.
/// @ingroup ui
///
/// In the shell each of these is a Slint window in the shell's look
/// (src/shell/ui/dialogs.slint). The classic dialog still exists, but is never
/// shown: it is the *model* of the shell's window. Its window procedure, its
/// timers and its workers run as they always did, so every step, check and action
/// behaves as in the classic window by construction. The shell's window reads
/// each of its elements off the classic control it stands for (dialog_control,
/// dialog_list) and sends each click back to that control (dialog_click), the way
/// the viewer controls do (castlemist/ui/shell_controls.h).
///
/// What a classic dialog did with a window of its own goes through the host the
/// shell registers (DialogHost): showing itself, asking a question (a message
/// box), and searching the main list. Without a host (the classic window, or a
/// build without the shell) the classic dialogs show themselves, unchanged.
///
/// The Locations editor is a modal dialog box in the classic window, so it cannot
/// be kept as a hidden model. In the shell it is a page of the setup window over
/// the same paths, pickers and checks (locations_*).
///
/// dialog_controls() lists every control of each classic dialog with the Slint
/// element that stands for it. tests/test_ui_shell_dialogs.cpp creates each
/// classic dialog and checks that every control it holds is in the list, and that
/// every Slint element named there exists in dialogs.slint.
///
/// Every function here runs on the UI thread.

#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

enum class Dialog : int { Setup = 0, DataStatus, ChatLink, Locations, Count };
inline constexpr int kDialogCount = static_cast<int>(Dialog::Count);

/// The classic window's caption.
const wchar_t* dialog_title(Dialog d);

// ------------------------------------------------------------ control ids --

// The ids of the classic controls (GetDlgCtrlID), which are also how the shell
// names them. src/ui/shell_dialogs.cpp checks them against the classic windows' own
// constants (detail/app_state.h, setup_locations.cpp).

namespace setup_ctl {
inline constexpr int kStepCount = 4;
inline constexpr int kRunFirst = 2250;       ///< + step: the step's run / cancel button
inline constexpr int kBrowse = 2254;         ///< step 1: Browse...
inline constexpr int kLoadJson = 2255;       ///< step 2: Load JSON...
inline constexpr int kBink = 2256;           ///< step 4: Use for videos
inline constexpr int kAll = 2257;            ///< Do everything / Stop
inline constexpr int kNoStartup = 2258;      ///< Don't open this at startup
inline constexpr int kStatus = 2259;         ///< Data status...
inline constexpr int kClose = 2260;
inline constexpr int kLocations = 2261;      ///< Locations...
inline constexpr int kIntro = 2262;
inline constexpr int kNote = 2263;
inline constexpr int kBinkNote = 2264;
inline constexpr int kTitleFirst = 2266;     ///< + step
inline constexpr int kStateFirst = 2270;     ///< + step
inline constexpr int kDetailFirst = 2274;    ///< + step
inline constexpr int kProgressFirst = 2278;  ///< + step (steps 2 and 3 have one)
} // namespace setup_ctl

namespace data_ctl {
inline constexpr int kList = 2201;
inline constexpr int kFix = 2202;
inline constexpr int kKeys = 2203;
inline constexpr int kRefresh = 2204;
inline constexpr int kClose = 2205;
inline constexpr int kSetup = 2206;
inline constexpr int kIntro = 2207;
inline constexpr int kNote = 2208;
} // namespace data_ctl

namespace chat_ctl {
inline constexpr int kLabel = 2068;
inline constexpr int kStatus = 2069;
inline constexpr int kInput = 2070;
inline constexpr int kDecode = 2071;
inline constexpr int kOutput = 2072;
inline constexpr int kSearchBase = 2073;
inline constexpr int kSearchFile = 2074;
inline constexpr int kClose = 2075;
inline constexpr int kResolve = 2076;
inline constexpr int kOpenIcon = 2077;
inline constexpr int kOpenModel = 2078;
inline constexpr int kRebuild = 2080;
} // namespace chat_ctl

namespace locations_ctl {
inline constexpr int kRowCount = 6;
inline constexpr int kSave = 1;          ///< IDOK
inline constexpr int kCancel = 2;        ///< IDCANCEL
inline constexpr int kBrowseFirst = 3000;  ///< + row
inline constexpr int kResetFirst = 3010;   ///< + row
inline constexpr int kIntro = 3020;
inline constexpr int kLabelFirst = 3030;   ///< + row
inline constexpr int kFieldFirst = 3040;   ///< + row: the path, or "Automatic"
} // namespace locations_ctl

// --------------------------------------------------------- the control map --

enum class DialogControlKind : int { Button, Toggle, Label, Edit, Progress, List };

/// One control of a classic dialog.
struct DialogControl {
    int id;                  ///< its control id in the classic dialog
    const char* classic;     ///< what the classic dialog shows ("Browse...", "step 2's progress bar")
    DialogControlKind kind;
    const char* slint;       ///< the element of dialogs.slint that stands for it; null with why_none
    const char* why_none;    ///< for a control with no element of its own: why
};
/// Every control of @p d's classic dialog.
const std::vector<DialogControl>& dialog_controls(Dialog d);
/// The entry of @p id, or null.
const DialogControl* find_dialog_control(Dialog d, int id);

// ---------------------------------------------------------------- the host --

/// What the shell does for the dialogs. Each call is made from classic code; the
/// shell acts on the next turn of its loop.
struct DialogHost {
    /// Show the shell's window for @p d, or raise it. Its model is open (for
    /// Locations: the editor's rows are loaded).
    std::function<void(Dialog)> present;
    /// @p d's model is gone (closed, or the Locations editor ended): hide the window.
    std::function<void(Dialog)> dismissed;
    /// A message box of @p d: @p text with the buttons of @p type (MB_OK, MB_YESNO,
    /// MB_YESNOCANCEL; MB_DEFBUTTON2/3; MB_ICON*). @p answer gets IDOK, IDYES, IDNO or
    /// IDCANCEL once, through answer_dialog().
    std::function<void(Dialog, const std::wstring& text, unsigned type, std::function<void(int)> answer)> ask;
    /// Put @p text in the shell's search box and search (the chat-link decoder's
    /// "id->base" and "id->file").
    std::function<void(const std::wstring& text)> search;
};
/// One host; an empty one clears it.
void set_dialog_host(DialogHost host);
bool dialogs_hosted();
/// The shell's window for @p d, once it exists: file pickers and tool windows the
/// dialog opens are owned by it (the model is not on show). Null clears it.
void set_dialog_window(Dialog d, HWND window);

/// @p d's classic window (the model), or null while it is closed. Locations has none.
HWND dialog_model(Dialog d);
/// True while @p d is open: its model exists, or (Locations) its editor is running.
bool dialog_open(Dialog d);

// --------------------------------------------- reading and driving a model --

/// What the shell shows for one control, read off the classic control.
struct DialogControlState {
    bool exists = false;   ///< the model is open and has the control
    bool shown = false;    ///< the classic dialog shows it (WS_VISIBLE)
    bool enabled = false;
    bool checked = false;  ///< a check box
    int tone = 0;          ///< the colour the classic dialog draws its text in: 0 plain, 1 good
                           ///< (green), 2 stale (amber), 3 bad (red), 4 running (accent), 5 muted
    int value = 0;         ///< a progress bar's position
    int max = 0;           ///< and the top of its range
    std::wstring text;
};
DialogControlState dialog_control(Dialog d, int id);

/// What one click on the classic control does (a check box is toggled first). Posted:
/// the dialog's code runs from the message loop, outside the caller, as a real click
/// does, so a file picker or a tool window it opens leaves the shell running.
void dialog_click(Dialog d, int id);
/// Sets an edit control's text (the chat link to decode).
void dialog_set_text(Dialog d, int id, const std::wstring& text);
/// Asks @p d to close, as its title bar's close button does (posted).
void dialog_close(Dialog d);

/// A list view of a classic dialog (Data status).
struct DialogListRow {
    std::vector<std::wstring> cells;
    int tone = 0;  ///< as DialogControlState::tone, for the Status cell
};
struct DialogList {
    std::vector<std::wstring> columns;
    std::vector<DialogListRow> rows;
    int selected = -1;
};
DialogList dialog_list(Dialog d, int id);
/// Selects @p row, as a click on it does.
void dialog_list_select(Dialog d, int id, int row);
/// A double click on @p row (posted).
void dialog_list_activate(Dialog d, int id, int row);

// ----------------------------------------------------- the Locations editor --

/// One row of the Locations editor while it is open.
struct LocationRow {
    std::wstring label;  ///< "Blender executable"
    std::wstring path;   ///< empty: Castlemist's default ("Automatic")
    std::wstring unset = L"Automatic";   ///< what an empty path shows ("Not set" for the Unity project)
};
std::vector<LocationRow> locations_rows();
/// Row @p row's Browse... button: the native picker, then the same check as the
/// classic dialog; a refused path is said through DialogHost::ask (posted).
void locations_browse(int row);
void locations_reset(int row);
/// Save: writes the changed paths and runs what the setup window does after a change
/// (posted). Cancel: nothing is written. Both end the editor (DialogHost::dismissed).
void locations_save();
void locations_cancel();

// ------------------------------------------------------------------ plumbing --

/// Gives @p answer to the question it belongs to, from the message loop (posted), so
/// what the answer starts (a file picker, a step) runs outside the caller.
void answer_dialog(std::function<void(int)> answer, int button);

/// The classic dialogs created without being shown, for the control-map test: opens
/// @p d as the shell does (a host that shows nothing) and returns its window, which
/// the caller destroys. For Locations it is the dialog box's own window, modeless.
HWND create_dialog_model_for_test(Dialog d);

} // namespace castlemist::ui::shell
