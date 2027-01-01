/// @file
/// @brief The Game Content viewer's session and its reach into the classic side
///        (castlemist/ui/shell_content.h).
///
/// Threads: every public call runs on the UI thread. The reader takes the packs off the
/// archive and posts a new ContentDb snapshot after the first pack, after the root pack
/// and at the end; the lister runs one list at a time over the snapshot it was given, and
/// the texter reads the texts of the object on show. A list is dropped when a later one
/// was asked for. ContentState is touched on the UI
/// thread only.

#include "castlemist/ui/shell_content.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "detail/app_state.h"

#include "castlemist/db/index_db.h"
#include "castlemist/extract/content_names.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_names.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::ui::shell {

namespace cs = castlemist::cschema;
namespace cntc = castlemist::cntc;
namespace cmap = castlemist::cmap;

namespace {

constexpr size_t kTextsKept = 20'000;   // more than that: only the last object's stay

/// One thread that runs its jobs in order.
class Worker {
public:
    Worker() : thread_([this] { loop(); }) {}
    ~Worker() {
        stop();
        if (thread_.joinable()) thread_.join();
    }
    void queue(std::function<void()> job, bool replace) {
        {
            std::lock_guard<std::mutex> l(m_);
            if (replace) jobs_.clear();
            jobs_.push_back(std::move(job));
        }
        cv_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            stop_ = true;
            jobs_.clear();
        }
        cv_.notify_all();
    }
    bool ended() const { return ended_; }
    bool idle() const {
        std::lock_guard<std::mutex> l(m_);
        return jobs_.empty() && !running_;
    }
    void drain() {
        std::unique_lock<std::mutex> l(m_);
        idle_cv_.wait(l, [&] { return jobs_.empty() && !running_; });
    }

private:
    void loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return stop_ || !jobs_.empty(); });
                if (stop_) break;
                job = std::move(jobs_.front());
                jobs_.pop_front();
                running_ = true;
            }
            job();
            job = nullptr;
            {
                std::lock_guard<std::mutex> l(m_);
                running_ = false;
            }
            idle_cv_.notify_all();
        }
        ended_ = true;
    }

    mutable std::mutex m_;
    std::condition_variable cv_, idle_cv_;
    std::deque<std::function<void()>> jobs_;
    bool stop_ = false, running_ = false;
    std::atomic<bool> ended_{false};
    std::thread thread_;   // last: loop() uses everything above
};

/// The folder names that match their hash, from the words the entry's summary tries
/// (extract/content_store.cpp) with the same limits: under a second.
std::vector<std::string> verified_folders(const std::vector<cs::ContentNamespace>& folders,
                                          const std::vector<cs::ContentTypeInfo>& types) {
    castlemist::extract::NamespaceCandidates words(2048);
    const auto add = [&] {
        castlemist::extract::add_namespace_schema_words(words, types);
        castlemist::extract::add_namespace_guess_words(words);
        words.add_devtool_words();
    };
    add();
    if (!words.limited()) {
        words.begin_variants();
        add();
    }
    const auto v = cs::verify_namespace_names(folders, u"Gw2", words.words(), 1'000'000);
    std::vector<std::string> out;
    out.reserve(v.names.size());
    for (const std::u16string& n : v.names) out.emplace_back(n.begin(), n.end());   // ASCII candidates only
    return out;
}

} // namespace

struct ContentSession::Impl : std::enable_shared_from_this<ContentSession::Impl> {
    Env env;
    ContentState state;   // UI thread
    bool dead = false;    // UI thread
    bool asked = false;   // UI thread
    std::atomic<bool> canceled{false};
    std::atomic<uint64_t> list_gen{0};
    std::unique_ptr<cmap::GameTexts> game_texts;   // the texter's, once load() made it
    std::unique_ptr<Worker> reader, lister, texter;

    /// Runs @p f on the UI thread while the session lives.
    void post(std::function<void(Impl&)> f) {
        std::weak_ptr<Impl> weak = weak_from_this();
        env.post([weak, f = std::move(f)] {
            auto self = weak.lock();
            if (!self || self->dead) return;
            f(*self);
            if (self->env.changed) self->env.changed();
        });
    }
    void publish(const ContentDb& db) {
        auto snap = std::make_shared<const ContentDb>(db);
        post([snap](Impl& i) {
            i.state.db = snap;
            ++i.state.db_serial;
            if (snap->complete) i.state.progress.clear();
        });
    }
    void read_all(ContentSource& src, uint32_t first_base);
};

