/// @file
/// @brief Tools > Mounts and more behind the shell's window (castlemist/ui/shell_mounts.h).

#include "castlemist/ui/shell_mounts.h"

#include "detail/app_state.h"
#include "detail/mount_view.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <optional>
#include <span>
#include <thread>

#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/riders.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_riders.h"

namespace castlemist::ui::shell {

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3, kMoveTimer = 4, kSoundTimer = 5;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100, kMoveMs = 10;
constexpr float kLookDown = 0.55f;          // radians
constexpr size_t kPicturesWaiting = 160;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 6;
constexpr int kModelJob = 1, kDyeJob = 2, kRiderJob = 3, kTextJob = 1, kPictureJob = 2;   // the last two on a worker of their own
constexpr float kSeam = 0.03f;             // seconds before a clip's end at which the next one starts

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

uint32_t picture_key(const MountThing& t) { return static_cast<uint32_t>(t.kind) << 24 | t.id; }

WikiThing wiki_of(const MountThing& t, const std::string& name) {
    if (t.kind <= MountKind::Other) return {WikiKind::MountSkin, t.id, name, t.item};
    if (t.kind == MountKind::Glider) return {WikiKind::Glider, t.id, name, t.item};
    if (t.kind == MountKind::FishingRod || t.kind == MountKind::Tool) return {WikiKind::Skin, t.id, name, t.item};
    return {t.item ? WikiKind::Item : WikiKind::None, t.item, name, 0};
}

/// Width over height of the view's frame.
float aspect_of(HWND view) {
    RECT rc{};
    return view && GetClientRect(view, &rc) && rc.bottom > 0 ? static_cast<float>(rc.right) / static_cast<float>(rc.bottom) : 1.0f;
}
float slope_of(const render::Camera& camera) { return std::tan(0.5f * camera.fov_y); }

} // namespace

struct MountTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the model picked, its dyes, its rider, and the timers
    ToolWorker pictures;   ///< the grid's pictures, so a model never waits for them
    ~Impl() { *stop = true; }
};

struct MountTool::Seen {
    ViewFit fit;
    ViewTurn turn{};
    render::Camera camera{};
    float aspect = 0;
    bool by_hand = false, any = false;
};

MountTool::MountTool(Host host) : host_(std::move(host)), seen_(std::make_unique<Seen>()), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}
MountTool::~MountTool() = default;

void MountTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

const MountThing* MountTool::thing() const {
    return picked_at_ >= 0 && all_ ? &all_->list[static_cast<size_t>(picked_at_)] : nullptr;
}

void MountTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void MountTool::attach(HWND top) {
    if (!surface_) surface_ = ModelSurface::create(top);
    if (surface_) surface_->on_view = [this](bool home) {
        if (home) reset_view();
        else seen_->by_hand = true;
    };
    put_on_view(false);
    emit(View);
}

// ---------------------------------------------------------------- the list --

void MountTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_;
    archive_ = host_.archive();
    pick(-1);
    sounds_.reset();   // they read from the one before
    content_.reset();
    all_.reset();
    view_ = {};
    pictures_ = char_editor::RecentCache<Picture>{kPicturesKept};
    wanted_.clear();
    shown_at_.clear();
    palette_.clear();
    filter_palette();
    error_.clear(), said_.clear();
    reading_ = naming_ = false;
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The list is read from it.";
        return emit(Rows | Side | Status);
    }
    host_.prepare(impl_->worker.window());
    reading_ = true;
    packs_total_ = source_->packs() * 2;   // read once for each of the two lists
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Rows | Side | Status);
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<MountContent>();
        std::shared_ptr<const MountList> bare;
        std::string error;
        try {
            const auto pack = [&](uint32_t file) { return source->read_pack(file); };
            const auto stopped = [&] { return stop->load(); };
            size_t first = 0;
            got->mounts = collect::load_collectibles(pack, [&](size_t done) { *packs = first = std::max(first, done); }, stopped);
            got->more = collect::load_more_skins(pack, [&](size_t done) { *packs = first + done; }, stopped);
            error = !got->mounts.error.empty() ? got->mounts.error : got->more.error;
            bare = make_mount_list(*got, {});
        } catch (const std::exception& e) {
            error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, bare, error, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.list = ms;
            error_ = error;
            if (!bare || bare->list.empty()) return emit(Rows | Side | Status);
            content_ = got;
            all_ = bare;
            list();   // with its numbers, until the names are read
            name();
        };
    });
}

void MountTool::name() {
    if (!content_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, content = content_, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const MountList> named;
        try {
            named = make_mount_list(*content, name_mounts(*content, source->texts, known, [&] { return stop->load(); }));
        } catch (const std::exception&) {   // the numbers stay
        }
        return [this, named, generation, ms = now_ms() - t] {
            if (generation != name_gen_) return;
            naming_ = false;
            times_.names = ms;
            if (named) all_ = named;
            list();
        };
    });
}

