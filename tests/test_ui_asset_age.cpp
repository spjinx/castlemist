/// @file
/// @brief Tests for the file list's release dating (detail/asset_age_view.h and the Era /
///        First seen columns of castlemist/ui/mft_listview.h): cell text, sort order,
///        filter sets, and that a filter selects and opens nothing.
///
/// The ages come from a fake table behind an AgeLookup, never from the data layer, so these
/// tests pin the UI's rules whatever castlemist/db/asset_age.cpp computes. The background
/// job's tests use small synthetic indexes (the shape tests/test_db_asset_age.cpp writes):
/// a failure is reported, a file that is not the matched revision is never recorded, and
/// Seen follows the open index's own revision.

#include "test_framework.h"

#include "castlemist/ui/mft_listview.h"
#include "detail/asset_age_view.h"

#include <commctrl.h>
#include <windows.h>

#include <sqlite3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace mft = castlemist::mft;
namespace age = castlemist::ui::age;
using castlemist::db::AgeEvidence;
using castlemist::db::ArchiveRevision;
using castlemist::db::AssetAge;
using castlemist::db::ReleaseEra;

namespace {

const std::vector<ReleaseEra> kEras = {
    {"core", "Core era", 0},
    {"hot", "Heart of Thorns era", 0},
    {"pof", "Path of Fire era", 0},
};

constexpr int64_t kDec8 = 1796735100;   // 2026-12-08 13:05:00 UTC
constexpr int64_t kLeap = 951782400;    // 2000-02-29 00:00:00 UTC

AssetAge estimated(int era, uint32_t min_file_id) {
    AssetAge a;
    a.era = era;
    a.min_file_id = min_file_id;
    a.evidence = era >= 0 ? AgeEvidence::LowestFileIdEstimate : AgeEvidence::Unknown;
    return a;
}

AssetAge seen(int revision, int64_t utc) {
    AssetAge a;
    a.first_observed_revision = revision;
    a.first_observed_utc = utc;
    return a;
}

/// A fake AssetAges: base id -> age; bases not in the map are unknown to the index.
struct FakeAges {
    std::map<uint32_t, AssetAge> by_base;
    age::AgeLookup lookup() const {
        return [this](uint32_t base_id, AssetAge& out) {
            auto it = by_base.find(base_id);
            if (it == by_base.end()) return false;
            out = it->second;
            return true;
        };
    }
};

} // namespace

// ---- cells

CM_TEST(asset_age, era_cell_marks_the_estimate) {
    CHECK(age::era_cell(estimated(1, 500), kEras) == L"~ Heart of Thorns era");
    CHECK(age::era_is_estimate(estimated(1, 500)));
    // Stronger evidence (reserved in asset_age.h) is not an estimate: no marker, no grey.
    AssetAge dated = estimated(2, 900);
    dated.evidence = static_cast<AgeEvidence>(2);
    CHECK(age::era_cell(dated, kEras) == L"Path of Fire era");
    CHECK_FALSE(age::era_is_estimate(dated));
    // Unknown, or an era the table does not have: blank, never a wrong name.
    CHECK(age::era_cell(estimated(-1, 0), kEras).empty());
    CHECK_FALSE(age::era_is_estimate(estimated(-1, 0)));
    CHECK(age::era_cell(estimated(7, 500), kEras).empty());
    CHECK(age::era_cell(estimated(0, 1), {}).empty());
}

CM_TEST(asset_age, utc_date) {
    CHECK(age::utc_date(kDec8) == L"2026-12-08");
    CHECK(age::utc_date(kLeap) == L"2000-02-29");
    CHECK(age::utc_date(86399) == L"1970-01-01");
    CHECK(age::utc_date(0).empty());
    CHECK(age::utc_date(-5).empty());
}

CM_TEST(asset_age, first_seen_cell) {
    CHECK(age::first_seen_cell(AssetAge{}).empty());             // no history
    CHECK(age::first_seen_cell(seen(0, kDec8)) == L"baseline");  // never the baseline's date
    CHECK(age::first_seen_cell(seen(0, 0)) == L"baseline");
    CHECK(age::first_seen_cell(seen(3, kDec8)) == L"2026-12-08");
    CHECK(age::first_seen_cell(seen(3, 0)) == L"revision 3");     // a revision with no time
}

// ---- sorting

