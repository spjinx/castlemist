/// @file
/// @brief The guessed-name worker and the list's guess store (name_guesses.cpp), kept
///        free of Win32 and of the app state so the tests can drive them.
///
/// GuessWorker owns one background thread that runs guess reads (GuessJob ->
/// GuessResult) most-recent first. Its lifetime rules (review R23 H2, M3):
///   - it is owned and joined, never detached: shutdown() stops accepting work,
///     drops queued jobs and pending results, clears the notify target, raises the
///     cancel flag the read in flight checks between its bounded steps, and joins;
///   - the notify target and the "already posted" flag are guarded by the same lock
///     as the results, and the post happens under it, so no post can follow
///     shutdown() or set_notify(nullptr);
///   - a failed post is retried while results wait, and pending results are
///     bounded: past the cap the thread stops reading until the UI takes them;
///   - a result is published only if its generation is still current, checked
///     under the lock invalidate() takes;
///   - nothing escapes the thread: a read that throws yields a ReadFailed result,
///     and a failure in the loop itself ends the thread, which the next submit()
///     restarts. A thread that cannot be created leaves the queue as it was.
///
/// GuessStore is the UI thread's bounded cache of finished guesses (M4): compact
/// entries (text and source only), first-in first-out past the cap, plus the shapes
/// of the few entries that wait for a rig's trait, updated only when that rig lands,
/// and the index clues of the few entries that wait for a sibling's or map's API name.
///
/// Index clues (the sibling and map tiers, name_guess.h). The worker asks the index
/// (index_db::model_clues on its own connection, cancellable) which rare textures a
/// model shares and which maps place it, and returns model and map baseIds only
/// (IndexClues). Their API names come from the content map and the name cache, which
/// belong to the UI thread, so the UI thread resolves them (resolve_index_clues) and
/// ranks the result against the file's own guess (guess_with_index_clues). An index
/// without clue tables answers nothing and the guesses are what they were.
///
/// Names still unknown when a result lands (review R25 M1) are registered once, with
/// the entry that waits for them (ClueWaiters, owned by GuessStore): each name is
/// requested once, again only after a backoff when it has not come, and the entries
/// waiting for it are resolved again -- a bounded batch at a time -- when it or the
/// content map arrives. Drawing and sorting the list read the stored text only.

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::guess {

namespace ex = castlemist::extract;

/// The sibling tier's N (name_guess.h, where the analysis that chose it is described).
inline constexpr uint32_t kSiblingMaxModels = ex::kSiblingMaxModels;
/// How many of a model's textures, and of the map files placing it, one lookup reads.
/// Map files of one map count once (review R25 L1), so enough are read to count maps
/// rather than map files for nearly every model.
inline constexpr size_t kSiblingMaxTextures = 32;
inline constexpr size_t kMaxMapsLooked = 64;

/// What the index says about one model (worker thread): the raw material of the
/// sibling and map tiers, as baseIds.
struct IndexClues {
    bool asked = false;  ///< The index has clue tables and answered (ClueAnswer::Answered).
    std::vector<castlemist::db::TextureShare> shares;  ///< rarest first, then by texture fileId
    std::vector<castlemist::db::MapPlacement> maps;    ///< most placements first
    uint32_t map_total = 0;                            ///< every map file that places it
    bool map_total_capped = false;                     ///< map_total is a lower bound
};

/// The index's clues for model @p base_id: rare texture shares (at most
/// kSiblingMaxModels models a texture) and the maps placing it, from one read
/// transaction on the index's clue connection. Not asked (asked = false) when the open
/// index has no clue tables, or when the lookup did not answer -- the file changed, a
/// statement failed or the budget ran out (tried once more), or @p cancel was set: the
/// file's own guess then stands. Worker thread; never throws.
IndexClues lookup_index_clues(uint32_t base_id, const std::atomic<bool>* cancel = nullptr);

/// The UI thread's name lookups, for resolve_index_clues() (a seam for the tests).
struct ClueNames {
    std::function<std::vector<uint32_t>(uint32_t base_id)> file_ids;  ///< an entry's fileIds
    /// Content objects (type, dataId) that list a fileId as an asset (cmap::users_of).
    std::function<std::vector<std::pair<uint32_t, uint32_t>>(uint32_t file_id)> users;
    /// An object's API name, copied: nullopt = not looked up yet, "" = the API has none.
    std::function<std::optional<std::string>(uint32_t type, uint32_t id)> name;
    std::function<const char*(uint32_t type)> kind;  ///< "Skin", "Mount skin", ... (nullptr = unknown)
    /// The content map is loaded and of this archive. Not yet: no object is known, so
    /// the clues are pending (resolved again once it is) rather than answered as none.
    bool ready = true;
};

/// IndexClues with API names.
struct ResolvedClues {
    std::vector<ex::GuessSibling> siblings;  ///< one per other model, by model baseId
    std::vector<ex::GuessMap> maps;
    uint32_t map_total = 0;
    bool map_total_capped = false;
    bool pending = false;          ///< some name is not known yet: resolve again once it is
    bool waiting_for_map = false;  ///< the content map is not ready: resolve again once it is
    std::vector<std::pair<uint32_t, uint32_t>> wanted;  ///< (type, dataId) whose names are not known, ascending
};

/// Content type of a map object (cmap::content_kind "Map").
inline constexpr uint32_t kMapContentType = 45;

/// resolve_index_clues()' bounds on what one model's clues visit (review R25 M1).
inline constexpr size_t kMaxAliasesVisited = 16;  ///< fileIds of one model or map file
inline constexpr size_t kMaxUsersVisited = 64;    ///< content objects listing one fileId
inline constexpr size_t kMaxWantedNames = 64;     ///< unknown names one model waits for

/// Names the clues. A sibling is another model (one candidate per model) named by its
/// lowest (type, dataId) object of an allowed kind (sibling_kind_allowed: skins and
/// mount skins) that has a name; a map is named by its lowest Map object with a name
/// (and carries that map's id), or stands in as "map file <fileId>". Names not known
/// yet are wanted when they could change the pick. Bounded by IndexClues' bounds and
/// the visit caps above.
ResolvedClues resolve_index_clues(const IndexClues& clues, const ClueNames& names);

/// ClueWaiters' bounds.
struct ClueWaiterLimits {
    size_t max_bases = 4096;  ///< entries waiting; past it wait() refuses
    size_t max_keys = 16384;  ///< names waited for in all; past it wait() refuses
    std::chrono::milliseconds first_retry{30000};
    std::chrono::milliseconds max_retry{600000};
};

/// @brief The entries whose index clues wait for API names or the content map, and
///        the names they wait for (UI thread; review R25 M1).
///
/// A name is handed out by due() once, then again only when it has not arrived by its
/// retry time (30 s, doubling to 10 min): the name service drops a batch that fails
/// without saying so, and must not be asked again on every repaint either. An entry
/// becomes ready when a name it waits for arrives (names_arrived) or the content map
/// does (content_map_ready); take_ready() hands ready entries out a batch at a time.
class ClueWaiters {
public:
    using Key = std::pair<uint32_t, uint32_t>;  ///< (content type, dataId)
    using Clock = std::chrono::steady_clock;
    using Limits = ClueWaiterLimits;
    explicit ClueWaiters(Limits limits = {}) : lim_(limits) {}

    /// Entry @p base waits for @p keys (and the content map when @p map), replacing
    /// what it waited for. False: over the limits, nothing registered.
    bool wait(uint32_t base, const std::vector<Key>& keys, bool map);
    void forget(uint32_t base);
    void clear();
    /// The names to request now (each marked requested until its retry time).
    std::vector<Key> due(Clock::time_point now);
    /// Which of the waited-for names the cache has now: @p known gets every waited-for
    /// key and says, per key, whether its name (or "none") is cached. Their entries
    /// become ready and the keys are dropped.
    void names_arrived(const std::function<std::vector<bool>(const std::vector<Key>&)>& known);
    /// The content map is ready: every entry waiting for it becomes ready.
    void content_map_ready();
    /// Up to @p max ready entries, each once; they stay registered until wait() or forget().
    std::vector<uint32_t> take_ready(size_t max);

    bool has_ready() const { return !ready_.empty(); }
    bool waiting_for_map() const { return !map_waiters_.empty(); }
    /// The earliest retry time of a requested name, if any is outstanding.
    std::optional<Clock::time_point> next_retry() const;
    size_t bases() const { return bases_.size(); }
    size_t keys() const { return keys_.size(); }

private:
    struct KeyState {
        std::unordered_set<uint32_t> bases;
        bool requested = false;
        uint32_t attempts = 0;
        Clock::time_point retry_at{};
    };
    struct Base {
        std::vector<Key> keys;
        bool map = false;
    };
    struct KeyHash {
        size_t operator()(const Key& k) const { return std::hash<uint64_t>()((uint64_t{k.first} << 32) | k.second); }
    };
    void make_ready(uint32_t base);

    Limits lim_;
    std::unordered_map<uint32_t, Base> bases_;
    std::unordered_map<Key, KeyState, KeyHash> keys_;
    std::unordered_set<uint32_t> map_waiters_;
    std::deque<uint32_t> ready_;
    std::unordered_set<uint32_t> ready_set_;
};

/// The model's guess with its resolved index clues (guess_with_index_clues).
ex::NameGuess apply_index_clues(const ex::NameGuess& file_guess, const ResolvedClues& clues);

/// One read for the worker: a model row's guess, a rig's trait, or (for the selected
/// model, whose bytes are already on show) only the index's clues.
struct GuessJob {
    uint32_t base_id = 0;      ///< The row (model jobs).
    bool rig = false;          ///< Read the rig's bones for its trait, not a guess.
    bool clues_only = false;   ///< Only lookup_index_clues(base_id): no archive read.
    uint32_t rig_file_id = 0;  ///< The rig (rig jobs).
    MftData entry;             ///< Where the bytes are.
    std::string dat_path;      ///< The archive, copied: the app's may change meanwhile.
    uint64_t generation = 1;   ///< Archive and template epoch the job belongs to (from 1).
    std::shared_ptr<const nlohmann::json> tpl;  ///< That epoch's struct template.
};

/// What a read came to. A model result carries only the finished guess and, for a
/// worn piece whose rig trait is not known yet, its shape (to redo the guess with
/// the trait later); no labels are kept.
struct GuessResult {
    uint32_t base_id = 0;
    bool rig = false;
    bool clues_only = false;
    uint32_t rig_file_id = 0;
    uint64_t generation = 0;
    ex::GuessRead status = ex::GuessRead::ReadFailed;
    ex::NameGuess guess;   ///< Model results: the guess without a rig trait (may be empty).
    ex::ModelShape shape;  ///< Model results: kept when guess.source is Shape and it has an external rig.
    std::string rig_trait; ///< Rig results.
    IndexClues clues;      ///< Model and clues-only results: what the index says.
};

/// The clue producer shared by the worker and the selected model (review R23 M5):
/// a model's result from its decompressed bytes -- status, the guess without any
/// rig trait, and for a worn piece guessed from its shape, that shape (to apply
/// the rig's trait with with_rig_trait() once the rig is read). The rig trait has
/// one producer too: the worker's read of the rig (read_guess_rig_trait), never
/// the preview's joints.
GuessResult guess_from_bytes(uint32_t base_id, std::span<const uint8_t> modl, const nlohmann::json& tpl);

/// A worn piece's guess with its rig's trait ("" = no trait).
ex::NameGuess with_rig_trait(const ex::ModelShape& shape, const std::string& trait);

/// The production read: the bounded archive read (read_entry_for_guess), then
/// guess_from_bytes() or read_guess_rig_trait(); for a model, lookup_index_clues() as
/// well (also when the read failed: the index may still know it). Never throws.
GuessResult run_guess_job(const GuessJob& job, const std::atomic<bool>& cancel);

/// GuessWorker's bounds.
struct GuessWorkerLimits {
    size_t max_jobs = 256;      ///< Queued jobs; the oldest are dropped (and returned by submit).
    size_t max_results = 512;   ///< Results waiting for take(); the thread pauses past it.
    std::chrono::milliseconds retry{100};  ///< Re-post interval while a post has failed.
};

class GuessWorker {
public:
    using Read = std::function<GuessResult(const GuessJob&, const std::atomic<bool>& cancel)>;
    /// Posts the wakeup; false = the post failed (it is retried). Called under the lock.
    using Notify = std::function<bool()>;
    /// Starts the thread; the default makes a std::thread. A test seam.
    using Spawn = std::function<std::thread(std::function<void()>)>;

    using Limits = GuessWorkerLimits;

    explicit GuessWorker(Read read, Limits limits = {}, Spawn spawn = {});
    ~GuessWorker();  ///< shutdown(); callers shut down explicitly before static teardown.
    GuessWorker(const GuessWorker&) = delete;
    GuessWorker& operator=(const GuessWorker&) = delete;

    /// The wakeup target (nullptr: none). Resets the posted flag.
    void set_notify(Notify notify);
    /// Queue a job (most recent runs first). False: refused (after shutdown, or the
    /// thread could not be started) and nothing was queued. @p dropped gets the
    /// jobs pushed out of a full queue (the caller forgets them).
    bool submit(GuessJob job, std::vector<GuessJob>& dropped);
    /// A new epoch: queued jobs and pending results of older ones are dropped, an
    /// in-flight one is not published, and the posted flag is reset.
    void invalidate(uint64_t generation);
    /// The pending results, under the lock that also clears the posted flag.
    std::vector<GuessResult> take();
    /// Stop: no more jobs, nothing queued or pending, no notify target, the read in
    /// flight told to cancel, and the thread joined. Idempotent; submit() refuses after.
    void shutdown();

    /// For tests: the thread exists and has not ended.
    bool thread_alive() const;
    /// For tests: queued jobs.
    size_t queued() const;
    /// For tests: called on the worker thread after a read, before it is published.
    std::function<void()> before_publish;

private:
    void run();
    bool start_locked();

    Read read_;
    Limits lim_;
    Spawn spawn_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<GuessJob> jobs_;  // back = most recent
    std::vector<GuessResult> results_;
    Notify notify_;
    bool posted_ = false;
    bool accepting_ = true;
    bool stop_ = false;
    bool alive_ = false;
    uint64_t generation_ = 1;  // epochs start at 1 (GuessJob::generation)
    std::atomic<bool> cancel_{false};
    std::thread thread_;
};

/// The list's guesses, UI thread only (see the file comment).
class GuessStore {
public:
    /// Index clues still waiting for a name, with the guess they rank against.
    struct PendingClues {
        IndexClues clues;
        ex::NameGuess file_guess;  ///< without its reason (entries keep no reasons)
    };
    struct Entry {
        bool done = false;  ///< false = queued
        ex::GuessSource source = ex::GuessSource::None;
        std::string text;   ///< "" = no guess
        uint64_t seq = 0;
        std::shared_ptr<const PendingClues> pending;  ///< null unless a name is pending
    };
    explicit GuessStore(size_t max_entries = 8192, size_t max_waiters = 2048, size_t max_rigs = 1024,
                        ClueWaiterLimits clue_limits = {})
        : max_entries_(max_entries), max_waiters_(max_waiters), max_rigs_(max_rigs), clue_waiters_(clue_limits) {}

    const Entry* find(uint32_t base_id) const;
    /// Mark queued. The oldest entries go past the cap; a row whose entry went asks
    /// again when it is drawn again.
    void mark_queued(uint32_t base_id);
    /// Drop a queued entry (its job was dropped or never queued). A finished one stays.
    void forget(uint32_t base_id);
    /// Names a result's index clues (UI thread). Empty: no index clues are used.
    using Resolve = std::function<ResolvedClues(const IndexClues&)>;

    /// A finished model result. Applies a known rig trait, else keeps the entry
    /// waiting for its rig (want_rig gets the rig to read); then ranks the index clues
    /// (resolve) against it, keeping them -- registered with the names they wait for --
    /// while a name is pending. False: not queued here (forgotten or evicted
    /// meanwhile), nothing stored.
    bool finish(const GuessResult& r, const std::function<void(uint32_t rig)>& want_rig,
                const Resolve& resolve = {});
    /// The selected model's result (guess_from_bytes on the bytes on show): stored
    /// like a worker result, replacing a finished entry -- except a worn piece whose
    /// rig is not read yet, where a finished entry already holds all that is known
    /// (and may hold a trait the result cannot have yet) and stays. True: the row's
    /// text changed.
    bool select(const GuessResult& r, const std::function<void(uint32_t rig)>& want_rig,
                const Resolve& resolve = {});
    /// An entry whose index clues wait for a name: resolve them again. True: its text changed.
    bool retry_pending(uint32_t base_id, const Resolve& resolve);

    // The names pending clues wait for (ClueWaiters), for the UI thread's pump.
    /// The names to request now.
    std::vector<ClueWaiters::Key> names_due(ClueWaiters::Clock::time_point now) { return clue_waiters_.due(now); }
    /// Names have arrived (see ClueWaiters::names_arrived).
    void names_arrived(const std::function<std::vector<bool>(const std::vector<ClueWaiters::Key>&)>& known) {
        clue_waiters_.names_arrived(known);
    }
    void content_map_ready() { clue_waiters_.content_map_ready(); }
    /// Resolves up to @p max entries made ready by names or the content map. Returns
    /// how many changed their text; @p changed, when given, gets their base ids (the
    /// list redraws just those rows).
    size_t resolve_ready(const Resolve& resolve, size_t max, std::vector<uint32_t>* changed = nullptr);
    const ClueWaiters& clue_waiters() const { return clue_waiters_; }
    /// A rig's trait arrived: redo just the guesses waiting for it. Returns how many changed;
    /// @p changed, when given, gets their base ids.
    size_t rig_done(uint32_t rig, const std::string& trait, std::vector<uint32_t>* changed = nullptr);
    /// The trait of a rig, if read.
    const std::string* rig_trait(uint32_t rig) const;
    bool rig_pending(uint32_t rig) const { return rigs_pending_.count(rig) != 0; }
    void set_rig_pending(uint32_t rig, bool pending);
    void clear();

    size_t size() const { return entries_.size(); }
    /// Calls @p fn with the base id of each entry that shows a guess.
    template <class Fn>
    void each_guess(Fn&& fn) const {
        for (const auto& [base, e] : entries_)
            if (e.done && !e.text.empty()) fn(base);
    }
    size_t waiters() const { return waiter_count_; }
    size_t pending() const;  ///< For tests: entries with pending index clues.

private:
    void store(uint32_t base_id, Entry e);
    void drop(uint32_t base_id);  // erase an entry and whatever it waits for
    // After resolving an entry's clues: keep it waiting (registered) or not.
    void keep_pending(uint32_t base_id, Entry& e, const ResolvedClues& rc, std::shared_ptr<const PendingClues> p);

    size_t max_entries_, max_waiters_, max_rigs_;
    ClueWaiters clue_waiters_;
    uint64_t seq_ = 0;
    std::unordered_map<uint32_t, Entry> entries_;
    std::deque<std::pair<uint32_t, uint64_t>> order_;  // insertion order, for eviction
    struct Waiter {
        uint32_t base_id;
        uint64_t seq;
        ex::ModelShape shape;
    };
    std::unordered_map<uint32_t, std::vector<Waiter>> waiters_;  // by rig fileId
    size_t waiter_count_ = 0;
    std::unordered_map<uint32_t, std::string> rig_traits_;
    std::unordered_set<uint32_t> rigs_pending_;
};

} // namespace castlemist::ui::guess
