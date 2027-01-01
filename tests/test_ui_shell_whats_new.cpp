/// @file
/// @brief The list behind Tools > What's new (castlemist/ui/shell_whats_new.h) over made-up histories.

#include "test_framework.h"

#include "castlemist/db/asset_age.h"
#include "castlemist/ui/shell_whats_new.h"

#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace castlemist::db;
using Tool = castlemist::ui::shell::WhatsNewTool;

constexpr int64_t day_one = 1796688000;  // 2026-12-08
constexpr int64_t a_week = 7 * 86400;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_whats_new_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) fs::remove(entry.path(), ec);
        fs::remove(root, ec);
    }
};

std::string revision(char digit) { return "cmrev1:3:3:" + std::string(64, digit); }

// Records an index of three files: base id, offset, stored size, crc, type, container, magic, unpacked size.
void record(ArchiveHistory& history, const fs::path& path, char digit, int64_t day, const std::string& entries,
            const std::string& ids) {
    {
        sqlite3* handle = nullptr;
        const int opened = sqlite3_open(path.string().c_str(), &handle);
        const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
        CHECK_EQ(opened, SQLITE_OK);
        const std::string sql =
            "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
            "CREATE TABLE entries(base_id INTEGER PRIMARY KEY, offset INTEGER, size INTEGER, crc INTEGER, type TEXT,"
            " container TEXT, magic TEXT, uncompressed_size INTEGER, comp_flag INTEGER DEFAULT 8);"
            "CREATE TABLE file_ids(file_id INTEGER PRIMARY KEY, base_id INTEGER);"
            "INSERT INTO entries(base_id, offset, size, crc, type, container, magic, uncompressed_size) VALUES " + entries +
            "; INSERT INTO file_ids VALUES " + ids +
            "; INSERT INTO meta VALUES ('schema_version', '2'), ('generation_state', 'complete'), ('parser_version', '4'),"
            " ('archive_revision', '" + revision(digit) + "');";
        if (sqlite3_exec(db.get(), sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db.get()));
    }
    std::string error;
    CHECK(history.record(path, day, error));
}

void record_first(ArchiveHistory& h, const Scratch& s) {
    record(h, s.root / "a.db", 'a', day_one,
           "(1,1000,90000,111,'texture','','ATEX',204800),(2,200000,90000,222,'packfile','MODL','PF..',300000),"
           "(3,400000,90000,333,'texture','','ATEX',4096)",
           "(10,1),(20,2),(30,3)");
}

// 10 changes, 20 goes, 30 stays, 40 is new.
void record_second(ArchiveHistory& h, const Scratch& s) {
    record(h, s.root / "b.db", 'b', day_one + a_week,
           "(1,600000,90000,444,'texture','','ATEX',409600),(2,800000,90000,555,'packfile','mapc','PF..',500000),"
           "(3,400000,90000,333,'texture','','ATEX',4096)",
           "(10,1),(40,2),(30,3)");
}

// 10 changes once more.
void record_third(ArchiveHistory& h, const Scratch& s) {
    record(h, s.root / "c.db", 'c', day_one + 2 * a_week,
           "(1,900000,90000,777,'texture','','ATEX',819200),(2,800000,90000,555,'packfile','mapc','PF..',500000),"
           "(3,400000,90000,333,'texture','','ATEX',4096)",
           "(10,1),(40,2),(30,3)");
}

void sql(const fs::path& path, const char* commands) {
    sqlite3* handle = nullptr;
    const int opened = sqlite3_open(path.string().c_str(), &handle);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    CHECK_EQ(opened, SQLITE_OK);
    CHECK_EQ(sqlite3_exec(db.get(), commands, nullptr, nullptr, nullptr), SQLITE_OK);
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}

// No archive: the pictures stay out of it.
Tool::Host host_of(const fs::path& history, std::vector<uint32_t>& opened) {
    Tool::Host h;
    h.dat_path = [] { return std::string(); };
    h.history = [history] { return history; };
    h.ensure_map = [](HWND) { return Tool::Map::Missing; };
    h.name = [](const NewsEntry& n) { return n.file_id == 10 ? std::string("Oak bark") : std::string(); };
    h.open_file = [&opened](uint32_t file) {
        opened.push_back(file);
        return true;
    };
    return h;
}

} // namespace

CM_TEST(ui_whats_new, without_an_index_it_says_what_to_do) {
    std::vector<uint32_t> opened;
    Tool tool(host_of({}, opened));
    tool.start();
    CHECK_EQ(tool.row_count(), size_t(0));
    CHECK(tool.empty_text().find("Open Gw2.dat") != std::string::npos);
}

