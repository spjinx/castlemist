#include "castlemist/db/asset_age.h"

#include "castlemist/db/archive_identity.h"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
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
    void bind_blob(int i, const std::string& bytes) {
        db_.check(sqlite3_bind_blob64(stmt_, i, bytes.data(), bytes.size(), SQLITE_STATIC), "bind bytes");
    }
    void reset() { sqlite3_reset(stmt_); }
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
    std::string bytes(int i) const {
        const auto* data = static_cast<const char*>(sqlite3_column_blob(stmt_, i));
        return data ? std::string(data, static_cast<size_t>(sqlite3_column_bytes(stmt_, i))) : std::string();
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

// The tables of what changed (init_history's later additions) are all there.
bool has_change_tables(const Connection& db) {
    Statement tables(db, "SELECT count(*) FROM main.sqlite_schema WHERE type = 'table' AND name IN "
                         "('fact_types', 'baseline_facts', 'change_facts', 'content_revisions', 'content_events', "
                         "'content_baseline')");
    return tables.row() && tables.integer(0) == 6;
}

void add_change_tables(const Connection& db);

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
    // Without them (a full disk, a read-only file) the history still dates files as it did
    // before; only What's new cannot be read. The next open tries again.
    try {
        if (!has_change_tables(db)) add_change_tables(db);
    } catch (const std::exception&) {
    }
    Statement wal(db, "PRAGMA main.journal_mode=WAL");
    if (!wal.row() || wal.text(0) != "wal")
        throw std::runtime_error("could not enable WAL for archive history");
}

// Later additions. A Castlemist from before them neither reads nor clears these, so each
// names the revision it belongs to and is ignored when that is not the one asked for.
void add_change_tables(const Connection& db) {
    Transaction tx(db, "BEGIN IMMEDIATE");
    db.exec(R"sql(
        CREATE TABLE IF NOT EXISTS fact_types (id INTEGER PRIMARY KEY, text TEXT NOT NULL UNIQUE);
        CREATE TABLE IF NOT EXISTS baseline_facts (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            revision_index INTEGER NOT NULL,
            parser TEXT NOT NULL,
            data BLOB NOT NULL
        );
        CREATE TABLE IF NOT EXISTS change_facts (
            revision_index INTEGER NOT NULL,
            file_id INTEGER NOT NULL,
            old_type INTEGER, new_type INTEGER,
            old_size INTEGER, new_size INTEGER,
            old_offset INTEGER, old_stored INTEGER, old_crc INTEGER, old_flag INTEGER,
            base_alive INTEGER NOT NULL,
            PRIMARY KEY (revision_index, file_id)
        ) WITHOUT ROWID;
        CREATE TABLE IF NOT EXISTS content_revisions (
            id INTEGER PRIMARY KEY,
            archive_revision TEXT NOT NULL UNIQUE,
            since TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS content_events (
            content_revision INTEGER NOT NULL,
            type INTEGER NOT NULL,
            id INTEGER NOT NULL,
            kind INTEGER NOT NULL,
            now BLOB NOT NULL,
            before BLOB NOT NULL,
            PRIMARY KEY (content_revision, type, id)
        ) WITHOUT ROWID;
        CREATE TABLE IF NOT EXISTS content_baseline (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            content_revision INTEGER NOT NULL,
            reader INTEGER NOT NULL,
            data BLOB NOT NULL
        );
    )sql", "add the history tables for what changed");
    tx.commit();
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
                   y.size, y.crc, y.comp_flag, y.offset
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
               CASE WHEN kind NOT IN (1, 3) OR size IS NULL THEN 0
                    WHEN crc = ?2 THEN EXISTS (
                        SELECT 1 FROM baseline_entries b WHERE b.base_id = new_base_id
                         AND (b.size, b.crc, b.comp_flag, b.offset) IS
                             (changes.size, changes.crc, changes.comp_flag, changes.offset))
                    ELSE (size, crc, comp_flag) IN (SELECT size, crc, comp_flag FROM baseline_entries)
                    END
        FROM changes
        UNION ALL
        SELECT ?1, o.file_id, 2, o.base_id, 0, 0
        FROM baseline_file_ids o
        LEFT JOIN archive.file_ids n USING (file_id)
        WHERE n.file_id IS NULL
    )sql");
    append.bind(1, revision);
    append.bind(2, kOneBlockCrc);
    append.run();
}

// ---- what each file was (baseline_facts, change_facts)

