/// @file
/// @brief Tools > Emotes and finishers behind the shell's window (castlemist/ui/shell_emotes.h): the reading, the lists
///        and the picked one's playing. The lists' making is shell_emote_list.cpp, what is said of the picked one
///        shell_emote_detail.cpp, what the app gives shell_emotes_host.cpp.

#include "castlemist/ui/shell_emotes.h"

#include "detail/app_state.h"
#include "detail/emote_tool_impl.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <numbers>

#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;
namespace rn = castlemist::render;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kIconTimer = 2;
constexpr UINT kWatchMs = 1000, kIconMs = 30;
constexpr int kIconJob = 1;
constexpr size_t kIconsWaiting = 80, kIconsAtOnce = 8;
constexpr double kLongestStep = 0.25;       // seconds between two ticks; more is a jump
constexpr double kSoundWait = 3;       // seconds the first start waits for the sounds at most
constexpr int kFirstBody = 5;               // the human female, when nobody chose
constexpr int kBodies = static_cast<int>(kEmoteBodies);
constexpr size_t kMostCreatures = 40;       // to choose from
// The first look: at the face, a little from the side. A body on the ground is seen from higher up.
constexpr float kFrontYaw = -1.15f, kPitch = 0.12f, kPitchDown = 0.42f;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/// The body a character has, of the ten; -1 for another.
int body_of(const castlemist::character::CharacterManifest& m) {
    for (size_t b = 0; b < kEmoteBodies; ++b)
        if (m.race == emote_body_race(b) && m.gender == (emote_body_sex(b) ? "Female" : "Male")) return static_cast<int>(b);
    return -1;
}

auto with_number(uint32_t id) {
    return [id](const EmoteEntry& e) { return std::ranges::find(e.ids, id) != e.ids.end(); };
}

} // namespace

EmoteTool::EmoteTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
    impl_->worker.on_content_map = [this] {
        if (stage_wanted_) open_stage();
    };
    pitch_ = kPitch, yaw_ = kFrontYaw;
}

EmoteTool::~EmoteTool() {
    alive_.reset();
    sounds_.reset();
    stage_.reset();
}

void EmoteTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void EmoteTool::start() {
    refresh_who();
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void EmoteTool::timer(UINT_PTR id) {
    if (id == kIconTimer) return next_icons();
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (stage_wanted_ && !reading_ && host_.map_ready()) open_stage();
}

// ------------------------------------------------------------- the reading --

void EmoteTool::read() {
    *impl_->halt = true;   // one of an archive that was closed
    impl_->halt = std::make_shared<std::atomic<bool>>(false);
    impl_->by_model.clear();
    ++read_gen_;
    archive_ = host_.archive();
    sounds_.reset();
    stage_.reset();
    drawing_ = looking_ = stage_wanted_ = false;
    content_.reset(), moves_.reset(), list_.reset(), played_.reset();
    rows_.clear();
    creatures_.clear(), creature_names_.clear();
    picked_row_ = -1, picked_ = 0;
    detail_ = {};
    clock_.at = clock_.total = 0;
    icons_ = char_editor::RecentCache<Icon>{icons_.limit()};
    wanted_icons_.clear(), shown_at_.clear();
    error_.clear(), said_.clear();
    auto reader = host_.content();
    reading_ = static_cast<bool>(reader);
    if (!reader) {
        error_ = "Open Gw2.dat first (File menu). The emotes are read from it.";
        return emit(~0u);
    }
    host_.prepare(impl_->worker.window());
    emit(~0u);
    impl_->worker.run([this, reader = std::move(reader), generation = read_gen_, halt = impl_->halt]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<EmoteContent> got;
        std::shared_ptr<EmoteList> list;
        std::string why;
        try {
            got = reader([halt] { return halt->load(); });
            if (got) list = std::make_shared<EmoteList>(list_emotes(*got, nullptr));
        } catch (const std::exception& e) {
            why = std::string("The emotes did not read: ") + e.what();
        }
        return [this, got, list, why, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            read_ms_ = ms;
            error_ = !why.empty() ? why : !got || !list ? "The emotes did not read." : !got->error.empty() ? got->error : list->emotes.empty() ? "This archive has no emotes." : "";
            if (error_.empty()) {
                content_ = got;
                list_ = list;
                for (const fx::BookBody& b : got->book.bodies) impl_->by_model[b.model].push_back(b.creature);
                look_through();
            }
            list_again(false);
        };
    });
}

