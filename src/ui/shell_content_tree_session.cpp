/// @file
/// @brief The object tree's session and its reach into the open archive
///        (castlemist/ui/shell_content_tree.h).
///
/// Threads as in the portal viewer's session (shell_portal_session.cpp): the public calls run
/// on the UI thread and queue jobs; the worker posts closures back through Env::post. The
/// state is only touched on the UI thread; the store and the views never change once made.

#include "castlemist/ui/shell_content_tree.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "detail/app_state.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {

namespace cs = castlemist::cschema;

struct ContentTreeSession::Impl : std::enable_shared_from_this<ContentTreeSession::Impl> {
    Env env;
    ContentTreeState state;  // UI thread
    TreeFilter filter;       // UI thread: the newest one
    bool dead = false;       // UI thread
    std::atomic<uint64_t> filter_gen{0};
    std::atomic<bool> canceled{false}, ended{false};

    std::thread thread;
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::function<void()>> jobs;
    bool stop = false;

    // The worker's: what read_fields() reads from, and the packs it read last.
    std::shared_ptr<ContentTreeSource> source;
    std::unique_ptr<castlemist::cmap::GameTexts> texts;
    std::deque<std::pair<uint32_t, std::shared_ptr<const castlemist::cntc::Pack>>> packs;
    std::atomic<uint64_t> fields_gen{0};
    std::shared_ptr<const castlemist::cntc::Pack> pack(uint32_t file_id) {
        for (const auto& [id, p] : packs)
            if (id == file_id) return p;
        auto got = castlemist::cntc::parse_pack(source->read_pack(file_id), 0, file_id);
        auto p = got ? std::make_shared<const castlemist::cntc::Pack>(std::move(*got)) : nullptr;
        packs.emplace_front(file_id, p);
        if (packs.size() > 2) packs.pop_back();   // the object's own and the one with the tooltips' words
        return p;
    }

    void loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [&] { return stop || !jobs.empty(); });
                if (stop) break;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            job();
        }
        ended = true;
    }
    void queue(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> l(m);
            jobs.push_back(std::move(job));
        }
        cv.notify_one();
    }
    /// Runs @p f on the UI thread while the session lives.
    void post(std::function<void(Impl&)> f) {
        std::weak_ptr<Impl> weak = weak_from_this();
        env.post([weak, f = std::move(f)] {
            const auto self = weak.lock();
            if (!self || self->dead) return;
            f(*self);
            self->tell();
        });
    }
    void tell() {
        ++state.serial;
        if (env.changed) env.changed();
    }
    void run_filter() {  // UI thread, with a store
        const uint64_t g = ++filter_gen;
        state.filtering = true;
        queue([this, g, store = state.store, f = filter] {
            std::shared_ptr<const TreeView> view;
            std::string error;
            try {
                view = filter_content_tree(*store, f, [this, g] { return canceled || filter_gen != g; });
            } catch (const std::exception& e) {
                error = std::string("the filter failed: ") + e.what();
            }
            if (!view && error.empty()) return;  // a newer one follows
            post([g, view, error](Impl& i) {
                if (i.filter_gen != g) return;
                i.state.filtering = false;
                i.state.error = error;
                if (view) i.state.view = view;
            });
        });
    }
};

ContentTreeSession::ContentTreeSession(Env env) : impl_(std::make_shared<Impl>()) {
    impl_->env = std::move(env);
    impl_->thread = std::thread([self = impl_] { self->loop(); });
}

ContentTreeSession::~ContentTreeSession() {
    cancel();
    if (impl_->thread.joinable()) impl_->thread.join();
}

void ContentTreeSession::cancel() {
    impl_->dead = true;
    impl_->canceled = true;
    impl_->state = {};
    std::deque<std::function<void()>> dropped;
    {
        std::lock_guard<std::mutex> l(impl_->m);
        impl_->stop = true;
        dropped.swap(impl_->jobs);
    }
    impl_->cv.notify_all();
}

bool ContentTreeSession::finished() const { return impl_->ended; }

const ContentTreeState& ContentTreeSession::state() const { return impl_->state; }

