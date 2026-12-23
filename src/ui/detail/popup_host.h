/// @file
/// @brief What the classic popups call where they used to show themselves, own a
///        picker or run a modal loop: the classic behaviour, or the browser
///        shell's (castlemist/ui/shell_popups.h).
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "castlemist/ui/shell_popups.h"

namespace castlemist::ui {

/// True when the shell draws @p p in a window of its own: @p model (the classic
/// window, created and left hidden; null for Materials) is registered as its model
/// and the shell's window is shown or raised. False in the classic window: the
/// caller then shows or raises @p model as it always did.
bool present_in_shell(shell::Popup p, HWND model);
/// The popup's classic window is being destroyed (its WM_DESTROY), or Materials closed.
void popup_gone(shell::Popup p);
/// The window a picker opened from @p p belongs to: the shell's window for it,
/// else @p model.
HWND popup_owner(shell::Popup p, HWND model);
/// Runs @p fn from the message loop, on its next turn.
void post_popup_call(std::function<void()> fn);
/// MessageBoxW with only an OK button: the shell's own notice when it draws them
/// (it returns at once), else MessageBoxW.
void popup_notice(HWND owner, const std::wstring& text, const wchar_t* caption, UINT type);
/// A yes/no question: the shell's own window when it draws them (@p answer runs later,
/// from the message loop; a close is no), else MessageBoxW with Yes and No (@p answer
/// runs before this returns). @p yes and @p no label the shell's buttons ("Replace").
/// With @p closed, a closed question calls that instead of @p answer, and the message box
/// has a Cancel.
void popup_ask(HWND owner, const std::wstring& text, const wchar_t* caption, const std::wstring& yes,
               const std::wstring& no, std::function<void(bool)> answer, std::function<void()> closed = {});

// ---- the Materials window (shell_materials.cpp): Dear ImGui in the classic
//      window, a view-model for the shell's own window.

/// Opens (or raises) the shell's Materials window. False when there is no shell:
/// the caller then opens the classic one.
bool open_materials_in_shell();
/// Closes the shell's Materials window, if it is open.
void close_material_dialog();
/// The model on show changed (material_window_model_changed).
void materials_view_model_changed();

} // namespace castlemist::ui
