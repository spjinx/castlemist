#include "castlemist/ui/mft_listview.h"

#include "castlemist/ui/theme.h"

#include "detail/asset_age_view.h"

#include <algorithm>
#include <commctrl.h>
#include <cwchar>
#include <string>
#include <unordered_map>

namespace castlemist::mft {

namespace {

constexpr int kColumnCount = 12;
constexpr int kColEra = 10;        // release era estimate (AgeProvider)
constexpr int kColFirstSeen = 11;  // first observed revision (AgeProvider)

struct MftListState {
    Gw2Dat* data_gw2 = nullptr;
    std::unordered_map<uint32_t, size_t> base_id_to_index;
    std::vector<size_t> display_order; // indices into mft_base_id_data_list, in the order shown
    int sort_column = -1;              // -1 == natural (archive) order
    bool sort_ascending = true;
    SelectionCallback on_select;
    MetadataProvider meta_provider;    // Type/Container columns (from an index DB)
    SizeProvider size_provider;        // real Uncompressed size (from an index DB)
    NameProvider name_provider;        // in-game names (content map + GW2 API)
    AssetPathProvider asset_path_provider;  // developer paths from the collision manifest
    GuessProvider guess_provider;      // guessed names, for rows with no in-game name
    GuessShownPeek guess_shown;        // custom draw: does the row's Name cell show a guess
    AgeProvider age_provider;          // Era / First seen columns (immutable AssetAges)
    COLORREF item_text = CLR_DEFAULT;  // the row's own text colour, restored after a guess cell
    bool item_plain = false;           // the row is selected or hot: no grey on it
};

MftListState* get_state(HWND listview) {
    return reinterpret_cast<MftListState*>(GetWindowLongPtrW(listview, GWLP_USERDATA));
}

size_t row_count(const MftListState& state) { return state.display_order.size(); }

size_t row_to_base_index(const MftListState& state, int row) {
    return state.display_order[static_cast<size_t>(row)];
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
void apply_string_sort(MftListState& state, int column, bool ascending) {
    std::sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        const MftBaseIdData& ea = state.data_gw2->mft_base_id_data_list[a];
        const MftBaseIdData& eb = state.data_gw2->mft_base_id_data_list[b];
        std::wstring ta, ca, tb, cb;
        bool ha = state.meta_provider(ea.base_id, ta, ca);
        bool hb = state.meta_provider(eb.base_id, tb, cb);
        const std::wstring& va = (column == 7) ? ta : ca;
        const std::wstring& vb = (column == 7) ? tb : cb;
        if (!ha || !hb) return hb && !ha ? false : (ha && !hb);
        int c = _wcsicmp(va.c_str(), vb.c_str());
        return ascending ? (c < 0) : (c > 0);
    });
}

enum class NameTier : uint8_t { Api, AssetPath, Guess, Blank };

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

// `full_path`, when given, receives the asset path an AssetPath name was taken from:
// the one pointer the provider returned, checked, so a caller never asks again.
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
    if (!api) text.clear();
    return NameTier::Blank;
}

