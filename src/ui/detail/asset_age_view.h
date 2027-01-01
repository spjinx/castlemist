/// @file
/// @brief How the file list shows, sorts and filters an asset's age
///        (castlemist/db/asset_age.h): the Era and First seen cells, their sort keys,
///        the Era / Seen filter choices and the info panel's lines.
///
/// Two answers, never merged into one date (asset_age.h): the release ERA, which today is
/// an estimate from the lowest fileId and is always marked as one ("~ ", grey), and FIRST
/// SEEN, which is exact but local -- the revision in which this install first recorded the
/// asset. Revision 0 is the baseline: the asset was already there when recording started,
/// so it reads "baseline", never the baseline's date.
///
/// Everything here is a function of its arguments (no window, no global state), so the
/// rules are tested without a list view (tests/test_ui_asset_age.cpp). The one function
/// that touches disk, run_asset_age_job, is the background job's body.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include "castlemist/db/asset_age.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace castlemist::world { struct MapsToNote; }

namespace castlemist::ui::age {

using castlemist::db::ArchiveRevision;
using castlemist::db::AssetAge;
using castlemist::db::ReleaseEra;

/// Looks up one base's age; false = the base is unknown. The list's mft::AgeProvider shape.
using AgeLookup = std::function<bool(uint32_t base_id, AssetAge& out)>;

// ---- cells

/// The era is an estimate (today: from the lowest fileId), so its cell carries "~ " and is
/// drawn in the subtle colour, like a guessed name.
bool era_is_estimate(const AssetAge& a);

/// "~ Heart of Thorns era" for an estimate, the bare name for stronger evidence, "" when
/// the era is unknown or not in @p eras.
std::wstring era_cell(const AssetAge& a, const std::vector<ReleaseEra>& eras);

/// A UTC calendar date, "2026-12-08"; "" for 0 or a time that does not convert.
std::wstring utc_date(int64_t utc_seconds);

/// "baseline" for revision 0 (present when recording started: its real age is unknown),
/// the date that revision was observed for a later one, "" with no history.
std::wstring first_seen_cell(const AssetAge& a);

// ---- sorting

/// The sort key of a row the column has nothing for: it sorts after every known row in
/// either direction.
inline constexpr uint64_t kUnknownKey = UINT64_MAX;

/// Era column: era index, then the lowest fileId as the tie breaker; kUnknownKey when
/// the era is unknown.
uint64_t era_sort_key(const AssetAge& a);

/// First seen column: the revision index, so the baseline (0) sorts before every dated
/// revision; kUnknownKey with no history.
uint64_t first_seen_sort_key(const AssetAge& a);

/// Which age column a sort is for.
enum class AgeColumn { Era, FirstSeen };

/// Sorts @p order (row -> base index, as the list keeps it) by the age column @p column.
/// @p base_id_of maps a base index to its base id; @p get is asked once per row (never in
/// the comparator) and its keys are sorted with the rows in one flat buffer, so a sort over
/// ~824k rows makes one allocation. Known rows go ascending or descending; unknown rows
/// (no age, or nothing for this column) come last either way, in base-index order. Ties
/// keep base-index order, so the result does not depend on the order before the sort.
void sort_by_age(std::vector<size_t>& order, const std::function<uint32_t(size_t)>& base_id_of,
                 const AgeLookup& get, AgeColumn column, bool ascending);

// ---- filters

/// The Era combo's "every era" and "unknown" choices (AssetAge::era otherwise).
inline constexpr int kEraAll = -2;
inline constexpr int kEraUnknown = -1;

/// The Seen combo: no limit, or the bases new in the update that produced the open index
/// (AssetAges::bases_added_in(built_revision())), optionally with suspected reuse. The
/// "latest" in the names is that update: the open index's own, not the newest the history
/// holds (an older index is answered for its own revision).
enum class SeenFilter { Any = 0, NewInLatest = 1, NewInLatestWithReuse = 2 };

struct AgeFilter {
    int era = kEraAll;
    SeenFilter seen = SeenFilter::Any;
    bool active() const { return era != kEraAll || seen != SeenFilter::Any; }
};

/// The Era combo's items, in order: "Era: all", one per era ("~ " + its name: every era
/// is estimated today), then "Era: unknown".
std::vector<std::wstring> era_filter_labels(const std::vector<ReleaseEra>& eras);
/// The era value (kEraAll, an era index, or kEraUnknown) of Era combo item @p item;
/// kEraAll for anything out of range, so a stale or unset selection filters nothing.
int era_filter_value(int item, size_t era_count);

/// The Seen combo's items, in SeenFilter order. Short enough to stay distinct in the closed
/// combo at its narrowest (layout.cpp); the tooltip explains them.
std::vector<std::wstring> seen_filter_labels();
/// SeenFilter of Seen combo item @p item; Any when out of range.
SeenFilter seen_filter_value(int item);

/// The base ids of @p candidates that pass @p filter, in @p candidates' order. Era: the
/// base's era equals filter.era, or for kEraUnknown has none (or no age at all). Seen:
/// the base is in @p new_sorted (ascending -- the caller passes the list for the chosen
/// SeenFilter). Never allocates per candidate.
std::vector<uint32_t> filter_by_age(const std::vector<uint32_t>& candidates, const AgeFilter& filter,
                                    const AgeLookup& get, const std::vector<uint32_t>& new_sorted);

/// A query's rows (base ids, ascending) for up to @p limit rows; a negative limit means
/// every matching row (SQLite's LIMIT -1).
using RowQuery = std::function<std::vector<uint32_t>(int limit)>;

/// The rows the list shows for a query narrowed by the Era / Seen filters, at most @p cap.
/// With an age filter the query runs without a limit and the cap applies after the age
/// predicate, so a match beyond the query's first @p cap rows is not dropped; without
/// one this is query(cap).
std::vector<uint32_t> query_then_filter_by_age(const RowQuery& query, int cap, const AgeFilter& filter,
                                               const AgeLookup& get, const std::vector<uint32_t>& new_sorted);

// ---- availability

/// Whether the Era and Seen filters can be used, and what they say when they cannot.
struct AgeControls {
    bool era_enabled = false;
    bool seen_enabled = false;
    /// Item 0 of a disabled combo: one short line saying why (the tooltip says more).
    std::wstring era_placeholder;
    std::wstring seen_placeholder;
};

/// Where the dating data stands for the open index.
enum class AgeState {
    NoIndex,   ///< No complete index matched to the archive: the filters are hidden.
    Building,  ///< The background job runs.
    Failed,    ///< It failed: the columns stay blank.
    Ready,     ///< Installed.
};

/// The filter controls for @p state; @p built_revision is AssetAges::built_revision(), the
/// history's revision for the open index (-1: not recorded, or no history). Seen answers
/// "new in the update that produced this index", so it needs that revision to have a
/// previous one to compare with (built_revision >= 1) -- however many revisions the
/// history holds after it.
AgeControls age_controls(AgeState state, int built_revision);

// ---- info panel

/// The info panel's "Release dating" section for one base. @p have is false when the
/// base has no age (then a line says so); @p unavailable, when not empty, replaces the
/// section's body (the data is not ready or failed). @p built_revision is
/// AssetAges::built_revision(): below 0 there is no history for this index, so neither
/// First seen nor Last changed is known. First seen follows the base's lowest fileId only
/// (asset_age.h); Last changed covers all of its fileIds, so both are shown. A base no
/// fileId routes to (min_file_id 0) has neither. Revisions give "Last changed" a date.
std::wstring details_text(bool have, const AssetAge& a, const std::vector<ReleaseEra>& eras,
                          const std::vector<ArchiveRevision>& revisions, int built_revision,
                          const std::wstring& unavailable);

// ---- the background job (asset_ages_ui.cpp runs it off the UI thread)

/// What the job hands the UI thread. Immutable once posted.
struct AssetAgesResult {
    uint64_t generation = 0;                          ///< asset_ages_ui.cpp's; stale ones are dropped
    std::wstring index_path;                          ///< the index it was built from
    std::shared_ptr<const castlemist::db::AssetAges> ages;  ///< null when the build failed
    std::vector<ArchiveRevision> revisions;           ///< the history's, oldest first; empty without one
    int built_revision = -1;                          ///< ages->built_revision(); -1 without ages
    std::vector<uint32_t> new_in_built;               ///< bases_added_in(built, false), ascending
    std::vector<uint32_t> new_in_built_reuse;         ///< bases_added_in(built, true), ascending
    std::string error;                                ///< why there are no ages
    std::string history_error;                        ///< why the history could not be opened or recorded
    bool cancelled = false;                           ///< stopped before it finished (error says where)
    /// For the notes about the maps (map_notes_job.h); null when they are up to date.
    std::shared_ptr<const castlemist::world::MapsToNote> maps;
};

/// The job: opens the history beside @p index_db (ArchiveHistory::default_path), records
/// this complete index as a revision at @p now_utc, then builds every base's age -- with the
/// history when it opened, with eras only when it did not. Touches no window and no
/// castlemist::db global state; never throws (a failure is in the result).
///
/// @p expected_revision is the meta.archive_revision the UI matched to the open archive.
/// When not empty, the record and the build each refuse a file at @p index_db that is not
/// that revision (on the snapshot they read), so a file replaced at the same path after
/// the UI matched it is neither recorded in the history nor installed. @p cancel, when
/// set, stops the job between its steps (before the record, between record and build,
/// after the build) with a cancelled result; a step in progress runs to its end.
AssetAgesResult run_asset_age_job(const std::filesystem::path& index_db, int64_t now_utc,
                                  const std::string& expected_revision = {},
                                  const std::atomic<bool>* cancel = nullptr);

// ---- keeping the job off an index being published

/// The dating job opens the index (and the history beside it) on its own SQLite
/// connections; while they are open, publishing a new index over that file fails
/// (MoveFileExW: access denied). The publisher closes the gate, which makes jobs that have
/// not started reading wait, waits for the readers inside to leave (it has cancelled them),
/// publishes, then opens it again. Any thread; waits poll their cancel flag.
class FileGate {
public:
    /// A job about to open the files: waits while a publish holds the gate. False when
    /// @p cancel is set first (then it did not enter: do not call leave_reader()).
    bool enter_reader(const std::atomic<bool>& cancel);
    void leave_reader();
    /// The publisher: from now on readers wait at enter_reader().
    void begin_publish();
    /// Waits until no reader is inside. False when @p cancel (may be null) is set first or
    /// @p timeout_ms passes.
    bool wait_no_readers(const std::atomic<bool>* cancel, unsigned timeout_ms);
    /// The publish is over (idempotent): waiting readers go on.
    void end_publish();
    int readers() const;
    bool publishing() const;

private:
    mutable std::mutex mu_;
    std::condition_variable cv_;
    int readers_ = 0;
    bool publishing_ = false;
};

/// The status bar's line for a finished job.
std::wstring job_status_text(const AssetAgesResult& r);

} // namespace castlemist::ui::age
