#include "castlemist/ui/mft_listview.h"

#include "castlemist/ui/list_anchor.h"
#include "castlemist/ui/theme.h"

#include "detail/asset_age_view.h"

#include <algorithm>
#include <commctrl.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <utility>

namespace castlemist::mft {

namespace {

constexpr int kColumnCount = 12;
constexpr int kColEra = 10;        // release era estimate (AgeProvider)
constexpr int kColFirstSeen = 11;  // first observed revision (AgeProvider)

// A row selected from the keyboard opens once the selection has rested this long
// (UI2 audit F4). Each opening clears the panes and starts an extract; holding Down
// moves the selection about 30 times a second, so without the wait every row passed
// started one, and the bar fell behind the key. A click, or a caller's select_row /
// select_base_id, opens at once.
constexpr UINT_PTR kSelectTimer = 0x534C;  // 'SL'
constexpr UINT kSelectDelayMs = 70;

struct MftListState {
    Gw2Dat* data_gw2 = nullptr;
    std::vector<size_t> display_order; // indices into mft_base_id_data_list, in the order shown
    int sort_column = -1;              // -1 == natural (archive) order
    bool sort_ascending = true;
    SelectionCallback on_select;
    MetadataProvider meta_provider;    // Type/Container columns (from an index DB)
    SizeProvider size_provider;        // real Uncompressed size (from an index DB)
    NameProvider name_provider;        // in-game names (content map + GW2 API)
    AssetPathProvider asset_path_provider;  // developer paths from the collision manifest
    ContentFolderProvider folder_provider;  // content folder names proven by their hash
    GuessProvider guess_provider;      // guessed names, for rows with no in-game name
    GuessShownPeek guess_shown;        // custom draw: does the row's Name cell show a guess
    AgeProvider age_provider;          // Era / First seen columns (immutable AssetAges)
    COLORREF item_text = CLR_DEFAULT;  // the row's own text colour, restored after a guess cell
    bool item_plain = false;           // the row is selected or hot: no grey on it
    int pending_row = -1;              // selected, waiting out kSelectDelayMs before it opens
    bool selecting = false;            // select_row is setting the selection: open it at once
    bool anchoring = false;            // the selection follows its entry to a new row: open nothing
};

MftListState* get_state(HWND listview) {
    return reinterpret_cast<MftListState*>(GetWindowLongPtrW(listview, GWLP_USERDATA));
}

// The browser shell's second view of the rows (set_redraw_observer, set_filter_observer).
RedrawObserver g_redraw_observer;
FilterObserver g_filter_observer;

constexpr size_t kNoRow = static_cast<size_t>(-1);

// Where a base id stands in the archive's list, which is sorted by base id (gw2dat.h) and
// mostly numbered from 1 without gaps: the first look is nearly always right.
size_t index_of_base_id(const MftListState& state, uint32_t base_id) {
    const auto& list = state.data_gw2->mft_base_id_data_list;
    if (base_id != 0 && base_id <= list.size() && list[base_id - 1].base_id == base_id) return base_id - 1;
    const auto it = std::lower_bound(list.begin(), list.end(), base_id,
                                     [](const MftBaseIdData& e, uint32_t key) { return e.base_id < key; });
    return it != list.end() && it->base_id == base_id ? static_cast<size_t>(it - list.begin()) : kNoRow;
}

size_t row_count(const MftListState& state) { return state.display_order.size(); }

size_t row_to_base_index(const MftListState& state, int row) {
    return state.display_order[static_cast<size_t>(row)];
}

// The shown rows' base indices in archive order, for working out sort keys: the
// providers look rows up in tables keyed by base id, and asking in display order --
// already sorted by another column -- jumps all over them (a Container sort after a
// Type sort took several times as long). The keys, and so the order, are the same.
std::vector<size_t> shown_in_archive_order(const MftListState& state) {
    std::vector<uint8_t> shown(state.data_gw2->mft_base_id_data_list.size(), 0);
    for (size_t i : state.display_order) shown[i] = 1;
    std::vector<size_t> out;
    out.reserve(state.display_order.size());
    for (size_t i = 0; i < shown.size(); ++i)
        if (shown[i]) out.push_back(i);
    return out;
}

// Numeric value backing column `column`'s sort order, for base_index into mft_base_id_data_list.
uint64_t sort_key(const MftListState& state, size_t base_index, int column) {
    const MftBaseIdData& base_entry = state.data_gw2->mft_base_id_data_list[base_index];
    const MftData* mft = nullptr;
    if (base_entry.base_id >= 1 && (base_entry.base_id - 1) < state.data_gw2->mft_data_list.size()) {
        mft = &state.data_gw2->mft_data_list[base_entry.base_id - 1];
    }

    switch (column) {
    case 0: return static_cast<uint64_t>(base_index);
    case 1: return base_entry.base_id;
    case 2: return base_entry.file_id.empty() ? 0 : base_entry.file_id[0];
    case 3: return mft ? mft->offset : 0;
    case 4: return mft ? mft->size : 0;
    case 5: {
        // Prefer the index's real decompressed size (the MFT field is 0 whenever
        // the entry is compressed), so sorting by this column is meaningful.
        uint64_t usize = 0;
        if (state.size_provider && state.size_provider(base_entry.base_id, usize)) return usize;
        return mft ? mft->uncompressed_size : 0;
    }
    case 6: return mft ? mft->compression_flag : 0;
    default: return 0;
    }
}

// Type (7) and Container (8) are strings from an index DB, not numbers, so they
// cannot go through sort_key()'s uint64_t comparison -- sort them by the same
// text the column displays instead. A row the metadata provider has nothing for
// (no index loaded, or this base_id isn't in it) sorts after every known value,
// in either direction, so "unsorted" rows do not scatter through the middle.
//
// The provider is asked once per shown row, never from the comparator: it builds
// two strings per call, and the comparator runs n log n times (about 30 million
// calls, 4.6-6 s, for the whole archive). The few distinct texts are ranked once,
// texts equal but for case sharing a rank, so comparing two ranks gives what
// _wcsicmp gave on the texts and the order is the one the string comparator made.
void apply_string_sort(MftListState& state, int column, bool ascending) {
    const auto& list = state.data_gw2->mft_base_id_data_list;
    constexpr uint32_t kUnknown = UINT32_MAX;
    std::vector<uint32_t> rank(list.size(), kUnknown);  // by base index; shown rows only
    std::unordered_map<std::wstring, uint32_t> text_id;  // distinct text -> id in `texts`
    std::vector<const std::wstring*> texts;
    std::wstring type, container;
    for (size_t i : shown_in_archive_order(state)) {
        type.clear();
        container.clear();
        if (!state.meta_provider(list[i].base_id, type, container)) continue;
        const auto [it, added] = text_id.try_emplace(column == 7 ? type : container, static_cast<uint32_t>(texts.size()));
        if (added) texts.push_back(&it->first);
        rank[i] = it->second;
    }
    std::vector<uint32_t> by_text(texts.size());
    for (uint32_t id = 0; id < by_text.size(); ++id) by_text[id] = id;
    std::sort(by_text.begin(), by_text.end(),
              [&](uint32_t a, uint32_t b) { return _wcsicmp(texts[a]->c_str(), texts[b]->c_str()) < 0; });
    std::vector<uint32_t> rank_of(texts.size());
    for (size_t k = 0; k < by_text.size(); ++k) {
        const bool same = k > 0 && _wcsicmp(texts[by_text[k]]->c_str(), texts[by_text[k - 1]]->c_str()) == 0;
        rank_of[by_text[k]] = same ? rank_of[by_text[k - 1]] : static_cast<uint32_t>(k);
    }
    for (size_t i : state.display_order)
        if (rank[i] != kUnknown) rank[i] = rank_of[rank[i]];
    std::sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        const bool ha = rank[a] != kUnknown, hb = rank[b] != kUnknown;
        if (!ha || !hb) return hb && !ha ? false : (ha && !hb);
        return ascending ? (rank[a] < rank[b]) : (rank[a] > rank[b]);
    });
}

