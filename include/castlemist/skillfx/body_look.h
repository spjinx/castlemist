#pragma once
/// @file
/// @brief The effects of a skill that have no model of their own: a glow on a body and a shake of the camera, as
///        plain numbers over time. docs/research/gw2-engine-effects.md, "Material change" and "Full screen, shake, push".
/// @ingroup skillfx

#include <array>
#include <cstdint>

namespace castlemist::skillfx {

/// How a glow changes the lit color of a body.
enum class GlowWay : uint8_t { Add = 0, Blend = 1, Twice = 3 };   ///< the game's numbers; Twice: the color times the glow's times two

/// A glow or a flash on a body (effect kind 5).
struct BodyGlow {
    GlowWay way = GlowWay::Add;
    std::array<float, 4> color{1, 1, 1, 1};
    uint32_t in_ms = 0, out_ms = 0;
    float from = 1, to = 0;       ///< how much is missing at its begin and when it is all there
    uint32_t priority = 0;        ///< of two on one body the higher one shows
    bool weapons = false;         ///< what the body holds takes part
};
/// 0..1 @p age seconds after its start; it is told to stop at @p stop (below 0 = never).
float glow_strength(const BodyGlow& glow, double age, double stop);
/// The color to mix in at that strength, ready for the way it mixes: added, laid over by its alpha, or times two.
std::array<float, 4> glow_color(const BodyGlow& glow, float strength);

/// A shake of the camera: a rattle (effect kind 8), or one push that swings back (kind 9).
struct CameraShake {
    bool push = false;
    bool everybody = false;       ///< a rattle: for all who are near, not only for the one who does it
    float reach = 0;              ///< inches from the player; nothing beyond
    // The rattle.
    float peak = 0, level = 0;    ///< its strength at the most, and while it holds
    uint32_t rise_ms = 0, fall_ms = 0, hold_ms = 0, out_ms = 0;
    // The push.
    float speed = 0;              ///< it starts with, inches a second
    float damping = 0, stiffness = 0;
    std::array<float, 2> way{};   ///< to the side and up
    bool any_way = false, weaker = false;   ///< a random direction; less with the distance
};
/// The strength of a rattle, told to stop at @p stop (below 0: after its hold).
float rattle_strength(const CameraShake& shake, double age, double stop = -1);
/// Seconds until a push is over: it moves less than an inch and slowly.
double push_length(const CameraShake& shake);
/// How far a rattle of that strength (of all that go on, added) puts the eye to the side and up, inches: another way in
/// each 60th of a second. It counts for the farthest camera, as in the game: nearer it is less (shake_share()).
std::array<float, 2> rattle_offset(float strength, double seconds);
/// How far a push puts it, @p away from where it plays. @p seed: which one it is, for the dice.
std::array<float, 2> push_offset(const CameraShake& shake, double age, float away, uint32_t seed);
/// What of a rattle a camera shows that is @p distance from what it looks at.
float shake_share(float distance);
/// All the shakes that go on, as one camera shows them.
struct ShakeSum {
    /// One that started @p age seconds ago and plays @p far_off from the player; @p seed and @p stop as above.
    void add(const CameraShake& shake, double age, float far_off, uint32_t seed = 0, double stop = -1);
    /// How far they put the eye to the side and up, inches, for a camera @p away from what it looks at.
    std::array<float, 2> at(double seconds, float away) const;

private:
    float rattle_ = 0;
    std::array<float, 2> push_{};
};

}  // namespace castlemist::skillfx
