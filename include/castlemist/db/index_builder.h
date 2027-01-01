/// @file
/// @brief Builds the gw2index SQLite database from a .dat archive.
///
/// Same indexer the `gw2index` tool runs -- lifted out of it so the app can build
/// an index itself instead of telling the user to go find a command line. The tool
/// is now a thin wrapper over this, so there is one implementation to keep correct.
///
/// A cold run walks every MFT entry, decompresses each far enough to learn its real
/// type, and records sizes, verified compression truth, sniffed type/container and
/// the packfile chunk list. On a retail archive that is ~800k entries and takes a
/// while, so the build is multithreaded, resumable, and cancellable.
///
/// The texture tables record each texture entry's decoded surface (gw2atex::inflate,
/// headers past 67,108,864 pixels refused) without any pixel data:
///   - texture_metadata(base_id, fourcc, format_id, width, height, mip_count,
///     surface_bytes, complete, error, fingerprint, provenance): fingerprint is the
///     entry's when it was decoded, provenance the texture revision
///     (kIndexTextureRevision) that decoded it;
///   - texture_mips(base_id, level, width, height, flags, surface_bytes).
/// Every build fills them. A texture entry without a row of its current fingerprint and
/// this revision is read again, so the first incremental build over an index from before
/// the tables reads the texture entries and nothing else. The complete stamp carries
/// texture_tables only when every texture entry is covered (docs/texture-index.md).

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::db {

/// @brief Seams for the data-free tests. Production callers leave this null.
struct BuildTestHooks {
    size_t batch_rows = 20000;    ///< Rows per working-index transaction.
    size_t progress_every = 500;  ///< Rows between progress reports.
    /// Called before each checked SQLite operation, with its site name ("insert_entry",
    /// "commit_batch", "commit_complete", ...). Returning true makes that operation fail.
    std::function<bool(const char* site)> fail;
    /// Called at each named step of completion and promotion ("before_complete",
    /// "before_revalidate", "before_prepare_target", "before_rename", "after_rename"),
    /// and once per batch commit ("batch_committed").
    /// Returning true stops the build right there, as a crash would: nothing after that
    /// step runs and no file is cleaned up. The hook may also act (change the archive,
    /// open a reader) and return false.
    std::function<bool(const char* step)> stop;
    /// The producer queue's payload cap in bytes (0: the production cap, kQueueBytes in
    /// index_builder.cpp).
    size_t queue_bytes = 0;
    /// Called after each entry joins the writer's queue, with the payload bytes queued
    /// then (that entry included). The tests' high-water mark.
    std::function<void(size_t queued_bytes)> queued;
};

/// @brief What a clue reader made of one entry (the clue tables, below).
enum class ClueRead : uint8_t {
    Ok = 0,           ///< Read: its rows are all the entry has.
    Unsupported = 1,  ///< The struct template lacks a type the reader needs: read again when it changes.
    Failed = 2,       ///< Malformed, over the reader's budget or over a cap: no rows, and no point re-reading.
};

/// @brief A cmaC row used by the asset-path and collision lookups.
struct ManifestModelClue {
    uint32_t model_file_id = 0;
    uint32_t collision_file_id = 0;
    std::string asset_path;  ///< UTF-8.
};

/// The MODL link tag is outside the txtm language range (1 through 32).
inline constexpr uint32_t kModelRigLinkTag = 33;

/// @brief A file an entry lists (entry_links), with what it is to the entry.
struct ClueLink {
    uint32_t file_id = 0;
uint32_t tag = 0;  ///< 0: AFNT glyph page; 1 + language: txtm string table; 33: MODL rig
    bool operator<(const ClueLink& o) const { return file_id != o.file_id ? file_id < o.file_id : tag < o.tag; }
    bool operator==(const ClueLink& o) const { return file_id == o.file_id && tag == o.tag; }
};

/// One material of permutation zero, the one the model viewer loads, that names a shader.
struct ModelMaterialClue {
    uint32_t slot = 0;
    uint32_t material_file_id = 0;   ///< the shader (AMAT) it names; the column keeps its first name
    uint32_t texture_count = 0;      ///< its texture slots, the empty ones too
    /// The same number for the same shader, textures and settings (castlemist::extract::
    /// ModelMaterial::look()). 0: no row in model_looks and materials.
    uint64_t look = 0;
    uint32_t file_count = 0;         ///< its slots that name a texture file
    int32_t setting_count = -1;      ///< -1: its settings could not be read
    uint32_t main_texture = 0;
    std::vector<uint8_t> data;       ///< its textures and settings (castlemist::extract::pack_material())
};

/// @brief What a model is, in numbers (model_facts), for the list's filters (fact_filter.h).
///
/// kUnread: the file has it, but it could not be read; that is not 0. The numbers of the
/// meshes are those of what the model view draws: full detail, without far copies.
struct ModelFactsClue {
    static constexpr int64_t kUnread = -1;
    int64_t meshes = kUnread;      ///< its parts; 0: a file without a mesh, whose next five say nothing
    int64_t triangles = kUnread;
    int64_t vertices = kUnread;    ///< the ones its triangles use, once for each part
    float size[3] = {-1, -1, -1};  ///< along x, y and z, in game units (inches), as it stands in the file
    int64_t glow = kUnread;        ///< parts whose material names a glow picture
    int64_t shapes = kUnread;      ///< blend shapes (morph targets)
    int64_t materials = kUnread;
    int64_t clips = kUnread;       ///< in this file, without the rest pose
    int64_t imports = kUnread;     ///< files it takes more clips from
    int64_t particles = kUnread;   ///< particle clouds
    int64_t lights = kUnread;
    int64_t streaks = kUnread;
    int64_t lightning = kUnread;
    int64_t bones = kUnread;       ///< of its own skeleton; 0 beside a rig link: the rig has them
    bool operator==(const ModelFactsClue&) const = default;
};

/// @brief One entry's rows in the clue tables.
struct EntryClues {
    ClueRead status = ClueRead::Failed;
    /// MODL: the texture fileIds its materials list (model_textures).
    std::vector<uint32_t> textures;
    std::vector<ModelMaterialClue> materials;
    /// mapc: (model fileId, placements) for every model its props place (map_models).
    std::vector<std::pair<uint32_t, uint32_t>> placements;
    /// cmaC: model fileId, collision fileId and original asset path, in manifest order.
    std::vector<ManifestModelClue> manifest_models;
    /// What the browser files the entry by (entry_facts; all empty: no row). @p kind:
    ///   - MODL: which parts the model has, a subset of "gbacifrsxm" in that order:
    ///     g meshes, b a mesh bound to several bones, a animations (its own, compound or
    ///     imported), c a non-zeropose clip in this bank, i an imports-only bank, f fallback tokens,
    ///     r Granny animation data of its own, s skeleton bones of its own, x a rig
    ///     reference instead of bones, m materials; "-" for none of them
    ///     (castlemist::extract::ModelParts). A space and the artist's own words for the
    ///     model follow when it has any: "gbsm skullpile". load_entry_facts() gives the
    ///     parts, load_model_words() the words;
    ///   - ASND: the codec of the whole audio file it holds and the struct's format
    ///     byte, "mp3:1" / "ogg:2"; "?:<format>" when the data is not a whole file;
    ///   - text: its kind (catalog_facts.h text_kind()).
    /// @p width x @p height: a dds, png, jpeg or webp entry's header size.
    std::string kind;
    uint32_t width = 0, height = 0;
    /// The files the entry lists (entry_links): an AFNT's glyph pages (tag 0), and a
    /// text-pack manifest's string tables (txtm; tag 1 + the GameLanguage it lists them
    /// under, core/packfile.h language_name()).
    std::vector<ClueLink> links;
    /// MODL: the fingerprint similar models are found by (model_shapes;
    /// castlemist::extract::pack_model_print()). Empty: no row.
    std::vector<uint8_t> shape;
    /// MODL: its row in model_facts. None: nothing of it could be read.
    std::optional<ModelFactsClue> model;
};

/// @brief Reads the clue rows of one decompressed packfile.
///
/// The clue tables store archive data for name guesses, asset paths and collision links:
///   - clue_reads(base_id, status, fingerprint, provenance): which clue entries
///     (is_clue_entry()) the reader has seen, the entry fingerprint (offset|size|crc|flag of its MFT row)
///     its bytes had then, and the reader revision and template digest that read them;
///   - model_materials(base_id, slot, material_file_id, texture_count): one row per named slot;
///   - model_looks(base_id, slot, look): which different material each of those slots holds,
///     and materials(look, shader_file_id, texture_count, setting_count, main_texture, data):
///     each different material once, whatever number of models wear it; both from clue
///     revision 9;
///   - model_textures(base_id, texture_file_id): the textures each model's materials use;
///   - map_models(base_id, model_file_id, placements): the models each map places;
///   - manifest_models(base_id, ordinal, model_file_id, collision_file_id, asset_path):
///     the paths and collision links from each manifest;
///   - model_shapes(base_id, shape): the fingerprint of each model with meshes
///     (EntryClues::shape), from clue revision 8;
///   - model_facts(base_id, meshes, triangles, ...): what each model is, in numbers
///     (ModelFactsClue; NULL: could not be read), from clue revision 10;
///   - entry_facts(base_id, kind, width, height): what the browser's category tree files
///     an entry by (EntryClues::kind), for the entries is_clue_entry() names;
///   - entry_links(base_id, file_id, tag): the files an entry lists (EntryClues::links):
///     AFNT glyph pages, txtm string tables, and MODL external rigs.
/// The reader lives above this layer (castlemist::extract::read_index_clues, which the
/// app and gw2index pass in), so db stays free of the packfile parsers.
///
/// Called from the build's worker threads, concurrently, with the @p type and @p container
/// the sniffer gave an entry is_clue_entry() names, and the entry's decompressed bytes. It
/// must be pure. An exception it throws counts as ClueRead::Failed for that entry, never as
/// a failed build.
using ClueReader = std::function<void(const std::string& type, const std::string& container,
                                      const std::vector<uint8_t>& bytes, const nlohmann::json& tpl,
                                      EntryClues& out)>;

/// @brief A kind of clue entry whose clues are the same since an older reader revision, so an
/// update keeps its rows and reads only what a newer reader reads differently
/// (BuildOptions::clue_kinds). One of the two names the kind: a packfile's container, or the type.
struct ClueKind {
    std::string container, type;
    int since = 0;              ///< the reader has answered the same from this revision on
    bool uses_template = true;  ///< false: the struct template has no part in it either
};

/// The packfile containers whose entries get clue rows: MODL, mapc, cmaC, and (from clue
/// revision 4) ASND and AFNT.
bool is_clue_container(const std::string& container);
/// The entries that get clue rows: a packfile of a clue container, and (from clue
/// revision 4) every strs, text, dds, png, jpeg and webp entry.
bool is_clue_entry(const std::string& type, const std::string& container);

/// Per-entry caps on clue rows: an entry over one gets ClueRead::Failed and no rows.
/// (castlemist::extract::index_clue_limits() stops the read as soon as one is passed.)
inline constexpr size_t kMaxClueMaterials = 4096;
inline constexpr size_t kMaxClueMaterialBytes = 4u << 20;   ///< ModelMaterialClue::data, together
inline constexpr size_t kMaxClueTextures = 4096;
inline constexpr size_t kMaxCluePlacements = 65536;
inline constexpr size_t kMaxClueManifestModels = 32768;
inline constexpr size_t kMaxClueManifestPathBytes = 4u << 20;
inline constexpr size_t kMaxClueLinks = 65536;
inline constexpr size_t kMaxClueKindBytes = 96;
inline constexpr size_t kMaxClueShapeBytes = 65536;

/// @brief What to index and how hard to work at it.
struct BuildOptions {
    std::string dat_path;       ///< Archive to read (a narrow path, as load_dat_file takes it).
    /// The published (complete) index, in UTF-8 (what sqlite3_open expects and what the
    /// app passes; gw2index converts its wide command line, T09b-F12). The build itself
    /// runs in working_index_path(db_path) and replaces this file only when complete.
    std::string db_path;
    std::string template_path;  ///< gw2_packfile.json; empty = index without struct variants.
    int threads = 0;            ///< 0 = all but an eighth of the processor's threads.
    /// Re-index every entry instead of skipping ones whose fingerprint is unchanged.
    /// A normal re-run after a game patch only touches what actually moved.
    bool full = false;
    /// Recovery path for a damaged index (review R20 #3): normally an existing db_path
    /// that is not a readable castlemist index is never replaced. With this set, one
    /// that is a SQLite file SQLite reports as corrupt may be. Anything that is not a
    /// SQLite database at all is still refused. gw2index --replace-damaged.
    bool replace_damaged = false;
    /// Fills the clue tables (ClueReader). Empty, or no template_path: the tables get no
    /// new rows and the published index is not stamped clue_tables.
    ///
    /// With a reader and a template, every MODL, mapc and cmaC entry whose clue_reads row is
    /// missing, was read from other bytes (its fingerprint), or was read by another
    /// reader revision or template (its provenance: clue_revision and the template's
    /// digest) is read again; the other rows are reused as usual. So the first such build
    /// over an index from before the tables re-reads only the clue containers, and so does
    /// a build with another template or reader revision (review R25 H1: a template can
    /// change what an entry's bytes decode to, so no clue row outlives the template it was
    /// read with). The stamp is written only when every MODL, mapc and cmaC row carries this
    /// build's provenance, whatever other builds (with or without clues) ran in between.
    ///
    /// A build that finds the published index already complete for this archive,
    /// parser version, template and texture revision returns without rewriting it (BuildOutcome::Completed,
    /// nothing read). Without a reader that is so whatever its clue tables hold: such a
    /// request may return a published generation stamped clue_tables by an earlier
    /// build. With a reader, the index must also carry this reader's clue provenance.
    ClueReader clues;
    /// The clue reader's revision (castlemist::extract::kIndexClueRevision): part of every
    /// clue row's provenance. Change it whenever the reader can answer differently for
    /// the same bytes and template.
    std::string clue_revision;
    /// The kinds whose rows of an older revision are kept (castlemist::extract::index_clue_kinds()).
    /// A row is kept only while its entry's bytes are the same and, for a kind that uses the
    /// template, the template too. Empty: every row of another revision is read again.
    std::vector<ClueKind> clue_kinds;
    /// Called once on the calling thread when the new index is complete and checked, right
    /// before it takes db_path's place: a program that has that index open closes it here, so
    /// it can answer from the old one until then. It must return soon after a cancel.
    std::function<void()> release_destination;
    const BuildTestHooks* hooks = nullptr;
    /// Destination identity captured when the user chose the output. Empty string
    /// expects a missing destination; nullopt allows the normal replacement policy.
    std::optional<std::string> expected_destination;
};

/// @brief What a build is doing (BuildProgress::phase), in order.
enum class BuildPhase : uint8_t {
    LoadingMft,  ///< Loading the archive's MFT; no totals yet.
    Preparing,   ///< Copying the rows of the old index and finding what must be read again.
    Reading,     ///< Reading entries: processed + skipped of total.
    /// Every row is written: rebuilding the file-id mapping and verifying every row
    /// against the archive (step of steps). Tens of seconds on a retail archive.
    Checking,
    Finalizing,  ///< Folding the WAL into one self-contained working file.
    Publishing,  ///< Re-checking the archive and replacing db_path with the working file.
};

/// @brief How far along a build is. Counts are cumulative and only grow.
struct BuildProgress {
    size_t total = 0;      ///< MFT entries in the archive.
    size_t processed = 0;  ///< Entries read and classified this run.
    size_t skipped = 0;    ///< Entries whose fingerprint matched, so nothing was re-read.
    size_t written = 0;    ///< Rows committed so far.
    bool loading_mft = false;  ///< True during the initial MFT load, before totals are known.
    bool publishing = false;   ///< True once every row is written: reconciling and publishing.
    BuildPhase phase = BuildPhase::Reading;
    size_t step = 0, steps = 0;  ///< Checking: rows and file ids checked, of steps.
    /// Reading: how much of the work is done. Unlike the counts it leaves out the entries that
    /// need no reading and weighs the others by their size, so the time left follows from it.
    uint64_t work = 0, work_total = 0;
};

/// @brief How a build ended.
enum class BuildOutcome {
    Completed,         ///< The index at db_path is complete, including any in-place size repair.
    Cancelled,         ///< Stopped on request. db_path is untouched; the working index resumes.
    Failed,            ///< Stopped on an error. db_path is untouched.
    /// The complete index is built and durable in the working file, but db_path could
    /// not be replaced (another program, or this one, has it open). publish_index()
    /// finishes the job without reprocessing anything, as does running the build again.
    PendingPromotion,
    /// db_path WAS replaced by the new generation, but reading it back to verify it kept
    /// failing (review R20 #10). The old index is gone; the new one is probably fine but
    /// unproven. Running the build again re-verifies it (and rebuilds only if it is not).
    ReplacedUnverified,
};

const char* to_string(BuildOutcome o);

struct BuildResult {
    BuildOutcome outcome = BuildOutcome::Failed;
    std::string message;  ///< Why, for anything but Completed.
    /// The generation this build made (meta.generation_id), when it got as far as making
    /// one. A deferred publish_index() passes it back so it publishes exactly that one.
    std::string generation_id;
    bool replaced() const { return outcome == BuildOutcome::Completed || outcome == BuildOutcome::ReplacedUnverified; }
    bool ok() const { return outcome == BuildOutcome::Completed; }
};

/// Where the resumable working generation of @p db_path lives: "<db_path>.working".
/// Same directory, so publishing it is a single rename on the same volume.
std::string working_index_path(const std::string& db_path);

/// The bytes a build may need free on db_path's drive: the new index stands beside the old
/// one until it is complete, and SQLite's log beside the new one. What a stopped build left
/// there counts as room already taken. 0 when there is no index yet to judge by.
uint64_t index_update_bytes(const std::string& db_path);

/// Captures the current destination's file identity for a later build or retry.
/// An empty string means the path is absent. An error returns nullopt and sets @p error.
std::optional<std::string> index_destination_identity(const std::string& db_path, std::string& error);

/// @brief Build or refresh an index, and publish it once complete.
///
/// Blocking -- run it on a worker thread if the caller has a UI to keep alive.
///
/// The protocol (N10/N9, hardened by review R20):
///  0. One build or publication per destination at a time: a named mutex derived from the
///     canonical db_path is held from before anything at db_path or its working file is
///     probed until the published file has been verified. A second builder fails at once.
///     db_path, its working file and their sidecars may not be the archive or the
///     template (compared by file identity, so case, 8.3 names and links are seen
///     through). An existing db_path must be a castlemist index; a damaged one is
///     replaced only with BuildOptions::replace_damaged. A file at the working path is
///     only reused or deleted if this builder wrote it (PRAGMA application_id 'CMIX').
///  1. The archive is held open without delete sharing, so it cannot be replaced under
///     the build, and its revision (archive_identity.h) is taken from the MFT it loads.
///     If the published generation already matches, the builder verifies it and removes
///     obsolete working files first. Only stale stored-entry mft_usize values are repaired
///     in place. Cancellation is checked before repair. The single SQLite UPDATE commits
///     the repair atomically and the build reports Completed without changing generation.
///  2. A new generation is written in batches to the working index (WAL, synchronous=FULL,
///     both read back). Every statement, binding and commit is checked. A failed
///     batch is rolled back and the build stops. Every payload read is checked against
///     the archive's CRC32C framing; an archive read error or a CRC mismatch stops the
///     build (no row is ever written for a payload that could not be read). Committed
///     batches survive a crash or a cancel, and a later run resumes from them (each row
///     carries its MFT fingerprint). A fresh working index is seeded from the published
///     one, so a post-patch rebuild re-reads only what moved. Rows are reused only from a
///     generation of the same parser version; a different struct template re-resolves
///     variants without reading the archive; rows of a legacy index are validated, and
///     the ones that fail (read errors, incomplete chunk lists) are re-read. With a clue
///     reader and a template, every MODL, mapc and cmaC entry also gets its clue rows
///     in the same batch as its entry row. Clue rows are reused, deleted and re-read with
///     that row. Entries whose clue_reads row is missing or carries another fingerprint or clue provenance
///     (BuildOptions::clues) are re-read. The writer's queue holds a bounded payload: a
///     producer waits while it is full, and stops waiting on a cancel or a writer error.
///  3. When every row is written: the revision is re-read from disk and compared; then one
///     transaction removes rows past the archive's end, rebuilds the file-id mapping from
///     the archive, checks that every baseId 1..N is present with the current fingerprint
///     and no recorded read error, and stamps generation_state=complete with the revision
///     and provenance. Clue rows without a matching entry are removed, and clue_tables=1
///     (with clue_provenance) is stamped only when clues were read and every MODL, mapc
///     and cmaC entry has its clue_reads row with its current fingerprint and this build's
///     clue provenance; such an entry may still be Failed or Unsupported, with no clue
///     rows. The WAL is checkpointed, the file switched to a self-contained
///     rollback journal, and the connection closed, all checked.
///  4. Publication: the revision is revalidated again; db_path's sidecars (-journal, -wal,
///     -shm) are inventoried with checked results and any hot journal or WAL is recovered
///     by SQLite itself, then the inventory is repeated immediately before one
///     MoveFileEx(REPLACE_EXISTING | WRITE_THROUGH). The rename is the cancellation
///     cutoff. The published file is then reopened and checked (with retries);
///     ReplacedUnverified reports a replacement that could not be read back.
///
/// A crash at any step leaves either the old complete index or the new one at db_path,
/// never a mixture; the next run resumes or publishes the working index.
///
/// Tables in db_path that are none of the builder's are copied into the new index as they are,
/// with their indexes, right before it is completed; a table that cannot be copied fails the
/// build. Files beside db_path (the history, the texture and particle caches) are not touched.
///
/// @param on_progress Called periodically from the writer thread while entries are read,
///                    then from the calling thread for each later phase (BuildPhase), never
///                    from the workers. May be empty. Marshal to the UI thread.
/// @param cancel      Polled by the workers, the writer, reconciliation and publication,
///                    up to the rename or the start of an in-place repair. May be null.
BuildResult build_index(const BuildOptions& opt,
                        const std::function<void(const BuildProgress&)>& on_progress,
                        const std::atomic<bool>* cancel);

/// Publishes a complete working index whose promotion was left pending (or interrupted):
/// revalidates it against @p dat_path and replaces @p db_path. Does not reprocess rows.
/// @p generation_id: the generation the caller built (BuildResult::generation_id); the
/// working index is published only if it is that generation, and with no working index
/// Completed means db_path already holds it, complete and verified. Empty = whichever
/// complete generation is there. Recovery-only publication requires a generation ID
/// and leaves any existing destination in place. retry_ms is the shared retry
/// window starting at the first sharing or lock conflict. Pass the identity
/// captured for BuildOptions::expected_destination to enforce it during a retry.
BuildResult publish_index(const std::string& db_path, const std::string& dat_path,
                          const std::string& generation_id = {}, const BuildTestHooks* hooks = nullptr,
                          const std::atomic<bool>* cancel = nullptr,
                          const std::function<void(const BuildProgress&)>& on_progress = {},
                          bool recovery_only = false, unsigned retry_ms = 2000,
                          const std::optional<std::string>& expected_destination = std::nullopt);

/// @brief What a build left in db_path's working file (pending_index()).
struct PendingIndex {
    enum class Kind {
        None,        ///< No working file (or no folder): nothing was left.
        /// A build of ours stopped before completing, or completed under another parser
        /// version (kParserVersion), which cannot be published: build again to resume it.
        Unfinished,
        /// A complete generation of this parser version that was never published (the app
        /// closed, or db_path was in use): publish_index() checks the archive's file table
        /// without reading payloads.
        Complete,
        Foreign,     ///< A file castlemist did not write sits at the working path.
        Unreadable,  ///< It could not be checked (in use, or an I/O error): see why.
    };
    Kind kind = Kind::None;
    std::string working_path;   ///< UTF-8, as the builder names it.
    std::string generation_id;  ///< Complete: the generation to publish.
    std::string dat_path;       ///< Complete or Unfinished: meta.dat_path, the archive it reads.
    std::string why;            ///< Unreadable / Foreign: what the check found.
};

/// Inspects db_path's working file under the destination lock, without waiting to
/// acquire the lock or changing files. Reports a WAL-mode file as Unfinished without
/// opening it in SQLite. Run this blocking file inspection on a worker thread.
/// A Complete answer is a hint; publish_index() validates the candidate again.
PendingIndex pending_index(const std::string& db_path);

} // namespace castlemist::db