enum class NameTier : uint8_t { Api, AssetPath, Guess, Folder, Blank };

// The Name cell's marker for an asset-path name: the path's leaf, not a game name,
// so it must not read like one ("~ " marks a guess the same way). The full path is
// the row's tooltip and stays in the info panel.
constexpr const wchar_t* kAssetNameMarker = L"\u25C7 ";

// "Creature\Animal\Crab\Crab.amdl2" -> "Crab": the last component, less its
// extension. A path with no usable leaf is shown whole.
std::wstring asset_leaf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    std::wstring leaf = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (const size_t dot = leaf.rfind(L'.'); dot != std::wstring::npos && dot > 0) leaf.resize(dot);
    return leaf.empty() ? path : leaf;
}

// `full_path`, when given, receives the asset path an AssetPath name was taken from, or a
// Folder's whole dotted name: the one pointer the provider returned, checked, so a caller
// never asks again. The folder is last: it shows only while nothing better is known, so
// asking for the guess first (which starts it) lets the guess replace it.
NameTier row_name(const MftListState& state, const MftBaseIdData& e, bool fetch, std::wstring& text,
                  std::wstring* full_path = nullptr) {
    const bool api = state.name_provider && state.name_provider(e.file_id, fetch, text);
    if (api && text != L"\x2026" && !text.empty()) return NameTier::Api;
    if (state.asset_path_provider) {
        if (const auto* path = state.asset_path_provider(e.base_id); path && !path->empty()) {
            text = asset_leaf(*path);
            if (full_path) *full_path = *path;
            return NameTier::AssetPath;
        }
    }
    if (!api && state.guess_provider && state.guess_provider(e.base_id, fetch, text) && !text.empty())
        return NameTier::Guess;
    if (state.folder_provider) {
        if (const ContentFolderName* name = state.folder_provider(e.file_id); name && !name->label.empty()) {
            text = name->label;
            if (full_path) *full_path = name->full;
            return NameTier::Folder;
        }
    }
    if (!api) text.clear();
    return NameTier::Blank;
}

