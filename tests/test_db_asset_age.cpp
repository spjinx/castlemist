#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/asset_age.h"

#include <sqlite3.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace castlemist::db;

constexpr int64_t earliest_observation = 1325376000; // 2012-01-01 UTC.
constexpr int64_t baseline_at = earliest_observation + 100;
constexpr int64_t update_at = baseline_at + 100;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_asset_age_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));

    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) fs::remove(entry.path(), ec);
        fs::remove(root, ec);
    }
};

void sql(const fs::path& path, const std::string& commands) {
    const auto u8 = path.u8string();
    const std::string name(u8.begin(), u8.end());
    sqlite3* handle = nullptr;
    const int opened = sqlite3_open(name.c_str(), &handle);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    CHECK_EQ(opened, SQLITE_OK);
    if (sqlite3_exec(db.get(), commands.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db.get()));
}

fs::path index(const fs::path& path, char version, const char* data, const char* state = "complete") {
    sql(path, "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
              "CREATE TABLE entries(base_id INTEGER PRIMARY KEY, offset INTEGER, size INTEGER,"
              " comp_flag INTEGER, crc INTEGER);"
              "CREATE TABLE file_ids(file_id INTEGER PRIMARY KEY, base_id INTEGER);");
    sql(path, data);
    if (state) {
        // Match the builder's schema and count stamp. The payload data is synthetic.
        const std::string digest(64, version);
        sql(path, "INSERT INTO meta VALUES ('schema_version', '2'),"
                  "('generation_state', '" + std::string(state) + "');"
                  "INSERT INTO meta SELECT 'archive_revision', 'cmrev1:' ||"
                  "(SELECT count(*) FROM entries) || ':' || (SELECT count(*) FROM file_ids) || ':" +
                  digest + "';");
    }
    return path;
}

constexpr auto initial_data = R"sql(
    INSERT INTO entries VALUES (1,100,10,0,101), (2,200,20,0,202),
                               (3,300,30,0,303), (4,400,40,1,404), (5,500,50,0,505);
    INSERT INTO file_ids VALUES (10,1), (20,2), (21,2), (30,3), (31,3), (40,4), (41,4),
                                 (42,4), (70,99), (90,99);
)sql";

constexpr auto updated_data = R"sql(
    INSERT INTO entries VALUES (1,100,10,0,101), (2,200,20,0,212), (3,301,30,0,303),
                               (4,400,40,1,404), (5,500,50,0,505), (6,600,30,0,303),
                               (7,700,70,0,707), (8,800,50,1,505);
    INSERT INTO file_ids VALUES (10,1), (21,2), (30,3), (31,6), (40,5), (41,7), (42,8),
                                (50,5), (55,4), (60,7), (61,1), (65,7), (70,99), (80,99);
)sql";

struct ExpectedEvent {
    uint32_t file_id;
    FileEventKind kind;
    uint32_t from;
    uint32_t to;
    bool reuse = false;
};

using enum FileEventKind;
constexpr std::array first_changes{
    ExpectedEvent{20, Removed, 2, 0},        ExpectedEvent{21, PayloadChanged, 2, 2},
    ExpectedEvent{30, Relocated, 3, 3},      ExpectedEvent{31, Relocated, 3, 6},
    ExpectedEvent{40, Retargeted, 4, 5, true}, ExpectedEvent{41, Retargeted, 4, 7},
    ExpectedEvent{42, Retargeted, 4, 8},    ExpectedEvent{50, Added, 0, 5, true},
    ExpectedEvent{55, Added, 0, 4, true},   ExpectedEvent{60, Added, 0, 7},
    ExpectedEvent{61, Added, 0, 1, true},   ExpectedEvent{65, Added, 0, 7},
    ExpectedEvent{80, Added, 0, 99},        ExpectedEvent{90, Removed, 99, 0},
};

void check_first_diff(const ArchiveHistory& history) {
    const auto changes = history.events_since(0);
    CHECK_EQ(changes.size(), first_changes.size());
    for (size_t i = 0; i < changes.size(); ++i) {
        const auto& event = changes[i];
        const auto& expected = first_changes[i];
        CHECK_EQ(event.file_id, expected.file_id);
        CHECK(event.kind == expected.kind);
        CHECK_EQ(event.revision, 1);
        CHECK_EQ(event.prev_base_id, expected.from);
        CHECK_EQ(event.new_base_id, expected.to);
        CHECK_EQ(event.suspected_reuse, expected.reuse);
    }
}
} // namespace

