#include "castlemist/db/index_db.h"

#include "castlemist/db/index_builder.h"

#include "sqlite3.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace castlemist::db {
namespace {

// T09b-F01 (settles T01-F08): the UI thread opens and closes the index while detached
// workers (preview extraction, character export, the animator) query it. The open
// connection is one immutable Conn held by shared_ptr: every public function takes its
// own reference at entry (current()) and works on that, so open()/close() only swap the
// global pointer; the connection itself is closed when its last user lets go, never
// under a query. SQLite is built SQLITE_THREADSAFE=1 (serialized), so concurrent queries
// on one connection are safe.
//
// The clue queries have a second connection of their own (ClueConn): they run a read
// transaction, which on a shared connection would also wrap (and end) other threads'
// statements, and they install a progress handler, which would interrupt them.
struct ClueConn {
    std::mutex m;  // one clue query at a time
    sqlite3* db = nullptr;
    ClueConn() = default;
    ClueConn(const ClueConn&) = delete;
    ClueConn& operator=(const ClueConn&) = delete;
    ~ClueConn() {
        if (db) sqlite3_close_v2(db);
    }
};

struct Conn {
    sqlite3* db = nullptr;
    std::wstring path;
    // True when the DB has the canonical `uncompressed_size` column (added to the
    // gw2index schema later); older indexes only have `size_final`, which holds the
    // same value, so queries fall back to it rather than failing.
    bool has_usize_col = false;
    GenerationInfo gen;   // the meta stamp, read once at open
    std::map<std::string, std::string> meta;  // ... and its raw values
    // An SQL condition, true while the file still holds the generation open() saw
    // (complete stamps only; "1" otherwise). See index_db.h.
    std::string guard = "1";
    size_t rows = 0;      // COUNT(*) FROM entries, at open
    uint64_t serial = 0;  // ConnectionState::connection: unique per open() in this process
    std::unique_ptr<ClueConn> clue;  // when gen.clue_tables
    Conn() = default;
    Conn(const Conn&) = delete;
    Conn& operator=(const Conn&) = delete;
    ~Conn() {
        if (db) sqlite3_close_v2(db);
    }
};

std::mutex g_mutex;                 // guards g_conn (the pointer, not the connection) and g_bound
std::shared_ptr<const Conn> g_conn;
std::string g_bound;                // the archive revision lookups must match; empty = none
std::atomic<uint64_t> g_next_serial{0};   // Conn::serial of the next open()

thread_local sqlite3* t_own = nullptr;       // OwnConnection's, for t_own_serial's index
thread_local uint64_t t_own_serial = 0;
thread_local const std::atomic<bool>* t_stop = nullptr;   // StopReads'

/// SQLite asks on the thread that reads, every few thousand steps (well under a millisecond).
void end_when_stopped(sqlite3* db) {
    sqlite3_progress_handler(db, 5000, [](void*) { return t_stop && t_stop->load() ? 1 : 0; }, nullptr);
}

std::shared_ptr<const Conn> current() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_conn;
}

bool usable(const Conn& c, const std::string& bound, std::string* why) {
    if (bound.empty()) return true;  // offline inspection
    switch (c.gen.state) {
    case IndexGeneration::Complete:
        if (c.gen.revision && c.gen.revision->to_string() == bound) return true;
        if (why) *why = "The index was built from a different revision of Gw2.dat than the one open.";
        return false;
    case IndexGeneration::Working:
        if (why) *why = "The index is an unfinished build.";
        return false;
    case IndexGeneration::Legacy:
        if (why) *why = "The index is unverified: an older castlemist built it, so neither its completeness nor "
                        "its archive can be checked.";
        return false;
    }
    return false;
}

/// The open connection when it may answer for the bound archive, with the condition its
/// statements add so that each one also checks, in its own snapshot, that the file still
/// holds that generation (review R25 H2). Unbound (offline inspection): no check.
struct Answer {
    std::shared_ptr<const Conn> c;
    bool bound = false;
    explicit operator bool() const { return c != nullptr; }
    const Conn* operator->() const { return c.get(); }
    /// What the big readers use: this thread's own connection to the same index
    /// (OwnConnection), else the shared one.
    sqlite3* handle() const { return t_own && t_own_serial == c->serial ? t_own : c->db; }
    const std::string& guard() const {
        static const std::string kAlways = "1";
        return bound ? c->guard : kAlways;
    }
};
/// @p serial nonzero: only that connection answers (query_base_ids_on).
Answer answering(uint64_t serial = 0, std::string* why = nullptr) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_conn || !usable(*g_conn, g_bound, why)) return {};
    if (serial && g_conn->serial != serial) return {};
    return {g_conn, !g_bound.empty()};
}

/// The meta value @p key as an SQL expression ('' when absent).
std::string meta_expr(const char* key) {
    char* q = sqlite3_mprintf("IFNULL((SELECT value FROM meta WHERE key=%Q),'')", key);
    std::string out = q ? q : "NULL";
    sqlite3_free(q);
    return out;
}

/// "<meta key> = <value it had at open>" for each key, ANDed.
std::string stamp_guard(const std::map<std::string, std::string>& meta, std::initializer_list<const char*> keys) {
    std::string out;
    for (const char* k : keys) {
        const auto it = meta.find(k);
        char* q = sqlite3_mprintf("%Q", it == meta.end() ? "" : it->second.c_str());
        out += (out.empty() ? "" : " AND ") + meta_expr(k) + "=" + (q ? q : "NULL");
        sqlite3_free(q);
    }
    return "(" + out + ")";
}

/// The meta table. No table at all is an old index with no stamp (an empty map); a
/// read that fails part-way is an error (review R20 #13), not a shorter stamp.
bool read_meta(sqlite3* db, std::map<std::string, std::string>& out) {
    out.clear();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT key, value FROM meta", -1, &st, nullptr) != SQLITE_OK) return true;
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        const unsigned char* k = sqlite3_column_text(st, 0);
        const unsigned char* v = sqlite3_column_text(st, 1);
        out[k ? reinterpret_cast<const char*>(k) : ""] = v ? reinterpret_cast<const char*>(v) : "";
    }
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

// Name of the decompressed-size column to read for this DB.
const char* usize_col(const Conn& c) { return c.has_usize_col ? "uncompressed_size" : "size_final"; }

bool table_has_column(sqlite3* db, const char* table, const char* column) {
    char sql[128];
    std::snprintf(sql, sizeof sql, "PRAGMA table_info(%s)", table);
    sqlite3_stmt* st = nullptr;
    bool found = false;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (!found && sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char* nm = sqlite3_column_text(st, 1); // 1 = column name
            if (nm && std::strcmp(reinterpret_cast<const char*>(nm), column) == 0) found = true;
        }
    }
    sqlite3_finalize(st);
    return found;
}

const char* col_text(sqlite3_stmt* st, int i) {
    const unsigned char* t = sqlite3_column_text(st, i);
    return t ? reinterpret_cast<const char*>(t) : "";
}

std::vector<std::string> distinct(const char* col) {
    std::vector<std::string> out;
    const auto c = answering();
    if (!c) return out;
    const std::string c_ = col;
    const std::string sql = "SELECT DISTINCT " + c_ + " FROM entries WHERE " + c_ + " IS NOT NULL AND " + c_ +
                            " != '' AND " + c.guard() + " ORDER BY " + c_;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) out.emplace_back(col_text(st, 0));
    }
    sqlite3_finalize(st);
    return out;
}

std::string utf8_of(const std::wstring& s) {
    std::string out;
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n > 0) {
        out.resize((size_t)n);
        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    }
    return out;
}

} // namespace

