/// @file
/// @brief The bone scale card's 3D view and sliders (shell_bone_play.h).

#include "shell_bone_play.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

namespace {

using std::chrono::milliseconds;

constexpr int kBoneViewKind = 52;  ///< ui/shell.slint, PreviewPane.kind

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// A slider's whole steps over [low, high]: 0.01 a step, half a degree for a turn.
struct Scale {
    float low = 0, high = 1, step = 0.01f;
    int max() const { return std::max(1, static_cast<int>(std::lround((high - low) / step))); }
    int at(float v) const { return std::clamp(static_cast<int>(std::lround((v - low) / step)), 0, max()); }
    float value(int s) const {
        // Whole hundredths, so that dragging back to 0 is 0.
        return std::clamp(std::round((low + static_cast<float>(s) * step) * 100.0f) / 100.0f, low, high);
    }
};

Scale region_scale(const cm::BoneRegionTweak& r) {
    return {std::min(-1.0f, r.file_value), std::max(1.0f, r.file_value)};
}
Scale bone_scale(const cm::BoneTweak& b) {
    return b.min < b.max ? Scale{b.min, b.max} : Scale{b.min - 0.01f, b.min};
}

std::string number(float v, int digits = 2) {
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", digits, static_cast<double>(v == 0 ? 0.0f : v));
    return b;
}

} // namespace

BonePlayer::BonePlayer(App& app) : app_(app) {
    cm::EmotePlaySession::Env env;
    env.open = [shared = shared_] {
        std::lock_guard<std::mutex> lock(shared->m);
        return shared->dat_path.empty() || !shared->tpl ? nullptr : cm::emote_dat_source(shared->dat_path, shared->tpl, {});
    };
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { changed(); };
    session_ = std::make_unique<cm::EmotePlaySession>(std::move(env));

    const auto& v = app_.ui->global<AnimDocsView>();
    v.set_bone_edits(row_model_);
    v.set_bone_values(value_model_);
    v.on_bone_slid([this](int row, int step) { slide_row(row, step); });
    v.on_bone_row_reset([this](int row) { reset_row(row); });
    v.on_bone_clicked([this](int row) { select_row(row); });
    v.on_bone_value_slid([this](int which, int step) { slide_value(which, step); });
    v.on_bone_reset_all([this] { reset_all(); });
    v.on_bone_before_set([this](bool before) { set_before(before); });
    v.on_bone_table_toggled([this] { set_table(!table_); });
    v.on_bone_model_stepped([this](int by) { step_model(by); });
    v.on_bone_copy([this] { copy_json(); });
    v.on_bone_view_reset([this] {
        if (surface_) surface_->reset_view();
    });
}

BonePlayer::~BonePlayer() { shutdown(); }

void BonePlayer::shutdown() {
    alive_.reset();
    find_timer_.stop();
    surface_.reset();
    session_.reset();
}

bool BonePlayer::ready() const {
    const cm::EmotePlay* p = session_ ? session_->state().play.get() : nullptr;
    return base_ && !session_->state().busy && p && p->why == cm::EmoteWhy::Ok && surface_ && surface_->has_model();
}

// ------------------------------------------------------------------- entry --

void BonePlayer::open(uint32_t base, const castlemist::extract::BoneScaleDoc& doc, const std::string& dat_path,
                      std::shared_ptr<const nlohmann::json> tpl) {
    if (!session_) return;
    close();
    {
        std::lock_guard<std::mutex> lock(shared_->m);
        if (shared_->dat_path != dat_path || shared_->tpl != tpl) {
            shared_->dat_path = dat_path;
            shared_->tpl = std::move(tpl);
            session_->release();  // the models at hand are of another archive
        }
    }
    base_ = base;
    edit_ = cm::BoneScaleEdit(doc);
    on_body_.assign(edit_.bones().size(), true);
    selected_ = edit_.bones().empty() ? -1 : 0;
    models_ = {};
    models_.state = cm::BoneScaleModels::Building;
    push_rows();
    push_values();
    push_state();
    // On the next turn: the first look at the content list takes a moment.
    find_timer_.start(slint::TimerMode::SingleShot, milliseconds(1), [this] { find_models(); });
}

void BonePlayer::close() {
    find_timer_.stop();
    if (!base_) return;
    base_ = 0;
    model_ = 0;
    before_ = table_ = found_ = false;
    models_ = {};
    edit_ = {};
    clear_view();
    if (session_) session_->stop();
    push_rows();
    push_values();
    push_state();
}

