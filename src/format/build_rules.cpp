/// @file
/// @brief What goes together in a build, and how one is changed (castlemist/format/build_book.h).

#include "castlemist/format/build_book.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace castlemist::build {

namespace {

constexpr uint8_t kRevenant = BuildLink::kRevenant, kElementalist = 6;

/// Two numbers for one skill, the Elite Mortar Kit: every link seen that the game itself made has
/// the first one, the web API names the second.
constexpr uint16_t kMortarKit = 4857, kMortarKitOfTheApi = 408;

/// The five numbers of a revenant's bar: the same for every legend.
std::array<uint16_t, kSlots> revenant_bar(const Book& book) {
    std::array<uint16_t, kSlots> out{};
    size_t utility = 1;
    for (const Skill& s : book.skills) {   // by number
        if (s.profession != kRevenant || s.legend != 2) continue;
        if (s.use == Use::Heal) out[0] = s.palette;
        else if (s.use == Use::Elite) out[4] = s.palette;
        else if (utility < 4) out[utility++] = s.palette;
    }
    return out;
}

template <class T> bool among(const std::vector<T>& all, T v) { return std::ranges::find(all, v) != all.end(); }

/// Takes out what needs a specialization the build does not have any more.
void drop_unfit(const Book& book, BuildLink& b) {
    if (b.profession == kRevenant) {
        const std::vector<uint8_t> all = legends_for(book, b);
        for (size_t i = 0; i < 4; ++i) {
            if (!b.own[i] || among(all, b.own[i])) continue;
            const auto free = std::ranges::find_if(all, [&](uint8_t l) { return l != b.own[i ^ 1]; });
            b.own[i] = free == all.end() ? uint8_t(0) : *free;
        }
        return;
    }
    for (size_t slot = 0; slot < kSlots; ++slot)
        for (const bool water : {false, true})
            if (const Skill* s = skill_in(book, b, slot, water); s && s->spec && !has_spec(b, s->spec)) b.skills[2 * slot + water] = 0;
}

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

} // namespace

Use slot_use(size_t slot) { return slot == 0 ? Use::Heal : slot >= 4 ? Use::Elite : Use::Utility; }
const char* slot_name(size_t slot) {
    static constexpr const char* kNames[kSlots] = {"Heal", "Utility 1", "Utility 2", "Utility 3", "Elite"};
    return slot < kSlots ? kNames[slot] : "";
}
const char* element_name(uint8_t element) {
    static constexpr const char* kNames[] = {"", "Fire", "Water", "Air", "Earth"};
    return element < std::size(kNames) ? kNames[element] : "";
}

uint8_t legend_spec(const Book& book, uint8_t legend) {
    const auto it = std::ranges::find_if(book.skills, [&](const Skill& s) { return s.profession == kRevenant && s.legend == legend && s.spec; });
    return it == book.skills.end() ? uint8_t(0) : it->spec;
}

const Skill* skill_in(const Book& book, const BuildLink& b, size_t slot, bool water) {
    if (slot >= kSlots) return nullptr;
    const uint16_t palette = b.skills[2 * slot + water];
    return palette ? book.skill(palette, b.profession, b.profession == kRevenant ? b.companion(water ? 2 : 0) : uint8_t(0)) : nullptr;
}

bool has_spec(const BuildLink& b, uint8_t spec) {
    return std::ranges::any_of(b.specs, [&](const BuildLink::Spec& s) { return s.id == spec; });
}

