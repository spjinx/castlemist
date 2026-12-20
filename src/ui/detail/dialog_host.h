/// @file
/// @brief What the setup, Data status and chat-link dialogs call where they used to
///        show themselves, ask with a message box or own a picker: the classic
///        behaviour, or the browser shell's (castlemist/ui/shell_dialogs.h).
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "castlemist/ui/shell_dialogs.h"

namespace castlemist::ui {

/// Shows a dialog whose window exists, or raises it. Classic: the window itself.
/// Shell: the shell's own window for it; the classic one (@p model) stays hidden and
/// is what that window reads and drives.
void present_dialog(shell::Dialog d, HWND model);
/// The dialog's window is being destroyed (its WM_DESTROY).
void dialog_destroyed(shell::Dialog d);
/// The window a file picker or a tool window opened from @p d belongs to: the
/// shell's window for it, else @p model.
HWND dialog_owner(shell::Dialog d, HWND model);
/// A message box of @p d: @p caption and @p type are MessageBoxW's (buttons, default,
/// icon), @p answer gets the button (IDOK, IDYES, IDNO, IDCANCEL). Classic: MessageBoxW
/// owned by @p model, and @p answer runs before this returns. Shell: the question shows
/// in the shell's window and @p answer runs once a button is clicked; this returns at
/// once.
void dialog_ask(shell::Dialog d, HWND model, const std::wstring& text, const wchar_t* caption, UINT type,
                std::function<void(int)> answer = {});
/// The chat-link decoder's search in the main list. False when there is no shell to
/// take it (the caller then drives the classic search box).
bool dialog_search(const std::wstring& text);
/// Runs @p fn from the message loop, on its next turn.
void post_dialog_call(std::function<void()> fn);

// ---- what shell_dialogs.cpp asks of the dialogs' own files

/// setup_wizard.cpp: the colour of a step's state text, as DialogControlState::tone.
int setup_wizard_tone(int control_id);
/// data_status_ui.cpp: the colour of row @p row's Status cell, likewise.
int data_status_row_tone(int row);
/// setup_locations.cpp: the shell's editor is open.
bool locations_editor_open();
/// setup_locations.cpp: the classic dialog box, modeless and hidden (the control-map test).
HWND create_locations_dialog_for_test();

} // namespace castlemist::ui
