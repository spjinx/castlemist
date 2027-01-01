/// @file
/// @brief The &[base64] chat-link decoder popup.

#include "detail/app_state.h"
#include "detail/dialog_host.h"

#include "castlemist/core/text.h"

#include <algorithm>
#include <cwchar>
#include <atomic>
#include <cstdio>
#include <thread>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/chat_link_words.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/ui/shell_windows.h"

#include <optional>

namespace castlemist::ui {

// ---- Chat-link decoder popup ----------------------------------------------
// A modeless tool window: paste a "[&...]" link, see the typed breakdown, and
// push the extracted id into the main base-id / file-id search.
// In the browser shell the window is never shown: the shell's own decoder reads and
// drives its controls (castlemist/ui/shell_dialogs.h), so each has an id, the window
// shows itself through present_dialog(), and its messages go through dialog_ask().
HWND g_cl_wnd = nullptr;
HWND g_cl_input = nullptr;
HWND g_cl_output = nullptr;
HWND g_cl_status = nullptr;
castlemist::chat::Decoded g_cl_last;


// What the link holds in words, with the names at hand, then its numbers. No key shows in it.
std::wstring cl_report() {
    namespace chat = castlemist::chat;
    if (!g_cl_last.ok) return castlemist::core::from_ascii(chat::to_report(g_cl_last));
    chat::LinkWords words;
    words.name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
    std::string text = chat::link_report(g_cl_last, words);
    if (g_cl_last.build || !g_cl_last.texts.empty() || g_cl_last.has_keys()) text += castlemist::ui::shell::menu_place("tools.chat-links") + " shows this link with its texts and pictures.\n";
    std::wstring out;
    for (wchar_t c : utf8_to_wide(text)) out += c == L'\n' ? std::wstring(L"\r\n") : std::wstring(1, c);
    return out + L"\r\n" + castlemist::core::from_ascii(chat::to_report(g_cl_last));
}

void cl_do_decode() {
    wchar_t wbuf[4096] = L"";   // a build with many changed skills is long
    GetWindowTextW(g_cl_input, wbuf, 4096);
    std::string s;
    for (wchar_t* p = wbuf; *p; ++p)
        if (*p < 128) s.push_back(static_cast<char>(*p));
    g_cl_last = castlemist::chat::decode(s);
    SetWindowTextW(g_cl_output, cl_report().c_str());
    if (g_cl_last.ok && g_cl_last.primary_id) {
        wchar_t st[160];
        // %ls: with this toolchain %s in a wide format takes a narrow string, and the label
        // came out as its first letter ("I = 23029").
        swprintf(st, 160, L"Ready to search for: %ls %u", castlemist::core::from_ascii(g_cl_last.primary_label).c_str(),
                 g_cl_last.primary_id);
        SetWindowTextW(g_cl_status, st);
    } else {
        SetWindowTextW(g_cl_status, g_cl_last.ok ? L"This link has no single number to search for."
                                                 : L"This is not a chat link. One looks like [&AgH1WQAA].");
    }
}

uint32_t g_cl_icon_fid = 0;   // resolved icon (texture) fileId for the current link
uint32_t g_cl_model_fid = 0;  // resolved model (MODL) fileId for the current link

// The numeric content id carried by the decoded link (item/skin/outfit).
uint32_t cl_content_id() {
    const auto& r = g_cl_last.raw;
    if (g_cl_last.header == 0x02 && r.size() >= 5) return r[2] | (r[3] << 8) | (r[4] << 16);
    if ((g_cl_last.header == 0x0A || g_cl_last.header == 0x0B) && r.size() >= 4)
        return r[1] | (r[2] << 8) | (r[3] << 16);
    return 0;
}

// Decompresses one cntc pack by baseId (idx == base_id - 1, this codebase's
// standing baseId/MFT-index convention). Reuses the extract layer's own
// method0 decompress rather than a fifth copy of it.
std::optional<std::vector<uint8_t>> cl_load_pack_bytes(uint32_t base_id) {
    if (!base_id) return std::nullopt;
    uint32_t idx = base_id - 1;
    if (idx >= g_app->data_gw2.mft_data_list.size()) return std::nullopt;
    ExtractedEntry e = extract_entry(g_app->data_gw2.file_info.file_path, g_app->data_gw2.mft_data_list[idx]);
    if (e.decompressed.empty()) return std::nullopt;
    return e.decompressed;
}

// Typed item detail (type/rarity/level/armor), decoded from the one cntc pack
// content_map's build() recorded this
// item id in. Empty when that pack isn't known this session (a fresh
// content_map load from disk cache, before any rebuild -- see
// content_map.h's content_base_id() docstring) or the id isn't an item.
std::wstring cl_item_detail_report(uint32_t item_id) {
    using namespace castlemist::cschema;
    uint32_t base_id = castlemist::cmap::content_base_id(castlemist::cmap::CONTENT_TYPE_ITEM, item_id);
    auto bytes = cl_load_pack_bytes(base_id);
    if (!bytes) return L"";
    auto pack = parse_content_pack(*bytes);
    if (!pack) return L"";

    for (const auto& obj : get_objects_of_type(*pack, CONTENT_TYPE_ITEMS)) {
        if (obj.data_id() != item_id) continue;

        ItemFields f = decode_item_fields(obj);
        const char* type_name = to_string(static_cast<ItemType>(f.item_type_raw));
        const char* rarity_name = to_string(static_cast<ItemRarity>(f.rarity_raw));
        wchar_t line[256];
        std::wstring rep;
        swprintf(line, 256, L"\r\nItem: type=%hs (%u), rarity=%hs (%u), level=%u\r\n",
                 type_name ? type_name : "Unknown", f.item_type_raw, rarity_name ? rarity_name : "Unknown",
                 f.rarity_raw, f.level);
        rep += line;

        if (f.armor_slot_raw) {
            const char* slot_name = to_string(static_cast<ArmorSlot>(*f.armor_slot_raw));
            const char* weight_name =
                f.armor_weight_class_raw ? to_string(static_cast<ArmorWeightClass>(*f.armor_weight_class_raw)) : nullptr;
            swprintf(line, 256, L"  Armor: slot=%hs (%u), weight class=%hs (%u)\r\n",
                     slot_name ? slot_name : "Unknown", *f.armor_slot_raw, weight_name ? weight_name : "Unknown",
                     f.armor_weight_class_raw ? *f.armor_weight_class_raw : 0);
            rep += line;
        }

        return rep;
    }
    return L"";
}

// After the content map is available, resolve the decoded link's id to its dat
// assets (icon/model/...), classify each via the index, list them in the readout
// and arm the Open icon / Open model buttons.
void cl_show_resolved() {
    g_cl_icon_fid = g_cl_model_fid = 0;
    uint32_t ctype = castlemist::cmap::content_type_for_header(g_cl_last.header);
    uint32_t id = cl_content_id();
    if (!ctype || !id) {
        SetWindowTextW(g_cl_status, L"Only links to items, skins and outfits have files to find.");
        return;
    }
    std::wstring rep = cl_report();
    size_t total = 0;
    // Classify each fileId via the index, arm the first texture / model, and list it.
    auto list_assets = [&](const wchar_t* heading, const std::vector<uint32_t>& fids) {
        rep += heading;
        if (fids.empty()) { rep += L"  none found\r\n"; return; }
        for (uint32_t fid : fids) {
            uint32_t base = get_by_base_id(g_app->data_gw2, fid);
            std::string kind = "?";
            if (g_app->index_loaded && base) {
                castlemist::db::EntryInfo e = castlemist::db::lookup(base);
                kind = !e.container.empty() ? e.container : e.type;
            }
            bool tex = (kind == "texture" || kind == "dds" || kind.rfind("ATE", 0) == 0);
            bool mdl = (kind == "MODL");
            if (tex && !g_cl_icon_fid) g_cl_icon_fid = fid;
            if (mdl && !g_cl_model_fid) g_cl_model_fid = fid;
            wchar_t line[96];
            swprintf(line, 96, L"  File %u   (%hs)%ls\r\n", fid, kind.c_str(),
                     (fid == g_cl_icon_fid ? L"  <- Open texture" : fid == g_cl_model_fid ? L"  <- Open model" : L""));
            rep += line;
        }
        total += fids.size();
    };

    // Item: its own refs are just the icon; models live on what it grants (its
    // skin, an unlock's skin / mount skin / outfit, a container's items' skins).
    list_assets(L"\r\nIts files:\r\n", castlemist::cmap::resolve_all(ctype, id));
    if (ctype == castlemist::cmap::CONTENT_TYPE_ITEM) {
        const auto& links = castlemist::cmap::item_links(id);
        for (const castlemist::cmap::ContentLink& l : links) {
            const wchar_t* kind = l.type == castlemist::cmap::CONTENT_TYPE_MOUNT_SKIN ? L"mount skin"
                                  : l.type == castlemist::cmap::CONTENT_TYPE_OUTFIT  ? L"outfit"
                                                                                     : L"skin";
            wchar_t h[128];
            if (l.via_item)
                swprintf(h, 128, L"\r\nFiles of %ls %u (from item %u):\r\n", kind, l.id, l.via_item);
            else
                swprintf(h, 128, L"\r\nFiles of %ls %u:\r\n", kind, l.id);
            list_assets(h, castlemist::cmap::resolve_all(l.type, l.id));
        }
        if (links.empty()) rep += L"\r\nThe item gives no skin, mount skin or outfit.\r\n";
        rep += cl_item_detail_report(id);
    }
    SetWindowTextW(g_cl_output, rep.c_str());
    wchar_t st[200];
    if (total == 0)
        swprintf(st, 200, L"No files found for %u.", id);
    else
        swprintf(st, 200, L"%zu %ls found for %u.", total, total == 1 ? L"file" : L"files", id);
    std::wstring found = st;
    if (g_cl_model_fid) found += L" Open model shows file " + std::to_wstring(g_cl_model_fid) + L".";
    if (g_cl_icon_fid) found += L" Open texture shows file " + std::to_wstring(g_cl_icon_fid) + L".";
    SetWindowTextW(g_cl_status, found.c_str());
}

// The preview navigate_to_file_id started, so navigate_preview_done can say how it ended.
namespace {
struct PendingNavigation {
    bool active = false;
    uint64_t generation = 0;
    uint32_t fid = 0, base = 0;
};
PendingNavigation g_nav_pending;
} // namespace

// Opens a fileId in the main window (app_state.h). It used to type the id into the search
// box and filter, and stop there: set_filter lands on row 0, and when row 0 was already the
// selected row (the start-up selection, or the last search's) the list raised no selection
// change, so the preview never loaded -- "Open model" seemed to do nothing. A Type /
// Container / Content filter left set could also hide the entry, and with no .dat open it
// returned without a word. "Opened" was then written as soon as the row was selected,
// before the extraction ran, and stayed up when it failed: now it says "Opening..." and
// navigate_preview_done gives the outcome.
void navigate_to_file_id(uint32_t fid) {
    if (g_app == nullptr) return;
    // Whatever happens next shows in the main window: the list, the preview, the status.
    // (In the browser shell the classic window is a child of the shell's.)
    if (HWND top = g_app->hwnd_main ? GetAncestor(g_app->hwnd_main, GA_ROOT) : nullptr) {
        if (IsIconic(top)) ShowWindow(top, SW_RESTORE);
        SetForegroundWindow(top);
    }
    auto report = [&](NavigateResult r, uint32_t base) {
        if (g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, navigate_status(r, fid, base).c_str());
    };
    g_nav_pending = {};
    if (!fid) { MessageBeep(MB_ICONWARNING); report(NavigateResult::NoFileId, 0); return; }
    if (!g_app->dat_loaded) { report(NavigateResult::NeedDat, 0); return; }
    const uint32_t base = get_by_base_id(g_app->data_gw2, fid);   // fileId -> baseId (gw2dat.h)
    if (base == 0) { report(NavigateResult::NotInDat, 0); return; }
    // The mapping keeps a fileId whose baseId is past the last MFT row ("found, not valid",
    // gw2dat.cpp): there is no row to show or extract, so say so rather than "Opened".
    if (base > g_app->data_gw2.mft_data_list.size()) { report(NavigateResult::PastArchive, base); return; }
    if (g_app->embedded) {
        // The browser shell has its own list and search; the classic ones are not on show,
        // and a classic search here would narrow the shell's list (FilterResult) with
        // nothing on show to say why. The entry opens as a click in the shell's list
        // opens it, and EntryOpened tells the shell which.
        on_entry_selected(base - 1);
        const PreviewRequest& req = g_app->preview_request;
        if (req.in_flight && req.mft_index + 1 == base) {
            g_nav_pending = {true, req.generation, fid, base};
            report(NavigateResult::Opening, base);
        } else if (g_app->has_loaded_entry && g_app->current_mft_index + 1 == base) {
            report(NavigateResult::Opened, base);
        } else {
            report(NavigateResult::Failed, base);
        }
        return;
    }
    // The id as a file-id search, with no other filter that could hide it.
    for (HWND combo : {g_app->hwnd_filter_type, g_app->hwnd_filter_container, g_app->hwnd_filter_content})
        if (combo) SendMessageW(combo, CB_SETCURSEL, 0, 0);
    clear_age_filters();
    wchar_t num[16];
    swprintf(num, 16, L"%u", fid);
    SetWindowTextW(g_app->hwnd_search_edit, num);
    SendMessageW(g_app->hwnd_search_fileid_check, BM_SETCHECK, BST_CHECKED, 0);
    // The search lands on no row (a search opens nothing by itself) ...
    apply_filters();
    // ... then its own row, not row 0 (a parse-mode search matches every id containing the
    // digits), opened as a click opens it: one preview load. An index built from an older
    // dat may not know the id: the dat does, so list that one row.
    bool shown = castlemist::mft::select_base_id(g_app->hwnd_list, base);
    if (!shown) {
        castlemist::mft::set_filter(g_app->hwnd_list, {base});
        shown = castlemist::mft::select_base_id(g_app->hwnd_list, base);
    }
    if (!shown) { report(NavigateResult::NotInList, base); return; }
    // Selecting the row started its extraction (or found it already running); its result
    // gives the final word (navigate_preview_done).
    const PreviewRequest& req = g_app->preview_request;
    if (req.in_flight && req.mft_index + 1 == base) {
        g_nav_pending = {true, req.generation, fid, base};
        report(NavigateResult::Opening, base);
    } else if (g_app->has_loaded_entry && g_app->current_mft_index + 1 == base) {
        report(NavigateResult::Opened, base);   // already loaded; the selection kept it
    } else {
        report(NavigateResult::Failed, base);   // the row is shown but its preview did not start
    }
    SetFocus(g_app->hwnd_list);
}

void navigate_preview_requeued(uint64_t from, uint64_t to) {
    if (g_nav_pending.active && g_nav_pending.generation == from) g_nav_pending.generation = to;
}

void navigate_preview_done(uint64_t generation, bool ok, const std::string& error) {
    if (!g_nav_pending.active || g_nav_pending.generation != generation || g_app == nullptr) return;
    const PendingNavigation nav = g_nav_pending;
    g_nav_pending = {};
    if (!g_app->hwnd_status_label) return;
    const std::wstring err = castlemist::core::bytes_to_wide(std::vector<uint8_t>(error.begin(), error.end()));
    SetWindowTextW(g_app->hwnd_status_label,
                   navigate_status(ok ? NavigateResult::Opened : NavigateResult::Failed, nav.fid, nav.base, err).c_str());
}

void cl_open_fid(uint32_t fid) { navigate_to_file_id(fid); }

// Resolve the decoded link to dat assets via the cntc content map. Builds the map
// on first use (from a disk cache if present, else by parsing every cntc pack on a
// background thread -- needs the main Gw2.dat index loaded for the cntc list).
void cl_resolve_asset() {
    if (!g_cl_last.ok || castlemist::cmap::content_type_for_header(g_cl_last.header) == 0) {
        SetWindowTextW(g_cl_status, L"Only links to items, skins and outfits have files to find.");
        return;
    }
    switch (ensure_content_map(g_cl_wnd)) {
    case CmapEnsure::Ready: cl_show_resolved(); return;
    case CmapEnsure::Building: SetWindowTextW(g_cl_status, L"Still building the content map\x2026"); return;
    case CmapEnsure::NeedDat:
        dialog_ask(shell::Dialog::ChatLink, g_cl_wnd, utf8_to_wide(shell::needs_dat()).c_str(), L"castlemist",
                   MB_ICONINFORMATION);
        return;
    case CmapEnsure::NeedIndex:
        dialog_ask(shell::Dialog::ChatLink, g_cl_wnd, utf8_to_wide(shell::needs_index()).c_str(), L"castlemist",
                   MB_ICONINFORMATION);
        return;
    case CmapEnsure::Started:
        SetWindowTextW(g_cl_status, L"Building the content map. This is done once and can take a few minutes\x2026");
        return;
    }
}

// Throw away the in-memory map and its disk cache, then build it again from the
// dat (e.g. after a game patch -- the cache carries no game-version check).
void cl_rebuild_map() {
    switch (rebuild_content_map(g_cl_wnd)) {
    case CmapEnsure::Building: SetWindowTextW(g_cl_status, L"Still building the content map\x2026"); return;
    case CmapEnsure::InUse:
        SetWindowTextW(g_cl_status, L"The content map is in use right now. Try again in a moment.");
        return;
    case CmapEnsure::NeedDat:
        SetWindowTextW(g_cl_status, utf8_to_wide(shell::needs_dat()).c_str());
        return;
    case CmapEnsure::NeedIndex:
        SetWindowTextW(g_cl_status, utf8_to_wide(shell::needs_index()).c_str());
        return;
    default: cl_resolve_asset(); return;  // Ready/Started: same reporting as Resolve
    }
}

// Feed the decoded primary id into the main search box + file-id checkbox, run
// the existing filter, and surface the main window.
void cl_search(bool by_file_id) {
    if (!g_cl_last.ok || g_cl_last.primary_id == 0) { MessageBeep(MB_ICONWARNING); return; }
    if (!g_app->dat_loaded && !g_app->index_loaded) {
        dialog_ask(shell::Dialog::ChatLink, g_cl_wnd, utf8_to_wide(shell::needs_dat()).c_str(), L"castlemist",
                   MB_ICONINFORMATION);
        return;
    }
    wchar_t num[16];
    swprintf(num, 16, L"%u", g_cl_last.primary_id);
    // The browser shell's search box takes the number as a base id and as a file id at
    // once; it brings its own window forward.
    if (dialog_search(num)) return;
    SetWindowTextW(g_app->hwnd_search_edit, num);
    SendMessageW(g_app->hwnd_search_fileid_check, BM_SETCHECK,
                 by_file_id ? BST_CHECKED : BST_UNCHECKED, 0);
    apply_filters();
    if (g_app->hwnd_main) {
        SetForegroundWindow(g_app->hwnd_main);
        SetFocus(g_app->hwnd_list);
    }
}

LRESULT CALLBACK ChatLinkWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_CL_DECODE: cl_do_decode(); return 0;
        case ID_CL_RESOLVE: cl_resolve_asset(); return 0;
        case ID_CL_REBUILD: cl_rebuild_map(); return 0;
        case ID_CL_OPEN_ICON: cl_open_fid(g_cl_icon_fid); return 0;
        case ID_CL_OPEN_MODEL: cl_open_fid(g_cl_model_fid); return 0;
        case ID_CL_SEARCH_BASE: cl_search(false); return 0;
        case ID_CL_SEARCH_FILE: cl_search(true); return 0;
        case ID_CL_CLOSE: DestroyWindow(hwnd); return 0;
        }
        break;
    case WM_APP_CMAP_DONE: cl_show_resolved(); return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY:
        g_cl_wnd = g_cl_input = g_cl_output = g_cl_status = nullptr;
        dialog_destroyed(shell::Dialog::ChatLink);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void open_chat_link_decoder(HWND owner) {
    if (g_cl_wnd) {  // already open -> just bring it forward
        present_dialog(shell::Dialog::ChatLink, g_cl_wnd);
        return;
    }
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = ChatLinkWndProc;
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"Gw2ChatLinkWnd";
        RegisterClassW(&wc);
        registered = true;
    }
    const int W = 560, H = 470;
    g_cl_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"Gw2ChatLinkWnd", L"Decode a chat link",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT,
                               W, H, owner, nullptr, g_hinstance, nullptr);
    if (!g_cl_wnd) return;

    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    HFONT mono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0,
                             FIXED_PITCH | FF_MODERN, L"Consolas");

    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h,
                  UINT_PTR id) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_cl_wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };

    mk(L"STATIC", L"Paste a chat link, like [&AgH1WQAA]:", SS_LEFT, 10, 10, 400, 18, ID_CL_LABEL);
    g_cl_input = mk(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 10, 30, W - 130, 24, ID_CL_INPUT);
    mk(L"BUTTON", L"Decode", BS_DEFPUSHBUTTON, W - 110, 29, 90, 26, ID_CL_DECODE);

    g_cl_output = mk(L"EDIT", L"", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                     10, 64, W - 24, H - 200, ID_CL_OUTPUT);
    SendMessageW(g_cl_output, WM_SETFONT, reinterpret_cast<WPARAM>(mono), TRUE);

    mk(L"BUTTON", L"Find its files", BS_PUSHBUTTON, 10, H - 128, 140, 26, ID_CL_RESOLVE);
    mk(L"BUTTON", L"Rebuild content map", BS_PUSHBUTTON, 155, H - 128, 160, 26, ID_CL_REBUILD);
    g_cl_status = mk(L"STATIC", L"", SS_LEFT, 10, H - 98, W - 24, 18, ID_CL_STATUS);
    mk(L"BUTTON", L"Open model", BS_PUSHBUTTON, 10, H - 76, 100, 28, ID_CL_OPEN_MODEL);
    mk(L"BUTTON", L"Open texture", BS_PUSHBUTTON, 115, H - 76, 100, 28, ID_CL_OPEN_ICON);
    HWND search_base = mk(L"BUTTON", L"Search as base ID", BS_PUSHBUTTON, 340, H - 76, 115, 28, ID_CL_SEARCH_BASE);
    mk(L"BUTTON", L"Search this number", BS_PUSHBUTTON, 220, H - 76, 115, 28, ID_CL_SEARCH_FILE);
    // The shell's search box takes both kinds of number at once.
    if (shell::dialogs_hosted()) ShowWindow(search_base, SW_HIDE);
    mk(L"BUTTON", L"Close", BS_PUSHBUTTON, W - 90, H - 76, 80, 28, ID_CL_CLOSE);

    present_dialog(shell::Dialog::ChatLink, g_cl_wnd);
    if (!shell::dialogs_hosted()) SetFocus(g_cl_input);
}

// Shared post-open logic: an index DB has already been opened via castlemist::db::open().
// Auto-opens the .dat it references (for previews), builds the Type/Container
// column map + filter combos. `silent` suppresses the missing-.dat popup (used by
// the startup auto-loader, where an absent archive is fine).

} // namespace castlemist::ui
