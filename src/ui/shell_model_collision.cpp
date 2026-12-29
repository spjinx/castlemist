/// @file
/// @brief The model collision viewer's session and its bridge to the classic pane
///        (castlemist/ui/shell_model_collision.h).

#include "castlemist/ui/shell_model_collision.h"

#include "detail/app_state.h"

#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;

namespace {

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string count_text(size_t n, const char* one, const char* many) {
    return grouped(n) + " " + (n == 1 ? one : many);
}

std::string leaf(const std::string& path) {
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

const char kDot[] = " \xC2\xB7 ";

} // namespace

struct ModelCollisionSession::Impl : std::enable_shared_from_this<ModelCollisionSession::Impl> {
    Env env;
    ModelCollisionState state;                       // UI thread
    std::shared_ptr<const ex::CollisionDoc> doc;     // UI thread
    std::shared_ptr<const ModelPreview> overlay;     // UI thread: the model, once loaded
    bool overlay_failed = false;
    /// Bumps on every open and close. A load's result is taken only with the ticket
    /// it was started under: a late one cannot land in a newer entry.
    uint64_t ticket = 0;
    bool dead = false;

    struct Job {
        uint64_t ticket = 0;
        uint32_t file_id = 0;
        std::string dat_path;
    };
    std::mutex m;
    std::condition_variable cv;
    std::optional<Job> pending;   // only the newest request is kept
    bool busy = false;
    bool quit = false;
    std::thread worker;
    std::string dat_path;         // UI thread: the open entry's archive
    // The worker's own read of the archive (the UI thread's may be replaced under it).
    std::unique_ptr<Gw2Dat> dat;
    std::string dat_open_path;
    std::pair<uintmax_t, std::filesystem::file_time_type> dat_stamp{};   // a patched archive is read again

    struct Picks {
        int state_row = 0;
        bool blockers = true, wireframe = false, model_on = false;
    };
    uint32_t key = 0;                // UI thread: the open entry's
    std::map<uint32_t, Picks> kept;  // what each entry was left with

    void keep_picks() {
        if (state.open && key) kept[key] = {state.state_row, state.blockers, state.wireframe, state.model_on};
    }

    void touch() {
        ++state.serial;
        if (env.changed) env.changed();
    }

    void describe_model() {
        ModelCollisionState& s = state;
        s.model_shown = s.model_on && overlay != nullptr;
        s.model_failed = overlay_failed;
        if (!s.model_file_id) return;   // open() wrote why there is none
        const std::string name = "Model " + std::to_string(s.model_file_id) +
                                 (s.model_path.empty() ? "" : std::string(kDot) + leaf(s.model_path));
        if (s.model_loading) s.model_note = "Loading model " + std::to_string(s.model_file_id) + "...";
        else if (overlay_failed) s.model_note = "Model " + std::to_string(s.model_file_id) + " could not be read.";
        else s.model_note = name;
    }

    void draw() {
        if (!doc) return;
        const int in_state = state.state_row - 1;
        state.state_note = state.empty_note.empty() && ex::collision_view_parts(doc->data, in_state).empty() &&
                                   ex::collision_view_blockers(doc->data, in_state).empty()
                               ? "Nothing is solid in this state."
                               : "";
        if (!env.show) return;
        ex::CollisionView view;
        view.state = state.state_row - 1;
        view.blockers = state.blockers;
        view.overlay = state.model_on ? overlay.get() : nullptr;
        env.show(ex::build_collision_preview(doc->data, view), state.wireframe);
    }

    void start_load() {
        state.model_loading = true;
        {
            std::lock_guard<std::mutex> lk(m);
            pending = Job{ticket, state.model_file_id, dat_path};
            if (!worker.joinable()) worker = std::thread([this] { run(); });
        }
        cv.notify_all();
    }

