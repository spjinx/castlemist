/// @file
/// @brief The Skill preview's lists and its clock (castlemist/ui/shell_skills.h): no window, no archive.

#include "castlemist/ui/shell_skills.h"

#include "detail/app_state.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

#include "castlemist/format/chat_link_list.h"
#include "castlemist/ui/shell_chat_links.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;

namespace {

bool something_to_play(const fx::BookSkill& s) { return s.sequence[0] || s.sequence[1] || !s.parts.empty(); }

} // namespace

const std::vector<SkillWeapon>& skill_weapons() {
    static const std::vector<SkillWeapon> all = {
        {4, "Axe", 'w'}, {5, "Dagger", 'w'}, {13, "Focus", 'w', false, true}, {6, "Greatsword", 'g', true},
        {1, "Hammer", 'h', true}, {20, "Harpoon gun", 'r', true}, {2, "Longbow", 'b', true}, {7, "Mace", 'w'},
        {8, "Pistol", 'w'}, {10, "Rifle", 'r', true}, {11, "Scepter", 'w'}, {16, "Shield", 'w', false, true},
        {3, "Short bow", 'b', true}, {19, "Spear", 'l', true}, {12, "Staff", 's', true}, {0, "Sword", 'w'},
        {14, "Torch", 'w', false, true}, {21, "Trident", 's', true}, {15, "Warhorn", 'w', false, true}};
    return all;
}

const SkillWeapon* skill_weapon(uint8_t type) {
    for (const SkillWeapon& w : skill_weapons())
        if (w.type == type) return &w;
    return nullptr;
}

const char* skill_profession(int profession) {
    static constexpr const char* kNames[] = {"Guardian", "Warrior", "Engineer", "Ranger", "Thief", "Elementalist", "Mesmer", "Necromancer", "Revenant"};
    return profession >= 1 && profession <= 9 ? kNames[profession - 1] : "";
}

SkillList list_skills(const fx::SkillBook& book, const ContentName& name, const std::function<uint16_t(uint32_t)>& professions) {
    SkillList out;
    std::map<uint32_t, std::vector<const fx::BookSlot*>> slots;
    for (const fx::BookSlot& s : book.slots) slots[s.skill].push_back(&s);
    std::map<uint32_t, std::pair<uint32_t, int>> hit_of;   // a later hit -> the first one, its number
    for (const auto& [skill, rows] : slots) {
        const std::vector<uint32_t> chain = book.chain_of(skill);
        for (size_t i = 1; i < chain.size(); ++i) hit_of.try_emplace(chain[i], chain.front(), static_cast<int>(i) + 1);
    }
    const auto entry = [&](const fx::BookSkill& s, const std::string& text) {
        SkillEntry e;
        e.skill = s.id;
        e.name = text;
        const auto hit = hit_of.find(s.id);
        const bool later = hit != hit_of.end();
        if (const auto at = slots.find(later && !slots.contains(s.id) ? hit->second.first : s.id); at != slots.end()) {
            std::string who, what;
            for (const fx::BookSlot* b : at->second) {
                if (b->profession >= 1 && b->profession <= 9 && !(e.professions >> (b->profession - 1) & 1)) {
                    e.professions |= static_cast<uint16_t>(1u << (b->profession - 1));
                    who += (who.empty() ? "" : ", ") + std::string(skill_profession(b->profession));
                }
                if (b->weapon < 32) e.weapons |= 1u << b->weapon;
                if (const SkillWeapon* w = skill_weapon(b->weapon); w && what.empty()) {
                    what = lower_text(w->name) + " " + std::to_string(b->slot);
                    e.order = static_cast<uint16_t>(b->element * 256 + b->slot * 16);
                }
            }
            if (later) what += ", hit " + std::to_string(hit->second.second), e.order = static_cast<uint16_t>(e.order + hit->second.second);
            e.about = who + (who.empty() || what.empty() ? "" : ", ") + what;
        } else if (professions) {
            e.professions = professions(s.id);
            for (int p = 1; p <= 9; ++p)
                if (e.professions >> (p - 1) & 1) e.about += (e.about.empty() ? "" : ", ") + std::string(skill_profession(p));
        }
        e.key = lower_text(e.name + "\n" + e.about);
        return e;
    };
    std::set<uint32_t> of_creatures;
    for (const fx::BookCreature& c : book.creatures) {
        std::string who;
        for (const uint32_t id : c.skills) {
            const fx::BookSkill* s = book.find(id);
            if (!s || !something_to_play(*s) || s->buff) continue;
            const std::string text = name(kSkillType, id);
            if (text.empty()) continue;
            if (who.empty()) who = name(kCreatureType, c.id);
            if (who.empty()) break;   // thousands of "Creature 123" help nobody
            SkillEntry e;
            e.skill = id;
            e.creature = c.id;
            e.name = text;
            e.about = who;
            e.key = lower_text(text + "\n" + who);
            out.entries.push_back(std::move(e));
            of_creatures.insert(id);
        }
    }
    // A creature's skill has its row above, with the creature; the others stand for themselves.
    for (const fx::BookSkill& s : book.skills) {
        if (!something_to_play(s) || (s.buff && !s.sequence[0])) continue;
        const std::string text = name(kSkillType, s.id);
        if (text.empty()) continue;
        SkillEntry e = entry(s, text);
        if (!e.professions && !e.weapons && of_creatures.contains(s.id)) continue;
        out.entries.push_back(std::move(e));
    }
    std::vector<std::string> sort(out.entries.size());
    std::vector<uint32_t> order(out.entries.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<uint32_t>(i), sort[i] = lower_text(out.entries[i].name);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return sort[a] < sort[b]; });
    std::vector<SkillEntry> sorted;
    sorted.reserve(order.size());
    for (const uint32_t i : order) sorted.push_back(std::move(out.entries[i]));
    out.entries = std::move(sorted);
    return out;
}

