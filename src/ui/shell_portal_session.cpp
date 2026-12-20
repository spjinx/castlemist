/// @file
/// @brief The portal viewer's session and its reach into the classic pane
///        (castlemist/ui/shell_portal.h).
///
/// Threads as in the audio viewers' session (shell_audio_session.cpp): the public calls
/// run on the UI thread, bump a generation and queue a job; the worker posts closures
/// back through Env::post, dropped when the generation moved on. PortalState is only
/// touched on the UI thread. The map directory is not tied to an entry: once read it
/// stays for the session's life (the session is the viewer's, one per archive).

#include "castlemist/ui/shell_portal.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "detail/app_state.h"

#include "castlemist/ui/shell_bridge.h"

#include "castlemist/core/packfile.h"
#include "castlemist/db/index_db.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {

namespace fmt = castlemist::format;

struct PortalSession::Impl : std::enable_shared_from_this<PortalSession::Impl> {
    Env env;
    PortalState state;    // UI thread
    bool dead = false;    // UI thread
    bool maps_asked = false;
    std::atomic<uint64_t> gen{0};
    std::atomic<bool> canceled{false};
    std::atomic<bool> ended{false};

    std::thread thread;
    mutable std::mutex m;
    std::condition_variable cv, idle_cv;
    std::deque<std::function<void()>> jobs;
    bool stop = false, running = false;

    void start() {
        thread = std::thread([self = shared_from_this()] { self->loop(); });
    }
    void loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [&] { return stop || !jobs.empty(); });
                if (stop) {
                    ended = true;
                    return;
                }
                job = std::move(jobs.front());
                jobs.pop_front();
                running = true;
            }
            job();
            {
                std::lock_guard<std::mutex> l(m);
                running = false;
            }
            idle_cv.notify_all();
        }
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
        std::weak_ptr<Impl> weak = shared_from_this();
        env.post([weak, f = std::move(f)] {
            auto self = weak.lock();
            if (!self || self->dead) return;
            f(*self);
            ++self->state.serial;
            if (self->env.changed) self->env.changed();
        });
    }
};

PortalSession::PortalSession(Env env) : impl_(std::make_shared<Impl>()) {
    impl_->env = std::move(env);
    impl_->start();
}

PortalSession::~PortalSession() {
    cancel();
    if (impl_->thread.joinable()) impl_->thread.join();
}

void PortalSession::cancel() {
    impl_->dead = true;
    impl_->canceled = true;
    {
        std::lock_guard<std::mutex> l(impl_->m);
        impl_->stop = true;
        impl_->jobs.clear();
    }
    impl_->cv.notify_all();
}

bool PortalSession::finished() const { return impl_->ended; }

const PortalState& PortalSession::state() const { return impl_->state; }

void PortalSession::open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes) {
    const uint64_t g = ++impl_->gen;
    PortalState& s = impl_->state;
    s.base = base;
    s.loading = true;
    s.manifest.reset();
    ++s.serial;
    Impl* raw = impl_.get();
    impl_->queue([raw, g, base, bytes] {
        if (raw->gen != g) return;
        auto m = std::make_shared<fmt::PortalManifest>();
        try {
            *m = bytes ? fmt::read_portal_manifest(*bytes) : fmt::PortalManifest{.error = "no bytes"};
        } catch (const std::exception& e) {
            *m = fmt::PortalManifest{.error = std::string("the reader failed: ") + e.what()};
        }
        raw->post([g, base, m](Impl& i) {
            if (i.gen != g) return;
            i.state.base = base;
            i.state.loading = false;
            i.state.manifest = m;
        });
    });
}

void PortalSession::close() {
    ++impl_->gen;
    impl_->state.base = 0;
    impl_->state.loading = false;
    impl_->state.manifest.reset();
    ++impl_->state.serial;
}

void PortalSession::load_maps(std::unique_ptr<PortalSource> source) {
    PortalState& s = impl_->state;
    if (impl_->maps_asked) return;
    if (!source) {
        s.maps_error = "open the archive and its index first: the map list is read from the content database";
        ++s.serial;
        if (impl_->env.changed) impl_->env.changed();
        return;
    }
    impl_->maps_asked = true;
    s.maps_loading = true;
    s.maps_error.clear();
    s.maps_progress = "reading the content database…";
    ++s.serial;
    Impl* raw = impl_.get();
    auto src = std::shared_ptr<PortalSource>(std::move(source));
    impl_->queue([raw, src] {
        auto dir = std::make_shared<fmt::ContentMapDirectory>();
        std::string error;
        try {
            const bool ok = src->content_packs([&](const std::vector<uint8_t>& b) { dir->add_pack(b); },
                                               [raw](size_t done, size_t total) {
                                                   raw->post([done, total](Impl& i) {
                                                       i.state.maps_progress = "reading the content database: " +
                                                                               std::to_string(done) + " of " + std::to_string(total);
                                                   });
                                               },
                                               [raw] { return raw->canceled.load(); });
            if (raw->canceled) return;   // nothing is posted after cancel()
            dir->finish();
            if (!ok) error = "the content database did not read";
            else if (!dir->note().empty()) error = dir->note();
        } catch (const std::exception& e) {
            error = std::string("the content database did not read: ") + e.what();
        }
        raw->post([dir, error](Impl& i) {
            i.state.maps_loading = false;
            i.state.maps_progress.clear();
            i.state.maps_error = error;
            i.state.maps = dir;
            if (!error.empty()) i.maps_asked = false;   // the next ask reads again
        });
    });
}

