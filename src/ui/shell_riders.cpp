/// @file
/// @brief The model viewer's riders (castlemist/ui/shell_riders.h).

#include "castlemist/ui/shell_riders.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <optional>
#include <utility>
#include <vector>

#include "castlemist/extract/anim_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"
#include "castlemist/render/riders.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ui/shell_bridge.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {

namespace rp = castlemist::ripper;
namespace ex = castlemist::extract;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

namespace {

/// The windows that offer their character, the newest last.
std::vector<std::pair<const void*, RiderPerson>>& offers() {
    static std::vector<std::pair<const void*, RiderPerson>> all;
    return all;
}

/// The model on show with a seat bone, else null: not a collision file, a map or an animation's host.
std::shared_ptr<const ModelPreview> seat_model() {
    if (!g_app || !g_app->has_loaded_entry || g_app->anim_host_base || r::scene_shown()) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || e.collision || !e.model || e.model->meshes.empty()) return nullptr;
    return e.model;
}

bool has_seat_bone(const ModelPreview& model) {
    std::vector<std::string> names;
    names.reserve(model.joints.size());
    for (const ModelJoint& j : model.joints) names.push_back(j.name);
    return rp::may_have_seat(names);
}

} // namespace

void offer_rider(const void* owner, RiderPerson give) {
    std::erase_if(offers(), [owner](const auto& o) { return o.first == owner; });
    if (give) offers().emplace_back(owner, std::move(give));
}

std::optional<rp::RiderWish> offered_rider() {
    rp::RiderWish w;
    if (offers().empty() || !offers().back().second(w.manifest, w.look)) return std::nullopt;
    w.race = rp::rider_race(w.manifest.race);
    w.sex = rp::rider_sex(w.manifest.gender);
    return w.race >= 0 && w.sex >= 0 ? std::optional(std::move(w)) : std::nullopt;
}

std::string rider_choice_label(int who) {
    if (who == static_cast<int>(RiderWho::Mine)) return "My character";
    const int body = who - static_cast<int>(RiderWho::First);
    if (body < 0 || body >= rp::kRiderRaces * 2) return "None";
    return std::string(rp::rider_race_name(body / 2)) + (body % 2 ? ", female" : ", male");
}

struct RiderSession::Impl {
    explicit Impl(std::string path) : dat_path(std::move(path)) {}

    std::string dat_path;
    RiderState state;
    std::weak_ptr<const ModelPreview> model;   ///< the one the state is about
    std::vector<uint32_t> files;
    std::vector<ex::HostClipName> clips;       ///< its clips' names
    std::optional<rp::RiderWish> mine;
    std::shared_ptr<const ex::RiderScene> scene;
    int idle = -1;
    bool start = false;          ///< new riders: a model at rest starts its idle
    std::string error;           ///< of the last read
    uint64_t on_model = 0;       ///< render::model_generation() the riders went on
    std::shared_ptr<const ex::RiderScene> on_game;   ///< what was put on the Game 1:1 view
    bool game_failed = false;
    bool framed = false, game_framed = false;   ///< this model's view went back to fit them
    unsigned gen = 0;
    std::shared_ptr<std::atomic<bool>> cancel;

    /// The worker's own; it lives as long as a job needs it.
    struct Read {
        std::shared_ptr<const rp::RiderLibrary> library;
    };
    std::shared_ptr<Read> read = std::make_shared<Read>();
    std::unique_ptr<ToolWorker> worker;   // last: its jobs end first