std::vector<uint32_t> find_skills(const SkillList& list, const SkillQuery& q, uint32_t* id, bool include_unlisted) {
    std::vector<uint32_t> out;
    if (id) *id = 0;
    LinkSearch s = parse_link_search(q.typed);
    const auto& all = list.entries;
    const auto by_id = [&](uint32_t want) {
        // The player's row of it before the creatures'.
        for (const bool creature : {false, true})
            for (uint32_t i = 0; i < all.size(); ++i)
                if (all[i].skill == want && (all[i].creature != 0) == creature) out.push_back(i);
        if (id) *id = want;
    };
    if (s.by == LinkSearch::By::OtherLink) return out;
    if (s.by == LinkSearch::By::Link) {
        if (chat::link_kinds()[static_cast<size_t>(s.kind)].type == kSkillType) by_id(s.id);
        return out;
    }
    if (s.by == LinkSearch::By::Id) by_id(s.id);
    const auto terms = skills::terms(s.words);
    const size_t first = out.size();
    const auto& weapons = skill_weapons();
    const size_t at = static_cast<size_t>(std::max(0, q.weapon - SkillQuery::kNoWeapon - 1));
    for (uint32_t i = 0; i < all.size(); ++i) {
        const SkillEntry& e = all[i];
        if (q.who == SkillQuery::Creatures ? !e.creature : e.creature != 0) continue;
        if (q.who >= 1 && q.who <= 9 && !(e.professions >> (q.who - 1) & 1)) continue;
        if (q.who != SkillQuery::Creatures) {
            if (q.weapon == SkillQuery::kNoWeapon && e.weapons) continue;
            if (q.weapon > SkillQuery::kNoWeapon && (at >= weapons.size() || !(e.weapons >> weapons[at].type & 1))) continue;
        }
        if (!include_unlisted && e.facts_only && terms.empty() && q.filters.empty()) continue;
        const skills::Skill* facts = nullptr;
        if (list.facts) {
            const auto it = list.facts->find(e.skill);
            if (it != list.facts->end()) facts = &it->second;
        }
        if (!skills::matches(facts, e.key, terms, q.filters)) continue;
        if (std::find(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(first), i) == out.begin() + static_cast<std::ptrdiff_t>(first)) out.push_back(i);
    }
    // One weapon of one profession: as on the skill bar.
    if (q.who >= 1 && q.who <= 9 && q.weapon > SkillQuery::kNoWeapon)
        std::ranges::stable_sort(out, [&](uint32_t a, uint32_t b) { return all[a].order < all[b].order; });
    return out;
}

SkillHands hands_for(const fx::SkillBook& book, uint32_t skill, int profession) {
    SkillHands h;
    const fx::BookSlot* best = nullptr;
    for (const fx::BookSlot* s : book.slots_of(skill))
        if (skill_weapon(s->weapon) && (!best || (profession && s->profession == profession && best->profession != profession))) best = s;
    if (!best) return h;
    const SkillWeapon& w = *skill_weapon(best->weapon);
    h.stance = w.stance;
    // The skills of the fourth and fifth place are the off hand's.
    if (w.off_only || (!w.two_handed && best->slot >= 4)) h.off = w.type;
    else h.main = w.type;
    return h;
}

bool SkillClock::step(double dt) {
    if (!playing || total <= 0) return false;
    at += dt * static_cast<double>(speed);
    if (at < total + (loop ? kRest * static_cast<double>(speed) : 0)) return false;
    if (loop) {
        at = 0;
        return true;
    }
    at = total;
    playing = false;
    return false;
}

std::string skill_seconds(double s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f s", std::max(0.0, s));
    return b;
}

} // namespace castlemist::ui::shell
