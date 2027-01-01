/// @file
/// @brief The shell's animation viewers (shell_anim.h): the AnimView global's data
///        and callbacks, the host model and clip in the classic 3D view, and the
///        playhead.

#include "shell_anim.h"

#include "shell_app.h"
#include "shell_move.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/ui/shell_viewers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace castlemist::shell {
namespace {

using std::chrono::milliseconds;
namespace ex = castlemist::extract;

const char kSep[] = "  \xC2\xB7  ";  // the row builders' middle dot

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::string speed_label(float speed) {
    char b[32];
    std::snprintf(b, sizeof b, "%g\xC3\x97", speed);
    return b;
}

} // namespace

AnimViewer::AnimViewer(App& app)
    : app_(app), move_(std::make_unique<MovePanel>(app, [this](bool on) { run_clock(on); })) {
    skill_ = std::make_unique<SkillBar>(app_, [this] { return static_cast<double>(clock_.time); },
                                        [this](double seconds) { skill_changed(seconds); });
    wire();
}

AnimViewer::~AnimViewer() { shutdown(); }

void AnimViewer::shutdown() {
    alive_.reset();
    clock_timer_.stop();
    clip_rest_.stop();
    speeds_timer_.stop();
    move_->shutdown();
    session_.reset();  // joins the worker
}

void AnimViewer::wire() {
    const auto& v = app_.ui->global<AnimView>();
    v.set_clips(clips_);
    v.set_nodes(nodes_);
    v.set_markers(markers_);
    v.set_events(events_);
    v.set_speed_label(ss(speed_label(speed_)));
    v.set_loop(loop_);
    v.set_stance(ss(std::string("Stance ") + stance_));

    // Menus run their own message loop, so they open from the event loop, never
    // from inside the Slint callback of the click.
    const std::weak_ptr<bool> alive = alive_;
    auto later = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };

    v.on_clip_clicked([this](int row) {
        clip_rest_.stop();
        click_clip(row);
    });
    // By the keys: the clip loads once the selection rests, as the file list's does.
    v.on_clip_moved([this](int row) {
        pending_clip_row_ = row;
        clip_rest_.start(slint::TimerMode::SingleShot, milliseconds(70), [this] { click_clip(pending_clip_row_); });
    });
    v.on_clip_filter_edited([this](slint::SharedString t) { set_clip_filter(str(t)); });
    v.on_node_clicked([this](int row) { click_node(row); });
    v.on_node_toggled([this](int row) { toggle_node(row); });
    v.on_graph_mode_selected([this](int mode) { set_graph_mode(mode); });
    v.on_clip_mode_selected([this](int mode) { set_clip_mode(mode); });
    v.on_graph_filter_edited([this](slint::SharedString t) { set_graph_filter(str(t)); });
    v.on_host_open([this, later](float x, float y) { later([this, x, y] { open_host_menu(x, y); }); });
    v.on_stance_open([this, later](float x, float y) { later([this, x, y] { open_stance_menu(x, y); }); });
    v.on_speed_open([this, later](float x, float y) { later([this, x, y] { open_speed_menu(x, y); }); });
    v.on_pick_accepted([this](slint::SharedString t) { accept_pick(str(t)); });
    v.on_load_all([this] { load_all(); });
    v.on_play_toggled([this] { toggle_play(); });
    v.on_rest_pose([this] { rest_pose(); });
    v.on_loop_toggled([this] {
        loop_ = !loop_;
        app_.ui->global<AnimView>().set_loop(loop_);
    });
    v.on_seek([this](float position, bool final) { seek(position, final); });
    v.on_event_clicked([this](int row) {
        if (row < 0 || static_cast<size_t>(row) >= timeline_.rows.size() || duration_ <= 0.0f) return;
        seek(std::clamp(timeline_.rows[static_cast<size_t>(row)].seconds / duration_, 0.0f, 1.0f), true);
    });
}

// ----------------------------------------------------------------- entries --

uint32_t AnimViewer::graph_base() {
    const cm::Catalog* cat = app_.cat.get();
    if (!cat || !cat->indexed) return 0;
    if (graph_base_cat_ == cat) return graph_base_;
    graph_base_cat_ = cat;
    graph_base_ = 0;
    // The game has one; were there several, the largest is the one with the machines.
    uint64_t best = 0;
    for (uint32_t r = 0; r < cat->rows(); ++r) {
        if (cat->kind_of_row(r) != cm::Kind::AnimSequences) continue;
        if (!graph_base_ || cat->size[r] > best) {
            graph_base_ = cat->base_id[r];
            best = cat->size[r];
        }
    }
    return graph_base_;
}

void AnimViewer::ensure_session(const std::string& dat_path) {
    if (session_ && dat_path == dat_path_) return;
    session_.reset();
    dat_path_ = dat_path;
    host_seen_ = clip_seen_ = 0;
    file_seen_ = graph_seen_ = nullptr;
    cm::AnimSession::Env env = cm::anim_session_env(dat_path);
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    session_ = std::make_unique<cm::AnimSession>(std::move(env));
}

void AnimViewer::close() {
    close_model_clips();
    run_clock(false);
    clip_rest_.stop();
    speeds_timer_.stop();
    clock_ = {};
    host_on_show_ = false;
    if (skill_->play().has()) cm::set_model_speed(speed_);  // not the skill's, for the next model
    skill_->hide();
    if (session_ && session_->state().kind) session_->close();
}