namespace {

// Base index i shows base id i + 1 (as the list's synthetic dat does).
std::vector<uint32_t> sorted_bases(const FakeAges& ages, size_t n, age::AgeColumn col, bool asc,
                                   std::vector<size_t> order = {}) {
    if (order.empty())
        for (size_t i = 0; i < n; ++i) order.push_back(i);
    age::sort_by_age(order, [](size_t i) { return static_cast<uint32_t>(i + 1); }, ages.lookup(), col, asc);
    std::vector<uint32_t> out;
    for (size_t i : order) out.push_back(static_cast<uint32_t>(i + 1));
    return out;
}

} // namespace

CM_TEST(asset_age, era_sort_by_era_then_min_file_id_unknown_last) {
    FakeAges f;
    f.by_base[1] = estimated(2, 50);
    f.by_base[2] = estimated(-1, 0);   // unknown era
    f.by_base[3] = estimated(0, 900);
    f.by_base[4] = estimated(1, 300);
    f.by_base[5] = estimated(0, 100);
    // base 6: not in the index at all
    f.by_base[7] = estimated(1, 200);
    CHECK(sorted_bases(f, 7, age::AgeColumn::Era, true) == std::vector<uint32_t>({5, 3, 7, 4, 1, 2, 6}));
    CHECK(sorted_bases(f, 7, age::AgeColumn::Era, false) == std::vector<uint32_t>({1, 4, 7, 3, 5, 2, 6}));
    // The result does not depend on the order before the sort.
    CHECK(sorted_bases(f, 7, age::AgeColumn::Era, true, {6, 5, 4, 3, 2, 1, 0}) ==
          std::vector<uint32_t>({5, 3, 7, 4, 1, 2, 6}));
    CHECK(age::era_sort_key(estimated(-1, 7)) == age::kUnknownKey);
    CHECK(age::era_sort_key(estimated(1, 7)) < age::era_sort_key(estimated(2, 1)));
}

CM_TEST(asset_age, first_seen_sort_baseline_before_dated_unknown_last) {
    FakeAges f;
    f.by_base[1] = seen(2, kDec8);
    f.by_base[2] = seen(0, kLeap);
    f.by_base[3] = AssetAge{};   // no history
    f.by_base[4] = seen(1, kLeap);
    f.by_base[5] = seen(0, kLeap);
    // base 6: not in the index
    CHECK(sorted_bases(f, 6, age::AgeColumn::FirstSeen, true) == std::vector<uint32_t>({2, 5, 4, 1, 3, 6}));
    CHECK(sorted_bases(f, 6, age::AgeColumn::FirstSeen, false) == std::vector<uint32_t>({1, 4, 2, 5, 3, 6}));
}

CM_TEST(asset_age, sort_asks_the_provider_once_per_row) {
    FakeAges f;
    for (uint32_t b = 1; b <= 1000; ++b) f.by_base[b] = estimated(static_cast<int>(b % 3), 5000 - b);
    size_t calls = 0;
    const age::AgeLookup inner = f.lookup();
    const age::AgeLookup counted = [&](uint32_t b, AssetAge& out) { ++calls; return inner(b, out); };
    std::vector<size_t> order;
    for (size_t i = 0; i < 1000; ++i) order.push_back(i);
    age::sort_by_age(order, [](size_t i) { return static_cast<uint32_t>(i + 1); }, counted, age::AgeColumn::Era, true);
    CHECK_EQ(calls, size_t(1000));
    // An empty provider leaves the order as it was.
    std::vector<size_t> same = {3, 1, 2};
    age::sort_by_age(same, [](size_t i) { return static_cast<uint32_t>(i); }, {}, age::AgeColumn::Era, true);
    CHECK(same == std::vector<size_t>({3, 1, 2}));
}

