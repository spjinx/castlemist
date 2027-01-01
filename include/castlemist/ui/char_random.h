/// @file
/// @brief Character Creation's random picks: a set of armor, a pair of weapons, a look, dyes.
/// @ingroup ui
///
/// The idea of three random buttons (gear, weapons, look) is upstream castlemist's (e86ebf4, Ridwan
/// Hidayatullah, MIT). The picks here are our own: they come from the wardrobe's list and from what the race's
/// own character creator offers.
///
/// Plain functions of a list and a seed: the same seed picks the same. What a pick names can
/// still fail to load, so each comes with others to try after it. The editor puts them on (Editor::plan_change).

#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "castlemist/character/look_store.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/char_editor_source.h"
#include "castlemist/ui/char_wardrobe.h"

namespace castlemist::ui::char_editor {

/// What a random button changes.
enum class RandomPick { Armor, Weapons, Look, Dyes };

/// Numbers from a seed, the same on every machine (the standard library's distributions are not).
class Dice {
public:
    explicit Dice(uint64_t seed) : at_(seed) {}
    /// 0 .. @p n - 1; 0 for n = 0.
    size_t below(size_t n);
    bool chance(int percent) { return below(100) < static_cast<size_t>(percent); }
    template <typename T>
    const T& one_of(const std::vector<T>& list) { return list[below(list.size())]; }

private:
    uint64_t at_;
};

/// How many skins a slot gets: the first, and the others for when it does not load.
inline constexpr size_t kRandomTries = 6;

/// Skin ids by slot, in the order to try them. An empty list empties the slot; a slot that is not there stays.
struct RandomSkins {
    std::map<Slot, std::vector<uint32_t>> slots;
    uint8_t weight = cmap::SkinFacts::kUnknown;   ///< armor: the weight all pieces have (SkinFacts::weight)
};

/// Head to toe and the back item, what fits the race only. All pieces are of one weight: a slot with
/// none of that weight takes any. No breathers and no town clothes.
RandomSkins random_armor(const std::vector<WardrobeRow>& rows, Dice& dice);
/// Outfit ids that fit the race, in the order to try them, without @p worn.
std::vector<uint32_t> random_outfits(const std::vector<WardrobeRow>& rows, uint32_t worn, Dice& dice);
/// A back item alone, for a character in an outfit.
std::vector<uint32_t> random_back(const std::vector<WardrobeRow>& rows, Dice& dice);

/// Whether some profession can hold these two (SkinFacts::part): the game's own table of professions
/// (/v2/professions, 2026-12-29).
bool weapons_pair(uint8_t main, uint8_t off);
/// A weapon for both hands on land. The spear is one; the harpoon gun and the trident are for under water.
bool two_handed(uint8_t part);
/// What a hand can hold under water: a spear, a harpoon gun or a trident. @p water false: on land.
bool fits_water(uint8_t part, bool water);
/// One of those for the main hand, and nothing for the other.
RandomSkins random_water_weapon(const std::vector<WardrobeRow>& rows, Dice& dice);
/// A two-handed weapon alone, or a main hand with an off hand that goes with it. Never a bundle.
RandomSkins random_weapons(const std::vector<WardrobeRow>& rows, Dice& dice);

/// What the character creator offers a race and gender.
struct LookChoices {
    std::vector<int> faces, hairs, ears, beards, patterns, physiques;   ///< by their place in the race's lists
    std::vector<uint32_t> skin, hair, hair2, eyes, pattern_colors, glow;   ///< colour ids of its palettes
    std::vector<std::string> sliders;                                   ///< the face sliders' names
};
/// The furthest a random slider goes from the middle, of 0..1.
inline constexpr float kSliderReach = 0.18f;
/// One of each. Sliders stay near the middle, so that faces stay believable; a beard, a pattern
/// and a glow are left out now and then.
character::CharacterLook random_look(const LookChoices& choices, Dice& dice);

/// Four dye colours, by dye channel, of the palette with every dye. All 0 without one.
std::array<uint32_t, 4> random_dyes(const cmap::Palette* palette, Dice& dice);

} // namespace castlemist::ui::char_editor
