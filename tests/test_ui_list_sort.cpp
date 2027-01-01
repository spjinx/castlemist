/// @file
/// @brief Tests for the main file list's sorting (castlemist/ui/mft_listview.h): each column's
///        key is worked out once per shown row, not in the comparator, and the order is the
///        one the per-comparison providers used to give.
///
/// The list is a real owner-data list view on a hidden window, over a synthetic Gw2Dat (no
/// file is read). The reference orders below are the comparators the list used before keys
/// were computed once per sort (UI2 audit F1), run by the same std::sort on the same rows:
/// std::sort is not stable, so "the same order" means the same comparisons, ties included.

#include "test_framework.h"

#include "castlemist/ui/mft_listview.h"

#include <commctrl.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace mft = castlemist::mft;

namespace {

HWND g_sort_list = nullptr;

LRESULT CALLBACK sort_parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY && g_sort_list != nullptr) {
        NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->hwndFrom == g_sort_list) return mft::handle_notify(g_sort_list, n);
    }
    return DefWindowProcW(h, m, w, l);
}

constexpr int kColSize = 4, kColUncompressed = 5, kColType = 7, kColContainer = 8, kColName = 9;

/// A list of @p n entries, base ids 1..n (base index i shows base id i + 1), on a hidden window.
struct SortList {
    Gw2Dat dat;
    HWND parent = nullptr;
    explicit SortList(uint32_t n) {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = sort_parent_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_mft_list_sort";
        RegisterClassW(&wc);   // fails harmlessly when already registered
        parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        if (parent == nullptr) SKIP_NO_DEVICE("no window");
        g_sort_list = mft::create(parent, wc.hInstance, 1);
        CHECK(g_sort_list != nullptr);
        dat.mft_data_list.resize(n);
        dat.mft_base_id_data_list.reserve(n);
        for (uint32_t b = 1; b <= n; ++b) {
            // Few distinct sizes, so the numeric sorts have long runs of ties.
            dat.mft_data_list.edit()[b - 1].size = (b * 2654435761u) % 97;
            dat.mft_base_id_data_list.push_back({{b + 1000}, b});
        }
        mft::set_selection_callback(g_sort_list, [](uint32_t) {});
        mft::set_source(g_sort_list, dat);
    }
    ~SortList() {
        if (parent) DestroyWindow(parent);
        g_sort_list = nullptr;
    }
    void click(int column) const {
        NMLISTVIEW c{};
        c.hdr.hwndFrom = g_sort_list;
        c.hdr.code = LVN_COLUMNCLICK;
        c.iSubItem = column;
        mft::handle_notify(g_sort_list, &c.hdr);
    }
    /// The base index shown at each row, read back through the Base ID cells.
    std::vector<size_t> order() const {
        const int rows = ListView_GetItemCount(g_sort_list);
        std::vector<size_t> out;
        out.reserve(static_cast<size_t>(rows));
        wchar_t text[32];
        for (int r = 0; r < rows; ++r) {
            NMLVDISPINFOW di{};
            di.hdr.hwndFrom = g_sort_list;
            di.hdr.code = LVN_GETDISPINFOW;
            di.item.mask = LVIF_TEXT;
            di.item.iItem = r;
            di.item.iSubItem = 1;
            di.item.pszText = text;
            di.item.cchTextMax = 32;
            text[0] = L'\0';
            mft::handle_notify(g_sort_list, &di.hdr);
            out.push_back(static_cast<size_t>(std::wcstoul(text, nullptr, 10)) - 1);
        }
        return out;
    }
};

/// Type/Container texts with case-only differences, an empty text, and rows the provider
/// does not know (every 11th), as an index can give.
const std::vector<std::wstring>& meta_texts() {
    static const std::vector<std::wstring> t = {L"MODL (Model)", L"modl (Model)", L"ATEX (Texture)", L"", L"strs",
                                                L"STRS",         L"ABNK (Bank)",  L"zzz",            L"Atex (Texture)"};
    return t;
}
bool meta_of(uint32_t base_id, std::wstring& type, std::wstring& container) {
    if (base_id % 11 == 0) return false;
    const auto& t = meta_texts();
    type = t[(base_id * 7u) % t.size()];
    container = t[(base_id * 13u + 5u) % t.size()];
    return true;
}