// A retail archive's row count, with a provider as cheap as the real lookup: the sort is
// one pass of lookups and one sort of a flat buffer. Only the order is asserted, not the
// time, so a slow machine does not fail it (the whole ui suite runs in ~1.5 s in debug).
CM_TEST(asset_age, sort_scales_to_a_retail_archive) {
    constexpr size_t kRows = 824000;
    std::vector<AssetAge> table(kRows + 1);
    for (size_t b = 1; b <= kRows; ++b) {
        // every 7th base unknown; eras 0..6 by a scrambled fileId
        const uint32_t fid = static_cast<uint32_t>((b * 2654435761u) % 4000000u) + 1;
        table[b] = b % 7 == 0 ? estimated(-1, 0) : estimated(static_cast<int>(fid / 600000u), fid);
    }
    const age::AgeLookup get = [&table](uint32_t base_id, AssetAge& out) {
        if (base_id == 0 || base_id >= table.size()) return false;
        out = table[base_id];
        return true;
    };
    std::vector<size_t> order(kRows);
    for (size_t i = 0; i < kRows; ++i) order[i] = i;
    age::sort_by_age(order, [](size_t i) { return static_cast<uint32_t>(i + 1); }, get, age::AgeColumn::Era, false);
    bool ok = true;
    bool in_unknown = false;
    uint64_t prev = UINT64_MAX;
    for (size_t i : order) {
        const uint64_t k = age::era_sort_key(table[i + 1]);
        if (k == age::kUnknownKey) { in_unknown = true; continue; }
        if (in_unknown || k > prev) { ok = false; break; }   // known after unknown, or not descending
        prev = k;
    }
    CHECK(ok);
    CHECK(in_unknown);
}

// ---- filters

CM_TEST(asset_age, filter_choices_map_to_values) {
    const std::vector<std::wstring> labels = age::era_filter_labels(kEras);
    CHECK_EQ(labels.size(), size_t(5));
    CHECK(labels[2] == L"~ Heart of Thorns era");   // every era is an estimate today
    CHECK_EQ(age::era_filter_value(0, kEras.size()), age::kEraAll);
    CHECK_EQ(age::era_filter_value(1, kEras.size()), 0);
    CHECK_EQ(age::era_filter_value(3, kEras.size()), 2);
    CHECK_EQ(age::era_filter_value(4, kEras.size()), age::kEraUnknown);
    CHECK_EQ(age::era_filter_value(5, kEras.size()), age::kEraAll);   // stale: filters nothing
    CHECK_EQ(age::era_filter_value(-1, kEras.size()), age::kEraAll);  // CB_ERR
    const std::vector<std::wstring> seen_labels = age::seen_filter_labels();
    CHECK_EQ(seen_labels.size(), size_t(3));
    // The closed combo can be ~150 px: short labels that differ early, not a shared long
    // prefix that clips to the same text.
    for (const std::wstring& l : seen_labels) CHECK(l.size() <= 18);
    for (size_t i = 0; i < seen_labels.size(); ++i)
        for (size_t j = i + 1; j < seen_labels.size(); ++j)
            CHECK(seen_labels[i].substr(0, 6) != seen_labels[j].substr(0, 6));
    CHECK(age::seen_filter_value(0) == age::SeenFilter::Any);
    CHECK(age::seen_filter_value(1) == age::SeenFilter::NewInLatest);
    CHECK(age::seen_filter_value(2) == age::SeenFilter::NewInLatestWithReuse);
    CHECK(age::seen_filter_value(-1) == age::SeenFilter::Any);
}

CM_TEST(asset_age, filter_sets) {
    FakeAges f;
    f.by_base[10] = estimated(0, 1);
    f.by_base[11] = estimated(1, 2);
    f.by_base[12] = estimated(-1, 0);
    f.by_base[13] = estimated(1, 3);
    // 14: not in the index -> unknown era
    const std::vector<uint32_t> rows = {14, 13, 12, 11, 10};   // list order is kept
    const std::vector<uint32_t> news = {11, 12, 14};           // ascending, as bases_added_in gives
    age::AgeFilter all;
    CHECK_FALSE(all.active());
    CHECK(age::filter_by_age(rows, all, f.lookup(), news) == rows);

    age::AgeFilter hot;
    hot.era = 1;
    CHECK(age::filter_by_age(rows, hot, f.lookup(), news) == std::vector<uint32_t>({13, 11}));
    age::AgeFilter unknown;
    unknown.era = age::kEraUnknown;
    CHECK(age::filter_by_age(rows, unknown, f.lookup(), news) == std::vector<uint32_t>({14, 12}));

    age::AgeFilter fresh;
    fresh.seen = age::SeenFilter::NewInLatest;
    CHECK(age::filter_by_age(rows, fresh, f.lookup(), news) == std::vector<uint32_t>({14, 12, 11}));
    CHECK(age::filter_by_age(rows, fresh, f.lookup(), {}).empty());   // nothing new: empty, not all

    age::AgeFilter fresh_hot = fresh;
    fresh_hot.era = 1;
    CHECK(age::filter_by_age(rows, fresh_hot, f.lookup(), news) == std::vector<uint32_t>({11}));
    age::AgeFilter none;
    none.era = 2;
    CHECK(age::filter_by_age(rows, none, f.lookup(), news).empty());
}