void BonePlayer::find_models() {
    if (!session_ || !base_) return;
    models_ = cm::bone_scale_models(base_);
    if (models_.state == cm::BoneScaleModels::Building) {
        find_timer_.start(slint::TimerMode::SingleShot, milliseconds(500), [this] { find_models(); });
        push_state();
        return;
    }
    found_ = true;
    if (models_.files.empty()) push_state();
    else show_model();
}

void BonePlayer::show_model() {
    if (!session_ || !base_ || models_.files.empty()) return;
    model_ = std::clamp(model_, 0, static_cast<int>(models_.files.size()) - 1);
    cm::EmoteAsk ask;
    ask.body_only = true;
    ask.body_models = models_.files;
    ask.timing.modelFileId = models_.files[static_cast<size_t>(model_)];
    used_ = true;
    leaving_ = false;
    session_->play(ask);
}

void BonePlayer::step_model(int by) {
    const int n = static_cast<int>(models_.files.size());
    if (n < 2) return;
    model_ = ((model_ + by) % n + n) % n;
    show_model();
}

// ------------------------------------------------------------------- state --

void BonePlayer::changed() {
    if (!session_ || !alive_ || app_.quitting || !base_) return;
    const cm::EmotePlayState& s = session_->state();
    if (!s.busy && s.play) {
        if (s.play->why == cm::EmoteWhy::Ok && s.play->body) {
            const cm::EmotePlay& p = *s.play;
            if (!surface_) surface_ = castlemist::ui::ModelSurface::create(app_.top);
            if (surface_) {
                if (surface_->model() != p.body.get()) surface_->set_model(p.body, /*keep_view=*/body_file_ == p.body_file);
                body_file_ = p.body_file;
                on_body_ = cm::bones_on_body(*p.body, edit_);
                apply();
                push_rows();
            }
        } else {
            clear_view();
        }
    }
    push_state();
    place_view();
}

void BonePlayer::apply() {
    if (!surface_ || !surface_->has_model()) return;
    if (before_) {
        surface_->pose_clip(-1, 0);
        return;
    }
    surface_->set_clips(*cm::bone_scale_pose(*surface_->model(), edit_).carrier);
    surface_->pose_clip(0, 0);
}

void BonePlayer::clear_view() {
    body_file_ = 0;
    if (!surface_) return;
    const bool focused = GetFocus() == surface_->window();
    surface_->hide();
    surface_->set_model(nullptr);
    if (focused) app_.focus_shell();
}

void BonePlayer::leave() {
    leaving_ = false;
    if (!session_ || !used_) return;
    used_ = false;
    clear_view();
    surface_.reset();
    session_->release();
    push_state();
}

void BonePlayer::push_state() {
    const auto& v = app_.ui->global<AnimDocsView>();
    const cm::EmotePlayState& s = session_->state();
    const bool looking = !found_ || (!models_.files.empty() && (s.busy || !s.play));
    std::string line = cm::bone_no_model_line(models_.state, !models_.files.empty(), s.busy ? nullptr : s.play.get());
    if (line.empty() && !looking && base_ && !ready()) line = "No model to show: Direct3D 11 is not available.";
    // 0 no model: the text view. 1 on its way. 2 on show.
    v.set_bone_state(!base_ ? 0 : ready() ? 2 : looking ? 1 : 0);
    v.set_bone_line(ss(looking && line.empty() ? "Loading the model\xE2\x80\xA6" : line));
    std::string label;
    if (!models_.files.empty()) {
        label = s.play && !s.play->label.empty() ? s.play->label : "Model " + std::to_string(models_.files[static_cast<size_t>(model_)]);
        if (models_.files.size() > 1)
            label += " \xC2\xB7 " + std::to_string(model_ + 1) + " of " + std::to_string(models_.files.size());
        const auto missing = std::count(on_body_.begin(), on_body_.end(), false);
        if (ready() && missing) label += " \xC2\xB7 " + std::to_string(missing) + " bones are not on it";
    }
    v.set_bone_model(ss(label));
    v.set_bone_model_count(static_cast<int>(models_.files.size()));
    v.set_bone_before(before_);
    v.set_bone_table(table_);
    v.set_bone_changed(edit_.changed());
}

// -------------------------------------------------------------------- rows --

