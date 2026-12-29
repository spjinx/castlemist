/// @file
/// @brief How old an archive asset is: a release-era estimate and what this
///        install has observed across game updates.
///
/// Two independent answers, never merged into one date:
///  - **Release era** (historical): which era of the game an asset belongs to.
///    Today it is estimated from the lowest fileId routed to the asset, against a
///    bundled threshold table (research: lowest model fileId vs 4,166 dated
///    weapon skins, Spearman 0.994, 0.28% cross-era reversals, ~93% held-out era
///    correct). Later evidence kinds (dated content, linked maps) slot in through
///    AgeEvidence without changing callers.
///  - **Observed** (exact, local): when this install first saw each fileId and when
///    its payload last changed, recorded from complete published index
///    generations in a history store kept beside the index.
///
/// Layers: the data layer (src/db/asset_age.cpp and the history store) builds
/// the ages; the browser columns, filters and "new this update" view live in src/ui.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::db {

/// @brief One chronological era of the game, oldest first.
struct ReleaseEra {
    std::string key;       ///< Stable identifier, e.g. "core", "hot", "pof", "eod", "soto", "jw", "voe".
    std::string name;      ///< Display name, e.g. "Heart of Thorns era".
    int64_t start_utc = 0; ///< First day of the era (UTC seconds), for display only.
};

/// @brief The bundled eras, oldest first. Index into this is AssetAge::era.
const std::vector<ReleaseEra>& release_eras();

/// @brief Where an AssetAge::era came from, strongest first. Unknown means era == -1.
enum class AgeEvidence : uint8_t {
    Unknown = 0,
    LowestFileIdEstimate = 1,  ///< era_of_min_file_id(min_file_id); an estimate, label it as one.
    // Reserved for later evidence (keep values stable):
    // DatedContent = 2, LinkedMap = 3, CalibratedDataId = 4
};

/// @brief The era the lowest-fileId thresholds put @p min_file_id in, or -1 for 0 / unknown.
int era_of_min_file_id(uint32_t min_file_id);

/// @brief What the history store records about one fileId between two revisions.
enum class FileEventKind : uint8_t {
    Added = 1,           ///< A fileId that the previous revision did not route.
    Removed = 2,         ///< A fileId the previous revision routed and this one does not.
    Retargeted = 3,      ///< Same fileId, a different base, a different (size, crc, flag) payload.
    PayloadChanged = 4,  ///< Same fileId and base, different (size, crc, flag).
    Relocated = 5,       ///< Same (size, crc, flag), different base or offset only.
};

/// @brief One recorded complete index generation.
struct ArchiveRevision {
    int index = 0;                 ///< 0 = the oldest recorded revision (the baseline).
    std::string revision;          ///< meta.archive_revision of that generation.
    int64_t observed_at_utc = 0;   ///< When this install recorded it (UTC seconds).
    bool baseline = false;         ///< True for index 0: its assets' "first observed" means "present at baseline".
};

/// @brief One fileId event between revision index - 1 and revision index.
struct FileEvent {
    uint32_t file_id = 0;
    FileEventKind kind = FileEventKind::Added;
    int revision = 0;              ///< ArchiveRevision::index the event belongs to (>= 1).
    uint32_t prev_base_id = 0;     ///< 0 when none (Added).
    uint32_t new_base_id = 0;      ///< 0 when none (Removed).
    /// Added/Retargeted only: the new payload's (size, crc, flag) existed somewhere in the
    /// previous revision -- a likely reuse of existing bytes, not new content. A file stored
    /// in one 64 KiB block has the same crc as every other one (kOneBlockCrc), so for those
    /// only the same row at the same place counts.
    bool suspected_reuse = false;
};

/// The MFT crc is the CRC-32C over the stored bytes, their block checksums included. Over one
/// block with its own checksum that is always this number, whatever the file holds (584,250
/// of the live game's 823,656 rows): it says the block is whole, not which file it is.
inline constexpr uint32_t kOneBlockCrc = 0x48674BC7;

/// @brief What the store kept about the two sides of a FileEvent (not for a plain Relocated).
///        Everything is 0 or empty where it is not known: an event recorded before the store
///        kept these, or a side the event does not have.
struct ChangeFacts {
    uint32_t file_id = 0;
    std::string old_type, new_type;  ///< "type|container|magic" of the index's entry
    uint64_t old_size = 0, new_size = 0;  ///< unpacked bytes
    /// Where the old bytes were in the archive (its MFT row). The game may write over them.
    uint64_t old_offset = 0;
    uint32_t old_stored = 0, old_crc = 0;
    uint16_t old_flag = 0;
    bool base_alive = false;  ///< Removed only: the old entry kept another file id, so it is not gone
};

/// @brief One item, skin, ... of the game's content, as a snapshot keeps it.
struct ContentRow {
    uint32_t type = 0, id = 0;            ///< content type and API id
    std::array<uint32_t, 3> files{};      ///< its first files (icon, model, ...); 0 = none
    std::string name;                     ///< in the game's own text; empty when that is locked
    bool operator==(const ContentRow&) const = default;
};
struct ContentSnapshot {
    std::string revision;  ///< the archive revision it was read from
    int reader = 0;        ///< version of the code that read it: two readers are not compared
    std::vector<ContentRow> rows;
};
struct ContentEvent {
    FileEventKind kind = FileEventKind::Added;  ///< Added, Removed, or PayloadChanged (name or files)
    ContentRow now, before;                     ///< the side an event lacks has no name and no files
};
/// What the store knows of the content of one revision.
struct ContentChanges {
    bool recorded = false;    ///< a snapshot of this revision was taken
    bool compared = false;    ///< ... and compared with an older one
    std::string since;        ///< compared: the older one's archive revision
    std::vector<ContentEvent> events;  ///< by type, then id
};