// Review finding: Type + "new this update" listed 143 of 511 matches, because the query
// stopped at its 300,000-row cap before the age filter ran. The cap applies after it.
CM_TEST(asset_age, age_filter_runs_before_the_row_cap) {
    constexpr uint32_t kRows = 400000;
    constexpr int kCap = 300000;
    // Bases past the cap are new; one before it too.
    std::vector<uint32_t> news = {17};
    for (uint32_t b = 300001; b <= kRows; b += 1000) news.push_back(b);
    std::vector<int> limits;
    const age::RowQuery query = [&](int limit) {
        limits.push_back(limit);
        std::vector<uint32_t> rows;
        const uint32_t n = limit < 0 ? kRows : std::min<uint32_t>(kRows, static_cast<uint32_t>(limit));
        rows.reserve(n);
        for (uint32_t b = 1; b <= n; ++b) rows.push_back(b);
        return rows;
    };
    const age::AgeLookup none = [](uint32_t, AssetAge&) { return false; };
    age::AgeFilter fresh;
    fresh.seen = age::SeenFilter::NewInLatest;
    std::vector<uint32_t> ids = age::query_then_filter_by_age(query, kCap, fresh, none, news);
    CHECK(ids == news);                                   // every match, also past row 300,000
    CHECK(limits == std::vector<int>({-1}));               // the query ran without its cap

    // No age filter: the query's own cap, as before.
    limits.clear();
    ids = age::query_then_filter_by_age(query, kCap, age::AgeFilter{}, none, news);
    CHECK_EQ(ids.size(), size_t(kCap));
    CHECK(limits == std::vector<int>({kCap}));

    // The cap still bounds what the list gets, after the filter.
    age::AgeFilter unknown;
    unknown.era = age::kEraUnknown;                         // every row: no ages
    ids = age::query_then_filter_by_age(query, kCap, unknown, none, news);
    CHECK_EQ(ids.size(), size_t(kCap));
    CHECK_EQ(ids.back(), uint32_t(kCap));
}

CM_TEST(asset_age, controls_say_why_they_are_off) {
    age::AgeControls c = age::age_controls(age::AgeState::NoIndex, -1);
    CHECK_FALSE(c.era_enabled);
    CHECK_FALSE(c.seen_enabled);
    c = age::age_controls(age::AgeState::Building, -1);
    CHECK_FALSE(c.era_enabled);
    CHECK(c.era_placeholder.find(L"working") != std::wstring::npos);
    c = age::age_controls(age::AgeState::Failed, -1);
    CHECK_FALSE(c.era_enabled);
    CHECK(c.seen_placeholder.find(L"unavailable") != std::wstring::npos);
    // Ready with no history for this index: eras work, "new this update" cannot.
    c = age::age_controls(age::AgeState::Ready, -1);
    CHECK(c.era_enabled);
    CHECK_FALSE(c.seen_enabled);
    CHECK(c.seen_placeholder.find(L"no history") != std::wstring::npos);
    // The open index is the baseline: nothing is "new" in it, whatever the history holds
    // after it (the caller passes built_revision(), not latest_revision()).
    c = age::age_controls(age::AgeState::Ready, 0);
    CHECK_FALSE(c.seen_enabled);
    CHECK(c.seen_placeholder.find(L"baseline") != std::wstring::npos);
    c = age::age_controls(age::AgeState::Ready, 1);
    CHECK(c.era_enabled);
    CHECK(c.seen_enabled);
}

// ---- info panel

