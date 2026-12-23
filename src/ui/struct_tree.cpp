#include "castlemist/ui/struct_tree.h"

#include <commctrl.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <unordered_map>

namespace castlemist::structtree {

namespace {

// Field/type names are ArenaNet identifiers (always ASCII), but a leaf's
// decoded valueString can be an embedded filename or cstring pulled straight
// out of the file's own text -- i.e. arbitrary UTF-8. A naive char->wchar_t
// widen mangles anything outside ASCII, so go through MultiByteToWideChar
// like the rest of the codebase (see core::bytes_to_wide) instead of the
// begin()/end() widen trick.
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (need <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), need);
    return w;
}

} // namespace

// Every node label is built the same way, so both the recursive inserter and
// any future "jump to node" search can share it:
//   name : typeName  = value                  (leaf)
//   name : typeName  [n children]              (group/struct/array)
// Offset/size are appended in a trailing "@0xOFFSET (SIZE bytes)" so a glance
// at a row tells you exactly where in the buffer it lives -- the same
// information the hex viewer's left column gives you, just organized by
// struct instead of by row.
std::wstring row_label(const ParsedNode& node) {
    wchar_t buf[512];
    std::wstring name = utf8_to_wide(node.name);
    std::wstring type = utf8_to_wide(node.typeName);

    if (node.isLeaf() && !node.valueString.empty()) {
        std::wstring value = utf8_to_wide(node.valueString);
        // Long decoded strings (e.g. embedded filenames) still need to stay
        // readable in a tree row; clip rather than let the control clip mid-word.
        if (value.size() > 180) {
            value.resize(180);
            value += L"...";
        }
        swprintf(buf, 512, L"%ls : %ls = %ls  @0x%zX (%zu bytes)", name.c_str(), type.c_str(), value.c_str(),
                 node.offset, node.size);
    } else {
        swprintf(buf, 512, L"%ls : %ls  [%zu]  @0x%zX (%zu bytes)", name.c_str(), type.c_str(), node.childCount(),
                 node.offset, node.size);
    }
    return buf;
}

std::vector<LevelRow> level_rows(ParsedFile* file, ParsedNode& node, size_t from) {
    // Only the rows that are shown are read: the rest stay unbuilt.
    const size_t to = from + kRowsPerStep;
    if (file != nullptr) file->expand(node, to);
    const size_t all = node.childCount();
    const size_t end = std::min({all, node.children.size(), to});
    std::vector<LevelRow> rows;
    if (from >= end) return rows;
    rows.reserve(end - from + 1);
    for (size_t i = from; i < end; ++i) {
        ParsedNode* child = node.children[i].get();
        if (child == nullptr) continue;
        rows.push_back({row_label(*child), child, !child->isLeaf()});
    }
    if (all > to) {
        const size_t left = all - to;
        wchar_t buf[96];
        swprintf(buf, 96, L"Show %zu more (%zu left)", std::min(left, kRowsPerStep), left);
        rows.push_back({buf, nullptr, false});
    }
    return rows;
}

