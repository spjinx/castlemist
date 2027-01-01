/// @file
/// @brief The file of map notes beside the index (map_note_store.h).

#include "castlemist/db/map_note_store.h"

#include "castlemist/db/asset_age.h"

#include "sqlite_use.h"

#include <system_error>
#include <utility>

namespace castlemist::db {
namespace {

namespace fs = std::filesystem;
using namespace lite;

constexpr int kApplication = 0x434D4D4E;   // CMMN
constexpr int kSchema = 1;

template <typename T, typename F>
T guarded(std::string& error, F&& run) {
    error.clear();
    try {
        return run();
    } catch (const std::exception& e) {
        error = e.what();
        return {};
    }
}

int64_t one_number(const Connection& db, const char* sql) {
    Statement s(db, sql);
    return s.row() ? s.integer(0) : 0;
}

#define MAP_FILE_COLUMNS "map, base_id, place, stored, crc, unpacked"
MapFile file_of(const Statement& s) {
    return {static_cast<uint32_t>(s.integer(0)), static_cast<uint32_t>(s.integer(1)), static_cast<uint64_t>(s.integer(2)),
            static_cast<uint32_t>(s.integer(3)), static_cast<uint32_t>(s.integer(4)), static_cast<uint32_t>(s.integer(5))};
}

/// A newer Castlemist's file: this one leaves it alone.
struct Newer : std::runtime_error {
    Newer() : std::runtime_error("the map notes are from a newer Castlemist") {}
};

/// False: nothing of ours in it yet.
bool is_ours(const Connection& db) {
    if (one_number(db, "PRAGMA application_id") != kApplication) return false;
    const int64_t schema = one_number(db, "PRAGMA user_version");
    if (schema > kSchema) throw Newer();
    return schema == kSchema;
}

void make(const Connection& db) {
    Transaction tx(db, "BEGIN IMMEDIATE");
    if (!is_ours(db)) {
        db.exec(R"sql(
            CREATE TABLE versions (
                id INTEGER PRIMARY KEY,
                revision TEXT NOT NULL UNIQUE,
                seen_utc INTEGER NOT NULL,
                complete INTEGER NOT NULL DEFAULT 0
            );
            -- note NULL: the map is gone since that version
            CREATE TABLE notes (
                map INTEGER NOT NULL,
                since INTEGER NOT NULL,
                base_id INTEGER NOT NULL,
                place INTEGER NOT NULL,
                stored INTEGER NOT NULL,
                crc INTEGER NOT NULL,
                unpacked INTEGER NOT NULL,
                reader INTEGER NOT NULL,
                note BLOB,
                PRIMARY KEY (map, since)
            );
            PRAGMA application_id = 0x434D4D4E;
            PRAGMA user_version = 1;)sql", "make the map notes");
    }
    tx.commit();
}

class SqliteNotes final : public MapNoteStore {
public:
    SqliteNotes(const fs::path& path, int flags) : db_(path, flags) {}
    const Connection& db() const { return db_; }

    std::vector<Version> versions(std::string& error) const override {
        return guarded<std::vector<Version>>(error, [&] {
            std::vector<Version> out;
            Statement s(db_, "SELECT revision, seen_utc, complete FROM versions ORDER BY id");
            while (s.row()) out.push_back({s.text(0), s.integer(1), s.integer(2) != 0});
            return out;
        });
    }

    std::vector<MapFile> newest(int reader, std::string& error) const override {
        return guarded<std::vector<MapFile>>(error, [&] {
            std::vector<MapFile> out;
            Statement s(db_, "SELECT " MAP_FILE_COLUMNS " FROM notes AS n WHERE note IS NOT NULL AND reader >= ?"
                             " AND since = (SELECT max(since) FROM notes WHERE map = n.map) ORDER BY map");
            s.bind(1, reader);
            while (s.row()) out.push_back(file_of(s));
            return out;
        });
    }

    bool begin(const std::string& revision, int64_t seen_utc, std::string& error) override {
        return guarded<bool>(error, [&] {
            Statement s(db_, "INSERT OR IGNORE INTO versions(revision, seen_utc) VALUES (?, ?)");
            s.bind(1, revision);
            s.bind(2, seen_utc);
            s.run();
            return true;
        });
    }

