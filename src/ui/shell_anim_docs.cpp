/// @file
/// @brief The animation document cards' session (one worker thread) and their reach
///        into the classic preview pane (castlemist/ui/shell_anim_docs.h).

#include "castlemist/ui/shell_anim_docs.h"

#include "detail/app_state.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "castlemist/core/packfile.h"
#include "castlemist/format/struct_template.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;

std::atomic<bool> g_sequences_3d{false};

} // namespace

// --------------------------------------------------------------- session --

struct AnimDocsSession::Impl : std::enable_shared_from_this<AnimDocsSession::Impl> {
    Env env;
    AnimDocsState state;  // UI thread
    bool dead = false;    // UI thread

    std::atomic<uint64_t> gen{0};
    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<std::function<void()>> jobs;
    bool stop = false;
    bool running = false;

    void submit(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(m);
            jobs.push_back(std::move(job));
            if (!thread.joinable()) thread = std::thread([this] { run(); });
        }
        cv.notify_one();
    }

    void run() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(m);
                running = false;
                if (jobs.empty()) idle_cv.notify_all();
                cv.wait(lock, [this] { return stop || !jobs.empty(); });
                if (stop) return;
                job = std::move(jobs.front());
                jobs.pop_front();
                running = true;
            }
            try {
                job();
            } catch (const std::exception&) {
                // A job that throws has posted nothing; the next one starts clean.
            }
        }
    }

    void post(uint64_t g, std::function<void(AnimDocsState&)> update) {
        if (!env.post) return;
        env.post([self = shared_from_this(), g, update = std::move(update)] {
            if (self->dead || self->gen.load() != g) return;
            update(self->state);
            ++self->state.serial;
            if (self->env.changed) self->env.changed();
        });
    }

    void read(uint64_t g, int kind, std::shared_ptr<const std::vector<uint8_t>> bytes) {
        if (gen.load() != g) return;
        // The template of this moment: one loaded since the last read replaces it.
        const std::shared_ptr<const nlohmann::json> tpl = kind != 3 && env.tpl ? env.tpl() : nullptr;
        if (kind != 3 && !tpl) {
            post(g, [](AnimDocsState& s) {
                s.loading = false;
                s.error = "The struct template is not loaded, so this file cannot be read.";
            });
            return;
        }
        if (kind == 1) {
            auto doc = std::make_shared<ex::AnimSequencesDoc>(ex::read_anim_sequences(*bytes, *tpl));
            post(g, [doc, tpl](AnimDocsState& s) {
                s.loading = false;
                s.error = doc->ok ? std::string() : doc->error;
                s.sequences = doc;
                s.tpl = tpl;
            });
        } else if (kind == 2) {
            auto doc = std::make_shared<ex::EmotesDoc>(ex::read_emotes(*bytes, *tpl));
            post(g, [doc, tpl](AnimDocsState& s) {
                s.loading = false;
                s.error = doc->ok ? std::string() : doc->error;
                s.emotes = doc;
                s.tpl = tpl;
            });
        } else {
            auto doc = std::make_shared<ex::BoneScaleDoc>(ex::read_bone_scales(*bytes));
            post(g, [doc](AnimDocsState& s) {
                s.loading = false;
                s.error = doc->ok ? std::string() : doc->error;
                s.bones = doc;
            });
        }
    }
};

AnimDocsSession::AnimDocsSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

AnimDocsSession::~AnimDocsSession() {
    impl_->dead = true;
    ++impl_->gen;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stop = true;
    }
    impl_->cv.notify_all();
    if (impl_->thread.joinable()) impl_->thread.join();
}

const AnimDocsState& AnimDocsSession::state() const { return impl_->state; }

void AnimDocsSession::open(int kind, uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, uint64_t doc) {
    Impl& i = *impl_;
    const uint64_t g = ++i.gen;
    const uint64_t serial = i.state.serial;
    i.state = AnimDocsState{};
    i.state.serial = serial + 1;
    i.state.kind = kind;
    i.state.base = base;
    i.state.doc = doc;
    if (kind < 1 || kind > 3 || !bytes) {
        i.state.kind = 0;
        if (i.env.changed) i.env.changed();
        return;
    }
    i.state.loading = true;
    if (i.env.changed) i.env.changed();
    i.submit([impl = impl_, g, kind, bytes = std::move(bytes)] { impl->read(g, kind, bytes); });
}

void AnimDocsSession::close() {
    Impl& i = *impl_;
    if (i.state.kind == 0) return;
    ++i.gen;
    const uint64_t serial = i.state.serial;
    i.state = AnimDocsState{};
    i.state.serial = serial + 1;
    if (i.env.changed) i.env.changed();
}

void AnimDocsSession::drain() {
    Impl& i = *impl_;
    std::unique_lock<std::mutex> lock(i.m);
    i.idle_cv.wait(lock, [&i] { return i.jobs.empty() && !i.running; });
}

bool AnimDocsSession::idle() const {
    Impl& i = *impl_;
    std::lock_guard<std::mutex> lock(i.m);
    return i.jobs.empty() && !i.running;
}

AnimDocsSession::Env anim_docs_session_env() {
    AnimDocsSession::Env env;
    env.tpl = [] { return castlemist::tpl::get_or_auto_load(); };
    return env;
}

// ---------------------------------------------------------------- bridge --

int anim_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return 0;
    const std::vector<uint8_t>& b = g_app->current_entry().decompressed;
    if (castlemist::core::is_packfile(b, "anic"))
        return castlemist::core::has_chunk(b, "seqn") && !g_sequences_3d.load() ? 1 : 0;
    if (castlemist::core::is_packfile(b, "emoc")) return 2;
    if (castlemist::core::is_packfile(b, "bone")) return 3;
    return 0;
}

AnimDocEntry anim_doc_entry() {
    AnimDocEntry e;
    e.kind = anim_doc_kind();
    if (!e.kind) return e;
    e.base = g_app->current_mft_index + 1;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.tpl = castlemist::tpl::get();
    e.dat_path = g_app->data_gw2.file_info.file_path;
    return e;
}

bool anim_doc_is_open(const AnimDocsState& s, const AnimDocEntry& e, uint64_t doc) {
    if (!e.kind || s.kind != e.kind || s.base != e.base || s.doc != doc) return false;
    if (s.loading) return true;
    return s.error.empty() && (s.kind == 3 || !e.tpl || s.tpl == e.tpl);
}

void set_anim_sequences_3d(bool on) { g_sequences_3d.store(on); }
bool anim_sequences_3d() { return g_sequences_3d.load(); }

} // namespace castlemist::ui::shell
