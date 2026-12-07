/// @file
/// @brief Implementation of the gw2index builder.
///
/// Workers read+decompress+classify entries into a queue; one writer commits them
/// to SQLite in batches. Splitting it that way keeps SQLite single-threaded (it is
/// much happier that way) while the expensive part -- decompressing ~800k entries
/// far enough to sniff their type -- scales across cores.
///
/// The publication protocol is documented on build_index() (index_builder.h).

#include "castlemist/db/index_builder.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/data_status.h"

#include "sqlite3.h"

#include "castlemist/native/gw2dat.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#if defined(__x86_64__)
#include <nmmintrin.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <random>
#include <span>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

using nlohmann::json;

namespace castlemist::db {
namespace {

struct ChunkInfo { std::string fourcc; int version; std::string variant; uint32_t size; };

struct EntryResult {
    uint32_t base_id = 0;
    uint64_t offset = 0;
    uint32_t size = 0;              // on-disk (stored) size
    uint16_t comp_flag = 0;
    uint32_t crc = 0;
    uint32_t mft_usize = 0;         // MFT-declared uncompressed size
    int      actually_compressed = 0;
    uint32_t size_stripped = 0;     // after CRC32 strip
    uint32_t size_final = 0;        // after decompress (== stripped if not compressed)
    std::string magic, type, container, error, fingerprint;
    std::vector<uint32_t> file_ids;
    std::vector<ChunkInfo> chunks;
    bool clue_read = false;  // the clue reader ran: a clue_reads row is written
    ClueRead clue_status = ClueRead::Failed;
    std::vector<uint32_t> textures;
    std::vector<std::pair<uint32_t, uint32_t>> placements;
};

std::string fourcc_str(const uint8_t* b) {
    std::string s;
    for (int i = 0; i < 4; ++i) s.push_back((b[i] >= 32 && b[i] < 127) ? (char)b[i] : '.');
    return s;
}

// Sniff the decompressed bytes into a coarse type + (for packfiles) container fourcc.
void classify(const std::vector<uint8_t>& d, EntryResult& r) {
    if (d.size() >= 4) r.magic = fourcc_str(d.data());
    if (d.size() < 4) { r.type = "empty"; return; }
    auto eq = [&](size_t off, const char* m, size_t n) {
        return d.size() >= off + n && std::memcmp(d.data() + off, m, n) == 0;
    };
    if (d[0] == 'P' && d[1] == 'F') {
        r.type = "packfile";
        if (d.size() >= 12) r.container = fourcc_str(d.data() + 8);
        return;
    }
    // The ArenaNet texture family. The C-prefixed variants are listed alongside the
    // A-prefixed ones because the archive really does carry them -- there is a CTEU
    // entry in a retail dat that would otherwise be filed as "binary".
    static const char* atex[] = {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET",
                                 "CTEX", "CTTX", "CTEC", "CTEP", "CTEU", "CTET"};
    for (const char* m : atex) if (eq(0, m, 4)) { r.type = "texture"; return; }
    if (eq(0, "DDS ", 4)) { r.type = "dds"; return; }
    if (eq(0, "strs", 4)) { r.type = "strs"; return; }
    if (eq(0, "RIFF", 4)) { r.type = "riff"; return; }
    if (eq(0, "\x89PNG", 4)) { r.type = "png"; return; }
    if (d[0] == 0xFF && d[1] == 0xD8) { r.type = "jpeg"; return; }
    if (eq(0, "MZ", 2)) { r.type = "exe"; return; }
    if (eq(0, "asnd", 4)) { r.type = "asnd"; return; }
    r.type = "binary";
}

// resolve_variant() lives in data_status.cpp: the template-staleness check
// resolves chunks by the same rule.

// Walk a packfile's chunk table: fourcc + version (rd16 at chunk-data start) + variant.
void parse_chunks(const std::vector<uint8_t>& d, const json& tpl, EntryResult& r) {
    if (d.size() < 12) return;
    auto rd16 = [&](size_t p) -> uint32_t { return (p + 2 <= d.size()) ? (d[p] | (d[p + 1] << 8)) : 0; };
    auto rd32 = [&](size_t p) -> uint32_t {
        return (p + 4 <= d.size()) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    size_t pos = rd16(6); // headerSize
    int guard = 0;
    while (pos + 8 <= d.size() && guard++ < 4096) {
        std::string fourcc = fourcc_str(d.data() + pos);
        uint32_t chunk_size = rd32(pos + 4);
        int version = (int)rd16(pos + 8);           // chunk data starts here; first field = version
        r.chunks.push_back({fourcc, version, resolve_variant(tpl, r.container, fourcc, version), chunk_size});
        size_t next = pos + 8 + chunk_size;
        if (next <= pos) break;
        pos = next;
    }
}

std::string fingerprint_of(const MftData& e) {
    char fp[96];
    std::snprintf(fp, sizeof fp, "%llu|%u|%u|%u",
                  (unsigned long long)e.offset, e.size, e.crc, e.compression_flag);
    return fp;
}

// ---- the archive's own integrity check: CRC32C framing (review R20 #5)

uint32_t crc32c_soft(const uint8_t* p, size_t n) {
    static const std::array<uint32_t, 256> tab = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0x82F63B78u : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = (c >> 8) ^ tab[(c ^ p[i]) & 0xFF];
    return c ^ 0xFFFFFFFFu;
}

#if defined(__x86_64__)
__attribute__((target("sse4.2"))) uint32_t crc32c_sse42(const uint8_t* p, size_t n) {
    uint64_t c = 0xFFFFFFFFu;
    for (; n >= 8; p += 8, n -= 8) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        c = _mm_crc32_u64(c, v);
    }
    uint32_t c32 = static_cast<uint32_t>(c);
    for (; n > 0; ++p, --n) c32 = _mm_crc32_u8(c32, *p);
    return c32 ^ 0xFFFFFFFFu;
}
#endif

/// CRC-32C (Castagnoli), as cmp::crc32c(); the SSE4.2 instruction when there is one.
uint32_t crc32c(const uint8_t* p, size_t n) {
#if defined(__x86_64__)
    static const bool hw = __builtin_cpu_supports("sse4.2");
    if (hw) return crc32c_sse42(p, n);
#endif
    return crc32c_soft(p, n);
}

/// Gw2.dat stores every payload with a CRC32C after each 0xFFFC content bytes (so one
/// every 0x10000 bytes on disk) and one more after the final, partial chunk -- the rule
/// cmp::add_crc32_framing() writes. Measured against the retail archive (2026-12-05):
/// all 820,758 framed payloads verify, including the 10 whose size is a multiple of
/// 0x10000.
bool framing_ok(const std::vector<uint8_t>& raw) {
    const size_t n = raw.size();
    auto word = [&](size_t at) {
        uint32_t w;
        std::memcpy(&w, raw.data() + at, 4);
        return w;
    };
    size_t pos = 0;
    while (n - pos > 0x10000) {
        if (crc32c(raw.data() + pos, 0xFFFC) != word(pos + 0xFFFC)) return false;
        pos += 0x10000;
    }
    if (n - pos < 4) return false;
    return crc32c(raw.data() + pos, n - 4 - pos) == word(n - 4);
}

/// The archive's own structures are not framed: row 0 (the archive header), the file-id
/// table (row MFT_ENTRY_INDEX_NUM) and the row that holds the MFT itself.
bool is_framed(const Gw2Dat& dat, size_t row) {
    if (row == 0 || row == MFT_ENTRY_INDEX_NUM) return false;
    return dat.mft_data_list[row].offset != dat.dat_header.mft_offset;
}

/// One worker's own handle on the archive (opened while the build's pin is held, so it
/// is the same file), read positionally.
class ArchiveReader {
public:
    explicit ArchiveReader(std::string path) : path_(std::move(path)) { open(); }
    ~ArchiveReader() { close(); }
    ArchiveReader(const ArchiveReader&) = delete;
    ArchiveReader& operator=(const ArchiveReader&) = delete;
    void reopen() {
        close();
        open();
    }
    /// Exactly @p n bytes at @p off, or false with @p why.
    bool read(uint64_t off, uint32_t n, std::vector<uint8_t>& out, std::string& why) {
        if (h_ == INVALID_HANDLE_VALUE) {
            why = "cannot open the archive (Windows error " + std::to_string(open_err_) + ")";
            return false;
        }
        out.resize(n);
        uint32_t done = 0;
        while (done < n) {
            OVERLAPPED o{};
            const uint64_t at = off + done;
            o.Offset = static_cast<DWORD>(at);
            o.OffsetHigh = static_cast<DWORD>(at >> 32);
            DWORD got = 0;
            if (!ReadFile(h_, out.data() + done, n - done, &got, &o)) {
                const DWORD e = GetLastError();
                if (e != ERROR_HANDLE_EOF) {
                    why = "read failed at offset " + std::to_string(at) + " (Windows error " + std::to_string(e) + ")";
                    return false;
                }
                got = 0;
            }
            if (got == 0) {
                why = "its " + std::to_string(n) + " bytes at offset " + std::to_string(off) +
                      " run past the end of the archive";
                return false;
            }
            done += got;
        }
        return true;
    }

private:
    void open() {
        h_ = CreateFileA(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_RANDOM_ACCESS, nullptr);
        open_err_ = h_ == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    }
    void close() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
    }
    std::string path_;
    HANDLE h_ = INVALID_HANDLE_VALUE;
    DWORD open_err_ = 0;
};

enum class ReadFailure { None, Io, Crc };

/// The clue reader on one packfile (index_builder.h). Nothing it does can fail the build:
/// an exception, or rows over a cap, is ClueRead::Failed with no rows.
void read_clues(const ClueReader& reader, const std::vector<uint8_t>& bytes, const json& tpl, EntryResult& r) {
    r.clue_read = true;
    try {
        EntryClues c;
        reader(r.container, bytes, tpl, c);
        r.clue_status = c.status;
        if (c.status == ClueRead::Ok) {
            std::sort(c.textures.begin(), c.textures.end());
            c.textures.erase(std::unique(c.textures.begin(), c.textures.end()), c.textures.end());
            std::sort(c.placements.begin(), c.placements.end());
            if (c.textures.size() > kMaxClueTextures || c.placements.size() > kMaxCluePlacements) {
                r.clue_status = ClueRead::Failed;
                return;
            }
            r.textures = std::move(c.textures);
            r.placements = std::move(c.placements);
        }
    } catch (...) {
        r.clue_status = ClueRead::Failed;
        r.textures.clear();
        r.placements.clear();
    }
}

/// Reads, checks and classifies one entry. Io / Crc: nothing about this row may be
/// recorded (review R20 #1) -- the caller stops the build. A payload that reads fine but
/// is flagged compressed and does not decompress is data, and is recorded as such.
/// @p clues: the clue reader, when this build fills the clue tables (null otherwise).
ReadFailure process_entry(ArchiveReader& rd, const MftData& e, bool framed, uint32_t base_id, const json& tpl,
                          const ClueReader* clues, EntryResult& r, std::string& why) {
    r = EntryResult{};
    r.base_id = base_id;
    r.offset = e.offset; r.size = e.size; r.comp_flag = e.compression_flag;
    r.crc = e.crc; r.mft_usize = e.uncompressed_size;
    r.fingerprint = fingerprint_of(e);
    if (e.size == 0) { r.type = "empty"; return ReadFailure::None; }

    std::vector<uint8_t> raw;
    if (!rd.read(e.offset, e.size, raw, why)) return ReadFailure::Io;
    if (framed && !framing_ok(raw)) {
        why = "its CRC32C framing does not match its bytes";
        return ReadFailure::Crc;
    }

    std::vector<uint8_t> stripped = castlemist::cmp::strip_crc32(std::span<const uint8_t>(raw));
    r.size_stripped = (uint32_t)stripped.size();

    std::vector<uint8_t> final_bytes;
    if (e.compression_flag != 0 && stripped.size() >= 8) {
        uint32_t usize = stripped[4] | (stripped[5] << 8) | (stripped[6] << 16) | ((uint32_t)stripped[7] << 24);
        try {
            final_bytes = castlemist::cmp::decompress_method0(std::span<const uint8_t>(stripped).subspan(8), usize);
            r.actually_compressed = 1;
        } catch (const std::exception&) {
            // Flagged compressed but the payload is not a valid Method0 stream.
            r.actually_compressed = 0;
            r.error = "flagged-compressed-but-not";
            final_bytes = stripped; // index what it actually is
        }
    } else {
        final_bytes = std::move(stripped);
    }
    r.size_final = (uint32_t)final_bytes.size();

    classify(final_bytes, r);
    if (r.type == "packfile") parse_chunks(final_bytes, tpl, r);
    if (clues && r.type == "packfile" && is_clue_container(r.container)) read_clues(*clues, final_bytes, tpl, r);
    return ReadFailure::None;
}

namespace fs = std::filesystem;

fs::path u8path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string utf8_of(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string win_error(DWORD e) { return "Windows error " + std::to_string(e); }

fs::path sidecar(const fs::path& p, const char* suffix) {
    fs::path out = p;
    out += suffix;
    return out;
}

constexpr const char* kSidecars[] = {"-journal", "-wal", "-shm"};

/// Whether @p p exists, checked: a permission or I/O error is an error, not "absent".
enum class Exists { No, Yes, Error };
Exists exists_checked(const fs::path& p, std::string& why) {
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return Exists::Yes;
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Exists::No;
    why = "cannot check " + utf8_of(p) + " (" + win_error(e) + ")";
    return Exists::Error;
}

/// The SQLite sidecars present beside @p p (review R20 #4). False with @p why when one
/// cannot be checked.
bool sidecars_of(const fs::path& p, std::vector<std::string>& present, std::string& why) {
    present.clear();
    for (const char* s : kSidecars) {
        switch (exists_checked(sidecar(p, s), why)) {
        case Exists::Yes: present.push_back(s); break;
        case Exists::No: break;
        case Exists::Error: return false;
        }
    }
    return true;
}

std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const auto& s : v) out += (out.empty() ? "" : ", ") + s;
    return out;
}

