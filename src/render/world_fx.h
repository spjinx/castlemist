/// @file
/// @brief The particles of a map's props in WorldView (fires, smoke, waterfalls, dust): which placements
///        near the camera show theirs, and drawing them in the model view's look (particles.cpp).
///
/// One simulation runs per model, up to kFxVariants of them with their own dice so a row of torches does
/// not flicker in step; every placement shows one of them through its own matrix. Only placements in range
/// and in view count, the nearest first, up to a number of placements and of particles. A simulation nobody
/// shows stands still. Models are readied (their simulation run in, their size measured) off the UI thread
/// (prepare_world_effects), and only once the window has Effects on: off, there is nothing here to pay for.
///
/// A prop that plays a clip carries its effects along: every placement of a model and clip is at the same moment
/// of it (WorldView), so they share one simulation, posed with it. Lightning and beams (fxsim/lightning.h) run and
/// draw with the particles. An emitter of one time of day (fxsim::emits_at) runs always but shows only at its hour, so a
/// click on Day or Night is right at once. So does one that belongs only over the water or only under it (fxsim::emits_in), by where
/// the placement has it. The models' lights are world_lights.h's; emitted meshes are not drawn here. Streaks need a clip
/// that moves their anchors.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/fxsim/lightning.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/fxsim/streak.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/render/world_view.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/map_wind.h"
#include "castlemist/world/water_body.h"
#include "detail/math.h"
#include "detail/particle_sprites.h"
#include "sprite_painter.h"
#include "world_lights.h"

