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
#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/data_status.h"
#include "castlemist/db/sniff.h"

#include "sqlite3.h"

#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2_atex_inflate.hpp"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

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
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using nlohmann::json;

namespace castlemist::db {
namespace {

struct ChunkInfo { std::string fourcc; int version; std::string variant; uint32_t size; };

struct MipInfo { uint32_t width, height, flags; size_t bytes; };

struct TextureInfo {
    std::string fourcc, error;
    int format = -1;
    uint32_t width = 0, height = 0;
    size_t bytes = 0;
    std::vector<MipInfo> mips;
};

/// model_facts, behind its base_id: ModelFactsClue in this order.
#define CM_MODEL_FACT_COLUMNS \
    "meshes,triangles,vertices,size_x,size_y,size_z," \
    "glow,shapes,materials,clips,imports,particles,lights,streaks,lightning,bones"

struct EntryResult {
    uint32_t base_id = 0;
    uint64_t offset = 0;
    uint32_t size = 0;              // on-disk (stored) size
    uint16_t comp_flag = 0;
    uint32_t crc = 0;
    uint32_t mft_usize = 0;         // Unframed MFT size for stored entries
    int      actually_compressed = 0;
    uint32_t size_stripped = 0;     // after CRC32 strip
    uint32_t size_final = 0;        // after decompress (== stripped if not compressed)
    std::string magic, type, container, error, fingerprint;
    std::vector<uint32_t> file_ids;
    std::vector<ChunkInfo> chunks;
    bool clue_read = false;  // the clue reader ran: a clue_reads row is written
    ClueRead clue_status = ClueRead::Failed;
    std::vector<uint32_t> textures;
    std::vector<ModelMaterialClue> materials;
    std::vector<std::pair<uint32_t, uint32_t>> placements;
    std::vector<ManifestModelClue> manifest_models;
    std::string fact_kind;                  // entry_facts (EntryClues::kind, width, height)
    uint32_t fact_width = 0, fact_height = 0;
    std::vector<ClueLink> links;            // entry_links (EntryClues::links)
    std::vector<uint8_t> shape;             // model_shapes (EntryClues::shape)
    std::optional<ModelFactsClue> model;    // model_facts (EntryClues::model)
    TextureInfo texture;  // type "texture": its decoded surface (texture_metadata, texture_mips)
};

std::string fourcc_str(const uint8_t* b) {
    std::string s;
    for (int i = 0; i < 4; ++i) s.push_back((b[i] >= 32 && b[i] < 127) ? (char)b[i] : '.');
    return s;
}

// Sniff the decompressed bytes into a coarse type + container (sniff.h): a packfile's
// fourcc, a raw asnd's codec.
void classify(const std::vector<uint8_t>& d, EntryResult& r) {
    r.magic = payload_magic(d);
    Sniff s = sniff_payload(d);
    r.type = std::move(s.type);
    r.container = std::move(s.container);
}

// resolve_variant() lives in data_status.cpp: the template-staleness check
// resolves chunks by the same rule.

// Walk a packfile's chunk table: fourcc + version (rd16 at chunk-data start) + variant.
void parse_chunks(const std::vector<uint8_t>& d, const json& tpl, EntryResult& r) {
    // The walk is sniff.h's, so whoever asks "has it a GEOM chunk" reads what is stored here.
    for (PayloadChunk& c : payload_chunks(d))
        r.chunks.push_back({c.fourcc, c.version, resolve_variant(tpl, r.container, c.fourcc, c.version), c.size});
}

// Decode once on the worker. Only scalar metadata reaches the SQLite queue.
// Keep valid levels and the failure reason if a later mip is truncated.
void inspect_texture(const std::vector<uint8_t>& data, TextureInfo& info) {
    if (data.size() >= 8) info.fourcc = fourcc_str(data.data() + 4);
    if (data.size() >= 12) {
        info.width = data[8] | (data[9] << 8);
        info.height = data[10] | (data[11] << 8);
        if (!info.width || !info.height) {
            info.error = "ATEX: zero dimension";
            return;
        }
        // Bound worker allocations even if a damaged header advertises a huge surface.
        if (uint64_t(info.width) * info.height > 8192ull * 8192) {
            info.error = "ATEX: exceeds indexing limit of 64 Mi pixels";
            return;
        }
    }
    try {
        const auto texture = gw2atex::inflate(data.data(), data.size(), nullptr, nullptr, 32, true);
        info.format = texture.format;
        for (const auto& level : texture.levels) {
            info.mips.push_back({level.width, level.height, level.flags, level.data.size()});
            info.bytes += level.data.size();
        }
        if (!texture.complete) info.error = texture.error;
        else if (texture.levels.empty()) info.error = "ATEX: no decodable mip levels";
    } catch (const std::exception& ex) {
        info.error = ex.what();
    }
}

std::string fingerprint_of(const MftData& e) {
    char fp[96];
    std::snprintf(fp, sizeof fp, "%llu|%u|%u|%u",
                  (unsigned long long)e.offset, e.size, e.crc, e.compression_flag);
    return fp;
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

/// The clue reader on one clue entry (index_builder.h). Nothing it does can fail the build:
/// an exception, or rows over a cap, is ClueRead::Failed with no rows.
void read_clues(const ClueReader& reader, const std::vector<uint8_t>& bytes, const json& tpl, EntryResult& r) {
    r.clue_read = true;
    try {
        EntryClues c;
        reader(r.type, r.container, bytes, tpl, c);
        r.clue_status = c.status;
        if (c.status == ClueRead::Ok) {
            std::sort(c.textures.begin(), c.textures.end());
            c.textures.erase(std::unique(c.textures.begin(), c.textures.end()), c.textures.end());
            std::sort(c.placements.begin(), c.placements.end());
            // One row per file (the table's key): the first tag a file is listed with.
            std::sort(c.links.begin(), c.links.end());
            c.links.erase(std::unique(c.links.begin(), c.links.end(),
                                      [](const ClueLink& a, const ClueLink& b) { return a.file_id == b.file_id; }),
                          c.links.end());
            if (c.textures.size() > kMaxClueTextures || c.placements.size() > kMaxCluePlacements ||
                c.manifest_models.size() > kMaxClueManifestModels || c.links.size() > kMaxClueLinks ||
                c.materials.size() > kMaxClueMaterials || c.kind.size() > kMaxClueKindBytes ||
                c.shape.size() > kMaxClueShapeBytes) {
                r.clue_status = ClueRead::Failed;
                return;
            }
            size_t material_bytes = 0;
            for (const ModelMaterialClue& m : c.materials) material_bytes += m.data.size();
            if (material_bytes > kMaxClueMaterialBytes) {
                r.clue_status = ClueRead::Failed;
                return;
            }
            size_t path_bytes = 0;
            for (const auto& model : c.manifest_models) {
                if (model.asset_path.size() > kMaxClueManifestPathBytes - path_bytes) {
                    r.clue_status = ClueRead::Failed;
                    return;
                }
                path_bytes += model.asset_path.size();
            }
            r.textures = std::move(c.textures);
            r.materials = std::move(c.materials);
            r.placements = std::move(c.placements);
            r.manifest_models = std::move(c.manifest_models);
            r.fact_kind = std::move(c.kind);
            r.fact_width = c.width;
            r.fact_height = c.height;
            r.links = std::move(c.links);
            r.shape = std::move(c.shape);
            r.model = c.model;
        }
    } catch (...) {
        r.clue_status = ClueRead::Failed;
        r.textures.clear();
        r.materials.clear();
        r.placements.clear();
        r.manifest_models.clear();
        r.fact_kind.clear();
        r.fact_width = r.fact_height = 0;
        r.links.clear();
        r.shape.clear();
        r.model.reset();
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
    if (framed && castlemist::cmp::first_bad_block(raw) != castlemist::cmp::no_bad_block) {
        why = "its CRC32C framing does not match its bytes";
        return ReadFailure::Crc;
    }

    // size once the CRC that ends every 64 KB block is removed
    const size_t stripped_size = castlemist::cmp::unframed_size(raw.size());
    r.size_stripped = (uint32_t)stripped_size;
    if (stripped_size > castlemist::cmp::max_entry_output) {
        r.error = "entry-too-large";
        classify({}, r);
        return ReadFailure::None;
    }

    std::vector<uint8_t> final_bytes;
    if (e.compression_flag != 0 && stripped_size >= 8) {
        try {
            final_bytes = castlemist::cmp::decompress_entry(raw);
            r.actually_compressed = 1;
        } catch (const castlemist::cmp::entry_too_large&) {
            r.error = "entry-too-large";
            classify({}, r);
            return ReadFailure::None;
        } catch (const std::exception&) {
            // Flagged compressed but the payload is not a valid Method0 stream.
            r.actually_compressed = 0;
            r.error = "flagged-compressed-but-not";
            final_bytes = castlemist::cmp::strip_in_place(std::move(raw)); // index what it actually is
        }
    } else {
        final_bytes = castlemist::cmp::strip_in_place(std::move(raw));
    }
    std::vector<uint8_t>().swap(raw);  // the readers below use final_bytes: no worker needs to hold both
    r.size_final = (uint32_t)final_bytes.size();

    classify(final_bytes, r);
    if (r.type == "texture") inspect_texture(final_bytes, r.texture);
    if (r.type == "packfile") parse_chunks(final_bytes, tpl, r);
    if (clues && is_clue_entry(r.type, r.container)) read_clues(*clues, final_bytes, tpl, r);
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

bool sharing_error(DWORD e) {
    return e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION;
}

bool sqlite_busy(int rc, DWORD win_rc) {
    const int primary = rc & 0xFF;
    return primary == SQLITE_BUSY || primary == SQLITE_LOCKED ||
           ((primary == SQLITE_CANTOPEN || primary == SQLITE_IOERR || primary == SQLITE_READONLY) &&
            sharing_error(win_rc));
}

fs::path sidecar(const fs::path& p, const char* suffix) {
    fs::path out = p;
    out += suffix;
    return out;
}

constexpr const char* kSidecars[] = {"-journal", "-wal", "-shm"};

/// Whether @p p exists, checked: a permission or I/O error is an error, not "absent".
enum class Exists { No, Yes, Error };
Exists exists_checked(const fs::path& p, std::string& why, DWORD* win_rc = nullptr) {
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return Exists::Yes;
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Exists::No;
    if (win_rc) *win_rc = e;
    why = "cannot check " + utf8_of(p) + " (" + win_error(e) + ")";
    return Exists::Error;
}

/// The SQLite sidecars present beside @p p (review R20 #4). False with @p why when one
/// cannot be checked.
bool sidecars_of(const fs::path& p, std::vector<std::string>& present, std::string& why,
                 DWORD* win_rc = nullptr) {
    present.clear();
    for (const char* s : kSidecars) {
        switch (exists_checked(sidecar(p, s), why, win_rc)) {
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
bool remove_checked(const fs::path& p, std::string& why, DWORD* win_rc = nullptr) {
    if (DeleteFileW(p.c_str())) return true;
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
    if (win_rc) *win_rc = e;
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
    DWORD win_rc = 0;        ///< VFS error, when the failure came from Windows
    bool cancelled = false;  ///< the failure was a cancellation, not an error

    Db() = default;
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;
    ~Db() {
        if (db) sqlite3_close_v2(db);  // error paths only: the success paths call close()
    }

    bool fail(const char* site, const std::string& why, int code = SQLITE_ERROR, DWORD os_error = 0) {
        if (err.empty()) {
            err = std::string(site) + ": " + why;
            rc = code;
            win_rc = os_error;
        }
        return false;
    }
    bool sql_fail(const char* site, int code) {
        return fail(site, db ? sqlite3_errmsg(db) : sqlite3_errstr(code), code,
                    db ? static_cast<DWORD>(sqlite3_system_errno(db)) : 0);
    }
    bool open(const fs::path& p, int flags, const char* site, int busy_ms = 2000) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        const int r = sqlite3_open_v2(utf8_of(p).c_str(), &db, flags, nullptr);
        if (r != SQLITE_OK) {
            const std::string m = db ? sqlite3_errmsg(db) : sqlite3_errstr(r);
            const int ext = db ? sqlite3_errcode(db) : r;
            const DWORD os_error = db ? static_cast<DWORD>(sqlite3_system_errno(db)) : 0;
            sqlite3_close_v2(db);
            db = nullptr;
            return fail(site, m, ext, os_error);
        }
        sqlite3_busy_timeout(db, busy_ms);
        return true;
    }
    bool exec(const char* sql, const char* site) {
        if (injected(hooks, site)) return fail(site, "injected failure");
        char* msg = nullptr;
        const int r = sqlite3_exec(db, sql, nullptr, nullptr, &msg);
        const std::string m = msg ? msg : sqlite3_errstr(r);
        sqlite3_free(msg);
        return r == SQLITE_OK || fail(site, m, r, static_cast<DWORD>(sqlite3_system_errno(db)));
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

/// SQLite's page cache for a connection that writes or checks a whole index. Its default (2 MB)
/// reads the 400 MB file from disk many times over; 96 MB is nearly as fast as 256. Freed when the
/// connection closes.
bool set_page_cache(Db& d) { return d.exec("PRAGMA cache_size=-98304", "page_cache"); }

// SQL equivalent of cmp::unframed_size(): 0xFFFC payload bytes per full
// 0x10000-byte block, plus any tail bytes after accounting for its CRC.
constexpr char kStoredSize[] = "size / 0x10000 * 0xFFFC + max(size % 0x10000 - 4, 0)";
const std::string kStaleStoredSize = std::string("comp_flag = 0 AND mft_usize IS NOT (") + kStoredSize + ")";

bool repair_stored_sizes(Db& d) {
    const std::string sql = std::string("UPDATE entries SET mft_usize = ") + kStoredSize +
                            " WHERE " + kStaleStoredSize;
    return d.exec(sql.c_str(), "repair_stored_sizes");
}

// ---- what a file on disk is

/// The first 100 bytes of a file (the SQLite header), read without SQLite. Shares
/// everything: reading a header never blocks or changes anyone.
enum class Header { Missing, Empty, NotSqlite, Sqlite, Error };
Header read_header(const fs::path& p, uint8_t (&h)[100], std::string& why, DWORD* win_rc = nullptr) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Header::Missing;
        if (win_rc) *win_rc = e;
        why = "cannot read " + utf8_of(p) + " (" + win_error(e) + ")";
        return Header::Error;
    }
    DWORD got = 0;
    const BOOL ok = ReadFile(f, h, sizeof h, &got, nullptr);
    const DWORD e = GetLastError();
    CloseHandle(f);
    if (!ok) {
        if (win_rc) *win_rc = e;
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

Probe classify_sqlite_failure(const Db& d) {
    if (sqlite_busy(d.rc, d.win_rc)) return Probe::Busy;
    if (d.err.find("injected") != std::string::npos) return Probe::Error;
    switch (d.rc & 0xFF) {
    case SQLITE_CORRUPT:
    case SQLITE_NOTADB: return Probe::Damaged;
    case SQLITE_ERROR: return Probe::NotIndex;  // "no such table": SQLite, but not an index
    default: return Probe::Error;
    }
}

bool read_generation(Db& d, FileGeneration& g, const char* site) {
    int64_t rows = 0, fids = 0;
    if (!read_meta(d, g.meta, site) ||
        !d.scalar_int("SELECT COUNT(*) FROM entries", rows, site) ||
        !d.scalar_int("SELECT COUNT(*) FROM file_ids", fids, site))
        return false;
    g.gen = classify_generation(g.meta);
    g.rows = static_cast<uint64_t>(rows);
    g.file_ids = static_cast<uint64_t>(fids);
    return true;
}

ProbeResult probe_index(const fs::path& p, const BuildTestHooks* hooks, const char* site,
                        int busy_ms = 0) {
    ProbeResult out;
    uint8_t h[100];
    DWORD win_rc = 0;
    switch (read_header(p, h, out.why, &win_rc)) {
    case Header::Missing: out.kind = Probe::Missing; return out;
    case Header::Error: out.kind = sharing_error(win_rc) ? Probe::Busy : Probe::Error; return out;
    case Header::Empty:
    case Header::NotSqlite:
        out.kind = Probe::NotIndex;
        out.why = "is not a SQLite database";
        return out;
    case Header::Sqlite: break;
    }
    Db d;
    d.hooks = hooks;
    if (!d.open(p, SQLITE_OPEN_READONLY, site, busy_ms) || !read_generation(d, out.g, site) || !d.close(site)) {
        out.kind = classify_sqlite_failure(d);
        out.why = d.err;
        return out;
    }
    out.kind = Probe::Ok;
    return out;
}

/// Provenance of an index's rows: which parser read them, against which template, and
/// whether this build fills the clue tables (a clue reader and a template), with which
/// clue provenance (clue_provenance_of).
struct Provenance {
    std::string parser, tpl;
    bool clues = false;
    std::string clue;  ///< clue_reads.provenance of the rows this build writes ("" without clues)
    /// texture_metadata.provenance of the rows this build writes, and the texture_tables
    /// stamp it needs (kIndexTextureRevision; every build fills the texture tables).
    std::string texture = kIndexTextureRevision;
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
    if (want && g.gen.texture_tables != want->texture)
        return no("it has no texture tables, or ones another texture revision wrote");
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
    DWORD win_rc = 0;
    auto file_error = [&] { return sharing_error(win_rc) ? Contained::InUse : Contained::Error; };
    if (!sidecars_of(p, present, why, &win_rc)) return file_error();
    uint8_t h[100];
    std::string herr;
    const Header kind = read_header(p, h, herr, &win_rc);
    if (kind == Header::Error) {
        why = herr;
        return file_error();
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
        if (!d.open(p, SQLITE_OPEN_READWRITE, "open_target", 0) || !set_full_sync(d) ||
            !d.scalar("SELECT COUNT(*) FROM sqlite_master", n, "target_recover") ||
            !d.scalar("PRAGMA journal_mode=DELETE", mode, "target_journal_delete") ||
            !d.close("close_target")) {
            why = d.err;
            return sqlite_busy(d.rc, d.win_rc) ? Contained::InUse : Contained::Error;
        }
        if (mode != "delete") {
            why = "target_journal_delete: journal_mode stayed " + mode;
            return Contained::InUse;
        }
    }
    if (!sidecars_of(p, present, why, &win_rc)) return file_error();
    if (present.size() == 1 && present[0] == "-journal") {
        // SQLite rolled back anything hot, so this journal is not: a leftover a crashed
        // PERSIST/TRUNCATE-mode writer can leave. With an exclusive lock proving no other
        // connection has a transaction open, it is safe to delete.
        Db d;
        d.hooks = hooks;
        std::string mode;
        bool deleted = false;
        if (d.open(p, SQLITE_OPEN_READWRITE, "open_target", 0) &&
            d.scalar("PRAGMA locking_mode=EXCLUSIVE", mode, "target_exclusive") &&
            d.exec("BEGIN EXCLUSIVE", "target_exclusive")) {
            deleted = remove_checked(sidecar(p, "-journal"), why, &win_rc);
            if (!d.exec("COMMIT", "target_exclusive")) deleted = false;
        }
        if (!d.close("close_target") || !deleted) {
            if (why.empty()) why = d.err;
            return sharing_error(win_rc) || sqlite_busy(d.rc, d.win_rc) ? Contained::InUse : Contained::Error;
        }
        if (!sidecars_of(p, present, why, &win_rc)) return file_error();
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

bool resolve_paths(const std::string& db_path, Paths& P, std::string& why, DWORD* win_rc = nullptr) {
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
        const DWORD e = GetLastError();
        if (win_rc) *win_rc = e;
        why = "the output folder " + to_utf8(dir) + " cannot be opened (" + win_error(e) + ")";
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

std::optional<std::string> destination_identity(const fs::path& path, std::string& why, DWORD& win_rc) {
    const HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        win_rc = GetLastError();
        if (win_rc == ERROR_FILE_NOT_FOUND || win_rc == ERROR_PATH_NOT_FOUND) return std::string{};
        why = "cannot check destination " + utf8_of(path) + " (" + win_error(win_rc) + ")";
        return std::nullopt;
    }
    FILE_ID_INFO info{};
    const BOOL ok = GetFileInformationByHandleEx(h, FileIdInfo, &info, sizeof info);
    win_rc = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok) {
        why = "cannot identify destination " + utf8_of(path) + " (" + win_error(win_rc) + ")";
        return std::nullopt;
    }
    const auto& bytes = info.FileId.Identifier;
    if (std::all_of(std::begin(bytes), std::end(bytes), [](uint8_t b) { return b == 0; })) {
        why = "no file identity available for destination " + utf8_of(path);
        return std::nullopt;
    }
    static constexpr char hex[] = "0123456789abcdef";
    std::string result = std::to_string(info.VolumeSerialNumber) + ':';
    for (const auto b : bytes) {
        result += hex[b >> 4];
        result += hex[b & 0xf];
    }
    return result;
}

enum class DestinationMatch { Yes, Changed, Busy, Error };
DestinationMatch check_destination(const Paths& P, const std::optional<std::string>& expected, std::string& why) {
    if (!expected) return DestinationMatch::Yes;
    DWORD win_rc = 0;
    const auto actual = destination_identity(P.out, why, win_rc);
    if (!actual) return sharing_error(win_rc) ? DestinationMatch::Busy : DestinationMatch::Error;
    if (*actual == *expected) return DestinationMatch::Yes;
    why = "the destination " + P.out_u8 + " changed after it was selected. Choose the output again.";
    return DestinationMatch::Changed;
}

/// One build or publication per destination (review R20 #2): a named mutex derived from
/// the canonical db_path. It leaves nothing on disk, and a builder that dies releases it
/// (the next acquirer sees it abandoned and takes it).
class DestinationLock {
public:
    DestinationLock() = default;
    DestinationLock(const DestinationLock&) = delete;
    DestinationLock& operator=(const DestinationLock&) = delete;
    ~DestinationLock() {
        if (owned_) {
            const auto it = std::find(held_.begin(), held_.end(), name_);
            if (it != held_.end()) held_.erase(it);
            ReleaseMutex(h_);
        }
        if (h_) CloseHandle(h_);
    }
    bool acquire(const Paths& P, std::string& why, bool* busy = nullptr) {
        std::wstring lower = P.canonical;
        CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
        const std::string key = to_utf8(lower);
        name_ = L"Local\\castlemist-index-" + widen(sha256_hex(key.data(), key.size()));
        if (std::find(held_.begin(), held_.end(), name_) == held_.end()) {
            if (!h_) h_ = CreateMutexW(nullptr, FALSE, name_.c_str());
            if (!h_) {
                why = "cannot create the build lock (" + win_error(GetLastError()) + ")";
                return false;
            }
            const DWORD w = WaitForSingleObject(h_, 0);
            if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) {
                owned_ = true;
                held_.push_back(name_);
                return true;
            }
            if (w != WAIT_TIMEOUT) {
                why = "cannot acquire the build lock (" + win_error(GetLastError()) + ")";
                return false;
            }
        }
        if (busy) *busy = true;
        why = "another build or publication of " + P.out_u8 +
              " is running (gw2index or castlemist). Let it finish, then run this again.";
        return false;
    }

private:
    // Win32 mutexes are reentrant. A callback on the builder thread must still
    // report the destination as busy if it tries to inspect the working file.
    static inline thread_local std::vector<std::wstring> held_;
    HANDLE h_ = nullptr;
    std::wstring name_;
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
    bool open(const std::string& dat_path, std::string& why, DWORD* win_rc = nullptr) {
        h_ = CreateFileA(dat_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                         nullptr);
        if (h_ == INVALID_HANDLE_VALUE) {
            const DWORD e = GetLastError();
            if (win_rc) *win_rc = e;
            why = "cannot open archive " + dat_path + " (" + win_error(e) + ")";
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
enum class Owner { Missing, Ours, NotOurs, Busy, Error };
Owner working_owner(const fs::path& working, std::string& why) {
    uint8_t h[100];
    DWORD win_rc = 0;
    switch (read_header(working, h, why, &win_rc)) {
    case Header::Missing: return Owner::Missing;
    case Header::Error: return sharing_error(win_rc) ? Owner::Busy : Owner::Error;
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

/// Use one budget for transient contention before and after rename. SQLite's busy
/// timeout is disabled on these connections so every retry uses the same budget.
class PublicationRetry {
public:
    explicit PublicationRetry(const std::atomic<bool>* cancel, unsigned retry_ms = 2000)
        : cancel_(cancel), budget_(retry_ms) {}

    bool cancelled() const { return cancel_ && cancel_->load(); }

    bool pause(bool cancellable = true) {
        using namespace std::chrono;
        const auto now = steady_clock::now();
        if (!deadline_) deadline_ = now + budget_;
        const auto until = std::min(now + milliseconds(100), *deadline_);
        if (now >= until) return false;
        do {
            if (cancellable && cancelled()) return false;
            std::this_thread::sleep_until(std::min(steady_clock::now() + milliseconds(20), until));
        } while (steady_clock::now() < until);
        return (!cancellable || !cancelled()) && steady_clock::now() <= *deadline_;
    }

    template <typename Op, typename Status>
    auto run(Op op, Status transient) {
        auto r = op();
        while (r == transient && pause()) r = op();
        return r;
    }

private:
    const std::atomic<bool>* cancel_;
    std::chrono::milliseconds budget_;
    std::optional<std::chrono::steady_clock::time_point> deadline_;
};

std::optional<ArchiveIdentity> read_archive_for_publication(const std::string& dat_path, Gw2Dat& dat,
                                                            std::string& why) {
    try {
        load_dat_file_anew(dat, dat_path);   // proves that the file did not change during the build
    } catch (const std::exception& ex) {
        why = std::string("cannot read archive: ") + ex.what();
        return std::nullopt;
    }
    return archive_identity_of(dat);
}

template <typename Check, typename Count>
bool verify_entries(Db& d, const Gw2Dat& dat, const char* site, Check stop_requested, Count count) {
    Stmt st;
    if (!d.prepare("SELECT base_id, fingerprint, error, offset, size, comp_flag, crc "
                   "FROM entries ORDER BY base_id", st, site))
        return false;
    size_t i = 0;
    int rc;
    while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
        if (stop_requested(i)) return false;
        const auto base_id = sqlite3_column_int64(st.st, 0);
        if (i >= dat.mft_data_list.size() || base_id != static_cast<sqlite3_int64>(i + 1))
            return d.fail(site, "unexpected baseId " + std::to_string(base_id), SQLITE_CORRUPT);
        const auto& row = dat.mft_data_list[i];
        const auto* fp = reinterpret_cast<const char*>(sqlite3_column_text(st.st, 1));
        if (!fp || fingerprint_of(row) != std::string_view(fp, sqlite3_column_bytes(st.st, 1)) ||
            sqlite3_column_type(st.st, 3) != SQLITE_INTEGER ||
            sqlite3_column_type(st.st, 4) != SQLITE_INTEGER ||
            sqlite3_column_type(st.st, 5) != SQLITE_INTEGER ||
            sqlite3_column_type(st.st, 6) != SQLITE_INTEGER ||
            sqlite3_column_int64(st.st, 3) != static_cast<sqlite3_int64>(row.offset) ||
            sqlite3_column_int64(st.st, 4) != row.size || sqlite3_column_int64(st.st, 5) != row.compression_flag ||
            sqlite3_column_int64(st.st, 6) != row.crc)
            return d.fail(site, "baseId " + std::to_string(base_id) + " does not match the archive", SQLITE_CORRUPT);
        const auto* error = reinterpret_cast<const char*>(sqlite3_column_text(st.st, 2));
        if (error && std::strncmp(error, "read:", 5) == 0)
            return d.fail(site, "baseId " + std::to_string(base_id) + " records an archive read error", SQLITE_CORRUPT);
        ++i;
        count();
    }
    if (rc != SQLITE_DONE) return d.sql_fail(site, rc);
    return i == dat.mft_data_list.size() ||
           d.fail(site, std::to_string(i) + " of " + std::to_string(dat.mft_data_list.size()) +
                            " entries present", SQLITE_CORRUPT);
}

bool verify_file_ids(Db& d, const Gw2Dat& dat) {
    constexpr const char* site = "verify_candidate_file_ids";
    Stmt st;
    if (!d.prepare("SELECT file_id, base_id FROM file_ids ORDER BY file_id", st, site)) return false;
    // The native MFT loader returns the canonical mapping ordered by fileId.
    const auto& pairs = dat.mft_file_id_data_list;
    size_t i = 0;
    int rc;
    while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
        if (i >= pairs.size() || sqlite3_column_type(st.st, 0) != SQLITE_INTEGER ||
            sqlite3_column_type(st.st, 1) != SQLITE_INTEGER ||
            sqlite3_column_int64(st.st, 0) != pairs[i].file_id ||
            sqlite3_column_int64(st.st, 1) != pairs[i].base_id)
            return d.fail(site, "the file ID mapping does not match the archive", SQLITE_CORRUPT);
        ++i;
    }
    if (rc != SQLITE_DONE) return d.sql_fail(site, rc);
    return i == pairs.size() || d.fail(site, "the file ID mapping is incomplete", SQLITE_CORRUPT);
}

/// Which entries a clue reader covers.
enum class ClueSet {
    Models,    ///< MODL and mapc: clue revisions 1 and 2, before cmaC.
    Manifest,  ///< ... and cmaC: revision 3.
    Facts,     ///< Every is_clue_entry(): revision 4 on, and what this builder reads.
};

/// The clue entries of @p set as a condition on the entries row `e`. The Facts term is
/// is_clue_entry() in SQL: keep the two the same.
std::string clue_entries_sql(ClueSet set) {
    switch (set) {
    case ClueSet::Models: return "(e.type = 'packfile' AND e.container IN ('MODL','mapc'))";
    case ClueSet::Manifest: return "(e.type = 'packfile' AND e.container IN ('MODL','mapc','cmaC'))";
    case ClueSet::Facts: break;
    }
    return "((e.type = 'packfile' AND e.container IN ('MODL','mapc','cmaC','ASND','AFNT','txtm'))"
           " OR e.type IN ('text','dds','png','jpeg','webp'))";
}

/// The set an index stamped with @p provenance answers for.
ClueSet clue_set_of(const std::string& provenance, bool has_manifest_table) {
    if (clue_revision_of(provenance) >= kFactsClueRevision) return ClueSet::Facts;
    return has_manifest_table ? ClueSet::Manifest : ClueSet::Models;
}

bool count_uncovered_clues(Db& d, const std::string& provenance, int64_t& uncovered,
                            ClueSet set = ClueSet::Facts) {
    Stmt st;
    Binds b;
    if (!d.prepare(("SELECT COUNT(*) FROM entries e WHERE " + clue_entries_sql(set) +
                   " AND NOT EXISTS (SELECT 1 FROM clue_reads r WHERE r.base_id = e.base_id "
                   "AND r.fingerprint = e.fingerprint AND r.provenance = ?)").c_str(),
                   st, "verify_clues"))
        return false;
    b(sqlite3_bind_text(st.st, 1, provenance.c_str(), -1, SQLITE_TRANSIENT));
    if (!d.bound(b, "verify_clues")) return false;
    const int rc = sqlite3_step(st.st);
    if (rc != SQLITE_ROW) return d.sql_fail("verify_clues", rc);
    uncovered = sqlite3_column_int64(st.st, 0);
    return true;
}

/// Texture rows that do not answer for this generation: a texture entry without a
/// texture_metadata row read from its current bytes by @p revision with exactly
/// mip_count texture_mips rows, a texture_metadata row of no texture entry, or a mip
/// row of no texture_metadata row.
bool count_uncovered_textures(Db& d, const std::string& revision, int64_t& uncovered) {
    Stmt st;
    Binds b;
    if (!d.prepare("SELECT (SELECT COUNT(*) FROM entries e WHERE e.type = 'texture' AND NOT EXISTS ("
                   "SELECT 1 FROM texture_metadata t WHERE t.base_id = e.base_id AND t.fingerprint = e.fingerprint"
                   " AND t.provenance = ?1 AND t.mip_count ="
                   " (SELECT COUNT(*) FROM texture_mips m WHERE m.base_id = t.base_id)))"
                   " + (SELECT COUNT(*) FROM texture_metadata t WHERE NOT EXISTS (SELECT 1 FROM entries e"
                   " WHERE e.base_id = t.base_id AND e.type = 'texture'))"
                   " + (SELECT COUNT(*) FROM texture_mips m WHERE NOT EXISTS (SELECT 1 FROM texture_metadata t"
                   " WHERE t.base_id = m.base_id))",
                   st, "verify_textures"))
        return false;
    b(sqlite3_bind_text(st.st, 1, revision.c_str(), -1, SQLITE_TRANSIENT));
    if (!d.bound(b, "verify_textures")) return false;
    const int rc = sqlite3_step(st.st);
    if (rc != SQLITE_ROW) return d.sql_fail("verify_textures", rc);
    uncovered = sqlite3_column_int64(st.st, 0);
    return true;
}

bool verify_candidate_schema(Db& d, bool clue_tables, bool has_manifest_table, bool texture_tables,
                             bool fact_tables, bool material_table, bool shape_table, bool look_tables,
                             bool model_table) {
    struct Table {
        const char* name;
        const char* columns;
    };
    static constexpr Table core[] = {
        {"meta", "SELECT key,value FROM meta LIMIT 0"},
        {"entries", "SELECT base_id,offset,size,comp_flag,crc,mft_usize,fingerprint,actually_compressed,"
                    "size_stripped,size_final,uncompressed_size,magic,type,container,error FROM entries LIMIT 0"},
        {"file_ids", "SELECT file_id,base_id FROM file_ids LIMIT 0"},
        {"chunks", "SELECT base_id,seq,fourcc,version,struct_variant,chunk_size FROM chunks LIMIT 0"},
    };
    static constexpr Table clues[] = {
        {"clue_reads", "SELECT base_id,status,fingerprint,provenance FROM clue_reads LIMIT 0"},
        {"model_textures", "SELECT base_id,texture_file_id FROM model_textures LIMIT 0"},
        {"map_models", "SELECT base_id,model_file_id,placements FROM map_models LIMIT 0"},
    };
    auto verify = [&](std::span<const Table> tables) {
        constexpr const char* site = "candidate_schema";
        for (const auto& table : tables) {
            const int rc = sqlite3_table_column_metadata(d.db, "main", table.name, nullptr,
                                                         nullptr, nullptr, nullptr, nullptr, nullptr);
            if (rc != SQLITE_OK) return d.sql_fail(site, rc);
            Stmt st;
            if (!d.prepare(table.columns, st, site)) return false;
        }
        return true;
    };
    static constexpr Table manifest[] = {
        {"manifest_models", "SELECT base_id,ordinal,model_file_id,collision_file_id,asset_path "
                            "FROM manifest_models LIMIT 0"},
    };
    static constexpr Table textures[] = {
        {"texture_metadata", "SELECT base_id,fourcc,format_id,width,height,mip_count,surface_bytes,complete,error,"
                             "fingerprint,provenance FROM texture_metadata LIMIT 0"},
        {"texture_mips", "SELECT base_id,level,width,height,flags,surface_bytes FROM texture_mips LIMIT 0"},
    };
    static constexpr Table materials[] = {
        {"model_materials", "SELECT base_id,slot,material_file_id,texture_count FROM model_materials LIMIT 0"},
    };
    static constexpr Table shapes[] = {
        {"model_shapes", "SELECT base_id,shape FROM model_shapes LIMIT 0"},
    };
    static constexpr Table models[] = {
        {"model_facts", "SELECT base_id," CM_MODEL_FACT_COLUMNS " FROM model_facts LIMIT 0"},
    };
    static constexpr Table looks[] = {
        {"model_looks", "SELECT base_id,slot,look FROM model_looks LIMIT 0"},
        {"materials", "SELECT look,shader_file_id,texture_count,setting_count,main_texture,data FROM materials LIMIT 0"},
    };
    static constexpr Table facts[] = {
        {"entry_facts", "SELECT base_id,kind,width,height FROM entry_facts LIMIT 0"},
        {"entry_links", "SELECT base_id,file_id,tag FROM entry_links LIMIT 0"},
    };
    return verify(core) && (!clue_tables || verify(clues)) && (!has_manifest_table || verify(manifest)) &&
           (!texture_tables || verify(textures)) && (!fact_tables || verify(facts)) &&
           (!material_table || verify(materials)) && (!shape_table || verify(shapes)) &&
           (!look_tables || verify(looks)) && (!model_table || verify(models));
}

ProbeResult validate_candidate(const fs::path& p, const BuildTestHooks* hooks, const std::atomic<bool>* cancel,
                               const Gw2Dat& dat, const ArchiveIdentity& id, const std::string& expected,
                               bool verify_rows) {
    constexpr const char* site = "open_candidate";
    ProbeResult out;
    Db d;
    d.hooks = hooks;
    auto failure = [&] {
        out.kind = classify_sqlite_failure(d);
        out.why = d.err;
        return std::move(out);
    };
    if (!d.open(p, SQLITE_OPEN_READONLY, site, 0)) return failure();
    sqlite3_db_config(d.db, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
    if (cancel) {
        sqlite3_progress_handler(d.db, 4096, [](void* context) {
            return static_cast<const std::atomic<bool>*>(context)->load() ? 1 : 0;
        }, const_cast<std::atomic<bool>*>(cancel));
    }
    if (!set_page_cache(d) || !d.exec("BEGIN", site) || !read_generation(d, out.g, site)) return failure();
    const GenerationInfo& g = out.g.gen;
    if (g.generation_id.empty()) {
        out.kind = Probe::Damaged;
        out.why = "the index has no generation ID";
        return out;
    }
    if (!expected.empty() && g.generation_id != expected) {
        out.why = "the working index is not the one this build made (another build replaced it)";
        return out;
    }
    if (g.revision && *g.revision != id) {
        out.why = "the archive changed after the index was built or the working index is from another archive";
        return out;
    }
    if (!complete_for(out.g, id, nullptr, &out.why)) {
        out.kind = Probe::Damaged;
        return out;
    }

    int64_t has_manifest_table = 0;
    std::string integrity;
    if (!d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='manifest_models'",
                      has_manifest_table, "candidate_schema"))
        return failure();
    // Only the first two clue readers predate cmaC. Losing the table must not
    // downgrade a newer stamp to the old schema and coverage checks.
    const bool legacy_clues = g.clue_provenance.starts_with("r1:") || g.clue_provenance.starts_with("r2:");
    if (g.clue_tables && !legacy_clues && !has_manifest_table) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing manifest_models for its clue revision";
        return out;
    }
    // Likewise the fact tables, from the clue revision that fills them.
    const bool fact_tables = g.fact_tables;
    int64_t has_fact_tables = 0;
    if (fact_tables && !d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN "
                                     "('entry_facts','entry_links')",
                                     has_fact_tables, "candidate_schema"))
        return failure();
    if (fact_tables && has_fact_tables != 2) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing entry_facts or entry_links for its clue revision";
        return out;
    }
    const bool texture_tables = !g.texture_tables.empty();
    const bool materials = g.clue_tables && clue_revision_of(g.clue_provenance) >= kModelMaterialClueRevision;
    int64_t has_materials = 0;
    if (materials && !d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_materials'",
                                   has_materials, "candidate_schema"))
        return failure();
    if (materials && !has_materials) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing model_materials for its clue revision";
        return out;
    }
    const bool shapes = g.clue_tables && clue_revision_of(g.clue_provenance) >= kModelShapeClueRevision;
    int64_t has_shapes = 0;
    if (shapes && !d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_shapes'",
                                has_shapes, "candidate_schema"))
        return failure();
    if (shapes && !has_shapes) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing model_shapes for its clue revision";
        return out;
    }
    const bool looks = g.clue_tables && clue_revision_of(g.clue_provenance) >= kModelLookClueRevision;
    int64_t has_looks = 0;
    if (looks && !d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN"
                               " ('model_looks','materials')",
                               has_looks, "candidate_schema"))
        return failure();
    if (looks && has_looks != 2) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing model_looks or materials for its clue revision";
        return out;
    }
    const bool models = g.clue_tables && clue_revision_of(g.clue_provenance) >= kModelFactClueRevision;
    int64_t has_models = 0;
    if (models && !d.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_facts'",
                                has_models, "candidate_schema"))
        return failure();
    if (models && !has_models) {
        out.kind = Probe::Damaged;
        out.why = "the index is missing model_facts for its clue revision";
        return out;
    }
    if (!verify_candidate_schema(d, g.clue_tables, has_manifest_table != 0, texture_tables, fact_tables, materials,
                                 shapes, looks, models) ||
        !d.scalar(verify_rows ? "PRAGMA integrity_check(1)" : "PRAGMA quick_check(1)", integrity,
                  "candidate_integrity"))
        return failure();
    if (integrity != "ok") {
        out.kind = Probe::Damaged;
        out.why = "SQLite integrity check failed: " + integrity;
        return out;
    }
    if (verify_rows) {
        const std::string& tpl = g.template_digest;
        const bool has_template = tpl.size() == 64 && tpl.find_first_not_of("0123456789abcdef") == std::string::npos;
        const bool has_clue_stamp = out.g.meta.contains(kMetaClueTables) || out.g.meta.contains(kMetaClueProvenance);
        if (g.parser_version != kParserVersion || (tpl != kNoTemplate && !has_template) ||
            (has_clue_stamp && !g.clue_tables) ||
            (g.clue_tables && (!has_template || !g.clue_provenance.starts_with("r") ||
                               !g.clue_provenance.ends_with(":" + tpl.substr(0, 16))))) {
            out.kind = Probe::Damaged;
            out.why = "the index has inconsistent parser, template or clue provenance";
            return out;
        }
        auto stopped = [&](size_t i) {
            return (i & 0x1FFF) == 0 && cancel && cancel->load() &&
                   !d.fail("verify_candidate", "cancelled", SQLITE_INTERRUPT);
        };
        if (!verify_entries(d, dat, "verify_candidate", stopped, [] {}) || !verify_file_ids(d, dat)) return failure();
        int64_t uncovered = 0;
        if (g.clue_tables && !count_uncovered_clues(d, g.clue_provenance, uncovered,
                                                    clue_set_of(g.clue_provenance, has_manifest_table != 0)))
            return failure();
        if (uncovered) {
            out.kind = Probe::Damaged;
            out.why = "the index has incomplete clue provenance";
            return out;
        }
        if (texture_tables && !count_uncovered_textures(d, g.texture_tables, uncovered)) return failure();
        if (uncovered) {
            out.kind = Probe::Damaged;
            out.why = "the index has incomplete texture metadata";
            return out;
        }
    }
    if (!d.close(site)) return failure();
    out.kind = Probe::Ok;
    return out;
}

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

/// Some filesystem drivers report access denied for a sharing conflict on rename.
/// Ask Windows separately if either file denies delete sharing before retrying it.
bool rename_sharing_conflict(const Paths& P, DWORD error) {
    if (sharing_error(error)) return true;
    if (error != ERROR_ACCESS_DENIED) return false;
    for (const auto& p : {P.out, P.working}) {
        const HANDLE h = CreateFileW(p.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        else if (sharing_error(GetLastError())) return true;
    }
    return false;
}

enum class PublicationKind { NewBuild, ResumedBuild, Direct, Recovery };

// The caller holds the destination lock and has validated this generation.
// Keep an already-correct index usable even when it can only be opened read-only.
Probe repair_complete_stored_sizes(const fs::path& path, std::string& why) {
    constexpr const char* site = "repair_stored_sizes";
    const std::string sql = "SELECT EXISTS(SELECT 1 FROM entries WHERE " + kStaleStoredSize + ")";
    int64_t stale = 0;
    Db d;
    if (d.open(path, SQLITE_OPEN_READONLY, site, 0) && d.scalar_int(sql.c_str(), stale, site) && d.close(site) &&
        (!stale || (d.open(path, SQLITE_OPEN_READWRITE, site, 0) && set_full_sync(d) &&
                    repair_stored_sizes(d) && d.close(site))))
        return Probe::Ok;
    why = d.err;
    return classify_sqlite_failure(d);
}

/// The caller holds the destination lock and the archive pin.
BuildResult publish_working(const Paths& P, const std::string& dat_path, const BuildTestHooks* hooks,
                            const std::atomic<bool>* cancel, PublicationRetry& retry, const std::string& expect_gen,
                            bool replace_damaged, PublicationKind kind,
                            const std::optional<std::string>& expected_destination,
                            const std::function<void(const BuildProgress&)>& on_progress = {},
                            bool* invalid_candidate = nullptr, const std::function<void()>& release_destination = {}) {
    const bool recovery_only = kind == PublicationKind::Recovery;
    const bool no_replace = recovery_only || (expected_destination && expected_destination->empty());
    const bool direct = kind == PublicationKind::Direct || recovery_only;
    const std::string kept = "Cancelled before publication. The complete new index is kept beside " + P.out_u8 +
                             "; run the build again to publish it.";
    auto cancelled = [&] { return result(BuildOutcome::Cancelled, kept, expect_gen); };
    auto pending = [&](const std::string& why, const std::string& gen) {
        return result(BuildOutcome::PendingPromotion, "The new index is complete but publication is blocked by a "
                      "file in use. Close any program holding the index and retry. (" + why + ")", gen);
    };
    if (stop_at(hooks, "before_revalidate")) return result(BuildOutcome::Failed, "stopped before_revalidate");
    if (retry.cancelled()) return cancelled();

    std::string why;
    if (direct && on_progress) {
        BuildProgress p;
        p.phase = BuildPhase::LoadingMft;
        p.loading_mft = true;
        on_progress(p);
    }
    Gw2Dat dat;
    const auto revision = read_archive_for_publication(dat_path, dat, why);
    if (retry.cancelled()) return cancelled();
    if (!revision) return result(BuildOutcome::Failed, why);
    auto report_publishing = [&] {
        if (on_progress) {
            BuildProgress p;
            p.phase = BuildPhase::Publishing;
            p.publishing = true;
            p.total = p.skipped = dat.mft_data_list.size();
            on_progress(p);
        }
    };
    if (direct) report_publishing();
    if (retry.cancelled()) return cancelled();

    switch (retry.run([&] { return make_self_contained(P.working, hooks, why); }, Contained::InUse)) {
    case Contained::Yes: break;
    case Contained::InUse:
        return retry.cancelled() ? cancelled() : pending(why, expect_gen);
    case Contained::Error:
        return result(BuildOutcome::Failed, "cannot finalize the working index: " + why, expect_gen);
    }
    ProbeResult wp;
    retry.run([&] {
        wp = validate_candidate(P.working, hooks, cancel, dat, *revision, expect_gen,
                                kind != PublicationKind::NewBuild);
        return wp.kind;
    }, Probe::Busy);
    if (retry.cancelled()) return cancelled();
    if (wp.kind == Probe::Busy) return pending(wp.why, expect_gen);
    const std::string& gen = wp.g.gen.generation_id;
    if (wp.kind != Probe::Ok) {
        if (invalid_candidate) *invalid_candidate = wp.kind == Probe::Damaged || wp.kind == Probe::NotIndex;
        return result(BuildOutcome::Failed, "cannot publish the working index at " + utf8_of(P.working) +
                      " (" + wp.why + ")", gen);
    }
    if (kind != PublicationKind::NewBuild) {
        const Probe repaired = retry.run([&] { return repair_complete_stored_sizes(P.working, why); }, Probe::Busy);
        if (retry.cancelled()) return cancelled();
        if (repaired == Probe::Busy) return pending(why, gen);
        if (repaired != Probe::Ok) return result(BuildOutcome::Failed, "cannot repair the working index: " + why, gen);
    }

    if (kind == PublicationKind::ResumedBuild) report_publishing();
    if (stop_at(hooks, "before_prepare_target")) return result(BuildOutcome::Failed, "stopped before_prepare_target");
    if (retry.cancelled()) return cancelled();
    const auto match = retry.run([&] { return check_destination(P, expected_destination, why); },
                                 DestinationMatch::Busy);
    if (retry.cancelled()) return cancelled();
    if (match == DestinationMatch::Busy) return pending(why, gen);
    if (match != DestinationMatch::Yes) return result(BuildOutcome::Failed, why, gen);
    if (no_replace) {
        DWORD win_rc = 0;
        auto exists = exists_checked(P.out, why, &win_rc);
        while (exists == Exists::Error && sharing_error(win_rc) && retry.pause()) {
            win_rc = 0;
            exists = exists_checked(P.out, why, &win_rc);
        }
        if (retry.cancelled()) return cancelled();
        if (exists == Exists::Error) {
            if (sharing_error(win_rc)) return pending(why, gen);
            return result(BuildOutcome::Failed, why, gen);
        }
        if (exists != Exists::No)
            return result(BuildOutcome::Failed, "recovery requires a free destination: " + P.out_u8 +
                          " already exists. Use Build Index to replace it explicitly.", gen);
    } else {
        ProbeResult dp;
        auto probe_target = [&] {
            dp = probe_index(P.out, hooks, "probe_target");
            return dp.kind;
        };
        retry.run(probe_target, Probe::Busy);
        if (retry.cancelled()) return cancelled();
        if (dp.kind == Probe::Busy) return pending(dp.why, gen);
        if (dp.kind != Probe::Missing && dp.kind != Probe::NotIndex) {
            switch (retry.run([&] { return make_self_contained(P.out, hooks, why); }, Contained::InUse)) {
            case Contained::Yes: break;
            case Contained::InUse:
                return retry.cancelled() ? cancelled() : pending(why, gen);
            case Contained::Error:
                if (dp.kind != Probe::Damaged || !replace_damaged)
                    return result(BuildOutcome::Failed, P.out_u8 + " " + why, gen);
            }
            // Classify again after SQLite recovers a target with sidecars.
            retry.run(probe_target, Probe::Busy);
        }
        bool busy = false;
        if (retry.cancelled()) return cancelled();
        if (!replaceable(dp, replace_damaged, P.out_u8, why, busy))
            return busy ? pending(why, gen) : result(BuildOutcome::Failed, why, gen);
    }

    if (release_destination) release_destination();
    if (stop_at(hooks, "before_rename")) return result(BuildOutcome::Failed, "stopped before_rename", gen);

    // One rename on one volume is the cancellation cutoff. Recovery also omits
    // REPLACE_EXISTING so a new arrival at the destination is kept.
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (no_replace ? 0 : MOVEFILE_REPLACE_EXISTING);
    std::vector<std::string> present;
    for (;;) {
        if (retry.cancelled()) return cancelled();
        DWORD win_rc = 0;
        bool transient = false;
        for (const fs::path& p : {P.out, P.working}) {
            if (!sidecars_of(p, present, why, &win_rc)) {
                if (!sharing_error(win_rc)) return result(BuildOutcome::Failed, why, gen);
                transient = true;
                break;
            }
            if (!present.empty()) {
                why = utf8_of(p) + " has SQLite " + joined(present);
                if (no_replace && p == P.out) return result(BuildOutcome::Failed, why, gen);
                transient = true;
                break;
            }
        }
        if (!transient) {
            const auto current = check_destination(P, expected_destination, why);
            if (current == DestinationMatch::Busy) {
                if (!retry.pause()) return retry.cancelled() ? cancelled() : pending(why, gen);
                continue;
            }
            if (current != DestinationMatch::Yes) return result(BuildOutcome::Failed, why, gen);
            if (retry.cancelled()) return cancelled();
            if (injected(hooks, "rename")) return result(BuildOutcome::Failed, "rename: injected failure", gen);
            if (MoveFileExW(P.working.c_str(), P.out.c_str(), flags)) break;
            const DWORD last = GetLastError();
            why = "cannot replace " + P.out_u8 + " (" + win_error(last) + ")";
            if (!rename_sharing_conflict(P, last)) {
                const DWORD attrs = GetFileAttributesW(P.out.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
                    why = "cannot replace " + P.out_u8 + ": the file is read-only";
                return result(BuildOutcome::Failed, why, gen);
            }
        }
        if (!retry.pause()) return retry.cancelled() ? cancelled() : pending(why, gen);
    }

    if (stop_at(hooks, "after_rename")) return result(BuildOutcome::Failed, "stopped after_rename", gen);
    // A SQLite commit cannot vouch for a rename: reopen what is now at db_path. A virus
    // scanner can hold a just-renamed file for a moment, so a failure to read is retried.
    do {
        if (injected(hooks, "verify_published")) {
            why = "injected failure";
            continue;
        }
        const ProbeResult pg = probe_index(P.out, hooks, "verify_published");
        if (pg.kind != Probe::Ok) {
            why = pg.why;
            if (pg.kind == Probe::Busy) continue;
            break;
        }
        if (!complete_for(pg.g, *revision, nullptr, &why) || pg.g.gen.generation_id != gen) {
            if (why.empty()) why = "it is not the generation just published";
            break;  // not transient
        }
        DWORD win_rc = 0;
        if (!sidecars_of(P.out, present, why, &win_rc)) {
            if (sharing_error(win_rc)) continue;
            break;
        }
        if (!present.empty()) {
            why = "a SQLite " + joined(present) + " appeared beside it during publication";
            break;
        }
        return result(BuildOutcome::Completed, "", gen);
    } while (retry.pause(false));
    return result(BuildOutcome::ReplacedUnverified,
                  "The new index replaced " + P.out_u8 + ", but reading it back failed: " + why +
                      ". Run the build again to re-verify it (it rebuilds only if the file is not right).",
                  gen);
}

// ---- the working generation

// A matching read record cannot stand in for a lost table. Invalidate it before
// creating the table on resume, or in the same transaction as copying the record.
constexpr const char* kForgetMaterialReads =
    "DELETE FROM main.clue_reads WHERE base_id IN (SELECT base_id FROM main.entries WHERE container='MODL');";
/// The same for model_shapes, for model_looks with materials, and for model_facts.
constexpr const char* kForgetShapeReads = kForgetMaterialReads;
constexpr const char* kForgetLookReads = kForgetMaterialReads;
constexpr const char* kForgetModelFactReads = kForgetMaterialReads;
constexpr const char* kForgetManifestReads =
    "DELETE FROM main.clue_reads WHERE base_id IN (SELECT base_id FROM main.entries WHERE container='cmaC');";
/// The same for the fact tables: without them no clue read stands, whatever it claims.
constexpr const char* kForgetFactReads = "DELETE FROM main.clue_reads;";

/// The indexes on the entries, made (like kReadIndexes) once every row is written, but before
/// complete_generation() looks up entries by type.
constexpr const char* kEntryIndexes =
    "CREATE INDEX IF NOT EXISTS ix_entries_type ON entries(type);"
    "CREATE INDEX IF NOT EXISTS ix_entries_container ON entries(container);";

/// The indexes only the app's queries use. Kept while the rows are written, each row costs
/// a write at a random place in every one of them; made once at the end
/// (complete_generation), each is one sort. A working file that already has them (an older
/// builder's) keeps them.
constexpr const char* kReadIndexes =
    "CREATE INDEX IF NOT EXISTS ix_fileids_base ON file_ids(base_id);"
    "CREATE INDEX IF NOT EXISTS ix_chunks_fourcc ON chunks(fourcc);"
    "CREATE INDEX IF NOT EXISTS ix_model_materials_file ON model_materials(material_file_id);"
    "CREATE INDEX IF NOT EXISTS ix_model_looks_look ON model_looks(look, base_id);"
    "CREATE INDEX IF NOT EXISTS ix_materials_shader ON materials(shader_file_id);"
    "CREATE INDEX IF NOT EXISTS ix_entry_links_file ON entry_links(file_id);"
    "CREATE INDEX IF NOT EXISTS ix_manifest_models_file ON manifest_models(model_file_id, base_id, ordinal);"
    // Covering indexes, so the guess worker's queries (index_db.cpp) read only the rows they
    // need, in order, and stop (review R25 M5).
    "CREATE INDEX IF NOT EXISTS ix_model_textures_tex_base ON model_textures(texture_file_id, base_id);"
    "CREATE INDEX IF NOT EXISTS ix_map_models_model_map ON map_models(model_file_id, base_id, placements);"
    "CREATE INDEX IF NOT EXISTS ix_texture_fourcc ON texture_metadata(fourcc);"
    "CREATE INDEX IF NOT EXISTS ix_texture_flags ON texture_mips(flags);";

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
                "CREATE INDEX IF NOT EXISTS ix_chunks_base ON chunks(base_id);"
                // The clue tables (index_builder.h, ClueReader). Rows belong to their
                // entry (base_id) and live and die with it, as chunk rows do.
                // clue_reads.fingerprint is the entry's when its clues were read: a builder
                // that predates the tables can re-read an entry and leave its clue rows.
                // clue_reads.provenance is the clue reader's revision and the template's
                // digest (clue_provenance_of): another one reads the entry again.
                "CREATE TABLE IF NOT EXISTS clue_reads(base_id INTEGER PRIMARY KEY, status INTEGER, fingerprint TEXT,"
                " provenance TEXT);"
                "CREATE TABLE IF NOT EXISTS model_textures(base_id INTEGER, texture_file_id INTEGER);"
                "CREATE TABLE IF NOT EXISTS map_models(base_id INTEGER, model_file_id INTEGER, placements INTEGER);",
                "schema"))
        return false;
    int64_t materials = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_materials'",
                      materials, "schema") ||
        (!materials && !w.exec(kForgetMaterialReads, "schema")) ||
        !w.exec("CREATE TABLE IF NOT EXISTS model_materials(base_id INTEGER, slot INTEGER,"
                " material_file_id INTEGER, texture_count INTEGER, PRIMARY KEY(base_id,slot)) WITHOUT ROWID;",
                "schema"))
        return false;
    int64_t shapes = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_shapes'",
                      shapes, "schema") ||
        (!shapes && !w.exec(kForgetShapeReads, "schema")) ||
        !w.exec("CREATE TABLE IF NOT EXISTS model_shapes(base_id INTEGER PRIMARY KEY, shape BLOB);", "schema"))
        return false;
    int64_t models = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='model_facts'",
                      models, "schema") ||
        (!models && !w.exec(kForgetModelFactReads, "schema")) ||
        !w.exec("CREATE TABLE IF NOT EXISTS model_facts(base_id INTEGER PRIMARY KEY, meshes INTEGER, triangles INTEGER,"
                " vertices INTEGER, size_x REAL, size_y REAL, size_z REAL, glow INTEGER, shapes INTEGER,"
                " materials INTEGER, clips INTEGER, imports INTEGER, particles INTEGER, lights INTEGER,"
                " streaks INTEGER, lightning INTEGER, bones INTEGER);",
                "schema"))
        return false;
    // A material is kept once under its look; the rows no model points to go when the
    // generation completes (reconcile_clues).
    int64_t looks = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN ('model_looks','materials')",
                      looks, "schema") ||
        (looks != 2 && !w.exec(kForgetLookReads, "schema")) ||
        !w.exec("CREATE TABLE IF NOT EXISTS model_looks(base_id INTEGER, slot INTEGER, look INTEGER,"
                " PRIMARY KEY(base_id,slot)) WITHOUT ROWID;"
                "CREATE TABLE IF NOT EXISTS materials(look INTEGER PRIMARY KEY, shader_file_id INTEGER,"
                " texture_count INTEGER, setting_count INTEGER, main_texture INTEGER, data BLOB);",
                "schema"))
        return false;
    // The fact tables (index_builder.h, EntryClues::kind and links), clue rows like the
    // rest. A working file from before them holds no clue_reads row of a revision that
    // fills them unless the tables were lost: such rows cannot stand in for them.
    int64_t fact_tables = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name IN "
                      "('entry_facts','entry_links')",
                      fact_tables, "schema") ||
        (fact_tables != 2 && !w.exec(kForgetFactReads, "schema")) ||
        !w.exec("CREATE TABLE IF NOT EXISTS entry_facts(base_id INTEGER PRIMARY KEY, kind TEXT, width INTEGER,"
                " height INTEGER);"
                "CREATE TABLE IF NOT EXISTS entry_links(base_id INTEGER, file_id INTEGER, tag INTEGER,"
                " PRIMARY KEY(base_id, file_id)) WITHOUT ROWID;",
                "schema"))
        return false;
    int64_t manifest_table = 0;
    if (!w.scalar_int("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='manifest_models'",
                      manifest_table, "schema") ||
        (!manifest_table && !w.exec(kForgetManifestReads, "schema")))
        return false;
    if (!w.exec("CREATE TABLE IF NOT EXISTS manifest_models(base_id INTEGER, ordinal INTEGER, model_file_id INTEGER,"
                " collision_file_id INTEGER, asset_path TEXT, PRIMARY KEY(base_id, ordinal));"
                // The single-column indexes an earlier build made; ix_model_textures_base_tex
                // and kReadIndexes replace them.
                "DROP INDEX IF EXISTS ix_model_textures_base;"
                "DROP INDEX IF EXISTS ix_model_textures_texture;"
                "DROP INDEX IF EXISTS ix_map_models_model;"
                "CREATE INDEX IF NOT EXISTS ix_model_textures_base_tex ON model_textures(base_id, texture_file_id);"
                "CREATE INDEX IF NOT EXISTS ix_map_models_base ON map_models(base_id);"
                // The texture tables (index_builder.h). Rows belong to their entry, like
                // the clue rows. texture_metadata.fingerprint and .provenance are the
                // entry's fingerprint and the texture revision (kIndexTextureRevision)
                // when it was decoded: a builder that predates the tables can re-read an
                // entry and leave its texture rows, and another revision decodes again.
                "CREATE TABLE IF NOT EXISTS texture_metadata("
                " base_id INTEGER PRIMARY KEY, fourcc TEXT, format_id INTEGER, width INTEGER, height INTEGER,"
                " mip_count INTEGER, surface_bytes INTEGER, complete INTEGER, error TEXT, fingerprint TEXT,"
                " provenance TEXT);"
                "CREATE TABLE IF NOT EXISTS texture_mips("
                " base_id INTEGER, level INTEGER, width INTEGER, height INTEGER, flags INTEGER,"
                " surface_bytes INTEGER, PRIMARY KEY(base_id,level)) WITHOUT ROWID;",
                "schema"))
        return false;
    // texture_metadata as the first texture indexer wrote it, without fingerprint and
    // provenance: the columns are added empty, so every such row is decoded again.
    for (const char* col : {"fingerprint", "provenance"}) {
        int64_t has = 0;
        const std::string q =
            std::string("SELECT COUNT(*) FROM pragma_table_info('texture_metadata') WHERE name='") + col + "'";
        const std::string add = std::string("ALTER TABLE texture_metadata ADD COLUMN ") + col + " TEXT;";
        if (!w.scalar_int(q.c_str(), has, "schema") || (!has && !w.exec(add.c_str(), "schema"))) return false;
    }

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
    return set_page_cache(w) && set_full_sync(w) && init_schema(w);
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
        // Not IMMEDIATE: that asks for the write lock of the published index too, which it does
        // not get while somebody reads there, and every entry would be read again.
        ok = ok && probe.exec("BEGIN", "seed") && probe.exec(copy_entries.c_str(), "seed") &&
             probe.exec("INSERT INTO main.chunks(base_id,seq,fourcc,version,struct_variant,chunk_size) "
                        "SELECT base_id,seq,fourcc,version,struct_variant,chunk_size FROM src.chunks",
                        "seed") &&
             probe.exec("INSERT INTO main.meta(key,value) SELECT key,value FROM src.meta", "seed");
        // The clue tables, when the published index has them (an older one does not:
        // its clue containers are then re-read, adopt_working()).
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
        int64_t manifest_table = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name='manifest_models'",
                                  manifest_table, "seed");
        if (ok && manifest_table)
            ok = probe.exec("INSERT INTO main.manifest_models(base_id,ordinal,model_file_id,collision_file_id,asset_path) "
                            "SELECT base_id,ordinal,model_file_id,collision_file_id,asset_path FROM src.manifest_models;",
                            "seed");
        else if (ok)
            ok = probe.exec(kForgetManifestReads, "seed");
        int64_t materials = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name='model_materials'",
                                  materials, "seed");
        if (ok && materials)
            ok = probe.exec("INSERT INTO main.model_materials(base_id,slot,material_file_id,texture_count) "
                            "SELECT base_id,slot,material_file_id,texture_count FROM src.model_materials;", "seed");
        else if (ok)
            ok = probe.exec(kForgetMaterialReads, "seed");
        int64_t shapes = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name='model_shapes'",
                                  shapes, "seed");
        if (ok && shapes)
            ok = probe.exec("INSERT INTO main.model_shapes(base_id,shape) SELECT base_id,shape FROM src.model_shapes;",
                            "seed");
        else if (ok)
            ok = probe.exec(kForgetShapeReads, "seed");
        int64_t models = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name='model_facts'",
                                  models, "seed");
        if (ok && models)
            ok = probe.exec("INSERT INTO main.model_facts(base_id," CM_MODEL_FACT_COLUMNS ") "
                            "SELECT base_id," CM_MODEL_FACT_COLUMNS " FROM src.model_facts;",
                            "seed");
        else if (ok)
            ok = probe.exec(kForgetModelFactReads, "seed");
        int64_t looks = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name IN"
                                  " ('model_looks','materials')",
                                  looks, "seed");
        if (ok && looks == 2)
            ok = probe.exec("INSERT INTO main.model_looks(base_id,slot,look) SELECT base_id,slot,look FROM src.model_looks;"
                            "INSERT INTO main.materials(look,shader_file_id,texture_count,setting_count,main_texture,data) "
                            "SELECT look,shader_file_id,texture_count,setting_count,main_texture,data FROM src.materials;",
                            "seed");
        else if (ok)
            ok = probe.exec(kForgetLookReads, "seed");
        // The fact tables, when the published index has them. One that does not was
        // read by a clue revision from before them, so its rows are all read again
        // anyway (adopt_working()); if it claims otherwise its reads are forgotten.
        int64_t fact_tables = 0;
        if (ok && clue_tables == 3 && clue_fp == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name IN "
                                  "('entry_facts','entry_links')",
                                  fact_tables, "seed");
        if (ok && fact_tables == 2)
            ok = probe.exec("INSERT INTO main.entry_facts(base_id,kind,width,height) "
                            "SELECT base_id,kind,width,height FROM src.entry_facts;"
                            "INSERT INTO main.entry_links(base_id,file_id,tag) "
                            "SELECT base_id,file_id,tag FROM src.entry_links;",
                            "seed");
        else if (ok)
            ok = probe.exec("DELETE FROM main.clue_reads WHERE provenance NOT LIKE 'r1:%' AND provenance NOT LIKE"
                            " 'r2:%' AND provenance NOT LIKE 'r3:%';",
                            "seed");
        // The texture tables, when the published index has them with their per-row
        // provenance (one from before, or from the first texture indexer, has not: its
        // texture entries are then read again, adopt_working()).
        int64_t texture_tables = 0, texture_fp = 0;
        ok = ok && probe.scalar_int("SELECT COUNT(*) FROM src.sqlite_master WHERE type='table' AND name IN "
                                    "('texture_metadata','texture_mips')",
                                    texture_tables, "seed");
        if (ok && texture_tables == 2)
            ok = probe.scalar_int("SELECT COUNT(*) FROM pragma_table_info('texture_metadata','src') WHERE name IN "
                                  "('fingerprint','provenance')",
                                  texture_fp, "seed");
        if (ok && texture_tables == 2 && texture_fp == 2)
            ok = probe.exec("INSERT INTO main.texture_metadata(base_id,fourcc,format_id,width,height,mip_count,"
                            "surface_bytes,complete,error,fingerprint,provenance) "
                            "SELECT base_id,fourcc,format_id,width,height,mip_count,surface_bytes,complete,error,"
                            "fingerprint,provenance FROM src.texture_metadata;"
                            "INSERT INTO main.texture_mips(base_id,level,width,height,flags,surface_bytes) "
                            "SELECT base_id,level,width,height,flags,surface_bytes FROM src.texture_mips;",
                            "seed");
        ok = ok && probe.exec("COMMIT", "seed");
        if (!ok) probe.rollback();
        sqlite3_exec(w.db, "DETACH DATABASE src", nullptr, nullptr, nullptr);
    }
    probe.db = nullptr;  // w's connection; not ours to close
}

