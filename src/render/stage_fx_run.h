/// @file
/// @brief Runs and draws the effects of a stage (castlemist/render/stage_fx.h).
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <map>
#include <memory>
#include <vector>

#include "castlemist/fxsim/streak.h"
#include "castlemist/render/stage_fx.h"
#include "castlemist/render/world_view.h"
#include "sprite_painter.h"
#include "world_fx.h"

namespace castlemist::render {

/// One effect that runs: its simulation on the stage.
class StageRun {
public:
    /// @p id: StageFxDraw::run. Each has dice of its own, and the same ones whenever it starts again.
    explicit StageRun(std::shared_ptr<const StageEffect> effect, const std::vector<StageTie>& ties = {}, uint64_t id = 1);
    /// Brings it to @p d's age: on from where it is, or from the start when that lies before.
    void go(const StageFxDraw& d);
    /// The wind on the stage from the next go() on, as long as it is fast (fxsim::Sim::set_wind).
    void set_wind(fx::Vec3 wind) { wind_ = wind; }
    double age() const { return age_; }
    size_t live() const;
    const StageEffect& effect() const { return *effect_; }
    /// What it has left behind goes along with a ground that passes (fxsim::Sim::drift), by the next go().
    void drift(const Vec3& by) { passed_.x += by.x, passed_.y += by.y, passed_.z += by.z; }
    /// Its sprites on the stage, facing the camera.
    /// @p intensity: a sprite's share of the light (build_sprites).
    SpriteSet sprites(const Vec3& right, const Vec3& up, const Vec3& to_eye, float intensity = kIntensity) const;

    /// Nearly all, as in the game. Its background is dark here too.
    static constexpr float kIntensity = 0.9f;

private:
    void start(const std::vector<StageTie>& ties);
    /// @p on: seconds since the last pose. @p part: of the way from `from_` to where @p d has it.
    fxsim::Came pose(const StageFxDraw& d, double age, double on, float part);
    void pass(float part);   ///< that part of `passed_`

    std::shared_ptr<const StageEffect> effect_;
    std::optional<fxsim::Sim> sim_;
    fxsim::Lightning bolts_;
    fxsim::Streaks streaks_;   ///< on the stage, as the particles
    std::array<float, 16> bolts_at_{};
    std::vector<castlemist::granny::PoseXform> world_;
    std::map<int, float> weak_;   ///< by material: SpriteLaw::weak as the clip has it now
    double age_ = -1;
    fx::Vec3 wind_;
    uint32_t luck_ = 1;
    fxsim::ClipWay way_;                      ///< of its own clip
    std::optional<std::array<float, 16>> from_;   ///< where the last go() left it (StageFxDraw::between)
    Vec3 passed_{0, 0, 0};
};

/// The triangles of a circle on the ground.
void stage_ring_sprites(const StageRing& ring, std::vector<PartVtx>& out);

class StageFx {
public:
    /// What the next picture shows. A run that is left out is over.
    void show(const std::vector<StageFxDraw>& runs, const std::vector<StageRing>& rings = {});
    /// The wind on the stage from the next show() on, as long as it is fast; none at first.
    void set_wind(fx::Vec3 wind) { wind_ = wind; }
    bool any() const { return !runs_.empty() || !rings_.empty(); }
    size_t particles() const;
    /// Draws them over the picture as it is. @return the draw calls.
    int draw(const SpritePainter::Target& target, const WorldCamera& camera);
    /// The device is gone.
    void reset() { painter_.reset(); }

private:
    std::map<uint64_t, StageRun> runs_;
    std::vector<StageRing> rings_;
    fx::Vec3 wind_;
    SpritePainter painter_;
};

}  // namespace castlemist::render
