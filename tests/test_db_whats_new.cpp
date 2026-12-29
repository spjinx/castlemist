/// @file
/// @brief What an update brought (castlemist/db/whats_new.h) on made-up indexes and content lists.

#include "test_framework.h"

#include "castlemist/db/whats_new.h"

#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace castlemist::db;

constexpr int64_t day_one = 1796688000;  // 2026-12-08
constexpr int64_t a_week = 7 * 86400;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_whats_new_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) fs::remove(entry.path(), ec);
        fs::remove(root, ec);
    }
};

void sql(const fs::path& path, const std::string& commands) {
    sqlite3* handle = nullptr;
    const int opened = sqlite3_open(path.string().c_str(), &handle);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    CHECK_EQ(opened, SQLITE_OK);
    if (sqlite3_exec(db.get(), commands.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db.get()));
}

std::string revision(char digit, int entries, int ids) {
    return "cmrev1:" + std::to_string(entries) + ":" + std::to_string(ids) + ":" + std::string(64, digit);
}

// An index of @p entries: base id, offset, stored size, crc, type, container, magic, unpacked size.
fs::path index(const fs::path& path, char digit, const std::string& entries, const std::string& ids, int n, int m) {
    sql(path, "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
              "CREATE TABLE entries(base_id INTEGER PRIMARY KEY, offset INTEGER, size INTEGER, crc INTEGER, type TEXT,"
              " container TEXT, magic TEXT, uncompressed_size INTEGER, comp_flag INTEGER DEFAULT 8);"
              "CREATE TABLE file_ids(file_id INTEGER PRIMARY KEY, base_id INTEGER);"
              "INSERT INTO entries(base_id, offset, size, crc, type, container, magic, uncompressed_size) VALUES " + entries +
              "; INSERT INTO file_ids VALUES " + ids +
              "; INSERT INTO meta VALUES ('schema_version', '2'), ('generation_state', 'complete'), ('parser_version', '4'),"
              " ('archive_revision', '" + revision(digit, n, m) + "');");
    return path;
}

const std::string small = std::to_string(kOneBlockCrc);  // the crc of every file under 64 KiB

// Every file has an id it keeps (10, 20, ...) and one that is new with its content (11, 21, ...).
fs::path before(const Scratch& s) {
    return index(s.root / "before.db", 'a',
                 "(1,1000,100," + small + ",'texture','','ATEX',4096),"   // stays
                 "(2,2000,90000,222,'texture','','ATEU',350000),"         // changes, to another base id
                 "(3,3000,300," + small + ",'packfile','MODL','PF..',900),"  // changes, same stored size
                 "(4,4000,400," + small + ",'packfile','mapc','PF..',1200)," // gone; its base id is used again
                 "(5,5000,500," + small + ",'packfile','AMSP','PF..',1500)," // only its base id moves
                 "(6,6000,600," + small + ",'strs','','strs',1800)",       // loses its second id only
                 "(10,1),(11,1),(20,2),(21,2),(30,3),(31,3),(40,4),(41,4),(50,5),(51,5),(60,6),(61,6)", 6, 12);
}

fs::path after(const Scratch& s) {
    return index(s.root / "after.db", 'b',
                 "(1,1000,100," + small + ",'texture','','ATEX',4096),"
                 "(2,5000,500," + small + ",'packfile','AMSP','PF..',1500),"
                 "(3,7000,300," + small + ",'packfile','MODL','PF..',950),"
                 "(4,8000,100," + small + ",'texture','','ATEX',4096),"      // new, as small as 1
                 "(5,9000,91000,555,'texture','','ATEU',360000),"
                 "(6,6000,600," + small + ",'strs','','strs',1800)",
                 "(10,1),(11,1),(12,1),(20,5),(22,5),(30,3),(32,3),(50,2),(51,2),(60,6),(70,4),(71,4)", 6, 12);
}

const NewsEntry* find(const WhatsNew& news, uint32_t file) {
    for (const NewsEntry& n : news.entries)
        if (n.file_id == file) return &n;
    return nullptr;
}