bool open(const std::wstring& db_path, std::string& err) {
    close();
    // sqlite3 creates a missing file, so refuse before it runs.
    if (GetFileAttributesW(db_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const std::string narrow = utf8_of(db_path);
        err = "no such file: " + narrow;
        return false;
    }
    const std::string utf8 = utf8_of(db_path);
    // Built and checked privately, then published whole: no other thread sees a half-open Conn.
    auto c = std::make_shared<Conn>();
    if (sqlite3_open_v2(utf8.c_str(), &c->db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        err = c->db ? sqlite3_errmsg(c->db) : "sqlite open failed";
        return false;
    }
    sqlite3_exec(c->db, "PRAGMA query_only=1;", nullptr, nullptr, nullptr);
    end_when_stopped(c->db);
    // sanity: the entries table must exist
    sqlite3_stmt* st = nullptr;
    bool ok = sqlite3_prepare_v2(c->db, "SELECT COUNT(*) FROM entries", -1, &st, nullptr) == SQLITE_OK;
    if (ok && sqlite3_step(st) == SQLITE_ROW) c->rows = static_cast<size_t>(sqlite3_column_int64(st, 0));
    sqlite3_finalize(st);
    if (!ok) { err = "not a gw2index database (no 'entries' table)"; return false; }
    c->path = db_path;
    c->has_usize_col = table_has_column(c->db, "entries", "uncompressed_size");
    std::map<std::string, std::string> meta;
    if (!read_meta(c->db, meta)) {
        err = std::string("cannot read the index's meta table: ") + sqlite3_errmsg(c->db);
        return false;
    }
    c->gen = classify_generation(meta);
    if (c->gen.state == IndexGeneration::Complete)
        c->guard = stamp_guard(meta, {kMetaGenerationState, kMetaArchiveRevision, kMetaGenerationId});
    // The clue queries' own connection (see Conn). Without it they answer nothing.
    if (c->gen.clue_tables) {
        auto cc = std::make_unique<ClueConn>();
        if (sqlite3_open_v2(utf8.c_str(), &cc->db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK &&
            sqlite3_exec(cc->db, "PRAGMA query_only=1;", nullptr, nullptr, nullptr) == SQLITE_OK)
            c->clue = std::move(cc);
    }
    c->meta = std::move(meta);
    c->serial = ++g_next_serial;
    std::shared_ptr<const Conn> old;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        old = std::move(g_conn);
        g_conn = std::move(c);
    }
    return true;   // `old` (another open() racing this one) is released outside the lock
}

OwnConnection::OwnConnection() {
    const auto c = current();
    if (!c || t_own) return;
    if (sqlite3_open_v2(utf8_of(c->path).c_str(), &db_, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK ||
        sqlite3_exec(db_, "PRAGMA query_only=1;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_close_v2(std::exchange(db_, nullptr));
        return;
    }
    end_when_stopped(db_);
    t_own = db_;
    t_own_serial = c->serial;
}

OwnConnection::~OwnConnection() {
    if (!db_) return;
    t_own = nullptr;
    sqlite3_close_v2(db_);
}

StopReads::StopReads(const std::atomic<bool>& stop) { t_stop = &stop; }
StopReads::~StopReads() { t_stop = nullptr; }

void close() {
    std::shared_ptr<const Conn> old;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        old = std::move(g_conn);
    }
    // Dropped here, outside the lock: the connection closes now, or when the last worker
    // still using it returns.
}

bool is_open() { return current() != nullptr; }

IndexStatus status() {
    IndexStatus st;
    std::shared_ptr<const Conn> c;
    std::string bound;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        c = g_conn;
        bound = g_bound;
    }
    if (!c) return st;
    st.open = true;
    st.generation = c->gen.state;
    st.rows = c->rows;
    if (c->gen.revision) st.revision = c->gen.revision->to_string();
    st.matched = st.generation == IndexGeneration::Complete && !bound.empty() && st.revision == bound;
    st.clue_tables = c->gen.clue_tables;
    st.clue_provenance = c->gen.clue_provenance;
    st.fact_tables = c->gen.fact_tables;
    st.texture_tables = !c->gen.texture_tables.empty();
    return st;
}

void bind_archive(const std::string& revision) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_bound = revision;
}

std::string bound_archive() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_bound;
}

bool usable_for_archive(std::string* why) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_conn) {
        if (why) *why = "No index is open.";
        return false;
    }
    return usable(*g_conn, g_bound, why);
}

ConnectionState connection_state() {
    ConnectionState s;
    std::lock_guard<std::mutex> lock(g_mutex);
    s.bound = g_bound;
    if (!g_conn) return s;
    s.connection = g_conn->serial;
    s.usable = usable(*g_conn, g_bound, nullptr);
    s.path = g_conn->path;
    if (g_conn->gen.revision) s.revision = g_conn->gen.revision->to_string();
    s.generation_id = g_conn->gen.generation_id;
    return s;
}

ChangeToken change_token(uint64_t connection) {
    ChangeToken t;
    const Answer c = connection ? answering(connection) : Answer{};
    if (!c) return t;
    // One statement, so one snapshot: the commit counter and the generation guard together.
    const std::string sql = "SELECT (SELECT data_version FROM pragma_data_version()), " + c.guard();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
        t.version = sqlite3_column_int64(st, 0);
        t.current = sqlite3_column_int(st, 1) != 0;
    }
    sqlite3_finalize(st);
    return t;
}

bool is_open_file(const std::wstring& path) {
    const auto connection = current();
    if (!connection) return false;
    HANDLE open_file = INVALID_HANDLE_VALUE;
    if (sqlite3_file_control(connection->db, "main", SQLITE_FCNTL_WIN32_GET_HANDLE, &open_file) != SQLITE_OK ||
        open_file == INVALID_HANDLE_VALUE)
        return false;

    const HANDLE target = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
    if (target == INVALID_HANDLE_VALUE) return false;
    FILE_ID_INFO opened{}, requested{};
    bool same = false;
    if (GetFileInformationByHandleEx(open_file, FileIdInfo, &opened, sizeof(opened)) &&
        GetFileInformationByHandleEx(target, FileIdInfo, &requested, sizeof(requested))) {
        const FILE_ID_128 zero{};
        if (std::memcmp(&opened.FileId, &zero, sizeof(zero)) != 0)
            same = opened.VolumeSerialNumber == requested.VolumeSerialNumber &&
                   std::memcmp(&opened.FileId, &requested.FileId, sizeof(opened.FileId)) == 0;
    } else {
        // Some file systems do not expose FileIdInfo. Compare resolved names from
        // both live handles, never the spelling originally passed to SQLite.
        const auto resolved_name = [](HANDLE file) {
            const DWORD size = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED);
            if (!size) return std::wstring{};
            std::wstring name(size, L'\0');
            const DWORD length = GetFinalPathNameByHandleW(file, name.data(), size, FILE_NAME_NORMALIZED);
            name.resize(length < size ? length : 0);
            return name;
        };
        const std::wstring opened_name = resolved_name(open_file);
        same = !opened_name.empty() && opened_name == resolved_name(target);
    }
    CloseHandle(target);
    return same;
}

std::wstring path() {
    const auto c = current();
    return c ? c->path : std::wstring();
}

std::wstring dat_path() {
    std::wstring out;
    const auto c = current();
    if (!c) return out;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c->db, "SELECT value FROM meta WHERE key='dat_path'", -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) {
        const void* w = sqlite3_column_text16(st, 0);
        if (w) out.assign(reinterpret_cast<const wchar_t*>(w));
    }
    sqlite3_finalize(st);
    return out;
}