// Name (9): each shown row's name worked out once, then sorted by tier (API name,
// asset path, guess, folder, blank), then A-Z or Z-A within each tier. Blanks retain
// archive order in either direction. Only what is already known
// counts: nothing is fetched or guessed for the sort. The order is a snapshot: a
// name or guess that arrives later is drawn where its row already is, and the rows
// move only when the sort is applied again (mft_listview.h, GuessProvider). Rows the
// filter hides are not asked: a filter of ten rows names ten, not the whole archive.
void apply_name_sort(MftListState& state, bool ascending) {
    const auto& list = state.data_gw2->mft_base_id_data_list;
    const std::vector<size_t> shown = shown_in_archive_order(state);
    std::vector<uint32_t> slot(list.size());  // base index -> its name below
    std::vector<std::wstring> names(shown.size());
    std::vector<NameTier> rank(shown.size());
    for (size_t k = 0; k < shown.size(); ++k) {
        const size_t i = shown[k];
        slot[i] = static_cast<uint32_t>(k);
        rank[k] = row_name(state, list[i], false, names[k]);
    }
    std::stable_sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        const uint32_t sa = slot[a], sb = slot[b];
        if (rank[sa] != rank[sb]) return rank[sa] < rank[sb];
        if (rank[sa] == NameTier::Blank) return false;
        int c = _wcsicmp(names[sa].c_str(), names[sb].c_str());
        return ascending ? (c < 0) : (c > 0);
    });
}

void apply_sort(MftListState& state) {
    if (state.sort_column < 0 || state.data_gw2 == nullptr) {
        return;
    }
    int column = state.sort_column;
    bool ascending = state.sort_ascending;
    if (column == kColEra || column == kColFirstSeen) {
        // sort_by_age breaks ties by base index, so it needs no pre-sort.
        if (!state.age_provider) {
            std::sort(state.display_order.begin(), state.display_order.end());  // no age: archive order
            return;
        }
        const auto& list = state.data_gw2->mft_base_id_data_list;
        castlemist::ui::age::sort_by_age(
            state.display_order, [&list](size_t i) { return list[i].base_id; }, state.age_provider,
            column == kColEra ? castlemist::ui::age::AgeColumn::Era : castlemist::ui::age::AgeColumn::FirstSeen,
            ascending);
        return;
    }
    if (column == 9) {
        std::sort(state.display_order.begin(), state.display_order.end());  // stable base for the unnamed
        if (state.name_provider || state.asset_path_provider || state.folder_provider || state.guess_provider)
            apply_name_sort(state, ascending);
        return;
    }
    if ((column == 7 || column == 8) && state.meta_provider) {
        apply_string_sort(state, column, ascending);
        return;
    }
    // Each shown row's key once (Uncompressed asks the size provider), then a sort
    // on the keys: the same comparisons, so the same order, without a provider call
    // and a std::function hop per comparison.
    std::vector<uint64_t> key(state.data_gw2->mft_base_id_data_list.size());
    for (size_t i : shown_in_archive_order(state)) key[i] = sort_key(state, i, column);
    std::sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        return ascending ? (key[a] < key[b]) : (key[a] > key[b]);
    });
}

void update_sort_arrow(HWND listview, const MftListState& state) {
    HWND header = ListView_GetHeader(listview);
    if (header == nullptr) {
        return;
    }
    for (int i = 0; i < kColumnCount; i++) {
        HDITEMW hdi{};
        hdi.mask = HDI_FORMAT;
        if (!Header_GetItem(header, i, &hdi)) {
            continue;
        }
        hdi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == state.sort_column) {
            hdi.fmt |= state.sort_ascending ? HDF_SORTUP : HDF_SORTDOWN;
        }
        Header_SetItem(header, i, &hdi);
    }
}

void add_column(HWND listview, int index, const wchar_t* text, int width) {
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.pszText = const_cast<wchar_t*>(text);
    col.cx = width;
    col.iSubItem = index;
    ListView_InsertColumn(listview, index, &col);
}