std::vector<WeaponRow> weapon_rows(const Book& book, const BuildLink& b, uint16_t weapon, bool water) {
    std::vector<WeaponRow> out;
    const Weapon* w = book.weapon(weapon);
    if (!w) return out;
    const auto in_link = [&](uint8_t type) {
        return std::ranges::any_of(b.weapons, [&](uint16_t p) {
            const Weapon* other = book.weapon(p);
            return other && other->type == type;
        });
    };
    const uint8_t rows = b.profession == kElementalist ? 4 : 1;
    for (uint8_t r = 0; r < rows; ++r) {
        WeaponRow row{static_cast<uint8_t>(rows > 1 ? r + 1 : 0), {}};
        std::array<int, 5> best{};
        for (const WeaponSkill& s : w->skills) {
            if (s.profession != b.profession || (water ? !s.water : !s.land) || (s.element && s.element != row.element)) continue;
            // The build's own specialization first, then a skill for this place alone, then the other hand.
            // Without its specialization a weapon still has skills: the last ones in the files.
            const int mine = !s.spec ? 2 : has_spec(b, s.spec) ? 3 : 1;
            const int only = s.land != s.water ? 1 : 0;
            const int hand = s.other != 0xFF ? (in_link(s.other) ? 2 : 0) : s.nothing ? 1 : 2;
            const int score = 1 + mine * 100 + only * 10 + hand;
            const size_t at = s.slot - 1u;
            if (score > best[at] || (score == best[at] && mine == 1)) best[at] = score, row.skills[at] = s.skill;
        }
        if (std::ranges::any_of(row.skills, [](uint32_t s) { return s != 0; })) out.push_back(row);
    }
    return out;
}

// ------------------------------------------------------------ what can go where --

std::vector<uint8_t> specs_for(const Book& book, const BuildLink& b, size_t line) {
    std::vector<uint8_t> out;
    for (const Spec& s : book.specs)
        if (s.profession == b.profession && (line == 2 || !s.elite)) out.push_back(s.id);
    return out;
}

std::vector<const Skill*> skills_for(const Book& book, const BuildLink& b, size_t slot, bool water) {
    std::vector<const Skill*> out;
    if (b.profession == kRevenant || slot >= kSlots) return out;
    for (const Skill& s : book.skills) {
        if (s.profession != b.profession || s.use != slot_use(slot) || (water && !s.water) || (s.spec && !has_spec(b, s.spec))) continue;
        const auto same = std::ranges::find(out, s.skill, &Skill::skill);
        if (same == out.end()) out.push_back(&s);
        else if (s.palette == kMortarKit && (*same)->palette == kMortarKitOfTheApi) *same = &s;
    }
    std::ranges::stable_sort(out, {}, [](const Skill* s) { return std::pair(s->race, s->spec == 0); });   // the elite's own first
    return out;
}

std::vector<const Pet*> pets_for(const Book& book, bool water) {
    std::vector<const Pet*> out;
    for (const Pet& p : book.pets)
        if (water ? p.water : p.land) out.push_back(&p);
    return out;
}

std::vector<uint8_t> legends_for(const Book& book, const BuildLink& b) {
    std::vector<uint8_t> out;
    if (b.profession != kRevenant) return out;
    for (uint8_t l = 1; l <= chat::kLegends; ++l)
        if (const uint8_t spec = legend_spec(book, l); !spec || has_spec(b, spec)) out.push_back(l);
    return out;
}

std::vector<uint16_t> weapons_for(const Book& book, uint8_t profession) {
    std::vector<uint16_t> out;
    for (const Weapon& w : book.weapons)
        if (book.can_hold(profession, w.palette)) out.push_back(w.palette);
    return out;
}

// --------------------------------------------------------------------- changes --

BuildLink new_build(const Book& book, uint8_t profession) {
    BuildLink b;
    b.profession = profession;
    if (profession != kRevenant) return b;
    if (const std::vector<uint8_t> all = legends_for(book, b); !all.empty()) b = with_legend(book, b, 0, all.front());
    return b;
}

BuildLink with_spec(const Book& book, BuildLink b, size_t line, uint8_t spec) {
    if (line >= b.specs.size() || b.specs[line].id == spec) return b;
    if (spec && !among(specs_for(book, b, line), spec)) return b;
    const auto there = spec ? std::ranges::find(b.specs, spec, &BuildLink::Spec::id) : b.specs.end();
    if (there == b.specs.end()) {
        b.specs[line] = {spec, {}};
    } else {
        // The two change places. An elite one only goes in the third line, so it makes room instead.
        const Spec* mine = book.spec(b.specs[line].id);
        std::swap(*there, b.specs[line]);
        if (mine && mine->elite) *there = {};
    }
    drop_unfit(book, b);
    return b;
}

BuildLink with_trait(BuildLink b, size_t line, size_t column, size_t row) {
    if (line >= b.specs.size() || column > 2 || row > 2 || !b.specs[line].id) return b;
    uint8_t& pick = b.specs[line].picks[column];
    const auto now = static_cast<uint8_t>(row + 1);
    pick = pick == now ? uint8_t(0) : now;
    return b;
}

