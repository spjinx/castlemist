/// @file
/// @brief The riders beside the model (castlemist/render/riders.h).
///
/// The renderer shows one model: its buffers, materials, rig and parts are state.h's variables. A
/// rider is a second set of those alone (detail/guest.h). While it is swapped in, every draw
/// of the renderer draws the rider, with the view's own device, targets, camera, light and look, so
/// all display modes work on it without a draw of its own.

#include "castlemist/render/riders.h"

#include "castlemist/extract/aim_pose.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "detail/guest.h"

namespace castlemist::render {

namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

/// The riders of a view: one body on the device, drawn once per seat.
struct RiderGuest : GuestModel {
    std::unique_ptr<ex::RiderStage> stage;
    struct Seat {
        Mat4 place;                  // the body's model space to the mount's
        ComPtr<ID3D11Buffer> skinned;   // the game shaders take posed vertices
    };
    std::vector<Seat> seats;
    double seconds = 0.0;
    LARGE_INTEGER last{};
};

namespace {

/// The rider's model in place of the view's.
class RiderScope : public GuestScope {
public:
    explicit RiderScope(RiderGuest& r) : GuestScope(r), r_(r) {}
    void seat(size_t i) { at(&r_.seats[i].place, &r_.stage->riders()[i].pose); }

private:
    RiderGuest& r_;
};

/// Not where the view shows something else than its model as it is.
bool shown() { return g_riders && g_has_model && g_color_by == ColorBy::Off && !g_lod_side_by_side; }

std::vector<gr::PoseBone> host_bones() {
    std::vector<gr::PoseBone> out;
    out.reserve(g_joints.size());
    for (const ModelJoint& j : g_joints) out.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    return out;
}

} // namespace

void set_riders(std::shared_ptr<const ex::RiderScene> scene) {
    g_riders.reset();
    if (!g_dev || !g_has_model || !scene || !scene->body || scene->places.empty()) return;
    auto r = std::make_shared<RiderGuest>();
    if (!load_guest(*r, *scene->body)) return;
    r->stage = std::make_unique<ex::RiderStage>(std::move(scene));
    r->seats.resize(r->stage->scene().places.size());
    for (RiderGuest::Seat& s : r->seats) {
        if (r->g_cpu_verts.empty()) break;
        s.skinned = guest_vertices(*r);
    }
    g_riders = std::move(r);
}

std::shared_ptr<const ex::RiderScene> riders() { return g_riders ? g_riders->stage->shared() : nullptr; }
bool rider_holds_pose() { return shown() && g_riders->stage->missing(); }
bool riders_move_alone() { return shown() && g_riders->stage->moves_alone(); }

void step_riders() {
    if (!shown()) return;
    RiderGuest& r = *g_riders;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (r.last.QuadPart && g_qpc_freq.QuadPart && g_time_pin < 0.0f)
        r.seconds += std::min(0.25, double(now.QuadPart - r.last.QuadPart) / g_qpc_freq.QuadPart) * g_playback_speed;
    r.last = now;

    const std::vector<gr::PoseBone> bones = host_bones();
    std::vector<gr::PoseXform> pose;
    compute_world(pose);
    if (!rig_posed())   // at rest a bone's real axes are the ones it was bound with
        for (size_t i = 0; i < pose.size(); ++i) pose[i] = ex::bind_pose(g_joints[i].invWorld);
    ex::RiderHost host;
    host.bones = &bones;
    host.pose = &pose;
    host.clips = &g_clips;
    host.clip = g_clip_index;
    host.time = g_anim_time;
    host.playing = g_anim_playing;
    host.mix = &g_mix;
    host.seconds = r.seconds;
    r.stage->step(host);
    for (size_t i = 0; i < r.seats.size(); ++i) ex::row_matrix(r.stage->riders()[i].at, r.seats[i].place.m);

    RiderScope scope(r);
    const ex::RiderPlay::At first = r.stage->riders().front().play;
    g_clip_index = first.clip;
    g_anim_time = first.time;
    update_parts();
    update_shapes();   // the face: the first seat's, on all of them
    if (g_mode != RenderMode::GameShader || !g_skin_ok) return;
    for (size_t i = 0; i < r.seats.size(); ++i) {
        if (!r.seats[i].skinned) continue;
        scope.seat(i);
        cpu_skin_into(r.seats[i].skinned.Get());
    }
}

void for_each_rider(const std::function<void(ID3D11Buffer*)>& draw) {
    if (!shown()) return;
    RiderGuest& r = *g_riders;
    RiderScope scope(r);
    for (size_t i = 0; i < r.seats.size(); ++i) {
        scope.seat(i);
        draw(r.seats[i].skinned ? r.seats[i].skinned.Get() : g_vb.Get());
    }
}

} // namespace castlemist::render