CM_TEST(asset_age, details_text) {
    const std::vector<ArchiveRevision> revs = {{0, "r0", kLeap, true}, {1, "r1", kLeap + 86400, false},
                                               {2, "r2", kDec8, false}};
    AssetAge a = estimated(1, 123456);
    a.first_observed_revision = 0;
    a.first_observed_utc = kLeap;
    a.last_changed_revision = 2;
    std::wstring t = age::details_text(true, a, kEras, revs, 2, {});
    CHECK(t.find(L"Era: Heart of Thorns era (estimated from lowest fileId 123456)") != std::wstring::npos);
    CHECK(t.find(L"First seen: baseline (lowest fileId 123456") != std::wstring::npos);
    CHECK(t.find(L"2000-02-29") == std::wstring::npos);   // the baseline is not a date
    CHECK(t.find(L"Last changed: 2026-12-08 (revision 2)") != std::wstring::npos);

    a.first_observed_revision = 1;
    a.first_observed_utc = kLeap + 86400;
    a.last_changed_revision = -1;
    t = age::details_text(true, a, kEras, revs, 2, {});
    CHECK(t.find(L"First seen: 2000-03-01 (revision 1, lowest fileId 123456)") != std::wstring::npos);
    CHECK(t.find(L"Last changed: not since the baseline") != std::wstring::npos);

    // First seen follows the lowest fileId only, so Last changed is shown beside it even
    // when it is newer (another fileId of the base changed later).
    a.last_changed_revision = 2;
    t = age::details_text(true, a, kEras, revs, 2, {});
    CHECK(t.find(L"First seen: 2000-03-01") != std::wstring::npos);
    CHECK(t.find(L"Last changed: 2026-12-08 (revision 2)") != std::wstring::npos);

    // No fileId routes to the base: that is what the line says, not "no history".
    AssetAge empty = estimated(-1, 0);
    empty.first_observed_revision = -1;
    t = age::details_text(true, empty, kEras, revs, 2, {});
    CHECK(t.find(L"Era: unknown (no fileId routes to it)") != std::wstring::npos);
    CHECK(t.find(L"First seen: none (no fileId routes to it)") != std::wstring::npos);
    CHECK(t.find(L"Last changed: none (no fileId routes to it)") != std::wstring::npos);
    CHECK(t.find(L"history") == std::wstring::npos);

    // No history for this index: both unknown, and said so.
    t = age::details_text(true, estimated(0, 77), kEras, {}, -1, {});
    CHECK(t.find(L"First seen: unknown (no observation history") != std::wstring::npos);
    CHECK(t.find(L"Last changed: unknown") != std::wstring::npos);

    t = age::details_text(false, AssetAge{}, kEras, {}, -1, L"Release dating unavailable: not built.");
    CHECK(t.find(L"Release dating unavailable: not built.") != std::wstring::npos);
    CHECK(t.find(L"Era:") == std::wstring::npos);
}

// ---- the background job

// A failure is a result, not an exception, and installs nothing: whatever the data layer
// does with an index that is not there (today's placeholder says "not implemented").
CM_TEST(asset_age, job_reports_a_failure) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) /
                         ("cm_test_ui_asset_age_" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path index = dir / "missing_index.db";
    const age::AssetAgesResult r = age::run_asset_age_job(index, kDec8);
    CHECK(r.ages == nullptr);
    CHECK_FALSE(r.error.empty());
    CHECK(r.index_path == index.wstring());
    CHECK(r.new_in_built.empty());
    const std::wstring status = age::job_status_text(r);
    CHECK(status.find(L"Release dating unavailable") != std::wstring::npos);
    CHECK(status.find(L". The Era and First seen columns stay blank.") != std::wstring::npos);
    fs::remove_all(dir, ec);
}

