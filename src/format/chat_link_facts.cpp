/// @file
/// @brief What the numbers in a build link stand for (castlemist/format/chat_link_facts.h).

#include "castlemist/format/chat_link_facts.h"

#include <algorithm>
#include <iterator>
#include <tuple>

namespace castlemist::chat {

namespace {
template <class T> const T* by_id(const std::vector<T>& rows, uint32_t id) {
    const auto it = std::lower_bound(rows.begin(), rows.end(), id, [](const T& r, uint32_t v) { return r.id < v; });
    return it != rows.end() && it->id == id ? &*it : nullptr;
}
} // namespace

const Legend* legend(uint8_t code) {
    static constexpr Legend kAll[kLegends] = {
        {"Legendary Dragon Stance", 28085}, {"Legendary Assassin Stance", 28134}, {"Legendary Dwarf Stance", 28419},
        {"Legendary Demon Stance", 28494}, {"Legendary Renegade Stance", 41858}, {"Legendary Centaur Stance", 28195},
        {"Legendary Alliance Stance", 62749}, {"Legendary Entity Stance", 76610}};
    return code >= 1 && code <= kLegends ? &kAll[code - 1] : nullptr;
}

const LinkFacts::Skill* LinkFacts::skill(uint16_t palette, uint8_t profession, uint8_t legend) const {
    const auto find = [&](uint8_t prof, uint8_t leg) -> const Skill* {
        const std::tuple key(palette, prof, leg);
        const auto it = std::lower_bound(skills.begin(), skills.end(), key,
                                         [](const Skill& s, const auto& k) { return std::tie(s.palette, s.profession, s.legend) < k; });
        return it != skills.end() && std::tie(it->palette, it->profession, it->legend) == key ? &*it : nullptr;
    };
    if (legend)
        if (const Skill* s = find(profession, legend)) return s;
    if (const Skill* s = find(profession, 0)) return s;
    return find(0, 0);
}

bool LinkFacts::by_legend(uint16_t palette, uint8_t profession) const {
    return std::ranges::any_of(skills, [&](const Skill& s) { return s.palette == palette && s.profession == profession && s.legend; });
}

const LinkFacts::Specialization* LinkFacts::specialization(uint32_t id) const { return by_id(specializations, id); }
const LinkFacts::Text* LinkFacts::pet(uint32_t id) const { return by_id(pets, id); }
const LinkFacts::Objective* LinkFacts::objective(uint32_t id) const { return by_id(objectives, id); }

} // namespace castlemist::chat
