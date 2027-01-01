#include "castlemist/skillfx/creature_mind.h"

#include "castlemist/skillfx/effects.h"
#include "detail/content_reader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>

namespace castlemist::skillfx {

namespace {

using namespace detail;

constexpr uint32_t kCreature = 67, kBar = 65, kItem = 35, kSkill = 64, kDecisions = 169, kDecision = 170, kRule = 171, kBrain = 235,
                   kSkills = 236, kShow = 259;
constexpr uint32_t kWeaponItem = 24;   ///< an item's type at +44
constexpr uint32_t kRealValue = 439;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = char(std::tolower(uint8_t(c)));
    return out;
}

bool has(std::string_view text, std::initializer_list<std::string_view> words) {
    return std::ranges::any_of(words, [&](std::string_view w) { return text.find(w) != text.npos; });
}

/// The list a pointer and a count name; empty when it is not one.
struct List {
    std::optional<At> at;
    uint32_t n = 0;
    At row(uint32_t i, uint32_t size) const { return {at->pack, at->off + i * size}; }
};
List list_at(const Reader& r, At o, uint32_t field) {
    List l{r.ptr(o, field), r.u32(o, field + 8)};
    if (!l.at || l.n > kMost) l.n = 0;
    return l;
}

/// As the game: the first of these bits that is set.
int rank_of(uint32_t flags) {
    if (flags & 1u << 11) return 4;
    if (flags & 1u << 1) return 3;
    if (flags & 1u << 5) return 2;
    return flags & 1u << 29 ? 1 : 0;
}

std::vector<std::pair<std::string_view, MindFactor>> read_factors(const Reader& r, At owner) {
    std::vector<std::pair<std::string_view, MindFactor>> out;
    const List l = list_at(r, owner, 40);
    for (uint32_t i = 0; i < l.n; ++i) {
        const At a = l.row(i, 48);
        MindFactor f;
        const std::string_view label = r.text(a, 24);
        f.asks = what_it_asks(label);
        f.curve = uint8_t(std::min(r.u32(a, 0), 255u));
        f.c = r.f32(a, 4), f.b = r.f32(a, 8), f.m = r.f32(a, 12), f.k = r.f32(a, 16);
        out.emplace_back(label, f);
    }
    return out;
}

void read_skills(const Reader& r, At list, std::vector<MindSkill>& out) {
    const List l = list_at(r, list, 40);
    for (uint32_t i = 0; i < l.n; ++i) {
        const At a = l.row(i, 56);
        const auto skill = r.ptr(a, 0), rule = r.ptr(a, 8), buff = r.ptr(a, 40);
        if (!r.object(skill, kSkill)) continue;
        MindSkill s;
        s.skill = r.u32(*skill, 40);
        if (r.object(buff, kSkill)) s.buff = r.u32(*buff, 40), s.needs = r.u32(a, 32) == 1;
        s.not_ranks = uint8_t(r.u32(a, 48) & 0x1F);
        if (r.object(rule, kRule)) {
            s.weight = std::max(0.f, r.f32(*rule, 56));
            s.for_friends = r.u32(*rule, 88) != 0;
            for (const auto& [label, f] : read_factors(r, *rule))
                if (f.asks != Asks::Nothing) s.factors.push_back(f);
        }
        out.push_back(std::move(s));
    }
}

void read_decisions(const Reader& r, At package, Mind& mind) {
    const List l = list_at(r, package, 40);
    for (uint32_t i = 0; i < l.n; ++i) {
        const auto d = r.ptr(l.row(i, 8), 0);
        if (!r.object(d, kDecision)) continue;
        switch (r.u32(*d, 56)) {
            case 39: mind.can |= does::kChase; break;
            case 41: mind.can |= does::kPick; break;
            case 33: mind.can |= does::kPatrol; break;
            case 46: mind.can |= does::kHome; break;
            case 12: mind.can |= does::kFace; break;
            case 45:
            case 61: mind.can |= does::kWander; break;
            case 20: mind.can |= does::kGiveUp; break;
            case 55:
            case 56: mind.can |= does::kEmote; break;
            case 25: mind.can |= does::kFollow; break;
            case 8: mind.can |= does::kEvade; break;
            case 13:
            case 16:
                mind.can |= does::kFlee;
                for (const auto& [label, f] : read_factors(r, *d))
                    if (f.asks == Asks::Health) mind.can |= does::kFleeHurt;
                break;
            default: break;
        }
    }
}

/// The named values: a box that points to rows of 64 bytes, the name at +0, the type at +16, the value at +24.
void read_values(const Reader& r, At brain, Mind& mind) {
    const auto box = r.ptr(brain, 112);
    if (!box) return;
    const List l = list_at(r, *box, 0);
    for (uint32_t i = 0; i < l.n; ++i) {
        const At a = l.row(i, 64);
        const float v = r.f32(a, 24);
        if (r.u32(a, 16) != kRealValue || !(v > 0) || v > 50000) continue;
        const std::string name = lower(r.text(a, 0));
        if (name == "aggroradius" || name == "aggrorange") mind.sees = v;
        else if (name == "leashrange") mind.home = v;
        else if (name == "maxpursuedist") mind.chase = v;
        else if (name == "leashtoownerradius") mind.owner = v;
        else if (name == "wanderrange") mind.wanders = v;
    }
}

Mind read_mind(const Reader& r, At brain) {
    Mind mind;
    if (const auto list = r.ptr(brain, 80); r.object(list, kSkills)) read_skills(r, *list, mind.skills);
    if (const auto package = r.ptr(brain, 40); r.object(package, kDecisions)) read_decisions(r, *package, mind);
    read_values(r, brain, mind);
    return mind;
}

MindShow read_show(const Reader& r, At o) {
    MindShow s;
    s.sequence = r.u64(o, 40);
    const List l = list_at(r, o, 48);
    for (uint32_t i = 0; i < l.n; ++i) {
        const At a = l.row(i, 24);
        const auto effect = r.ptr(a, 0);
        if (!r.object(effect, kEffectType)) continue;
        SkillPart use;
        use.moment = 0x8;   // it plays by itself from the start
        use.place = place::kBody;
        use.entry = uint16_t(i);
        const uint32_t ms = r.u32(a, 8);
        for (SkillPart& p : read_effect(r, *effect, use)) {
            if (ms && ms <= 60000 && !p.last_ms) p.last_ms = ms;
            s.parts.push_back(std::move(p));
        }
    }
    s.dissolves = list_at(r, o, 64).n > 0;
    return s;
}

/// The skills of the weapons it carries, each once.
std::vector<uint32_t> read_weapon(const Reader& r, At creature) {
    std::vector<std::pair<uint32_t, uint32_t>> found;   // place on the bar, skill
    for (const uint32_t field : {192u, 200u, 208u}) {
        const auto item = r.ptr(creature, field);
        if (!r.object(item, kItem) || r.u32(*item, 44) != kWeaponItem) continue;
        const auto bar = r.ptr(*item, 264);
        if (!r.object(bar, kBar)) continue;
        const List slots = list_at(r, *bar, 48);
        for (uint32_t i = 0; i < slots.n; ++i) {
            const At slot = slots.row(i, 24);
            const List entries = list_at(r, slot, 8);
            for (uint32_t j = 0; j < entries.n; ++j)
                if (const auto skill = r.ptr(entries.row(j, 112), 0); r.object(skill, kSkill)) {
                    const uint32_t id = r.u32(*skill, 40);
                    if (std::ranges::none_of(found, [&](const auto& f) { return f.second == id; })) found.emplace_back(r.u32(slot, 4), id);
                }
        }
    }
    std::ranges::stable_sort(found, {}, &std::pair<uint32_t, uint32_t>::first);
    std::vector<uint32_t> out;
    for (const auto& f : found) out.push_back(f.second);
    return out;
}

}  // namespace

