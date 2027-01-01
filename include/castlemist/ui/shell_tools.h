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

namespace castlemist::chat {
struct LookLink;
}
namespace castlemist::npc {
struct NpcRecord;
}
namespace castlemist::look {
struct SavedLook;
}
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
    /// Tools > Music player (castlemist/ui/shell_music.h). It has no classic dialog.
    std::function<void(HWND owner)> music;
    /// Tools > Files nothing uses (castlemist/ui/shell_unused.h). It has no classic dialog.
    std::function<void(HWND owner)> unused;
    /// Tools > Search by picture (castlemist/ui/shell_picture_search.h). It has no classic dialog.
    std::function<void(HWND owner)> picture_search;
    /// File > Export for 3D Printing, for the model on show (castlemist/ui/shell_print.h). It has no classic dialog.
    std::function<void(HWND owner)> print3d;
    /// File > Export Simple OBJ, for the model on show (castlemist/ui/shell_simple_obj.h). It has no classic dialog.
    std::function<void(HWND owner)> simple_obj;
    /// Tools > Pose the model on show (castlemist/ui/shell_pose.h). It has no classic dialog.
    std::function<void(HWND owner)> pose;
    /// Tools > Shaders in the game program (castlemist/ui/shell_exe_shaders.h). It has no classic dialog.
    std::function<void(HWND owner)> exe_shaders;
    /// Tools > Spoken lines (castlemist/ui/shell_spoken.h). It has no classic dialog.
    std::function<void(HWND owner)> spoken;
    /// Tools > Achievements (castlemist/ui/shell_achievements.h). It has no classic dialog.
    std::function<void(HWND owner)> achievements;
    /// Tools > Gem Store (castlemist/ui/shell_gem_store.h). It has no classic dialog.
    std::function<void(HWND owner)> gem_store;
    /// Tools > Compare (castlemist/ui/shell_compare.h). It has no classic dialog.
    std::function<void(HWND owner)> compare;
    /// Tools > Mounts and more (castlemist/ui/shell_mounts.h). It has no classic dialog.
    std::function<void(HWND owner)> mounts;
    /// Tools > Museum (castlemist/ui/shell_museum.h). It has no classic dialog.
    std::function<void(HWND owner)> museum;
    /// Tools > Emotes and finishers (castlemist/ui/shell_emotes.h). It has no classic dialog.
    std::function<void(HWND owner)> emotes;
    /// Tools > All about it (castlemist/ui/shell_one_page.h). It has no classic dialog.
    std::function<void(HWND owner)> one_page;
    /// Tools > Builds (castlemist/ui/shell_builds.h). It has no classic dialog.
    std::function<void(HWND owner)> builds;
    /// Tools > World map (castlemist/ui/shell_world_map.h). It has no classic dialog.
    std::function<void(HWND owner)> world_map;
    /// Tools > Find a prop (castlemist/ui/shell_prop_finder.h). It has no classic dialog.
    std::function<void(HWND owner)> find_prop;
    /// Tools > Collectibles (castlemist/ui/shell_collectibles.h). It has no classic dialog.
    std::function<void(HWND owner)> collectibles;
    /// Tools > Books (castlemist/ui/shell_books.h). It has no classic dialog.
    std::function<void(HWND owner)> books;
    /// Tools > Dialogs (castlemist/ui/shell_talks.h). It has no classic dialog.
    std::function<void(HWND owner)> talks;
    /// Tools > Skill preview (castlemist/ui/shell_skills.h). It has no classic dialog.
    std::function<void(HWND owner)> skill_preview;
    /// Tools > Transformations (castlemist/ui/shell_transformations.h). It has no classic dialog.
    std::function<void(HWND owner)> transformations;
    /// Tools > Add-ons (castlemist/ui/shell_addons.h). It has no classic dialog.
    std::function<void(HWND owner)> addons;
    /// Tools > Recipes (castlemist/ui/shell_recipes.h). It has no classic dialog.
    std::function<void(HWND owner)> recipes;
    /// Tools > Stories (castlemist/ui/shell_stories.h). It has no classic dialog.
    std::function<void(HWND owner)> stories;
    /// Tools > Favorites (castlemist/ui/shell_favorites.h). It has no classic dialog.
    std::function<void(HWND owner)> favorites;
    /// Tools > All chat links (castlemist/ui/shell_chat_links.h). It has no classic dialog.
    std::function<void(HWND owner)> chat_links;
    /// Tools > Guild emblem (castlemist/ui/shell_emblem.h). It has no classic dialog.
    std::function<void(HWND owner)> guild_emblem;
    std::function<void(HWND owner, std::function<void()> on_changed)> keys;     ///< Manage keys
    /// Tools > Character Creation: the editor (castlemist/ui/char_editor.h) over the
    /// open archive, with a 3D pane of its own (castlemist/ui/char_creator.h). It
    /// has no classic dialog: with no shell the command says it needs the shell.
    std::function<void(HWND owner, Gw2Dat& dat)> char_editor;
    /// After char_editor opened the window: build this ripped character in it (the
    /// Character Ripper's "Game 1:1" button), its face, hair, ears and colours from @p look, in @p outfit over its armor. Waits for the window when it is new.
    /// @p numbers: the game's own numbers @p look was made from (a figure on a stand), else null.
    std::function<void(const castlemist::character::CharacterManifest& manifest,
                       const castlemist::ripper::AssemblyOptions& look,
                       const castlemist::character::WornOutfit& outfit,
                       const castlemist::look::SavedLook* numbers)> char_editor_build;
    /// After char_editor opened the window: put this wardrobe link on the race chosen there.
    std::function<void(const castlemist::chat::LookLink& link)> char_editor_wardrobe;
    /// After char_editor opened the window: put this NPC's look on (castlemist/ui/char_npc_look.h). @p name: for the
    /// window's words. @p whole: its race, face and body too, not its clothes alone.
    std::function<void(const castlemist::npc::NpcRecord& npc, const std::string& name, bool whole)> char_editor_npc;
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
