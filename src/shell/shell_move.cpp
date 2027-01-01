/// @file
/// @brief The "Move" panel's data and callbacks (shell_move.h).

#include "shell_move.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

namespace castlemist::shell {
namespace {

namespace rp = castlemist::ripper;

constexpr float kMostFall = 800.0f;    // the ends of the sliders
constexpr float kMostSlope = 45.0f;
constexpr float kShowEvery = 0.1f;     // seconds between two fillings of the panel
constexpr float kInches = 1.0f / 0.0254f;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
int thousandths(float share) { return static_cast<int>(std::lround(std::clamp(share, 0.0f, 1.0f) * 1000.0f)); }
std::string whole(float v) { return std::to_string(static_cast<int>(std::lround(v))); }

MoveMark mark(float at, const std::string& text) {
    MoveMark m{};
    m.at = at;
    m.text = ss(text);
    return m;
}

}  // namespace

MovePanel::MovePanel(App& app, std::function<void(bool)> clock) : app_(app), clock_(std::move(clock)) { wire(); }

MovePanel::~MovePanel() { shutdown(); }

void MovePanel::shutdown() {
    alive_.reset();
    runner_.reset();
    session_.reset();   // joins the worker
}

void MovePanel::wire() {
    const auto& v = app_.ui->global<MoveView>();
    v.set_clips(clips_);
    v.set_notes(notes_);
    v.on_run([this] { run(!going_ && !keys_); });
    v.on_direction_picked([this](int d) { go(d); });
    v.on_key([this](int bit, bool down) { key(bit, down); });
    v.on_turn_toggled([this](int side) { turn(side); });
    v.on_walk_toggled([this] { set_walk(!walk_); });
    v.on_combat_toggled([this] { set_combat(!combat_); });
    v.on_jump([this] { jump(); });
    v.on_speed_moved([this](int n) { set_speed(static_cast<float>(n) * 0.001f * (runner_ && runner_->mount() ? 1.0f : top_)); });
    v.on_turning_moved([this](int n) { set_turning(static_cast<float>(n) * 0.001f); });
    v.on_slope_moved([this](int n) {
        const float s = (static_cast<float>(n) * 0.002f - 1.0f) * kMostSlope;
        set_slope(std::fabs(s) < 1.5f ? 0.0f : s);   // level is easy to hit
    });
    v.on_fall_moved([this](int n) { set_fall(static_cast<float>(n) * 0.001f * kMostFall); });

    const auto& p = app_.ui->global<MovePadView>();
    pad_feed_.start([this]() -> const MovePadView& { return app_.ui->global<MovePadView>(); }, [this] { return pad_.get(); },
                    [this](float right, float ahead) { ask(right, ahead); });
    p.set_about(ss(cm::pad_about_label()));
    p.on_mode_picked([this](bool on) { set_pad(on); });
    // A menu runs its own message loop: open it from the event loop, not from the click.
    p.on_stance_open([this](float x, float y) {
        slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_), x, y] {
            if (!alive.expired() && app_.core_ready && !app_.quitting) open_stance_menu(x, y);
        });
    });
}

void MovePanel::say(const std::string& text, bool error) {
    message_ = text;
    const auto& v = app_.ui->global<MoveView>();
    v.set_message(ss(text));
    v.set_message_is_error(error);
}

void MovePanel::open(std::vector<uint32_t> files, uint32_t graph_base, const std::string& dat_path) {
    close();
    if (files.empty()) return say("The game has no movement for this model.", false);
    if (!session_ || dat_path != dat_path_) {
        session_.reset();
        dat_path_ = dat_path;
        cm::AnimSession::Env env = cm::anim_session_env(dat_path);
        const std::weak_ptr<bool> alive = alive_;
        env.post = [alive](std::function<void()> f) {
            slint::invoke_from_event_loop([alive, f = std::move(f)] {
                if (!alive.expired()) f();
            });
        };
        env.changed = [this] { sync(); };
        session_ = std::make_unique<cm::MoveSession>(std::move(env));
    }
    say("Reading how this model moves", false);
    files_ = files;
    graph_ = graph_base;
    session_->open(std::move(files), graph_base);
}