/// The Type/Container comparator as it was, asking the provider for both rows every time.
std::vector<size_t> reference_string_sort(const Gw2Dat& dat, std::vector<size_t> order, int column, bool ascending) {
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        std::wstring ta, ca, tb, cb;
        bool ha = meta_of(dat.mft_base_id_data_list[a].base_id, ta, ca);
        bool hb = meta_of(dat.mft_base_id_data_list[b].base_id, tb, cb);
        const std::wstring& va = (column == kColType) ? ta : ca;
        const std::wstring& vb = (column == kColType) ? tb : cb;
        if (!ha || !hb) return hb && !ha ? false : (ha && !hb);
        int c = _wcsicmp(va.c_str(), vb.c_str());
        return ascending ? (c < 0) : (c > 0);
    });
    return order;
}

std::vector<size_t> natural(size_t n) {
    std::vector<size_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = i;
    return v;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

CM_TEST(mft_list_sort, type_and_container_keep_the_string_comparator_order) {
    constexpr uint32_t kRows = 5000;
    SortList list(kRows);
    size_t calls = 0;
    mft::set_metadata_provider(g_sort_list, [&](uint32_t b, std::wstring& t, std::wstring& c) {
        ++calls;
        return meta_of(b, t, c);
    });
    for (int column : {kColType, kColContainer}) {
        // Each sort starts from the rows as the last one left them.
        const std::vector<size_t> before = list.order();
        calls = 0;
        list.click(column);   // ascending
        CHECK(calls <= kRows);
        CHECK(list.order() == reference_string_sort(list.dat, before, column, true));
        const std::vector<size_t> ascending = list.order();
        calls = 0;
        list.click(column);   // descending, from the ascending order
        CHECK(calls <= kRows);
        CHECK(list.order() == reference_string_sort(list.dat, ascending, column, false));
    }
    // A filter sorts again, over its own rows in the order the filter gave them.
    std::vector<uint32_t> ids;
    for (int b = static_cast<int>(kRows); b >= 1; b -= 3) ids.push_back(static_cast<uint32_t>(b));
    std::vector<size_t> filtered;
    for (uint32_t b : ids) filtered.push_back(b - 1);
    calls = 0;
    mft::set_filter(g_sort_list, ids);   // still sorted by Container, descending
    CHECK(calls <= ids.size());
    CHECK(list.order() == reference_string_sort(list.dat, filtered, kColContainer, false));
}

CM_TEST(mft_list_sort, numeric_columns_keep_their_order_and_ask_once_per_row) {
    constexpr uint32_t kRows = 4000;
    SortList list(kRows);
    std::vector<uint64_t> usize(kRows + 1);
    for (uint32_t b = 1; b <= kRows; ++b) usize[b] = (b % 5 == 0) ? 0 : (b * 40503u) % 61;   // 0 = unknown
    size_t calls = 0;
    mft::set_size_provider(g_sort_list, [&](uint32_t b, uint64_t& u) {
        ++calls;
        if (b >= usize.size() || usize[b] == 0) return false;
        u = usize[b];
        return true;
    });
    auto key = [&](size_t i, int column) -> uint64_t {
        const MftData& m = list.dat.mft_data_list[i];   // base id i + 1 -> MFT row i
        if (column == kColSize) return m.size;
        return usize[i + 1] ? usize[i + 1] : m.uncompressed_size;
    };
    for (int column : {kColSize, kColUncompressed}) {
        std::vector<size_t> before = list.order();
        calls = 0;
        list.click(column);
        CHECK(calls <= kRows);
        std::sort(before.begin(), before.end(), [&](size_t a, size_t b) { return key(a, column) < key(b, column); });
        CHECK(list.order() == before);
        before = list.order();
        list.click(column);
        std::sort(before.begin(), before.end(), [&](size_t a, size_t b) { return key(a, column) > key(b, column); });
        CHECK(list.order() == before);
    }
}

CM_TEST(mft_list_sort, name_sort_asks_only_the_rows_shown) {
    constexpr uint32_t kRows = 3000;
    SortList list(kRows);
    size_t calls = 0;
    mft::set_name_provider(g_sort_list, [&](const std::vector<uint32_t>& ids, bool, std::wstring& text) {
        ++calls;
        const uint32_t b = ids.front() - 1000;
        if (b % 4 != 0) return false;
        text = (b % 8 == 0) ? L"Alpha " : L"beta ";
        text += std::to_wstring(b % 50);
        return true;
    });
    std::vector<uint32_t> ids;
    for (uint32_t b = 1; b <= kRows; b += 10) ids.push_back(b);
    mft::set_filter(g_sort_list, ids);
    calls = 0;
    list.click(kColName);
    CHECK(calls == ids.size());   // not kRows: hidden rows are not named
    // Named rows first, A-Z, ties and blanks in archive order.
    const std::vector<size_t> got = list.order();
    CHECK(got.size() == ids.size());
    auto name = [](size_t i) -> std::wstring {
        const uint32_t b = static_cast<uint32_t>(i) + 1;
        if (b % 4 != 0) return {};
        return ((b % 8 == 0) ? L"Alpha " : L"beta ") + std::to_wstring(b % 50);
    };
    std::vector<size_t> want;
    for (uint32_t b : ids) want.push_back(b - 1);
    std::stable_sort(want.begin(), want.end(), [&](size_t a, size_t b) {
        const std::wstring na = name(a), nb = name(b);
        if (na.empty() != nb.empty()) return nb.empty();
        if (na.empty()) return false;
        return _wcsicmp(na.c_str(), nb.c_str()) < 0;
    });
    CHECK(got == want);
}

/// The whole retail archive's row count (823,655 in the UI2 audit). Before keys were worked
/// out once per sort, a Type sort here made about 30 million provider calls and took 4.6-6.8 s
/// in a RelWithDebInfo build; a filter change while sorted by Type sorted again (2.3 s for
/// 275k rows). The bound is loose enough for a Debug build on a busy machine; the call counts
/// are exact.
CM_TEST(mft_list_sort, retail_size_type_sort_is_one_provider_call_per_row) {
    constexpr uint32_t kRows = 823655;
    SortList list(kRows);
    static const std::vector<std::wstring> types = {
        L"ATEX (Texture)", L"ATTX", L"ATEC", L"ATEP", L"ATEU", L"ATET", L"DDS",  L"MODL (Model)",
        L"ABNK (Bank)",    L"ASND", L"PF5",  L"strs", L"eula", L"cntc", L"mapc", L"AMAT (Material)",
        L"anic",           L"cmpc", L"emoc", L"hvkC", L"txtm", L"prlt", L"CINP", L"bink",
        L"mp3",            L"ogg",  L"ARMF", L"cdhc", L"locl", L"AFNT", L"ABIX", L"PNG"};
    size_t calls = 0;
    mft::set_metadata_provider(g_sort_list, [&](uint32_t b, std::wstring& type, std::wstring& cont) {
        ++calls;
        type = types[(b * 40503u) % types.size()];
        cont = types[(b * 2246822519u) % types.size()];
        return true;
    });
    auto t0 = std::chrono::steady_clock::now();
    list.click(kColType);
    const double type_ms = ms_since(t0);
    CHECK(calls == kRows);
    calls = 0;
    t0 = std::chrono::steady_clock::now();
    list.click(kColContainer);
    const double container_ms = ms_since(t0);
    CHECK(calls == kRows);
    std::vector<uint32_t> some;
    for (uint32_t b = 1; b <= kRows; b += 3) some.push_back(b);
    calls = 0;
    t0 = std::chrono::steady_clock::now();
    mft::set_filter(g_sort_list, some);   // sorted by Container: sorts again
    const double filter_ms = ms_since(t0);
    CHECK(calls == some.size());
    std::printf("  [sort] %u rows: Type %.0f ms, Container %.0f ms; set_filter(%zu) sorted %.0f ms\n", kRows, type_ms,
                container_ms, some.size(), filter_ms);
    CHECK(type_ms < 4000.0);
    CHECK(container_ms < 4000.0);
    CHECK(filter_ms < 3000.0);
    // Sorted: the Container texts never go down, case ignored.
    const std::vector<size_t> got = list.order();
    for (size_t k = 1; k < got.size(); k += 97) {
        const std::wstring& a = types[((got[k - 1] + 1) * 2246822519u) % types.size()];
        const std::wstring& b = types[((got[k] + 1) * 2246822519u) % types.size()];
        CHECK(_wcsicmp(a.c_str(), b.c_str()) <= 0);
    }
}
