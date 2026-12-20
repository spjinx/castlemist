/// @file
/// @brief cm_proto_slint: the Slint prototype of Castlemist's new browser shell
///        (ui-prototype-shared-spec.md).
///
/// Threads:
///   - the UI thread runs Slint's event loop and owns every Slint object, the
///     Gw2Dat, the name table and the D3D11 model surface;
///   - the loader reads the archive's MFT and the index once at start;
///   - the list worker sorts and filters (latest request wins);
///   - the extract worker turns the selected entry into a preview (a newer
///     selection cancels it between read and parse);
///   - the guess worker reads name guesses for the mesh rows the list shows.
/// Workers hand results back with slint::invoke_from_event_loop.
///
/// Data: GW2_TEST_DAT, GW2_TEST_INDEX_DB and GW2_TEST_TEMPLATE (or --dat,
/// --index, --template). CM_PROTO_TOUR=<dir> runs the screenshot and timing tour
/// and exits (see run_tour below).

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_set>

#include "browser.h"
#include "catalog.h"
#include "native_host.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/model_renderer.h"

// The Texture Gallery's decoder (ui layer, internal header): the one place
// Castlemist turns a block-compressed DDS into RGBA8 on the CPU.
#include "detail/texture_gallery.h"

using namespace cmproto;
using Clock = std::chrono::steady_clock;

namespace {

double ms_between(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }

std::string env_or(const char* name, const std::string& fallback = {}) {
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}

// ---------------------------------------------------------------- row model --

/// The list's model: the current view (row numbers into the catalogue) presented
/// as FileRow structs. Slint's ListView only asks for the rows it shows, so this
/// costs nothing per row that is not on screen.
class RowsModel : public slint::Model<FileRow> {
public:
    std::shared_ptr<const Catalog> cat;
    std::shared_ptr<const std::vector<uint32_t>> view = std::make_shared<std::vector<uint32_t>>();
    const std::unordered_map<uint32_t, Name>* names = nullptr;
    std::function<void(uint32_t row, size_t pos)> want_guess;
    mutable uint64_t asked = 0;

    size_t row_count() const override { return view->size(); }

    std::optional<FileRow> row_data(size_t i) const override {
        if (!cat || i >= view->size()) return std::nullopt;
        ++asked;
        const uint32_t r = (*view)[i];
        FileRow f{};
        f.guess = false;
        auto it = names->find(r);
        if (it != names->end()) {
            f.name = ss(it->second.text);
            f.guess = it->second.guess;
            f.path = ss(it->second.path);
        } else if (cat->leaf[r] == cat->mesh_leaf && want_guess) {
            want_guess(r, i);
        }
        f.base_id = ss(std::to_string(cat->base_id[r]));
        f.type = ss(cat->labels[cat->label[r]]);
        f.size = ss(format_size(cat->size[r]));
        f.cat = cat->leaf_tone[cat->leaf[r]];
        return f;
    }

    void set_view(std::shared_ptr<const std::vector<uint32_t>> v) {
        view = std::move(v);
        notify_reset();
    }
    void row_changed(size_t pos) { notify_row_changed(pos); }
};

// ------------------------------------------------------------- list worker --

struct ListJob {
    uint64_t gen = 0;
    SortColumn col = SortColumn::BaseId;
    bool ascending = true;
    int node = 0;
    std::string query;
    uint32_t file_id_base = 0;
    std::shared_ptr<const std::unordered_map<uint32_t, Name>> names;
    uint64_t names_version = 0;
};

struct ListResult {
    uint64_t gen = 0;
    std::shared_ptr<const std::vector<uint32_t>> view;
    double sort_ms = -1;   // -1: the cached order was reused
    double filter_ms = 0;
    SortColumn col = SortColumn::BaseId;
};

class ListWorker {
public:
    std::function<void(ListResult)> done;  // called on the worker thread

    void start(std::shared_ptr<const Catalog> c) {
        cat_ = std::move(c);
        th_ = std::thread([this] { run(); });
    }
    void post(ListJob j) {
        {
            std::lock_guard<std::mutex> l(m_);
            pending_ = std::move(j);
        }
        cv_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            quit_ = true;
        }
        cv_.notify_one();
        if (th_.joinable()) th_.join();
    }

private:
    void run() {
        for (;;) {
            ListJob j;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return quit_ || pending_.has_value(); });
                if (quit_) return;
                j = std::move(*pending_);
                pending_.reset();
            }
            ListResult r;
            r.gen = j.gen;
            r.col = j.col;
            const bool reuse = order_ && j.col == col_ && j.ascending == asc_ &&
                               (j.col != SortColumn::Name || j.names_version == names_version_);
            if (!reuse) {
                const auto t = Clock::now();
                order_ = std::make_shared<std::vector<uint32_t>>(sort_rows(*cat_, j.col, j.ascending, *j.names));
                r.sort_ms = ms_between(t, Clock::now());
                col_ = j.col;
                asc_ = j.ascending;
                names_version_ = j.names_version;
            }
            const auto t = Clock::now();
            auto v = std::make_shared<std::vector<uint32_t>>(
                filter_rows(*cat_, *order_, j.node, j.query, j.file_id_base, *j.names));
            r.filter_ms = ms_between(t, Clock::now());
            r.view = std::move(v);
            done(std::move(r));
        }
    }

    std::shared_ptr<const Catalog> cat_;
    std::shared_ptr<std::vector<uint32_t>> order_;
    SortColumn col_ = SortColumn::BaseId;
    bool asc_ = true;
    uint64_t names_version_ = 0;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<ListJob> pending_;
    bool quit_ = false;
};