void MovePanel::close() {
    if (session_) session_->close();
    const bool had = runner_ != nullptr;
    runner_.reset();
    model_.reset();
    pad_.reset();
    same_model_ = false;
    open_pad();
    going_ = false;
    direction_ = 0;
    keys_ = 0;
    turn_[0] = turn_[1] = walk_ = combat_ = false;
    turning_ = 1.0f;
    slope_ = 0.0f;
    fall_ = 200.0f;
    ahead_ = aside_ = 0.0f;
    seen_state_.clear();
    if (!had) return;
    clock_(false);
    cm::move_end();
}

void MovePanel::sync() {
    if (!alive_ || app_.quitting || !session_) return;
    const cm::MoveState& s = session_->state();
    if (s.busy || !s.model || s.model == model_) return;
    const bool again = std::exchange(same_model_, false);
    if (again && !s.model->error.empty()) return open_pad();   // the stance before goes on
    model_ = s.model;
    if (!model_->error.empty()) return say(model_->error, false);
    runner_ = std::make_unique<rp::MoveRunner>(model_->setup, static_cast<uint32_t>(GetTickCount()));

    const auto& v = app_.ui->global<MoveView>();
    const rp::GaitLimits& g = model_->setup.gaits;
    v.set_mount(model_->mount);
    v.set_about(ss(cm::move_about_label(*model_)));
    top_ = cm::move_top_speed(g);
    if (!again) speed_ = model_->mount ? 1.0f : g.sprint > g.run ? (model_->player ? player_run() : (g.run + g.sprint) * 0.5f) : g.run;
    std::vector<MoveMark> marks;
    if (!model_->mount) {
        marks = {mark(0.0f, "Walk"), mark(g.run / top_, "Run " + whole(g.run))};
        if (g.sprint > g.run && rp::find_state(*model_->setup.machine, "Ground Sprint Forward"))
            marks.push_back(mark(g.sprint / top_, "Sprint " + whole(g.sprint)));
    }
    v.set_speed_marks(std::make_shared<slint::VectorModel<MoveMark>>(std::move(marks)));
    v.set_fall_marks(std::make_shared<slint::VectorModel<MoveMark>>(std::vector<MoveMark>{
        mark(rp::kFallNone / kMostFall, "32"), mark(rp::kFallHard / kMostFall, "400")}));
    if (model_->mount && model_->setup.numbers.turnStanding <= 0.0f) turning_ = 0.0f;
    say("", false);
    const float right = pad_ ? pad_->asked_right() : 0.0f, ahead = pad_ ? pad_->asked_ahead() : 0.0f;
    pad_ = model_->ground.moves() ? std::make_unique<rp::MovePad>(model_->ground, model_->setup.clips) : nullptr;
    if (pad_) pad_->ask(right, ahead);   // another stance goes on where the ring is
    open_pad();
    cm::move_begin(*model_);
    input();
    show_sliders();
    runner_->step(0.0f);
    pose();
    show(true);
    clock_(true);
}

// ----------------------------------------------------------------- input --

void MovePanel::run(bool on) {
    going_ = on;
    if (!on) keys_ = 0;
    input();
}

void MovePanel::go(int direction) {
    if (direction >= 0) direction_ = std::min(direction, 7);
    run(direction >= 0);
}

void MovePanel::key(int bit, bool down) {
    const int before = keys_;
    if (bit < 0) keys_ = 0;
    else if (down) keys_ |= bit;
    else keys_ &= ~bit;
    if (keys_ != before) input();
}

void MovePanel::turn(int side) {
    if (side < 0 || side > 1) return;
    turn_[side] = !turn_[side];
    if (turn_[side]) turn_[1 - side] = false;
    input();
}

void MovePanel::set_walk(bool on) {
    walk_ = on;
    input();
    show_sliders();
}
float MovePanel::player_run() const { return combat_ ? castlemist::world::kFootRunInCombat : castlemist::world::kFootRun; }

void MovePanel::set_combat(bool on) {
    // A fight slows a player down. A speed picked with the slider stays.
    const bool usual = model_ && model_->player && speed_ == player_run();
    combat_ = on;
    if (usual) return set_speed(player_run());
    input();
}
void MovePanel::jump() {
    if (runner_) runner_->jump();
    show(true);
}
void MovePanel::set_speed(float value) {
    speed_ = std::max(0.0f, value);
    input();
    show_sliders();
}
void MovePanel::set_turning(float share) {
    turning_ = std::clamp(share, 0.0f, 1.0f);
    input();
    show_sliders();
}
void MovePanel::set_slope(float degrees) {
    slope_ = std::clamp(degrees, -kMostSlope, kMostSlope);
    input();
    show_sliders();
}
void MovePanel::set_fall(float inches) {
    fall_ = std::clamp(inches, 0.0f, kMostFall);
    input();
    show_sliders();
}

