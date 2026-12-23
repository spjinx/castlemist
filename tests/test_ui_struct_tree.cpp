/// @file
/// @brief The Structure tab without game data: its background reader
///        (detail/struct_reader.h) and the rows the tree shows (castlemist/ui/struct_tree.h).
///
/// The tab used to read the whole entry on the UI thread. Now a worker opens it and the
/// tree reads a node's children when the node is opened. Checked here: a read that was
/// replaced is not shown, nothing waits for a read when the reader goes away, a damaged
/// file gives a message or a tree and never a crash, and the rows are the ones the full
/// read gives.

#include "test_framework.h"

#include "castlemist/ui/struct_tree.h"
#include "detail/struct_reader.h"

#include <commctrl.h>
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace st = castlemist::structtree;
using castlemist::ui::StructRead;
using castlemist::ui::StructReader;
using nlohmann::json;

namespace {

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

/// One DATA chunk: a count of bytes, a number, and three pairs.
std::shared_ptr<const json> blob_template() {
    return std::make_shared<const json>(json::parse(R"({ "format": "gw2packfile",
        "chunks": { "DATA": { "1": "Blob" } },
        "types": { "Pair": { "fields": [ { "name": "x", "kind": "dword" }, { "name": "y", "kind": "word" } ] },
                   "Blob": { "fields": [ { "name": "bytes", "kind": "array_ptr", "element": "byte" },
                                         { "name": "after", "kind": "dword" },
                                         { "name": "pairs", "kind": "array", "count": 3, "element": { "struct": "Pair" } },
                                         { "name": "name", "kind": "char_ptr" } ] } } })"));
}

Bytes blob_file(uint32_t count) {
    std::vector<uint8_t> f = {'P', 'F', 1, 0, 0, 0, 12, 0, 'd', 'a', 't', 'a',
                              'D', 'A', 'T', 'A', 0, 0, 0, 0, 1, 0, 16, 0, 0, 0, 0, 0};
    const size_t root = f.size();
    const uint32_t fixed = 4 + 4 + 4 + 18 + 4;
    f.resize(root + fixed + 6 + count);
    auto put = [&](size_t at, uint32_t v) { std::memcpy(f.data() + at, &v, 4); };
    put(root, count);
    put(root + 4, fixed + 6 - 4);   // -> the bytes, after the text
    put(root + 8, 99);
    for (uint32_t i = 0; i < 3; ++i) put(root + 12 + 6 * i, 10 + i);
    put(root + 30, 4);              // -> "hello" right after the struct
    std::memcpy(f.data() + root + fixed, "hello", 6);
    for (uint32_t i = 0; i < count; ++i) f[root + fixed + 6 + i] = static_cast<uint8_t>(i);
    const uint32_t chunk_size = static_cast<uint32_t>(f.size() - 12 - 8);
    put(16, chunk_size);
    return std::make_shared<const std::vector<uint8_t>>(std::move(f));
}

/// What a reader delivered, and a gate its template source waits at.
struct Inbox {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::unique_ptr<StructRead>> reads;
    bool open = true;      // the template source returns at once
    int waiting = 0;       // template sources stopped at the gate
    std::shared_ptr<const json> tpl = blob_template();

    void hold() {
        std::lock_guard<std::mutex> lock(m);
        open = false;
    }
    void release() {
        std::lock_guard<std::mutex> lock(m);
        open = true;
        cv.notify_all();
    }
    bool wait_waiting(int n) {
        std::unique_lock<std::mutex> lock(m);
        return cv.wait_for(lock, std::chrono::seconds(20), [&] { return waiting >= n; });
    }
    bool wait_reads(size_t n) {
        std::unique_lock<std::mutex> lock(m);
        return cv.wait_for(lock, std::chrono::seconds(20), [&] { return reads.size() >= n; });
    }
    size_t count() {
        std::lock_guard<std::mutex> lock(m);
        return reads.size();
    }
};

std::unique_ptr<StructReader> make_reader(const std::shared_ptr<Inbox>& inbox) {
    return std::make_unique<StructReader>(
        [inbox](std::unique_ptr<StructRead> read) {
            std::lock_guard<std::mutex> lock(inbox->m);
            inbox->reads.push_back(std::move(read));
            inbox->cv.notify_all();
        },
        [inbox]() {
            std::unique_lock<std::mutex> lock(inbox->m);
            ++inbox->waiting;
            inbox->cv.notify_all();
            inbox->cv.wait(lock, [&] { return inbox->open; });
            return inbox->tpl;
        });
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

HWND g_tree = nullptr;

LRESULT CALLBACK tree_parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY && g_tree != nullptr) {
        NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->hwndFrom == g_tree) return st::handle_notify(g_tree, n);
    }
    return DefWindowProcW(h, m, w, l);
}

