/// @file
/// @brief Which of a sound's files plays next, and its volume and pitch, as the game draws them
///        (docs/research/gw2-engine-sound.md, chapter 7): no file comes twice in a row while there is another.
/// @ingroup extract

#pragma once

#include "castlemist/extract/audio_view.h"
#include "castlemist/media/sound_deck.h"

#include <cstdint>
#include <map>
#include <random>
#include <vector>

namespace castlemist::extract {

/// The memory of one running script: which file each of its sounds played, and what is left of its deck.
class SoundPicker {
public:
    explicit SoundPicker(uint32_t seed = 1) : random_(seed ? seed : 1u) {}

    /// The place in @p weights of the file sound @p sound plays now; -1 with no files. @p mode is
    /// ScriptSound::fileIterateMode; the rules are SoundDeck::next's.
    int next(uint64_t sound, const std::vector<double>& weights, int mode);
    /// A stored random range (type 1) drawn anew; @p otherwise for any other kind.
    float draw(const ScriptParam& range, float otherwise);
    /// Even, from 0 to 1.
    float even();
    /// A seed for a handler's own dice.
    uint32_t seed() { return static_cast<uint32_t>(random_()); }

private:
    std::minstd_rand random_;
    std::map<uint64_t, castlemist::snd::SoundDeck> decks_;
};

} // namespace castlemist::extract