ContentSnapshot content(char digit, std::vector<ContentRow> rows, int reader = 1) {
    return {revision(digit, 6, 12), reader, std::move(rows)};
}

} // namespace

CM_TEST(whats_new, the_first_version_calls_nothing_new) {
    const Scratch scratch;
    std::string error;
    CHECK_FALSE(nothing_to_compare({}).empty());
    const auto history = ArchiveHistory::open(scratch.root / "history.db", error);
    CHECK(history);
    CHECK(history->record(before(scratch), day_one, error));
    const auto revisions = history->revisions();
    CHECK(nothing_to_compare(revisions).find("2026-12-08") != std::string::npos);
    WhatsNew news;
    CHECK_FALSE(load_whats_new(*history, 0, news, error));
    CHECK_FALSE(load_whats_new(*history, 1, news, error));
    CHECK_EQ(error, nothing_to_compare(revisions));
    CHECK(news.entries.empty());
}

// A history of before the tables of what changed, where they cannot be made: files are still dated.
CM_TEST(whats_new, without_its_tables_the_history_still_works) {
    const Scratch scratch;
    std::string error;
    const auto path = scratch.root / "history.db";
    CHECK(ArchiveHistory::open(path, error)->record(before(scratch), day_one, error));
    const std::string drop = "DROP TABLE fact_types; DROP TABLE baseline_facts; DROP TABLE change_facts;"
                             "DROP TABLE content_revisions; DROP TABLE content_events; DROP TABLE content_baseline;";
    sql(path, drop + "CREATE INDEX change_facts ON revisions(observed_at_utc);");   // in the way of the table
    {
        const auto history = ArchiveHistory::open(path, error);
        CHECK(history);
        CHECK(history->record(after(scratch), day_one + a_week, error));
        CHECK_EQ(error, std::string());
        CHECK_EQ(history->revisions().size(), size_t(2));
        CHECK_FALSE(history->events_since(0).empty());
        WhatsNew news;
        CHECK_FALSE(load_whats_new(*history, 1, news, error));
        CHECK_FALSE(error.empty());
        CHECK_EQ(news.revision, 0);
    }
    // A file that cannot be written.
    sql(path, "DROP INDEX change_facts;");
    fs::permissions(path, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    const auto closed = ArchiveHistory::open(path, error);
    const size_t seen = closed ? closed->revisions().size() : 0;
    fs::permissions(path, fs::perms::owner_write, fs::perm_options::add);
    CHECK_EQ(error, std::string());
    CHECK_EQ(seen, size_t(2));
    // Once they can be made, the newest update gets what its index still says.
    const auto history = ArchiveHistory::open(path, error);
    CHECK(history->record(scratch.root / "after.db", day_one + a_week, error));
    WhatsNew news;
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK_FALSE(news.entries.empty());
}

CM_TEST(whats_new, files_new_changed_and_gone) {
    const Scratch scratch;
    std::string error;
    const auto history = ArchiveHistory::open(scratch.root / "history.db", error);
    CHECK(history);
    CHECK(history->record(before(scratch), day_one, error));
    CHECK(history->record(after(scratch), day_one + a_week, error));
    CHECK_EQ(error, std::string());
    CHECK(nothing_to_compare(history->revisions()).empty());

    WhatsNew news;
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK_EQ(news.entries.size(), size_t(4));
    CHECK_EQ(utc_day(news.seen_utc), std::string("2026-12-15"));
    CHECK_EQ(utc_day(news.before_utc), std::string("2026-12-08"));
    CHECK_FALSE(news.content_known);

    const NewsEntry* texture = find(news, 20);
    CHECK(texture != nullptr);
    CHECK(texture->change == Change::Changed && texture->category == NewsCategory::Textures);
    CHECK_EQ(texture->old_base_id, 2u);
    CHECK_EQ(texture->base_id, 5u);
    CHECK_EQ(texture->old_size, 350000u);
    CHECK_EQ(texture->size, 360000u);
    CHECK_EQ(texture->old_offset, 2000u);
    CHECK_EQ(texture->old_stored, 90000u);
    CHECK_EQ(texture->old_crc, 222u);

    // The same id, base id, stored size and crc: only its second id says it is another file.
    const NewsEntry* model = find(news, 30);
    CHECK(model != nullptr);
    CHECK(model->change == Change::Changed && model->category == NewsCategory::Models);
    CHECK_EQ(model->old_size, 900u);
    CHECK_EQ(model->size, 950u);

    const NewsEntry* map = find(news, 40);
    CHECK(map != nullptr);
    CHECK(map->change == Change::Gone && map->category == NewsCategory::Maps);
    CHECK_EQ(map->base_id, 0u);
    CHECK_EQ(map->old_size, 1200u);

    // On the base id the map had, and with the stored size and crc of a file that was there.
    const NewsEntry* fresh = find(news, 70);
    CHECK(fresh != nullptr);
    CHECK(fresh->change == Change::New && fresh->category == NewsCategory::Textures);
    CHECK_EQ(fresh->base_id, 4u);

    CHECK(find(news, 50) == nullptr);  // its base id moved
    CHECK_EQ(news.moved, size_t(1));
    CHECK(find(news, 12) == nullptr);  // one more id for file 10
    CHECK_EQ(news.copies, size_t(1));
    CHECK(find(news, 61) == nullptr);  // file 60 is still there
    CHECK_EQ(news.count(NewsCategory::Textures), size_t(2));
    CHECK_EQ(news.count(Change::Gone), size_t(1));

    // The next update that changes nothing, and the first one still there to read.
    const auto same = scratch.root / "same.db";
    fs::copy_file(scratch.root / "after.db", same);
    sql(same, "UPDATE meta SET value = '" + revision('c', 6, 12) + "' WHERE key = 'archive_revision'");
    CHECK(history->record(same, day_one + 2 * a_week, error));
    CHECK(load_whats_new(*history, 2, news, error));
    CHECK(news.entries.empty());
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK_EQ(news.entries.size(), size_t(4));
}

CM_TEST(whats_new, an_id_used_again_is_a_new_file) {
    const Scratch scratch;
    std::string error;
    const auto history = ArchiveHistory::open(scratch.root / "history.db", error);
    const auto version = [&](char digit, const char* ids, int m, int week) {
        const auto path = index(scratch.root / (std::string(1, digit) + ".db"), digit,
                                "(1,1000,100," + small + ",'texture','','ATEX',4096),"
                                "(2,2000,200," + small + ",'packfile','MODL','PF..',800)", ids, 2, m);
        CHECK(history->record(path, day_one + week * a_week, error));
        CHECK_EQ(error, std::string());
    };
    version('a', "(10,1),(20,2)", 2, 0);
    version('b', "(10,1)", 1, 1);
    version('c', "(10,1),(20,2)", 2, 2);
    WhatsNew news;
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK_EQ(news.entries.size(), size_t(1));
    CHECK(news.entries[0].change == Change::Gone);
    CHECK_EQ(news.entries[0].old_kind, std::string("Model"));
    // The bytes never left the archive, so the id that came back is not called new.
    CHECK(load_whats_new(*history, 2, news, error));
    CHECK_EQ(news.entries.size(), size_t(0));
    CHECK_EQ(news.copies, size_t(1));
}

CM_TEST(whats_new, a_history_from_before_the_facts_is_filled_in) {
    const Scratch scratch;
    std::string error;
    const auto path = scratch.root / "history.db";
    const auto now = after(scratch);
    {
        const auto history = ArchiveHistory::open(path, error);
        CHECK(history->record(before(scratch), day_one, error));
        CHECK(history->record(now, day_one + a_week, error));
    }
    // As an older Castlemist left it: no facts, and a small new file taken for a copy.
    sql(path, "DELETE FROM baseline_facts; DELETE FROM change_facts;"
              "UPDATE file_events SET suspected_reuse = 1 WHERE file_id IN (70, 71)");
    const auto history = ArchiveHistory::open(path, error);
    WhatsNew news;
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK(find(news, 70) == nullptr);

    bool added = true;
    CHECK(history->record(now, day_one + 2 * a_week, error, &added));
    CHECK_FALSE(added);
    CHECK(load_whats_new(*history, 1, news, error));
    const NewsEntry* fresh = find(news, 70);
    CHECK(fresh != nullptr);
    CHECK_EQ(fresh->kind, std::string("Texture"));
    const NewsEntry* texture = find(news, 20);
    CHECK(texture != nullptr);
    CHECK_EQ(texture->size, 360000u);
    CHECK_EQ(texture->old_size, 0u);  // nobody wrote it down
    CHECK(texture->old_kind.empty());
}

CM_TEST(whats_new, items_and_skins_by_name) {
    const Scratch scratch;
    std::string error;
    const auto history = ArchiveHistory::open(scratch.root / "history.db", error);
    CHECK(history->record(before(scratch), day_one, error));
    CHECK(history->record_content(content('a', {{35, 1, {20, 0, 0}, "Old Sword"}, {35, 2, {10, 0, 0}, "Hat"},
                                                {35, 3, {10, 0, 0}, "Boots"}, {35, 4, {60, 0, 0}, "Locked now"},
                                                {66, 7, {40, 10, 0}, "Map Cape"}}), error));
    CHECK_EQ(history->content_revision(error), revision('a', 6, 12));
    const auto start = history->content_changes(revision('a', 6, 12), error);
    CHECK(start.recorded);
    CHECK_FALSE(start.compared);
    CHECK(start.events.empty());

    CHECK(history->record(after(scratch), day_one + a_week, error));
    CHECK(history->record_content(content('b', {{66, 8, {30, 10, 0}, "New Cape"}, {35, 1, {20, 0, 0}, "Sword"},
                                                {35, 2, {10, 0, 0}, "Hat"}, {35, 3, {70, 0, 0}, "Boots"},
                                                {35, 4, {60, 0, 0}, ""}, {35, 9, {70, 0, 0}, ""}}), error));
    WhatsNew news;
    CHECK(load_whats_new(*history, 1, news, error));
    CHECK(news.content_known);
    CHECK_EQ(content_note(news), std::string());
    std::map<std::pair<uint32_t, uint32_t>, const NewsEntry*> by_id;
    for (const NewsEntry& n : news.entries)
        if (n.is_content()) by_id[{n.content_type, n.content_id}] = &n;
    CHECK_EQ(by_id.size(), size_t(5));
    CHECK((by_id[{66, 8}]->change == Change::New && by_id[{66, 8}]->category == NewsCategory::Skins));
    CHECK((by_id[{66, 7}]->change == Change::Gone));
    CHECK_EQ((by_id[{66, 7}]->old_name), std::string("Map Cape"));
    CHECK((by_id[{35, 1}]->change == Change::Changed && by_id[{35, 1}]->category == NewsCategory::Items));
    CHECK_EQ((by_id[{35, 1}]->old_name), std::string("Old Sword"));
    CHECK((by_id[{35, 3}]->change == Change::Changed));
    CHECK((by_id[{35, 9}]->change == Change::New && by_id[{35, 9}]->name.empty()));
    CHECK_EQ(find(news, 40)->old_name, std::string("Map Cape"));  // the file that is gone, by what used it

    // The same version again, and an old one, change nothing.
    CHECK(history->record_content(content('b', {{35, 1, {}, "Else"}}), error));
    CHECK(history->record_content(content('a', {{35, 1, {}, "Else"}}), error));
    CHECK_EQ(history->content_changes(revision('b', 6, 12), error).events.size(), size_t(5));
    // A list read only in part is refused; one of another reader starts over.
    CHECK_FALSE(history->record_content(content('c', {{35, 1, {}, "Else"}}), error));
    CHECK(history->record_content(content('c', {{35, 1, {}, "Else"}}, 2), error));
    CHECK_FALSE(history->content_changes(revision('c', 6, 12), error).compared);
}

CM_TEST(whats_new, content_that_skipped_an_update_says_since_when) {
    WhatsNew news;
    news.before_utc = day_one + a_week;
    CHECK_FALSE(content_note(news).empty());
    news.content_known = true;
    news.content_since_utc = day_one;
    CHECK(content_note(news).find("2026-12-08") != std::string::npos);
}