/// The names of the tables this builder makes, quoted for SQL: what init_schema() leaves in an
/// empty database, so a new table needs no second list.
bool own_tables(std::string& names, std::string& why) {
    Db d;
    const bool ok = [&] {
        if (!d.open(":memory:", SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "own_tables") || !init_schema(d)) return false;
        return d.scalar("SELECT group_concat(quote(name)) FROM sqlite_master WHERE type = 'table'", names, "own_tables");
    }();
    why = d.err;
    return ok;
}

/// Copies every other table of the published index (somebody's own notes) into the working
/// one, as it is now, with its indexes. A leftover copy of an earlier, stopped build goes first.
bool carry_other_tables(Db& w, const fs::path& out) {
    constexpr const char* site = "carry_tables";
    {
        Stmt at;
        if (!w.prepare("ATTACH DATABASE ? AS src", at, site)) return false;
        Binds b;
        b(sqlite3_bind_text(at.st, 1, utf8_of(out).c_str(), -1, SQLITE_TRANSIENT));
        if (!w.bound(b, site) || !w.done(at, site)) return false;
    }
    std::string own, why;
    if (!own_tables(own, why)) return w.fail(site, why);
    const auto quoted = [](const std::string& name) {
        std::string q = "\"";
        for (const char c : name) q += c == '"' ? std::string("\"\"") : std::string(1, c);
        return q + '"';
    };
    const auto list = [&](const char* schema, std::vector<std::array<std::string, 3>>& rows) {
        Stmt st;
        // Tables first. A table's own automatic indexes have no sql and come with it.
        const std::string sql = std::string("SELECT type, name, sql FROM ") + schema +
                                ".sqlite_master WHERE type IN ('table','index') AND sql IS NOT NULL"
                                " AND name NOT LIKE 'sqlite~_%' ESCAPE '~' AND tbl_name NOT IN (" + own +
                                ") ORDER BY type DESC, rowid";
        if (!w.prepare(sql.c_str(), st, site)) return false;
        int rc;
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
            auto& r = rows.emplace_back();
            for (int i = 0; i < 3; ++i) r[static_cast<size_t>(i)] = reinterpret_cast<const char*>(sqlite3_column_text(st.st, i));
        }
        return rc == SQLITE_DONE || w.sql_fail(site, rc);
    };
    bool ok = w.exec("BEGIN", site) && [&] {   // not IMMEDIATE, as in seed_working()
        std::vector<std::array<std::string, 3>> old, now;
        if (!list("main", old) || !list("src", now)) return false;
        for (const auto& [type, name, sql] : old)
            if (type == "table" && !w.exec(("DROP TABLE main." + quoted(name)).c_str(), site)) return false;
        for (const auto& [type, name, sql] : now) {
            // sqlite_master keeps "CREATE TABLE name(...)", without a schema: it lands in main.
            if (!w.exec(sql.c_str(), site)) return false;
            if (type != "table") continue;
            if (!w.exec(("INSERT INTO main." + quoted(name) + " SELECT * FROM src." + quoted(name)).c_str(), site)) return false;
        }
        return w.exec("COMMIT", site);
    }();
    if (!ok) w.rollback();
    const int rc = sqlite3_exec(w.db, "DETACH DATABASE src", nullptr, nullptr, nullptr);
    return ok && (rc == SQLITE_OK || w.sql_fail(site, rc));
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
    size_t clue_reread = 0;      ///< Rows dropped for re-reading their clues
    size_t texture_reread = 0;   ///< Texture rows dropped for decoding again
};

