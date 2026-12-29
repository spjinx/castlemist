/// @file
/// @brief The Character Creation window's controller (castlemist/ui/char_creator.h).

#include "castlemist/ui/char_creator.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <cmath>
#include <cstdio>
#include <utility>

#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/game11_surface.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::char_editor {

namespace rp = castlemist::ripper;

namespace {
constexpr int kComposeJob = 1, kBuildJob = 2, kPhotoJob = 3, kInfuseJob = 4, kSlotJob = 16;   // + the slot
constexpr UINT_PTR kComposeTimer = 1, kPutTimer = 2, kInfuseTimer = 3;
constexpr UINT kComposeRestMs = 150;   // a quick run of edits is composed once
} // namespace

std::string frame_text(int frame, int frames) {
    if (frames <= 1) return {};
    char b[64];
    std::snprintf(b, sizeof b, "Frame %d of %d, %.2f s", frame + 1, frames, static_cast<double>(frame) / 30.0);
    return b;
}

float loop_time(float time, float duration) {
    if (!(duration > 0.0f) || !(time > 0.0f)) return 0.0f;
    return time > duration ? std::fmod(time, duration) : time;
}

CharCreator::CharCreator(HWND parent, Gw2Dat& dat) : dat_(dat) {
    game_ = Game11Surface::create(parent, error_);
    if (!game_) return;
    model_ = ModelSurface::create(parent);
    worker_ = std::make_unique<ToolWorker>();
    worker_->on_timer = [this](UINT_PTR id) {
        if (id == kComposeTimer) compose();
        if (id == kPutTimer) put_next();
        if (id == kInfuseTimer) infuse_next();
    };
    editor_ = std::make_unique<Editor>(dat, game_->view());
    g_app->on_game_views_emptied[this] = [this] {
        pose_ = preview::bind_pose();   // no clock runs on
        game_->changed();
        if (on_emptied) on_emptied();
    };
}

CharCreator::~CharCreator() {
    if (g_app) g_app->on_game_views_emptied.erase(this);
}

void CharCreator::edited() {
    stale_ = true;
    if (!game_) return;
    game_->changed();
    if (mode_ != PaneMode::Game11) worker_->set_timer(kComposeTimer, kComposeRestMs);
}

void CharCreator::started() {
    pose_ = preview::bind_pose();
    clock_on_model_ = false;
    fresh_ = true;
    ++generation_;   // a character still being composed is the last one
    busy_ = false;
    compose_error_.clear();
    if (model_) model_->set_model(nullptr);
    game_->reset_view();
    hide();
    if (placed_) place(at_);
    edited();
}

bool CharCreator::build(int race, std::string& error) {
    if (!editor_) return error = error_, false;
    std::shared_ptr<const Editor::Plan> plan = editor_->plan(race, error);
    if (plan) prepare(std::move(plan));
    return building_ && error.empty();
}

bool CharCreator::build(const character::CharacterManifest& manifest, const rp::AssemblyOptions& look, std::string& error,
                        character::WornOutfit outfit) {
    if (!editor_) return error = error_, false;
    std::shared_ptr<const Editor::Plan> plan = editor_->plan(manifest, look, error, outfit);
    if (plan) prepare(std::move(plan));
    return building_ && error.empty();
}

void CharCreator::prepare(std::shared_ptr<const Editor::Plan> plan) {
    if (g_app && g_app->views_down) wake_lost_views();   // the view it goes on
    building_ = true;
    coming_.clear();
    ++infusion_;
    infusing_ = false;
    const unsigned build = ++build_;
    worker_->post(kBuildJob, dat_.file_info.file_path, [this, build, plan = std::move(plan)](Gw2Dat* dat) -> ToolWorker::Done {
        std::shared_ptr<Editor::Groundwork> ground = dat ? Editor::prepare(*dat, *plan) : nullptr;
        return [this, build, plan, ground = std::move(ground)] {
            if (build != build_) return;   // another was asked for since
            Putting putting{build, {}};
            std::string error = "the archive does not open";
            if (ground && editor_->begin(plan, *ground, putting.notes, error = {})) {
                putting_ = std::move(putting);
                game_->hold(true);
                worker_->set_timer(kPutTimer, 1);
                return;
            }
            // The character before stays, and one still going on is finished first.
            while (putting_) put_next();
            // Nobody was told of that one, as this was on its way: the window is told now, still building.
            if (const std::optional<std::vector<std::string>> notes = std::exchange(untold_, std::nullopt); notes && on_built)
                on_built({}, *notes);
            building_ = false;
            if (on_built) on_built(error, {});
        };
    });
}