Asks what_it_asks(std::string_view words) {
    const std::string s = lower(words);
    if (has(s, {"mounted", "downed"})) return Asks::Never;
    if (has(s, {"random", "fuzz"})) return Asks::Chance;
    if (has(s, {"ally", "allies", "owner", "friend", "spawner"}) && !has(s, {"around target"})) return Asks::Nothing;
    if (has(s, {" behind", " left", " right"})) return Asks::Elsewhere;
    if (has(s, {"too many", "around target", "surrounded", "many enemies", "clumped", "concentrated", "in a group", "outnumbered"})) return Asks::Crowd;
    if (has(s, {"wounded", "injured", "when hurt", "almost dead", "my health", "low on health", "only below"}))
        return has(s, {"target", "enem"}) ? Asks::Nothing : Asks::Health;
    if (has(s, {"enem", "someone", "somebody", "pathing", "ranged"})) return Asks::Nothing;
    if (has(s, {"closer", "too close", "attack closest", "distance to target", "close range", "moderate range", "long range", "in range",
                "within range", "far enough", "further", "furthest", "my distance"}))
        return Asks::Distance;
    return Asks::Nothing;
}

float MindFactor::at(float x) const {
    float v = 1;
    switch (curve) {
        case 0: v = m * (x - c) + b; break;
        case 1: v = m / (1 + std::exp(-10 * k * (x - 0.5f - c))) + b; break;
        case 3: {
            // A power that is not whole has no value left of its middle: it counts as if it were on the right.
            const float by = x - c, p = std::pow(std::abs(by), k);
            v = m * (by < 0 && std::fmod(std::round(k), 2.f) != 0 && std::abs(k - std::round(k)) < 1e-3f ? -p : p) + b;
            break;
        }
        default: return 1;
    }
    return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f;
}

