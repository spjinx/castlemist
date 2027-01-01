/// @file
/// @brief The sounds a decoration keeps making: those its sound script starts by itself, and those the clip
///        it plays starts (a lamp hums only while it is on).
///
/// A decoration's script is run as the game runs one (castlemist/extract/sound_code.h): once from its start,
/// then with the cues of the clip. The scripts ask how large the piece was placed and whether it stands outdoors,
/// and pick one of their small, middle and large sounds by it. Only what goes on counts here: loops, and calls
/// the script repeats after a while. A sound heard once belongs to the moment a clip passes it.
/// docs/research/gw2-engine-gadgets.md, "How a decoration sounds".
/// @ingroup world
#pragma once

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace castlemist::world {

struct PieceSounds {
    struct Play {
        size_t sound = 0;   ///< index into SoundScriptView::sounds
        float gain = 1;     ///< what the script's code adds
        /// A call the script's code makes again and again: seconds from one start to the next. 0, 0: a sound
        /// that goes on by itself.
        float waitMin = 0, waitMax = 0;
        bool operator==(const Play&) const = default;
    };
    std::vector<Play> always;                         ///< whatever it plays
    std::map<uint64_t, std::vector<Play>> byClip;     ///< by a clip's name without its number: those and @ref always
    /// What is heard while the piece plays the clip @p clip; 0: it stands at rest.
    const std::vector<Play>& of(uint64_t clip) const {
        const uint64_t k = key(clip);
        return k ? byClip.at(k) : always;
    }
    /// The entry of byClip @p clip means; 0: the script does not know it.
    uint64_t key(uint64_t clip) const;
};

/// @p programs: extract::sound_run_set of @p script (and of the scripts it uses). @p scale: the piece's size.
PieceSounds piece_sounds(const castlemist::extract::SoundScriptView& script, const castlemist::extract::SoundRunSet& programs, float scale = 1);

} // namespace castlemist::world
