/// @file
/// @brief Character Creation's random picks (castlemist/ui/char_random.h).

#include "castlemist/ui/char_random.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

namespace castlemist::ui::char_editor {

namespace {

using cmap::SkinFacts;

enum Profession : uint16_t {
    G = 1, W = 2, E = 4, R = 8, T = 16, L = 32, M = 64, N = 128, V = 256   // L: elementalist, V: revenant
};
struct OneHanded {
    uint8_t part;        // SkinFacts::part
    uint16_t main, off;  // the professions that hold it there
};
constexpr OneHanded kOneHanded[] = {
    {0, G | W | E | R | T | L | M | N | V, G | W | M | N | V},   // sword
    {4, G | W | R | T | M | N, W | R | V},                       // axe
    {5, W | R | T | L | M | N, W | R | T | L | N},               // dagger
    {7, G | W | E | R | V, W | R},                               // mace
    {8, G | E | T | L | N, G | W | E | T | M},                   // pistol
    {11, G | T | L | M | N | V, 0},                              // scepter
    {13, 0, G | L | M | N},                                      // focus
    {14, 0, G | W | R | M | N},                                  // torch
    {15, 0, W | R | L | N},                                      // warhorn
    {16, 0, G | W | E | M | V},                                  // shield
};
constexpr uint8_t kTwoHanded[] = {1, 2, 3, 6, 10, 12, 19};   // hammer, longbow, short bow, greatsword, rifle, staff, spear
constexpr uint8_t kShield = 16, kBreather = 4, kClothing = 0;

const OneHanded* one_handed(uint8_t part) {
    const auto it = std::find_if(std::begin(kOneHanded), std::end(kOneHanded), [&](const OneHanded& w) { return w.part == part; });
    return it == std::end(kOneHanded) ? nullptr : it;
}

// A few of @p from, each once.
std::vector<uint32_t> some(std::vector<uint32_t> from, Dice& dice) {
    const size_t n = std::min(from.size(), kRandomTries);
    for (size_t i = 0; i < n; ++i) std::swap(from[i], from[i + dice.below(from.size() - i)]);
    from.resize(n);
    return from;
}

// The skins the wardrobe lists for @p slot without a search: what fits, and what has a name when any has.
// So nothing here is a piece the wardrobe would not show.
template <typename Fn>
std::vector<uint32_t> listed(const std::vector<WardrobeRow>& rows, Slot slot, Fn&& take) {
    std::vector<uint32_t> out;
    for (const uint32_t i : find_in_wardrobe(rows, slot, "")) {
        const WardrobeRow& r = rows[i];
        if (r.fits && !r.infusion && !is_bundle(r.facts) && take(r)) out.push_back(r.skin);
    }
    return out;
}

} // namespace

size_t Dice::below(size_t n) {
    at_ += 0x9E3779B97F4A7C15ull;   // splitmix64
    uint64_t z = at_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return n ? static_cast<size_t>(z % n) : 0;
}

RandomSkins random_armor(const std::vector<WardrobeRow>& rows, Dice& dice) {
    constexpr Slot kArmor[] = {Slot::Head, Slot::Shoulders, Slot::Chest, Slot::Gloves, Slot::Legs, Slot::Boots};
    const auto wearable = [](const WardrobeRow& r) { return r.facts.part != kBreather && r.facts.weight != kClothing; };
    std::vector<uint8_t> weights;
    for (const uint32_t i : find_in_wardrobe(rows, Slot::Chest, ""))
        if (const WardrobeRow& r = rows[i]; r.fits && wearable(r) && std::find(weights.begin(), weights.end(), r.facts.weight) == weights.end())
            weights.push_back(r.facts.weight);
    std::sort(weights.begin(), weights.end());   // not the order of the names
    RandomSkins out;
    if (!weights.empty()) out.weight = dice.one_of(weights);
    for (const Slot slot : kArmor) {
        std::vector<uint32_t> of = listed(rows, slot, [&](const WardrobeRow& r) { return wearable(r) && r.facts.weight == out.weight; });
        if (of.empty()) of = listed(rows, slot, wearable);
        if (!of.empty()) out.slots[slot] = some(std::move(of), dice);
    }
    if (std::vector<uint32_t> back = random_back(rows, dice); !back.empty()) out.slots[Slot::Back] = std::move(back);
    return out;
}

std::vector<uint32_t> random_back(const std::vector<WardrobeRow>& rows, Dice& dice) {
    return some(listed(rows, Slot::Back, [](const WardrobeRow&) { return true; }), dice);
}

std::vector<uint32_t> random_outfits(const std::vector<WardrobeRow>& rows, uint32_t worn, Dice& dice) {
    return some(listed(rows, Slot::Outfit, [&](const WardrobeRow& r) { return r.outfit && r.skin != worn; }), dice);
}

bool weapons_pair(uint8_t main, uint8_t off) {
    const OneHanded *a = one_handed(main), *b = one_handed(off);
    return a && b && (a->main & b->off);
}

bool two_handed(uint8_t part) { return std::find(std::begin(kTwoHanded), std::end(kTwoHanded), part) != std::end(kTwoHanded); }

bool fits_water(uint8_t part, bool water) { return water ? part >= 19 && part <= 21 : part != 20 && part != 21; }   // a spear is both

RandomSkins random_water_weapon(const std::vector<WardrobeRow>& rows, Dice& dice) {
    RandomSkins out;
    std::vector<uint8_t> parts;
    const auto of_kind = [&](uint8_t part) { return listed(rows, Slot::MainHand, [&](const WardrobeRow& r) { return r.facts.part == part; }); };
    for (const uint8_t part : {uint8_t{19}, uint8_t{20}, uint8_t{21}})
        if (!of_kind(part).empty()) parts.push_back(part);
    if (parts.empty()) return out;
    out.slots = {{Slot::MainHand, some(of_kind(dice.one_of(parts)), dice)}, {Slot::OffHand, {}}, {Slot::Shield, {}}};
    return out;
}

RandomSkins random_weapons(const std::vector<WardrobeRow>& rows, Dice& dice) {
    const auto of_kind = [&](uint8_t part, Slot slot) { return listed(rows, slot, [&](const WardrobeRow& r) { return r.facts.part == part; }); };
    std::vector<uint8_t> both, mains;
    for (const uint8_t part : kTwoHanded)
        if (!of_kind(part, Slot::MainHand).empty()) both.push_back(part);
    std::map<uint8_t, std::vector<uint8_t>> offs;   // by main hand
    for (const OneHanded& m : kOneHanded) {
        if (!m.main || of_kind(m.part, Slot::MainHand).empty()) continue;
        for (const OneHanded& o : kOneHanded)
            if (weapons_pair(m.part, o.part) && !of_kind(o.part, o.part == kShield ? Slot::Shield : Slot::OffHand).empty())
                offs[m.part].push_back(o.part);
        if (offs.count(m.part)) mains.push_back(m.part);
    }
    RandomSkins out;
    if (both.empty() && mains.empty()) return out;
    out.slots = {{Slot::MainHand, {}}, {Slot::OffHand, {}}, {Slot::Shield, {}}};
    if (mains.empty() || (!both.empty() && dice.chance(45))) {
        out.slots[Slot::MainHand] = some(of_kind(dice.one_of(both), Slot::MainHand), dice);
        return out;
    }
    const uint8_t main = dice.one_of(mains), off = dice.one_of(offs[main]);
    const Slot at = off == kShield ? Slot::Shield : Slot::OffHand;
    out.slots[Slot::MainHand] = some(of_kind(main, Slot::MainHand), dice);
    out.slots[at] = some(of_kind(off, at), dice);
    return out;
}

character::CharacterLook random_look(const LookChoices& c, Dice& dice) {
    const auto place = [&](const std::vector<int>& list, int none) { return list.empty() ? none : dice.one_of(list); };
    const auto colour = [&](const std::vector<uint32_t>& list) { return list.empty() ? 0u : dice.one_of(list); };
    character::CharacterLook look;
    look.face = place(c.faces, 0);
    look.hair = place(c.hairs, 0);
    look.ears = place(c.ears, 0);
    look.beard = dice.chance(60) ? place(c.beards, -1) : -1;
    look.pattern = dice.chance(70) ? place(c.patterns, -1) : -1;
    look.physique = place(c.physiques, -1);
    look.skin_color = colour(c.skin);
    look.hair_color = colour(c.hair);
    look.hair_color2 = colour(c.hair2);
    look.eye_color = colour(c.eyes);
    look.pattern_color = colour(c.pattern_colors);
    if (look.pattern >= 0 && dice.chance(70)) look.glow_color = colour(c.glow);
    look.glow_intensity = static_cast<float>(40 + dice.below(61)) / 100.0f;
    // Whole percents, as the sliders of the window. Two throws: more of them near the middle.
    const size_t reach = static_cast<size_t>(std::lround(kSliderReach * 100.0f));
    for (const std::string& name : c.sliders) {
        const int percent = 50 + static_cast<int>(dice.below(reach + 1)) - static_cast<int>(dice.below(reach + 1));
        if (percent != 50) look.sliders[name] = static_cast<float>(percent) / 100.0f;
    }
    return look;
}

std::array<uint32_t, 4> random_dyes(const cmap::Palette* palette, Dice& dice) {
    constexpr uint32_t kDyeRemover = 1;
    std::vector<uint32_t> all;
    if (palette)
        for (const cmap::PaletteColor& c : palette->colors)
            if (c.id > kDyeRemover && !c.materials.empty()) all.push_back(c.id);
    if (all.empty()) return {};
    std::array<uint32_t, 4> out{dice.one_of(all), dice.one_of(all), dice.one_of(all), 0};
    out[3] = out[0];   // three colours are enough for one set
    return out;
}

} // namespace castlemist::ui::char_editor
