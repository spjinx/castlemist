/// @file
/// @brief The shell's popups, the parts shared by all of them: the host, each
///        popup's model window and its controls by key, and the control maps
///        (castlemist/ui/shell_popups.h, detail/popup_host.h).
///
/// What a popup paints itself is offered by its own file (texture_gallery.cpp,
/// dye_dialog.cpp, uv_map_dialog.cpp, sky_preview_dialog.cpp,
/// bake_select_dialog.cpp); the Materials view-model is shell_materials.cpp.

#include "castlemist/core/problem_report.h"
#include "castlemist/ui/shell_popups.h"

#include "detail/app_state.h"
#include "detail/popup_host.h"

#include <commctrl.h>

#include <algorithm>
#include <memory>

namespace castlemist::ui {
namespace {

using shell::Popup;

shell::PopupHost g_host;
struct Slot {
    bool open = false;
    HWND model = nullptr;
    HWND window = nullptr;  ///< the shell's window for it
};
Slot g_slots[shell::kPopupCount];

Slot& slot(Popup p) { return g_slots[static_cast<size_t>(p)]; }

constexpr UINT WM_POPUP_CALL = WM_APP + 1;
HWND g_call_window = nullptr;

LRESULT CALLBACK call_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_POPUP_CALL) {
        std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(lparam));
        if (*fn) (*fn)();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

HWND call_window() {
    if (g_call_window && IsWindow(g_call_window)) return g_call_window;
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = call_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"CmPopupCalls";
        RegisterClassW(&wc);
        registered = true;
    }
    g_call_window = CreateWindowExW(0, L"CmPopupCalls", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    return g_call_window;
}

/// The direct children of @p model, in the order they were created.
std::vector<HWND> children_of(HWND model) {
    std::vector<HWND> out;
    for (HWND c = GetWindow(model, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) out.push_back(c);
    return out;
}

HWND child(Popup p, int key) {
    const HWND model = slot(p).model;
    if (!model || !IsWindow(model) || key == 0) return nullptr;
    if (key > 0) return GetDlgItem(model, key);
    int n = 0;
    for (HWND c : children_of(model))
        if (GetDlgCtrlID(c) == 0 && ++n == -key) return c;
    return nullptr;
}

std::wstring text_of(HWND h) {
    const int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(std::max(0, n)) + 1, L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), n + 1)));
    return s;
}

std::wstring class_of(HWND h) {
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    return cls;
}

void notify_parent(HWND h, WORD code) {
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), reinterpret_cast<LPARAM>(h));
}

} // namespace

// ------------------------------------------------------ the classic side --

bool present_in_shell(Popup p, HWND model) {
    if (!g_host.present) return false;
    Slot& s = slot(p);
    s.open = true;
    s.model = model;
    g_host.present(p);
    return true;
}

void popup_gone(Popup p) {
    Slot& s = slot(p);
    if (!s.open) return;
    s.open = false;
    s.model = nullptr;
    if (g_host.dismissed) g_host.dismissed(p);
}

HWND popup_owner(Popup p, HWND model) {
    const Slot& s = slot(p);
    return s.open && s.window && IsWindow(s.window) ? s.window : model;
}

void post_popup_call(std::function<void()> fn) {
    auto* boxed = new std::function<void()>(std::move(fn));
    if (!PostMessageW(call_window(), WM_POPUP_CALL, 0, reinterpret_cast<LPARAM>(boxed))) delete boxed;
}

void popup_notice(HWND owner, const std::wstring& text, const wchar_t* caption, UINT type) {
    report::notice(text, type);
    if (g_host.notice && (type & MB_TYPEMASK) == MB_OK) {
        g_host.notice(text, caption ? caption : L"castlemist", type);
        return;
    }
    MessageBoxW(owner, text.c_str(), caption, type);
}