void AnimViewer::entry_opened() { close(); }

void AnimViewer::entry_applied(uint32_t base) {
    const cm::AnimEntry e = cm::anim_entry();
    if (!e.kind) {
        // A mesh the user looked at is the first thing to offer a clip file as its model.
        const cm::EntryFacts f = cm::current_facts();
        if (f.loaded && f.kind == ::PreviewKind::Model && f.has_model) {
            const std::vector<uint32_t> files = cm::file_ids_of_base(base);
            if (!files.empty()) last_model_file_ = files.front();
        }
        close();
        model_base_ = base;
        open_model_clips();
        return;
    }
    close_model_clips();
    ensure_session(e.dat_path);
    run_clock(false);
    clock_ = {};
    host_on_show_ = false;
    clip_filter_.clear();
    graph_filter_.clear();
    expanded_.clear();
    playing_ = {};
    full_clip_ = -1;
    blend_seen_ = nullptr;
    blend_model_ = 0;
    tree_asked_ = false;
    const auto& v = app_.ui->global<AnimView>();
    v.set_clip_filter("");
    v.set_graph_filter("");
    v.set_current_clip(-1);
    v.set_current_node(-1);
    v.set_pick_open(false);
    v.set_graph_scroll_y(0);
    if (v.get_side_tab() != 0) v.set_side_tab(0);
    if (e.kind == 1)
        session_->open_file(e.base, cm::file_ids_of_base(e.base), e.bytes, graph_base(), cm::anim_remembered_host());
    else
        session_->open_graph(e.base, e.bytes, cm::anim_remembered_graph_model());
}

// ---------------------------------------------------- a model's own clips --

void AnimViewer::open_model_clips() {
    size_t count = 0;
    model_seen_ = cm::anim_model_on_show(&count);
    model_clips_seen_ = count;
    const std::shared_ptr<const ex::AnimFileView> clips = model_seen_ ? cm::anim_model_clips() : nullptr;
    if (!clips) return;
    model_state_ = {};
    model_state_.kind = 3;
    model_state_.file = clips;
    model_state_.blend = cm::anim_blend_of(*clips);
    clip_filter_.clear();
    graph_filter_.clear();
    playing_ = {};
    full_clip_ = cm::control_state(cm::Control::AnimClip).value - 1;
    blend_seen_ = nullptr;
    expanded_ = cm::anim_blend_open(*model_state_.blend);
    const auto& v = app_.ui->global<AnimView>();
    v.set_clip_filter("");
    v.set_graph_filter("");
    v.set_graph_scroll_y(0);
    v.set_kind(3);
    v.set_status("");
    v.set_status_is_error(false);
    v.set_busy(false);
    v.set_fit_label("");
    v.set_can_load_all(false);
    v.set_pick_open(false);
    rebuild_clip_rows();
    sync_tree();
    open_move();
}

void AnimViewer::open_move() {
    if (move_on_ && model_state_.kind)
        move_->open(cm::file_ids_of_base(model_base_), graph_base(), to_utf8(cm::archive_path()));
}

void AnimViewer::close_model_clips() {
    move_->close();
    model_seen_ = nullptr;
    model_clips_seen_ = 0;
    if (!model_state_.kind) return;
    model_state_ = {};
    full_clip_ = -1;
    clip_rows_.clear();
    graph_rows_.clear();
    clips_->set_vector({});
    nodes_->set_vector({});
    app_.ui->global<AnimView>().set_kind(0);
}

void AnimViewer::follow_model() {
    if (!model_seen_ && !model_state_.kind) return;
    size_t count = 0;
    const void* model = cm::anim_model_on_show(&count);
    if (model != model_seen_ || count != model_clips_seen_) {
        // The same entry, built again (another armor part, its clips loaded).
        close_model_clips();
        open_model_clips();
        return;
    }
    if (!model_state_.kind) return;
    const int clip = cm::control_state(cm::Control::AnimClip).value - 1;
    if (clip == full_clip_) return;
    full_clip_ = clip;
    if (clip >= 0 && move_->active()) set_clip_mode(0);   // a clip was picked in the strip: it plays, not the panel
    mark_clip_row();
    playing_ = {};
    if (clip >= 0) {
        playing_.set = true;
        playing_.kind = cm::AnimNodeKind::Clip;
        playing_.clip = clip;
    }
    if (tree_on()) rebuild_graph_rows();
}

// Through the classic chooser and its Play button, as the strip under the view does.
void AnimViewer::play_model_clip(int clip) {
    if (clip < 0 || static_cast<size_t>(clip) >= model_clips_seen_) return;
    cm::control_set(cm::Control::AnimClip, clip + 1, true);  // item 0 is the rest pose
    if (!cm::control_state(cm::Control::AnimPlay).checked) cm::control_click(cm::Control::AnimPlay);
    app_.refresh_controls();
    follow_model();  // lights the line
}

const cm::AnimState* AnimViewer::state() const {
    return model_state_.kind ? &model_state_ : session_ ? &session_->state() : nullptr;
}

