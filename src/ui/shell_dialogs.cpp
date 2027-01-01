/// @file
/// @brief The shell's dialogs over their classic models
///        (castlemist/ui/shell_dialogs.h, detail/dialog_host.h): the control map,
///        the host the shell registers, and reading and driving a model's controls.

#include "castlemist/core/problem_report.h"
#include "castlemist/ui/shell_dialogs.h"

#include "detail/app_state.h"
#include "detail/dialog_host.h"
#include "detail/posted_result.h"
#include "detail/setup_wizard.h"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <memory>

namespace castlemist::ui::shell {
namespace {

// The shell's ids are the classic controls' own.
static_assert(setup_ctl::kStepCount == castlemist::ui::setup::kStepCount);
static_assert(setup_ctl::kRunFirst == ID_SW_RUN_FIRST && setup_ctl::kBrowse == ID_SW_BROWSE &&
              setup_ctl::kLoadJson == ID_SW_LOAD_JSON && setup_ctl::kBink == ID_SW_BINK &&
              setup_ctl::kAll == ID_SW_ALL && setup_ctl::kNoStartup == ID_SW_NO_STARTUP &&
              setup_ctl::kStatus == ID_SW_STATUS && setup_ctl::kClose == ID_SW_CLOSE &&
              setup_ctl::kLocations == ID_SW_LOCATIONS && setup_ctl::kIntro == ID_SW_INTRO &&
              setup_ctl::kNote == ID_SW_NOTE && setup_ctl::kBinkNote == ID_SW_BINK_NOTE &&
              setup_ctl::kTitleFirst == ID_SW_TITLE_FIRST && setup_ctl::kStateFirst == ID_SW_STATE_FIRST &&
              setup_ctl::kDetailFirst == ID_SW_DETAIL_FIRST && setup_ctl::kProgressFirst == ID_SW_PROGRESS_FIRST);
static_assert(data_ctl::kList == ID_DS_LIST && data_ctl::kFix == ID_DS_FIX && data_ctl::kKeys == ID_DS_KEYS &&
              data_ctl::kRefresh == ID_DS_REFRESH && data_ctl::kClose == ID_DS_CLOSE &&
              data_ctl::kSetup == ID_DS_SETUP && data_ctl::kIntro == ID_DS_INTRO && data_ctl::kNote == ID_DS_NOTE);
static_assert(chat_ctl::kLabel == ID_CL_LABEL && chat_ctl::kStatus == ID_CL_STATUS &&
              chat_ctl::kInput == ID_CL_INPUT && chat_ctl::kDecode == ID_CL_DECODE &&
              chat_ctl::kOutput == ID_CL_OUTPUT && chat_ctl::kSearchBase == ID_CL_SEARCH_BASE &&
              chat_ctl::kSearchFile == ID_CL_SEARCH_FILE && chat_ctl::kClose == ID_CL_CLOSE &&
              chat_ctl::kResolve == ID_CL_RESOLVE && chat_ctl::kOpenIcon == ID_CL_OPEN_ICON &&
              chat_ctl::kOpenModel == ID_CL_OPEN_MODEL && chat_ctl::kRebuild == ID_CL_REBUILD);
static_assert(locations_ctl::kSave == IDOK && locations_ctl::kCancel == IDCANCEL);

using K = DialogControlKind;

std::vector<DialogControl> setup_controls() {
    std::vector<DialogControl> v = {
        {setup_ctl::kIntro, "the introduction", K::Label, "setup-intro", nullptr},
    };
    static const char* const kTitle[] = {"1. Game folder and Gw2.dat", "2. Struct template (gw2_packfile.json)",
                                         "3. Index (gw2_index.db)", "4. Content map and game names (optional)"};
    static const char* const kState[] = {"step 1's state", "step 2's state", "step 3's state", "step 4's state"};
    static const char* const kDetail[] = {"step 1's detail", "step 2's detail", "step 3's detail", "step 4's detail"};
    static const char* const kRun[] = {"step 1's run button", "step 2's run / Cancel button",
                                       "step 3's run / Cancel button", "step 4's run button"};
    for (int i = 0; i < setup_ctl::kStepCount; ++i) {
        v.push_back({setup_ctl::kTitleFirst + i, kTitle[i], K::Label, "step-title", nullptr});
        v.push_back({setup_ctl::kStateFirst + i, kState[i], K::Label, "step-state", nullptr});
        v.push_back({setup_ctl::kDetailFirst + i, kDetail[i], K::Label, "step-detail", nullptr});
        v.push_back({setup_ctl::kRunFirst + i, kRun[i], K::Button, "step-run", nullptr});
    }
    v.push_back({setup_ctl::kProgressFirst + 1, "step 2's progress bar", K::Progress, "step-progress", nullptr});
    v.push_back({setup_ctl::kProgressFirst + 2, "step 3's progress bar", K::Progress, "step-progress", nullptr});
    v.push_back({setup_ctl::kBrowse, "Browse...", K::Button, "step-extra", nullptr});
    v.push_back({setup_ctl::kLoadJson, "Load JSON...", K::Button, "step-extra", nullptr});
    v.push_back({setup_ctl::kBink, "Use for videos", K::Button, "step-extra", nullptr});
    v.push_back({setup_ctl::kBinkNote, "the Videos line", K::Label, "step-footnote", nullptr});
    v.push_back({setup_ctl::kNote, "the note under the steps", K::Label, "setup-note", nullptr});
    v.push_back({setup_ctl::kNoStartup, "Don't open this at startup", K::Toggle, "setup-no-startup", nullptr});
    v.push_back({setup_ctl::kLocations, "Locations...", K::Button, "setup-locations", nullptr});
    v.push_back({setup_ctl::kAll, "Do everything / Stop", K::Button, "setup-all", nullptr});
    v.push_back({setup_ctl::kStatus, "Data status...", K::Button, "setup-status", nullptr});
    v.push_back({setup_ctl::kClose, "Close", K::Button, "setup-close", nullptr});
    return v;
}

std::vector<DialogControl> data_controls() {
    return {
        {data_ctl::kIntro, "the introduction", K::Label, "data-intro", nullptr},
        {data_ctl::kList, "the list (File, Status, Details, Used for, Location)", K::List, "data-list", nullptr},
        {data_ctl::kNote, "the summary line", K::Label, "data-note", nullptr},
        {data_ctl::kFix, "the fix button (Open Gw2.dat..., Build index..., Update the index, ..., Nothing to fix)", K::Button, "data-fix",
         nullptr},
        {data_ctl::kKeys, "Check API keys online", K::Button, "data-keys", nullptr},
        {data_ctl::kRefresh, "Refresh", K::Button, "data-refresh", nullptr},
        {data_ctl::kSetup, "Set up castlemist...", K::Button, "data-setup", nullptr},
        {data_ctl::kClose, "Close", K::Button, "data-close", nullptr},
    };
}

std::vector<DialogControl> chat_controls() {
    return {
        {chat_ctl::kLabel, "Paste a chat link ( [&AgH1WQAA] ):", K::Label, "chat-label", nullptr},
        {chat_ctl::kInput, "the link box", K::Edit, "chat-input", nullptr},
        {chat_ctl::kDecode, "Decode", K::Button, "chat-decode", nullptr},
        {chat_ctl::kOutput, "the readout", K::Edit, "chat-output", nullptr},
        {chat_ctl::kResolve, "Find its files", K::Button, "chat-resolve", nullptr},
        {chat_ctl::kRebuild, "Rebuild content map", K::Button, "chat-rebuild", nullptr},
        {chat_ctl::kStatus, "the status line", K::Label, "chat-status", nullptr},
        {chat_ctl::kOpenModel, "Open model", K::Button, "chat-open-model", nullptr},
        {chat_ctl::kOpenIcon, "Open texture", K::Button, "chat-open-texture", nullptr},
        {chat_ctl::kSearchBase, "Search as base ID", K::Button, "chat-search-base", nullptr},
        {chat_ctl::kSearchFile, "Search this number", K::Button, "chat-search-file", nullptr},
        {chat_ctl::kClose, "Close", K::Button, "chat-close", nullptr},
    };
}

std::vector<DialogControl> locations_controls() {
    std::vector<DialogControl> v = {
        {locations_ctl::kIntro, "the introduction", K::Label, "loc-intro", nullptr},
    };
    static const char* const kLabel[] = {"Blender executable", "Blender scripts folder", "Struct template JSON",
                                         "Index database", "Bink video DLL", "Unity project"};
    static const char* const kField[] = {"the Blender executable's path", "the Blender scripts folder's path",
                                         "the struct template's path", "the index database's path",
                                         "the Bink DLL's path", "the Unity project's folder"};
    for (int i = 0; i < locations_ctl::kRowCount; ++i) {
        v.push_back({locations_ctl::kLabelFirst + i, kLabel[i], K::Label, "loc-label", nullptr});
        v.push_back({locations_ctl::kFieldFirst + i, kField[i], K::Edit, "loc-path", nullptr});
        v.push_back({locations_ctl::kBrowseFirst + i, "Browse...", K::Button, "loc-browse", nullptr});
        v.push_back({locations_ctl::kResetFirst + i, "Reset", K::Button, "loc-reset", nullptr});
    }
    v.push_back({locations_ctl::kSave, "Save", K::Button, "loc-save", nullptr});
    v.push_back({locations_ctl::kCancel, "Cancel", K::Button, "loc-cancel", nullptr});
    return v;
}

DialogHost g_host;
std::array<HWND, kDialogCount> g_model{};   // the classic windows, while open
std::array<HWND, kDialogCount> g_window{};  // the shell's windows for them

bool valid(Dialog d) { return static_cast<int>(d) >= 0 && static_cast<int>(d) < kDialogCount; }
HWND& model_of(Dialog d) { return g_model[static_cast<size_t>(d)]; }

std::wstring text_of(HWND h) {
    const int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(std::max(0, n)) + 1, L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), n + 1)));
    return s;
}

