/// @file
/// @brief The shell's bar over a model's collision file (shell_model_collision.h).

#include "shell_model_collision.h"

#include "shell_app.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"

#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

const char kColourNote[] = "Each part has its own color. Red lines are blockers. Gray is the model.";

} // namespace

ModelCollisionViewer::ModelCollisionViewer(App& app) : app_(app) {
    cm::ModelCollisionSession::Env env;
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    env.show = [](std::shared_ptr<ModelPreview> model, bool wireframe) { cm::model_collision_show(std::move(model), wireframe); };
    session_ = std::make_unique<cm::ModelCollisionSession>(std::move(env));

    const auto& v = app_.ui->global<ModelCollisionView>();
    // A menu runs a loop of its own, and opening an entry closes this one: both from
    // the event loop, not from inside the click.
    auto later = [this](std::function<void()> f) {
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    v.on_state_open([this, later](float x, float y) { later([this, x, y] { open_state_menu(x, y); }); });
    v.on_toggle_blockers([this] {
        if (session_) session_->set_blockers(!session_->state().blockers);
    });
    v.on_toggle_wireframe([this] {
        if (session_) session_->set_wireframe(!session_->state().wireframe);
    });
    v.on_toggle_model([this] {
        if (session_) session_->set_model_on(!session_->state().model_on);
    });
    v.on_open_model([this, later] { later([this] { open_model(); }); });
    v.on_reset_view([] { cm::model_collision_reset_view(); });
}

ModelCollisionViewer::~ModelCollisionViewer() { shutdown(); }

void ModelCollisionViewer::shutdown() {
    alive_.reset();
    session_.reset();   // joins the worker
}

void ModelCollisionViewer::entry_opened() {
    if (!session_ || !session_->state().open) return;
    if (base_) cameras_[base_] = castlemist::render::camera();
    base_ = 0;
    session_->close();
    cm::model_collision_leave();
}

void ModelCollisionViewer::entry_applied(uint32_t base, int kind) {
    if (!session_) return;
    cm::ModelCollisionEntry e = kind == 67 ? cm::model_collision_entry() : cm::ModelCollisionEntry{};
    if (!e.doc) {
        entry_opened();
        return;
    }
    cm::model_collision_enter();
    session_->open(std::move(e.doc), std::move(e.link), e.links_known, std::move(e.dat_path), base,
                   std::move(e.unknown_why));
    base_ = base;
    if (const auto it = cameras_.find(base); it != cameras_.end())
        castlemist::render::set_camera(it->second);
    else
        cm::model_collision_reset_view();   // stood up and whole, not edge-on
}

const cm::ModelCollisionState* ModelCollisionViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool ModelCollisionViewer::settled() const { return !session_ || (session_->idle() && !session_->state().model_loading); }

void ModelCollisionViewer::sync() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::ModelCollisionState& s = session_->state();
    const auto& v = app_.ui->global<ModelCollisionView>();
    v.set_summary(ss(s.summary));
    const size_t row = static_cast<size_t>(s.state_row);
    v.set_state_text(ss(row < s.states.size() ? s.states[row] : std::string()));
    v.set_has_states(s.states.size() > 1);
    v.set_has_blockers(s.has_blockers);
    v.set_blockers(s.blockers);
    v.set_wireframe(s.wireframe);
    v.set_has_model(s.model_file_id != 0);
    v.set_model_on(s.model_on);
    v.set_model_loading(s.model_loading);
    v.set_model_note(ss(s.model_note));
    v.set_model_problem(s.open && (s.model_failed || !s.model_file_id));
    v.set_note(ss(!s.open ? std::string() : !s.empty_note.empty() ? s.empty_note : !s.state_note.empty() ? s.state_note : std::string(kColourNote)));
}

void ModelCollisionViewer::open_state_menu(float x, float y) {
    if (!session_ || app_.quitting) return;
    const cm::ModelCollisionState& s = session_->state();
    if (!s.open || s.states.size() < 2) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (size_t i = 0; i < s.states.size(); ++i) {
        // Long lists break into columns of 40, as the model toolbar's do.
        const UINT flags = MF_STRING | (static_cast<int>(i) == s.state_row ? MF_CHECKED : 0) |
                           (i && i % 40 == 0 ? MF_MENUBARBREAK : 0);
        AppendMenuW(menu, flags, i + 1, wide(s.states[i]).c_str());
    }
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && session_) session_->set_state(static_cast<int>(pick) - 1);
}

void ModelCollisionViewer::open_model() {
    if (!session_) return;
    const uint32_t base = cm::model_collision_base_of(session_->state().model_file_id);
    if (base) app_.open_base(base);
}

} // namespace castlemist::shell