/// The clue and texture rows of the entries listed in temp.<table>, deleted with them.
std::string delete_rows_in(const char* temp_table) {
    std::string out;
    for (const char* t : {"entries", "chunks", "clue_reads", "model_textures", "map_models", "manifest_models",
                          "model_materials", "model_looks", "model_shapes", "model_facts", "entry_facts", "entry_links",
                          "texture_metadata",
                          "texture_mips"})
        out += std::string("DELETE FROM ") + t + " WHERE base_id IN (SELECT base_id FROM temp." + temp_table + ");";
    return out;
}

/// The rows of an older index the current sniffer may type differently: sniff_payload()
/// runs the older checks first, so only these could change. Run on a
/// kSniffOnlyParserVersion index, and on an unstamped one, whose sniffer is unknown
/// (review R45 M1: validation alone kept its riff, binary, exe and asnd rows).
constexpr const char* kSniffChangedRows =
    "INSERT OR IGNORE INTO temp.suspect SELECT base_id FROM entries "
    "WHERE error LIKE 'read:%' OR type IN ('binary','riff','exe','asnd')";

constexpr const char* kBinaryChangedRows =
    "INSERT OR IGNORE INTO temp.suspect SELECT base_id FROM entries "
    "WHERE error LIKE 'read:%' OR type = 'binary'";

