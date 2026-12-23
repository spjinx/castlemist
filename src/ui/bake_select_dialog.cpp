/// @file
/// @brief The atlas-bake material selection popup ("Export glTF (Model, Baked
///        UV Atlas)..." now asks first): a checked list of the model's
///        materials, so baking can be applied selectively rather than
///        all-or-nothing.
///
/// Baking is a one-way trip -- it replaces a material's texture and mesh
/// geometry with a flattened, no-longer-editable result (see
/// bake_model_atlas's own doc comment). Some materials benefit from that
/// (trim sheets whose own UVs have no meaningful single-texture reading);
/// others are perfectly fine already and are better left alone, editable,
/// with their original textures -- there is no one right answer per model, so
/// this lets the user decide per material instead of guessing for them.

#include "detail/app_state.h"
#include "detail/popup_host.h"

#include "castlemist/core/text.h"

#include <algorithm>
#include <cwchar>
#include <map>
#include <set>

namespace castlemist::ui {

namespace {

HWND g_bs_wnd = nullptr;
HWND g_bs_list = nullptr;
HWND g_bs_label = nullptr;
HWND g_bs_light = nullptr;
HWND g_bs_owner = nullptr;
bool g_bs_done = false;
BakeSelectResult g_bs_result;
// The browser shell's popup: what runs with the answer (no modal loop there), and
// the window that is disabled while it is open.
std::function<void(BakeSelectResult)> g_bs_then;
HWND g_bs_disabled = nullptr;
static_assert(shell::bs_ctl::kList == ID_BAKESEL_LIST && shell::bs_ctl::kAll == ID_BAKESEL_ALL &&
              shell::bs_ctl::kNone == ID_BAKESEL_NONE && shell::bs_ctl::kOk == ID_BAKESEL_OK &&
              shell::bs_ctl::kCancel == ID_BAKESEL_CANCEL && shell::bs_ctl::kLightNone == ID_BAKESEL_LIGHT_NONE &&
              shell::bs_ctl::kLightGame == ID_BAKESEL_LIGHT_GAME);

void bs_answer_in_shell();

void bs_set_all_checked(bool checked) {
    int n = ListView_GetItemCount(g_bs_list);
    for (int i = 0; i < n; ++i) ListView_SetCheckState(g_bs_list, i, checked);
}

void bs_finish(bool proceed) {
    if (proceed) {
        g_bs_result.proceed = true;
        g_bs_result.gameLight = IsDlgButtonChecked(g_bs_wnd, static_cast<int>(ID_BAKESEL_LIGHT_GAME)) == BST_CHECKED;
        g_bs_result.selected.clear();
        int n = ListView_GetItemCount(g_bs_list);
        for (int i = 0; i < n; ++i) {
            if (!ListView_GetCheckState(g_bs_list, i)) continue;
            LVITEMW it{};
            it.mask = LVIF_PARAM;
            it.iItem = i;
            ListView_GetItem(g_bs_list, &it);
            g_bs_result.selected.insert(static_cast<uint32_t>(it.lParam));
        }
    } else {
        g_bs_result.proceed = false;
        g_bs_result.selected.clear();
    }
    g_bs_done = true;
    // No loop is waiting in the shell: the answer goes out on the next turn.
    if (g_bs_then) post_popup_call(bs_answer_in_shell);
}

void bs_relayout(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right, h = rc.bottom;
    constexpr int kMargin = 10, kBtnH = 28, kBtnW = 110, kLabelH = 44, kLightH = 24;

    MoveWindow(g_bs_label, kMargin, kMargin, std::max(0, w - 2 * kMargin), kLabelH, TRUE);
    int listY = kMargin + kLabelH + 6;
    MoveWindow(g_bs_list, kMargin, listY, std::max(0, w - 2 * kMargin), std::max(0, h - listY - kLightH - kBtnH - kMargin - 6), TRUE);

    int y = h - kBtnH - kMargin;
    int x = kMargin;
    const int lightY = y - kLightH - 3;
    MoveWindow(g_bs_light, x, lightY + 4, 40, kLightH - 4, TRUE);
    MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_LIGHT_NONE)), x + 44, lightY, 170, kLightH, TRUE);
    MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_LIGHT_GAME)), x + 220, lightY, 130, kLightH, TRUE);
    MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_ALL)), x, y, kBtnW, kBtnH, TRUE); x += kBtnW + 6;
    MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_NONE)), x, y, kBtnW, kBtnH, TRUE);
    int rx = w - kMargin;
    rx -= kBtnW; MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_CANCEL)), rx, y, kBtnW, kBtnH, TRUE);
    rx -= kBtnW + 6; MoveWindow(GetDlgItem(hwnd, static_cast<int>(ID_BAKESEL_OK)), rx, y, kBtnW, kBtnH, TRUE);
}

