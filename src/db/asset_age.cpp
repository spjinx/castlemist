#include "castlemist/db/asset_age.h"

#include "castlemist/db/archive_identity.h"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace castlemist::db {
namespace {

// Midpoints (rounded up) between each older era's 75th and newer era's 25th
// percentile of model_lo in release-dating/weapon_anchors.tsv. The research's
// leave-one-set-out version scored 92.7% era accuracy across 4,166 weapon skins
// (Spearman 0.9944, 0.28% cross-era reversals). Accuracy on arbitrary assets is unmeasured.
constexpr std::array<uint32_t, 6> era_thresholds{
    1001877, 1784502, 2492379, 3073801, 3369251, 3669835,
};

namespace fs = std::filesystem;

std::string utf8(const std::u8string& path) {
    return {path.begin(), path.end()};
}

std::string read_only_uri(const fs::path& path) {
    std::string uri = "file:";
    const auto absolute = utf8(fs::absolute(path).generic_u8string());
    if (absolute.starts_with("//")) uri += "//"; // Empty URI authority for a UNC path.
    for (unsigned char c : absolute) {
        // Keep the drive and path separators, but encode URI punctuation and UTF-8 bytes.
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '/' || c == ':' || c == '.' || c == '_' || c == '-') {
            uri += static_cast<char>(c);
        } else {
            constexpr char hex[] = "0123456789ABCDEF";
            uri += '%';
            uri += hex[c >> 4];
            uri += hex[c & 15];
        }
    }
    return uri + "?mode=ro";
}

void check_index_journal(const fs::path& path) {
    // Published indexes use a rollback journal. Inspect the header before opening
    // a working index so SQLite cannot create WAL sidecars next to it.
    std::ifstream file(path, std::ios::binary);
    std::array<char, 20> header{};
    if (file.read(header.data(), header.size()) &&
        std::string_view(header.data(), 16) == std::string_view("SQLite format 3\0", 16) &&
        (header[18] == 2 || header[19] == 2)) {
        throw std::runtime_error("index is in WAL mode; use a self-contained published index");
    }
}

class Connection {
public:
    Connection(const fs::path& path, int flags) {
        if (path.empty()) throw std::runtime_error("SQLite database path is empty");
        sqlite3* handle = nullptr;
        const int rc = sqlite3_open_v2(utf8(path.u8string()).c_str(), &handle, flags, nullptr);
        db_.reset(handle);
        check(rc, "open database");
        check(sqlite3_busy_timeout(get(), 10000), "set busy timeout");
    }

    sqlite3* get() const { return db_.get(); }

    void check(int rc, const char* operation) const {
        if (rc == SQLITE_OK) return;
        const char* detail = get() ? sqlite3_errmsg(get()) : sqlite3_errstr(rc);
        throw std::runtime_error(std::string(operation) + ": " + detail);
    }

    void exec(const char* sql, const char* operation) const {
        check(sqlite3_exec(get(), sql, nullptr, nullptr, nullptr), operation);
    }

private:
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db_{nullptr, sqlite3_close};
};

class Statement {
public:
    Statement(const Connection& db, const char* sql) : db_(db) {
        db.check(sqlite3_prepare_v2(db.get(), sql, -1, &stmt_, nullptr), "prepare history query");
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement() { sqlite3_finalize(stmt_); }

    void bind(int i, int64_t value) {
        db_.check(sqlite3_bind_int64(stmt_, i, value), "bind integer");
    }
    void bind(int i, const std::string& value) {
        db_.check(sqlite3_bind_text(stmt_, i, value.c_str(), -1, SQLITE_TRANSIENT), "bind text");
    }
    bool row() {
        const auto rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) return true;
        if (rc != SQLITE_DONE) db_.check(rc, "run history query");
        return false;
    }
    void run() {
        if (row()) throw std::runtime_error("unexpected row from history write");
    }

    int64_t integer(int i) const { return sqlite3_column_int64(stmt_, i); }
    std::string text(int i) const {
        const auto* value = sqlite3_column_text(stmt_, i);
        return value ? reinterpret_cast<const char*>(value) : "";
    }

private:
    const Connection& db_;
    sqlite3_stmt* stmt_ = nullptr;
};