// By a timer, which lets everything else the window has to do go first.
void CharCreator::put_next() {
    if (!putting_) return;
    if (editor_->put_next(putting_->notes)) return worker_->set_timer(kPutTimer, 1);
    const Putting done = std::move(*putting_);
    putting_.reset();
    const bool newest = done.build == build_;
    if (newest) building_ = false;
    const bool there = editor_->live();
    if (there) started();
    game_->hold(false);
    untold_.reset();
    if (!newest && there) untold_ = done.notes;   // a later build is on its way; when that fails, this is the character shown
    if (newest && on_built) on_built(there ? "" : "the Game 1:1 view is gone", done.notes);
}

void CharCreator::change(Slot slot, uint32_t model, std::function<std::shared_ptr<const Editor::Wanted>()> wanted,
                         std::function<bool(Editor&, std::string&)> change) {
    const unsigned mine = ++change_;
    coming_[slot] = {mine, model};
    worker_->post(kSlotJob + static_cast<int>(slot), dat_.file_info.file_path,
                  [this, slot, model, mine, now = wanted(), wanted, change = std::move(change)](Gw2Dat* dat) -> ToolWorker::Done {
                      std::shared_ptr<Editor::Stock> parts = dat && now ? Editor::read(*dat, *now) : nullptr;
                      return [this, slot, model, mine, parts = std::move(parts), wanted, change] {
                          const auto it = coming_.find(slot);
                          if (it == coming_.end() || it->second.change != mine) return;   // another was asked for since
                          // The face went on while this hair was painted with the last one, or the other way round.
                          if (parts && !editor_->fits(*parts)) return this->change(slot, model, wanted, change);
                          coming_.erase(it);
                          std::string error;
                          if (!parts) {
                              error = "the archive does not open";
                          } else {
                              editor_->stock(parts);
                              const bool ok = change(*editor_, error);
                              editor_->stock(nullptr);
                              if (ok) edited();
                              else if (error.empty()) error = "it could not be put on";
                          }
                          if (on_changed) on_changed(slot, error);
                      };
                  });
}

void CharCreator::wear(Slot slot, const SlotRequest& request) {
    std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    if (error.empty() && editor_->want_apply(slot, request, error))
        return change(slot, 0,
                      [this, slot, request] {
                          std::string why;
                          return editor_->want_apply(slot, request, why);
                      },
                      [slot, request](Editor& ed, std::string& why) { return ed.apply(slot, request, why); });
    if (on_changed) on_changed(slot, error);
}

void CharCreator::step(Slot slot, int direction) {
    if (!live() || building_) return;
    const auto it = coming_.find(slot);
    const uint32_t from = it != coming_.end() && it->second.model ? it->second.model : editor_->stands_at(slot);
    const uint32_t model = editor_->next(slot, direction, from);
    change(slot, model, [this, slot, model] { return editor_->want_model(slot, model); },
           [slot, model](Editor& ed, std::string& why) { return ed.step_to(slot, model, why); });
}

void CharCreator::remove(Slot slot) {
    if (!live() || building_) return;
    change(slot, 0, [this, slot] { return editor_->want_remove(slot); }, [slot](Editor& ed, std::string&) { return ed.remove(slot), true; });
}

void CharCreator::infuse(uint32_t id) {
    const std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    if (!error.empty()) {
        if (on_infused) on_infused(error);
        return;
    }
    infusing_ = true;
    infuse_error_.clear();
    const unsigned mine = ++infusion_;
    worker_->post(kInfuseJob, dat_.file_info.file_path,
                  [this, id, mine, race = editor_->races()[static_cast<size_t>(editor_->race())]](Gw2Dat* dat) -> ToolWorker::Done {
                      auto effects = dat && id ? Editor::read_infusion(*dat, id, race) : nullptr;
                      return [this, id, mine, effects = std::move(effects)] {
                          if (mine != infusion_) return;   // another was asked for since
                          if (id && !effects) {
                              infusing_ = false;
                              if (on_infused) on_infused("item " + std::to_string(id) + " is no infusion with a look");
                              return;
                          }
                          editor_->set_infusion(id, effects);
                          infuse_next();
                      };
                  });
}

// By a timer, as put_next().
void CharCreator::infuse_next() {
    if (!infusing_) return;
    if (editor_->infuse_next(infuse_error_)) {
        game_->changed();
        return worker_->set_timer(kInfuseTimer, 1);
    }
    infusing_ = false;
    edited();
    if (on_infused) on_infused(infuse_error_);
}