// Name (9): each row's name worked out once, then sorted by tier (API name,
// asset path, guess, blank), then A-Z or Z-A within each tier. Blanks retain
// archive order in either direction. Only what is already known
// counts: nothing is fetched or guessed for the sort. The order is a snapshot: a
// name or guess that arrives later is drawn where its row already is, and the rows
// move only when the sort is applied again (mft_listview.h, GuessProvider).
void apply_name_sort(MftListState& state, bool ascending) {
    const auto& list = state.data_gw2->mft_base_id_data_list;
    std::vector<std::wstring> names(list.size());
    std::vector<NameTier> rank(list.size());
    for (size_t i = 0; i < list.size(); ++i)
        rank[i] = row_name(state, list[i], false, names[i]);
    std::stable_sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        if (rank[a] != rank[b]) return rank[a] < rank[b];
        if (rank[a] == NameTier::Blank) return false;
        int c = _wcsicmp(names[a].c_str(), names[b].c_str());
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
        if (state.name_provider || state.asset_path_provider || state.guess_provider) apply_name_sort(state, ascending);
        return;
    }
    if ((column == 7 || column == 8) && state.meta_provider) {
        apply_string_sort(state, column, ascending);
        return;
    }
    std::sort(state.display_order.begin(), state.display_order.end(), [&](size_t a, size_t b) {
        uint64_t ka = sort_key(state, a, column);
        uint64_t kb = sort_key(state, b, column);
        return ascending ? (ka < kb) : (ka > kb);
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
        else if (tier == NameTier::AssetPath) name = kAssetNameMarker + name;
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

    ListView_SetExtendedListViewStyle(listview, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_INFOTIP);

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

void set_source(HWND listview, Gw2Dat& data_gw2) {
    MftListState* state = get_state(listview);
    if (state == nullptr) {
        return;
    }

    state->data_gw2 = &data_gw2;
    state->sort_column = -1;
    state->sort_ascending = true;

    state->base_id_to_index.clear();
    state->base_id_to_index.reserve(data_gw2.mft_base_id_data_list.size());
    state->display_order.resize(data_gw2.mft_base_id_data_list.size());
    for (size_t i = 0; i < data_gw2.mft_base_id_data_list.size(); i++) {
        state->base_id_to_index[data_gw2.mft_base_id_data_list[i].base_id] = i;
        state->display_order[i] = i;
    }

    update_sort_arrow(listview, *state);
    ListView_SetItemCountEx(listview, static_cast<int>(data_gw2.mft_base_id_data_list.size()), LVSICF_NOSCROLL);
    select_row(listview, 0);
}

// Select (and focus) one row, replacing whatever was selected. Setting LVIS_SELECTED
// raises LVN_ITEMCHANGED, which is what drives the preview -- so this both moves the
// blue bar and loads the entry, keeping the two in step.
void select_row(HWND listview, int row) {
    if (listview == nullptr || row < 0 || row >= ListView_GetItemCount(listview)) {
        return;
    }
    ListView_SetItemState(listview, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(listview, row, FALSE);
}

int display_row_of(const std::vector<size_t>& display_order, size_t base_index) {
    const auto it = std::find(display_order.begin(), display_order.end(), base_index);
    return it == display_order.end() ? -1 : static_cast<int>(it - display_order.begin());
}

bool select_base_id(HWND listview, uint32_t base_id) {
    MftListState* state = get_state(listview);
    if (state == nullptr || state->data_gw2 == nullptr) return false;
    const auto it = state->base_id_to_index.find(base_id);
    if (it == state->base_id_to_index.end()) return false;
    const int row = display_row_of(state->display_order, it->second);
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

    if (base_ids.empty()) {
        state->display_order.resize(state->data_gw2->mft_base_id_data_list.size());
        for (size_t i = 0; i < state->display_order.size(); i++) {
            state->display_order[i] = i;
        }
    } else {
        state->display_order.clear();
        state->display_order.reserve(base_ids.size());
        for (uint32_t id : base_ids) {
            auto it = state->base_id_to_index.find(id);
            if (it != state->base_id_to_index.end()) {
                state->display_order.push_back(it->second);
            }
        }
    }

    apply_sort(*state);
    ListView_SetItemCountEx(listview, static_cast<int>(row_count(*state)), LVSICF_NOSCROLL);
    InvalidateRect(listview, nullptr, TRUE);
    // The rows underneath just changed, so whatever was selected now points at a
    // different entry (or at nothing, when the filter shrank the list): clear it. A search
    // never opens an entry by itself (owner's call: only a click loads one), so no row is
    // selected for it; a deselection opens nothing. navigate_to_file_id selects its own row.
    ListView_SetItemState(listview, -1, 0, LVIS_SELECTED);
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
        InvalidateRect(listview, nullptr, TRUE);
    }
}

void set_name_provider(HWND listview, NameProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->name_provider = std::move(provider);
        InvalidateRect(listview, nullptr, TRUE);
    }
}

void set_asset_path_provider(HWND listview, AssetPathProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->asset_path_provider = std::move(provider);
        InvalidateRect(listview, nullptr, TRUE);
    }
}

void set_guess_provider(HWND listview, GuessProvider provider, GuessShownPeek shown) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->guess_provider = std::move(provider);
        state->guess_shown = std::move(shown);
        InvalidateRect(listview, nullptr, TRUE);
    }
}

void set_age_provider(HWND listview, AgeProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->age_provider = std::move(provider);
        InvalidateRect(listview, nullptr, TRUE);
    }
}

void set_size_provider(HWND listview, SizeProvider provider) {
    MftListState* state = get_state(listview);
    if (state != nullptr) {
        state->size_provider = std::move(provider);
        InvalidateRect(listview, nullptr, TRUE);
    }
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
        // A row named by its asset path: the full path, which the cell shortens to its leaf.
        auto* tip = reinterpret_cast<NMLVGETINFOTIPW*>(notify);
        if (tip->pszText && tip->cchTextMax > 0 && state->asset_path_provider && tip->iItem >= 0 &&
            static_cast<size_t>(tip->iItem) < row_count(*state)) {
            const size_t base_index = row_to_base_index(*state, tip->iItem);
            if (base_index < state->data_gw2->mft_base_id_data_list.size()) {
                const MftBaseIdData& e = state->data_gw2->mft_base_id_data_list[base_index];
                std::wstring name, path;
                if (row_name(*state, e, false, name, &path) == NameTier::AssetPath) {
                    const std::wstring text = L"Asset path: " + path;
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
        auto* change = reinterpret_cast<NMLISTVIEW*>(notify);
        bool became_selected = (change->uNewState & LVIS_SELECTED) && !(change->uOldState & LVIS_SELECTED);
        if (became_selected) {
            fire_select_for_row(*state, change->iItem);
        }
        return 0;
    }

    // A click (or double-click) on an *already selected* row produces no
    // LVN_ITEMCHANGED, so the view would otherwise never refresh to it. Handle
    // the mouse notifications too; on_entry_selected() drops the duplicate when
    // the same row's extraction is still in flight.
    if (notify->code == NM_CLICK || notify->code == NM_DBLCLK) {
        auto* activate = reinterpret_cast<NMITEMACTIVATE*>(notify);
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

        HCURSOR old_cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        apply_sort(*state);
        SetCursor(old_cursor);

        update_sort_arrow(listview, *state);
        InvalidateRect(listview, nullptr, TRUE);
        return 0;
    }

    return 0;
}

} // namespace castlemist::mft
