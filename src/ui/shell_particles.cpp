/// @file
/// @brief The shell's Particle viewer session (castlemist/ui/shell_particles.h).
///
/// The lists, filters, describer, statistics and their JSON are the classic
/// Particle Browser's own code (detail/particle_browser.h); this file runs them
/// without its window. Workers leave their results in a mailbox that
/// particles_pulse() empties on the UI thread: there is no window to post to.

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_particles.h"

#include "castlemist/ui/particle_preview.h"
#include "detail/app_state.h"
#include "detail/particle_browser.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <commdlg.h>

#include "castlemist/db/data_status.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/fxsim/stats.h"

namespace castlemist::ui::shell {
namespace {

namespace pb = castlemist::ui::particles;
namespace pv = castlemist::ui::pview;
using Clock = std::chrono::steady_clock;

constexpr float kSpeeds[] = {0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f};
constexpr const char* kRunning = "Running the 4 s statistics...";

struct LoadResult {
    uint64_t gen = 0;
    uint32_t file_id = 0;
    std::shared_ptr<const pv::Scene> scene;
    std::vector<pv::EmitterCard> cards;
    std::vector<std::vector<pb::FieldLine>> fields;
    std::string summary, error;
    double ms = 0;
};

struct StatsResult {
    uint64_t gen = 0;
    uint32_t seed = 0;
    fxsim::Stats stats;
    std::vector<std::string> approximations;
};

/// What the workers finished, taken by particles_pulse(). Shared, so a pack read
/// that outlives the session still has somewhere to write.
struct Mail {
    std::mutex m;
    bool effects_done = false;
    std::shared_ptr<cntc::PackSet> effects;
    std::string effects_error;
    std::optional<LoadResult> load;
    std::optional<StatsResult> stats;
};

struct Job {
    uint64_t gen = 0;
    uint32_t file_id = 0;                    ///< a model to load, or
    std::shared_ptr<const pv::Scene> scene;  ///< a scene to run the statistics of
    uint32_t seed = 1;
};

std::string count_text(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

/// The 4 s run the classic browser's inspector shows (240 steps of 1/60 s).
StatsResult run_stats(const pv::Scene& scene, uint64_t gen, uint32_t seed) {
    StatsResult r;
    r.gen = gen;
    r.seed = seed;
    fxsim::Sim run = pv::preview_sim(scene, seed, true);
    for (int k = 0; k < 240; ++k) run.step(pv::kStep);
    r.stats = run.stats();
    r.approximations = run.approximations();
    return r;
}

/// Loads models and runs statistics, one job at a time, the newest only.
class Worker {
public:
    Worker(std::shared_ptr<Mail> mail, std::string dat_path) : mail_(std::move(mail)), dat_path_(std::move(dat_path)) {
        thread_ = std::thread([this] { run(); });
    }
    ~Worker() {
        {
            std::lock_guard<std::mutex> l(m_);
            quit_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void post(Job j) {
        {
            std::lock_guard<std::mutex> l(m_);
            pending_ = std::move(j);
        }
        cv_.notify_all();
    }

private:
    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [this] { return quit_ || pending_; });
                if (quit_) return;
                job = std::move(*pending_);
                pending_.reset();
            }
            // Nothing may reach std::terminate from here, allocation failures included.
            try {
                if (job.scene) {
                    StatsResult s = run_stats(*job.scene, job.gen, job.seed);
                    std::lock_guard<std::mutex> l(mail_->m);
                    mail_->stats = std::move(s);
                    continue;
                }
                LoadResult r = load(job);
                std::shared_ptr<const pv::Scene> scene = r.scene;
                {
                    std::lock_guard<std::mutex> l(mail_->m);
                    mail_->load = std::move(r);
                }
                if (scene && !scene->input.emitters.empty() && !superseded()) {
                    StatsResult s = run_stats(*scene, job.gen, job.seed);
                    std::lock_guard<std::mutex> l(mail_->m);
                    mail_->stats = std::move(s);
                }
            } catch (...) {
                LoadResult r;
                r.gen = job.gen;
                r.file_id = job.file_id;
                r.error = "out of memory, or an unexpected error";
                std::lock_guard<std::mutex> l(mail_->m);
                if (!job.scene) mail_->load = std::move(r);
            }
        }
    }
    bool superseded() {
        std::lock_guard<std::mutex> l(m_);
        return quit_ || pending_.has_value();
    }
    LoadResult load(const Job& job) {
        LoadResult r;
        r.gen = job.gen;
        r.file_id = job.file_id;
        const auto t0 = Clock::now();
        try {
            // The worker's own read of the archive: the UI thread's may be replaced under it.
            if (!dat_) {
                auto dat = std::make_unique<Gw2Dat>();
                load_dat_file(*dat, dat_path_);
                dat_ = std::move(dat);
            }
            ModelLoadOptions opts;
            opts.wantGame = true;   // the materials' render states: the blend of each emitter
            opts.bakeSurfaces = false;   // its meshes are not drawn
            const std::shared_ptr<ModelPreview> model = load_model_by_fileid(*dat_, job.file_id, opts);
            if (!model) {
                r.error = "File " + std::to_string(job.file_id) + " is not a model, or it could not be read.";
                return r;
            }
            auto scene = pv::make_scene(*model, job.file_id);
            r.cards = pv::emitter_cards(*scene);
            for (const fxsim::EmitterIn& e : scene->input.emitters) r.fields.push_back(pb::describe_emitter(e.e));
            r.summary = count_text(scene->input.emitters.size(), "emitter", "emitters") + " in " +
                        count_text(scene->input.clouds.size(), "cloud", "clouds");
            if (!scene->lights.empty()) r.summary += ", " + count_text(scene->lights.size(), "light", "lights");
            if (scene->streaks) r.summary += ", " + count_text(static_cast<size_t>(scene->streaks), "streak", "streaks");
            if (scene->bolts) r.summary += ", " + count_text(static_cast<size_t>(scene->bolts), "lightning bolt", "lightning bolts");
            r.scene = std::move(scene);
        } catch (const std::exception& e) {
            r.error = e.what();
        }
        r.ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        return r;
    }