size_t entry_count() {
    const auto c = answering();
    if (!c) return 0;
    sqlite3_stmt* st = nullptr; size_t n = 0;
    const std::string sql = "SELECT COUNT(*) FROM entries WHERE " + c.guard();
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        n = static_cast<size_t>(sqlite3_column_int64(st, 0));
    sqlite3_finalize(st);
    return n;
}

std::vector<std::string> types()      { return distinct("type"); }
std::vector<std::string> containers() { return distinct("container"); }

void load_meta_map(const std::function<void(uint32_t, const char*, const char*)>& cb) {
    const auto c = answering();
    if (!c) return;
    sqlite3_stmt* st = nullptr;
    const std::string sql = "SELECT base_id,type,container FROM entries WHERE " + c.guard();
    if (sqlite3_prepare_v2(c.handle(), sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW)
            cb(static_cast<uint32_t>(sqlite3_column_int64(st, 0)), col_text(st, 1), col_text(st, 2));
    }
    sqlite3_finalize(st);
}

ContainerTable load_containers() {
    ContainerTable t;
    t.of_.reserve(entry_count() + 2);
    std::unordered_map<std::string, uint16_t> places{{"", 1}};
    std::string name;
    load_meta_map([&](uint32_t base_id, const char*, const char* container) {
        // A damaged index can name any base id and any container: no archive has this many.
        if (base_id > 1u << 26 || t.names_.size() > 0xFFFF) return;
        name = container ? container : "";
        const auto [it, fresh] = places.try_emplace(name, static_cast<uint16_t>(t.names_.size()));
        if (fresh) t.names_.push_back(name);
        if (base_id >= t.of_.size()) t.of_.resize(size_t{base_id} + 1, 0);
        t.of_[base_id] = it->second;
    });
    return t;
}

void load_magics(const std::vector<std::string>& types,
                 const std::function<void(uint32_t, const char*, const char*)>& cb) {
    const auto c = answering();
    if (!c || types.empty()) return;
    std::string sql = "SELECT base_id,magic,type FROM entries WHERE type IN (";
    for (size_t i = 0; i < types.size(); ++i) sql += (i ? ",?" : "?");
    sql += ") AND " + c.guard() + " ORDER BY base_id";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        for (size_t i = 0; i < types.size(); ++i)
            sqlite3_bind_text(st, static_cast<int>(i) + 1, types[i].c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW)
            cb(static_cast<uint32_t>(sqlite3_column_int64(st, 0)), col_text(st, 1), col_text(st, 2));
    }
    sqlite3_finalize(st);
}

void load_size_map(const std::function<void(uint32_t, long long)>& cb) {
    const auto c = answering();
    if (!c) return;
    const std::string sql = std::string("SELECT base_id,") + usize_col(*c.c) + " FROM entries WHERE " + c.guard();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c.handle(), sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW)
            cb(static_cast<uint32_t>(sqlite3_column_int64(st, 0)), sqlite3_column_int64(st, 1));
    }
    sqlite3_finalize(st);
}

std::vector<uint32_t> packfiles_with_chunk(const std::string& fourcc, uint16_t version) {
    const auto c = answering();
    if (!c || fourcc.size() != 4) return {};
    std::vector<uint32_t> out;
    sqlite3_stmt* st = nullptr;
    const std::string sql = "SELECT DISTINCT c.base_id FROM chunks c JOIN entries e ON e.base_id = c.base_id "
                            "WHERE e.type = 'packfile' AND c.fourcc = ? AND c.version = ? AND " +
                            c.guard() + " ORDER BY c.base_id";
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, fourcc.c_str(), 4, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, version);
        while (sqlite3_step(st) == SQLITE_ROW)
            out.push_back(static_cast<uint32_t>(sqlite3_column_int64(st, 0)));
    }
    sqlite3_finalize(st);
    return out;
}

namespace {

/// A prepared statement that is finalized on every way out of its scope, a row callback
/// that throws included, so no statement (and no read transaction) outlives its loader.
class Statement {
public:
    Statement(sqlite3* db, const std::string& sql) { ok_ = sqlite3_prepare_v2(db, sql.c_str(), -1, &st_, nullptr) == SQLITE_OK; }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement() { sqlite3_finalize(st_); }
    sqlite3_stmt* get() const { return st_; }
    /// Calls @p row for each row; true only when the statement prepared and ran to its end.
    template <class Row>
    bool each(Row&& row) {
        if (!ok_) return false;
        int rc = SQLITE_ROW;
        while ((rc = sqlite3_step(st_)) == SQLITE_ROW) row(st_);
        return rc == SQLITE_DONE;
    }

private:
    sqlite3_stmt* st_ = nullptr;
    bool ok_ = false;
};

uint32_t col_u32(sqlite3_stmt* st, int i) { return static_cast<uint32_t>(sqlite3_column_int64(st, i)); }

} // namespace

bool load_catalog_entries(const std::function<void(const CatalogEntryRow&)>& cb) {
    const auto c = answering();
    if (!c) return false;  // no entries is no catalogue
    // One pass over entries in rowid (base id) order: its type, container, magic and real
    // size, and whether a model has a GEOM chunk. The subquery names no row of entries, so
    // SQLite reads the models with one once, in the chunks' own order, instead of looking up
    // each of the 200,000 models all over the file. CASE asks it for MODL rows only.
    const std::string sql = std::string("SELECT e.base_id, e.type, e.container, e.magic, e.") + usize_col(*c.c) +
                            ", CASE WHEN e.type = 'packfile' AND e.container = 'MODL' THEN e.base_id IN (SELECT k.base_id FROM "
                            "chunks k WHERE k.fourcc = 'GEOM') ELSE 0 END FROM entries e "
                            "WHERE " + c.guard() + " ORDER BY e.base_id";
    Statement st(c.handle(), sql);
    CatalogEntryRow r;
    return st.each([&](sqlite3_stmt* s) {
        r.base_id = col_u32(s, 0);
        r.type = col_text(s, 1);
        r.container = col_text(s, 2);
        r.magic = col_text(s, 3);
        r.size = sqlite3_column_int64(s, 4);
        r.geom = sqlite3_column_int(s, 5) != 0;
        cb(r);
    });
}

void load_list_columns(const std::function<void(uint32_t, const char*, const char*, long long)>& cb) {
    const auto c = answering();
    if (!c) return;
    Statement st(c.handle(), std::string("SELECT base_id,type,container,") + usize_col(*c.c) + " FROM entries WHERE " + c.guard());
    st.each([&](sqlite3_stmt* s) {
        cb(static_cast<uint32_t>(sqlite3_column_int64(s, 0)), col_text(s, 1), col_text(s, 2), sqlite3_column_int64(s, 3));
    });
}

bool load_entry_facts(const std::function<void(uint32_t, const char*, uint32_t, uint32_t)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.fact_tables) return true;
    Statement st(c->db, "SELECT base_id,kind,width,height FROM entry_facts WHERE " + c.guard() + " ORDER BY base_id");
    std::string parts;
    return st.each([&](sqlite3_stmt* s) {
        const char* kind = col_text(s, 1);
        if (const char* words = std::strchr(kind, ' ')) kind = parts.assign(kind, words).c_str();
        cb(col_u32(s, 0), kind, col_u32(s, 2), col_u32(s, 3));
    });
}

bool load_model_words(const std::function<void(uint32_t, const char*)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.fact_tables) return true;
    Statement st(c.handle(), "SELECT base_id, substr(kind, instr(kind, ' ') + 1) FROM entry_facts WHERE instr(kind, ' ') > 0 AND " +
                        c.guard() + " ORDER BY base_id");
    return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0), col_text(s, 1)); });
}