void MountTool::list() {
    if (!all_) return emit(Rows | Side | Status);
    if (const auto want = std::exchange(show_, std::nullopt)) {
        const auto it = std::ranges::find_if(all_->list, [&](const MountThing& t) { return want->first == mount_favorite_kind(t.kind) && t.id == want->second; });
        if (it == all_->list.end()) {
            said_ = "Number " + std::to_string(want->second) + " is not in your game files any more.";
        } else {
            query_ = {static_cast<int>(it->kind), {}};
            typed_.clear();
            view_ = view_mounts(*all_, query_);
            const auto row = static_cast<int>(std::ranges::find(view_.rows, static_cast<uint32_t>(it - all_->list.begin())) - view_.rows.begin());
            shown_at_.clear();
            emit(Rows | Side | Status);
            pick(row);
            if (on_shown) on_shown(row);
            return;
        }
    }
    view_ = view_mounts(*all_, query_);
    shown_at_.clear();
    const auto at = picked_at_ < 0 ? view_.rows.end() : std::ranges::find(view_.rows, static_cast<uint32_t>(picked_at_));
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status);
    // The first one is on show at once, and what a pasted link is of.
    if (!view_.rows.empty() && picked_row_ < 0 && (picked_at_ < 0 || query_.search.by == LinkSearch::By::Link))
        return take(0, query_.search.by == LinkSearch::By::Link);
    show_picked();
}

std::vector<MountTool::SideRow> MountTool::side() const {
    std::vector<SideRow> out;
    const auto add = [&](int kind, std::string label, bool part) { out.push_back({kind, std::move(label), view_.count(kind), query_.kind == kind, part}); };
    add(kEveryMountKind, "Everything", false);
    add(kAllMounts, "Mounts", false);
    for (size_t k = 0; k < kMountKinds; ++k) {
        const auto kind = static_cast<MountKind>(k);
        if (kind != MountKind::Other) add(static_cast<int>(k), mount_kind_name(kind), kind < MountKind::Other);
    }
    add(static_cast<int>(MountKind::Other), mount_kind_name(MountKind::Other), false);
    return out;
}

void MountTool::pick_side(int kind) {
    if (kind == query_.kind) return;
    query_.kind = kind;
    said_.clear();
    list();
}

void MountTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    said_.clear();
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list();
}

MountTool::Row MountTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const collect::Name& n = all_->names[view_.rows[i]];
    out.number = std::to_string(all_->list[view_.rows[i]].id);
    out.locked = n.text.empty();
    if (!(out.locked && naming_)) out.name = out.locked ? "Number " + out.number : n.text;
    return out;
}

const MountThing* MountTool::at(size_t row) const { return row < view_.rows.size() ? &all_->list[view_.rows[row]] : nullptr; }

const MountTool::Picture* MountTool::picture(size_t row, int side) {
    if (row >= view_.rows.size()) return nullptr;
    if (std::exchange(side_, side) != side) {
        pictures_ = char_editor::RecentCache<Picture>{kPicturesKept};
        wanted_.clear();
    }
    const uint32_t i = view_.rows[row];
    shown_at_[i] = row;
    if (const Picture* there = pictures_.find(picture_key(all_->list[i]))) return there;
    std::erase(wanted_, i);
    wanted_.push_back(i);
    if (wanted_.size() > kPicturesWaiting) wanted_.erase(wanted_.begin());
    if (!drawing_ && !picture_timer_) {
        picture_timer_ = true;
        impl_->worker.set_timer(kPictureTimer, kPictureMs);
    }
    return nullptr;
}

void MountTool::next_pictures() {
    picture_timer_ = false;
    if (drawing_ || !all_) return;
    // The newest first: they are what is on show. Icons before models, which take far longer.
    struct Ask {
        uint32_t at, icon, model;
    };
    std::vector<Ask> now;
    const auto take = [&](bool icon, size_t most) {
        for (size_t k = wanted_.size(); k-- > 0 && now.size() < most;) {
            const MountThing& t = all_->list[wanted_[k]];
            if ((t.icon != 0) != icon) continue;
            now.push_back({wanted_[k], t.icon, t.models.empty() ? 0 : t.models.front()});
            wanted_.erase(wanted_.begin() + static_cast<std::ptrdiff_t>(k));
        }
    };
    take(true, kPicturesAtOnce);
    if (now.empty()) take(false, 1);
    if (now.empty()) return;
    drawing_ = true;
    impl_->pictures.post(kPictureJob, host_.dat_path(), [this, now = std::move(now), draw = host_.picture, side = side_, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<uint32_t, Picture>>>();
        for (const Ask& ask : now) {
            Picture p;
            try {
                if (ask.icon) p = draw(dat, ask.icon, side, false);
                if (p.px.empty() && ask.model) p = draw(dat, ask.model, side, true);
            } catch (const std::exception&) {   // it stays without a picture
            }
            out->emplace_back(ask.at, std::move(p));
        }
        return [this, out, side, generation] {
            drawing_ = false;
            if (generation == read_gen_ && side == side_ && all_)
                for (auto& [i, p] : *out) {
                    pictures_.put(picture_key(all_->list[i]), std::move(p));
                    if (const auto at = shown_at_.find(i); at != shown_at_.end() && on_row) on_row(at->second);
                }
            next_pictures();
        };
    });
}

