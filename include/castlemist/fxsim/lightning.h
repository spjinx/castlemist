/// @file
/// @brief The lightning and beams of a model (MODL lightningData), run as the client runs them.
/// @ingroup fxsim

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/fx/fx_math.h"
#include "castlemist/native/granny_pose.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace castlemist::fxsim {

/// @brief One corner of a bolt's ribbon (GW2 model space).
struct BoltCorner {
    fx::Vec3 pos;
    float u = 0, v = 0;
    float colour[4] = {1, 1, 1, 1};   ///< RGBA, the opacity in the alpha
};

/// @brief The bolts of one model. A bolt runs along a path of nodes, each on a bone, picked from a tree
///        with dice; it lives for a moment, bends anew from a seed, and is drawn as one ribbon that
///        faces the eye. docs/research/gw2-particle-system.md, "Lightning in full".
///        Deterministic: the same model, seed and steps give the same bolts.
class Lightning {
public:
    static constexpr size_t kMaxLive = 128;       ///< live bolts per model (castlemist's limit)
    static constexpr int kMaxPoints = 128;        ///< points along one bolt (the same)

    Lightning() = default;
    /// @brief @p model 's bolts on its bind pose. A bolt of a material @p model has not is left out, as is one
    ///        that strikes once when its effect starts (file flag 0x40): a map never starts one again.
    /// @param from_start the effect starts now: every bolt strikes at once, and those of flag 0x40 do too, one time.
    Lightning(const ModelPreview& model, uint32_t seed, bool from_start = false);

    bool empty() const { return defs_.empty(); }
    /// @brief The bones as a clip poses them now, by joint. One that is not finite stays where it was.
    void set_joints(const std::vector<castlemist::granny::PoseXform>& world);
    /// @brief Which joints are hidden: a bolt on one strikes no more.
    void set_hidden(const std::function<bool(int joint)>& hidden);
    /// @brief Puts the node named @p node of the system @p system on a place of its own instead of its joint: a beam's
    ///        far end. Of several systems or nodes with that name the first one counts, as in the game. @p slot: which
    ///        place, from 0 on; several nodes may share one. False: there is no such node.
    bool tie(uint64_t system, uint64_t node, size_t slot);
    /// @brief Where the place @p slot is now, in the model's space.
    void set_tied(size_t slot, const castlemist::granny::PoseXform& at);
    void step(float dt);

    size_t live() const { return live_.size(); }
    /// @brief How many quads ribbons() makes now.
    size_t segments() const;
    /// @brief Every live bolt as quads (six corners: a b c, a c d), one call of @p out for a bolt:
    ///        its material and corners. @p toEye: the way to the eye in model space.
    void ribbons(fx::Vec3 toEye, const std::function<void(uint32_t material, const std::vector<BoltCorner>&)>& out) const;
    /// @brief Grows the box @p lo .. @p hi by where the bolts can be now: their nodes and widest radius.
    void grow_box(float lo[3], float hi[3]) const;

private:
    struct Joint {
        fx::Vec3 pos;
        float lin[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    };
    struct Def {
        LightningBoltCPU b;
        std::vector<uint16_t> roots;
        float interval = 1, since = 0;
        bool hidden = false;
        bool once = false;       ///< file flag 0x40: one strike
    };
    struct Node {
        fx::Vec3 local;     ///< in the bone's space
        fx::Vec3 spawned;   ///< where that was when the bolt struck
        int joint = -1;
        float follow = 0;   ///< 1: goes with the bone, 0: stays
    };
    struct Bolt {
        uint32_t def = 0, seed = 1;
        float life = 1, age = 0, opacity = 1, thickness = 1, texOffset = 0, sinceSeed = 0;
        int firstFrame = 0;
        std::vector<Node> nodes;
    };
    fx::Vec3 place(int joint, fx::Vec3 local) const;
    fx::Vec3 node_offset(const LightningNodeCPU& n);
    void strike(uint32_t def);
    /// A node by its names, in the file's order. system_index: two systems may have one name.
    struct Named {
        uint64_t system = 0, node = 0;
        int def = -1;   ///< -1: its bolt is one we leave out
        uint16_t index = 0;
        uint32_t system_index = 0;
    };
    void walk(uint32_t def, uint16_t node, std::vector<uint16_t>& path, int& visits);

    std::vector<Def> defs_;
    std::vector<Joint> joints_;   ///< the model's, then the tied places
    size_t own_joints_ = 0;
    std::vector<Named> named_;
    std::vector<Bolt> live_;
    fx::Rng rng_{1};
};

/// @brief The two shares of a bolt's colour at life fraction @p frac: how far from the begin to the end colours.
///        @p perPeriod: 1 / colorPeriod (0: none). The client's FUN_140c08650.
float bolt_colour_weight(float frac, float perPeriod, const float falloff[2]);

}  // namespace castlemist::fxsim