    // ---- worker ----
    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lk(m);
                busy = false;
                cv.notify_all();
                cv.wait(lk, [this] { return quit || pending.has_value(); });
                if (quit) return;
                job = std::move(*pending);
                pending.reset();
                busy = true;
            }
            std::shared_ptr<ModelPreview> model;
            // Nothing may reach std::terminate from here, allocation failures included.
            try {
                model = env.load ? env.load(job.file_id) : load_from_archive(job);
            } catch (...) {
                model.reset();
            }
            const std::weak_ptr<Impl> weak = weak_from_this();
            if (env.post)
                env.post([weak, ticket = job.ticket, model = std::move(model)]() mutable {
                    if (auto self = weak.lock()) self->loaded(ticket, std::move(model));
                });
        }
    }

    std::shared_ptr<ModelPreview> load_from_archive(const Job& job) {
        if (job.dat_path.empty()) return nullptr;
        const std::filesystem::path file(std::u8string(job.dat_path.begin(), job.dat_path.end()));
        std::error_code ec;
        std::pair<uintmax_t, std::filesystem::file_time_type> stamp;
        stamp.first = std::filesystem::file_size(file, ec);
        stamp.second = std::filesystem::last_write_time(file, ec);
        if (!dat || dat_open_path != job.dat_path || stamp != dat_stamp) {
            dat.reset();
            auto opened = std::make_unique<Gw2Dat>();
            load_dat_file(*opened, job.dat_path);
            dat = std::move(opened);
            dat_open_path = job.dat_path;
            dat_stamp = stamp;
        }
        ModelLoadOptions opts;
        opts.wantGame = false;         // drawn in plain grey: no shaders,
        opts.decodeTextures = false;   // no textures,
        opts.resolveAnimImports = false;   // and at rest
        opts.clothMeshes = true;
        return load_model_by_fileid(*dat, job.file_id, opts);
    }

    // ---- UI thread ----
    void loaded(uint64_t job_ticket, std::shared_ptr<ModelPreview> model) {
        if (dead || job_ticket != ticket || !state.open) return;   // another entry since
        state.model_loading = false;
        overlay_failed = !model || model->meshes.empty();
        overlay = overlay_failed ? nullptr : std::move(model);
        if (overlay_failed) state.model_on = false;
        describe_model();
        if (state.model_shown) draw();   // the frame grows to hold the model
        touch();
    }
};