namespace castlemist::render {

class TextureCache;

// ---- which placements (pure) ----

/// @brief One placement of a model with particles.
struct FxPlace {
    uint32_t model = 0;                ///< index into the scene's models
    Mat4 world = identity();           ///< row-vector, model to map
    float centre[3] = {0, 0, 0};       ///< the particles' sphere in map space
    float radius = 0;
    enum class On : uint8_t { Prop, Plant, LoosePlant } on = On::Prop;   ///< LoosePlant: one without collision
    float fadeAway = 0;                ///< a plant's: where it is gone itself, at foliage scale 1 (0: nowhere)
    bool asleep = false;               ///< nothing of it shows at this hour: never picked
    std::vector<bool> off;             ///< by emitter: it is on the wrong side of the water; empty: none is
    /// It is turned so that its particles go another way or have another size than in the run it shares, or the wind carries
    /// them (fxsim::Sim::turned).
    bool pulled = false;
    float drift[3] = {0, 0, 0};        ///< where the wind has the middle of the sphere now, from `centre`
    float spread = 0;                  ///< and how much wider the sphere is for it
};

/// @brief A map's wind as the simulations take it.
inline fx::Vec3 wind_vector(const castlemist::world::WindNow& w) {
    return {w.dir[0] * w.force(), w.dir[1] * w.force(), w.dir[2] * w.force()};
}

/// @brief Which kinds of placement are drawn now.
struct FxKinds {
    bool props = true, plants = true, loosePlants = true;
    float plantScale = 1;              ///< on FxPlace::fadeAway
};

/// @brief How much may be shown.
struct FxLimits {
    size_t places = 64;                ///< placements at once
    size_t particles = 9000;           ///< live particles drawn at once
    float fill = 12;                    ///< how many times over the sprites may cover the screen: what the GPU pays for
    /// A placement shows up to this many times its radius away, held to the two distances (map units).
    float reachPerRadius = 60, reachMin = 2500, reachMax = 15000;
};

/// @brief How far away the particles of a sphere of @p radius are shown.
float fx_reach(float radius, const FxLimits& limits);

/// @brief A placement that is shown.
struct FxPick {
    uint32_t place = 0;                ///< index into the places
    float distance = 0;                ///< camera to centre
    float fade = 1;                    ///< 1, falling to 0 over the last fifth of its reach and of the limits
};

/// @brief The placements to show from @p eye, nearest first: in reach, not past @p farDist, their sphere (where the wind has
///        it) in the frustum @p planes, and no more than @p limits (a placement whose particles would pass the particle
///        limit is left out; a smaller one behind it may still fit). The farthest of a full list are faint, so one
///        that no longer fits does not blink out. The nearest is always shown, whatever it needs.
/// @param liveOf by index into @p places: its live particles now.
std::vector<FxPick> pick_effects(const std::vector<FxPlace>& places, const float eye[3], const float planes[6][4],
                                 float farDist, const std::vector<uint32_t>& liveOf, const FxLimits& limits = {},
                                 const FxKinds& kinds = {});

/// @brief Roughly how many times over sprites @p s, placed by @p world, cover the screen of a camera at @p eye that looks
///        along @p fwd: @p height the screen's at distance 1, @p aspect its width / height. One sprite counts for a
///        screen at most.
float fx_fill(const SpriteSet& s, const Mat4& world, const float eye[3], const Vec3& fwd, float height, float aspect);

/// @brief Adds @p bolts to @p out as sprites are drawn, facing @p toEye (both in model space). @p ink: as build_sprites'.
void append_bolts(const fxsim::Lightning& bolts, fx::Vec3 toEye, const std::function<SpriteInk(uint32_t)>& ink, SpriteSet& out);

/// @brief The same for @p streaks, in the space they run in.
void append_streaks(const fxsim::Streaks& streaks, fx::Vec3 toEye, const std::function<SpriteInk(uint32_t)>& ink, SpriteSet& out);

/// @brief Adds @p s to @p out through @p world, its alpha times @p fade.
void append_sprites(const SpriteSet& s, const Mat4& world, float fade, std::vector<PartVtx>& out);

/// @brief The map-space direction @p v (unit) in the model space of @p world, unit: for sprites that face a camera.
///        Exact for a matrix that turns and scales evenly.
Vec3 fx_to_model(const Vec3& v, const Mat4& world);

// ---- the drawing ----

inline constexpr int kFxVariants = 3;

/// @brief The materials of @p model as its particles draw with them, by material.
std::vector<FxMaterial> fx_materials(const ModelPreview& model);

/// @brief One running copy of a model's particles and bolts.
struct FxRun {
    std::optional<fxsim::Sim> sim;     ///< none without particles
    fxsim::Lightning bolts;
    fxsim::Streaks streaks;            ///< in model space; only of a run that a clip moves
    bool byHour = false;               ///< some of its emitters work only by day or only at night
    fxsim::Came came = fxsim::Came::Moving;   ///< how a clip brought its bones to where they are, for the next step
    float over = 0;                    ///< and in how many seconds
    bool empty() const { return !sim && bolts.empty() && streaks.empty(); }
    /// By emitter, whether it shows at day weight @p day but for those @p off (FxPlace::off); empty: all do.
    std::vector<bool> emitters_at(float day, const std::vector<bool>& off = {}) const;
    /// Whether anything of it can show then.
    bool shows_at(float day, const std::vector<bool>& off = {}) const;
    size_t live(float day, const std::vector<bool>& off = {}) const;   ///< the particles, bolts and streaks that show then
    /// By emitter, whether it is on the wrong side of the water of @p water at @p world (its place at rest); empty: none is.
    std::vector<bool> misplaced(const Mat4& world, const castlemist::world::WaterBody& water) const;
    /// @p wind: where it blows to on the map, as long as it is fast (units a second).
    void step(float dt, fx::Vec3 wind = {}) {
        if (sim) sim->set_wind(wind), sim->step(dt, came, over);
        bolts.step(dt);
        streaks.step(dt);
    }
};

/// @brief A sphere in model space.
struct FxSphere {
    float centre[3] = {0, 0, 0};
    float radius = 0;
};

/// @brief A model's effects while it plays: a run of its own whose bones the clips move, show and hide.
class FxMotion {
public:
    FxMotion(const ModelPreview& model, const castlemist::world::PropPlay& play, uint64_t sequence);
    FxMotion(const FxMotion&) = delete;   // rig_ points into joints_
    FxMotion& operator=(const FxMotion&) = delete;
    /// @brief Puts the bones where the clips have them at @p seconds of the view's clock.
    void pose(double seconds);
    /// @brief Plays from the start, at @p seconds of the view's clock: a decoration was switched. What happens
    ///        once throws its particles anew.
    void restart(double seconds);

