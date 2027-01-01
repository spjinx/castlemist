/// @file
/// @brief The small part of a tooltip kept for the skill list and side-by-side view.

#include "castlemist/format/skill_search.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace castlemist::skills {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}

std::string slot(const tooltip::SkillPlace& p) {
    switch (p.kind) {
    case 1: return "Elite";
    case 2: return p.slot >= 3 && p.slot <= 7 ? "Weapon " + std::to_string(p.slot - 2) : "Weapon";
    case 4: return "Heal";
    case 6: return "Pet";
    case 7: return p.slot >= 9 && p.slot <= 13 ? "Profession " + std::to_string(p.slot - 8) : "Profession";
    case 9: return "Utility";
    case 10: return "Tool belt";
    default: return {};
    }
}

std::string field(uint32_t n) {
    static constexpr const char* names[] = {"Air", "Dark", "Fire", "Ice", "Light", "Lightning", "Poison", "Smoke", "Ethereal", "Water"};
    return n < std::size(names) ? names[n] : "";
}

std::string finisher(uint32_t n) {
    static constexpr const char* names[] = {"Blast", "Blast", "Leap", "Projectile", "Blast", "Projectile", "Whirl"};
    return n < std::size(names) ? names[n] : "";
}

/// The game's buff lines use short names. These are the longer or shorter words people type.
const char* other_words(const std::string& buff) {
    static constexpr std::pair<const char*, const char*> words[] = {
        {"regen", "\nregeneration"}, {"cripple", "\ncrippled"}, {"poison", "\npoisoned"}, {"immobilize", "\nimmobilized\nimmobile"},
        {"blindness", "\nblind\nblinded"}, {"chilled", "\nchill"}, {"burning", "\nburn"}, {"bleeding", "\nbleed"}};
    for (const auto& [name, more] : words)
        if (buff == name) return more;
    return "";
}

bool has_any(const std::string& text, std::initializer_list<const char*> phrases) {
    return std::ranges::any_of(phrases, [&](const char* s) { return text.find(s) != std::string::npos; });
}

} // namespace

std::string shown_tag(const std::string& tag) {
    static constexpr std::pair<const char*, const char*> full[] = {
        {"Regen", "Regeneration"}, {"Cripple", "Crippled"}, {"Immobilize", "Immobile"}, {"Poison", "Poisoned"}};
    for (const auto& [name, word] : full)
        if (tag == name) return tag + " / " + word;
    return tag;
}

Skill describe(const tooltip::Tooltip& t, int cast_ms) {
    using namespace tooltip;
    Skill s;
    s.name = t.title();
    const auto tag = [&](const std::string& text, Group group = Group::Action) {
        if (text.empty() || std::ranges::find(s.tags, text) != s.tags.end()) return false;
        s.tags.push_back(text);
        s.groups.push_back(group);
        s.words += "\n" + lower(text);
        return true;
    };
    for (const auto& p : t.places) {
        for (const auto& text : {p.profession, p.weapon, slot(p)})
            if (tag(text, Group::Bar)) s.lines.push_back({text, text, {}});
    }
    if (t.instant) cast_ms = 0;
    if (cast_ms >= 0) {
        char seconds[40];
        std::snprintf(seconds, sizeof seconds, "Cast time: %g s", cast_ms / 1000.0);
        tag("Cast time");
        s.lines.push_back({"cast", seconds, cast_ms});
    }
    for (const auto& c : t.corner) {
        if (c.what == Corner::What::Recharge) tag("Recharge");
        if (c.what <= Corner::What::Upkeep) tag("Cost");
        s.lines.push_back({"corner:" + c.label, c.label + ": " + c.value, c.number});
    }
    for (const auto& l : t.lines) {
        std::string label = l.label.substr(0, l.label.find('('));
        while (!label.empty() && label.back() == ' ') label.pop_back();
        const auto low = lower(label);
        std::optional<double> n = l.amount;
        std::string key = label;
        switch (l.kind) {
        case kBuff: case kBuffFrom: case kBuffList:
            key = "buff:" + std::to_string(l.link_id);
            if (l.buff_group == 0 || l.buff_group == 2) {
                tag(label, l.buff_group == 0 ? Group::Boon : Group::Condition);
                s.words += l.buff_group == 0 ? "\nboon" : "\ncondition";
                s.words += other_words(low);
            }
            if (low == "stealth" || low == "superspeed") tag(label);   // neither boon nor condition
            if (low == "aegis" || low == "block") tag("Block");
            break;
        case kComboField: case kField:
            if (const auto f = field(l.attribute); !f.empty()) tag(f + " field", Group::Combo);
            key = "field:" + l.value;
            break;
        case kComboFinisher: case kFinisher:
            if (const auto f = finisher(l.attribute); !f.empty()) tag(f + " finisher", Group::Combo);
            key = "finisher:" + l.value;
            break;
        case kStunBreak: tag("Stun break"); break;
        case kEvade: tag("Evade"); break;
        case kRange: tag("Range"); break;
        case kDamage: tag("Damage"); break;
        case kAttribute: case kHeal:
            if (low.find("heal") != std::string::npos) tag("Healing");
            break;
        case kNumber:
            if (low.find("targets") != std::string::npos) tag("Targets");
            break;
        }
        if (has_any(low, {"block duration", "block time"}) || low == "block") tag("Block");
        if (has_any(low, {"leap distance", "shadowstep", "dash distance", "travel distance", "movement distance"})) tag("Movement");
        if (low.find("summon") != std::string::npos) tag("Summons");
        if (!l.numbers.empty() && (l.kind == kDistance || l.kind == kTime || l.kind == kNumber || l.kind == kRange ||
                                   l.kind == kEvade || l.kind == kDefiance || (l.kind >= 8 && l.kind <= 10)))
            n = l.numbers.front();
        std::string text = l.stacks > 1 ? std::to_string(l.stacks) + "x " : "";
        text += l.text;
        if (text.empty()) continue;
        if (!l.section.empty()) text = l.section + " · " + text;
        if (!l.condition.empty()) text += " (" + l.condition + ")";
        s.lines.push_back({l.section + "\n" + key + "\n" + l.condition, std::move(text), n});
    }
    // Some actions have no line of their own. Keep the wording that gave the hint.
    const std::string desc = " " + lower(t.text);
    const auto hint = [&](const char* name, std::initializer_list<const char*> phrases) {
        if (has_any(desc, phrases) && tag(name))
            s.lines.push_back({name, std::string(name) + " (from description)", {}});
    };
    hint("Block", {" block attacks", " block the next", " block incoming", " blocking attacks"});
    hint("Movement", {" leap ", " teleport ", " shadowstep ", " dash ", " rush forward", " roll backward", " charge forward"});
    hint("Summons", {" summon ", " conjure a phantasm", " create a clone"});
    return s;
}