    std::shared_ptr<Mail> mail_;
    std::string dat_path_;
    std::unique_ptr<Gw2Dat> dat_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<Job> pending_;
    bool quit_ = false;
    std::thread thread_;
};

struct Session {
    std::shared_ptr<Mail> mail = std::make_shared<Mail>();
    ArchiveNow of;   // what was open when it began
    ParticleQuery q;
    // Models
    pb::ModelScan scan;
    std::vector<pb::ModelRow> models;
    std::vector<size_t> shown_models;
    size_t models_at_filter = SIZE_MAX;
    bool scan_was_running = false;
    int pulses = 0;
    // Effects
    std::vector<skillfx::EffectRow> effects;
    std::vector<size_t> shown_effects;
    bool effects_loading = false, effects_asked = false;
    std::string effects_error;
    // Selection: what was picked, by its first cell, so a new filter can find it again.
    ParticleTab picked_tab = ParticleTab::Models;
    uint32_t picked_id = 0;
    int picked_row = -1;
    // The model on show
    uint64_t gen = 0;
    ParticleScene scene;
    std::shared_ptr<const pv::Scene> playing;
    fxsim::Stats stats;
    std::vector<std::string> approximations;
    uint32_t seed = 1;
    int speed_item = 3;
    bool loop = true, grid = true, markers = true;
    bool shakes = false, shaking = false;   ///< the picked effect has some; they are shown
    // Export for Unity, waiting for the main preview to show the model.
    uint32_t export_file = 0;
    Clock::time_point export_until;
    std::string notice;   ///< one line shown instead of the status for a few seconds
    Clock::time_point notice_until;
    pv::Image frame;
    std::unique_ptr<pv::Player> player = std::make_unique<pv::Player>();
    std::unique_ptr<Worker> worker;   // last: it is the first to go
};
std::unique_ptr<Session> g_fx;

void say(std::string text) {
    g_fx->notice = std::move(text);
    g_fx->notice_until = Clock::now() + std::chrono::seconds(6);
}

std::string ascii(const std::string& s) {
    std::string out;
    for (unsigned char c : s) out.push_back(c < 128 ? static_cast<char>(c) : ' ');
    return out;
}

void find_picked() {
    Session& s = *g_fx;
    s.picked_row = -1;
    if (!s.picked_id || s.picked_tab != s.q.tab) return;
    if (s.q.tab == ParticleTab::Models) {
        for (size_t i = 0; i < s.shown_models.size(); ++i)
            if (s.models[s.shown_models[i]].fileId == s.picked_id) {
                s.picked_row = static_cast<int>(i);
                return;
            }
    } else {
        for (size_t i = 0; i < s.shown_effects.size(); ++i)
            if (s.effects[s.shown_effects[i]].uid == s.picked_id) {
                s.picked_row = static_cast<int>(i);
                return;
            }
    }
}

void refilter() {
    Session& s = *g_fx;
    if (s.q.tab == ParticleTab::Models) {
        pb::ModelFilter f;
        f.streak = s.q.streaks;
        f.lightning = s.q.lightning;
        f.mesh = s.q.mesh;
        f.burst = s.q.bursts;
        f.tracks = s.q.tracks;
        f.alignCase = s.q.alignment - 1;
        f.search = ascii(s.q.search);
        s.models = s.scan.snapshot();
        s.models_at_filter = s.models.size();
        s.shown_models = pb::filter_rows(s.models, f);
    } else {
        s.shown_effects = pb::filter_effects(s.effects, s.q.effect_class <= 0 ? -1 : s.q.effect_class, ascii(s.q.search));
    }
    find_picked();
}

void start_effects_load() {
    Session& s = *g_fx;
    if (s.effects_loading || !s.effects.empty() || s.effects_asked) return;
    auto job = pb::effect_packs_job();
    if (!job) return;
    s.effects_loading = s.effects_asked = true;
    std::thread([mail = s.mail, job = std::move(job)]() {
        std::shared_ptr<cntc::PackSet> set;
        std::string error;
        try {
            set = job();
        } catch (const std::exception& e) {
            error = e.what();
        } catch (...) {
            error = "the game's content files could not be read";
        }
        std::lock_guard<std::mutex> l(mail->m);
        mail->effects = std::move(set);
        mail->effects_error = std::move(error);
        mail->effects_done = true;
    }).detach();
}

void apply_shown() {
    Session& s = *g_fx;
    std::vector<bool> mask(s.scene.emitters.size(), true);
    bool any_off = false;
    for (size_t i = 0; i < mask.size(); ++i) {
        mask[i] = s.scene.emitters[i].shown;
        any_off = any_off || !mask[i];
    }
    s.player->set_shown(any_off ? mask : std::vector<bool>{});
}

void play_model(uint32_t file_id) {
    Session& s = *g_fx;
    s.notice.clear();
    ++s.gen;
    s.scene = ParticleScene{};
    s.scene.serial = s.gen;
    s.scene.file_id = file_id;
    s.playing.reset();
    s.stats = fxsim::Stats{};
    s.approximations.clear();
    s.player->set_scene(nullptr);
    if (!file_id) return;
    s.scene.loading = true;
    Job j;
    j.gen = s.gen;
    j.file_id = file_id;
    j.seed = s.seed;
    s.worker->post(std::move(j));
}

ParticleImage to_image(pv::Image&& img) {
    ParticleImage out;
    out.w = img.w;
    out.h = img.h;
    out.rgba = std::move(img.rgba);
    return out;
}

void take_load(LoadResult&& r) {
    Session& s = *g_fx;
    if (r.gen != s.gen) return;   // an older pick
    s.scene.loading = false;
    s.scene.error = std::move(r.error);
    s.scene.summary = std::move(r.summary);
    s.scene.emitters.clear();
    s.scene.notes.clear();
    s.playing = r.scene;
    if (r.scene) {
        s.scene.notes = r.scene->notes;
        for (size_t i = 0; i < r.cards.size(); ++i) {
            pv::EmitterCard& c = r.cards[i];
            ParticleEmitter e;
            e.title = std::move(c.title);
            e.kind = std::move(c.kind);
            e.texture = std::move(c.texture);
            e.blend = std::move(c.blend);
            e.spawn = std::move(c.spawn);
            e.lifetime = std::move(c.lifetime);
            e.looping = std::move(c.looping);
            e.colour = std::move(c.colour);
            e.size = std::move(c.size);
            e.note = std::move(c.note);
            e.thumb = to_image(std::move(c.thumb));
            e.colour_strip = to_image(std::move(c.colour_strip));
            e.size_plot = to_image(std::move(c.size_plot));
            e.drawable = c.drawn;
            if (i < r.fields.size())
                for (pb::FieldLine& f : r.fields[i])
                    e.fields.push_back({std::move(f.group), std::move(f.label), std::move(f.value), std::move(f.meaning)});
            s.scene.emitters.push_back(std::move(e));
        }
        const bool any = !r.scene->input.emitters.empty();
        s.scene.stats = any ? kRunning : "";
        s.scene.stats_ready = false;
        s.player->set_seed(s.seed);
        s.player->set_scene(r.scene);
        char ms[64];
        std::snprintf(ms, sizeof ms, "%.0f ms", r.ms);
        say("Model " + std::to_string(r.file_id) + " loaded in " + ms + ": " + s.scene.summary);
    }
    ++s.scene.serial;
}

void take_stats(StatsResult&& r) {
    Session& s = *g_fx;
    if (r.gen != s.gen || r.seed != s.seed) return;   // stale
    s.stats = std::move(r.stats);
    s.approximations = std::move(r.approximations);
    // The classic text, without the approximations: the notes list them.
    std::wstring t = pb::stats_text({}, s.seed, s.stats);
    while (!t.empty() && (t.front() == L'\r' || t.front() == L'\n')) t.erase(t.begin());
    std::wstring plain;
    for (wchar_t c : t)
        if (c != L'\r') plain += c;
    s.scene.stats = wide_to_utf8(plain);
    s.scene.stats_ready = true;
    ++s.scene.serial;
}

/// True when the main preview shows @p file_id as a loaded model.
bool main_preview_shows(uint32_t file_id) {
    if (!g_app || !g_app->dat_loaded || !g_app->has_loaded_entry || g_app->preview_request.in_flight) return false;
    if (g_app->current_entry().kind != PreviewKind::Model || !g_app->current_entry().model) return false;
    const uint32_t base = get_by_base_id(g_app->data_gw2, file_id);
    return base != 0 && g_app->current_mft_index == base - 1;
}

struct Meta {
    ParticleControl c;
    const char* label;
};
constexpr Meta kMeta[] = {
    {ParticleControl::Tabs, "Models / Effects"},
    {ParticleControl::Search, "Search"},
    {ParticleControl::List, "List"},
    {ParticleControl::FilterStreaks, "Streaks"},
    {ParticleControl::FilterLightning, "Lightning"},
    {ParticleControl::FilterMesh, "Mesh particles"},
    {ParticleControl::FilterBursts, "Bursts"},
    {ParticleControl::FilterTracks, "Clip tracks"},
    {ParticleControl::Alignment, "Alignment"},
    {ParticleControl::EffectClass, "Class"},
    {ParticleControl::Emitters, "Emitters"},
    {ParticleControl::Notes, "Notes and statistics"},
    {ParticleControl::Play, "Play / Pause"},
    {ParticleControl::Restart, "Restart"},
    {ParticleControl::Time, "Time"},
    {ParticleControl::Seed, "Seed"},
    {ParticleControl::Speed, "Speed"},
    {ParticleControl::Export, "Export for Unity..."},
    {ParticleControl::CopyId, "Copy ID"},
    {ParticleControl::SaveStats, "Save stats..."},
    {ParticleControl::Status, "Status"},
    {ParticleControl::Preview, "Preview"},
    {ParticleControl::Loop, "Loop"},
    {ParticleControl::Grid, "Grid"},
    {ParticleControl::Markers, "Emitter markers"},
    {ParticleControl::ResetView, "Reset view"},
    {ParticleControl::ShowInBrowser, "Show in browser"},
    {ParticleControl::Shake, "Shake"},
};
static_assert(sizeof kMeta / sizeof kMeta[0] == static_cast<size_t>(kParticleControlCount));

} // namespace

