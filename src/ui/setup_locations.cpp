/// @file
/// @brief Optional per-user paths for the setup wizard and exporters.

#include "detail/app_state.h"
#include "detail/setup_locations.h"

#include "castlemist/core/text.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/vrchat.h"

#include <commdlg.h>
#include <shlobj.h>

#include <array>
#include <filesystem>

namespace castlemist::ui {
namespace {

namespace fs = std::filesystem;

enum class Pick { ExistingFile, Destination, Folder };

struct Location {
    const wchar_t* key;
    const wchar_t* label;
    Pick pick;
    const wchar_t* filter;
    const wchar_t* extension;
};

constexpr std::array kLocations = {
    Location{L"BlenderExe", L"Blender executable", Pick::ExistingFile, L"Blender executable\0blender.exe\0", L"exe"},
    Location{L"BlenderScripts", L"Blender scripts folder", Pick::Folder, nullptr, nullptr},
    Location{L"TemplatePath", L"Struct template JSON", Pick::Destination, L"JSON file (*.json)\0*.json\0", L"json"},
    Location{L"IndexPath", L"Index database", Pick::Destination, L"Index database (*.db)\0*.db\0", L"db"},
    Location{L"BinkDll", L"Bink video DLL", Pick::ExistingFile, L"Bink runtime\0bink2w64.dll\0", L"dll"},
};

constexpr int kBrowse = 3000;
constexpr int kReset = 3010;
constexpr short kWidth = 410;
constexpr short kHeight = 136;

struct DialogState {
    std::array<std::wstring, kLocations.size()> paths;
    std::array<HWND, kLocations.size()> fields{};
};

void show_path(DialogState& state, size_t i) {
    const auto& path = state.paths[i];
    SetWindowTextW(state.fields[i], path.empty() ? L"Automatic" : path.c_str());
    SendMessageW(state.fields[i], EM_SETSEL, 0, 0);
}

std::wstring pick_path(HWND owner, const Location& location, const std::wstring& current) {
    wchar_t path[MAX_PATH]{};
    if (location.pick == Pick::Folder) {
        BROWSEINFOW browse{};
        browse.hwndOwner = owner;
        browse.lpszTitle = L"Select the folder containing the Castlemist Blender scripts.";
        browse.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE item = SHBrowseForFolderW(&browse);
        if (!item) return {};
        const bool got_path = SHGetPathFromIDListW(item, path);
        CoTaskMemFree(item);
        return got_path ? path : L"";
    }

    if (current.size() < std::size(path)) wcscpy_s(path, current.c_str());
    OPENFILENAMEW picker{};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = owner;
    picker.lpstrFile = path;
    picker.nMaxFile = MAX_PATH;
    picker.lpstrTitle = location.label;
    picker.lpstrFilter = location.filter;
    picker.lpstrDefExt = location.extension;
    picker.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (location.pick == Pick::ExistingFile) picker.Flags |= OFN_FILEMUSTEXIST;
    const bool picked = location.pick == Pick::Destination ? GetSaveFileNameW(&picker) : GetOpenFileNameW(&picker);
    return picked ? path : L"";
}

std::wstring validate_path(size_t index, const std::wstring& value) {
    const fs::path path(value);
    std::error_code error;
    switch (static_cast<SetupLocation>(index)) {
    case SetupLocation::Blender:
        if (_wcsicmp(path.filename().c_str(), L"blender.exe") != 0 ||
            !fs::is_regular_file(path, error))
            return L"Select an installed blender.exe.";
        break;
    case SetupLocation::BlenderScripts:
        if (!fs::is_regular_file(path / L"castlemist_vrchat.py", error) ||
            !fs::is_regular_file(path / L"castlemist_world.py", error))
            return L"Select a folder containing castlemist_vrchat.py and castlemist_world.py.";
        break;
    case SetupLocation::Template:
        if (_wcsicmp(path.extension().c_str(), L".json") != 0) return L"Choose a .json filename.";
        if (castlemist::core::from_ansi(castlemist::core::to_ansi(value)) != value)
            return L"The template reader needs a path supported by the Windows system code page.";
        break;
    case SetupLocation::Index:
        if (_wcsicmp(path.extension().c_str(), L".db") != 0) return L"Choose a .db filename.";
        break;
    case SetupLocation::Bink:
        if (_wcsicmp(path.filename().c_str(), L"bink2w64.dll") != 0 || !fs::is_regular_file(path, error))
            return L"Select the game's bink2w64.dll.";
        break;
    }
    return {};
}

INT_PTR CALLBACK locations_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto& state = *reinterpret_cast<DialogState*>(lparam);
        SetWindowLongPtrW(hwnd, DWLP_USER, lparam);
        SetWindowTextW(hwnd, L"Optional setup locations");
        const HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        auto control = [hwnd, font](const wchar_t* cls, const wchar_t* text, DWORD style,
                                    int x, int y, int width, int height, int id = 0) {
            RECT rect{x, y, x + width, y + height};
            MapDialogRect(hwnd, &rect);
            HWND child = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                                         rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                                         hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_hinstance, nullptr);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            return child;
        };
        control(L"STATIC", L"Paths are saved for this Windows user. Reset a row to use Castlemist's defaults.",
                SS_LEFT, 8, 8, kWidth - 16, 10);
        for (size_t i = 0; i < kLocations.size(); ++i) {
            const int y = 23 + static_cast<int>(i) * 17;
            control(L"STATIC", kLocations[i].label, SS_LEFT, 8, y + 2, 88, 12);
            state.fields[i] = control(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                      96, y, 216, 13);
            show_path(state, i);
            control(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 318, y, 42, 14, kBrowse + static_cast<int>(i));
            control(L"BUTTON", L"Reset", BS_PUSHBUTTON | WS_TABSTOP, 364, y, 38, 14, kReset + static_cast<int>(i));
        }
        control(L"BUTTON", L"Save", BS_DEFPUSHBUTTON | WS_TABSTOP, 300, 115, 48, 15, IDOK);
        control(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 354, 115, 48, 15, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto* stored = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!stored) return FALSE;
    auto& state = *stored;
    const int command = LOWORD(wparam);
    if (command == IDOK || command == IDCANCEL) {
        EndDialog(hwnd, command);
        return TRUE;
    }
    if (command >= kReset && command < kReset + static_cast<int>(kLocations.size())) {
        const size_t i = static_cast<size_t>(command - kReset);
        state.paths[i].clear();
        show_path(state, i);
        return TRUE;
    }
    if (command >= kBrowse && command < kBrowse + static_cast<int>(kLocations.size())) {
        const size_t i = static_cast<size_t>(command - kBrowse);
        std::wstring picked = pick_path(hwnd, kLocations[i], state.paths[i]);
        if (picked.empty()) return TRUE;
        const auto problem = validate_path(i, picked);
        if (!problem.empty()) MessageBoxW(hwnd, problem.c_str(), L"Castlemist setup", MB_ICONWARNING | MB_OK);
        else {
            state.paths[i] = std::move(picked);
            show_path(state, i);
        }
        return TRUE;
    }
    return FALSE;
}

} // namespace

