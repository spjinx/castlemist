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

struct Gw2Dat;
namespace castlemist::character {
struct CharacterManifest;
struct WornOutfit;
}

#include <functional>
#include <optional>
#include <span>
#include <string>

namespace castlemist::ripper {
struct AssemblyOptions;
}

namespace castlemist::ui::shell {

struct ToolOpeners {
    std::function<void(HWND owner)> character;                                  ///< Tools > Character Ripper
    std::function<void(HWND owner)> npc;                                        ///< Tools > NPC catalogue
    /// Tools > Armor sets (castlemist/ui/shell_armor.h). It has no classic dialog.
    std::function<void(HWND owner)> armor;
    /// Tools > What's new (castlemist/ui/shell_whats_new.h). It has no classic dialog.
    std::function<void(HWND owner)> whats_new;
    /// The archive, its index or the index's history is another one now: its open window reads again.
    std::function<void()> whats_new_again;
    /// Tools > Manifests (castlemist/ui/shell_manifests.h). It has no classic dialog.
    std::function<void(HWND owner)> manifests;
    std::function<void(HWND owner, std::function<void()> on_changed)> keys;     ///< Manage keys
    /// Tools > Character Creation: the editor (castlemist/ui/char_editor.h) over the
    /// open archive, with a 3D pane of its own (castlemist/ui/char_creator.h). It
    /// has no classic dialog: with no shell the command says it needs the shell.
    std::function<void(HWND owner, Gw2Dat& dat)> char_editor;
    /// After char_editor opened the window: build this ripped character in it (the
    /// Character Ripper's "Game 1:1" button), its face, hair, ears and colours from @p look, in @p outfit over its armor. Waits for the window when it is new.
    std::function<void(const castlemist::character::CharacterManifest& manifest,
                       const castlemist::ripper::AssemblyOptions& look,
                       const castlemist::character::WornOutfit& outfit)> char_editor_build;
    /// Another archive was put in the Gw2Dat char_editor was given: its character and what it was
    /// reading go, before anything else runs. Whether its window is open.
    std::function<bool()> char_editor_archive;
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