AnimDocBoneEdit BonePlayer::row_item(const Row& r) const {
    AnimDocBoneEdit it{};
    it.region = r.region;
    if (r.region) {
        const cm::BoneRegionTweak& g = edit_.regions()[r.index];
        const Scale s = region_scale(g);
        it.name = ss(g.name);
        it.step = s.at(g.value);
        it.max = s.max();
        it.zero = static_cast<float>(s.at(0)) / static_cast<float>(s.max());
        it.text = ss(number(g.value));
        it.present = true;
        it.changed = g.value != g.file_value ||
                     std::any_of(g.bones.begin(), g.bones.end(), [&](size_t b) { return edit_.bones()[b].changed(); });
        return it;
    }
    const cm::BoneTweak& b = edit_.bones()[r.index];
    const Scale s = bone_scale(b);
    it.name = ss(b.name);
    it.step = s.at(b.amount);
    it.max = b.min < b.max ? s.max() : 0;
    it.zero = static_cast<float>(s.at(0)) / static_cast<float>(s.max());
    it.text = ss(number(b.amount));
    it.present = on_body_.size() <= r.index || on_body_[r.index];
    it.changed = b.changed();
    it.selected = static_cast<int>(r.index) == selected_;
    return it;
}

void BonePlayer::push_rows() {
    rows_.clear();
    for (size_t g = 0; g < edit_.regions().size(); ++g) {
        rows_.push_back({true, g});
        for (size_t b : edit_.regions()[g].bones) rows_.push_back({false, b});
    }
    std::vector<AnimDocBoneEdit> items;
    items.reserve(rows_.size());
    for (const Row& r : rows_) items.push_back(row_item(r));
    row_model_->set_vector(std::move(items));
}

void BonePlayer::push_row(size_t row) {
    // In place: the row under a dragged slider has to live on.
    if (row < rows_.size()) row_model_->set_row_data(row, row_item(rows_[row]));
}

void BonePlayer::push_values() {
    static const char* const kNames[9] = {"Turn X", "Turn Y", "Turn Z", "Size X", "Size Y", "Size Z", "Place X", "Place Y", "Place Z"};
    const auto& v = app_.ui->global<AnimDocsView>();
    if (selected_ < 0 || static_cast<size_t>(selected_) >= edit_.bones().size()) {
        value_model_->set_vector({});
        v.set_bone_title("");
        v.set_bone_facts("");
        return;
    }
    const cm::BoneTweak& b = edit_.bones()[static_cast<size_t>(selected_)];
    for (int k = 0; k < 9; ++k) {
        const auto [low, high] = edit_.value_limit(static_cast<size_t>(selected_), k);
        const Scale s{low, high, k < 3 ? 0.5f : 0.01f};
        const size_t at = static_cast<size_t>(k);
        AnimDocBoneValue it{};
        it.name = kNames[k];
        it.step = s.at(b.values[at]);
        it.max = s.max();
        it.zero = static_cast<float>(s.at(0)) / static_cast<float>(s.max());
        // Sizes are stored as what is added to 1.
        it.text = ss(k < 3 ? number(b.values[at], 1) + "\xC2\xB0" : k < 6 ? "\xC3\x97" + number(1 + b.values[at]) : number(b.values[at]));
        it.changed = b.values[at] != b.file_values[at];
        if (value_model_->row_count() > at) value_model_->set_row_data(at, it);
        else value_model_->push_back(it);
    }
    v.set_bone_title(ss(b.name));
    std::string facts = b.flags & cm::kBoneScaleBothSides ? "left and right" : "this side only";
    const char last = b.name.empty() ? '\0' : b.name.back();
    if (!(b.flags & cm::kBoneScaleBothSides) && last != 'l' && last != 'r') facts.clear();
    facts += (facts.empty() ? "" : " \xC2\xB7 ");
    facts += b.flags & cm::kBoneScaleOwnOnly ? "size: this bone only" : "size: child bones too";
    v.set_bone_facts(ss(facts));
}

// ----------------------------------------------------------------- sliders --

void BonePlayer::slide_row(int row, int step) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const Row r = rows_[static_cast<size_t>(row)];
    if (r.region) {
        edit_.set_region(r.index, region_scale(edit_.regions()[r.index]).value(step));
        for (size_t i = 0; i <= edit_.regions()[r.index].bones.size(); ++i) push_row(static_cast<size_t>(row) + i);
    } else {
        edit_.set_amount(r.index, bone_scale(edit_.bones()[r.index]).value(step));
        select_row(row);
        for (size_t i = static_cast<size_t>(row) + 1; i-- > 0;)
            if (rows_[i].region) {
                push_row(i);  // its reset button
                break;
            }
    }
    before_ = false;  // a slider that shows nothing would look broken
    apply();
    push_state();
}