void ContentSession::Impl::read_all(ContentSource& src, uint32_t first_base) {
    ContentDb db;
    db.all_listed = src.all_listed;
    size_t root = src.slots.size(), first = root;
    for (size_t i = 0; i < src.slots.size(); ++i) {
        auto empty = std::make_shared<cntc::Pack>();
        empty->base_id = src.slots[i].base_id;
        empty->file_id = src.slots[i].file_id;
        db.packs.push_back(std::move(empty));
        if (src.slots[i].file_id == cs::CONTENT_ROOT_FILE_ID) root = i;
        if (src.slots[i].base_id == first_base) first = i;
    }
    db.states.assign(db.packs.size(), ContentDb::State::Waiting);

    std::vector<size_t> order;
    if (first < db.packs.size()) order.push_back(first);
    if (root < db.packs.size() && root != first) order.push_back(root);
    const size_t early = order.size();
    for (size_t i = 0; i < db.packs.size(); ++i)
        if (i != first && i != root) order.push_back(i);

    for (size_t n = 0; n < order.size(); ++n) {
        if (canceled) return;
        const size_t i = order[n];
        std::vector<uint8_t> bytes;
        std::optional<cntc::Pack> pack;
        try {
            bytes = src.read(i);
            if (!bytes.empty()) pack = cntc::parse_pack(bytes, src.slots[i].base_id, src.slots[i].file_id);
        } catch (const std::exception&) {
            pack.reset();   // its slot stays, marked Failed
        }
        db.states[i] = pack ? ContentDb::State::Read : ContentDb::State::Failed;
        if (pack) {
            // PackSet's rule: the first pack in file id order that carries the table.
            if (!pack->file_refs.empty() && (db.anchor >= db.packs.size() || i < db.anchor)) {
                db.anchor = i;
                if (auto meta = cs::parse_content_metadata(bytes)) {
                    if (meta->type_infos) db.types = std::move(*meta->type_infos);
                    if (meta->namespaces) db.folders = std::move(*meta->namespaces);
                }
            }
            db.packs[i] = std::make_shared<const cntc::Pack>(std::move(*pack));
        }
        if (n < early) publish(db);
        const size_t done = n + 1, total = order.size();
        if (done < total)
            post([done, total](Impl& s) {
                s.state.progress = "Reading the content files: " + std::to_string(done) + " of " + std::to_string(total);
            });
    }
    if (canceled) return;
    db.complete = true;
    const bool any = std::any_of(db.states.begin(), db.states.end(), [](auto s) { return s == ContentDb::State::Read; });
    if (!any) post([](Impl& i) { i.state.error = "The content files did not read."; });
    publish(db);
    if (canceled || db.folders.empty()) return;
    db.folder_names = verified_folders(db.folders, db.types);
    if (!canceled) publish(db);
}

ContentSession::ContentSession(Env env) : impl_(std::make_shared<Impl>()) {
    impl_->env = std::move(env);
    impl_->reader = std::make_unique<Worker>();
    impl_->lister = std::make_unique<Worker>();
    impl_->texter = std::make_unique<Worker>();
}

ContentSession::~ContentSession() {
    cancel();
    impl_->reader.reset();
    impl_->lister.reset();
    impl_->texter.reset();
}

const ContentState& ContentSession::state() const { return impl_->state; }

bool ContentSession::started() const { return impl_->asked; }

void ContentSession::load(std::unique_ptr<ContentSource> source, uint32_t first_base) {
    if (impl_->asked) return;
    if (!source || source->slots.empty()) {
        impl_->state.error = "Open a Gw2.dat to read its content.";
        return;
    }
    impl_->asked = true;
    impl_->state.error.clear();
    impl_->state.progress = "Reading the content files";
    Impl* raw = impl_.get();   // the worker ends before impl_ does
    auto src = std::shared_ptr<ContentSource>(std::move(source));
    impl_->game_texts = std::make_unique<cmap::GameTexts>(std::move(src->texts));
    impl_->reader->queue([raw, src, first_base] { raw->read_all(*src, first_base); }, false);
}

void ContentSession::list(const ContentQuery& q) {
    const auto db = impl_->state.db;
    if (!db) return;
    const uint64_t g = ++impl_->list_gen;
    impl_->state.listing = true;
    Impl* raw = impl_.get();
    impl_->lister->queue(
        [raw, g, db, q] {
            const auto stop = [raw, g] { return raw->canceled || raw->list_gen != g; };
            if (stop()) return;
            auto out = std::make_shared<const std::vector<ContentKey>>(content_objects(*db, q, raw->env.names, stop));
            if (stop()) return;
            raw->post([g, out](Impl& i) {
                if (i.list_gen != g) return;
                i.state.objects = out;
                ++i.state.list_serial;
                i.state.listing = false;
            });
        },
        true);
}