bool AnimViewer::settled() const {
    if (model_state_.kind) return true;
    if (!session_) return false;
    const cm::AnimState& s = session_->state();
    return !s.loading && !s.busy && !s.host_searching && session_->idle();
}

// -------------------------------------------------------------------- sync --

std::string AnimViewer::model_label(uint32_t fileId) const {
    const std::string name = cm::viewer_name_of_file(fileId);
    return name.empty() ? "Model file " + std::to_string(fileId) : name + "  (file " + std::to_string(fileId) + ")";
}

// The entry itself plays the clips: its own rig only when it carries one, else the
// rig it names.
std::string AnimViewer::self_host_label() const {
    const cm::AnimState& s = session_->state();
    if (!s.file) return s.host_full ? "This file, every clip" : "This file";
    return cm::anim_self_host_label(*s.file, s.host_full, [this](uint32_t fileId) { return model_label(fileId); });
}

void AnimViewer::sync() {
    if (!session_ || !alive_ || app_.quitting || model_state_.kind) return;
    const cm::AnimState& s = session_->state();
    const auto& v = app_.ui->global<AnimView>();
    // The classic pane still holds the entry the session works for.
    const bool current = s.kind != 0 && app_.core_ready &&
                         cm::anim_entry_current(s.base, app_.applied_base, app_.selected_base, !cm::loose_file_path().empty());

    if (s.host_serial != host_seen_) {
        host_seen_ = s.host_serial;
        host_on_show_ = false;
        full_clip_ = -1;
        if (current && s.host) {
            cm::anim_show_host(s.host, s.host_file);
            host_on_show_ = true;
            cm::follow_sought_sounds(false, 1.0f);
            clip_seen_ = 0;  // the model that just went up carries no clip of the session's yet
        }
        app_.refresh_controls();
    }
    if (s.clip_serial != clip_seen_) {
        clip_seen_ = s.clip_serial;
        apply_clip();
    }
    if (s.file.get() != file_seen_) {
        file_seen_ = s.file.get();
        rebuild_clip_rows();
    }
    if (s.graph.get() != graph_seen_) {
        graph_seen_ = s.graph.get();
        rebuild_graph_rows();
    }
    if (show_sequence_.set && s.graph) {
        const ShowSequence q = show_sequence_;
        show_sequence_ = {};
        if (q.tree) show_tree(q.sequence);
        else show_sequence(q.sequence, q.variant);
    }
    sync_tree();

    v.set_kind(s.kind);
    sync_summary();
    std::string status = !s.error.empty() ? s.error
                         : s.loading      ? std::string(s.kind == 2 ? "Reading the graph" : "Reading the file")
                         : !s.status.empty() ? s.status
                         : s.busy            ? std::string("Loading")
                                             : std::string();
    v.set_status(ss(status));
    v.set_status_is_error(!s.error.empty());
    v.set_busy(s.loading || s.busy);
    v.set_has_host(host_on_show_);
    v.set_host_label(ss(s.loading || s.host_searching ? std::string("Finding a model")
                        : !s.host                     ? std::string()
                        : s.host_self ? self_host_label()
                                      : model_label(s.host_file)));
    std::string fit;
    bool poor = false;
    if (s.clip && s.host && s.fit.tracks > 0) {
        fit = s.fit.matched == s.fit.tracks
                  ? "All " + std::to_string(s.fit.tracks) + " bone tracks drive this model"
                  : std::to_string(s.fit.matched) + " of " + std::to_string(s.fit.tracks) + " bone tracks drive this model";
        poor = s.fit.matched * 2 < s.fit.tracks;
    }
    v.set_fit_label(ss(fit));
    v.set_fit_poor(poor);
    v.set_can_load_all(s.kind == 1 && s.file && (s.file->hasSkeleton || s.file->externalSkeleton != 0) &&
                       !s.file->imports.empty() && !s.host_full);
    v.set_has_stances(!s.stances.empty());
    if (!s.host_full) {
        v.set_has_clip(s.clip != nullptr || skill_on());
        v.set_clip_name(ss(s.clip || skill_on() ? s.clip_name : std::string()));
    }
}

void AnimViewer::apply_clip() {
    const cm::AnimState& s = session_->state();
    const auto& v = app_.ui->global<AnimView>();
    run_clock(false);
    clock_ = {};
    scrubbing_ = false;
    if (s.host_full) {
        // Every clip is on the model already; it rests until one is picked from the list.
        duration_ = 0.0f;
        full_clip_ = -1;
        v.set_has_clip(false);
        v.set_clip_name("");
        v.set_current_clip(-1);
        push_timeline({});
        push_position();
        return;
    }
    if (host_on_show_) cm::anim_set_clips(s.clip.get());
    skill_->show(s);
    duration_ = skill_on() ? static_cast<float>(skill_->play().total()) : s.clip ? s.duration : 0.0f;
    push_timeline(skill_on() ? skill_->play().events() : s.clip ? s.events : std::vector<ex::AnimEvent>());
    if (s.kind == 1) {
        int row = -1;
        for (size_t i = 0; i < clip_rows_.size(); ++i)
            if (s.clip && clip_rows_[i].clip == s.clip_index) row = static_cast<int>(i);
        if (s.clip || row >= 0) v.set_current_clip(row);
    }
    if (s.clip || skill_on()) {
        clock_.playing = true;
        run_clock(true);
    }
    push_position();
    app_.refresh_controls();
}