// One entry of baseline_facts.data, by base id from 1: its place in fact_types and its size.
constexpr size_t kFactBytes = 6;

class FactTypes {
public:
    explicit FactTypes(const Connection& db) : db_(db) {
        Statement all(db, "SELECT id, text FROM fact_types");
        while (all.row()) ids_.emplace(all.text(1), static_cast<uint16_t>(all.integer(0)));
    }
    // "type|container|magic"; 0 when the entry has no type.
    uint16_t id(const Statement& row, int first) {
        text_ = row.text(first);
        if (text_.empty()) return 0;
        for (int i = 1; i < 3; ++i) (text_ += '|') += row.text(first + i);
        const auto it = ids_.find(text_);
        if (it != ids_.end()) return it->second;
        const size_t next = ids_.size() + 1;
        if (next > std::numeric_limits<uint16_t>::max()) return 0;
        Statement add(db_, "INSERT INTO fact_types VALUES (?, ?)");
        add.bind(1, static_cast<int64_t>(next));
        add.bind(2, text_);
        add.run();
        ids_.emplace(text_, static_cast<uint16_t>(next));
        return static_cast<uint16_t>(next);
    }

private:
    const Connection& db_;
    std::unordered_map<std::string, uint16_t> ids_;
    std::string text_;
};

bool archive_has_facts(const Connection& db) {
    Statement columns(db, "SELECT count(*) FROM pragma_table_info('entries', 'archive') "
                          "WHERE name IN ('type', 'container', 'magic', 'uncompressed_size')");
    return columns.row() && columns.integer(0) == 4;
}

std::string archive_parser(const Connection& db) {
    Statement parser(db, "SELECT value FROM archive.meta WHERE key = 'parser_version'");
    return parser.row() ? parser.text(0) : std::string();
}

void write_baseline_facts(const Connection& db, FactTypes& types, int revision, uint64_t entries) {
    std::string data(static_cast<size_t>(entries) * kFactBytes, '\0');
    Statement rows(db, "SELECT base_id, type, container, magic, uncompressed_size FROM archive.entries");
    while (rows.row()) {
        const auto base = static_cast<uint64_t>(rows.integer(0));
        if (base == 0 || base > entries) continue;
        const uint16_t type = types.id(rows, 1);
        const auto size = static_cast<uint32_t>(
            std::clamp<int64_t>(rows.integer(4), 0, std::numeric_limits<uint32_t>::max()));
        char* at = data.data() + (base - 1) * kFactBytes;
        std::memcpy(at, &type, 2);
        std::memcpy(at + 2, &size, 4);
    }
    Statement put(db, "INSERT OR REPLACE INTO baseline_facts VALUES (1, ?, ?, ?)");
    put.bind(1, revision);
    put.bind(2, archive_parser(db));
    put.bind_blob(3, data);
    put.run();
}

