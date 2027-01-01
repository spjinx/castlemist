/// @file
/// @brief The shell's tool windows: their openers and their control mapping
///        (castlemist/ui/shell_tools.h).

#include "castlemist/ui/shell_tools.h"

#include <shlobj.h>

#include <commdlg.h>

#include <cwchar>

namespace castlemist::ui::shell {
namespace {

ToolOpeners g_openers;

// ---- NPC catalogue (npc_dialog.cpp) -> NpcWindow --------------------------------------
constexpr ControlMap kNpc[] = {
    {"ID_NPC_FILTER", "Filter (id, codename, race, model, skill name)", "filter-edited", "one search box: also names, families, file numbers and words an NPC says"},
    {"ID_NPC_CREATURES", "Creatures list (Body, NPCs)", "group-picked", "by body, or by family"},
    {"ID_NPC_LIST", "NPCs list (Id, Name, Codename, Race, Weapons, Skills)", "npc-picked",
     "selecting an NPC also loads its preview; its code name, race and weapons stand in the About tab"},
    {"ID_NPC_CLIPS", "Clips list", "clip-picked", "a click plays the clip in the preview"},
    {"ID_NPC_SHOW_CLIPS", "Show clips", "clips-toggled",
     "Show details: its page, skills, clips, files and voice lines, in tabs"},
    {"ID_NPC_OPEN_MODEL", "Open model", "open-model", ""},
    {"ID_NPC_EXPORT", "Export...", "export-npc", "runs on the worker, not the UI thread"},
    {"ID_NPC_UNITY", "Export to Unity...", "export-unity", ""},
    {"ID_NPC_BODY", "Hide body under armor", "whole-body-toggled", "for both exports; off at the start"},
    {"ID_NPC_CLOSE", "Close", "close-window", ""},
    {"ID_NPC_FETCH_NAMES", "Fetch names (GW2 API)", "fetch-names", ""},
};

// ---- Character Ripper (character_dialog.cpp) -> RipperWindow --------------------------
constexpr ControlMap kCharacter[] = {
    {"ID_CH_KEY_COMBO", "API key", "key-open", "a choice button with a native menu"},
    {"ID_CH_MANAGE", "Manage keys...", "manage-keys", ""},
    {"ID_CH_FETCH", "Fetch characters", "fetch-characters", ""},
    {"ID_CH_CHAR_LIST", "Character", "character-picked", "a list beside the preview instead of a drop-down"},
    {"ID_CH_TAB_COMBO", "Equipment tab", "tab-open", "a choice button with a native menu"},
    {"ID_CH_TABLE", "Pieces table (Slot, Item, Skin, Dyes, Status)", "piece-picked",
     "a double click opens the model (piece-opened)"},
    {"ID_CH_OPEN_MODEL", "Open model", "open-model", ""},
    {"ID_CH_SAVE", "Save manifest...", "save-manifest", ""},
    {"ID_CH_CLOSE", "Close", "close-window", ""},
    {"ID_CH_BUILD_MAP", "Build map", "build-map", ""},
    {"ID_CH_EXPORT", "Export pieces...", "export-pieces", ""},
    {"ID_CH_ASSEMBLE", "Export character...", "export-character", ""},
    {"ID_CH_COMBINE", "Combine into one file", "combine-toggled", ""},
    {"ID_CH_HIDE_COVERED", "Hide body under armor", "hide-covered-toggled", ""},
    {"ID_CH_EDIT_LOOK", "Edit look...", "look-toggled", "the look editor is a panel of the same window"},
    {"ID_CH_VRCHAT", "Export for VRChat...", "export-vrchat", ""},
    {"ID_CH_UNITY", "Export to Unity...", "export-unity", ""},
};

// ---- Edit look (look_dialog.cpp) -> RipperWindow's look panel -------------------------
constexpr ControlMap kLook[] = {
    {"ID_LK_TAB0", "Face / Hair / Ears / Pattern / Face details / Beard tabs", "look-tab-picked", ""},
    {"ID_LK_SLIDER0", "Face detail sliders", "face-slider-moved", ""},
    {"ID_LK_GRID", "Picture grid", "look-option-picked", ""},
    {"ID_LK_SWATCH0", "Skin / Hair / Hair 2 / Eyes / Pattern / Glow swatches", "look-colour-picked",
     "the palette opens inside the panel (palette-picked), not as a popup"},
    {"ID_LK_GLOW", "Glow intensity", "glow-moved", ""},
    {"ID_LK_SAVE", "Save look", "save-look", ""},
    {"ID_LK_CLOSE", "Close", "look-toggled", "closes the panel"},
    {"ID_LK_PHYSIQUE", "Physique", "physique-open", "a choice button with a native menu"},
};

// ---- Manage keys (character_keys_dialog.cpp) -> KeysWindow ----------------------------
constexpr ControlMap kKeys[] = {
    {"ID_CK_LIST", "Saved keys", "key-picked", ""},
    {"ID_CK_NAME", "Name", "name-edited", ""},
    {"ID_CK_KEY", "API key", "key-host-w",
     "a native password field over the placeholder: the key never becomes a Slint string"},
    {"ID_CK_SHOW", "Show key", "show-toggled", ""},
    {"ID_CK_SAVE", "Save / Add", "save-key", ""},
    {"ID_CK_RENAME", "Rename", "rename-key", ""},
    {"ID_CK_REMOVE", "Remove", "remove-key", "asks again in the window instead of a message box"},
    {"ID_CK_CLOSE", "Close", "close-window", ""},
};

constexpr DialogMap kDialogs[] = {
    {"npc_dialog.cpp", "ID_NPC_", "NpcWindow", kNpc},
    {"character_dialog.cpp", "ID_CH_", "RipperWindow", kCharacter},
    {"look_dialog.cpp", "ID_LK_", "RipperWindow", kLook},
    {"character_keys_dialog.cpp", "ID_CK_", "KeysWindow", kKeys},
};

} // namespace

void set_tool_openers(ToolOpeners openers) { g_openers = std::move(openers); }

const ToolOpeners& tool_openers() { return g_openers; }

std::span<const DialogMap> ported_dialogs() { return kDialogs; }

std::optional<std::wstring> pick_folder(HWND owner, const wchar_t* title) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return std::nullopt;
    wchar_t folder[MAX_PATH] = L"";
    const bool ok = SHGetPathFromIDListW(pidl, folder);
    CoTaskMemFree(pidl);
    if (!ok) return std::nullopt;
    return std::wstring(folder);
}

std::optional<std::wstring> pick_save_file(HWND owner, const wchar_t* title, const wchar_t* filter, const wchar_t* ext,
                                           const std::wstring& file) {
    wchar_t path[MAX_PATH] = L"";
    swprintf(path, MAX_PATH, L"%ls", file.c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = ext;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return std::nullopt;
    return std::wstring(path);
}

std::wstring file_safe_name(std::wstring name) {
    for (wchar_t& c : name)
        if (wcschr(L"\\/:*?\"<>|", c)) c = L'_';
    return name;
}

} // namespace castlemist::ui::shell
