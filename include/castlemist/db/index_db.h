#ifndef INDEX_DB_H
#define INDEX_DB_H

// Read-only accessor for a gw2index / gw2local SQLite index (see gw2index-tool).
// Lets the browser navigate/filter a huge .dat by pre-computed type/container/
// chunk metadata without re-scanning. Preview still extracts from the .dat.
//
// Thread safety: every function may be called from any thread, at any time. Each call
// works on the index that was open when it started, start to finish; open() and close()
// only change which index later calls see, and a replaced or closed index is released
// once the last call still using it returns (also from inside a load_* callback).

#include "castlemist/db/archive_identity.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct sqlite3;

namespace castlemist::db {

struct ModelFactsClue;

// Validation (N10). open() accepts any readable index, including a partial or a legacy
// one, so it can always be inspected; status() says what it is. Once the process binds
// the archive it reads entries from (bind_archive), every data query below answers
// only from a complete index of exactly that revision, and answers nothing otherwise
// -- an index of another revision would route lookups to the wrong entries. With no
// archive bound (offline inspection, the tests' fixtures) queries answer from whatever
// is open, and status() is how a caller says "unverified".
//
// The stamp is read once, at open(); the file can still change after that if it is a
// builder's working file (index_builder.h: out.db.working, which a later build reuses
// in place, perhaps for another archive; or the same file under another name). So with
// an archive bound, every statement re-checks in the same SQLite snapshot as its rows
// that the file still holds the generation open() saw (state, revision and generation
// id), and answers nothing once it does not (review R25 H2). A published index is
// never written in place, so for it nothing changes.

bool open(const std::wstring& db_path, std::string& err);
void close();

/// While one of these lives, this thread's load_meta_map(), load_size_map(),
/// load_catalog_entries(), load_model_words() and load_model_asset_paths() read the open
/// index through a connection of their own. Two threads that each read all entries through
/// the shared one take turns at every row, and take several times as long.
class OwnConnection {
public:
    OwnConnection();
    ~OwnConnection();
    OwnConnection(const OwnConnection&) = delete;
    OwnConnection& operator=(const OwnConnection&) = delete;

private:
    ::sqlite3* db_ = nullptr;   ///< null: the shared one serves
};

/// While one of these lives, this thread's reads of the index end within a moment once
/// @p stop is true, as reads that failed. For a worker that must not hold up closing.
class StopReads {
public:
    explicit StopReads(const std::atomic<bool>& stop);
    ~StopReads();
    StopReads(const StopReads&) = delete;
    StopReads& operator=(const StopReads&) = delete;
};
bool is_open();
/// Compares the destination with the file actually held by the current connection.
bool is_open_file(const std::wstring& path);
std::wstring path();          // the open database file, empty when none is open

/// @brief What the open index is, from its meta stamp.
///
/// Two different claims (review R20 #12): `generation == Complete` only says the file is
/// STAMPED complete for `revision`; `matched` says that revision was compared with the
/// archive this process has bound (bind_archive) and is the same. With no archive bound
/// nothing is matched: an offline reader can trust the stamp, not the pairing.
struct IndexStatus {
    bool open = false;
    IndexGeneration generation = IndexGeneration::Legacy;
    std::string revision;  ///< meta.archive_revision; empty for a legacy index.
    bool matched = false;  ///< Complete, and its revision is the bound archive's.
    size_t rows = 0;       ///< entries in the file, counted at open (inspection only)
    /// Complete and stamped with clue tables (kMetaClueTables): the clue queries below
    /// can answer. False for an index built before them -- rebuilding adds them.
    bool clue_tables = false;
    std::string clue_provenance;  ///< meta.clue_provenance; empty when no clue stamp is present.
    /// clue_tables of a clue revision that fills entry_facts and entry_links: load_entry_facts()
    /// and load_font_glyph_files() can answer. False for an index built before them --
    /// rebuilding adds them.
    bool fact_tables = false;
    /// Complete and stamped with texture tables (kMetaTextureTables): lookup_texture()
    /// can answer. False for an index built before them -- an incremental build adds them.
    bool texture_tables = false;
};
IndexStatus status();

/// The revision (ArchiveIdentity::to_string()) of the archive this process reads entries
/// from; empty unbinds (offline inspection).
void bind_archive(const std::string& revision);
std::string bound_archive();

/// Whether the data queries answer: no archive bound, or a complete index of the bound
/// revision. @p why (optional) gets one sentence for the user when they do not.
bool usable_for_archive(std::string* why = nullptr);

/// @brief Which index answers, sampled in one step (review R46b M4).
///
/// A cache of something read through the index keys on this, not on the path and revision
/// read by separate calls: a file closed and replaced at the same path (a repaired
/// generation of the same revision, or the same file reopened) is another `connection`,
/// and the fields cannot straddle an open() or close() because they are read under one lock.
struct ConnectionState {
    uint64_t connection = 0;    ///< Names the open connection: new at every open(), never reused; 0 when none is open.
    bool usable = false;        ///< usable_for_archive() for that connection and `bound`.
    std::wstring path;          ///< The connection's database file.
    std::string revision;       ///< Its meta.archive_revision (empty for a legacy index).
    std::string generation_id;  ///< Its meta.generation_id (empty for a legacy index).
    std::string bound;          ///< bound_archive() at the same instant.
    bool operator==(const ConnectionState&) const = default;
};
ConnectionState connection_state();

/// @brief Whether connection @p connection still answers as it did, read in one statement
/// (review R46c M4).
///
/// A connection names an open(), not the file's contents: a builder's working file can be
/// rewritten in place by another connection while it is open (see above). So a cache of
/// something read through the index also keeps this token from before its build, compares it
/// again before it publishes, and on every later use. `current`: @p connection is the open,
/// usable one and, with an archive bound, the file still holds the generation open() saw (the
/// guard each data query adds). `version`: SQLite's PRAGMA data_version on that connection,
/// which changes whenever another connection commits to the file. {false, 0} when the
/// connection is gone or the statement fails.
struct ChangeToken {
    bool current = false;
    int64_t version = 0;
    bool operator==(const ChangeToken&) const = default;
};
ChangeToken change_token(uint64_t connection);

/// @brief query_base_ids(type, container, 0, false, false, limit), answered only by
/// connection @p connection (ConnectionState::connection).
///
/// Empty, with @p stale (optional) set, when that connection is no longer the open one or
/// no longer usable: a caller that sampled the connection, then waited, never gets rows
/// of another generation under the old one's name. @p complete (optional) is true only when
/// the statement ran to its end and every base_id fit a uint32_t: rows read before an SQLite
/// error are returned with it false, and a base_id that does not fit is skipped, not narrowed
/// (review R46c M4). A caller that must know it has every row asks for one more than it uses.
std::vector<uint32_t> query_base_ids_on(uint64_t connection, const std::string& type, const std::string& container,
                                        int limit, bool* stale = nullptr, bool* complete = nullptr);

std::wstring dat_path();      // meta.dat_path (the archive this index was built from)
/// Entries, through the same gate as the data queries: 0 when !usable_for_archive().
/// (status().rows is the file's own count, for inspection.)
size_t       entry_count();

// Data queries: empty when !usable_for_archive().
std::vector<std::string> types();       // distinct entries.type,      sorted
std::vector<std::string> containers();  // distinct non-empty container, sorted

/// Streams every (base_id, type, container) row so the caller can build an
/// in-memory lookup for the list columns (one query, no per-row round trips).
void load_meta_map(const std::function<void(uint32_t base_id, const char* type, const char* container)>& cb);

/// load_meta_map() and load_size_map() in one pass over the entries, and nothing else:
/// the list waits for this one (load_catalog_entries() also looks up every model's chunks).
void load_list_columns(
    const std::function<void(uint32_t base_id, const char* type, const char* container, long long size)>& cb);

/// The container of every entry, read in one pass. For a caller that asks about thousands of
/// files: lookup() goes to the disk for each one. Holds about 2 bytes per entry.
class ContainerTable {
public:
    /// "" for an entry without a container or outside the index.
    const std::string& operator[](uint32_t base_id) const {
        return names_[base_id < of_.size() ? of_[base_id] : 0];
    }
    /// Tells the two apart: "" for an entry without a container (a texture), nullopt for one outside the index.
    std::optional<std::string> find(uint32_t base_id) const {
        const uint16_t place = base_id < of_.size() ? of_[base_id] : 0;
        return place ? std::optional<std::string>(names_[place]) : std::nullopt;
    }
    friend ContainerTable load_containers();

private:
    std::vector<std::string> names_{"", ""};  // names_[0] = not in the index, [1] = no container
    std::vector<uint16_t> of_;                       // by base_id: a place in names_
};
ContainerTable load_containers();

/// Streams every (base_id, size_final) row -- the REAL decompressed size, which the
/// MFT header does not carry for compressed entries (its uncompressed_size field is
/// 0 whenever comp_flag != 0). Lets the browser show/sort a true "Uncompressed"
/// column without decompressing anything.
void load_size_map(const std::function<void(uint32_t base_id, long long size_final)>& cb);

/// Streams (base_id, magic, type) for every entry whose type is one of `types`,
/// in base_id order -- the texture gallery's source list ("texture", "dds",
/// "riff", "webp", "png"), read once without decoding anything.
void load_magics(const std::vector<std::string>& types,
                 const std::function<void(uint32_t base_id, const char* magic, const char* type)>& cb);

/// @brief Narrows a query by what an entry actually *contains*, not just its type.
///
/// The container fourcc is often too coarse to be useful. 198330 entries declare
/// the `MODL` container, but only 183166 carry a `GEOM` chunk -- the other 15164
/// are animation-only files reusing the same container, and they have no mesh to
/// show. Likewise `texture` covers ATEX/ATEU/ATEP/CTEX/DDS, which decode
/// differently and are rarely wanted together.
///
/// Empty fields mean "don't care". Both chunk predicates are backed by
/// `ix_chunks_fourcc` / `ix_chunks_base`, so they stay cheap over ~1.4M rows.
struct ContentFilter {
    /// entries.magic must be one of these, e.g. {"ATEX","ATEU"} or {"DDS "} (note
    /// the trailing pad). A set rather than one value because the ArenaNet texture
    /// magics are a FAMILY -- the decoder accepts ATEX/ATTX/ATEC/ATEP/ATEU/ATET,
    /// and the archive also carries CTEX -- and "any texture" has to span them.
    std::vector<std::string> magics;
    std::string require_chunk;  ///< keep only entries carrying this chunk fourcc, e.g. "GEOM".
    std::string exclude_chunk;  ///< keep only entries NOT carrying this chunk fourcc.
    bool empty() const { return magics.empty() && require_chunk.empty() && exclude_chunk.empty(); }
};

/// Filtered base_ids. type/container empty = any. If id_active, restrict to the
/// given id (by base_id, or by file_id when id_by_fileid). Capped at `limit`.
std::vector<uint32_t> query_base_ids(const std::string& type, const std::string& container,
                                     uint32_t id_value, bool id_by_fileid, bool id_active, int limit);

/// As above, additionally narrowed by what the entry contains.
std::vector<uint32_t> query_base_ids(const std::string& type, const std::string& container,
                                     const ContentFilter& content,
                                     uint32_t id_value, bool id_by_fileid, bool id_active, int limit);

/// @brief One indexed entry: type, sizes, verified compression truth and chunk list.
struct EntryInfo {
    bool found = false;
    std::string type, container, error, magic;
    long long size = 0, size_stripped = 0, size_final = 0;
    int comp_flag = 0, actually_compressed = 0;
    std::vector<std::string> chunks;  // "fourcc v# (variant)"
};
EntryInfo lookup(uint32_t base_id);

/// Packfile baseIds with the given chunk fourcc and version, in baseId order.
std::vector<uint32_t> packfiles_with_chunk(const std::string& fourcc, uint16_t version);

/// One entry as the browser's category tree first reads it (load_catalog_entries()). The
/// strings are SQLite's, valid during the callback only.
struct CatalogEntryRow {
    uint32_t base_id = 0;
    const char* type = "";
    const char* container = "";
    const char* magic = "";
    long long size = 0;  ///< the real decompressed size (as load_size_map())
    bool geom = false;   ///< a MODL packfile with a GEOM chunk
};

// The category tree's loaders below each stream in base-id order and return false when
// SQLite failed (prepare or step): the rows before the failure were delivered, and the
// caller must not take them for all. With no usable index, or no tables of the kind they
// read, they deliver nothing and return true. A callback may throw: the statement is
// finalized on the way out.

/// Every entry: type, container, magic, real size and whether it is a model with meshes,
/// in one pass. False as well when no index may answer (no entries is no catalogue).
bool load_catalog_entries(const std::function<void(const CatalogEntryRow& row)>& cb);

/// @brief What the browser's category tree files an entry by (index_builder.h
/// EntryClues::kind, width and height), for every entry that has a row. Nothing unless
/// status().fact_tables.
/// A model's kind is its parts only.
bool load_entry_facts(const std::function<void(uint32_t base_id, const char* kind, uint32_t width, uint32_t height)>& cb);

/// The artist's own words for a model ("skullpile"), by base id: a guess at what it is,
/// never its name. Nothing for an index from before clue revision 7.
bool load_model_words(const std::function<void(uint32_t base_id, const char* words)>& cb);

/// The base ids of the files the archive's bitmap font tables (AFNT) reference, each once
/// (entry_links joined to the file-id table). Nothing unless status().fact_tables.
bool load_font_glyph_files(const std::function<void(uint32_t base_id)>& cb);

/// The string tables the text-pack manifest (txtm) lists, each once with the GameLanguage
/// it lists it under (core/packfile.h language_name(); entry_links joined to the file-id
/// table). Nothing unless status().fact_tables.
bool load_string_languages(const std::function<void(uint32_t base_id, int language)>& cb);

/// The model base ids and external rig file ids stored in entry_links, in base-id order.
bool load_model_rig_links(const std::function<void(uint32_t base_id, uint32_t rig_file_id)>& cb);

/// The fingerprint of every model with meshes (extract/model_similar.h reads the bytes, valid
/// during the callback only) and the entry that holds its skeleton when that is another file
/// (else 0), in base-id order. Nothing for an index from before clue revision 8. False when
/// the index could not be read, or changed. Call on a worker.
bool load_model_shapes(const std::function<void(uint32_t base_id, std::span<const uint8_t> shape, uint32_t rig_base)>& cb);

/// Why there are no facts for the list's filters.
enum class FactsAnswer {
    Ok,
    NoIndex,
    OldIndex,  ///< an index from before these facts: an update adds them
    Failed,    ///< it could not be read, or changed
};
/// Every model of the index with what it is (index_builder.h ModelFactsClue): one with all of it
/// kUnread was not read. @p rig_file is the file that holds its skeleton when that is another one,
/// and @p rig_base that file's entry; 0 for none. In base-id order. Call on a worker.
FactsAnswer load_model_facts(const std::function<void(uint32_t base_id, const ModelFactsClue& facts, uint32_t rig_file,
                                                      uint32_t rig_base)>& cb);
/// Every picture (a texture, DDS, PNG, JPEG or WebP) with its size, 0 x 0 when that could not be
/// read, and its format: the pixel format of a texture, else "DDS", "PNG", ... Call on a worker.
FactsAnswer load_picture_facts(const std::function<void(uint32_t base_id, uint32_t width, uint32_t height,
                                                        const std::string& format)>& cb);
/// Per entry of @p base_ids, the texture entries its materials use, ascending and each once.
/// No value when the index could not be read. Call on a worker.
std::optional<std::vector<std::vector<uint32_t>>> model_texture_bases(const std::vector<uint32_t>& base_ids);
/// Per entry of @p base_ids, its lowest file id (0 = none). Otherwise as model_texture_bases().
std::optional<std::vector<uint32_t>> lowest_file_ids(const std::vector<uint32_t>& base_ids);

/// Streams (base_id, width, height) of every texture entry's first surface
/// (texture_metadata). Nothing unless status().texture_tables.
bool load_texture_sizes(const std::function<void(uint32_t base_id, uint32_t width, uint32_t height)>& cb);

/// Stream (model baseId, UTF-8 asset path) from manifest clues. If a model has several
/// paths, the first in manifest baseId and row order is the display path.
void load_model_asset_paths(const std::function<void(uint32_t, const char*)>& cb);

/// Collision fileId for a model fileId, if indexed. Prefers links for that fileId,
/// then links for other fileIds of the same model baseId. Within either group,
/// returns the first nonzero link in manifest baseId and row order.
std::optional<uint32_t> model_collision_file_id(uint32_t model_file_id);

/// The model a collision file belongs to (the other way round), if indexed.
struct CollisionModelLink {
    uint32_t model_file_id = 0;
    std::string asset_path;   ///< The manifest's path for the model, UTF-8; may be empty.
};
/// Takes any fileId of the collision file: the manifest lists one of them, so every
/// fileId of the same baseId is tried. The first row with a model, in manifest baseId
/// and row order, wins. Nothing unless the index has the manifest's rows.
std::optional<CollisionModelLink> collision_model_link(uint32_t collision_file_id);

/// One model per base id, even for repeated slots or aliases of either file.
/// material_file_id is the actual reference in the model, for matching its meshes.
struct MaterialModel {
    uint32_t base_id = 0;
    uint32_t file_id = 0;
    uint32_t material_file_id = 0;
    uint32_t texture_count = 0;
    // Other slots in the same model can name this AMAT by a different file ID.
    std::vector<uint32_t> other_material_ids;
    int slot = -1;   ///< only the parts that wear this slot of the model; -1: every part with the shader
};

/// Mesh-bearing models first, then the most textured uses. No value when the index
/// cannot answer (including pre-revision-6 indexes). Call on a worker.
/// On failure, @p why is empty for an absent or older index, otherwise it describes the error.
std::optional<std::vector<MaterialModel>> material_models(uint32_t material_base_id,
                                                          std::string* why = nullptr);

/// A different material on models: one row whatever number of models wear it
/// (index_builder.h, materials and model_looks).
struct MaterialRow {
    uint64_t look = 0;              ///< its number: the same shader, textures and settings
    uint32_t shader_file_id = 0;    ///< the shader's file id as the models name it
    uint32_t shader_base_id = 0;    ///< 0: no such file in the archive
    uint32_t texture_count = 0;     ///< slots that name a texture file
    int32_t setting_count = -1;     ///< -1: could not be read
    uint32_t main_texture = 0;      ///< file id; 0: none
    uint32_t model_count = 0;       ///< how many models wear it
};

/// Why there is no list of materials.
enum class MaterialsAnswer {
    Ok,
    NoIndex,   ///< no index in use, or one without clues
    OldIndex,  ///< from before clue revision 9: updating the index fills the list
    Changed,   ///< the index file changed under the app: open it again
    Failed,
};
/// What the index in use can say about materials, without reading a row.
MaterialsAnswer materials_state();

/// Every different material, the most worn first, with its textures and settings
/// (castlemist::extract::unpack_material(); valid during the callback only). With
/// @p shader_base_id only those that name that shader, by any of its file ids. Call on a
/// worker, as the four below.
MaterialsAnswer load_materials(const std::function<void(const MaterialRow&, std::span<const uint8_t> data)>& cb,
                               uint32_t shader_base_id = 0);
/// How many different materials the index has, or name @p shader_base_id.
MaterialsAnswer count_materials(size_t& count, uint32_t shader_base_id = 0);
/// Every model that wears a material: (look, model base id), by look, each pair once.
MaterialsAnswer load_material_wearers(const std::function<void(uint64_t look, uint32_t model_base_id)>& cb);

/// One material whole.
struct MaterialRecord {
    MaterialRow row;
    std::vector<uint8_t> data;             ///< castlemist::extract::unpack_material()
    /// A model that wears it, and the first of its slots (from 0) that does.
    struct Wearer {
        uint32_t base_id = 0, file_id = 0, slot = 0;
    };
    std::vector<Wearer> models;            ///< those with meshes first
};
/// No value, with @p why, when the index has no such material.
std::optional<MaterialRecord> material_record(uint64_t look, MaterialsAnswer* why = nullptr);
/// The material in each slot of a model, by slot: (slot, look).
MaterialsAnswer load_model_looks(uint32_t model_base_id, const std::function<void(uint32_t slot, uint64_t look)>& cb);

// ---- the clue tables (index_builder.h ClueReader): clues for name guesses.
// Through the same gate as the data queries, and empty unless status().clue_tables.
//
// The queries run on a connection of their own (one per open index, one query at a
// time), inside one read transaction that first re-checks the stamp open() saw --
// generation, revision, clue_tables and clue provenance -- so both lookups of a model
// come from one snapshot of the generation the caller was told about (review R25 H2,
// M5). They use covering indexes, cap the model's texture and placement rows and
// the users read per texture, and can be interrupted by a cancel flag or a work budget
// on that connection only.

/// @brief A texture one model shares with few other models.
struct TextureShare {
    uint32_t texture_file_id = 0;  ///< as the model lists it (the lowest, when it lists several of one entry)
    uint32_t texture_base_id = 0;  ///< the texture's entry (0: the fileId is in no entry)
    uint32_t models = 0;           ///< MODL entries whose materials use the texture's entry, the model included
    std::vector<uint32_t> others;  ///< those entries' baseIds but the model's own, ascending
};

/// Up to @p max_textures shared textures from the model's first 512 texture fileIds.
/// Entries with 2 to @p max_models users (including @p base_id) qualify for the window.
/// Rank by fewest users, then by the lowest fileId the model lists for the entry.
/// Multiple fileIds of one entry count as one texture.
std::vector<TextureShare> rare_texture_shares(uint32_t base_id, uint32_t max_models, size_t max_textures = 64);

/// @brief A map that places a model.
struct MapPlacement {
    uint32_t map_base_id = 0;  ///< the mapc entry
    uint32_t placements = 0;   ///< how many times its props place the model
};

/// The maps that place model @p base_id (any of its fileIds), most placements first, ties
/// by baseId; at most @p max_maps. @p total, when given, gets how many maps place it.
std::vector<MapPlacement> maps_placing(uint32_t base_id, size_t max_maps, size_t* total = nullptr);

/// @brief A model that stands on a map.
struct PlacedModel {
    uint32_t base_id = 0;
    uint32_t file_id = 0;     ///< its lowest fileId that a map names
    uint32_t maps = 0;        ///< map files it stands on
    uint32_t placements = 0;  ///< how often it stands there, all maps together
};

/// Every model that stands on a map, most placements first, ties by baseId. Takes most of a second:
/// for a worker. None: the index cannot say (none is open, or it is older than the map lists).
std::optional<std::vector<PlacedModel>> placed_models();

/// @brief How model_clues() came out.
enum class ClueAnswer : uint8_t {
    Answered,   ///< Both lookups ran on the generation the caller was told about.
    NoTables,   ///< Nothing to ask: no index, not usable for the bound archive, or no clue tables.
    Changed,    ///< The file no longer holds the generation open() saw: nothing was read.
    Cancelled,  ///< The cancel flag was set.
    Failed,     ///< A statement failed, or the work budget ran out: not an answer.
};

/// @brief model_clues()' bounds.
struct ModelClueLimits {
    uint32_t max_models = 10;     ///< rare_texture_shares' cap (the model included)
    size_t max_textures = 32;     ///< texture entries in the window, fewest users first, then fileId
    size_t max_maps = 16;         ///< maps returned (most placements first)
    size_t max_map_rows = 8192;   ///< placement rows read; past it map_total is a lower bound
    size_t max_texture_files = 64;  ///< fileIds of one texture entry followed
    uint64_t max_steps = 20000000;  ///< SQLite VM steps in all (sqlite3_progress_handler)
    uint32_t max_texture_rows = 512;  ///< texture fileIds scanned for the model, lowest first
};

/// @brief Both clue lookups of one model, from one snapshot.
struct ModelClues {
    ClueAnswer answer = ClueAnswer::NoTables;
    std::vector<TextureShare> shares;  ///< as rare_texture_shares()
    std::vector<MapPlacement> maps;    ///< as maps_placing()
    size_t map_total = 0;              ///< maps placing the model (a lower bound when map_total_capped)
    bool map_total_capped = false;
    size_t rows_read = 0;              ///< clue rows stepped through (for the tests: the work done)
};

/// rare_texture_shares() and maps_placing() of model @p base_id together, on the clue
/// connection, in one read transaction (see above). Only Answered results are answers;
/// anything else must not be taken to mean "no clues". @p cancel is checked while the
/// statements run.
ModelClues model_clues(uint32_t base_id, const ModelClueLimits& limits = {},
                       const std::atomic<bool>* cancel = nullptr);
// ---- the texture tables (index_builder.h): decoded surface and mip metadata of the
// ArenaNet texture entries, nothing decoded at lookup time.

/// @brief One decoded mip level of a texture entry (texture_mips).
struct TextureMip {
    int level, width, height;
    uint32_t flags;
    long long surface_bytes;
};

/// @brief A texture entry's surface (texture_metadata) and its mip levels, level order.
struct TextureMetadata {
    bool found = false, complete = false;
    std::string fourcc, error;
    int format_id = -1, width = 0, height = 0, mip_count = 0;
    long long surface_bytes = 0;
    std::vector<TextureMip> mips;
};

/// Through the same gate as the data queries, and found == false unless
/// status().texture_tables: an older index has no texture tables, and one whose build did
/// not finish them is not stamped.
TextureMetadata lookup_texture(uint32_t base_id);

} // namespace castlemist::db

#endif // INDEX_DB_H