/// Gives the clue rows of @p kind that an older reader read, and this one would read the same,
/// this build's provenance @p now. Whether they fit their entry's bytes is asked after it.
bool keep_older_clues(Db& w, const ClueKind& kind, const std::string& now) {
    Stmt st;
    Binds b;
    const std::string sql =
        std::string("UPDATE clue_reads SET provenance = ?1 WHERE provenance IS NOT ?1 AND provenance LIKE 'r%:%'"
                    " AND CAST(substr(provenance, 2) AS INTEGER) BETWEEN ?2 AND ?3") +
        (kind.uses_template ? " AND substr(provenance, instr(provenance, ':')) = ?4" : "") +
        " AND base_id IN (SELECT base_id FROM entries WHERE " +
        (kind.container.empty() ? "type = ?5)" : "type = 'packfile' AND container = ?5)");
    if (!w.prepare(sql.c_str(), st, "keep_clues")) return false;
    const std::string digest = now.substr(std::min(now.find(':'), now.size()));
    b(sqlite3_bind_text(st.st, 1, now.c_str(), -1, SQLITE_TRANSIENT));
    b(sqlite3_bind_int(st.st, 2, kind.since));
    b(sqlite3_bind_int(st.st, 3, clue_revision_of(now)));
    if (kind.uses_template) b(sqlite3_bind_text(st.st, 4, digest.c_str(), -1, SQLITE_TRANSIENT));
    b(sqlite3_bind_text(st.st, 5, (kind.container.empty() ? kind.type : kind.container).c_str(), -1, SQLITE_TRANSIENT));
    return w.bound(b, "keep_clues") && w.done(st, "keep_clues");
}