void popup_ask(HWND owner, const std::wstring& text, const wchar_t* caption, const std::wstring& yes,
               const std::wstring& no, std::function<void(bool)> answer, std::function<void()> closed) {
    if (g_host.ask) {
        g_host.ask(text, caption ? caption : L"castlemist", yes, no, std::move(answer), std::move(closed));
        return;
    }
    const int said = MessageBoxW(owner, text.c_str(), caption, MB_ICONQUESTION | (closed ? MB_YESNOCANCEL : MB_YESNO));
    if (closed && said != IDYES && said != IDNO) return closed();
    if (answer) answer(said == IDYES);
}

namespace shell {

// ------------------------------------------------------------------- host --

const char* popup_name(Popup p) {
    static const char* const kNames[kPopupCount] = {"token-decoder", "bake-select", "sky-preview", "uv-map",
                                                    "dyes",          "texture-gallery", "materials"};
    const int i = static_cast<int>(p);
    return i >= 0 && i < kPopupCount ? kNames[i] : "";
}

void set_popup_host(PopupHost host) { g_host = std::move(host); }
bool popup_hosted() { return static_cast<bool>(g_host.present); }
bool popup_open(Popup p) { return slot(p).open; }
HWND popup_model(Popup p) { return slot(p).open ? slot(p).model : nullptr; }

std::wstring popup_caption(Popup p) {
    const HWND m = popup_model(p);
    return m ? text_of(m) : std::wstring();
}

void set_popup_window(Popup p, HWND window) { slot(p).window = window; }

void popup_close(Popup p) {
    if (!slot(p).open) return;
    if (const HWND m = slot(p).model; m && IsWindow(m)) {
        SendMessageW(m, WM_CLOSE, 0, 0);
        return;
    }
    if (p == Popup::Materials) close_material_dialog();
}

// --------------------------------------------------------------- controls --

PopupControlState popup_control(Popup p, int key, bool with_items) {
    PopupControlState s;
    const HWND h = child(p, key);
    if (!h) return s;
    s.exists = true;
    s.shown = (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
    s.enabled = IsWindowEnabled(h) != FALSE;
    const std::wstring cls = class_of(h);
    if (_wcsicmp(cls.c_str(), L"Button") == 0) {
        s.checked = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        s.text = text_of(h);
    } else if (_wcsicmp(cls.c_str(), L"ComboBox") == 0) {
        auto item_at = [h](int i) {
            const int len = static_cast<int>(SendMessageW(h, CB_GETLBTEXTLEN, i, 0));
            if (len <= 0) return std::wstring();
            std::wstring item(static_cast<size_t>(len) + 1, L'\0');
            const int got = static_cast<int>(SendMessageW(h, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(item.data())));
            item.resize(static_cast<size_t>(std::max(0, got)));
            return item;
        };
        s.max = static_cast<int>(SendMessageW(h, CB_GETCOUNT, 0, 0));
        s.value = static_cast<int>(SendMessageW(h, CB_GETCURSEL, 0, 0));
        if (with_items)
            for (int i = 0; i < s.max; ++i) s.items.push_back(item_at(i));
        if (s.value >= 0 && s.value < s.max) s.text = item_at(s.value);
    } else if (_wcsicmp(cls.c_str(), TRACKBAR_CLASSW) == 0) {
        s.value = static_cast<int>(SendMessageW(h, TBM_GETPOS, 0, 0));
        s.max = static_cast<int>(SendMessageW(h, TBM_GETRANGEMAX, 0, 0));
    } else {
        s.text = text_of(h);
    }
    return s;
}

void popup_click(Popup p, int key) {
    const HWND h = child(p, key);
    if (!h || !IsWindowEnabled(h)) return;
    const LONG style = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;
    if (style == BS_AUTOCHECKBOX) {
        SendMessageW(h, BM_SETCHECK, SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    } else if (style == BS_AUTORADIOBUTTON) {
        // As a click: this one checked, the other radio buttons of the window cleared
        // (each of these popups has at most one group).
        for (HWND c : children_of(GetParent(h)))
            if (_wcsicmp(class_of(c).c_str(), L"Button") == 0 && (GetWindowLongW(c, GWL_STYLE) & BS_TYPEMASK) == BS_AUTORADIOBUTTON)
                SendMessageW(c, BM_SETCHECK, c == h ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    notify_parent(h, BN_CLICKED);
}

void popup_set_text(Popup p, int key, const std::wstring& text) {
    const HWND h = child(p, key);
    if (!h || text_of(h) == text) return;
    SetWindowTextW(h, text.c_str());  // a single-line edit sends EN_CHANGE itself
}

void popup_set_choice(Popup p, int key, int index) {
    const HWND h = child(p, key);
    if (!h || !IsWindowEnabled(h)) return;
    SendMessageW(h, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    notify_parent(h, CBN_SELCHANGE);
}

void popup_set_slider(Popup p, int key, int value) {
    const HWND h = child(p, key);
    if (!h || !IsWindowEnabled(h)) return;
    SendMessageW(h, TBM_SETPOS, TRUE, value);
    SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, value), reinterpret_cast<LPARAM>(h));
}

// ----------------------------------------------------------- control maps --

const std::vector<PopupControl>& popup_controls(Popup p) {
    static const std::vector<PopupControl> kToken = {
        {td_ctl::kShaderLabel, "Shader or setting token", "td-shader-label", nullptr},
        {td_ctl::kShaderIn, "token or name box", "td-shader-in", nullptr},
        {td_ctl::kShaderDecode, "To a name", "td-shader-decode", nullptr},
        {td_ctl::kShaderEncode, "To a token", "td-shader-encode", nullptr},
        {td_ctl::kBoneLabel, "Bone name, like bone:COG", "td-bone-label", nullptr},
        {td_ctl::kBoneIn, "bone name box", "td-bone-in", nullptr},
        {td_ctl::kBoneEncode, "To a token", "td-bone-encode", nullptr},
        {td_ctl::kFidLabel, "File name bytes", "td-fid-label", nullptr},
        {td_ctl::kFidIn, "filename bytes box", "td-fid-in", nullptr},
        {td_ctl::kFidDecode, "To a file ID", "td-fid-decode", nullptr},
        {td_ctl::kLogLabel, "Results, newest first:", "td-log-label", nullptr},
        {td_ctl::kOutput, "log", "td-log", nullptr},
        {td_ctl::kClose, "Close", "td-close", nullptr},
    };
    static const std::vector<PopupControl> kBake = {
        {bs_ctl::kNote, "Unchecked materials keep their original textures", "bs-note", nullptr},
        {bs_ctl::kList, "checked list (Material, Submeshes, Textures)", "bs-list", nullptr},
        {bs_ctl::kAll, "Select All", "bs-all", nullptr},
        {bs_ctl::kNone, "Select None", "bs-none", nullptr},
        {bs_ctl::kOk, "Bake Selected", "bs-ok", nullptr},
        {bs_ctl::kCancel, "Cancel", "bs-cancel", nullptr},
        {bs_ctl::kLightLabel, "Light:", "bs-light-label", nullptr},
        {bs_ctl::kLightNone, "None (for game engines)", "bs-light-none", nullptr},
        {bs_ctl::kLightGame, "As in Game 1:1", "bs-light-game", nullptr},
    };
    static const std::vector<PopupControl> kSky = {
        {sp_ctl::kNote, "The game repeats the horizon row below the horizon", "sp-note", nullptr},
        {sp_ctl::kBlack, "Fade to black", "sp-black", nullptr},
        {sp_ctl::kWhite, "Fade to white", "sp-white", nullptr},
        {sp_ctl::kSkirt, "Stretched horizon (as the game)", "sp-skirt", nullptr},
        {sp_ctl::kFadeLabel, "Fade band:", "sp-fade-label", nullptr},
        {sp_ctl::kFade, "fade slider", "sp-fade", nullptr},
        {sp_ctl::kExport, "Export", "sp-export", nullptr},
        {sp_ctl::kCancel, "Cancel", "sp-cancel", nullptr},
    };
    static const std::vector<PopupControl> kUv = {
        {uv_ctl::kTitle, "what is plotted (All submeshes (n), Submesh n -- mat m, k tris)", "uv-title", nullptr},
        {uv_ctl::kClose, "Close", "uv-close", nullptr},
    };
    static const std::vector<PopupControl> kDyes = {
        {-1, "Channel 1", "dy-channel", nullptr},
        {dy_ctl::kSwatch0 + 0, "channel 1 swatch", "dy-swatch", nullptr},
        {-2, "channel 1 dye name", "dy-name", nullptr},
        {dy_ctl::kMat0 + 0, "channel 1 material", "dy-material", nullptr},
        {-3, "Channel 2", "dy-channel", nullptr},
        {dy_ctl::kSwatch0 + 1, "channel 2 swatch", "dy-swatch", nullptr},
        {-4, "channel 2 dye name", "dy-name", nullptr},
        {dy_ctl::kMat0 + 1, "channel 2 material", "dy-material", nullptr},
        {-5, "Channel 3", "dy-channel", nullptr},
        {dy_ctl::kSwatch0 + 2, "channel 3 swatch", "dy-swatch", nullptr},
        {-6, "channel 3 dye name", "dy-name", nullptr},
        {dy_ctl::kMat0 + 2, "channel 3 material", "dy-material", nullptr},
        {-7, "Channel 4", "dy-channel", nullptr},
        {dy_ctl::kSwatch0 + 3, "channel 4 swatch", "dy-swatch", nullptr},
        {-8, "channel 4 dye name", "dy-name", nullptr},
        {dy_ctl::kMat0 + 3, "channel 4 material", "dy-material", nullptr},
        {dy_ctl::kFindLabel, "Find", nullptr, "the search box's caption; the shell's box says it in its placeholder"},
        {dy_ctl::kSearch, "find box", "dy-search", nullptr},
        {dy_ctl::kGrid, "dye grid", "dy-grid", nullptr},
        {dy_ctl::kReset, "Reset to Dye Remover / Reset to as authored", "dy-reset", nullptr},
        {dy_ctl::kStatus, "status line", "dy-status", nullptr},
    };
    static const std::vector<PopupControl> kGallery = {
        {tg_ctl::kKindsLabel, "Kinds:", "tg-kinds-label", nullptr},
        {tg_ctl::kKind0 + 0, "Interface", "tg-kind", nullptr},
        {tg_ctl::kKind0 + 1, "World", "tg-kind", nullptr},
        {tg_ctl::kKind0 + 2, "Web and launcher", "tg-kind", nullptr},
        {tg_ctl::kKind0 + 3, "DDS files", "tg-kind", nullptr},
        {tg_ctl::kSideLabel, "Longest side:", "tg-side-label", nullptr},
        {tg_ctl::kMin, "longest side, at least", "tg-min", nullptr},
        {tg_ctl::kToLabel, "to", "tg-to-label", nullptr},
        {tg_ctl::kMax, "longest side, at most", "tg-max", nullptr},
        {tg_ctl::kIcons, "No small square icons (16 to 128)", "tg-icons", nullptr},
        {tg_ctl::kAlpha, "See-through", "tg-alpha", nullptr},
        {tg_ctl::kIdsLabel, "IDs:", nullptr, "the id box's caption; the shell's box says it in its placeholder"},
        {tg_ctl::kSearch, "id box (an id, a range or a pasted list)", "tg-search", nullptr},
        {tg_ctl::kSize, "thumbnail size (64, 96, 128 px)", "tg-size", nullptr},
        {tg_ctl::kExport, "Export selected...", "tg-export", nullptr},
        {tg_ctl::kCopy, "Copy IDs", "tg-copy", nullptr},
        {tg_ctl::kGrid, "thumbnail grid", "tg-grid", nullptr},
        {tg_ctl::kStatus, "status line", "tg-status", nullptr},
    };
    static const std::vector<PopupControl> kNone;
    switch (p) {
    case Popup::TokenDecoder: return kToken;
    case Popup::BakeSelect: return kBake;
    case Popup::SkyPreview: return kSky;
    case Popup::UvMap: return kUv;
    case Popup::Dyes: return kDyes;
    case Popup::Gallery: return kGallery;
    default: return kNone;  // Materials: materials_controls()
    }
}

} // namespace shell
} // namespace castlemist::ui