// ---------------------------------------------------------- extract worker --

struct Preview {
    uint64_t gen = 0;
    uint32_t row = 0;
    std::shared_ptr<ExtractedEntry> entry;
    std::vector<uint8_t> rgba;  // the texture, decoded, RGBA8 top-down
    int width = 0, height = 0;
    std::string caption;
    std::string error;
    double ms = 0;
};

class ExtractWorker {
public:
    std::function<void(Preview)> done;  // worker thread

    void start(std::string dat_path, const std::vector<MftData>* mft) {
        dat_ = std::move(dat_path);
        mft_ = mft;
        th_ = std::thread([this] { run(); });
    }
    void post(uint64_t gen, uint32_t row, uint32_t base_id) {
        {
            std::lock_guard<std::mutex> l(m_);
            pending_ = Job{gen, row, base_id};
            latest_.store(gen);
        }
        cv_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            quit_ = true;
            latest_.store(~0ull);
        }
        cv_.notify_one();
        if (th_.joinable()) th_.join();
    }

private:
    struct Job {
        uint64_t gen;
        uint32_t row, base;
    };
    void run() {
        for (;;) {
            Job j{};
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return quit_ || pending_.has_value(); });
                if (quit_) return;
                j = *pending_;
                pending_.reset();
            }
            Preview p;
            p.gen = j.gen;
            p.row = j.row;
            const auto t = Clock::now();
            const uint32_t mft_index = j.base - 1;  // gw2dat.h: row = baseId - 1
            try {
                if (mft_index >= mft_->size()) throw std::runtime_error("no MFT row for this base id");
                auto r = extract_entry_indexed(dat_, (*mft_)[mft_index], mft_index,
                                               std::function<bool()>([&] { return latest_.load() != j.gen; }));
                if (!r) continue;  // superseded
                p.entry = std::make_shared<ExtractedEntry>(std::move(*r));
                decode_picture(p);
            } catch (const std::exception& e) {
                p.error = e.what();
            }
            if (latest_.load() != j.gen) continue;
            p.ms = ms_between(t, Clock::now());
            done(std::move(p));
        }
    }

    static void decode_picture(Preview& p) {
        const ExtractedEntry& e = *p.entry;
        if (e.kind != PreviewKind::Image) return;
        constexpr uint32_t kRgba8 = 28;  // DXGI_FORMAT_R8G8B8A8_UNORM
        if (e.preview_dxgi_format == kRgba8 && e.preview_width && e.preview_height) {
            p.width = static_cast<int>(e.preview_width);
            p.height = static_cast<int>(e.preview_height);
            const size_t row = static_cast<size_t>(p.width) * 4;
            p.rgba.resize(row * p.height);
            for (int y = 0; y < p.height; ++y)
                std::memcpy(p.rgba.data() + row * y, e.preview_pixels.data() + static_cast<size_t>(e.preview_pitch) * y, row);
        } else {
            // A passthrough DDS keeps its BCn blocks for the GPU; decode it the way
            // the Texture Gallery does.
            castlemist::ui::gallery::Rgba img;
            if (castlemist::ui::gallery::decode_image(e.decompressed, 0, img)) {
                p.width = img.width;
                p.height = img.height;
                p.rgba = std::move(img.px);
            }
        }
        char buf[160];
        std::snprintf(buf, sizeof buf, "%d x %d  %s", p.width, p.height, e.preview_format_label.c_str());
        p.caption = buf;
    }

    std::string dat_;
    const std::vector<MftData>* mft_ = nullptr;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<Job> pending_;
    std::atomic<uint64_t> latest_{0};
    bool quit_ = false;
};

// ------------------------------------------------------------ guess worker --

/// Name guesses (castlemist::extract::guess_model_name over read_guess_clues, the
/// main list's own producer) for the mesh rows the list has asked about, newest
/// first. Only the file's own clues: the index's sibling and map clues are left
/// to the real shell.
class GuessWorker {
public:
    std::function<void(uint32_t row, size_t pos, std::string text)> done;  // worker thread

    void start(std::string dat, const std::vector<MftData>* mft, std::shared_ptr<const nlohmann::json> tpl,
               std::shared_ptr<const Catalog> cat) {
        dat_ = std::move(dat);
        mft_ = mft;
        tpl_ = std::move(tpl);
        cat_ = std::move(cat);
        if (tpl_) th_ = std::thread([this] { run(); });
    }
    void want(uint32_t row, size_t pos) {
        if (!tpl_) return;
        std::lock_guard<std::mutex> l(m_);
        if (!asked_.insert(row).second) return;
        q_.push_front({row, pos});
        while (q_.size() > 160) {  // rows scrolled past long ago: forget them, ask again if they come back
            asked_.erase(q_.back().first);
            q_.pop_back();
        }
        cv_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            quit_ = true;
            cancel_ = true;
        }
        cv_.notify_one();
        if (th_.joinable()) th_.join();
    }

private:
    void run() {
        namespace ex = castlemist::extract;
        for (;;) {
            std::pair<uint32_t, size_t> job;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return quit_ || !q_.empty(); });
                if (quit_) return;
                job = q_.front();
                q_.pop_front();
            }
            std::string text;
            try {
                const uint32_t base = cat_->base_id[job.first];
                std::vector<uint8_t> bytes;
                if (base >= 1 && base - 1 < mft_->size() &&
                    ex::read_entry_for_guess(dat_, (*mft_)[base - 1], bytes, {}, &cancel_) == ex::GuessRead::Ok) {
                    ex::NameClues clues;
                    if (ex::read_guess_clues(bytes, *tpl_, clues) == ex::GuessRead::Ok)
                        text = ex::guess_model_name(clues).text;
                }
            } catch (...) {
                text.clear();
            }
            done(job.first, job.second, std::move(text));
        }
    }

    std::string dat_;
    const std::vector<MftData>* mft_ = nullptr;
    std::shared_ptr<const nlohmann::json> tpl_;
    std::shared_ptr<const Catalog> cat_;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::pair<uint32_t, size_t>> q_;
    std::unordered_set<uint32_t> asked_;
    std::atomic<bool> cancel_{false};
    bool quit_ = false;
};