// ------------------------------------------------------------- the picked --

std::optional<character::FavoriteThing> MountTool::picked_thing() const {
    const MountThing* c = thing();
    if (!c) return std::nullopt;
    character::FavoriteThing t;
    t.kind = mount_favorite_kind(c->kind);
    t.id = favorite_id(c->id);
    t.picture = c->icon;
    t.name = all_->names[static_cast<size_t>(picked_at_)].text;
    return t;
}

void MountTool::show(const std::string& favorite_kind, uint32_t id) {
    show_ = {favorite_kind, id};
    said_.clear();
    if (all_ && !reading_) list();
}

void MountTool::pick(int row) { take(row, true); }

/// Tells the app what the user has on show, once its model is there.
void MountTool::keep() {
    const MountThing* t = thing();
    if (!by_user_ || !t || !pristine_ || !host_.keep || picked_.model_at >= t->models.size()) return;
    Kept k;
    k.kind = t->kind, k.id = t->id, k.file = t->models[picked_.model_at];
    if (const auto held = all_->gliders.find(k.file); held != all_->gliders.end()) k.held = held->second;
    k.dyes = choices();
    host_.keep(k);
}

void MountTool::take(int row, bool by_user) {
    said_.clear();
    const int64_t at = row >= 0 && static_cast<size_t>(row) < view_.rows.size() ? int64_t{view_.rows[static_cast<size_t>(row)]} : -1;
    picked_row_ = at < 0 ? -1 : row;
    if (at == picked_at_ && at >= 0) {
        if (by_user && !std::exchange(by_user_, true)) keep();
        return emit(Detail);
    }
    picked_at_ = at;
    by_user_ = by_user;
    picked_ = {};
    model_by_hand_ = false;
    chosen_.fill(0);
    slot_ = -1;
    ++text_gen_;
    show_picked();
    if (const MountThing* t = thing(); t && t->about_text)
        impl_->pictures.post(kTextJob, host_.dat_path(), [this, text = t->about_text, read = host_.text, generation = text_gen_](Gw2Dat* dat) -> ToolWorker::Done {
            std::string about;
            try {
                about = read(dat, text);
            } catch (const std::exception&) {   // it is only a description
            }
            return [this, about = std::move(about), generation] {
                if (generation != text_gen_ || about.empty()) return;
                picked_.about = about;
                emit(Detail);
            };
        });
    load_model();
}

void MountTool::show_picked() {
    const MountThing* t = thing();
    if (!t) {
        picked_ = {};
        return emit(Detail);
    }
    const std::string& name = all_->names[static_cast<size_t>(picked_at_)].text;
    Picked& p = picked_;
    p.any = true;
    p.title = !name.empty() ? name : naming_ ? std::string() : "Number " + std::to_string(t->id);
    p.line = std::string(mount_kind_word(t->kind)) + " " + std::to_string(t->id) + (t->use.empty() ? "" : " \xC2\xB7 " + t->use);
    p.models = t->models.size();
    p.model_at = std::min(p.model_at, p.models ? p.models - 1 : 0);
    p.files = p.models ? "Model file " + std::to_string(t->models[p.model_at]) : "";
    if (t->icon) p.files += (p.files.empty() ? "" : " \xC2\xB7 ") + std::string("Icon file ") + std::to_string(t->icon);
    p.wiki = wiki_of(*t, name);
    emit(Detail);
}

void MountTool::step_model(int by) {
    if (picked_.models < 2) return;
    const auto n = static_cast<int>(picked_.models);
    picked_.model_at = static_cast<size_t>(((static_cast<int>(picked_.model_at) + by) % n + n) % n);
    model_by_hand_ = by_user_ = true;
    show_picked();
    load_model();
}

// -------------------------------------------------------------- the model --

