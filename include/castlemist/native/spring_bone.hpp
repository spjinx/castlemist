// spring_bone.hpp -- one bone of a model that swings: an ear, a tail, a cape, a plush toy
// (docs/research/gw2-engine-model-parts.md, chapter 2). As the file has it; extract/spring_bones.h moves it.
#ifndef SPRING_BONE_HPP
#define SPRING_BONE_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

namespace castlemist::model {

/// The numbers a clip can change while it plays, in the order of its tracks (`ModelTrackTypeData.type`).
enum class SpringValue : uint8_t {
    AnimBlend, CollisionRadius, Drag, EllipseRatio, Gravity, TwistOffset, Wind,
    AngleStart, AngleStop, AngleStrength,
    InnerStart, InnerStop, InnerStrength,
    OuterStart, OuterStop, OuterStrength,
    TwistStart, TwistStop, TwistStrength,
    Count
};
inline constexpr size_t kSpringValues = static_cast<size_t>(SpringValue::Count);

/// `ModelBoneConstraint*.flags`.
enum SpringFlag : uint32_t {
    kSpringCone = 0x1,            ///< may lean away from its rest by an angle
    kSpringTwist = 0x2,           ///< may turn about its own length
    kSpringStretch = 0x4,         ///< may get shorter and longer
    kSpringEllipse = 0x8,         ///< the cone is wider one way
    kSpringHinge = 0x10,          ///< swings in one plane only
    kSpringCollide = 0x20,        ///< hits the world
    kSpringTurnsParent = 0x40,    ///< the bone above it turns, not the bone itself
    kSpringRigRest = 0x80,        ///< rests where the skeleton has it, not where the clip puts it
    kSpringNoFade = 0x100,        ///< swings however far away the model is
    kSpringMovesAlong = 0x200,    ///< the model's own movement does not swing it
    kSpringMovesPartly = 0x400,   ///< only in part: 1 - animBlend of it does not
};

/// Keeps the bone on one side of another: `distance` is measured along a direction, not all around.
struct SpringLink {
    uint64_t bone = 0;               ///< token64
    float angle = 0, azimuth = 0;    ///< degrees: the direction, in the other bone's parent
    float distance[2] = {0, 0};      ///< least and most
};

struct SpringBone {
    uint64_t bone = 0;               ///< token64
    uint32_t flags = 0;              ///< SpringFlag
    float value[kSpringValues] = {};
    uint8_t angleCurve = 0, innerCurve = 0, outerCurve = 0, twistCurve = 0;   ///< 0 straight, 1 full at once, 2 root, 3 square, 4 smooth
    std::vector<SpringLink> links;
    bool own = false;                ///< a model's own say on a skeleton it shares with others

    float operator[](SpringValue v) const { return value[static_cast<size_t>(v)]; }
    float& operator[](SpringValue v) { return value[static_cast<size_t>(v)]; }
    /// The client loads only these.
    bool active() const { return (flags & (kSpringCone | kSpringTwist | kSpringStretch)) != 0; }
};

} // namespace castlemist::model

#endif // SPRING_BONE_HPP
