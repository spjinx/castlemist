#pragma once
/// @file
/// @brief How long a skill's animation evades: the steps of its sequence that carry the
///        evade marks, added up (the game's tooltip shows that time as "Evade").

#include "castlemist/core/packfile.h"
#include "castlemist/format/skill_search.h"

#include <cstdint>
#include <functional>
#include <vector>

#include <nlohmann/json.hpp>

namespace castlemist::extract {

/// The file with the sequences of every skill, by file id.
inline constexpr uint32_t kSequencesFile = 184788;

/// The same steps plus the last cast-end mark at normal attack speed.
skills::Times skill_times(const std::vector<uint8_t>& anic, const nlohmann::json& tpl);

/// Milliseconds for a sequence and one of its clips, 0 for none. @p anic: the bytes of
/// kSequencesFile. Null when they do not read.
std::function<int(uint64_t sequence, uint64_t clip)> evade_times(const std::vector<uint8_t>& anic, const nlohmann::json& tpl);

}  // namespace castlemist::extract