// A hidden message window: what is posted to it runs from the message loop, outside
// whatever called post_dialog_call (a Slint callback, in the shell).
constexpr UINT kCallMessage = WM_APP + 1;
HWND g_call_wnd = nullptr;

LRESULT CALLBACK call_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == kCallMessage) {
        std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(lparam));
        if (*fn) (*fn)();
        return 0;
    }
    if (msg == WM_DESTROY) {
        // Calls still queued are freed, not run.
        MSG m;
        while (take_posted(m, hwnd, kCallMessage, kCallMessage))
            delete reinterpret_cast<std::function<void()>*>(m.lParam);
        g_call_wnd = nullptr;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

HWND call_window() {
    if (g_call_wnd) return g_call_wnd;
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = call_proc;
        wc.hInstance = g_hinstance;
        wc.lpszClassName = L"Gw2DialogCallWnd";
        RegisterClassW(&wc);
        registered = true;
    }
    g_call_wnd = CreateWindowExW(0, L"Gw2DialogCallWnd", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hinstance, nullptr);
    return g_call_wnd;
}

} // namespace

const wchar_t* dialog_title(Dialog d) {
    switch (d) {
    case Dialog::Setup: return L"Set up castlemist";
    case Dialog::DataStatus: return L"Data status";
    case Dialog::ChatLink: return L"Decode a chat link";
    case Dialog::Locations: return L"Optional setup locations";
    case Dialog::Count: break;
    }
    return L"";
}

