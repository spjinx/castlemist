/// @file
/// @brief Which of a map's sounds play when there are too many: the game's score and its limits
///        (docs/research/gw2-engine-sound.md, chapter 5).
/// @ingroup world
#pragma once

#include "castlemist/world/map_sound_set.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace castlemist::world {

/// So many sounds play at once, at the game's best quality step.
inline constexpr size_t kMostSounds = 50;
/// A loop has its place for so many seconds at least, and one without waits so long before it can take a place.
inline constexpr float kSoundHolds = 5.0f, kSoundWaits = 2.0f;

/// @brief One sound that reaches the listener.
struct SoundAsk {
    uint64_t key = 0;        ///< the same from step to step
    uint32_t sound = 0;      ///< index into MapSoundSet::sounds
    float loud = 0;          ///< 0 .. 1
};

/// @brief (importance + 1) x loudness. The importance, 0 to 4, comes from the ranks of the sound and of its kind and from
///        how loud it is. How the game cuts the loudness into its steps 0 to 4 is not known: here even steps.
float sound_score(const MapSoundSet& set, uint32_t sound, float loud);

/// @brief Follows the sounds from step to step. A loop that finds its kind full waits in silence. Once it waited two seconds it
///        takes the place of a weaker one that has played for five. A sound that comes now and then has no place here:
///        the mixer lets each of its plays start only while there is room (snd::LoopVoice::group).
class SoundChoice {
public:
    /// @p seconds since the last step.
    void step(const MapSoundSet& set, const std::vector<SoundAsk>& asks, float seconds);
    bool plays(uint64_t key) const { const auto it = now_.find(key); return it != now_.end() && it->second.on; }
    /// It waited in silence before it plays now: it fades in, also when it names no time for that.
    bool woke(uint64_t key) const { const auto it = now_.find(key); return it != now_.end() && it->second.woke; }
    size_t playing() const;   ///< loops with a place
    size_t waiting() const;
    void reset() { now_.clear(); }

private:
    struct Now { bool on = false, woke = false; float since = 0; };
    std::map<uint64_t, Now> now_;
};

} // namespace castlemist::world