/// Makes the working file's rows trustworthy for this build, then stamps it working --
/// one transaction (review R20 #6, #12). Rows are reused only under a provenance that
/// matches (row_reuse()): another parser version drops them all (kSniffOnlyParserVersion
/// to kSniffOnlyTargetVersion only the rows its sniffer may have typed differently);
/// unstamped rows (a legacy index, or a build before provenance was stamped) are
/// validated, and the suspect ones and those the sniffer may type differently dropped,
/// so they are re-read; a different template re-resolves variants in place. Whatever this
/// file was before, it is not complete now; the legacy keys go too, so an older reader
/// that opens it sees no stamp at all.
bool adopt_working(Db& w, const ArchiveIdentity& id, const std::string& dat_path, const Provenance& want,
                   const json& tpl, const std::string& gen_id, bool full, const std::vector<ClueKind>& kinds,
                   Adopted& a) {
    if (!w.exec("BEGIN IMMEDIATE", "begin_working")) return false;
    auto body = [&]() -> bool {
        std::map<std::string, std::string> meta;
        if (!read_meta(w, meta, "adopt")) return false;
        const GenerationInfo g = classify_generation(meta);
        const RowReuse reuse = row_reuse(g.parser_version, want.parser);
        if (reuse == RowReuse::None) {
            if (!w.exec("DELETE FROM entries; DELETE FROM chunks; DELETE FROM clue_reads; DELETE FROM model_textures;"
                        "DELETE FROM model_materials; DELETE FROM model_looks; DELETE FROM materials;"
                        "DELETE FROM model_shapes; DELETE FROM model_facts; DELETE FROM map_models; DELETE FROM manifest_models;"
                        "DELETE FROM entry_facts; DELETE FROM entry_links; DELETE FROM texture_metadata;"
                        "DELETE FROM texture_mips;",
                        "adopt"))
                return false;
            a.wiped = true;
        } else {
            int64_t n = 0;
            if (!w.exec("CREATE TEMP TABLE IF NOT EXISTS suspect(base_id INTEGER PRIMARY KEY); DELETE FROM temp.suspect;",
                        "adopt"))
                return false;
            const std::string find =
                reuse == RowReuse::Validated ? std::string(kSuspectRows) + kSniffChangedRows
                : reuse == RowReuse::SniffOnly
                    ? (g.parser_version == kSniffOnlyParserVersion ? kSniffChangedRows : kBinaryChangedRows)
                    : std::string("INSERT OR IGNORE INTO temp.suspect SELECT base_id FROM entries WHERE error LIKE 'read:%'");
            if (!w.exec(find.c_str(), "adopt") || !w.exec(delete_rows_in("suspect").c_str(), "adopt") ||
                !w.scalar_int("SELECT COUNT(*) FROM temp.suspect", n, "adopt") ||
                !w.exec("DROP TABLE temp.suspect", "adopt"))
                return false;
            a.suspect = static_cast<size_t>(n);
            if (g.template_digest != want.tpl && !reresolve_variants(w, tpl, a.variants_changed)) return false;
        }
        // Clue rows (index_builder.h): a clue entry (is_clue_entry()) this build can read clues
        // from but that has none (an index from before the tables, or rows written
        // without a reader or a template), whose clues were read from other bytes (a
        // builder that predates the tables re-read the entry), or whose clues another
        // reader revision or template read (review R25 H1), is read again. Each row
        // carries its own provenance, so a build in between -- without clues, by an older
        // builder, or cancelled -- cannot make old rows look current.
        if (want.clues) {
            for (const ClueKind& kind : kinds)
                if (!keep_older_clues(w, kind, want.clue)) return false;
            int64_t n = 0;
            Stmt find;
            Binds b;
            if (!w.exec("CREATE TEMP TABLE IF NOT EXISTS clue_redo(base_id INTEGER PRIMARY KEY);"
                        "DELETE FROM temp.clue_redo;",
                        "adopt") ||
                !w.prepare(("INSERT INTO temp.clue_redo SELECT e.base_id FROM entries e "
                            "LEFT JOIN clue_reads r ON r.base_id = e.base_id WHERE " +
                            clue_entries_sql(ClueSet::Facts) +
                            " AND (r.base_id IS NULL OR r.fingerprint IS NOT e.fingerprint OR r.provenance IS NOT ?)")
                               .c_str(),
                           find, "adopt"))
                return false;
            b(sqlite3_bind_text(find.st, 1, want.clue.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "adopt") || !w.done(find, "adopt") || !w.exec(delete_rows_in("clue_redo").c_str(), "adopt") ||
                !w.scalar_int("SELECT COUNT(*) FROM temp.clue_redo", n, "adopt") ||
                !w.exec("DROP TABLE temp.clue_redo", "adopt"))
                return false;
            a.clue_reread = static_cast<size_t>(n);
        }
        // Texture rows, the same way: a texture entry with no texture_metadata row (an
        // index from before the tables: its first incremental build backfills them), one
        // decoded from other bytes, or by another texture revision, is read again. So is
        // one whose mip rows do not add up. Recorded decode failures are kept like any
        // other row; a new revision or --full decodes them again.
        {
            int64_t n = 0;
            Stmt find;
            Binds b;
            if (!w.exec("CREATE TEMP TABLE IF NOT EXISTS texture_redo(base_id INTEGER PRIMARY KEY);"
                        "DELETE FROM temp.texture_redo;",
                        "adopt") ||
                !w.prepare("INSERT INTO temp.texture_redo SELECT e.base_id FROM entries e "
                           "LEFT JOIN texture_metadata t ON t.base_id = e.base_id "
                           "WHERE e.type = 'texture' AND (t.base_id IS NULL OR t.fingerprint IS NOT e.fingerprint "
                           "OR t.provenance IS NOT ? OR t.mip_count IS NOT "
                           "(SELECT COUNT(*) FROM texture_mips m WHERE m.base_id = e.base_id))",
                           find, "adopt"))
                return false;
            b(sqlite3_bind_text(find.st, 1, want.texture.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "adopt") || !w.done(find, "adopt") ||
                !w.exec(delete_rows_in("texture_redo").c_str(), "adopt") ||
                !w.scalar_int("SELECT COUNT(*) FROM temp.texture_redo", n, "adopt") ||
                !w.exec("DROP TABLE temp.texture_redo", "adopt"))
                return false;
            a.texture_reread = static_cast<size_t>(n);
        }
        return put_meta(w, {{kMetaSchemaVersion, kIndexSchemaVersion},
                            {kMetaGenerationState, "working"},
                            {kMetaArchiveRevision, id.to_string()},
                            {kMetaParserVersion, want.parser},
                            {kMetaTemplateDigest, want.tpl},
                            {kMetaGenerationId, gen_id},
                            {kMetaBuildKind, full ? "full" : "incremental"},
                            {"dat_path", to_utf8(castlemist::core::from_ansi(dat_path))}}) &&
               w.exec("COMMIT", "commit_working");
    };
    if (!body()) {
        w.rollback();
        return false;
    }
    return true;
}