// ---------------------------------------------------------------- the app --

struct Timings {
    double process_to_main = 0;      // process creation -> main()
    double main_to_first_frame = 0;  // main() -> first frame rendered
    double main_to_list = 0;         // main() -> first frame with the list filled
    double dat_ms = 0, index_open_ms = 0, catalog_ms = 0;
};

class App {
public:
    slint::ComponentHandle<Browser> ui = Browser::create();
    std::shared_ptr<RowsModel> rows = std::make_shared<RowsModel>();
    std::shared_ptr<slint::VectorModel<TreeNode>> tree = std::make_shared<slint::VectorModel<TreeNode>>();
    std::shared_ptr<slint::VectorModel<InfoRow>> info = std::make_shared<slint::VectorModel<InfoRow>>();

    Gw2Dat dat;
    std::string dat_path, index_path, tpl_path;
    std::shared_ptr<const Catalog> cat;
    std::unordered_map<uint32_t, Name> names;
    uint64_t names_version = 0;
    std::vector<bool> expanded;

    ListWorker lister;
    ExtractWorker extractor;
    GuessWorker guesser;
    ModelHost host;
    InfoText info_text;

    // List state
    SortColumn sort_col = SortColumn::BaseId;
    bool sort_asc = true;
    int node = 0;
    std::string query;
    uint64_t list_gen = 0;
    uint32_t selected_base = 0;       // what the preview shows (or is loading)
    slint::Timer rest_timer, search_timer;
    int pending_pos = -1;

    // History
    std::vector<uint32_t> history;
    size_t history_at = 0;

    // Preview
    uint64_t preview_gen = 0;
    bool preview_ready = false;

    // Measurements
    Clock::time_point t_main;
    Timings tm;
    bool first_frame = false, list_shown_pending = false, list_shown = false;
    std::function<void(const ListResult&)> on_list_result;   // tour hook
    std::function<void()> on_frame;                           // tour hook (after each frame)
    Clock::time_point frame_begin;
    std::vector<double> render_ms;    // BeforeRendering -> AfterRendering
    bool notifier_error = false;      // no rendering notifier (the software renderer)
    slint::Timer frame_timer;

    void wire();
    void start_loading();
    void on_catalog(std::shared_ptr<const Catalog> c);
    void build_tree();
    void refresh_tree_row(int id);
    void request_list();
    void apply_list(ListResult r);
    void activate(int pos, bool now);
    void open_row(int pos, bool from_history = false);
    void open_base(uint32_t base, bool from_history);
    void apply_preview(Preview p);
    void on_guess(uint32_t row, size_t pos, std::string text);
    void sync_host();
    void set_task(const std::string& text, bool busy, float progress = -1);
    void update_counts(size_t shown);
    void update_history_buttons();
    std::string name_of_row(uint32_t row, bool* guess, std::string* path) const;
};

void App::set_task(const std::string& text, bool busy, float progress) {
    ui->set_status_task(ss(text));
    ui->set_status_busy(busy);
    ui->set_status_progress(progress);
}

void App::update_counts(size_t shown) {
    if (!cat) return;
    ui->set_status_counts(ss(format_count(cat->rows()) + " entries  \xC2\xB7  " + format_count(shown) + " shown"));
}

void App::update_history_buttons() {
    ui->set_can_back(history_at > 0);
    ui->set_can_forward(history_at + 1 < history.size());
}

std::string App::name_of_row(uint32_t row, bool* guess, std::string* path) const {
    auto it = names.find(row);
    if (it == names.end()) {
        if (guess) *guess = false;
        return {};
    }
    if (guess) *guess = it->second.guess;
    if (path) *path = it->second.path;
    return it->second.text;
}

