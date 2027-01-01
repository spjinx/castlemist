/// @file
/// @brief The game's blend trees, read and run: which clips a mount plays, and how strong,
///        for a speed, a turn, a slope and the keys that are held.
/// @ingroup ripper
///
/// A tree is a content object (type 101) of small steps: play this clip, play both of these,
/// pick one by a limit, end when the key is down. What each step does, and what the numbers of
/// its parameters stand for, is read in the game's program:
/// docs/research/gw2-proofs-movement.md, sections 2 and 3. No window, no archive, no clock:
/// a TreeRun is handed its clips, its parameters and the time that passed.

#pragma once

#include "castlemist/world/mover.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// A clip a tree or a state can play, by its place in the runner's list.
struct MoveClip {
    uint64_t token = 0;
    std::string name;
    float duration = 0.0f;   ///< seconds
    float speed = 0.0f;      ///< the ground speed it was made for (inches a second), 0 = none stored
    bool additive = false;   ///< holds a change to a pose (a lean), not a pose
    /// A name that is three clips in a row: their places in the list, -1 = none. It has no curves
    /// of its own; `duration` is all three. Kept looping, it plays the start once, then the loop.
    int start = -1, loop = -1, end = -1;

    bool parts() const { return start >= 0 || loop >= 0 || end >= 0; }
};

/// Takes @p time of clip @p clip @p by seconds on. A looping one goes round, any other stops at
/// its end. True when it went round, or is at its end.
bool advance_clip(const std::vector<MoveClip>& clips, int clip, float& time, float by, bool loops);

/// One clip playing now.
struct MoveLayer {
    int clip = -1;           ///< index into the list of MoveClip
    float time = 0.0f;       ///< seconds into it
    float weight = 0.0f;     ///< 0..1; the ordinary clips share 1 between them
    bool additive = false;
    float yaw = 0.0f;        ///< degrees the figure is turned in this clip alone, left is positive (move_pad.h)
};
/// @p layer as the clip that has the curves: for a clip in parts, the part that plays now.
MoveLayer clip_part(const std::vector<MoveClip>& clips, MoveLayer layer);

// ------------------------------------------------------------- parameters --

/// The parameters the trees read, by the number the file uses.
namespace param = castlemist::world::param;

/// A value and the range it is a share of. A tree never sees the value, only the share.
struct MoveParam {
    float low = 0.0f, top = 0.0f, value = 0.0f;
};

struct MoveParams {
    std::array<MoveParam, param::kCount> at{};
    /// Is the movement modifier of this code name on? Empty: nobody knows, then every one is off.
    std::function<bool(const std::string&)> wears;

    void set(int id, float value) {
        if (id >= 0 && id < param::kCount) at[static_cast<size_t>(id)].value = value;
    }
    float value(int id) const { return id >= 0 && id < param::kCount ? at[static_cast<size_t>(id)].value : 0.0f; }
    /// (value - low) / (top - low), kept in 0..1; 0 when there is no range.
    float share(int id) const;
    float share(int id, float low, float top) const;
};

// ------------------------------------------------------------------ trees --

struct TreeNode {
    uint32_t kind = 0;          ///< the step's number in the file
    // A clip (0, 1, 2).
    uint64_t token = 0;
    bool additive = false;
    bool syncSpeed = false;     ///< plays as fast as the speed asks: parameter / the clip's own speed
    float refSpeed = 0;         ///< the clip's own speed when the step stores one, else 0
    float minRate = 0, maxRate = 0;   ///< limits of that; 0 = none
    float rate = 1;
    int minLoops = 1, maxLoops = 1;   ///< -1 = for ever
    // A test.
    int param = -1, param2 = -1;
    bool own = false;           ///< the step has a range of its own for its parameters
    float low = 0, top = 0, low2 = 0, top2 = 0;
    float limit = 0, limit2 = 0;   ///< shares, 0..1
    int op = 0;                 ///< 20: 0 =, 1 >, 2 >=, 3 <, 4 <=
    float least = 0;            ///< 20: seconds before the test counts
    uint64_t tag = 0;           ///< 16, 17, 23, 25, 26: the modifier or skill, as stored
    std::string modifier;       ///< 16, 17, 23: its code name, set by who knows the packs
    // Times in seconds; -1 = the tree's own.
    float blendIn = -1, blendOut = -1;
    bool keepPlace = false;     ///< a swap starts the new child where the old one is
    bool startWithChange = false;  ///< 22, 23, 26: starts with the clip of the change
    std::array<float, 4> tilt{};   ///< 19: most forward, back, sideways (degrees); how fast
    std::vector<int> children;     ///< by the step's order; -1 = an empty place
    std::vector<float> chance, rest;  ///< 6, 7: by child
};