BuildLink with_skill(const Book& book, BuildLink b, size_t slot, bool water, uint16_t palette) {
    if (slot >= kSlots) return b;
    uint16_t& here = b.skills[2 * slot + water];
    if (here == palette) return b;
    if (b.profession == kRevenant) {
        // Only the order of the three utilities is the player's.
        for (size_t k = 1; k <= 3 && slot >= 1 && slot <= 3 && palette; ++k)
            if (b.skills[2 * k + water] == palette) {
                std::swap(b.skills[2 * k + water], here);
                break;
            }
        return b;
    }
    if (palette) {
        const Skill* s = book.skill(palette, b.profession);
        if (!s || s->use != slot_use(slot) || (water && !s->water) || (s->spec && !has_spec(b, s->spec))) return b;
        for (size_t k = 0; k < kSlots; ++k) {
            const Skill* there = k == slot ? nullptr : skill_in(book, b, k, water);
            if (!there || there->skill != s->skill) continue;
            std::swap(b.skills[2 * k + water], here);
            return b;
        }
    }
    here = palette;
    return b;
}

BuildLink with_pet(const Book& book, BuildLink b, size_t place, uint8_t pet) {
    if (b.profession != BuildLink::kRanger || place > 3) return b;
    if (pet) {
        const Pet* p = book.pet(pet);
        if (!p || !(place > 1 ? p->water : p->land)) return b;
        if (b.own[place ^ 1] == pet) b.own[place ^ 1] = b.own[place];
    }
    b.own[place] = pet;
    return b;
}

BuildLink with_legend(const Book& book, BuildLink b, size_t place, uint8_t legend) {
    if (b.profession != kRevenant || place > 3) return b;
    const std::vector<uint8_t> all = legends_for(book, b);
    if (!among(all, legend)) return b;
    const bool water = place > 1;
    const size_t resting = water ? 3 : 0;
    if (b.own[place] && b.own[place ^ 1] == legend) {
        // The two change places, each with its own order of the utilities.
        std::swap(b.own[place], b.own[place ^ 1]);
        for (size_t i = 0; i < 3; ++i) {
            const uint16_t was = b.inactive(resting + i);
            b.set_inactive(resting + i, b.skills[2 * (i + 1) + water]);
            b.skills[2 * (i + 1) + water] = was;
        }
        return b;
    }
    if (!b.own[place ^ 1]) {   // they come in pairs
        const auto other = std::ranges::find_if(all, [&](uint8_t l) { return l != legend; });
        if (other != all.end()) b.own[place ^ 1] = *other;
    }
    b.own[place] = legend;
    // The skills come with them: every legend has its own under the same five numbers.
    const std::array<uint16_t, kSlots> bar = revenant_bar(book);
    if (!b.skills[water])
        for (size_t i = 0; i < kSlots; ++i) b.skills[2 * i + water] = bar[i];
    if (!b.inactive(resting))
        for (size_t i = 0; i < 3; ++i) b.set_inactive(resting + i, bar[i + 1]);
    return b;
}

BuildLink with_weapon(const Book& book, BuildLink b, uint16_t weapon) {
    if (std::erase(b.weapons, weapon)) {
        b.variants.clear();   // they are a weapon's
        return b;
    }
    if (b.weapons.size() >= BuildLink::kMostWeapons || !book.can_hold(b.profession, weapon)) return b;
    b.weapons.push_back(weapon);
    b.lists = true;
    return b;
}

