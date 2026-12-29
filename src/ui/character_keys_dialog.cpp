/// @file
/// @brief "Manage keys" popup for the Character Ripper: add / rename / remove
///        the named GW2 API keys (castlemist::character::KeyStore), kept in the
///        protected store (key_vault.h, KEY1), and the one-time migration of a
///        plain api_keys.json into it.

#include "detail/app_state.h"

#include <string>
#include <utility>
#include <vector>

#include "castlemist/character/key_source.h"
#include "castlemist/character/key_store.h"
#include "castlemist/character/key_vault.h"
#include "castlemist/ui/owner_listeners.h"
#include "castlemist/ui/shell_tools.h"

namespace castlemist::ui {
namespace {

namespace ch = castlemist::character;

HWND g_ck_wnd = nullptr;
HWND g_ck_list = nullptr;
HWND g_ck_name = nullptr;
HWND g_ck_key = nullptr;
ch::KeyStore g_ck_store;
OwnerListeners g_ck_on_changed;

std::wstring window_text(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring w(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(h, w.data(), n + 1);
    w.resize(static_cast<size_t>(n));
    return w;
}

// Trim spaces: a key pasted from the ArenaNet page often carries a trailing one.
// The intermediate copies are wiped: the key field goes through here (T09b-F04).
std::string trimmed_utf8(HWND h) {
    std::wstring w = window_text(h);
    std::string s = wide_to_utf8(w);
    ch::secure_wipe(w);
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    std::string out = a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    ch::secure_wipe(s);
    return out;
}

void refill_list(const std::string& select) {
    SendMessageW(g_ck_list, LB_RESETCONTENT, 0, 0);
    int i = 0;
    for (const ch::ApiKey& k : g_ck_store.list()) {
        SendMessageW(g_ck_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(k.name).c_str()));
        if (k.name == select) SendMessageW(g_ck_list, LB_SETCURSEL, i, 0);
        ++i;
    }
}

std::string selected_name() {
    LRESULT sel = SendMessageW(g_ck_list, LB_GETCURSEL, 0, 0);
    if (sel == LB_ERR || static_cast<size_t>(sel) >= g_ck_store.list().size()) return {};
    return g_ck_store.list()[static_cast<size_t>(sel)].name;
}

// Writes the store and tells the Character Ripper to refresh its key combo. R12: a refused save
// (the keys changed in another window meanwhile, or the file cannot be read) reloads the list
// from the file, so the next change starts from what is saved.
bool persist() {
    std::string err;
    if (!ch::save_keys(g_ck_store, ui_key_paths(), &err)) {
        std::string reload_err;
        const bool reloaded = ch::load_keys(g_ck_store, ui_key_paths(), &reload_err);
        if (reloaded) refill_list({});
        const std::wstring note = reloaded ? L"\n\nThe list now shows the keys as they are saved."
                                           : L"\n\n" + utf8_to_wide(reload_err);
        MessageBoxW(g_ck_wnd, (utf8_to_wide(err) + note).c_str(), L"castlemist", MB_ICONERROR);
        return false;
    }
    g_ck_on_changed.tell();
    request_data_status_refresh();
    return true;
}

void ck_save() {
    std::string name = trimmed_utf8(g_ck_name), key = trimmed_utf8(g_ck_key);
    if (name.empty() || key.empty()) {
        MessageBoxW(g_ck_wnd, L"Enter both a name and an API key.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    g_ck_store.add(name, key);
    ch::secure_wipe(key);
    if (persist()) refill_list(name);
}

void ck_rename() {
    std::string from = selected_name(), to = trimmed_utf8(g_ck_name);
    if (from.empty() || to.empty()) {
        MessageBoxW(g_ck_wnd, L"Select a key, type its new name, then Rename.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (!g_ck_store.rename(from, to)) {
        MessageBoxW(g_ck_wnd, L"A key with that name already exists.", L"castlemist", MB_ICONINFORMATION);
        return;
    }
    if (persist()) refill_list(to);
}

void ck_remove() {
    std::string name = selected_name();
    if (name.empty()) return;
    std::wstring q = L"Remove the key \"" + utf8_to_wide(name) + L"\"?";
    if (MessageBoxW(g_ck_wnd, q.c_str(), L"castlemist", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    g_ck_store.remove(name);
    if (persist()) {
        refill_list({});
        SetWindowTextW(g_ck_name, L"");
        SetWindowTextW(g_ck_key, L"");
    }
}

void ck_selection_changed() {
    const ch::ApiKey* k = g_ck_store.get(selected_name());
    if (!k) return;
    SetWindowTextW(g_ck_name, utf8_to_wide(k->name).c_str());
    std::wstring wkey = utf8_to_wide(k->key);
    SetWindowTextW(g_ck_key, wkey.c_str());
    ch::secure_wipe(wkey);
}

void ck_toggle_show(HWND check) {
    bool show = SendMessageW(check, BM_GETCHECK, 0, 0) == BST_CHECKED;
    SendMessageW(g_ck_key, EM_SETPASSWORDCHAR, show ? 0 : static_cast<WPARAM>(L'\x25CF'), 0);
    InvalidateRect(g_ck_key, nullptr, TRUE);
}

LRESULT CALLBACK CharacterKeysWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_CK_LIST:
            if (HIWORD(wparam) == LBN_SELCHANGE) ck_selection_changed();
            return 0;
        case ID_CK_SHOW: ck_toggle_show(reinterpret_cast<HWND>(lparam)); return 0;
        case ID_CK_SAVE: ck_save(); return 0;
        case ID_CK_RENAME: ck_rename(); return 0;
        case ID_CK_REMOVE: ck_remove(); return 0;
        case ID_CK_CLOSE: DestroyWindow(hwnd); return 0;
        }
        break;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY:
        g_ck_wnd = g_ck_list = g_ck_name = g_ck_key = nullptr;
        g_ck_on_changed.clear();
        g_ck_store.clear();   // wiped; reloaded from the file when the dialog opens again
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// KEY1 / R12: the migration succeeded (or was not needed) this session. A failed one is tried
// again the next time keys are needed (Manage keys, the Character Ripper); until then neither
// opens an editor or a key list that would let a new store replace the plain file's keys.
bool g_keys_migrated = false;
// The once-per-session question about deleting the plain file, apart from the migration.
bool g_plain_prompted = false;
// Set while a message box of ours is open: it pumps messages, and a callback that lands meanwhile
// must not start a second migration or ask a second time.
bool g_keys_busy = false;

} // namespace

ch::KeyPaths ui_key_paths() { return ch::default_key_paths(); }

bool api_keys_ready() { return g_keys_migrated; }

bool prepare_api_keys(HWND owner) {
    if (g_keys_busy || (g_keys_migrated && g_plain_prompted)) return g_keys_migrated;
    g_keys_busy = true;
    struct Done {
        ~Done() { g_keys_busy = false; }
    } done;
    const ch::KeyPaths paths = ui_key_paths();
    const std::wstring prot = paths.protected_file.wstring(), plain = paths.plain_file.wstring();
    ch::ImportResult r;
    if (!g_keys_migrated) {
        r = ch::import_plain_keys(paths);
        if (r.outcome == ch::ImportResult::Outcome::Failed) {
            MessageBoxW(owner,
                        (L"castlemist could not move your GW2 API keys into encrypted storage:\n\n" +
                         utf8_to_wide(r.error) +
                         L"\n\nNothing was deleted. Your saved keys cannot be used or edited until they are "
                         L"moved; castlemist tries again the next time you open Manage keys or the Character "
                         L"Ripper.")
                            .c_str(),
                        L"castlemist - API keys", MB_OK | MB_ICONWARNING);
            return false;
        }
        g_keys_migrated = true;
        if (r.outcome == ch::ImportResult::Outcome::Imported) request_data_status_refresh();   // no longer pending
    }
    if (g_plain_prompted) return true;
    g_plain_prompted = true;
    if (!ch::plain_file_left_over(paths)) return true;
    std::vector<std::string> only;
    std::string err;
    if (!ch::plain_only_key_names(paths, only, &err)) return true;   // the load error shows where keys are listed
    if (!only.empty()) {
        std::wstring list;
        for (const std::string& n : only) list += (list.empty() ? L"" : L", ") + utf8_to_wide(n);
        MessageBoxW(owner,
                    (L"The plain-text key file\n" + plain + L"\nholds keys that the encrypted store\n" + prot +
                     L"\ndoes not: " + list +
                     L".\n\ncastlemist no longer reads that file. Add those keys with Manage keys if you "
                     L"still need them, then delete the file.")
                        .c_str(),
                    L"castlemist - API keys", MB_OK | MB_ICONINFORMATION);
        return true;
    }
    std::wstring q;
    if (r.outcome == ch::ImportResult::Outcome::Imported)
        q = L"castlemist now keeps your GW2 API keys encrypted for your Windows account, in\n" + prot +
            L"\n\nYour " + std::to_wstring(r.keys) + (r.keys == 1 ? L" saved key was" : L" saved keys were") +
            L" copied there from the plain-text file\n" + plain + L"\nwhich castlemist no longer reads.\n\n";
    else
        q = L"The plain-text key file\n" + plain + L"\nis still there. castlemist keeps your keys encrypted in\n" +
            prot + L"\nand no longer reads it.\n\n";
    q += L"Delete the plain-text file now? No backup is made.\n\n"
         L"No leaves it where it is; you will be asked again the next time castlemist starts.";
    if (MessageBoxW(owner, q.c_str(), L"castlemist - API keys", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return true;
    if (!ch::delete_plain_key_file(paths, &err))
        MessageBoxW(owner, utf8_to_wide(err).c_str(), L"castlemist - API keys", MB_OK | MB_ICONERROR);
    else
        request_data_status_refresh();
    return true;
}

void open_character_keys_dialog(HWND owner, std::function<void()> on_changed) {
    if (const auto& open = shell::tool_openers().keys) return open(owner, std::move(on_changed));   // the shell draws its own
    if (g_ck_wnd) {
        g_ck_on_changed.set(owner, std::move(on_changed));
        SetForegroundWindow(g_ck_wnd);
        return;
    }
    if (!prepare_api_keys(owner)) return;   // R12: no editor over keys that are not moved yet
    std::string err;
    if (!ch::load_keys(g_ck_store, ui_key_paths(), &err)) {
        MessageBoxW(owner, (utf8_to_wide(err) + L"\n\nFix or delete the file, then try again.").c_str(),
                    L"castlemist", MB_ICONERROR);
        return;
    }

    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = CharacterKeysWndProc;
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"Gw2CharacterKeysWnd";
        RegisterClassW(&wc);
        registered = true;
    }
    const int W = 520, H = 300;
    g_ck_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"Gw2CharacterKeysWnd", L"GW2 API Keys",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, W, H, owner,
                               nullptr, g_hinstance, nullptr);
    if (!g_ck_wnd) return;
    g_ck_on_changed.set(owner, std::move(on_changed));

    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, UINT_PTR id) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_ck_wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };

    mk(L"STATIC", L"Saved keys:", SS_LEFT, 10, 10, 160, 18, 0);
    g_ck_list = mk(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 10, 30, 160, 180, ID_CK_LIST);
    mk(L"STATIC", L"Name:", SS_LEFT, 185, 32, 60, 18, 0);
    g_ck_name = mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 245, 30, W - 265, 22, ID_CK_NAME);
    mk(L"STATIC", L"API key:", SS_LEFT, 185, 64, 60, 18, 0);
    g_ck_key = mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD, 245, 62, W - 265, 22, ID_CK_KEY);
    mk(L"BUTTON", L"Show key", BS_AUTOCHECKBOX, 245, 90, 100, 20, ID_CK_SHOW);
    const std::wstring where =
        ui_key_paths().plain_mode
            ? L"Plain-text mode: keys are saved unencrypted in api_keys.json."
            : L"Keys are saved encrypted for your Windows account.";
    mk(L"STATIC",
       (L"Create a key at account.arena.net/applications with the account, characters and builds "
        L"permissions. " + where).c_str(),
       SS_LEFT, 185, 116, W - 205, 48, 0);
    mk(L"BUTTON", L"Save / Add", BS_PUSHBUTTON, 185, 172, 95, 28, ID_CK_SAVE);
    mk(L"BUTTON", L"Rename", BS_PUSHBUTTON, 285, 172, 80, 28, ID_CK_RENAME);
    mk(L"BUTTON", L"Remove", BS_PUSHBUTTON, 370, 172, 80, 28, ID_CK_REMOVE);
    mk(L"BUTTON", L"Close", BS_PUSHBUTTON, W - 100, H - 76, 80, 28, ID_CK_CLOSE);

    refill_list({});
    ShowWindow(g_ck_wnd, SW_SHOW);
    SetFocus(g_ck_name);
}

} // namespace castlemist::ui