// With every clip loaded (load_all), a click selects the clip on the model itself,
// through the classic Clip chooser; the playhead stays the shell's.
void AnimViewer::play_full_clip(int clip) {
    const cm::AnimState& s = session_->state();
    if (!s.file || !s.host || clip < 0 || static_cast<size_t>(clip) >= s.file->clips.size()) return;
    const ex::AnimClipInfo& info = s.file->clips[static_cast<size_t>(clip)];
    int at = -1;
    for (size_t i = 0; i < s.host->animClipTokens.size() && at < 0; ++i)
        if (info.token && s.host->animClipTokens[i] == info.token) at = static_cast<int>(i);
    if (at < 0) {
        app_.ui->set_status_task(ss("Clip " + info.name + " is not among the clips that loaded."));
        return;
    }
    run_clock(false);
    cm::control_set(cm::Control::AnimClip, at + 1, true);  // item 0 is the rest pose
    if (cm::control_state(cm::Control::AnimPlay).checked) cm::control_click(cm::Control::AnimPlay);
    full_clip_ = clip;
    duration_ = cm::anim_clip_duration();
    const auto& v = app_.ui->global<AnimView>();
    v.set_has_clip(true);
    v.set_clip_name(ss(info.name));
    push_timeline(info.events);
    clock_ = {0.0f, true};
    run_clock(true);
    push_position();
}

// ------------------------------------------------------------------- lists --

void AnimViewer::rebuild_clip_rows(bool speeds_only) {
    const cm::AnimState& s = *state();
    const cm::AnimBlend* speeds = s.kind == 1 ? s.blend.get() : nullptr;
    speeds_seen_ = speeds;
    clip_rows_ = s.file ? cm::anim_clip_rows(*s.file, clip_filter_, speeds, s.kind == 3) : std::vector<cm::AnimClipRow>();
    sync_summary();
    std::vector<AnimClipItem> items;
    items.reserve(clip_rows_.size());
    for (const cm::AnimClipRow& r : clip_rows_) {
        AnimClipItem it{};
        it.name = ss(r.name);
        it.heading = r.clip < 0;
        it.direction = ss(r.direction);
        it.speed = ss(r.speed);
        // The length stands beside the name; the other facts go on the second line.
        const size_t cut = r.detail.find(kSep);
        it.length = ss(r.detail.substr(0, cut));
        std::string facts = cut == std::string::npos ? std::string() : r.detail.substr(cut + sizeof kSep - 1);
        if (!r.flags.empty()) facts += (facts.empty() ? "" : kSep) + r.flags;
        it.facts = ss(facts);
        it.tip = ss(r.tip);
        items.push_back(it);
    }
    if (items.size() == clips_->row_count()) {
        // The same lines with more told (their speeds came): the list stays where it is.
        for (size_t i = 0; i < items.size(); ++i)
            if (!(items[i] == *clips_->row_data(i))) clips_->set_row_data(i, items[i]);
        // Speeds alone leave the marked line, which the arrow keys may have moved.
        if (speeds_only) return;
    } else {
        clips_->set_vector(std::move(items));
    }
    mark_clip_row();
}

void AnimViewer::sync_summary() {
    const cm::AnimState& s = *state();
    const bool list = (s.kind == 1 || s.kind == 3) && s.file;
    app_.ui->global<AnimView>().set_summary(
        ss(list && !clip_filter_.empty() ? cm::anim_filter_summary(clip_rows_, s.file->clips.size())
           : s.kind == 1 && s.file       ? cm::anim_file_summary(*s.file)
           : s.kind == 2 && s.graph      ? cm::anim_graph_summary(*s.graph)
           : s.kind == 3 && s.file       ? cm::anim_model_clips_summary(*s.file)
                                         : std::string()));
}

void AnimViewer::mark_clip_row() {
    const cm::AnimState& s = *state();
    const int playing = s.kind == 3 || s.host_full ? full_clip_ : (s.clip ? s.clip_index : -1);
    int current = -1;
    for (size_t i = 0; i < clip_rows_.size() && playing >= 0; ++i)
        if (clip_rows_[i].clip == playing) current = static_cast<int>(i);
    app_.ui->global<AnimView>().set_current_clip(current);
}

void AnimViewer::rebuild_graph_rows() {
    const cm::AnimState& s = *state();
    cm::AnimGraphOptions o;
    o.mode = graph_mode_;
    o.filter = graph_filter_;
    o.expanded = expanded_;
    o.model_name = [](uint32_t file) { return cm::viewer_name_of_file(file); };
    if (tree_on()) graph_rows_ = s.blend ? cm::anim_blend_rows(*s.blend, graph_filter_, expanded_) : std::vector<cm::AnimGraphRow>();
    else graph_rows_ = s.graph ? cm::anim_graph_rows(*s.graph, o) : std::vector<cm::AnimGraphRow>();
    std::vector<AnimNodeItem> items;
    items.reserve(graph_rows_.size());
    int current = -1;
    for (size_t i = 0; i < graph_rows_.size(); ++i) {
        const cm::AnimGraphRow& r = graph_rows_[i];
        AnimNodeItem it{};
        it.text = ss(r.text);
        it.detail = ss(r.detail);
        it.depth = r.depth;
        it.kind = static_cast<int>(r.kind);
        it.expandable = r.expandable;
        it.expanded = r.expanded;
        it.playable = r.playable;
        it.jump = r.kind == cm::AnimNodeKind::Transition && r.target_state >= 0;
        items.push_back(it);
        if (playing_.set && current < 0 && r.playable && r.kind == playing_.kind && r.machine == playing_.machine &&
            r.state == playing_.state && r.variant == playing_.variant && r.sequence == playing_.sequence && r.clip == playing_.clip)
            current = static_cast<int>(i);
    }
    nodes_->set_vector(std::move(items));
    app_.ui->global<AnimView>().set_current_node(current);
}

