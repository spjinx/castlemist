/// @file
/// @brief The emote card's 3D view (shell_emote_play.h).

#include "shell_emote_play.h"

#include "shell_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

namespace {

constexpr int kEmoteViewKind = 51;  ///< ui/shell.slint, PreviewPane.kind
constexpr float kLongestTick = 0.1f;

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }

} // namespace

EmotePlayer::EmotePlayer(App& app) : app_(app) {
    cm::EmotePlaySession::Env env;
    env.open = [shared = shared_] {
        std::lock_guard<std::mutex> lock(shared->m);
        const Archive& a = shared->archive;
        return a.dat_path.empty() || !a.tpl ? nullptr : cm::emote_dat_source(a.dat_path, a.tpl, a.models);
    };
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { changed(); };
    session_ = std::make_unique<cm::EmotePlaySession>(std::move(env));
    app_.ui->global<AnimDocsView>().set_play_loop(loop_);
}

EmotePlayer::~EmotePlayer() { shutdown(); }

void EmotePlayer::shutdown() {
    alive_.reset();
    clock_timer_.stop();
    surface_.reset();
    session_.reset();  // a load under way ends by itself (shutdown_tail waits for it)
}

const cm::EmotePlay* EmotePlayer::on_show() const {
    const cm::EmotePlay* p = session_ ? session_->state().play.get() : nullptr;
    return p && p->why == cm::EmoteWhy::Ok && surface_ && surface_->has_model() ? p : nullptr;
}

float EmotePlayer::elapsed() const {
    const cm::EmotePlay* p = on_show();
    return p ? cm::emote_elapsed(p->parts, clock_) : 0.0f;
}

// ------------------------------------------------------------------ clicks --

void EmotePlayer::open(Archive archive) {
    if (!session_) return;
    leave();
    std::lock_guard<std::mutex> lock(shared_->m);
    shared_->archive = std::move(archive);
}

void EmotePlayer::play(int row, const cm::EmoteAsk& ask, float bar) {
    if (!session_) return;
    if (row == row_ && on_show()) {
        clock_ = {0, 0, true};
        start_clock();
        return;
    }
    row_ = row;
    bar_ = bar > 0 ? bar : 1.0f;
    leaving_ = false;
    used_ = true;
    session_->play(ask);
}

void EmotePlayer::toggle_play() {
    const cm::EmotePlay* p = on_show();
    if (!p) return;
    if (clock_.playing) {
        clock_.playing = false;
    } else {
        // Stopped at the end: from the top again.
        if (cm::emote_elapsed(p->parts, clock_) >= p->seconds() - 1e-3f) clock_ = {};
        clock_.playing = true;
    }
    start_clock();
}

void EmotePlayer::toggle_loop() {
    loop_ = !loop_;
    app_.ui->global<AnimDocsView>().set_play_loop(loop_);
}

void EmotePlayer::reset_view() {
    if (surface_) surface_->reset_view();
}

void EmotePlayer::stop() {
    if (!session_) return;
    row_ = -1;
    clear_view();
    session_->stop();
    changed();
}

void EmotePlayer::leave() {
    if (!session_) return;
    leaving_ = false;
    if (!used_) return;  // nothing played since the last time
    used_ = false;
    row_ = -1;
    clear_view();
    surface_.reset();
    session_->release();
    changed();
}

void EmotePlayer::clear_view() {
    clock_timer_.stop();
    clock_ = {};
    body_file_ = 0;
    shown_ = false;
    if (!surface_) return;
    // A click on the view gave it the keys: the page takes them back.
    const bool focused = had_focus_ || GetFocus() == surface_->window();
    had_focus_ = false;
    surface_->hide();
    surface_->set_model(nullptr);
    if (focused) app_.focus_shell();
}

// ------------------------------------------------------------------- state --