const CreatureMind* CreatureMinds::find(uint32_t id) const {
    const auto it = std::ranges::lower_bound(creatures, id, {}, &CreatureMind::id);
    return it != creatures.end() && it->id == id ? &*it : nullptr;
}

CreatureMinds read_creature_minds(const cntc::PackSet& packs) {
    const Reader r(packs);
    CreatureMinds out;
    std::map<std::pair<size_t, uint32_t>, int> minds, shows;   // those read, by their place
    const auto once = [](auto& known, auto& all, std::optional<At> at, const auto& read) {
        const auto [it, fresh] = known.try_emplace({at->pack, at->off}, int(all.size()));
        if (fresh) all.push_back(read(*at));
        return it->second;
    };
    for (size_t p = 0; p < packs.packs.size(); ++p)
        for (const cntc::Object& o : packs.packs[p].objects) {
            if (o.type != kCreature || o.name_from_owner) continue;
            const At at{p, o.begin};
            CreatureMind c;
            c.id = r.u32(at, 40);
            if (!c.id) continue;
            c.rank = rank_of(r.u32(at, 256));
            c.size = r.f32(at, 356);
            c.radius = r.f32(at, 296);
            c.run = r.f32(at, 364);
            c.walk = r.f32(at, 372);
            if (const auto brain = r.ptr(at, 424); r.object(brain, kBrain)) c.mind = once(minds, out.minds, brain, [&](At a) { return read_mind(r, a); });
            const auto show = [&](uint32_t field) {
                const auto s = r.ptr(at, field);
                return r.object(s, kShow) ? once(shows, out.shows, s, [&](At a) { return read_show(r, a); }) : -1;
            };
            c.hides = show(176);
            c.appears = show(184);
            c.weapon = read_weapon(r, at);
            if (c.mind >= 0 || c.hides >= 0 || c.appears >= 0 || !c.weapon.empty()) out.creatures.push_back(std::move(c));
        }
    std::ranges::stable_sort(out.creatures, {}, &CreatureMind::id);
    const auto twice = std::ranges::unique(out.creatures, {}, &CreatureMind::id);
    out.creatures.erase(twice.begin(), twice.end());
    return out;
}

bool rank_matters(const Mind& mind) {
    return std::ranges::any_of(mind.skills, [](const MindSkill& s) { return s.not_ranks != 0; });
}

BookSkill as_skill(const MindShow& show, uint32_t id) {
    BookSkill s;
    s.id = id;
    s.sequence[0] = show.sequence;
    s.parts = show.parts;
    return s;
}

}  // namespace castlemist::skillfx