void AnimViewer::click_clip(int row) {
    if (!state() || row < 0 || static_cast<size_t>(row) >= clip_rows_.size()) return;
    const cm::AnimState& s = *state();
    const int clip = clip_rows_[static_cast<size_t>(row)].clip;
    if ((s.kind != 1 && s.kind != 3) || clip < 0) return;  // a stance's heading plays nothing
    app_.ui->global<AnimView>().set_current_clip(row);
    if (s.kind == 3) play_model_clip(clip);
    else play_file_clip(clip);
}

int AnimViewer::file_clip() const {
    const cm::AnimState* s = state();
    return !s || s->kind != 1 ? -1 : s->host_full ? full_clip_ : s->clip ? s->clip_index : -1;
}

void AnimViewer::play_file_clip(int clip) {
    if (!state() || state()->kind != 1 || clip < 0) return;
    if (state()->host_full) play_full_clip(clip);
    else session_->play_clip(clip);
}

void AnimViewer::set_clip_filter(const std::string& text) {
    clip_filter_ = text;
    if (app_.ui->global<AnimView>().get_clip_filter() != ss(text)) app_.ui->global<AnimView>().set_clip_filter(ss(text));
    if (state()) rebuild_clip_rows();
}

void AnimViewer::reveal_node(int row) {
    // A few rows of what leads to it stay above. On the next turn: the list has to
    // know its new rows before it takes an offset.
    const float y = -std::max(0, row - 3) * kRowHeight;
    const std::weak_ptr<bool> alive = alive_;
    slint::invoke_from_event_loop([this, alive, y] {
        if (!alive.expired()) app_.ui->global<AnimView>().set_graph_scroll_y(y);
    });
}

void AnimViewer::click_node(int row) {
    if (!state() || row < 0 || static_cast<size_t>(row) >= graph_rows_.size()) return;
    const cm::AnimGraphRow r = graph_rows_[static_cast<size_t>(row)];
    if (r.kind == cm::AnimNodeKind::Clip) {
        playing_ = {};
        playing_.set = true;
        playing_.kind = r.kind;
        playing_.clip = r.clip;
        app_.ui->global<AnimView>().set_current_node(row);
        if (model_state_.kind) play_model_clip(r.clip);
        else if (session_->state().host_full) play_full_clip(r.clip);
        else session_->play_blend_clip(r.clip);
        return;
    }
    if (r.playable) {
        playing_ = Playing{true, r.kind, r.machine, r.state, r.variant, r.sequence, r.once};
        app_.ui->global<AnimView>().set_current_node(row);
        session_->play_sequence(r.sequence, r.machine, !r.once, stance_, r.variant);
        return;
    }
    if (r.kind == cm::AnimNodeKind::Transition && r.target_state >= 0) {
        // Follow it: open the machine, find the target state's line and play it.
        auto find = [&] {
            for (size_t i = 0; i < graph_rows_.size(); ++i)
                if (graph_rows_[i].kind == cm::AnimNodeKind::State && graph_rows_[i].machine == r.machine &&
                    graph_rows_[i].state == r.target_state)
                    return static_cast<int>(i);
            return -1;
        };
        expanded_.insert(cm::anim_machine_key(r.machine));
        int at = find();
        if (at < 0 && !graph_filter_.empty()) {
            set_graph_filter({});  // the target is filtered out: show the whole machine
            at = find();
        }
        if (at < 0) return;
        reveal_node(at);
        if (graph_rows_[static_cast<size_t>(at)].playable) click_node(at);
        return;
    }
    if (r.expandable) toggle_node(row);
}

void AnimViewer::toggle_node(int row) {
    if (!state() || row < 0 || static_cast<size_t>(row) >= graph_rows_.size()) return;
    const uint64_t key = graph_rows_[static_cast<size_t>(row)].key;
    if (!key || !graph_rows_[static_cast<size_t>(row)].expandable) return;
    if (!expanded_.erase(key)) expanded_.insert(key);
    rebuild_graph_rows();
}

void AnimViewer::set_graph_mode(int mode) {
    mode = std::clamp(mode, 0, 2);
    if (mode == graph_mode_) return;
    graph_mode_ = mode;
    const auto& v = app_.ui->global<AnimView>();
    tree_asked_ = false;
    v.set_graph_mode(mode);
    v.set_graph_scroll_y(0);
    if (!session_) return;
    sync_tree();
    rebuild_graph_rows();
}