std::wstring item_text(HWND tree, HTREEITEM item) {
    wchar_t buf[600] = {};
    TVITEMW tvi{};
    tvi.mask = TVIF_TEXT;
    tvi.hItem = item;
    tvi.pszText = buf;
    tvi.cchTextMax = 600;
    TreeView_GetItem(tree, &tvi);
    return buf;
}

std::vector<HTREEITEM> children_of(HWND tree, HTREEITEM item) {
    std::vector<HTREEITEM> out;
    for (HTREEITEM c = TreeView_GetChild(tree, item); c != nullptr; c = TreeView_GetNextSibling(tree, c))
        out.push_back(c);
    return out;
}

/// Every row under @p want (read whole) against the rows level_rows gives for @p got.
void same_rows(const ParsedNode& want, ParsedFile& file, ParsedNode& got, size_t& rows) {
    const std::vector<st::LevelRow> shown = st::level_rows(&file, got);
    CHECK_EQ(shown.size(), want.children.size());
    for (size_t i = 0; i < shown.size(); ++i) {
        ++rows;
        CHECK(shown[i].label == st::row_label(*want.children[i]));
        CHECK_EQ(shown[i].has_children, !want.children[i]->children.empty());
        CHECK(shown[i].node != nullptr);
        same_rows(*want.children[i], file, *shown[i].node, rows);
    }
}

} // namespace