/// Deletes one file, checked: absent is fine.
bool remove_checked(const fs::path& p, std::string& why) {
    if (DeleteFileW(p.c_str())) return true;
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
    why = "cannot delete " + utf8_of(p) + " (" + win_error(e) + ")";
    return false;
}

/// Removes a database this builder owns and every SQLite sidecar it may have.
bool remove_db_files(const fs::path& p, std::string& why) {
    for (const char* s : kSidecars)
        if (!remove_checked(sidecar(p, s), why)) return false;
    return remove_checked(p, why);
}

bool injected(const BuildTestHooks* h, const char* site) { return h && h->fail && h->fail(site); }
bool stop_at(const BuildTestHooks* h, const char* step) { return h && h->stop && h->stop(step); }

/// Finalizes on scope exit.
struct Stmt {
    sqlite3_stmt* st = nullptr;
    Stmt() = default;
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    ~Stmt() { sqlite3_finalize(st); }
};

/// First bind error, if any: every binding is checked, not just the step.
struct Binds {
    int rc = SQLITE_OK;
    void operator()(int r) {
        if (rc == SQLITE_OK) rc = r;
    }
};

/// One connection whose every operation is checked and named, so a failure says where
/// it happened and the tests can inject one at any site. The first failure is kept.
struct Db {
    sqlite3* db = nullptr;
    const BuildTestHooks* hooks = nullptr;
    std::string err;
    int rc = SQLITE_OK;      ///< the SQLite result code of the first failure
    bool cancelled = false;  ///< the failure was a cancellation, not an error

    Db() = default;
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;
    ~Db() {
        if (db) sqlite3_close_v2(db);  // error paths only: the success paths call close()
    }

    bool fail(const char* site, const std::string& why, int code = SQLITE_ERROR) {
        if (err.empty()) {
            err = std::string(site) + ": " + why;
            rc = code;
        }
        return false;
    }
    bool sql_fail(const char* site, int code) {
        return fail(site, db ? sqlite3_errmsg(db) : sqlite3_errstr(code), code);
    }
    bool open(const fs::path& p, int flags, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        const int r = sqlite3_open_v2(utf8_of(p).c_str(), &db, flags, nullptr);
        if (r != SQLITE_OK) {
            const std::string m = db ? sqlite3_errmsg(db) : sqlite3_errstr(r);
            const int ext = db ? sqlite3_errcode(db) : r;
            sqlite3_close_v2(db);
            db = nullptr;
            return fail(site, m, ext);
        }
        sqlite3_busy_timeout(db, 2000);
        return true;
    }
    bool exec(const char* sql, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        char* msg = nullptr;
        const int r = sqlite3_exec(db, sql, nullptr, nullptr, &msg);
        const std::string m = msg ? msg : sqlite3_errstr(r);
        sqlite3_free(msg);
        return r == SQLITE_OK || fail(site, m, r);
    }
    /// On paths that are already failing; its own failure is recorded only if none was.
    void rollback() {
        if (db && !sqlite3_get_autocommit(db)) {
            const int r = sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            if (r != SQLITE_OK) sql_fail("rollback", r);
        }
    }
    bool prepare(const char* sql, Stmt& s, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        const int r = sqlite3_prepare_v2(db, sql, -1, &s.st, nullptr);
        return r == SQLITE_OK || sql_fail(site, r);
    }
    bool bound(const Binds& b, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        return b.rc == SQLITE_OK || fail(site, std::string("bind: ") + sqlite3_errstr(b.rc), b.rc);
    }
    bool done(Stmt& s, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        const int r = sqlite3_step(s.st);
        return r == SQLITE_DONE || sql_fail(site, r);
    }
    /// A statement that answers with one row of one value, read through to DONE; @p out
    /// gets the value as text.
    bool scalar(const char* sql, std::string& out, const char* site) {
        Stmt s;
        if (!prepare(sql, s, site)) return false;
        int r = sqlite3_step(s.st);
        if (r != SQLITE_ROW) return r == SQLITE_DONE ? fail(site, "no result") : sql_fail(site, r);
        const unsigned char* t = sqlite3_column_text(s.st, 0);
        out = t ? reinterpret_cast<const char*>(t) : "";
        while ((r = sqlite3_step(s.st)) == SQLITE_ROW) {
        }
        return r == SQLITE_DONE || sql_fail(site, r);
    }
    bool scalar_int(const char* sql, int64_t& out, const char* site) {
        std::string t;
        if (!scalar(sql, t, site)) return false;
        out = std::strtoll(t.c_str(), nullptr, 10);
        return true;
    }
    bool close(const char* site = "close") {
        if (!db) return true;
        if (injected(hooks, site)) return fail(site, "injected failure");
        const int r = sqlite3_close(db);  // not _v2: an unfinalized statement must show up here
        if (r != SQLITE_OK) return fail(site, sqlite3_errstr(r), r);
        db = nullptr;
        return true;
    }
};

/// The meta table, read through to DONE. False (and @p d's error set) on any failure.
bool read_meta(Db& d, std::map<std::string, std::string>& out, const char* site) {
    out.clear();
    Stmt st;
    if (!d.prepare("SELECT key, value FROM meta", st, site)) return false;
    int r;
    while ((r = sqlite3_step(st.st)) == SQLITE_ROW) {
        const unsigned char* k = sqlite3_column_text(st.st, 0);
        const unsigned char* v = sqlite3_column_text(st.st, 1);
        out[k ? reinterpret_cast<const char*>(k) : ""] = v ? reinterpret_cast<const char*>(v) : "";
    }
    return r == SQLITE_DONE || d.sql_fail(site, r);
}

/// synchronous=FULL, read back: what this connection commits or checkpoints (recovery
/// included -- closing a WAL connection checkpoints it) is on disk when it returns.
bool set_full_sync(Db& d) {
    std::string sync;
    if (!d.exec("PRAGMA synchronous=FULL", "synchronous")) return false;
    if (!d.scalar("PRAGMA synchronous", sync, "synchronous")) return false;
    return sync == "2" || d.fail("synchronous", "synchronous is " + sync + ", not FULL (2)");
}

// ---- what a file on disk is

/// The first 100 bytes of a file (the SQLite header), read without SQLite. Shares
/// everything: reading a header never blocks or changes anyone.
enum class Header { Missing, Empty, NotSqlite, Sqlite, Error };
Header read_header(const fs::path& p, uint8_t (&h)[100], std::string& why) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Header::Missing;
        why = "cannot read " + utf8_of(p) + " (" + win_error(e) + ")";
        return Header::Error;
    }
    DWORD got = 0;
    const BOOL ok = ReadFile(f, h, sizeof h, &got, nullptr);
    const DWORD e = GetLastError();
    CloseHandle(f);
    if (!ok) {
        why = "cannot read " + utf8_of(p) + " (" + win_error(e) + ")";
        return Header::Error;
    }
    if (got == 0) return Header::Empty;
    if (got < sizeof h || std::memcmp(h, "SQLite format 3", 16) != 0) return Header::NotSqlite;
    return Header::Sqlite;
}

int32_t application_id(const uint8_t (&h)[100]) {
    return static_cast<int32_t>((uint32_t{h[68]} << 24) | (uint32_t{h[69]} << 16) | (uint32_t{h[70]} << 8) | h[71]);
}

/// What an index file is, through a private read-only connection.
struct FileGeneration {
    GenerationInfo gen;
    uint64_t rows = 0, file_ids = 0;
    std::map<std::string, std::string> meta;
};
enum class Probe { Ok, Missing, NotIndex, Damaged, Busy, Error };
struct ProbeResult {
    Probe kind = Probe::Error;
    FileGeneration g;
    std::string why;
};

Probe classify_sqlite_failure(int code) {
    switch (code & 0xFF) {
    case SQLITE_CORRUPT:
    case SQLITE_NOTADB: return Probe::Damaged;
    case SQLITE_BUSY:
    case SQLITE_LOCKED: return Probe::Busy;
    case SQLITE_ERROR: return Probe::NotIndex;  // "no such table": SQLite, but not an index
    default: return Probe::Error;
    }
}

ProbeResult probe_index(const fs::path& p, const BuildTestHooks* hooks, const char* site) {
    ProbeResult out;
    uint8_t h[100];
    switch (read_header(p, h, out.why)) {
    case Header::Missing: out.kind = Probe::Missing; return out;
    case Header::Error: out.kind = Probe::Error; return out;
    case Header::Empty:
    case Header::NotSqlite:
        out.kind = Probe::NotIndex;
        out.why = "is not a SQLite database";
        return out;
    case Header::Sqlite: break;
    }
    Db d;
    d.hooks = hooks;
    int64_t rows = 0, fids = 0;
    if (!d.open(p, SQLITE_OPEN_READONLY, site) || !read_meta(d, out.g.meta, site) ||
        !d.scalar_int("SELECT COUNT(*) FROM entries", rows, site) ||
        !d.scalar_int("SELECT COUNT(*) FROM file_ids", fids, site) || !d.close(site)) {
        out.kind = d.err.find("injected") != std::string::npos ? Probe::Error : classify_sqlite_failure(d.rc);
        out.why = d.err;
        return out;
    }
    out.kind = Probe::Ok;
    out.g.gen = classify_generation(out.g.meta);
    out.g.rows = static_cast<uint64_t>(rows);
    out.g.file_ids = static_cast<uint64_t>(fids);
    return out;
}

/// Provenance of an index's rows: which parser read them, against which template, and
/// whether this build fills the clue tables (a clue reader and a template), with which
/// clue provenance (clue_provenance_of).
struct Provenance {
    std::string parser, tpl;
    bool clues = false;
    std::string clue;  ///< clue_reads.provenance of the rows this build writes ("" without clues)
};

/// What every clue_reads row this build writes records (review R25 H1): the clue
/// reader's revision and the template's digest. The digest is cut to 16 hex digits (64
/// bits) to keep 200,000 rows small; telling two templates apart is all it is for.
std::string clue_provenance_of(const std::string& clue_revision, const std::string& tpl_digest) {
    return "r" + clue_revision + ":" + tpl_digest.substr(0, 16);
}

