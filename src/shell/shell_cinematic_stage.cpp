/// @file
/// @brief The cinematic viewer's "3D" tab (shell_cinematic_stage.h).

#include "shell_cinematic_stage.h"

#include "shell_app.h"
#include "shown_text.h"

#include "castlemist/extract/movie_subtitles.h"
#include "castlemist/ui/shell_cinematic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace castlemist::shell {
namespace {

namespace cm = castlemist::ui::shell;
namespace ex = castlemist::extract;
namespace rn = castlemist::render;

constexpr float kMostWidth = 1920.0f;   // physical px drawn; a wider pane scales it up
constexpr float kLook = 0.0045f;        // radians a pixel of drag

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

std::string clock_text(double s) {
    char b[32];
    const int tenths = static_cast<int>(std::floor(std::max(0.0, s) * 10.0 + 0.5));
    std::snprintf(b, sizeof b, "%d:%02d.%d", tenths / 600, tenths / 10 % 60, tenths % 10);
    return b;
}

} // namespace

CinematicStage::CinematicStage(App& app, Voice voice) : app_(app), voice_(std::move(voice)) { wire(); }
CinematicStage::~CinematicStage() { shutdown(); }

void CinematicStage::shutdown() {
    alive_.reset();
    timer_.stop();
    music_.close();
    if (!player_) return;
    player_.reset();
    // The program ends: no thread may outlive it.
    cm::CinematicPlayer::wait_idle(std::chrono::seconds(20));
}

void CinematicStage::wire() {
    const auto& v = app_.ui->global<CineView>();
    v.on_stage_load([this] { load(); });
    v.on_stage_cancel([this] {
        if (player_) player_->cancel();
    });
    v.on_stage_play([this] { toggle_play(); });
    v.on_stage_seek([this](float at) {
        if (player_) seek(static_cast<double>(at) * player_->play().length);
    });
    v.on_stage_camera([this](bool free) { set_free(free); });
    v.on_stage_shading_picked([this](int look) { set_look(cm::cinematic_look_from(look)); });
    v.on_stage_look([this](float dx, float dy) {
        if (!free_) set_free(true);
        yaw_ -= dx * kLook;
        pitch_ = std::clamp(pitch_ - dy * kLook, -1.55f, 1.55f);
        dirty_ = true;
        wake();
    });
    v.on_stage_wheel([this](float dy) {
        if (!player_) return;
        if (!free_) set_free(true);
        const rn::WorldCamera c = camera();
        const float step = std::clamp(player_->state().size, 40.0f, 4000.0f) * 0.25f * std::clamp(dy / 60.0f, -4.0f, 4.0f);
        for (int k = 0; k < 3; ++k) pos_[k] += c.fwd[k] * step;
        dirty_ = true;
        wake();
    });
    v.on_stage_key([this](int bit, bool down) {
        keys_ = down ? keys_ | bit : keys_ & ~bit;
        if (bit < 0) keys_ = 0;
        if ((keys_ & 63) && !free_) set_free(true);
        wake();
    });
    v.on_stage_resized([this](float w, float h) {
        const float scale = std::max(0.25f, app_.ui->window().scale_factor());
        w *= scale;
        h *= scale;
        const float k = std::min(1.0f, kMostWidth / std::max(1.0f, w));
        width_ = static_cast<int>(w * k);
        height_ = static_cast<int>(h * k);
        dirty_ = true;
        wake();
    });
}

void CinematicStage::set_scene(std::shared_ptr<const ex::CinematicView> view, int sequence, const std::string& dat_path) {
    if (view == view_ && sequence == sequence_ && dat_path == dat_path_) return;
    stop_voice();
    music_.close();
    playing_ = false;
    timer_.stop();
    if (player_) player_->close();
    view_ = std::move(view);
    sequence_ = sequence;
    dat_path_ = dat_path;
    loaded_ = false;
    free_ = placed_ = false;
    keys_ = 0;
    time_ = 0.0;
    cues_.clear();
    if (view_)
        for (const ex::MovieCue& c : ex::movie_cues(*view_, sequence))
            if (c.text >= 0 && static_cast<size_t>(c.text) < view_->text.size())
                cues_.push_back({c.from, c.to, c.text, view_->text[static_cast<size_t>(c.text)].voiceId});
    app_.ui->global<CineView>().set_stage_picture({});
    sync();
    if (shown_) load();
}

void CinematicStage::show(bool on) {
    if (shown_ == on) return;
    shown_ = on;
    if (!on) {
        pause();
        keys_ = 0;
        timer_.stop();
    } else if (!loaded_) {
        load();
    } else {
        dirty_ = true;
        wake();
    }
}

