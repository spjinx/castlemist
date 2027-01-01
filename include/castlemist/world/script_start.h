/// @file
/// @brief What a sound script plays by itself once the game has started it: its loops, and the sounds that
///        come back now and then, by day and by night. It is found by running the script's own programs
///        (extract/sound_code.h), so a script with a set for each part of the day plays only the right one.
/// @ingroup world
#pragma once

#include "castlemist/extract/sound_code.h"

#include "nlohmann/json_fwd.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace castlemist::world {

/// @brief One sound a started script plays.
struct StartedSound {
    uint32_t script = 0;       ///< the script that holds it: the started one, or one it uses
    uint32_t sound = 0;        ///< its place there
    bool day = false, night = false;
    float every = 0;           ///< seconds from one start to the next, on average; 0 = it loops, or it repeats by itself
    float volume = 1;          ///< what the program turns it down or up to
};

/// @brief What the script @p set starts plays at noon and at midnight.
/// @param script the file id of the first script of @p set.
/// @param repeats whether a sound comes back by itself: (script file id, sound).
std::vector<StartedSound> started_sounds(const castlemist::extract::SoundRunSet& set, uint32_t script,
                                         const std::function<bool(uint32_t, uint32_t)>& repeats);

/// @brief The programs of the script @p bytes and of those it uses, ready for started_sounds.
castlemist::extract::SoundRunSet read_script_programs(const std::vector<uint8_t>& bytes, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                                                      const nlohmann::json& tpl);

} // namespace castlemist::world
