/// @file
/// @brief GuessWorker and GuessStore (detail/name_guess_worker.h).

#include "detail/name_guess_worker.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace castlemist::ui::guess {

IndexClues lookup_index_clues(uint32_t base_id, const std::atomic<bool>* cancel) {
    namespace db = castlemist::db;
    IndexClues c;
    try {
        if (!db::status().clue_tables || !db::usable_for_archive()) return c;
        db::ModelClueLimits lim;
        lim.max_models = kSiblingMaxModels;
        lim.max_textures = kSiblingMaxTextures;
        lim.max_maps = kMaxMapsLooked;
        db::ModelClues mc;
        // Not an answer (the file changed under the read, a statement failed, the budget
        // ran out): once more, then the file's own guess stands. Never "no clues".
        for (int attempt = 0; attempt < 2; ++attempt) {
            mc = db::model_clues(base_id, lim, cancel);
            if (mc.answer == db::ClueAnswer::Answered || mc.answer == db::ClueAnswer::NoTables ||
                mc.answer == db::ClueAnswer::Cancelled)
                break;
        }
        if (mc.answer != db::ClueAnswer::Answered) return c;
        c.asked = true;
        c.shares = std::move(mc.shares);
        std::stable_sort(c.shares.begin(), c.shares.end(), [](const db::TextureShare& a, const db::TextureShare& b) {
            return a.models != b.models ? a.models < b.models : a.texture_file_id < b.texture_file_id;
        });
        c.maps = std::move(mc.maps);
        c.map_total = static_cast<uint32_t>(std::min<size_t>(mc.map_total, UINT32_MAX));
        c.map_total_capped = mc.map_total_capped;
    } catch (...) {
        c = IndexClues{};
    }
    return c;
}

ResolvedClues resolve_index_clues(const IndexClues& clues, const ClueNames& names) {
    using Key = std::pair<uint32_t, uint32_t>;
    ResolvedClues out;
    if (!clues.asked || !names.file_ids || !names.users || !names.name) return out;
    out.map_total = clues.map_total;
    out.map_total_capped = clues.map_total_capped;
    out.waiting_for_map = !names.ready;
    out.pending = !names.ready;
    std::set<Key> wanted;
    auto want = [&](uint32_t type, uint32_t id) {
        out.pending = true;
        if (wanted.size() < kMaxWantedNames) wanted.insert({type, id});
    };
    // The objects of the kinds @p keep allows that list any fileId of entry @p base,
    // ascending; the visit is capped (aliases, then objects per alias).
    auto objects_of = [&](uint32_t base, const auto& keep) {
        std::set<Key> objs;
        std::vector<uint32_t> fids = names.file_ids(base);
        std::sort(fids.begin(), fids.end());
        if (fids.size() > kMaxAliasesVisited) fids.resize(kMaxAliasesVisited);
        for (uint32_t fid : fids) {
            std::vector<Key> users = names.users(fid);
            if (users.size() > kMaxUsersVisited) users.resize(kMaxUsersVisited);
            for (const Key& k : users)
                if (keep(k.first)) objs.insert(k);
        }
        return std::make_pair(std::move(objs), std::move(fids));
    };
    // The lowest object with a name; the unknown ones below it could still take its
    // place, so they are wanted. nullopt: none named (yet).
    auto pick = [&](const std::set<Key>& objs) -> std::optional<std::pair<Key, std::string>> {
        for (const Key& k : objs) {
            std::optional<std::string> n = names.name(k.first, k.second);
            if (!n) {
                want(k.first, k.second);
                continue;
            }
            if (!n->empty()) return std::make_pair(k, std::move(*n));
        }
        return std::nullopt;
    };
    // One candidate per other model, with the user counts of the texture entries it
    // shares (review R25 M3), in model order.
    std::map<uint32_t, ex::GuessSibling> by_model;
    for (const castlemist::db::TextureShare& s : clues.shares)
        for (uint32_t other : s.others) {
            ex::GuessSibling& g = by_model[other];
            g.model = other;
            if (g.users.empty() || s.models < *std::min_element(g.users.begin(), g.users.end()))
                g.texture_file_id = s.texture_file_id;
            g.users.push_back(s.models);
        }
    for (auto& [other, g] : by_model) {
        const auto picked = pick(objects_of(other, ex::sibling_kind_allowed).first);
        if (!picked) continue;
        g.name = picked->second;
        const char* k = names.kind ? names.kind(picked->first.first) : nullptr;
        g.kind = k ? k : "";
        out.siblings.push_back(std::move(g));
    }
    for (const castlemist::db::MapPlacement& m : clues.maps) {
        ex::GuessMap gm;
        gm.placements = m.placements;
        gm.entry = m.map_base_id;
        auto [objs, fids] = objects_of(m.map_base_id, [](uint32_t type) { return type == kMapContentType; });
        if (const auto picked = pick(objs)) {
            gm.name = picked->second;
            gm.named = true;
            gm.map_id = picked->first.second;
        } else {
            gm.name = fids.empty() ? "map entry " + std::to_string(m.map_base_id)
                                   : "map file " + std::to_string(fids.front());
        }
        out.maps.push_back(std::move(gm));
    }
    out.wanted.assign(wanted.begin(), wanted.end());
    return out;
}