CM_TEST(ui_whats_new, one_version_shows_an_empty_list_that_says_why) {
    const Scratch scratch;
    std::string error;
    const fs::path path = scratch.root / "history.db";
    record_first(*ArchiveHistory::open(path, error), scratch);
    std::vector<uint32_t> opened;
    Tool tool(host_of(path, opened));
    tool.start();
    CHECK(tool.busy());
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK(tool.updates().empty());
    CHECK_EQ(tool.row_count(), size_t(0));
    CHECK(tool.empty_text().find("2026-12-08") != std::string::npos);
}

CM_TEST(ui_whats_new, an_update_is_counted_filtered_picked_and_opened) {
    const Scratch scratch;
    std::string error;
    const fs::path path = scratch.root / "history.db";
    {
        const auto history = ArchiveHistory::open(path, error);
        record_first(*history, scratch);
        record_second(*history, scratch);
    }
    std::vector<uint32_t> opened;
    Tool tool(host_of(path, opened));
    unsigned seen = 0;
    tool.on_change = [&](unsigned c) { seen |= c; };
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK((seen & Tool::Updates) != 0);
    CHECK(tool.updates() == std::vector<std::string>{"2026-12-15"});
    CHECK_EQ(tool.update(), 0);
    CHECK_EQ(tool.row_count(), size_t(3));
    CHECK_EQ(tool.count(-1), size_t(3));
    CHECK_EQ(tool.count(static_cast<int>(NewsCategory::Maps)), size_t(1));
    CHECK_EQ(tool.change_count(static_cast<int>(Change::Changed)), size_t(1));
    CHECK(tool.status().find("3 entries. Compared with the game of 2026-12-08.") == 0);

    // Counts of one filter follow the other.
    tool.pick_change(static_cast<int>(Change::Changed));
    CHECK_EQ(tool.row_count(), size_t(1));
    CHECK_EQ(tool.count(static_cast<int>(NewsCategory::Maps)), size_t(0));
    CHECK_EQ(tool.row(0).name, std::string("Oak bark"));
    CHECK(tool.row(0).detail.find("was 200 KB, now 400 KB") != std::string::npos);
    tool.pick(0);
    CHECK(tool.picked().any);
    CHECK(tool.picked().can_open);
    CHECK(tool.picked().before.caption.find("200 KB") != std::string::npos);
    tool.open_picked();
    CHECK(opened == std::vector<uint32_t>{10});

    // What is gone keeps what is known of it, and cannot be opened.
    tool.pick_change(static_cast<int>(Change::Gone));
    CHECK_FALSE(tool.picked().any);   // the filter let go of the row
    CHECK_EQ(tool.row_count(), size_t(1));
    tool.pick(0);
    CHECK_FALSE(tool.picked().can_open);
    CHECK(tool.picked().title.find("20") != std::string::npos);
    CHECK_FALSE(tool.picked().note.empty());
    tool.open_picked();
    CHECK_EQ(opened.size(), size_t(1));

    tool.pick_category(static_cast<int>(NewsCategory::Sounds));
    CHECK_EQ(tool.row_count(), size_t(0));
    CHECK_FALSE(tool.empty_text().empty());
}

CM_TEST(ui_whats_new, items_and_skins_join_when_the_map_is_there) {
    const Scratch scratch;
    std::string error;
    const fs::path path = scratch.root / "history.db";
    {
        const auto history = ArchiveHistory::open(path, error);
        record_first(*history, scratch);
        CHECK(history->record_content({revision('a'), 1, {{66, 1, {10, 0, 0}, "Old Blade"}}}, error));
        record_second(*history, scratch);
    }
    std::vector<uint32_t> opened;
    Tool::Host host = host_of(path, opened);
    host.ensure_map = [](HWND) { return Tool::Map::Ready; };
    host.note_content = [](const fs::path& at) {
        std::string why;
        ArchiveHistory::open(at, why)->record_content(
            {revision('b'), 1, {{66, 1, {10, 0, 0}, "Old Blade"}, {66, 2, {40, 0, 0}, "New Blade"}}}, why);
    };
    Tool tool(std::move(host));
    tool.start();
    const int skins = static_cast<int>(NewsCategory::Skins);
    CHECK(pump_until([&] { return !tool.busy() && tool.count(skins) == 1; }));
    CHECK_EQ(tool.row(0).name, std::string("New Blade"));   // skins come first
    tool.pick(0);
    tool.open_picked();
    CHECK(opened == std::vector<uint32_t>{40});
}