bool load_font_glyph_files(const std::function<void(uint32_t)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.fact_tables) return true;
    Statement st(c->db, "SELECT DISTINCT f.base_id FROM entry_links l JOIN file_ids f ON f.file_id = l.file_id "
                        "JOIN entries e ON e.base_id = l.base_id "
                        "WHERE e.type = 'packfile' AND e.container = 'AFNT' AND l.tag = 0 AND " + c.guard() +
                        " ORDER BY f.base_id");
    return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0)); });
}

bool load_string_languages(const std::function<void(uint32_t, int)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.fact_tables) return true;
    Statement st(c->db, "SELECT f.base_id, MIN(l.tag) - 1 FROM entry_links l JOIN file_ids f ON f.file_id = l.file_id "
                        "JOIN entries e ON e.base_id = l.base_id "
                        "WHERE e.type = 'packfile' AND e.container = 'txtm' AND l.tag > 0 AND " + c.guard() +
                        " GROUP BY f.base_id ORDER BY f.base_id");
    return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0), static_cast<int>(sqlite3_column_int64(s, 1))); });
}

bool load_model_rig_links(const std::function<void(uint32_t, uint32_t)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.fact_tables) return true;
    Statement st(c->db, "SELECT base_id,file_id FROM entry_links WHERE tag = " +
                        std::to_string(kModelRigLinkTag) + " AND " + c.guard() + " ORDER BY base_id");
    return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0), col_u32(s, 1)); });
}

bool load_texture_sizes(const std::function<void(uint32_t, uint32_t, uint32_t)>& cb) {
    const auto c = answering();
    if (!c || c->gen.texture_tables.empty()) return true;
    Statement st(c->db, "SELECT base_id,width,height FROM texture_metadata WHERE " + c.guard() + " ORDER BY base_id");
    return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0), col_u32(s, 1), col_u32(s, 2)); });
}

void load_model_asset_paths(const std::function<void(uint32_t, const char*)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables) return;
    const std::string sql = "SELECT f.base_id, m.asset_path FROM manifest_models m "
                            "JOIN file_ids f ON f.file_id = m.model_file_id "
                            "WHERE m.asset_path <> '' AND " + c.guard() +
                            " ORDER BY m.base_id, m.ordinal";
    sqlite3_stmt* st = nullptr;
    // An index from before cmaC has the original clue tables only.
    if (sqlite3_prepare_v2(c.handle(), sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW)
            cb(static_cast<uint32_t>(sqlite3_column_int64(st, 0)), col_text(st, 1));
    }
    sqlite3_finalize(st);
}

std::optional<uint32_t> model_collision_file_id(uint32_t model_file_id) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables || model_file_id == 0) return std::nullopt;
    const std::string sql = "SELECT collision_file_id FROM manifest_models WHERE model_file_id IN ("
                            "SELECT ?1 UNION SELECT alias.file_id FROM file_ids f "
                            "JOIN file_ids alias ON alias.base_id = f.base_id WHERE f.file_id = ?1) "
                            "AND collision_file_id BETWEEN 1 AND 4294967295 AND " + c.guard() +
                            " ORDER BY model_file_id <> ?1, base_id, ordinal LIMIT 1";
    sqlite3_stmt* st = nullptr;
    std::optional<uint32_t> out;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, model_file_id);
        if (sqlite3_step(st) == SQLITE_ROW) out = static_cast<uint32_t>(sqlite3_column_int64(st, 0));
    }
    sqlite3_finalize(st);
    return out;
}

std::optional<CollisionModelLink> collision_model_link(uint32_t collision_file_id) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables || collision_file_id == 0) return std::nullopt;
    const std::string sql = "SELECT model_file_id, asset_path FROM manifest_models WHERE collision_file_id IN ("
                            "SELECT ?1 UNION SELECT alias.file_id FROM file_ids f "
                            "JOIN file_ids alias ON alias.base_id = f.base_id WHERE f.file_id = ?1) "
                            "AND model_file_id BETWEEN 1 AND 4294967295 AND " + c.guard() +
                            " ORDER BY collision_file_id <> ?1, base_id, ordinal LIMIT 1";
    sqlite3_stmt* st = nullptr;
    std::optional<CollisionModelLink> out;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, collision_file_id);
        if (sqlite3_step(st) == SQLITE_ROW) {
            CollisionModelLink link;
            link.model_file_id = static_cast<uint32_t>(sqlite3_column_int64(st, 0));
            if (const unsigned char* text = sqlite3_column_text(st, 1)) link.asset_path = reinterpret_cast<const char*>(text);
            out = std::move(link);
        }
    }
    sqlite3_finalize(st);
    return out;
}

namespace {
/// @p complete (optional): the statement ran to SQLITE_DONE and every base_id was an integer
/// that fits a uint32_t (review R46c M4). Rows read before an error are still returned; a
/// base_id that does not fit is skipped, never narrowed.
std::vector<uint32_t> query_base_ids_with(const Answer& c, const std::string& type, const std::string& container,
                                          const ContentFilter& content,
                                          uint32_t id_value, bool id_by_fileid, bool id_active, int limit,
                                          bool* complete = nullptr) {
    std::vector<uint32_t> out;
    if (complete) *complete = false;
    if (!c) return out;
    std::string sql = "SELECT base_id FROM entries WHERE " + c.guard();
    if (!type.empty())      sql += " AND type=?";
    if (!container.empty()) sql += " AND container=?";
    if (!content.magics.empty()) {
        sql += " AND magic IN (";
        for (size_t i = 0; i < content.magics.size(); ++i) sql += (i ? ",?" : "?");
        sql += ")";
    }
    if (!content.require_chunk.empty())
        sql += " AND base_id IN (SELECT base_id FROM chunks WHERE fourcc=?)";
    if (!content.exclude_chunk.empty())
        sql += " AND base_id NOT IN (SELECT base_id FROM chunks WHERE fourcc=?)";
    if (id_active) {
        if (id_by_fileid) sql += " AND base_id IN (SELECT base_id FROM file_ids WHERE file_id=?)";
        else              sql += " AND base_id=?";
    }
    sql += " ORDER BY base_id LIMIT ?";

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    int p = 1;
    if (!type.empty())      sqlite3_bind_text(st, p++, type.c_str(), -1, SQLITE_TRANSIENT);
    if (!container.empty()) sqlite3_bind_text(st, p++, container.c_str(), -1, SQLITE_TRANSIENT);
    for (const std::string& m : content.magics)
        sqlite3_bind_text(st, p++, m.c_str(), -1, SQLITE_TRANSIENT);
    if (!content.require_chunk.empty())
        sqlite3_bind_text(st, p++, content.require_chunk.c_str(), -1, SQLITE_TRANSIENT);
    if (!content.exclude_chunk.empty())
        sqlite3_bind_text(st, p++, content.exclude_chunk.c_str(), -1, SQLITE_TRANSIENT);
    if (id_active)          sqlite3_bind_int64(st, p++, id_value);
    sqlite3_bind_int(st, p++, limit);
    bool fits = true;
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        const sqlite3_int64 v = sqlite3_column_int64(st, 0);
        if (sqlite3_column_type(st, 0) != SQLITE_INTEGER || v < 0 || v > sqlite3_int64(UINT32_MAX)) {
            fits = false;
            continue;
        }
        out.push_back(static_cast<uint32_t>(v));
    }
    sqlite3_finalize(st);
    if (complete) *complete = rc == SQLITE_DONE && fits;
    return out;
}
} // namespace