std::wstring setup_location(SetupLocation location) {
    return read_ui_pref_string(kLocations[static_cast<size_t>(location)].key);
}

void set_setup_location(SetupLocation location, const std::wstring& value) {
    write_ui_pref_string(kLocations[static_cast<size_t>(location)].key, value);
}

void apply_setup_locations() {
    castlemist::ripper::set_blender_locations(setup_location(SetupLocation::Blender),
                                             setup_location(SetupLocation::BlenderScripts));
    castlemist::tpl::set_preferred_path(castlemist::core::to_ansi(setup_location(SetupLocation::Template)));
}

bool edit_setup_locations(HWND owner) {
    DialogState state;
    for (size_t i = 0; i < kLocations.size(); ++i)
        state.paths[i] = read_ui_pref_string(kLocations[i].key);
    const auto previous = state.paths;
    const struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu = 0;
        WORD window_class = 0;
        WORD title = 0;
    } form{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 0, 0, kWidth, kHeight}};
    if (DialogBoxIndirectParamW(g_hinstance, &form.dialog, owner, locations_proc,
                                reinterpret_cast<LPARAM>(&state)) != IDOK ||
        previous == state.paths)
        return false;

    for (size_t i = 0; i < kLocations.size(); ++i)
        if (previous[i] != state.paths[i]) write_ui_pref_string(kLocations[i].key, state.paths[i]);
    apply_setup_locations();
    return true;
}

} // namespace castlemist::ui
