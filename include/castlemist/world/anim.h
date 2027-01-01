/// @file
/// @brief Prop animation clip resolution (pure CPU).
/// @ingroup world
#pragma once

#include <cstdint>
#include <vector>

namespace castlemist::world {

/// @brief Index of the clip whose token equals animSequence, note §5. A token of
///        0 means "none" and gives -1; a miss gives -1. No fallback: clips
///        resolve exactly or not at all.
int resolve_prop_clip(const std::vector<uint64_t>& clipTokens, uint64_t animSequence);

/// @brief The clips a placement plays for animSequence, in order: the exact clip when one
///        matches; else the clips whose token is animSequence plus a suffix in the top nibble
///        (token64's 2-digit suffix): the 04 clip is the start, 08 the loop, 12 the way out, as the
///        game's program chains them (docs/research/gw2-proofs-maps.md section 3). A placement that
///        plays for ever never comes to the way out, so it is listed only for @p once.
///        Empty for a token of 0 or a miss.
std::vector<int> resolve_prop_sequence(const std::vector<uint64_t>& clipTokens, uint64_t animSequence, bool once = false);

/// @brief Prop flag 0x2: the clip plays once and stays at its end (a door that opens, a wall
///        that falls); without it the clip goes round for ever (gw2-proofs-maps.md section 3).
inline constexpr uint32_t kPropPlayOnce = 0x2;

/// @brief What a placement plays: resolve_prop_sequence's clips and whether it stops at the end.
struct PropPlay {
    std::vector<int> clips;
    bool once = false;
    double from = 0;   ///< when it started, on the map's clock: a decoration that was switched
    bool operator==(const PropPlay&) const = default;
};

/// @brief A clip and the time in it.
struct PropClipAt { int clip = -1; double seconds = 0; };

/// @brief The clip a model has for its rest, whole or in parts ("zeropose").
uint64_t rest_clip_token();

/// @brief How long @p play runs until its last clip begins, and with that one when it plays once.
double prop_play_length(const PropPlay& play, const std::vector<float>& durations);

/// @brief Where @p play is @p seconds after its map came up: the clips one after the other, then the
///        last one round and round, or held at its end when it plays once. @p durations: seconds, by clip.
PropClipAt prop_play_at(const PropPlay& play, const std::vector<float>& durations, double seconds);

} // namespace castlemist::world
