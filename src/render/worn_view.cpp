/// @file
/// @brief The armor that lives, in the model view (castlemist/render/worn_view.h).
///
/// The pieces' own bones are bones of the character's rig: their clips are laid over the body's pose. An effect
/// is a model of its own: its meshes are drawn as a guest's (detail/guest.h), its particles and bolts are run as a
/// stage's (stage_fx_run.h), in the character's space. As the body walks on the spot, what they left behind goes with the
/// ground under it (drift_worn).

#include "castlemist/render/worn_view.h"

#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/seat_pose.h"
#include "castlemist/extract/trail.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/plant_view.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "detail/guest.h"
#include "detail/trail_sprites.h"
#include "stage_fx_run.h"

namespace castlemist::render {

namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

/// What lives on the view's model.
struct WornView {
    ex::WornPlay play;
    ex::WornPoser poser;
    /// An effect's model on the device, one for all that hang the same file in the same dyes.
    struct Body {
        GuestModel model;
        bool drawn = false;   ///< it has meshes
        bool deep = false;    ///< which read the scene's depth
    };
    std::map<std::pair<uint32_t, uint64_t>, std::unique_ptr<Body>> bodies;
    struct Shown {
        size_t effect = 0;                       ///< into the play's effects
        Body* body = nullptr;
        ComPtr<ID3D11Buffer> posed;
        std::shared_ptr<const StageEffect> fx;   ///< null: it has no particles
        std::optional<StageRun> run;
        uint64_t id = 0;                         ///< of the run
        Mat4 place = identity();
        StageClip clip;
        bool on = false;
        float strength = 1;                      ///< ex::Trail::Left::strength
    };
    std::vector<Shown> shown;   ///< by effect; one that is only started by something never shows here
    std::vector<Shown> left;    ///< by run of `trail`
    ex::Trail trail;
    ex::WornBeside beside;
    std::shared_ptr<const ex::WornLive> worn;   ///< the model's own; the play has more
    std::unique_ptr<Body> prints;
    std::shared_ptr<const ex::WornPrints> prints_of;
    std::vector<uint64_t> clips;   ///< the names of the model's clips
    double seconds = 0;            ///< since the last frame
    LARGE_INTEGER last{};
    bool glowing = false;       ///< the glow of a fight is on
    /// Some effect that shows reads the scene's depth: a footprint that is laid on the ground.
    bool deep = false;
};

namespace {

/// The character's matrix while its effects are drawn.
const Mat4* g_ground_for = nullptr;

std::vector<gr::PoseBone> rig_bones() {
    std::vector<gr::PoseBone> out;
    out.reserve(g_joints.size());
    for (const ModelJoint& j : g_joints) out.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    return out;
}

uint64_t body_clip() {
    if (g_mix.on() || g_clip_index < 0 || static_cast<size_t>(g_clip_index) >= g_clips.size()) return 0;
    const size_t i = static_cast<size_t>(g_clip_index);
    if (g_worn && g_worn->clips.size() == g_clips.size() && g_worn->clips[i]) return g_worn->clips[i];
    return castlemist::model::tokenizeBoneName(g_clips[i].name);
}

/// Not where the view shows something else than its model as it is.
bool shown() { return g_worn && g_worn->play.live() && g_has_model && !g_guest_place; }
bool effects_shown() { return shown() && g_show_effects && g_color_by == ColorBy::Off && !g_lod_side_by_side; }

void put_glow() {
    WornView& w = *g_worn;
    if (!w.play.live()) return;
    for (const ex::WornGlow& g : w.play.live()->glows)
        for (const uint32_t i : g.materials) {
            if (i >= g_game_mats.size()) continue;
            GameMatGPU& m = g_game_mats[i];
            GameMaterial edit;
            edit.vsUniforms = m.vsU;
            edit.psUniforms = m.psU;
            edit.vsConsts = std::move(m.vsConsts);
            edit.psConsts = std::move(m.psConsts);
            ex::set_material_uniform(edit, "glow", g_in_combat ? g.fight : g.calm);
            m.vsConsts = std::move(edit.vsConsts);
            m.psConsts = std::move(edit.psConsts);
        }
    w.glowing = g_in_combat;
}

WornView::Body* body_of(WornView& w, const ex::WornEffect& e) {
    std::unique_ptr<WornView::Body>& body = w.bodies[{e.file, e.dyed}];
    if (!body) {
        body = std::make_unique<WornView::Body>();
        if (!e.model->meshes.empty() || e.model->hasEffects()) load_guest(body->model, *e.model);
        body->drawn = body->model.g_vb && body->model.g_ib;
        body->deep = body->drawn && std::any_of(body->model.g_game_mats.begin(), body->model.g_game_mats.end(), [](const GameMatGPU& g) { return g.ok && g.depthSlots; });
        body->model.g_fxSim.reset();   // a run of its own
        if (!body->drawn) {            // no mesh asked for the materials: the sprites do
            GuestScope scope(body->model);
            build_materials(*e.model);
        }
    }
    return body.get();
}

WornView::Shown show_effect(WornView& w, size_t effect) {
    const ex::WornEffect& e = w.play.live()->effects[effect];
    WornView::Shown s;
    s.effect = effect;
    s.body = body_of(w, e);
    s.fx = StageEffect::make(e.model, e.clips);
    if (s.body->drawn) s.posed = guest_vertices(s.body->model);
    return s;
}

/// All that shows now: what is worn, and what a clip brought. What was there before goes on.
void dress(WornView& w) {
    const std::shared_ptr<const ex::WornLive> before = w.play.live(), live = w.beside.with(w.worn);
    std::vector<WornView::Shown> old = std::move(w.shown);
    w.shown.clear();
    w.left.clear();
    w.play.set(live);
    w.trail.set(live);
    w.poser = ex::WornPoser(*live, rig_bones());
    for (size_t i = 0; i < live->effects.size(); ++i) {
        const ex::WornEffect& e = live->effects[i];
        const auto was = std::find_if(old.begin(), old.end(), [&](const WornView::Shown& s) {
            return before && s.body && ex::same_effect(before->effects[s.effect], e) && before->effects[s.effect].model == e.model;
        });
        if (was != old.end()) w.shown.push_back(std::move(*was)), old.erase(was);
        else if (e.by == ex::WornEffect::By::Worn) w.shown.push_back(show_effect(w, i));
        else w.shown.emplace_back();
        w.shown.back().effect = i;
    }
    if (live->prints != w.prints_of) {
        w.prints_of = live->prints;
        w.prints.reset();
        if (w.prints_of) {
            w.prints = std::make_unique<WornView::Body>();
            GuestScope scope(w.prints->model);
            build_materials(*w.prints_of->picture);
        }
    }
}

std::vector<ex::TrailClip> clips_playing() {
    std::vector<ex::TrailClip> out;
    if (g_mix.on()) {
        for (const gr::MixLayer& l : g_mix.layers())
            if (l.clip >= 0 && static_cast<size_t>(l.clip) < g_mix.clips().size() && !l.additive)
                out.push_back({&g_mix.clips()[static_cast<size_t>(l.clip)], l.time, l.weight});
    } else if (g_clip_index >= 0 && static_cast<size_t>(g_clip_index) < g_clips.size() && !g_by_hand.now.on()) {
        out.push_back({&g_clips[static_cast<size_t>(g_clip_index)], g_anim_time, 1});
    }
    return out;
}

/// Puts one run of an effect where it is and brings its particles there.
/// @param drift  how far the ground under it went: its particles stay on the ground
void run_effect(WornView::Shown& s, const ex::WornEffect& e, const gr::PoseXform& at, const StageFxDraw& timing, const std::array<float, 3>& drift) {
    ex::row_matrix(at, s.place.m);
    s.clip = stage_clip(e.lengths, timing.age * e.speed, timing.loop, timing.stop >= 0 ? timing.stop * e.speed : -1);
    if (!s.fx) return;
    if (!s.run || s.id != timing.run) s.run.emplace(s.fx, std::vector<StageTie>{}, timing.run);
    s.id = timing.run;
    StageFxDraw d = timing;
    d.effect = s.fx;
    d.speed = e.speed;
    std::array<float, 16> place;
    std::copy(std::begin(s.place.m), std::end(s.place.m), place.begin());   // the same 16 numbers, column-major
    for (size_t k = 0; k < 3; ++k) place[12 + k] -= drift[k];
    d.at = [place](double) { return place; };
    s.run->set_wind(effects_wind(d.age));
    s.run->go(d);
}

void skin_effect(WornView::Shown& s, const ex::WornEffect& e) {
    if (!s.on || s.clip.over || !s.body || !s.body->drawn || g_mode != RenderMode::GameShader || !s.posed) return;
    GuestScope scope(s.body->model);
    scope.at(&s.place);
    g_clip_index = s.clip.clip >= 0 ? e.clips[static_cast<size_t>(s.clip.clip)] : -1;
    g_anim_time = static_cast<float>(s.clip.seconds);
    update_shapes();
    if (g_skin_ok) cpu_skin_into(s.posed.Get());
}

/// Where every effect is and what of its clip shows, from the pose as drawn.
void place_effects() {
    WornView& w = *g_worn;
    const auto live = w.play.live();
    const std::vector<ex::TrailClip> playing = clips_playing();
    const bool steps = w.trail.any() || std::any_of(playing.begin(), playing.end(), [](const ex::TrailClip& c) { return !c.clip->marks.empty(); });
    if (live->effects.empty() && !(steps && live->prints)) return;
    std::vector<gr::PoseXform> pose;
    compute_world(pose);
    if (!rig_posed())   // at rest a bone's real axes are the ones it was bound with
        for (size_t i = 0; i < pose.size(); ++i) pose[i] = ex::bind_pose(g_joints[i].invWorld);
    for (size_t i = 0; i < w.shown.size(); ++i) {
        const ex::WornEffect& e = live->effects[i];
        const ex::WornPlay::Run& run = w.play.effect(i);
        WornView::Shown& s = w.shown[i];
        s.on = run.on;
        if (!s.on) {
            s.run.reset();
            continue;
        }
        gr::PoseXform at;
        if (const int b = w.poser.bone_of(i); b >= 0 && static_cast<size_t>(b) < pose.size()) at = pose[static_cast<size_t>(b)];
        for (float& v : at.lin) v *= e.scale;
        StageFxDraw d;
        d.run = run.id;
        d.age = run.age;
        d.loop = !e.once();
        d.stop = run.stop;
        d.between = true;
        d.came = g_came;
        run_effect(s, e, at, d, {});
    }
    // What was left behind.
    const std::vector<gr::PoseBone> rig = rig_bones();
    ex::Trail::Now now;
    now.seconds = std::exchange(w.seconds, 0.0);
    now.playing = &playing;
    now.body_clip = body_clip();
    now.rig = &rig;
    now.pose = &pose;
    now.slope = ground();
    now.ground = ex::step_ground();
    w.trail.step(now);
    std::vector<WornView::Shown> left;
    for (const ex::Trail::Left& l : w.trail.left()) {
        const auto was = std::find_if(w.left.begin(), w.left.end(), [&](const WornView::Shown& s) { return s.body && s.id == l.id; });
        left.push_back(was != w.left.end() ? std::move(*was) : show_effect(w, l.effect));
        WornView::Shown& s = left.back();
        s.effect = l.effect;
        s.on = true;
        s.strength = l.strength;
        StageFxDraw d;
        d.run = l.id;
        d.age = l.age;
        d.loop = l.loop;
        d.stop = l.stop;
        run_effect(s, live->effects[l.effect], l.at, d, w.trail.travelled());
        s.id = l.id;
    }
    w.left = std::move(left);
    for (std::vector<WornView::Shown>* all : {&w.shown, &w.left})
        for (WornView::Shown& s : *all) {
            skin_effect(s, live->effects[s.effect]);
            w.deep = w.deep || (s.on && s.body && s.body->deep);
        }
}

} // namespace

void drop_worn_model() {
    if (!g_worn) return;
    g_worn->shown.clear();
    g_worn->left.clear();
    g_worn->prints.reset();
    g_worn->prints_of.reset();
    g_worn->bodies.clear();
    g_worn->poser = {};
    g_worn->trail.forget_clips();
    g_worn->last.QuadPart = 0;
}

void set_worn(const ModelPreview& model) {
    if (!model.live || !g_dev) {
        g_worn.reset();
        return;
    }
    const std::shared_ptr<WornView> w = g_worn ? g_worn : std::make_shared<WornView>();
    drop_worn_model();
    w->worn = model.live;
    w->clips = model.animClipTokens;
    w->beside.follow(model.live->more, 0, false);
    dress(*w);
    g_worn = w;
    put_glow();
    w->play.step(0, 0, body_clip(), g_in_combat);
}

bool worn_moves_bones() { return shown() && g_worn->poser.any() && !g_by_hand.now.on(); }
bool worn_moving() { return shown() && (g_worn->play.moving() || g_worn->trail.any() || (g_worn->glowing != g_in_combat)); }

void pose_worn(std::vector<gr::PoseXform>& pose) {
    if (worn_moves_bones()) g_worn->poser.apply(g_worn->play, rig_bones(), pose);
}

void step_worn() {
    if (!shown()) return;
    WornView& w = *g_worn;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double seconds = 0;
    if (w.last.QuadPart && g_qpc_freq.QuadPart && g_time_pin < 0.0f)
        seconds = std::min(0.25, double(now.QuadPart - w.last.QuadPart) / double(g_qpc_freq.QuadPart)) * g_playback_speed;
    w.last = now;
    w.seconds += seconds;
    const std::vector<ex::TrailClip> playing = clips_playing();
    if (w.beside.follow(w.worn->more, body_clip(), std::any_of(playing.begin(), playing.end(), [](const ex::TrailClip& c) { return !c.clip->marks.empty(); })))
        dress(w);
    const bool held = g_clip_index >= 0 && !g_anim_playing;   // a clip that is stopped: the armor stands with it
    w.play.step(seconds, held ? 0.0 : seconds, body_clip(), g_in_combat);
    if (w.glowing != g_in_combat) put_glow();
    if (g_show_skeleton && w.poser.any()) rebuild_skel_lines();
}

void drift_worn(float x, float y) {
    if (!g_worn) return;
    for (WornView::Shown& s : g_worn->shown)
        if (s.run) s.run->drift({x, y, 0.0f});
}

void place_worn() {
    g_guest_soft = false;
    if (!effects_shown()) return;
    g_worn->deep = false;
    place_effects();
    g_guest_soft = g_worn->deep;   // one camera for the character and them
}

bool ground_shown(float out[4]) {
    std::fill_n(out, 4, 0.0f);
    if (!g_ground_for) return false;
    return ground_in_depth(ground(), *g_ground_for, out);
}

void for_each_worn(const std::function<void(ID3D11Buffer*)>& draw) {
    if (!effects_shown()) return;
    WornView& w = *g_worn;
    const auto live = w.play.live();
    // They see the ground the character stands on, though nobody draws it.
    Vec3 eye; Mat4 view, proj;
    main_camera(eye, view, proj);
    const Mat4 body = mul(model_matrix(), mul(view, proj));
    g_ground_for = w.deep ? &body : nullptr;
    struct Done {
        ~Done() {
            g_ground_for = nullptr;
            g_guest_strength = 1;
            const float bf[4] = {};
            g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
        }
    } done;
    for (std::vector<WornView::Shown>* all : {&w.shown, &w.left})
        for (WornView::Shown& s : *all) {
            if (!s.on || s.clip.over || !s.body || !s.body->drawn || s.effect >= live->effects.size()) continue;
            GuestScope scope(s.body->model);
            scope.at(&s.place);
            g_clip_index = s.clip.clip >= 0 ? live->effects[s.effect].clips[static_cast<size_t>(s.clip.clip)] : -1;
            g_anim_time = static_cast<float>(s.clip.seconds);
            update_parts();
            g_guest_strength = s.strength;
            draw(s.posed ? s.posed.Get() : g_vb.Get());
        }
}

bool worn_has_sprites() {
    if (!effects_shown()) return false;
    const auto has = [](const std::vector<WornView::Shown>& all) {
        return std::any_of(all.begin(), all.end(), [](const WornView::Shown& s) { return s.on && s.run && s.run->live() > 0; });
    };
    return has(g_worn->shown) || g_worn->trail.any();
}

void draw_worn_sprites(const Mat4& mvp) {
    if (!worn_has_sprites()) return;
    // The camera's axes in the character's space (render_particles).
    const Vec3 right{g_rot.m[0], g_rot.m[4], g_rot.m[8]}, up{g_rot.m[1], g_rot.m[5], g_rot.m[9]};
    const Vec3 to_eye{-g_rot.m[2], -g_rot.m[6], -g_rot.m[10]};
    WornView& w = *g_worn;
    if (w.prints) {   // on the ground, so under all the rest
        const SpriteSet prints = print_sprites(w.trail.prints());
        GuestScope scope(w.prints->model);
        draw_sprites(prints, mvp, true);
    }
    const std::array<float, 3>& drift = w.trail.travelled();
    Mat4 moved = identity();
    for (int k = 0; k < 3; ++k) moved.m[12 + k] = drift[static_cast<size_t>(k)];
    moved = mul(moved, mvp);
    for (std::vector<WornView::Shown>* all : {&w.shown, &w.left})
        for (WornView::Shown& s : *all) {
            if (!s.on || !s.run || !s.body || s.run->live() == 0) continue;
            SpriteSet sprites = s.run->sprites(right, up, to_eye, g_fxIntensity);
            if (all == &w.left) hide_below_ground(sprites, ground(), drift);
            weaken(sprites, s.strength);
            GuestScope scope(s.body->model);
            draw_sprites(sprites, all == &w.left ? moved : mvp, true);
        }
}

void set_in_combat(bool on) { g_in_combat = on; }
bool in_combat() { return g_in_combat; }
bool has_combat_look() { return shown() && g_worn->play.live()->fights(); }

void advance_worn(double seconds) {
    if (!shown() || !(seconds > 0)) return;
    WornView& w = *g_worn;
    // In small steps: an effect ends and another begins on its way.
    constexpr double kStep = 1.0 / 30;
    for (double left = seconds; left > 1e-9; left -= kStep) {
        const double dt = std::min(kStep, left);
        w.play.step(dt, dt, body_clip(), g_in_combat);
    }
    w.seconds += seconds;
    if (w.glowing != g_in_combat) put_glow();
}

} // namespace castlemist::render