class Transaction {
public:
    Transaction(const Connection& db, const char* begin) : db_(db) {
        db.exec(begin, "begin history transaction");
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction() {
        if (!committed_) sqlite3_exec(db_.get(), "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        db_.exec("COMMIT", "commit history transaction");
        committed_ = true;
    }

private:
    const Connection& db_;
    bool committed_ = false;
};

ArchiveIdentity complete_revision(const Connection& db, const char* sql) {
    Statement stmt(db, sql);
    std::map<std::string, std::string> meta;
    while (stmt.row()) meta.emplace(stmt.text(0), stmt.text(1));
    const auto generation = classify_generation(meta);
    if (generation.state == IndexGeneration::Legacy)
        throw std::runtime_error("legacy index has no verified archive revision; use a complete generation");
    if (generation.state != IndexGeneration::Complete)
        throw std::runtime_error("index is incomplete or has no valid archive revision");
    return *generation.revision;
}

// The caller matched the index to an archive revision; the file it reads now must still
// be that one (a file replaced at the same path is another generation).
void check_expected_revision(const ArchiveIdentity& identity, const std::string& expected) {
    if (expected.empty()) return;
    const auto want = ArchiveIdentity::parse(expected);
    if (!want || !(*want == identity))
        throw std::runtime_error("the index file is no longer the archive revision it was matched to");
}

void check_entry_count(const Connection& db, const ArchiveIdentity& identity, const char* sql) {
    Statement stmt(db, sql);
    stmt.row();
    if (identity.entries > std::numeric_limits<uint32_t>::max() ||
        std::cmp_not_equal(stmt.integer(0), identity.entries) || stmt.integer(1) != 1 ||
        std::cmp_not_equal(stmt.integer(2), identity.entries)) {
        throw std::runtime_error("incomplete index: MFT rows do not match archive revision");
    }
}

constexpr int history_application_id = 0x434D4853; // CMHS

bool has_history_schema(const Connection& db) {
    Statement application(db, "PRAGMA application_id");
    application.row();
    const auto id = application.integer(0);
    if (id == 0) return false;
    if (id != history_application_id) throw std::runtime_error("database is not an archive history store");
    Statement version(db, "PRAGMA user_version");
    version.row();
    if (version.integer(0) != 1) throw std::runtime_error("unsupported archive history schema");
    return true;
}

void init_history(const Connection& db) {
    // Opening an established store must work while another connection is recording.
    if (!has_history_schema(db)) {
        Transaction tx(db, "BEGIN IMMEDIATE");
        if (!has_history_schema(db)) {
            Statement tables(db, "SELECT 1 FROM sqlite_schema LIMIT 1");
            if (tables.row()) throw std::runtime_error("database is not an archive history store");
            db.exec(R"sql(
            PRAGMA application_id = 0x434D4853;
            PRAGMA user_version = 1;
            CREATE TABLE revisions (
                revision_index INTEGER PRIMARY KEY,
                archive_revision TEXT NOT NULL UNIQUE,
                observed_at_utc INTEGER NOT NULL
            );
            CREATE TABLE file_events (
                revision_index INTEGER NOT NULL,
                file_id INTEGER NOT NULL,
                kind INTEGER NOT NULL,
                prev_base_id INTEGER NOT NULL,
                new_base_id INTEGER NOT NULL,
                suspected_reuse INTEGER NOT NULL,
                PRIMARY KEY (revision_index, file_id)
            ) WITHOUT ROWID;
            CREATE TABLE baseline_entries (
                base_id INTEGER PRIMARY KEY,
                size INTEGER NOT NULL,
                crc INTEGER NOT NULL,
                comp_flag INTEGER NOT NULL,
                offset INTEGER NOT NULL
            );
            CREATE TABLE baseline_file_ids (
                file_id INTEGER PRIMARY KEY,
                base_id INTEGER NOT NULL
            );
            )sql", "initialize archive history schema");
        }
        tx.commit();
    }
    Statement wal(db, "PRAGMA main.journal_mode=WAL");
    if (!wal.row() || wal.text(0) != "wal")
        throw std::runtime_error("could not enable WAL for archive history");
}

void append_events(const Connection& db, int revision) {
    // Compare all canonical routes, including a route whose MFT row is missing.
    // IS/IS NOT compare missing rows null-safely. A known payload can match any
    // preceding MFT row, including one with no file IDs routed to it.
    Statement append(db, R"sql(
        WITH changes AS (
            SELECT n.file_id,
                   CASE WHEN o.file_id IS NULL THEN 1
                        WHEN (x.size, x.crc, x.comp_flag) IS (y.size, y.crc, y.comp_flag) THEN 5
                        WHEN o.base_id IS NOT n.base_id THEN 3
                        ELSE 4 END AS kind,
                   coalesce(o.base_id, 0) AS prev_base_id, n.base_id AS new_base_id,
                   y.size, y.crc, y.comp_flag
            FROM archive.file_ids n
            LEFT JOIN baseline_file_ids o USING (file_id)
            LEFT JOIN baseline_entries x ON x.base_id = o.base_id
            LEFT JOIN archive.entries y ON y.base_id = n.base_id
            WHERE o.file_id IS NULL OR o.base_id IS NOT n.base_id
               OR (x.size, x.crc, x.comp_flag, x.offset) IS NOT
                  (y.size, y.crc, y.comp_flag, y.offset)
        )
        INSERT INTO file_events
        SELECT ?1, file_id, kind, prev_base_id, new_base_id,
               CASE WHEN kind IN (1, 3) AND size IS NOT NULL
                     AND (size, crc, comp_flag) IN (SELECT size, crc, comp_flag FROM baseline_entries)
                    THEN 1 ELSE 0 END
        FROM changes
        UNION ALL
        SELECT ?1, o.file_id, 2, o.base_id, 0, 0
        FROM baseline_file_ids o
        LEFT JOIN archive.file_ids n USING (file_id)
        WHERE n.file_id IS NULL
    )sql");
    append.bind(1, revision);
    append.run();
}

class SqliteArchiveHistory final : public ArchiveHistory {
public:
    explicit SqliteArchiveHistory(fs::path path) : path_(std::move(path)) {}

    bool record(const fs::path& index_db, int64_t observed_at_utc,
                std::string& error, bool* added, const std::string& expected_revision) override {
        using namespace std::chrono;
        error.clear();
        if (added) *added = false;
        try {
            constexpr auto earliest = sys_days{year{2012} / 1 / 1}.time_since_epoch();
            if (seconds(observed_at_utc) < earliest)
                throw std::runtime_error("observation time must be on or after 2012-01-01 UTC");
            const auto latest = floor<seconds>(system_clock::now()).time_since_epoch() + days(1);
            if (seconds(observed_at_utc) > latest)
                throw std::runtime_error("observation time must be no more than one day in the future");
            if (index_db.empty()) throw std::runtime_error("index database path is empty");
            check_index_journal(index_db);
            Connection db(path_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_URI);
            // A private SQLite connection holds the same source snapshot from
            // validation through copying. Only the history database can be written.
            {
                Statement attach(db, "ATTACH DATABASE ? AS archive");
                attach.bind(1, read_only_uri(index_db));
                attach.run();
            }
            Transaction tx(db, "BEGIN IMMEDIATE");
            const auto identity = complete_revision(db, "SELECT key, value FROM archive.meta");
            check_expected_revision(identity, expected_revision);
            const auto revision = identity.to_string();
            check_entry_count(db, identity,
                              "SELECT count(*), min(base_id), max(base_id) FROM archive.entries");
            {
                Statement count(db, "SELECT count(*) FROM archive.file_ids");
                count.row();
                if (std::cmp_not_equal(count.integer(0), identity.file_ids))
                    throw std::runtime_error("incomplete index: file ID count does not match archive revision");
            }
            {
                Statement seen(db, "SELECT 1 FROM revisions WHERE archive_revision = ?");
                seen.bind(1, revision);
                if (seen.row()) return true;
            }

            int next = 0;
            {
                Statement last(db, "SELECT revision_index, observed_at_utc FROM revisions "
                                   "ORDER BY revision_index DESC LIMIT 1");
                if (last.row()) {
                    if (observed_at_utc < last.integer(1))
                        throw std::runtime_error("observation predates the latest revision; record oldest first");
                    if (last.integer(0) == std::numeric_limits<int>::max())
                        throw std::runtime_error("too many archive revisions");
                    next = static_cast<int>(last.integer(0)) + 1;
                }
            }
            Statement add(db, "INSERT INTO revisions VALUES (?, ?, ?)");
            add.bind(1, next);
            add.bind(2, revision);
            add.bind(3, observed_at_utc);
            add.run();
            if (next > 0) append_events(db, next);
            db.exec(R"sql(
                DELETE FROM baseline_entries;
                INSERT INTO baseline_entries
                    SELECT base_id, size, crc, comp_flag, offset
                    FROM archive.entries ORDER BY base_id;
                DELETE FROM baseline_file_ids;
                INSERT INTO baseline_file_ids
                    SELECT file_id, base_id FROM archive.file_ids ORDER BY file_id;
            )sql", "replace archive history baseline");
            tx.commit();
            if (added) *added = true;
            return true;
        } catch (const std::exception& ex) {
            error = ex.what();
            return false;
        }
    }

    std::vector<ArchiveRevision> revisions(std::string& error) const override {
        error.clear();
        try {
            Connection db(path_, SQLITE_OPEN_READONLY);
            Statement stmt(db, "SELECT revision_index, archive_revision, observed_at_utc "
                               "FROM revisions ORDER BY revision_index");
            std::vector<ArchiveRevision> result;
            while (stmt.row()) {
                const auto index = stmt.integer(0);
                if (std::cmp_not_equal(index, result.size()) || index > std::numeric_limits<int>::max())
                    throw std::runtime_error("archive history has an invalid revision index");
                result.push_back({static_cast<int>(index), stmt.text(1), stmt.integer(2), index == 0});
            }
            return result;
        } catch (const std::exception& ex) {
            error = ex.what();
            return {};
        }
    }

    std::vector<FileEvent> events_since(int after_revision, std::string& error) const override {
        error.clear();
        try {
            Connection db(path_, SQLITE_OPEN_READONLY);
            Statement stmt(db, "SELECT file_id, kind, revision_index, prev_base_id, new_base_id, suspected_reuse "
                               "FROM file_events WHERE revision_index > ? ORDER BY revision_index, file_id");
            stmt.bind(1, after_revision);
            std::vector<FileEvent> result;
            while (stmt.row()) {
                const auto revision = stmt.integer(2);
                if (revision <= 0 || revision > std::numeric_limits<int>::max())
                    throw std::runtime_error("archive history has an invalid event revision index");
                result.push_back({static_cast<uint32_t>(stmt.integer(0)),
                                  static_cast<FileEventKind>(stmt.integer(1)),
                                  static_cast<int>(revision),
                                  static_cast<uint32_t>(stmt.integer(3)),
                                  static_cast<uint32_t>(stmt.integer(4)), stmt.integer(5) != 0});
            }
            return result;
        } catch (const std::exception& ex) {
            error = ex.what();
            return {};
        }
    }

private:
    fs::path path_;
};

} // namespace

const std::vector<ReleaseEra>& release_eras() {
    static const std::vector<ReleaseEra> eras{
        {"core", "Core era", 1346112000},
        {"hot", "Heart of Thorns era", 1445558400},
        {"pof", "Path of Fire era", 1506038400},
        {"eod", "End of Dragons era", 1646006400},
        {"soto", "Secrets of the Obscure era", 1692662400},
        {"jw", "Janthir Wilds era", 1724112000},
        {"voe", "Visions of Eternity era", 1761609600},
    };
    return eras;
}

int era_of_min_file_id(uint32_t min_file_id) {
    if (!min_file_id) return -1;
    return static_cast<int>(std::upper_bound(era_thresholds.begin(), era_thresholds.end(), min_file_id)
                            - era_thresholds.begin());
}

std::unique_ptr<ArchiveHistory> ArchiveHistory::open(const fs::path& path, std::string& error) {
    error.clear();
    try {
        if (path.empty()) throw std::runtime_error("archive history path is empty");
        const auto absolute = fs::absolute(path);
        Connection db(absolute, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        init_history(db);
        return std::make_unique<SqliteArchiveHistory>(absolute);
    } catch (const std::exception& ex) {
        error = ex.what();
        return nullptr;
    }
}

fs::path ArchiveHistory::default_path(const fs::path& index_db_path) {
    fs::path p = index_db_path;
    p += ".history.db";
    return p;
}

struct AssetAges::Impl {
    // Published MFT rows have contiguous, 1-based base IDs. Keep only per-row
    // values that cannot be derived cheaply at lookup time.
    struct Base {
        uint32_t min_file_id = 0;
        int first_observed = -1;
        int last_changed = -1;
    };
    struct AddedBase {
        uint32_t base_id;
        bool reuse;
    };

    std::vector<Base> bases;
    std::vector<ArchiveRevision> revisions;
    std::vector<std::vector<AddedBase>> added;
    int built_revision = -1;
};

AssetAges::AssetAges() = default;
AssetAges::~AssetAges() = default;
AssetAges::AssetAges(AssetAges&&) noexcept = default;
AssetAges& AssetAges::operator=(AssetAges&&) noexcept = default;

bool AssetAges::build(const fs::path& index_db, const ArchiveHistory* history, std::string& error,
                      const std::string& expected_revision) {
    error.clear();
    try {
        check_index_journal(index_db);
        Connection db(index_db, SQLITE_OPEN_READONLY);
        Transaction tx(db, "BEGIN");
        const auto identity = complete_revision(db, "SELECT key, value FROM main.meta");
        check_expected_revision(identity, expected_revision);
        check_entry_count(db, identity,
                          "SELECT count(*), min(base_id), max(base_id) FROM main.entries");

        auto next = std::make_unique<Impl>();
        next->bases.resize(static_cast<size_t>(identity.entries) + 1);
        std::vector<FileEvent> events;
        if (history) {
            next->revisions = history->revisions(error);
            const auto observed = std::ranges::find(next->revisions, identity.to_string(),
                                                   &ArchiveRevision::revision);
            // Baseline presence can be inferred only for a recorded generation.
            // If displaying an older recorded index, use observations up through it.
            if (observed != next->revisions.end()) {
                next->built_revision = observed->index;
                if (next->built_revision > 0) events = history->events_since(-1, error);
            }
            if (!error.empty()) {
                error = "read archive history: " + error;
                next->revisions.clear();
                next->built_revision = -1;
            } else if (next->built_revision >= 0) {
                const int built_revision = next->built_revision;
                next->added.resize(static_cast<size_t>(built_revision) + 1);
                // A recording may have committed since the separate revisions read.
                std::erase_if(events, [=](const FileEvent& e) { return e.revision > built_revision; });
                std::ranges::sort(events, [](const FileEvent& a, const FileEvent& b) {
                    return std::pair(a.file_id, a.revision) < std::pair(b.file_id, b.revision);
                });
            }
        }

        uint64_t route_count = 0;
        auto event = events.begin();
        Statement routes(db, "SELECT file_id, base_id FROM main.file_ids ORDER BY file_id");
        while (routes.row()) {
            ++route_count;
            const auto file_id = routes.integer(0);
            const auto base_id = routes.integer(1);
            if (file_id <= 0 || base_id <= 0 || std::cmp_greater_equal(base_id, next->bases.size()))
                continue;
            auto& base = next->bases[static_cast<size_t>(base_id)];
            while (event != events.end() && event->file_id < file_id) ++event;

            if (base.min_file_id == 0) {
                base.min_file_id = static_cast<uint32_t>(file_id);
                if (next->built_revision >= 0) {
                    base.first_observed = event != events.end() && event->file_id == file_id &&
                                                  event->kind == FileEventKind::Added
                                              ? event->revision : 0;
                }
            }
            for (; event != events.end() && event->file_id == file_id; ++event) {
                switch (event->kind) {
                case FileEventKind::Added:
                case FileEventKind::Retargeted:
                    next->added[event->revision].push_back({static_cast<uint32_t>(base_id),
                                                           event->suspected_reuse});
                    [[fallthrough]];
                case FileEventKind::PayloadChanged:
                    base.last_changed = std::max(base.last_changed, event->revision);
                    break;
                default:
                    break;
                }
            }
        }
        if (route_count != identity.file_ids)
            throw std::runtime_error("incomplete index: file ID count does not match archive revision");
        tx.commit();
        for (auto& revision : next->added) {
            // When aliases disagree on reuse, keep the non-reused event for the base.
            std::ranges::sort(revision, [](const Impl::AddedBase& a, const Impl::AddedBase& b) {
                return std::pair(a.base_id, a.reuse) < std::pair(b.base_id, b.reuse);
            });
            revision.erase(std::unique(revision.begin(), revision.end(),
                                       [](const Impl::AddedBase& a, const Impl::AddedBase& b) {
                                           return a.base_id == b.base_id;
                                       }), revision.end());
        }
        impl_ = std::move(next);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool AssetAges::get(uint32_t base_id, AssetAge& out) const {
    if (!impl_ || base_id == 0 || base_id >= impl_->bases.size()) return false;
    const auto& base = impl_->bases[base_id];
    out = {};
    out.min_file_id = base.min_file_id;
    out.era = era_of_min_file_id(base.min_file_id);
    if (out.era >= 0) out.evidence = AgeEvidence::LowestFileIdEstimate;
    out.first_observed_revision = base.first_observed;
    if (base.first_observed >= 0)
        out.first_observed_utc = impl_->revisions[base.first_observed].observed_at_utc;
    out.last_changed_revision = base.last_changed;
    return true;
}

std::vector<uint32_t> AssetAges::bases_added_in(int revision, bool include_reuse) const {
    std::vector<uint32_t> bases;
    if (!impl_ || revision < 0 || static_cast<size_t>(revision) >= impl_->added.size()) return bases;
    for (const auto& entry : impl_->added[revision]) {
        if (include_reuse || !entry.reuse) bases.push_back(entry.base_id);
    }
    return bases;
}

int AssetAges::latest_revision() const {
    return impl_ && !impl_->revisions.empty() ? impl_->revisions.back().index : -1;
}

int AssetAges::built_revision() const {
    return impl_ ? impl_->built_revision : -1;
}

size_t AssetAges::size() const {
    return impl_ ? impl_->bases.size() - 1 : 0;
}

} // namespace castlemist::db