void App::wire() {
    ui->set_rows(rows);
    ui->set_nodes(tree);
    ui->set_preview_info(info);
    rows->names = &names;
    rows->want_guess = [this](uint32_t row, size_t pos) { guesser.want(row, pos); };

    // A small checkerboard, tiled under transparent textures.
    {
        slint::SharedPixelBuffer<slint::Rgba8Pixel> px(16, 16);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const uint8_t v = ((x / 8) ^ (y / 8)) ? 0x2a : 0x22;
                px.begin()[y * 16 + x] = slint::Rgba8Pixel{v, v, static_cast<uint8_t>(v + 4), 255};
            }
        ui->set_checker(slint::Image(px));
    }

    ui->on_search_edited([this](slint::SharedString t) {
        query = std::string(t.data(), t.size());
        // Debounced: the filter runs once typing pauses for 150 ms (an empty box at once).
        if (query.empty()) {
            search_timer.stop();
            request_list();
        } else {
            search_timer.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(150), [this] { request_list(); });
        }
    });
    ui->on_sort_by([this](int c) {
        const auto col = static_cast<SortColumn>(c);
        if (col == sort_col) sort_asc = !sort_asc;
        else {
            sort_col = col;
            sort_asc = true;
        }
        ui->set_sort_column(c);
        ui->set_sort_ascending(sort_asc);
        request_list();
    });
    ui->on_node_selected([this](int id) {
        node = id;
        ui->set_current_node(id);
        request_list();
    });
    ui->on_node_toggled([this](int id) {
        if (id < 0 || id >= static_cast<int>(expanded.size())) return;
        expanded[id] = !expanded[id];
        refresh_tree_row(id);
    });
    ui->on_tree_nav([this](int d) {
        if (!cat) return;
        const int n = static_cast<int>(cat->nodes.size());
        auto shown = [&](int i) { return cat->nodes[i].depth == 0 || expanded[cat->nodes[i].parent]; };
        int cur = node;
        if (d == -1 || d == 1) {
            for (int i = cur + d; i >= 0 && i < n; i += d)
                if (shown(i)) {
                    cur = i;
                    break;
                }
        } else if (d == -2) {
            if (cat->nodes[cur].depth == 1) cur = cat->nodes[cur].parent;
            else if (expanded[cur]) {
                expanded[cur] = false;
                refresh_tree_row(cur);
                return;
            }
        } else if (d == 2) {
            if (cat->nodes[cur].depth == 0 && cur != 0 && !expanded[cur]) {
                expanded[cur] = true;
                refresh_tree_row(cur);
                return;
            }
        }
        if (cur != node) {
            node = cur;
            ui->set_current_node(cur);
            request_list();
        }
    });
    ui->on_row_activated([this](int pos, bool now) { activate(pos, now); });
    ui->on_go_back([this] {
        if (history_at == 0) return;
        --history_at;
        open_base(history[history_at], true);
        update_history_buttons();
    });
    ui->on_go_forward([this] {
        if (history_at + 1 >= history.size()) return;
        ++history_at;
        open_base(history[history_at], true);
        update_history_buttons();
    });

    lister.done = [this](ListResult r) {
        slint::invoke_from_event_loop([this, r = std::move(r)]() mutable { apply_list(std::move(r)); });
    };
    extractor.done = [this](Preview p) {
        slint::invoke_from_event_loop([this, p = std::move(p)]() mutable { apply_preview(std::move(p)); });
    };
    guesser.done = [this](uint32_t row, size_t pos, std::string text) {
        slint::invoke_from_event_loop([this, row, pos, text = std::move(text)]() mutable { on_guess(row, pos, std::move(text)); });
    };

    // The native model surface follows its Slint placeholder: checked before every
    // frame, so any layout change (splitter, resize, kind) moves it in the same frame.
    notifier_error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
        if (state == slint::RenderingState::BeforeRendering) {
            frame_begin = Clock::now();
            sync_host();
        } else if (state == slint::RenderingState::AfterRendering) {
            render_ms.push_back(ms_between(frame_begin, Clock::now()));
            if (!first_frame) {
                first_frame = true;
                tm.main_to_first_frame = ms_between(t_main, Clock::now());
            }
            if (list_shown_pending) {
                list_shown_pending = false;
                list_shown = true;
                tm.main_to_list = ms_between(t_main, Clock::now());
            }
            if (on_frame) slint::invoke_from_event_loop([this] { if (on_frame) on_frame(); });
        }
    }).has_value();
    if (notifier_error) {
        // Slint's software renderer has no rendering notifier: follow the placeholder
        // from a 16 ms timer instead (a layout change can then show the model surface
        // one tick late), and count a tick as a "frame" for the tour.
        frame_timer.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [this] {
            sync_host();
            if (!first_frame) {
                first_frame = true;
                tm.main_to_first_frame = ms_between(t_main, Clock::now());
            }
            if (list_shown_pending) {
                list_shown_pending = false;
                list_shown = true;
                tm.main_to_list = ms_between(t_main, Clock::now());
            }
            if (on_frame) on_frame();
        });
    }
}

void App::sync_host() {
    if (!host.attached()) {
        HWND top = ui->window().win32_hwnd();
        if (!top || !host.attach(top)) return;
        style_frame(top);
    }
    const bool show = ui->get_host_shown() && host.has_model();
    if (!show) {
        host.hide();
        return;
    }
    const float s = ui->window().scale_factor();
    RECT r;
    r.left = static_cast<LONG>(std::lround(ui->get_host_x() * s));
    r.top = static_cast<LONG>(std::lround(ui->get_host_y() * s));
    r.right = static_cast<LONG>(std::lround((ui->get_host_x() + ui->get_host_w()) * s));
    r.bottom = static_cast<LONG>(std::lround((ui->get_host_y() + ui->get_host_h()) * s));
    host.place(r);
}

void App::start_loading() {
    set_task("Opening the archive...", true, 0.0f);
    std::thread([this] {
        std::string err;
        auto t = Clock::now();
        try {
            load_dat_file(dat, dat_path);
        } catch (const std::exception& e) {
            err = std::string("Could not open the archive: ") + e.what();
        }
        const double dat_ms = ms_between(t, Clock::now());
        t = Clock::now();
        if (err.empty()) {
            std::string dberr;
            if (!castlemist::db::open(to_wide(index_path), dberr)) err = "Could not open the index: " + dberr;
            else castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
            if (err.empty() && !castlemist::db::usable_for_archive(&dberr)) err = "The index does not match the archive: " + dberr;
        }
        const double open_ms = ms_between(t, Clock::now());
        if (!tpl_path.empty()) {
            std::string terr;
            castlemist::tpl::load_from_file(tpl_path, terr);
        }
        std::shared_ptr<const Catalog> c;
        t = Clock::now();
        if (err.empty()) {
            c = load_catalog([this](const char* what, float f) {
                std::string w = what;
                slint::invoke_from_event_loop([this, w, f] { set_task(w + "...", true, f); });
            });
        }
        const double cat_ms = ms_between(t, Clock::now());
        slint::invoke_from_event_loop([this, err, c, dat_ms, open_ms, cat_ms] {
            tm.dat_ms = dat_ms;
            tm.index_open_ms = open_ms;
            tm.catalog_ms = cat_ms;
            if (!err.empty()) {
                set_task(err, false);
                ui->set_empty_text(ss(err));
                return;
            }
            on_catalog(c);
        });
    }).detach();
}