ex::NameGuess apply_index_clues(const ex::NameGuess& file_guess, const ResolvedClues& clues) {
    return ex::guess_with_index_clues(file_guess, clues.siblings, clues.maps, clues.map_total, clues.map_total_capped);
}

// ---- ClueWaiters

bool ClueWaiters::wait(uint32_t base, const std::vector<Key>& keys, bool map) {
    forget(base);
    size_t fresh = 0;
    for (const Key& k : keys) fresh += keys_.count(k) == 0;
    if (bases_.size() >= lim_.max_bases || keys_.size() + fresh > lim_.max_keys) return false;
    Base& b = bases_[base];
    b.map = map;
    for (const Key& k : keys)
        if (keys_[k].bases.insert(base).second) b.keys.push_back(k);
    if (map) map_waiters_.insert(base);
    return true;
}

void ClueWaiters::forget(uint32_t base) {
    auto it = bases_.find(base);
    if (it == bases_.end()) return;
    for (const Key& k : it->second.keys) {
        auto ks = keys_.find(k);
        if (ks == keys_.end()) continue;
        ks->second.bases.erase(base);
        if (ks->second.bases.empty()) keys_.erase(ks);
    }
    map_waiters_.erase(base);
    bases_.erase(it);
    // A stale ready record is skipped by take_ready().
    ready_set_.erase(base);
}

void ClueWaiters::clear() {
    bases_.clear();
    keys_.clear();
    map_waiters_.clear();
    ready_.clear();
    ready_set_.clear();
}