    const uint64_t sequence;           ///< PropInstance::animSequence
    uint32_t starts = 0;               ///< how often restart() threw its dice anew
    FxRun run;
    FxSphere sphere;

private:
    std::vector<ModelJoint> joints_;
    std::vector<uint64_t> tokens_;     ///< by joint
    std::vector<castlemist::granny::PoseBone> rig_;
    struct Clip {
        castlemist::granny::Anim anim;
        std::unordered_map<std::string, int> tracks;
        castlemist::extract::ClipVisTracks shown;
    };
    std::vector<Clip> clips_;                ///< by place in play_, whose clips are 0, 1, 2
    std::vector<float> durations_;
    castlemist::world::PropPlay play_;
    std::vector<int> emitterBones_;
    std::vector<castlemist::granny::PoseXform> world_;
    fxsim::ClipWay way_;
    double last_ = 0;                        ///< the clock at the last pose
};

struct PreparedEffects {
    std::vector<FxRun> runs;           ///< of the resting model: up to kFxVariants, run in; empty when nothing shows
    FxSphere sphere;                   ///< of the resting model's effects over the run in
    std::vector<std::unique_ptr<FxMotion>> motions;   ///< by clip
    std::vector<FxMaterial> materials; ///< as ModelPreview::materials
    std::vector<PropLight> lights;     ///< its lights that are on, in model space (world_lights.h draws them)
    /// By the clip a prop plays, where that changes them (LightRun), and by the name of a decoration's state: the lights
    /// that are on in it.
    std::map<uint64_t, std::vector<PropLight>> clipLights;
    const std::vector<PropLight>& lights_at(uint64_t sequence) const {
        const auto it = clipLights.find(sequence);
        return it == clipLights.end() ? lights : it->second;
    }
};

/// @brief One placement for WorldFx::add.
struct FxAt {
    Mat4 world = identity();
    uint64_t sequence = 0;             ///< the clip it plays, 0: none
    FxPlace::On on = FxPlace::On::Prop;
    float fadeAway = 0;
};

class WorldFx {
public:
    /// Forgets every model and the device's objects (a new world, perhaps on a new device).
    void reset();
    /// @brief Gives the scene's model @p m and where it is placed. Again for the same model: replaced.
    /// @param water where the map has water; null: nowhere.
    void add(uint32_t m, std::shared_ptr<PreparedEffects> fx, const std::vector<FxAt>& placements,
             const castlemist::world::WaterBody* water = nullptr);
    /// @brief Model @p m's effects of clip @p sequence begin now, at @p clock. All its placements in it share them.
    void restart(uint32_t m, uint64_t sequence, double clock);

    void set_on(bool on) { on_ = on; }
    bool on() const { return on_; }
    void set_limits(const FxLimits& l) { limits_ = l; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const TextureCache* textures = nullptr;
        ID3D11SamplerState* sampler = nullptr;
        ID3D11DepthStencilState* depth = nullptr;   ///< tested, not written
        ID3D11RasterizerState* raster = nullptr;
        const WorldCamera* cam = nullptr;
        Mat4 viewProj = identity();
        const float (*planes)[4] = nullptr;
        float aspect = 1;                           ///< the surface's width / height
        double clock = 0;                           ///< WorldView::set_time: the simulations run with it
        float fogStart = 0, fogEnd = 0;             ///< the frame's fog ramp: particles go with it
        float day = 1;                              ///< the day weight: 1 by day, 0 at night, between them at dusk
        fx::Vec3 wind;                              ///< the map's in this picture, gust and all (units a second)
        bool still = false;                         ///< the wind is switched off: nothing has been blown anywhere
        FxKinds kinds;
    };
    /// @brief Steps and draws what is shown over the frame as it is. @return the draw calls.
    int draw(const Frame& f);

    /// Whether the last frame showed anything (it moves while the clock runs).
    bool showing() const { return on_ && stats_.places > 0; }
    int models() const { return static_cast<int>(live_.size()); }
    struct Stats {
        int emitters = 0;     ///< placements with particles on the map
        int places = 0;       ///< shown in the last frame
        int particles = 0;    ///< drawn in the last frame
        float fill = 0;       ///< fx_fill of what was drawn in the last frame
        float ms = 0;         ///< CPU ms of the last frame's step, pick and draw
        float mcycles = 0;    ///< and the thread's millions of cycles for it
    };
    const Stats& stats() const { return stats_; }
    /// @brief The shown sphere of the placement nearest @p from whose model is scene model @p model (-1: any). False without one.
    bool nearest(const float from[3], int model, float centre[3], float& radius) const;

private:
    bool on_ = false;
    FxLimits limits_;
    Stats stats_;
    std::map<uint32_t, std::shared_ptr<PreparedEffects>> live_;
    std::vector<FxPlace> places_;
    FxRun& run_of(size_t place);
    std::vector<uint32_t> variant_;    ///< by place: which run of its model, the motions after the resting ones
    std::vector<PartVtx> vtx_;
    double clock_ = -1;
    SpritePainter painter_;
};

} // namespace castlemist::render