const std::vector<DialogControl>& dialog_controls(Dialog d) {
    static const std::vector<DialogControl> kSetup = setup_controls();
    static const std::vector<DialogControl> kData = data_controls();
    static const std::vector<DialogControl> kChat = chat_controls();
    static const std::vector<DialogControl> kLocations = locations_controls();
    static const std::vector<DialogControl> kNone;
    switch (d) {
    case Dialog::Setup: return kSetup;
    case Dialog::DataStatus: return kData;
    case Dialog::ChatLink: return kChat;
    case Dialog::Locations: return kLocations;
    case Dialog::Count: break;
    }
    return kNone;
}

const DialogControl* find_dialog_control(Dialog d, int id) {
    for (const DialogControl& c : dialog_controls(d))
        if (c.id == id) return &c;
    return nullptr;
}

// ---------------------------------------------------------------- the host --

void set_dialog_host(DialogHost host) {
    g_host = std::move(host);
    if (!g_host.present) g_window = {};
}

bool dialogs_hosted() { return static_cast<bool>(g_host.present); }

void set_dialog_window(Dialog d, HWND window) {
    if (valid(d)) g_window[static_cast<size_t>(d)] = window;
}

HWND dialog_model(Dialog d) {
    if (!valid(d)) return nullptr;
    HWND& m = model_of(d);
    if (m && !IsWindow(m)) m = nullptr;
    return m;
}