void CinematicStage::load() {
    if (!view_ || !alive_) return;
    if (!player_ || player_dat_ != dat_path_) {
        player_.reset();
        player_dat_ = dat_path_;
        cm::CinematicPlayer::Env env = cm::cinematic_player_env(dat_path_);
        const std::weak_ptr<bool> alive = alive_;
        env.post = [alive](std::function<void()> f) {
            slint::invoke_from_event_loop([alive, f = std::move(f)] {
                if (!alive.expired()) f();
            });
        };
        env.changed = [this] { sync(); };
        env.picture = [this](cm::CinePicture&& p) {
            drawing_ = false;
            wake();
            if (p.rgba.empty()) return;  // it failed: the last one stays
            slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.width), static_cast<uint32_t>(p.height));
            std::memcpy(buf.begin(), p.rgba.data(), p.rgba.size());
            app_.ui->global<CineView>().set_stage_picture(slint::Image(buf));
        };
        player_ = std::make_unique<cm::CinematicPlayer>(std::move(env));
        player_->set_look(cm::cinematic_look());
    }
    loaded_ = true;
    drawing_ = false;
    dirty_ = true;
    content_ = 0;
    player_->open(view_, sequence_);
    music_.open(view_, sequence_, dat_path_);
    sync();
}

void CinematicStage::sync() {
    if (!alive_ || app_.quitting) return;
    const auto& v = app_.ui->global<CineView>();
    const cm::CinePlayerState none;
    const cm::CinePlayerState& s = player_ && loaded_ ? player_->state() : none;
    v.set_stage_loading(s.loading);
    v.set_stage_ready(s.ready && s.error.empty());
    v.set_stage_phase(ss(s.phase));
    v.set_stage_error(ss(s.error));
    const std::string note = rn::world_shading_uses_game(s.look) ? s.look_note : std::string();
    v.set_stage_missing(ss(note.empty() ? s.missing : s.missing.empty() ? note : s.missing + " " + note));
    v.set_stage_shading(static_cast<int>(cm::cinematic_look()));
    v.set_stage_has_camera(player_ && loaded_ && !player_->play().cameras.empty());
    // Also while it loads again after a reset of the graphics card.
    if (!s.error.empty() || !s.ready) {
        if (playing_) stop_music(false);
        playing_ = false;
        drawing_ = false;  // a shot asked of a scene that is gone gets no answer
        stop_voice();
    }
    if (s.content != content_) {
        content_ = s.content;
        dirty_ = true;
    }
    // Without a camera in the file the viewer's own is the only one.
    if (s.ready && player_->play().cameras.empty() && !free_) set_free(true);
    push_time();
    if (s.ready) wake();
}

void CinematicStage::push_time() {
    const auto& v = app_.ui->global<CineView>();
    const double length = player_ && loaded_ ? player_->play().length : 0.0;
    v.set_stage_playing(playing_);
    v.set_stage_free(free_);
    v.set_stage_at(length > 0.0 ? static_cast<float>(time_ / length) : 0.0f);
    v.set_stage_time(ss(clock_text(time_) + " / " + clock_text(length)));
    std::string words;
    for (const Cue& c : cues_)
        if (c.from <= time_ && time_ < c.to && voice_.words) words = voice_.words(c.text);
    v.set_stage_words(ss(words));
}

void CinematicStage::wake() {
    if (!shown_ || !alive_ || !player_ || !player_->state().ready) return;
    if (timer_.running()) return;
    last_ = Clock::now();
    timer_.run(app_.top);
}