ModelCollisionSession::ModelCollisionSession(Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

ModelCollisionSession::~ModelCollisionSession() {
    Impl& i = *impl_;
    i.dead = true;
    {
        std::lock_guard<std::mutex> lk(i.m);
        i.quit = true;
    }
    i.cv.notify_all();
    if (i.worker.joinable()) i.worker.join();
}

const ModelCollisionState& ModelCollisionSession::state() const { return impl_->state; }

void ModelCollisionSession::open(std::shared_ptr<const ex::CollisionDoc> doc,
                                 std::optional<castlemist::db::CollisionModelLink> link, bool links_known,
                                 std::string dat_path, uint32_t key, std::string unknown_why) {
    Impl& i = *impl_;
    i.keep_picks();
    i.key = key;
    ++i.ticket;
    const uint64_t serial = i.state.serial;
    i.state = {};
    i.state.serial = serial;
    i.overlay.reset();
    i.overlay_failed = false;
    i.doc = std::move(doc);
    i.dat_path = std::move(dat_path);
    {
        std::lock_guard<std::mutex> lk(i.m);
        i.pending.reset();
    }
    if (!i.doc) {
        i.touch();
        return;
    }
    const castlemist::format::ModelCollision& c = i.doc->data;
    ModelCollisionState& s = i.state;
    s.open = true;
    s.states.push_back("All parts");
    for (size_t k = 0; k < c.states.size(); ++k) s.states.push_back(ex::collision_state_label(c, k));
    s.has_blockers = !c.blockers.empty();
    s.facts = ex::collision_facts(c);
    s.summary = count_text(c.parts.size(), "part", "parts") + kDot + count_text(c.triangles(), "triangle", "triangles");
    if (!c.blockers.empty()) s.summary += kDot + count_text(c.blockers.size(), "blocker", "blockers");
    if (!c.states.empty()) s.summary += kDot + count_text(c.states.size(), "state", "states");
    if (c.triangles() == 0 && c.blockers.empty()) s.empty_note = "This file has no collision shapes.";
    if (link && link->model_file_id) {
        s.model_file_id = link->model_file_id;
        s.model_path = link->asset_path;
    } else {
        s.model_note = links_known             ? "No model uses this collision file."
                       : !unknown_why.empty() ? unknown_why
                                              : "The model is not known: the index has no collision links. Rebuild the index to get them.";
    }
    if (const auto it = i.kept.find(key); key && it != i.kept.end()) {
        const Impl::Picks p = it->second;
        if (static_cast<size_t>(p.state_row) < s.states.size()) s.state_row = p.state_row;
        s.blockers = p.blockers;
        s.wireframe = p.wireframe;
        s.model_on = p.model_on && s.model_file_id;
        if (s.state_row || !s.blockers || s.wireframe) i.draw();
        if (s.model_on) i.start_load();
    }
    i.describe_model();
    i.touch();
}

void ModelCollisionSession::close() {
    Impl& i = *impl_;
    if (!i.state.open && !i.doc) return;
    i.keep_picks();
    ++i.ticket;
    {
        std::lock_guard<std::mutex> lk(i.m);
        i.pending.reset();
    }
    const uint64_t serial = i.state.serial;
    i.state = {};
    i.state.serial = serial;
    i.doc.reset();
    i.overlay.reset();
    i.overlay_failed = false;
    i.touch();
}

void ModelCollisionSession::set_state(int row) {
    Impl& i = *impl_;
    if (!i.state.open || row < 0 || static_cast<size_t>(row) >= i.state.states.size() || row == i.state.state_row) return;
    i.state.state_row = row;
    i.draw();
    i.touch();
}

void ModelCollisionSession::set_blockers(bool on) {
    Impl& i = *impl_;
    if (!i.state.open || on == i.state.blockers) return;
    i.state.blockers = on;
    i.draw();
    i.touch();
}

void ModelCollisionSession::set_wireframe(bool on) {
    Impl& i = *impl_;
    if (!i.state.open || on == i.state.wireframe) return;
    i.state.wireframe = on;
    i.draw();
    i.touch();
}

void ModelCollisionSession::set_model_on(bool on) {
    Impl& i = *impl_;
    ModelCollisionState& s = i.state;
    if (!s.open || !s.model_file_id || on == s.model_on) return;
    s.model_on = on;
    if (on && !i.overlay && !s.model_loading) {
        i.overlay_failed = false;
        i.start_load();   // drawn when it lands (Impl::loaded)
    }
    const bool was_shown = s.model_shown;
    i.describe_model();
    if (s.model_shown != was_shown) i.draw();
    i.touch();
}

void ModelCollisionSession::drain() {
    Impl& i = *impl_;
    std::unique_lock<std::mutex> lk(i.m);
    i.cv.wait(lk, [&i] { return !i.busy && !i.pending.has_value(); });
}

bool ModelCollisionSession::idle() const {
    Impl& i = *impl_;
    std::lock_guard<std::mutex> lk(i.m);
    return !i.busy && !i.pending.has_value();
}

// ----------------------------------------------------------------- bridge --

int model_collision_doc_kind() {
    return g_app && g_app->has_loaded_entry && g_app->current_entry().collision ? 1 : 0;
}

ModelCollisionEntry model_collision_entry() {
    ModelCollisionEntry e;
    if (!model_collision_doc_kind()) return e;
    e.doc = g_app->current_entry().collision;
    if (g_app->dat_loaded) e.dat_path = g_app->data_gw2.file_info.file_path;
    // A loose file has no fileId to look up.
    if (!g_app->dat_loaded || !g_app->loose_path.empty()) e.unknown_why = "This file was opened on its own, so its model is not known.";
    else if (!castlemist::db::is_open()) e.unknown_why = "The model shows once the index is open.";
    if (g_app->dat_loaded && g_app->loose_path.empty() && castlemist::db::is_open() &&
        castlemist::db::status().clue_tables) {
        e.links_known = true;
        for (uint32_t file_id : get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1)) {
            e.link = castlemist::db::collision_model_link(file_id);
            if (e.link) break;
        }
    }
    return e;
}