// -------------------------------------------------------------------- host --

void set_particle_host(ParticleHost host) {
    pb::host_hooks().open = std::move(host.open);
    pb::host_hooks().close = std::move(host.close);
}

// ---------------------------------------------------------------- controls --

const std::vector<ClassicParticleControl>& classic_particle_controls() {
    using namespace pb::ids;
    using C = ParticleControl;
    static const std::vector<ClassicParticleControl> k = {
        {ID_PB_TAB, "Models / Effects tabs", C::Tabs, "two tabs"},
        {ID_PB_SEARCH, "search box", C::Search, "the same query, filtered 300 ms after typing stops"},
        {ID_PB_LIST, "list", C::List, "the same columns; a pick plays the model in the viewer"},
        {ID_PB_STREAK, "streaks", C::FilterStreaks, "a filter toggle"},
        {ID_PB_LIGHTNING, "lightning", C::FilterLightning, "a filter toggle"},
        {ID_PB_MESH, "mesh particles", C::FilterMesh, "a filter toggle"},
        {ID_PB_BURST, "bursts", C::FilterBursts, "a filter toggle"},
        {ID_PB_TRACKS, "clip tracks", C::FilterTracks, "a filter toggle"},
        {ID_PB_ALIGN, "alignment combo box", C::Alignment, "a choice with the same items"},
        {ID_PB_CLASS, "class combo box", C::EffectClass, "a choice with the same items"},
        {ID_PB_TREE, "emitter tree (check = draw, fields below)", C::Emitters,
         "one card per emitter: a Draw switch and every field"},
        {ID_PB_INFO, "approximations and statistics", C::Notes, "the notes area and the statistics below it"},
        {ID_PB_PLAY, "Pause / Play", C::Play, "pauses the viewer's own preview"},
        {ID_PB_RESTART, "Restart", C::Restart, "restarts it with the seed"},
        {ID_PB_TIME, "time slider", C::Time, "0 to 10 s in 1/60 s steps; a drag pauses and seeks"},
        {ID_PB_SEED, "seed", C::Seed, "a new seed restarts and runs the statistics again"},
        {ID_PB_SPEED, "speed combo box", C::Speed, "a choice with the same items"},
        {ID_PB_EXPORT, "Export for Unity...", C::Export, "the main window's glTF export, on the picked model"},
        {ID_PB_COPY, "Copy ID", C::CopyId, "the picked row's first cell"},
        {ID_PB_STATS, "Save stats...", C::SaveStats, "the same JSON"},
        {0, "status line", C::Status, "the same text"},
    };
    return k;
}