namespace {

// Recursion is bounded by BinaryParser's own depth guard (200) on the data
// side; the tree build no longer recurses at all (see insert_one_level), but
// the depth cap is kept as a guard against pathologically deep templates
// producing an unusable "expand forever" chain.
constexpr int kMaxInsertDepth = 64;

// lParam of every real item is a ParsedNode* into the file in s_files[hwnd]
// below -- valid for as long as that file is kept alive, which
// set_tree/clear/set_message take care of. A message row carries 0, and a
// "Show 1,000 more" row the number of children shown above it, marked with the
// low bit (a ParsedNode* never has it).
constexpr LPARAM more_param(size_t shown) { return static_cast<LPARAM>(shown << 1 | 1); }
constexpr bool is_more(LPARAM p) { return (p & 1) != 0; }

LPARAM param_of(HWND tree, HTREEITEM item) {
    TVITEMW tvi{};
    tvi.mask = TVIF_PARAM;
    tvi.hItem = item;
    return item != nullptr && TreeView_GetItem(tree, &tvi) ? tvi.lParam : 0;
}

ParsedNode* node_of(HWND tree, HTREEITEM item) {
    const LPARAM p = param_of(tree, item);
    return is_more(p) ? nullptr : reinterpret_cast<ParsedNode*>(p);
}

// One parsed tree can be selected, browsed a while, then replaced by the next
// selection. Children are only materialized as the user expands nodes, so
// the ParsedNode tree itself has to outlive that browsing -- keep the root
// file alive here, keyed by control HWND (there is exactly one struct
// tree control in the app, but keying by HWND costs nothing and avoids a
// global singleton assumption leaking into this file). The file also reads a
// node's children the first time the node is opened (ParsedFile::expand).
std::unordered_map<HWND, std::shared_ptr<ParsedFile>> s_files;

ParsedFile* file_of(HWND tree) {
    auto it = s_files.find(tree);
    return it != s_files.end() ? it->second.get() : nullptr;
}

// Inserts one step of `node`'s direct children under `parent`, from number
// `from` on and after the row `after`, each carrying a ParsedNode* lParam.
// Nothing below them is read: a child with children of its own only gets the
// expand glyph (cChildren) -- one level of real work per expand, however big
// the subtree below it is. Returns the first row inserted.
HTREEITEM insert_one_level(HWND tree, HTREEITEM parent, ParsedNode& node, int depth, size_t from = 0,
                           HTREEITEM after = TVI_FIRST) {
    if (depth > kMaxInsertDepth) {
        TVINSERTSTRUCTW is{};
        is.hParent = parent;
        is.hInsertAfter = TVI_LAST;
        is.item.mask = TVIF_TEXT;
        is.item.pszText = const_cast<wchar_t*>(L"(max tree depth reached)");
        return TreeView_InsertItem(tree, &is);
    }

    // Inserted after the row before it, not with TVI_LAST, which has the control
    // look for the last sibling every time.
    HTREEITEM first = nullptr;
    for (const LevelRow& row : level_rows(file_of(tree), node, from)) {
        TVINSERTSTRUCTW is{};
        is.hParent = parent;
        is.hInsertAfter = after;
        is.item.pszText = const_cast<wchar_t*>(row.label.c_str());
        if (row.node == nullptr) {  // the "Show 1,000 more" line
            is.item.mask = TVIF_TEXT | TVIF_PARAM;
            is.item.lParam = more_param(from + kRowsPerStep);
            TreeView_InsertItem(tree, &is);
            break;
        }
        is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
        // Stash the node itself (not just the offset) so expand_node() can
        // read it back later, and a future "sync with hex view" click
        // handler has the full node -- offset, size, decoded value -- to
        // work from without re-walking the tree.
        is.item.lParam = reinterpret_cast<LPARAM>(row.node);
        // Tell the control up front whether to draw an expand glyph, so a
        // leaf never shows a [+] it can't back up (TreeView_InsertItem alone
        // infers this from actual children, and this node has none yet).
        is.item.cChildren = row.has_children ? 1 : 0;
        after = TreeView_InsertItem(tree, &is);
        if (first == nullptr) first = after;
    }
    return first;
}

// Fills `item` with the first step of its node's children. No-op if the item isn't
// a real node, or has already been filled (re-collapsing and re-expanding a node
// should not redo the work or duplicate items).
void expand_node(HWND tree, HTREEITEM item) {
    ParsedNode* node = node_of(tree, item);
    if (node == nullptr || node->isLeaf() || TreeView_GetChild(tree, item) != nullptr) return;
    SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
    // Depth passed as 0 here: kMaxInsertDepth now bounds how many *expand*
    // actions deep a user can drill (each expand costs one level), not a
    // single recursive walk, so this is a generous ceiling in practice.
    insert_one_level(tree, item, *node, 0);
    SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree, nullptr, TRUE);
}

// Replaces a "Show 1,000 more" row with the next step of its parent's children.
// Returns the first of them; null when `item` is not such a row.
HTREEITEM show_more(HWND tree, HTREEITEM item) {
    const LPARAM p = param_of(tree, item);
    if (!is_more(p)) return nullptr;
    const HTREEITEM parent = TreeView_GetParent(tree, item);
    const HTREEITEM last = TreeView_GetPrevSibling(tree, item);
    ParsedNode* node = node_of(tree, parent);
    if (node == nullptr || last == nullptr) return nullptr;
    SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
    const HTREEITEM first = insert_one_level(tree, parent, *node, 0, static_cast<size_t>(p) >> 1, last);
    if (first != nullptr) TreeView_SelectItem(tree, first);
    TreeView_DeleteItem(tree, item);
    SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree, nullptr, TRUE);
    return first;
}

// The "Show 1,000 more" row takes a click, Enter or Space. The * key, which opens
// everything below the selected row, does nothing: on a large file it would never end.
LRESULT CALLBACK tree_proc(HWND tree, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        TVHITTESTINFO hit{};
        hit.pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        if (TreeView_HitTest(tree, &hit) != nullptr && (hit.flags & TVHT_ONITEM) != 0 && is_more(param_of(tree, hit.hItem))) {
            SetFocus(tree);
            show_more(tree, hit.hItem);
            return 0;
        }
        break;
    }
    case WM_KEYDOWN:
        if (wp == VK_MULTIPLY) return 0;
        if ((wp == VK_RETURN || wp == VK_SPACE) && show_more(tree, TreeView_GetSelection(tree)) != nullptr) return 0;
        break;
    case WM_CHAR:
        if (wp == L'*' || wp == L'\r' || wp == L' ') return 0;   // nothing to search for, and no beep
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(tree, tree_proc, id);
        s_files.erase(tree);
        break;
    default: break;
    }
    return DefSubclassProc(tree, msg, wp, lp);
}

} // namespace

void register_class(HINSTANCE) {
    // SysTreeView32 is a stock common control (loaded via InitCommonControlsEx
    // elsewhere at startup); nothing to register here.
}