// Which creature has which move: some 2,700 models are opened for it, so the list does not wait.
void EmoteTool::look_through() {
    auto find = host_.creatures ? host_.creatures() : nullptr;
    looking_ = static_cast<bool>(find);
    if (!find) return;
    impl_->worker.run([this, find = std::move(find), content = content_, generation = read_gen_, halt = impl_->halt]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<CreatureMoves> moves;
        std::shared_ptr<EmoteList> list;
        try {
            moves = std::make_shared<CreatureMoves>(find(content->book, [halt] { return halt->load(); }));
            list = std::make_shared<EmoteList>(list_emotes(*content, moves.get()));
        } catch (const std::exception&) {   // the list stays without them
        }
        return [this, moves, list, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            looking_ = false;
            look_ms_ = ms;
            if (moves && list) moves_ = moves, list_ = list;
            list_again(true);
            // What only a creature can do had nobody until now.
            if (const EmoteEntry* e = entry(); e && !picked_finisher_ && !e->bodies) open_stage();
        };
    });
}

// --------------------------------------------------------------- the lists --

const std::vector<EmoteEntry>& EmoteTool::entries() const {
    static const std::vector<EmoteEntry> none;
    return !list_ ? none : finishers_ ? list_->finishers : list_->emotes;
}

const EmoteEntry* EmoteTool::entry() const {
    if (!list_ || !picked_) return nullptr;
    const auto& all = picked_finisher_ ? list_->finishers : list_->emotes;
    const auto at = std::ranges::find_if(all, with_number(picked_));
    return at == all.end() ? nullptr : &*at;
}

void EmoteTool::find() {
    rows_ = find_emotes(entries(), finishers_ ? EmoteFilter::All : filter_, typed_);
    shown_at_.clear();
    picked_row_ = -1;
    if (!picked_ || picked_finisher_ != finishers_) return;
    const auto at = std::ranges::find_if(rows_, [&](uint32_t i) { return with_number(picked_)(entries()[i]); });
    if (at != rows_.end()) picked_row_ = static_cast<int>(at - rows_.begin());
}

void EmoteTool::list_again(bool keep_row) {
    find();
    if (list_) show_waiting();
    emit(Rows | Status | Kinds | (keep_row && picked_row_ >= 0 ? Reveal : 0u));
}

void EmoteTool::set_finishers(bool on) {
    if (finishers_ == on) return;
    finishers_ = on;
    find();
    emit(Rows | Kinds | Reveal);
}
void EmoteTool::set_filter(EmoteFilter filter) {
    if (filter_ == filter) return;
    filter_ = filter;
    find();
    emit(Rows | Kinds | Reveal);
}
void EmoteTool::search(const std::string& typed) {
    if (typed_ == typed) return;
    typed_ = typed;
    find();
    emit(Rows | Reveal);
}

size_t EmoteTool::count(bool finishers) const { return !list_ ? 0 : finishers ? list_->finishers.size() : list_->emotes.size(); }
size_t EmoteTool::count_of(EmoteFilter filter) const {
    return !list_ ? 0 : static_cast<size_t>(std::ranges::count_if(list_->emotes, [&](const EmoteEntry& e) { return emote_fits(e, filter); }));
}

EmoteTool::Row EmoteTool::row(size_t at) const {
    if (at >= rows_.size()) return {};
    const EmoteEntry& e = entries()[rows_[at]];
    return {e.name, e.about, finishers_, e.for_players, e.effects, e.goes_on};
}

const EmoteTool::Icon* EmoteTool::icon(size_t at, int side) {
    if (!finishers_ || at >= rows_.size()) return nullptr;
    const uint32_t file = entries()[rows_[at]].icon;
    if (!file || !host_.picture) return nullptr;
    shown_at_[file] = at;
    if (std::exchange(icon_side_, side) != side) {
        icons_ = char_editor::RecentCache<Icon>{icons_.limit()};
        wanted_icons_.clear();
    }
    if (const Icon* there = icons_.find(file)) return there;
    std::erase(wanted_icons_, file);
    wanted_icons_.push_back(file);
    if (wanted_icons_.size() > kIconsWaiting) wanted_icons_.erase(wanted_icons_.begin());
    if (!decoding_ && !icon_timer_) {
        icon_timer_ = true;
        impl_->worker.set_timer(kIconTimer, kIconMs);
    }
    return nullptr;
}