void MountTool::load_model() {
    const unsigned generation = ++model_gen_;
    ++dye_gen_, ++rider_gen_;
    loading_ = dyeing_ = seating_ = waits_for_map_ = false;
    pristine_.reset(), shown_.reset(), rider_scene_.reset();
    rider_note_.clear(), view_note_.clear();
    channels_.fill(false);
    clips_.clear();
    moves_.clear();
    move_ = -1;
    read_sounds();
    if (surface_) surface_->set_model(nullptr);
    fill_dyes();
    const MountThing* t = thing();
    constexpr unsigned kAll = View | Status | Dyes | Moves;
    if (!t) return emit(kAll);
    if (t->models.empty()) {
        view_note_ = t->no_model;
        return emit(kAll);
    }
    loading_ = true;
    emit(kAll);
    const bool map = host_.map_ready();
    std::shared_ptr<void> hold = map && host_.hold_map ? host_.hold_map() : nullptr;
    // An effect can come first that is only sparks: then the next one with a shape.
    std::vector<uint32_t> files(t->models.begin() + static_cast<std::ptrdiff_t>(picked_.model_at), t->models.end());
    if (model_by_hand_) files.resize(1);
    impl_->worker.post(kModelJob, host_.dat_path(),
                       [this, files = std::move(files), dyes = choices(), load = host_.model, dye = host_.dye, channels = host_.channels, generation, map,
                        hold = std::move(hold)](Gw2Dat* dat) mutable -> ToolWorker::Done {
        const double t0 = now_ms();
        struct Got {
            ModelAnswer answer;
            std::shared_ptr<const ModelPreview> dyed;
            std::array<bool, 4> channels{};
            size_t at = 0;
        };
        auto got = std::make_shared<Got>();
        try {
            std::string first_note;
            for (; got->at < files.size(); ++got->at) {
                got->answer = load(dat, files[got->at]);
                if (got->answer.model) break;
                if (first_note.empty()) first_note = got->answer.note;
            }
            if (!got->answer.model) {
                got->at = 0;
                got->answer.note = first_note;
            } else {
                got->channels = channels(*got->answer.model);
                const bool any = std::ranges::any_of(dyes, [](const auto& d) { return d.has_value(); });
                if (map && any) got->dyed = dye(*got->answer.model, dyes);
            }
        } catch (const std::exception& e) {
            got->answer = {};
            got->answer.note = std::string("The model did not load: ") + e.what();
        }
        hold.reset();
        return [this, got, generation, ms = now_ms() - t0] {
            if (generation != model_gen_) return;
            loading_ = false;
            times_.model = ms;
            pristine_ = got->answer.model;
            shown_ = got->dyed ? got->dyed : pristine_;
            view_note_ = pristine_ ? std::string() : got->answer.note.empty() ? "The model did not load." : got->answer.note;
            channels_ = got->channels;
            picked_.model_at += got->at;
            fill_dyes();
            waits_for_map_ = pristine_ && !got->dyed && can_dye();
            find_moves();
            read_sounds();
            put_on_view(false);
            show_picked();
            emit(View | Status | Dyes | Moves);
            keep();
            load_rider();
            if (waits_for_map_ && host_.map_ready()) redye();   // it was read meanwhile
        };
    });
}

/// @p again: the same model with other dyes; what it does and how it is turned stay.
void MountTool::put_on_view(bool again) {
    if (!surface_) return;
    const float at = again ? surface_->clip_time() : 0;
    const int clip = again ? surface_->clip() : -1;
    const std::optional<render::Camera> camera = again && surface_->has_model() ? std::optional(surface_->camera()) : std::nullopt;
    surface_->set_model(shown_, again);
    if (!shown_) return;
    surface_->set_mode(surface_->shader_available() ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
    if (again) {
        if (clip >= 0) {
            surface_->play_clip(clip);
            surface_->seek(at);
            surface_->set_playing(playing_ && surface_->clip_duration(clip) >= kStillClip);
        }
        put_rider(false);
        put_camera();   // the model came with bounds of its own
        if (camera) surface_->set_camera(*camera);
        return;
    }
    surface_->set_grid(thing()->kind != MountKind::Glider);   // what hangs in the air has no floor
    if (move_ >= 0) play_step(0);
    put_rider(true);
}

/// All of it in the picture through the move that plays.
void MountTool::fit_view() {
    seen_->by_hand = seen_->any = false;
    if (!surface_ || !shown_ || !thing()) return;
    const std::vector<ViewPoint> points = move_points(*shown_, move_ >= 0 ? std::span<const int>(moves_[static_cast<size_t>(move_)].clips) : std::span<const int>(), rider_scene_);
    if (points.empty()) return surface_->reset_view();
    const bool hangs = thing()->kind == MountKind::Glider;
    ViewPoint lo = points.front(), hi = lo;
    for (const ViewPoint& p : points)
        for (size_t c = 0; c < 3; ++c) lo[c] = std::min(lo[c], p[c]), hi[c] = std::max(hi[c], p[c]);
    if (hangs) {   // its sides say nothing of how it hangs: a cube has no side to open from
        const float wide = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
        for (size_t c = 0; c < 3; ++c) hi[c] = lo[c] + wide;
    }
    surface_->frame_box(lo.data(), hi.data());
    Seen& s = *seen_;
    s.camera = surface_->camera();
    const auto held = all_->gliders.find(thing()->models[picked_.model_at]);
    const ViewTurn hung = glider_turn(hangs && held != all_->gliders.end() ? held->second.bone : 0);
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) {
            float v = 0;
            for (size_t k = 0; k < 3; ++k) v += hung[r * 3 + k] * s.camera.rotation[k * 4 + c];
            s.turn[r * 3 + c] = v;
        }
    if (thing()->kind == MountKind::Skiff)   // from above, or its side hides who is on it
        for (size_t r = 0; r < 3; ++r) {
            const float y = s.turn[r * 3 + 1], z = s.turn[r * 3 + 2];
            s.turn[r * 3 + 1] = y * std::cos(kLookDown) + z * std::sin(kLookDown);
            s.turn[r * 3 + 2] = z * std::cos(kLookDown) - y * std::sin(kLookDown);
        }
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) s.camera.rotation[r * 4 + c] = s.turn[r * 3 + c];
    s.aspect = aspect_of(surface_->window());
    s.fit = fit_points(points, s.turn, slope_of(s.camera), s.aspect);
    s.camera.distance = s.fit.distance / s.fit.radius;
    s.any = true;
    put_camera();
}