CM_TEST(asset_age, weapon_anchor_boundaries) {
    const auto& eras = release_eras();
    const std::array keys{"core", "hot", "pof", "eod", "soto", "jw", "voe"};
    CHECK_EQ(eras.size(), keys.size());
    for (size_t i = 0; i < keys.size(); ++i) {
        CHECK_EQ(eras[i].key, keys[i]);
        CHECK(!eras[i].name.empty());
        if (i > 0) CHECK(eras[i - 1].start_utc < eras[i].start_utc);
    }
    CHECK_EQ(era_of_min_file_id(0), -1);
    // The exact older P75 and newer P25 weapon anchors used for each threshold.
    const std::array edges{std::pair{797892u, 1205861u}, std::pair{1493347u, 2075656u},
                           std::pair{2388119u, 2596638u}, std::pair{3023953u, 3123648u},
                           std::pair{3301835u, 3436666u}, std::pair{3629680u, 3709989u}};
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto [older, newer] = edges[i];
        const auto boundary = (older + newer + 1) / 2;
        CHECK_EQ(era_of_min_file_id(older), static_cast<int>(i));
        CHECK_EQ(era_of_min_file_id(boundary - 1), static_cast<int>(i));
        CHECK_EQ(era_of_min_file_id(boundary), static_cast<int>(i) + 1);
        CHECK_EQ(era_of_min_file_id(newer), static_cast<int>(i) + 1);
    }
}

CM_TEST(asset_age, history_and_current_routing) {
    Scratch scratch;
    // Punctuation, a space, and a non-ASCII character exercise the read-only URI.
    const auto first = index(scratch.root / fs::path(u8"before #\u00e9%.db"), 'a', initial_data);
    const auto second = index(scratch.root / "after.db", 'b', updated_data);
    const auto path = ArchiveHistory::default_path(second);
    CHECK(path == scratch.root / "after.db.history.db");

    std::string error;
    auto history = ArchiveHistory::open(path, error);
    CHECK(history);
    CHECK(history->revisions().empty());
    bool added = false;
    CHECK(history->record(first, baseline_at, error, &added));
    CHECK(added);
    CHECK_EQ(history->revisions().size(), 1u);
    CHECK(history->revisions()[0].baseline);
    CHECK(history->events_since(-1).empty());

    AssetAges ages;
    AssetAge age;
    CHECK_EQ(ages.size(), 0u);
    CHECK_EQ(ages.built_revision(), -1);
    CHECK(ages.build(second, history.get(), error));
    CHECK_EQ(ages.latest_revision(), 0);
    CHECK_EQ(ages.built_revision(), -1);
    CHECK(ages.bases_added_in(ages.built_revision(), true).empty());

    CHECK(history->record(second, update_at, error, &added));
    CHECK(added);
    CHECK_EQ(ages.built_revision(), -1); // The materialised result is a snapshot.
    CHECK(history->record(second, update_at + 100, error, &added));
    CHECK_FALSE(added);
    // Idempotent even for an older captured revision.
    CHECK(history->record(first, earliest_observation, error, &added));
    CHECK_FALSE(added);
    history = ArchiveHistory::open(path, error);
    CHECK(history);
    const auto revisions = history->revisions();
    CHECK_EQ(revisions.size(), 2u);
    CHECK_EQ(revisions[0].index, 0);
    CHECK_EQ(revisions[0].observed_at_utc, baseline_at);
    CHECK_EQ(revisions[1].index, 1);
    CHECK_EQ(revisions[1].observed_at_utc, update_at);
    CHECK_FALSE(revisions[1].baseline);
    check_first_diff(*history);
    CHECK(history->events_since(1).empty());

    CHECK(ages.build(second, nullptr, error));
    CHECK_EQ(ages.latest_revision(), -1);
    CHECK_EQ(ages.built_revision(), -1);
    CHECK(ages.get(4, age));
    CHECK_EQ(age.min_file_id, 55u);
    CHECK_EQ(age.first_observed_revision, -1);

    CHECK(ages.build(second, history.get(), error));
    CHECK_EQ(ages.latest_revision(), 1);
    CHECK_EQ(ages.built_revision(), 1);
    CHECK_EQ(ages.size(), 8u);
    CHECK_FALSE(ages.get(0, age));
    CHECK_FALSE(ages.get(99, age));
    CHECK(ages.get(4, age));
    CHECK_EQ(age.min_file_id, 55u);
    CHECK_EQ(age.era, 0);
    CHECK(age.evidence == AgeEvidence::LowestFileIdEstimate);
    CHECK_EQ(age.first_observed_revision, 1);
    CHECK_EQ(age.first_observed_utc, update_at);
    CHECK_EQ(age.last_changed_revision, 1);
    CHECK(ages.get(1, age)); // Its lowest alias was present at baseline.
    CHECK_EQ(age.min_file_id, 10u);
    CHECK_EQ(age.first_observed_revision, 0);
    CHECK_EQ(age.first_observed_utc, baseline_at);
    CHECK_EQ(age.last_changed_revision, 1); // Added alias 61.
    CHECK(ages.get(2, age));
    CHECK_EQ(age.last_changed_revision, 1); // PayloadChanged.
    CHECK(ages.get(3, age));
    CHECK_EQ(age.last_changed_revision, -1); // Relocation leaves payload age alone.
    CHECK(ages.get(8, age));
    CHECK_EQ(age.min_file_id, 42u); // This base's only alias retargeted here from base 4.
    CHECK_EQ(age.first_observed_revision, 0);
    CHECK_EQ(age.first_observed_utc, baseline_at);
    CHECK_EQ(age.last_changed_revision, 1);
    CHECK(ages.get(6, age));
    CHECK_EQ(age.last_changed_revision, -1); // Same tuple after a move to another base.
    CHECK(ages.bases_added_in(0, true).empty());
    CHECK(ages.bases_added_in(ages.built_revision(), false) == std::vector<uint32_t>({7, 8}));
    CHECK(ages.bases_added_in(1, true) == std::vector<uint32_t>({1, 4, 5, 7, 8}));

    const auto third = scratch.root / "third.db";
    const auto fourth = scratch.root / "fourth.db";
    const auto moved = std::string(updated_data) + "INSERT INTO entries VALUES (9,900,40,1,404);"
                                                  "UPDATE file_ids SET base_id=9 WHERE file_id=55;";
    index(third, 'c', (moved + "DELETE FROM file_ids WHERE file_id=55;").c_str());
    index(fourth, 'd', moved.c_str());
    CHECK(history->record(third, update_at + 100, error));
    CHECK(history->record(fourth, update_at + 200, error));
    CHECK(ages.build(fourth, history.get(), error));
    CHECK_EQ(ages.built_revision(), 3);
    CHECK(ages.get(9, age));
    CHECK_EQ(age.first_observed_revision, 1); // A removed and re-added ID keeps its first date.
    CHECK_EQ(age.first_observed_utc, update_at);
    CHECK_EQ(age.last_changed_revision, 3);
    CHECK(ages.bases_added_in(1, true) == std::vector<uint32_t>({1, 5, 7, 8, 9}));
    CHECK(ages.bases_added_in(3, false).empty()); // Reused base 9's tuple from revision 2.
    CHECK(ages.bases_added_in(3, true) == std::vector<uint32_t>({9}));

    CHECK(ages.build(first, history.get(), error));
    CHECK_EQ(ages.latest_revision(), 3);
    CHECK_EQ(ages.built_revision(), 0);
    CHECK(ages.get(5, age)); // This base had no aliases in the baseline.
    CHECK_EQ(age.min_file_id, 0u);
    CHECK_EQ(age.first_observed_revision, -1);
    CHECK_EQ(age.era, -1);
    CHECK(age.evidence == AgeEvidence::Unknown);
    CHECK(ages.get(4, age));
    CHECK_EQ(age.last_changed_revision, -1);
    CHECK(ages.bases_added_in(1, true).empty());
}