void EmoteTool::next_icons() {
    icon_timer_ = false;
    if (decoding_ || wanted_icons_.empty()) return;
    const size_t n = std::min(kIconsAtOnce, wanted_icons_.size());   // the newest are what is on show
    std::vector<uint32_t> now(wanted_icons_.end() - static_cast<std::ptrdiff_t>(n), wanted_icons_.end());
    wanted_icons_.resize(wanted_icons_.size() - n);
    decoding_ = true;
    impl_->worker.post(kIconJob, host_.dat_path(), [this, now = std::move(now), draw = host_.picture, side = icon_side_, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto icons = std::make_shared<std::vector<std::pair<uint32_t, Icon>>>();
        for (const uint32_t file : now) {
            Icon icon;
            try {
                icon = draw(dat, file, side);
            } catch (const std::exception&) {   // it stays without a picture
            }
            icons->emplace_back(file, std::move(icon));
        }
        return [this, icons, side, generation] {
            decoding_ = false;
            if (generation == read_gen_ && side == icon_side_)
                for (auto& [file, icon] : *icons) {
                    icons_.put(file, std::move(icon));
                    if (const auto at = shown_at_.find(file); at != shown_at_.end() && on_row) on_row(at->second);
                }
            next_icons();
        };
    });
}

void EmoteTool::pick(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const uint32_t id = entries()[rows_[static_cast<size_t>(row)]].id;
    picked_row_ = row;
    if (picked_ == id && picked_finisher_ == finishers_) return emit(Rows);
    picked_ = id, picked_finisher_ = finishers_;
    said_.clear();
    wait_.clear();
    creatures_.clear(), creature_names_.clear();
    emit(Rows);
    open_stage();
}

void EmoteTool::show(bool finisher, uint32_t id) {
    want_ = {finisher, id};
    said_.clear();
    if (list_) show_waiting(), emit(Rows | Kinds | Reveal | Status);
}

void EmoteTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    said_.clear();
    if (list_) show_waiting(), emit(Rows | Kinds | Reveal | Status);
}

// Picks what was asked for from outside, before or after the list was there.
void EmoteTool::show_waiting() {
    const std::optional<FavoriteWait::Want> thing = wait_.take();
    if (thing) want_ = {thing->first == favorite::kFinisher, favorite_number(thing->second)};
    if (!want_) return;
    const auto [finisher, id] = *std::exchange(want_, std::nullopt);
    const auto& all = finisher ? list_->finishers : list_->emotes;
    const auto at = std::ranges::find_if(all, with_number(id));
    if (at == all.end()) {
        if (thing) wait_.missing(*thing);
        else said_ = std::string(finisher ? "Finisher " : "Emote ") + std::to_string(id) + " is not in your game files.";
        return;
    }
    finishers_ = finisher;
    const auto in_rows = [&, i = static_cast<uint32_t>(at - all.begin())] { return std::ranges::find(rows_, i); };
    find();
    if (in_rows() == rows_.end()) {
        typed_.clear();
        filter_ = EmoteFilter::All;
        find();
    }
    pick(static_cast<int>(in_rows() - rows_.begin()));
}

std::optional<character::FavoriteThing> EmoteTool::picked_thing() const {
    const EmoteEntry* e = entry();
    if (!e) return std::nullopt;
    return favorite_thing(picked_finisher_ ? favorite::kFinisher : favorite::kEmote, favorite_id(e->id), e->name, e->icon);
}

// ------------------------------------------------------------- who does it --

void EmoteTool::refresh_who() {
    const int before = static_cast<int>(people_.size());
    people_ = host_.characters ? host_.characters() : std::vector<Who>();
    const int now = static_cast<int>(people_.size());
    if (chosen_ >= 0 && before != now) chosen_ = chosen_ < before ? -1 : chosen_ + now - before;
    if (creatures_.empty()) choose_who();
    emit(Options);
}

std::vector<std::string> EmoteTool::who_names() const {
    if (!creatures_.empty()) return creature_names_;
    std::vector<std::string> out;
    for (const Who& w : people_) out.push_back(w.label);
    for (size_t b = 0; b < kEmoteBodies; ++b) out.push_back(emote_body_name(b));
    return out;
}