void AnimViewer::set_clip_mode(int mode) {
    if (clip_tree_ == (mode == 1) && move_on_ == (mode == 2)) return;
    clip_tree_ = mode == 1;
    move_on_ = mode == 2;
    move_->close();
    const auto& v = app_.ui->global<AnimView>();
    tree_asked_ = false;
    v.set_clip_mode(move_on_ ? 2 : clip_tree_ ? 1 : 0);
    v.set_graph_scroll_y(0);
    if (!state()) return;
    sync_tree();
    rebuild_graph_rows();
    rebuild_clip_rows();
    open_move();
}

bool AnimViewer::tree_on() const {
    const int kind = state() ? state()->kind : 0;
    return ((kind == 1 || kind == 3) && clip_tree_) || (kind == 2 && graph_mode_ == 2);
}

// The proposed blend tree: asked for when it first shows and when another model goes up,
// listed again when it (or the speeds in it) arrives.
void AnimViewer::sync_tree() {
    const cm::AnimState& s = *state();
    const auto& v = app_.ui->global<AnimView>();
    const bool on = tree_on();
    v.set_tree_on(on);
    v.set_tree_busy(on && s.blend_busy);
    v.set_tree_summary(ss(on && s.blend ? cm::anim_blend_summary(*s.blend, graph_filter_) : std::string()));
    // A file's list shows the speeds of its imported clips, which the tree's job reads.
    const bool speeds = s.kind == 1 && s.file && !s.file->imports.empty();
    if (speeds && s.blend && s.blend.get() != speeds_seen_ && !speeds_timer_.running())
        speeds_timer_.start(slint::TimerMode::SingleShot, milliseconds(300), [this] {
            if (state() && state()->kind == 1 && state()->blend.get() != speeds_seen_) rebuild_clip_rows(true);
        });
    if (!on && !speeds) return;
    if (!s.blend_busy && (s.kind == 1 ? s.file != nullptr : s.graph != nullptr)) {
        const bool other = s.kind == 2 && s.blend && s.host && !s.busy && s.host_file && s.host_file != s.blend->model;
        if ((!s.blend && !tree_asked_) || other) {
            tree_asked_ = true;
            session_->build_blend(0);  // comes back here through `changed`
            return;
        }
    }
    if (!on || s.blend.get() == blend_seen_) return;
    const bool first = !blend_seen_ || !s.blend || s.blend->model != blend_model_;
    blend_seen_ = s.blend.get();
    if (first && s.blend) {
        blend_model_ = s.blend->model;
        const std::set<uint64_t> open = cm::anim_blend_open(*s.blend);
        expanded_.insert(open.begin(), open.end());
    }
    rebuild_graph_rows();
}

void AnimViewer::show_tree(uint64_t sequence) {
    if (!session_ || session_->state().kind != 2) return;
    if (!session_->state().graph) {
        show_sequence_ = {true, sequence, -1, true};
        return;
    }
    const auto& v = app_.ui->global<AnimView>();
    if (v.get_side_tab() != 0) v.set_side_tab(0);
    playing_ = {};
    session_->clear_clip();
    session_->build_blend(sequence);
    set_graph_filter(cm::anim_sequence_label(sequence));
    set_graph_mode(2);
}

void AnimViewer::show_sequence(uint64_t sequence, int variant) {
    if (!session_ || session_->state().kind != 2) return;
    const std::shared_ptr<const ex::AnimGraphView> graph = session_->state().graph;
    if (!graph) {
        show_sequence_ = {true, sequence, variant, false};
        return;
    }
    const auto& v = app_.ui->global<AnimView>();
    if (v.get_side_tab() != 0) v.set_side_tab(0);
    set_graph_mode(1);
    for (size_t i = 0; i < graph->extras.sequences.size(); ++i)
        if (graph->extras.sequences[i].sequence == sequence) expanded_.insert(cm::anim_sequence_key(i));
    set_graph_filter(cm::anim_sequence_label(sequence));  // rebuilds the rows
    for (size_t i = 0; i < graph_rows_.size(); ++i) {
        const cm::AnimGraphRow& r = graph_rows_[i];
        const bool hit = r.sequence == sequence && (variant < 0 ? r.kind == cm::AnimNodeKind::Sequence
                                                                : r.kind == cm::AnimNodeKind::SequenceVariant && r.variant == variant);
        if (!hit) continue;
        reveal_node(static_cast<int>(i));
        click_node(static_cast<int>(i));
        return;
    }
}

void AnimViewer::set_graph_filter(const std::string& text) {
    graph_filter_ = text;
    const auto& v = app_.ui->global<AnimView>();
    if (v.get_graph_filter() != ss(text)) v.set_graph_filter(ss(text));
    v.set_graph_scroll_y(0);
    if (!state()) return;
    rebuild_graph_rows();
    sync_tree();   // its count
}

// --------------------------------------------------------------- transport --

void AnimViewer::push_timeline(const std::vector<ex::AnimEvent>& events) {
    timeline_ = cm::anim_timeline(events, duration_, skill_on() ? "skill" : "clip");
    std::vector<AnimMarkerItem> marks;
    for (const cm::AnimMarker& m : timeline_.markers) {
        AnimMarkerItem it{};
        it.pos = m.pos;
        it.span = m.span;
        it.kind = m.kind;
        it.proven = m.proven;
        it.outside = m.outside;
        marks.push_back(it);
    }
    std::vector<AnimEventItem> rows;
    for (const cm::AnimEventRow& r : timeline_.rows) {
        AnimEventItem it{};
        it.time = ss(r.time);
        it.kind = ss(r.kind);
        it.name = ss(r.name);
        it.payload = ss(r.payload);
        it.kind_id = r.kind_id;
        it.proven = r.proven;
        rows.push_back(it);
    }
    markers_->set_vector(std::move(marks));
    events_->set_vector(std::move(rows));
}