/// The camera to where fit_view() found it best.
void MountTool::put_camera() {
    if (!surface_ || !shown_ || !seen_->any) return;
    const ViewFit& f = seen_->fit;
    const float half = f.radius / std::sqrt(3.0f);
    ViewPoint lo = f.middle, hi = f.middle;
    for (size_t c = 0; c < 3; ++c) lo[c] -= half, hi[c] += half;
    surface_->frame_box(lo.data(), hi.data());
    surface_->set_camera(seen_->camera);
}

void MountTool::reset_view() { fit_view(); }

void MountTool::view_placed() {
    if (surface_ && seen_->any && !seen_->by_hand && std::fabs(aspect_of(surface_->window()) - seen_->aspect) > 1e-3f) fit_view();
}

std::string MountTool::view_text() const {
    if (has_view()) return {};
    if (picked_at_ < 0) return row_count() ? "Click one to see it in 3D." : "";
    if (loading_) return "Loading the model...";
    if (shown_) return "The 3D view could not be opened on this computer.";
    return view_note_;
}

std::string MountTool::view_note() const {
    return shown_ && waits_for_map_ ? "Its own colors come when the content map is read." : "";
}

// --------------------------------------------------------------- the dyes --

MountTool::DyeChoices MountTool::choices() const {
    DyeChoices out;
    const MountThing* t = thing();
    for (size_t i = 0; t && i < 4; ++i)
        if (t->dyes[i].color) out[i] = ripper::DyeChoice{chosen_[i] ? chosen_[i] : t->dyes[i].color, static_cast<int>(t->dyes[i].material)};
    return out;
}

bool MountTool::can_dye() const {
    return std::ranges::any_of(slots_, [](const DyeSlot& s) { return s.there && s.shows; });
}

bool MountTool::dyed() const { return std::ranges::any_of(chosen_, [](uint32_t c) { return c != 0; }); }

std::string MountTool::dye_note() const {
    const MountThing* t = thing();
    if (!t || !shown_ || can_dye()) return {};
    const bool own = std::ranges::any_of(t->dyes, [](const collect::Dye& d) { return d.color != 0; });
    return own ? "This model has no place for dyes." : "The game gives this one no dyes.";
}

void MountTool::fill_dyes() {
    const MountThing* t = thing();
    const bool map = host_.map_ready();
    for (size_t i = 0; i < 4; ++i) {
        DyeSlot s;
        const collect::Dye own = t ? t->dyes[i] : collect::Dye{};
        s.there = own.color != 0;
        s.shows = channels_[i];
        s.set = s.there && chosen_[i] != 0;
        if (s.there) {
            const uint32_t color = s.set ? chosen_[i] : own.color;
            if (map) s.name = host_.dye_name(color), s.rgb = host_.swatch(color, own.material).value_or(0);
            if (s.name.empty()) s.name = "Dye " + std::to_string(color);
        }
        slots_[i] = std::move(s);
    }
    if (slot_ >= 0 && !(slots_[static_cast<size_t>(slot_)].there && slots_[static_cast<size_t>(slot_)].shows)) slot_ = -1;
}

void MountTool::fill_palette() {
    if (palette_.empty() && host_.map_ready()) palette_ = host_.palette();
    filter_palette();
}

void MountTool::filter_palette() {
    const std::string want = lower_text(dye_filter_);
    shown_palette_.clear();
    for (const DyeCell& d : palette_)
        if (want.empty() || lower_text(d.name).find(want) != std::string::npos) shown_palette_.push_back(d);
}

void MountTool::open_dye_slot(int slot) {
    const bool good = slot >= 0 && slot < 4 && slots_[static_cast<size_t>(slot)].there && slots_[static_cast<size_t>(slot)].shows;
    slot_ = !good || slot == slot_ ? -1 : slot;
    if (slot_ >= 0 && palette_.empty()) fill_palette();
    emit(Dyes | Palette);
}

int MountTool::palette_current() const {
    const MountThing* t = thing();
    if (slot_ < 0 || !t) return -1;
    const auto s = static_cast<size_t>(slot_);
    const uint32_t color = chosen_[s] ? chosen_[s] : t->dyes[s].color;
    const auto it = std::ranges::find(shown_palette_, color, &DyeCell::id);
    return it == shown_palette_.end() ? -1 : static_cast<int>(it - shown_palette_.begin());
}