int EmoteTool::who() const { return who_; }

std::vector<uint32_t> EmoteTool::creatures_for(const EmoteEntry& e) const {
    std::vector<uint32_t> named, others;
    const auto at = moves_ ? moves_->of.find(content_->book.emotes[e.at].clip) : decltype(moves_->of.end()){};
    if (!moves_ || at == moves_->of.end()) return named;
    // One for each model, with a name when one of its creatures has one.
    for (const uint32_t place : at->second.bodies) {
        const fx::BookBody& body = content_->book.bodies[place];
        uint32_t with_name = 0;
        if (const auto all = impl_->by_model.find(body.model); all != impl_->by_model.end())
            for (size_t i = 0; i < std::min<size_t>(all->second.size(), 60) && !with_name; ++i)
                if (!host_.creature_name(all->second[i]).empty()) with_name = all->second[i];
        (with_name ? named : others).push_back(with_name ? with_name : body.creature);
        if (named.size() >= kMostCreatures) break;
    }
    named.insert(named.end(), others.begin(), others.end());
    if (named.size() > kMostCreatures) named.resize(kMostCreatures);
    return named;
}

void EmoteTool::choose_who() {
    const EmoteEntry* e = entry();
    who_note_.clear();
    const int people = static_cast<int>(people_.size());
    const uint16_t can = e ? e->bodies : static_cast<uint16_t>((1u << kEmoteBodies) - 1);
    if (!can) {   // a creature's
        if (!creatures_.empty()) return;
        creatures_ = creatures_for(*e);
        creature_names_.clear();
        for (const uint32_t c : creatures_) {
            const std::string name = host_.creature_name(c);
            creature_names_.push_back(name.empty() ? "Creature " + std::to_string(c) : name);
        }
        if (creatures_.empty()) who_ = std::min(who_, people + kBodies - 1);
        else who_ = 0;
        return;
    }
    creatures_.clear(), creature_names_.clear();
    const auto has = [&](int who) {
        const int body = who >= people ? who - people : body_of(people_[static_cast<size_t>(who)].caster.manifest);
        return body >= 0 && (can >> body & 1);
    };
    const int first = std::clamp(chosen_ >= 0 ? chosen_ : people ? 0 : kFirstBody, 0, people + kBodies - 1);
    who_ = first;
    if (has(first)) return;
    for (int w = people + kBodies - 1; w >= 0; --w)
        if (has(w)) who_ = w;
    if (has(people + kFirstBody)) who_ = people + kFirstBody;
    const std::vector<std::string> names = who_names();
    who_note_ = names[static_cast<size_t>(first)] + " does not have this move, so " + names[static_cast<size_t>(who_)] + " shows it.";
}

void EmoteTool::set_who(int who) {
    if (who == who_ || who < 0 || static_cast<size_t>(who) >= who_names().size()) return;
    who_ = who;
    if (creatures_.empty()) chosen_ = who;
    emit(Options);
    open_stage();
}

// ------------------------------------------------------------- the 3D view --

int EmoteTool::body_now() const {
    const size_t who = static_cast<size_t>(who_);
    return !creatures_.empty() ? -1 : who < people_.size() ? body_of(people_[who].caster.manifest) : static_cast<int>(who - people_.size());
}

std::optional<StageOrder> EmoteTool::order() const {
    const EmoteEntry* e = entry();
    if (!e || (!picked_finisher_ && !e->bodies && creatures_.empty())) return std::nullopt;
    StageOrder o;
    auto act = std::make_shared<fx::ActOrder>();
    act->finisher = picked_finisher_;
    if (picked_finisher_) {
        act->how = content_->book.finishers[e->at];
    } else {
        act->emote = content_->book.emotes[e->at];
        act->goes_round = std::ranges::binary_search(content_->goes_round, act->emote.clip);
    }
    const size_t who = static_cast<size_t>(who_);
    if (!creatures_.empty()) {
        o.caster = host_.creature(creatures_[who]).caster;
    } else {
        o.caster = who < people_.size() ? people_[who].caster : host_.person(who - people_.size()).caster;
    }
    if (const int body = body_now(); body >= 0) act->race = body / 2, act->sex = body % 2;
    o.act = std::move(act);
    return o;
}

