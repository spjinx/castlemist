/// @file
/// @brief SQLite with its errors as exceptions, for the stores beside the index (asset_age.cpp, map_note_store.cpp).
///
/// @warning Not a public header -- internal to `src/db/`.
#pragma once

#include "castlemist/db/archive_identity.h"

#include <sqlite3.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace castlemist::db::lite {

namespace fs = std::filesystem;

inline std::string utf8(const std::u8string& path) {
    return {path.begin(), path.end()};
}

inline std::string read_only_uri(const fs::path& path) {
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

inline void check_index_journal(const fs::path& path) {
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
        db.check(sqlite3_prepare_v2(db.get(), sql, -1, &stmt_, nullptr), "prepare query");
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
        if (rc != SQLITE_DONE) db_.check(rc, "run query");
        return false;
    }
    void run() {
        if (row()) throw std::runtime_error("unexpected row from a write");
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
        db.exec(begin, "begin transaction");
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction() {
        if (!committed_) sqlite3_exec(db_.get(), "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        db_.exec("COMMIT", "commit transaction");
        committed_ = true;
    }

private:
    const Connection& db_;
    bool committed_ = false;
};

inline ArchiveIdentity complete_revision(const Connection& db, const char* sql) {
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
inline void check_expected_revision(const ArchiveIdentity& identity, const std::string& expected) {
    if (expected.empty()) return;
    const auto want = ArchiveIdentity::parse(expected);
    if (!want || !(*want == identity))
        throw std::runtime_error("the index file is no longer the archive revision it was matched to");
}

} // namespace castlemist::db::lite