    void stop() {
        if (cancel) *cancel = true;
        cancel.reset();
        ++gen;
        state.busy = false;
    }
    void take_off() {
        scene.reset();
        idle = -1;
        start = false;
        error.clear();
        r::set_riders(nullptr);
        if (gv::has_riders() && g_app) {
            std::string why;
            gv::set_riders(g_app->data_gw2, nullptr, why);
        }
        redraw();
    }
    /// How far back a view of a small chair goes, so that the head of who sits on it is in the picture.
    static float further(const ModelPreview& model, const ex::RiderScene& riders) {
        return model.radius > 0.0f && model.radius < riders.body->radius ? (model.radius + riders.body->radius) / model.radius : 1.0f;
    }
    static void redraw() {
        if (!g_app) return;
        InvalidateRect(g_app->bgfx_view_active ? g_app->hwnd_model_bgfx : g_app->hwnd_model, nullptr, FALSE);
        sync_anim_timer();
    }
    void load();
    static RiderSeated seat(Read& read, Gw2Dat* dat, const std::string& path, const std::vector<uint32_t>& files,
                            const std::vector<ex::HostClipName>& clips, int who, const std::optional<rp::RiderWish>& mine,
                            bool all_seats, const std::atomic<bool>& cancel);
};

RiderSeated RiderSession::Impl::seat(Read& read, Gw2Dat* dat, const std::string& path, const std::vector<uint32_t>& files,
                                     const std::vector<ex::HostClipName>& clips, int who, const std::optional<rp::RiderWish>& mine,
                                     bool all_seats, const std::atomic<bool>& cancel) {
    RiderSeated out;
    if (!dat || !castlemist::tpl::get_or_auto_load()) {
        out.error = "The archive could not be read.";
        return out;
    }
    if (!read.library)
        read.library = rp::read_rider_library(ex::anim_file_reader(*dat),
                                              [&cancel] { return cancel.load(); });
    if (cancel) return out;
    const rp::RiderMount* mount = nullptr;
    for (const uint32_t f : files)
        if (read.library && (mount = read.library->of(f)) != nullptr) break;
    std::vector<size_t> seats = mount ? mount->people() : std::vector<size_t>{};
    out.seats = seats.size();
    if (seats.empty()) {
        out.error = "The game puts nobody on this model.";
        return out;
    }
    if (!all_seats) seats.resize(1);
    const auto clip_of = [&](uint64_t token) {
        const auto it = std::find_if(clips.begin(), clips.end(), [token](const ex::HostClipName& n) { return n.listed == token; });
        return token == 0 || it == clips.end() ? -1 : static_cast<int>(it - clips.begin());
    };
    out.idle = mount->type == rp::kNotAMount ? clip_of(mount->seats[seats.front()].host_clip) : -1;
    if (out.idle < 0) out.idle = clip_of(castlemist::model::tokenizeBoneName("ummidle"));
    if (out.idle < 0) out.idle = clip_of(castlemist::model::tokenizeBoneName("idle"));
    const int body = who - static_cast<int>(RiderWho::First);
    std::string why;
    const rp::RiderWish wish = mine ? *mine : rp::plain_rider(*dat, body / 2, body % 2);
    out.scene = rp::make_rider_scene(*mount, seats, wish, path, why, &cancel, clips);
    if (!out.scene) out.error = "The rider could not be put together: " + why;
    return out;
}

void RiderSession::Impl::load() {
    stop();
    if (!state.offered || state.who == static_cast<int>(RiderWho::Nobody)) return;
    if (state.who == static_cast<int>(RiderWho::Mine) && !mine) return;
    if (!worker) worker = std::make_unique<ToolWorker>();
    cancel = std::make_shared<std::atomic<bool>>(false);
    state.busy = true;
    error.clear();
    const auto body = state.who == static_cast<int>(RiderWho::Mine) ? mine : std::nullopt;
    worker->post(1, dat_path,
                 [this, g = gen, stopped = cancel, keep = read, path = dat_path, files = files, clips = clips, who = state.who, body,
                  all = state.all_seats](Gw2Dat* dat) -> ToolWorker::Done {
                     auto got = std::make_shared<RiderSeated>();
                     try {
                         *got = seat(*keep, dat, path, files, clips, who, body, all, *stopped);
                     } catch (const std::exception& e) {
                         got->error = std::string("The rider could not be put together: ") + e.what();
                     }
                     if (*stopped) return nullptr;
                     return [this, g, got] {
                         if (g != gen) return;
                         state.busy = false;
                         state.seats = got->seats;
                         error = got->error;
                         scene = got->scene;
                         idle = got->idle;
                         start = scene != nullptr;
                         on_model = 0;
                         on_game.reset();
                         game_failed = false;
                         if (!scene) {
                             const std::string kept = error;
                             take_off();
                             error = kept;
                         }
                     };
                 });
}