/// A complete generation of exactly this revision and provenance, with every row and
/// file-id pair present.
bool complete_for(const FileGeneration& g, const ArchiveIdentity& id, const Provenance* want, std::string* why) {
    auto no = [&](const std::string& m) {
        if (why) *why = m;
        return false;
    };
    if (g.gen.state != IndexGeneration::Complete || !g.gen.revision) return no("it is not a complete generation");
    if (!(*g.gen.revision == id)) return no("it was built from another archive revision");
    if (g.rows != id.entries)
        return no("it holds " + std::to_string(g.rows) + " entries, not " + std::to_string(id.entries));
    if (g.file_ids != id.file_ids)
        return no("it holds " + std::to_string(g.file_ids) + " file ids, not " + std::to_string(id.file_ids));
    if (want && (g.gen.parser_version != want->parser || g.gen.template_digest != want->tpl))
        return no("it was built with another parser version or struct template");
    if (want && want->clues && (!g.gen.clue_tables || g.gen.clue_provenance != want->clue))
        return no("it has no clue tables, or ones another clue reader or template wrote");
    return true;
}

// ---- making a file self-contained (review R20 #4)

enum class Contained { Yes, InUse, Error };

/// Leaves @p p one self-contained file: no -journal, -wal or -shm, rollback journal mode.
/// A WAL or a hot rollback journal left beside a file is applied to whatever file later
/// carries that name, so neither the file being published nor the one it replaces may
/// have one at rename time. Recovery is SQLite's own: a read-write connection rolls a hot
/// journal back, or folds a WAL in, on its first read.
Contained make_self_contained(const fs::path& p, const BuildTestHooks* hooks, std::string& why) {
    std::vector<std::string> present;
    if (!sidecars_of(p, present, why)) return Contained::Error;
    uint8_t h[100];
    std::string herr;
    const Header kind = read_header(p, h, herr);
    if (kind == Header::Error) {
        why = herr;
        return Contained::Error;
    }
    const bool wal = kind == Header::Sqlite && (h[18] == 2 || h[19] == 2);  // write/read versions: 2 = WAL
    if (present.empty() && !wal) return Contained::Yes;
    if (kind != Header::Sqlite) {
        why = "has SQLite sidecar files (" + joined(present) + ") but is not a SQLite database";
        return Contained::Error;
    }
    {
        Db d;
        d.hooks = hooks;
        std::string mode, n;
        if (!d.open(p, SQLITE_OPEN_READWRITE, "open_target") || !set_full_sync(d) ||
            !d.scalar("SELECT COUNT(*) FROM sqlite_master", n, "target_recover") ||
            !d.scalar("PRAGMA journal_mode=DELETE", mode, "target_journal_delete") ||
            (mode != "delete" && !d.fail("target_journal_delete", "journal_mode stayed " + mode)) ||
            !d.close("close_target")) {
            why = d.err;
            // Busy: another connection (a reader in this or another process) holds it.
            const int c = d.rc & 0xFF;
            return (c == SQLITE_CORRUPT || c == SQLITE_NOTADB) ? Contained::Error : Contained::InUse;
        }
    }
    if (!sidecars_of(p, present, why)) return Contained::Error;
    if (present.size() == 1 && present[0] == "-journal") {
        // SQLite rolled back anything hot, so this journal is not: a leftover a crashed
        // PERSIST/TRUNCATE-mode writer can leave. With an exclusive lock proving no other
        // connection has a transaction open, it is safe to delete.
        Db d;
        d.hooks = hooks;
        std::string mode;
        bool deleted = false;
        if (d.open(p, SQLITE_OPEN_READWRITE, "open_target") &&
            d.scalar("PRAGMA locking_mode=EXCLUSIVE", mode, "target_exclusive") &&
            d.exec("BEGIN EXCLUSIVE", "target_exclusive")) {
            deleted = remove_checked(sidecar(p, "-journal"), why);
            d.exec("COMMIT", "target_exclusive");
        }
        if (!d.close("close_target") || !deleted) {
            if (why.empty()) why = d.err;
            return Contained::InUse;
        }
        if (!sidecars_of(p, present, why)) return Contained::Error;
    }
    if (!present.empty()) {
        why = "its " + joined(present) + " files are still present";
        return Contained::InUse;
    }
    return Contained::Yes;
}

// ---- paths, the lock, and the archive pin

std::wstring widen(const std::string& u8) {
    if (u8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), w.data(), n);
    return w;
}

/// db_path and the names derived from it, canonical: the folder as the file system names
/// it (no 8.3 or relative parts, true case, links resolved) and the file's long name.
struct Paths {
    fs::path out, working;
    std::wstring canonical;  ///< what the lock is derived from
    std::string out_u8;
};

bool resolve_paths(const std::string& db_path, Paths& P, std::string& why) {
    const std::wstring given = widen(db_path);
    DWORD n = GetFullPathNameW(given.c_str(), 0, nullptr, nullptr);
    if (n == 0) {
        why = "invalid output path " + db_path;
        return false;
    }
    std::wstring full(n, L'\0');
    n = GetFullPathNameW(given.c_str(), n, full.data(), nullptr);
    full.resize(n);
    const size_t slash = full.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash + 1 >= full.size()) {
        why = "invalid output path " + db_path;
        return false;
    }
    std::wstring dir = full.substr(0, slash + 1), name = full.substr(slash + 1);
    if (name.find_first_of(L"*?") != std::wstring::npos) {
        why = "invalid output path " + db_path;
        return false;
    }
    HANDLE d = CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (d == INVALID_HANDLE_VALUE) {
        why = "the output folder " + to_utf8(dir) + " cannot be opened (" + win_error(GetLastError()) + ")";
        return false;
    }
    std::wstring final_dir(32768, L'\0');
    const DWORD m = GetFinalPathNameByHandleW(d, final_dir.data(), static_cast<DWORD>(final_dir.size()),
                                              FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    const DWORD e = GetLastError();
    CloseHandle(d);
    if (m == 0 || m >= final_dir.size()) {
        why = "cannot resolve the output folder " + to_utf8(dir) + " (" + win_error(e) + ")";
        return false;
    }
    final_dir.resize(m);
    if (final_dir.rfind(L"\\\\?\\UNC\\", 0) == 0) final_dir = L"\\\\" + final_dir.substr(8);
    else if (final_dir.rfind(L"\\\\?\\", 0) == 0) final_dir = final_dir.substr(4);
    if (final_dir.empty() || final_dir.back() != L'\\') final_dir += L'\\';
    // An existing file: its long name, in the case the file system stores.
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((final_dir + name).c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        name = fd.cFileName;
        FindClose(f);
    }
    P.canonical = final_dir + name;
    P.out = fs::path(P.canonical);
    P.working = fs::path(P.canonical + L".working");
    P.out_u8 = to_utf8(P.canonical);
    return true;
}

/// One build or publication per destination (review R20 #2): a named mutex derived from
/// the canonical db_path. It leaves nothing on disk, and a builder that dies releases it
/// (the next acquirer sees it abandoned and takes it). A mutex is re-entrant for its
/// owning thread, so two builds of one destination must not run on the same thread.
class DestinationLock {
public:
    DestinationLock() = default;
    DestinationLock(const DestinationLock&) = delete;
    DestinationLock& operator=(const DestinationLock&) = delete;
    ~DestinationLock() {
        if (owned_) ReleaseMutex(h_);
        if (h_) CloseHandle(h_);
    }
    bool acquire(const Paths& P, std::string& why) {
        std::wstring lower = P.canonical;
        CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
        const std::string key = to_utf8(lower);
        const std::wstring name = L"Local\\castlemist-index-" + widen(sha256_hex(key.data(), key.size()));
        h_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!h_) {
            why = "cannot create the build lock (" + win_error(GetLastError()) + ")";
            return false;
        }
        const DWORD w = WaitForSingleObject(h_, 0);
        if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) {
            owned_ = true;
            return true;
        }
        why = "another build or publication of " + P.out_u8 +
              " is running (gw2index or castlemist). Let it finish, then run this again.";
        return false;
    }

private:
    HANDLE h_ = nullptr;
    bool owned_ = false;
};

struct FileKey {
    DWORD volume = 0;
    uint64_t index = 0;
    bool operator==(const FileKey&) const = default;
};

std::optional<FileKey> key_of(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info)) return std::nullopt;
    return FileKey{info.dwVolumeSerialNumber, (uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow};
}

template <typename Open> std::optional<FileKey> key_of_path(Open open) {
    HANDLE h = open();
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;
    auto k = key_of(h);
    CloseHandle(h);
    return k;
}

std::optional<FileKey> key_of_wide(const fs::path& p) {
    return key_of_path([&] {
        return CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    });
}