Table read(tooltip::Tooltips& tips, const Times& times, const std::function<bool()>& stop, std::span<const uint32_t> ids) {
    Table table;
    std::vector<uint32_t> all;
    if (ids.empty()) {
        all = tips.ids(tooltip::kSkill);
        ids = all;
    }
    table.reserve(ids.size());
    tooltip::Options opt;
    if (times) opt.evade = [&](uint64_t seq, uint64_t clip) { return times(seq, clip).evade_ms; };
    for (const auto id : ids) {
        if (stop && stop()) return {};
        const auto t = tips.make(tooltip::kSkill, id, opt);
        if (!t.found || t.buff) continue;
        const auto time = times ? times(t.sequence, t.clip) : Timing{};
        table.emplace(id, describe(t, time.cast_ms));
    }
    return table;
}

std::vector<std::string> terms(std::span<const std::string> words) {
    std::vector<std::string> out;
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = lower(words[i]);
        if (i + 1 < words.size()) {
            const auto next = lower(words[i + 1]);
            bool pair = (w == "stun" && next == "break") || (w == "cast" && next == "time");
            for (uint32_t j = 0; j < 10 && !pair; ++j)
                pair = (next == "field" && w == lower(field(j))) || (next == "finisher" && w == lower(finisher(j)));
            if (pair) w += " " + next, ++i;
        }
        out.push_back(std::move(w));
    }
    return out;
}

bool matches(const Skill* skill, std::string_view key, std::span<const std::string> words, std::span<const std::string> filters) {
    for (const auto& f : filters)
        if (!skill || std::ranges::find(skill->tags, f) == skill->tags.end()) return false;
    for (const auto& w : words) {
        if (key.find(w) != std::string_view::npos) continue;
        if (!skill) return false;
        const std::string_view facts = skill->words;
        size_t at = facts.find(w);
        while (at != facts.npos && ((at && facts[at - 1] != '\n' && facts[at - 1] != ' ') ||
               (at + w.size() < facts.size() && facts[at + w.size()] != '\n' && facts[at + w.size()] != ' ')))
            at = facts.find(w, at + 1);
        if (at == facts.npos) return false;
    }
    return true;
}

std::vector<Pair> compare(const Skill& left, const Skill& right) {
    std::vector<Pair> out;
    std::vector<bool> used(right.lines.size());
    for (const auto& a : left.lines) {
        Pair p{a.text, {}};
        for (size_t i = 0; i < right.lines.size(); ++i) {
            const auto& b = right.lines[i];
            if (used[i] || b.key != a.key) continue;
            used[i] = true;
            p.right = b.text;
            if (a.number && b.number) p.higher = (*b.number > *a.number) - (*a.number > *b.number);
            break;
        }
        out.push_back(std::move(p));
    }
    for (size_t i = 0; i < right.lines.size(); ++i)
        if (!used[i]) out.push_back({{}, right.lines[i].text});
    return out;
}

} // namespace castlemist::skills
