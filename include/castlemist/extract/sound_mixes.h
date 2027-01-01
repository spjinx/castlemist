/// @file
/// @brief What makes sounds quieter or duller in the game: its mixes (the audio settings' snapshots) and the
///        scripts that turn others down while they play.
/// @ingroup extract
///
/// How both work, and what is proven, is in docs/research/gw2-engine-sound.md, chapters 3 and 4.
#pragma once

#include "castlemist/extract/audio_view.h"

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::extract {

/// What a mix does to one kind of sound.
struct MixKind {
    uint64_t name = 0;
    float volume = 1;            ///< linear, the full value
    float low = 0, high = 0;     ///< the two filters' numbers, 0 = clear (dull_hz, thin_hz)
};

/// One mix. A kind it does not set is not in `kinds`: it stays as in the normal mix.
struct SoundMix {
    uint64_t name = 0;
    std::string label;           ///< "underwtr", as stored
    std::string title;           ///< "Under water"; the label where the game does not turn it on itself
    std::string when;            ///< "the camera is below the water"
    float in = 0, out = 0;       ///< seconds
    int rank = 0;                ///< the highest one that is asked for is on
    bool game = false;           ///< the game turns it on itself; else a script does
    std::vector<MixKind> kinds;
};

struct SoundMixes {
    std::vector<SoundMix> mixes;   ///< the normal one first, then those the game turns on, then the scripts'
    bool empty() const { return mixes.empty(); }
    const SoundMix* find(const std::string& label) const;
    /// What @p kind does in the mix @p label: its own numbers there, else the normal mix's.
    MixKind of(const std::string& label, uint64_t kind) const;
};

/// Reads them from the settings script's bytes; empty when it has none. Never throws.
SoundMixes read_sound_mixes(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl);

/// The height a low filter cuts above, and a high filter below, in Hz; 0 for a filter that is off.
float dull_hz(float low);
float thin_hz(float high);

/// "Background" for "ambient"; the label itself for a kind with no plain word.
std::string sound_kind_title(const std::string& label);

/// One way a script makes one kind of sound quieter.
struct SoundDuck {
    uint64_t kind = 0;
    float near_m = 0, far_m = 0;      ///< metres from you to the script
    float near_db = 0, far_db = 0;    ///< up to `near_m`, and from `far_m` on
    float in = 2, out = 2;            ///< seconds
    std::vector<std::string> handlers;   ///< that do it
};
struct SoundDucks {
    bool any = false;            ///< some program of the script can turn others down
    std::vector<SoundDuck> rows; ///< what they do with the values the script itself stores; those that change nothing are left out
};
SoundDucks sound_ducks(const SoundScriptView& script);

} // namespace castlemist::extract