std::optional<FileKey> key_of_narrow(const std::string& p) {
    return key_of_path([&] {
        return CreateFileA(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    });
}

/// The archive, held open from before its MFT is read until publication is verified
/// (review R20 #5). It shares reading and writing but not deletion, so nobody can rename
/// another file over it, or delete it, while a build depends on it. Workers open their
/// own handles by path while it is held, which therefore reach the same file.
class ArchivePin {
public:
    ArchivePin() = default;
    ArchivePin(const ArchivePin&) = delete;
    ArchivePin& operator=(const ArchivePin&) = delete;
    ~ArchivePin() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    }
    bool open(const std::string& dat_path, std::string& why) {
        h_ = CreateFileA(dat_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                         nullptr);
        if (h_ == INVALID_HANDLE_VALUE) {
            why = "cannot open archive " + dat_path + " (" + win_error(GetLastError()) + ")";
            return false;
        }
        return true;
    }
    HANDLE handle() const { return h_; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

/// db_path, the working file and their sidecars may not be the archive or the template
/// (review R20 #3), compared by file identity, so a different spelling, case, 8.3 name or
/// hard link of the same file is still caught.
bool check_aliases(const Paths& P, const ArchivePin& pin, const std::string& template_path, std::string& why) {
    const auto dat = key_of(pin.handle());
    if (!dat) {
        why = "cannot identify the archive file (" + win_error(GetLastError()) + ")";
        return false;
    }
    const auto tpl = template_path.empty() ? std::nullopt : key_of_narrow(template_path);
    std::vector<fs::path> ours = {P.out, P.working};
    for (const char* s : kSidecars) {
        ours.push_back(sidecar(P.out, s));
        ours.push_back(sidecar(P.working, s));
    }
    for (const fs::path& p : ours) {
        const auto k = key_of_wide(p);
        if (!k) continue;
        if (*k == *dat) {
            why = "refusing to build: " + utf8_of(p) + " is the archive itself. Choose another output file.";
            return false;
        }
        if (tpl && *k == *tpl) {
            why = "refusing to build: " + utf8_of(p) + " is the struct template. Choose another output file.";
            return false;
        }
    }
    return true;
}

/// Who wrote the file at the working path (review R20 #3): only a file this builder made
/// is ever reused or deleted. Ours: empty (created, nothing written yet -- the first
/// write is the application id) or a SQLite file with application_id 'CMIX'.
enum class Owner { Missing, Ours, NotOurs, Error };
Owner working_owner(const fs::path& working, std::string& why) {
    uint8_t h[100];
    switch (read_header(working, h, why)) {
    case Header::Missing: return Owner::Missing;
    case Header::Error: return Owner::Error;
    case Header::Empty: return Owner::Ours;
    case Header::NotSqlite: break;
    case Header::Sqlite:
        if (application_id(h) == kIndexApplicationId) return Owner::Ours;
        break;
    }
    why = "refusing to touch " + utf8_of(working) +
          ": castlemist did not write it. Move it out of the way (or delete it) and run the build again.";
    return Owner::NotOurs;
}

BuildResult result(BuildOutcome o, std::string m, std::string gen = {}) { return {o, std::move(m), std::move(gen)}; }

// ---- publication

/// A destination that may be replaced: absent, a castlemist index (any generation,
/// legacy included), or -- with explicit authorization -- a damaged SQLite file.
bool replaceable(const ProbeResult& pr, bool replace_damaged, const std::string& out_u8, std::string& why,
                 bool& busy) {
    busy = false;
    switch (pr.kind) {
    case Probe::Missing:
    case Probe::Ok: return true;
    case Probe::Damaged:
        if (replace_damaged) return true;
        why = out_u8 + " is damaged (" + pr.why +
              "). It is not replaced automatically; to replace it, run gw2index again with --replace-damaged, or "
              "move it away.";
        return false;
    case Probe::NotIndex:
        why = "refusing to replace " + out_u8 + ": it is not a castlemist index (" + pr.why +
              "). Choose another output file, or move it away.";
        return false;
    case Probe::Busy:
        busy = true;
        why = pr.why;
        return false;
    case Probe::Error: why = "cannot check " + out_u8 + ": " + pr.why; return false;
    }
    return false;
}

/// Revalidate, make both files self-contained, rename, reopen and check. The caller holds
/// the destination lock and the archive pin. @p expect_gen: publish only that generation.
BuildResult publish_working(const Paths& P, const std::string& dat_path, const BuildTestHooks* hooks,
                            const std::atomic<bool>* cancel, const std::string& expect_gen, bool replace_damaged) {
    auto cancelled = [&] { return cancel && cancel->load(); };
    const std::string kept = "Cancelled before publication. The complete new index is kept beside " + P.out_u8 +
                             "; run the build again to publish it (nothing is re-read).";
    if (stop_at(hooks, "before_revalidate")) return result(BuildOutcome::Failed, "stopped before_revalidate");
    if (cancelled()) return result(BuildOutcome::Cancelled, kept);

    const ProbeResult wp = probe_index(P.working, hooks, "open_candidate");
    std::string why;
    std::string err;
    auto now = read_archive_identity(dat_path, err);
    if (!now) return result(BuildOutcome::Failed, err);
    if (wp.kind != Probe::Ok || wp.g.gen.state != IndexGeneration::Complete || !wp.g.gen.revision)
        return result(BuildOutcome::Failed, "no complete working index to publish at " + utf8_of(P.working) +
                                                (wp.why.empty() ? "" : " (" + wp.why + ")"));
    const std::string gen = wp.g.gen.generation_id;
    if (!expect_gen.empty() && gen != expect_gen)
        return result(BuildOutcome::Failed,
                      "the working index beside " + P.out_u8 +
                          " is not the one this build made (another build replaced it); run the build again");
    const ArchiveIdentity built = *wp.g.gen.revision;
    if (!(*now == built))
        return result(BuildOutcome::Failed,
                      "the archive changed after the index was built (game patched?); run the build again: it "
                      "re-reads only what changed",
                      gen);
    if (!complete_for(wp.g, built, nullptr, &why))
        return result(BuildOutcome::Failed, "the working index is not complete: " + why, gen);

    if (make_self_contained(P.working, hooks, why) != Contained::Yes)
        return result(BuildOutcome::Failed, "cannot finalize the working index: " + why, gen);
    if (cancelled()) return result(BuildOutcome::Cancelled, kept, gen);

    if (stop_at(hooks, "before_prepare_target")) return result(BuildOutcome::Failed, "stopped before_prepare_target");
    const std::string in_use = "The new index is complete but " + P.out_u8 +
                               " is in use (castlemist, gw2dat_cli, the gw2index MCP server or a SQLite browser "
                               "has it open). Close it and run the build again: it publishes without re-reading "
                               "anything.";
    {
        bool busy = false;
        const ProbeResult dp = probe_index(P.out, hooks, "probe_target");
        if (dp.kind != Probe::Missing && dp.kind != Probe::NotIndex) {
            switch (make_self_contained(P.out, hooks, why)) {
            case Contained::Yes: break;
            case Contained::InUse: return result(BuildOutcome::PendingPromotion, in_use + " (" + why + ")", gen);
            case Contained::Error:
                if (dp.kind != Probe::Damaged || !replace_damaged)
                    return result(BuildOutcome::Failed, P.out_u8 + " " + why, gen);
            }
        }
        // Classified again after recovery: what is replaced is still an index (or nothing).
        const ProbeResult again =
            dp.kind != Probe::Missing && dp.kind != Probe::NotIndex ? probe_index(P.out, hooks, "probe_target") : dp;
        if (!replaceable(again, replace_damaged, P.out_u8, why, busy))
            return result(busy ? BuildOutcome::PendingPromotion : BuildOutcome::Failed, busy ? in_use : why, gen);
    }

    if (stop_at(hooks, "before_rename")) return result(BuildOutcome::Failed, "stopped before_rename", gen);
    // The rename is the cancellation cutoff (review R20 #11): a cancel up to here keeps
    // the complete candidate for a later explicit publication.
    if (cancelled()) return result(BuildOutcome::Cancelled, kept, gen);

    // One rename on one volume: db_path holds the old complete file or the new one, never
    // neither. WRITE_THROUGH returns only once the rename is on disk. Windows refuses to
    // replace a file any process has open (SQLite does not share delete), so a reader
    // shows up here as a sharing violation; give a closing reader a moment.
    bool moved = false;
    DWORD last = 0;
    std::vector<std::string> present;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (attempt) Sleep(100);
        if (cancelled()) return result(BuildOutcome::Cancelled, kept, gen);
        // Immediately before the rename: neither file may have a sidecar now.
        for (const fs::path& p : {P.out, P.working}) {
            if (!sidecars_of(p, present, why)) return result(BuildOutcome::Failed, why, gen);
            if (!present.empty())
                return result(BuildOutcome::PendingPromotion,
                              in_use + " (" + utf8_of(p) + " has " + joined(present) + " again)", gen);
        }
        if (injected(hooks, "rename")) {
            last = ERROR_ACCESS_DENIED;
            break;
        }
        if (MoveFileExW(P.working.c_str(), P.out.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            moved = true;
            break;
        }
        last = GetLastError();
        if (last != ERROR_SHARING_VIOLATION && last != ERROR_LOCK_VIOLATION && last != ERROR_ACCESS_DENIED) break;
    }
    if (!moved) {
        if (last == ERROR_SHARING_VIOLATION || last == ERROR_LOCK_VIOLATION)
            return result(BuildOutcome::PendingPromotion, in_use, gen);
        const DWORD attrs = GetFileAttributesW(P.out.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
            return result(BuildOutcome::Failed, "cannot replace " + P.out_u8 + ": the file is read-only", gen);
        if (last == ERROR_ACCESS_DENIED)
            return result(BuildOutcome::PendingPromotion,
                          in_use + " (Windows refused to replace it: " + win_error(last) +
                              ", access denied. If nothing has it open, check you may replace that file.)",
                          gen);
        return result(BuildOutcome::Failed, "cannot replace " + P.out_u8 + " (" + win_error(last) + ")", gen);
    }

    if (stop_at(hooks, "after_rename")) return result(BuildOutcome::Failed, "stopped after_rename", gen);
    // A SQLite commit cannot vouch for a rename: reopen what is now at db_path. A virus
    // scanner can hold a just-renamed file for a moment, so a failure to read is retried.
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (attempt) Sleep(100);
        if (injected(hooks, "verify_published")) {
            why = "injected failure";
            continue;
        }
        const ProbeResult pg = probe_index(P.out, hooks, "verify_published");
        if (pg.kind != Probe::Ok) {
            why = pg.why;
            continue;
        }
        if (!complete_for(pg.g, built, nullptr, &why) || pg.g.gen.generation_id != gen) {
            if (why.empty()) why = "it is not the generation just published";
            break;  // not transient
        }
        if (!sidecars_of(P.out, present, why)) continue;
        if (!present.empty()) {
            why = "a SQLite " + joined(present) + " appeared beside it during publication";
            break;
        }
        return result(BuildOutcome::Completed, "", gen);
    }
    return result(BuildOutcome::ReplacedUnverified,
                  "The new index replaced " + P.out_u8 + ", but reading it back failed: " + why +
                      ". Run the build again to re-verify it (it rebuilds only if the file is not right).",
                  gen);
}

// ---- the working generation

bool init_schema(Db& w) {
    if (!w.exec("CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);"
                "CREATE TABLE IF NOT EXISTS entries("
                " base_id INTEGER PRIMARY KEY, offset INTEGER, size INTEGER, comp_flag INTEGER, crc INTEGER,"
                " mft_usize INTEGER, fingerprint TEXT, actually_compressed INTEGER,"
                " size_stripped INTEGER, size_final INTEGER, uncompressed_size INTEGER,"
                " magic TEXT, type TEXT, container TEXT, error TEXT);"
                "CREATE TABLE IF NOT EXISTS file_ids(file_id INTEGER PRIMARY KEY, base_id INTEGER);"
                "CREATE TABLE IF NOT EXISTS chunks(base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER,"
                " struct_variant TEXT, chunk_size INTEGER);"
                "CREATE INDEX IF NOT EXISTS ix_fileids_base ON file_ids(base_id);"
                "CREATE INDEX IF NOT EXISTS ix_chunks_base ON chunks(base_id);"
                "CREATE INDEX IF NOT EXISTS ix_chunks_fourcc ON chunks(fourcc);"
                "CREATE INDEX IF NOT EXISTS ix_entries_type ON entries(type);"
                "CREATE INDEX IF NOT EXISTS ix_entries_container ON entries(container);"
                // The clue tables (index_builder.h, ClueReader). Rows belong to their
                // entry (base_id) and live and die with it, as chunk rows do.
                // clue_reads.fingerprint is the entry's when its clues were read: a builder
                // that predates the tables can re-read an entry and leave its clue rows.
                // clue_reads.provenance is the clue reader's revision and the template's
                // digest (clue_provenance_of): another one reads the entry again.
                "CREATE TABLE IF NOT EXISTS clue_reads(base_id INTEGER PRIMARY KEY, status INTEGER, fingerprint TEXT,"
                " provenance TEXT);"
                "CREATE TABLE IF NOT EXISTS model_textures(base_id INTEGER, texture_file_id INTEGER);"
                "CREATE TABLE IF NOT EXISTS map_models(base_id INTEGER, model_file_id INTEGER, placements INTEGER);"
                // Covering indexes, so the guess worker's queries (index_db.cpp) read only
                // the rows they need, in order, and stop (review R25 M5). They replace the
                // single-column ones an earlier build of this branch made.
                "DROP INDEX IF EXISTS ix_model_textures_base;"
                "DROP INDEX IF EXISTS ix_model_textures_texture;"
                "DROP INDEX IF EXISTS ix_map_models_model;"
                "CREATE INDEX IF NOT EXISTS ix_model_textures_base_tex ON model_textures(base_id, texture_file_id);"
                "CREATE INDEX IF NOT EXISTS ix_model_textures_tex_base ON model_textures(texture_file_id, base_id);"
                "CREATE INDEX IF NOT EXISTS ix_map_models_base ON map_models(base_id);"
                "CREATE INDEX IF NOT EXISTS ix_map_models_model_map ON map_models(model_file_id, base_id, placements);",
                "schema"))
        return false;

    // Migrate a DB written before `uncompressed_size` existed. CREATE TABLE IF NOT
    // EXISTS leaves such a table alone, so without this the writer's INSERT fails to
    // PREPARE.
    bool has_usize = false;
    {
        Stmt st;
        if (!w.prepare("PRAGMA table_info(entries)", st, "schema")) return false;
        int rc;
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
            const unsigned char* col = sqlite3_column_text(st.st, 1);
            if (col && std::strcmp(reinterpret_cast<const char*>(col), "uncompressed_size") == 0) has_usize = true;
        }
        if (rc != SQLITE_DONE) return w.sql_fail("schema", rc);
    }
    if (!has_usize && !w.exec("ALTER TABLE entries ADD COLUMN uncompressed_size INTEGER;"
                              "UPDATE entries SET uncompressed_size = size_final;",
                              "schema"))
        return false;
    // clue_reads from before its provenance column: the column is added empty, so every
    // such row is read again by the next build with a clue reader.
    int64_t has_prov = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM pragma_table_info('clue_reads') WHERE name='provenance'", has_prov,
                      "schema"))
        return false;
    return has_prov || w.exec("ALTER TABLE clue_reads ADD COLUMN provenance TEXT;", "schema");
}