namespace {

namespace fs = std::filesystem;

constexpr int64_t kObserved1 = 1325376000 + 100;   // after 2012-01-01, the history's floor
constexpr int64_t kObserved2 = kObserved1 + 86400;

struct JobScratch {
    fs::path root;
    JobScratch() {
        std::error_code ec;
        root = fs::temp_directory_path(ec) /
               ("cm_test_ui_asset_age_job_" + std::to_string(GetCurrentProcessId()) + "_" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root, ec);
    }
    ~JobScratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void run_sql(const fs::path& path, const std::string& commands) {
    const auto u8 = path.u8string();
    const std::string name(u8.begin(), u8.end());
    sqlite3* handle = nullptr;
    const int opened = sqlite3_open(name.c_str(), &handle);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    CHECK_EQ(opened, SQLITE_OK);
    if (sqlite3_exec(db.get(), commands.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db.get()));
}

/// A complete synthetic index at @p path (any file there is replaced), stamped
/// "cmrev1:<entries>:<file_ids>:<64 x version>"; returns that revision.
std::string write_index(const fs::path& path, char version, const char* data) {
    std::error_code ec;
    fs::remove(path, ec);
    run_sql(path, "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);"
                  "CREATE TABLE entries(base_id INTEGER PRIMARY KEY, offset INTEGER, size INTEGER,"
                  " comp_flag INTEGER, crc INTEGER);"
                  "CREATE TABLE file_ids(file_id INTEGER PRIMARY KEY, base_id INTEGER);");
    run_sql(path, data);
    const std::string digest(64, version);
    run_sql(path, "INSERT INTO meta VALUES ('schema_version', '2'), ('generation_state', 'complete');"
                  "INSERT INTO meta SELECT 'archive_revision', 'cmrev1:' ||"
                  "(SELECT count(*) FROM entries) || ':' || (SELECT count(*) FROM file_ids) || ':" +
                      digest + "';");
    // Read it back: the revision string is the builder's format, not this test's guess.
    const auto u8 = path.u8string();
    const std::string name(u8.begin(), u8.end());
    sqlite3* handle = nullptr;
    sqlite3_open_v2(name.c_str(), &handle, SQLITE_OPEN_READONLY, nullptr);
    const std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(handle, sqlite3_close);
    std::string revision;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.get(), "SELECT value FROM meta WHERE key='archive_revision'", -1, &st, nullptr) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        revision = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    CHECK(!revision.empty());
    return revision;
}

std::vector<std::string> recorded(const fs::path& index_db) {
    std::string err;
    auto h = castlemist::db::ArchiveHistory::open(castlemist::db::ArchiveHistory::default_path(index_db), err);
    std::vector<std::string> out;
    if (!h) return out;
    for (const ArchiveRevision& r : h->revisions()) out.push_back(r.revision);
    return out;
}

constexpr auto kFirst = R"sql(
    INSERT INTO entries VALUES (1,100,10,0,101), (2,200,20,0,202), (3,300,30,0,303);
    INSERT INTO file_ids VALUES (10,1), (20,2), (30,3);
)sql";
// One more base with a new fileId (40 -> 4), and fileId 20 now points at new bytes.
constexpr auto kSecond = R"sql(
    INSERT INTO entries VALUES (1,100,10,0,101), (2,200,21,0,212), (3,300,30,0,303), (4,400,40,0,404);
    INSERT INTO file_ids VALUES (10,1), (20,2), (30,3), (40,4);
)sql";

} // namespace

// Review finding: the UI matched one index, the file at its path was replaced while the job
// waited, and the job recorded the replacement. The job is given the revision the UI
// matched and the data layer checks it on the snapshot it records: a different file is
// neither recorded nor installed.
CM_TEST(asset_age, job_refuses_a_file_that_is_not_the_matched_revision) {
    JobScratch scratch;
    const fs::path index = scratch.root / "index.db";
    const std::string rev_a = write_index(index, 'a', kFirst);
    age::AssetAgesResult r = age::run_asset_age_job(index, kObserved1, rev_a);
    CHECK(r.ages != nullptr);
    CHECK_EQ(r.built_revision, 0);
    CHECK(recorded(index) == std::vector<std::string>({rev_a}));

    // Replaced at the same path; the UI still expects A.
    const std::string rev_b = write_index(index, 'b', kSecond);
    CHECK(rev_b != rev_a);
    r = age::run_asset_age_job(index, kObserved2, rev_a);
    CHECK(r.ages == nullptr);                     // nothing to install
    CHECK_FALSE(r.history_error.empty());
    CHECK_FALSE(r.error.empty());
    CHECK(recorded(index) == std::vector<std::string>({rev_a}));   // B never entered the history

    // Matched to B, it is recorded as the next revision and its new base is "new".
    r = age::run_asset_age_job(index, kObserved2, rev_b);
    CHECK(r.ages != nullptr);
    CHECK(r.history_error.empty());
    CHECK(recorded(index) == std::vector<std::string>({rev_a, rev_b}));
    CHECK_EQ(r.built_revision, 1);
    CHECK(std::binary_search(r.new_in_built.begin(), r.new_in_built.end(), uint32_t(4)));
    CHECK(age::age_controls(age::AgeState::Ready, r.built_revision).seen_enabled);
}