void ContentSession::texts(std::vector<uint32_t> ids) {
    if (ids.empty() || !impl_->game_texts) return;
    Impl* raw = impl_.get();
    impl_->texter->queue(
        [raw, ids = std::move(ids)] {
            auto got = std::make_shared<ContentTexts>();
            for (const uint32_t id : ids) {
                if (raw->canceled) return;
                got->emplace(id, raw->game_texts->read(id));
            }
            raw->post([got](Impl& i) {
                if (i.state.texts && i.state.texts->size() < kTextsKept) got->insert(i.state.texts->begin(), i.state.texts->end());
                i.state.texts = got;
                ++i.state.text_serial;
            });
        },
        true);
}

void ContentSession::cancel() {
    impl_->dead = true;
    impl_->canceled = true;
    if (impl_->reader) impl_->reader->stop();
    if (impl_->lister) impl_->lister->stop();
    if (impl_->texter) impl_->texter->stop();
}

bool ContentSession::finished() const { return impl_->reader->ended() && impl_->lister->ended() && impl_->texter->ended(); }

void ContentSession::drain() {
    impl_->reader->drain();
    impl_->lister->drain();
    impl_->texter->drain();
}

bool ContentSession::idle() const { return impl_->reader->idle() && impl_->lister->idle() && impl_->texter->idle(); }

// ---------------------------------------------------------------- source --

namespace {

class DatContentSource final : public ContentSource {
public:
    std::string path;
    std::vector<MftData> entries;                       ///< one per slot
    std::shared_ptr<const std::vector<uint8_t>> loose;  ///< the last slot's bytes, for a file from disk
    std::vector<uint8_t> read(size_t slot) override {
        if (loose && slot + 1 == slots.size()) return *loose;
        const MftData& e = entries[slot];
        return cntc::decompress_cntc(read_entry_bytes(path, e), e.compression_flag != 0);
    }
};

} // namespace

std::unique_ptr<ContentSource> content_dat_source(uint32_t base) {
    if (!g_app) return nullptr;
    auto src = std::make_unique<DatContentSource>();
    if (g_app->dat_loaded) {
        Gw2Dat& dat = g_app->data_gw2;
        src->path = dat.file_info.file_path;
        src->texts = cmap::text_source_of(dat);
        std::vector<uint32_t> bases;
        if (g_app->index_loaded) bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
        src->all_listed = !bases.empty();
        bases.push_back(get_by_base_id(dat, cs::CONTENT_ROOT_FILE_ID));
        if (base) bases.push_back(base);
        std::sort(bases.begin(), bases.end());
        bases.erase(std::unique(bases.begin(), bases.end()), bases.end());
        for (uint32_t b : bases) {
            if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
            const std::vector<uint32_t> fids = get_by_file_id(dat, b);
            src->slots.push_back({b, fids.empty() ? 0 : *std::min_element(fids.begin(), fids.end())});
        }
        // As cntc::PackSet orders them, so that a link's pack number means the same pack.
        std::stable_sort(src->slots.begin(), src->slots.end(),
                         [](const auto& a, const auto& b) { return a.file_id < b.file_id; });
        for (const auto& s : src->slots) src->entries.push_back(dat.mft_data_list[s.base_id - 1]);
    }
    if (!base && g_app->has_loaded_entry) {   // a file from disk: after the archive's own, so none moves
        src->loose = std::make_shared<const std::vector<uint8_t>>(g_app->current_entry().decompressed);
        src->slots.push_back({0, 0});
    }
    if (src->slots.empty()) return nullptr;
    return src;
}

// ---------------------------------------------------------------- bridge --

std::optional<std::string> content_game_name(uint32_t type, uint32_t id, bool fetch) {
    std::optional<std::string> n = content_name_copy(type, id);
    if (!n && fetch && g_app) request_content_names(g_app->hwnd_main, {castlemist::cmap::ContentRef{type, id}});
    return n;
}

void content_pick_for_info(uint32_t type, uint32_t uid) {
    if (!g_app || !g_app->has_loaded_entry) return;
    const auto& objs = g_app->current_entry().content_objects;   // sorted by (type, id)
    int found = -1;
    if (type || uid) {
        const auto it = std::lower_bound(objs.begin(), objs.end(), std::make_pair(type, uid),
                                         [](const ::ContentObject& o, const std::pair<uint32_t, uint32_t>& k) {
                                             return std::make_pair(o.type, o.id) < k;
                                         });
        if (it != objs.end() && it->type == type && it->id == uid) found = static_cast<int>(it - objs.begin());
    }
    if (found == g_app->content_obj_sel) return;
    g_app->content_obj_sel = found;
    refresh_entry_info();
}

} // namespace castlemist::ui::shell
