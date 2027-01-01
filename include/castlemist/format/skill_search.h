#pragma once
/// @file
/// @brief Search and compare the English PvE facts. No archive pointers survive the scan.

#include "castlemist/format/tooltip.h"

#include <span>
#include <string_view>

namespace castlemist::skills {

struct Timing {
    int evade_ms = 0;
    int cast_ms = -1;  ///< no end mark
};
using Times = std::function<Timing(uint64_t sequence, uint64_t clip)>;

struct Fact {
    std::string key, text;
    std::optional<double> number;
};
enum class Group { Action, Boon, Condition, Combo, Bar };
struct Skill {
    std::string name;
    std::vector<std::string> tags;   ///< unique filter choices, also used for counts
    std::vector<Group> groups;        ///< one per tag
    std::vector<Fact> lines;         ///< order on the card, repeated lines kept
    std::string words;
};
using Table = std::unordered_map<uint32_t, Skill>;

/// A tag as the filter shows it: "Regen / Regeneration" where the game's own word is a short one.
std::string shown_tag(const std::string& tag);
Skill describe(const tooltip::Tooltip& t, int cast_ms = -1);
/// Empty on cancellation. With no ids, reads all abilities, leaving buffs out.
Table read(tooltip::Tooltips& tips, const Times& times, const std::function<bool()>& stop = {},
           std::span<const uint32_t> ids = {});

/// Lower-case search words. A pair like "water field" is one fact, so a water skill
/// with a fire field does not count. Name matches remain possible.
std::vector<std::string> terms(std::span<const std::string> words);
bool matches(const Skill* skill, std::string_view name_and_about, std::span<const std::string> terms,
             std::span<const std::string> filters = {});

struct Pair {
    std::string left, right;  ///< empty when only the other skill has it
    int higher = 0;           ///< -1 left, 1 right, 0 equal or not comparable
};
std::vector<Pair> compare(const Skill& left, const Skill& right);

} // namespace castlemist::skills