const std::vector<ParticleControl>& added_particle_controls() {
    using C = ParticleControl;
    static const std::vector<ParticleControl> k = {C::Preview, C::Loop, C::Grid, C::Markers, C::ResetView, C::ShowInBrowser, C::Shake};
    return k;
}

const char* particle_control_label(ParticleControl c) {
    const int i = static_cast<int>(c);
    return i >= 0 && i < kParticleControlCount ? kMeta[i].label : "";
}

// ----------------------------------------------------------------- session --

bool particles_begin() {
    if (g_fx) return true;
    if (!g_app || !g_app->index_loaded || !castlemist::db::is_open() || !g_app->dat_loaded) return false;
    if (!castlemist::tpl::get()) return false;
    g_fx = std::make_unique<Session>();
    g_fx->of = archive_now();
    g_fx->worker = std::make_unique<Worker>(g_fx->mail, g_app->data_gw2.file_info.file_path);
    // The Models scan, resumed from its cache file, as the classic window starts it.
    pb::ScanSource src = pb::dat_model_source();
    if (src.count) {
        const std::string fp = castlemist::db::fingerprint_of(g_app->data_gw2).to_string();
        uint32_t up_to = 0;
        std::vector<pb::ModelRow> rows;
        if (!pb::load_index(pb::fx_index_file(), fp, up_to, rows)) {
            up_to = 0;
            rows.clear();
        }
        g_fx->scan.start(std::move(src), pb::fx_index_file(), fp, up_to, std::move(rows));
    }
    refilter();
    return true;
}