void MovePanel::input() {
    if (!runner_) return;
    rp::MoveInput& in = runner_->input;
    const auto held = [this](int bit) { return (keys_ & bit) != 0; };
    // A held key takes over from the button.
    const bool keys = (keys_ & 15) != 0;
    const auto way = [&](std::initializer_list<rp::MoveDir> of) {
        return going_ && std::find(of.begin(), of.end(), static_cast<rp::MoveDir>(direction_)) != of.end();
    };
    using D = rp::MoveDir;
    in.forward = keys ? held(1) : way({D::Forward, D::ForwardLeft, D::ForwardRight});
    in.back = keys ? held(2) : way({D::Back, D::BackLeft, D::BackRight});
    in.left = keys ? held(4) : way({D::Left, D::ForwardLeft, D::BackLeft});
    in.right = keys ? held(8) : way({D::Right, D::ForwardRight, D::BackRight});
    in.turnLeft = turn_[0] || held(16);
    in.turnRight = turn_[1] || held(32);
    in.walk = walk_;
    in.alert = combat_;
    if (runner_->mount()) in.throttle = std::min(1.0f, speed_);
    else in.speed = speed_;
    in.turnShare = turning_;
    in.slope = slope_;
    in.fall = fall_;

    const auto& v = app_.ui->global<MoveView>();
    v.set_going(in.moving());
    v.set_direction(in.moving() ? static_cast<int>(in.direction()) : -1);
    v.set_turn_left(in.turnLeft);
    v.set_turn_right(in.turnRight);
    v.set_walk(walk_);
    v.set_combat(combat_);
}

// ---------------------------------------------------------------- output --

void MovePanel::show_sliders() {
    if (!model_) return;
    const auto& v = app_.ui->global<MoveView>();
    const castlemist::world::MountNumbers& m = model_->setup.numbers;
    if (model_->mount) {
        v.set_speed(thousandths(speed_));
        v.set_speed_text(ss(whole(speed_ * (walk_ ? m.walk : m.forward)) + " inches/s, " + whole(speed_ * 100.0f) + " %"));
        v.set_turning(thousandths(turning_));
        const std::string standing = whole(turning_ * m.turnStanding), running = whole(turning_ * m.turnRunning);
        v.set_turning_text(ss((standing == running ? standing : standing + " to " + running) + "\xC2\xB0/s, " +
                              whole(turning_ * 100.0f) + " %"));
        v.set_slope(thousandths(slope_ / kMostSlope * 0.5f + 0.5f));
        v.set_slope_text(ss(std::lround(slope_) == 0 ? std::string("level")
                                                    : whole(std::fabs(slope_)) + "\xC2\xB0 " + (slope_ > 0 ? "up" : "down")));
    } else {
        v.set_speed(thousandths(speed_ / top_));
        v.set_speed_text(ss(whole(speed_) + " inches/s"));
    }
    v.set_fall(thousandths(fall_ / kMostFall));
    v.set_fall_text(ss(cm::move_fall_label(fall_, model_->setup.machine.get())));
}

bool MovePanel::pose() { return pad_on() ? cm::move_pose(*pad_, ahead_, aside_) : cm::move_pose(*runner_, ahead_, aside_); }

void MovePanel::tick(float dt) {
    if (!runner_) return;
    if (pad_on()) {
        pad_->step(dt);
        ahead_ += pad_->ahead() * kInches * dt;
        aside_ -= pad_->right() * kInches * dt;
    } else {
        runner_->step(dt);
        ahead_ += runner_->status().ahead * dt;
        aside_ += runner_->status().aside * dt;
    }
    // The grid slides by its squares: a long run needs no long number.
    if (!pose()) {
        close();
        return say("The model was drawn anew. Pick Move again.", false);
    }
    if (pad_on()) cm::move_sounds(*pad_, model_->setup.clips, dt);
    else cm::move_sounds(*runner_, dt);
    shown_ += dt;
    show(false);
}

