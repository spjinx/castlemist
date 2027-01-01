/// @file
/// @brief What a build is made of, read from the content packs (castlemist/format/build_book.h).
///        The rules of a build link are in build_rules.cpp.

#include "castlemist/format/build_book.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

namespace castlemist::build {

namespace {

// Where an object holds what. Measured on the whole archive of 2026-12-30 and checked against the
// game's web API: 81 specializations, 661 skills by palette number, 67 pets, 387 weapon skills.
constexpr uint32_t kSkillType = 64, kPaletteType = 65, kCreatureType = 67, kTraitType = 77, kPetType = 10, kProfessionType = 315,
                   kRaceType = 344, kSpecType = 386;
constexpr uint32_t kSpecName = 44, kSpecAbout = 48, kSpecElite = 56, kSpecMajors = 88, kSpecMinors = 104, kSpecIcon = 136, kSpecBackground = 144;
constexpr uint32_t kProfSkills = 136, kProfSkillCount = 144, kProfNumber = 168, kProfSpecs = 184, kProfSpecCount = 192;
constexpr uint32_t kRaceSkills = 48, kRaceSkillCount = 56;
constexpr uint32_t kLearnedSize = 24;                              ///< an entry of the two lists of skills
constexpr uint32_t kPetIcon = 48, kPetCreature = 72, kPetAbout = 80, kPetOfRanger = 96;   // the last: set for the 67 a ranger can tame, not for the 7 others
constexpr uint32_t kCreatureMoves = 256, kCreatureName = 404;
constexpr uint32_t kMovesInWater = 1, kMovesOnLand = 0x800000;     ///< of the 67 pets 38 are for land, 5 for water, 24 for both
constexpr uint32_t kSkillName = 52, kSkillPart = 96, kPartDetails = 168, kDetailTip = 0, kTipText = 52, kTraitName = 100, kTraitAbout = 104,
                   kSkillOrTraitIcon = 80;
constexpr uint32_t kSkillFlags = 56, kSkillUnderWater = 1u << 28;  ///< as the web API's NoUnderwater for 490 of 492
constexpr uint32_t kBlocks = 48, kBlockCount = 56, kBlockSize = 24, kPaletteKind = 64, kPaletteWeapon = 68, kWeaponPalette = 2;
constexpr uint32_t kEntrySize = 112, kEntryCondition = 8, kEntryWhere = 20, kEntryState = 36, kEntrySecond = 40, kEntryBefore = 0x30,
                   kEntryTrait = 0x40, kEntryOther = 0x4c, kEntrySpec = 0x50;
constexpr uint32_t kFirstLegendState = 15, kAnyWeapon = 24, kNoWeapon = 25;
constexpr uint32_t kFirstWeaponUse = 3, kWeaponSlots = 5;
constexpr uint32_t kMostListed = 4096;
constexpr uint8_t kRevenant = BuildLink::kRevenant, kElementalist = 6;

using Packs = std::span<const std::shared_ptr<const cntc::Pack>>;

struct At {
    size_t pack = ~size_t(0);
    uint32_t off = 0;
    explicit operator bool() const { return pack != ~size_t(0); }
};

/// An object with quick ways to its fields.
class Thing {
public:
    Thing(Packs packs, size_t pack, const cntc::Object& o) : packs_(packs), pack_(pack), o_(o) {
        for (const cntc::Ref& r : o.refs) refs_.emplace(r.field, r);
    }
    uint32_t u32(uint64_t at) const { return at <= 0xffffffff ? packs_[pack_]->u32(o_, static_cast<uint32_t>(at)) : 0; }
    At ptr(uint64_t at) const {
        const auto it = at <= 0xffffffff ? refs_.find(static_cast<uint32_t>(at)) : refs_.end();
        if (it == refs_.end()) return {};
        const size_t to = it->second.external ? it->second.target_file_index : pack_;
        return to < packs_.size() && packs_[to] ? At{to, it->second.target_offset} : At{};
    }
    /// A list of this object: where in it the list starts.
    std::optional<uint32_t> list(uint64_t at) const {
        const At a = ptr(at);
        if (!a || a.pack != pack_ || a.off < o_.begin || a.off >= o_.end) return std::nullopt;
        return a.off - o_.begin;
    }
    /// The object of type @p type a pointer goes to.
    const cntc::Object* object(uint64_t at, uint32_t type) const {
        const At a = ptr(at);
        const cntc::Object* to = a ? packs_[a.pack]->object_at(a.off) : nullptr;
        return to && to->type == type ? to : nullptr;
    }
    uint32_t id(uint64_t at, uint32_t type) const {
        const cntc::Object* to = object(at, type);
        return to ? to->data_id : 0;
    }
    std::vector<uint32_t> ids(uint32_t at, uint32_t count_at, uint32_t stride, uint32_t type) const {
        std::vector<uint32_t> out;
        const auto start = list(at);
        const uint32_t n = u32(count_at);
        if (!start || n > kMostListed) return out;
        for (uint32_t i = 0; i < n; ++i)
            if (const uint32_t v = id(uint64_t{*start} + uint64_t{i} * stride, type)) out.push_back(v);
        return out;
    }
    uint32_t file(uint32_t at) const {
        const auto it = std::ranges::find(o_.files, at, [](const auto& f) { return f.first; });
        const auto& all = packs_[0]->file_refs;
        return it != o_.files.end() && it->second < all.size() ? all[it->second] : 0;
    }

private:
    Packs packs_;
    size_t pack_;
    const cntc::Object& o_;
    std::unordered_map<uint32_t, cntc::Ref> refs_;
};

void read_weapon_block(const Thing& t, uint32_t entries, uint32_t n, uint8_t profession, uint8_t slot, Weapon& out) {
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = entries + i * kEntrySize;
        // The later skills of a chain and those of a moment or a trait are not what the bar starts with.
        if (t.ptr(e + kEntryCondition) || t.ptr(e + kEntryBefore) || t.ptr(e + kEntryTrait)) continue;
        WeaponSkill s;
        s.skill = t.id(e, kSkillType);
        if (!s.skill) continue;
        s.profession = profession;
        s.slot = slot;
        if (profession == kElementalist) {
            if (const uint32_t second = t.u32(e + kEntrySecond); second >= 1 && second <= 4) continue;   // a weaver's two elements at once
            const uint32_t state = t.u32(e + kEntryState);
            s.element = state >= 1 && state <= 4 ? static_cast<uint8_t>(state) : 0;
        }
        s.spec = static_cast<uint8_t>(t.id(e + kEntrySpec, kSpecType));
        const uint32_t other = t.u32(e + kEntryOther);
        s.nothing = other == kNoWeapon;
        s.other = other < kAnyWeapon ? static_cast<uint8_t>(other) : 0xFF;
        // 0 on land, 1 under water, 2 on land in the place of one for both, 3 both.
        const uint32_t where = t.u32(e + kEntryWhere);
        s.land = where != 1;
        s.water = where == 1 || where == 3;
        out.skills.push_back(s);
    }
}

/// The skills of one palette number a player can have on the bar, or a weapon's.
void read_palette(const Thing& t, uint32_t id, const std::array<std::set<uint32_t>, 10>& own, const std::set<uint32_t>& races, Book& out) {
    const auto blocks = t.list(kBlocks);
    const uint32_t count = t.u32(kBlockCount);
    if (!blocks || count > 64 || !id || id > 0xffff) return;
    const auto palette = static_cast<uint16_t>(id);
    const bool a_weapon = t.u32(kPaletteKind) == kWeaponPalette && chat::weapon_name(palette);
    Weapon weapon{palette, static_cast<uint8_t>(t.u32(kPaletteWeapon)), {}};
    for (uint32_t b = 0; b < count; ++b) {
        const uint32_t block = *blocks + b * kBlockSize, profession = t.u32(block), use = t.u32(block + 4), n = t.u32(block + 16);
        const auto entries = t.list(block + 8);
        if (!entries || !profession || profession > 9 || n > kMostListed) continue;
        const auto who = static_cast<uint8_t>(profession);
        if (a_weapon && use >= kFirstWeaponUse && use < kFirstWeaponUse + kWeaponSlots) {
            read_weapon_block(t, *entries, n, who, static_cast<uint8_t>(use - kFirstWeaponUse + 1), weapon);
            continue;
        }
        if (use != uint32_t(Use::Elite) && use != uint32_t(Use::Heal) && use != uint32_t(Use::Utility)) continue;
        // The last entry without a condition is the skill; a revenant has one for each legend.
        std::array<std::optional<uint32_t>, chat::kLegends + 1> found{};
        bool of_race = false, of_profession = who == kRevenant;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t e = *entries + i * kEntrySize, skill = t.id(e, kSkillType);
            if (!skill) continue;
            of_race = of_race || races.contains(skill);
            of_profession = of_profession || own[who].contains(skill);
            if (t.ptr(e + kEntryCondition)) continue;
            const uint32_t state = t.u32(e + kEntryState);
            if (who != kRevenant) found[0] = e;
            else if (state >= kFirstLegendState && state < kFirstLegendState + chat::kLegends) found[state - kFirstLegendState + 1] = e;
        }
        if (!of_race && !of_profession) continue;   // a tool belt's or an old event's: nobody can put it on the bar
        for (size_t legend = 0; legend < found.size(); ++legend) {
            if (!found[legend]) continue;
            Skill s;
            s.palette = palette;
            s.profession = who;
            s.legend = static_cast<uint8_t>(legend);
            s.spec = static_cast<uint8_t>(t.id(*found[legend] + kEntrySpec, kSpecType));
            s.use = static_cast<Use>(use);
            s.race = of_race && !of_profession;
            s.skill = t.id(*found[legend], kSkillType);
            out.skills.push_back(s);
        }
    }
    if (!weapon.skills.empty()) out.weapons.push_back(std::move(weapon));
}

