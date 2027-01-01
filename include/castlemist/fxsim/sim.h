/// @file
/// @brief The reference particle sim over a model's baked effects
///        (docs/superpowers/specs/2026-10-28-reference-sim-design.md).
/// @ingroup fxsim

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/fx/fx_math.h"
#include "castlemist/fxsim/came.h"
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
    /// How large joint x the emitter's own transform makes its sprites: the length of that matrix's first row, as the
    /// client takes it (1 without either, or when it is not finite). Not with file flags 0x4, not for emitted meshes.
    float jointScale = 1;
};

/// @brief Everything the sim reads, taken from a ModelPreview once.
struct SimInput {
    std::vector<ParticleCloudCPU> clouds;
    std::vector<EmitterIn> emitters;     ///< In cloud order, each cloud's emitterIndices in turn.
    std::vector<std::string> warnings;   ///< Indices that pointed nowhere, and the like.
    bool restClip = false;               ///< Bones::AtRest found a zeropose clip and took its visibility.
};

/// @brief Whether an emitter with file flags @p emitterFlags works at the hour @p day (the day weight: 1 by day,
///        0 at night, between them at dusk and dawn). 0x400 alone: not at night. 0x800 alone: only at night, so not
///        at dusk either: the client compares with exactly 0 (0x140acc3f0). Both or neither: always.
constexpr bool emits_at(uint32_t emitterFlags, float day) {
    const uint32_t hours = emitterFlags & 0xC00;
    return hours == 0x400 ? day != 0.0f : hours == 0x800 ? day == 0.0f : true;
}

/// @brief Whether an emitter works there: 0x40 only over the water's surface, 0x80 only under it (the bubbles of a blow
///        under water, which nearly every weapon streak has).
constexpr bool emits_in(uint32_t emitterFlags, bool under_water) { return !(emitterFlags & (under_water ? 0x40 : 0x80)); }

/// The emitterFlags that let an emitter make more or fewer particles (spawn_factor).
constexpr uint32_t kWindFed = 0x2;    ///< with the wind there
constexpr uint32_t kSpeedFed = 0x4;   ///< with its own speed in the world

/// @brief How many times its own rate an emitter works at @p speed (units a second): from spawnWindEmit[0] at
///        spawnWindSpeed[0] to spawnWindEmit[1] at spawnWindSpeed[1], and held beyond both. Two equal speeds are a step:
///        the second number above them, else the first. 0: it makes nothing. Read in the client (0x140ac9f10, 0x140acf340).
/// @param speed the emitter's own, the wind's, or with both flags the two added
float spawn_factor(const ParticleEmitterCPU& e, float speed);

// The file flags that say how the wind works on an emitter's living particles.
constexpr uint32_t kLevelWind = 0x40;     ///< it does not lift or lower them
constexpr uint32_t kAgesInWind = 0x2000;  ///< they age faster in it, by one plus its speed / 1000

/// @brief Whether the wind changes anything about @p e: how many come, where they go or how long they last.
inline bool goes_by_wind(const ParticleEmitterCPU& e) {
    return (e.emitterFlags & kWindFed) || e.windInfluence != 0 || (e.flags & kAgesInWind);
}

/// @brief What the wind adds to a particle's acceleration: @p force along the wind, less what the wind's unit direction has
///        along the particle's own way (one unit a second squared at most, and nothing for one that stands). It is a
///        push, not a speed to reach: only drag and age end it. A wind too weak to outdo that part gives none.
///        Read in the client (0x140acb250).
/// @param way   where the wind blows to, of length 1 (longer or shorter in a stretched space, as the client has it)
/// @param force the wind's speed times the emitter's share of it, `windInfluence` / 255
fx::Vec3 wind_pull(fx::Vec3 way, float force, fx::Vec3 vel);