void EmotePlayer::changed() {
    if (!session_ || !alive_ || app_.quitting) return;
    const cm::EmotePlayState& s = session_->state();
    const auto& v = app_.ui->global<AnimDocsView>();
    std::string status, error;
    if (s.busy) {
        // The body before it stays, still, until this one is there.
        clock_timer_.stop();
        clock_ = {};
        status = s.status;
    } else if (s.play && s.play->why == cm::EmoteWhy::Ok) {
        const cm::EmotePlay& p = *s.play;
        if (!surface_) surface_ = castlemist::ui::ModelSurface::create(app_.top);
        if (surface_) {
            surface_->set_model(p.body, /*keep_view=*/body_file_ == p.body_file);
            surface_->set_clips(*p.clips);
            body_file_ = p.body_file;
            clock_ = {0, 0, true};
            status = p.label + " \xC2\xB7 " + p.clip_names + (p.note.empty() ? "" : " \xC2\xB7 " + p.note);
        } else {
            error = "The 3D view could not start: Direct3D 11 is not available.";
        }
    } else if (s.play) {
        clear_view();
        error = s.play->message;
    }
    v.set_play_row(row_);
    v.set_play_busy(s.busy);
    v.set_play_status(ss(status));
    v.set_play_error(ss(error));
    v.set_play_ready(on_show() != nullptr);
    start_clock();
    place_view();
}

// ------------------------------------------------------------------- clock --

void EmotePlayer::start_clock() {
    last_tick_ = Clock::now();
    push_clock();
    if (clock_.playing && on_show())
        clock_timer_.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [this] { tick(); });
    else
        clock_timer_.stop();
}

void EmotePlayer::tick() {
    const Clock::time_point now = Clock::now();
    const float dt = std::chrono::duration<float>(now - last_tick_).count();
    last_tick_ = now;
    place_view();  // a minimized window draws no frame that would ask for it
    const cm::EmotePlay* p = on_show();
    if (!p || !clock_.playing) {
        clock_timer_.stop();
        return;
    }
    if (!shown_) return;  // covered: it waits
    clock_ = cm::emote_advance(p->parts, clock_, std::min(dt, kLongestTick), loop_);
    if (!clock_.playing) clock_timer_.stop();
    push_clock();
}

void EmotePlayer::push_clock() {
    const auto& v = app_.ui->global<AnimDocsView>();
    const cm::EmotePlay* p = on_show();
    v.set_playing(p && clock_.playing);
    if (!p) {
        v.set_play_pos(0);
        v.set_play_time("");
        return;
    }
    const cm::EmotePart& part = p->parts[static_cast<size_t>(clock_.part)];
    surface_->pose_clip(part.clip, cm::emote_clip_time(part, clock_.time));
    v.set_play_pos(cm::emote_bar_pos(p->parts, clock_) * bar_);
    char b[48];
    std::snprintf(b, sizeof b, "%.2f / %.2f s", static_cast<double>(cm::emote_elapsed(p->parts, clock_)),
                  static_cast<double>(p->seconds()));
    v.set_play_time(b);
}

// ------------------------------------------------------------------- place --

void EmotePlayer::place_view() {
    if (!session_ || !alive_ || !used_) return;
    cm::EmoteViewFacts f;
    f.has_entry = app_.ui->get_has_entry();
    f.emote_page = app_.view_kind == kEmoteViewKind && app_.ui->get_preview_tab() == 0;
    f.selected = app_.ui->global<AnimDocsView>().get_current() >= 0;
    f.overlay = app_.ui->get_overlay_open();
    f.minimized = IsIconic(app_.top) != FALSE;
    f.has_body = surface_ && surface_->has_model();
    if (cm::emote_view_left(f)) {
        if (surface_) {
            had_focus_ = had_focus_ || GetFocus() == surface_->window();  // leave() hands it back
            surface_->hide();
        }
        shown_ = false;
        if (leaving_) return;
        // This may run inside a frame: no window and no property goes away here.
        leaving_ = true;
        slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_)] {
            if (!alive.expired() && leaving_) leave();
        });
        return;
    }
    leaving_ = false;
    const float s = app_.ui->window().scale_factor();
    const auto px = [s](float v) { return static_cast<LONG>(std::lround(v * s)); };
    RECT r;
    r.left = px(app_.ui->get_emote_x());
    r.top = px(app_.ui->get_emote_y());
    r.right = px(app_.ui->get_emote_x() + app_.ui->get_emote_w());
    r.bottom = px(app_.ui->get_emote_y() + app_.ui->get_emote_h());
    shown_ = cm::emote_view_shown(f) && r.right - r.left >= 8 && r.bottom - r.top >= 8;
    if (!surface_) return;
    if (shown_) surface_->place(r);
    else surface_->hide();
}

} // namespace castlemist::shell