namespace {
bool g_entered = false;
castlemist::render::ColorBy g_saved_color_by = castlemist::render::ColorBy::Off;
castlemist::render::GizmoMode g_saved_gizmo = castlemist::render::GizmoMode::None;
bool g_saved_game11 = false;
} // namespace

void model_collision_enter() {
    if (!g_app) return;
    if (!g_entered) {
        g_entered = true;
        g_saved_color_by = castlemist::render::color_by();
        g_saved_gizmo = castlemist::render::gizmo_mode();
        g_saved_game11 = g_app->bgfx_view_active;
    }
    // Nothing here moves the shapes, and there is no button to put them back.
    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::None);
    // The parts' colours are the picture: no colour-by view over them (put back on leave).
    castlemist::render::set_color_by(castlemist::render::ColorBy::Off);
    castlemist::render::set_grid_under_feet(true);   // the start view stands the shapes up
    // "Game 1:1" reads MODL files only; its surface would stay empty.
    if (g_app->bgfx_view_active) {
        const auto mode = g_app->model_mode;
        set_model_mode(castlemist::render::RenderMode::Full);
        g_app->model_mode = mode;
    }
    // Solid colours whatever mode the last model was left in. g_app->model_mode keeps
    // that mode, and the next model's apply puts it back.
    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

void model_collision_leave() {
    if (!g_entered) return;
    g_entered = false;
    castlemist::render::set_color_by(g_saved_color_by);
    castlemist::render::set_grid_under_feet(false);
    castlemist::render::set_gizmo_mode(g_saved_gizmo);
    if (g_saved_game11 && g_app) {   // the next model opens in it again
        g_app->bgfx_view_active = true;
        g_app->bgfx_model_loaded = false;
        if (g_app->hwnd_mode_gw2bgfx) SendMessageW(g_app->hwnd_mode_gw2bgfx, BM_SETCHECK, BST_CHECKED, 0);
    }
    g_saved_game11 = false;
}

/// The shape model_collision_reset_view() fits the home view to.
static float home_aspect() {
    RECT rc{};
    float aspect = 1.0f;
    if (g_app->hwnd_model && GetClientRect(g_app->hwnd_model, &rc) && rc.bottom > 0)
        aspect = static_cast<float>(rc.right) / static_cast<float>(rc.bottom);
    return std::min(aspect, 1.0f);
}

void model_collision_show(std::shared_ptr<ModelPreview> model, bool wireframe) {
    if (!model || !model_collision_doc_kind()) return;
    namespace r = castlemist::render;
    const r::Camera camera = r::camera();
    g_app->current_entry().model = model;   // what the glTF export and the info panel read
    r::set_model(*model);
    r::clear_environment_rig();
    r::set_mode(wireframe ? r::RenderMode::Wireframe : r::RenderMode::Full);
    r::set_show_skeleton(false);
    // The same turn and zoom as before: the zoom is in units of the frame, and the
    // frame is the whole file's whatever is shown. The home view first: a camera still there
    // goes on following the window.
    r::home_view(home_aspect());
    r::set_camera(camera);
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, model.get());
    populate_lod_controls();
    request_entry_info_refresh();
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

void model_collision_reset_view() {
    if (!model_collision_doc_kind()) return;
    castlemist::render::home_view(home_aspect());
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

uint32_t model_collision_base_of(uint32_t file_id) {
    if (!g_app || !g_app->dat_loaded || !file_id) return 0;
    return get_by_base_id(g_app->data_gw2, file_id);
}

} // namespace castlemist::ui::shell