void fill_disp_info(MftListState& state, NMLVDISPINFOW& info) {
    if (!(info.item.mask & LVIF_TEXT) || state.data_gw2 == nullptr) {
        return;
    }

    size_t base_index = row_to_base_index(state, info.item.iItem);
    if (base_index >= state.data_gw2->mft_base_id_data_list.size()) {
        return;
    }

    const MftBaseIdData& base_entry = state.data_gw2->mft_base_id_data_list[base_index];
    const MftData* mft = nullptr;
    if (base_entry.base_id >= 1 && (base_entry.base_id - 1) < state.data_gw2->mft_data_list.size()) {
        mft = &state.data_gw2->mft_data_list[base_entry.base_id - 1];
    }

    switch (info.item.iSubItem) {
    case 0:
        swprintf(info.item.pszText, info.item.cchTextMax, L"%d", info.item.iItem);
        break;
    case 1:
        swprintf(info.item.pszText, info.item.cchTextMax, L"%u", base_entry.base_id);
        break;
    case 2: {
        std::wstring joined;
        const size_t shown = std::min<size_t>(base_entry.file_id.size(), 8);
        for (size_t i = 0; i < shown; i++) {
            if (i != 0) joined += L",";
            joined += std::to_wstring(base_entry.file_id[i]);
        }
        if (base_entry.file_id.size() > shown) joined += L",...";
        wcsncpy(info.item.pszText, joined.c_str(), static_cast<size_t>(info.item.cchTextMax) - 1);
        info.item.pszText[info.item.cchTextMax - 1] = L'\0';
        break;
    }
    case 3:
        swprintf(info.item.pszText, info.item.cchTextMax, L"0x%llX", mft ? static_cast<unsigned long long>(mft->offset) : 0ULL);
        break;
    case 4:
        swprintf(info.item.pszText, info.item.cchTextMax, L"%u", mft ? mft->size : 0);
        break;
    case 5: {
        // The MFT's uncompressed_size is 0 for compressed entries, so use the index's
        // real decompressed size when available (marked "*" as index-derived).
        uint64_t usize = 0;
        if (state.size_provider && state.size_provider(base_entry.base_id, usize))
            swprintf(info.item.pszText, info.item.cchTextMax, L"%llu",
                     static_cast<unsigned long long>(usize));
        else
            swprintf(info.item.pszText, info.item.cchTextMax, L"%u", mft ? mft->uncompressed_size : 0);
        break;
    }
    case 6:
        swprintf(info.item.pszText, info.item.cchTextMax, L"%u", mft ? mft->compression_flag : 0);
        break;
    case 7:
    case 8: {
        if (!state.meta_provider) break;
        std::wstring type, container;
        if (state.meta_provider(base_entry.base_id, type, container)) {
            const std::wstring& v = (info.item.iSubItem == 7) ? type : container;
            wcsncpy(info.item.pszText, v.c_str(), static_cast<size_t>(info.item.cchTextMax) - 1);
            info.item.pszText[info.item.cchTextMax - 1] = L'\0';
        }
        break;
    }
    case 9: {
        std::wstring name;
        const NameTier tier = row_name(state, base_entry, true, name);
        if (tier == NameTier::Guess) name = L"~ " + name;
        else if (tier == NameTier::AssetPath || tier == NameTier::Folder) name = kAssetNameMarker + name;
        wcsncpy(info.item.pszText, name.c_str(), static_cast<size_t>(info.item.cchTextMax) - 1);
        info.item.pszText[info.item.cchTextMax - 1] = L'\0';
        break;
    }
    case kColEra:
    case kColFirstSeen: {
        if (!state.age_provider) break;
        castlemist::db::AssetAge age;
        if (!state.age_provider(base_entry.base_id, age)) break;
        const std::wstring v = info.item.iSubItem == kColEra
                                   ? castlemist::ui::age::era_cell(age, castlemist::db::release_eras())
                                   : castlemist::ui::age::first_seen_cell(age);
        wcsncpy(info.item.pszText, v.c_str(), static_cast<size_t>(info.item.cchTextMax) - 1);
        info.item.pszText[info.item.cchTextMax - 1] = L'\0';
        break;
    }
    default:
        break;
    }
}

