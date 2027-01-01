/// @file
/// @brief MapWalker: a body on foot over the collision of a map. How fast it goes is
///        castlemist/world/mover.h; this says what is under it, in its way and over it.
/// @ingroup world
///
/// The body is an upright capsule. Its sizes, what carries it, what it steps on and what is too
/// steep are the game's (docs/research/gw2-engine-legs-and-collision.md, chapter 1). Left out:
/// moving platforms, sliding ice and the edge of the map. Told of the map's water it swims there.
/// Places are in map space, up = -z.

#pragma once

#include "castlemist/world/mover.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"

#include <cstdint>
#include <vector>

namespace castlemist::world {

/// Fixed in the program for a body without a creature entry (0x1411f1600): a player of any race.
struct BodySize {
    float radius = 24.0f;
    float step = 24.0f;      ///< the highest step it walks up
    float height = 70.0f;
    float gap = 1.6f;        ///< how far it stays from everything, also the ground
};

struct WalkResult {
    bool grounded = false;
    bool recovered = false;  ///< fell where no ground is; it stands where it last stood
    bool gaveUp = false;     ///< the same, but there is no such place either
    float landed = 0;        ///< it landed, falling this fast (inches a second)
    bool splashed = false;   ///< it fell into water
    bool wall = false;       ///< a steep side was in its way
    float side[3] = {0, 0, 0};   ///< where that side faces: x, y, up
};

/// One step of kFootStep of something that works out its own speed: a mount, a glider.
struct Push {
    float way[3] = {0, 0, 0};     ///< x, y, up
    float speed[3] = {0, 0, 0};   ///< at the end of the step; the walker takes off what a wall stops
    bool grounded = false;        ///< runs on the ground: the way follows it, also down
    bool afloat = false;          ///< water, air or wings hold it: over no ground it is not lost
};

class MapWalker {
public:
    explicit MapWalker(const CollisionIndex* index, BodySize size = {});

    /// Stands on the first ground below @p at: in a cave on its floor. A little under a ground it stands on that
    /// one, and with nothing below on the highest there. False when there is none at all.
    bool stand(const float at[3]);
    /// Hangs in the air with its feet at @p at.
    void hang(const float at[3]);
    /// With the next step, if it stands then or stood a moment ago.
    void jump() { jump_ = true; }
    /// @p seconds pass; they are cut into steps of kFootStep.
    WalkResult step(const FootInput& in, double seconds);
    /// Exactly one step of kFootStep, for who counts the time itself.
    WalkResult once(const FootInput& in);
    WalkResult push(const Push& p);

    /// The map's water; null = none. It must live as long as this.
    void water(const WaterBody* water) { water_ = water; }
    /// The map's box, map-space x and y: the feet stay one square of the ground inside it, as the game holds them.
    void border(const float lo[2], const float hi[2]);
    /// It swims: nothing but water holds it.
    bool swims() const { return swims_; }
    /// How far the feet are under the water's surface; less than 0 over it, far less without water.
    float depth() const;
    /// Moves the feet straight to @p at (x, y, up) when the body has room there.
    bool put(const float at[3]);
    /// How far it can be lifted, up to @p most, until something is over it.
    float headroom(float most);
    /// Up from the ground (or the water) under the feet to the feet; kFar when there is none.
    float height() const;
    static constexpr float kFar = 1e8f;

    /// Where the feet are now, between the last two steps. Where a camera goes is not its matter.
    void feet(float out[3]) const { feet(out, clock_.part()); }
    /// The same, @p part of the last step on, 0..1.
    void feet(float out[3], float part) const;
    /// Something carries it: ground of at most 50 degrees.
    bool grounded() const { return !air_ && supported_; }
    const FootMover& mover() const { return mover_; }

private:
    struct Touch {
        float deep = 0;                      // how far it is in, with the gap
        float normal[3] = {0, 0, 0}, at[3] = {0, 0, 0};
        uint32_t triangle = 0;
    };
    void gather(const float from[3], const float to[3], float more);
    void corners(uint32_t triangle, float v[9]) const;
    Touch touch(const float at[3], uint32_t triangle) const;
    Touch deepest(const float at[3]) const;
    bool low(uint32_t triangle, const float at[3]) const;
    float over(const Touch& t, const float at[3]) const;
    bool lift();
    void settle();
    void loosen();
    bool clear(const float to[3]) const;
    bool ground_under() const;
    bool under_the_world() const;
    void lost(WalkResult& result);
    void go(const float way[3], const FootInput& in);
    void carried();
    void one(const FootInput& in, WalkResult& result);
    void swim(const FootInput& in);
    void sweep(const FootInput& in);
    bool set_down(float most);
    void rest(WalkResult& result, float falls, bool afloat);

    const CollisionIndex* index_;
    BodySize size_;
    FootMover mover_;
    StepClock clock_{kFootStep};
    float at_[3] = {0, 0, 0}, before_[3] = {0, 0, 0};   // the feet now and a step ago; the third is up
    float normal_[3] = {0, 0, 1};
    float safe_[3] = {0, 0, 0};
    bool air_ = true, supported_ = false, climbs_ = false, jump_ = false, hasSafe_ = false;
    int without_ = 0;                        // steps nothing carried it
    float lost_ = 0;                         // seconds over no ground at all
    const WaterBody* water_ = nullptr;
    float lo_[2] = {-kFar, -kFar}, hi_[2] = {kFar, kFar};   // the border
    bool swims_ = false, sinks_ = false;     // sinks_: it fell in and is still on its way up
    bool wall_ = false;
    float side_[3] = {0, 0, 0};
    std::vector<uint32_t> found_;
    std::vector<Touch> touches_;
};

}  // namespace castlemist::world
