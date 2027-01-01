/// @file
/// @brief The tooltips of skills, buffs and traits (castlemist/format/tooltip.h), and the reader
///        under them.
///
/// Rules and offsets: docs/research/gw2-engine-skill-numbers.md and gw2-content-objects.md.
/// Items are in tooltip_items.cpp.

#include "castlemist/format/tooltip.h"

#include "castlemist/format/content_schema.h"

#include "tooltip_impl.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace castlemist::tooltip {

using namespace detail;

namespace {

#include "tooltip_tables.inc"

// Content types.
constexpr uint32_t kBarType = 65, kLabelType = 377, kSpecialization = 386, kBudgetType = 252;

// The value types: rows of the game's type table.
enum : uint32_t { kVLevel = 437, kVNumber = 439, kVNamed = 450 };

// Patterns and words of the game, by text number.
enum : uint32_t {
    kTLabelValue = 0xb986, kTTimes = 0x1fb3d, kTSeconds = 0xc034, kTBuffSeconds = 0xc1da, kTBuffTime = 0x1b3c6, kTAnd = 0xc273,
    kTTimeUnit = 0xc019, kTPlus = 0xc1dc, kTMinus = 0xc1d8, kTPercent = 0x879b7, kTGain = 0x115ab, kTLoss = 0x115a9,
    kTPercentGain = 0x1424d, kTPercentLoss = 0x11757, kTConversion = 0x8b179, kTDamage = 0xbcee,
    kTEvade = 0x3eb4f, kTStunBreak = 0xbfff, kTComboField = 0x22890, kTComboFinisher = 0x22891, kTDefiance = 0xf24f3,
    kTRange = 0x36b2c, kTUnblockable = 0x252da, kTSkillModes = 0xc2e72, kTTraitModes = 0xc4975,
    kTRecharge = 277884, kTAmmo = 605676, kTAmmoRecharge = 796772, kTInitiative = 47513, kTEnergy = 49081, kTEndurance = 166370,
    kTHealth = 46276, kTMostStacks = 590555, kTDamageToPlayers = 0xda014, kTDamageToOthers = 0xda18c, kTHealingSkill = 317409,
    kTUtilitySkill = 594178, kTEliteSkill = 317427, kTProfessionSkill = 594126,
};
constexpr uint32_t kIconGeneric = 156661, kIconRange = 156666, kIconStunBreak = 156654, kIconField = 156655, kIconFinisher = 156656;

constexpr uint32_t kFieldNames[] = {0x29187, 0x29188, 0x29185, 0x29189, 0x2918a, 0x2a9cb, 0x2a9cc, 0x2afee, 0x2bf3a, 0x2bf3b};
constexpr uint32_t kFinisherNames[] = {0x2d9ac, 0x2dc6e, 0x2dc6f, 0x2e809, 0x2ea8b, 0x2eac9, 0x2eb0f};
constexpr uint32_t kAttributeNames[] = {0xb4f7, 0xb757, 0xb737, 0xb972, 0xbbd4, 0x484d5, 0xc21b, 0xc21c, 0x88792, 0x88a1c, 0x38843, 0xf8e7b};
constexpr uint32_t kProfessionNames[] = {0, 47839, 46782, 48914, 47529, 46906, 48987, 46618, 48262, 394235};
constexpr uint32_t kWeaponNames[] = {23756, 47026, 23744, 23745, 47093, 23746, 23748, 47005, 19759, 0, 47169, 46333,
                                     46743, 23747, 21383, 47108, 19907, 0, 46981, 47586, 23883, 47180, 46714, 0};
constexpr uint32_t kFormNames[] = {0, 28096, 28092, 28104, 28100};   // a bar's form: the attunements
constexpr uint32_t kAnyWeapon = 24, kAnyForm = 23;
constexpr size_t kMostConditional = 24;   // changes of a buff that hold only with a trait or another buff

template <size_t N> uint32_t row(const uint32_t (&a)[N], uint32_t i) { return i < N ? a[i] : 0; }
template <size_t N> bool in(const Range (&a)[N], uint32_t v) {
    return std::any_of(std::begin(a), std::end(a), [v](const Range& r) { return v >= r.from && v <= r.to; });
}

/// To the next whole number, a half away from zero.
double round_whole(double v) { return v >= 0 ? std::floor(v + 0.5) : -std::floor(-v + 0.5); }

/// How many values a line of a kind reads.
constexpr uint8_t kValueCount[] = {6, 2, 3, 1, 1, 1, 4, 1, 1, 1, 1, 2, 2, 4, 1, 1, 2, 3, 0, 4, 2, 0};
constexpr uint32_t kLineBytes = 104, kNamedBytes = 64, kValueBytes = 48, kChangeBytes = 72;

std::string put(const char* pattern, const std::string& s) {
    const std::string p = pattern;
    const size_t at = p.find('%');
    return at == std::string::npos ? p : p.substr(0, at) + s + p.substr(at + 1);
}

/// The mode as the game marks lines and values: 2 PvE, 4 PvP, 8 WvW.
uint32_t mode_mask(Mode m) { return m == Mode::PvE ? 2u : m == Mode::PvP ? 4u : m == Mode::WvW ? 8u : 0u; }
/// The mode's number in the lists by mode: 1 PvE, 2 PvP, 3 WvW.
uint32_t mode_number(Mode m) { return m == Mode::PvP ? 2 : m == Mode::WvW ? 3 : 1; }
/// Whether a buff's change holds in a mode: 0 always, 1 not in PvP, 2 PvP, 3 WvW, 4 PvE.
bool change_holds(uint32_t rule, Mode m) {
    switch (rule) {
    case 0: return true;
    case 1: return m != Mode::PvP;
    case 2: return m == Mode::PvP;
    case 3: return m == Mode::WvW;
    case 4: return m == Mode::PvE || m == Mode::Any;
    default: return false;
    }
}
uint32_t id_of(At a) {
    const cntc::Object* o = a.object();
    return o ? o->data_id : 0;
}

} // namespace

// ----------------------------------------------------------------- reading --