LRESULT CALLBACK BakeSelectWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_BAKESEL_ALL: bs_set_all_checked(true); return 0;
        case ID_BAKESEL_NONE: bs_set_all_checked(false); return 0;
        case ID_BAKESEL_OK: bs_finish(true); return 0;
        case ID_BAKESEL_CANCEL: bs_finish(false); return 0;
        }
        break;
    case WM_SIZE:
        bs_relayout(hwnd);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
        mmi->ptMinTrackSize.x = 420;
        mmi->ptMinTrackSize.y = 260;
        return 0;
    }
    case WM_CLOSE:
        bs_finish(false);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// The window with its list filled for @p model, not shown yet. False when it could not be made.
bool bs_create(HWND owner, const ModelPreview& model);

// The shell's popup was answered: the window goes, then the continuation runs.
void bs_answer_in_shell() {
    if (!g_bs_then || !g_bs_wnd) return;
    std::function<void(BakeSelectResult)> then = std::move(g_bs_then);
    g_bs_then = nullptr;
    const BakeSelectResult result = g_bs_result;
    if (g_bs_disabled) EnableWindow(g_bs_disabled, TRUE);
    g_bs_disabled = nullptr;
    DestroyWindow(g_bs_wnd);
    g_bs_wnd = nullptr;
    g_bs_list = nullptr;
    g_bs_label = nullptr;
    g_bs_light = nullptr;
    popup_gone(shell::Popup::BakeSelect);
    then(result);
}

} // namespace

void begin_bake_select(HWND owner, const ModelPreview& model, std::function<void(BakeSelectResult)> then) {
    if (g_bs_wnd) return;  // one question at a time
    if (!bs_create(owner, model)) {
        then(BakeSelectResult{});
        return;
    }
    g_bs_owner = owner;
    g_bs_done = false;
    g_bs_result = BakeSelectResult{};
    g_bs_then = std::move(then);
    // Modal, as the classic window is: the shell's main window takes no input until it is answered.
    g_bs_disabled = GetAncestor(owner, GA_ROOT);
    if (!present_in_shell(shell::Popup::BakeSelect, g_bs_wnd)) {
        // No shell after all: answer as cancelled.
        g_bs_disabled = nullptr;
        post_popup_call(bs_answer_in_shell);
        return;
    }
    if (g_bs_disabled) EnableWindow(g_bs_disabled, FALSE);
}