void MovePanel::show(bool now) {
    if (!runner_) return;
    if (pad_on()) {
        if (!now && shown_ < kShowEvery) return;
        shown_ = 0.0f;
        return show_pad();
    }
    const rp::MoveStatus& s = runner_->status();
    const std::string key = s.state + "|" + s.transition + (s.changing ? "+" : "-");
    if (!now && key == seen_state_ && shown_ < kShowEvery) return;
    shown_ = 0.0f;
    seen_state_ = key;

    const auto& v = app_.ui->global<MoveView>();
    v.set_in_air(runner_->in_air());
    v.set_state(ss(s.state));
    v.set_transition(ss(cm::move_transition_label(s)));
    v.set_blends(ss(cm::move_blend_label(s)));
    std::string trees;
    for (const std::string& t : s.trees) trees += (trees.empty() ? (s.trees.size() == 1 ? "Blend tree " : "Blend trees ") : ", ") + t;
    v.set_trees(ss(trees));

    std::vector<MoveClipItem> items;
    for (const rp::MoveLayer& l : runner_->layers()) {
        if (l.weight < 0.005f) continue;
        MoveClipItem it{};
        it.name = ss(cm::move_clip_label(runner_->setup().clips[static_cast<size_t>(l.clip)].name));
        it.share = l.weight;
        it.text = ss(whole(l.weight * 100.0f) + " %");
        it.added = l.additive;
        items.push_back(it);
    }
    fill_rows(*clips_, std::move(items));
    std::vector<slint::SharedString> notes;
    for (const std::string& n : s.notes) notes.push_back(ss(n));
    if (model_->settings_of)
        notes.push_back(ss("Speeds of a mount with the same movement (file " + std::to_string(model_->settings_of) + ")."));
    fill_rows(*notes_, std::move(notes));
}

// ------------------------------------------------------------- round pad --

void MovePanel::open_pad() {
    const auto& p = app_.ui->global<MovePadView>();
    pad_feed_.open(pad_.get());
    p.set_on(pad_on());
    const bool several = model_ && model_->stances.size() > 1;
    p.set_has_stances(several);
    if (several) p.set_stance(ss(cm::stance_choice(model_->setup.stance)));
}

void MovePanel::show_pad() {
    pad_feed_.show_dots(*pad_);
    const std::vector<rp::MovePlace>& places = pad_->tree().places;
    std::vector<MoveClipItem> items;
    for (size_t i = 0; i < places.size(); ++i) {
        const rp::MovePlace& place = places[i];
        const float share = pad_feed_.share(*pad_, i);
        if (share <= 0.0f) continue;
        MoveClipItem it{};
        it.name = ss(cm::pad_place_label(place));
        it.detail = ss(cm::pad_clip_label(place, model_->setup.clips[static_cast<size_t>(place.clip)].name));
        it.share = share;
        it.text = pad_feed_.percent(share);
        items.push_back(it);
    }
    fill_rows(*clips_, std::move(items));
    std::vector<slint::SharedString> notes;
    for (const std::string& n : cm::pad_notes(pad_->tree())) notes.push_back(ss(n));
    fill_rows(*notes_, std::move(notes));
}

void MovePanel::set_pad(bool on) {
    if (on == pad_on_) return;
    pad_on_ = on;
    going_ = false;
    keys_ = 0;
    turn_[0] = turn_[1] = false;
    input();
    app_.ui->global<MovePadView>().set_on(pad_on());
    seen_state_.clear();
    show(true);
}

void MovePanel::ask(float right, float ahead) {
    if (!pad_) return;
    pad_->ask(right, ahead);
    pad_feed_.show_ring(*pad_);
}

void MovePanel::set_stance(char stance) {
    if (!session_ || !model_ || stance == model_->setup.stance) return;
    same_model_ = true;
    app_.ui->global<MovePadView>().set_stance(ss(cm::stance_choice(stance) + " (reading)"));
    session_->open(files_, graph_, stance);
}

void MovePanel::open_stance_menu(float x, float y) {
    if (!model_) return;
    const std::vector<char> stances = model_->stances;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < stances.size(); ++i)
        AppendMenuW(menu, MF_STRING | (stances[i] == model_->setup.stance ? MF_CHECKED : 0), i + 1, to_wide(cm::stance_choice(stances[i])).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= stances.size()) set_stance(stances[pick - 1]);
}

}  // namespace castlemist::shell