/// @brief The answer for one asset (one base_id), for the list's columns, sorting and filters.
struct AssetAge {
    uint32_t min_file_id = 0;                 ///< Lowest fileId routed to the base; 0 = none.
    int era = -1;                             ///< Index into release_eras(); -1 = unknown.
    AgeEvidence evidence = AgeEvidence::Unknown;
    /// Revision index in which the base's lowest fileId was first observed.
    /// A retargeted lowest fileId keeps its first observation. The payload change is
    /// reflected in last_changed_revision. -1 if there is no observation or no fileId.
    /// 0 = present at the baseline (true age unknown, show as "baseline", not a date).
    int first_observed_revision = -1;
    int64_t first_observed_utc = 0;           ///< That revision's observed_at_utc; 0 when -1.
    /// Latest revision index in which any of the base's fileIds was Added, Retargeted or
    /// PayloadChanged; -1 = never since the baseline.
    int last_changed_revision = -1;
};

/// @brief The durable observation history, a SQLite file kept next to the index
///        (default: `<index>.history.db`). It survives index rebuilds and replacement.
class ArchiveHistory {
public:
    /// Opens or creates the store. nullptr and @p error on failure.
    static std::unique_ptr<ArchiveHistory> open(const std::filesystem::path& path, std::string& error);
    /// The default store path for an index DB path.
    static std::filesystem::path default_path(const std::filesystem::path& index_db_path);
    virtual ~ArchiveHistory() = default;

    /// Records the complete published index generation in the self-contained SQLite file @p index_db
    /// (opened read-only on its own connection, so any thread may call this; the global
    /// castlemist::db connection is not touched) as a revision, with its fileId events
    /// against the latest recorded revision. Idempotent per meta.archive_revision;
    /// refuses an incomplete, legacy or WAL-mode index, and observation times outside
    /// [2012-01-01 UTC, now + one day]. Returns false and sets @p error on failure.
    /// If supplied, @p added reports whether this call committed a new revision.
    /// When @p expected_revision is not empty, refuses (false, @p error) unless the index's
    /// meta.archive_revision is that revision -- checked on the same snapshot it records, so
    /// a file replaced at the same path after the caller matched it is never recorded.
    virtual bool record(const std::filesystem::path& index_db, int64_t observed_at_utc,
                        std::string& error, bool* added = nullptr,
                        const std::string& expected_revision = {}) = 0;

    /// Recorded revisions, oldest first. Returns an empty vector on a read failure.
    /// The overload taking @p error reports the failure and clears it on success.
    std::vector<ArchiveRevision> revisions() const {
        std::string error;
        return revisions(error);
    }
    virtual std::vector<ArchiveRevision> revisions(std::string& error) const = 0;
    /// Events with revision > @p after_revision (pass -1 for all), ordered by revision then fileId.
    /// Returns an empty vector on a read failure. The overload taking @p error reports the
    /// failure and clears it on success.
    std::vector<FileEvent> events_since(int after_revision) const {
        std::string error;
        return events_since(after_revision, error);
    }
    virtual std::vector<FileEvent> events_since(int after_revision, std::string& error) const = 0;
    /// What was kept about the events of @p revision, by fileId.
    virtual std::vector<ChangeFacts> facts_of(int revision, std::string& error) const = 0;

    /// Records the game's items and skins at one archive revision, with what changed since the
    /// snapshot before it; only the newest snapshot is kept whole. Idempotent per revision.
    /// The first snapshot, or the first of another reader, is only a start: it has no events.
    /// Refuses a snapshot with less than half the rows of the last one (a failed read).
    virtual bool record_content(ContentSnapshot snapshot, std::string& error) = 0;
    /// The archive revision of the newest snapshot; empty without one.
    virtual std::string content_revision(std::string& error) const = 0;
    virtual ContentChanges content_changes(const std::string& archive_revision, std::string& error) const = 0;
};

/// meta.archive_revision of the complete index at @p index_db; empty and @p error when it has none.
std::string index_archive_revision(const std::filesystem::path& index_db, std::string& error);

/// @brief Every base's AssetAge, materialised once for list sorting and filtering.
///        Built off the UI thread; immutable and thread-safe to read once built.
class AssetAges {
public:
    /// Builds from the complete, self-contained SQLite index @p index_db (own read-only connection,
    /// so it can run off the UI thread) and, when not null, @p history. False and
    /// @p error when the index cannot be read or is not complete. On a history read
    /// failure, returns true with era estimates only and reports the problem in @p error.
    /// When @p expected_revision is not empty, fails unless the index's meta.archive_revision
    /// is that revision (checked on the snapshot it reads).
    bool build(const std::filesystem::path& index_db, const ArchiveHistory* history, std::string& error,
               const std::string& expected_revision = {});
    /// The age of @p base_id; false when the base is unknown to the index.
    bool get(uint32_t base_id, AssetAge& out) const;
    /// Bases (current routing) with at least one fileId Added or Retargeted in revision
    /// @p revision, skipping suspected reuse unless @p include_reuse. Sorted ascending.
    /// For the "new this update" view, pass built_revision() as @p revision.
    std::vector<uint32_t> bases_added_in(int revision, bool include_reuse) const;
    /// The newest recorded revision index, or -1 with no history.
    int latest_revision() const;
    /// ArchiveRevision::index matching the built index's meta.archive_revision.
    /// For "new this update", use bases_added_in(built_revision(), ...) when this is
    /// nonnegative. Treat -1 as "this index not yet recorded" (also when history is unavailable).
    int built_revision() const;
    size_t size() const;

    AssetAges();
    ~AssetAges();
    AssetAges(AssetAges&&) noexcept;
    AssetAges& operator=(AssetAges&&) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace castlemist::db