namespace detail {

const cntc::Object* At::object() const {
    if (!pack) return nullptr;
    auto it = std::upper_bound(pack->objects.begin(), pack->objects.end(), o, [](uint32_t v, const cntc::Object& x) { return v < x.begin; });
    if (it == pack->objects.begin()) return nullptr;
    --it;
    return o < it->end ? &*it : nullptr;
}
uint32_t At::u32(uint32_t at) const {
    uint32_t v = 0;
    if (fits(at, 4)) std::memcpy(&v, pack->content.data() + o + at, 4);
    return v;
}
uint64_t At::u64(uint32_t at) const {
    uint64_t v = 0;
    if (fits(at, 8)) std::memcpy(&v, pack->content.data() + o + at, 8);
    return v;
}
float At::f32(uint32_t at) const {
    const uint32_t v = u32(at);
    float f;
    std::memcpy(&f, &v, 4);
    return std::isfinite(f) ? f : 0;
}

At Packs::follow(At from, uint32_t at) const {
    const At slot = from + at;
    const cntc::Object* x = slot.object();
    if (!x) return {};
    const uint32_t field = slot.o - x->begin;
    const auto r = std::lower_bound(x->refs.begin(), x->refs.end(), field, [](const cntc::Ref& a, uint32_t f) { return a.field < f; });
    if (r == x->refs.end() || r->field != field) return {};
    return this->at(r->external ? anchor + r->target_file_index : from.index, r->target_offset);
}
uint32_t Packs::file(At from, uint32_t at) const {
    const At slot = from + at;
    const cntc::Object* x = slot.object();
    if (!x || anchor >= packs.size() || !packs[anchor]) return 0;
    const std::vector<uint32_t>& ids = packs[anchor]->file_refs;
    for (const auto& [field, index] : x->files)
        if (field == slot.o - x->begin) return index < ids.size() ? ids[index] : 0;
    return 0;
}
List Packs::list(At from, uint32_t at, uint32_t stride) const {
    const At first = follow(from, at);
    const uint32_t n = from.u32(at + 8);
    if (!first || !n || n > first.pack->content.size() / stride || !first.fits(0, n * stride)) return {};
    return {first, n, stride};
}

const char* own_word(Own w, uint32_t language) {
    static constexpr const char* kWords[static_cast<size_t>(Own::Count_)][5] = {
        {"Only for: ", "Seulement pour : ", "Nur für: ", "Solo para: ", "仅限："},
        {"Needs: ", "Nécessite : ", "Benötigt: ", "Necesita: ", "需要："},
        {"Not under water", "Pas sous l'eau", "Nicht unter Wasser", "No bajo el agua", "水下不可用"},
        {"Only under water", "Seulement sous l'eau", "Nur unter Wasser", "Solo bajo el agua", "仅限水下"},
        {"with %", "avec %", "mit %", "con %", "拥有%时"},
        {"if the giver has %", "si la source a %", "wenn der Auslöser % hat", "si quien lo da tiene %", "施放者拥有%时"},
        {"Cost", "Coût", "Kosten", "Coste", "消耗"},
        {"Upkeep", "Entretien", "Unterhalt", "Mantenimiento", "维持"},
        {"% each second", "% par seconde", "% pro Sekunde", "% por segundo", "每秒%"},
        {"% every 3 seconds", "% toutes les 3 secondes", "% alle 3 Sekunden", "% cada 3 segundos", "每3秒%"},
        {"% every 10 seconds", "% toutes les 10 secondes", "% alle 10 Sekunden", "% cada 10 segundos", "每10秒%"},
        {"Longest time", "Durée maximale", "Längste Dauer", "Duración máxima", "最长持续时间"},
        {" or ", " ou ", " oder ", " o ", "或"},
        {"Weapon Skill", "Compétence d'arme", "Waffenfertigkeit", "Habilidad de arma", "武器技能"},
        {"Boon", "Avantage", "Segen", "Bendición", "增益"},
        {"Condition", "Altération", "Zustand", "Condición", "症状"},
        {"locked text %", "texte verrouillé %", "gesperrter Text %", "texto bloqueado %", "锁定文本%"},
    };
    const size_t l = language == 2 ? 1 : language == 3 ? 2 : language == 4 ? 3 : language == 5 ? 4 : 0;
    return kWords[static_cast<size_t>(w)][l];
}

} // namespace detail

// ------------------------------------------------------------------- words --

std::string Tooltips::Impl::stored(uint32_t text, bool* locked) {
    if (!text) return {};
    const cmap::GameText t = texts.stored(text);
    if (locked) *locked = t.locked;
    return t.locked ? std::string() : t.text;
}
std::string Tooltips::Impl::fill(uint32_t pattern, const std::vector<std::string>& args, bool plural) {
    return fill_text(stored(pattern), args, plural);
}
std::string Tooltips::Impl::words(uint32_t text) {
    bool locked = false;
    const std::string s = stored(text, &locked);
    return locked ? put(own_word(Own::LockedText, language), std::to_string(text)) : fill_text(s);
}
std::string Tooltips::Impl::seconds(double ms) { return fill(kTSeconds, {quarter(ms / 1000)}, ms != 1000); }