uint32_t EmoteTool::body_sounds() const {
    if (!creatures_.empty()) {
        const size_t who = static_cast<size_t>(who_);
        const auto& all = content_->book.bodies;
        const auto at = std::ranges::lower_bound(all, creatures_[who], {}, &fx::BookBody::creature);
        return at != all.end() ? at->sounds : 0;
    }
    const int body = body_now();
    if (body < 0) return 0;
    const auto* own = castlemist::extract::character_body(emote_body_race(static_cast<size_t>(body)), body % 2 ? "female" : "male");
    return own ? own->script : 0;
}

void EmoteTool::open_stage() {
    const EmoteEntry* e = entry();
    stage_wanted_ = false;
    if (!e) return;
    clock_.at = clock_.total = 0;
    clock_.playing = false;
    stopping_ = was_ready_ = drawing_ = false;
    played_.reset();
    if (sounds_) sounds_->stop();
    // Without the content map there are no clothes and no names yet: it comes back here. So does look_through().
    stage_wanted_ = !host_.map_ready();
    const bool waits = stage_wanted_ || (!picked_finisher_ && !e->bodies && looking_);
    if (!waits) choose_who();
    std::optional<StageOrder> o = waits ? std::nullopt : order();
    if (!o) {
        if (stage_) stage_->close();
        show_detail();
        return emit(Detail | Stage | Clock | Options | Status);
    }
    if (!stage_) {
        SkillStage::Env env;
        env.dat_path = host_.dat_path();
        env.hold_map = host_.hold_map;
        env.post = host_.post;
        env.changed = [this] { stage_changed(); };
        env.picture = [this](StagePicture p) {
            drawing_ = false;
            if (on_picture && !p.rgba.empty()) on_picture(std::move(p));
            if (dirty_) emit(Clock);
        };
        stage_ = std::make_unique<SkillStage>(std::move(env));
        stage_->set_look(look_);
    }
    if (!sounds_ && host_.sounds.open) sounds_ = std::make_unique<SkillSounds>(host_.sounds);
    if (!turned_) yaw_ = kFrontYaw, pitch_ = picked_finisher_ ? kPitchDown : kPitch, zoom_ = 1;
    stage_->open(std::move(*o));
    show_detail();
    emit(Detail | Stage | Clock | Options | Status);
}

// Another show of the same thing, or the first: its length and its sounds.
void EmoteTool::new_act() {
    const auto act = stage_->act();
    if (!act || act == played_) return;
    played_ = act;
    clock_.total = act->show.total;
    clock_.at = std::min(clock_.at, clock_.total);
    if (sounds_) sounds_->set_show(std::shared_ptr<const fx::SkillShow>(act, &act->show), body_sounds(), act_body_clips(*act));
}

void EmoteTool::stage_changed() {
    if (!stage_) return;
    const SkillStageState& s = stage_->state();
    if (s.ready) {
        new_act();
        if (!was_ready_) {
            was_ready_ = true;
            clock_.at = 0;
            clock_.playing = clock_.total > 0;
            wall_ = 0;
            sound_wait_ = kSoundWait;
            show_detail();
            emit(Detail | Clock);
        }
    } else {
        drawing_ = false;
    }
    if (s.content != content_seen_) content_seen_ = s.content, dirty_ = true;
    emit(Stage | Status | Clock);
}

const SkillStageState& EmoteTool::stage() const {
    static const SkillStageState none;
    return stage_ ? stage_->state() : none;
}

void EmoteTool::set_look(rn::WorldShading look) {
    look_ = look;
    if (stage_) stage_->set_look(look);
    dirty_ = true;
    emit(Stage | Clock);
}

void EmoteTool::draw() {
    if (!dirty_ || drawing_ || !stage_ || !stage_->state().ready || width_ < 8 || height_ < 8) return;
    const SkillStageState& now = stage_->state();
    StageShot s;
    s.time = std::min(clock_.at, clock_.total);
    s.clock = wall_;
    s.width = width_, s.height = height_;
    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const StageView view = stage_view(kFrontYaw, picked_finisher_ ? kPitchDown : kPitch, 0, now.height, 1, aspect, now.reach);
    s.camera = stage_camera(yaw_, pitch_, view, zoom_);
    dirty_ = false;
    drawing_ = true;
    stage_->want(s);
}

