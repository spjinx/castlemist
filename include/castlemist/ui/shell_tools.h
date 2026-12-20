/// @file
/// @brief The tool windows the browser shell draws itself: who opens them, and
///        which of their controls stands for which control of the classic dialog.
/// @ingroup ui
///
/// The Character Ripper (with its key manager and its look editor) and the NPC
/// catalogue each exist twice: the classic Win32 dialog (character_dialog.cpp,
/// character_keys_dialog.cpp, look_dialog.cpp, npc_dialog.cpp) and the shell's
/// Slint window over the same code (castlemist/ui/shell_character.h,
/// castlemist/ui/shell_npc.h). The classic openers ask here first: when the shell
/// registered an opener, every caller (the Tools menu, the command palette, the
/// data-status card) gets the shell's window; with the classic window
/// (--classic, or a build without the shell) nothing is registered and the
/// classic dialogs open exactly as before.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <span>
#include <string>

namespace castlemist::ui::shell {

struct ToolOpeners {
    std::function<void(HWND owner)> character;                                  ///< Tools > Character Ripper
    std::function<void(HWND owner)> npc;                                        ///< Tools > NPC catalogue
    std::function<void(HWND owner, std::function<void()> on_changed)> keys;     ///< Manage keys
};

/// Registers the shell's windows ({} takes them back: the shell is closing).
void set_tool_openers(ToolOpeners openers);
const ToolOpeners& tool_openers();

/// One control of a classic dialog and what stands for it in the shell's window.
struct ControlMap {
    const char* classic_id;   ///< the id's name in the classic source ("ID_NPC_FILTER")
    const char* classic;      ///< what the classic control is, as its dialog labels it
    const char* slint;        ///< the callback or property of the Slint window that stands for it
    const char* note;         ///< "" or how the shell's control differs
};

/// The mapping of each ported dialog, and the exported component of
/// src/shell/ui/tools.slint that carries the `slint` names.
struct DialogMap {
    const char* classic_source;   ///< file name under src/ui
    const char* id_prefix;        ///< the prefix of the dialog's control ids ("ID_NPC_")
    const char* component;        ///< the Slint window
    std::span<const ControlMap> controls;
};
std::span<const DialogMap> ported_dialogs();

/// The system's folder and save-file choosers, as the classic dialogs ask for them.
std::optional<std::wstring> pick_folder(HWND owner, const wchar_t* title);
/// @p filter: "Name (*.ext)\0*.ext\0All files\0*.*\0"; @p file: the suggested name.
std::optional<std::wstring> pick_save_file(HWND owner, const wchar_t* title, const wchar_t* filter, const wchar_t* ext,
                                           const std::wstring& file);

/// @p name with the characters a file name cannot hold replaced by '_'.
std::wstring file_safe_name(std::wstring name);

} // namespace castlemist::ui::shell
