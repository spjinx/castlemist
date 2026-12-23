/// @file
/// @brief The reference particle sim over a model's baked effects
///        (docs/superpowers/specs/2026-10-28-reference-sim-design.md).
/// @ingroup fxsim

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/fx/fx_math.h"
#include "castlemist/fxsim/stats.h"

#include <functional>
#include <string>
#include <vector>

namespace castlemist::fxsim {

/// @brief One emitter as the sim runs it: the stored emitter, its cloud, where it sits.
struct EmitterIn {
    ParticleEmitterCPU e;
    int cloud = -1;      ///< Index into SimInput::clouds; -1 = in no cloud.
    bool hidden = false; ///< Its bone is hidden (make_input, Bones::AtRest): it spawns nothing.
    /// Its cloud's material only bends the picture behind it (ModelMaterialCPU::sceneDistortion):
    /// no view draws its particles. The sim runs them all the same; moving() leaves them out.
    bool undrawn = false;
    uint64_t bone = 0;   ///< That bone (its own, else its cloud's; token64), 0 without one.
    fx::Vec3 origin;     ///< Bind-pose position: the emitter's bone, else its cloud's, else 0.
    /// The same joint's bind-pose rotation and scale: a row-major 3x3, model = joint * local.
    /// Identity without a joint, or when the joint's matrix is not finite.
    float joint[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    /// How much joint x the emitter's own transform scales lengths: the geometric mean of the
    /// three axis lengths (1 without either, or when it is not finite; 0 for a flat matrix).
    /// Sprite sizes take it unless file flags 0x4 is set.
    float jointScale = 1;
};

/// @brief Everything the sim reads, taken from a ModelPreview once.
struct SimInput {
    std::vector<ParticleCloudCPU> clouds;
    std::vector<EmitterIn> emitters;     ///< In cloud order, each cloud's emitterIndices in turn.
    std::vector<std::string> warnings;   ///< Indices that pointed nowhere, and the like.
    bool restClip = false;               ///< Bones::AtRest found a zeropose clip and took its visibility.
};

/// @brief Which bones make_input takes as visible.
enum class Bones {
    AllVisible,   ///< every bone, as if no clip existed (the exports' _fxstats.json)
    AtRest        ///< as the model's "zeropose" clip (else "zeropose04") sets them at its first frame
};

/// @brief The sim input of @p model. A cloud's emitter index past the emitter list is
///        skipped with a warning; a bone index past the joint list means the model origin.
///        Joints are taken in the bind pose (no clip is played). With Bones::AtRest an
///        emitter whose bone (else its cloud's) the rest clip hides is marked hidden and
///        spawns nothing: the dust of 84108 shows only while a clip shows its bones. This
///        is the reading of the keys the Unity importer uses (visible at the start, each
///        key toggles, so a key at 0 means hidden).
SimInput make_input(const ModelPreview& model, Bones bones = Bones::AllVisible);

/// @brief EmitterIn::jointScale for emitter @p e on a joint whose 3x3 is @p joint (row-major,
///        model = joint * local): the geometric mean of the three axis lengths of joint x the
///        emitter's transform. 1 when it is not finite, 0 for a flat matrix.
float joint_scale(const float joint[9], const ParticleEmitterCPU& e);

/// @brief For each emitter of @p in, which of @p boneCount bones it sits on: the first whose
///        name (@p boneName(i), may be null) has the emitter's token (EmitterIn::bone), else -1.
///        A view makes this once per model and then feeds Sim::set_joint from its pose.
std::vector<int> emitter_bones(const SimInput& in, size_t boneCount, const std::function<const char*(size_t)>& boneName);

/// @brief Live particles per sim; spawns past it are counted in Sim::dropped(). The client caps
///        a cloud instance at 0x4000 and logs "Cloud particle count ... exceeds maximum"
///        (FUN_140ac9530).
constexpr size_t kMaxParticles = 0x4000;
/// @brief Spawn groups one emitter may run in one step (a guard for degenerate periods).
constexpr size_t kMaxGroupsPerStep = 4096;

/// @brief One live particle (GW2 model space: Z up, inches).
struct Particle {
    uint16_t emitter = 0;   ///< Index into SimInput::emitters.
    fx::Vec3 pos, vel;
    fx::Vec3 accel;                         ///< The emitter's sampled acceleration + the cloud's.
    float age = 0, life = 1;
    // drawn at spawn
    float begin[4] = {1, 1, 1, 1}, end[4] = {1, 1, 1, 1};
    float size0[2] = {1, 1}, growth[2] = {0, 0};
    float rotation0 = 0, spin = 0;          ///< Radians, radians per second.
    // after each step
    float colour[4] = {1, 1, 1, 1};         ///< RGBA, alpha with the opacity curve applied.
    float size[2] = {1, 1};                 ///< Half-sizes (GW2 sizes are half-sizes).
    float rotation = 0;
    int frame = 0;                          ///< Flipbook frame (0 without a flipbook).
    float uv[4] = {0, 0, 1, 1};             ///< u0, v0, u1, v1 inside texCoordRect.
};

/// @brief The sim's state after a step.
struct Frame {
    float time = 0;
    std::vector<Particle> particles;   ///< Oldest first.
};

/// @brief The reference sim. Deterministic: the same input, seed and steps give the same frames.
class Sim {
public:
    /// @p collectStats false keeps no history (the app runs the sim for hours; only the CLI and
    ///  the browser read stats).
    Sim(SimInput in, uint32_t seed, bool collectStats = true);
    /// @brief Advances @p dt seconds; dt <= 0 does nothing.
    void step(float dt);
    /// @brief Emitter @p ei's bone was hidden or shown (a clip's visibility keys). Hidden, it spawns
    ///        nothing more and its live particles run out; shown again, a burst emitter
    ///        (emitterFlags 0x8) fires once more, as in the Unity importer.
    void set_hidden(size_t ei, bool hidden) {
        if (ei >= in_.emitters.size() || in_.emitters[ei].hidden == hidden) return;
        in_.emitters[ei].hidden = hidden;
        if (!hidden) burstFired_[ei] = false;
    }
    /// @brief Emitter @p ei's bone as a clip poses it now, in model space: where it is and its
    ///        3x3 (row-major, model = linear * local), in place of the bind pose make_input
    ///        took. From the next step() on, what the emitter spawns starts there, turned and
    ///        scaled by it (sizes too, as make_input scales them). Live particles stay where
    ///        they are, except an emitter's with file flags 0x4: those are kept in the bone's
    ///        space (the client draws them through the cloud matrix) and the joint is applied
    ///        when the frame is built, so they move with it and come back whole after a bone
    ///        scaled to nothing.
    ///        A value that is not finite is left as it was. input() keeps the bind pose.
    void set_joint(size_t ei, fx::Vec3 origin, const float linear[9]);
    /// @brief Every emitter back on its bind-pose joint, as make_input placed it (no clip).
    void reset_joints();
    /// @brief Where emitter @p ei spawns now (EmitterIn::origin until set_joint moves it).
    fx::Vec3 origin(size_t ei) const { return ei < joints_.size() ? joints_[ei].origin : fx::Vec3{}; }
    /// @brief Whether step() can still change the picture: something lives, or an emitter for which
    ///        @p shown (its EmitterIn::bone) is true will spawn. A burst that has fired will not.
    ///        Emitters no view draws (EmitterIn::undrawn) do not count.
    template <class Shown> bool moving(Shown shown) const {
        for (const Particle& p : frame_.particles)
            if (!in_.emitters[p.emitter].undrawn) return true;
        for (size_t i = 0; i < in_.emitters.size(); ++i) {
            const EmitterIn& in = in_.emitters[i];
            if (in.undrawn || !shown(in.bone)) continue;
            if (in.e.emitterFlags & 0x8) {
                if (in.hidden || !burstFired_[i]) return true;
            } else if (in.e.spawnPeriod > 0 && in.e.spawnProbability > 0) {
                return true;
            }
        }
        return false;
    }
    const Frame& frame() const { return frame_; }
    const SimInput& input() const { return in_; }   ///< as given: the bind pose, whatever set_joint did
    size_t dropped() const { return dropped_; }
    /// @brief The run so far (percentiles and means computed on each call).
    const Stats& stats() const;
    /// @brief The pieces of client behaviour not yet read, run as approximations.
    std::vector<std::string> approximations() const;

private:
    void spawn(size_t ei);
    void spawn_group(size_t ei);           ///< one group, capped at kMaxParticles (the rest counted as dropped)
    void appearance(Particle& p) const;   ///< colour, size, rotation, frame from age
    /// An emitter's joint now: EmitterIn's origin, joint and jointScale, which set_joint replaces.
    struct Joint {
        fx::Vec3 origin;
        float lin[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        float scale = 1;
    };
    /// What takes a flag 0x4 emitter's particles from home_, where they are simulated, to
    /// where its joint is now: p' = to + m * (p - from).
    struct Carry {
        bool on = false;
        float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        fx::Vec3 from, to;
    };
    void set_carry(size_t ei);
    void carry_local();   ///< end of a step: frame_ shows flag 0x4 particles through their joint
    SimInput in_;
    std::vector<Joint> joints_;       ///< per emitter
    /// Per emitter: the bind pose; for a flag 0x4 emitter on a bone flat at rest, its place with no turn or scale.
    std::vector<Joint> home_;
    std::vector<Carry> carry_;        ///< per emitter with file flags 0x4 whose joint is off home_
    std::vector<Particle> held_;      ///< the simulated particles while frame_ shows carried ones
    bool carried_ = false;            ///< frame_.particles is the carried copy; held_ is the state
    std::vector<fx::Rng> rng_;
    std::vector<float> acc_;
    std::vector<bool> burstFired_;   ///< emitterFlags 0x8 emitters that have fired
    Frame frame_;
    size_t dropped_ = 0;
    bool collect_ = true;
    // stats: counters kept per step, finished in stats()
    struct Acc {
        std::vector<float> dist;            ///< Reservoir sample of distances from the emitter.
        size_t seen = 0;                    ///< distances offered to the reservoir
        double speedSum = 0; size_t speedN = 0;
        double alpha[5] = {}, size[5] = {}; size_t n[5] = {};
    };
    std::vector<Acc> acc2_;
    fx::Rng statsRng_{0x5eed5u};
    mutable Stats stats_;
};

/// @brief Puts @p sim at time @p t by re-running from 0 at the fixed step @p dt
///        (`round(t / dt)` steps; t < 0 is 0). Exact, because the sim is deterministic.
void seek(Sim& sim, const SimInput& in, uint32_t seed, float dt, float t, bool collectStats = true);

}  // namespace castlemist::fxsim