void particles_end() {
    if (!g_fx) return;
    g_fx->scan.stop();   // saves the partial index
    g_fx.reset();
}

bool particles_running() { return g_fx != nullptr; }
bool particles_outdated() { return g_fx && g_fx->of != archive_now(); }

// -------------------------------------------------------------------- list --

const std::vector<ParticleColumn>& particle_columns(ParticleTab tab) {
    static const std::vector<ParticleColumn> models = {{"File ID", 76}, {"Clouds", 52}, {"Emitters", 60}, {"Streaks", 54},
                                                       {"Bolts", 46}, {"Lights", 46},  {"Mesh", 44},     {"Bursts", 50},
                                                       {"Tracks", 50}};
    // Narrow enough that the last one, the longest text, has room in the list as it opens.
    static const std::vector<ParticleColumn> effects = {{"ID", 54},   {"Class", 74}, {"Kind", 36},     {"Model", 62},
                                                        {"Size", 56}, {"Sound", 60}, {"Children", 56}, {"Code name", 60}};
    return tab == ParticleTab::Models ? models : effects;
}

const std::vector<const char*>& particle_alignment_items() {
    static const std::vector<const char*> k = {"Any alignment",   "0: faces alignmentDir",     "1: camera-facing",
                                               "2: faces motion", "3: faces away from motion", "4: along on-screen motion",
                                               "5: axis billboard"};
    return k;
}

