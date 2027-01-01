/// @file
/// @brief How large an effect is drawn: one rule for the Skill preview, the effect list and the export.
/// @ingroup skillfx
///
/// Its own size, times a number the dice give, stays between the two limits it names. On a body it grows with
/// that body, whose size is kept between the same two limits. Some are larger the farther away they are seen
/// from. docs/research/gw2-engine-effects.md.
#pragma once

#include <array>
#include <string>

namespace castlemist::skillfx {

struct EffectSize {
    float own = 1;                        ///< with the middle of what the dice may give
    std::array<float, 2> dice{1, 1};      ///< the least and the most they make of it, own size and all
    float smallest = 0, largest = 0;      ///< its limits, 0 = none
    bool with_body = false;               ///< larger on a bigger body
    bool by_distance = false;             ///< larger the farther away it is seen from

    /// How large its model is drawn on a body @p body times the usual one.
    float at(float body = 1) const;
    /// The least and the most of that, by the dice.
    std::array<float, 2> range(float body = 1) const;
    /// Between its limits.
    float within(float size) const;
    /// "1", "0.8 to 1.2".
    std::string text() const;
};
/// What an effect that is larger by the distance is drawn times, seen from @p away inches.
float size_by_distance(float away);

}  // namespace castlemist::skillfx
