#include "castlemist/skillfx/skill_bars.h"

#include "detail/content_reader.h"

#include <algorithm>
#include <span>

namespace castlemist::skillfx {
namespace {

using detail::At;
using detail::Reader;

constexpr uint32_t kPetType = 10, kItemType = 35, kSkillType = 64, kBarType = 65, kSkinType = 66, kCreatureType = 67, kTraitType = 77, kKeysType = 150, kProfessionType = 315,
                   kRaceType = 344, kSpecType = 386, kTransformType = 414;
constexpr uint8_t kWarrior = 2, kEngineer = 3, kRanger = 4, kElementalist = 6, kRevenant = 9;
constexpr uint8_t kWeaver = 56, kDruid = 5, kUntamed = 72, kBerserker = 18;
constexpr uint8_t kWeaponBar = 2, kArtifact = 18, kSpear = 19, kSpeargun = 20, kTrident = 21;
constexpr uint32_t kOnLand = 1u << 26, kInWater = 1u << 28;
constexpr uint32_t kMostChoices = 4096;
constexpr uint32_t kBeastmode = 42944, kUnleashPet = 63344;
constexpr uint32_t kRangerLoose = 63317, kPetLoose = 63145;   ///< boons of an untamed: always one of the two
constexpr uint32_t kRageFull = 68272;                        ///< of a berserker: without it there is no key for Berserk
constexpr uint32_t kElements[] = {5492, 5493, 5494, 5495};   ///< the skills that change the element
/// What an empty place holds in the files: a skill called Locked.
constexpr uint32_t kLocked[] = {10586, 77388, 76790, 77107};
/// A weaver's off hand has the element before this one, as a boon.
constexpr uint32_t kSecondElement[] = {0, 42811, 43370, 43229, 44822};
/// The keys of each legend, from the Dragon on.
constexpr uint32_t kLegendBars[bar_state::kLegends] = {4610, 4592, 4492, 4643, 5666, 4570, 6900, 7523};

/// The forms the files do not tie to the skill that starts them: found by what their bars hold.
struct KnownForm {
    uint32_t enter, buff, bar;
    uint8_t state = bar_state::kNone;
};
constexpr KnownForm kKnownForms[] = {
    {44364, 44291, 5887},   // a firebrand's tome of justice
    {41780, 41493, 5890},   // of resolve
    {42259, 42404, 5979},   // of courage
    {77073, 76804, 7534},   // radiant forge
    {62745, 62769, 6899},   // gunsaber
    {30435, 29502, 0},      // berserk
    {30185, 29502, 0},      // the same with another trait
    {42938, 43708, 5676},   // photon forge
    {31869, 31508, 4952, bar_state::kAvatar},
    {kBeastmode, 42721, 0},
    {kUnleashPet, kPetLoose, 0},
    {76787, 77053, 7518},   // cyclone bow
    {63155, 63239, 6934},   // shadow shroud
    {10574, 0, 0, bar_state::kShroud},
    {30792, 0, 0, bar_state::kShroud},
    {62567, 0, 0, bar_state::kShroud},
    {77238, 0, 0, bar_state::kShroud},
};

/// A line of traits and what is picked in it: the trait of a column, 0 for none.
uint32_t picked(const BarSpec& s, const chat::BuildLink::Spec& line, size_t column) {
    const size_t at = column * 3 + line.picks[column] - 1;
    return line.picks[column] && at < s.majors.size() ? s.majors[at] : 0;
}

uint8_t small(uint32_t v, uint8_t other) { return v < 256 ? uint8_t(v) : other; }
template <class T, class V> bool has(const T& all, const V& v) { return std::ranges::find(all, v) != std::ranges::end(all); }
bool legend(uint8_t state) { return state >= bar_state::kLegend && state < bar_state::kLegend + bar_state::kLegends; }
/// The place of the five beside the weapon skills: heal, three utilities, elite.
uint8_t pick_place(size_t i) { return i == 0 ? bar_place::kHeal : i == 4 ? bar_place::kElite : bar_place::kUtility; }

uint32_t id_of(const Reader& r, std::optional<At> at, uint32_t type) {
    const cntc::Object* o = r.object(at, type);
    return o ? o->data_id : 0;
}

/// The skills somebody can learn.
std::set<uint32_t> learned(const Reader& r, At at, uint32_t list, uint32_t count) {
    std::set<uint32_t> out;
    const auto first = r.ptr(at, list);
    const uint32_t n = r.u32(at, count);
    if (!first || n > kMostChoices) return out;
    for (uint32_t i = 0; i < n; ++i)
        if (const uint32_t id = id_of(r, r.ptr(*first, i * 24), kSkillType)) out.insert(id);
    return out;
}

Bar read_bar(const Reader& r, At at, uint32_t id) {
    Bar out{id, small(r.u32(at, 64), 255), small(r.u32(at, 68), kAnyWeapon), {}};
    const auto list = r.ptr(at, 48);
    const uint32_t n = r.u32(at, 56);
    if (!list || n > detail::kMost) return out;
    for (uint32_t i = 0; i < n; ++i) {
        const At s{list->pack, list->off + i * 24};
        const auto first = r.ptr(s, 8);
        const uint32_t m = r.u32(s, 16);
        if (!first || m > kMostChoices) continue;
        BarSlot slot{small(r.u32(s, 0), 255), small(r.u32(s, 4), 255), {}};
        for (uint32_t j = 0; j < m; ++j) {
            const At e{first->pack, first->off + j * 112};
            BarChoice c;
            c.skill = id_of(r, r.ptr(e, 0), kSkillType);
            // Only what goes for the open world: 1 is for the arena alone, 2 names its places by bits.
            const uint32_t mode = r.u32(e, 20);
            if (!c.skill || mode == 1 || (mode == 2 && !(r.u32(e, 24) & 3))) continue;
            c.buff = id_of(r, r.ptr(e, 8), kSkillType);
            c.after = id_of(r, r.ptr(e, 48), kSkillType);
            c.trait = id_of(r, r.ptr(e, 64), kTraitType);
            c.state = small(r.u32(e, 36), kAnyState), c.second = small(r.u32(e, 40), kAnyState);
            c.main = small(r.u32(e, 72), kAnyWeapon), c.off = small(r.u32(e, 76), kAnyWeapon);
            // How a specialization and a training go together: 2 is one of the two, 4 the training alone.
            // Every training counts as done here.
            if (const uint32_t how = r.u32(e, 96); how != 2 && how != 4) c.spec = small(id_of(r, r.ptr(e, 80), kSpecType), 0);
            slot.choices.push_back(c);
        }
        if (!slot.choices.empty()) out.slots.push_back(std::move(slot));
    }
    return out;
}

bool states_hold(const BarChoice& c, const BarSetup& s) {
    if (c.state != kAnyState && c.second != kAnyState)
        return (c.state == s.state && c.second == s.second) || (c.state == s.second && c.second == s.state);
    return (c.state == kAnyState || c.state == s.state) && (c.second == kAnyState || c.second == s.second);
}

/// The setup with what its form brings: its boons and its state.
BarSetup with_form(const SkillBars& b, const BarSetup& s) {
    BarSetup out = s;
    if (const BarForm* f = b.form(s.form)) {
        out.buffs.insert(out.buffs.end(), f->buffs.begin(), f->buffs.end());
        if (f->state) out.state = f->state;
    }
    if (s.spec == kWeaver && s.second >= bar_state::kFire && s.second <= bar_state::kEarth) out.buffs.push_back(kSecondElement[s.second]);
    if (s.spec == kUntamed && s.form != kUnleashPet) out.buffs.push_back(kRangerLoose);
    if (s.spec == kBerserker) out.buffs.push_back(kRageFull);
    if (!b.trait_buffs.empty())
        for (const uint32_t trait : b.traits(s))
            if (const auto it = b.trait_buffs.find(trait); it != b.trait_buffs.end()) out.buffs.push_back(it->second);
    return out;
}

/// The bar of the profession's own keys.
uint32_t keys_of(const SkillBars& b, uint8_t profession, uint8_t state) {
    if (profession == kRevenant) return legend(state) ? kLegendBars[state - bar_state::kLegend] : 0;
    return profession < b.key_bars.size() ? b.key_bars[profession] : 0;
}

/// An engineer's key without a skill of its own has that of the skill picked, unless the specialization locks it.
uint32_t belt_key(const SkillBars& b, const BarSetup& s, const std::vector<uint32_t>& buffs, uint32_t keys, size_t i) {
    const Bar* bar = b.bar(keys);
    if (const BarSlot* slot = bar && s.spec ? bar->slot(s.profession, uint8_t(bar_place::kKey + i)) : nullptr)
        for (const BarChoice& c : slot->choices)
            if (has(kLocked, c.skill) && c.spec == s.spec) return 0;
    BarSetup plain = s;
    plain.buffs = buffs;   // not what a kit shows in its place
    const auto belt = b.belts.find(b.pick(s.picks[i], pick_place(i), plain));
    if (belt == b.belts.end()) return 0;
    const uint32_t skill = belt->second.bar ? b.pick(belt->second.bar, bar_place::kUtility, plain) : belt->second.skill;
    return (s.in_water ? b.in_water : b.on_land).contains(skill) ? skill : 0;
}

void read_specs(const Reader& r, At at, uint32_t id, SkillBars& out) {
    BarSpec s;
    s.id = small(id, 0);
    s.name = r.u32(at, 44);
    s.elite = r.u32(at, 56) != 0;
    for (const uint32_t list : {88u, 104u}) {
        const auto first = r.ptr(at, list);
        const uint32_t n = r.u32(at, list + 8);
        if (!first || n > detail::kMost) continue;
        for (uint32_t i = 0; i < n; ++i)
            if (const uint32_t trait = id_of(r, r.ptr(*first, i * 8), kTraitType)) {
                out.spec_traits.insert(trait);
                (list == 104 ? s.minors : s.majors).push_back(trait);
            }
    }
    if (s.id) out.specs.push_back(std::move(s));
}

/// What a boon is called: the title of its first look, else its own.
uint32_t boon_name(const Reader& r, At at) {
    if (const auto part = r.ptr(at, 96))
        if (const auto list = r.ptr(*part, 32); list && r.u32(*part, 40))
            if (const auto look = r.ptr(*list, 0))
                if (const uint32_t text = r.u32(*look, 20)) return text;
    return r.u32(at, 52);
}

/// What an item puts into a hand.
BarHeld held_of(const Reader& r, std::optional<At> item) {
    BarHeld out;
    const auto skin = r.object(item, kItemType) ? r.ptr(*item, 176) : std::nullopt;
    const cntc::Object* o = r.object(skin, kSkinType);
    if (!o) return out;
    out.skin = o->data_id;
    out.model = r.file(*skin, 48);
    if (const auto how = r.ptr(*skin, 136)) {
        const uint32_t letter = r.u32(*how, 0);
        if (letter >= 'a' && letter <= 'z') out.stance = char(letter);
        out.weapon = small(r.u32(*how, 72), kAnyWeapon);
        out.left = (r.u32(*how, 20) & 4) || letter == 'b';
    }
    return out;
}

/// What the hands hold and which body there is, from what a form gives: a bundle, or a transformation.
void read_look(const Reader& r, At at, BarForm& f) {
    if (r.object(at)->type == kItemType) {
        f.main = held_of(r, at);
        return;
    }
    if (const auto gear = r.ptr(at, 104)) f.main = held_of(r, r.ptr(*gear, 0)), f.off = held_of(r, r.ptr(*gear, 8));
    if (const auto look = r.ptr(at, 88))
        if (const uint32_t body = id_of(r, r.ptr(*look, 8), kCreatureType)) {
            f.creature = body;
            f.size = std::clamp(r.f32(*look, 4), 0.f, 20.f);
            f.times_own = r.u32(at, 72) & 0x8000;
        }
}

/// What a trait is on the character, and the skills its tooltip shows.
struct TraitFacts {
    uint32_t passive = 0;
    std::vector<uint32_t> shows;
};
TraitFacts read_trait(const Reader& r, At at) {
    TraitFacts out;
    const auto list = r.ptr(at, 64);
    const auto passive = list ? r.ptr(*list, 0) : std::nullopt;
    if (!(out.passive = id_of(r, passive, kSkillType)) || !r.u32(*passive, 88)) return out;
    const auto part = r.ptr(*passive, 96);
    const auto looks = part ? r.ptr(*part, 32) : std::nullopt;
    const auto tip = looks ? r.ptr(*looks, 8) : std::nullopt;
    const auto pages = tip ? r.ptr(*tip, 72) : std::nullopt;
    const uint32_t n = pages ? r.u32(*tip, 80) : 0;
    for (uint32_t i = 0; i < n && n <= detail::kMost; ++i)
        if (const uint32_t skill = id_of(r, r.ptr(*pages, i * 8), kSkillType)) out.shows.push_back(skill);
    return out;
}

/// The makers' folder of an object: the front of its code name.
std::string folder_of(const cntc::Object& o) { return o.code_name.substr(0, o.code_name.find('.')); }

/// The bar of a bundle in the hands or of another body.
uint32_t bar_in(const Reader& r, At at) {
    if (r.object(at)->type == kItemType) return id_of(r, r.ptr(at, 264), kBarType);
    for (uint32_t field = 136; field <= 208; field += 8)
        if (const uint32_t id = id_of(r, r.ptr(at, field), kBarType)) return id;
    return 0;
}

}  // namespace

bool two_handed(uint8_t w) {
    return w == 1 || w == 2 || w == 3 || w == 6 || w == 10 || w == 12 || w == kSpear || w == kSpeargun || w == kTrident;
}

const BarSlot* Bar::slot(uint8_t profession, uint8_t place) const {
    const BarSlot* all = nullptr;
    for (const BarSlot& s : slots) {
        if (s.place != place) continue;
        if (s.profession == profession) return &s;
        if (!s.profession && !all) all = &s;
    }
    return all;
}

const Bar* SkillBars::bar(uint32_t id) const {
    const auto it = std::ranges::lower_bound(bars, id, {}, &Bar::id);
    return id && it != bars.end() && it->id == id ? &*it : nullptr;
}
const BarSpec* SkillBars::spec(uint8_t id) const {
    const auto it = std::ranges::find(specs, id, &BarSpec::id);
    return id && it != specs.end() ? &*it : nullptr;
}
const BarForm* SkillBars::form(uint32_t enter) const {
    const auto it = std::ranges::find(forms, enter, &BarForm::enter);
    return enter && it != forms.end() ? &*it : nullptr;
}

std::vector<uint32_t> SkillBars::traits(const BarSetup& s) const {
    std::vector<uint32_t> out;
    if (const BarSpec* own = spec(s.spec)) out = own->minors;
    for (const chat::BuildLink::Spec& line : s.lines) {
        const BarSpec* own = spec(line.id);
        if (!own) continue;
        if (own->id != s.spec) out.insert(out.end(), own->minors.begin(), own->minors.end());
        for (size_t c = 0; c < line.picks.size(); ++c)
            if (const uint32_t t = picked(*own, line, c)) out.push_back(t);
    }
    return out;
}

uint32_t SkillBars::pick(uint32_t id, uint8_t place, const BarSetup& s) const {
    const Bar* b = bar(id);
    const BarSlot* slot = b ? b->slot(s.profession, place) : nullptr;
    if (!slot) return 0;
    for (const BarChoice& c : slot->choices) {
        if (c.after || (c.buff && !has(s.buffs, c.buff)) || (c.spec && c.spec != s.spec)) continue;
        if (c.trait && spec_traits.contains(c.trait) && !has(traits(s), c.trait)) continue;
        if ((c.main != kAnyWeapon && c.main != s.main) || (c.off != kAnyWeapon && c.off != s.off) || !states_hold(c, s)) continue;
        if (!(s.in_water ? in_water : on_land).contains(c.skill)) continue;
        return has(kLocked, c.skill) ? 0 : c.skill;
    }
    return 0;
}

BarView SkillBars::view(const BarSetup& chosen) const {
    const BarSetup s = with_form(*this, chosen);
    const BarForm* f = form(chosen.form);
    const Bar* body = f ? bar(f->bar) : nullptr;
    const uint32_t keys = keys_of(*this, s.profession, chosen.state);
    BarView out;
    for (uint8_t i = 0; i < 5; ++i) {
        const uint8_t place = bar_place::kWeapon + i, other = bar_place::kFormHeal + i;
        // A shroud's own skills lie on the profession's bar, only for its state.
        if (f && (f->bar || f->state)) out.weapon[i] = pick(f->bar ? f->bar : keys, place, s);
        else if (const auto it = weapon_bars.find(i < 3 || two_handed(s.main) ? s.main : s.off); it != weapon_bars.end())
            out.weapon[i] = pick(it->second, place, s);
        out.picks[i] = body && body->slot(s.profession, other) ? pick(f->bar, other, s) : pick(s.picks[i], pick_place(i), s);
        out.keys[i] = pick(keys, bar_place::kKey + i, s);
        if (s.profession == kEngineer && !out.keys[i]) out.keys[i] = belt_key(*this, s, chosen.buffs, keys, i);
    }
    // A key the specialization leaves empty, for one of the traits of its column.
    if (!trait_keys.empty())
        for (const chat::BuildLink::Spec& line : s.lines)
            if (const BarSpec* own = spec(line.id))
                for (size_t c = 0; c < line.picks.size(); ++c)
                    if (const auto it = trait_keys.find(picked(*own, line, c)); it != trait_keys.end() && !out.keys[c] && (s.in_water ? in_water : on_land).contains(it->second))
                        out.keys[c] = it->second;
    if (s.profession == kRevenant) out.keys[4] = pick(keys_of(*this, kRevenant, s.second), bar_place::kKey, s);
    if (const auto pet = std::ranges::find(pets, s.pet, &BarPet::id); s.profession == kRanger && pet != pets.end()) {
        if (f && f->enter == kBeastmode) {
            for (uint8_t i = 0; i < 3; ++i)
                if (!out.keys[i]) out.keys[i] = pick(pet->merged, bar_place::kKey + i, s);
        } else if (!out.keys[1]) {
            out.keys[1] = pick(pet->bar, bar_place::kPet, s);
        }
    }
    return out;
}

std::vector<uint8_t> SkillBars::weapons(const BarSetup& s, bool off_hand) const {
    std::vector<uint8_t> out;
    if (off_hand && (s.in_water || two_handed(s.main))) return out;
    BarSetup t = s;
    t.state = s.profession == kElementalist ? bar_state::kFire : bar_state::kNone, t.form = 0, t.buffs.clear();
    for (const auto& [weapon, id] : weapon_bars) {
        if (s.in_water ? weapon < kSpear : weapon == kSpeargun || weapon == kTrident) continue;
        if (weapon == kArtifact || (off_hand && two_handed(weapon))) continue;
        (off_hand ? t.off : t.main) = weapon;
        if (pick(id, bar_place::kWeapon + (off_hand ? 3 : 0), t)) out.push_back(weapon);
    }
    return out;
}

std::vector<std::pair<uint32_t, uint32_t>> SkillBars::choices(const BarSetup& s, uint8_t place) const {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (const bool race : {false, true})
        for (const BarPick& p : picks)
            if (p.profession == s.profession && p.place == place && p.race == race)
                if (const uint32_t skill = pick(p.bar, place, s)) out.emplace_back(p.bar, skill);
    return out;
}

std::vector<uint8_t> SkillBars::states(const BarSetup& s) const {
    if (s.profession == kElementalist) return {bar_state::kFire, bar_state::kWater, bar_state::kAir, bar_state::kEarth};
    if (s.profession == kWarrior) return {bar_state::kNone, bar_state::kAdrenaline, bar_state::kAdrenaline + 1, bar_state::kAdrenaline + 2};
    std::vector<uint8_t> out;
    if (s.profession == kRevenant)
        for (uint8_t i = 0; i < bar_state::kLegends; ++i)
            if (pick(kLegendBars[i], bar_place::kKey, s)) out.push_back(bar_state::kLegend + i);
    return out;
}

uint32_t SkillBars::state_skill(const BarSetup& s, uint8_t state) const {
    if (legend(state)) return pick(kLegendBars[state - bar_state::kLegend], bar_place::kKey, s);
    return state >= bar_state::kFire && state <= bar_state::kEarth ? kElements[state - bar_state::kFire] : 0;
}

std::vector<uint32_t> SkillBars::buffs(const BarSetup& s) const {
    // The rules name them; each is tried on this bar.
    std::set<uint32_t> named;
    const auto of = [&](uint32_t id) {
        const Bar* b = bar(id);
        if (!b) return;
        for (const BarSlot& slot : b->slots)
            if (slot.profession == s.profession || !slot.profession)
                for (const BarChoice& c : slot.choices)
                    if (c.buff) named.insert(c.buff);
    };
    for (uint8_t hand : {s.main, s.off})
        if (const auto it = weapon_bars.find(hand); it != weapon_bars.end()) of(it->second);
    of(keys_of(*this, s.profession, s.state));
    for (uint32_t id : s.picks) of(id);
    if (const BarForm* f = form(s.form)) of(f->bar);
    // What a form or a weaver's second element brings is chosen there.
    for (const BarForm& f : forms)
        for (uint32_t b : f.buffs) named.erase(b);
    for (uint32_t b : kSecondElement) named.erase(b);
    named.erase(kRangerLoose), named.erase(kRageFull);
    for (uint32_t trait : traits(s))
        if (const auto it = trait_buffs.find(trait); it != trait_buffs.end()) named.erase(it->second);

    const BarView now = view(s);
    std::vector<uint32_t> out;
    for (uint32_t id : named) {
        BarSetup t = s;
        t.buffs.push_back(id);
        const BarView then = view(t);
        // One that only takes a skill away has nothing to show.
        const auto more = [](const auto& a, const auto& b) {
            for (size_t i = 0; i < a.size(); ++i)
                if (b[i] && a[i] != b[i]) return true;
            return false;
        };
        if (has(s.buffs, id) || more(now.weapon, then.weapon) || more(now.picks, then.picks) || more(now.keys, then.keys)) out.push_back(id);
    }
    return out;
}

std::vector<uint32_t> SkillBars::forms_of(const BarSetup& s) const {
    BarSetup plain = s;
    plain.form = 0;
    const BarView v = view(plain);
    std::vector<uint32_t> out;
    for (const auto* row : {&v.keys, &v.picks})
        for (uint32_t skill : *row)
            if (form(skill) && !has(out, skill)) out.push_back(skill);
    return out;
}

void SkillBars::settle(BarSetup& s) const {
    if (const BarSpec* own = spec(s.spec); !own || own->profession != s.profession) s.spec = 0;
    if (s.spec && s.lines[2].id != s.spec) s.lines[2] = {s.spec, {}};
    for (size_t i = 0; i < s.lines.size(); ++i) {
        chat::BuildLink::Spec& line = s.lines[i];
        const BarSpec* own = spec(line.id);
        const bool twice = std::ranges::any_of(std::span(s.lines).first(i), [&](const auto& l) { return l.id == line.id; });
        if (!own || own->profession != s.profession || twice || (own->elite && own->id != s.spec) || (own->elite && i != 2)) line = {};
        for (uint8_t& p : line.picks)
            if (p > 3) p = 0;
    }

    const std::vector<uint8_t> main = weapons(s, false);
    if (!has(main, s.main)) s.main = main.empty() ? kNoWeapon : main.front();
    const std::vector<uint8_t> off = weapons(s, true);
    if (!has(off, s.off)) s.off = off.empty() ? kNoWeapon : off.front();

    const std::vector<uint8_t> all = states(s);
    if (!has(all, s.state)) s.state = !all.empty() ? all.front() : s.spec == kDruid ? bar_state::kForceReady : bar_state::kNone;
    if (s.profession == kRevenant) {
        const auto other = std::ranges::find_if(all, [&](uint8_t v) { return v != s.state; });
        if (!has(all, s.second) || s.second == s.state) s.second = other != all.end() ? *other : bar_state::kNone;
    } else if (s.spec != kWeaver) {
        s.second = bar_state::kNone;
    } else if (!has(all, s.second)) {
        s.second = s.state;
    }

    for (size_t i = 0; i < s.picks.size(); ++i) {
        const auto can = choices(s, pick_place(i));
        const auto before = std::span(s.picks).first(i);
        if (std::ranges::any_of(can, [&](const auto& c) { return c.first == s.picks[i]; }) && !has(before, s.picks[i])) continue;
        const auto free = std::ranges::find_if(can, [&](const auto& c) { return !has(s.picks, c.first); });
        s.picks[i] = free != can.end() ? free->first : 0;
    }
    if (s.profession != kRanger) s.pet = 0;
    else if (std::ranges::find(pets, s.pet, &BarPet::id) == pets.end()) s.pet = pets.empty() ? 0 : pets.front().id;
    if (s.form && !has(forms_of(s), s.form)) s.form = 0;
    std::erase_if(s.buffs, [now = buffs(s)](uint32_t b) { return !has(now, b); });
}

bool SkillBars::step(BarSetup& s, uint32_t skill) const {
    BarSetup next = s;
    if (form(skill)) {
        next.form = s.form == skill ? 0 : skill;
    } else if (s.form) {
        // The place of the skill that started the form leaves it.
        BarSetup plain = s;
        plain.form = 0;
        const BarView out = view(plain), in = view(s);
        for (size_t i = 0; i < 5; ++i)
            if ((out.keys[i] == s.form && in.keys[i] == skill) || (out.picks[i] == s.form && in.picks[i] == skill)) next.form = 0;
    }
    if (const auto it = std::ranges::find(kElements, skill); s.profession == kElementalist && it != std::end(kElements)) {
        if (s.spec == kWeaver) next.second = s.state;
        next.state = uint8_t(it - kElements + 1);
    }
    if (s.profession == kRevenant && skill && pick(keys_of(*this, kRevenant, s.second), bar_place::kKey, s) == skill)
        std::swap(next.state, next.second);
    if (next == s) return false;
    settle(next);
    s = std::move(next);
    return true;
}

SkillBars read_skill_bars(const cntc::PackSet& packs) {
    const Reader r(packs);
    SkillBars out;
    std::array<std::set<uint32_t>, 10> own;            // the skills of a profession
    std::array<std::vector<uint32_t>, 10> order;       // its specializations
    std::set<uint32_t> races, key_bars;
    struct Given {
        uint32_t bar;
        At at;
    };
    std::map<uint32_t, std::vector<Given>> bundles;     // a skill, and what it puts into the hands or turns into
    std::map<uint32_t, std::vector<At>> bundles_of;     // a bar, and the bundles that have it
    std::map<uint32_t, At> turns;                       // a boon, and the transformation it stands for
    std::map<uint32_t, TraitFacts> traits;
    std::set<uint32_t> companion;                       // the bars of a pet nobody tames, such as a mech
    using Picture = std::pair<std::string, uint32_t>;   // a folder and a file
    std::map<Picture, uint32_t> boon_pictures;
    std::map<uint32_t, Picture> shroud_pictures;
    for (size_t p = 0; p < packs.packs.size(); ++p)
        for (const cntc::Object& o : packs.packs[p].objects) {
            const At at{p, o.begin};
            if (o.name_from_owner) continue;
            if (o.type == kBarType) {
                out.bars.push_back(read_bar(r, at, o.data_id));
            } else if (o.type == kProfessionType) {
                const uint32_t n = r.u32(at, 168), m = r.u32(at, 192);
                const auto list = r.ptr(at, 184);
                if (!n || n > 9 || !list || m > detail::kMost) continue;
                own[n] = learned(r, at, 136, 144);
                for (uint32_t i = 0; i < m; ++i)
                    if (const uint32_t id = id_of(r, r.ptr(*list, i * 8), kSpecType)) order[n].push_back(id);
            } else if (o.type == kRaceType) {
                races.merge(learned(r, at, 48, 56));
            } else if (o.type == kKeysType) {
                if (const uint32_t id = id_of(r, r.ptr(at, 56), kBarType)) key_bars.insert(id);
            } else if (o.type == kSpecType) {
                read_specs(r, at, o.data_id, out);
            } else if (o.type == kPetType) {
                BarPet pet{o.data_id, 0, id_of(r, r.ptr(at, 64), kBarType), id_of(r, r.ptr(at, 104), kBarType)};
                const auto creature = r.ptr(at, 72);
                if (!creature || !pet.bar) continue;
                if (!r.ptr(at, 96)) {   // only there for one a ranger can tame
                    companion.insert(pet.bar);
                    if (const auto weapon = r.ptr(*creature, 200); r.object(weapon, kItemType)) companion.insert(bar_in(r, *weapon));
                    continue;
                }
                pet.name = r.u32(*creature, 404);
                out.pets.push_back(pet);
            } else if (o.type == kTraitType) {
                traits.emplace(o.data_id, read_trait(r, at));
            } else if (o.type == kItemType) {
                if (const uint32_t bar = bar_in(r, at)) bundles_of[bar].push_back(at);
            } else if (o.type == kTransformType) {
                if (const uint32_t boon = id_of(r, r.ptr(at, 56), kSkillType)) turns.emplace(boon, at);
            } else if (o.type == kSkillType) {
                const uint32_t flags = r.u32(at, 56);
                if (flags & kOnLand) out.on_land.insert(o.data_id);
                if (flags & kInWater) out.in_water.insert(o.data_id);
                const auto part = r.ptr(at, 96);
                if (r.u32(at, 88)) {
                    if (const uint32_t file = r.file(at, 80); file && r.u32(at, 72)) boon_pictures.emplace(Picture{folder_of(o), file}, o.data_id);
                    if (const uint32_t text = boon_name(r, at)) out.boon_names.emplace(o.data_id, text);
                    continue;
                }
                if (!part) continue;
                if (std::ranges::any_of(kKnownForms, [&](const KnownForm& f) { return f.enter == o.data_id && !f.buff; }))
                    shroud_pictures.emplace(o.data_id, Picture{folder_of(o), r.file(at, 80)});
                const BarBelt belt{id_of(r, r.ptr(*part, 184), kSkillType), id_of(r, r.ptr(*part, 192), kBarType)};
                if (belt.skill || belt.bar) out.belts.emplace(o.data_id, belt);
                for (const cntc::Ref& ref : o.refs)
                    if (const auto to = r.ptr(at, ref.field); r.object(to, kItemType) || r.object(to, kTransformType))
                        if (const uint32_t bar = bar_in(r, *to)) bundles[o.data_id].push_back({bar, *to});
            }
        }
    std::ranges::sort(out.bars, {}, &Bar::id);
    std::set<uint32_t> named;
    for (const Bar& b : out.bars)
        for (const BarSlot& s : b.slots)
            for (const BarChoice& c : s.choices) named.insert(c.buff);
    std::erase_if(out.boon_names, [&](const auto& n) { return !named.contains(n.first); });
    std::ranges::sort(out.pets, {}, &BarPet::id);

    // Of the bars of a weapon type the players' one has skills for the most professions.
    std::map<uint8_t, size_t> best;
    for (const Bar& b : out.bars) {
        if (b.kind != kWeaponBar || b.weapon >= kAnyWeapon) continue;
        std::set<uint8_t> who;
        for (const BarSlot& s : b.slots)
            if (s.profession && s.profession <= 9) who.insert(s.profession);
        if (who.size() > best[b.weapon]) best[b.weapon] = who.size(), out.weapon_bars[b.weapon] = b.id;
    }
    for (uint32_t id : key_bars)
        if (const Bar* b = out.bar(id))
            for (const BarSlot& s : b->slots)
                if (s.profession && s.profession < kRevenant && s.place >= bar_place::kKey && s.place < bar_place::kKey + 5) out.key_bars[s.profession] = id;

    for (BarSpec& s : out.specs)
        for (uint8_t p = 1; p <= 9; ++p)
            if (has(order[p], uint32_t{s.id})) s.profession = p;
    std::erase_if(out.specs, [](const BarSpec& s) { return !s.profession; });
    std::ranges::sort(out.specs, {}, [&](const BarSpec& s) {
        return std::pair(s.profession, std::ranges::find(order[s.profession], uint32_t{s.id}) - order[s.profession].begin());
    });

    std::map<uint32_t, std::vector<uint32_t>> away;   // a kit, and the boons its place asks for to put it away
    for (const Bar& b : out.bars)
        for (const BarSlot& s : b.slots) {
            if (s.place != bar_place::kHeal && s.place != bar_place::kElite && s.place != bar_place::kUtility) continue;
            if (!s.profession || s.profession > 9) continue;
            const auto any = [&](const auto& test) { return std::ranges::any_of(s.choices, test); };
            const bool profession = s.profession == kRevenant ? any([](const BarChoice& c) { return legend(c.state); })
                                                              : any([&](const BarChoice& c) { return own[s.profession].contains(c.skill); });
            // A profession can learn the skills of the peoples too, so its own list has them.
            const bool race = any([&](const BarChoice& c) { return races.contains(c.skill); });
            if (!profession && !race) continue;
            out.picks.push_back({b.id, s.profession, s.place, race});
            for (const BarChoice& c : s.choices) {
                if (c.buff) continue;
                std::vector<uint32_t>& buffs = away[c.skill];
                for (const BarChoice& d : s.choices)
                    if (d.buff && !has(buffs, d.buff)) buffs.push_back(d.buff);
            }
        }

    for (const KnownForm& k : kKnownForms) {
        if (k.bar && !out.bar(k.bar)) continue;
        BarForm f{.enter = k.enter, .buffs = k.buff ? std::vector{k.buff} : std::vector<uint32_t>{}, .state = k.state, .bar = k.bar};
        if (const auto turn = turns.find(k.buff); k.buff && turn != turns.end()) {
            read_look(r, turn->second, f);
        } else if (const auto all = bundles_of.find(k.bar); k.bar && all != bundles_of.end()) {
            // Of two bundles with the bar the one that says how it is held.
            for (const At& item : all->second)
                if (const BarHeld h = held_of(r, item); h.skin && (!f.main.skin || (h.stance && !f.main.stance))) f.main = h;
        }
        // A shroud's own boon is not named by its skill: it has the skill's picture and lies in the same folder.
        f.looks = f.buffs;
        if (const auto own = shroud_pictures.find(k.enter); own != shroud_pictures.end())
            if (const auto boon = boon_pictures.find(own->second); boon != boon_pictures.end()) f.looks.push_back(boon->second);
        out.forms.push_back(std::move(f));
    }
    for (const auto& [skill, given] : bundles) {
        const auto it = away.find(skill);
        if (it == away.end() || out.form(skill)) continue;
        for (const auto& [id, at] : given) {
            const Bar* b = out.bar(id);
            // One without a first skill is a thing to throw, not a kit.
            if (!b || std::ranges::none_of(b->slots, [](const BarSlot& s) { return s.place == bar_place::kWeapon; })) continue;
            BarForm f{.enter = skill, .buffs = it->second, .bar = id};
            read_look(r, at, f);
            f.looks = f.buffs;
            out.forms.push_back(std::move(f));
            break;
        }
    }

    // A trait is a boon on the character. Some rules ask for just that one.
    std::set<uint32_t> commands;
    for (uint32_t id : companion)
        if (const Bar* b = out.bar(id))
            for (const BarSlot& s : b->slots)
                for (const BarChoice& c : s.choices) commands.insert(c.skill);
    for (const BarSpec& s : out.specs) {
        for (const auto* all : {&s.minors, &s.majors})
            for (uint32_t t : *all)
                if (const auto it = traits.find(t); it != traits.end() && it->second.passive && named.contains(it->second.passive)) out.trait_buffs.emplace(t, it->second.passive);
        // A mechanist's first three keys are locked in the rules: what the mech does there is the skill that the
        // tooltip of the trait shows and that is on the mech's own bars.
        const Bar* keys = out.bar(keys_of(out, s.profession, bar_state::kNone));
        for (size_t i = 0; keys && i < s.majors.size(); ++i) {
            const BarSlot* slot = keys->slot(s.profession, uint8_t(bar_place::kKey + i / 3));
            const auto it = traits.find(s.majors[i]);
            if (!slot || it == traits.end() || std::ranges::none_of(slot->choices, [&](const BarChoice& c) { return has(kLocked, c.skill) && c.spec == s.id; })) continue;
            const auto shown = std::ranges::find_if(it->second.shows, [&](uint32_t k) { return commands.contains(k); });
            if (shown != it->second.shows.end()) out.trait_keys.emplace(s.majors[i], *shown);
        }
    }
    return out;
}

}  // namespace castlemist::skillfx