const std::vector<const char*>& particle_class_items() {
    static const std::vector<const char*> k = {"Any class", "audio", "compound", "decal", "material", "model", "postproc", "shakespring"};
    return k;
}

const char* particle_search_hint() { return "A number, a range like 1450950-1451100, a pasted list, or an effect's code name"; }

void particles_set_query(const ParticleQuery& q) {
    if (!g_fx) return;
    g_fx->q = q;
    g_fx->q.alignment = std::clamp(q.alignment, 0, static_cast<int>(particle_alignment_items().size()) - 1);
    g_fx->q.effect_class = std::clamp(q.effect_class, 0, static_cast<int>(particle_class_items().size()) - 1);
    if (q.tab == ParticleTab::Effects) start_effects_load();
    refilter();
}

const ParticleQuery& particles_query() {
    static const ParticleQuery none;
    return g_fx ? g_fx->q : none;
}

size_t particles_row_count() {
    if (!g_fx) return 0;
    return g_fx->q.tab == ParticleTab::Models ? g_fx->shown_models.size() : g_fx->shown_effects.size();
}

std::string particles_cell(size_t row, int column) {
    if (!g_fx) return {};
    const Session& s = *g_fx;
    auto n = [](uint32_t v) { return std::to_string(v); };
    if (s.q.tab == ParticleTab::Models) {
        if (row >= s.shown_models.size()) return {};
        const pb::ModelRow& r = s.models[s.shown_models[row]];
        const uint32_t v[9] = {r.fileId, r.clouds, r.emitters, r.streaks, r.lightning, r.lights, r.meshEmitters, r.bursts, r.clipTracks};
        return column >= 0 && column < 9 ? n(v[column]) : std::string();
    }
    if (row >= s.shown_effects.size()) return {};
    const skillfx::EffectRow& r = s.effects[s.shown_effects[row]];
    switch (column) {
    case 0: return n(r.uid);
    case 1: return skillfx::effect_class_name(skillfx::effect_class_of_kind(r.kind));
    case 2: return n(r.kind);
    case 3: return r.model ? n(r.model) : std::string();
    case 4: return skillfx::size_text(r);
    case 5: return r.sound ? n(r.sound) : std::string();
    case 6: return r.children ? n(r.children) : std::string();
    case 7: return r.codename;
    default: return {};
    }
}

uint32_t particles_row_model(size_t row) {
    if (!g_fx) return 0;
    const Session& s = *g_fx;
    if (s.q.tab == ParticleTab::Models) return row < s.shown_models.size() ? s.models[s.shown_models[row]].fileId : 0;
    return row < s.shown_effects.size() ? s.effects[s.shown_effects[row]].plays : 0;
}

// --------------------------------------------------------------- selection --

namespace {
using Shakes = decltype(skillfx::EffectRow::shakes);
void set_shakes(Shakes shakes) {
    g_fx->shakes = !shakes.empty();
    g_fx->player->set_shakes(std::move(shakes));
}
}  // namespace

void particles_select(size_t row) {
    if (!g_fx || row >= particles_row_count()) return;
    Session& s = *g_fx;
    s.picked_tab = s.q.tab;
    s.picked_id = s.q.tab == ParticleTab::Models ? s.models[s.shown_models[row]].fileId : s.effects[s.shown_effects[row]].uid;
    s.picked_row = static_cast<int>(row);
    const uint32_t model = particles_row_model(row);
    const bool effect = s.q.tab == ParticleTab::Effects;
    set_shakes(effect ? s.effects[s.shown_effects[row]].shakes : Shakes{});
    if (model == s.scene.file_id && model != 0) return;   // already on show
    play_model(model);
    if (!model) {
        s.scene.error = effect && !s.effects[s.shown_effects[row]].shakes.empty() ? "This effect shakes the view and names no model."
                                                                                  : "This effect names no model.";
        ++s.scene.serial;
    }
}

void particles_select_model(uint32_t file_id) {
    if (!g_fx || !file_id) return;
    Session& s = *g_fx;
    s.picked_tab = ParticleTab::Models;
    s.picked_id = file_id;
    find_picked();
    set_shakes({});
    if (file_id != s.scene.file_id) play_model(file_id);
}

int particles_selected_row() { return g_fx ? g_fx->picked_row : -1; }

const ParticleScene& particles_scene() {
    static const ParticleScene none;
    return g_fx ? g_fx->scene : none;
}

