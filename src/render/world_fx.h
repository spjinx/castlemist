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
/// draw with the particles. The models' lights are world_lights.h's; streaks and emitted meshes are not drawn here.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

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
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/render/world_view.h"
#include "detail/math.h"
#include "detail/particle_sprites.h"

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
};

/// @brief Which kinds of placement are drawn now.
struct FxKinds {
    bool props = true, plants = true, loosePlants = true;
    float plantScale = 1;              ///< on FxPlace::fadeAway
};

/// @brief How much may be shown.
struct FxLimits {
    size_t places = 64;                ///< placements at once
    size_t particles = 6000;           ///< live particles drawn at once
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

/// @brief The placements to show from @p eye, nearest first: in reach, not past @p farDist, their sphere in the
///        frustum @p planes, and no more than @p limits (a placement whose particles would pass the particle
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

/// @brief Adds @p bolts to @p out as sprites are drawn, facing @p toEye (both in model space). @p gain: as build_sprites'.
void append_bolts(const fxsim::Lightning& bolts, fx::Vec3 toEye, const std::function<float(uint32_t)>& gain, SpriteSet& out);

/// @brief Adds @p s to @p out through @p world, its alpha times @p fade.
void append_sprites(const SpriteSet& s, const Mat4& world, float fade, std::vector<PartVtx>& out);

/// @brief The map-space direction @p v (unit) in the model space of @p world, unit: for sprites that face a camera.
///        Exact for a matrix that turns and scales evenly.
Vec3 fx_to_model(const Vec3& v, const Mat4& world);

// ---- the drawing ----

inline constexpr int kFxVariants = 3;

/// @brief How a cloud's material draws.
struct FxMaterial {
    uint32_t texture = 0;              ///< fileId, 0: the soft disc
    float gain = 1;                    ///< build_sprites
    bool straight = false;             ///< its blend multiplies by the alpha itself
    bool hasRenderState = false;
    uint64_t renderState = 0;
};

/// @brief One running copy of a model's particles and bolts.
struct FxRun {
    std::optional<fxsim::Sim> sim;     ///< none without particles
    fxsim::Lightning bolts;
    size_t live() const { return (sim ? sim->frame().particles.size() : 0) + bolts.segments(); }
    void step(float dt) {
        if (sim) sim->step(dt);
        bolts.step(dt);
    }
};

/// @brief A sphere in model space.
struct FxSphere {
    float centre[3] = {0, 0, 0};
    float radius = 0;
};

/// @brief A model's effects while it plays one clip: a run of its own whose bones the clip moves, shows and hides.
class FxMotion {
public:
    FxMotion(const ModelPreview& model, size_t clip, uint64_t sequence);
    FxMotion(const FxMotion&) = delete;   // rig_ points into joints_
    FxMotion& operator=(const FxMotion&) = delete;
    /// @brief Puts the bones where the clip has them at @p seconds of the view's clock (it loops).
    void pose(double seconds);

    const uint64_t sequence;           ///< PropInstance::animSequence
    FxRun run;
    FxSphere sphere;

private:
    std::vector<ModelJoint> joints_;
    std::vector<uint64_t> tokens_;     ///< by joint
    std::vector<castlemist::granny::PoseBone> rig_;
    castlemist::granny::Anim clip_;
    std::unordered_map<std::string, int> tracks_;
    castlemist::extract::ClipVisTracks shown_;
    std::vector<int> emitterBones_;
    std::vector<castlemist::granny::PoseXform> world_;
};

struct PreparedEffects {
    std::vector<FxRun> runs;           ///< of the resting model: up to kFxVariants, run in; empty when nothing shows
    FxSphere sphere;                   ///< of the resting model's effects over the run in
    std::vector<std::unique_ptr<FxMotion>> motions;   ///< by clip
    std::vector<FxMaterial> materials; ///< as ModelPreview::materials
    std::vector<EffectLightCPU> lights; ///< its lights that are on, in model space (world_lights.h draws them)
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
    void add(uint32_t m, std::shared_ptr<PreparedEffects> fx, const std::vector<FxAt>& placements);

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
    };
    const Stats& stats() const { return stats_; }
    /// @brief The shown sphere of the placement nearest @p from whose model is scene model @p model (-1: any). False without one.
    bool nearest(const float from[3], int model, float centre[3], float& radius) const;

private:
    bool create(ID3D11Device* dev);
    ID3D11BlendState* blend_of(ID3D11Device* dev, const FxMaterial* m);

    bool on_ = false;
    FxLimits limits_;
    Stats stats_;
    std::map<uint32_t, std::shared_ptr<PreparedEffects>> live_;
    std::vector<FxPlace> places_;
    FxRun& run_of(size_t place);
    std::vector<uint32_t> variant_;    ///< by place: which run of its model, the motions after the resting ones
    std::vector<PartVtx> vtx_;
    double clock_ = -1;

    // Direct3D, made at the first draw.
    ID3D11Device* made_ = nullptr;     ///< the device they are of
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_, psStraight_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, vb_;
    size_t vbCap_ = 0;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> disc_;
    std::map<uint64_t, Microsoft::WRL::ComPtr<ID3D11BlendState>> blends_;   ///< by render state
};

} // namespace castlemist::render