std::vector<uint32_t> query_base_ids(const std::string& type, const std::string& container,
                                     const ContentFilter& content,
                                     uint32_t id_value, bool id_by_fileid, bool id_active, int limit) {
    return query_base_ids_with(answering(), type, container, content, id_value, id_by_fileid, id_active, limit);
}

std::vector<uint32_t> query_base_ids(const std::string& type, const std::string& container,
                                     uint32_t id_value, bool id_by_fileid, bool id_active, int limit) {
    return query_base_ids(type, container, ContentFilter{}, id_value, id_by_fileid, id_active, limit);
}

std::vector<uint32_t> query_base_ids_on(uint64_t connection, const std::string& type, const std::string& container,
                                        int limit, bool* stale, bool* complete) {
    const Answer c = connection ? answering(connection) : Answer{};
    if (stale) *stale = !c;
    return query_base_ids_with(c, type, container, ContentFilter{}, 0, false, false, limit, complete);
}

TextureMetadata lookup_texture(uint32_t base_id) {
    TextureMetadata t;
    const auto c = answering();
    if (!c || c->gen.texture_tables.empty()) return t;
    sqlite3_stmt* st = nullptr;
    const std::string sql =
        "SELECT t.fourcc,coalesce(t.format_id,-1),t.width,t.height,t.mip_count,"
        "t.surface_bytes,t.complete,t.error,m.level,m.width,m.height,m.flags,m.surface_bytes "
        "FROM texture_metadata t LEFT JOIN texture_mips m ON m.base_id=t.base_id "
        "WHERE t.base_id=? AND " + c.guard() + " ORDER BY m.level";
    if (sqlite3_prepare_v2(c->db, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return t;
    sqlite3_bind_int64(st, 1, base_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (!t.found) {
            t.found = true;
            t.fourcc = col_text(st, 0);
            t.format_id = sqlite3_column_int(st, 1);
            t.width = sqlite3_column_int(st, 2);
            t.height = sqlite3_column_int(st, 3);
            t.mip_count = sqlite3_column_int(st, 4);
            t.surface_bytes = sqlite3_column_int64(st, 5);
            t.complete = sqlite3_column_int(st, 6) != 0;
            t.error = col_text(st, 7);
        }
        if (sqlite3_column_type(st, 8) != SQLITE_NULL)
            t.mips.push_back({sqlite3_column_int(st, 8), sqlite3_column_int(st, 9),
                              sqlite3_column_int(st, 10), static_cast<uint32_t>(sqlite3_column_int64(st, 11)),
                              sqlite3_column_int64(st, 12)});
    }
    sqlite3_finalize(st);
    return t;
}

EntryInfo lookup(uint32_t base_id) {
    EntryInfo e;
    const auto c = answering();
    if (!c) return e;
    sqlite3_stmt* st = nullptr;
    const std::string lsql = std::string("SELECT type,container,error,magic,size,size_stripped,") + usize_col(*c.c) +
                             ",comp_flag,actually_compressed FROM entries WHERE base_id=? AND " + c.guard();
    if (sqlite3_prepare_v2(c->db, lsql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, base_id);
        if (sqlite3_step(st) == SQLITE_ROW) {
            e.found = true;
            e.type = col_text(st, 0); e.container = col_text(st, 1);
            e.error = col_text(st, 2); e.magic = col_text(st, 3);
            e.size = sqlite3_column_int64(st, 4);
            e.size_stripped = sqlite3_column_int64(st, 5);
            e.size_final = sqlite3_column_int64(st, 6);
            e.comp_flag = sqlite3_column_int(st, 7);
            e.actually_compressed = sqlite3_column_int(st, 8);
        }
    }
    sqlite3_finalize(st);
    if (!e.found) return e;

    const std::string csql = "SELECT fourcc,version,struct_variant FROM chunks WHERE base_id=? AND " + c.guard() +
                             " ORDER BY seq";
    if (sqlite3_prepare_v2(c->db, csql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, base_id);
        while (sqlite3_step(st) == SQLITE_ROW) {
            char line[96];
            const char* var = col_text(st, 2);
            std::snprintf(line, sizeof line, "%s v%d%s%s", col_text(st, 0),
                          sqlite3_column_int(st, 1), var[0] ? " " : "", var);
            e.chunks.emplace_back(line);
        }
    }
    sqlite3_finalize(st);
    return e;
}


namespace {

/// A prepared statement, finalized however its scope ends (review R25 M5: a callback
/// that throws must not leak it).
class Query {
public:
    Query(sqlite3* db, const char* sql) { ok_ = sqlite3_prepare_v2(db, sql, -1, &st_, nullptr) == SQLITE_OK; }
    ~Query() { sqlite3_finalize(st_); }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    bool ok() const { return ok_; }
    /// Rebinds and restarts the statement.
    Query& reset() {
        sqlite3_reset(st_);
        sqlite3_clear_bindings(st_);
        return *this;
    }
    Query& bind(int i, int64_t v) {
        if (sqlite3_bind_int64(st_, i, v) != SQLITE_OK) ok_ = false;
        return *this;
    }
    Query& bind(int i, const std::string& v) {
        if (sqlite3_bind_text(st_, i, v.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK) ok_ = false;
        return *this;
    }
    /// SQLITE_ROW, SQLITE_DONE, or the error.
    int step() { return ok_ ? sqlite3_step(st_) : SQLITE_ERROR; }
    int64_t col(int i) const { return sqlite3_column_int64(st_, i); }

private:
    sqlite3_stmt* st_ = nullptr;
    bool ok_ = false;
};

/// The clue connection's progress handler: the caller's cancel flag and a work budget.
struct Budget {
    const std::atomic<bool>* cancel = nullptr;
    uint64_t left = 0;
    bool cancelled = false, spent = false;
};
constexpr int kProgressOps = 1000;  // VM steps between checks
int on_progress(void* p) {
    Budget& b = *static_cast<Budget*>(p);
    if (b.cancel && b.cancel->load(std::memory_order_relaxed)) {
        b.cancelled = true;
        return 1;
    }
    if (b.left < static_cast<uint64_t>(kProgressOps)) {
        b.spent = true;
        return 1;
    }
    b.left -= kProgressOps;
    return 0;
}

/// Ends the clue query: handler off, read transaction closed (a read transaction has
/// nothing to commit, so ROLLBACK and COMMIT are the same).
struct ClueSession {
    sqlite3* db;
    bool in_tx = false;
    // The first read pins the snapshot for all subsequent queries, even those with no rows.
    ClueAnswer begin(const Conn& c) {
        if (sqlite3_exec(db, "BEGIN", nullptr, nullptr, nullptr) != SQLITE_OK)
            return ClueAnswer::Failed;
        in_tx = true;
        const auto sql = "SELECT " + stamp_guard(c.meta, {kMetaGenerationState, kMetaArchiveRevision,
            kMetaGenerationId, kMetaClueTables, kMetaClueProvenance});
        Query q(db, sql.c_str());
        if (q.step() != SQLITE_ROW) return ClueAnswer::Failed;
        return q.col(0) == 1 ? ClueAnswer::Answered : ClueAnswer::Changed;
    }
    ~ClueSession() {
        if (in_tx) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        sqlite3_progress_handler(db, 0, nullptr, nullptr);
    }
};

/// A failed step: why, as the caller sees it.
struct StepError {
    int rc;
};

} // namespace

std::optional<std::vector<MaterialModel>> material_models(uint32_t material_base_id,
                                                          std::string* why) {
    if (why) why->clear();
    const auto c = answering(0, why);
    if (!material_base_id || !c || !c->gen.clue_tables ||
        clue_revision_of(c->gen.clue_provenance) < kModelMaterialClueRevision)
        return std::nullopt;
    if (why) *why = "Could not read material references from the index.";
    if (!c->clue) return std::nullopt;
    // Use the worker connection so even very common materials don't stall UI lookups.
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    const auto stamp = session.begin(*c.c);
    if (stamp != ClueAnswer::Answered) {
        if (why && stamp == ClueAnswer::Changed) *why = "The index changed. Reopen it to see models.";
        return std::nullopt;
    }
    Statement st(cc.db,
        "WITH uses AS (SELECT base_id, material_file_id, max(texture_count) AS texture_count,"
        " max(max(texture_count)) OVER (PARTITION BY base_id) AS best"
        " FROM model_materials WHERE material_file_id IN (SELECT file_id FROM file_ids WHERE base_id=?1)"
        " GROUP BY base_id, material_file_id)"
        " SELECT u.base_id, (SELECT min(file_id) FROM file_ids WHERE base_id=u.base_id) AS model_file,"
        " u.material_file_id, u.texture_count FROM uses u LEFT JOIN entry_facts e ON e.base_id=u.base_id"
        " ORDER BY (model_file IS NOT NULL AND e.kind LIKE 'g%') DESC, u.best DESC, u.base_id,"
        " u.texture_count DESC, u.material_file_id");
    if (!st.get() || sqlite3_bind_int64(st.get(), 1, material_base_id) != SQLITE_OK) return std::nullopt;
    std::vector<MaterialModel> out;
    if (!st.each([&](sqlite3_stmt* s) {
            if (!out.empty() && out.back().base_id == col_u32(s, 0))
                out.back().other_material_ids.push_back(col_u32(s, 2));
            else
                out.push_back({col_u32(s, 0), col_u32(s, 1), col_u32(s, 2), col_u32(s, 3), {}});
        }))
        return std::nullopt;
    if (why) why->clear();
    return out;
}

namespace {

uint64_t col_u64(sqlite3_stmt* st, int i) { return static_cast<uint64_t>(sqlite3_column_int64(st, i)); }

/// Runs @p body(connection) on the worker connection, in one read of the index in use.
template <class Body>
MaterialsAnswer with_materials(Body&& body) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables) return MaterialsAnswer::NoIndex;
    if (clue_revision_of(c->gen.clue_provenance) < kModelLookClueRevision) return MaterialsAnswer::OldIndex;
    if (!c->clue) return MaterialsAnswer::Failed;
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    const auto stamp = session.begin(*c.c);
    if (stamp == ClueAnswer::Changed) return MaterialsAnswer::Changed;
    if (stamp != ClueAnswer::Answered) return MaterialsAnswer::Failed;
    return body(cc.db) ? MaterialsAnswer::Ok : MaterialsAnswer::Failed;
}

// load_materials() and material_record() read the same columns.
constexpr const char* kMaterialColumns =
    "SELECT m.look, m.shader_file_id, (SELECT base_id FROM file_ids WHERE file_id=m.shader_file_id),"
    " m.texture_count, m.setting_count, m.main_texture,"
    " (SELECT count(DISTINCT base_id) FROM model_looks WHERE look=m.look) AS models";

MaterialRow material_row(sqlite3_stmt* s) {
    MaterialRow r;
    r.look = col_u64(s, 0);
    r.shader_file_id = col_u32(s, 1);
    r.shader_base_id = col_u32(s, 2);
    r.texture_count = col_u32(s, 3);
    r.setting_count = static_cast<int32_t>(sqlite3_column_int64(s, 4));
    r.main_texture = col_u32(s, 5);
    r.model_count = col_u32(s, 6);
    return r;
}

} // namespace

MaterialsAnswer materials_state() {
    const auto c = answering();
    if (!c || !c->gen.clue_tables) return MaterialsAnswer::NoIndex;
    return clue_revision_of(c->gen.clue_provenance) < kModelLookClueRevision ? MaterialsAnswer::OldIndex
                                                                             : MaterialsAnswer::Ok;
}

MaterialsAnswer count_materials(size_t& count, uint32_t shader_base_id) {
    count = 0;
    return with_materials([&](sqlite3* db) {
        std::string sql = "SELECT count(*) FROM materials";
        if (shader_base_id) sql += " WHERE shader_file_id IN (SELECT file_id FROM file_ids WHERE base_id=?1)";
        Statement st(db, sql.c_str());
        if (!st.get() || (shader_base_id && sqlite3_bind_int64(st.get(), 1, shader_base_id) != SQLITE_OK)) return false;
        return st.each([&](sqlite3_stmt* s) { count = static_cast<size_t>(sqlite3_column_int64(s, 0)); });
    });
}

MaterialsAnswer load_materials(const std::function<void(const MaterialRow&, std::span<const uint8_t>)>& cb,
                               uint32_t shader_base_id) {
    return with_materials([&](sqlite3* db) {
        std::string sql = std::string(kMaterialColumns) + ", m.data FROM materials m";
        if (shader_base_id) sql += " WHERE m.shader_file_id IN (SELECT file_id FROM file_ids WHERE base_id=?1)";
        sql += " ORDER BY models DESC, m.shader_file_id, m.main_texture, m.look";
        Statement st(db, sql.c_str());
        if (!st.get() || (shader_base_id && sqlite3_bind_int64(st.get(), 1, shader_base_id) != SQLITE_OK)) return false;
        return st.each([&](sqlite3_stmt* s) {
            const auto* bytes = static_cast<const uint8_t*>(sqlite3_column_blob(s, 7));
            const int n = sqlite3_column_bytes(s, 7);
            cb(material_row(s), {bytes, bytes && n > 0 ? static_cast<size_t>(n) : 0});
        });
    });
}

MaterialsAnswer load_material_wearers(const std::function<void(uint64_t, uint32_t)>& cb) {
    return with_materials([&](sqlite3* db) {
        Statement st(db, "SELECT DISTINCT look, base_id FROM model_looks ORDER BY look, base_id");
        return st.each([&](sqlite3_stmt* s) { cb(col_u64(s, 0), col_u32(s, 1)); });
    });
}

std::optional<MaterialRecord> material_record(uint64_t look, MaterialsAnswer* why) {
    MaterialRecord out;
    bool found = false;
    const MaterialsAnswer a = with_materials([&](sqlite3* db) {
        Statement st(db, (std::string(kMaterialColumns) + ", m.data FROM materials m WHERE m.look=?1").c_str());
        if (!st.get() || sqlite3_bind_int64(st.get(), 1, static_cast<sqlite3_int64>(look)) != SQLITE_OK) return false;
        if (!st.each([&](sqlite3_stmt* s) {
                out.row = material_row(s);
                const auto* bytes = static_cast<const uint8_t*>(sqlite3_column_blob(s, 7));
                const int n = sqlite3_column_bytes(s, 7);
                if (bytes && n > 0) out.data.assign(bytes, bytes + n);
                found = true;
            }))
            return false;
        Statement models(db,
            "SELECT l.base_id, (SELECT min(file_id) FROM file_ids WHERE base_id=l.base_id) AS model_file, min(l.slot)"
            " FROM model_looks l LEFT JOIN entry_facts e ON e.base_id=l.base_id WHERE l.look=?1"
            " GROUP BY l.base_id ORDER BY (model_file IS NOT NULL AND e.kind LIKE 'g%') DESC, l.base_id");
        if (!models.get() || sqlite3_bind_int64(models.get(), 1, static_cast<sqlite3_int64>(look)) != SQLITE_OK)
            return false;
        return models.each([&](sqlite3_stmt* s) { out.models.push_back({col_u32(s, 0), col_u32(s, 1), col_u32(s, 2)}); });
    });
    if (why) *why = a;
    if (a != MaterialsAnswer::Ok || !found) return std::nullopt;
    return out;
}

MaterialsAnswer load_model_looks(uint32_t model_base_id, const std::function<void(uint32_t, uint64_t)>& cb) {
    return with_materials([&](sqlite3* db) {
        Statement st(db, "SELECT slot, look FROM model_looks WHERE base_id=?1 ORDER BY slot");
        if (!st.get() || sqlite3_bind_int64(st.get(), 1, model_base_id) != SQLITE_OK) return false;
        return st.each([&](sqlite3_stmt* s) { cb(col_u32(s, 0), col_u64(s, 1)); });
    });
}

bool load_model_shapes(const std::function<void(uint32_t, std::span<const uint8_t>, uint32_t)>& cb) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables || clue_revision_of(c->gen.clue_provenance) < kModelShapeClueRevision) return true;
    if (!c->clue) return false;
    // The worker connection, as material_models(): a scan must not stall the window's lookups.
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    if (session.begin(*c.c) != ClueAnswer::Answered) return false;
    Statement st(cc.db, "SELECT s.base_id, s.shape, (SELECT f.base_id FROM entry_links l JOIN file_ids f ON"
                        " f.file_id = l.file_id WHERE l.base_id = s.base_id AND l.tag = " +
                        std::to_string(kModelRigLinkTag) + " LIMIT 1) FROM model_shapes s ORDER BY s.base_id");
    return st.each([&](sqlite3_stmt* s) {
        const void* bytes = sqlite3_column_blob(s, 1);
        const int n = sqlite3_column_bytes(s, 1);
        if (bytes && n > 0)
            cb(col_u32(s, 0), {static_cast<const uint8_t*>(bytes), static_cast<size_t>(n)}, col_u32(s, 2));
    });
}