    bool add(const std::string& revision, const MapFile& f, int reader, const std::vector<uint8_t>& note, std::string& error) override {
        return guarded<bool>(error, [&] {
            Statement s(db_, "INSERT OR REPLACE INTO notes(map, since, base_id, place, stored, crc, unpacked, reader, note)"
                             " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
            const std::string bytes(note.begin(), note.end());
            s.bind(1, f.map);
            s.bind(2, id_of(revision));
            s.bind(3, f.base_id);
            s.bind(4, static_cast<int64_t>(f.offset));
            s.bind(5, f.stored);
            s.bind(6, f.crc);
            s.bind(7, f.unpacked);
            s.bind(8, reader);
            s.bind_blob(9, bytes);
            s.run();
            return true;
        });
    }

    bool gone(const std::string& revision, uint32_t map, std::string& error) override {
        return guarded<bool>(error, [&] {
            Statement s(db_, "INSERT OR REPLACE INTO notes(map, since, base_id, place, stored, crc, unpacked, reader, note)"
                             " VALUES (?, ?, 0, 0, 0, 0, 0, 0, NULL)");
            s.bind(1, map);
            s.bind(2, id_of(revision));
            s.run();
            return true;
        });
    }

    bool finish(const std::string& revision, uint64_t most, std::string& error) override {
        return guarded<bool>(error, [&] {
            Transaction tx(db_, "BEGIN IMMEDIATE");
            const int64_t id = id_of(revision);
            {
                Statement s(db_, "UPDATE versions SET complete = 1 WHERE id = ?");
                s.bind(1, id);
                s.run();
            }
            // What is let go of was what a map was like before all of its newest two notes, so the versions up to then
            // can not be told apart any more: they are not complete now.
            while (bytes() > most) {
                Statement old(db_, "SELECT map, since FROM notes AS n WHERE note IS NOT NULL AND"
                                   " (SELECT count(*) FROM notes WHERE map = n.map AND since > n.since) >= 2 ORDER BY since, map LIMIT 1");
                if (!old.row()) break;
                const int64_t map = old.integer(0), since = old.integer(1);
                old.reset();
                Statement drop(db_, "DELETE FROM notes WHERE map = ? AND since = ?");
                drop.bind(1, map);
                drop.bind(2, since);
                drop.run();
                Statement mark(db_, "UPDATE versions SET complete = 0 WHERE id >= ? AND id < (SELECT min(since) FROM notes WHERE map = ? AND since > ?)");
                mark.bind(1, since);
                mark.bind(2, map);
                mark.bind(3, since);
                mark.run();
            }
            tx.commit();
            return true;
        });
    }

    std::optional<std::vector<uint8_t>> note(const std::string& revision, uint32_t map, int reader, std::string& error) const override {
        return guarded<std::optional<std::vector<uint8_t>>>(error, [&]() -> std::optional<std::vector<uint8_t>> {
            Statement s(db_, "SELECT note, reader FROM notes WHERE map = ? AND since <="
                             " (SELECT id FROM versions WHERE revision = ? AND complete = 1) ORDER BY since DESC LIMIT 1");
            s.bind(1, map);
            s.bind(2, revision);
            if (!s.row() || s.integer(1) < reader) return std::nullopt;
            const std::string bytes = s.bytes(0);
            if (bytes.empty()) return std::nullopt;
            return std::vector<uint8_t>(bytes.begin(), bytes.end());
        });
    }

    std::optional<MapFile> file(const std::string& revision, uint32_t map, std::string& error) const override {
        return guarded<std::optional<MapFile>>(error, [&]() -> std::optional<MapFile> {
            Statement s(db_, "SELECT " MAP_FILE_COLUMNS ", note IS NULL FROM notes WHERE map = ? AND since <="
                             " (SELECT id FROM versions WHERE revision = ? AND complete = 1) ORDER BY since DESC LIMIT 1");
            s.bind(1, map);
            s.bind(2, revision);
            if (!s.row() || s.integer(6)) return std::nullopt;
            return file_of(s);
        });
    }

    uint64_t bytes() const override {
        try {
            return static_cast<uint64_t>(one_number(db_, "SELECT coalesce(sum(length(note)), 0) FROM notes"));
        } catch (const std::exception&) {
            return 0;
        }
    }

private:
    int64_t id_of(const std::string& revision) const {
        Statement s(db_, "SELECT id FROM versions WHERE revision = ?");
        s.bind(1, revision);
        if (!s.row()) throw std::runtime_error("the map notes do not know this version");
        return s.integer(0);
    }

    Connection db_;
};

/// Reads all of it once: a file cut off or written over shows here, and not in the middle of the work.
void check_whole(const Connection& db) {
    Statement s(db, "PRAGMA quick_check(1)");
    if (!s.row() || s.text(0) != "ok") throw std::runtime_error("the map notes are damaged");
}

} // namespace

bool MapFile::same_bytes(const MapFile& o) const {
    return stored == o.stored && crc == o.crc && unpacked == o.unpacked && (crc != kOneBlockCrc || offset == o.offset);
}

std::vector<MapFile> maps_of_index(const fs::path& index_db, const std::string& expected_revision, std::string& error) {
    return guarded<std::vector<MapFile>>(error, [&] {
        check_index_journal(index_db);
        const Connection db(index_db, SQLITE_OPEN_READONLY);
        const Transaction tx(db, "BEGIN");
        check_expected_revision(complete_revision(db, "SELECT key, value FROM main.meta"), expected_revision);
        std::vector<MapFile> out;
        Statement s(db, "SELECT min(f.file_id), e.base_id, e.offset, e.size, e.crc, e.uncompressed_size FROM entries AS e"
                        " JOIN file_ids AS f ON f.base_id = e.base_id WHERE e.container = 'mapc' GROUP BY e.base_id ORDER BY 1");
        while (s.row()) out.push_back(file_of(s));
        return out;
    });
}

bool model_shapes_of_index(const fs::path& index_db, const std::string& expected_revision,
                           const std::function<void(uint32_t, std::span<const uint8_t>)>& take, std::string& error) {
    return guarded<bool>(error, [&] {
        check_index_journal(index_db);
        const Connection db(index_db, SQLITE_OPEN_READONLY);
        const Transaction tx(db, "BEGIN");
        check_expected_revision(complete_revision(db, "SELECT key, value FROM main.meta"), expected_revision);
        if (!one_number(db, "SELECT count(*) FROM sqlite_master WHERE type = 'table' AND name = 'model_shapes'")) return true;
        Statement s(db, "SELECT base_id, shape FROM model_shapes WHERE shape IS NOT NULL");
        while (s.row()) {
            const std::string bytes = s.bytes(1);
            take(static_cast<uint32_t>(s.integer(0)), {reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
        }
        return true;
    });
}

std::unique_ptr<MapNoteStore> MapNoteStore::open(const fs::path& path, std::string& error) {
    if (path.empty()) {
        error = "the map notes have no path";
        return nullptr;
    }
    for (const bool again : {false, true}) {
        try {
            error.clear();
            auto store = std::make_unique<SqliteNotes>(path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
            make(store->db());
            check_whole(store->db());
            return store;
        } catch (const Newer& e) {
            error = e.what();
            return nullptr;
        } catch (const std::exception& e) {
            error = e.what();
        }
        std::error_code ec;
        if (again || !fs::remove(path, ec)) break;   // it is ours alone, by its name
    }
    return nullptr;
}

std::unique_ptr<MapNoteStore> MapNoteStore::open_to_read(const fs::path& path, std::string& error) {
    return guarded<std::unique_ptr<MapNoteStore>>(error, [&]() -> std::unique_ptr<MapNoteStore> {
        std::error_code ec;
        if (!fs::exists(path, ec)) throw std::runtime_error("there are no map notes yet");
        auto store = std::make_unique<SqliteNotes>(path, SQLITE_OPEN_READONLY);
        if (!is_ours(store->db())) throw std::runtime_error("there are no map notes yet");
        return store;
    });
}

fs::path MapNoteStore::default_path(const fs::path& index_db_path) {
    fs::path p = index_db_path;
    p += ".mapnotes.db";
    return p;
}

} // namespace castlemist::db