CM_TEST(asset_age, refuses_unverified_and_out_of_order_indexes) {
    Scratch scratch;
    const auto first = index(scratch.root / "before.db", 'a', initial_data);
    const auto earlier = index(scratch.root / "earlier.db", 'b', updated_data);
    const auto working = index(scratch.root / "working.db", 'b', initial_data, "working");
    const auto legacy = index(scratch.root / "legacy.db", 'b', initial_data, nullptr);
    const auto missing = index(scratch.root / "missing.db", 'c', initial_data);
    const auto wal = index(scratch.root / "wal.db", 'd', initial_data, "working");
    sql(missing, "DELETE FROM file_ids WHERE file_id=10");
    sql(wal, "PRAGMA journal_mode=WAL;");

    std::string error;
    CHECK_FALSE(ArchiveHistory::open(first, error)); // An index cannot be a writable history.
    auto history = ArchiveHistory::open(ArchiveHistory::default_path(first), error);
    CHECK(history);
    CHECK_FALSE(history->record(first, earliest_observation - 1, error));
    CHECK(error.find("2012-01-01 UTC") != std::string::npos);
    const auto two_days_ahead = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now() + std::chrono::days(2)).time_since_epoch().count();
    CHECK_FALSE(history->record(first, two_days_ahead, error));
    CHECK(error.find("one day in the future") != std::string::npos);
    CHECK(history->revisions().empty());
    CHECK(history->record(first, baseline_at, error));
    CHECK_FALSE(history->record(earlier, earliest_observation, error));
    CHECK(error.find("oldest first") != std::string::npos);
    CHECK_FALSE(history->record(working, update_at, error));
    CHECK(error.find("incomplete") != std::string::npos);
    CHECK_FALSE(history->record(legacy, update_at, error));
    CHECK(error.find("legacy") != std::string::npos);
    CHECK_FALSE(history->record(missing, update_at, error));
    CHECK(error.find("file ID count") != std::string::npos);
    CHECK_FALSE(history->record(wal, update_at, error));
    CHECK(error.find("WAL mode") != std::string::npos);
    CHECK_EQ(history->revisions().size(), 1u);
    CHECK(history->events_since(-1).empty());

    AssetAges ages;
    CHECK(ages.build(first, history.get(), error));
    CHECK_FALSE(ages.build(working, history.get(), error));
    CHECK_FALSE(ages.build(missing, history.get(), error));
    CHECK_FALSE(ages.build(wal, history.get(), error));
    CHECK(error.find("WAL mode") != std::string::npos);
    CHECK_FALSE(fs::exists(scratch.root / "wal.db-wal"));
    CHECK_FALSE(fs::exists(scratch.root / "wal.db-shm"));
    CHECK_EQ(ages.size(), 5u); // A failed rebuild leaves the previous result accessible.
    CHECK(ages.build(earlier, history.get(), error));
    AssetAge age;
    CHECK(ages.get(4, age));
    CHECK_EQ(age.min_file_id, 55u);
    CHECK_EQ(age.first_observed_revision, -1); // An unrecorded revision cannot imply baseline.
}