// Review finding: an older index enabled Seen from latest_revision() and answered it with
// the newest update's bases. Seen follows the open index's own revision (built_revision).
CM_TEST(asset_age, seen_follows_the_open_index_revision) {
    JobScratch scratch;
    const fs::path index = scratch.root / "index.db";
    const std::string rev_a = write_index(index, 'a', kFirst);
    CHECK(age::run_asset_age_job(index, kObserved1, rev_a).ages != nullptr);
    const std::string rev_b = write_index(index, 'b', kSecond);
    CHECK(age::run_asset_age_job(index, kObserved2, rev_b).ages != nullptr);

    // The older index again: the history holds two revisions, this index is the first.
    CHECK(write_index(index, 'a', kFirst) == rev_a);
    const age::AssetAgesResult r = age::run_asset_age_job(index, kObserved2 + 60, rev_a);
    CHECK(r.ages != nullptr);
    CHECK_EQ(r.ages->latest_revision(), 1);
    CHECK_EQ(r.built_revision, 0);
    CHECK_EQ(r.revisions.size(), size_t(2));
    CHECK(r.new_in_built.empty());                 // not revision 1's bases
    CHECK(r.new_in_built_reuse.empty());
    const age::AgeControls c = age::age_controls(age::AgeState::Ready, r.built_revision);
    CHECK(c.era_enabled);
    CHECK_FALSE(c.seen_enabled);
    CHECK(c.seen_placeholder.find(L"baseline") != std::wstring::npos);
    CHECK(age::job_status_text(r).find(L"baseline") != std::wstring::npos);
}

// Cancelled before it starts (the window is closing, or an index is being published over
// the file): it opens nothing, not even the history beside the index.
CM_TEST(asset_age, job_cancelled_opens_nothing) {
    JobScratch scratch;
    const fs::path index = scratch.root / "index.db";
    const std::string rev_a = write_index(index, 'a', kFirst);
    std::atomic<bool> cancel{true};
    const age::AssetAgesResult r = age::run_asset_age_job(index, kObserved1, rev_a, &cancel);
    CHECK(r.cancelled);
    CHECK(r.ages == nullptr);
    std::error_code ec;
    CHECK_FALSE(fs::exists(castlemist::db::ArchiveHistory::default_path(index), ec));
}

// The publish gate: a reader waits while a publish holds it, the publisher waits for the
// readers inside, and both waits give up on their cancel flag.
CM_TEST(asset_age, file_gate_keeps_readers_off_a_publish) {
    age::FileGate gate;
    std::atomic<bool> no{false}, yes{true};
    CHECK(gate.enter_reader(no));
    CHECK_EQ(gate.readers(), 1);
    gate.begin_publish();
    CHECK_FALSE(gate.wait_no_readers(nullptr, 60));   // the reader is still inside
    CHECK_FALSE(gate.wait_no_readers(&yes, 5000));    // cancelled: returns at once
    gate.leave_reader();
    CHECK(gate.wait_no_readers(nullptr, 1000));

    // A reader arriving during the publish waits for its end.
    std::atomic<bool> entered{false};
    std::thread reader([&] {
        if (gate.enter_reader(no)) {
            entered.store(true);
            gate.leave_reader();
        }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK_FALSE(entered.load());
    gate.end_publish();
    reader.join();
    CHECK(entered.load());
    CHECK_FALSE(gate.publishing());

    // ... unless it is cancelled first.
    gate.begin_publish();
    CHECK_FALSE(gate.enter_reader(yes));
    CHECK_EQ(gate.readers(), 0);
    gate.end_publish();
    gate.end_publish();                                // idempotent
}

// ---- the list's columns

namespace {

HWND g_age_list = nullptr;

LRESULT CALLBACK age_parent_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NOTIFY && g_age_list != nullptr) {
        NMHDR* n = reinterpret_cast<NMHDR*>(l);
        if (n->hwndFrom == g_age_list) return mft::handle_notify(g_age_list, n);
    }
    return DefWindowProcW(h, m, w, l);
}

/// A file list of @p n entries (row r shows base id r + 1) on a hidden window.
struct AgeList {
    Gw2Dat dat;
    HWND parent = nullptr;
    std::vector<uint32_t> opened;
    explicit AgeList(uint32_t n) {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSW wc{};
        wc.lpfnWndProc = age_parent_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_mft_age_list";
        RegisterClassW(&wc);
        parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 600, 300, nullptr, nullptr, wc.hInstance,
                                 nullptr);
        if (parent == nullptr) SKIP_NO_DEVICE("no window");
        g_age_list = mft::create(parent, wc.hInstance, 1);
        CHECK(g_age_list != nullptr);
        dat.mft_data_list.resize(n);
        for (uint32_t b = 1; b <= n; ++b) dat.mft_base_id_data_list.push_back({{b + 1000}, b});
        mft::set_selection_callback(g_age_list, [this](uint32_t mft_index) { opened.push_back(mft_index); });
        mft::set_source(g_age_list, dat);
    }
    ~AgeList() {
        if (parent) DestroyWindow(parent);
        g_age_list = nullptr;
    }
    std::wstring text(int row, int col) const {
        wchar_t buf[128] = L"";
        ListView_GetItemText(g_age_list, row, col, buf, 128);
        return buf;
    }
    void click_header(int col) {
        NMLISTVIEW nm{};
        nm.hdr.hwndFrom = g_age_list;
        nm.hdr.code = LVN_COLUMNCLICK;
        nm.iItem = -1;
        nm.iSubItem = col;
        mft::handle_notify(g_age_list, &nm.hdr);
    }
    int rows() const { return ListView_GetItemCount(g_age_list); }
    int selected() const {
        return static_cast<int>(SendMessageW(g_age_list, LVM_GETNEXTITEM, WPARAM(-1), LVNI_SELECTED));
    }
};