/// A skill's description: the text of the tip of its first detail.
uint32_t skill_text(const Thing& t) {
    const auto part = t.list(kSkillPart);
    const auto detail = part ? t.list(uint64_t{*part} + kPartDetails) : std::nullopt;
    const auto tip = detail ? t.list(uint64_t{*detail} + kDetailTip) : std::nullopt;
    return tip ? t.u32(uint64_t{*tip} + kTipText) : 0;
}

/// Where the skills and traits of the book are, and which skills work under water.
void read_places(Packs packs, Book& out) {
    std::set<uint32_t> skills, traits, water;
    for (const Skill& s : out.skills) skills.insert(s.skill);
    for (uint8_t l = 1; l <= chat::kLegends; ++l) skills.insert(chat::legend(l)->skill);
    for (const Weapon& w : out.weapons)
        for (const WeaponSkill& s : w.skills) skills.insert(s.skill);
    for (const Spec& s : out.specs) {
        traits.insert(s.majors.begin(), s.majors.end());
        traits.insert(s.minors.begin(), s.minors.end());
    }
    for (size_t i = 0; i < packs.size(); ++i) {
        if (!packs[i]) continue;
        for (const cntc::Object& o : packs[i]->objects) {
            const bool skill = o.type == kSkillType && skills.contains(o.data_id);
            if (!skill && !(o.type == kTraitType && traits.contains(o.data_id))) continue;
            const Thing t(packs, i, o);
            const Source from{{packs[i]->file_id, o.begin}, t.u32(skill ? kSkillName : kTraitName), skill ? skill_text(t) : t.u32(kTraitAbout), t.file(kSkillOrTraitIcon)};
            if ((skill ? out.skill_at : out.trait_at).emplace(o.data_id, from).second && skill && (t.u32(kSkillFlags) & kSkillUnderWater)) water.insert(o.data_id);
        }
    }
    for (Skill& s : out.skills) s.water = water.contains(s.skill);
}