BakeSelectResult show_bake_select_dialog(HWND owner, const ModelPreview& model) {
    BakeSelectResult noneResult;
    if (!bs_create(owner, model)) return noneResult;

    bs_relayout(g_bs_wnd);
    g_bs_owner = owner;
    g_bs_done = false;
    g_bs_result = BakeSelectResult{};
    EnableWindow(owner, FALSE);
    ShowWindow(g_bs_wnd, SW_SHOW);
    SetForegroundWindow(g_bs_wnd);

    MSG msg;
    while (!g_bs_done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(g_bs_wnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    EnableWindow(owner, TRUE);
    DestroyWindow(g_bs_wnd);
    g_bs_wnd = nullptr;
    g_bs_list = nullptr;
    g_bs_label = nullptr;
    g_bs_light = nullptr;
    SetForegroundWindow(owner);

    return g_bs_result;
}

namespace {

bool bs_create(HWND owner, const ModelPreview& model) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = BakeSelectWndProc;
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"Gw2BakeSelectWnd";
        RegisterClassW(&wc);
        registered = true;
    }

    const int W = 640, H = 480;
    g_bs_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_DLGMODALFRAME, L"Gw2BakeSelectWnd",
                              L"Select Materials to Bake", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, W, H,
                              owner, nullptr, g_hinstance, nullptr);
    if (!g_bs_wnd) return false;

    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, UINT_PTR id) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_bs_wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };

    g_bs_label = mk(L"STATIC",
                    L"Unchecked materials keep their original textures and UVs, still fully editable "
                    L"(same as \"Export glTF (Model)\"). Checked materials get baked into one flattened, "
                    L"no-longer-editable texture per material.",
                    SS_LEFT, 0);

    g_bs_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                WS_CHILD | WS_VISIBLE | LVS_REPORT | WS_BORDER, 0, 0, 0, 0, g_bs_wnd,
                                reinterpret_cast<HMENU>(ID_BAKESEL_LIST), g_hinstance, nullptr);
    ListView_SetExtendedListViewStyle(g_bs_list, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
    lv_add_col(g_bs_list, 0, L"Material", 170);
    lv_add_col(g_bs_list, 1, L"Submeshes", 160);
    lv_add_col(g_bs_list, 2, L"Textures (fileId)", 280);

    mk(L"BUTTON", L"Select All", BS_PUSHBUTTON, ID_BAKESEL_ALL);
    mk(L"BUTTON", L"Select None", BS_PUSHBUTTON, ID_BAKESEL_NONE);
    mk(L"BUTTON", L"Bake Selected", BS_DEFPUSHBUTTON, ID_BAKESEL_OK);
    mk(L"BUTTON", L"Cancel", BS_PUSHBUTTON, ID_BAKESEL_CANCEL);
    g_bs_light = mk(L"STATIC", L"Light:", SS_LEFT, 0);
    mk(L"BUTTON", L"None (for game engines)", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, ID_BAKESEL_LIGHT_NONE);
    mk(L"BUTTON", L"As in Game 1:1", BS_AUTORADIOBUTTON, ID_BAKESEL_LIGHT_GAME);
    CheckRadioButton(g_bs_wnd, static_cast<int>(ID_BAKESEL_LIGHT_NONE), static_cast<int>(ID_BAKESEL_LIGHT_GAME),
                     static_cast<int>(ID_BAKESEL_LIGHT_NONE));

    // One row per material actually used by some mesh -- an unused material
    // slot (present in model.materials but no ModelMeshCPU references it)
    // has nothing to bake either way, so it would only clutter the list.
    // Submesh indices are collected (not just a count) per the same
    // numbering the main window's "Submesh" combo and the UV Map viewer use,
    // so a choice made here can be cross-referenced against either one.
    std::map<uint32_t, std::vector<size_t>> meshesByMat;   // by position in model.materials
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const auto& m = model.meshes[i];
        if (!m.vertices.empty() && !m.indices.empty()) meshesByMat[m.materialIndex].push_back(i);
    }

    for (size_t pos = 0; pos < model.materials.size(); ++pos) {
        const auto& mat = model.materials[pos];
        auto it = meshesByMat.find(static_cast<uint32_t>(pos));
        if (it == meshesByMat.end()) continue;

        // Same priority as material_export.cpp: the real, artist-authored
        // materialName when a mesh actually named it, else materialFile.
        std::wstring name = !mat.materialName.empty() ? castlemist::core::from_ascii(mat.materialName)
                           : L"Mat_" + std::to_wstring(mat.materialFile != 0 ? mat.materialFile : mat.index);

        std::wstring subs;
        for (size_t mi : it->second) {
            if (!subs.empty()) subs += L", ";
            subs += std::to_wstring(mi);
        }

        std::wstring texs;
        for (uint32_t fid : mat.textureFileIds) {
            if (!texs.empty()) texs += L", ";
            texs += std::to_wstring(fid);
        }

        int row = lv_add_row(g_bs_list, static_cast<LPARAM>(mat.index), name.c_str(), subs.c_str(), texs.c_str(),
                             nullptr, nullptr);
        ListView_SetCheckState(g_bs_list, row, TRUE); // bake everything by default -- opt OUT, not opt in
    }
    return true;
}

} // namespace

namespace shell {

std::vector<BakeRow> bake_rows() {
    std::vector<BakeRow> rows;
    if (!g_bs_list) return rows;
    const int n = ListView_GetItemCount(g_bs_list);
    for (int i = 0; i < n; ++i) {
        BakeRow r;
        wchar_t buf[1024];
        std::wstring* const cells[3] = {&r.material, &r.submeshes, &r.textures};
        for (int c = 0; c < 3; ++c) {
            buf[0] = L'\0';
            ListView_GetItemText(g_bs_list, i, c, buf, 1024);
            *cells[c] = buf;
        }
        r.checked = ListView_GetCheckState(g_bs_list, i) != 0;
        rows.push_back(std::move(r));
    }
    return rows;
}

void bake_set_checked(int row, bool on) {
    if (!g_bs_list || row < 0 || row >= ListView_GetItemCount(g_bs_list)) return;
    ListView_SetCheckState(g_bs_list, row, on);
}

} // namespace shell

} // namespace castlemist::ui