/// One blend tree.
struct BlendTree {
    std::string name;            ///< the object's code name
    std::array<uint8_t, 16> id{};
    float blendIn = 0.2f;        ///< seconds
    uint32_t layer = 0;          ///< 0 a state's, 1 a transition's, 4 laid over the rest
    int root = -1;
    std::vector<TreeNode> nodes;
};
/// @brief Reads the tree whose object lies at [@p begin, @p end) of its pack's content.
/// @return nullopt when it does not hold together (a step out of range, a loop).
std::optional<BlendTree> read_blend_tree(std::span<const uint8_t> content, uint32_t begin, uint32_t end, std::string name);

/// How one tree plays. Copies nothing of the tree or the clips: both must outlive the run.
class TreeRun {
public:
    /// The place of a token in the list of clips, -1 = there is none.
    using FindClip = std::function<int(uint64_t token)>;

    TreeRun(const BlendTree& tree, const std::vector<MoveClip>& clips, const FindClip& find, uint32_t seed);

    /// Goes @p dt seconds on.
    void step(float dt, const MoveParams& params);
    /// What it plays now. The ordinary clips' weights add up to cover().
    const std::vector<MoveLayer>& layers() const { return layers_; }
    /// The additive ones that run with no weight now: nobody sees them, but what a clip shows beside its pose may show.
    const std::vector<MoveLayer>& still() const { return still_; }
    /// How much of what lies under it the tree hides, 0..1: grows at its start, falls at its end.
    float cover() const { return cover_; }
    /// Nothing more will come: it ended by itself or by a step 20, and has faded out.
    bool gone() const { return gone_; }
    bool ending() const { return ending_; }
    /// Fades it out from now on.
    void end(float seconds);
    /// The steepest slope the body follows now (a step 19), degrees up, down and to a side; 0 = it does not.
    float tilt_forward() const { return tilt_[0]; }
    float tilt_back() const { return tilt_[1]; }
    float tilt_side() const { return tilt_[2]; }
    float tilt_stiffness() const { return tilt_[3]; }   ///< of the spring it follows with
    /// Tokens it wanted to play and the model has no clip for.
    const std::vector<uint64_t>& missing() const { return missing_; }
    /// A step that waits on a skill or an unknown modifier plays now, as if that is off.
    bool waits_on_skill() const { return tags_; }
    const BlendTree& tree() const { return *tree_; }

private:
    struct State {
        bool on = false, done = false;
        float time = 0;              // of the clip
        float age = 0;               // since the step started
        int loops = 1;
        int now = -1, before = -1;   // children
        float fade = 1, fadeTime = 0;
        float weight = 0;            // 8, 15: the strength; 22: what it last saw
        bool atStart = false;        // it started with the tree
        std::vector<float> resting;
    };

    void start(int node, const MoveParams& p, bool with_tree);
    void stop(int node);
    /// Plays @p node at strength @p w; true when it has come to its end.
    bool run(int node, float dt, float w, const MoveParams& p);
    bool run_child(int node, float dt, float w, const MoveParams& p);
    void swap_to(int node, int child, const MoveParams& p, float seconds, bool keep_place);
    float share(const TreeNode& n, const MoveParams& p, bool second = false) const;
    int leaf(int node) const;     ///< the ordinary clip step under it that plays; -1 = none
    float leaf_place(int node) const;
    void set_place(int node, float place);
    int pick(int node);

    const BlendTree* tree_;
    const std::vector<MoveClip>* clips_;
    std::minstd_rand random_;
    std::vector<State> state_;
    std::vector<int> clip_;       ///< by node
    std::vector<MoveLayer> layers_, still_;
    std::vector<uint64_t> missing_;
    float cover_ = 0, endTime_ = 0, endLeft_ = 0, outTime_ = -1;
    std::array<float, 4> tilt_{};
    float endAsked_ = -1;         ///< a step 20 said so in this step
    bool started_ = false, ending_ = false, gone_ = false, tags_ = false;
};

}  // namespace castlemist::ripper