bool dialog_open(Dialog d) {
    if (d == Dialog::Locations) return castlemist::ui::locations_editor_open();
    return dialog_model(d) != nullptr;
}

// --------------------------------------------- reading and driving a model --

DialogControlState dialog_control(Dialog d, int id) {
    DialogControlState s;
    if (d == Dialog::Locations) {
        // No model window: the editor's own rows (setup_locations.cpp).
        if (!castlemist::ui::locations_editor_open() || !find_dialog_control(d, id)) return s;
        s.exists = s.shown = s.enabled = true;
        const std::vector<LocationRow> rows = locations_rows();
        const auto row_of = [&](int first) {
            const int i = id - first;
            return i >= 0 && i < static_cast<int>(rows.size()) ? i : -1;
        };
        if (const int i = row_of(locations_ctl::kLabelFirst); i >= 0) s.text = rows[static_cast<size_t>(i)].label;
        else if (const int f = row_of(locations_ctl::kFieldFirst); f >= 0)
            s.text = rows[static_cast<size_t>(f)].path.empty() ? rows[static_cast<size_t>(f)].unset : rows[static_cast<size_t>(f)].path;
        else if (id == locations_ctl::kIntro)
            s.text = L"Paths are saved for this Windows user. Reset a row to use Castlemist's defaults.";
        else if (row_of(locations_ctl::kBrowseFirst) >= 0) s.text = L"Browse...";
        else if (row_of(locations_ctl::kResetFirst) >= 0) s.text = L"Reset";
        else if (id == locations_ctl::kSave) s.text = L"Save";
        else if (id == locations_ctl::kCancel) s.text = L"Cancel";
        return s;
    }
    const HWND model = dialog_model(d);
    const HWND h = model ? GetDlgItem(model, id) : nullptr;
    if (!h) return s;
    s.exists = true;
    s.shown = (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
    s.enabled = IsWindowEnabled(h) != FALSE;
    const DialogControl* c = find_dialog_control(d, id);
    const DialogControlKind kind = c ? c->kind : DialogControlKind::Label;
    switch (kind) {
    case DialogControlKind::Toggle:
        s.checked = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        s.text = text_of(h);
        break;
    case DialogControlKind::Progress: {
        PBRANGE range{};
        SendMessageW(h, PBM_GETRANGE, TRUE, reinterpret_cast<LPARAM>(&range));
        s.value = static_cast<int>(SendMessageW(h, PBM_GETPOS, 0, 0)) - range.iLow;
        s.max = range.iHigh - range.iLow;
        break;
    }
    case DialogControlKind::List: break;
    case DialogControlKind::Button:
    case DialogControlKind::Label:
    case DialogControlKind::Edit: s.text = text_of(h); break;
    }
    if (d == Dialog::Setup) s.tone = castlemist::ui::setup_wizard_tone(id);
    return s;
}

void dialog_click(Dialog d, int id) {
    if (d == Dialog::Locations) {
        if (!castlemist::ui::locations_editor_open()) return;
        if (id == locations_ctl::kSave) locations_save();
        else if (id == locations_ctl::kCancel) locations_cancel();
        else if (id >= locations_ctl::kBrowseFirst && id < locations_ctl::kBrowseFirst + locations_ctl::kRowCount)
            locations_browse(id - locations_ctl::kBrowseFirst);
        else if (id >= locations_ctl::kResetFirst && id < locations_ctl::kResetFirst + locations_ctl::kRowCount)
            locations_reset(id - locations_ctl::kResetFirst);
        return;
    }
    const HWND model = dialog_model(d);
    const HWND h = model ? GetDlgItem(model, id) : nullptr;
    if (!h) return;
    const LONG style = GetWindowLongW(h, GWL_STYLE);
    // What cannot be clicked in the classic dialog cannot be clicked here.
    if (!(style & WS_VISIBLE) || !IsWindowEnabled(h)) return;
    if ((style & BS_TYPEMASK) == BS_AUTOCHECKBOX)
        SendMessageW(h, BM_SETCHECK, SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    PostMessageW(model, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(id), BN_CLICKED), reinterpret_cast<LPARAM>(h));
}

void dialog_set_text(Dialog d, int id, const std::wstring& text) {
    const HWND model = dialog_model(d);
    if (const HWND h = model ? GetDlgItem(model, id) : nullptr) SetWindowTextW(h, text.c_str());
}

void dialog_close(Dialog d) {
    if (d == Dialog::Locations) return locations_cancel();
    if (const HWND model = dialog_model(d)) PostMessageW(model, WM_CLOSE, 0, 0);
}

DialogList dialog_list(Dialog d, int id) {
    DialogList out;
    const HWND model = dialog_model(d);
    const HWND list = model ? GetDlgItem(model, id) : nullptr;
    if (!list) return out;
    wchar_t buf[1024];
    const HWND header = reinterpret_cast<HWND>(SendMessageW(list, LVM_GETHEADER, 0, 0));
    const int columns = header ? static_cast<int>(SendMessageW(header, HDM_GETITEMCOUNT, 0, 0)) : 0;
    for (int c = 0; c < columns; ++c) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        col.pszText = buf;
        col.cchTextMax = static_cast<int>(std::size(buf));
        buf[0] = L'\0';
        SendMessageW(list, LVM_GETCOLUMNW, static_cast<WPARAM>(c), reinterpret_cast<LPARAM>(&col));
        out.columns.emplace_back(buf);
    }
    const int rows = static_cast<int>(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0));
    for (int r = 0; r < rows; ++r) {
        DialogListRow row;
        for (int c = 0; c < columns; ++c) {
            LVITEMW it{};
            it.iSubItem = c;
            it.pszText = buf;
            it.cchTextMax = static_cast<int>(std::size(buf));
            buf[0] = L'\0';
            SendMessageW(list, LVM_GETITEMTEXTW, static_cast<WPARAM>(r), reinterpret_cast<LPARAM>(&it));
            row.cells.emplace_back(buf);
        }
        if (d == Dialog::DataStatus) row.tone = castlemist::ui::data_status_row_tone(r);
        out.rows.push_back(std::move(row));
    }
    out.selected = static_cast<int>(SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    return out;
}