/// One transaction: reconcile against the archive, verify, stamp complete. Polls
/// @p cancel; a cancel rolls the transaction back (Db::cancelled set). @p on_step gets
/// (file ids mapped + rows verified, of both) as it goes: this runs for a while after
/// the last entry is read.
bool complete_generation(Db& w, const Gw2Dat& dat, const ArchiveIdentity& id, const BuildOptions& opt,
                         const Provenance& prov, const std::string& gen_id, const std::atomic<bool>* cancel,
                         const std::function<void(size_t step, size_t steps)>& on_step) {
    const sqlite3_int64 n = static_cast<sqlite3_int64>(dat.mft_data_list.size());
    const size_t steps = dat.mft_file_id_data_list.size() + static_cast<size_t>(n);
    size_t step = 0;
    auto stop_requested = [&](size_t i) {
        if ((i & 0x1FFF) != 0) return false;
        if (on_step) on_step(step, steps);
        if (!cancel || !cancel->load()) return false;
        w.cancelled = true;
        return !w.fail("cancelled", "cancelled during reconciliation");
    };
    if (on_step) on_step(0, steps);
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
        if (!w.exec(kEntryIndexes, "read_indexes")) return false;
        // Clue rows past the end, orphaned, or of an entry that
        // a patch turned into something else.
        const std::string clue_entries = "(SELECT e.base_id FROM entries e WHERE " +
                                         clue_entries_sql(ClueSet::Facts) + ")";
        if (!w.exec(("DELETE FROM clue_reads WHERE base_id NOT IN " + clue_entries +
                     ";DELETE FROM entry_facts WHERE base_id NOT IN " + clue_entries +
                     ";DELETE FROM entry_links WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container IN ('AFNT','txtm','MODL'));"
                     "DELETE FROM model_materials WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'MODL');"
                     "DELETE FROM model_shapes WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'MODL');"
                     "DELETE FROM model_facts WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'MODL');"
                     "DELETE FROM model_looks WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'MODL');"
                     "DELETE FROM materials WHERE look NOT IN (SELECT look FROM model_looks);"
                     "DELETE FROM model_textures WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'MODL');"
                     "DELETE FROM map_models WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'mapc');"
                     "DELETE FROM manifest_models WHERE base_id NOT IN (SELECT base_id FROM entries"
                     " WHERE type = 'packfile' AND container = 'cmaC');")
                        .c_str(),
                    "reconcile_clues"))
            return false;
        // Texture rows likewise: past the end, orphaned, or of an entry that is no
        // longer a texture.
        if (!w.exec("DELETE FROM texture_metadata WHERE base_id NOT IN (SELECT base_id FROM entries"
                    " WHERE type = 'texture');"
                    "DELETE FROM texture_mips WHERE base_id NOT IN (SELECT base_id FROM texture_metadata);",
                    "reconcile_textures"))
            return false;
        // The mapping, wholesale from this archive's canonical file-id table (gw2dat.h:
        // one pair per fileId). Per-row resume cannot see a
        // fileId move between two unchanged entries; this can.
        if (!w.exec("DROP INDEX IF EXISTS ix_fileids_base;DELETE FROM file_ids", "reconcile_file_ids")) return false;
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
                ++step;
            }
        }
        if (!w.exec(kReadIndexes, "read_indexes")) return false;
        // Check the rows seeded from an older index or resumed from an older run.
        if (!verify_entries(w, dat, "verify", stop_requested, [&] { ++step; })) return false;
        if (injected(w.hooks, "verify")) return w.fail("verify", "injected failure");
        if (pairs != id.file_ids)
            return w.fail("verify", std::to_string(pairs) + " file ids, the revision says " +
                                        std::to_string(id.file_ids));
        // The clue tables are stamped only when this build read clues and every clue
        // container has its clue_reads row, read from its current bytes by this build's
        // reader and template (review R25 H1); otherwise readers leave them alone.
        int64_t uncovered = 1, textures_uncovered = 1;
        if (prov.clues && !count_uncovered_clues(w, prov.clue, uncovered)) return false;
        // The texture tables likewise: stamped only when every texture entry has rows
        // decoded from its current bytes by this build's texture revision.
        if (!count_uncovered_textures(w, prov.texture, textures_uncovered)) return false;
        std::vector<std::pair<std::string, std::string>> stamp = {
            {kMetaSchemaVersion, kIndexSchemaVersion},
            {kMetaGenerationState, "complete"},
            {kMetaArchiveRevision, id.to_string()},
            {kMetaParserVersion, prov.parser},
            {kMetaTemplateDigest, prov.tpl},
            {kMetaGenerationId, gen_id},
            {kMetaBuildKind, opt.full ? "full" : "incremental"},
            {"dat_path", to_utf8(castlemist::core::from_ansi(opt.dat_path))},
            {"dat_size", std::to_string(dat.file_info.file_size)},
            {"mft_entries", std::to_string(n)},
            {"dat_fingerprint", castlemist::db::fingerprint_of(dat).to_string()},
            {"file_id_count", std::to_string(pairs)},
            {"completed_at", std::to_string(static_cast<long long>(std::time(nullptr)))}};
        if (prov.clues && uncovered == 0) {
            stamp.emplace_back(kMetaClueTables, "1");
            stamp.emplace_back(kMetaClueProvenance, prov.clue);
        }
        if (textures_uncovered == 0) stamp.emplace_back(kMetaTextureTables, prov.texture);
        return put_meta(w, stamp) && w.exec("COMMIT", "commit_complete");
    };
    if (!body()) {
        w.rollback();
        return false;
    }
    if (on_step) on_step(steps, steps);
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
               r.placements.size() * sizeof(r.placements[0]) + r.fact_kind.size() +
               r.links.size() * sizeof(ClueLink) + r.materials.size() * sizeof(ModelMaterialClue) +
               r.shape.size();
    for (const ChunkInfo& c : r.chunks) n += sizeof(ChunkInfo) + c.fourcc.size() + c.variant.size();
    for (const auto& model : r.manifest_models) n += sizeof(model) + model.asset_path.size();
    for (const ModelMaterialClue& m : r.materials) n += m.data.size();
    n += r.texture.fourcc.size() + r.texture.error.size() + r.texture.mips.size() * sizeof(MipInfo);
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
    const std::string clue_prov;     // Provenance::clue
    const std::string texture_prov;  // Provenance::texture
    Stmt ins_entry, del_chunks, ins_chunk;
    Stmt del_materials, ins_material, del_shape, ins_shape, del_model, ins_model, del_looks, ins_look, ins_look_data;
    Stmt del_clue_read, del_textures, del_placements, del_manifest_models, del_fact, del_links;
    Stmt ins_clue_read, ins_texture, ins_placement, ins_manifest_model, ins_fact, ins_link;
    Stmt del_texture_meta, del_texture_mips, ins_texture_meta, ins_texture_mip;
    RowWriter(Db& db, std::string prov, std::string tex_prov)
        : w(db), clue_prov(std::move(prov)), texture_prov(std::move(tex_prov)) {}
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
               w.prepare("DELETE FROM model_materials WHERE base_id=?", del_materials, "prepare") &&
               w.prepare("INSERT INTO model_materials(base_id,slot,material_file_id,texture_count) VALUES(?,?,?,?)",
                         ins_material, "prepare") &&
               w.prepare("DELETE FROM model_shapes WHERE base_id=?", del_shape, "prepare") &&
               w.prepare("INSERT INTO model_shapes(base_id,shape) VALUES(?,?)", ins_shape, "prepare") &&
               w.prepare("DELETE FROM model_facts WHERE base_id=?", del_model, "prepare") &&
               w.prepare("INSERT INTO model_facts(base_id," CM_MODEL_FACT_COLUMNS ")"
                         " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", ins_model, "prepare") &&
               w.prepare("DELETE FROM model_looks WHERE base_id=?", del_looks, "prepare") &&
               w.prepare("INSERT INTO model_looks(base_id,slot,look) VALUES(?,?,?)", ins_look, "prepare") &&
               w.prepare("INSERT OR IGNORE INTO materials(look,shader_file_id,texture_count,setting_count,main_texture,"
                         "data) VALUES(?,?,?,?,?,?)", ins_look_data, "prepare") &&
               w.prepare("DELETE FROM model_textures WHERE base_id=?", del_textures, "prepare") &&
               w.prepare("DELETE FROM map_models WHERE base_id=?", del_placements, "prepare") &&
               w.prepare("DELETE FROM manifest_models WHERE base_id=?", del_manifest_models, "prepare") &&
               w.prepare("DELETE FROM entry_facts WHERE base_id=?", del_fact, "prepare") &&
               w.prepare("DELETE FROM entry_links WHERE base_id=?", del_links, "prepare") &&
               w.prepare("INSERT INTO entry_facts(base_id,kind,width,height) VALUES(?,?,?,?)", ins_fact,
                         "prepare") &&
               w.prepare("INSERT INTO entry_links(base_id,file_id,tag) VALUES(?,?,?)", ins_link, "prepare") &&
               w.prepare("INSERT INTO clue_reads(base_id,status,fingerprint,provenance) VALUES(?,?,?,?)",
                         ins_clue_read, "prepare") &&
               w.prepare("INSERT INTO model_textures(base_id,texture_file_id) VALUES(?,?)", ins_texture, "prepare") &&
               w.prepare("INSERT INTO map_models(base_id,model_file_id,placements) VALUES(?,?,?)", ins_placement,
                         "prepare") &&
               w.prepare("INSERT INTO manifest_models(base_id,ordinal,model_file_id,collision_file_id,asset_path) "
                         "VALUES(?,?,?,?,?)", ins_manifest_model, "prepare") &&
               w.prepare("DELETE FROM texture_metadata WHERE base_id=?", del_texture_meta, "prepare") &&
               w.prepare("DELETE FROM texture_mips WHERE base_id=?", del_texture_mips, "prepare") &&
               w.prepare("INSERT INTO texture_metadata(base_id,fourcc,format_id,width,height,mip_count,"
                         "surface_bytes,complete,error,fingerprint,provenance) VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                         ins_texture_meta, "prepare") &&
               w.prepare("INSERT INTO texture_mips(base_id,level,width,height,flags,surface_bytes) "
                         "VALUES(?,?,?,?,?,?)", ins_texture_mip, "prepare");
    }
    /// The entry's texture rows are replaced with it, whatever its type now (a patch can
    /// turn a texture into something else). The metadata row carries the entry's
    /// fingerprint and this build's texture revision; it and its mip rows are written in
    /// the entry's batch transaction ("insert_texture_meta", "insert_texture_mip").
    bool write_texture(const EntryResult& r) {
        for (Stmt* del : {&del_texture_mips, &del_texture_meta}) {
            sqlite3_reset(del->st);
            Binds d;
            d(sqlite3_bind_int64(del->st, 1, r.base_id));
            if (!w.bound(d, "delete_texture") || !w.done(*del, "delete_texture")) return false;
        }
        if (r.type != "texture") return true;
        const TextureInfo& t = r.texture;
        {
            sqlite3_stmt* st = ins_texture_meta.st;
            sqlite3_reset(st);
            Binds b;
            b(sqlite3_bind_int64(st, 1, r.base_id));
            b(sqlite3_bind_text(st, 2, t.fourcc.c_str(), -1, SQLITE_TRANSIENT));
            b(t.format < 0 ? sqlite3_bind_null(st, 3) : sqlite3_bind_int(st, 3, t.format));
            b(sqlite3_bind_int64(st, 4, t.width));
            b(sqlite3_bind_int64(st, 5, t.height));
            b(sqlite3_bind_int64(st, 6, static_cast<sqlite3_int64>(t.mips.size())));
            b(sqlite3_bind_int64(st, 7, static_cast<sqlite3_int64>(t.bytes)));
            b(sqlite3_bind_int(st, 8, t.error.empty() ? 1 : 0));
            b(sqlite3_bind_text(st, 9, t.error.c_str(), -1, SQLITE_TRANSIENT));
            b(sqlite3_bind_text(st, 10, r.fingerprint.c_str(), -1, SQLITE_TRANSIENT));
            b(sqlite3_bind_text(st, 11, texture_prov.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "bind_texture") || !w.done(ins_texture_meta, "insert_texture_meta")) return false;
        }
        for (size_t level = 0; level < t.mips.size(); ++level) {
            const MipInfo& m = t.mips[level];
            sqlite3_stmt* st = ins_texture_mip.st;
            sqlite3_reset(st);
            Binds b;
            b(sqlite3_bind_int64(st, 1, r.base_id));
            b(sqlite3_bind_int64(st, 2, static_cast<sqlite3_int64>(level)));
            b(sqlite3_bind_int64(st, 3, m.width));
            b(sqlite3_bind_int64(st, 4, m.height));
            b(sqlite3_bind_int64(st, 5, m.flags));
            b(sqlite3_bind_int64(st, 6, static_cast<sqlite3_int64>(m.bytes)));
            if (!w.bound(b, "bind_texture") || !w.done(ins_texture_mip, "insert_texture_mip")) return false;
        }
        return true;
    }
    /// The entry's clue rows are replaced with it, like its chunks: a row read without a
    /// clue reader leaves none (and is read again by a build that has one). An entry a
    /// patch turned into something else loses its rows when the generation completes
    /// (reconcile_clues). The clue_reads row (with
    /// its fingerprint and provenance) and the payload rows are written in one batch
    /// transaction; each insert is its own checked site ("insert_clue_read",
    /// "insert_clue_texture", "insert_clue_placement", "insert_clue_manifest_model",
    /// "insert_clue_fact", "insert_clue_link", "insert_clue_material",
    /// "insert_clue_look", "insert_clue_shape") for failure injection.
    bool write_clues(const EntryResult& r) {
        if (!is_clue_entry(r.type, r.container)) return true;
        for (Stmt* del : {&del_clue_read, &del_textures, &del_placements, &del_manifest_models, &del_fact,
                          &del_links, &del_materials, &del_looks, &del_shape, &del_model}) {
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
        for (const ModelMaterialClue& m : r.materials) {
            sqlite3_reset(ins_material.st);
            Binds b;
            b(sqlite3_bind_int64(ins_material.st, 1, r.base_id));
            b(sqlite3_bind_int64(ins_material.st, 2, m.slot));
            b(sqlite3_bind_int64(ins_material.st, 3, m.material_file_id));
            b(sqlite3_bind_int64(ins_material.st, 4, m.texture_count));
            if (!w.bound(b, "bind_clues") || !w.done(ins_material, "insert_clue_material")) return false;
            if (!m.look) continue;
            const auto look = static_cast<sqlite3_int64>(m.look);
            sqlite3_reset(ins_look.st);
            Binds l;
            l(sqlite3_bind_int64(ins_look.st, 1, r.base_id));
            l(sqlite3_bind_int64(ins_look.st, 2, m.slot));
            l(sqlite3_bind_int64(ins_look.st, 3, look));
            if (!w.bound(l, "bind_clues") || !w.done(ins_look, "insert_clue_look")) return false;
            sqlite3_stmt* d = ins_look_data.st;
            sqlite3_reset(d);
            Binds v;
            v(sqlite3_bind_int64(d, 1, look));
            v(sqlite3_bind_int64(d, 2, m.material_file_id));
            v(sqlite3_bind_int64(d, 3, m.file_count));
            v(sqlite3_bind_int64(d, 4, m.setting_count));
            v(sqlite3_bind_int64(d, 5, m.main_texture));
            v(sqlite3_bind_blob(d, 6, m.data.data(), static_cast<int>(m.data.size()), SQLITE_TRANSIENT));
            if (!w.bound(v, "bind_clues") || !w.done(ins_look_data, "insert_clue_look")) return false;
        }
        if (!r.shape.empty()) {
            sqlite3_reset(ins_shape.st);
            Binds b;
            b(sqlite3_bind_int64(ins_shape.st, 1, r.base_id));
            b(sqlite3_bind_blob(ins_shape.st, 2, r.shape.data(), static_cast<int>(r.shape.size()), SQLITE_TRANSIENT));
            if (!w.bound(b, "bind_clues") || !w.done(ins_shape, "insert_clue_shape")) return false;
        }
        if (r.model) {
            const ModelFactsClue& f = *r.model;
            sqlite3_stmt* s = ins_model.st;
            sqlite3_reset(s);
            Binds b;
            int at = 0;
            b(sqlite3_bind_int64(s, ++at, r.base_id));
            const auto number = [&](int64_t n) { b(n < 0 ? sqlite3_bind_null(s, ++at) : sqlite3_bind_int64(s, ++at, n)); };
            for (int64_t n : {f.meshes, f.triangles, f.vertices}) number(n);
            for (float v : f.size) b(v >= 0 ? sqlite3_bind_double(s, ++at, v) : sqlite3_bind_null(s, ++at));
            for (int64_t n : {f.glow, f.shapes, f.materials, f.clips, f.imports, f.particles, f.lights, f.streaks,
                              f.lightning, f.bones})
                number(n);
            if (!w.bound(b, "bind_clues") || !w.done(ins_model, "insert_clue_model")) return false;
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
        for (size_t i = 0; i < r.manifest_models.size(); ++i) {
            const auto& model = r.manifest_models[i];
            if (model.model_file_id == 0) continue;
            sqlite3_stmt* st = ins_manifest_model.st;
            sqlite3_reset(st);
            Binds b;
            b(sqlite3_bind_int64(st, 1, r.base_id));
            b(sqlite3_bind_int64(st, 2, i));
            b(sqlite3_bind_int64(st, 3, model.model_file_id));
            b(sqlite3_bind_int64(st, 4, model.collision_file_id));
            b(sqlite3_bind_text(st, 5, model.asset_path.c_str(), -1, SQLITE_TRANSIENT));
            if (!w.bound(b, "bind_clues") || !w.done(ins_manifest_model, "insert_clue_manifest_model"))
                return false;
        }
        if (!r.fact_kind.empty() || r.fact_width || r.fact_height) {
            sqlite3_reset(ins_fact.st);
            Binds b;
            b(sqlite3_bind_int64(ins_fact.st, 1, r.base_id));
            b(sqlite3_bind_text(ins_fact.st, 2, r.fact_kind.c_str(), -1, SQLITE_TRANSIENT));
            b(sqlite3_bind_int64(ins_fact.st, 3, r.fact_width));
            b(sqlite3_bind_int64(ins_fact.st, 4, r.fact_height));
            if (!w.bound(b, "bind_clues") || !w.done(ins_fact, "insert_clue_fact")) return false;
        }
        for (const ClueLink& l : r.links) {
            sqlite3_reset(ins_link.st);
            Binds b;
            b(sqlite3_bind_int64(ins_link.st, 1, r.base_id));
            b(sqlite3_bind_int64(ins_link.st, 2, l.file_id));
            b(sqlite3_bind_int64(ins_link.st, 3, l.tag));
            if (!w.bound(b, "bind_clues") || !w.done(ins_link, "insert_clue_link")) return false;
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
        // count (same value as size_final, which stays for backward compat).
        // mft_usize is computed from the MFT size and is 0 for compressed entries.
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
        return write_clues(r) && write_texture(r);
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

uint64_t index_update_bytes(const std::string& db_path) {
    std::error_code ec;
    const auto size = [&](const fs::path& p) {
        const uint64_t n = fs::file_size(p, ec);
        return ec ? uint64_t{0} : n;
    };
    const uint64_t index = size(u8path(db_path));
    if (!index) return 0;
    uint64_t there = size(u8path(working_index_path(db_path)));
    for (const char* s : kSidecars) there += size(sidecar(u8path(working_index_path(db_path)), s));
    // Measured: the new index and its log reach 1.7 times the old index's size.
    constexpr uint64_t kSpare = uint64_t{256} << 20;
    const uint64_t whole = index * 2 + kSpare;
    return whole > there + kSpare ? whole - there : kSpare;
}

std::optional<std::string> index_destination_identity(const std::string& db_path, std::string& error) {
    Paths P;
    DWORD win_rc = 0;
    error.clear();
    if (!resolve_paths(db_path, P, error, &win_rc)) {
        if (win_rc != ERROR_FILE_NOT_FOUND && win_rc != ERROR_PATH_NOT_FOUND) return std::nullopt;
        error.clear();
        return std::string{};
    }
    return destination_identity(P.out, error, win_rc);
}

bool is_clue_container(const std::string& container) {
    return container == "MODL" || container == "mapc" || container == "cmaC" || container == "ASND" ||
           container == "AFNT" || container == "txtm";
}

// clue_entries_sql(ClueSet::Facts) is this in SQL: keep the two the same.
bool is_clue_entry(const std::string& type, const std::string& container) {
    if (type == "packfile") return is_clue_container(container);
    return type == "text" || type == "dds" || type == "png" || type == "jpeg" || type == "webp";
}

BuildResult publish_index(const std::string& db_path, const std::string& dat_path, const std::string& generation_id,
                          const BuildTestHooks* hooks, const std::atomic<bool>* cancel,
                          const std::function<void(const BuildProgress&)>& on_progress, bool recovery_only,
                          unsigned retry_ms, const std::optional<std::string>& expected_destination) {
    auto failed = [&](std::string m) { return result(BuildOutcome::Failed, std::move(m), generation_id); };
    auto cancelled = [&] {
        return result(BuildOutcome::Cancelled, "Cancelled before publication.", generation_id);
    };
    auto deferred = [&](std::string why) {
        return result(BuildOutcome::PendingPromotion, std::move(why), generation_id);
    };
    if (recovery_only && generation_id.empty()) return failed("recovery requires an expected generation ID");
    PublicationRetry retry(cancel, retry_ms);
    if (retry.cancelled()) return cancelled();
    Session s;
    std::string why;
    DWORD win_rc = 0;
    while (!resolve_paths(db_path, s.P, why, &win_rc)) {
        if (!sharing_error(win_rc)) return failed(why);
        if (!retry.pause()) return retry.cancelled() ? cancelled() : deferred(why);
        win_rc = 0;
    }
    bool busy = false;
    while (!s.lock.acquire(s.P, why, &busy)) {
        if (!busy) return failed(why);
        if (!retry.pause()) return retry.cancelled() ? cancelled() : deferred(why);
        busy = false;
    }
    for (;;) {
        if (s.pin.open(dat_path, why, &win_rc)) break;
        if (!sharing_error(win_rc)) return failed(why);
        if (!retry.pause()) return retry.cancelled() ? cancelled() : deferred(why);
    }
    if (!check_aliases(s.P, s.pin, {}, why)) return failed(why);
    const auto owner = retry.run([&] { return working_owner(s.P.working, why); }, Owner::Busy);
    if (retry.cancelled()) return cancelled();
    switch (owner) {
    case Owner::Busy: return deferred(why);
    case Owner::NotOurs:
    case Owner::Error: return failed(why);
    case Owner::Ours:
        return publish_working(s.P, dat_path, hooks, cancel, retry, generation_id, false,
                               recovery_only ? PublicationKind::Recovery : PublicationKind::Direct,
                               expected_destination, on_progress);
    case Owner::Missing: break;
    }

    // Nothing pending. Verify the exact generation if a previous attempt already moved it.
    Gw2Dat dat;
    const auto id = read_archive_for_publication(dat_path, dat, why);
    if (retry.cancelled()) return cancelled();
    if (!id) return failed(why);
    ProbeResult pr;
    retry.run([&] {
        pr = validate_candidate(s.P.out, hooks, cancel, dat, *id, generation_id, true);
        return pr.kind;
    }, Probe::Busy);
    if (retry.cancelled()) return cancelled();
    if (pr.kind == Probe::Busy) return deferred(pr.why);
    if (pr.kind == Probe::Ok) return result(BuildOutcome::Completed, "", pr.g.gen.generation_id);
    return failed("nothing to publish: no working index beside " + s.P.out_u8 +
                  (pr.why.empty() ? std::string() : " (" + pr.why + ")"));
}

PendingIndex pending_index(const std::string& db_path) {
    PendingIndex out;
    Paths P;
    std::string why;
    if (db_path.empty()) return out;
    DWORD win_rc = 0;
    if (!resolve_paths(db_path, P, why, &win_rc)) {
        if (win_rc == ERROR_FILE_NOT_FOUND || win_rc == ERROR_PATH_NOT_FOUND) return out;
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = why;
        return out;
    }
    out.working_path = utf8_of(P.working);
    DestinationLock lock;
    if (!lock.acquire(P, why)) {
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = why;
        return out;
    }
    switch (working_owner(P.working, why)) {
    case Owner::Missing: return out;
    case Owner::NotOurs:
        out.kind = PendingIndex::Kind::Foreign;
        out.why = why;
        return out;
    case Owner::Busy:
    case Owner::Error:
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = why;
        return out;
    case Owner::Ours: break;
    }
    // A WAL file is a build mid-way, or one stopped before it finalized: opening it, even
    // read-only, may create a -shm beside it, which would then block its publication. The
    // next build recovers it either way.
    uint8_t h[100];
    const auto header = read_header(P.working, h, why);
    if (header == Header::Error) {
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = why;
        return out;
    }
    if (header != Header::Sqlite || h[18] == 2 || h[19] == 2) {
        out.kind = PendingIndex::Kind::Unfinished;
        return out;
    }
    std::vector<std::string> present;
    if (!sidecars_of(P.working, present, why)) {
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = why;
        return out;
    }
    if (!present.empty()) {
        out.kind = PendingIndex::Kind::Unfinished;  // a journal to recover: the next build does
        return out;
    }
    const ProbeResult wp = probe_index(P.working, nullptr, "pending_probe");
    if (wp.kind == Probe::Busy || wp.kind == Probe::Error) {
        out.kind = PendingIndex::Kind::Unreadable;
        out.why = wp.why;
        return out;
    }
    if (wp.kind != Probe::Ok) {
        out.kind = PendingIndex::Kind::Unfinished;  // damaged: the next build starts it over
        return out;
    }
    const auto dat = wp.g.meta.find("dat_path");
    if (dat != wp.g.meta.end()) out.dat_path = dat->second;
    // A complete generation of another parser version (a build by an older castlemist)
    // cannot be published -- publish_index() requires this one's -- but a build adopts it,
    // re-reading what that version recorded differently (review R45 L4).
    out.kind = wp.g.gen.revision && !wp.g.gen.generation_id.empty() &&
                       wp.g.gen.parser_version == kParserVersion &&
                       complete_for(wp.g, *wp.g.gen.revision, nullptr, nullptr)
                   ? PendingIndex::Kind::Complete
                   : PendingIndex::Kind::Unfinished;
    if (out.kind == PendingIndex::Kind::Complete) out.generation_id = wp.g.gen.generation_id;
    return out;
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
    // Whoever closes the index for us may need a moment for the readers that still run.
    PublicationRetry retry(cancel, opt.release_destination ? 12000 : 2000);
    auto check_selected_destination = [&] {
        return retry.run([&] { return check_destination(P, opt.expected_destination, why); },
                         DestinationMatch::Busy) == DestinationMatch::Yes;
    };
    if (!check_selected_destination()) return failed(why);

    {
        BuildProgress p; p.loading_mft = true; p.phase = BuildPhase::LoadingMft;
        report(p);
    }
    Gw2Dat dat;
    try { load_dat_file(dat, opt.dat_path); }
    catch (const std::exception& ex) { return failed(std::string("cannot load archive: ") + ex.what()); }
    const size_t N = dat.mft_data_list.size();
    const ArchiveIdentity id = archive_identity_of(dat);

    Owner owner = retry.run([&] { return working_owner(P.working, why); }, Owner::Busy);
    if (owner == Owner::NotOurs || owner == Owner::Busy || owner == Owner::Error) return failed(why);

    // A pending candidate first: a complete working generation of this revision and
    // provenance is newer than anything published, so it is published, not deleted.
    if (owner == Owner::Ours) {
        Db probe;
        std::string check;
        std::map<std::string, std::string> meta;
        const bool readable = probe.open(P.working, SQLITE_OPEN_READWRITE, "open_working") &&
                              probe.scalar("PRAGMA quick_check", check, "quick_check") &&
                              read_meta(probe, meta, "quick_check");
        if (!readable && (classify_sqlite_failure(probe) == Probe::Error || sqlite_busy(probe.rc, probe.win_rc)))
            return failed(probe.err);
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
            if (g.state == IndexGeneration::Complete && !g.generation_id.empty() && g.revision && *g.revision == id &&
                g.parser_version == want.parser && g.template_digest == want.tpl &&
                (!want.clues || (g.clue_tables && g.clue_provenance == want.clue)) &&
                g.texture_tables == want.texture && (!opt.full || was_full)) {
                bool invalid = false;
                BuildResult r = publish_working(P, opt.dat_path, hooks, cancel, retry, g.generation_id,
                                                opt.replace_damaged, PublicationKind::ResumedBuild,
                                                opt.expected_destination, on_progress, &invalid,
                                                opt.release_destination);
                if (!invalid) return r;
                if (!remove_db_files(P.working, why)) return failed(why);
                owner = Owner::Missing;
            }
            if (owner == Owner::Ours && opt.full) {
                if (!remove_db_files(P.working, why)) return failed(why);
                owner = Owner::Missing;
            }
        }
    }

    // What is at db_path now: a castlemist index, or nothing. A hot journal or WAL beside
    // it is recovered by SQLite first (a read-only connection cannot roll a hot journal
    // back, so it could not classify the file). Publication repeats all of this.
    {
        if (!check_selected_destination()) return failed(why);
        std::vector<std::string> present;
        if (!sidecars_of(P.out, present, why)) return failed(why);
        if (!present.empty()) {
            std::string cwhy;
            const auto contained =
                retry.run([&] { return make_self_contained(P.out, nullptr, cwhy); }, Contained::InUse);
            if (contained == Contained::InUse || (contained == Contained::Error && !opt.replace_damaged))
                return failed(P.out_u8 + " " + cwhy);
        }
    }
    ProbeResult dest;
    retry.run([&] {
        dest = probe_index(P.out, hooks, "probe_dest");
        return dest.kind;
    }, Probe::Busy);
    bool busy = false;
    if (!replaceable(dest, opt.replace_damaged, P.out_u8, why, busy)) return failed(why);
    bool have_dest = dest.kind == Probe::Ok;

    // The stamp and counts can survive damage. Re-verify before declaring this build
    // complete or clearing working state, including after a failed rename readback.
    if (!opt.full && have_dest && complete_for(dest.g, id, &want, nullptr)) {
        ProbeResult checked;
        retry.run([&] {
            checked = validate_candidate(P.out, hooks, cancel, dat, id, dest.g.gen.generation_id, true);
            return checked.kind;
        }, Probe::Busy);
        if (cancelled()) return result(BuildOutcome::Cancelled, "Cancelled while verifying the published index.");
        if (checked.kind != Probe::Ok) {
            const bool damaged = checked.kind == Probe::Damaged || checked.kind == Probe::NotIndex;
            if (!damaged || !opt.replace_damaged)
                return failed("cannot verify " + P.out_u8 + " (" + checked.why + ")." +
                              (damaged ? " Move it aside or run gw2index with --replace-damaged to rebuild it." : ""));
            have_dest = false;  // explicit repair: seed from the archive and keep the working file until adoption
        } else {
            // The in-place UPDATE commits the repair. Finish fallible cleanup first.
            if (owner == Owner::Ours && !remove_db_files(P.working, why)) return failed(why);
            if (cancelled())
                return result(BuildOutcome::Cancelled, "Cancelled before repairing the published index.");
            const Probe repaired = retry.run([&] { return repair_complete_stored_sizes(P.out, why); }, Probe::Busy);
            if (repaired != Probe::Ok) {
                if (cancelled())
                    return result(BuildOutcome::Cancelled, "Cancelled while repairing the published index.");
                return failed("cannot repair " + P.out_u8 + " (" + why + ")");
            }
            BuildProgress p; p.total = N; p.skipped = N;
            report(p);
            return result(BuildOutcome::Completed, "", dest.g.gen.generation_id);
        }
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
    {
        BuildProgress p;
        p.total = N;
        p.phase = BuildPhase::Preparing;
        report(p);
    }
    if (owner == Owner::Missing && !opt.full && have_dest) seed_working(w, P.out);
    Adopted adopted;
    if (!adopt_working(w, id, opt.dat_path, want, tpl, gen_id, opt.full, opt.clue_kinds, adopted)) return failed(w.err, gen_id);
    if (!opt.full && !repair_stored_sizes(w)) return failed(w.err, gen_id);

    // Resumable: rows whose MFT fingerprint is unchanged are not re-read.
    std::vector<uint8_t> unchanged(N, 0);  // by MFT row
    if (!opt.full) {
        Stmt st;
        if (!w.prepare("SELECT base_id, fingerprint FROM entries", st, "load_fingerprints")) return failed(w.err, gen_id);
        int rc;
        while ((rc = sqlite3_step(st.st)) == SQLITE_ROW) {
            const sqlite3_int64 base_id = sqlite3_column_int64(st.st, 0);
            const auto* fp = reinterpret_cast<const char*>(sqlite3_column_text(st.st, 1));
            if (fp && base_id >= 1 && static_cast<uint64_t>(base_id) <= N)
                unchanged[base_id - 1] = fingerprint_of(dat.mft_data_list[base_id - 1]) == fp;
        }
        if (rc != SQLITE_DONE) {
            w.sql_fail("load_fingerprints", rc);
            return failed(w.err, gen_id);
        }
    }

    // Reading and unpacking go by the byte; the rest costs an entry about as much as 32 KB do.
    const auto work_of = [&](size_t i) { return uint64_t{dat.mft_data_list[i].size} + 32768; };
    uint64_t work_total = 0;
    for (size_t i = 0; i < N; ++i)
        if (!unchanged[i]) work_total += work_of(i);
    std::atomic<uint64_t> work{0};

    // An eighth of the processor stays free for whoever is using the PC, and the workers give
    // way to every normal thread (the app's own window included).
    const unsigned cores = std::thread::hardware_concurrency();
    const int nthreads = opt.threads > 0 ? opt.threads : (int)std::max(2u, cores - (cores + 7) / 8);

    Queue queue;
    if (hooks && hooks->queue_bytes) queue.cap = hooks->queue_bytes;
    if (hooks) queue.on_queued = hooks->queued;
    std::atomic<bool> writer_failed{false};   // stop decompressing
    std::atomic<bool> archive_failed{false};  // an archive read failed: stop reading
    std::mutex archive_mutex;
    std::string archive_error;
    std::atomic<size_t> cursor{0}, processed{0}, skipped{0};
    auto worker = [&]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        ArchiveReader rd(opt.dat_path);
        for (;;) {
            if (cancelled() || writer_failed.load() || archive_failed.load()) break;
            size_t i = cursor.fetch_add(1);
            if (i >= N) break;
            const MftData& e = dat.mft_data_list[i];
            uint32_t base_id = (uint32_t)(i + 1);
            if (unchanged[i]) { skipped.fetch_add(1); continue; }
            EntryResult r;
            std::string rwhy;
            const bool framed = dat.mft_data_list[i].framed;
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
            work.fetch_add(work_of(i));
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
        RowWriter rw(w, want.clue, want.texture);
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
                p.work = work.load(); p.work_total = work_total;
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

    // The phases after the last entry each say what they are doing, so a finished scan
    // does not look like a finished build (the app's status bar shows them).
    auto report_phase = [&](BuildPhase phase, size_t step = 0, size_t steps = 0) {
        BuildProgress p = progress_now();
        p.publishing = true;
        p.phase = phase;
        p.step = step;
        p.steps = steps;
        report(p);
    };
    report_phase(BuildPhase::Checking);
    if (stop_at(hooks, "before_complete")) return failed("stopped before_complete", gen_id);
    if (have_dest && !carry_other_tables(w, P.out)) return failed(w.err, gen_id);

    // Revalidate the revision before completing: a patch that landed mid-build may have
    // moved bytes under rows already read. Such a working index is discarded.
    std::string err;
    auto now = read_archive_identity(opt.dat_path, err);
    if (!now) return failed(err, gen_id);  // unreadable is not changed: keep the work for the next run
    if (!(*now == id)) {
        if (!w.close() || !remove_db_files(P.working, why)) return failed(w.err.empty() ? why : w.err, gen_id);
        return failed("the archive changed during the build (game patched?); run the build again", gen_id);
    }
    if (!complete_generation(w, dat, id, opt, want, gen_id, cancel,
                             [&](size_t step, size_t steps) { report_phase(BuildPhase::Checking, step, steps); })) {
        if (w.cancelled) {
            if (!w.close()) return failed(w.err, gen_id);
            return result(BuildOutcome::Cancelled, "Cancelled while reconciling. " + resumes, gen_id);
        }
        return failed(w.err, gen_id);
    }
    report_phase(BuildPhase::Finalizing);
    if (!finalize_complete(w)) return failed(w.err, gen_id);
    report_phase(BuildPhase::Publishing);

    BuildResult r = publish_working(P, opt.dat_path, hooks, cancel, retry, gen_id, opt.replace_damaged,
                                    PublicationKind::NewBuild, opt.expected_destination, {}, nullptr,
                                    opt.release_destination);
    if (r.generation_id.empty()) r.generation_id = gen_id;
    return r;
}

} // namespace castlemist::db