void App::on_catalog(std::shared_ptr<const Catalog> c) {
    cat = std::move(c);
    names = cat->asset_names;
    ++names_version;
    rows->cat = cat;
    build_tree();
    lister.start(cat);
    extractor.start(dat_path, &dat.mft_data_list);
    guesser.start(dat_path, &dat.mft_data_list, castlemist::tpl::get(), cat);
    info_text.create(GetModuleHandleW(nullptr));
    ui->set_empty_text("No entries match.");
    request_list();
}

void App::build_tree() {
    expanded.assign(cat->nodes.size(), false);
    // Models and Textures open, the rest closed.
    for (size_t i = 0; i < cat->nodes.size(); ++i)
        if (cat->nodes[i].depth == 0 && (cat->nodes[i].label == "Models" || cat->nodes[i].label == "Textures")) expanded[i] = true;
    std::vector<TreeNode> v;
    for (size_t i = 0; i < cat->nodes.size(); ++i) {
        const Node& n = cat->nodes[i];
        TreeNode t;
        t.id = static_cast<int>(i);
        t.label = ss(n.label);
        t.count = ss(format_count(n.count));
        t.depth = n.depth;
        t.expandable = n.depth == 0 && i != 0;
        t.expanded = expanded[i];
        t.shown = n.depth == 0 || expanded[n.parent];
        t.cat = n.tone;
        v.push_back(t);
    }
    tree->clear();
    for (auto& t : v) tree->push_back(t);
}

void App::refresh_tree_row(int id) {
    TreeNode g = *tree->row_data(id);
    g.expanded = expanded[id];
    tree->set_row_data(id, g);
    for (size_t i = id + 1; i < cat->nodes.size() && cat->nodes[i].parent == id; ++i) {
        TreeNode t = *tree->row_data(i);
        t.shown = expanded[id];
        tree->set_row_data(i, t);
    }
}

void App::request_list() {
    if (!cat) return;
    ListJob j;
    j.gen = ++list_gen;
    j.col = sort_col;
    j.ascending = sort_asc;
    j.node = node;
    j.query = query;
    j.names = std::make_shared<std::unordered_map<uint32_t, Name>>(names);
    j.names_version = names_version;
    // A number may also be a file id: the archive's table maps it to its base id.
    if (!query.empty() && query.size() <= 10 && std::all_of(query.begin(), query.end(), ::isdigit)) {
        const uint64_t v = std::stoull(query);
        if (v && v <= 0xffffffffull) j.file_id_base = get_by_base_id(dat, static_cast<uint32_t>(v));
    }
    set_task(query.empty() ? "Sorting and filtering..." : "Searching...", true, -1);
    lister.post(std::move(j));
}

void App::apply_list(ListResult r) {
    if (r.gen != list_gen) return;  // a newer request is on its way
    rows->set_view(r.view);
    update_counts(r.view->size());
    char buf[200];
    if (r.sort_ms >= 0)
        std::snprintf(buf, sizeof buf, "Sorted %s rows in %.0f ms, filtered in %.0f ms", format_count(cat->rows()).c_str(),
                      r.sort_ms, r.filter_ms);
    else
        std::snprintf(buf, sizeof buf, "Filtered %s rows in %.0f ms", format_count(cat->rows()).c_str(), r.filter_ms);
    set_task(buf, false);

    // Keep the selected entry selected (and in view) when it is still listed.
    int pos = -1;
    if (selected_base) {
        auto it = cat->row_of_base.find(selected_base);
        if (it != cat->row_of_base.end()) {
            auto f = std::find(r.view->begin(), r.view->end(), it->second);
            if (f != r.view->end()) pos = static_cast<int>(f - r.view->begin());
        }
    }
    ui->set_current_row(pos);
    if (pos >= 0) ui->invoke_ensure_row_visible(pos);
    else ui->set_list_scroll_y(0);
    if (!list_shown) {
        list_shown_pending = true;
        ui->window().request_redraw();
    }
    if (on_list_result) on_list_result(r);
}

void App::activate(int pos, bool now) {
    pending_pos = pos;
    if (now) {
        rest_timer.stop();
        open_row(pos);
        return;
    }
    // Keys: open once the selection rests for 70 ms, like the main list (mft_listview.cpp kSelectDelayMs).
    rest_timer.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(70), [this] { open_row(pending_pos); });
}