// Greys a guessed Name cell. Every subitem gets a colour (the row's own one
// otherwise), or the grey would carry over into the cells drawn after it. A
// selected or hot row keeps the control's own text colour, which is the one that
// reads on its highlight; the "~" still marks the guess. Paint only asks the
// side-effect-free lookups: nothing loads or allocates here.
LRESULT on_custom_draw(MftListState& state, NMLVCUSTOMDRAW& cd) {
    switch (cd.nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return (state.guess_shown || state.age_provider) ? CDRF_NOTIFYITEMDRAW : CDRF_DODEFAULT;
    case CDDS_ITEMPREPAINT: {
        state.item_text = cd.clrText;
        const int row = static_cast<int>(cd.nmcd.dwItemSpec);
        // uItemState's CDIS_SELECTED is not reliable for a list view: ask the control.
        state.item_plain = (cd.nmcd.uItemState & CDIS_HOT) != 0 ||
                           (ListView_GetItemState(cd.nmcd.hdr.hwndFrom, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        cd.clrText = state.item_text;
        const int row = static_cast<int>(cd.nmcd.dwItemSpec);
        const bool grey_candidate = (cd.iSubItem == 9 && state.guess_shown) ||
                                    (cd.iSubItem == kColEra && state.age_provider);
        if (grey_candidate && !state.item_plain && row >= 0 && static_cast<size_t>(row) < row_count(state)) {
            const size_t base_index = row_to_base_index(state, row);
            if (base_index < state.data_gw2->mft_base_id_data_list.size()) {
                const MftBaseIdData& e = state.data_gw2->mft_base_id_data_list[base_index];
                if (cd.iSubItem == 9) {
                    const auto* path = state.asset_path_provider ? state.asset_path_provider(e.base_id) : nullptr;
                    if ((!path || path->empty()) && state.guess_shown(e.base_id, e.file_id))
                        cd.clrText = castlemist::ui::kColSubtle;
                } else {
                    // An estimated era reads like a guessed name: "~ " and grey. The age
                    // provider is a lookup in an immutable table -- nothing loads here.
                    castlemist::db::AssetAge age;
                    if (state.age_provider(e.base_id, age) && castlemist::ui::age::era_is_estimate(age))
                        cd.clrText = castlemist::ui::kColSubtle;
                }
            }
        }
        return CDRF_NEWFONT;
    }
    default:
        return CDRF_DODEFAULT;
    }
}

} // namespace

HWND create(HWND parent, HINSTANCE instance, int control_id) {
    // LVS_SHOWSELALWAYS keeps the selected row drawn in the selection colour after
    // the list loses focus. Without it the blue bar vanishes the moment you click
    // the preview, the 3D view or any other pane, so there is no longer anything on
    // screen saying which entry is being shown. Every other listview in the app
    // (window_proc.cpp) already sets it; this one was the exception.
    HWND listview =
        CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL |
                             LVS_SHOWSELALWAYS,
                         0, 0, 0, 0,
                         parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(control_id)), instance, nullptr);
    if (listview == nullptr) {
        return nullptr;
    }

    // LVS_EX_DOUBLEBUFFER: the control draws each update off screen and copies it in
    // once. Without it a report view paints backgrounds, text and grid lines straight
    // to the screen and scrolls by blitting the old pixels, which with grid lines
    // smears or doubles lines and half-draws rows on a fast wheel or thumb drag, and
    // flickers the Name column as guesses arrive (UI2 audit F5). The app's other lists
    // already set it (data_status_ui.cpp).
    ListView_SetExtendedListViewStyle(listview,
                                      LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_INFOTIP | LVS_EX_DOUBLEBUFFER);

    add_column(listview, 0, L"#", 50);
    add_column(listview, 1, L"Base ID", 80);
    add_column(listview, 2, L"File ID(s)", 170);
    add_column(listview, 3, L"Offset", 110);
    add_column(listview, 4, L"Size", 90);
    add_column(listview, 5, L"Uncompressed", 100);
    add_column(listview, 6, L"Comp", 50);
    add_column(listview, 7, L"Type", 70);
    add_column(listview, 8, L"Container", 80);
    add_column(listview, 9, L"Name", 220);
    add_column(listview, kColEra, L"Era", 130);
    add_column(listview, kColFirstSeen, L"First seen", 85);

    SetWindowLongPtrW(listview, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new MftListState()));
    return listview;
}