CM_TEST(struct_tree, a_read_replaced_by_a_newer_one_is_not_delivered) {
    auto inbox = std::make_shared<Inbox>();
    auto reader = make_reader(inbox);
    inbox->hold();
    const uint64_t first = reader->start(blob_file(100));
    CHECK(inbox->wait_waiting(1));              // the worker is in the first read
    const uint64_t second = reader->start(blob_file(200));
    const uint64_t third = reader->start(blob_file(300));   // replaces the second before it starts
    CHECK(first < second && second < third);
    inbox->release();
    CHECK(inbox->wait_reads(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK_EQ(inbox->count(), size_t{1});        // the first and the second never arrive
    const StructRead& got = *inbox->reads[0];
    CHECK_EQ(got.generation, third);
    CHECK(reader->current(got));
    CHECK(got.file != nullptr);
    ParsedNode& chunk = *got.file->root()->children[1];
    got.file->expand(chunk);
    CHECK_EQ(chunk.children[0]->valueString, std::string("count=300"));
}

CM_TEST(struct_tree, a_read_for_an_entry_that_was_closed_is_dropped) {
    auto inbox = std::make_shared<Inbox>();
    auto reader = make_reader(inbox);
    // Closed while it is being read: nothing arrives.
    inbox->hold();
    reader->start(blob_file(100));
    CHECK(inbox->wait_waiting(1));
    reader->cancel();
    inbox->release();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK_EQ(inbox->count(), size_t{0});
    // Closed after the result was sent but before it is shown: it is no longer current.
    reader->start(blob_file(100));
    CHECK(inbox->wait_reads(1));
    CHECK(reader->current(*inbox->reads[0]));
    reader->cancel();
    CHECK_FALSE(reader->current(*inbox->reads[0]));
    // And so is one that another entry's read has replaced.
    reader->start(blob_file(100));
    CHECK(inbox->wait_reads(2));
    reader->start(blob_file(100));
    CHECK_FALSE(reader->current(*inbox->reads[1]));
    CHECK(inbox->wait_reads(3));
    CHECK(reader->current(*inbox->reads[2]));
}

CM_TEST(struct_tree, closing_in_the_middle_of_a_read_does_not_wait_for_it) {
    auto inbox = std::make_shared<Inbox>();
    auto reader = make_reader(inbox);
    inbox->hold();
    reader->start(blob_file(100));
    CHECK(inbox->wait_waiting(1));
    const auto t0 = std::chrono::steady_clock::now();
    reader.reset();                              // the app closes; the worker is still reading
    CHECK(ms_since(t0) < 1000.0);
    inbox->release();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK_EQ(inbox->count(), size_t{0});         // and its result goes nowhere
}

CM_TEST(struct_tree, a_damaged_file_gives_a_message_or_a_tree) {
    auto inbox = std::make_shared<Inbox>();
    auto reader = make_reader(inbox);
    // Not a packfile at all.
    reader->start(std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>(64, 0x41)));
    CHECK(inbox->wait_reads(1));
    CHECK(inbox->reads[0]->file == nullptr);
    CHECK_FALSE(inbox->reads[0]->no_template);
    CHECK_EQ(inbox->reads[0]->error, std::string("Not a PF packfile (missing 'PF' signature)."));
    // A header and nothing after it.
    reader->start(std::make_shared<const std::vector<uint8_t>>(
        std::vector<uint8_t>{'P', 'F', 1, 0, 0, 0, 12, 0, 'd', 'a', 't', 'a'}));
    CHECK(inbox->wait_reads(2));
    CHECK(inbox->reads[1]->file != nullptr);
    CHECK_EQ(inbox->reads[1]->file->root()->children.size(), size_t{1});   // the Header row
    // Cut off in the middle of its data, and with its count and pointers overwritten:
    // every row still opens, and says what it could not read.
    const Bytes whole = blob_file(5000);
    std::vector<uint8_t> cut(whole->begin(), whole->begin() + 2000);
    std::vector<uint8_t> wild = *whole;
    std::memset(wild.data() + 28, 0xEE, 16);
    size_t n = 2;
    for (const std::vector<uint8_t>& bad : {cut, wild}) {
        reader->start(std::make_shared<const std::vector<uint8_t>>(bad));
        CHECK(inbox->wait_reads(++n));
        ParsedFile* file = inbox->reads[n - 1]->file.get();
        CHECK(file != nullptr);
        size_t rows = 0;
        std::vector<ParsedNode*> open{file->root().get()};
        while (!open.empty()) {
            ParsedNode* node = open.back();
            open.pop_back();
            for (const st::LevelRow& row : st::level_rows(file, *node)) {
                ++rows;
                if (row.node && row.has_children) open.push_back(row.node);
            }
        }
        CHECK(rows > 10);
    }
    // No template to read with.
    inbox->tpl = nullptr;
    reader->start(whole);
    CHECK(inbox->wait_reads(5));
    CHECK(inbox->reads[4]->no_template);
    CHECK(inbox->reads[4]->file == nullptr);
}

CM_TEST(struct_tree, rows_are_the_ones_the_full_read_gives) {
    const auto tpl = blob_template();
    const Bytes bytes = blob_file(1000);
    ParsedNodePtr want;
    std::string err;
    CHECK(BinaryParser().parse(*bytes, *tpl, want, err));
    const std::shared_ptr<ParsedFile> file = ParsedFile::open(bytes, tpl, err);
    CHECK(file != nullptr);
    CHECK(st::row_label(*file->root()) == st::row_label(*want));
    CHECK(st::row_label(*want) == L"PackFile : gw2packfile  [2]  @0x0 (1068 bytes)");
    size_t rows = 0;
    same_rows(*want, *file, *file->root(), rows);
    CHECK_EQ(rows, size_t{2 + 4 + 4 + 1000 + 3 + 6});

    // The rows in words: a chunk, a counted array before it is opened, a leaf, a struct.
    ParsedNode& chunk = *file->root()->children[1];
    CHECK(st::row_label(chunk) == L"DATA  (v1) : chunk  [4]  @0xC (1056 bytes)");
    CHECK(st::row_label(*chunk.children[0]) == L"bytes : array_ptr  [1000]  @0x1C (8 bytes)");
    CHECK(st::row_label(*chunk.children[1]) == L"after : dword = 99  @0x24 (4 bytes)");
    CHECK(st::row_label(*chunk.children[2]) == L"pairs : array  [3]  @0x28 (18 bytes)");
    CHECK(st::row_label(*chunk.children[3]) == L"name : char_ptr = hello  @0x3A (4 bytes)");
    CHECK(st::row_label(*chunk.children[0]->children[999]) == L"bytes[999] : byte = 231  @0x42B (1 bytes)");
}

CM_TEST(struct_tree, a_large_array_shows_its_first_rows_and_how_many_are_left) {
    const auto tpl = blob_template();
    std::string err;
    const std::shared_ptr<ParsedFile> file = ParsedFile::open(blob_file(2000000), tpl, err);
    CHECK(file != nullptr);
    ParsedNode& chunk = *file->root()->children[1];
    const std::vector<st::LevelRow> top = st::level_rows(file.get(), chunk);
    CHECK_EQ(top.size(), size_t{4});
    CHECK(top[0].label == L"bytes : array_ptr  [2000000]  @0x1C (8 bytes)");
    CHECK(top[0].has_children);
    CHECK(top[0].node->children.empty());        // not read until it is opened
    const std::vector<st::LevelRow> rows = st::level_rows(file.get(), *top[0].node);
    CHECK_EQ(rows.size(), st::kRowsPerStep + 1);
    CHECK(rows[0].label == L"bytes[0] : byte = 0  @0x44 (1 bytes)");
    CHECK(rows[999].label == L"bytes[999] : byte = 231  @0x42B (1 bytes)");
    CHECK(rows.back().label == L"Show 1000 more (1999000 left)");
    CHECK(rows.back().node == nullptr);
    CHECK_EQ(top[0].node->children.size(), st::kRowsPerStep);   // the rest stay unread
    // The next step, and the last one.
    const std::vector<st::LevelRow> next = st::level_rows(file.get(), *top[0].node, 1000);
    CHECK_EQ(next.size(), st::kRowsPerStep + 1);
    CHECK(next[0].label == L"bytes[1000] : byte = 232  @0x42C (1 bytes)");
    CHECK(next.back().label == L"Show 1000 more (1998000 left)");
    CHECK(st::level_rows(file.get(), *top[0].node, 2000000).empty());
    const std::shared_ptr<ParsedFile> small = ParsedFile::open(blob_file(1500), tpl, err);
    ParsedNode& bytes = *st::level_rows(small.get(), *small->root()->children[1])[0].node;
    CHECK(st::level_rows(small.get(), bytes).back().label == L"Show 500 more (500 left)");
    CHECK_EQ(st::level_rows(small.get(), bytes, 1000).size(), size_t{500});
}

CM_TEST(struct_tree, the_tree_control_fills_a_node_when_it_is_opened) {
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    WNDCLASSW wc{};
    wc.lpfnWndProc = tree_parent_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"cm_test_struct_tree";
    RegisterClassW(&wc);
    HWND parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 600, 400, nullptr, nullptr, wc.hInstance,
                                  nullptr);
    if (parent == nullptr) SKIP_NO_DEVICE("no window");
    g_tree = st::create(parent, wc.hInstance, 1, 0, 0, 600, 400);
    CHECK(g_tree != nullptr);

    st::set_message(g_tree, L"Reading this file...");
    CHECK(item_text(g_tree, TreeView_GetRoot(g_tree)) == L"Reading this file...");
    CHECK_FALSE(st::select_chunk_by_offset(g_tree, 12));     // nothing to jump to while it reads

    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    const std::shared_ptr<ParsedFile> file = ParsedFile::open(blob_file(2000000), blob_template(), err);
    st::set_tree(g_tree, file);
    const double open_ms = ms_since(t0);
    const HTREEITEM top = TreeView_GetRoot(g_tree);
    CHECK(item_text(g_tree, top) == L"PackFile : gw2packfile  [2]  @0x0 (2000068 bytes)");
    const std::vector<HTREEITEM> chunks = children_of(g_tree, top);
    CHECK_EQ(chunks.size(), size_t{2});
    CHECK(item_text(g_tree, chunks[1]) == L"DATA  (v1) : chunk  [4]  @0xC (2000056 bytes)");
    CHECK(TreeView_GetChild(g_tree, chunks[1]) == nullptr);   // nothing below it yet, only the button

    // The chunk list jumps to the chunk and opens it.
    CHECK(st::select_chunk_by_offset(g_tree, 12));
    const std::vector<HTREEITEM> fields = children_of(g_tree, chunks[1]);
    CHECK_EQ(fields.size(), size_t{4});
    CHECK(item_text(g_tree, fields[0]) == L"bytes : array_ptr  [2000000]  @0x1C (8 bytes)");
    CHECK(item_text(g_tree, fields[1]) == L"after : dword = 99  @0x24 (4 bytes)");
    CHECK(TreeView_GetChild(g_tree, fields[1]) == nullptr);  // a leaf has nothing to open

    // Opening the array reads and inserts its first 1000 rows, in order.
    const auto t1 = std::chrono::steady_clock::now();
    TreeView_Expand(g_tree, fields[0], TVE_EXPAND);
    const double expand_ms = ms_since(t1);
    const std::vector<HTREEITEM> rows = children_of(g_tree, fields[0]);
    CHECK_EQ(rows.size(), st::kRowsPerStep + 1);
    CHECK(item_text(g_tree, rows[0]) == L"bytes[0] : byte = 0  @0x44 (1 bytes)");
    CHECK(item_text(g_tree, rows[1]) == L"bytes[1] : byte = 1  @0x45 (1 bytes)");
    CHECK(item_text(g_tree, rows[999]) == L"bytes[999] : byte = 231  @0x42B (1 bytes)");
    CHECK(item_text(g_tree, rows[1000]) == L"Show 1000 more (1999000 left)");
    // Closing and opening it again adds nothing.
    TreeView_Expand(g_tree, fields[0], TVE_COLLAPSE);
    TreeView_Expand(g_tree, fields[0], TVE_EXPAND);
    CHECK_EQ(children_of(g_tree, fields[0]).size(), st::kRowsPerStep + 1);
    std::printf("\n  2 000 000-byte array: opened in %.1f ms, first 1000 rows shown in %.0f ms\n", open_ms, expand_ms);

    // Enter on the last line shows the next 1000 below, and so does a click on it.
    TreeView_SelectItem(g_tree, rows[1000]);
    SendMessageW(g_tree, WM_KEYDOWN, VK_RETURN, 0);
    std::vector<HTREEITEM> more = children_of(g_tree, fields[0]);
    CHECK_EQ(more.size(), 2 * st::kRowsPerStep + 1);
    CHECK(item_text(g_tree, more[999]) == L"bytes[999] : byte = 231  @0x42B (1 bytes)");
    CHECK(item_text(g_tree, more[1000]) == L"bytes[1000] : byte = 232  @0x42C (1 bytes)");
    CHECK(item_text(g_tree, more[2000]) == L"Show 1000 more (1998000 left)");
    CHECK(TreeView_GetSelection(g_tree) == more[1000]);
    TreeView_EnsureVisible(g_tree, more[2000]);
    RECT rc{};
    CHECK(TreeView_GetItemRect(g_tree, more[2000], &rc, TRUE));
    SendMessageW(g_tree, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(rc.left + 4, (rc.top + rc.bottom) / 2));
    more = children_of(g_tree, fields[0]);
    CHECK_EQ(more.size(), 3 * st::kRowsPerStep + 1);
    CHECK(item_text(g_tree, more[2000]).rfind(L"bytes[2000] ", 0) == 0);
    // The * key opens nothing.
    TreeView_SelectItem(g_tree, chunks[1]);
    SendMessageW(g_tree, WM_KEYDOWN, VK_MULTIPLY, 0);
    CHECK(TreeView_GetChild(g_tree, fields[2]) == nullptr);

    st::clear(g_tree);
    CHECK(TreeView_GetRoot(g_tree) == nullptr);
    DestroyWindow(parent);
    g_tree = nullptr;
}

CM_TEST(struct_tree, the_app_can_tell_whether_a_read_is_still_running_at_the_end) {
    auto inbox = std::make_shared<Inbox>();
    auto idle = make_reader(inbox);
    CHECK(idle->finish(0));                      // it never read anything
    auto reader = make_reader(inbox);
    inbox->hold();
    reader->start(blob_file(100));
    CHECK(inbox->wait_waiting(1));
    CHECK_FALSE(reader->finish(20));             // still in the read
    inbox->release();
    CHECK(reader->finish(20000));
    CHECK_EQ(inbox->count(), size_t{0});         // and its result goes nowhere
}