void App::open_row(int pos, bool from_history) {
    const auto& view = *rows->view;
    if (pos < 0 || pos >= static_cast<int>(view.size())) return;
    const uint32_t row = view[pos];
    const uint32_t base = cat->base_id[row];
    if (!from_history) {
        if (history.empty() || history[history_at] != base) {
            if (!history.empty()) history.resize(history_at + 1);
            history.push_back(base);
            history_at = history.size() - 1;
        }
        update_history_buttons();
    }
    selected_base = base;
    preview_ready = false;

    // The header changes at once; the body keeps the previous preview until the new
    // one is ready (UI2 F4: no blank frame per selection).
    bool guess = false;
    std::string path;
    const std::string name = name_of_row(row, &guess, &path);
    ui->set_preview_title(ss(name));
    ui->set_preview_title_guess(guess);
    std::string ids = "Base " + std::to_string(base);
    const auto files = get_by_file_id(dat, base);
    if (!files.empty()) {
        ids += "   File ";
        for (size_t i = 0; i < files.size() && i < 4; ++i) ids += (i ? ", " : "") + std::to_string(files[i]);
        if (files.size() > 4) ids += ", ...";
    }
    ids += "   " + format_size(cat->size[row]);
    if (!path.empty()) ids += "   " + path;
    ui->set_preview_ids(ss(ids));
    ui->set_preview_badge(ss(cat->labels[cat->label[row]]));
    ui->set_preview_badge_cat(cat->leaf_tone[cat->leaf[row]]);
    ui->set_status_selection(ss("Selected " + std::to_string(base) + (name.empty() ? "" : (guess ? "  ~ " : "  ") + name)));
    if (ui->get_preview_kind() == 0) ui->set_preview_kind(1);
    ui->set_preview_message("Reading the entry...");
    set_task("Reading entry " + std::to_string(base) + "...", true, -1);
    extractor.post(++preview_gen, row, base);
}

void App::open_base(uint32_t base, bool from_history) {
    auto it = cat->row_of_base.find(base);
    if (it == cat->row_of_base.end()) return;
    const auto& view = *rows->view;
    auto f = std::find(view.begin(), view.end(), it->second);
    if (f != view.end()) {
        const int pos = static_cast<int>(f - view.begin());
        ui->set_current_row(pos);
        ui->invoke_ensure_row_visible(pos);
        open_row(pos, from_history);
    } else {
        // Not in this view: show it anyway (the list keeps its place).
        selected_base = base;
        ui->set_current_row(-1);
        std::vector<uint32_t> one{it->second};
        auto saved = rows->view;
        rows->view = std::make_shared<std::vector<uint32_t>>(one);
        open_row(0, from_history);
        rows->view = saved;
    }
}

void App::apply_preview(Preview p) {
    if (p.gen != preview_gen) return;
    info->clear();
    const uint32_t base = cat->base_id[p.row];
    if (!p.entry) {
        host.clear();
        ui->set_preview_kind(5);
        ui->set_preview_message(ss("This entry could not be read: " + p.error));
        set_task("Read failed", false);
        preview_ready = true;
        return;
    }
    const ExtractedEntry& e = *p.entry;

    // Details: the main app's info panel text, plus the name tier.
    std::wstring extra;
    bool guess = false;
    std::string path;
    const std::string name = name_of_row(p.row, &guess, &path);
    if (!path.empty() || !name.empty()) {
        extra += L"\r\n--- Name ---\r\n";
        if (!path.empty()) extra += L"Asset path: " + to_wide(path) + L"\r\n";
        else if (guess) extra += L"Guess: " + to_wide(name) + L"\r\n";
    }
    for (const InfoLine& l : info_text.lines(dat, base - 1, e, extra)) {
        InfoRow r;
        r.key = ss(l.key);
        r.value = ss(l.value);
        r.header = l.header;
        info->push_back(r);
    }

    int kind = 4;
    if (e.kind == PreviewKind::Model && e.model && !e.model->meshes.empty()) {
        host.set_model(*e.model);
        kind = 2;
    } else if (e.kind == PreviewKind::Image && !p.rgba.empty()) {
        slint::SharedPixelBuffer<slint::Rgba8Pixel> px(static_cast<uint32_t>(p.width), static_cast<uint32_t>(p.height),
                                                        reinterpret_cast<const slint::Rgba8Pixel*>(p.rgba.data()));
        ui->set_preview_picture(slint::Image(px));
        ui->set_preview_caption(ss(p.caption));
        kind = 3;
    }
    if (kind != 2) host.clear();
    if (kind != 3) ui->set_preview_picture(slint::Image());
    ui->set_preview_kind(kind);
    char buf[120];
    std::snprintf(buf, sizeof buf, "Entry %u ready in %.0f ms", base, p.ms);
    set_task(buf, false);
    preview_ready = true;
}

void App::on_guess(uint32_t row, size_t pos, std::string text) {
    if (text.empty() || names.count(row)) return;
    Name n;
    n.text = std::move(text);
    n.guess = true;
    names.emplace(row, std::move(n));
    ++names_version;
    const auto& view = *rows->view;
    if (pos < view.size() && view[pos] == row) rows->row_changed(pos);
}

// ------------------------------------------------------------------ the tour --
//
// CM_PROTO_TOUR=<dir>: takes the five screenshots the spec asks for and measures
// the numbers, then writes <dir>/numbers.txt and quits. Driven step by step from
// timers and the frame callback, never by blocking the event loop.

struct Tour {
    Tour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {}
    App& app;
    std::filesystem::path dir;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    std::ofstream log;
    slint::Timer timer;
    std::vector<double> scroll_render, scroll_interval;
    std::vector<std::pair<std::string, double>> sorts;
    size_t mem_after_load = 0, mem_peak = 0, mem_end = 0;
    uint32_t model_base = 0, texture_base = 0;