void MountTool::set_dye_filter(const std::string& text) {
    if (text == dye_filter_) return;
    dye_filter_ = text;
    filter_palette();
    emit(Palette | Dyes);
}

void MountTool::pick_dye(int cell) {
    if (slot_ >= 0 && cell >= 0 && static_cast<size_t>(cell) < shown_palette_.size()) set_dye(slot_, shown_palette_[static_cast<size_t>(cell)].id);
}

void MountTool::set_dye(int slot, uint32_t color) {
    const MountThing* t = thing();
    if (!t || slot < 0 || slot > 3) return;
    const auto s = static_cast<size_t>(slot);
    if (!t->dyes[s].color) return;
    if (color == t->dyes[s].color) color = 0;
    if (chosen_[s] == color) return;
    chosen_[s] = color;
    by_user_ = true;
    fill_dyes();
    emit(Dyes);
    redye();
    keep();
}

void MountTool::own_dyes() {
    if (!dyed()) return;
    chosen_.fill(0);
    by_user_ = true;
    fill_dyes();
    emit(Dyes);
    redye();
    keep();
}

/// The model on show with the dyes that are picked now.
void MountTool::redye() {
    if (!pristine_ || !can_dye()) return;
    if (!host_.map_ready()) {
        waits_for_map_ = true;
        return emit(View | Status);
    }
    dyeing_ = true;
    emit(Status);
    impl_->worker.post(kDyeJob, host_.dat_path(), [this, model = pristine_, dyes = choices(), dye = host_.dye, generation = ++dye_gen_,
                                                   hold = host_.hold_map ? host_.hold_map() : nullptr](Gw2Dat*) mutable -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const ModelPreview> made;
        std::string error;
        try {
            made = dye(*model, dyes);
        } catch (const std::exception& e) {
            error = std::string("The dyes could not be put on: ") + e.what();
        }
        hold.reset();
        return [this, made, error, generation, ms = now_ms() - t] {
            if (generation != dye_gen_) return;
            dyeing_ = false;
            times_.dye = ms;
            if (made) {
                shown_ = made;
                waits_for_map_ = false;
                put_on_view(true);
            }
            said_ = error;
            emit(View | Status);
        };
    });
}

// -------------------------------------------------------------- the moves --

void MountTool::find_moves() {
    clips_.clear();
    moves_.clear();
    move_ = -1;
    const MountThing* t = thing();
    if (!t || !shown_) return;
    for (size_t i = 0; i < shown_->animClips.size(); ++i)
        clips_.push_back({shown_->animClips[i].name, shown_->animClips[i].duration, extract::clip_name_token(*shown_, i)});
    moves_ = mount_moves(t->kind, clips_, picked_.model_at < t->clips.size() ? t->clips[picked_.model_at] : 0);
    if (!moves_.empty()) move_ = 0;
}

void MountTool::pick_move(int at) {
    if (at < 0 || static_cast<size_t>(at) >= moves_.size()) return;
    move_ = at;
    playing_ = true;
    read_sounds();
    play_step(0);
    // A move can lead out of the picture (a leap, a bird that comes with a letter).
    if (surface_ && shown_ && seen_->any && !seen_->by_hand &&
        !points_in_view(move_points(*shown_, moves_[static_cast<size_t>(at)].clips, rider_scene_), seen_->turn, seen_->fit, slope_of(seen_->camera), seen_->aspect))
        fit_view();
    emit(Moves);
}

void MountTool::play_step(size_t step) {
    step_ = step;
    last_time_ = 0;
    if (!surface_ || move_ < 0) return;
    const MountMove& m = moves_[static_cast<size_t>(move_)];
    const int clip = m.clips[step];
    if (clip >= surface_->clip_count()) return;
    surface_->play_clip(clip);
    surface_->set_playing(playing_ && surface_->clip_duration(clip) >= kStillClip);
    if (m.clips.size() > 1 && !watching_) {
        watching_ = true;
        impl_->worker.set_timer(kMoveTimer, kMoveMs);
    }
}

/// Goes on to the next clip of a move when this one is at its end.
void MountTool::watch_move() {
    watching_ = false;
    if (!surface_ || !shown_ || move_ < 0) return;
    const MountMove& m = moves_[static_cast<size_t>(move_)];
    if (m.clips.size() < 2) return;
    watching_ = true;
    impl_->worker.set_timer(kMoveTimer, kMoveMs);
    if (!playing_) return;
    const float at = surface_->clip_time(), length = surface_->clip_duration(m.clips[step_]);
    const bool ends = at >= length - kSeam || at < last_time_;
    last_time_ = at;
    if (!ends) return;
    if (step_ + 1 >= m.clips.size() && !m.all_over) return;
    heard_.next(clips_[static_cast<size_t>(m.clips[step_])].seconds);
    heard_at_ = 0, still_ = 0;
    play_step(step_ + 1 < m.clips.size() ? step_ + 1 : 0);
}