void dialog_list_select(Dialog d, int id, int row) {
    const HWND model = dialog_model(d);
    const HWND list = model ? GetDlgItem(model, id) : nullptr;
    if (!list) return;
    // The list tells its parent (LVN_ITEMCHANGED), as after a click.
    LVITEMW st{};
    st.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    st.state = row >= 0 ? LVIS_SELECTED | LVIS_FOCUSED : 0;
    SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(&st));
}

void dialog_list_activate(Dialog d, int id, int row) {
    dialog_list_select(d, id, row);
    castlemist::ui::post_dialog_call([d, id] {
        const HWND model = dialog_model(d);
        const HWND list = model ? GetDlgItem(model, id) : nullptr;
        if (!list) return;
        NMHDR h{};
        h.hwndFrom = list;
        h.idFrom = static_cast<UINT_PTR>(id);
        h.code = static_cast<UINT>(NM_DBLCLK);
        SendMessageW(model, WM_NOTIFY, static_cast<WPARAM>(id), reinterpret_cast<LPARAM>(&h));
    });
}

void answer_dialog(std::function<void(int)> answer, int button) {
    if (!answer) return;
    castlemist::ui::post_dialog_call([answer = std::move(answer), button] { answer(button); });
}

HWND create_dialog_model_for_test(Dialog d) {
    if (d == Dialog::Locations) return castlemist::ui::create_locations_dialog_for_test();
    // Opened as the shell opens it: by a host, which here shows nothing.
    const DialogHost saved = g_host;
    DialogHost quiet;
    quiet.present = [](Dialog) {};
    quiet.dismissed = [](Dialog) {};
    quiet.ask = [](Dialog, const std::wstring&, unsigned, std::function<void(int)>) {};
    quiet.search = [](const std::wstring&) {};
    g_host = quiet;
    switch (d) {
    case Dialog::Setup: castlemist::ui::open_setup_wizard(nullptr); break;
    case Dialog::DataStatus: castlemist::ui::open_data_status_dialog(nullptr); break;
    case Dialog::ChatLink: castlemist::ui::open_chat_link_decoder(nullptr); break;
    default: break;
    }
    g_host = saved;
    return dialog_model(d);
}

} // namespace castlemist::ui::shell