    void next() {
        if (at >= steps.size()) return finish();
        auto& s = steps[at++];
        s([this] { timer.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(50), [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) {
        timer.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(ms), std::move(then));
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 20000) {
        auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            if (cond() || ms_between(start, Clock::now()) > budget_ms) then();
            else timer.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(30), *poll);
        };
        (*poll)();
    }
    void shot(const char* name) {
        const auto p = (dir / name).string();
        const bool ok = save_window_png(app.ui->window().win32_hwnd(), p);
        log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
    }
    int node_named(const std::string& label) {
        for (size_t i = 0; i < app.cat->nodes.size(); ++i)
            if (app.cat->nodes[i].label == label) return static_cast<int>(i);
        return 0;
    }
    void select_node(int id) {
        app.node = id;
        app.ui->set_current_node(id);
        app.request_list();
    }
    bool list_settled() const { return !app.ui->get_status_busy(); }
    void select_base(uint32_t base) {
        auto it = app.cat->row_of_base.find(base);
        const auto& v = *app.rows->view;
        auto f = std::find(v.begin(), v.end(), it->second);
        if (f == v.end()) return;
        const int pos = static_cast<int>(f - v.begin());
        app.ui->set_current_row(pos);
        app.ui->invoke_ensure_row_visible(pos);
        app.open_row(pos);
    }
    static size_t working_set() {
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc);
        return pmc.WorkingSetSize;
    }
    static size_t private_bytes() {
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc);
        return pmc.PrivateUsage;
    }

    void build() {
        steps.push_back([this](auto done) {  // settle after the first list screen
            mem_after_load = working_set();
            log << "working_set_after_load_mb " << mem_after_load / 1048576.0 << "\n";
            log << "private_after_load_mb " << private_bytes() / 1048576.0 << "\n";
            // Pick the tour's model and texture: a mid-sized mesh with an asset path
            // (so the name column shows something real) and a mid-sized ATEX.
            const Catalog& c = *app.cat;
            if (const char* m = std::getenv("CM_PROTO_MODEL")) model_base = static_cast<uint32_t>(std::strtoul(m, nullptr, 10));
            if (const char* t = std::getenv("CM_PROTO_TEXTURE")) texture_base = static_cast<uint32_t>(std::strtoul(t, nullptr, 10));
            for (size_t r = 0; r < c.rows() && !model_base; ++r)
                if (c.leaf[r] == c.mesh_leaf && c.size[r] > 400000 && c.size[r] < 3000000 && c.asset_names.count(r) &&
                    c.asset_names.at(r).path.find("Creature") != std::string::npos)
                    model_base = c.base_id[r];
            for (size_t r = 0; r < c.rows() && !texture_base; ++r)
                if (c.labels[c.label[r]] == "Texture (ATEU)" && c.size[r] > 600000) texture_base = c.base_id[r];
            log << "tour_model " << model_base << "\ntour_texture " << texture_base << "\n";
            wait_ms(1200, done);
        });
        steps.push_back([this](auto done) {  // 1. the full window
            select_base(texture_base);
            wait_until([this] { return app.preview_ready; }, [this, done] { wait_ms(600, [this, done] { shot("01-full-window.png"); done(); }); });
        });
        steps.push_back([this](auto done) {  // 2. Models with a model previewing
            select_node(node_named("Meshes"));
            wait_until([this] { return list_settled(); }, [this, done] {
                select_base(model_base);
                wait_until([this] { return app.preview_ready; }, [this, done] {
                    wait_ms(1500, [this, done] { shot("02-models-model.png"); done(); });
                });
            });
        });
        steps.push_back([this](auto done) {  // 3. Textures with a texture
            select_node(node_named("UI (ATEU)"));
            wait_until([this] { return list_settled(); }, [this, done] {
                select_base(texture_base);
                wait_until([this] { return app.preview_ready; }, [this, done] {
                    wait_ms(800, [this, done] { shot("03-textures-texture.png"); done(); });
                });
            });
        });
        steps.push_back([this](auto done) {  // scroll frame times over All entries
            select_node(0);
            wait_until([this] { return list_settled(); }, [this, done] { scroll_bench(done); });
        });
        steps.push_back([this](auto done) {  // 4. the list scrolled deep
            const int pos = 640000;
            app.ui->set_list_scroll_y(-pos * 28.0f + 200.0f);
            wait_ms(300, [this, pos, done] {
                app.ui->set_current_row(pos);
                app.open_row(pos);
                wait_until([this] { return app.preview_ready; }, [this, done] {
                    wait_ms(900, [this, done] { shot("04-list-deep.png"); done(); });
                });
            });
        });
        // Sorts over all rows, each measured on the worker: size, type, name, then
        // back to base id (the identity order).
        for (int col : {3, 2, 0, 1}) {
            steps.push_back([this, col](auto done) {
                static const char* names[] = {"name", "base_id", "type", "size"};
                const auto t0 = Clock::now();
                app.on_list_result = [this, col, t0, done](const ListResult& r) {
                    app.on_list_result = nullptr;
                    sorts.push_back({names[col], r.sort_ms});
                    log << "sort_" << names[col] << "_worker_ms " << r.sort_ms << "  filter_ms " << r.filter_ms
                        << "  request_to_list_ms " << ms_between(t0, Clock::now()) << "  rows " << r.view->size() << "\n";
                    wait_ms(400, done);
                };
                app.sort_col = static_cast<SortColumn>(col);
                app.sort_asc = true;
                app.ui->set_sort_column(col);
                app.ui->set_sort_ascending(true);
                app.request_list();
            });
        }
        steps.push_back([this](auto done) {  // 5. search active
            app.ui->set_search_text("dragon");
            app.query = "dragon";
            auto t0 = Clock::now();
            app.on_list_result = [this, t0, done](const ListResult& r) {
                app.on_list_result = nullptr;
                log << "search_dragon_ms " << ms_between(t0, Clock::now()) << " filter_ms " << r.filter_ms << " hits "
                    << r.view->size() << "\n";
                wait_ms(200, [this, done] {
                    app.ui->set_current_row(0);
                    app.open_row(0);
                    wait_until([this] { return app.preview_ready; }, [this, done] {
                        wait_ms(1200, [this, done] { shot("05-search.png"); done(); });
                    });
                });
            };
            app.request_list();
        });
    }

    void scroll_bench(std::function<void()> done) {
        // 300 frames, each moving the list 37 px (not a multiple of the row height,
        // so rows enter and leave on every frame). The next step is set after each
        // rendered frame, so this measures what one scroll step costs to draw.
        auto frames = std::make_shared<int>(0);
        auto last = std::make_shared<Clock::time_point>(Clock::now());
        app.render_ms.clear();
        app.ui->set_list_scroll_y(0);
        app.on_frame = [this, frames, last, done] {
            const auto now = Clock::now();
            if (*frames > 0) scroll_interval.push_back(ms_between(*last, now));
            if (*frames > 0 && !app.render_ms.empty()) scroll_render.push_back(app.render_ms.back());
            *last = now;
            if (++*frames > 300) {
                app.on_frame = nullptr;
                auto stats = [&](std::vector<double> v, const char* what) {
                    if (v.empty()) return;
                    std::sort(v.begin(), v.end());
                    double sum = 0;
                    for (double x : v) sum += x;
                    log << what << " frames " << v.size() << " mean " << sum / v.size() << " p50 " << v[v.size() / 2]
                        << " p95 " << v[v.size() * 95 / 100] << " max " << v.back() << "\n";
                };
                stats(scroll_render, "scroll_render_ms");
                stats(scroll_interval, "scroll_frame_interval_ms");
                log << "rows_asked_total " << app.rows->asked << "\n";
                wait_ms(300, done);
                return;
            }
            app.ui->set_list_scroll_y(app.ui->get_list_scroll_y() - 37.0f);
        };
        app.ui->set_list_scroll_y(-1.0f);
    }

    void finish() {
        mem_end = working_set();
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc);
        log << "working_set_end_mb " << mem_end / 1048576.0 << "\n";
        log << "peak_working_set_mb " << pmc.PeakWorkingSetSize / 1048576.0 << "\n";
        log << "private_end_mb " << pmc.PrivateUsage / 1048576.0 << "\n";
        log.flush();
        slint::quit_event_loop();
    }
};