void AnimViewer::push_position() {
    const auto& v = app_.ui->global<AnimView>();
    v.set_position(duration_ > 0.0f ? std::clamp(clock_.time / duration_, 0.0f, 1.0f) : 0.0f);
    v.set_time_label(ss(v.get_has_clip() ? cm::anim_time_label(clock_.time, duration_) : std::string()));
    int current = -1;
    for (size_t i = 0; i < timeline_.rows.size(); ++i)
        if (timeline_.rows[i].seconds <= clock_.time + 1e-4f) current = static_cast<int>(i);
    v.set_current_event(v.get_has_clip() ? current : -1);
    v.set_playing(clock_.playing);
    if (host_on_show_) cm::follow_sought_sounds(clock_.playing && !scrubbing_, cm::model_speed());
}

void AnimViewer::run_clock(bool on) {
    if (!on) {
        clock_timer_.stop();
        return;
    }
    last_tick_ = Clock::now();
    clock_timer_.run(app_.top);
}

void AnimViewer::tick() {
    const Clock::time_point now = Clock::now();
    // A stalled loop (a menu, a dialog) is not played through in one jump.
    const float dt = std::min(0.1f, std::chrono::duration<float>(now - last_tick_).count());
    last_tick_ = now;
    if (move_->active()) return move_->tick(dt * cm::model_speed());
    if (scrubbing_ || !clock_.playing) return;
    // The effects at the clip's speed; the clip is sought, not played.
    if (skill_on()) {
        cm::SkillPlay& play = skill_->play();
        clock_ = play.advance(clock_, dt, speed_, loop_);
        cm::set_model_speed(static_cast<float>(play.effect_speed(clock_.time)) * speed_);
        if (play.take_moved()) {
            push_timeline(play.events());
            skill_->push();
        }
    } else {
        clock_ = cm::anim_advance(clock_, dt, speed_, duration_, loop_);
        cm::set_model_speed(speed_);
    }
    show_pose();
    push_position();
    if (!clock_.playing) run_clock(false);
}

void AnimViewer::show_pose() {
    if (!host_on_show_) return;
    const float at = skill_on() ? static_cast<float>(skill_->play().clip_time(clock_.time)) : clock_.time;
    if (session_ && !session_->state().parts.empty()) cm::anim_seek_parts(session_->state().parts, at);
    else cm::anim_seek(at);
}

void AnimViewer::skill_changed(double seconds) {
    if (!session_ || !skill_->play().has()) return;
    const cm::AnimState& s = session_->state();
    const bool on = skill_on();
    duration_ = on ? static_cast<float>(skill_->play().total()) : s.duration;
    clock_.time = std::clamp(static_cast<float>(seconds), 0.0f, duration_);
    app_.ui->global<AnimView>().set_has_clip(on || s.clip);
    push_timeline(on ? skill_->play().events() : s.events);
    show_pose();
    push_position();
}

void AnimViewer::toggle_play() {
    if (model_state_.kind) {
        cm::control_click(cm::Control::AnimPlay);
        app_.refresh_controls();
        return;
    }
    if (!app_.ui->global<AnimView>().get_has_clip() || duration_ <= 0.0f) return;
    if (!clock_.playing && !loop_ && clock_.time >= duration_ - 1e-4f) {  // from the top again
        clock_.time = 0.0f;
        if (skill_on()) skill_->play().restart();
    }
    clock_.playing = !clock_.playing;
    run_clock(clock_.playing);
    push_position();
}

void AnimViewer::seek(float position, bool final) {
    if (!app_.ui->global<AnimView>().get_has_clip() || duration_ <= 0.0f) return;
    scrubbing_ = !final;
    clock_.time = std::clamp(position, 0.0f, 1.0f) * duration_;
    show_pose();
    push_position();
}

void AnimViewer::set_speed(float speed) {
    speed_ = std::clamp(speed, 0.05f, 8.0f);
    app_.ui->global<AnimView>().set_speed_label(ss(speed_label(speed_)));
}

void AnimViewer::rest_pose() {
    if (!session_) return;
    playing_ = {};
    const auto& v = app_.ui->global<AnimView>();
    v.set_current_node(-1);
    if (session_->state().host_full) {
        run_clock(false);
        clock_ = {};
        cm::control_set(cm::Control::AnimClip, 0, true);
        full_clip_ = -1;
        duration_ = 0.0f;
        v.set_has_clip(false);
        v.set_clip_name("");
        v.set_current_clip(-1);
        push_timeline({});
        push_position();
        return;
    }
    session_->clear_clip();  // the state changes: sync() puts the bind pose up
    v.set_current_clip(-1);
}

void AnimViewer::load_all() {
    if (session_) session_->load_all_clips();
}

// ------------------------------------------------------------------- menus --

