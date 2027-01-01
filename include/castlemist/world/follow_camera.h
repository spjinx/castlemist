/// @file
/// @brief FollowCamera: the camera behind a body that walks, rides, swims or glides over a map.
/// @ingroup world
///
/// The recipe and nearly all numbers are the game's (docs/research/gw2-engine-cameras.md, chapter 2
/// and 4); what is ours is marked so in src/world/follow_camera.cpp. No window and no picture: the body
/// and a look direction go in, the place of the eye comes out. The look itself is never turned here.
/// Places are in map space, up = -z.

#pragma once

#include "castlemist/world/travel.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"

namespace castlemist::world {

/// How far a ball of @p radius goes from @p from to @p to until something is in its way, 0..1; 1: all the way.
/// What it touches already where it starts stops it only when it comes nearer to that.
float sweep_ball(const CollisionIndex& index, const float from[3], const float to[3], float radius);

/// How far the camera of one way to travel can go, and how high it looks.
struct FollowRange {
    float nearest = 100, farthest = 600;
    float click = 83.333f;        ///< one click of the wheel
    float pitch = 72;             ///< degrees up and down it can look
};
FollowRange follow_range(Ride ride);

/// What it follows.
struct FollowBody {
    Ride ride = Ride::Foot;
    float feet[3] = {0, 0, 0};
    float height = 0;             ///< of the feet over the ground; MapWalker::height()
    float landed = 0;             ///< it landed just now, falling this fast; WalkResult::landed
    bool moved = false;           ///< it is somewhere else now, not on the way there: no glide to it
};

class FollowCamera {
public:
    /// @p index and @p water (null = none) must live as long as this.
    explicit FollowCamera(const CollisionIndex* index, const WaterBody* water = nullptr);
    /// The next step() starts anew: at once where it belongs, or going there from @p distance away.
    void start(float distance = -1) { started_ = false, from_ = distance; }

    /// @p clicks of the wheel, more than 0 comes nearer. One click past the nearest is first person.
    void wheel(float clicks);
    /// Straight to @p distance: under the nearest it is first person.
    void set_distance(float distance);
    /// The distance the user wants; kFirstPerson in first person.
    float wanted() const { return first_ ? kFirstPerson : wanted_; }
    bool first_person() const { return first_; }

    /// @p seconds pass. @p forward: where the user looks, a unit vector.
    void step(const FollowBody& body, const float forward[3], double seconds);

    const float* eye() const { return eye_; }
    const float* look_at() const { return look_; }
    /// From the eye to the point it looks at, now.
    float distance() const { return now_; }
    /// How much of the body is to be seen, 0..1: none from the shortest distance on.
    float body_shows() const;

    static constexpr float kFirstPerson = 5.0f;
    static constexpr float kBall = 22.0f;   ///< the ball that must have room round the eye

private:
    void water_side(float point[3], const float beside[3], bool in) const;

    const CollisionIndex* index_;
    const WaterBody* water_;
    Ride ride_ = Ride::Foot;
    float wanted_ = 350.0f;
    bool first_ = false, started_ = false;
    float from_ = -1;               // where the next start begins; below 0: where it belongs
    float eased_ = 350.0f;          // the distance without walls, on its way to the wanted one
    float part_ = 1;                // how much of it the walls leave
    float now_ = 350.0f;            // both together
    float push_ = 0, sink_ = 0;     // what the water moves the eye and the point down
    float look_[3] = {0, 0, 0}, eye_[3] = {0, 0, 0};
    float dip_ = 0, dipAge_ = 0;
};

}  // namespace castlemist::world