HWND create(HWND parent, HINSTANCE instance, int control_id, int x, int y, int width, int height) {
    HWND hwnd = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASLINES | TVS_HASBUTTONS |
                                     TVS_LINESATROOT | TVS_SHOWSELALWAYS,
                                 x, y, width, height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(control_id)),
                                 instance, nullptr);
    if (hwnd != nullptr) {
        static HFONT tree_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                              FIXED_PITCH | FF_MODERN, L"Consolas");
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(tree_font), TRUE);
        SetWindowSubclass(hwnd, tree_proc, 1, 0);
    }
    return hwnd;
}

void set_tree(HWND hwnd, const std::shared_ptr<ParsedFile>& file) {
    if (hwnd == nullptr) {
        return;
    }
    SendMessageW(hwnd, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(hwnd);

    // Keep the new file alive for as long as the tree is showing it -- every
    // lParam the control holds after this point points into it.
    s_files[hwnd] = file;
    const ParsedNodePtr root = file ? file->root() : nullptr;

    if (root != nullptr) {
        std::wstring label = row_label(*root);
        TVINSERTSTRUCTW is{};
        is.hParent = TVI_ROOT;
        is.hInsertAfter = TVI_LAST;
        is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
        is.item.pszText = const_cast<wchar_t*>(label.c_str());
        is.item.lParam = reinterpret_cast<LPARAM>(root.get());
        is.item.cChildren = root->isLeaf() ? 0 : 1;
        HTREEITEM top = TreeView_InsertItem(hwnd, &is);

        // Only the root's immediate children (the "categories" -- PF header,
        // BIDX chunk, language slots, etc) are materialized up front, so opening
        // a huge entry (tens of thousands of leaves several levels down)
        // costs one cheap level of TreeView_InsertItem calls, not a full
        // recursive walk -- the rest is filled in on demand as the user
        // actually expands a category (see handle_notify/expand_node).
        if (!root->isLeaf()) {
            insert_one_level(hwnd, top, *root, 0);
        }
        TreeView_Expand(hwnd, top, TVE_EXPAND);
        // Categories themselves start collapsed: the user picks which one to
        // drill into instead of every language slot / chunk / array paying
        // to populate (and render) at once. This is the behavior change from
        // before -- previously every immediate child was force-expanded here
        // too, which is exactly what walked tens of thousands of fileId
        // leaves per language slot on a single selection and froze the UI.
    }

    SendMessageW(hwnd, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hwnd, nullptr, TRUE);
}

LRESULT handle_notify(HWND hwnd, NMHDR* header) {
    if (header == nullptr || header->code != TVN_ITEMEXPANDING) {
        return 0;
    }
    auto* nm = reinterpret_cast<NMTREEVIEWW*>(header);
    if (nm->action == TVE_EXPAND) {
        expand_node(hwnd, nm->itemNew.hItem);
    }
    return 0; // allow the expand/collapse to proceed
}

void set_message(HWND hwnd, const std::wstring& message) {
    if (hwnd == nullptr) {
        return;
    }
    TreeView_DeleteAllItems(hwnd);
    s_files[hwnd] = nullptr;
    TVINSERTSTRUCTW is{};
    is.hParent = TVI_ROOT;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT;
    is.item.pszText = const_cast<wchar_t*>(message.c_str());
    TreeView_InsertItem(hwnd, &is);
}

void clear(HWND hwnd) {
    if (hwnd == nullptr) {
        return;
    }
    TreeView_DeleteAllItems(hwnd);
    s_files[hwnd] = nullptr;
}

bool select_chunk_by_offset(HWND hwnd, size_t chunk_offset) {
    if (hwnd == nullptr) {
        return false;
    }
    auto it = s_files.find(hwnd);
    if (it == s_files.end() || !it->second) {
        return false;
    }

    // The tree's single top-level TVI_ROOT item is the PackFile root node
    // itself (see set_tree); the chunk/header entries we're matching against
    // are its real, already-materialized children (inserted eagerly by
    // set_tree's insert_one_level call), so a plain sibling walk finds them
    // without needing to expand anything first.
    HTREEITEM top = TreeView_GetRoot(hwnd);
    if (top == nullptr) {
        return false;
    }

    HTREEITEM item = TreeView_GetChild(hwnd, top);
    while (item != nullptr) {
        if (is_more(param_of(hwnd, item))) {  // a file with more chunks than one step
            item = show_more(hwnd, item);
            continue;
        }
        const ParsedNode* node = node_of(hwnd, item);
        if (node != nullptr && node->offset == chunk_offset) {
            // Materialize this node's own children (if any) the same way
            // a manual expand-click would, so landing on a chunk from the
            // combo shows its fields immediately instead of a bare row.
            expand_node(hwnd, item);
            TreeView_Expand(hwnd, item, TVE_EXPAND);
            TreeView_SelectItem(hwnd, item);
            TreeView_EnsureVisible(hwnd, item);
            SetFocus(hwnd);
            return true;
        }
        item = TreeView_GetNextSibling(hwnd, item);
    }
    return false;
}

} // namespace castlemist::structtree