// Before the baseline is replaced: both sides of the events append_events() just wrote.
void append_facts(const Connection& db, FactTypes& types, int revision) {
    std::string old_facts;
    {
        Statement facts(db, "SELECT data FROM baseline_facts WHERE revision_index = ?");
        facts.bind(1, revision - 1);
        if (facts.row()) old_facts = facts.bytes(0);
    }
    // An old entry none of whose ids lead on to a changed one: gone, unless an id stayed.
    std::unordered_set<uint32_t> removed_ids, removed, followed, added;
    {
        Statement rows(db, "SELECT file_id, kind, prev_base_id, new_base_id FROM file_events "
                           "WHERE revision_index = ?");
        rows.bind(1, revision);
        while (rows.row()) {
            const auto base = static_cast<uint32_t>(rows.integer(2));
            if (rows.integer(1) == 1) {
                added.insert(static_cast<uint32_t>(rows.integer(3)));
            } else if (rows.integer(1) == 2) {
                removed.insert(base);
                removed_ids.insert(static_cast<uint32_t>(rows.integer(0)));
            } else {
                followed.insert(base);
            }
        }
    }
    std::unordered_set<uint32_t> alive;
    if (std::ranges::any_of(removed, [&](uint32_t b) { return !followed.contains(b); })) {
        Statement ids(db, "SELECT file_id, base_id FROM baseline_file_ids");
        while (ids.row()) {
            const auto base = static_cast<uint32_t>(ids.integer(1));
            if (removed.contains(base) && !removed_ids.contains(static_cast<uint32_t>(ids.integer(0))))
                alive.insert(base);
        }
    }

    Statement add(db, "INSERT OR REPLACE INTO change_facts VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    Statement rows(db, R"sql(
        SELECT e.file_id, e.kind, e.prev_base_id, o.offset, o.size, o.crc, o.comp_flag,
               n.type, n.container, n.magic, n.uncompressed_size, e.new_base_id
        FROM file_events e
        LEFT JOIN baseline_entries o ON o.base_id = e.prev_base_id
        LEFT JOIN archive.entries n ON n.base_id = e.new_base_id
        WHERE e.revision_index = ?
    )sql");
    rows.bind(1, revision);
    while (rows.row()) {
        const auto kind = static_cast<FileEventKind>(rows.integer(1));
        const auto prev = static_cast<uint32_t>(rows.integer(2));
        // A file that only moved is not shown (whats_new.h), and one patch can move them all.
        if (kind == FileEventKind::Relocated && !added.contains(static_cast<uint32_t>(rows.integer(11)))) continue;
        uint16_t old_type = 0;
        uint32_t old_size = 0;
        if (prev != 0 && static_cast<uint64_t>(prev) * kFactBytes <= old_facts.size()) {
            const char* at = old_facts.data() + static_cast<size_t>(prev - 1) * kFactBytes;
            std::memcpy(&old_type, at, 2);
            std::memcpy(&old_size, at + 2, 4);
        }
        add.reset();
        add.bind(1, revision);
        add.bind(2, rows.integer(0));
        add.bind(3, old_type);
        add.bind(4, types.id(rows, 7));
        add.bind(5, old_size);
        add.bind(6, rows.integer(10));
        for (int i = 0; i < 4; ++i) add.bind(7 + i, rows.integer(3 + i));
        add.bind(11, kind == FileEventKind::Removed && alive.contains(prev) ? 1 : 0);
        add.run();
    }
}

// The newest revision was recorded by a Castlemist that kept no facts, or its index was read
// again by a newer parser: what the index still says is added. The old side stays unknown.
void repair_latest(const Connection& db, int revision, uint64_t entries) {
    {
        Statement have(db, "SELECT parser FROM baseline_facts WHERE revision_index = ?");
        have.bind(1, revision);
        if (have.row() && have.text(0) == archive_parser(db)) return;
    }
    FactTypes types(db);
    write_baseline_facts(db, types, revision, entries);
    Statement reuse(db, R"sql(
        UPDATE file_events SET suspected_reuse = 0
        WHERE revision_index = ?1 AND suspected_reuse <> 0
          AND NOT EXISTS (SELECT 1 FROM change_facts f WHERE f.revision_index = ?1 AND f.file_id = file_events.file_id)
          AND (SELECT crc FROM archive.entries n WHERE n.base_id = new_base_id) = ?2
    )sql");
    reuse.bind(1, revision);
    reuse.bind(2, kOneBlockCrc);
    reuse.run();
    Statement rows(db, R"sql(
        SELECT e.file_id, n.type, n.container, n.magic, n.uncompressed_size
        FROM file_events e JOIN archive.entries n ON n.base_id = e.new_base_id
        WHERE e.revision_index = ?1 AND e.kind IN (1, 3, 4)
          AND NOT EXISTS (SELECT 1 FROM change_facts f WHERE f.revision_index = ?1 AND f.file_id = e.file_id)
    )sql");
    rows.bind(1, revision);
    Statement add(db, "INSERT INTO change_facts VALUES (?, ?, 0, ?, 0, ?, 0, 0, 0, 0, 0)");
    while (rows.row()) {
        add.reset();
        add.bind(1, revision);
        add.bind(2, rows.integer(0));
        add.bind(3, types.id(rows, 1));
        add.bind(4, rows.integer(4));
        add.run();
    }
}

// ---- items and skins

void put_row(std::string& out, const ContentRow& r) {
    const auto put = [&](const auto& v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(r.type);
    put(r.id);
    put(r.files);
    const auto length = static_cast<uint16_t>(std::min<size_t>(r.name.size(), 1000));
    put(length);
    out.append(r.name, 0, length);
}

// Moves @p at past one row. A cut-off store is an error, not a shorter list.
ContentRow take_row(const std::string& in, size_t& at) {
    const auto take = [&](void* to, size_t n) {
        if (in.size() - at < n) throw std::runtime_error("archive history has a damaged content snapshot");
        std::memcpy(to, in.data() + at, n);
        at += n;
    };
    ContentRow r;
    uint16_t length = 0;
    take(&r.type, sizeof r.type);
    take(&r.id, sizeof r.id);
    take(r.files.data(), sizeof r.files);
    take(&length, sizeof length);
    r.name.resize(length);
    take(r.name.data(), length);
    return r;
}

std::pair<uint32_t, uint32_t> content_key(const ContentRow& r) { return {r.type, r.id}; }

std::vector<ContentEvent> compare_content(std::vector<ContentRow>& before, std::vector<ContentRow>& now) {
    std::vector<ContentEvent> out;
    auto a = before.begin();
    auto b = now.begin();
    while (a != before.end() || b != now.end()) {
        ContentEvent e;
        if (a == before.end() || (b != now.end() && content_key(*b) < content_key(*a))) {
            e.now = std::move(*b++);
        } else if (b == now.end() || content_key(*a) < content_key(*b)) {
            e.kind = FileEventKind::Removed;
            e.before = std::move(*a++);
        } else {
            // A name that came or went is the game locking its text, not a new name.
            const bool renamed = a->name != b->name && !a->name.empty() && !b->name.empty();
            const bool same = !renamed && a->files == b->files;
            e.kind = FileEventKind::PayloadChanged;
            e.before = std::move(*a++);
            e.now = std::move(*b++);
            if (same) continue;
        }
        out.push_back(std::move(e));
    }
    return out;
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
                if (seen.row()) {
                    Statement latest(db, "SELECT revision_index, archive_revision FROM revisions "
                                         "ORDER BY revision_index DESC LIMIT 1");
                    if (latest.row() && latest.text(1) == revision && archive_has_facts(db) &&
                        has_change_tables(db)) {
                        repair_latest(db, static_cast<int>(latest.integer(0)), identity.entries);
                        tx.commit();
                    }
                    return true;
                }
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
            const bool facts = archive_has_facts(db) && has_change_tables(db);
            if (next > 0) append_events(db, next);
            if (facts) {
                FactTypes types(db);
                if (next > 0) append_facts(db, types, next);
                write_baseline_facts(db, types, next, identity.entries);
            }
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

    std::vector<ChangeFacts> facts_of(int revision, std::string& error) const override {
        error.clear();
        try {
            Connection db(path_, SQLITE_OPEN_READONLY);
            Statement stmt(db, R"sql(
                SELECT f.file_id, coalesce(o.text, ''), coalesce(n.text, ''), f.old_size, f.new_size,
                       f.old_offset, f.old_stored, f.old_crc, f.old_flag, f.base_alive
                FROM change_facts f
                LEFT JOIN fact_types o ON o.id = f.old_type
                LEFT JOIN fact_types n ON n.id = f.new_type
                WHERE f.revision_index = ? ORDER BY f.file_id
            )sql");
            stmt.bind(1, revision);
            std::vector<ChangeFacts> out;
            while (stmt.row()) {
                ChangeFacts f;
                f.file_id = static_cast<uint32_t>(stmt.integer(0));
                f.old_type = stmt.text(1);
                f.new_type = stmt.text(2);
                f.old_size = static_cast<uint64_t>(stmt.integer(3));
                f.new_size = static_cast<uint64_t>(stmt.integer(4));
                f.old_offset = static_cast<uint64_t>(stmt.integer(5));
                f.old_stored = static_cast<uint32_t>(stmt.integer(6));
                f.old_crc = static_cast<uint32_t>(stmt.integer(7));
                f.old_flag = static_cast<uint16_t>(stmt.integer(8));
                f.base_alive = stmt.integer(9) != 0;
                out.push_back(std::move(f));
            }
            return out;
        } catch (const std::exception& ex) {
            error = ex.what();
            return {};
        }
    }

    bool record_content(ContentSnapshot snapshot, std::string& error) override {
        error.clear();
        try {
            if (!ArchiveIdentity::parse(snapshot.revision))
                throw std::runtime_error("the content list does not say which game version it is of");
            if (snapshot.rows.empty()) throw std::runtime_error("the content list is empty");
            auto& rows = snapshot.rows;
            std::ranges::sort(rows, {}, content_key);
            rows.erase(std::ranges::unique(rows, {}, content_key).begin(), rows.end());

            Connection db(path_, SQLITE_OPEN_READWRITE);
            Transaction tx(db, "BEGIN IMMEDIATE");
            int64_t last = 0, reader = 0;
            std::string last_revision, data;
            {
                Statement base(db, "SELECT b.content_revision, b.reader, r.archive_revision, b.data "
                                   "FROM content_baseline b JOIN content_revisions r ON r.id = b.content_revision");
                if (base.row()) {
                    last = base.integer(0);
                    reader = base.integer(1);
                    last_revision = base.text(2);
                    data = base.bytes(3);
                }
            }
            const bool same_reader = last != 0 && reader == snapshot.reader;
            if (snapshot.revision == last_revision && same_reader) return true;
            if (snapshot.revision != last_revision) {
                Statement seen(db, "SELECT 1 FROM content_revisions WHERE archive_revision = ?");
                seen.bind(1, snapshot.revision);
                if (seen.row()) return true;  // an older game version was opened again
            }

            std::string packed;
            packed.reserve(rows.size() * 48);
            for (const ContentRow& r : rows) put_row(packed, r);
            int64_t id = last;
            if (snapshot.revision != last_revision) {
                std::vector<ContentEvent> events;
                if (same_reader) {
                    std::vector<ContentRow> before;
                    for (size_t at = 0; at < data.size();) before.push_back(take_row(data, at));
                    if (rows.size() < before.size() / 2)
                        throw std::runtime_error("the content list is less than half as long as the last one");
                    events = compare_content(before, rows);
                }
                Statement add(db, "INSERT INTO content_revisions(archive_revision, since) VALUES (?, ?)");
                add.bind(1, snapshot.revision);
                add.bind(2, same_reader ? last_revision : std::string());
                add.run();
                id = sqlite3_last_insert_rowid(db.get());
                Statement put(db, "INSERT INTO content_events VALUES (?, ?, ?, ?, ?, ?)");
                for (const ContentEvent& e : events) {
                    const ContentRow& r = e.kind == FileEventKind::Removed ? e.before : e.now;
                    std::string now, before;
                    put_row(now, e.now);
                    put_row(before, e.before);
                    put.reset();
                    put.bind(1, id);
                    put.bind(2, r.type);
                    put.bind(3, r.id);
                    put.bind(4, static_cast<int64_t>(e.kind));
                    put.bind_blob(5, now);
                    put.bind_blob(6, before);
                    put.run();
                }
            }
            Statement base(db, "INSERT OR REPLACE INTO content_baseline VALUES (1, ?, ?, ?)");
            base.bind(1, id);
            base.bind(2, snapshot.reader);
            base.bind_blob(3, packed);
            base.run();
            tx.commit();
            return true;
        } catch (const std::exception& ex) {
            error = ex.what();
            return false;
        }
    }

    std::string content_revision(std::string& error) const override {
        error.clear();
        try {
            Connection db(path_, SQLITE_OPEN_READONLY);
            Statement stmt(db, "SELECT r.archive_revision FROM content_baseline b "
                               "JOIN content_revisions r ON r.id = b.content_revision");
            return stmt.row() ? stmt.text(0) : std::string();
        } catch (const std::exception& ex) {
            error = ex.what();
            return {};
        }
    }

    ContentChanges content_changes(const std::string& archive_revision, std::string& error) const override {
        error.clear();
        try {
            Connection db(path_, SQLITE_OPEN_READONLY);
            Statement rev(db, "SELECT id, since FROM content_revisions WHERE archive_revision = ?");
            rev.bind(1, archive_revision);
            ContentChanges out;
            if (!rev.row()) return out;
            out.recorded = true;
            out.since = rev.text(1);
            out.compared = !out.since.empty();
            Statement stmt(db, "SELECT kind, now, before FROM content_events WHERE content_revision = ? "
                               "ORDER BY type, id");
            stmt.bind(1, rev.integer(0));
            while (stmt.row()) {
                size_t now = 0, before = 0;
                out.events.push_back({static_cast<FileEventKind>(stmt.integer(0)), take_row(stmt.bytes(1), now),
                                      take_row(stmt.bytes(2), before)});
            }
            return out;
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

std::string index_archive_revision(const fs::path& index_db, std::string& error) {
    error.clear();
    try {
        check_index_journal(index_db);
        Connection db(index_db, SQLITE_OPEN_READONLY);
        return complete_revision(db, "SELECT key, value FROM main.meta").to_string();
    } catch (const std::exception& ex) {
        error = ex.what();
        return {};
    }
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