void CinematicStage::tick() {
    const Clock::time_point now = Clock::now();
    // A long stall (a menu, a drag of the window) does not skip a piece of the scene.
    const double real = std::chrono::duration<double>(now - last_).count(), dt = std::min(0.25, real);
    last_ = now;
    if (!player_ || !player_->state().ready || !player_->state().error.empty()) return timer_.stop();
    const bool hidden = IsIconic(app_.top) != FALSE;
    if (playing_) {
        const double before = time_, length = player_->play().length;
        time_ = std::min(length, time_ + dt);
        for (const Cue& c : cues_)
            if (c.voice && c.from >= before && c.from < time_ && voice_.play) {
                voice_.play(c.voice);
                voiced_ = true;
            }
        if (real > dt + 0.1) music_.jumped();   // it played on in the stall
        const bool speaking = std::any_of(cues_.begin(), cues_.end(), [&](const Cue& c) { return c.voice && c.from <= time_ && time_ < c.to; });
        music_.follow(time_, speaking, static_cast<float>(dt));
        if (time_ >= length) {
            playing_ = false;
            stop_music(true);
        }
        dirty_ = true;
        push_time();
    }
    if (free_ && (keys_ & 63)) {
        const rn::WorldCamera c = camera();
        const float speed = std::clamp(player_->state().size * 1.5f, 150.0f, 6000.0f) * (keys_ & 64 ? 4.0f : 1.0f) * static_cast<float>(dt);
        const float side[2] = {-std::sin(yaw_), std::cos(yaw_)};  // to the left, seen from above with up = -Z
        const float ahead = static_cast<float>(((keys_ & 1) != 0) - ((keys_ & 2) != 0));
        const float across = static_cast<float>(((keys_ & 8) != 0) - ((keys_ & 4) != 0));
        const float rise = static_cast<float>(((keys_ & 16) != 0) - ((keys_ & 32) != 0));
        for (int k = 0; k < 3; ++k) pos_[k] += c.fwd[k] * ahead * speed;
        for (int k = 0; k < 2; ++k) pos_[k] += side[k] * across * speed;
        pos_[2] -= rise * speed;
        dirty_ = true;
    }
    const bool room = width_ > 7 && height_ > 7;
    if (dirty_ && !drawing_ && room && !hidden) {
        cm::CineShot shot;
        shot.time = time_;
        shot.camera = camera();
        shot.width = width_;
        // The scenes are framed for a wide screen: a narrower pane keeps the sides and gets bars.
        shot.height = free_ ? height_ : std::min(height_, std::max(8, width_ * 9 / 16));
        // Most scenes begin all white or black: until the first play the picture shows what is there. Who looks around sees too.
        shot.fades = (playing_ || time_ > 0.0) && (!free_ || player_->play().cameras.empty());
        dirty_ = false;
        drawing_ = true;
        player_->want(shot);
    }
    if (playing_ || (free_ && (keys_ & 63))) return;
    // A drawn picture and a new size wake it again. Nobody says that a minimized window is back:
    // it goes on asking, a few times a second (frame_pacer.h).
    if (!dirty_ || drawing_ || !room) timer_.stop();
}

rn::WorldCamera CinematicStage::camera() const {
    rn::WorldCamera c = player_->state().front;
    if (player_->state().map) c.farDist = 60000.0f;
    if (!free_) {
        cm::cine_scene_camera(player_->play(), time_, c);
        return c;
    }
    std::copy_n(pos_, 3, c.pos);
    c.fwd[0] = std::cos(pitch_) * std::cos(yaw_);
    c.fwd[1] = std::cos(pitch_) * std::sin(yaw_);
    c.fwd[2] = -std::sin(pitch_);
    c.up[0] = c.up[1] = 0.0f;
    c.up[2] = -1.0f;
    c.fovY = fov_;
    return c;
}

/// The free camera starts where the picture is taken from now.
void CinematicStage::take_free_camera() {
    rn::WorldCamera c = player_->state().front;
    cm::cine_scene_camera(player_->play(), time_, c);
    std::copy_n(c.pos, 3, pos_);
    yaw_ = std::atan2(c.fwd[1], c.fwd[0]);
    pitch_ = std::asin(std::clamp(-c.fwd[2], -1.0f, 1.0f));
    fov_ = std::clamp(c.fovY, 0.3f, 1.8f);
    placed_ = true;
}

void CinematicStage::set_free(bool free) {
    if (!player_ || !loaded_) return;
    if (!free && player_->play().cameras.empty()) free = true;
    if (free && !free_) take_free_camera();
    free_ = free;
    dirty_ = true;
    push_time();
    wake();
}

void CinematicStage::set_look(rn::WorldShading look) {
    cm::set_cinematic_look(look);
    if (player_) player_->set_look(look);  // sync() follows
    else sync();
}

void CinematicStage::toggle_play() {
    if (playing_) return pause();
    if (!player_ || !player_->state().ready || !player_->state().error.empty()) return;
    if (time_ >= player_->play().length - 1e-3) {
        stop_voice();
        time_ = 0.0;
    }
    playing_ = true;
    last_ = Clock::now();
    push_time();
    wake();
}

void CinematicStage::pause() {
    stop_voice();  // the last line may be heard past the scene's end
    if (!playing_) return;
    playing_ = false;
    stop_music(false);
    push_time();
}

void CinematicStage::stop_voice() {
    if (!voiced_) return;
    voiced_ = false;
    if (voice_.stop) voice_.stop();
}

void CinematicStage::stop_music(bool ended) {
    music_.pause(ended);
    // The sound device is let go once it faded out.
    slint::Timer::single_shot(std::chrono::seconds(12), [this, alive = std::weak_ptr<bool>(alive_)] {
        if (!alive.expired() && !playing_) music_.rest();
    });
}

void CinematicStage::seek(double seconds) {
    if (!player_ || !loaded_) return;
    time_ = std::clamp(std::isfinite(seconds) ? seconds : 0.0, 0.0, player_->play().length);
    stop_voice();
    music_.jumped();
    dirty_ = true;
    push_time();
    wake();
}

} // namespace castlemist::shell