constexpr int kColBase = 1, kColEra = 10, kColFirstSeen = 11;

} // namespace

// The real release_eras() is the data layer's, so the Era cell is only checked for being
// blank where it must be; its text is era_cell's, tested above.
CM_TEST(asset_age, list_columns_and_sorting) {
    AgeList l(6);
    CHECK(l.text(0, kColEra).empty());          // no provider: blank
    CHECK(l.text(0, kColFirstSeen).empty());
    FakeAges f;
    f.by_base[1] = seen(2, kDec8);
    f.by_base[2] = seen(0, kLeap);
    f.by_base[3] = AssetAge{};
    f.by_base[4] = seen(1, kLeap);
    f.by_base[5] = seen(0, kLeap);
    for (auto& [b, a] : f.by_base) a.era = -1;
    mft::set_age_provider(g_age_list, f.lookup());
    CHECK(l.text(1, kColFirstSeen) == L"baseline");
    CHECK(l.text(0, kColFirstSeen) == L"2026-12-08");
    CHECK(l.text(2, kColFirstSeen).empty());    // no history
    CHECK(l.text(5, kColFirstSeen).empty());    // not in the index
    CHECK(l.text(0, kColEra).empty());          // unknown era

    l.opened.clear();
    l.click_header(kColFirstSeen);
    std::vector<std::wstring> bases;
    for (int r = 0; r < l.rows(); ++r) bases.push_back(l.text(r, kColBase));
    CHECK(bases == std::vector<std::wstring>({L"2", L"5", L"4", L"1", L"3", L"6"}));
    l.click_header(kColFirstSeen);              // descending; unknown rows stay last
    bases.clear();
    for (int r = 0; r < l.rows(); ++r) bases.push_back(l.text(r, kColBase));
    CHECK(bases == std::vector<std::wstring>({L"1", L"4", L"2", L"5", L"3", L"6"}));
    CHECK(l.opened.empty());                    // sorting opens nothing

    mft::set_age_provider(g_age_list, {});      // cleared: blank again
    CHECK(l.text(0, kColFirstSeen).empty());
}

// The Era / Seen filters reach the list through set_filter, which must select and open
// nothing (a search never loads an entry by itself) -- also when the filter leaves no row.
CM_TEST(asset_age, filtering_selects_and_opens_nothing) {
    AgeList l(20);
    mft::select_row(g_age_list, 4);             // the row the user had open
    l.opened.clear();
    FakeAges f;
    for (uint32_t b = 1; b <= 20; ++b) f.by_base[b] = estimated(static_cast<int>(b % 3), b);
    std::vector<uint32_t> every;
    for (uint32_t b = 1; b <= 20; ++b) every.push_back(b);
    age::AgeFilter hot;
    hot.era = 1;
    std::vector<uint32_t> ids = age::filter_by_age(every, hot, f.lookup(), {});
    CHECK_EQ(ids.size(), size_t(7));            // 1, 4, 7, ..., 19
    mft::set_filter(g_age_list, ids);
    CHECK_EQ(l.rows(), 7);
    CHECK(l.opened.empty());
    CHECK_EQ(l.selected(), -1);
    // A filter that matches nothing shows nothing (file_ops.cpp passes the UINT32_MAX
    // sentinel, since an empty vector means "show all").
    age::AgeFilter fresh;
    fresh.seen = age::SeenFilter::NewInLatest;
    ids = age::filter_by_age(every, fresh, f.lookup(), {});
    CHECK(ids.empty());
    ids.push_back(UINT32_MAX);
    mft::set_filter(g_age_list, ids);
    CHECK_EQ(l.rows(), 0);
    CHECK(l.opened.empty());
    CHECK_EQ(l.selected(), -1);
}