namespace {

/// Runs @p sql on the worker connection, in one read of the index in use.
template <class Row>
FactsAnswer each_fact(const Answer& c, const std::string& sql, Row&& row) {
    if (!c->clue) return FactsAnswer::Failed;
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    if (session.begin(*c.c) != ClueAnswer::Answered) return FactsAnswer::Failed;
    Statement st(cc.db, sql);
    return st.each(row) ? FactsAnswer::Ok : FactsAnswer::Failed;
}

} // namespace

FactsAnswer load_model_facts(const std::function<void(uint32_t, const ModelFactsClue&, uint32_t, uint32_t)>& cb) {
    const auto c = answering();
    if (!c) return FactsAnswer::NoIndex;
    if (!c->gen.clue_tables || clue_revision_of(c->gen.clue_provenance) < kModelFactClueRevision)
        return FactsAnswer::OldIndex;
    const std::string sql =
        "SELECT e.base_id, m.meshes, m.triangles, m.vertices, m.size_x, m.size_y, m.size_z, m.glow, m.shapes,"
        " m.materials, m.clips, m.imports, m.particles, m.lights, m.streaks, m.lightning, m.bones, l.file_id,"
        " (SELECT f.base_id FROM file_ids f WHERE f.file_id = l.file_id)"
        " FROM entries e LEFT JOIN model_facts m ON m.base_id = e.base_id"
        " LEFT JOIN entry_links l ON l.base_id = e.base_id AND l.tag = " + std::to_string(kModelRigLinkTag) +
        " WHERE e.container = 'MODL' ORDER BY e.base_id";
    return each_fact(c, sql, [&](sqlite3_stmt* s) {
        const auto number = [s](int i) -> int64_t {
            return sqlite3_column_type(s, i) == SQLITE_NULL ? ModelFactsClue::kUnread : sqlite3_column_int64(s, i);
        };
        ModelFactsClue f;
        f.meshes = number(1);
        f.triangles = number(2);
        f.vertices = number(3);
        for (int k = 0; k < 3; ++k)
            if (sqlite3_column_type(s, 4 + k) != SQLITE_NULL) f.size[k] = static_cast<float>(sqlite3_column_double(s, 4 + k));
        int at = 7;
        for (int64_t* n : {&f.glow, &f.shapes, &f.materials, &f.clips, &f.imports, &f.particles, &f.lights, &f.streaks,
                           &f.lightning, &f.bones})
            *n = number(at++);
        cb(col_u32(s, 0), f, col_u32(s, 17), col_u32(s, 18));
    });
}