// A picture asked for while another update is being read, and drawn after its list came, is
// of the list before: it must not stand for the entry that has its number now.
CM_TEST(ui_whats_new, a_picture_of_the_list_before_is_dropped) {
    const Scratch scratch;
    std::string error;
    const fs::path path = scratch.root / "history.db";
    {
        const auto history = ArchiveHistory::open(path, error);
        record_first(*history, scratch);
        record_second(*history, scratch);
        record_third(*history, scratch);
    }
    std::vector<uint32_t> opened;
    Tool::Host host = host_of(path, opened);
    host.dat_path = [&] { return (scratch.root / "no.dat").string(); };   // every picture comes back as "none"
    Tool tool(std::move(host));
    size_t came = 0;
    tool.on_picture = [&](size_t) { ++came; };
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK_EQ(tool.updates().size(), size_t(2));
    CHECK_EQ(tool.row_count(), size_t(1));

    tool.pick_update(1);
    CHECK(tool.busy());
    CHECK(tool.picture(0, 36) == nullptr);
    CHECK_EQ(tool.pictures_waiting(), size_t(1));
    // Its timer first, so that it is on its way; then the list, then the picture.
    Sleep(500);
    MSG m;
    while (PeekMessageW(&m, nullptr, WM_TIMER, WM_TIMER, PM_REMOVE)) DispatchMessageW(&m);
    CHECK(tool.busy());
    CHECK_EQ(tool.pictures_waiting(), size_t(1));
    Sleep(300);
    CHECK(pump_until([&] { return !tool.busy() && tool.pictures_waiting() == 0; }));
    CHECK_EQ(tool.row_count(), size_t(3));
    CHECK_EQ(came, size_t(0));
    CHECK(tool.picture(0, 36) == nullptr);
    CHECK_EQ(tool.pictures_waiting(), size_t(1));   // asked for: nobody answered for it
    CHECK(pump_until([&] { return came == 1; }));
}

CM_TEST(ui_whats_new, a_history_that_cannot_be_read_says_so) {
    const Scratch scratch;
    std::string error;
    const fs::path path = scratch.root / "history.db";
    {
        const auto history = ArchiveHistory::open(path, error);
        record_first(*history, scratch);
        record_second(*history, scratch);
    }
    std::vector<uint32_t> opened;
    Tool tool(host_of(path, opened));
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    tool.pick(0);
    CHECK_EQ(tool.update(), 0);

    sql(path, "ALTER TABLE file_events RENAME TO away");
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK_EQ(tool.updates().size(), size_t(1));
    CHECK_EQ(tool.update(), -1);
    CHECK_EQ(tool.row_count(), size_t(0));
    CHECK_FALSE(tool.picked().any);
    CHECK(tool.empty_text().find("The history could not be read") == 0);
    tool.pick_change(static_cast<int>(Change::New));   // the filter does not talk over it
    CHECK(tool.empty_text().find("The history could not be read") == 0);
    CHECK(tool.status().empty());

    sql(path, "ALTER TABLE away RENAME TO file_events");
    tool.pick_update(0);
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK_EQ(tool.update(), 0);
    CHECK_EQ(tool.row_count(), size_t(1));
    CHECK(tool.empty_text().find("could not be read") == std::string::npos);
}

CM_TEST(ui_whats_new, started_again_it_follows_the_index_and_the_archive) {
    const Scratch scratch;
    std::string error;
    fs::path path = scratch.root / "history.db";
    const auto history = ArchiveHistory::open(path, error);
    record_first(*history, scratch);
    record_second(*history, scratch);
    std::vector<uint32_t> opened;
    Tool::Host host = host_of(path, opened);
    host.history = [&] { return path; };
    Tool tool(std::move(host));
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    tool.pick(0);
    const std::string title = tool.picked().title;

    // Nothing new: what is picked stays.
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK_EQ(tool.picked().title, title);

    // The next update comes on show.
    record_third(*history, scratch);
    tool.start();
    CHECK(pump_until([&] { return !tool.busy(); }));
    CHECK_EQ(tool.updates().size(), size_t(2));
    CHECK_EQ(tool.update(), 0);
    CHECK_EQ(tool.row_count(), size_t(1));
    CHECK_FALSE(tool.picked().any);

    // An archive without an index, while a list is still being read.
    tool.start();
    path.clear();
    tool.start();
    CHECK_FALSE(tool.busy());
    CHECK(tool.updates().empty());
    CHECK_EQ(tool.row_count(), size_t(0));
    pump_until([] { return false; }, 300);
    CHECK(tool.empty_text().find("first") != std::string::npos);
}