void particles_show_emitter(size_t index, bool shown) {
    if (!g_fx || index >= g_fx->scene.emitters.size()) return;
    g_fx->scene.emitters[index].shown = shown;
    apply_shown();
}

// ----------------------------------------------------------------- preview --

bool particles_take_frame(ParticleImage& out) {
    if (!g_fx || !g_fx->player->take_frame(g_fx->frame)) return false;
    out.w = g_fx->frame.w;
    out.h = g_fx->frame.h;
    out.rgba.swap(g_fx->frame.rgba);
    return true;
}

void particles_set_view_size(int w, int h) {
    if (g_fx) g_fx->player->set_size(w, h);
}
void particles_orbit(float dyaw, float dpitch) {
    if (g_fx) g_fx->player->orbit(dyaw, dpitch);
}
void particles_zoom(float factor) {
    if (g_fx) g_fx->player->zoom(factor);
}
void particles_reset_view() {
    if (g_fx) g_fx->player->reset_camera();
}

const std::vector<const char*>& particle_speed_items() {
    static const std::vector<const char*> k = {"0.1x", "0.25x", "0.5x", "1x", "2x", "4x"};
    return k;
}

ParticleTransport particles_transport() {
    ParticleTransport t;
    if (!g_fx) return t;
    const Session& s = *g_fx;
    const pv::PlayerStats ps = s.player->stats();
    t.playing = !s.player->paused();
    t.time_step = std::clamp(static_cast<int>(std::lround(ps.time / pv::kStep)), 0, kParticleTimeSteps);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f s", static_cast<double>(ps.time));
    t.time_text = buf;
    t.speed_item = s.speed_item;
    t.seed = s.seed;
    t.loop = s.loop;
    t.replays = ps.looping;
    t.grid = s.grid;
    t.markers = s.markers;
    t.shakes = s.shakes && s.playing != nullptr;
    t.shaking = s.shaking;
    t.cost = s.playing ? pv::cost_line(ps) : std::string();
    t.live = ps.render.live;
    t.drawn = ps.render.drawn;
    return t;
}

void particles_set_playing(bool playing) {
    if (g_fx) g_fx->player->set_paused(!playing);
}

void particles_restart() {
    if (g_fx) g_fx->player->restart();
}

void particles_seek(int step) {
    if (g_fx) g_fx->player->seek(static_cast<float>(std::clamp(step, 0, kParticleTimeSteps)) * pv::kStep);
}

void particles_set_seed(uint32_t seed) {
    if (!g_fx || !seed || seed == g_fx->seed) return;
    Session& s = *g_fx;
    s.seed = seed;
    s.player->set_seed(seed);
    // The same model: the cards and the Draw switches stay; the statistics run again.
    if (s.playing && !s.playing->input.emitters.empty()) {
        s.scene.stats = kRunning;
        s.scene.stats_ready = false;
        ++s.scene.serial;
        Job j;
        j.gen = s.gen;
        j.scene = s.playing;
        j.seed = seed;
        s.worker->post(std::move(j));
    }
}

void particles_set_speed_item(int item) {
    if (!g_fx || item < 0 || item >= static_cast<int>(sizeof kSpeeds / sizeof kSpeeds[0])) return;
    g_fx->speed_item = item;
    g_fx->player->set_speed(kSpeeds[item]);
}

void particles_set_loop(bool on) {
    if (!g_fx) return;
    g_fx->loop = on;
    g_fx->player->set_loop(on);
}

void particles_set_view_options(bool grid, bool markers) {
    if (!g_fx) return;
    g_fx->grid = grid;
    g_fx->markers = markers;
    g_fx->player->set_options(grid, markers);
}

void particles_set_shaking(bool on) {
    if (!g_fx) return;
    g_fx->shaking = on;
    g_fx->player->set_shaking(on);
    if (on && !g_fx->player->paused()) g_fx->player->restart();   // it is over a moment after the start
}

// ----------------------------------------------------------------- actions --