// ---- the pane --------------------------------------------------------------------------

// Until the first composed character is in, Game 1:1 stays on show.
bool CharCreator::shows_model() const { return mode_ != PaneMode::Game11 && model_ && model_->has_model(); }

void CharCreator::place(const RECT& r) {
    at_ = r;
    placed_ = true;
    if (!game_) return;
    if (shows_model()) {
        model_->place(r);
        game_->hide();
    } else {
        game_->place(r);
        if (model_) model_->hide();
    }
}

void CharCreator::hide() {
    if (game_) game_->hide();
    if (model_) model_->hide();
}

void CharCreator::set_mode(PaneMode mode) {
    if (!game_ || mode == mode_ || (mode != PaneMode::Game11 && !model_)) return;
    const float t = time();
    mode_ = mode;
    if (mode != PaneMode::Game11) {
        model_->set_mode(static_cast<ModelSurface::Mode>(mode));
        if (stale_) compose();
    }
    pose_at(t);
    if (placed_) place(at_);
}

bool CharCreator::grid() const { return model_ && has_grid() && model_->grid(); }
void CharCreator::set_grid(bool on) {
    if (model_) model_->set_grid(on);
}
bool CharCreator::skeleton() const { return model_ && has_grid() && model_->skeleton(); }
void CharCreator::set_skeleton(bool on) {
    if (model_) model_->set_skeleton(on);
}

void CharCreator::reset_view() {
    if (game_) game_->reset_view();
    if (model_) model_->reset_view();
}

std::string CharCreator::note() const {
    if (!game_) return "No 3D view: " + error_ + ".";
    if (building_) return "Building the character...";
    if (!live())
        return editor_->race() < 0 ? std::string() : "The graphics card was reset. Press Build to see it again.";
    if (changing()) return "Reading the piece...";
    if (mode_ == PaneMode::Game11) return "Drawn with the game's own shaders. Drag to turn, wheel to zoom.";
    if (busy_ || stale_) return "Putting the character together for this view...";
    if (!compose_error_.empty()) return "This view could not be made: " + compose_error_;
    return "Preview colours, hidden meshes and picked bones show in Game 1:1 only.";
}

bool CharCreator::save_frame(const std::string& bmp_path, RECT& screen_rect) {
    if (!game_) return false;
    return shows_model() ? model_->save_frame(bmp_path, screen_rect) : game_->save_frame(bmp_path, screen_rect);
}

unsigned long long CharCreator::frames() const {
    return !game_ ? 0 : shows_model() ? model_->frames() : game_->frames();
}

shell::PhotoSource CharCreator::photo() {
    shell::PhotoSource src;
    if (!live() || !model_) return src;
    src.name = "Character";
    src.view = [this]() -> ModelSurface* { return shows_model() && !stale_ && !busy_ ? model_.get() : nullptr; };
    src.stop_load = [this] {
        if (photo_stop_) *photo_stop_ = true;
    };
    src.load = [this](shell::PhotoSource::Loaded done) {
        if (photo_stop_) *photo_stop_ = true;
        photo_stop_ = std::make_shared<std::atomic<bool>>(false);
        character::CharacterManifest manifest;
        rp::AssemblyOptions opt;
        editor_->composed(manifest, opt);
        opt.keep_covered_body = true;   // as compose()
        opt.game_materials = true;
        opt.animations = true;
        worker_->post(kPhotoJob, {}, [done, opt, manifest = std::move(manifest), dat = dat_.file_info.file_path,
                                      stop = photo_stop_](Gw2Dat*) mutable -> ToolWorker::Done {
            opt.cancel = stop.get();
            auto model = std::make_shared<ModelPreview>();
            std::string error;
            try {
                const rp::AssemblyReport report = rp::assemble_character_model(manifest, dat, *model, opt);
                if (!report.ok) error = report.error.empty() ? "the character could not be put together" : report.error;
                rp::glow_into_diffuse(*model);
                fit_model_bounds(*model);
            } catch (const std::exception& e) {
                error = e.what();
            }
            if (*stop) return nullptr;
            return [done, model, error] { done(error.empty() ? model : nullptr, error); };
        });
    };
    return src;
}