std::string Tooltips::Impl::buff_label(const std::string& name, double ms) {
    if (ms <= 0) return name;
    if (ms < 60'000) return fill(kTBuffSeconds, {name, quarter(ms / 1000)});
    static constexpr struct { double ms; uint32_t unit; } kUnits[] = {{604'800'000, 47796}, {86'400'000, 46447}, {3'600'000, 47713}, {60'000, 47578}};
    std::string time;
    for (const auto& u : kUnits)
        if (ms >= u.ms) {
            time = fill(kTTimeUnit, {words(u.unit), whole(std::floor(ms / u.ms))});
            break;
        }
    return fill(kTBuffTime, {name, time});
}
std::string Tooltips::Impl::joined(const std::string& label, const std::string& value) {
    return value.empty() ? label : label.empty() ? value : fill(kTLabelValue, {label, value});
}
std::string Tooltips::Impl::attribute_name(uint32_t a) { return words(row(kAttributeNames, a)); }

std::string Tooltips::Impl::name_of(At object) {
    const cntc::Object* x = object.object();
    if (!x) return {};
    const At top{object.pack, object.index, x->begin};
    uint32_t text = 0;
    const char* kind = "Object ";
    switch (x->type) {
    case kSkill: text = buff_title(top); kind = top.u32(88) == 1 ? "Buff " : "Skill "; break;
    case kTrait: text = top.u32(100); kind = "Trait "; break;
    case kItem: {
        const std::string s = item_name(top);
        return s.empty() ? "Item " + std::to_string(x->data_id) : s;
    }
    case kSpecialization: text = top.u32(44); kind = "Specialization "; break;
    default: break;
    }
    const std::string s = fill_text(stored(text));
    return s.empty() ? kind + std::to_string(x->data_id) : s;
}
uint32_t Tooltips::Impl::buff_title(At skill) {
    if (skill.u32(88) == 1)
        if (const At part = packs.follow(skill, 96))
            if (const List d = packs.list(part, 32, 64); d.count)
                if (const At s = packs.follow(d[0], 0))
                    if (const uint32_t t = s.u32(20)) return t;
    return skill.u32(52);
}

// ------------------------------------------------------------------ values --

Value Tooltips::Impl::value_at(At at) {
    Value v;
    if (!at.fits(0, 16)) return v;
    v.type = at.u32();
    v.link = packs.follow(at, 8);
    if (v.link) return v;
    switch (v.type) {
    case kVNumber: v.number = at.f32(8); break;
    case kVLevel: v.low = at.i32(8); v.high = at.i32(12); v.number = v.high; break;
    default: v.number = at.i32(8); break;
    }
    return v;
}

void Tooltips::Impl::read_named(std::unordered_map<uint32_t, Value>& to, At part, uint32_t at) {
    const List l = packs.list(part, at, kNamedBytes);
    for (uint32_t i = 0; i < l.count; ++i) to[l[i].u32(8)] = value_at(l[i] + 16);
}

/// The first detail of a skill or buff, with the named values of the mode laid over the common ones.
std::optional<Tooltips::Impl::Detail> Tooltips::Impl::detail_of(At skill) {
    const At part = packs.follow(skill, 96);
    if (!part) return std::nullopt;
    const bool buff = skill.u32(88) == 1;
    const List l = buff ? packs.list(part, 32, 64) : packs.list(part, 168, 48);
    if (!l.count) return std::nullopt;
    Detail d;
    d.skill = skill;
    d.part = part;
    d.at = l[0];
    d.buff = buff;
    d.fixed = skill.u32(56) >> 3 & 1;
    d.tip = packs.follow(d.at, buff ? 8 : 0);
    if (const At named = packs.follow(d.at, buff ? 32 : 8)) read_named(d.named, named, 8);
    const List by_mode = packs.list(d.at, buff ? 48 : 32, 24);
    d.has_modes = by_mode.count != 0;
    for (uint32_t i = 0; i < by_mode.count; ++i)
        if (by_mode[i].u32() & mode_mask(options.mode)) {
            read_named(d.mode_named, by_mode[i], 8);
            break;
        }
    return d;
}

std::vector<Value> Tooltips::Impl::values_of(const Detail& d, At line, uint32_t kind) {
    std::vector<Value> out;
    const At at = packs.follow(line, 64);
    if (!at || kind >= std::size(kValueCount)) return out;
    for (uint32_t i = 0; i < kValueCount[kind]; ++i) {
        const At one = at + i * kValueBytes;
        Value v;
        if (one.u32() == kVNamed) {
            const uint32_t hash = one.u32(16);
            if (const auto m = d.mode_named.find(hash); m != d.mode_named.end()) v = m->second;
            else if (const auto c = d.named.find(hash); c != d.named.end()) v = c->second;
        } else {
            v = value_at(one);
        }
        out.push_back(v);
    }
    return out;
}

// ----------------------------------------------------------------- numbers --

double Tooltips::Impl::attribute(uint32_t a) const {
    if (a == 1 || a == 6 || a == 7) asked_numbers = true;
    switch (a) {
    case 1: return options.numbers.power;
    case 6: return options.numbers.healing;
    case 7: return options.numbers.condition;
    case 2: case 3: case 4: return 1000;   // a level 80 character without equipment
    default: return 0;
    }
}
int Tooltips::Impl::level() const { return std::clamp(options.numbers.level, 0, 100); }

/// The middle strength of the weapon a skill belongs to; without one weapon 690.5 at level 80.
double Tooltips::Impl::weapon_strength(At skill) {
    std::vector<uint32_t> weapons;
    const List bars = packs.list(skill, 136, 8);
    for (uint32_t i = 0; i < bars.count; ++i)
        if (const At bar = packs.follow(bars[i], 0); bar && bar.u32(0x44) != kAnyWeapon) weapons.push_back(bar.u32(0x44));
    const uint32_t w = weapons.size() == 1 && weapons[0] < 24 ? weapons[0] : 0;
    const double middle = kItemPower[level()] * double{kWeaponPower[w * 2]} * double{kRarityPower[2]};
    const double spread = kWeaponPower[w * 2 + 1];
    return (std::ceil(middle - middle * spread) + std::ceil(middle + middle * spread)) / 2;
}

double Tooltips::Impl::damage(const Detail& d, double flat, double factor, double hits) {
    if (d.fixed) return round_whole(flat * factor) * hits;
    const double foe = kFoeDefense[level()] + kFoeToughness[level()];
    return round_whole(std::max(1.0, (weapon_strength(d.skill) + flat) * attribute(1) / foe * factor)) * hits;
}

/// One change of a buff, before stacks and time.
double Tooltips::Impl::change_value(At c) const {
    const double a = c.f32(8), b = c.f32(12), k = c.f32(16), l = level();
    switch (c.u32(4)) {
    case 1: return a + b * l + part_of(7, k);
    case 2: return a + b * l * l + part_of(7, k);
    case 3: return a + b * l + part_of(5, k);
    case 4: return a + b * l * l + part_of(5, k);
    case 6: return a;
    case 7: return a + b * l + part_of(6, k);
    case 8: return a + b * l * l + part_of(6, k);
    case 13: return a + b * l + part_of(1, k);
    case 14: return a + b * l * l + part_of(1, k);
    case 12: return a + b;
    default: return a + b * l;
    }
}

std::string Tooltips::Impl::change_text(uint32_t kind, double v, At first) {
    if (kind == 0x2b || kind == 0x2d) v -= 100;
    const std::string number = in(kWholeChanges, kind) ? whole(std::fabs(v)) : quarter(std::fabs(v));
    uint32_t text = kind < std::size(kChangeNames) ? kChangeNames[kind] : 0;
    const uint32_t flags = first.u32(40);
    if (kind == 0x45) text = flags >> 3 & 1 ? kTDamageToOthers : flags >> 4 & 1 ? kTDamageToPlayers : text;
    const At target = packs.follow(first, 24);
    const std::string about = target ? name_of(target) : std::string();
    std::string name = fill_text(stored(text), {about});
    if ((kind == 0x23 || kind == 0x24) && !about.empty()) name = language == 0 ? about + " Duration" : name + " (" + about + ")";
    if (name.empty()) return {};
    const bool percent = in(kPercentChanges, kind);
    return fill(percent ? v < 0 ? kTPercentLoss : kTPercentGain : v < 0 ? kTLoss : kTGain, {name, number});
}

/// What a buff does, one text for each kind of change. @p all: also the changes that hold only
/// with a trait or another buff.
std::vector<Tooltips::Impl::Change> Tooltips::Impl::changes(At buff, double stacks, double ms, bool all) {
    std::vector<Change> out;
    const At part = packs.follow(buff, 96);
    const List d = part && buff.u32(88) == 1 ? packs.list(part, 32, 64) : List{};
    if (!d.count) return out;
    const uint32_t stacking = part.u32(12);
    // Changes of one kind and target count together; of kind 0x54 only the largest.
    struct Sum {
        At first, target;
        uint32_t kind = 0, own = 0, trait = 0;
        double v = 0;
        std::string condition;
    };
    std::vector<Sum> sums;
    const auto take = [&](At c, uint32_t own) {   // true: it takes the place of the rest
        if (!change_holds(c.u32(20), options.mode)) return false;
        Sum s{c, packs.follow(c, 24), c.u32(), own, 0, change_value(c), {}};
        static constexpr struct { uint32_t at; Own word; } kWhen[] = {{32, Own::GiverHas}, {48, Own::With}, {56, Own::GiverHas}, {64, Own::With}};
        for (const auto& w : kWhen)
            if (const At x = packs.follow(c, w.at)) {
                if (!all) return false;
                s.condition += (s.condition.empty() ? "" : ", ") + put(own_word(w.word, language), name_of(x));
                if (w.at == 48) s.trait = id_of(x);
            }
        const bool alone = s.condition.empty() && (c.u32(40) & 1);
        for (Sum& x : sums)
            if (!own && !x.own && x.kind == s.kind && x.condition == s.condition && bool(x.target) == bool(s.target) && (!s.target || x.target == s.target)) {
                if (s.kind != 0x54) x.v += s.v;
                else if (std::fabs(s.v) > std::fabs(x.v)) x.v = s.v;
                return alone;
            }
        sums.push_back(std::move(s));
        return alone;
    };
    const List general = packs.list(d[0], 16, kChangeBytes);
    for (uint32_t i = 0; i < general.count; ++i)
        if (take(general[i], 0)) break;
    if (const At s = packs.follow(d[0], 0)) {   // changes with words of their own
        const List own = packs.list(s, 0, 16);
        for (uint32_t i = 0; i < own.count; ++i)
            if (const At c = packs.follow(own[i], 0); c && own[i].u32(8))
                if (take(c, own[i].u32(8))) break;
    }
    for (Sum& s : sums) {
        const bool by_time = (s.kind >= 0x46 && s.kind <= 0x4d) || s.kind == 0x5a;
        if (stacking == 4 ? !in(kUnstackedChanges, s.kind) : (stacking == 1 || stacking == 3) && by_time) s.v *= std::max(1.0, stacks);
        if (by_time && ms > 0) s.v *= ms / 1000 / (s.kind == 0x4a ? 3 : s.kind == 0x4b ? 10 : 1);
        Change c;
        const std::string number = whole(std::fabs(s.v));
        c.text = s.own ? fill_text(stored(s.own), {number, number}) : change_text(s.kind, s.v, s.first);
        if (c.text.empty()) continue;
        if (by_time && ms <= 0)
            c.text = put(own_word(s.kind == 0x4a ? Own::Each3Seconds : s.kind == 0x4b ? Own::Each10Seconds : Own::EachSecond, language), c.text);
        c.condition = std::move(s.condition);
        c.trait = s.trait;
        c.value = s.v;
        c.kind = s.kind;
        c.place = s.first.o;
        out.push_back(std::move(c));
    }
    return out;
}

/// What a line says about a buff: its own short text, its changes, else its long text.
/// @p long_first: as an item says it, the long text before the changes. A locked text only counts
/// when there is nothing else to say.
std::string Tooltips::Impl::buff_text(At buff, double stacks, double ms, bool long_first) {
    const At part = packs.follow(buff, 96);
    const List d = part && buff.u32(88) == 1 ? packs.list(part, 32, 64) : List{};
    if (!d.count) return {};
    const uint32_t own = packs.follow(d[0], 0).u32(16), full = packs.follow(d[0], 8).u32(52);
    for (const uint32_t text : {own, long_first ? full : 0u})
        if (std::string s = fill_text(stored(text)); !s.empty()) return s;
    std::string out;
    for (const Change& c : changes(buff, stacks, ms, false)) {
        if (!out.empty()) out += language == 5 ? "，" : ", ";
        out += c.text;
    }
    if (!out.empty()) return out;
    return words(own ? own : full);
}

// ------------------------------------------------------------------- lines --

void Tooltips::Impl::buff_line(Line& l, At buff, double stacks, double ms) {
    if (!buff) return;
    l.link_type = kSkill;
    l.link_id = id_of(buff);
    if (const auto d = detail_of(buff); d && d->buff) l.buff_group = static_cast<int>(d->part.u32(24));
    l.label = buff_label(name_of(buff), ms);
    l.value = buff_text(buff, stacks, ms);
    l.stacks = static_cast<int>(stacks);
    if (const uint32_t f = packs.file(buff, 80); f && l.kind != kBuffFrom) l.icon = f;
}

/// Writes one line of the game from its values: one or, for a list of buffs, some.
void Tooltips::Impl::write(const Detail& d, Line l, At line, const std::vector<Value>& v, std::vector<Line>& out) {
    const uint32_t label_text = line.u32(8) ? line.u32(8) : definition(line).u32(40);
    const std::string label = words(label_text);
    const auto n = [&](size_t i) { return i < v.size() ? v[i].number : 0.0; };
    const auto link = [&](size_t i) { return i < v.size() ? v[i].link : At{}; };
    const auto word = [&](uint32_t at) { return packs.follow(line, 64).u32(at); };
    const auto times = [&](double hits, const std::string& s) { return hits > 1 ? fill(kTTimes, {s, whole(hits)}) : s; };
    for (const Value& x : v) l.numbers.push_back(x.number);
    l.label = label;
    switch (l.kind) {
    case kAttribute: {
        const double hits = std::max(1.0, n(5));
        l.attribute = static_cast<uint32_t>(n(1));
        l.amount = round_whole((round_whole(n(0)) + round_whole(part_of(l.attribute, n(2))) + round_whole(std::pow(level(), n(3)) * n(4))) * hits);
        l.value = whole(*l.amount);
        l.label = times(hits, label);
        break;
    }
    case kGain: {
        l.attribute = static_cast<uint32_t>(n(1));
        double by = n(0);
        if (!v.empty() && v[0].type == kVLevel) by = v[0].low + (v[0].high - v[0].low) * std::min(80, level()) / 80.0;
        if (!line.u32(8))
            if (const std::string a = attribute_name(l.attribute); !a.empty()) l.label = a;
        l.value = fill(by < 0 ? kTMinus : kTPlus, {whole(std::fabs(by))});
        break;
    }
    case kBuff: buff_line(l, link(1), n(0), n(2)); break;
    case kBuffFrom:
        if (const At from = link(2)) l.icon = packs.file(from, 80);
        buff_line(l, link(1), n(0), n(3));
        break;
    case kBuffList: {
        const List rows = packs.list(link(0), 40, 32);
        const uint32_t mask = mode_mask(options.mode);
        for (uint32_t i = 0; i < rows.count; ++i) {
            const uint32_t modes = rows[i].u32(28);
            if (mask && modes && !(modes & 1) && !(modes & mask)) continue;
            Line one = l;
            one.place += i;
            buff_line(one, packs.follow(rows[i], 24), 1, 0);
            one.text = joined(one.label, one.value);
            out.push_back(std::move(one));
        }
        return;
    }
    case kRemoves:
        if (const At buff = link(0)) {
            l.link_type = kSkill;
            l.link_id = id_of(buff);
            l.icon = packs.file(buff, 80);
            l.label = fill(label_text, {name_of(buff)});
        }
        break;
    case kDistance: l.value = whole(n(0)); break;
    case kHeal: {
        const double hits = std::max(1.0, n(3));
        l.attribute = static_cast<uint32_t>(n(1));
        l.amount = round_whole((n(0) + std::trunc(part_of(l.attribute, n(2)))) * hits);
        l.value = whole(*l.amount);
        l.label = times(hits, label);
        break;
    }
    case kNumber: l.value = quarter(n(0)); break;
    case 8: case 9: case 10: case 11: case 12: l.value = fill(kTPercent, {quarter(n(0))}); break;
    case kDamage: {
        const double hits = std::max(1.0, n(2));
        l.label = times(hits, label.empty() ? words(kTDamage) : label);
        l.amount = round_whole(damage(d, n(0), n(1), hits));
        l.value = whole(*l.amount);
        break;
    }
    case kTime: l.value = seconds(n(0)); break;
    case kComboField: l.value = words(row(kFieldNames, l.attribute = word(0))); break;
    case kComboFinisher: l.value = words(row(kFinisherNames, l.attribute = word(kValueBytes))); break;
    case kConversion:
        l.attribute = static_cast<uint32_t>(n(0));
        l.attribute_to = static_cast<uint32_t>(n(1));
        l.label = fill(kTConversion, {attribute_name(l.attribute), attribute_name(l.attribute_to)});
        l.value = fill(kTPercent, {whole(n(2))});
        break;
    case kRechargeOf:
        if (const At first = link(0)) {
            l.icon = packs.file(first, 80);
            l.label = fill(label_text, {name_of(first)});
        }
        if (const At second = link(1)) {
            l.link_type = kSkill;
            l.link_id = id_of(second);
            l.value = name_of(second);
        }
        break;
    case kNote: break;
    default: return;   // 21 shows nothing
    }
    l.text = joined(l.label, l.value);
    out.push_back(std::move(l));
}

At Tooltips::Impl::definition(At line) {
    if (const At d = packs.follow(line, 40)) return d;
    const auto it = definitions.find(line.u32(48));
    return line.u32(48) && it != definitions.end() ? it->second : At{};
}

/// The lines of one list, sorted as the game sorts them. @p from: the trait that adds them.
void Tooltips::Impl::take_lines(const Detail& d, const List& list, const std::string& section, std::vector<Line>& out, Seen& seen, At from) {
    struct Sorted { int order; Line line; };
    std::vector<Sorted> rows;
    const uint32_t mask = mode_mask(options.mode);
    for (uint32_t i = 0; i < list.count; ++i) {
        const At at = list[i];
        if (from && !at.u32(52)) continue;   // only the lines meant for other tooltips
        uint32_t modes = at.u32(96);
        if (const uint32_t one = at.u32(76); one && one < 4) modes |= 1u << one;
        if (modes & 1) modes = 0;
        if (modes) seen.by_mode = true;
        if (mask && modes && !(modes & mask)) continue;
        const At def = definition(at);
        Line l;
        l.kind = static_cast<int>(at.u32(72));
        l.modes = static_cast<uint8_t>(modes & 0xE);
        l.section = section;
        l.place = at.o;
        l.icon = def ? packs.file(def, 48) : 0;
        if (!l.icon) l.icon = kIconGeneric;
        if (At trait = from ? from : packs.follow(at, 32)) {
            l.trait = id_of(trait);
            l.trait_name = name_of(trait);
            l.condition = put(own_word(Own::With, language), l.trait_name);
        }
        const std::vector<Value> v = values_of(d, at, at.u32(72));
        if (def && !l.trait) {
            // Two of the label objects stand for Defiance Break itself: one gives the number, one adds 150.
            const auto guid = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t e) { return def.u32() == a && def.u32(4) == b && def.u32(8) == c && def.u32(12) == e; };
            const double first = v.empty() ? 0 : v[0].number;
            if (guid(0xF890D9ABu, 0x4A35194Au, 0x897A528Eu, 0xEA43A6FAu)) {
                seen.defiance_set = first;
                if (options.mode != Mode::Any) continue;
            } else if (guid(0x0C927538u, 0x4ED9B01Eu, 0xDA620B91u, 0x3530A0C6u) || def.u32(60) == 7) {
                seen.defiance += 150;
            } else if (def.u32(60) == 5) {
                seen.defiance += 232;
            } else if (const uint32_t k = def.u32(60); k >= 0x11 && k <= 0x17 && (k & 1) && l.kind == kTime) {
                seen.defiance += std::max(100.0, std::floor(first / 10));
            }
        }
        std::vector<Line> made;
        write(d, std::move(l), at, v, made);
        for (Line& one : made) rows.push_back({def ? def.i32(56) : 0, std::move(one)});
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Sorted& a, const Sorted& b) { return a.order < b.order; });
    for (Sorted& r : rows) out.push_back(std::move(r.line));
}

/// All lines of a skill or buff. @p whole: also the corner; else it is a trait's skill.
void Tooltips::Impl::skill_lines(At skill, Tooltip& t, bool whole, const std::string& title) {
    const auto d = detail_of(skill);
    if (!d) return;
    const At tip = d->tip, part = d->part;
    const uint32_t flags = tip.u32(48);
    Seen seen;
    seen.by_mode = d->has_modes;
    std::vector<Line> grouped;
    if (tip) {
        take_lines(*d, packs.list(tip, 32, kLineBytes), title, t.lines, seen);
        const List groups = packs.list(tip, 16, 40);
        for (uint32_t i = 0; i < groups.count; ++i) {
            const std::string name = words(groups[i].u32(16));
            take_lines(*d, packs.list(groups[i], 0, kLineBytes), name.empty() ? title : name, name.empty() ? t.lines : grouped, seen);
        }
        const List traits = options.mode == Mode::Any ? List{} : packs.list(tip, 56, 8);
        for (uint32_t i = 0; i < traits.count; ++i) {   // lines a trait adds to this skill
            const At trait = packs.follow(traits[i], 0);
            if (const At s = trait ? trait_effect(trait) : At{})
                if (const auto sd = detail_of(s); sd && sd->tip) take_lines(*sd, packs.list(sd->tip, 32, kLineBytes), title, t.lines, seen, trait);
        }
    }

    const auto closing = [&](int kind, uint32_t icon, uint32_t label, const std::string& value = {}, double number = 0, uint32_t word = 0) {
        Line l;
        l.kind = kind;
        l.icon = icon;
        l.label = words(label);
        l.value = value;
        l.text = joined(l.label, value);
        l.attribute = word;
        l.section = title;
        if (number != 0) l.numbers.push_back(number);
        t.lines.push_back(std::move(l));
    };
    const auto of_mode = [&](uint32_t list, uint32_t stride, uint32_t value, double common, bool real = false) {
        const List l = packs.list(part, list, stride);
        if (l.count) seen.by_mode = true;
        for (uint32_t i = 0; i < l.count; ++i)
            if (l[i].u32() == mode_number(options.mode)) return real ? double{l[i].f32(value)} : static_cast<double>(l[i].i32(value));
        return common;
    };
    if (whole && !d->buff && options.evade && !(flags & 1))
        if (const int ms = options.evade(part.u64(0), part.u64(24)); ms > 0) closing(kEvade, kIconGeneric, kTEvade, seconds(ms), ms);
    const uint32_t bits = skill.u32(56), field = skill.u32(44), finisher = skill.u32(48);
    if (bits >> 5 & 1) closing(kStunBreak, kIconStunBreak, kTStunBreak);
    if (field < std::size(kFieldNames)) closing(kField, kIconField, kTComboField, words(kFieldNames[field]), 0, field);
    if (finisher < std::size(kFinisherNames)) closing(kFinisher, kIconFinisher, kTComboFinisher, words(kFinisherNames[finisher]), 0, finisher);
    if (!d->buff) {
        const double defiance = seen.defiance_set > 0 ? seen.defiance_set : seen.defiance;
        if (defiance > 0) closing(kDefiance, kIconGeneric, kTDefiance, this->whole(defiance), defiance);
        const double range = of_mode(0x150, 12, 8, part.f32(0xa4), true);
        if (range > 0 && (!(flags & 2) || options.mode == Mode::Any)) closing(kRange, kIconRange, kTRange, this->whole(range), range);
    }
    if (flags & 4) closing(kUnblockable, kIconGeneric, kTUnblockable);
    for (Line& l : grouped) t.lines.push_back(std::move(l));

    const auto corner = [&](Corner::What what, double v, std::string label, std::string value) {
        t.corner.push_back({what, v, std::move(label), std::move(value), false, {}});
    };
    double recharge = 0;
    if (d->buff) {
        recharge = of_mode(56, 16, 8, part.i32(48));
    } else if (whole) {
        const uint32_t profession = profession_of(skill);
        if (const double v = of_mode(0x120, 8, 4, part.i32(0x4c)); v > 0)
            corner(Corner::What::Cost, v, profession == 5 ? words(kTInitiative) : profession == 9 ? words(kTEnergy) : own_word(Own::Cost, language), this->whole(v));
        if (const double v = of_mode(0x100, 8, 4, part.i32(0x50)); v > 0) corner(Corner::What::Endurance, v, words(kTEndurance), fill(kTPercent, {this->whole(v)}));
        if (const double v = of_mode(0x110, 8, 4, part.f32(0x54), true); v > 0) corner(Corner::What::Health, v, words(kTHealth), fill(kTPercent, {quarter(v)}));
        if (const double v = of_mode(0x130, 8, 4, part.i32(0xe8)); v != 0) corner(Corner::What::Upkeep, v, own_word(Own::Upkeep, language), quarter(v));
        const double ammo = of_mode(0x190, 8, 4, part.i32(0xf0)), each = of_mode(0x1a0, 8, 4, part.i32(0xf8));
        if (ammo > 0) corner(Corner::What::Ammo, ammo, words(kTAmmo), this->whole(ammo));
        if (ammo > 0 && each > 0) corner(Corner::What::AmmoRecharge, each / 1000, words(kTAmmoRecharge), seconds(each));
        recharge = of_mode(0x160, 16, 8, part.i32(0x90));
    }
    if (recharge > 0 && (!(flags & 8) || options.mode == Mode::Any)) corner(Corner::What::Recharge, recharge / 1000, words(kTRecharge), seconds(recharge));
    if (seen.by_mode) t.mode_note = words(whole ? kTSkillModes : kTTraitModes);
}

// -------------------------------------------------------------------- bars --

/// The profession whose skill bars hold the skill, 0 for none or several.
uint32_t Tooltips::Impl::profession_of(At skill) {
    uint32_t found = 0;
    for (const Place& p : places_of(skill)) {
        if (!p.profession) continue;
        if (found && found != p.profession) return 0;
        found = p.profession;
    }
    return found;
}

std::vector<Tooltips::Impl::Place> Tooltips::Impl::places_of(At skill) {
    std::vector<Place> out;
    const List bars = packs.list(skill, 136, 8);
    for (uint32_t i = 0; i < bars.count; ++i) {
        const At bar = packs.follow(bars[i], 0);
        if (!bar.object() || bar.object()->type != kBarType) continue;
        const List groups = packs.list(bar, 0x30, 24);
        for (uint32_t g = 0; g < groups.count; ++g) {
            const List choices = packs.list(groups[g], 8, 0x70);
            for (uint32_t c = 0; c < choices.count; ++c) {
                const At one = choices[c];
                if (const At of = packs.follow(one, 0); !of || !(of == skill)) continue;
                out.push_back({bar.u32(0x40), bar.u32(0x44), groups[g].u32(), one.u32(0x24), packs.follow(one, 0x40), packs.follow(one, 0x50), groups[g].u32(4)});
            }
        }
    }
    return out;
}

/// "Only for: Elementalist", "Needs: Staff, Fire".
void Tooltips::Impl::skill_needs(At skill, Tooltip& t) {
    std::vector<Place> places = places_of(skill);
    // Bars of creatures and bundles name no profession: they say nothing when a profession's own bar has it.
    if (std::any_of(places.begin(), places.end(), [](const Place& p) { return p.profession != 0; }))
        std::erase_if(places, [](const Place& p) { return p.profession == 0; });
    for (const Place& p : places) {
        const std::string weapon = p.kind == 2 ? words(row(kWeaponNames, p.weapon)) : std::string();
        t.places.push_back({words(row(kProfessionNames, p.profession)), weapon, p.kind, p.slot});
    }
    // A need only counts when every place has it; what differs is joined with "or".
    const auto one_of = [&](auto&& name) {
        std::vector<std::string> names;
        for (const Place& p : places) {
            const std::string n = name(p);
            if (n.empty()) return std::string();
            if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
        }
        std::string s;
        if (names.size() > 4) return s;
        for (const std::string& n : names) s += (s.empty() ? "" : own_word(Own::Or, language)) + n;
        return s;
    };
    if (const std::string s = one_of([&](const Place& p) { return words(row(kProfessionNames, p.profession)); }); !s.empty())
        t.needs.push_back(own_word(Own::OnlyFor, language) + s);
    std::string needs;
    const auto need = [&](const std::string& s) {
        if (!s.empty()) needs += (needs.empty() ? "" : ", ") + s;
    };
    need(one_of([&](const Place& p) { return words(row(kWeaponNames, p.weapon)); }));
    need(one_of([&](const Place& p) { return words(row(kFormNames, p.form)); }));
    need(one_of([&](const Place& p) { return p.specialization ? name_of(p.specialization) : std::string(); }));
    need(one_of([&](const Place& p) { return p.trait ? name_of(p.trait) : std::string(); }));
    if (!needs.empty()) t.needs.push_back(own_word(Own::Needs, language) + needs);
    const uint32_t bits = skill.u32(56);
    const bool land = bits >> 26 & 1, water = bits >> 28 & 1;
    if (!places.empty() && land != water) t.needs.emplace_back(own_word(land ? Own::NotUnderWater : Own::OnlyUnderWater, language));

    const auto all = [&](uint32_t kind) { return !places.empty() && std::all_of(places.begin(), places.end(), [&](const Place& p) { return p.kind == kind; }); };
    if (all(4)) t.about.push_back(words(kTHealingSkill));
    else if (all(9)) t.about.push_back(words(kTUtilitySkill));
    else if (all(1)) t.about.push_back(words(kTEliteSkill));
    else if (all(7)) t.about.push_back(words(kTProfessionSkill));
    else if (all(2) && places.front().weapon < kAnyWeapon) t.about.emplace_back(own_word(Own::WeaponSkill, language));
}

// ---------------------------------------------------------------- tooltips --

void Tooltips::Impl::name_and_text(Tooltip& t, uint32_t name, uint32_t text) {
    t.name_text = name;
    t.name = fill_text(stored(name, &t.name_locked));
    t.text_number = text;
    t.text = fill_text(stored(text, &t.text_locked));
}

void Tooltips::Impl::skill(At o, Tooltip& t) {
    t.buff = o.u32(88) == 1;
    t.icon = packs.file(o, 80);
    const auto d = detail_of(o);
    name_and_text(t, o.u32(52), d && d->tip ? d->tip.u32(52) : 0);
    skill_lines(o, t, true, {});
    if (!t.buff) {
        skill_needs(o, t);
        t.instant = (o.u32(56) & (1u << 19)) != 0;
        if (d) {
            t.sequence = d->part.u64(0);
            t.clip = d->part.u64(24);
            if (!t.sequence) {
                t.sequence = d->part.u64(8);
                t.clip = d->part.u64(16);
            }
        }
        return;
    }
    if (t.name.empty())   // the short title can be open when the name is not
        if (const uint32_t title = buff_title(o); title && title != t.name_text)
            if (const std::string s = fill_text(stored(title)); !s.empty()) t.name = s, t.name_locked = false;
    if (!d) return;
    const uint32_t group = d->part.u32(24), stacking = d->part.u32(12);
    if (group == 2) t.about.emplace_back(own_word(Own::Condition, language));
    // What it does.
    size_t with = 0;
    std::vector<Change> does = changes(o, 1, 0, true);
    std::stable_partition(does.begin(), does.end(), [](const Change& c) { return c.condition.empty(); });   // what always holds comes first
    for (Change& c : does) {
        if (!c.condition.empty() && ++with > kMostConditional) continue;
        Line l;
        l.kind = kChange;
        l.icon = t.icon;
        l.value = c.text;
        l.text = std::move(c.text);
        l.condition = std::move(c.condition);
        l.trait = c.trait;
        l.numbers = {c.value};
        l.attribute = c.kind;
        l.place = c.place;
        t.lines.push_back(std::move(l));
    }
    if (const uint32_t most = d->part.u32(8); most > 1 && stacking == 4) t.notes.push_back(joined(words(kTMostStacks), whole(most)));
    if (const uint32_t ms = d->part.u32(112); ms) t.notes.push_back(joined(own_word(Own::LongestTime, language), seconds(ms)));
}

At Tooltips::Impl::trait_effect(At trait) {
    const At ref = packs.follow(trait, 64);   // a pointer to the pointer
    return ref ? packs.follow(ref, 0) : At{};
}

void Tooltips::Impl::trait(At o, Tooltip& t) {
    t.icon = packs.file(o, 80);
    name_and_text(t, o.u32(100), o.u32(104));
    const At effect = trait_effect(o);
    if (!effect) return;
    if (!o.u32(104))   // some have their text there
        if (const auto d = detail_of(effect); d && d->tip) t.text = fill_text(stored(t.text_number = d->tip.u32(52), &t.text_locked));
    skill_lines(effect, t, false, {});
    for (Line& l : t.lines)
        if (l.trait == t.id) l.trait = 0, l.trait_name.clear(), l.condition.clear();   // the trait itself is no condition here
}

Tooltip Tooltips::Impl::make_one(uint32_t type, At o) {
    Tooltip t;
    t.type = type;
    const cntc::Object* x = o.object();
    if (!x || x->type != type) return t;
    t.found = true;
    t.id = x->data_id;
    asked_numbers = false;
    if (type == kSkill) skill(o, t);
    else if (type == kTrait) trait(o, t);
    else if (type == kItem) item(o, t);
    t.your_numbers = asked_numbers;
    return t;
}

/// The tooltip of the chosen mode, with a mark on each line that is not the same in PvE.
Tooltip Tooltips::Impl::make(uint32_t type, At o, const Options& asked) {
    options = asked;
    Tooltip t = make_one(type, o);
    if (!t.found || asked.mode == Mode::PvE || asked.mode == Mode::Any) return t;
    options.mode = Mode::PvE;
    const Tooltip pve = make_one(type, o);
    options.mode = asked.mode;
    t.your_numbers |= pve.your_numbers;
    std::vector<bool> used(pve.lines.size());
    const auto pair = [&](Line& l, auto&& same) {
        for (size_t i = 0; i < pve.lines.size(); ++i) {
            const Line& p = pve.lines[i];
            if (used[i] || p.kind != l.kind || p.condition != l.condition || p.section != l.section || !same(p, l)) continue;
            used[i] = true;
            l.differs = p.text != l.text || p.stacks != l.stacks;
            if (l.differs) l.pve = (p.stacks > 1 || l.stacks > 1 ? std::to_string(p.stacks) + "x " : "") + p.text;
            return true;
        }
        return false;
    };
    std::vector<Line*> open;
    for (Line& l : t.lines)
        if (!pair(l, [](const Line& a, const Line& b) { return a.place == b.place; })) open.push_back(&l);
    // A line of this mode alone stands for the PvE line about the same thing, if there is one.
    for (Line* l : open)
        if (!pair(*l, [](const Line& a, const Line& b) {
                return b.kind == kChange ? a.attribute == b.attribute : a.link_id == b.link_id && (a.link_id != 0 || a.label == b.label);
            }))
            l->differs = true;
    for (Corner& c : t.corner) {
        const auto p = std::find_if(pve.corner.begin(), pve.corner.end(), [&](const Corner& x) { return x.what == c.what; });
        c.differs = p == pve.corner.end() || p->value != c.value;
        if (c.differs && p != pve.corner.end()) c.pve = p->value;
    }
    return t;
}

// ------------------------------------------------------------------ public --

std::vector<std::shared_ptr<const cntc::Pack>> read_packs(const std::function<std::vector<uint8_t>(uint32_t)>& read) {
    constexpr uint32_t kMostPacks = 256;
    std::vector<std::shared_ptr<const cntc::Pack>> out;
    for (uint32_t n = 0; n < kMostPacks; ++n) {   // the packs are consecutive files
        auto pack = cntc::parse_pack(read(cschema::CONTENT_ROOT_FILE_ID + n), 0, cschema::CONTENT_ROOT_FILE_ID + n);
        if (!pack) break;
        out.push_back(std::make_shared<const cntc::Pack>(std::move(*pack)));
    }
    return out;
}

Tooltips::Tooltips(std::vector<std::shared_ptr<const cntc::Pack>> packs, size_t anchor, cmap::TextSource texts, size_t text_files_kept)
    : impl_(std::make_unique<Impl>(std::move(texts), text_files_kept)) {
    impl_->packs = {std::move(packs), anchor};
    for (size_t i = 0; i < impl_->packs.packs.size(); ++i) {
        const auto& p = impl_->packs.packs[i];
        if (!p) continue;
        for (const cntc::Object& o : p->objects) {
            const At at{p.get(), i, o.begin};
            if (has_tooltip(o.type)) impl_->objects[o.type].emplace(o.data_id, at);
            else if (o.type == kLabelType) impl_->definitions.emplace(at.u32(60), at);
            else if (o.type == kBudgetType && at.u32() == 0xC696AF7Du && at.u32(4) == 0x4D714ABFu) impl_->budgets = at;
        }
    }
}
Tooltips::~Tooltips() = default;

Tooltip Tooltips::make(uint32_t type, uint32_t id, const Options& options) {
    const auto of = impl_->objects.find(type);
    if (of == impl_->objects.end()) return {};
    const auto it = of->second.find(id);
    return it == of->second.end() ? Tooltip{} : impl_->make(type, it->second, options);
}
Tooltip Tooltips::make_at(size_t pack, uint32_t begin, const Options& options) {
    const At at = impl_->packs.at(pack, begin);
    const cntc::Object* o = at.object();
    return !o || o->begin != begin || !has_tooltip(o->type) ? Tooltip{} : impl_->make(o->type, at, options);
}
Tooltip Tooltips::make_in(uint32_t pack_file, uint32_t begin, const Options& options) {
    const auto& all = impl_->packs.packs;
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& p) { return p && p->file_id == pack_file; });
    return it == all.end() ? Tooltip{} : make_at(static_cast<size_t>(it - all.begin()), begin, options);
}

std::vector<uint32_t> Tooltips::ids(uint32_t type, bool buffs) const {
    std::vector<uint32_t> out;
    const auto of = impl_->objects.find(type);
    if (of == impl_->objects.end()) return out;
    for (const auto& [id, at] : of->second)
        if (type != kSkill || (at.u32(88) == 1) == buffs) out.push_back(id);
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace castlemist::tooltip