/// Opens (creating) the working file and makes it this builder's: the application id is
/// the first thing written, in rollback mode so it lands in the main file itself, and
/// only then WAL with synchronous=FULL, both read back -- a committed batch survives
/// power loss, and the header says whose file it is even before the first checkpoint.
bool open_working(Db& w, const fs::path& working) {
    if (!w.open(working, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "open_working")) return false;
    int64_t app = 0;
    if (!w.scalar_int("PRAGMA application_id", app, "open_working")) return false;
    if (app != kIndexApplicationId) {
        const std::string set = "PRAGMA application_id=" + std::to_string(kIndexApplicationId);
        if (!w.exec(set.c_str(), "open_working")) return false;
    }
    std::string mode;
    if (!w.scalar("PRAGMA journal_mode=WAL", mode, "journal_wal")) return false;
    if (mode != "wal") return w.fail("journal_wal", "journal_mode is " + mode + ", not wal");
    return set_full_sync(w) && init_schema(w);
}

bool put_meta(Db& w, const std::vector<std::pair<std::string, std::string>>& kv) {
    if (!w.exec("DELETE FROM meta", "write_meta")) return false;
    Stmt st;
    if (!w.prepare("INSERT INTO meta(key,value) VALUES(?,?)", st, "write_meta")) return false;
    for (const auto& [k, v] : kv) {
        sqlite3_reset(st.st);
        Binds b;
        b(sqlite3_bind_text(st.st, 1, k.c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_text(st.st, 2, v.c_str(), -1, SQLITE_TRANSIENT));
        if (!w.bound(b, "write_meta") || !w.done(st, "write_meta")) return false;
    }
    return true;
}

/// A fresh working index starts as a copy of the published one's rows (and meta, so its
/// provenance travels with them), so a post-patch build re-reads only what moved. The
/// copy goes into the working file this builder already owns. Best effort: a failure
/// just means a cold build.
void seed_working(Db& w, const fs::path& out) {
    Db probe;  // what the source has, without disturbing w's error state
    probe.db = w.db;
    bool ok = false;
    {
        Stmt at;
        const std::string src = utf8_of(out);
        ok = probe.prepare("ATTACH DATABASE ? AS src", at, "seed") &&
             sqlite3_bind_text(at.st, 1, src.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK && probe.done(at, "seed");
    }
    if (ok) {
        bool has_usize = false;
        {
            Stmt st;
            ok = probe.prepare("PRAGMA src.table_info(entries)", st, "seed");
            int rc = SQLITE_DONE;
            while (ok && (rc = sqlite3_step(st.st)) == SQLITE_ROW) {
                const unsigned char* col = sqlite3_column_text(st.st, 1);
                if (col && std::strcmp(reinterpret_cast<const char*>(col), "uncompressed_size") == 0) has_usize = true;
            }
            ok = ok && rc == SQLITE_DONE;
        }
        const std::string cols = "base_id,offset,size,comp_flag,crc,mft_usize,fingerprint,actually_compressed,"
                                 "size_stripped,size_final,";
        const std::string tail = ",magic,type,container,error";
        const std::string copy_entries = "INSERT INTO main.entries(" + cols + "uncompressed_size" + tail + ") SELECT " +
                                         cols + (has_usize ? "uncompressed_size" : "size_final") + tail +
                                         " FROM src.entries";
        ok = ok && probe.exec("BEGIN IMMEDIATE", "seed") && probe.exec(copy_entries.c_str(), "seed") &&
             probe.exec("INSERT INTO main.chunks(base_id,seq,fourcc,version,struct_variant,chunk_size) "
                        "SELECT base_id,seq,fourcc,version,struct_variant,chunk_size FROM src.chunks",
                        "seed") &&
             probe.exec("INSERT INTO main.meta(key,value) SELECT key,value FROM src.meta", "seed");
        // The clue tables, when the published index has them (an older one does not:
        // its MODL and mapc rows are then re-read, adopt_working()).
        int64_t clue_tables = 0, clue_fp = 0;
        ok = ok && probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name IN "
                                    "('clue_reads','model_textures','map_models')",
                                    clue_tables, "seed");
        // Rows without a provenance column (an earlier build of the clue tables) are not
        // copied: their entries are read again.
        if (ok && clue_tables == 3)
            ok = probe.scalar_int("SELECT COUNT(*) FROM pragma_table_info('clue_reads','src') WHERE name IN "
                                  "('fingerprint','provenance')",
                                  clue_fp, "seed");
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.exec("INSERT INTO main.clue_reads(base_id,status,fingerprint,provenance) "
                            "SELECT base_id,status,fingerprint,provenance FROM src.clue_reads;"
                            "INSERT INTO main.model_textures(base_id,texture_file_id) "
                            "SELECT base_id,texture_file_id FROM src.model_textures;"
                            "INSERT INTO main.map_models(base_id,model_file_id,placements) "
                            "SELECT base_id,model_file_id,placements FROM src.map_models;",
                            "seed");
        ok = ok && probe.exec("COMMIT", "seed");
        if (!ok) probe.rollback();
        sqlite3_exec(w.db, "DETACH DATABASE src", nullptr, nullptr, nullptr);
    }
    probe.db = nullptr;  // w's connection; not ours to close
}

/// Rows a legacy (or not yet provenance-stamped) writer may have left wrong, which are
/// therefore re-read rather than certified (review R20 #12): a recorded archive read
/// error, a missing column value, chunk rows that are not exactly one gap-free list
/// (seq 0..n-1) that walks the whole packfile (12-byte header + n x (8 + size) ==
/// size_final; true of every packfile in the 2026-12 retail index), or chunk rows
/// belonging to no packfile. Non-packfile rows have no such cross-check: a legacy
/// non-packfile row that is complete but wrong would survive (its row is written by one
/// statement, so the legacy writer could not leave it half-written).
constexpr const char* kSuspectRows =
    "INSERT OR IGNORE INTO temp.suspect "
    "SELECT e.base_id FROM entries e LEFT JOIN (SELECT base_id, COUNT(*) n, MIN(seq) lo, MAX(seq) hi,"
    " SUM(8 + chunk_size) walk FROM chunks GROUP BY base_id) c ON c.base_id = e.base_id "
    "WHERE e.error LIKE 'read:%' OR e.type IS NULL OR e.fingerprint IS NULL OR e.magic IS NULL"
    " OR e.size_final IS NULL"
    " OR (e.type = 'packfile' AND (c.n IS NULL OR c.lo != 0 OR c.hi != c.n - 1 OR 12 + c.walk != e.size_final))"
    " OR (e.type != 'packfile' AND c.n IS NOT NULL);"
    "INSERT OR IGNORE INTO temp.suspect SELECT DISTINCT base_id FROM chunks"
    " WHERE base_id NOT IN (SELECT base_id FROM entries);";

/// Re-resolves every chunk's struct variant against @p tpl. The variant is a pure function
/// of the template and the stored (container, fourcc, version), so a template change
/// needs no archive reads.
bool reresolve_variants(Db& w, const json& tpl, size_t& changed) {
    std::map<std::string, uint32_t> combo;
    std::vector<std::string> variants;
    std::vector<std::pair<sqlite3_int64, uint32_t>> updates;
    {
        Stmt st;
        if (!w.prepare("SELECT c.rowid, e.container, c.fourcc, c.version, c.struct_variant FROM chunks c "
                       "JOIN entries e ON e.base_id = c.base_id",
                       st, "reresolve"))
            return false;
        int rc;
        auto text = [&](int i) {
            const unsigned char* t = sqlite3_column_text(st.st, i);
            return std::string(t ? reinterpret_cast<const char*>(t) : "");
        };
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
            const std::string container = text(1), fourcc = text(2), cur = text(4);
            const int version = sqlite3_column_int(st.st, 3);
            const std::string key = container + '\x1f' + fourcc + '\x1f' + std::to_string(version);
            auto [it, fresh] = combo.try_emplace(key, static_cast<uint32_t>(variants.size()));
            if (fresh) variants.push_back(resolve_variant(tpl, container, fourcc, version));
            if (variants[it->second] != cur) updates.emplace_back(sqlite3_column_int64(st.st, 0), it->second);
        }
        if (rc != SQLITE_DONE) return w.sql_fail("reresolve", rc);
    }
    Stmt up;
    if (!w.prepare("UPDATE chunks SET struct_variant = ? WHERE rowid = ?", up, "reresolve")) return false;
    for (const auto& [rowid, v] : updates) {
        sqlite3_reset(up.st);
        Binds b;
        b(sqlite3_bind_text(up.st, 1, variants[v].c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_int64(up.st, 2, rowid));
        if (!w.bound(b, "reresolve") || !w.done(up, "reresolve")) return false;
    }
    changed = updates.size();
    return true;
}

struct Adopted {
    bool wiped = false;          ///< rows from another parser version: all dropped
    size_t suspect = 0;          ///< rows dropped for re-reading by validation
    size_t variants_changed = 0; ///< chunk variants re-resolved for this template
    size_t clue_reread = 0;      ///< MODL/mapc rows dropped for re-reading their clues
};

/// The clue rows of the entries listed in temp.<table>, deleted with them.
std::string delete_rows_in(const char* temp_table) {
    std::string out;
    for (const char* t : {"entries", "chunks", "clue_reads", "model_textures", "map_models"})
        out += std::string("DELETE FROM ") + t + " WHERE base_id IN (SELECT base_id FROM temp." + temp_table + ");";
    return out;
}

/// Makes the working file's rows trustworthy for this build, then stamps it working --
/// one transaction (review R20 #6, #12). Rows are reused only under a provenance that
/// matches: another parser version drops them all; unstamped rows (a legacy index, or a
/// build before provenance was stamped) are validated and the suspect ones dropped, so
/// they are re-read; a different template re-resolves variants in place. Whatever this
/// file was before, it is not complete now; the legacy keys go too, so an older reader
/// that opens it sees no stamp at all.
bool adopt_working(Db& w, const ArchiveIdentity& id, const std::string& dat_path, const Provenance& want,
                   const json& tpl, const std::string& gen_id, bool full, Adopted& a) {
    if (!w.exec("BEGIN IMMEDIATE", "begin_working")) return false;
    auto body = [&]() -> bool {
        std::map<std::string, std::string> meta;
        if (!read_meta(w, meta, "adopt")) return false;
        const GenerationInfo g = classify_generation(meta);
        if (!g.parser_version.empty() && g.parser_version != want.parser) {
            if (!w.exec("DELETE FROM entries; DELETE FROM chunks; DELETE FROM clue_reads; DELETE FROM model_textures;"
                        "DELETE FROM map_models;",
                        "adopt"))
                return false;
            a.wiped = true;
        } else {
            int64_t n = 0;
            if (!w.exec("CREATE TEMP TABLE IF NOT EXISTS suspect(base_id INTEGER PRIMARY KEY); DELETE FROM temp.suspect;",
                        "adopt"))
                return false;
            const char* find = g.parser_version.empty()
                                   ? kSuspectRows
                                   : "INSERT OR IGNORE INTO temp.suspect SELECT base_id FROM entries "
                                     "WHERE error LIKE 'read:%'";
            if (!w.exec(find, "adopt") || !w.exec(delete_rows_in("suspect").c_str(), "adopt") ||
                !w.scalar_int("SELECT COUNT(*) FROM temp.suspect", n, "adopt") ||
                !w.exec("DROP TABLE temp.suspect", "adopt"))
                return false;
            a.suspect = static_cast<size_t>(n);
            if (g.template_digest != want.tpl && !reresolve_variants(w, tpl, a.variants_changed)) return false;
        }
        // Clue rows (index_builder.h): a MODL or mapc entry this build can read clues
        // from but that has none (an index from before the tables, or rows written
        // without a reader or a template), whose clues were read from other bytes (a
        // builder that predates the tables re-read the entry), or whose clues another
        // reader revision or template read (review R25 H1), is read again. Each row
        // carries its own provenance, so a build in between -- without clues, by an older
        // builder, or cancelled -- cannot make old rows look current.
        if (want.clues) {
            int64_t n = 0;
            Stmt find;
            Binds b;
            if (!w.exec("CREATE TEMP TABLE IF NOT EXISTS clue_redo(base_id INTEGER PRIMARY KEY);"
                        "DELETE FROM temp.clue_redo;",
                        "adopt") ||
                !w.prepare("INSERT INTO temp.clue_redo SELECT e.base_id FROM entries e "
                           "LEFT JOIN clue_reads r ON r.base_id = e.base_id "
                           "WHERE e.type = 'packfile' AND e.container IN ('MODL','mapc') AND (r.base_id IS NULL "
                           "OR r.fingerprint IS NOT e.fingerprint OR r.provenance IS NOT ?)",
                           find, "adopt"))
                return false;
            b(sqlite3_bind_text(find.st, 1, want.clue.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "adopt") || !w.done(find, "adopt") || !w.exec(delete_rows_in("clue_redo").c_str(), "adopt") ||
                !w.scalar_int("SELECT COUNT(*) FROM temp.clue_redo", n, "adopt") ||
                !w.exec("DROP TABLE temp.clue_redo", "adopt"))
                return false;
            a.clue_reread = static_cast<size_t>(n);
        }
        return put_meta(w, {{kMetaSchemaVersion, kIndexSchemaVersion},
                            {kMetaGenerationState, "working"},
                            {kMetaArchiveRevision, id.to_string()},
                            {kMetaParserVersion, want.parser},
                            {kMetaTemplateDigest, want.tpl},
                            {kMetaGenerationId, gen_id},
                            {kMetaBuildKind, full ? "full" : "incremental"},
                            {"dat_path", dat_path}}) &&
               w.exec("COMMIT", "commit_working");
    };
    if (!body()) {
        w.rollback();
        return false;
    }
    return true;
}

/// One transaction: reconcile against the archive, verify, stamp complete. Polls
/// @p cancel; a cancel rolls the transaction back (Db::cancelled set).
bool complete_generation(Db& w, const Gw2Dat& dat, const ArchiveIdentity& id, const BuildOptions& opt,
                         const Provenance& prov, const std::string& gen_id, const std::atomic<bool>* cancel) {
    const sqlite3_int64 n = static_cast<sqlite3_int64>(dat.mft_data_list.size());
    auto stop_requested = [&](size_t i) {
        if ((i & 0x1FFF) != 0 || !cancel || !cancel->load()) return false;
        w.cancelled = true;
        return !w.fail("cancelled", "cancelled during reconciliation");
    };
    if (!w.exec("BEGIN IMMEDIATE", "begin_complete")) return false;
    auto body = [&]() -> bool {
        // Rows past the archive's end (a patch that shrank the MFT) and their chunks.
        for (const char* sql : {"DELETE FROM entries WHERE base_id < 1 OR base_id > ?",
                                "DELETE FROM chunks WHERE base_id < 1 OR base_id > ?"}) {
            Stmt st;
            Binds b;
            if (!w.prepare(sql, st, "reconcile_rows")) return false;
            b(sqlite3_bind_int64(st.st, 1, n));
            if (!w.bound(b, "reconcile_rows") || !w.done(st, "reconcile_rows")) return false;
        }
        // Clue rows of no MODL / mapc entry: past the end, orphaned, or of an entry that
        // a patch turned into something else.
        if (!w.exec("DELETE FROM clue_reads WHERE base_id NOT IN (SELECT base_id FROM entries"
                    " WHERE type = 'packfile' AND container IN ('MODL','mapc'));"
                    "DELETE FROM model_textures WHERE base_id NOT IN (SELECT base_id FROM entries"
                    " WHERE type = 'packfile' AND container = 'MODL');"
                    "DELETE FROM map_models WHERE base_id NOT IN (SELECT base_id FROM entries"
                    " WHERE type = 'packfile' AND container = 'mapc');",
                    "reconcile_clues"))
            return false;
        // The mapping, wholesale from this archive's canonical file-id table (gw2dat.h:
        // one pair per fileId). Per-row resume cannot see a
        // fileId move between two unchanged entries; this can.
        if (!w.exec("DELETE FROM file_ids", "reconcile_file_ids")) return false;
        size_t pairs = 0;
        {
            Stmt st;
            if (!w.prepare("INSERT OR REPLACE INTO file_ids(file_id,base_id) VALUES(?,?)", st, "insert_file_id"))
                return false;
            for (const MftFileIdData& p : dat.mft_file_id_data_list) {
                if (stop_requested(pairs)) return false;
                // Every canonical pair, a baseId past the last row included: the native
                // lookups answer "found, not valid" for it, and so does the index (R20 #7).
                sqlite3_reset(st.st);
                Binds b;
                b(sqlite3_bind_int64(st.st, 1, p.file_id));
                b(sqlite3_bind_int64(st.st, 2, p.base_id));
                if (!w.bound(b, "insert_file_id") || !w.done(st, "insert_file_id")) return false;
                ++pairs;
            }
        }
        // Every baseId 1..N present, each with this archive's fingerprint and no recorded
        // read error. Rows seeded from an older index or resumed from an older run are
        // only trusted through this.
        {
            Stmt st;
            if (!w.prepare("SELECT base_id, fingerprint, error FROM entries ORDER BY base_id", st, "verify"))
                return false;
            sqlite3_int64 expect = 1;
            int rc;
            while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
                if (stop_requested(static_cast<size_t>(expect))) return false;
                const sqlite3_int64 b = sqlite3_column_int64(st.st, 0);
                if (b != expect) return w.fail("verify", "baseId " + std::to_string(expect) + " is missing");
                const unsigned char* fp = sqlite3_column_text(st.st, 1);
                if (!fp || fingerprint_of(dat.mft_data_list[static_cast<size_t>(b - 1)]) !=
                               reinterpret_cast<const char*>(fp))
                    return w.fail("verify", "baseId " + std::to_string(b) + " does not match the archive");
                const unsigned char* er = sqlite3_column_text(st.st, 2);
                if (er && std::strncmp(reinterpret_cast<const char*>(er), "read:", 5) == 0)
                    return w.fail("verify", "baseId " + std::to_string(b) + " records an archive read error");
                ++expect;
            }
            if (rc != SQLITE_DONE) return w.sql_fail("verify", rc);
            if (expect != n + 1)
                return w.fail("verify", std::to_string(expect - 1) + " of " + std::to_string(n) + " entries present");
            if (injected(w.hooks, "verify")) return w.fail("verify", "injected failure");
        }
        if (pairs != id.file_ids)
            return w.fail("verify", std::to_string(pairs) + " file ids, the revision says " +
                                        std::to_string(id.file_ids));
        // The clue tables are stamped only when this build read clues and every MODL and
        // mapc entry has its clue_reads row, read from its current bytes by this build's
        // reader and template (review R25 H1); otherwise readers leave them alone.
        int64_t uncovered = 1;
        if (prov.clues) {
            Stmt st;
            Binds b;
            if (!w.prepare("SELECT COUNT(*) FROM entries e WHERE e.type = 'packfile' AND e.container IN "
                           "('MODL','mapc') AND NOT EXISTS (SELECT 1 FROM clue_reads r WHERE r.base_id = e.base_id "
                           "AND r.fingerprint = e.fingerprint AND r.provenance = ?)",
                           st, "verify_clues"))
                return false;
            b(sqlite3_bind_text(st.st, 1, prov.clue.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "verify_clues")) return false;
            const int rc = sqlite3_step(st.st);
            if (rc != SQLITE_ROW) return w.sql_fail("verify_clues", rc);
            uncovered = sqlite3_column_int64(st.st, 0);
        }
        std::vector<std::pair<std::string, std::string>> stamp = {
            {kMetaSchemaVersion, kIndexSchemaVersion},
            {kMetaGenerationState, "complete"},
            {kMetaArchiveRevision, id.to_string()},
            {kMetaParserVersion, prov.parser},
            {kMetaTemplateDigest, prov.tpl},
            {kMetaGenerationId, gen_id},
            {kMetaBuildKind, opt.full ? "full" : "incremental"},
            {"dat_path", opt.dat_path},
            {"dat_size", std::to_string(dat.file_info.file_size)},
            {"mft_entries", std::to_string(n)},
            {"dat_fingerprint", castlemist::db::fingerprint_of(dat).to_string()},
            {"file_id_count", std::to_string(pairs)},
            {"completed_at", std::to_string(static_cast<long long>(std::time(nullptr)))}};
        if (prov.clues && uncovered == 0) {
            stamp.emplace_back(kMetaClueTables, "1");
            stamp.emplace_back(kMetaClueProvenance, prov.clue);
        }
        return put_meta(w, stamp) && w.exec("COMMIT", "commit_complete");
    };
    if (!body()) {
        w.rollback();
        return false;
    }
    return true;
}