namespace {

// Drops a keyboard selection still waiting to open (kSelectDelayMs).
void cancel_pending_select(HWND listview, MftListState& state) {
    if (state.pending_row < 0) return;
    KillTimer(listview, kSelectTimer);
    state.pending_row = -1;
}

// CASTLEMIST_LIST_TRACE=<file>: one line per change of the rows, the selection or the
// view (what, rows, selected row and entry, top row), for checking the list's
// stability on real data.
void trace(HWND listview, const MftListState& state, const char* what) {
    static FILE* f = [] {
        const char* path = std::getenv("CASTLEMIST_LIST_TRACE");
        return path && *path ? std::fopen(path, "a") : nullptr;
    }();
    if (!f || !state.data_gw2) return;
    const int sel = ListView_GetNextItem(listview, -1, LVNI_SELECTED);
    const int top = ListView_GetTopIndex(listview);
    uint32_t base = 0;
    if (sel >= 0 && static_cast<size_t>(sel) < state.display_order.size())
        base = state.data_gw2->mft_base_id_data_list[state.display_order[static_cast<size_t>(sel)]].base_id;
    std::fprintf(f, "%10llu %-14s rows %zu, selected row %d = base %u, top row %d, on screen at row %d\n",
                 static_cast<unsigned long long>(GetTickCount64()), what, state.display_order.size(), sel, base, top,
                 sel >= 0 ? sel - top : -1);
    std::fflush(f);
}

// The list's rows before a change, its selected entry and its view (castlemist/ui/list_anchor.h).
struct Anchor {
    std::vector<uint32_t> before;
    uint32_t selected = castlemist::ui::anchor::kNoKey;
    castlemist::ui::anchor::View view;
};

int row_height(HWND listview) {
    RECT r{};
    if (ListView_GetItemCount(listview) > 0 && ListView_GetItemRect(listview, 0, &r, LVIR_BOUNDS) && r.bottom > r.top)
        return r.bottom - r.top;
    return 18;
}

Anchor capture(HWND listview, const MftListState& state) {
    Anchor a;
    a.before.assign(state.display_order.begin(), state.display_order.end());
    const int sel = ListView_GetNextItem(listview, -1, LVNI_SELECTED);
    if (sel >= 0 && static_cast<size_t>(sel) < state.display_order.size())
        a.selected = static_cast<uint32_t>(state.display_order[static_cast<size_t>(sel)]);
    a.view.row_h = row_height(listview);
    a.view.scroll = static_cast<int64_t>(ListView_GetTopIndex(listview)) * a.view.row_h;
    a.view.viewport_h = std::max(1, ListView_GetCountPerPage(listview)) * a.view.row_h;
    return a;
}

// After the rows changed: the selected entry selected (and focused) at its new row, or
// nothing selected when it left the list, and the view kept on its entry. The
// selection moves without LVN_ITEMCHANGED doing anything: the entry is the one already
// open, so nothing is opened again.
void restore(HWND listview, MftListState& state, const Anchor& a) {
    std::vector<uint32_t> after(state.display_order.begin(), state.display_order.end());
    const castlemist::ui::anchor::Result r = castlemist::ui::anchor::reanchor(a.before, after, a.selected, a.view);
    state.anchoring = true;
    ListView_SetItemState(listview, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (r.selected_row >= 0)
        ListView_SetItemState(listview, r.selected_row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    // Report view scrolls by whole rows: ListView_Scroll's dy is rounded to them.
    const int target_top = static_cast<int>(r.scroll / std::max(1, a.view.row_h));
    // The selection left the list: the focus (not a selection) goes to the top row on
    // screen, so the arrow keys go on from what the user sees, not from row 0.
    const int count = static_cast<int>(after.size());
    if (r.selected_row < 0 && count > 0)
        ListView_SetItemState(listview, std::min(target_top, count - 1), LVIS_FOCUSED, LVIS_FOCUSED);
    state.anchoring = false;
    const int top = ListView_GetTopIndex(listview);
    if (target_top != top) ListView_Scroll(listview, 0, (target_top - top) * a.view.row_h);
}

} // namespace

void set_source(HWND listview, Gw2Dat& data_gw2, bool select_first) {
    MftListState* state = get_state(listview);
    if (state == nullptr) {
        return;
    }
    cancel_pending_select(listview, *state);

    state->data_gw2 = &data_gw2;
    state->sort_column = -1;
    state->sort_ascending = true;

    state->display_order.resize(data_gw2.mft_base_id_data_list.size());
    for (size_t i = 0; i < data_gw2.mft_base_id_data_list.size(); i++) {
        state->display_order[i] = i;
    }

    update_sort_arrow(listview, *state);
    ListView_SetItemCountEx(listview, static_cast<int>(data_gw2.mft_base_id_data_list.size()), LVSICF_NOSCROLL);
    if (select_first) {
        select_row(listview, 0);
        return;
    }
    // A selection going away opens nothing (LVN_ITEMCHANGED opens a row that becomes selected).
    ListView_SetItemState(listview, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
}

// Select (and focus) one row, replacing whatever was selected. Setting LVIS_SELECTED
// raises LVN_ITEMCHANGED, which is what drives the preview -- so this both moves the
// blue bar and loads the entry, keeping the two in step.
void select_row(HWND listview, int row) {
    if (listview == nullptr || row < 0 || row >= ListView_GetItemCount(listview)) {
        return;
    }
    // A caller's selection opens at once, as a click does: not after the keyboard's wait.
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        cancel_pending_select(listview, *state);
        state->selecting = true;
    }
    ListView_SetItemState(listview, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    if (state != nullptr) state->selecting = false;
    ListView_EnsureVisible(listview, row, FALSE);
}

int display_row_of(const std::vector<size_t>& display_order, size_t base_index) {
    const auto it = std::find(display_order.begin(), display_order.end(), base_index);
    return it == display_order.end() ? -1 : static_cast<int>(it - display_order.begin());
}

bool select_base_id(HWND listview, uint32_t base_id) {
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) return false;
    const size_t index = index_of_base_id(*state, base_id);
    if (index == kNoRow) return false;
    const int row = display_row_of(state->display_order, index);
    if (row < 0 || row >= ListView_GetItemCount(listview)) return false;
    // Clear the selection first, so selecting the row is a change and raises LVN_ITEMCHANGED
    // even when it was the selected row (on_entry_selected drops a duplicate still in flight).
    ListView_SetItemState(listview, -1, 0, LVIS_SELECTED);
    select_row(listview, row);
    return true;
}

void set_filter(HWND listview, std::vector<uint32_t> base_ids) {
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) {
        return;
    }
    // The rows are about to change under a row still waiting to open.
    cancel_pending_select(listview, *state);
    const Anchor anchor = capture(listview, *state);

    if (base_ids.empty()) {
        state->display_order.resize(state->data_gw2->mft_base_id_data_list.size());
        for (size_t i = 0; i < state->display_order.size(); i++) {
            state->display_order[i] = i;
        }
    } else {
        state->display_order.clear();
        state->display_order.reserve(base_ids.size());
        for (uint32_t id : base_ids) {
            if (const size_t index = index_of_base_id(*state, id); index != kNoRow) {
                state->display_order.push_back(index);
            }
        }
    }

    apply_sort(*state);
    ListView_SetItemCountEx(listview, static_cast<int>(row_count(*state)), LVSICF_NOSCROLL);
    // The selection follows its entry to its new row (or goes, when the filter dropped
    // it), and the view stays on its entry: rows a filter adds or removes never push it.
    // A search never opens an entry by itself (owner's call: only a click loads one):
    // the entry kept selected is the one already open, and nothing else is selected.
    // navigate_to_file_id selects its own row.
    restore(listview, *state, anchor);
    // No erase: the double-buffered control paints its own background with the rows.
    InvalidateRect(listview, nullptr, FALSE);
    trace(listview, *state, "filter");
    if (g_filter_observer) g_filter_observer(listview, base_ids);
}

void set_selection_callback(HWND listview, SelectionCallback callback) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->on_select = std::move(callback);
    }
}