void MountTool::set_playing(bool on) {
    if (on == playing_) return;
    playing_ = on;
    if (surface_ && move_ >= 0 && surface_->clip() >= 0 && surface_->clip_duration(surface_->clip()) >= kStillClip) surface_->set_playing(on);
    if (!on && sounds_) sounds_->stop();
    emit(Moves);
}

float MountTool::move_time() const { return surface_ && surface_->clip() >= 0 ? surface_->clip_time() : 0; }
float MountTool::move_length() const { return surface_ && surface_->clip() >= 0 ? surface_->clip_duration(surface_->clip()) : 0; }

void MountTool::seek(float seconds) {
    if (!surface_ || surface_->clip() < 0) return;
    set_playing(false);
    surface_->seek(std::clamp(seconds, 0.0f, std::max(0.0f, move_length() - 0.001f)));   // the end itself is the start again
    last_time_ = surface_->clip_time();
}

// ------------------------------------------------------------- the sounds --

/// The skin's own, or its effect's; else what the model names.
uint32_t MountTool::sound_script() const {
    const MountThing* t = thing();
    if (!t || !shown_) return 0;
    const uint32_t named = picked_.model_at < t->sounds.size() ? t->sounds[picked_.model_at] : 0;
    return named ? named : shown_->soundScript;
}

/// Those of the move that plays now; what still sounds of another one ends.
void MountTool::read_sounds() {
    heard_.reset();
    heard_at_ = 0, still_ = 0;
    const uint32_t script = sound_script();
    if (!script) {
        if (sounds_) sounds_->set({});
        return;
    }
    if (!sounds_ && host_.sounds)
        if (SkillSounds::Env env = host_.sounds(); env.open) sounds_ = std::make_unique<SkillSounds>(std::move(env));
    if (!sounds_) return;
    MountHearing h = mount_hearing(move_ >= 0 ? moves_[static_cast<size_t>(move_)] : MountMove{}, clips_, script);
    heard_total_ = h.what.total, heard_again_ = h.again;
    sounds_->set(std::move(h.what));
    if (std::exchange(hearing_, true)) return;
    impl_->worker.set_timer(kSoundTimer, kMoveMs);
}

/// Plays what the move came past.
void MountTool::hear() {
    hearing_ = false;
    if (!sounds_ || !surface_ || !has_sounds() || heard_total_ <= 0) return;
    hearing_ = true;
    impl_->worker.set_timer(kSoundTimer, kMoveMs);
    const double now = now_ms(), gone = (now - std::exchange(still_ms_, now)) / 1000;
    const MountMove* m = move_ >= 0 ? &moves_[static_cast<size_t>(move_)] : nullptr;
    double at = surface_->clip_time(), round = m ? clips_[static_cast<size_t>(m->clips[step_])].seconds : 0;
    if (round < kStillClip) {   // it stands there, and what it sounds like goes on
        round = heard_total_ - heard_again_;
        at = still_ = std::fmod(still_ + (playing_ ? std::min(gone, 0.2) : 0), round);
    } else if (m->clips.size() > 1 && (step_ + 1 < m->clips.size() || m->all_over) && at < heard_at_) {
        return;   // the next clip comes at once
    }
    heard_at_ = static_cast<float>(at);
    if (!sound_on_) return;
    sounds_->set_volume(static_cast<float>(volume()) / 100.0f);
    sounds_->follow(heard_.at(at, round, heard_total_, heard_again_), playing_);
}

void MountTool::set_sound(bool on) {
    sound_on_ = on;
    if (!on && sounds_) sounds_->stop();
    emit(View);
}

void MountTool::set_volume(int volume) {
    if (host_.set_volume) host_.set_volume(std::clamp(volume, 0, 100));
    emit(View);
}

// -------------------------------------------------------------- the rider --

const std::vector<std::string>& MountTool::rider_choices() {
    static const std::vector<std::string> v = [] {
        std::vector<std::string> out;
        for (int who = 0; who < kRiderChoices; ++who) out.push_back(who ? rider_choice_label(who) : "Nobody");
        return out;
    }();
    return v;
}

bool MountTool::can_ride() const {
    const MountThing* t = thing();
    return t && shown_ && mount_rideable(t->kind);
}

void MountTool::set_rider(int who) {
    if (who < 0 || who >= kRiderChoices) return;
    who_ = who;
    mine_.reset();
    if (who == static_cast<int>(RiderWho::Mine)) mine_ = host_.my_character();
    load_rider();
}

