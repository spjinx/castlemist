/// @file
/// @brief The streaks of a model (MODL streakData): the band of light behind a blade, laid as the client lays it.
/// @ingroup fxsim

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/fxsim/lightning.h"
#include "castlemist/native/granny_pose.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace castlemist::fxsim {

/// @brief The streaks of one model. A streak leaves a row of points behind, one for each of its anchors, every
///        few units its anchors move; the rows fade out and the band between them is what is seen.
///        docs/research/gw2-particle-system.md, "Streaks in full". It runs in the space the model moves through, so a
///        moving model leaves its streak where it was.
class Streaks {
public:
    static constexpr size_t kMaxRows = 512;       ///< of one streak (castlemist's limit)

    Streaks() = default;
    /// @brief A streak without a material or with fewer than two anchors is left out.
    explicit Streaks(const ModelPreview& model);

    bool empty() const { return runs_.empty(); }
    /// @brief The bones as a clip poses them now, by joint, through the model's place @p at (column-major).
    void set_joints(const std::vector<castlemist::granny::PoseXform>& world, const std::array<float, 16>& at);
    /// @brief Which bones are hidden (by token). A streak on one stops; an anchor on one leaves no light.
    void set_hidden(const std::function<bool(uint64_t bone)>& hidden);
    void step(float dt);
    /// @brief What lies there goes by @p by, in the space it runs in: the ground passes under a body that moves in
    ///        place (Sim::drift).
    void drift(fx::Vec3 by);

    /// @brief How many quads ribbons() makes now.
    size_t segments() const;
    /// @brief Every streak as quads (six corners: a b c, a c d), one call of @p out for a streak: its material and
    ///        corners. @p toEye: the way to the eye.
    void ribbons(fx::Vec3 toEye, const std::function<void(uint32_t material, const std::vector<BoltCorner>&)>& out) const;

private:
    struct Point {
        fx::Vec3 pos, vel;
        float life = 0;            ///< seconds left
        bool shown = true;
    };
    struct Row {
        std::vector<Point> points;  ///< by anchor
        float u = 0, laid = 0;      ///< the picture's place, and how far the anchors had come then
        bool first = false;         ///< not joined to the row before it
    };
    struct Run {
        StreakCPU s;
        std::vector<StreakAnchorCPU> anchors;
        std::vector<fx::Vec3> now, last, before;   ///< the anchors' places: now, a step ago, two steps ago
        std::vector<bool> shown;
        std::vector<Row> rows;      ///< the oldest first
        bool placed = false;        ///< `last` is known
        bool hidden = false;        ///< its own bone
        bool running = false;       ///< a band is being laid
        float left = 0;             ///< travel since the last row
        float travelled = 0, u = 0;
    };
    Row row_at(const Run& r, float back, float travel, float dt) const;
    std::vector<Run> runs_;
    float scale_ = 1;
};

}  // namespace castlemist::fxsim
