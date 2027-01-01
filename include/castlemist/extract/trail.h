/// @file
/// @brief What a character leaves behind: the dust and the prints of its steps, a weapon's own footprints, the splash of
///        a hand, and the effects an emote starts.
/// @ingroup extract
///
/// A clip has marks: at which part of it a foot comes down or goes up (granny::Anim::marks). A foot that comes down plays
/// the weapon's own footprint, else the dust of the ground; one that goes up leaves the print of its race on soft ground.
/// docs/research/gw2-engine-character-effects.md, parts 2 and 3.
///
/// A viewer's character walks on the spot, so its ground moves: what was left goes with it. How fast and which way is read
/// from the clip itself, from how a foot moves while it is down.
///
/// Pure: no clock, no renderer. Both 3D views step it once a frame, after they posed the character.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include "castlemist/extract/foot_pose.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/granny_pose.hpp"

namespace castlemist::extract {

/// The grounds a step does something on; all others do nothing.
enum class StepGround : uint8_t { Other, Dirt, Grass, Mud, Sand, Snow, Water, Wading };
/// By the game's short word ("drt", "snd", ...).
StepGround step_ground_of(std::string_view word);
/// It keeps a footprint.
bool keeps_prints(StepGround ground);

/// The ground under every character on show: the one chosen for its steps' sounds. Dirt at first.
void set_step_ground(std::string_view word);
StepGround step_ground();

/// A clip that plays, and how much it counts.
struct TrailClip {
    const castlemist::granny::Anim* clip = nullptr;
    float time = 0, weight = 1;
};

/// A character that goes over a map: what it leaves lies in the map's space (up is -Z) and stays there.
struct TrailMap {
    castlemist::granny::PoseXform at;     ///< from the character's space to the map's
    /// The ground at a place on the map: GroundAt::height is over the map's z = 0, its normal in the map's space.
    std::function<GroundAt(const std::array<float, 3>& place)> ground;
    float water = 0;                      ///< the z of the water it stands in, for StepGround::Water
};

/// How fast the ground goes by under a clip, in the character's space, units a second of the clip: as its feet move while
/// they are down, with the speed the clip says it has. Zero for a clip that has none.
std::array<float, 3> ground_velocity(const castlemist::granny::Anim& clip, const std::vector<castlemist::granny::PoseBone>& rig);

class Trail {
public:
    /// An effect that was started and runs to its end.
    struct Left {
        uint64_t id = 0;
        size_t effect = 0;                    ///< into WornLive::effects
        double age = 0;
        bool loop = false;                    ///< its clip starts again until `stop`; else it plays once
        double stop = -1;                     ///< the age at which it is told to stop, -1: not yet
        bool fades = false;                   ///< told so by the end of its emote, it is gone after half a second
        float strength = 1;                   ///< and until then it gets weaker
        castlemist::granny::PoseXform at;     ///< now, in the character's space
        int bone = -1;                        ///< what it hangs on, -1: the character's own place
        bool follows = false;                 ///< it goes along with that; else with the ground
    };
    /// The mark of a foot.
    struct Print {
        std::array<float, 3> at{};            ///< now, in the character's space
        std::array<float, 3> ahead{}, side{}; ///< from its middle to its toes and to its right edge
        bool mirrored = false;                ///< a left foot's
        float strength = 1;                   ///< it fades
        int material = 0;                     ///< of the picture's model
    };
    /// One frame.
    struct Now {
        double seconds = 0;                   ///< since the last one
        const std::vector<TrailClip>* playing = nullptr;
        uint64_t body_clip = 0;               ///< the name of the one clip that plays, 0: none or several
        const std::vector<castlemist::granny::PoseBone>* rig = nullptr;
        const std::vector<castlemist::granny::PoseXform>* pose = nullptr;
        SlopedGround slope;
        StepGround ground = StepGround::Dirt;
        const TrailMap* map = nullptr;        ///< null: it walks on the spot, and the ground (`slope`) goes by
    };
    /// What there is to leave. What was left stays, as far as it is still of @p live.
    void set(std::shared_ptr<const WornLive> live);
    /// Another rig, or other clips.
    void forget_clips();
    void step(const Now& now);
    void clear();

    const std::vector<Left>& left() const { return left_; }
    std::vector<Print> prints() const;
    bool any() const { return !left_.empty() || !prints_.empty(); }
    /// How far the ground went since something was left on it. What is simulated on the ground stands at `at` minus this,
    /// and is drawn moved by it.
    const std::array<float, 3>& travelled() const { return travelled_; }

private:
    struct Mark {
        std::array<float, 3> on_ground{}, ahead{}, side{};
        bool left = false;
        double age = 0, life = 10;
    };
    struct Rig {
        int ball[2] = {-1, -1}, ankle[2] = {-1, -1}, foot[2] = {-1, -1}, hand[2] = {-1, -1};   ///< left, right
        size_t bones = 0;
    };
    void read_rig(const std::vector<castlemist::granny::PoseBone>& rig);
    void start(size_t effect, int bone, const Now& now);
    void place(Left& l, const Now& now) const;
    void foot_down(int side, const Now& now);
    void foot_up(int side, const Now& now);

    std::shared_ptr<const WornLive> live_;
    std::vector<Left> left_;
    std::vector<int> bones_;                                          ///< by effect of live_: in the rig
    std::vector<Mark> prints_;
    Rig rig_;
    std::map<const castlemist::granny::Anim*, float> last_;           ///< where each clip was
    struct Speed {
        float duration = -1, says = 0;                                ///< of the clip it was read from: another can take its place
        std::array<float, 3> is{};
    };
    std::map<const castlemist::granny::Anim*, Speed> speeds_;
    std::map<size_t, double> started_;                                ///< by effect, for its pause
    std::array<float, 3> travelled_{};
    std::array<std::array<float, 3>, 2> last_print_{};                ///< on the ground
    bool printed_[2] = {false, false};
    float right_ = 1;                                                 ///< which side of a foot is the right one
    uint64_t next_id_ = 1ull << 40, body_clip_ = 0;                   ///< other numbers than WornPlay's
    double clock_ = 0;
    uint32_t dice_ = 1;
    bool begins_ = false;                                             ///< the body's clip starts a round
};

}  // namespace castlemist::extract
