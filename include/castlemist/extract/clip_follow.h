/// @file
/// @brief An effect model that plays the clips of the character or creature it hangs on.
///
/// 48 effect objects (type 183, kind 6) carry the flag, with 43 models: the spears of the Klobjarne set,
/// Ancora Pax and Bellum, Wages of Stars, four gliders. Each clip the owner starts, the effect's model starts
/// under the same name, if it has one of that name; it keeps the owner's place in the clip and its strength,
/// and stops with it. Additive clips are not followed. docs/research/gw2-engine-model-parts.md, chapter 4.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace castlemist::extract {

inline constexpr size_t kEffectFlagsAt = 56;               ///< in an object of type 183
inline constexpr uint32_t kEffectPlaysOwnersClip = 0x4000;

/// @brief What the hung model plays: a clip of its own, and where in it.
struct FollowedClip {
    int clip = -1;      ///< -1: it has none of that name, and stays as it is
    float time = 0;
    bool operator==(const FollowedClip&) const = default;
};

/// @brief The clip that follows the owner's clip @p name (its token), at @p time of @p seconds. @p own is the
///        hung model's clips' names and @p own_seconds(i) how long they are: the two need not be as long as
///        each other, the place in them is the same share.
template <class Seconds>
FollowedClip follow_clip(uint64_t name, float time, float seconds, const std::vector<uint64_t>& own, const Seconds& own_seconds) {
    if (name)
        for (size_t i = 0; i < own.size(); ++i)
            if (own[i] == name) return {static_cast<int>(i), seconds > 0 ? time / seconds * own_seconds(static_cast<int>(i)) : 0.0f};
    return {};
}

} // namespace castlemist::extract
