/// @file
/// @brief What a mount leaves behind and shows as it moves: the dust and the prints of its feet, however many it has, what
///        it stirs up while it runs, flies or glides over the ground, and the effects of its jumps and special moves.
/// @ingroup extract
///
/// The game keeps them in a list by the mount's clips (content type 100, "Animation Listener"): in this part of that clip,
/// with this much weight, that happens. docs/research/gw2-engine-character-effects.md, "Animation listeners".
///
/// Pure: no clock, no renderer, no archive. A walker's own steps are in castlemist/extract/trail.h.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "castlemist/extract/trail.h"
#include "castlemist/extract/worn_live.h"

namespace castlemist::extract {

/// The game's numbers of the kinds of ground a mount's lists go by.
constexpr int kRideGrounds = 21;
constexpr int kRideWater = 11;       ///< any water: the one number every mount has a splash for
/// By the game's short word ("drt", "stn", ...); -1: none of them.
int ride_ground(std::string_view word);

/// A model that an effect shows. An effect can be a group of them.
struct RideShow {
    uint32_t file = 0;
    uint64_t at = 0, clip = 0;       ///< names: the mount's bone, and what the model plays
    float scale = 1, speed = 1;
    bool sticks = false;             ///< at a step it goes along with the foot
};
/// The mark a foot leaves.
struct RidePrint {
    uint32_t file = 0;               ///< its picture
    float side = 0, ahead = 0;       ///< from its middle to its edges
    bool mirrored = false;
    float life = 10;                 ///< seconds
};
/// One line of the list.
struct RideMark {
    enum class What : uint8_t {
        Ground,   ///< by the kind of ground, for as long as it holds
        Effect,   ///< one effect
        Step,     ///< a foot comes down
    };
    What what = What::Effect;
    uint64_t clip = 0;               ///< its name, without the part
    float least = 0, most = 1;       ///< the clip's weight
    int first = -1, last = -1;       ///< frames of the clip, 30 a second; -1: open. With no last it goes on as long as the clip
    bool again = false;              ///< may start again in the same run of the clip
    std::vector<std::pair<uint64_t, float>> blocks;   ///< no other line with one of these starts now, nor so many seconds after it
    int effect = -1;                 ///< Effect: into RideMarks::effects
    int by_ground = -1;              ///< Ground, Step: into RideMarks::dust
    int print = -1;                  ///< Step: into RideMarks::prints
    uint64_t heel = 0, ball = 0;     ///< Step: bones
    bool loops = false;              ///< Ground, Effect: starts again as long as this holds
    bool ends = false;               ///< Effect: and stops with it
    bool follows = false;            ///< goes along with the mount
    float within = 0;                ///< only this near to the ground; 0: anywhere
    std::string only_with;           ///< only with this modifier of the mount's movement on, by its code name; empty: always
};
/// All that one kind of mount can leave.
struct RideMarks {
    using ByGround = std::array<int, kRideGrounds>;   ///< -1: nothing on that one
    std::vector<std::vector<RideShow>> effects;
    std::vector<RidePrint> pictures;
    std::vector<ByGround> dust;      ///< into effects
    std::vector<ByGround> prints;    ///< into pictures
    std::vector<RideMark> marks;
};

/// The same with its models, for one mount (castlemist/ripper/ride_live.h).
struct RideLive {
    std::shared_ptr<const RideMarks> marks;
    std::shared_ptr<const WornLive> live;             ///< the models: its effects alone
    std::vector<std::vector<int>> shows;              ///< by RideMarks::effects: into live->effects
    std::vector<int> material;                        ///< by RideMarks::pictures: of `picture`, -1: not read
    std::shared_ptr<const ModelPreview> picture;      ///< of the prints, one material each; null: none
};

/// A clip that plays now.
struct RideClip {
    uint64_t name = 0;               ///< without the part
    float time = 0, weight = 0;      ///< seconds into it, all its parts in a row; one that runs unseen has no weight
    float duration = 0;
    float begins = 0;                ///< where its rounds start: after a part that plays once
};

class RideTrail {
public:
    RideTrail();
    struct Now {
        double seconds = 0;
        const std::vector<RideClip>* playing = nullptr;
        const std::vector<castlemist::granny::PoseBone>* rig = nullptr;
        const std::vector<castlemist::granny::PoseXform>* pose = nullptr;
        const TrailMap* map = nullptr;
        int ground = -1;             ///< under it, however far down: ride_ground(); -1: nothing there
        float above = 0;             ///< how far
        bool grounded = false;       ///< it stands on it: a step in the air leaves nothing
        std::function<bool(const std::string&)> on;   ///< the modifier of that name counts now
    };
    void set(std::shared_ptr<const RideLive> live);
    /// One frame.
    void step(const Now& now);
    /// Nobody rides it: what it left runs out, the rest stops.
    void rest(double seconds);
    /// All of it is gone.
    void clear();

    const std::vector<Trail::Left>& left() const { return left_; }
    std::vector<Trail::Print> prints() const;

private:
    struct Line {                                     ///< of RideMarks::marks
        bool on = false, done = false;
        int ground = -1;                              ///< it was started for
        std::vector<uint64_t> runs;                   ///< what goes on as long as it holds
    };
    struct Mark {
        Trail::Print print;
        double age = 0, life = 10;
    };
    int bone(uint64_t name) const;
    void start(const RideMark& mark, int effect, int foot, Line& line, const Now& now);
    void stop(Line& line);
    void place(Trail::Left& l, const Now& now) const;
    void print(const RideMark& mark, const Now& now);
    bool blocked(const RideMark& mark) const;
    void age(double seconds);

    std::shared_ptr<const RideLive> live_;
    std::vector<Line> lines_;
    std::vector<Trail::Left> left_;
    std::set<uint64_t> wet_;                          ///< of those the ones in water: no deeper than its surface
    std::vector<Mark> prints_;
    std::map<uint64_t, float> last_;                  ///< where each clip was
    std::map<uint64_t, double> until_;                ///< by RideMark::blocks: on the clock
    std::map<uint64_t, int> bones_;
    size_t rig_ = 0;                                  ///< how many bones bones_ is of
    uint64_t next_id_;
    double clock_ = 0;
};

}  // namespace castlemist::extract
