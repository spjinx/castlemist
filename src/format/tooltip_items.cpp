/// @file
/// @brief The tooltips of items (castlemist/format/tooltip.h): strength, defense, attributes,
///        rune, sigil and food texts, and who may use them.
///
/// Rules and offsets: docs/research/gw2-engine-skill-numbers.md, "Items".

#include "tooltip_impl.h"

#include <algorithm>
#include <cmath>

namespace castlemist::tooltip {

using namespace detail;

namespace {

#include "tooltip_tables.inc"

constexpr uint32_t kArmor = 0, kBack = 2, kTrinket = 21, kUpgrade = 23, kWeapon = 24;   // item types
constexpr uint32_t kRuneType = 238, kStatType = 37, kSkinType = 66;

// Words of the game, by text number.
enum : uint32_t { kTDefense = 46816, kTStrength = 48694, kTLevel = 48398, kTScales = 633455, kTBackItem = 246095, kTGainNumber = 0xc1dc };
constexpr uint32_t kRarityNames[] = {48078, 46655, 46343, 49144, 48590, 47342, 231242, 46313};
constexpr uint32_t kWeightNames[] = {0, 238427, 238429, 238428};
constexpr uint32_t kSlotNames[] = {166944, 21118, 57332, 28108, 47887, 17764, 48597};
constexpr uint32_t kTrinketNames[] = {48112, 46639, 47229};
constexpr uint32_t kWeaponNames[] = {23756, 47026, 23744, 23745, 47093, 23746, 23748, 47005, 19759, 0, 47169, 46333,
                                     46743, 23747, 21383, 47108, 19907, 0, 46981, 47586, 23883, 47180, 46714, 0};
/// Who may use an item, by bit: two sexes, five races, nine professions.
constexpr uint32_t kUserNames[] = {47741, 49262, 48155, 46614, 47238, 47538, 47812, 48914, 48987, 47839, 46618, 48262, 47529, 46906, 46782, 394235};
constexpr uint32_t kTwoHands = 1u << 1 | 1u << 2 | 1u << 3 | 1u << 6 | 1u << 10 | 1u << 12 | 1u << 19 | 1u << 20 | 1u << 21;
constexpr uint32_t kAttributeNames[] = {0xb4f7, 0xb757, 0xb737, 0xb972, 0xbbd4, 0x484d5, 0xc21b, 0xc21c, 0x88792, 0x88a1c, 0x38843, 0xf8e7b};

template <size_t N> uint32_t row(const uint32_t (&a)[N], uint32_t i) { return i < N ? a[i] : 0; }
double up(double v) { return std::ceil(v - 1e-4); }
At of_type(At a, uint32_t type) {
    const cntc::Object* o = a ? a.object() : nullptr;
    return o && o->type == type ? a : At{};
}
/// The attribute a buff's change adds to, 0 for another kind of change.
uint32_t attribute_of(uint32_t change) {
    switch (change) {
    case 0x0e: case 0x0f: case 0x1d: return 1;
    case 0x10: case 0x11: case 0x1e: return 2;
    case 0x12: case 0x13: case 0x1f: return 3;
    case 0x14: case 0x15: case 0x20: return 4;
    case 0x0a: case 0x0b: case 0x1b: return 5;
    case 0x0c: case 0x0d: case 0x1c: return 6;
    case 0x06: case 0x07: case 0x19: return 7;
    case 0x04: case 0x05: case 0x18: return 8;
    case 0x08: case 0x09: case 0x1a: return 9;
    default: return 0;
    }
}
/// Where the part of an item type holds its stat set and the upgrade it comes with, 0 for nowhere.
uint32_t stats_at(uint32_t type) { return type == kWeapon ? 96 : type == kArmor ? 56 : type == kTrinket || type == kBack ? 40 : 0; }
uint32_t upgrade_at(uint32_t type) { return type == kWeapon ? 128 : type == kArmor ? 88 : type == kTrinket || type == kBack ? 72 : 0; }

} // namespace

std::string Tooltips::Impl::item_name(At o, bool* locked, uint32_t* text) {
    const uint32_t type = o.u32(44), own = o.u32(128);
    const At part = packs.follow(o, 48);
    const bool worn = type == kWeapon || type == kArmor || type == kBack;
    const At skin = part && worn ? of_type(packs.follow(part, 0), kSkinType) : At{};
    const uint32_t from = own ? own : skin.u32(104), look = skin.u32(80);
    bool shut = false;
    const std::string pattern = stored(from, &shut);
    if (locked) *locked = shut;
    if (text) *text = from;
    if (pattern.empty()) return {};

    std::string before, behind;
    if (const At set = part && stats_at(type) ? of_type(packs.follow(part, stats_at(type)), kStatType) : At{}; set && !own && !(look >> 4 & 1)) {
        const size_t end = pattern[0] == '[' ? pattern.find(']') : std::string::npos;
        before = form_of(stored(set.u32(44)), end == std::string::npos ? std::string() : pattern.substr(1, end - 1));
    }
    const bool hidden = own ? o.u32(56) >> 9 & 1 : look >> 5 & 1 || (look >> 4 & 1 && o.u32(56) >> 9 & 1);
    if (const At up = part && upgrade_at(type) && !hidden ? of_type(packs.follow(part, upgrade_at(type)), kItem) : At{}; up && up.u32(44) == kUpgrade)
        behind = fill_text(stored(packs.follow(up, 48).u32(8)));
    // The game's patterns have no spaces; fill_text() takes away what is too much.
    const std::string gap = language == 5 ? "" : " ";
    if (pattern.find("%str") != std::string::npos) return fill_text(pattern, {gap + before + gap, "", "", gap + behind + gap});
    return fill_text(pattern) + (behind.empty() ? "" : gap + behind);
}

void Tooltips::Impl::item(At o, Tooltip& t) {
    name_and_text(t, 0, o.u32(132));
    t.name = item_name(o, &t.name_locked, &t.name_text);
    const uint32_t type = o.u32(44), rarity = std::min(o.u32(96), 7u), needed = o.u32(116);
    t.icon = packs.file(o, 64);
    const int own_level = static_cast<int>(o.u32(76));
    const int level = std::clamp(rarity < 2 ? own_level : own_level - 1 + static_cast<int>(std::min(rarity, 5u)), 0, 100);
    const At part = packs.follow(o, 48);
    if (part && (type == kWeapon || type == kArmor || type == kBack))   // the skin's picture comes first
        if (const At skin = of_type(packs.follow(part, 0), kSkinType))
            if (const uint32_t f = packs.file(skin, 88)) t.icon = f;

    std::string section;
    const auto line = [&](int kind, uint32_t icon, std::string text, std::vector<double> numbers = {}, uint32_t word = 0) {
        Line l;
        l.kind = kind;
        l.icon = icon;
        l.value = text;
        l.text = std::move(text);
        l.numbers = std::move(numbers);
        l.attribute = word;
        l.section = section;
        l.place = static_cast<uint32_t>(t.lines.size());
        t.lines.push_back(std::move(l));
    };
    const auto about = [&](const std::string& s) {
        if (!s.empty()) t.about.push_back(s);
    };
    const auto defense = [&](double share) {
        const double v = up(kItemDefense[level] * share * double{kRarityDefense[rarity]});
        if (v > 0) line(kDefense, 0, fill(kTDefense, {whole(v)}), {v});
    };
    /// What a buff gives, a line for each change.
    const auto bonus = [&](At buff) {
        const At first = packs.follow(packs.follow(buff, 96), 32);
        const bool said = !stored(packs.follow(first, 0).u32(16)).empty() || !stored(packs.follow(first, 8).u32(52)).empty();   // in words of its own
        const std::vector<Change> all = said ? std::vector<Change>{} : changes(buff, 1, 0, false);
        for (const Change& c : all) line(kItemAttribute, 0, c.text, {c.value});
        if (all.empty())
            if (const std::string s = buff_text(buff, 1, 0, true); !s.empty()) line(kBonus, 0, s);
    };
    /// The attributes a stat set shares out, and what its buff adds.
    const auto stats = [&](At set, double share) {
        if (!set || !set.object() || set.object()->type != kStatType) return;
        const double budget = attribute_budget(level) * double{kRarityAttributes[rarity]} * share;
        const List l = packs.list(set, 48, 8);
        std::vector<std::pair<uint32_t, double>> sums;
        for (uint32_t i = 0; i < l.count; ++i) sums.emplace_back(l[i].u32(), std::max(1.0, std::floor(budget * l[i].f32(4) + 0.5)));
        const At buff = packs.follow(set, 80);
        std::vector<Change> rest;
        if (buff && l.count)   // what its buff adds counts into the same lines
            for (Change& c : changes(buff, 1, 0, false)) {
                const uint32_t a = attribute_of(c.kind);
                const auto it = std::find_if(sums.begin(), sums.end(), [a](const auto& s) { return s.first == a; });
                if (a && it != sums.end()) it->second += c.value;
                else rest.push_back(std::move(c));
            }
        for (const auto& [a, v] : sums) line(kItemAttribute, 0, fill(kTGainNumber, {whole(v)}) + " " + attribute_name(a), {v}, a);
        for (const Change& c : rest) line(kItemAttribute, 0, c.text, {c.value}, attribute_of(c.kind));
        if (buff && !l.count) bonus(buff);
        if (const std::string n = words(set.u32(44)); !n.empty() && l.count && section.empty()) about(n);
    };
    /// The steps of a rune, or what a sigil, jewel or infusion gives.
    const auto upgrade = [&](At what) {
        if (const At rune = of_type(packs.follow(what, 0), kRuneType)) {
            const List steps = packs.list(rune, 48, 16);
            for (uint32_t i = 0; i < steps.count; ++i) {
                std::string s = words(steps[i].u32(8));
                const At buff = packs.follow(steps[i], 0);
                if (s.empty() && buff) s = buff_text(buff, 1, 0, true);
                line(kBonus, 0, "(" + std::to_string(i + 1) + ") " + s);
            }
        }
        stats(packs.follow(what, 16), 0);   // an upgrade gives by its buff alone
    };

    about(words(row(kRarityNames, rarity)));
    switch (type) {
    case kWeapon: {
        const uint32_t w = part.u32(12), scale = part.u32(48);
        about(words(row(kWeaponNames, w)));
        double least = part.u32(16), most = part.u32(20);
        if (scale && w < 24) {
            const double middle = kItemPower[level] * double{kWeaponPower[w * 2]} * double{kRarityPower[rarity]};
            const double spread = middle * double{kWeaponPower[w * 2 + 1]};
            least = up(middle - spread);
            most = up(middle + spread);
        }
        if (most > 0) line(kStrength, 0, fill(kTStrength, {whole(least), whole(most)}), {least, most});
        if (scale > 1) t.notes.push_back(words(kTScales));
        if (w < 24) defense(kShieldDefense[w]);
        stats(packs.follow(part, stats_at(type)), w < 32 && (kTwoHands >> w & 1) ? 0.16 : 0.08);
        break;
    }
    case kArmor: {
        const uint32_t slot = part.u32(8), weight = part.u32(0x68);
        about(words(row(kWeightNames, weight)));
        about(words(row(kSlotNames, slot)));
        if (slot < 8 && weight < 4) defense(kArmorDefense[slot * 4 + weight]);
        if (slot < 8) stats(packs.follow(part, stats_at(type)), kArmorAttributes[slot]);
        break;
    }
    case kTrinket: {
        const uint32_t kind = part.u32(32);
        about(words(row(kTrinketNames, kind)));
        if (kind < 4) stats(packs.follow(part, stats_at(type)), kTrinketAttributes[kind]);
        break;
    }
    case kBack:
        about(words(kTBackItem));
        stats(packs.follow(part, stats_at(type)), 0.02);
        break;
    case kUpgrade: upgrade(part); break;
    default:
        // Food and the like: the item's part ends in one line of a tooltip that gives a buff.
        if (type == 4 && part && part.u32(72 + 72) == kBuff) {
            const At values = packs.follow(part, 72 + 64);
            const Value stacks = value_at(values), buff = value_at(values + 48), time = value_at(values + 96);
            if (buff.link && buff.link.object() && buff.link.object()->type == kSkill) {
                Line l;
                l.kind = kUse;
                buff_line(l, buff.link, stacks.number, time.number);
                l.value = buff_text(buff.link, stacks.number, time.number, true);
                l.numbers = {stacks.number, 0, time.number};
                l.text = joined(l.label, l.value);
                t.lines.push_back(std::move(l));
            }
        }
        break;
    }
    // The upgrade it comes with, under its name.
    if (const At up = part && upgrade_at(type) ? of_type(packs.follow(part, upgrade_at(type)), kItem) : At{}; up && up.u32(44) == kUpgrade) {
        section = name_of(up);
        upgrade(packs.follow(up, 48));
    }

    const uint32_t users = o.u32(112);
    std::string only;
    for (uint32_t i = 0; i < std::size(kUserNames); ++i)
        if (users >> i & 1) only += (only.empty() ? "" : own_word(Own::Or, language)) + words(kUserNames[i]);
    if (!only.empty() && (users & 0xFFFF) != 0xFFFF) t.needs.push_back(own_word(Own::OnlyFor, language) + only);
    if (needed) t.needs.push_back(fill(kTLevel, {std::to_string(needed)}));
}

/// The points an item of a level shares out over its attributes, before its rarity.
double Tooltips::Impl::attribute_budget(int level) {
    if (budget.empty()) {
        budget.assign(101, 0);
        const List l = packs.list(packs.follow(packs.follow(budgets, 48), 48), 0, 4);
        for (uint32_t i = 0; i < l.count && i < budget.size(); ++i) budget[i] = l[i].u32();
    }
    return budget[static_cast<size_t>(std::clamp(level, 0, 100))];
}

} // namespace castlemist::tooltip