FactsAnswer load_picture_facts(const std::function<void(uint32_t, uint32_t, uint32_t, const std::string&)>& cb) {
    const auto c = answering();
    if (!c) return FactsAnswer::NoIndex;
    if (c->gen.texture_tables.empty() || !c->gen.fact_tables) return FactsAnswer::OldIndex;
    std::string format;
    return each_fact(c,
                     "SELECT e.base_id, e.type, t.fourcc, coalesce(t.width, f.width), coalesce(t.height, f.height)"
                     " FROM entries e LEFT JOIN texture_metadata t ON t.base_id = e.base_id"
                     " LEFT JOIN entry_facts f ON f.base_id = e.base_id"
                     " WHERE e.type IN ('texture','dds','png','jpeg','webp') ORDER BY e.base_id",
                     [&](sqlite3_stmt* s) {
                         const std::string type = col_text(s, 1);
                         format = type == "texture" ? col_text(s, 2) : type == "webp" ? "WebP" : type;
                         if (type != "texture" && type != "webp")
                             for (char& ch : format) ch = static_cast<char>(ch - 'a' + 'A');
                         cb(col_u32(s, 0), col_u32(s, 3), col_u32(s, 4), format);
                     });
}

namespace {

/// Runs @p sql, whose ?1 is a base id, for each of @p base_ids on the clue connection.
template <class Row>
bool per_base(const std::vector<uint32_t>& base_ids, const char* sql, Row&& row) {
    const auto c = answering();
    if (!c || !c->gen.clue_tables || !c->clue) return false;
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    if (session.begin(*c.c) != ClueAnswer::Answered) return false;
    Statement st(cc.db, sql);
    if (!st.get()) return false;
    for (size_t i = 0; i < base_ids.size(); ++i) {
        if (sqlite3_reset(st.get()) != SQLITE_OK || sqlite3_bind_int64(st.get(), 1, base_ids[i]) != SQLITE_OK) return false;
        if (!st.each([&](sqlite3_stmt* s) { row(i, col_u32(s, 0)); })) return false;
    }
    return true;
}

} // namespace

std::optional<std::vector<std::vector<uint32_t>>> model_texture_bases(const std::vector<uint32_t>& base_ids) {
    std::vector<std::vector<uint32_t>> out(base_ids.size());
    // A file id of no entry stands for itself, above every base id.
    if (!per_base(base_ids, "SELECT DISTINCT ifnull(f.base_id, t.texture_file_id | 2147483648) AS b FROM model_textures t "
                            "LEFT JOIN file_ids f ON f.file_id = t.texture_file_id WHERE t.base_id = ?1 ORDER BY b",
                  [&](size_t i, uint32_t v) { out[i].push_back(v); }))
        return std::nullopt;
    return out;
}

std::optional<std::vector<uint32_t>> lowest_file_ids(const std::vector<uint32_t>& base_ids) {
    std::vector<uint32_t> out(base_ids.size());
    if (!per_base(base_ids, "SELECT ifnull(min(file_id), 0) FROM file_ids WHERE base_id = ?1",
                  [&](size_t i, uint32_t v) { out[i] = v; }))
        return std::nullopt;
    return out;
}

