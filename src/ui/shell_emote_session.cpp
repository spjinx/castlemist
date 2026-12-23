/// @file
/// @brief The worker behind a click on an emote's variant
///        (castlemist/ui/shell_emote_play.h, EmotePlaySession).
///
/// Threads. The public calls run on the UI thread: they bump a generation and leave one
/// click for the worker, the newest. The worker owns the archive source and the
/// resolver with its caches. A race body takes seconds and cannot be interrupted, so it
/// is composed on a third thread, one at a time: the worker stops waiting for it as soon
/// as a newer click comes, and the body is there for the next click that asks for it.
///
/// Both threads are detached and hold the shared state themselves, so closing the session
/// never waits for a body. g_live counts them for shutdown_tail (application.cpp), which
/// ends the process without static teardown when one outlasts its wait.

#include "castlemist/ui/shell_emote_play.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace castlemist::ui::shell {

namespace {

std::atomic<int> g_live{0};

/// Runs @p body on a detached thread, counted until everything it holds is let go of.
template <class F>
void start_worker(F body) {
    ++g_live;
    try {
        std::thread([body = std::move(body)]() mutable {
            {
                F mine = std::move(body);
                try {
                    mine();
                } catch (...) {  // nothing may leave a detached thread
                }
            }
            --g_live;
        }).detach();
    } catch (...) {
        --g_live;
        throw;
    }
}

} // namespace

bool emote_wait_workers(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (g_live.load() > 0) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

struct EmotePlaySession::Impl : std::enable_shared_from_this<EmotePlaySession::Impl> {
    Env env;
    EmotePlayState state;  // UI thread
    bool dead = false;     // UI thread

    std::atomic<uint64_t> gen{0};  ///< the newest click, stop or release

    std::mutex m;  ///< guards everything down to `epoch`
    std::condition_variable cv;
    std::optional<std::pair<uint64_t, EmoteAsk>> next;  ///< the newest click, not yet taken
    bool free_all = false;                              ///< release(): let go before the next click
    bool started = false, running = false, stopping = false;
    std::string building;                 ///< the race body under way, "" = none
    std::string built_race;               ///< the one done last, not yet taken
    std::shared_ptr<ModelPreview> built;  ///< null: it failed
    uint64_t epoch = 0;                   ///< release() starts a new one: older bodies are dropped

    // Worker-owned.
    std::shared_ptr<EmoteSource> source;
    std::unique_ptr<EmoteResolver> resolver;

    void changed() {
        ++state.serial;
        if (env.changed) env.changed();
    }
    void post(uint64_t g, std::function<void(EmotePlayState&)> update) {
        std::lock_guard<std::mutex> lock(m);  // once the session is gone nothing is posted
        if (!env.post || stopping) return;
        env.post([self = shared_from_this(), g, update = std::move(update)] {
            if (self->dead || self->gen.load() != g) return;
            update(self->state);
            self->changed();
        });
    }

    std::shared_ptr<ModelPreview> race_body(const std::string& race, const EmoteResolver::Cancelled& cancelled) {
        std::unique_lock<std::mutex> lock(m);
        for (bool asked = false;;) {
            if (stopping || cancelled()) return nullptr;
            if (building.empty()) {
                if (built_race == race && (built || asked)) {
                    built_race.clear();
                    return std::exchange(built, nullptr);
                }
                built_race.clear();
                built.reset();
                start_worker([self = shared_from_this(), race, src = source, mine = epoch] {
                    std::shared_ptr<ModelPreview> b;
                    try {
                        b = src->race_body(race);
                    } catch (...) {
                    }
                    std::lock_guard<std::mutex> done(self->m);
                    self->building.clear();
                    if (mine == self->epoch && !self->stopping) {
                        self->built_race = race;
                        self->built = std::move(b);
                    }
                    self->cv.notify_all();
                });
                building = race;  // it needs the lock held here to say it is done
                asked = true;
            }
            cv.wait(lock, [&] { return building.empty() || stopping || cancelled(); });
        }
    }

    EmotePlay resolve(uint64_t g, const EmoteAsk& ask) {
        try {
            if (!source && env.open) source = env.open();
            if (!source) {
                EmotePlay none;
                none.why = EmoteWhy::NoFile;
                none.message = "Open Gw2.dat and load the struct template first: the models are read with both.";
                return none;
            }
            if (!resolver)
                resolver = std::make_unique<EmoteResolver>(
                    source, [this](const std::string& race, const EmoteResolver::Cancelled& c) { return race_body(race, c); });
            return resolver->resolve(
                ask, [this, g] { return gen.load() != g; },
                [this, g](const std::string& s) { post(g, [s](EmotePlayState& st) { st.status = s; }); });
        } catch (...) {
            EmotePlay bad;
            bad.why = EmoteWhy::ClipFailed;
            bad.message = "Something went wrong while loading this, so it cannot play.";
            return bad;
        }
    }

    void run() {
        for (;;) {
            std::optional<std::pair<uint64_t, EmoteAsk>> job;
            bool drop = false;
            {
                std::unique_lock<std::mutex> lock(m);
                running = false;
                cv.notify_all();
                cv.wait(lock, [this] { return stopping || next || free_all; });
                if (stopping) return;
                running = true;
                drop = std::exchange(free_all, false);
                job = std::exchange(next, std::nullopt);
            }
            if (drop) {
                resolver.reset();
                source.reset();
            }
            if (!job) continue;
            auto play = std::make_shared<const EmotePlay>(resolve(job->first, job->second));
            if (play->why == EmoteWhy::Cancelled) continue;
            post(job->first, [play](EmotePlayState& st) {
                st.busy = false;
                st.status.clear();
                st.play = play;
            });
        }
    }
    bool quiet() const { return !running && !next && !free_all && building.empty(); }
};

EmotePlaySession::EmotePlaySession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

EmotePlaySession::~EmotePlaySession() {
    impl_->dead = true;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        ++impl_->gen;
        impl_->stopping = true;
        impl_->next.reset();
    }
    impl_->cv.notify_all();
}

const EmotePlayState& EmotePlaySession::state() const { return impl_->state; }

void EmotePlaySession::play(const EmoteAsk& ask) {
    Impl& i = *impl_;
    {
        std::lock_guard<std::mutex> lock(i.m);
        const uint64_t g = ++i.gen;
        i.next.emplace(g, ask);  // one not yet taken is replaced
        if (!i.started) start_worker([self = impl_] { self->run(); });
        i.started = true;
    }
    i.cv.notify_all();
    i.state.busy = true;
    i.state.status = "Loading...";
    i.state.play.reset();
    i.changed();
}

void EmotePlaySession::stop() {
    Impl& i = *impl_;
    {
        std::lock_guard<std::mutex> lock(i.m);
        ++i.gen;
        i.next.reset();
    }
    i.cv.notify_all();
    if (!i.state.busy && !i.state.play) return;
    i.state.busy = false;
    i.state.status.clear();
    i.state.play.reset();
    i.changed();
}

void EmotePlaySession::release() {
    Impl& i = *impl_;
    {
        std::lock_guard<std::mutex> lock(i.m);
        i.free_all = i.started;
        ++i.epoch;
        i.built.reset();
        i.built_race.clear();
    }
    stop();
}

bool EmotePlaySession::idle() const {
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->quiet();
}

void EmotePlaySession::drain() {
    std::unique_lock<std::mutex> lock(impl_->m);
    impl_->cv.wait(lock, [this] { return impl_->quiet(); });
}

} // namespace castlemist::ui::shell
