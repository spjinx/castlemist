#ifndef CASTLEMIST_NATIVE_BONE_OFFSET_HPP
#define CASTLEMIST_NATIVE_BONE_OFFSET_HPP
/// @file bone_offset.hpp
/// @brief How far worn armor pushes the body's sockets out: a sheathed weapon or a back item then hangs outside a
///        thick coat. Model files list it (ModelFileData.boneOffsetData).
///        docs/research/gw2-engine-body-and-gear.md section 5.

#include <cmath>
#include <cstdint>
#include <vector>

namespace castlemist::model {

/// A move and a turn of one bone. The move is in the axes of its parent, added to the bone's place there. The turn
/// is about the bone's own axes, before its own turn.
struct BoneOffset {
    uint64_t bone = 0;                 ///< tokenizeBoneName() of its name
    float move[3] = {0, 0, 0};
    float turn[4] = {0, 0, 0, 1};      ///< x y z w
};

/// Whether it does anything: most lists name bones they leave where they are.
inline bool moves_bone(const BoneOffset& o) {
    const float far2 = o.move[0] * o.move[0] + o.move[1] * o.move[1] + o.move[2] * o.move[2];
    const float half = std::sqrt(o.turn[0] * o.turn[0] + o.turn[1] * o.turn[1] + o.turn[2] * o.turn[2]);
    return far2 > 1e-6f || 2 * half > 1e-3f;
}

/// Puts one worn piece's list with those of the others. Of two for one bone, the one that brings it farther from
/// its parent counts. @p place_of: a bone's own place on its parent (three floats) by token, null when the body
/// has no such bone.
template <class PlaceOf>
void join_bone_offsets(std::vector<BoneOffset>& into, const std::vector<BoneOffset>& more, PlaceOf&& place_of) {
    for (const BoneOffset& o : more) {
        const float* at = moves_bone(o) ? place_of(o.bone) : nullptr;
        if (!at) continue;
        const auto reach = [&](const BoneOffset& b) {
            float sum = 0;
            for (int k = 0; k < 3; ++k) sum += (at[k] + b.move[k]) * (at[k] + b.move[k]);
            return sum;
        };
        BoneOffset* same = nullptr;
        for (BoneOffset& have : into)
            if (have.bone == o.bone) same = &have;
        if (!same) into.push_back(o);
        else if (reach(o) > reach(*same)) *same = o;
    }
}

/// @p quat (x y z w) of a bone on its parent, with the offset's turn before it.
inline void turn_bone(const BoneOffset& o, float quat[4]) {
    const float *b = o.turn, a[4] = {quat[0], quat[1], quat[2], quat[3]};
    quat[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    quat[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    quat[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    quat[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

}  // namespace castlemist::model

#endif  // CASTLEMIST_NATIVE_BONE_OFFSET_HPP