bool particles_copy_id(HWND owner) {
    if (!g_fx || g_fx->picked_row < 0) return false;
    const std::wstring text = utf8_to_wide(particles_cell(static_cast<size_t>(g_fx->picked_row), 0));
    if (text.empty() || !OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        std::memcpy(GlobalLock(h), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
    }
    CloseClipboard();
    if (ok) say("Copied " + wide_to_utf8(text));
    return ok;
}

void particles_save_stats(HWND owner) {
    if (!g_fx) return;
    wchar_t file[MAX_PATH] = L"fx_stats.json";
    OPENFILENAMEW of{};
    of.lStructSize = sizeof of;
    of.hwndOwner = owner;
    of.lpstrFilter = L"JSON\0*.json\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&of) || !g_fx) return;
    pb::write_stats_json(std::filesystem::path(file), g_fx->stats, g_fx->seed, g_fx->approximations);
    say("Statistics saved to " + wide_to_utf8(file));
}

bool particles_show_in_browser() {
    if (!g_fx || !g_fx->scene.file_id) return false;
    pb::show_model_in_preview(g_fx->scene.file_id);
    say("Model " + std::to_string(g_fx->scene.file_id) + " opened in the browser");
    return true;
}

bool particles_export() {
    if (!g_fx || !g_fx->scene.file_id || !g_app) return false;
    Session& s = *g_fx;
    const uint32_t file = s.scene.file_id;
    if (main_preview_shows(file)) {
        PostMessageW(g_app->hwnd_main, WM_COMMAND, ID_FILE_EXPORT_GLTF_MODEL, 0);
        return true;
    }
    // The export is the main window's, of the model its preview shows: open it there
    // first (as picking the row did in the classic browser), then export.
    pb::show_model_in_preview(file);
    s.export_file = file;
    s.export_until = Clock::now() + std::chrono::seconds(60);
    say("Opening model " + std::to_string(file) + " in the browser for the export...");
    return true;
}

// ------------------------------------------------------------------- pulse --

ParticlePulse particles_pulse() {
    ParticlePulse out;
    if (!g_fx) return out;
    Session& s = *g_fx;
    std::optional<LoadResult> load;
    std::optional<StatsResult> stats;
    bool effects_done = false;
    std::shared_ptr<cntc::PackSet> effects;
    std::string effects_error;
    {
        std::lock_guard<std::mutex> l(s.mail->m);
        load.swap(s.mail->load);
        stats.swap(s.mail->stats);
        if (s.mail->effects_done) {
            effects_done = true;
            s.mail->effects_done = false;
            effects.swap(s.mail->effects);
            effects_error.swap(s.mail->effects_error);
        }
    }
    const uint64_t serial = s.scene.serial;
    if (load) take_load(std::move(*load));
    if (stats) take_stats(std::move(*stats));
    out.scene = s.scene.serial != serial;

    if (effects_done) {
        s.effects_loading = false;
        if (effects) s.effects = pb::classified_effect_rows(*effects);
        else s.effects_error = effects_error.empty() ? "the game's content files could not be read" : effects_error;
        if (s.q.tab == ParticleTab::Effects) {
            refilter();
            out.rows = true;
        }
    }
    // The scan's rows, about three times a second while it runs, and once more when it ends.
    const bool running = s.scan.running();
    if (s.q.tab == ParticleTab::Models && ((running && ++s.pulses % 3 == 0) || running != s.scan_was_running)) {
        if (s.scan.snapshot().size() != s.models_at_filter) {
            refilter();
            out.rows = true;
        }
    }
    s.scan_was_running = running;

    if (s.export_file) {
        if (s.export_file != s.scene.file_id || Clock::now() > s.export_until) {
            if (s.export_file == s.scene.file_id) say("The browser did not show the model in time: export it from File > Export.");
            s.export_file = 0;
        } else if (main_preview_shows(s.export_file)) {
            s.export_file = 0;
            s.notice.clear();
            PostMessageW(g_app->hwnd_main, WM_COMMAND, ID_FILE_EXPORT_GLTF_MODEL, 0);
        }
    }
    return out;
}

std::string particles_status() {
    if (!g_fx) return {};
    const Session& s = *g_fx;
    if (!s.notice.empty() && Clock::now() < s.notice_until) return s.notice;
    if (s.q.tab == ParticleTab::Models)
        return format_count(s.shown_models.size()) + " of " + format_count(s.models.size()) + " models with effects" +
               (s.scan.running() ? ". Still looking: " + format_count(s.scan.done()) + " of " + format_count(s.scan.total()) + " models read" : "");
    if (s.effects_loading) return "Reading the effects...";
    if (!s.effects_error.empty()) return "No effects: " + s.effects_error;
    return format_count(s.shown_effects.size()) + " of " + format_count(s.effects.size()) + " effects";
}

} // namespace castlemist::ui::shell