void CharCreator::compose() {
    if (!live() || !model_) return;
    worker_->kill_timer(kComposeTimer);
    character::CharacterManifest manifest;
    rp::AssemblyOptions opt;
    editor_->composed(manifest, opt);
    opt.keep_covered_body = true;   // under armor the body stays, hidden by UV discard
    opt.game_materials = true;
    if (pose_.clip >= 0) {
        opt.animations = true;
        opt.clip_prefixes = {rp::clean_clip_name(editor_->clip_name(pose_.clip))};
    }
    stale_ = false;
    busy_ = true;
    const unsigned gen = ++generation_;
    worker_->post(kComposeJob, {},
                  [this, gen, manifest = std::move(manifest), opt = std::move(opt),
                   dat = dat_.file_info.file_path](Gw2Dat*) -> ToolWorker::Done {
                      auto model = std::make_shared<ModelPreview>();
                      std::string error;
                      try {
                          const rp::AssemblyReport report = rp::assemble_character_model(manifest, dat, *model, opt);
                          if (!report.ok) error = report.error.empty() ? "it could not be put together" : report.error;
                          rp::glow_into_diffuse(*model);
                          fit_model_bounds(*model);
                      } catch (const std::exception& e) {
                          error = e.what();
                      }
                      return [this, gen, model = std::move(model), error = std::move(error)] {
                          if (gen != generation_) return;   // a newer one is on its way
                          busy_ = false;
                          ++composed_;
                          compose_error_ = error;
                          const float t = time();
                          if (error.empty()) {
                              model_->set_model(model, !fresh_);
                              model_->set_mode(static_cast<ModelSurface::Mode>(mode_ == PaneMode::Game11 ? PaneMode::Full : mode_));
                              // No game materials: the surface stays in Full.
                              if (mode_ != PaneMode::Game11) mode_ = static_cast<PaneMode>(model_->mode());
                              fresh_ = false;
                              pose_at(t);
                              if (placed_) place(at_);
                          }
                          if (on_change) on_change();
                      };
                  });
}

// ---- the clip --------------------------------------------------------------------------

float CharCreator::duration() const { return pose_.clip >= 0 && editor_ ? editor_->clip_duration(pose_.clip) : 0.0f; }

int CharCreator::model_clip() const {
    if (!shows_model() || pose_.clip < 0) return -1;
    const std::string want = editor_->clip_name(pose_.clip);
    for (int i = 0; i < model_->clip_count(); ++i)
        if (model_->clip_name(i) == want) return i;
    return -1;
}

float CharCreator::time() const {
    if (!playing()) return pose_.time;
    return loop_time(clock_on_model_ ? model_->clip_time() : editor_->time(), duration());
}

void CharCreator::pose_at(float seconds) {
    if (!live()) return;
    const int mc = model_clip();
    pose_.time = pose_.clip >= 0 ? seconds : 0.0f;
    clock_on_model_ = mc >= 0;
    if (model_ && model_->has_model()) {
        model_->play_clip(mc);
        if (mc >= 0) model_->seek(seconds);
        model_->set_playing(mc >= 0 && playing());
    }
    // Game 1:1 holds the same pose; its clock runs while it is the one on show (or while the
    // composed character has no such clip yet).
    editor_->set_clip(pose_.clip);
    editor_->seek(pose_.time);
    editor_->set_playing(playing() && !clock_on_model_);
    game_->changed();
}

void CharCreator::play_clip(int clip) {
    if (!live()) return;
    pose_ = preview::play(clip < editor_->clip_count() ? clip : -1);
    pose_at(0.0f);
    if (mode_ != PaneMode::Game11 && pose_.clip >= 0 && !clock_on_model_) compose();
    else if (mode_ == PaneMode::Game11) stale_ = true;   // the other modes carry only the clip picked
}

void CharCreator::toggle_playing() {
    if (!live() || pose_.clip < 0) return;
    const float t = time();
    pose_.kind = playing() ? preview::Pose::Kind::Paused : preview::Pose::Kind::Playing;
    pose_at(t);
}

void CharCreator::pause_on_frame(int frame) {
    if (!live() || pose_.clip < 0) return;
    pose_ = preview::pause_on_frame(pose_, frame, duration());
    pose_at(pose_.time);
}

void CharCreator::set_speed(float speed) {
    if (!game_) return;
    editor_->set_speed(speed);
    if (model_) model_->set_speed(speed);
}

int CharCreator::frame_count() const { return pose_.clip < 0 ? 1 : preview::frame_count(duration()); }
int CharCreator::frame() const { return pose_.clip < 0 ? 0 : preview::frame_at(time(), duration()); }

} // namespace castlemist::ui::char_editor