uint32_t PortalSession::map_file(const fmt::ContentGuid& guid) const {
    if (!impl_->state.maps) return 0;
    const fmt::ContentMapRef* r = impl_->state.maps->find(guid);
    return r ? r->map_file_id : 0;
}

void PortalSession::drain() {
    std::unique_lock<std::mutex> l(impl_->m);
    impl_->idle_cv.wait(l, [&] { return impl_->jobs.empty() && !impl_->running; });
}

bool PortalSession::idle() const {
    std::lock_guard<std::mutex> l(impl_->m);
    return impl_->jobs.empty() && !impl_->running;
}

// ---------------------------------------------------------------- source --

namespace {

class DatPortalSource final : public PortalSource {
public:
    DatPortalSource(std::string path, std::vector<std::pair<uint32_t, MftData>> packs)
        : path_(std::move(path)), packs_(std::move(packs)) {}
    bool content_packs(const std::function<void(const std::vector<uint8_t>&)>& take,
                       const std::function<void(size_t, size_t)>& progress, const std::function<bool()>& stop) override {
        size_t done = 0, good = 0;
        for (const auto& [fid, e] : packs_) {
            if (stop && stop()) return false;
            const std::vector<uint8_t> raw = read_entry_bytes(path_, e);
            const std::vector<uint8_t> bytes = castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
            if (!bytes.empty()) {
                take(bytes);
                ++good;
            }
            if (progress) progress(++done, packs_.size());
        }
        return good > 0;
    }

private:
    std::string path_;
    std::vector<std::pair<uint32_t, MftData>> packs_;
};

bool g_content_xml = false;

} // namespace

std::unique_ptr<PortalSource> portal_dat_source() {
    if (!g_app || !g_app->dat_loaded || !g_app->index_loaded) return nullptr;
    std::vector<std::pair<uint32_t, MftData>> packs;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= g_app->data_gw2.mft_data_list.size()) continue;
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, b);
        packs.emplace_back(fids.empty() ? UINT32_MAX : *std::min_element(fids.begin(), fids.end()),
                           g_app->data_gw2.mft_data_list[b - 1]);
    }
    if (packs.empty()) return nullptr;
    // The shared fileRefs table is the first pack's that has one, in file id order.
    std::stable_sort(packs.begin(), packs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return std::make_unique<DatPortalSource>(g_app->data_gw2.file_info.file_path, std::move(packs));
}

// ---------------------------------------------------------------- bridge --

bool portal_entry_kind() {
    return g_app && g_app->has_loaded_entry && castlemist::core::is_packfile(g_app->current_entry().decompressed, "prlt");
}

PortalEntry portal_entry() {
    PortalEntry e;
    if (!portal_entry_kind()) return e;
    e.ok = true;
    e.base = g_app->loose_path.empty() ? g_app->current_mft_index + 1 : 0;
    e.bytes = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
    e.dat_path = g_app->data_gw2.file_info.file_path;
    return e;
}

ContentEntry content_entry() {
    ContentEntry e;
    if (!g_app || !g_app->has_loaded_entry || !castlemist::core::is_packfile(g_app->current_entry().decompressed, "cntc"))
        return e;
    e.ok = true;
    e.base = g_app->loose_path.empty() ? g_app->current_mft_index + 1 : 0;
    if (e.base && g_app->dat_loaded) {
        const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, e.base);
        if (!fids.empty()) e.file_id = *std::min_element(fids.begin(), fids.end());
    }
    // The classic pane owns the entry as plain vectors, so the workers get one copy per
    // entry: made the first time (the XML view or Save XML asks), then shared by both
    // while either holds it. The key is the extraction that filled the entry.
    struct Cache {
        uint64_t extraction = 0, archive = 0;
        uint32_t base = 0;
        const void* data = nullptr;
        size_t size = 0;
        const void* objects = nullptr;
        size_t count = 0;
        std::weak_ptr<const std::vector<uint8_t>> bytes;
        std::weak_ptr<const std::vector<::ContentObject>> list;
    };
    static Cache cache;
    const auto& d = g_app->current_entry().decompressed;
    const auto& objs = g_app->current_entry().content_objects;
    Cache key;
    key.extraction = g_app->preview_request.generation;
    key.archive = archive_generation();
    key.base = e.base;
    key.data = d.data(), key.size = d.size();
    key.objects = objs.data(), key.count = objs.size();
    const bool same = cache.extraction == key.extraction && cache.archive == key.archive && cache.base == key.base &&
                      cache.data == key.data && cache.size == key.size && cache.objects == key.objects &&
                      cache.count == key.count;
    if (same) {
        e.bytes = cache.bytes.lock();
        e.objects = cache.list.lock();
    }
    if (!e.bytes || !e.objects) {
        e.bytes = std::make_shared<const std::vector<uint8_t>>(d);
        e.objects = std::make_shared<const std::vector<::ContentObject>>(objs);
        key.bytes = e.bytes;
        key.list = e.objects;
        cache = std::move(key);
    }
    return e;
}

bool content_xml_view() { return g_content_xml; }
void set_content_xml_view(bool on) { g_content_xml = on; }

} // namespace castlemist::ui::shell