void EmoteTool::resize(int width, int height) {
    if (width == width_ && height == height_) return;
    width_ = width, height_ = height;
    dirty_ = true;
    emit(Clock);
}
void EmoteTool::turn(float dyaw, float dpitch) {
    turned_ = true;
    yaw_ = std::remainder(yaw_ + dyaw, 2 * std::numbers::pi_v<float>);
    pitch_ = std::clamp(pitch_ + dpitch, -0.1f, 1.45f);
    dirty_ = true;
    emit(Clock);
}
void EmoteTool::zoom(float factor) {
    turned_ = true;
    zoom_ = std::clamp(zoom_ * factor, 0.12f, 6.0f);
    dirty_ = true;
    emit(Clock);
}
void EmoteTool::reset_camera() {
    turned_ = false;
    yaw_ = kFrontYaw, pitch_ = picked_finisher_ ? kPitchDown : kPitch, zoom_ = 1;
    dirty_ = true;
    emit(Clock);
}

// ---------------------------------------------------------------- playing --

void EmoteTool::play(bool on) {
    if (on && clock_.at >= clock_.total) return again();
    clock_.playing = on && clock_.total > 0;
    if (!on && sounds_) sounds_->stop();
    emit(Clock);
}

void EmoteTool::again() {
    if (stopping_ && stage_) stage_->set_rounds(fx::ActOrder::kRounds);
    stopping_ = false;
    if (sounds_) sounds_->stop();
    clock_.at = 0;
    clock_.playing = clock_.total > 0;
    dirty_ = true;
    emit(Clock);
}

bool EmoteTool::can_stop() const {
    const auto now = act();
    return now && now->loops && !stopping_ && clock_.playing && clock_.at < now->round_begin + now->rounds * now->round;
}

void EmoteTool::stop() {
    if (!can_stop()) return;
    stopping_ = true;
    stage_->set_rounds(std::max(act()->round_at(clock_.at), 0) + 1);
    emit(Clock);
}

double EmoteTool::bar_at() const {
    const auto now = act();
    return now ? now->to_bar(clock_.at) : 0;
}
double EmoteTool::bar_total() const {
    const auto now = act();
    return now ? now->bar_total() : 0;
}

void EmoteTool::seek(double bar_seconds) {
    const auto now = act();
    if (!now) return;
    clock_.at = now->from_bar(std::isfinite(bar_seconds) ? bar_seconds : 0.0);
    if (sounds_) sounds_->stop();
    dirty_ = true;
    emit(Clock);
}

void EmoteTool::set_speed(float speed) {
    clock_.speed = std::clamp(speed, 0.05f, 4.0f);
    emit(Clock);
}
void EmoteTool::set_sound(bool on) {
    sound_on_ = on;
    if (!on && sounds_) sounds_->stop();
    emit(Options);
}
void EmoteTool::set_volume(int volume) {
    if (host_.set_volume) host_.set_volume(std::clamp(volume, 0, 100));
    emit(Options);
}

bool EmoteTool::tick(double dt) {
    const auto now = act();
    if (!now || !stage_->state().ready) return false;
    dt = std::clamp(dt, 0.0, kLongestStep);   // a long stall does not skip a piece
    wall_ += dt;
    // The first time it starts with its sounds, when they are read soon.
    const bool waits = clock_.playing && sound_wait_ > 0 && sounds_ && sound_on_ && !sounds_->ready();
    sound_wait_ = waits ? sound_wait_ - dt : 0;
    if (clock_.playing && !waits) {
        const double from = clock_.at;
        clock_.at += dt * static_cast<double>(clock_.speed);
        if (sounds_ && sound_on_) {
            sounds_->set_volume(static_cast<float>(volume()) / 100.0f);
            sounds_->passed(from <= 0 ? -1.0 : from, clock_.at);   // the first step counts what is at 0 too
        }
        // Until Stop is pressed the last round never comes: it goes back to an early one, which looks the same.
        if (now->loops && !stopping_ && now->rounds > 2 && now->round_at(from) >= 0 && clock_.at >= now->round_begin + (now->rounds - 1) * now->round)
            clock_.at = now->round_begin + now->round + std::fmod(clock_.at - now->round_begin, now->round);
        if (clock_.at >= clock_.total) {
            clock_.at = clock_.total;
            clock_.playing = false;
        }
        dirty_ = true;
        emit(Clock);
    }
    draw();
    return clock_.playing || (dirty_ && !drawing_ && width_ > 7 && height_ > 7);
}

} // namespace castlemist::ui::shell