/// @brief What a burst's chance (`spawnProbability` below 100) does.
enum class Luck {
    Sure,       ///< nothing: it always fires, as the exports and their numbers have it
    Dice,       ///< as in the game: thrown once each time its bone shows
    UntilSeen   ///< the same, but thrown again while the run has not shown anything and nothing else will: for previews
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
///        model = joint * local): the length of the first row of joint x the emitter's transform
///        (read in the client, 0x140ac9f10). 1 when it is not finite.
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

/// @brief The flipbook frame a sprite of @p e shows @p age seconds after its birth: the frames
///        run at the file's rate, round and round, from @p first. A rate of 0 keeps one frame.
int sprite_frame(const ParticleEmitterCPU& e, float age, int first);
/// @brief Where frame @p frame of @p e is on its picture: u0, v0, u1, v1, v from the TOP. The file's
///        texCoordRect counts v from the bottom; the client turns it round when it loads
///        the emitter, and the flipbook's rows then count from the top of the rect.
void sprite_cell(const ParticleEmitterCPU& e, int frame, float uv[4]);

/// @brief One live particle (GW2 model space: up is -Z, inches).
struct Particle {
    uint16_t emitter = 0;   ///< Index into SimInput::emitters.
    fx::Vec3 pos, vel;
    fx::Vec3 accel;                         ///< The emitter's sampled acceleration + the cloud's.
    float age = 0, life = 1;                ///< Seconds; the wind can make them pass faster (kAgesInWind).
    float grown = 0;                        ///< Seconds since its birth, whatever the wind: what its size grows by.
    // drawn at spawn
    float begin[4] = {1, 1, 1, 1}, end[4] = {1, 1, 1, 1};
    float size0[2] = {1, 1}, growth[2] = {0, 0};
    float rotation0 = 0, spin = 0;          ///< Radians, radians per second.
    // after each step
    float colour[4] = {1, 1, 1, 1};         ///< RGBA, alpha with the opacity curve applied.
    float size[2] = {1, 1};                 ///< Half-sizes (GW2 sizes are half-sizes).
    float rotation = 0;
    int firstFrame = 0;                     ///< File flag 0x800: the flipbook frame it starts at, drawn at spawn.
    int frame = 0;                          ///< Flipbook frame (0 without a flipbook).
    float uv[4] = {0, 0, 1, 1};             ///< u0, v0, u1, v1 on the picture, v0 at the top (sprite_cell).
    /// Its way so far, and its speed now, from a push of 1 unit/s at birth and from a pull of 1 unit/s2 since: with the
    /// cloud's velocity and acceleration, the cloud's part of its motion (Sim::turned).
    float pushed = 0, pushSpeed = 1, pulled = 0, pullSpeed = 0;
    /// Only in a run that placements share (Sim::set_shared): how far the wind has carried it and how fast it does, along
    /// the axes of the world. `pos` and `vel` are without it.
    fx::Vec3 blown, blownSpeed;
};

/// @brief Tells how a clip's playhead came to where it is. One for each clip that plays.
class ClipWay {
public:
    /// @param clip     any number that names the clip
    /// @param seconds  its playhead now
    /// @param on       the clip seconds that went by since the last call; 0 when it stands
    Came at(int64_t clip, double seconds, double on);
    void reset() { known_ = false; }

private:
    int64_t clip_ = 0;
    double seconds_ = 0;
    bool known_ = false;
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
    /// @param came how the joints came to where set_joint() has them now
    /// @param over the seconds in which they did, on the clock of @p dt, where the step is shorter (a view that does not
    ///        catch up after a long frame); 0: @p dt
    void step(float dt, Came came = Came::Moving, float over = 0);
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
    /// @brief The ground passes under a body that moves in place: what lives goes along with it by @p by (model
    ///        space). Not what is kept in its bone's space (file flags 0x4). The next step counts it as the body's own way.
    void drift(fx::Vec3 by);
    /// @brief The wind where the model stands: where it blows to, as long as it is fast, gust and all (units a second; 0:
    ///        still air). Along the axes this run takes for the world's: a view that does not turn the joints gives it in
    ///        model space; with set_shared it is the real one. From the first call on, emitters with kWindFed and
    ///        kSpeedFed work as fast as the wind and their own speed make them, and it carries the particles of those with
    ///        `windInfluence`. Without one they keep the rate in the file and nothing blows, as the exports and their
    ///        numbers have it.
    void set_wind(fx::Vec3 wind);
    /// @brief Several placements that stand turned differently show this run. Its wind is then along the axes of the world,
    ///        and what it does is kept apart (Particle::blown) until turned() puts it into each placement's own space: it
    ///        blows the same way for all of them. Off by one unit a second squared at most, where a placement is turned.
    void set_shared(bool on) { shared_ = on; }
    /// @brief Nothing has been blown anywhere (set_shared): the wind was switched off.
    void calm();
    /// @brief How far the wind has carried what lives (set_shared), as a box along the axes of the world. It holds 0.
    struct Blown {
        fx::Vec3 lo, hi;
        bool any() const { return lo.x < 0 || lo.y < 0 || lo.z < 0 || hi.x > 0 || hi.y > 0 || hi.z > 0; }
    };
    const Blown& blown() const { return blown_; }
    /// @brief How large the model stands: its emitters' own speed is that many times the one in this run (kSpeedFed).
    void set_size(float times) { size_ = times > 0 && times <= 1e6f ? times : 1.0f; }
    /// @brief What the chance of its bursts does; @p seed: any number, for dice of their own.
    void set_luck(Luck how, uint32_t seed = 1);
    /// @brief What was set of the wind, the filling, the size and the luck, as in @p from; its dice from their start.
    void take_air(const Sim& from);
    /// @brief The model stands on its own and no clip moves it. Would every emitter of it that shows be silent, those that
    ///        wait for wind or speed work at the rate in the file: a preview is not left empty.
    void set_filled(bool on) { filled_ = on; }
    /// @brief Whether set_filled had to step in at the last step.
    bool filled() const { return filling_; }
    /// @brief How many times its own rate emitter @p ei worked at the last step.
    float rate(size_t ei) const { return ei < rate_.size() ? rate_[ei] : 1.0f; }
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
            if (!(rate_[i] > 0) && !(in.e.emitterFlags & kWindFed)) continue;   // it stands, and waits for its own speed
            if ((in.e.emitterFlags & 0x8) && luck_ != Luck::Sure && !(in.e.spawnProbability > 0)) continue;   // it never fires
            if (in.e.emitterFlags & 0x8) {
                if (in.hidden || !burstFired_[i]) return true;
            } else if (in.e.spawnPeriod > 0 && in.e.spawnProbability > 0) {
                return true;
            }
        }
        return false;
    }
    const Frame& frame() const { return frame_; }
    /// @brief What a placement adds to its cloud's push and pull of an emitter's particles, to their size, and where it has
    ///        what the wind carried.
    struct Turned {
        fx::Vec3 push, pull;
        float size = 1;   ///< times the particle's size, both in the model's own lengths
        bool on = false, blows = false;
        float blow[9] = {};   ///< Particle::blown to the model's space, row-major
        fx::Vec3 pos(const Particle& p) const { return more(p.pos, p.pushed, p.pulled, p.blown); }        ///< where it has @p p
        fx::Vec3 vel(const Particle& p) const { return more(p.vel, p.pushSpeed, p.pullSpeed, p.blownSpeed); }
        fx::Vec3 more(fx::Vec3 v, float a, float b, fx::Vec3 w) const {
            if (on) v = {v.x + push.x * a + pull.x * b, v.y + push.y * a + pull.y * b, v.z + push.z * a + pull.z * b};
            if (blows)
                v = {v.x + blow[0] * w.x + blow[1] * w.y + blow[2] * w.z, v.y + blow[3] * w.x + blow[4] * w.y + blow[5] * w.z,
                     v.z + blow[6] * w.x + blow[7] * w.y + blow[8] * w.z};
            return v;
        }
    };
    /// @brief By emitter, how frame()'s particles differ where the model stands turned or stretched by @p world (row-major
    ///        3x3, map = world * model), for a run that several placements share. A cloud pulls along the axes of the
    ///        world, so in the model's own space it pulls each of them another way; all else is the same. The run itself
    ///        takes model space for the world: right for a view that puts the joints where they are in the world
    ///        (set_joint). For a bone that a clip turns, the pull is taken by the bone's turn now, not at the particle's birth.
    ///        Its size goes by one row of the emitter's matrix, so a turn changes it where that is stretched unevenly.
    ///        With set_shared it also brings in what the wind has done, for a placement that is not turned too.
    /// @return empty when nothing differs: a turn about the axis the cloud pulls along, no uneven stretch, nothing blown.
    std::vector<Turned> turned(const float world[9]) const;
    const SimInput& input() const { return in_; }   ///< as given: the bind pose, whatever set_joint did
    size_t dropped() const { return dropped_; }
    /// @brief The run so far (percentiles and means computed on each call).
    const Stats& stats() const;
    /// @brief The pieces of client behaviour not yet read, run as approximations.
    std::vector<std::string> approximations() const;