void MountTool::load_rider() {
    const unsigned generation = ++rider_gen_;
    seating_ = false;
    rider_note_.clear();
    if (std::exchange(rider_scene_, nullptr)) put_rider(false);
    if (who_ == static_cast<int>(RiderWho::Nobody) || !can_ride()) return emit(View | Status);
    if (who_ == static_cast<int>(RiderWho::Mine) && !mine_) {
        rider_note_ = "Open Character Creation first, then pick this again.";
        return emit(View | Status);
    }
    RiderAsk ask;
    const MountThing& t = *thing();
    ask.file = t.models[picked_.model_at];
    ask.glider = t.kind == MountKind::Glider;
    if (const auto held = all_->gliders.find(ask.file); held != all_->gliders.end()) ask.held = held->second;
    ask.who = who_, ask.mine = mine_, ask.model = shown_;
    seating_ = true;
    emit(View | Status);
    impl_->worker.post(kRiderJob, host_.dat_path(), [this, ask = std::move(ask), seat = host_.rider, generation,
                                                     hold = host_.map_ready() && host_.hold_map ? host_.hold_map() : nullptr](Gw2Dat* dat) mutable -> ToolWorker::Done {
        const double t0 = now_ms();
        auto got = std::make_shared<RiderAnswer>();
        try {
            *got = seat(dat, ask);
        } catch (const std::exception& e) {
            got->note = std::string("The rider could not be put together: ") + e.what();
        }
        hold.reset();
        return [this, got, generation, ms = now_ms() - t0] {
            if (generation != rider_gen_) return;
            seating_ = false;
            times_.rider = ms;
            rider_scene_ = got->scene;
            rider_note_ = got->note;
            put_rider(true);
            emit(View | Status);
        };
    });
}

/// The rider onto the view, after a new model or new dyes took everything off it.
/// @p fit: the camera makes room for it, when nobody turned the view.
void MountTool::put_rider(bool fit) {
    if (!surface_ || !shown_) return;
    surface_->in_view([&] { render::set_riders(rider_scene_); }, true);
    if (fit && !seen_->by_hand) fit_view();
}

std::string MountTool::rider_note() const {
    if (seating_) return "Putting the rider on...";
    if (!rider_note_.empty()) return rider_note_;
    bool holds = false;
    if (rider_scene_ && surface_) surface_->in_view([&] { holds = render::rider_holds_pose(); }, false);
    return holds ? "The rider has no clip for this move and holds still." : "";
}

// ---------------------------------------------------------- to the outside --

std::string MountTool::save_name() const {
    return picked_.any ? exportgltf::safe_file_name(picked_.title.empty() ? picked_.line : picked_.title) : std::string();
}

void MountTool::save(bool fbx, const std::string& path) {
    if (!can_save() || saving_ || path.empty()) return;
    SaveAsk ask{shown_, thing()->models[picked_.model_at], fbx, path, save_name()};
    saving_ = true;
    said_.clear();
    emit(Status);
    const ExportJob job = begin_export_job(ExportOwner::Mounts, (fbx ? "FBX export: " : "glTF export: ") + ask.name, true);
    // The window may close meanwhile: the export goes on, and its line has nowhere to go.
    std::thread([this, ask = std::move(ask), job, run = host_.save, tell = impl_->worker.poster()] {
        std::string line;
        try {
            line = run(ask, *job);
        } catch (const std::bad_alloc&) {
            line = "Not saved: there is not enough memory for this model.";
        } catch (const std::exception& e) {
            line = std::string("Not saved: ") + e.what();
        }
        job->finish();
        tell([this, line] {
            saving_ = false;
            said_ = line;
            emit(Status);
        });
    }).detach();
}

void MountTool::open_model() {
    const MountThing* t = thing();
    if (!t || t->models.empty()) return;
    if (shown_ && dyed() && !waits_for_map_)
        return host_.open_made(std::make_shared<ModelPreview>(*shown_), picked_.title, picked_.line);   // the viewer's own copy
    host_.open_file(t->models[picked_.model_at]);
}

// --------------------------------------------------------------- the rest --

void MountTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kMoveTimer) return watch_move();
    if (id == kSoundTimer) return hear();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (const bool ready = host_.map_ready(); ready != map_was_ready_) {
        map_was_ready_ = ready;
        if (ready) {
            fill_palette();
            fill_dyes();
            emit(Dyes | Palette);
            if (waits_for_map_) redye();
        }
    }
    if (content_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float MountTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string MountTool::status() const {
    if (!said_.empty()) return said_;
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    const size_t n = view_.rows.size();
    const auto bare = static_cast<size_t>(std::ranges::count_if(view_.rows, [&](uint32_t i) { return all_->list[i].models.empty(); }));
    std::string out = format_count(n) + (n == 1 ? " skin" : " skins");
    if (n) out += bare ? ", " + format_count(n - bare) + " with a model" : ", all with a model";
    if (naming_) out += " \xC2\xB7 reading the names...";
    return out;
}

std::string MountTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink) return query_.search.link.ok ? "This link is of nothing in this window." : "This is not a chat link that can be read.";
    if (query_.search.by == By::Link) return "Nothing here has this link.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
