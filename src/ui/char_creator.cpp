/// @file
/// @brief The Character Creation window's controller (castlemist/ui/char_creator.h).

#include "castlemist/ui/char_creator.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <utility>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/guild_emblem.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/char_export.h"
#include "castlemist/ui/char_poses.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "castlemist/ui/game11_surface.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_move.h"
#include "castlemist/ui/shell_riders.h"

namespace castlemist::ui::char_editor {

namespace rp = castlemist::ripper;

namespace {
constexpr int kComposeJob = 1, kBuildJob = 2, kPhotoJob = 3, kInfuseJob = 4, kPickJob = 5, kEmblemJob = 6, kSlotJob = 16;   // + the slot
constexpr UINT_PTR kComposeTimer = 1, kPutTimer = 2, kInfuseTimer = 3, kDressTimer = 4, kMoveTimer = 5;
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

CharCreator::CharCreator(HWND parent, Gw2Dat& dat)
    : dat_(dat), dice_((uint64_t{std::random_device{}()} << 32) ^ std::random_device{}() ^ GetTickCount64()) {
    game_ = Game11Surface::create(parent, error_);
    if (!game_) return;
    model_ = ModelSurface::create(parent);
    game_->set_character_view(view_);
    if (model_) model_->set_character_view(view_);
    game_->on_key = [this](WPARAM key) { return on_key && on_key(key); };
    if (model_) model_->on_key = game_->on_key;
    worker_ = std::make_unique<ToolWorker>();
    worker_->on_timer = [this](UINT_PTR id) {
        if (id == kComposeTimer) compose();
        if (id == kPutTimer) put_next();
        if (id == kInfuseTimer) infuse_next();
        if (id == kDressTimer) dress_next();
        if (id == kMoveTimer) move_step();
    };
    editor_ = std::make_unique<Editor>(dat, game_->view());
    CharacterExporter::Host files;
    files.owner = ExportOwner::Creation;
    files.own_folders = true;   // "Human Female" can be anybody
    files.nobody = [this] { return live() || building_ ? std::string() : std::string("Build a character first."); };
    files.not_yet = [this] { return building_ || going_ || changing() ? std::string("Wait until the character is ready.") : std::string(); };
    files.manifest = [this] {
        character::CharacterManifest who;
        rp::AssemblyOptions look;
        composed_for_files(*editor_, who, look);
        return who;
    };
    files.look = [this] {
        character::CharacterManifest who;
        rp::AssemblyOptions look;
        editor_->composed(who, look);
        return look;
    };
    files.say = [this](const std::string& text) {
        if (on_export_said) on_export_said(text);
    };
    files.busy_changed = [this] {
        if (on_export_busy) on_export_busy();
    };
    exporter_ = std::make_unique<CharacterExporter>(std::move(files));
    shell::offer_rider(this, [this](auto& who, auto& look) { return live() && (editor_->composed(who, look), true); });
    g_app->on_game_views_emptied[this] = [this] {
        pose_ = preview::bind_pose();   // no clock runs on
        stop_moving();
        game_->changed();
        if (on_emptied) on_emptied();
    };
}

CharCreator::~CharCreator() {
    shell::offer_rider(this, nullptr);
    if (pick_stop_) *pick_stop_ = true;
    if (g_app) g_app->on_game_views_emptied.erase(this);
}

void CharCreator::edit(const std::function<void(Editor&)>& fn, bool held) {
    settle();
    if (!live() || building_) return;
    fn(*editor_);
    edited(held);
}

void CharCreator::edited(bool held) {
    if (going_ && picking_ && !building_) {   // without edit(), and an undo is still being read: this is newer
        *pick_stop_ = true;
        ++pick_;
        picking_ = false;
        going_ = asked_ = 0;
    }
    record({}, held);
    redraw();
}

void CharCreator::redraw() {
    stale_ = true;
    if (!game_) return;
    follow_weapons();
    game_->changed();
    if (mode_ != PaneMode::Game11) worker_->set_timer(kComposeTimer, kComposeRestMs);
}

// The character as it is now is a step, when it is another one. Without @p what the difference says what it was.
void CharCreator::record(const std::string& what, bool held) {
    if (!live() || going_) return;
    Shown now{editor_->state(), kept()};
    const std::string name = !what.empty() || history_.empty() ? what : editor_->what_changed(*history_.now().state, *now.state);
    history_.edit(std::move(now), name, held, [](const Shown& a, const Shown& b) { return Editor::same(*a.state, *b.state); });
}

void CharCreator::keep(std::shared_ptr<const void> what) {
    if (!history_.empty()) history_.now().kept = std::move(what);
}

void CharCreator::started(const std::string& what) {
    begun();
    record(what);
    redraw();
}

// Another character is on the view.
void CharCreator::begun() {
    pose_ = preview::bind_pose();
    clock_on_model_ = false;
    fresh_ = true;
    ++generation_;   // a character still being composed is the last one
    busy_ = false;
    compose_error_.clear();
    if (model_) model_->set_model(nullptr);
    view_->set_race(editor_->races()[static_cast<size_t>(editor_->race())]);
    view_->reset(true);
    game_->reset_view();
    hide();
    if (placed_) place(at_);
    if (!moving_) return;
    if (editor_->rig_file() != moves_rig_) read_moves(stance_picked_ ? stance_ : 0);
    else begin_mix(true, false);   // the same race anew: the pad goes on
}

bool CharCreator::build(int race, std::string& error) {
    if (!editor_) return error = error_, false;
    std::shared_ptr<const Editor::Plan> plan = editor_->plan(race, error);
    if (plan) prepare(std::move(plan), race == editor_->race() ? "Rebuild" : "");
    return building_ && error.empty();
}

bool CharCreator::build(const character::CharacterManifest& manifest, const rp::AssemblyOptions& look, std::string& error,
                        character::WornOutfit outfit, std::shared_ptr<const Extras> extras, const std::string& what) {
    if (!editor_) return error = error_, false;
    std::shared_ptr<const Editor::Plan> plan = editor_->plan(manifest, look, error, outfit, std::move(extras));
    if (plan) prepare(std::move(plan), what);
    return building_ && error.empty();
}

void CharCreator::prepare(std::shared_ptr<const Editor::Plan> plan, const std::string& what, bool travels) {
    if (g_app && g_app->views_down) wake_lost_views();   // the view it goes on
    if (!travels) {
        settle();
        going_ = asked_ = 0;   // an undo that is itself still building: this one is newer
    }
    if (pick_stop_) *pick_stop_ = true;
    ++pick_;
    picking_ = turning_ = false;
    building_ = true;
    coming_.clear();
    ++infusion_;
    ++emblem_;
    infusing_ = infusing_on_ = false;
    const unsigned build = ++build_;
    worker_->post(kBuildJob, dat_.file_info.file_path, [this, build, what, travels, plan = std::move(plan)](Gw2Dat* dat) -> ToolWorker::Done {
        std::shared_ptr<Editor::Groundwork> ground = dat ? Editor::prepare(*dat, *plan) : nullptr;
        return [this, build, what, travels, plan, ground = std::move(ground)] {
            if (build != build_) return;   // another was asked for since
            Putting putting{build, {}, what, travels};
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
            if (travels) return travelled(history_.what(going_), error);
            record({});   // what an undo that this one stopped left there
            game_->hold(false);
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
    const bool there = editor_->live();
    if (done.travels && newest) {
        if (!there) {
            building_ = false;
            game_->hold(false);
            return travelled(history_.what(going_), "the Game 1:1 view is gone");
        }
        begun();
        return travel();   // its pieces now; the picture holds still until they are on
    }
    if (newest) building_ = false;
    if (there && done.travels) begun();
    else if (there) started(done.what);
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
                          finish_dressing();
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
    settle();
    std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    if (error.empty() && is_water_set(editor_->weapon_set()) && (slot == Slot::OffHand || slot == Slot::Shield)) error = "a water weapon needs both hands";
    if (error.empty() && editor_->want_apply(slot, request, error))
        return change(slot, 0,
                      [this, slot, request] {
                          std::string why;
                          return editor_->want_apply(slot, request, why);
                      },
                      [slot, request](Editor& ed, std::string& why) { return ed.apply(slot, request, why) && (ed.make_room(slot), true); });
    if (on_changed) on_changed(slot, error);
}

void CharCreator::step(Slot slot, int direction) {
    settle();
    if (!live() || building_) return;
    const auto it = coming_.find(slot);
    const uint32_t from = it != coming_.end() && it->second.model ? it->second.model : editor_->stands_at(slot);
    const uint32_t model = editor_->next(slot, direction, from);
    change(slot, model, [this, slot, model] { return editor_->want_model(slot, model); },
           [slot, model](Editor& ed, std::string& why) { return ed.step_to(slot, model, why) && (ed.make_room(slot), true); });
}

void CharCreator::remove(Slot slot) {
    settle();
    if (!live() || building_) return;
    change(slot, 0, [this, slot] { return editor_->want_remove(slot); }, [slot](Editor& ed, std::string&) { return ed.remove(slot), true; });
}

void CharCreator::show_weapon_set(int set) {
    settle();
    const std::string error = building_    ? "the character is still being built"
                              : !live()    ? "build a character first"
                              : changing() ? "something is still being read"
                                           : "";
    const std::shared_ptr<const Editor::Change> change = error.empty() ? editor_->plan_weapon_set(set) : nullptr;
    if (!change) {
        if (on_weapon_set) on_weapon_set(error);
        return;
    }
    turning_ = true;
    if (Editor::reads(*change)) return dress(change, {});
    put_on(change, nullptr, {});
    finish_dressing();
}

// ---- random picks ----------------------------------------------------------------------

void CharCreator::randomize(RandomPick what, const std::vector<WardrobeRow>& rows) {
    settle();
    std::string error = building_                ? "the character is still being built"
                        : content_map_building() ? "the game's item data is still being read"
                        : live()                 ? ""
                                                 : "build a character first";
    std::shared_ptr<const Editor::Change> change;
    std::string name;
    if (error.empty()) {
        Editor::Picks picks;
        if (what == RandomPick::Armor && editor_->outfit_seen()) {
            picks.outfits = random_outfits(rows, editor_->outfit(), dice_);
            if (std::vector<uint32_t> back = random_back(rows, dice_); !back.empty()) picks.skins[Slot::Back] = std::move(back);
        } else if (what == RandomPick::Armor) {
            picks.skins = random_armor(rows, dice_).slots;
        } else if (what == RandomPick::Weapons) {
            picks.skins = (is_water_set(editor_->weapon_set()) ? random_water_weapon(rows, dice_) : random_weapons(rows, dice_)).slots;
        } else if (what == RandomPick::Look) {
            const LookChoices choices = editor_->look_choices();
            for (int i = 0; i < 3; ++i) picks.looks.push_back(random_look(choices, dice_));
        } else {
            picks.dyes = random_dyes(rp::dye_palette(), dice_);
        }
        name = !picks.outfits.empty()          ? "Random outfit"
               : what == RandomPick::Armor     ? "Random armor"
               : what == RandomPick::Weapons   ? "Random weapons"
               : what == RandomPick::Look      ? "Random look"
                                               : "Random dyes";
        change = editor_->plan_change(picks, error);
    }
    turning_ = false;
    if (change) return dress(std::move(change), name);
    if (on_picked) on_picked({}, error);
}

void CharCreator::dye(const Editor::Picks& dyes) {
    settle();
    std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    turning_ = false;
    if (const auto change = error.empty() ? editor_->plan_change(dyes, error) : nullptr) return dress(change, "Dyes");
    if (on_picked) on_picked({}, error);
}

void CharCreator::dress(std::shared_ptr<const Editor::Change> change, const std::string& what) {
    if (pick_stop_) *pick_stop_ = true;   // the last one, still being read
    pick_stop_ = std::make_shared<std::atomic<bool>>(false);
    picking_ = true;
    pick_at_ = ++change_;
    reading_ = change;
    const unsigned mine = ++pick_;
    worker_->post(kPickJob, dat_.file_info.file_path, [this, mine, change, what, stop = pick_stop_](Gw2Dat* dat) -> ToolWorker::Done {
        if (*stop) return nullptr;
        std::shared_ptr<Editor::Stock> parts = dat ? Editor::read(*dat, *change, stop.get()) : nullptr;
        return [this, mine, change, what, parts = std::move(parts)] {
            if (mine != pick_) return;   // another was asked for since
            picking_ = false;
            if (parts && live()) return put_on(change, parts, what);
            const std::string error = parts ? "the character is gone from the view" : "the archive does not open";
            if (going_) {
                building_ = false;
                game_->hold(false);
                return travelled(what, error);
            }
            if (std::exchange(turning_, false)) {
                if (on_weapon_set) on_weapon_set(error);
            } else if (on_picked) {
                on_picked({}, error);
            }
        };
    });
}

void CharCreator::put_on(const std::shared_ptr<const Editor::Change>& change, std::shared_ptr<Editor::Stock> parts, const std::string& what) {
    reading_.reset();
    dressing_ = Dressing{Editor::touched(*change), what, {}};
    game_->hold(true);
    editor_->begin_change(change, std::move(parts));
    worker_->set_timer(kDressTimer, 1);
}

// By a timer, as put_next().
void CharCreator::dress_next() {
    if (!dressing_) return;
    if (editor_->change_next(dressing_->error)) return worker_->set_timer(kDressTimer, 1);
    const Dressing done = std::move(*dressing_);
    dressing_.reset();
    if (going_) {
        building_ = false;
        if (editor_->live()) {
            history_.go(going_);
            history_.now().state = editor_->state();
        }
    } else {
        record(done.what);
    }
    game_->hold(false);
    redraw();
    if (going_) return travelled(done.what, done.error);
    if (std::exchange(turning_, false)) {
        if (on_weapon_set) on_weapon_set(done.error);
    } else if (on_picked) {
        on_picked(done.slots, done.error);
    }
}

void CharCreator::finish_dressing() {
    while (dressing_) dress_next();
}

// ---- undo and redo ---------------------------------------------------------------------

void CharCreator::go(int steps) {
    if (going_) {
        const int least = -static_cast<int>(history_.undos()) - going_, most = static_cast<int>(history_.redos()) - going_;
        asked_ = std::clamp(asked_ + steps, least, most);
        return;
    }
    if (steps < 0 && stop_coming()) return;
    finish_dressing();
    while (infusing_on_) infuse_next();
    if (!live() || building_ || changing()) return;
    going_ = std::clamp(steps, -static_cast<int>(history_.undos()), static_cast<int>(history_.redos()));
    if (going_) travel();
}

void CharCreator::travel() {
    const std::shared_ptr<const Editor::State> to = history_.at(going_).state;
    const std::string what = history_.what(going_);
    if (editor_->needs_build(*to)) {
        std::string error;
        if (std::shared_ptr<const Editor::Plan> plan = editor_->plan_bare(*to, error)) return prepare(std::move(plan), what, true);
        return travelled(what, error);
    }
    const std::shared_ptr<const Editor::Change> change = editor_->plan_state(to);
    if (!change) {
        building_ = false;
        game_->hold(false);
        return travelled(what, "the character is gone from the view");
    }
    if (Editor::reads(*change)) return dress(change, what);
    put_on(change, nullptr, what);
    finish_dressing();
}

void CharCreator::travelled(const std::string& what, const std::string& error) {
    const bool redo = std::exchange(going_, 0) > 0;
    const int more = std::exchange(asked_, 0);
    if (on_undone) on_undone(what, redo, error);
    if (more && error.empty()) go(more);
}

void CharCreator::settle() {
    while (going_ && !building_) {
        if (picking_) {
            *pick_stop_ = true;
            ++pick_;
            picking_ = false;
            const std::shared_ptr<const Editor::Change> change = reading_;
            put_on(change, Editor::read(dat_, *change), history_.what(going_));
        }
        finish_dressing();   // what was asked for meanwhile is on its way then
    }
    finish_dressing();
}

bool CharCreator::stop_coming() {
    const auto newest = std::max_element(coming_.begin(), coming_.end(), [](const auto& a, const auto& b) { return a.second.change < b.second.change; });
    const unsigned slot_at = newest == coming_.end() ? 0 : newest->second.change;
    const unsigned pick_at = picking_ ? pick_at_ : 0, infusion_at = infusing_ ? infusion_at_ : 0;
    std::optional<Slot> slot;
    if (!slot_at && !pick_at && !infusion_at) return false;
    if (slot_at > pick_at && slot_at > infusion_at) {
        slot = newest->first;
        coming_.erase(newest);
    } else if (pick_at > infusion_at) {
        *pick_stop_ = true;
        ++pick_;
        picking_ = turning_ = false;
    } else {
        ++infusion_;
        infusing_ = false;
    }
    if (on_stopped) on_stopped(slot);
    return true;
}

bool CharCreator::can_undo() const {
    if (going_) return static_cast<int>(history_.undos()) + going_ + asked_ > 0;
    if (!coming_.empty() || picking_ || infusing_) return true;
    return editor_ && editor_->live() && !building_ && history_.undos() > 0;
}

bool CharCreator::can_redo() const {
    if (going_) return static_cast<int>(history_.redos()) - going_ - asked_ > 0;
    return live() && !building_ && !changing() && history_.redos() > 0;
}

std::string CharCreator::undo_what() const {
    if (!can_undo()) return {};
    if (!going_ && (!coming_.empty() || picking_ || infusing_)) return {};
    return history_.undo_what(going_ + asked_);
}

std::string CharCreator::redo_what() const { return can_redo() ? history_.redo_what(going_ + asked_) : std::string(); }

std::string CharCreator::undo_tip() const {
    const std::string what = undo_what();
    return !can_undo() ? "Nothing to undo" : (what.empty() ? "Stop what is still loading" : "Undo: " + what) + " (Ctrl+Z)";
}

std::string CharCreator::redo_tip() const { return can_redo() ? "Redo: " + redo_what() + " (Ctrl+Y)" : "Nothing to redo"; }

void CharCreator::infuse(uint32_t id) {
    settle();
    const std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    if (!error.empty()) {
        if (on_infused) on_infused(error);
        return;
    }
    infusing_ = true;
    infusion_at_ = ++change_;
    const unsigned mine = ++infusion_;
    worker_->post(kInfuseJob, dat_.file_info.file_path,
                  [this, id, mine, race = editor_->races()[static_cast<size_t>(editor_->race())]](Gw2Dat* dat) -> ToolWorker::Done {
                      auto effects = dat && id ? Editor::read_infusion(*dat, id, race) : nullptr;
                      return [this, id, mine, effects = std::move(effects)] {
                          if (mine != infusion_) return;   // another was asked for since
                          finish_dressing();
                          infusing_ = false;
                          if (id && !effects) {
                              if (on_infused) on_infused("item " + std::to_string(id) + " is no infusion with a look");
                              return;
                          }
                          editor_->set_infusion(id, effects);
                          record({});   // a change that ends while it goes on is a step of its own
                          infuse_error_.clear();
                          infusing_on_ = true;
                          infuse_next();
                      };
                  });
}

void CharCreator::wear_emblem(const castlemist::character::GuildEmblem& emblem) {
    settle();
    const std::string error = building_ ? "the character is still being built" : live() ? "" : "build a character first";
    if (!error.empty()) {
        if (on_emblem) on_emblem(error);
        return;
    }
    worker_->post(kEmblemJob, dat_.file_info.file_path, [this, emblem, mine = ++emblem_](Gw2Dat* dat) -> ToolWorker::Done {
        auto picture = dat ? castlemist::ripper::emblem_picture(*dat, emblem) : nullptr;
        return [this, emblem, mine, picture = std::move(picture)] {
            if (mine != emblem_ || !live() || building_) return;   // another was asked for since
            finish_dressing();
            if (emblem.any() && !picture) {
                if (on_emblem) on_emblem("its pictures or the game's dyes are not there");
                return;
            }
            editor_->set_emblem(emblem, picture);
            record({});
            game_->changed();
            edited();
            if (on_emblem) on_emblem({});
        };
    });
}

// By a timer, as put_next().
void CharCreator::infuse_next() {
    if (!infusing_on_) return;
    if (editor_->infuse_next(infuse_error_)) {
        game_->changed();
        return worker_->set_timer(kInfuseTimer, 1);
    }
    infusing_on_ = false;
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
    stop_sounds();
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
void CharCreator::set_ground(const castlemist::extract::SlopedGround& ground) {
    if (!game_) return;
    ground_ = ground;
    if (model_) model_->set_ground(ground);
    {
        const castlemist::gw2bgfxview::ViewScope scope(game_->view());
        castlemist::gw2bgfxview::set_ground(ground);
    }
    game_->changed();
}
void CharCreator::set_in_combat(bool on) {
    if (!game_) return;
    in_combat_ = on;
    if (model_) model_->set_in_combat(on);
    {
        const castlemist::gw2bgfxview::ViewScope scope(game_->view());
        castlemist::gw2bgfxview::set_in_combat(on);
    }
    game_->changed();
}
bool CharCreator::has_combat_look() const {
    if (!live()) return false;
    const castlemist::gw2bgfxview::ViewScope scope(game_->view());
    return castlemist::gw2bgfxview::has_combat_look();
}
bool CharCreator::skeleton() const { return model_ && has_grid() && model_->skeleton(); }
void CharCreator::set_skeleton(bool on) {
    if (model_) model_->set_skeleton(on);
}

void CharCreator::set_camera(CharacterView::Camera camera) {
    view_->set_camera(camera);
    if (game_) game_->camera_changed();
    if (model_) model_->camera_changed();
}

void CharCreator::follow_view(const CharCreator& other) {
    view_->follow(*other.view_);
    if (game_) game_->changed();
    if (model_ && shows_model()) InvalidateRect(model_->window(), nullptr, FALSE);
}

void CharCreator::follow_pose(const CharCreator& other) {
    if (!live() || !other.live()) return;
    set_mode(other.mode_);
    set_in_combat(other.in_combat_);
    int clip = -1;
    if (other.pose_.clip >= 0) {
        const std::string want = other.editor_->clip_name(other.pose_.clip);
        for (int i = 0; i < editor_->clip_count() && clip < 0; ++i)
            if (editor_->clip_name(i) == want) clip = i;
    }
    if (clip != pose_.clip) play_clip(clip);
    if (clip < 0) return;
    pose_.kind = other.pose_.kind;
    pose_at(std::min(other.time(), duration()));
}

void CharCreator::reset_view() {
    if (game_) game_->reset_view();
    if (model_) model_->reset_view();
}

std::string CharCreator::note() const {
    if (!game_) return "No 3D view: " + error_ + ".";
    if (going_) return going_ < 0 ? "Undoing..." : "Redoing...";
    if (building_) return "Building the character...";
    if (picking()) return turning_ ? "Changing the weapons..." : "Picking...";
    if (!live())
        return editor_->race() < 0 ? std::string() : "The graphics card was reset. Press Build to see it again.";
    if (changing()) return "Reading the piece...";
    if (mode_ == PaneMode::Game11) return "Drawn with the game's own shaders. Drag to turn, wheel to zoom.";
    if (busy_ || stale_) return "Putting the character together for this view...";
    if (!compose_error_.empty()) return "This view could not be made: " + compose_error_;
    return "Preview colors, hidden meshes and picked bones show in Game 1:1 only.";
}

bool CharCreator::save_frame(const std::string& bmp_path, RECT& screen_rect) {
    if (!game_) return false;
    return shows_model() ? model_->save_frame(bmp_path, screen_rect) : game_->save_frame(bmp_path, screen_rect);
}

unsigned long long CharCreator::frames() const {
    return !game_ ? 0 : shows_model() ? model_->frames() : game_->frames();
}

const ModelSurface* CharCreator::model_view() const { return live() && shows_model() && !stale_ && !busy_ ? model_.get() : nullptr; }

shell::PhotoSource CharCreator::photo() {
    shell::PhotoSource src;
    if (!live() || !model_) return src;
    src.name = "Character";
    src.character = [this] { return *view_; };
    src.follow([this]() -> ModelSurface* { return shows_model() && !stale_ && !busy_ ? model_.get() : nullptr; });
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
        opt.live = true;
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
    opt.live = true;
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
                              begin_mix(false, true);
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
    stop_moving();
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
    speed_ = speed;
    editor_->set_speed(speed);
    if (model_) model_->set_speed(speed);
}

SoundWearer CharCreator::sound_wearer_now() {
    Editor& e = *editor_;
    const std::vector<std::string>& races = e.races();
    SoundWearer who;
    if (e.race() >= 0 && static_cast<size_t>(e.race()) < races.size()) who = sound_wearer(races[static_cast<size_t>(e.race())]);
    who.chest = e.seen_model(Slot::Chest);
    who.legs = e.seen_model(Slot::Legs);
    who.boots = e.seen_model(Slot::Boots);
    who.mainHand = weapon_word_of_model(e.equipped(Slot::MainHand));
    const uint32_t off = e.equipped(Slot::OffHand);
    who.offHand = weapon_word_of_model(off ? off : e.equipped(Slot::Shield));
    return who;
}

SoundGear CharCreator::sound_gear_now() {
    const Editor& e = *editor_;
    SoundGear gear;
    const Slot hands[] = {Slot::MainHand, e.equipped(Slot::OffHand) ? Slot::OffHand : Slot::Shield};
    for (int i = 0; i < 2; ++i) {
        gear.script[i] = weapon_sound_of_model(e.equipped(hands[i]));
        const SlotRequest* worn = e.request(hands[i]);
        gear.stowed[i] = worn && worn->wield == static_cast<int>(castlemist::render::character::Wield::Stowed);
    }
    return gear;
}

void CharCreator::follow_sounds() {
    if (!live()) return stop_sounds();
    if (pad_) return;   // move_step()
    const Editor& e = *editor_;
    if (!sounds_) sounds_ = std::make_unique<CharacterSounds>();
    const int clip = pose_.clip;
    // What the view on show plays its emotes from.
    const ModelPreview* m = shows_model() && model_ ? model_->model() : nullptr;
    sounds_->follow(sound_wearer_now(), sound_gear_now(), clip < 0 ? 0 : e.clip_token(clip), time(), duration(), playing(), speed_, clip < 0 ? 0.0f : e.clip_move_speed(clip),
                    m ? m->live ? m->live->more : nullptr : e.worn_more());
}

void CharCreator::stop_sounds() {
    if (sounds_) sounds_->stop();
}

std::string CharCreator::sound_note() const { return sounds_ ? sounds_->note() : std::string(); }

int CharCreator::frame_count() const { return pose_.clip < 0 ? 1 : preview::frame_count(duration()); }
int CharCreator::frame() const { return pose_.clip < 0 ? 0 : preview::frame_at(time(), duration()); }

// ---- moving about ----------------------------------------------------------------------

namespace {
constexpr float kInches = 1.0f / 0.0254f;
constexpr UINT kMoveMs = 15;
constexpr float kTellEvery = 0.1f;

// The game's movement list (anic): there is one; were there several, the largest has the machines.
uint32_t movement_list(const Gw2Dat& dat) {
    uint32_t best = 0;
    uint64_t size = 0;
    for (const uint32_t base : castlemist::db::query_base_ids("", "anic", 0, false, false, 16)) {
        if (!base || base > dat.mft_data_list.size()) continue;
        if (const uint64_t s = dat.mft_data_list[base - 1].uncompressed_size; !best || s > size) best = base, size = s;
    }
    return best;
}
} // namespace

void CharCreator::move_about(bool on) {
    if (!on) return stop_moving();
    if (moving_ || !live()) return;
    play_clip(-1);
    moving_ = true;
    stance_picked_ = false;
    gone_ahead_ = gone_aside_ = 0.0f;
    const std::optional<int> weapon = editor_->weapon_drawn();
    read_moves(weapon ? weapon_stance(*weapon, is_water_set(editor_->weapon_set())) : 'u');
}

void CharCreator::read_moves(char stance) {
    stance_ = stance;
    const uint32_t rig = editor_->rig_file();
    if (rig != moves_rig_) {   // another race: the last one's clips do not fit it
        pad_.reset();
        moves_.reset();
    }
    moves_rig_ = rig;
    if (!move_session_) {
        shell::AnimSession::Env env = shell::anim_session_env(dat_.file_info.file_path);
        env.post = worker_->poster();
        env.changed = [this] { moves_read(); };
        move_session_ = std::make_unique<shell::MoveSession>(std::move(env));
    }
    move_note_ = "Reading how this character moves...";
    move_session_->open({rig}, movement_list(dat_), stance);
    if (on_moves) on_moves();
}

void CharCreator::moves_read() {
    const shell::MoveState& s = move_session_->state();
    if (!moving_ || s.busy || !s.model) return;
    // No walk of its own for this weapon: the one-handed one.
    const auto& stances = s.model->stances;
    if (!stance_picked_ && s.model->error.empty() && stance_ != 'u' && s.model->setup.stance != stance_ && s.model->setup.stance != 'w' &&
        std::find(stances.begin(), stances.end(), 'w') != stances.end())
        return move_session_->open({moves_rig_}, movement_list(dat_), 'w');
    const bool there = s.model->error.empty() && s.model->ground.moves() && s.model->clips;
    move_note_ = there ? std::string() : !s.model->error.empty() ? s.model->error : "This character has no walk or run clips.";
    if (there) {
        const float right = pad_ ? pad_->asked_right() : 0.0f, ahead = pad_ ? pad_->asked_ahead() : 0.0f;
        moves_ = s.model;
        pad_ = std::make_unique<rp::MovePad>(moves_->ground, moves_->setup.clips);
        pad_->ask(right, ahead);   // another stance goes on where the ring is
        hearing_ = std::make_unique<shell::MoveHearing>();
        begin_mix(true, true);
        stepped_ = GetTickCount64();
        worker_->set_timer(kMoveTimer, kMoveMs);
    }
    if (on_moves) on_moves();
}

void CharCreator::begin_mix(bool game, bool model) {
    if (!pad_ || !game_) return;
    const auto layers = shell::mix_layers(pad_->layers());
    if (game) {
        const castlemist::gw2bgfxview::ViewScope scope(game_->view());
        castlemist::gw2bgfxview::begin_pose_mix(moves_->clips, moves_->clip_parts);
        castlemist::gw2bgfxview::set_pose_mix(layers, 0.0f, 0.0f);
    }
    if (model && model_)
        model_->in_view([&] {
            castlemist::render::begin_pose_mix(moves_->clips, moves_->clip_parts);
            castlemist::render::set_pose_mix(layers, 0.0f, 0.0f);
        }, true);
}

// By a timer, as put_next().
void CharCreator::move_step() {
    if (!pad_) return;
    const ULONGLONG now = GetTickCount64();
    const float dt = std::min(static_cast<float>(now - stepped_) * 0.001f, 0.1f);
    stepped_ = now;
    if (building_) return worker_->set_timer(kMoveTimer, kMoveMs);   // it stands still until the character is there
    pad_->step(dt);
    gone_ahead_ += pad_->ahead() * kInches * dt;
    gone_aside_ -= pad_->right() * kInches * dt;
    const auto layers = shell::mix_layers(pad_->layers());
    if (shows_model()) {
        model_->in_view([&] {
            castlemist::render::set_pose_mix(layers, 0.0f, 0.0f);
            castlemist::render::set_ground_offset(-gone_aside_, gone_ahead_);   // the characters look along -y
        }, true);
    } else {
        const castlemist::gw2bgfxview::ViewScope scope(game_->view());
        castlemist::gw2bgfxview::set_pose_mix(layers, 0.0f, 0.0f);
        castlemist::gw2bgfxview::set_ground_offset(-gone_aside_, gone_ahead_);
    }
    game_->changed();
    if (!sounds_) sounds_ = std::make_unique<CharacterSounds>();
    const shell::MoveHearing::Heard h = hearing_->step(*pad_, moves_->setup.clips, dt);
    sounds_->follow_mix(sound_wearer_now(), sound_gear_now(), h.clip, h.time, h.duration, h.speed, h.smooth, dt);
    worker_->set_timer(kMoveTimer, kMoveMs);
    told_ += dt;
    if (told_ < kTellEvery) return;
    told_ = 0.0f;
    if (on_moved) on_moved();
}

void CharCreator::stop_moving() {
    if (!moving_) return;
    moving_ = false;
    if (move_session_) move_session_->close();
    worker_->kill_timer(kMoveTimer);
    pad_.reset();
    moves_.reset();
    moves_rig_ = 0;
    move_note_.clear();
    stop_sounds();
    {
        const castlemist::gw2bgfxview::ViewScope scope(game_->view());
        castlemist::gw2bgfxview::end_pose_mix();
        castlemist::gw2bgfxview::set_ground_offset(0.0f, 0.0f);
    }
    if (model_)
        model_->in_view([] {
            castlemist::render::end_pose_mix();
            castlemist::render::set_ground_offset(0.0f, 0.0f);
        }, true);
    game_->changed();
    if (on_moves) on_moves();
}

void CharCreator::ask(float right, float ahead) {
    if (pad_) pad_->ask(right, ahead);
}

void CharCreator::set_stance(char stance) {
    if (!moving_ || !moves_) return;
    stance_picked_ = true;
    if (stance != stance_) read_moves(stance);
}

void CharCreator::follow_weapons() {
    if (!moving_ || stance_picked_ || !live() || building_ || editor_->rig_file() != moves_rig_) return;
    const std::optional<int> weapon = editor_->weapon_drawn();
    const char now = weapon ? weapon_stance(*weapon, is_water_set(editor_->weapon_set())) : 'u';
    if (now != stance_) read_moves(now);
}

} // namespace castlemist::ui::char_editor