double process_age_ms() {
    FILETIME created, exited, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a, b;
    a.LowPart = created.dwLowDateTime;
    a.HighPart = created.dwHighDateTime;
    b.LowPart = now.dwLowDateTime;
    b.HighPart = now.dwHighDateTime;
    return (b.QuadPart - a.QuadPart) / 10000.0;
}

} // namespace

int main(int argc, char** argv) {
    const double age_at_main = process_age_ms();
    App app;
    app.t_main = Clock::now();
    app.tm.process_to_main = age_at_main;
    app.dat_path = env_or("GW2_TEST_DAT");
    app.index_path = env_or("GW2_TEST_INDEX_DB");
    app.tpl_path = env_or("GW2_TEST_TEMPLATE");
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--dat") app.dat_path = argv[++i];
        else if (a == "--index") app.index_path = argv[++i];
        else if (a == "--template") app.tpl_path = argv[++i];
    }

    app.wire();
    if (app.dat_path.empty() || app.index_path.empty()) {
        app.ui->set_empty_text("Set GW2_TEST_DAT and GW2_TEST_INDEX_DB (or pass --dat and --index).");
    } else {
        app.start_loading();
    }

    std::unique_ptr<Tour> tour;
    const std::string tour_dir = env_or("CM_PROTO_TOUR");
    if (!tour_dir.empty()) {
        std::filesystem::create_directories(tour_dir);
        tour = std::make_unique<Tour>(app, tour_dir);
        tour->log.open(std::filesystem::path(tour_dir) / "numbers.txt");
        tour->build();
        // Start once the first list screen has been drawn.
        auto poll = std::make_shared<slint::Timer>();
        poll->start(slint::TimerMode::Repeated, std::chrono::milliseconds(20), [&app, &tour, poll] {
            if (!app.list_shown) return;
            poll->stop();
            tour->log << "process_to_main_ms " << app.tm.process_to_main << "\n"
                      << "main_to_first_frame_ms " << app.tm.main_to_first_frame << "\n"
                      << "main_to_first_list_screen_ms " << app.tm.main_to_list << "\n"
                      << "load_dat_mft_ms " << app.tm.dat_ms << "\n"
                      << "index_open_ms " << app.tm.index_open_ms << "\n"
                      << "catalog_ms " << app.tm.catalog_ms << "  (meta " << app.cat->ms_meta << ", magics "
                      << app.cat->ms_magics << ", geom " << app.cat->ms_geom << ", sizes " << app.cat->ms_sizes
                      << ", build " << app.cat->ms_build << ", paths " << app.cat->ms_paths << ")\n"
                      << "rows " << app.cat->rows() << "  nodes " << app.cat->nodes.size() << "\n"
                      << "scale_factor " << app.ui->window().scale_factor() << "\n"
                      << "rendering_notifier "
                      << (app.notifier_error ? "unavailable (a frame is a 16 ms timer tick)" : "yes") << "\n";
            tour->next();
        });
        app.ui->window().set_size(slint::LogicalSize({1600, 900}));
    }

    app.ui->run();

    app.lister.stop();
    app.extractor.stop();
    app.guesser.stop();
    castlemist::render::shutdown();
    return 0;
}