/// Checkpoint the WAL into the file, switch to a rollback journal (the published file
/// is then one self-contained file), and close -- each step checked.
bool finalize_complete(Db& w) {
    {
        Stmt st;
        if (!w.prepare("PRAGMA wal_checkpoint(TRUNCATE)", st, "checkpoint")) return false;
        if (injected(w.hooks, "checkpoint")) return w.fail("checkpoint", "injected failure");
        int rc = sqlite3_step(st.st);
        if (rc != SQLITE_ROW) return w.sql_fail("checkpoint", rc);
        if (sqlite3_column_int(st.st, 0) != 0) return w.fail("checkpoint", "busy: another connection holds the WAL");
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
        }
        if (rc != SQLITE_DONE) return w.sql_fail("checkpoint", rc);
    }
    std::string mode;
    if (!w.scalar("PRAGMA journal_mode=DELETE", mode, "journal_delete")) return false;
    if (mode != "delete") return w.fail("journal_delete", "journal_mode is " + mode + ", not delete");
    return w.close();
}

/// The producers' payload cap (review R25 M4): clue rows made an entry's result up to
/// about half a MiB, and the workers can outrun the writer, so the queue is bounded by
/// what it holds, not by how many results.
constexpr size_t kQueueBytes = 64u << 20;

/// What a queued result holds, roughly: its vectors and strings, not the allocator's
/// overhead.
size_t payload_bytes(const EntryResult& r) {
    size_t n = sizeof(EntryResult) + r.magic.size() + r.type.size() + r.container.size() + r.error.size() +
               r.fingerprint.size() + r.file_ids.size() * sizeof(uint32_t) + r.textures.size() * sizeof(uint32_t) +
               r.placements.size() * sizeof(r.placements[0]);
    for (const ChunkInfo& c : r.chunks) n += sizeof(ChunkInfo) + c.fourcc.size() + c.variant.size();
    return n;
}

/// The workers' results on their way to the one writer, at most `cap` payload bytes of
/// them. A full queue makes a producer wait (backpressure) -- except an empty queue,
/// which always takes the next result, so one oversized entry cannot stall the build.
/// The wait wakes when the writer takes a result, when the queue is stopped (the writer
/// failed), and at least every 50 ms to look at the cancel flag; a result that could not
/// be queued is dropped, and its entry is read again by the next build.
struct Queue {
    std::mutex m; std::condition_variable cv, space;
    std::queue<std::pair<EntryResult, size_t>> q;
    size_t bytes = 0, cap = kQueueBytes;
    bool done = false, stopped = false;
    std::function<void(size_t)> on_queued;  // BuildTestHooks::queued
    bool push(EntryResult&& r, const std::function<bool()>& give_up) {
        const size_t n = payload_bytes(r);
        size_t now = 0;
        {
            std::unique_lock<std::mutex> l(m);
            while (!stopped && !q.empty() && bytes + n > cap) {
                if (give_up()) return false;
                space.wait_for(l, std::chrono::milliseconds(50));
            }
            if (stopped) return false;
            q.emplace(std::move(r), n);
            bytes += n;
            now = bytes;
        }
        cv.notify_one();
        if (on_queued) on_queued(now);
        return true;
    }
    bool pop(EntryResult& out) {
        {
            std::unique_lock<std::mutex> l(m);
            cv.wait(l, [&] { return !q.empty() || done; });
            if (q.empty()) return false;
            out = std::move(q.front().first);
            bytes -= q.front().second;
            q.pop();
        }
        space.notify_all();
        return true;
    }
    void finish() { { std::lock_guard<std::mutex> l(m); done = true; } cv.notify_all(); }
    /// The writer failed: no more results are taken, and waiting producers give up.
    void stop() { { std::lock_guard<std::mutex> l(m); stopped = true; } space.notify_all(); }
};