std::vector<std::string> problems(const Book& book, const BuildLink& b) {
    std::vector<std::string> out;
    if (!chat::profession_name(b.profession)) return {"The link names a profession the game does not have."};
    for (size_t i = 0; i < b.specs.size(); ++i) {
        const uint8_t id = b.specs[i].id;
        const std::string line = "Specialization " + std::to_string(i + 1);
        if (!id) {
            if (b.specs[i].picks != std::array<uint8_t, 3>{}) out.push_back(line + " is empty but has traits.");
            continue;
        }
        const Spec* s = book.spec(id);
        if (!s) out.push_back(line + " is not in your game files.");
        else if (s->profession != b.profession) out.push_back(line + " belongs to another profession.");
        else if (s->elite && i != 2) out.push_back(line + " is an elite one. Those only go in the third line.");
        for (size_t k = 0; k < i; ++k)
            if (b.specs[k].id == id) out.push_back(line + " is in the build twice.");
    }
    for (const bool water : {false, true})
        for (size_t slot = 0; slot < kSlots; ++slot) {
            if (!b.skills[2 * slot + water]) continue;
            const std::string place = std::string(slot_name(slot)) + (water ? " under water" : "");
            const Skill* s = skill_in(book, b, slot, water);
            if (!s) {
                out.push_back(place + " has a skill this profession cannot pick.");
                continue;
            }
            if (s->use != slot_use(slot)) out.push_back(place + " has a skill that does not go there.");
            if (s->spec && !has_spec(b, s->spec) && b.profession != kRevenant) out.push_back(place + " needs an elite specialization that is not in the build.");
            if (water && !s->water && b.profession != kRevenant) out.push_back(place + " has a skill that does not work under water.");
            for (size_t k = 0; k < slot; ++k)
                if (const Skill* t = skill_in(book, b, k, water); t && t->skill == s->skill) out.push_back(place + " has the same skill as another place.");
        }
    const bool ranger = b.profession == BuildLink::kRanger;
    for (size_t i = 0; i < 4 && (ranger || b.profession == kRevenant); ++i) {
        const uint8_t v = b.companion(i);
        if (!v) continue;
        const std::string what = (ranger ? "Pet " : "Legend ") + std::to_string(i % 2 + 1) + (i > 1 ? " under water" : "");
        if (ranger) {
            const Pet* p = book.pet(v);
            if (!p) out.push_back(what + " is not in your game files.");
            else if (!(i > 1 ? p->water : p->land)) out.push_back(what + " cannot go there.");
        } else if (!chat::legend(v)) {
            out.push_back(what + " is not one the game has.");
        } else if (const uint8_t spec = legend_spec(book, v); spec && !has_spec(b, spec)) {
            out.push_back(what + " needs an elite specialization that is not in the build.");
        }
        if (i % 2 && b.companion(i - 1) == v) out.push_back(what + " is there twice.");
    }
    for (const uint16_t w : b.weapons)
        if (!book.can_hold(b.profession, w))
            out.push_back((chat::weapon_name(w) ? std::string(chat::weapon_name(w)) : "Weapon " + std::to_string(w)) + " is no weapon of this profession.");
    return out;
}

// ---------------------------------------------------------------------- pasted --

Pasted read_pasted(const std::string& text) {
    std::string t = trimmed(text);
    if (t.empty()) return {};
    // Also out of a sentence or a guide: the first build link in it, else the first link.
    std::string link;
    for (size_t from = t.find("[&"); from != std::string::npos; from = t.find("[&", from + 2)) {
        const size_t to = t.find(']', from);
        if (to == std::string::npos) {
            if (link.empty()) return {std::nullopt, "The end of the link is missing. Copy it again, with the ] at its end."};
            break;
        }
        const std::string one = t.substr(from, to - from + 1);
        const bool a_build = one.starts_with("[&DQ");
        if (link.empty() || a_build) link = one;
        if (a_build) break;
    }
    if (!link.empty()) t = link;
    const chat::Decoded d = chat::decode(t);
    if (!d.raw.empty() && d.raw[0] == chat::kBuildLink) {
        if (!d.ok || !d.build) return {std::nullopt, "This build link is cut short. Copy it again, all of it."};
        if (!d.refused.empty()) return {std::nullopt, "The game would not take this link. " + d.refused};
        return {d.build, {}};
    }
    if (d.ok && !link.empty()) return {std::nullopt, std::string("This is no build. It is a link of another kind: ") + chat::header_name(d.header) + "."};
    return {std::nullopt, "This is no build link. One starts with [&DQ and ends with ]."};
}

bool is_build_link(const std::string& text) {
    const std::string t = trimmed(text);
    return t.starts_with("[&DQ") && t.find(']') == t.size() - 1 && read_pasted(t).build.has_value();
}

} // namespace castlemist::build