template <class T, class K> const T* find_by(const std::vector<T>& rows, K T::*key, K value) {
    const auto it = std::ranges::find(rows, value, key);
    return it == rows.end() ? nullptr : &*it;
}

} // namespace

const Spec* Book::spec(uint8_t id) const { return id ? find_by(specs, &Spec::id, id) : nullptr; }
const Pet* Book::pet(uint8_t id) const { return id ? find_by(pets, &Pet::id, id) : nullptr; }
const Weapon* Book::weapon(uint16_t palette) const { return find_by(weapons, &Weapon::palette, palette); }

const Skill* Book::skill(uint16_t palette, uint8_t profession, uint8_t legend) const {
    const std::tuple key(palette, profession, profession == kRevenant ? legend : uint8_t(0));
    const auto it = std::lower_bound(skills.begin(), skills.end(), key,
                                     [](const Skill& s, const auto& k) { return std::tie(s.palette, s.profession, s.legend) < k; });
    return it != skills.end() && std::tie(it->palette, it->profession, it->legend) == key ? &*it : nullptr;
}

bool Book::can_hold(uint8_t profession, uint16_t palette) const {
    const Weapon* w = weapon(palette);
    return w && std::ranges::any_of(w->skills, [&](const WeaponSkill& s) { return s.profession == profession && s.land; });
}