CM_TEST(asset_age, record_rolls_back_after_writing_events) {
    Scratch scratch;
    const auto first = index(scratch.root / "before.db", 'a', initial_data);
    const auto second = index(scratch.root / "after.db", 'b', updated_data);
    const auto path = ArchiveHistory::default_path(second);
    std::string error;
    auto history = ArchiveHistory::open(path, error);
    CHECK(history);
    CHECK(history->record(first, baseline_at, error));

    // Fail after the revision and events were inserted and old baseline rows
    // had been replaced or deleted. Reopening and retrying must give the same diff.
    sql(path, "CREATE TRIGGER fail_record BEFORE INSERT ON baseline_file_ids "
              "WHEN NEW.file_id=41 BEGIN SELECT RAISE(ABORT, 'injected failure'); END;");
    CHECK_FALSE(history->record(second, update_at, error));
    CHECK(error.find("injected failure") != std::string::npos);
    history = ArchiveHistory::open(path, error);
    CHECK(history);
    CHECK_EQ(history->revisions().size(), 1u);
    CHECK(history->events_since(-1).empty());
    sql(path, "DROP TRIGGER fail_record;");
    CHECK(history->record(second, update_at, error));
    check_first_diff(*history);
}

CM_TEST(asset_age, history_read_failure_keeps_eras) {
    Scratch scratch;
    const auto first = index(scratch.root / "before.db", 'a', initial_data);
    const auto second = index(scratch.root / "after.db", 'b', updated_data);
    const auto path = ArchiveHistory::default_path(second);
    std::string error;
    auto history = ArchiveHistory::open(path, error);
    CHECK(history);
    CHECK(history->record(first, baseline_at, error));
    CHECK(history->record(second, update_at, error));

    AssetAges ages;
    CHECK(ages.build(second, history.get(), error));
    CHECK(error.empty());
    CHECK_EQ(ages.built_revision(), 1);
    sql(path, "DROP TABLE file_events");
    CHECK(history->events_since(-1).empty());
    CHECK(history->events_since(-1, error).empty());
    CHECK(error.find("file_events") != std::string::npos);
    CHECK(ages.build(second, history.get(), error));
    CHECK(error.find("file_events") != std::string::npos);
    CHECK_EQ(ages.built_revision(), -1);
    AssetAge age;
    CHECK(ages.get(4, age));
    CHECK_EQ(age.era, 0);
    CHECK_EQ(age.first_observed_revision, -1);
    CHECK_EQ(age.last_changed_revision, -1);

    sql(path, "DROP TABLE revisions");
    CHECK(history->revisions().empty());
    CHECK(history->revisions(error).empty());
    CHECK(error.find("revisions") != std::string::npos);
    CHECK(ages.build(second, history.get(), error));
    CHECK(error.find("revisions") != std::string::npos);
    CHECK_EQ(ages.latest_revision(), -1);
    CHECK_EQ(ages.built_revision(), -1);
    CHECK(ages.bases_added_in(1, true).empty());
    CHECK(ages.get(4, age));
    CHECK_EQ(age.era, 0);
    CHECK_EQ(age.first_observed_revision, -1);
    CHECK_EQ(age.first_observed_utc, 0);
    CHECK_EQ(age.last_changed_revision, -1);
}