ModelClues model_clues(uint32_t base_id, const ModelClueLimits& lim, const std::atomic<bool>* cancel) {
    ModelClues out;
    const Answer a = answering();
    if (!a || !a->gen.clue_tables || !a->clue) return out;  // NoTables
    ClueConn& cc = *a->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    Budget budget{cancel, lim.max_steps};
    ClueSession session{cc.db};
    sqlite3_progress_handler(cc.db, kProgressOps, on_progress, &budget);
    auto fail_as = [&](int rc) {
        out = ModelClues{};
        out.answer = budget.cancelled ? ClueAnswer::Cancelled : ClueAnswer::Failed;
        (void)rc;
        return out;
    };
    const auto stamp = session.begin(*a.c);
    if (stamp == ClueAnswer::Changed) {
        out.answer = stamp;
        return out;
    }
    if (stamp != ClueAnswer::Answered) return fail_as(SQLITE_ERROR);
    try {
        auto next = [&](Query& q) {  // true: a row
            const int rc = q.step();
            if (rc == SQLITE_ROW) return true;
            if (rc != SQLITE_DONE) throw StepError{rc};
            return false;
        };
        Query textures(cc.db, "SELECT t.texture_file_id, f.base_id FROM model_textures t "
                              "LEFT JOIN file_ids f ON f.file_id=t.texture_file_id "
                              "WHERE t.base_id=? ORDER BY t.texture_file_id LIMIT ?");
        Query files_of(cc.db, "SELECT file_id FROM file_ids WHERE base_id=? ORDER BY file_id LIMIT ?");
        // No ORDER BY, no DISTINCT: rows stream from the covering index and the loop stops
        // one past the cap. (model, texture) rows are distinct, so per fileId they are
        // distinct models.
        Query users_of(cc.db, "SELECT base_id FROM model_textures WHERE texture_file_id=? LIMIT ?");
        Query placed(cc.db, "SELECT base_id, placements FROM map_models WHERE model_file_id=?");
        for (Query* q : {&textures, &files_of, &users_of, &placed})
            if (!q->ok()) throw StepError{SQLITE_ERROR};

        // Rank by distinct users of the entry across its aliases. Read the model's
        // fileIds in order so the first one seen for each entry is the tie-breaker.
        std::unordered_set<uint32_t> seen;
        textures.bind(1, base_id).bind(2, lim.max_texture_rows);
        while (lim.max_textures != 0 && lim.max_models != 0 && next(textures)) {
            ++out.rows_read;
            const uint32_t fid = static_cast<uint32_t>(textures.col(0));
            const uint32_t tex = static_cast<uint32_t>(textures.col(1));
            if (tex && !seen.insert(tex).second) continue;
            // Every fileId of the texture's entry (two fileIds of one texture are one texture).
            std::vector<uint32_t> files;
            if (tex) {
                files_of.reset().bind(1, tex).bind(2, static_cast<int64_t>(lim.max_texture_files));
                while (next(files_of)) files.push_back(static_cast<uint32_t>(files_of.col(0)));
            }
            if (files.empty()) files.push_back(fid);
            std::vector<uint32_t> users;  // sorted, distinct
            bool over = false;
            for (uint32_t f : files) {
                users_of.reset().bind(1, f).bind(2, static_cast<int64_t>(lim.max_models) + 1);
                while (!over && next(users_of)) {
                    ++out.rows_read;
                    const uint32_t u = static_cast<uint32_t>(users_of.col(0));
                    const auto at = std::lower_bound(users.begin(), users.end(), u);
                    if (at == users.end() || *at != u) users.insert(at, u);
                    over = users.size() > lim.max_models;
                }
                if (over) break;
            }
            if (over || users.size() < 2) continue;
            TextureShare share;
            share.texture_file_id = fid;
            share.texture_base_id = tex;
            share.models = static_cast<uint32_t>(users.size());
            for (uint32_t u : users)
                if (u != base_id) share.others.push_back(u);
            out.shares.push_back(std::move(share));
        }
        std::sort(out.shares.begin(), out.shares.end(), [](const TextureShare& x, const TextureShare& y) {
            return x.models != y.models ? x.models < y.models : x.texture_file_id < y.texture_file_id;
        });
        if (out.shares.size() > lim.max_textures) out.shares.resize(lim.max_textures);

        // The maps placing any fileId of the model, summed per map.
        std::map<uint32_t, uint64_t> per_map;
        files_of.reset().bind(1, base_id).bind(2, static_cast<int64_t>(lim.max_texture_files));
        std::vector<uint32_t> model_files;
        while (next(files_of)) model_files.push_back(static_cast<uint32_t>(files_of.col(0)));
        size_t map_rows = 0;
        for (uint32_t f : model_files) {
            placed.reset().bind(1, f);
            while (!out.map_total_capped && next(placed)) {
                ++out.rows_read;
                if (++map_rows > lim.max_map_rows) {
                    out.map_total_capped = true;
                    break;
                }
                per_map[static_cast<uint32_t>(placed.col(0))] += static_cast<uint64_t>(std::max<int64_t>(0, placed.col(1)));
            }
            if (out.map_total_capped) break;
        }
        out.map_total = per_map.size();
        std::vector<MapPlacement> maps;
        maps.reserve(per_map.size());
        for (const auto& [map, n] : per_map)
            maps.push_back({map, static_cast<uint32_t>(std::min<uint64_t>(n, UINT32_MAX))});
        std::sort(maps.begin(), maps.end(), [](const MapPlacement& x, const MapPlacement& y) {
            return x.placements != y.placements ? x.placements > y.placements : x.map_base_id < y.map_base_id;
        });
        if (maps.size() > lim.max_maps) maps.resize(lim.max_maps);
        out.maps = std::move(maps);
    } catch (const StepError& e) {
        return fail_as(e.rc);
    } catch (const std::bad_alloc&) {
        return fail_as(SQLITE_NOMEM);
    }
    out.answer = ClueAnswer::Answered;
    return out;
}

std::vector<TextureShare> rare_texture_shares(uint32_t base_id, uint32_t max_models, size_t max_textures) {
    if (max_models == 0 || max_textures == 0) return {};
    ModelClueLimits lim;
    lim.max_models = max_models;
    lim.max_textures = max_textures;
    lim.max_maps = 0;
    ModelClues c = model_clues(base_id, lim);
    return c.answer == ClueAnswer::Answered ? std::move(c.shares) : std::vector<TextureShare>{};
}

std::vector<MapPlacement> maps_placing(uint32_t base_id, size_t max_maps, size_t* total) {
    if (total) *total = 0;
    ModelClueLimits lim;
    lim.max_textures = 0;
    lim.max_maps = max_maps;
    ModelClues c = model_clues(base_id, lim);
    if (c.answer != ClueAnswer::Answered) return {};
    if (total) *total = c.map_total;
    return std::move(c.maps);
}

std::optional<std::vector<PlacedModel>> placed_models() {
    const auto c = answering();
    if (!c || !c->gen.clue_tables || !c->clue) return std::nullopt;
    ClueConn& cc = *c->clue;
    std::lock_guard<std::mutex> lock(cc.m);
    ClueSession session{cc.db};
    if (session.begin(*c.c) != ClueAnswer::Answered) return std::nullopt;
    std::vector<PlacedModel> out;
    Statement st(cc.db, "SELECT f.base_id, min(p.model_file_id), count(DISTINCT p.base_id), sum(p.placements) AS n "
                        "FROM map_models p JOIN file_ids f ON f.file_id = p.model_file_id "
                        "GROUP BY f.base_id ORDER BY n DESC, f.base_id");
    if (!st.get()) return std::nullopt;
    if (!st.each([&](sqlite3_stmt* s) { out.push_back({col_u32(s, 0), col_u32(s, 1), col_u32(s, 2), col_u32(s, 3)}); }))
        return std::nullopt;
    return out;
}

} // namespace castlemist::db