Book read_build_book(Packs packs) {
    Book out;
    if (packs.empty() || !packs[0]) return out;
    const auto each = [&](uint32_t type, const auto& fn) {
        for (size_t p = 0; p < packs.size(); ++p) {
            if (!packs[p]) continue;
            for (const cntc::Object& o : packs[p]->objects)
                if (o.type == type) fn(Thing(packs, p, o), o);
        }
    };
    std::array<std::set<uint32_t>, 10> own;        // the skills a profession can learn
    std::array<std::vector<uint32_t>, 10> order;   // its specializations
    std::set<uint32_t> races;                      // the skills of the races
    each(kProfessionType, [&](const Thing& t, const cntc::Object&) {
        const uint32_t n = t.u32(kProfNumber);
        if (!n || n > 9) return;
        const auto skills = t.ids(kProfSkills, kProfSkillCount, kLearnedSize, kSkillType);
        own[n].insert(skills.begin(), skills.end());
        order[n] = t.ids(kProfSpecs, kProfSpecCount, 8, kSpecType);
    });
    each(kRaceType, [&](const Thing& t, const cntc::Object&) {
        const auto skills = t.ids(kRaceSkills, kRaceSkillCount, kLearnedSize, kSkillType);
        races.insert(skills.begin(), skills.end());
    });
    each(kSpecType, [&](const Thing& t, const cntc::Object& o) {
        Spec s;
        for (uint8_t p = 1; p <= 9; ++p)
            if (std::ranges::find(order[p], o.data_id) != order[p].end()) s.profession = p;
        const auto majors = t.list(kSpecMajors), minors = t.list(kSpecMinors);
        const uint32_t few = t.u32(kSpecMinors + 8);
        if (!s.profession || o.data_id > 0xff || !majors || !minors || t.u32(kSpecMajors + 8) != s.majors.size() || few < 3 || few > 8) return;
        s.id = static_cast<uint8_t>(o.data_id);
        s.elite = t.u32(kSpecElite) != 0;
        s.name_text = t.u32(kSpecName);
        s.about_text = t.u32(kSpecAbout);
        s.icon = t.file(kSpecIcon);
        s.background = t.file(kSpecBackground);
        for (uint32_t i = 0; i < 9; ++i) s.majors[i] = t.id(*majors + 8 * i, kTraitType);
        // An elite one has the training for its weapon before the three.
        for (uint32_t i = 0; i < 3; ++i) s.minors[i] = t.id(*minors + 8 * (few - 3 + i), kTraitType);
        out.specs.push_back(s);
    });
    std::ranges::sort(out.specs, {}, [&](const Spec& s) {
        return std::pair(s.profession, std::ranges::find(order[s.profession], uint32_t{s.id}) - order[s.profession].begin());
    });
    each(kPaletteType, [&](const Thing& t, const cntc::Object& o) { read_palette(t, o.data_id, own, races, out); });
    std::ranges::stable_sort(out.skills, {}, [](const Skill& s) { return std::tuple(s.palette, s.profession, s.legend); });
    std::ranges::sort(out.weapons, {}, &Weapon::palette);
    each(kPetType, [&](const Thing& t, const cntc::Object& o) {
        const cntc::Object* creature = t.object(kPetCreature, kCreatureType);
        if (!creature || !o.data_id || o.data_id > 0xff || !t.ptr(kPetOfRanger)) return;
        const cntc::Pack& home = *packs[t.ptr(kPetCreature).pack];
        const uint32_t moves = home.u32(*creature, kCreatureMoves);
        Pet p;
        p.id = static_cast<uint8_t>(o.data_id);
        p.name_text = home.u32(*creature, kCreatureName);
        p.about_text = t.u32(kPetAbout);
        p.icon = t.file(kPetIcon);
        p.land = (moves & kMovesOnLand) != 0;
        p.water = (moves & kMovesInWater) != 0;
        out.pets.push_back(p);
    });
    std::ranges::sort(out.pets, {}, &Pet::id);
    read_places(packs, out);
    return out;
}

} // namespace castlemist::build