std::vector<ClueWaiters::Key> ClueWaiters::due(Clock::time_point now) {
    std::vector<Key> out;
    for (auto& [k, st] : keys_) {
        if (st.requested && now < st.retry_at) continue;
        // 30 s, 60 s, 120 s ... up to 10 min after each request.
        const uint32_t shift = std::min<uint32_t>(st.attempts, 16);
        const auto wait = std::min<std::chrono::milliseconds>(lim_.first_retry * (int64_t{1} << shift), lim_.max_retry);
        st.requested = true;
        ++st.attempts;
        st.retry_at = now + wait;
        out.push_back(k);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void ClueWaiters::make_ready(uint32_t base) {
    if (bases_.count(base) && ready_set_.insert(base).second) ready_.push_back(base);
}

void ClueWaiters::names_arrived(const std::function<std::vector<bool>(const std::vector<Key>&)>& known) {
    if (keys_.empty() || !known) return;
    std::vector<Key> all;
    all.reserve(keys_.size());
    for (const auto& [k, st] : keys_) all.push_back(k);
    const std::vector<bool> have = known(all);
    for (size_t i = 0; i < all.size() && i < have.size(); ++i) {
        if (!have[i]) continue;
        auto ks = keys_.find(all[i]);
        if (ks == keys_.end()) continue;
        for (uint32_t b : ks->second.bases) {
            make_ready(b);
            auto bi = bases_.find(b);
            if (bi != bases_.end()) {
                auto& v = bi->second.keys;
                v.erase(std::remove(v.begin(), v.end(), all[i]), v.end());
            }
        }
        keys_.erase(ks);
    }
}

void ClueWaiters::content_map_ready() {
    for (uint32_t b : map_waiters_) make_ready(b);
    map_waiters_.clear();
    for (auto& [b, rec] : bases_) rec.map = false;
}

std::vector<uint32_t> ClueWaiters::take_ready(size_t max) {
    std::vector<uint32_t> out;
    while (!ready_.empty() && out.size() < max) {
        const uint32_t b = ready_.front();
        ready_.pop_front();
        if (ready_set_.erase(b)) out.push_back(b);  // not forgotten since
    }
    return out;
}

std::optional<ClueWaiters::Clock::time_point> ClueWaiters::next_retry() const {
    std::optional<Clock::time_point> t;
    for (const auto& [k, st] : keys_)
        if (st.requested && (!t || st.retry_at < *t)) t = st.retry_at;
    return t;
}

GuessResult guess_from_bytes(uint32_t base_id, std::span<const uint8_t> modl, const nlohmann::json& tpl) {
    GuessResult r;
    r.base_id = base_id;
    ex::NameClues clues;
    r.status = ex::read_guess_clues(modl, tpl, clues);
    if (r.status != ex::GuessRead::Ok) return r;
    r.guess = ex::guess_model_name(clues);
    // Only a shape guess of a worn piece changes with the rig's trait.
    if (r.guess.source == ex::GuessSource::Shape && clues.shape.external_rig) r.shape = clues.shape;
    return r;
}

ex::NameGuess with_rig_trait(const ex::ModelShape& shape, const std::string& trait) {
    ex::NameClues c;
    c.shape = shape;
    c.shape.rig_trait = trait;
    return ex::guess_model_name(c);
}

GuessResult run_guess_job(const GuessJob& job, const std::atomic<bool>& cancel) {
    GuessResult r;
    try {
        if (job.clues_only) {
            r.status = ex::GuessRead::Ok;
            r.clues = lookup_index_clues(job.base_id, &cancel);
        } else if (!job.tpl) {
            r.status = ex::GuessRead::Unsupported;
        } else {
            std::vector<uint8_t> bytes;
            r.status = ex::read_entry_for_guess(job.dat_path, job.entry, bytes, {}, &cancel);
            if (r.status == ex::GuessRead::Ok) {
                if (job.rig)
                    r.status = ex::read_guess_rig_trait(bytes, *job.tpl, r.rig_trait);
                else
                    r = guess_from_bytes(job.base_id, bytes, *job.tpl);
            }
            // The index may know a model whose bytes the reader would not take (too large,
            // say), so it is asked whatever the read came to -- unless it was cancelled.
            if (!job.rig && r.status != ex::GuessRead::Cancelled && !cancel.load(std::memory_order_relaxed))
                r.clues = lookup_index_clues(job.base_id, &cancel);
        }
    } catch (...) {
        r = GuessResult{};
        r.status = ex::GuessRead::ReadFailed;
    }
    r.base_id = job.base_id;
    r.rig = job.rig;
    r.clues_only = job.clues_only;
    r.rig_file_id = job.rig_file_id;
    r.generation = job.generation;
    return r;
}

// ---- GuessWorker

GuessWorker::GuessWorker(Read read, Limits limits, Spawn spawn)
    : read_(std::move(read)), lim_(limits), spawn_(std::move(spawn)) {
    if (!spawn_) spawn_ = [](std::function<void()> f) { return std::thread(std::move(f)); };
}

GuessWorker::~GuessWorker() { shutdown(); }

void GuessWorker::set_notify(Notify notify) {
    std::lock_guard<std::mutex> lock(m_);
    notify_ = std::move(notify);
    posted_ = false;
    cv_.notify_all();  // results may be waiting for a target
}

bool GuessWorker::start_locked() {
    if (alive_) return true;
    if (thread_.joinable()) thread_.join();  // a thread that ended: it set alive_ = false and let go of the lock
    thread_ = spawn_([this] { run(); });
    alive_ = true;
    return true;
}

bool GuessWorker::submit(GuessJob job, std::vector<GuessJob>& dropped) {
    std::lock_guard<std::mutex> lock(m_);
    if (!accepting_) return false;
    try {
        jobs_.push_back(std::move(job));
    } catch (...) {
        return false;
    }
    try {
        start_locked();
    } catch (...) {
        jobs_.pop_back();  // roll back: nothing was queued, and no thread runs
        return false;
    }
    while (jobs_.size() > lim_.max_jobs) {
        dropped.push_back(std::move(jobs_.front()));
        jobs_.pop_front();
    }
    cv_.notify_one();
    return true;
}

void GuessWorker::invalidate(uint64_t generation) {
    std::lock_guard<std::mutex> lock(m_);
    generation_ = generation;
    jobs_.clear();
    results_.clear();
    posted_ = false;
    cv_.notify_all();
}

std::vector<GuessResult> GuessWorker::take() {
    std::vector<GuessResult> out;
    {
        std::lock_guard<std::mutex> lock(m_);
        out.swap(results_);
        posted_ = false;
    }
    cv_.notify_all();  // a thread paused at the results cap goes on
    return out;
}

void GuessWorker::shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_);
        accepting_ = false;
        stop_ = true;
        jobs_.clear();
        results_.clear();
        notify_ = nullptr;
        posted_ = false;
        cancel_.store(true);
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool GuessWorker::thread_alive() const {
    std::lock_guard<std::mutex> lock(m_);
    return alive_;
}

size_t GuessWorker::queued() const {
    std::lock_guard<std::mutex> lock(m_);
    return jobs_.size();
}

void GuessWorker::run() {
    try {
        for (;;) {
            GuessJob job;
            {
                std::unique_lock<std::mutex> lock(m_);
                for (;;) {
                    if (stop_) {
                        alive_ = false;
                        return;
                    }
                    if (!results_.empty() && !posted_ && notify_) posted_ = notify_();
                    const bool undelivered = !results_.empty() && !posted_;
                    if (results_.size() >= lim_.max_results) {
                        // Wait for take(); retry a failed post meanwhile.
                        if (undelivered)
                            cv_.wait_for(lock, lim_.retry);
                        else
                            cv_.wait(lock);
                        continue;
                    }
                    if (!jobs_.empty()) break;
                    if (undelivered)
                        cv_.wait_for(lock, lim_.retry);
                    else
                        cv_.wait(lock);
                }
                job = std::move(jobs_.back());
                jobs_.pop_back();
            }
            GuessResult r;
            try {
                r = read_(job, cancel_);
            } catch (...) {
                r = GuessResult{};
                r.base_id = job.base_id;
                r.rig = job.rig;
                r.clues_only = job.clues_only;
                r.rig_file_id = job.rig_file_id;
                r.status = ex::GuessRead::ReadFailed;
            }
            r.generation = job.generation;
            if (before_publish) before_publish();
            std::lock_guard<std::mutex> lock(m_);
            if (stop_) {
                alive_ = false;
                return;
            }
            if (job.generation != generation_) continue;  // another archive or template since
            results_.push_back(std::move(r));
            if (!posted_ && notify_) posted_ = notify_();
        }
    } catch (...) {
        // Nothing may leave the thread. It ends; the next submit() starts another.
        std::lock_guard<std::mutex> lock(m_);
        alive_ = false;
    }
}

// ---- GuessStore

const GuessStore::Entry* GuessStore::find(uint32_t base_id) const {
    auto it = entries_.find(base_id);
    return it == entries_.end() ? nullptr : &it->second;
}

void GuessStore::drop(uint32_t base_id) {
    entries_.erase(base_id);
    clue_waiters_.forget(base_id);
}

void GuessStore::keep_pending(uint32_t base_id, Entry& e, const ResolvedClues& rc,
                              std::shared_ptr<const PendingClues> p) {
    // Kept only while registered with what it waits for: an entry nothing will wake
    // stays as it is shown now.
    if (rc.pending && clue_waiters_.wait(base_id, rc.wanted, rc.waiting_for_map)) {
        e.pending = std::move(p);
    } else {
        e.pending.reset();
        clue_waiters_.forget(base_id);
    }
}

void GuessStore::store(uint32_t base_id, Entry e) {
    clue_waiters_.forget(base_id);
    e.seq = ++seq_;
    entries_[base_id] = std::move(e);
    order_.emplace_back(base_id, seq_);
    while (entries_.size() > max_entries_ && !order_.empty()) {
        const auto [id, seq] = order_.front();
        order_.pop_front();
        auto it = entries_.find(id);
        if (it != entries_.end() && it->second.seq == seq) drop(id);
    }
    // Stale order records (an entry stored again later) stay until they reach the
    // front; keep the deque from growing past a few times the cap.
    if (order_.size() > 4 * max_entries_ + 16) {
        std::deque<std::pair<uint32_t, uint64_t>> live;
        for (const auto& rec : order_) {
            auto it = entries_.find(rec.first);
            if (it != entries_.end() && it->second.seq == rec.second) live.push_back(rec);
        }
        order_.swap(live);
    }
}

void GuessStore::mark_queued(uint32_t base_id) { store(base_id, Entry{}); }

void GuessStore::forget(uint32_t base_id) {
    auto it = entries_.find(base_id);
    if (it != entries_.end() && !it->second.done) drop(base_id);
}

namespace {
bool clue_tier(ex::GuessSource s) {
    return s == ex::GuessSource::Sibling || s == ex::GuessSource::LabelAndSibling || s == ex::GuessSource::MapUsage;
}
} // namespace

bool GuessStore::finish(const GuessResult& r, const std::function<void(uint32_t rig)>& want_rig,
                        const Resolve& resolve) {
    auto it = entries_.find(r.base_id);
    if (it == entries_.end() || it->second.done) return false;  // forgotten, evicted, or the selection has it
    Entry& e = it->second;
    e.done = true;  // a failed read is not tried again
    e.pending.reset();
    // The file's own guess, with its rig's trait when that is known.
    ex::NameGuess g = r.status == ex::GuessRead::Ok ? r.guess : ex::NameGuess{};
    const uint32_t rig = r.status == ex::GuessRead::Ok ? r.shape.external_rig : 0;
    const std::string* trait = rig ? rig_trait(rig) : nullptr;
    if (trait) g = with_rig_trait(r.shape, *trait);
    // Then the index's clues around it; kept while a name they need is on its way.
    ex::NameGuess shown = g;
    if (r.clues.asked && resolve) {
        const ResolvedClues rc = resolve(r.clues);
        shown = apply_index_clues(g, rc);
        std::shared_ptr<const PendingClues> p;
        if (rc.pending) {
            ex::NameGuess file = g;
            file.reason.clear();
            p = std::make_shared<const PendingClues>(PendingClues{r.clues, std::move(file)});
        }
        keep_pending(r.base_id, e, rc, std::move(p));
    }
    bool wait = false;
    if (rig && !trait && !clue_tier(shown.source) && waiter_count_ < max_waiters_) {
        waiters_[rig].push_back({r.base_id, e.seq, r.shape});
        ++waiter_count_;
        wait = true;
    }
    e.source = shown.source;
    e.text = std::move(shown.text);
    // Last: queueing the rig can drop queued rows from the store (and `e` with them).
    if (wait && want_rig) want_rig(rig);
    return true;
}

bool GuessStore::select(const GuessResult& r, const std::function<void(uint32_t rig)>& want_rig,
                        const Resolve& resolve) {
    if (r.status != ex::GuessRead::Ok && !r.clues.asked) return false;
    std::string before;
    if (const Entry* e = find(r.base_id)) {
        if (e->done && r.shape.external_rig && !rig_trait(r.shape.external_rig)) {
            // The row stays, but its rig is still wanted: its job may have been dropped
            // from the queue (want_rig does nothing when the read is known or on its way).
            if (want_rig) want_rig(r.shape.external_rig);
            return false;
        }
        before = e->text;
    }
    store(r.base_id, Entry{});
    uint32_t wanted = 0;
    finish(r, [&](uint32_t rig) { wanted = rig; }, resolve);
    const Entry* now = find(r.base_id);
    const bool changed = !now || now->text != before;
    if (wanted && want_rig) want_rig(wanted);  // last, as in finish()
    return changed;
}

bool GuessStore::retry_pending(uint32_t base_id, const Resolve& resolve) {
    auto it = entries_.find(base_id);
    if (it == entries_.end() || !it->second.done || !it->second.pending || !resolve) return false;
    const std::shared_ptr<const PendingClues> p = it->second.pending;
    const ResolvedClues rc = resolve(p->clues);
    ex::NameGuess shown = apply_index_clues(p->file_guess, rc);
    Entry& e = it->second;
    keep_pending(base_id, e, rc, p);
    const bool changed = shown.text != e.text;
    e.source = shown.source;
    e.text = std::move(shown.text);
    return changed;
}

size_t GuessStore::resolve_ready(const Resolve& resolve, size_t max, std::vector<uint32_t>* changed_ids) {
    size_t changed = 0;
    for (uint32_t b : clue_waiters_.take_ready(max)) {
        auto it = entries_.find(b);
        if (it == entries_.end() || !it->second.done || !it->second.pending) {
            clue_waiters_.forget(b);
            continue;
        }
        if (retry_pending(b, resolve)) {
            ++changed;
            if (changed_ids) changed_ids->push_back(b);
        }
    }
    return changed;
}

size_t GuessStore::pending() const {
    size_t n = 0;
    for (const auto& [id, e] : entries_) n += e.pending != nullptr;
    return n;
}

size_t GuessStore::rig_done(uint32_t rig, const std::string& trait, std::vector<uint32_t>* changed_ids) {
    rigs_pending_.erase(rig);
    if (rig_traits_.size() >= max_rigs_) rig_traits_.clear();
    rig_traits_[rig] = trait;
    auto w = waiters_.find(rig);
    if (w == waiters_.end()) return 0;
    size_t changed = 0;
    for (const Waiter& x : w->second) {
        auto it = entries_.find(x.base_id);
        if (it == entries_.end() || it->second.seq != x.seq) continue;  // evicted or replaced since
        ex::NameGuess g = with_rig_trait(x.shape, trait);
        if (Entry& e = it->second; e.pending) {
            // The clues still pending rank against the guess with the trait from now on.
            g.reason.clear();
            e.pending = std::make_shared<const PendingClues>(PendingClues{e.pending->clues, g});
        }
        if (clue_tier(it->second.source)) continue;  // a sibling or map guess outranks the shape
        if (g.text != it->second.text) {
            ++changed;
            if (changed_ids) changed_ids->push_back(x.base_id);
        }
        it->second.source = g.source;
        it->second.text = std::move(g.text);
    }
    waiter_count_ -= w->second.size();
    waiters_.erase(w);
    return changed;
}

const std::string* GuessStore::rig_trait(uint32_t rig) const {
    auto it = rig_traits_.find(rig);
    return it == rig_traits_.end() ? nullptr : &it->second;
}

void GuessStore::set_rig_pending(uint32_t rig, bool pending) {
    if (pending)
        rigs_pending_.insert(rig);
    else
        rigs_pending_.erase(rig);
}

void GuessStore::clear() {
    clue_waiters_.clear();
    entries_.clear();
    order_.clear();
    waiters_.clear();
    waiter_count_ = 0;
    rig_traits_.clear();
    rigs_pending_.clear();
}

} // namespace castlemist::ui::guess