void ContentTreeSession::load(std::unique_ptr<ContentTreeSource> source) {
    ContentTreeState& s = impl_->state;
    if (s.store && !s.error.empty() && !s.filtering) {   // the filter failed, not the load: try that again
        s.error.clear();
        impl_->run_filter();
        impl_->tell();
        return;
    }
    if (s.loading || s.store) return;
    if (!source) {
        s.error = "Open a Gw2.dat first.";
        impl_->tell();
        return;
    }
    s.loading = true;
    s.error.clear();
    s.packs_done = 0;
    s.packs_total = source->packs();
    Impl* raw = impl_.get();
    impl_->queue([raw, src = std::shared_ptr<ContentTreeSource>(std::move(source))] {
        const auto t0 = std::chrono::steady_clock::now();
        cs::ContentStoreLoad got;
        raw->source = src;
        raw->texts = std::make_unique<castlemist::cmap::GameTexts>(src->texts);
        raw->packs.clear();
        try {
            got = cs::load_content_objects([&](uint32_t file_id) { return src->read_pack(file_id); },
                                           [raw](size_t done) { raw->post([done](Impl& i) { i.state.packs_done = done; }); },
                                           [raw] { return raw->canceled.load(); });
        } catch (const std::exception& e) {
            got.store.reset();
            got.error = std::string("The content database did not read: ") + e.what();
        }
        if (raw->canceled) return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        raw->post([got, ms](Impl& i) {
            i.state.loading = false;
            i.state.load_ms = ms;
            i.state.error = got.error;
            i.state.store = got.store;
            if (got.store) i.run_filter();
        });
    });
    impl_->tell();
}

void ContentTreeSession::set_filter(const TreeFilter& filter) {
    if (filter == impl_->filter) return;
    impl_->filter = filter;
    if (impl_->state.store) impl_->run_filter();
    impl_->tell();
}

void ContentTreeSession::read_fields(uint32_t object) {
    const uint64_t g = ++impl_->fields_gen;
    if (!impl_->state.store) return;
    Impl* raw = impl_.get();
    impl_->queue([raw, g, object, store = impl_->state.store] {
        if (raw->canceled || raw->fields_gen != g || !raw->source) return;
        auto out = std::make_shared<TreeFields>();
        out->object = object;
        try {
            out->fields = content_tree_fields(*store, object, [raw](uint32_t f) { return raw->pack(f); }, *raw->texts);
        } catch (const std::exception&) {
            return;   // the archive is busy: the card stays as it is
        }
        raw->post([g, out](Impl& i) {
            if (i.fields_gen == g) i.state.fields = out;
        });
    });
}

// -------------------------------------------------------------- bridge --

namespace {

class DatSource final : public ContentTreeSource {
public:
    DatSource(std::string path, std::unordered_map<uint32_t, MftData> packs, size_t count)
        : path_(std::move(path)), packs_(std::move(packs)), count_(count) {}
    std::vector<uint8_t> read_pack(uint32_t file_id) override {
        const auto it = packs_.find(file_id);
        if (it == packs_.end()) return {};
        return castlemist::cmp::decode_entry(read_entry_bytes(path_, it->second), it->second.compression_flag != 0);
    }
    size_t packs() const override { return count_; }

private:
    std::string path_;
    std::unordered_map<uint32_t, MftData> packs_;
    size_t count_;
};

bool g_tree_view = false;

} // namespace

std::unique_ptr<ContentTreeSource> content_tree_dat_source() {
    if (!g_app || !g_app->dat_loaded) return nullptr;
    std::unordered_map<uint32_t, MftData> packs;
    for (uint32_t n = 0; n < 64; ++n) {
        const uint32_t file_id = cs::CONTENT_ROOT_FILE_ID + n;
        const uint32_t base = get_by_base_id(g_app->data_gw2, file_id);
        if (base != 0 && base <= g_app->data_gw2.mft_data_list.size())
            packs.emplace(file_id, g_app->data_gw2.mft_data_list[base - 1]);
    }
    const size_t count = g_app->index_loaded ? castlemist::db::query_base_ids("", "cntc", 0, false, false, 1000).size() : 0;
    auto source = std::make_unique<DatSource>(g_app->data_gw2.file_info.file_path, std::move(packs), count);
    source->texts = castlemist::cmap::text_source_of(g_app->data_gw2);
    return source;
}

bool content_tree_view() { return g_tree_view; }
void set_content_tree_view(bool on) { g_tree_view = on; }

bool content_entry_open() {
    return g_app && g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Content;
}

uint32_t content_root_base() {
    return g_app && g_app->dat_loaded ? get_by_base_id(g_app->data_gw2, cs::CONTENT_ROOT_FILE_ID) : 0;
}

std::string content_object_game_name(uint32_t type, uint32_t data_id) {
    if (!castlemist::cmap::named_kind(type)) return {};
    return content_name_copy(type, data_id).value_or(std::string());
}

} // namespace castlemist::ui::shell