RiderSession::RiderSession(std::string dat_path) : impl_(std::make_shared<Impl>(std::move(dat_path))) {}
RiderSession::~RiderSession() { impl_->stop(); }

const RiderState& RiderSession::state() const { return impl_->state; }
bool RiderSession::settled() const {
    const Impl& i = *impl_;
    return !i.state.busy && (!i.scene || (r::riders() == i.scene && (!g_app->bgfx_view_active || i.game_failed || (i.on_game == i.scene && gv::has_riders()))));
}

void RiderSession::pick(int who) {
    Impl& i = *impl_;
    if (who < 0 || who >= kRiderChoices) return;
    if (who == static_cast<int>(RiderWho::Mine)) i.mine = offered_rider();
    i.state.who = who;
    i.stop();
    i.take_off();
    i.load();
}

void RiderSession::set_all_seats(bool all) {
    if (impl_->state.all_seats == all) return;
    impl_->state.all_seats = all;
    impl_->load();
}

void RiderSession::refresh(const std::function<void(int clip)>& start_clip) {
    Impl& i = *impl_;
    const std::shared_ptr<const ModelPreview> now = seat_model();
    if (now != i.model.lock() || (!now && i.state.offered)) {
        i.stop();
        i.scene.reset();   // the views took them off with the old model
        i.idle = -1;
        i.start = false;
        i.error.clear();
        i.model = now;
        i.state.seats = 0;
        i.framed = i.game_framed = false;
        i.state.offered = now && has_seat_bone(*now);
        i.files.clear();
        i.clips.clear();
        if (i.state.offered) {
            i.files = file_ids_of_base(g_app->current_mft_index + 1);
            i.clips = ex::host_clip_names(*now);
            i.load();
        }
    }
    if (i.scene && now) {
        // On again after the view took the model anew (dyes, a display mode, a repair).
        if (i.on_model != r::model_generation()) {
            r::set_riders(i.scene);
            i.on_model = r::model_generation();
            if (!std::exchange(i.framed, true) && r::at_home_view()) r::zoom(i.further(*now, *i.scene));
            i.redraw();
        }
        if (g_app->bgfx_view_active && g_app->bgfx_model_loaded && gv::has_model() && !i.game_failed &&
            (i.on_game != i.scene || !gv::has_riders())) {
            std::string why;
            i.game_failed = !gv::set_riders(g_app->data_gw2, i.scene, why);
            if (i.game_failed) i.error = "Game 1:1 cannot show the rider: " + why;
            i.on_game = i.scene;
            if (!i.game_failed && !std::exchange(i.game_framed, true)) gv::zoom(i.further(*now, *i.scene));
            i.redraw();
        }
        if (std::exchange(i.start, false) && i.idle >= 0 && r::current_animation() < 0 && start_clip) start_clip(i.idle);
    }
    std::string note;
    if (i.state.who == static_cast<int>(RiderWho::Mine) && !i.mine) note = "Open Character Creation first, then pick this again.";
    else if (i.state.busy) note = "Reading who sits here...";
    else if (!i.error.empty()) note = i.error;
    else if (i.scene && (g_app->bgfx_view_active ? gv::rider_holds_pose() : r::rider_holds_pose()))
        note = "The rider has no clip of this name and holds still.";
    i.state.note = std::move(note);
}

} // namespace castlemist::ui::shell