void BonePlayer::select_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size() || rows_[static_cast<size_t>(row)].region) return;
    const int old = selected_;
    selected_ = static_cast<int>(rows_[static_cast<size_t>(row)].index);
    for (size_t i = 0; i < rows_.size(); ++i)
        if (!rows_[i].region && (static_cast<int>(rows_[i].index) == old || static_cast<int>(rows_[i].index) == selected_)) push_row(i);
    if (old != selected_) push_values();
}

void BonePlayer::reset_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const Row r = rows_[static_cast<size_t>(row)];
    if (r.region) edit_.reset_region(r.index);
    else edit_.reset_bone(r.index);
    for (size_t i = 0; i < rows_.size(); ++i) push_row(i);
    push_values();
    apply();
    push_state();
}

void BonePlayer::slide_value(int which, int step) {
    if (selected_ < 0 || which < 0 || which > 8) return;
    const auto [low, high] = edit_.value_limit(static_cast<size_t>(selected_), which);
    edit_.set_value(static_cast<size_t>(selected_), which, Scale{low, high, which < 3 ? 0.5f : 0.01f}.value(step));
    push_values();
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].region || static_cast<int>(rows_[i].index) == selected_) push_row(i);
    before_ = false;
    apply();
    push_state();
}

void BonePlayer::reset_all() {
    edit_.reset_all();
    for (size_t i = 0; i < rows_.size(); ++i) push_row(i);
    push_values();
    apply();
    push_state();
}

void BonePlayer::set_before(bool before) {
    before_ = before;
    apply();
    push_state();
}

void BonePlayer::set_table(bool table) {
    table_ = table;
    push_state();
    place_view();
}

void BonePlayer::copy_json() {
    if (!base_) return;
    const std::vector<uint32_t> files = cm::file_ids_of_base(base_);
    const bool ok = copy_text(app_.top, to_wide(cm::bone_scale_json(edit_, base_, files.empty() ? 0 : files.front())));
    app_.ui->set_status_task(ok ? "Copied the bone scales as JSON." : "Could not reach the clipboard.");
}

// ------------------------------------------------------------------- place --

void BonePlayer::place_view() {
    if (!session_ || !alive_) return;
    cm::EmoteViewFacts f;
    f.has_entry = app_.ui->get_has_entry();
    f.emote_page = app_.view_kind == kBoneViewKind && app_.ui->get_preview_tab() == 0;
    f.selected = base_ != 0 && !table_;
    f.overlay = app_.ui->get_overlay_open();
    f.minimized = IsIconic(app_.top) != FALSE;
    f.has_body = surface_ && surface_->has_model();
    // This may run inside a frame: no window and no property changes here.
    const auto later = [this](bool& flag, void (BonePlayer::*what)()) {
        if (flag) return;
        flag = true;
        slint::invoke_from_event_loop([this, alive = std::weak_ptr<bool>(alive_), &flag, what] {
            if (alive.expired() || !flag) return;
            flag = false;
            (this->*what)();
        });
    };
    if (cm::emote_view_left(f)) {
        returning_ = false;
        if (surface_) surface_->hide();
        if (used_) later(leaving_, &BonePlayer::leave);
        return;
    }
    leaving_ = false;
    // Back on the page (another tab was open): the model comes again, with the values as they are.
    if (base_ && found_ && !models_.files.empty() && !used_) later(returning_, &BonePlayer::show_model);
    if (!surface_) return;
    const float s = app_.ui->window().scale_factor();
    const auto px = [s](float v) { return static_cast<LONG>(std::lround(v * s)); };
    RECT r;
    r.left = px(app_.ui->get_emote_x());
    r.top = px(app_.ui->get_emote_y());
    r.right = px(app_.ui->get_emote_x() + app_.ui->get_emote_w());
    r.bottom = px(app_.ui->get_emote_y() + app_.ui->get_emote_h());
    if (ready() && cm::emote_view_shown(f) && r.right - r.left >= 8 && r.bottom - r.top >= 8) surface_->place(r);
    else surface_->hide();
}

} // namespace castlemist::shell
