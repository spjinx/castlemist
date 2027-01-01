/// @file
/// @brief The particles and bolts of effect models that play on a stage: each run starts at its
///        own time, moves with whatever carries it and ends (the skill preview's).
/// @ingroup render
///
/// The simulation runs on the stage, not in the model: what an emitter has let go stays where it
/// is, so a flying effect leaves its trail behind.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "castlemist/fxsim/came.h"

struct ModelPreview;

namespace castlemist::render {

/// Which clip of an effect plays, and where in it.
struct StageClip {
    int clip = -1;        ///< into the lengths given
    double seconds = 0;
    bool over = false;    ///< past its end: nothing new comes, what is there runs out
};
/// @p lengths: one clip, or a start, a middle and an end. @p t: clip seconds since the start.
/// @p loop: the clip (or its middle) starts again until @p stop, then the end part plays; without one the round it is in
/// goes on to its end, as in the game. Else all play once.
StageClip stage_clip(const std::vector<double>& lengths, double t, bool loop, double stop = -1);
/// The clip seconds at which that is over; a very large number: never.
double stage_clip_end(const std::vector<double>& lengths, bool loop, double stop = -1);

/// An effect's model and the clips of it that play, ready to run. Never changes.
class StageEffect {
public:
    /// @p clips: into the model's animClips, in the order they play; none = it stands as modelled. Null when the model has no
    /// particles, no bolts and no streaks. @p under_water: some of its particles are only for there, others never. Any thread.
    static std::shared_ptr<const StageEffect> make(std::shared_ptr<const ModelPreview> model, const std::vector<int>& clips, bool under_water = false);
    ~StageEffect();
    struct Impl;
    std::unique_ptr<const Impl> d;

private:
    StageEffect();
};

/// A node of a model's beam that is put on a point of another body (token64 names; fxsim::Lightning::tie).
struct StageTie {
    uint64_t system = 0, node = 0;
    int point = 0;                                  ///< into StageFxDraw::points
};

/// One run of an effect in a frame.
struct StageFxDraw {
    uint64_t run = 0;                               ///< the same number from frame to frame
    std::shared_ptr<const StageEffect> effect;
    double age = 0;                                 ///< seconds since it started
    double speed = 1;                               ///< of its clips
    bool loop = false;                              ///< the clip starts again at its end, until `stop`
    double stop = -1;                               ///< the age at which it is told to stop, -1 = never
    /// Where it is at an age: column-major, model to stage. Also asked for the ages between two frames.
    std::function<std::array<float, 16>(double age)> at;
    bool between = false;                           ///< `at` only knows this frame: on the way there from the last one it is in between
    fxsim::Came came = fxsim::Came::Moving;         ///< how what it hangs on came there
    /// Its far end: points of another body at an age, in the space of the model. Asked for only when something hangs on them.
    std::function<std::vector<std::array<float, 16>>(double age)> points;
    std::vector<StageTie> ties;                     ///< what of a beam hangs there; the same from frame to frame
    int obstacle = -1;                              ///< which of them the model's joint `obstacle` is put on
};

/// A circle or a picture on the ground, under the effects.
struct StageRing {
    std::array<float, 3> at{};                ///< its middle
    float radius = 0;                         ///< of a picture: half its width
    uint32_t picture = 0;                     ///< file id of its picture; 0 = a thin line
    float length = 0;                         ///< half the length of a picture that is not square; 0 = it is
    std::array<float, 4> colour{1, 1, 1, 1};
    float turn = 0;                           ///< radians about the upright axis
    float width = 0;                          ///< of the line, inches; 0 = by the radius
    uint64_t blend = 0;                       ///< its material's render state; 0 = by its alpha
};

/// The textures its particles draw with, by file id.
std::vector<uint32_t> stage_effect_textures(const ModelPreview& model);

/// Seconds an effect's particles, bolts and streaks may need to die out after its clip. Read once from the model.
double stage_effect_tail(const ModelPreview& model);

}  // namespace castlemist::render
