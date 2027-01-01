/// @file
/// @brief The game's skill bar in the Skill preview: what the boxes offer and what the fifteen places show, in plain
///        words. No window and no archive, so the tests can ask it.
/// @ingroup ui
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/skillfx/skill_bars.h"
#include "castlemist/skillfx/skill_book.h"

namespace castlemist::ui::shell {

/// The five weapon skills one after the other: a show of our own, as those of creature_page.h.
inline constexpr uint32_t kFiveShow = 0xF0000003;
/// The character just stands there, with what the kit or form that is on puts on it.
inline constexpr uint32_t kStandShow = 0xF0000004;

/// The places of a BarPage: the weapon skills, then heal, three utilities and elite, then the profession's keys.
inline constexpr int kBarPicks = 5, kBarKeys = 10, kBarPlaces = 15;
const char* bar_key(int place);   ///< "1" to "0", "F1" to "F5"
/// What must fit in one line of @p name (UTF-8). Empty for a script that breaks a line anywhere.
std::string longest_word(const std::string& name);

struct BarButton {
    uint32_t skill = 0;        ///< 0 = an empty place
    std::string name;
    bool playable = false;     ///< it has an animation or an effect
    bool changes = false;      ///< a click changes the bar: a kit, an element, a legend
    bool on = false;           ///< the kit, form, element or legend it starts is on
};
struct BarNamed {
    uint32_t id = 0;
    std::string name;
    bool on = false;
};
struct BarBox {
    std::vector<BarNamed> rows;   ///< empty = this bar has no such thing
    int current = -1;
};

struct BarPage {
    castlemist::skillfx::BarSetup setup;
    BarBox specs, main, off, states, seconds, forms, pets;
    std::string state_title, second_title;    ///< "Element", "Other element"
    std::vector<BarNamed> boons;              ///< what else changes a skill of this bar
    std::array<BarButton, kBarPlaces> buttons;
};

/// @param skill_name "" when there is none
/// @param text the game's text with that number, "" when there is none
BarPage bar_page(const castlemist::skillfx::SkillBars& bars, const castlemist::skillfx::BarSetup& setup,
                 const castlemist::skillfx::SkillBook& book, const std::function<std::string(uint32_t skill)>& skill_name,
                 const std::function<std::string(uint32_t text)>& text);

/// What can go into place @p place (5 to 9): the profession's own skills by name, then those of the peoples.
struct BarPickRow {
    uint32_t bar = 0, skill = 0;
    std::string name;
    bool race = false, now = false;
};
std::vector<BarPickRow> bar_pick_rows(const castlemist::skillfx::SkillBars& bars, const castlemist::skillfx::BarSetup& setup, int place,
                                      const std::function<std::string(uint32_t skill)>& skill_name);
/// What the program keeps of the skill bar from one start to the next.
struct BarKept {
    bool open = false;                        ///< it was on show, in place of the list
    bool chosen = false;                      ///< there is something in @c setup
    castlemist::skillfx::BarSetup setup;      ///< without a kit or form, and without boons
    std::map<int, uint32_t> skins;            ///< as SkillTool keeps them: by weapon type, + 256 for the off hand
    bool operator==(const BarKept&) const = default;
};
std::string bar_to_text(const BarKept& kept);
/// What it cannot read it leaves out. Whether the game still has it all is for SkillBars::settle().
BarKept bar_from_text(std::string_view text);

/// The place in castlemist::skillfx::bar_place of place 5 to 9.
uint8_t bar_pick_place(int place);

} // namespace castlemist::ui::shell