/// The batch statements of the writer.
struct RowWriter {
    Db& w;
    const std::string clue_prov;  // Provenance::clue
    Stmt ins_entry, del_chunks, ins_chunk;
    Stmt del_clue_read, del_textures, del_placements, ins_clue_read, ins_texture, ins_placement;
    RowWriter(Db& db, std::string prov) : w(db), clue_prov(std::move(prov)) {}
    bool prepare() {
        return w.prepare("INSERT OR REPLACE INTO entries(base_id,offset,size,comp_flag,crc,mft_usize,fingerprint,"
                         "actually_compressed,size_stripped,size_final,uncompressed_size,magic,type,container,"
                         "error) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                         ins_entry, "prepare") &&
               w.prepare("DELETE FROM chunks WHERE base_id=?", del_chunks, "prepare") &&
               w.prepare("INSERT INTO chunks(base_id,seq,fourcc,version,struct_variant,chunk_size) "
                         "VALUES(?,?,?,?,?,?)",
                         ins_chunk, "prepare") &&
               w.prepare("DELETE FROM clue_reads WHERE base_id=?", del_clue_read, "prepare") &&
               w.prepare("DELETE FROM model_textures WHERE base_id=?", del_textures, "prepare") &&
               w.prepare("DELETE FROM map_models WHERE base_id=?", del_placements, "prepare") &&
               w.prepare("INSERT INTO clue_reads(base_id,status,fingerprint,provenance) VALUES(?,?,?,?)",
                         ins_clue_read, "prepare") &&
               w.prepare("INSERT INTO model_textures(base_id,texture_file_id) VALUES(?,?)", ins_texture, "prepare") &&
               w.prepare("INSERT INTO map_models(base_id,model_file_id,placements) VALUES(?,?,?)", ins_placement,
                         "prepare");
    }
    /// The entry's clue rows are replaced with it, like its chunks: a row read without a
    /// clue reader leaves none (and is read again by a build that has one). Only models
    /// and maps have clue rows; an entry a patch turned into something else loses its
    /// rows when the generation completes (reconcile_clues). The clue_reads row (with
    /// its fingerprint and provenance) and the payload rows are written in one batch
    /// transaction; each insert is its own checked site ("insert_clue_read",
    /// "insert_clue_texture", "insert_clue_placement") so the tests can fail between them.
    bool write_clues(const EntryResult& r) {
        if (r.type != "packfile" || !is_clue_container(r.container)) return true;
        for (Stmt* del : {&del_clue_read, &del_textures, &del_placements}) {
            sqlite3_reset(del->st);
            Binds d;
            d(sqlite3_bind_int64(del->st, 1, r.base_id));
            if (!w.bound(d, "delete_clues") || !w.done(*del, "delete_clues")) return false;
        }
        if (!r.clue_read) return true;
        {
            sqlite3_reset(ins_clue_read.st);
            Binds b;
            b(sqlite3_bind_int64(ins_clue_read.st, 1, r.base_id));
            b(sqlite3_bind_int(ins_clue_read.st, 2, static_cast<int>(r.clue_status)));
            b(sqlite3_bind_text(ins_clue_read.st, 3, r.fingerprint.c_str(), -1, SQLITE_TRANSIENT));
            b(sqlite3_bind_text(ins_clue_read.st, 4, clue_prov.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "bind_clues") || !w.done(ins_clue_read, "insert_clue_read")) return false;
        }
        for (uint32_t t : r.textures) {
            sqlite3_reset(ins_texture.st);
            Binds b;
            b(sqlite3_bind_int64(ins_texture.st, 1, r.base_id));
            b(sqlite3_bind_int64(ins_texture.st, 2, t));
            if (!w.bound(b, "bind_clues") || !w.done(ins_texture, "insert_clue_texture")) return false;
        }
        for (const auto& [model, n] : r.placements) {
            sqlite3_reset(ins_placement.st);
            Binds b;
            b(sqlite3_bind_int64(ins_placement.st, 1, r.base_id));
            b(sqlite3_bind_int64(ins_placement.st, 2, model));
            b(sqlite3_bind_int64(ins_placement.st, 3, n));
            if (!w.bound(b, "bind_clues") || !w.done(ins_placement, "insert_clue_placement")) return false;
        }
        return true;
    }
    bool write(const EntryResult& r) {
        sqlite3_stmt* e = ins_entry.st;
        sqlite3_reset(e);
        Binds b;
        b(sqlite3_bind_int64(e, 1, r.base_id));
        b(sqlite3_bind_int64(e, 2, static_cast<sqlite3_int64>(r.offset)));
        b(sqlite3_bind_int64(e, 3, r.size));
        b(sqlite3_bind_int(e, 4, r.comp_flag));
        b(sqlite3_bind_int64(e, 5, r.crc));
        b(sqlite3_bind_int64(e, 6, r.mft_usize));
        b(sqlite3_bind_text(e, 7, r.fingerprint.c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_int(e, 8, r.actually_compressed));
        b(sqlite3_bind_int64(e, 9, r.size_stripped));
        b(sqlite3_bind_int64(e, 10, r.size_final));
        // uncompressed_size: the canonical, unambiguously-named decompressed byte
        // count (same value as size_final, which stays for backward compat). NB
        // this is NOT mft_usize -- the MFT header's own field is 0 for every
        // compressed entry (99.4% of a retail dat), so it cannot be used here.
        b(sqlite3_bind_int64(e, 11, r.size_final));
        b(sqlite3_bind_text(e, 12, r.magic.c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_text(e, 13, r.type.c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_text(e, 14, r.container.c_str(), -1, SQLITE_TRANSIENT));
        b(sqlite3_bind_text(e, 15, r.error.c_str(), -1, SQLITE_TRANSIENT));
        if (!w.bound(b, "bind_entry") || !w.done(ins_entry, "insert_entry")) return false;

        // The entry's chunk rows are replaced with it. (Its fileIds are rebuilt for the
        // whole archive when the generation completes.)
        sqlite3_reset(del_chunks.st);
        Binds d;
        d(sqlite3_bind_int64(del_chunks.st, 1, r.base_id));
        if (!w.bound(d, "delete_chunks") || !w.done(del_chunks, "delete_chunks")) return false;
        for (size_t s = 0; s < r.chunks.size(); ++s) {
            const auto& c = r.chunks[s];
            sqlite3_stmt* ic = ins_chunk.st;
            sqlite3_reset(ic);
            Binds cb;
            cb(sqlite3_bind_int64(ic, 1, r.base_id));
            cb(sqlite3_bind_int(ic, 2, static_cast<int>(s)));
            cb(sqlite3_bind_text(ic, 3, c.fourcc.c_str(), -1, SQLITE_TRANSIENT));
            cb(sqlite3_bind_int(ic, 4, c.version));
            cb(sqlite3_bind_text(ic, 5, c.variant.c_str(), -1, SQLITE_TRANSIENT));
            cb(sqlite3_bind_int64(ic, 6, c.size));
            if (!w.bound(cb, "bind_chunk") || !w.done(ins_chunk, "insert_chunk")) return false;
        }
        return write_clues(r);
    }
};

std::string new_generation_id() {
    std::random_device rd;
    std::string s;
    char b[9];
    for (int i = 0; i < 4; ++i) {
        std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(rd()));
        s += b;
    }
    return s;
}

/// The struct template: its bytes' digest (provenance) and the parsed JSON.
bool load_template(const std::string& path, json& tpl, std::string& digest, std::string& why) {
    tpl = json::object();
    digest = kNoTemplate;
    if (path.empty()) return true;
    std::ifstream t(path, std::ios::binary);
    if (!t) {
        why = "cannot open struct template: " + path;
        return false;
    }
    const std::string bytes((std::istreambuf_iterator<char>(t)), std::istreambuf_iterator<char>());
    if (t.bad()) {
        why = "cannot read struct template: " + path;
        return false;
    }
    try {
        tpl = json::parse(bytes);
    } catch (const std::exception& ex) {
        why = std::string("struct template JSON: ") + ex.what();
        return false;
    }
    digest = sha256_hex(bytes.data(), bytes.size());
    return true;
}

/// Everything a build or a publication needs before it may touch the destination: the
/// canonical paths, the lock, the archive pin and the alias check.
struct Session {
    Paths P;
    DestinationLock lock;
    ArchivePin pin;
};
bool open_session(Session& s, const std::string& db_path, const std::string& dat_path,
                  const std::string& template_path, std::string& why) {
    return resolve_paths(db_path, s.P, why) && s.lock.acquire(s.P, why) && s.pin.open(dat_path, why) &&
           check_aliases(s.P, s.pin, template_path, why);
}

} // namespace

const char* to_string(BuildOutcome o) {
    switch (o) {
    case BuildOutcome::Completed: return "completed";
    case BuildOutcome::Cancelled: return "cancelled";
    case BuildOutcome::Failed: return "failed";
    case BuildOutcome::PendingPromotion: return "pending promotion";
    case BuildOutcome::ReplacedUnverified: return "replaced, unverified";
    }
    return "?";
}

std::string working_index_path(const std::string& db_path) { return db_path + ".working"; }

bool is_clue_container(const std::string& container) { return container == "MODL" || container == "mapc"; }

BuildResult publish_index(const std::string& db_path, const std::string& dat_path, const std::string& generation_id,
                          const BuildTestHooks* hooks, const std::atomic<bool>* cancel) {
    auto failed = [](std::string m) { return result(BuildOutcome::Failed, std::move(m)); };
    Session s;
    std::string why;
    if (!open_session(s, db_path, dat_path, {}, why)) return failed(why);
    switch (working_owner(s.P.working, why)) {
    case Owner::NotOurs:
    case Owner::Error: return failed(why);
    case Owner::Ours: return publish_working(s.P, dat_path, hooks, cancel, generation_id, false);
    case Owner::Missing: break;
    }
    // Nothing pending. Completed only if db_path already holds a complete, verified
    // generation of this archive -- and, when one is named, that generation.
    std::string err;
    const auto id = read_archive_identity(dat_path, err);
    if (!id) return failed(err);
    const ProbeResult pr = probe_index(s.P.out, hooks, "open_target");
    if (pr.kind == Probe::Ok && complete_for(pr.g, *id, nullptr, &why) &&
        (generation_id.empty() || pr.g.gen.generation_id == generation_id))
        return result(BuildOutcome::Completed, "", pr.g.gen.generation_id);
    return failed("nothing to publish: no working index beside " + s.P.out_u8 +
                  (pr.kind == Probe::Ok && why.empty() ? std::string(", and it holds another generation")
                                                       : why.empty() ? std::string() : " (" + why + ")"));
}

BuildResult build_index(const BuildOptions& opt,
                        const std::function<void(const BuildProgress&)>& on_progress,
                        const std::atomic<bool>* cancel) {
    const BuildTestHooks* hooks = opt.hooks;
    const size_t batch_rows = hooks && hooks->batch_rows ? hooks->batch_rows : 20000;
    const size_t progress_every = hooks && hooks->progress_every ? hooks->progress_every : 500;
    auto cancelled = [&] { return cancel && cancel->load(); };
    auto report = [&](const BuildProgress& p) { if (on_progress) on_progress(p); };
    auto failed = [](std::string m, std::string gen = {}) {
        return result(BuildOutcome::Failed, std::move(m), std::move(gen));
    };

    if (opt.dat_path.empty() || opt.db_path.empty()) return failed("both a .dat and an output .db path are required");

    json tpl;
    Provenance want{kParserVersion, kNoTemplate};
    std::string why;
    if (!load_template(opt.template_path, tpl, want.tpl, why)) return failed(why);
    want.clues = static_cast<bool>(opt.clues) && !opt.template_path.empty();
    if (want.clues) want.clue = clue_provenance_of(opt.clue_revision, want.tpl);
    const ClueReader* clues = want.clues ? &opt.clues : nullptr;

    Session s;
    if (!open_session(s, opt.db_path, opt.dat_path, opt.template_path, why)) return failed(why);
    const Paths& P = s.P;

    {
        BuildProgress p; p.loading_mft = true;
        report(p);
    }
    Gw2Dat dat;
    try { load_dat_file(dat, opt.dat_path); }
    catch (const std::exception& ex) { return failed(std::string("cannot load archive: ") + ex.what()); }
    const size_t N = dat.mft_data_list.size();
    const ArchiveIdentity id = archive_identity_of(dat);

    // What is at db_path now: a castlemist index, or nothing. A hot journal or WAL beside
    // it is recovered by SQLite first (a read-only connection cannot roll a hot journal
    // back, so it could not classify the file). Publication repeats all of this.
    {
        std::vector<std::string> present;
        if (!sidecars_of(P.out, present, why)) return failed(why);
        if (!present.empty()) {
            std::string cwhy;
            if (make_self_contained(P.out, nullptr, cwhy) == Contained::Error && !opt.replace_damaged)
                return failed(P.out_u8 + " " + cwhy);
        }
    }
    const ProbeResult dest = probe_index(P.out, hooks, "probe_dest");
    bool busy = false;
    if (!replaceable(dest, opt.replace_damaged, P.out_u8, why, busy)) return failed(why);
    const bool have_dest = dest.kind == Probe::Ok;

    Owner owner = working_owner(P.working, why);
    if (owner == Owner::NotOurs || owner == Owner::Error) return failed(why);

    // A pending candidate first: a complete working generation of this revision and
    // provenance is newer than anything published, so it is published, not deleted.
    if (owner == Owner::Ours) {
        Db probe;
        std::string check;
        std::map<std::string, std::string> meta;
        const bool readable = probe.open(P.working, SQLITE_OPEN_READWRITE, "open_working") &&
                              probe.scalar("PRAGMA quick_check", check, "quick_check") &&
                              read_meta(probe, meta, "quick_check");
        const int code = probe.rc & 0xFF;
        if (!readable && (code == SQLITE_BUSY || code == SQLITE_LOCKED))
            return failed("the working index " + utf8_of(P.working) + " is in use: " + probe.err);
        if (!readable && probe.err.find("injected") != std::string::npos) return failed(probe.err);
        const bool intact = readable && check == "ok";
        if (!probe.close()) return failed(probe.err);
        if (!intact) {
            // Ours and unreadable: start over rather than trust it.
            if (!remove_db_files(P.working, why)) return failed(why);
            owner = Owner::Missing;
        } else {
            const GenerationInfo g = classify_generation(meta);
            const auto kind = meta.find(kMetaBuildKind);
            const bool was_full = kind != meta.end() && kind->second == "full";
            if (g.state == IndexGeneration::Complete && g.revision && *g.revision == id &&
                g.parser_version == want.parser && g.template_digest == want.tpl &&
                (!want.clues || (g.clue_tables && g.clue_provenance == want.clue)) &&
                (!opt.full || was_full)) {
                BuildProgress p; p.total = N; p.skipped = N; p.publishing = true;
                report(p);
                return publish_working(P, opt.dat_path, hooks, cancel, g.generation_id, opt.replace_damaged);
            }
            if (opt.full) {
                if (!remove_db_files(P.working, why)) return failed(why);
                owner = Owner::Missing;
            }
        }
    }

    // Already published for exactly this archive revision and provenance: nothing to do.
    if (!opt.full && have_dest && complete_for(dest.g, id, &want, nullptr)) {
        if (owner == Owner::Ours && !remove_db_files(P.working, why)) return failed(why);
        BuildProgress p; p.total = N; p.skipped = N;
        report(p);
        return result(BuildOutcome::Completed, "", dest.g.gen.generation_id);
    }

    // A fresh working file: orphaned sidecars at its name (no database beside them) would
    // be applied to it, so they go first.
    if (owner == Owner::Missing)
        for (const char* sfx : kSidecars)
            if (!remove_checked(sidecar(P.working, sfx), why)) return failed(why);

    const std::string gen_id = new_generation_id();
    Db w;
    w.hooks = hooks;
    if (!open_working(w, P.working)) return failed(w.err);
    if (owner == Owner::Missing && !opt.full && have_dest) seed_working(w, P.out);
    Adopted adopted;
    if (!adopt_working(w, id, opt.dat_path, want, tpl, gen_id, opt.full, adopted)) return failed(w.err, gen_id);

    // Resumable: rows whose MFT fingerprint is unchanged are not re-read.
    std::unordered_map<uint32_t, std::string> existing;
    if (!opt.full) {
        Stmt st;
        if (!w.prepare("SELECT base_id, fingerprint FROM entries", st, "load_fingerprints")) return failed(w.err, gen_id);
        int rc;
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
            const unsigned char* fp = sqlite3_column_text(st.st, 1);
            existing[static_cast<uint32_t>(sqlite3_column_int64(st.st, 0))] =
                fp ? reinterpret_cast<const char*>(fp) : "";
        }
        if (rc != SQLITE_DONE) {
            w.sql_fail("load_fingerprints", rc);
            return failed(w.err, gen_id);
        }
    }

    const int nthreads = opt.threads > 0
                       ? opt.threads
                       : (int)std::max(2u, std::thread::hardware_concurrency());

    Queue queue;
    if (hooks && hooks->queue_bytes) queue.cap = hooks->queue_bytes;
    if (hooks) queue.on_queued = hooks->queued;
    std::atomic<bool> writer_failed{false};   // stop decompressing
    std::atomic<bool> archive_failed{false};  // an archive read failed: stop reading
    std::mutex archive_mutex;
    std::string archive_error;
    std::atomic<size_t> cursor{0}, processed{0}, skipped{0};
    auto worker = [&]() {
        ArchiveReader rd(opt.dat_path);
        for (;;) {
            if (cancelled() || writer_failed.load() || archive_failed.load()) break;
            size_t i = cursor.fetch_add(1);
            if (i >= N) break;
            const MftData& e = dat.mft_data_list[i];
            uint32_t base_id = (uint32_t)(i + 1);
            std::string fp = fingerprint_of(e);
            auto it = existing.find(base_id);
            if (it != existing.end() && it->second == fp) { skipped.fetch_add(1); continue; }
            EntryResult r;
            std::string rwhy;
            const bool framed = is_framed(dat, i);
            ReadFailure f = process_entry(rd, e, framed, base_id, tpl, clues, r, rwhy);
            if (f != ReadFailure::None) {  // once more, on a fresh handle: a transient error
                rd.reopen();
                f = process_entry(rd, e, framed, base_id, tpl, clues, r, rwhy);
            }
            if (f != ReadFailure::None) {
                std::lock_guard<std::mutex> l(archive_mutex);
                if (archive_error.empty())
                    archive_error =
                        f == ReadFailure::Crc
                            ? "Gw2.dat is damaged: baseId " + std::to_string(base_id) + " -- " + rwhy +
                                  ". Nothing was recorded for it. Repair the game (run Gw2-64.exe -repair), then "
                                  "build again; it resumes."
                            : "cannot read baseId " + std::to_string(base_id) + " from the archive: " + rwhy +
                                  ". Nothing was recorded for it and the build stopped; build again once the "
                                  "archive is readable (it resumes).";
                archive_failed.store(true);
                break;
            }
            // Waits while the writer's queue is full; a cancel or a failed writer drops the
            // result instead (nothing was written for it, so the next build reads it again).
            if (!queue.push(std::move(r), [&] { return cancelled() || writer_failed.load(); })) break;
            processed.fetch_add(1);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve((size_t)nthreads);
    for (int t = 0; t < nthreads; ++t) pool.emplace_back(worker);

    // Single writer, batched transactions, every operation checked. A failed batch is
    // rolled back whole; the batches before it stay committed and a later run resumes
    // from them. A cancel commits the rows already written (each is complete and
    // carries its fingerprint) and stops.
    size_t committed = 0;
    bool writer_ok = true;
    std::thread writer([&]() {
        RowWriter rw(w, want.clue);
        bool ok = rw.prepare() && w.exec("BEGIN", "begin_batch");
        bool in_tx = ok;
        size_t in_batch = 0;
        EntryResult r;
        while (ok && queue.pop(r)) {
            if (!rw.write(r)) { ok = false; break; }
            if (++in_batch >= batch_rows) {
                in_tx = false;
                ok = w.exec("COMMIT", "commit_batch");
                if (ok) { committed += in_batch; in_batch = 0; }
                if (ok && stop_at(hooks, "batch_committed")) ok = w.fail("batch_committed", "stopped");
                ok = ok && w.exec("BEGIN", "begin_batch");
                in_tx = ok;
            }
            if (ok && (committed + in_batch) % progress_every == 0) {
                BuildProgress p;
                p.total = N; p.processed = processed.load();
                p.skipped = skipped.load(); p.written = committed;
                report(p);
            }
        }
        if (ok && in_tx) {
            in_tx = false;
            ok = w.exec("COMMIT", "commit_batch");
            if (ok) committed += in_batch;
        }
        if (!ok) {
            w.rollback();
            writer_failed.store(true);
            queue.stop();             // waiting producers give up
            while (queue.pop(r)) { }  // let the workers finish
        }
        writer_ok = ok;
    });

    for (auto& t : pool) t.join();
    queue.finish();
    writer.join();

    auto progress_now = [&] {
        BuildProgress p;
        p.total = N; p.processed = processed.load(); p.skipped = skipped.load(); p.written = committed;
        return p;
    };
    if (!writer_ok) return failed(w.err, gen_id);  // published index untouched; committed batches resume
    if (archive_failed.load()) {
        if (!w.close()) return failed(w.err, gen_id);
        report(progress_now());
        return failed(archive_error + " The published index is untouched.", gen_id);
    }

    const std::string resumes = "The published index is untouched; the next build resumes from the working index.";
    if (cancelled()) {
        if (!w.close()) return failed(w.err, gen_id);
        report(progress_now());
        return result(BuildOutcome::Cancelled, "Cancelled after " + std::to_string(committed) + " rows. " + resumes,
                      gen_id);
    }

    {
        BuildProgress p = progress_now();
        p.publishing = true;
        report(p);
    }
    if (stop_at(hooks, "before_complete")) return failed("stopped before_complete", gen_id);

    // Revalidate the revision before completing: a patch that landed mid-build may have
    // moved bytes under rows already read. Such a working index is discarded.
    std::string err;
    auto now = read_archive_identity(opt.dat_path, err);
    if (!now) return failed(err, gen_id);  // unreadable is not changed: keep the work for the next run
    if (!(*now == id)) {
        if (!w.close() || !remove_db_files(P.working, why)) return failed(w.err.empty() ? why : w.err, gen_id);
        return failed("the archive changed during the build (game patched?); run the build again", gen_id);
    }
    if (!complete_generation(w, dat, id, opt, want, gen_id, cancel)) {
        if (w.cancelled) {
            if (!w.close()) return failed(w.err, gen_id);
            return result(BuildOutcome::Cancelled, "Cancelled while reconciling. " + resumes, gen_id);
        }
        return failed(w.err, gen_id);
    }
    if (!finalize_complete(w)) return failed(w.err, gen_id);
    report(progress_now());

    BuildResult r = publish_working(P, opt.dat_path, hooks, cancel, gen_id, opt.replace_damaged);
    if (r.generation_id.empty()) r.generation_id = gen_id;
    return r;
}

} // namespace castlemist::db