void set_metadata_provider(HWND listview, MetadataProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->meta_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_name_provider(HWND listview, NameProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->name_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_asset_path_provider(HWND listview, AssetPathProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->asset_path_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_content_folder_provider(HWND listview, ContentFolderProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->folder_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_guess_provider(HWND listview, GuessProvider provider, GuessShownPeek shown) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->guess_provider = std::move(provider);
        state->guess_shown = std::move(shown);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_age_provider(HWND listview, AgeProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->age_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

void set_size_provider(HWND listview, SizeProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->size_provider = std::move(provider);
        InvalidateRect(listview, nullptr, FALSE);
    }
}

namespace {

// The rows on screen: [first, last], or first > last when there are none.
std::pair<int, int> visible_rows(HWND listview) {
    const int count = ListView_GetItemCount(listview);
    const int top = ListView_GetTopIndex(listview);
    // A partly shown row at the bottom is not counted by GetCountPerPage: one more.
    const int last = std::min(count - 1, top + ListView_GetCountPerPage(listview));
    return {top, last};
}

} // namespace

void set_redraw_observer(RedrawObserver observer) { g_redraw_observer = std::move(observer); }
void set_filter_observer(FilterObserver observer) { g_filter_observer = std::move(observer); }

RowNameTier row_name_of(HWND listview, uint32_t base_id, bool fetch, std::wstring& text, std::wstring* path) {
    text.clear();
    const MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) return RowNameTier::Blank;
    const size_t index = index_of_base_id(*state, base_id);
    if (index == kNoRow) return RowNameTier::Blank;
    switch (row_name(*state, state->data_gw2->mft_base_id_data_list[index], fetch, text, path)) {
    case NameTier::Api: return RowNameTier::Api;
    case NameTier::AssetPath: return RowNameTier::AssetPath;
    case NameTier::Guess: return RowNameTier::Guess;
    case NameTier::Folder: return RowNameTier::Folder;
    case NameTier::Blank: break;
    }
    // The name provider answers an ellipsis while a request for the name is out.
    const bool pending = text == L"\x2026";
    text.clear();
    return pending ? RowNameTier::Pending : RowNameTier::Blank;
}

void redraw_visible_rows(HWND listview) {
    if (listview == nullptr) return;
    const auto [first, last] = visible_rows(listview);
    if (first <= last) ListView_RedrawItems(listview, first, last);
    if (g_redraw_observer) g_redraw_observer(listview, nullptr);
}

size_t redraw_rows_showing(HWND listview, const std::vector<uint32_t>& base_ids) {
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr || base_ids.empty()) return 0;
    if (g_redraw_observer) g_redraw_observer(listview, &base_ids);
    std::vector<uint32_t> ids = base_ids;
    std::sort(ids.begin(), ids.end());
    const auto& list = state->data_gw2->mft_base_id_data_list;
    const auto [first, last] = visible_rows(listview);
    size_t redrawn = 0;
    for (int row = first; row <= last && static_cast<size_t>(row) < row_count(*state); ++row) {
        const size_t base_index = row_to_base_index(*state, row);
        if (base_index >= list.size() || !std::binary_search(ids.begin(), ids.end(), list[base_index].base_id))
            continue;
        ListView_RedrawItems(listview, row, row);
        ++redrawn;
    }
    return redrawn;
}

// Resolves a display row to its base_id and invokes the selection callback.
// on_entry_selected() dedupes an in-flight request for the same row, so calling
// this from both LVN_ITEMCHANGED and NM_CLICK/NM_DBLCLK is safe.
void fire_select_for_row(MftListState& state, int row) {
    if (row < 0 || static_cast<size_t>(row) >= row_count(state)) {
        return;
    }
    size_t base_index = row_to_base_index(state, row);
    if (base_index >= state.data_gw2->mft_base_id_data_list.size()) {
        return;
    }
    uint32_t base_id = state.data_gw2->mft_base_id_data_list[base_index].base_id;
    if (base_id >= 1 && state.on_select) {
        state.on_select(base_id - 1);
    }
}

namespace {

// kSelectTimer: the keyboard selection has rested; open it if it is still the one selected.
void CALLBACK on_select_timer(HWND listview, UINT, UINT_PTR id, DWORD) {
    KillTimer(listview, id);
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) return;
    const int row = state->pending_row;
    state->pending_row = -1;
    if (row >= 0 && ListView_GetNextItem(listview, -1, LVNI_SELECTED) == row) fire_select_for_row(*state, row);
}

} // namespace

LRESULT handle_notify(HWND listview, NMHDR* notify) {
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) {
        return 0;
    }

    if (notify->code == LVN_GETDISPINFOW) {
        fill_disp_info(*state, *reinterpret_cast<NMLVDISPINFOW*>(notify));
        return 0;
    }

    if (notify->code == LVN_GETINFOTIPW) {
        // A row named by its asset path or content folder: the whole name, which the cell shortens.
        auto* tip = reinterpret_cast<NMLVGETINFOTIPW*>(notify);
        if (tip->pszText && tip->cchTextMax > 0 && (state->asset_path_provider || state->folder_provider) && tip->iItem >= 0 &&
            static_cast<size_t>(tip->iItem) < row_count(*state)) {
            const size_t base_index = row_to_base_index(*state, tip->iItem);
            if (base_index < state->data_gw2->mft_base_id_data_list.size()) {
                const MftBaseIdData& e = state->data_gw2->mft_base_id_data_list[base_index];
                std::wstring name, path;
                const NameTier tier = row_name(*state, e, false, name, &path);
                if (tier == NameTier::AssetPath || tier == NameTier::Folder) {
                    const std::wstring text = (tier == NameTier::Folder ? L"Content folder: " : L"Asset path: ") + path;
                    wcsncpy(tip->pszText, text.c_str(), static_cast<size_t>(tip->cchTextMax) - 1);
                    tip->pszText[tip->cchTextMax - 1] = L'\0';
                }
            }
        }
        return 0;
    }
    if (notify->code == NM_CUSTOMDRAW) {
        return on_custom_draw(*state, *reinterpret_cast<NMLVCUSTOMDRAW*>(notify));
    }

    if (notify->code == LVN_ITEMCHANGED) {
        // The selection following its entry to a new row (restore) opens nothing.
        if (state->anchoring) return 0;
        auto* change = reinterpret_cast<NMLISTVIEW*>(notify);
        bool became_selected = (change->uNewState & LVIS_SELECTED) && !(change->uOldState & LVIS_SELECTED);
        if (became_selected) {
            trace(listview, *state, "select");
            if (state->selecting) {
                fire_select_for_row(*state, change->iItem);
            } else {
                // Arrow keys, Page Up/Down, Home/End, type-ahead, or the press of a click
                // (whose NM_CLICK below opens it at once): wait for the selection to rest.
                // Setting the timer again restarts it.
                state->pending_row = change->iItem;
                SetTimer(listview, kSelectTimer, kSelectDelayMs, on_select_timer);
            }
        }
        return 0;
    }

    // A click (or double-click) on an *already selected* row produces no
    // LVN_ITEMCHANGED, so the view would otherwise never refresh to it. Handle
    // the mouse notifications too; on_entry_selected() drops the duplicate when
    // the same row's extraction is still in flight.
    if (notify->code == NM_CLICK || notify->code == NM_DBLCLK) {
        auto* activate = reinterpret_cast<NMITEMACTIVATE*>(notify);
        cancel_pending_select(listview, *state);
        fire_select_for_row(*state, activate->iItem);
        return 0;
    }

    if (notify->code == LVN_COLUMNCLICK) {
        auto* click = reinterpret_cast<NMLISTVIEW*>(notify);
        if (click->iSubItem == state->sort_column) {
            state->sort_ascending = !state->sort_ascending;
        } else {
            state->sort_column = click->iSubItem;
            state->sort_ascending = true;
        }
        // The rows are about to move: a row still waiting to open no longer does.
        cancel_pending_select(listview, *state);
        const Anchor anchor = capture(listview, *state);

        HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        apply_sort(*state);
        SetCursor(old_cursor);

        // The selected entry stays selected at its new row, and the view stays on it.
        restore(listview, *state, anchor);
        update_sort_arrow(listview, *state);
        InvalidateRect(listview, nullptr, FALSE);
        trace(listview, *state, "sort");
        return 0;
    }

    return 0;
}

} // namespace castlemist::mft