// ------------------------------------------- what the classic dialogs call --

namespace castlemist::ui {

void present_dialog(shell::Dialog d, HWND model) {
    if (shell::valid(d)) shell::model_of(d) = model;
    if (shell::g_host.present) {
        shell::g_host.present(d);
        return;
    }
    if (!model) return;
    if (!IsWindowVisible(model)) ShowWindow(model, SW_SHOW);
    else SetForegroundWindow(model);
}

void dialog_destroyed(shell::Dialog d) {
    if (!shell::valid(d)) return;
    const bool was_open = shell::model_of(d) != nullptr || d == shell::Dialog::Locations;
    shell::model_of(d) = nullptr;
    if (was_open && shell::g_host.dismissed) shell::g_host.dismissed(d);
}

HWND dialog_owner(shell::Dialog d, HWND model) {
    if (shell::valid(d) && shell::g_host.present) {
        // The Locations page is in the setup window.
        const shell::Dialog host = d == shell::Dialog::Locations ? shell::Dialog::Setup : d;
        const HWND w = shell::g_window[static_cast<size_t>(host)];
        if (w && IsWindow(w)) return w;
    }
    return model;
}

void dialog_ask(shell::Dialog d, HWND model, const std::wstring& text, const wchar_t* caption, UINT type,
                std::function<void(int)> answer) {
    report::notice(text, type);
    if (shell::g_host.ask) {
        shell::g_host.ask(d, text, type, std::move(answer));
        return;
    }
    const int button = MessageBoxW(model, text.c_str(), caption, type);
    if (answer) answer(button);
}

bool dialog_search(const std::wstring& text) {
    if (!shell::g_host.search) return false;
    shell::g_host.search(text);
    return true;
}

void post_dialog_call(std::function<void()> fn) {
    const HWND w = shell::call_window();
    auto* boxed = new std::function<void()>(std::move(fn));
    if (!w || !PostMessageW(w, shell::kCallMessage, 0, reinterpret_cast<LPARAM>(boxed))) delete boxed;
}

} // namespace castlemist::ui