void AnimViewer::pick_host(uint32_t fileId, bool remember) {
    if (!session_ || !session_->state().kind) return;
    if (remember && fileId) {
        if (session_->state().kind == 1) cm::anim_remember_host(fileId);
        else cm::anim_remember_graph_model(fileId);
    }
    const bool tree = session_->state().kind == 2 && tree_on();
    if (tree) {
        playing_ = {};
        session_->clear_clip();
    }
    session_->pick_host(fileId);
    if (tree) session_->build_blend(0);
}

void AnimViewer::set_stance(char stance) {
    if (stance < 'a' || stance > 'z') return;
    stance_ = stance;
    app_.ui->global<AnimView>().set_stance(ss(std::string("Stance ") + stance_));
    if (session_ && playing_.set && playing_.sequence && session_->state().kind == 2)
        session_->play_sequence(playing_.sequence, playing_.machine, !playing_.once, stance_, playing_.variant);
}

void AnimViewer::open_host_menu(float x, float y) {
    if (!session_ || !app_.core_ready || app_.quitting) return;
    const cm::AnimState& s = session_->state();
    if (!s.kind) return;
    enum : UINT_PTR { kAuto = 1, kLast, kByFile, kByBase, kLoadAll, kFirst = 100 };
    constexpr size_t kMost = 24;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (!s.host_picked ? MF_CHECKED : 0), kAuto,
                s.kind == 1 ? L"Automatic: a model that uses this file" : L"Automatic: the first model of the machine");
    const std::vector<uint32_t> known = s.host_candidates;
    if (!known.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < known.size() && i < kMost; ++i)
        AppendMenuW(menu, MF_STRING | (s.host && s.host_file == known[i] ? MF_CHECKED : 0), kFirst + i,
                    to_wide(model_label(known[i])).c_str());
    if (known.size() > kMost)
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    to_wide(std::to_string(known.size() - kMost) + " more use it: name one by its file id").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (last_model_file_)
        AppendMenuW(menu, MF_STRING, kLast, to_wide("The model last looked at: " + model_label(last_model_file_)).c_str());
    AppendMenuW(menu, MF_STRING, kByFile, L"A model by its file id...");
    AppendMenuW(menu, MF_STRING, kByBase, L"A model by its base id...");
    const bool can_load_all = app_.ui->global<AnimView>().get_can_load_all();
    if (can_load_all) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kLoadAll, L"Load every clip of this file (as the classic window does)");
    }
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (!pick || !session_) return;
    const auto& v = app_.ui->global<AnimView>();
    if (pick == kAuto) {
        pick_host(0, false);
    } else if (pick == kLast) {
        pick_host(last_model_file_, true);
    } else if (pick == kByFile || pick == kByBase) {
        pick_mode_ = pick == kByBase ? 1 : 0;
        v.set_pick_placeholder(pick_mode_ ? "Base id of a model, then Enter" : "File id of a model, then Enter");
        v.set_pick_text("");
        v.set_side_tab(0);
        v.set_pick_open(true);
        app_.focus_shell();
    } else if (pick == kLoadAll) {
        load_all();
    } else if (pick >= kFirst && pick - kFirst < known.size()) {
        pick_host(known[pick - kFirst], true);
    }
}

void AnimViewer::accept_pick(const std::string& text) {
    const unsigned long n = std::strtoul(text.c_str(), nullptr, 10);
    if (!n || n > 0xFFFFFFFFul) {
        app_.ui->set_status_task("Type the model's number.");
        return;
    }
    uint32_t file = static_cast<uint32_t>(n);
    if (pick_mode_ == 1) {
        const std::vector<uint32_t> files = cm::file_ids_of_base(file);
        if (files.empty()) {
            app_.ui->set_status_task(ss("No entry has base id " + std::to_string(n) + "."));
            return;
        }
        file = files.front();
    } else if (!cm::base_of_file_id(file)) {
        app_.ui->set_status_task(ss("No entry has file id " + std::to_string(n) + "."));
        return;
    }
    app_.ui->global<AnimView>().set_pick_open(false);
    pick_host(file, true);
}

void AnimViewer::open_stance_menu(float x, float y) {
    if (!session_ || !app_.core_ready || app_.quitting) return;
    const std::string stances = session_->state().stances;
    if (stances.empty()) return;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < stances.size(); ++i) {
        std::wstring label(1, static_cast<wchar_t>(stances[i]));
        if (stances[i] == 'u') label += L"   (unarmed)";
        AppendMenuW(menu, MF_STRING | (stances[i] == stance_ ? MF_CHECKED : 0), i + 1, label.c_str());
    }
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= stances.size()) set_stance(stances[pick - 1]);
}

void AnimViewer::open_speed_menu(float x, float y) {
    if (!app_.core_ready || app_.quitting) return;
    static const float kSpeeds[] = {0.1f, 0.25f, 0.5f, 1.0f, 2.0f};
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < std::size(kSpeeds); ++i)
        AppendMenuW(menu, MF_STRING | (std::fabs(kSpeeds[i] - speed_) < 1e-4f ? MF_CHECKED : 0), i + 1,
                    to_wide(speed_label(kSpeeds[i])).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= std::size(kSpeeds)) set_speed(kSpeeds[pick - 1]);
}

} // namespace castlemist::shell