private:
    void spawn(size_t ei, fx::Vec3 speed);   ///< @p speed: what it gets of the emitter's own, in the world
    void spawn_group(size_t ei);           ///< one group, capped at kMaxParticles (the rest counted as dropped)
    void feed();                          ///< rate_, from the wind and the speeds follow() took
    void blow();                          ///< gusts_, from the wind and the joints
    bool lucky(size_t ei);                ///< burst @p ei fires by its chance
    void throw_again();                   ///< Luck::UntilSeen: the bursts that missed, when nothing shows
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
    /// An emitter whose own speed matters: it gives its particles a share of it (`velocityInherit`), or has kSpeedFed.
    struct Mover {
        size_t emitter = 0;
        fx::Vec3 was, speed, measured;   ///< where it was; the speed it gives a share of; the last one measured
        bool known = false;              ///< `was` holds
    };
    void follow(Came came, float over);   ///< the movers' speeds, before what a step spawns
    fx::Vec3 place(size_t ei) const;      ///< where emitter @p ei is: its joint and its own transform
    std::vector<Mover> movers_;
    std::vector<int> mover_;              ///< per emitter: its place in movers_, or -1
    fx::Vec3 passed_;                     ///< the ground's way (drift) since the movers were last measured
    float since_ = 0;                     ///< and the seconds
    /// The cloud of emitter @p ei when it moves the emitter's particles, else null.
    const ParticleCloudCPU* pulling(size_t ei) const;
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
    std::vector<float> rate_;        ///< per emitter: spawn_factor at the last step
    /// What the wind does to an emitter's particles in this step.
    struct Gust {
        float force = 0;             ///< 0: nothing
        fx::Vec3 way;
        /// File flags 0x4: `way` is in the emitter's space, which these lead into from home_'s and back.
        bool local = false, back = false;
        float in[9] = {}, out[9] = {};
    };
    std::vector<Gust> gusts_;        ///< by emitter; empty when none has windInfluence
    fx::Vec3 way_;                   ///< the wind's direction, of length 1
    float wind_ = 0;                 ///< and its speed
    float size_ = 1;
    bool shared_ = false;
    Blown blown_;
    Luck luck_ = Luck::Sure;
    uint32_t luckSeed_ = 1;
    fx::Rng dice_{1};                ///< for the bursts' chance alone
    std::vector<bool> missed_;       ///< bursts that did not fire when it was their turn
    bool seen_ = false;              ///< something that is drawn has come
    bool live_ = false;              ///< a view has set the wind
    bool filled_ = false, filling_ = false;
    bool fed_ = false;               ///< an emitter has kWindFed or kSpeedFed
    bool alive_ = false;             ///< one that shows has worked by itself: nothing to fill any more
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
///        (`round(t / dt)` steps; t < 0 is 0), in the wind and with the luck it has now. Exact, because the sim is
///        deterministic.
void seek(Sim& sim, const SimInput& in, uint32_t seed, float dt, float t, bool collectStats = true);

}  // namespace castlemist::fxsim
