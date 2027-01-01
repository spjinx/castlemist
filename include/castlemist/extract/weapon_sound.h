/// @file
/// @brief The sounds a weapon skin has of its own: when it is drawn, held, put away and worn.
/// @ingroup extract
///
/// A skin's record can name a sound script (cmap::own_sound()). That script answers in two ways: its markers lie on
/// the weapon's own clips ("drawinga"), or it has a handler for the cue the game sends then ("ondrawing"). They come
/// on top of the usual sound of the weapon's type, which the character's script plays. That skins name a script
/// there is known from upstream, too (Ridwan Hidayatullah, MIT), c107b5e.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"

namespace castlemist::extract {

/// What a weapon does. Its clips are these words and a letter, a to f; the cue has "on" before the word.
inline constexpr std::array<const char*, 4> kWeaponStates = {"drawing", "drawn", "stowing", "stowed"};

/// One sound of a weapon skin.
struct WeaponSound {
    std::string state;      ///< of kWeaponStates
    std::string clip;       ///< whose marker starts it, "drawinga"; "" = the game's cue
    std::string cue;
    float time = 0.0f;      ///< seconds after the state begins
    float volumeDb = 0.0f;  ///< what the handler adds
    int script = 0;         ///< a row of the scripts
    std::string sound;      ///< its name there
    std::vector<uint32_t> files;   ///< one of them plays
};

/// All of them, for one throw of the dice, by state and time. @p scripts: the skin's own first, then those it shares,
/// in the order of @p set.
std::vector<WeaponSound> weapon_sounds(const std::vector<const SoundScriptView*>& scripts, const SoundRunSet& set, uint32_t seed = 1);

} // namespace castlemist::extract
