#include "castlemist/skillfx/skill_book.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/skillfx/effects.h"
#include "detail/content_reader.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <exception>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::skillfx {

namespace {

using namespace detail;

constexpr uint32_t kSkinType = 66, kCreatureType = 67, kIntelligenceType = 235, kSkillListType = 236;
constexpr uint32_t kSoundCueType = 107;
constexpr uint32_t kWeaponSkin = 24;
constexpr unsigned kMostThreads = 8;   // that share the packs

}  // namespace

/// A group's own way to scale is not known, so only what a leaf says is read.
SkillPart detail::read_leaf(const Reader& r, At e) {
    SkillPart p;
    p.kind = r.u32(e, 40);
    p.pack = r.pack_file(e);
    p.offset = e.off;
    switch (p.kind) {
        case 0: {
            p.sound = r.file(e, 112);
            const uint32_t n = r.u32(e, 128);
            if (const auto list = r.ptr(e, 120); list && n <= kMost)
                for (uint32_t i = 0; i < n; ++i) {
                    const auto cue = r.ptr(*list, i * 8);
                    if (r.object(cue, kSoundCueType)) p.cues.emplace_back(r.u64(*cue, 40), r.f32(*cue, 48));
                    else if (n == 1 && r.object(list, kSoundCueType)) p.cues.emplace_back(r.u64(*list, 40), r.f32(*list, 48));
                }
            break;
        }
        case 6: {
            p.bone = r.u64(e, 96);
            p.sound = r.file(e, 104);
            p.model = r.file(e, 120);
            p.scale = r.f32(e, 128);
            p.clip = r.u64(e, 136);
            const float lo = r.f32(e, 152), hi = r.f32(e, 156);
            if (p.scale > 0) p.dice = {p.scale, p.scale};
            if (lo > 0 && hi > 0) {
                if (p.scale > 0) p.dice = {p.scale * std::min(lo, hi), p.scale * std::max(lo, hi)};
                p.scale *= (lo + hi) / 2;
            }
            p.speed = r.f32(e, 164);
            const uint32_t how = r.u32(e, 160);
            p.delay_ms = r.u32(e, 168);
            p.let_go_ms = r.u32(e, 144);
            p.on_ground = how & 0x8;
            p.by_distance = how & 0x2;
            if (const uint64_t own = r.u64(e, 200)) p.own_bone = own;
            p.shift = {-r.f32(e, 224), -r.f32(e, 228), r.f32(e, 232)};   // two of them are stored the other way round
            if (r.u32(e, 192) & 1) p.sound = 0;
            break;
        }
        case 4: {
            p.bone = r.u64(e, 112);
            p.model = r.file(e, 120);
            p.clip = r.u64(e, 128);
            p.sound = r.file(e, 136);
            // A row for each of the beam's systems: pairs of a point on the far body and a node of the beam, and its name.
            const uint32_t n = r.u32(e, 104);
            if (const auto rows = r.ptr(e, 96); rows && n <= kMost)
                for (uint32_t i = 0; i < n; ++i) {
                    const auto pairs = r.ptr(*rows, i * 24);
                    const uint32_t count = r.u32(*rows, i * 24 + 8);
                    if (pairs && count <= kMost)
                        for (uint32_t k = 0; k < count; ++k)
                            p.ties.push_back({r.u64(*rows, i * 24 + 16), r.u64(*pairs, k * 16 + 8), r.u64(*pairs, k * 16)});
                }
            break;
        }
        case 10: {   // it sits on the owner's own place: its clip carries the streaks along
            p.bone = castlemist::model::tokenizeBoneName("root");
            p.model = r.file(e, 104);
            p.clip = r.u64(e, 112);
            p.sound = r.file(e, 136);
            break;
        }
        case 2: {
            if (const auto list = r.ptr(e, 96)) p.picture = r.file(*list, 0);
            p.size = {r.f32(e, 112), r.f32(e, 116), r.f32(e, 120)};
            p.picture_material = r.file(e, 128);
            p.delay_ms = r.u32(e, 152);
            p.last_ms = r.u32(e, 160);
            break;
        }
        case 3: p.last_ms = r.u32(e, 96); break;
        case 5: {
            const uint32_t way = r.u32(e, 132);
            if (way != uint32_t(GlowWay::Add) && way != uint32_t(GlowWay::Blend) && way != uint32_t(GlowWay::Twice)) break;
            BodyGlow g;
            g.way = GlowWay(way);
            const uint32_t c = r.u32(e, 144);
            g.color = {float(c >> 16 & 0xff) / 255, float(c >> 8 & 0xff) / 255, float(c & 0xff) / 255, float(c >> 24) / 255};
            g.in_ms = std::min(r.u32(e, 96), 60000u), g.out_ms = std::min(r.u32(e, 104), 60000u);
            g.from = r.f32(e, 184), g.to = r.f32(e, 188);
            g.weapons = r.u32(e, 128) & 1;
            g.priority = r.u32(e, 148);
            p.delay_ms = r.u32(e, 112), p.last_ms = r.u32(e, 120);
            p.glow = std::make_shared<const BodyGlow>(g);
            break;
        }
        case 8: {
            CameraShake s;
            s.everybody = r.u32(e, 96) & 1;
            s.reach = float(std::min(r.u32(e, 100), 1000000u));
            s.peak = r.f32(e, 104), s.level = r.f32(e, 108);
            p.delay_ms = r.u32(e, 112);
            const auto ms = [&](uint32_t field) { return std::min(r.u32(e, field), 60000u); };
            s.rise_ms = ms(120), s.fall_ms = ms(128), s.hold_ms = ms(136), s.out_ms = ms(144);
            p.last_ms = s.rise_ms + s.fall_ms + s.hold_ms;
            if (s.peak > 0 || s.level > 0) p.shake = std::make_shared<const CameraShake>(s);
            break;
        }
        case 9: {
            CameraShake s;
            s.push = s.everybody = true;
            s.damping = std::max(0.f, r.f32(e, 96));
            s.way = {r.f32(e, 100), r.f32(e, 104)};
            s.any_way = r.u32(e, 108) & 1, s.weaker = r.u32(e, 108) & 2;
            s.speed = r.f32(e, 112), s.reach = r.f32(e, 116), s.stiffness = std::max(0.f, r.f32(e, 120));
            p.last_ms = uint32_t(push_length(s) * 1000);
            p.shake = std::make_shared<const CameraShake>(s);
            break;
        }
        default: break;
    }
    const uint32_t flags = r.u32(e, 56);
    p.border = flags & 0x1;
    p.stays = (flags & 0x2) || p.kind == 2;
    p.same_size = flags & 0x10;
    p.own_only = flags & 0x800;
    p.no_turn = flags & 0x2000;
    p.real_time = flags & 0x8000;
    p.pause_ms = std::min(r.u32(e, 84), 60000u);
    p.smallest = std::max(0.f, r.f32(e, 64)), p.largest = std::max(0.f, r.f32(e, 68));
    if (!(p.scale > 0)) p.scale = 1.f;
    if (!(p.speed > 0)) p.speed = 1.f;
    if (p.delay_ms > 60000) p.delay_ms = 0;
    return p;
}

namespace {

void read_effect_leaves(const Reader& r, At e, const SkillPart& use, std::vector<SkillPart>& out, std::vector<At>& open) {
    if (!r.object(std::optional(e), kEffectType) || open.size() > 8) return;
    for (const At& a : open)
        if (a.pack == e.pack && a.off == e.off) return;
    const uint32_t kind = r.u32(e, 40);
    if (is_compound_kind(kind)) {
        // Kind 11 has two lists: what friends see, then what foes see. One that is empty means
        // that side sees nothing.
        open.push_back(e);
        const bool sides = kind == 11, own_only = use.own_only || (r.u32(e, 56) & 0x800);
        for (const uint8_t side : {kFriends, kFoes}) {
            if (!sides && side == kFoes) break;
            const uint32_t field = side == kFriends ? 96 : 112;
            const auto list = r.ptr(e, field);
            const uint32_t n = r.u32(e, field + 8);
            SkillPart as = use;
            as.own_only = own_only;
            if (sides) as.side &= side;
            if (list && as.side && n <= kMost)
                for (uint32_t i = 0; i < n; ++i)
                    if (const auto child = r.ptr(*list, i * 8)) read_effect_leaves(r, *child, as, out, open);
        }
        open.pop_back();
        return;
    }
    SkillPart p = read_leaf(r, e);
    p.moment = use.moment;
    p.place = use.place;
    p.entry = use.entry;
    p.to = use.to;
    p.to_bone = use.to ? use.to_bone : 0;   // without a body to be on the name does nothing
    p.side = use.side;
    p.own_only |= use.own_only;
    out.push_back(std::move(p));
}

/// The list of an owner's effects: 32 bytes each.
std::vector<SkillPart> read_uses(const Reader& r, At at, uint32_t list_field, uint32_t count_field) {
    std::vector<SkillPart> out;
    const auto list = r.ptr(at, list_field);
    const uint32_t n = r.u32(at, count_field);
    if (!list || n > kMost) return out;
    for (uint32_t i = 0; i < n; ++i) {
        const At use{list->pack, list->off + i * 32};
        const auto e = r.ptr(use, 0);
        if (!e) continue;
        SkillPart p;
        const uint32_t to = r.u32(use, 8);
        p.to = to <= 2 ? uint8_t(to) : 0;
        p.to_bone = r.u64(use, 16);
        p.place = r.u32(use, 24);
        p.moment = r.u32(use, 28);
        p.entry = uint16_t(i);
        std::vector<At> open;
        read_effect_leaves(r, *e, p, out, open);
    }
    return out;
}

/// What a skill's named values say of its shot (64 bytes each: the name at +0, the type at +16,
/// the value at +24).
void read_named_values(const Reader& r, At o, BookSkill& s) {
    const cntc::Object* object = r.object(o);
    if (!object) return;
    constexpr uint32_t kRealValue = 439, kMsValue = 446;
    for (const auto& [field, name] : object->strings) {
        if (field < 104) continue;
        std::string key;   // "Missile Velocity" and "MissileVelocity" are one
        for (const char c : name)
            if (c != ' ') key += char(std::tolower(uint8_t(c)));
        const auto is = [&](std::initializer_list<std::string_view> names) { return std::ranges::find(names, key) != names.end(); };
        const uint32_t type = r.u32(o, field + 16);
        const float value = type == kRealValue ? r.f32(o, field + 24) : float(std::min(r.u32(o, field + 24), 0x1000000u));
        if (is({"velocity", "missilevelocity", "missilespeed", "projectilevelocity", "projectilespeed", "speed", "velocityparameter",
                "numprojectilevelocity", "nummissilespeed", "myvelocity"})) {
            if (value >= 50 && value <= 6000 && !s.shot_speed) s.shot_speed = value;
        } else if (is({"missiletype"})) {
            if (value >= 1 && value <= 64) s.shot_path = uint8_t(value);
        } else if (is({"nummissiles", "missilecount", "missilecountparameter", "numberofmissiles", "intnumprojectiles"})) {
            if (value >= 1 && value <= 40 && !s.shots) s.shots = uint8_t(value);
        } else if (is({"timebetweenlaunches"})) {
            const float ms = type == kMsValue ? value : value * 1000.f;
            if (ms >= 1 && ms <= 5000) s.shots_gap_ms = uint32_t(ms);
        } else if (is({"damagetype"})) {
            if (value >= 0 && value <= 8) s.damage = uint8_t(value);
        }
    }
}

/// The effects among a skill's named values (64 bytes each: the value's type at +16, the value
/// at +24). The game's server starts them.
void read_named_effects(const Reader& r, At o, std::vector<SkillPart>& out) {
    const cntc::Object* object = r.object(o);
    if (!object) return;
    std::vector<At> seen;
    for (const cntc::Ref& ref : object->refs) {
        if (ref.field < 104 || r.u32(o, ref.field - 8) != kEffectType || r.u32(o, ref.field - 4)) continue;
        const auto e = r.ptr(o, ref.field);
        if (!r.object(e, kEffectType)) continue;
        if (std::ranges::any_of(seen, [&](const At& a) { return a.pack == e->pack && a.off == e->off; })) continue;
        seen.push_back(*e);
        SkillPart p;
        p.moment = moment::kByServer;
        std::vector<At> open;
        read_effect_leaves(r, *e, p, out, open);
    }
}

/// How three shots fly that do not say it themselves: the server's words in fight logs.
void add_logged_shot(BookSkill& s) {
    struct Shot { uint32_t skill; uint8_t path; float speed; };
    constexpr Shot kLogged[] = {{9081, 2, 900}, {9089, 2, 1200}, {9147, 4, 900}};   // Whirling Wrath, Zealot's Fire, Binding Blade
    for (const Shot& l : kLogged) {
        if (l.skill != s.id) continue;
        if (!s.shot_path) s.shot_path = l.path;
        if (!(s.shot_speed > 0)) s.shot_speed = l.speed;
    }
}

BookSkill read_skill(const Reader& r, At o) {
    BookSkill s;
    s.id = r.u32(o, 40);
    s.flags = r.u32(o, 56);
    s.pack = r.pack_file(o);
    s.offset = o.off;
    s.buff = r.u32(o, 88) != 0;
    s.parts = read_uses(r, o, 64, 72);
    const auto a = r.ptr(o, 96);
    if (!a || s.buff) return s;
    s.sequence = {r.u64(*a, 0), r.u64(*a, 8)};
    s.variant = {r.u64(*a, 24), r.u64(*a, 16)};
    s.radius = std::max(0.f, r.f32(*a, 88));
    s.ring = r.file(*a, 0x60), s.ring_bad = r.file(*a, 0x68);
    s.aims_with_model = r.ptr(*a, 0xc8) || r.file(*a, 0xc8);
    s.aim_flags = r.u32(*a, 0xd0);
    s.fixed_speed = r.u32(*a, 0x70) & 0x10000;
    s.recharge_ms = r.u32(*a, 144);
    s.min_range = std::max(0.f, r.f32(*a, 160));
    s.range = std::max(0.f, r.f32(*a, 164));
    read_named_effects(r, o, s.parts);
    read_named_values(r, o, s);
    add_logged_shot(s);
    if (const auto from = r.ptr(*a, 0x78)) {
        s.launch_bone = r.u64(*from, 0);
        s.launch_from = uint8_t(std::min(r.u32(*from, 8), 4u));
    }
    const uint32_t n = r.u32(*a, 64);
    if (const auto list = r.ptr(*a, 56); list && n <= kMost)
        for (uint32_t i = 0; i < n; ++i)
            if (const auto next = r.ptr(*list, i * 8); r.object(next, kSkillType)) s.next.push_back(r.u32(*next, 40));
    return s;
}

bool a_weapon(uint32_t type) { return type <= 21 && type != 9 && type != 17 && type != 18; }

/// The skill bars of the weapons: which weapon most items with that bar are.
std::map<std::pair<size_t, uint32_t>, uint8_t> weapon_bars(const cntc::PackSet& s, const Reader& r) {
    std::map<std::pair<size_t, uint32_t>, std::map<uint32_t, int>> votes;
    for (size_t p = 0; p < s.packs.size(); ++p)
        for (const cntc::Object& o : s.packs[p].objects) {
            if (o.type != kItemType) continue;
            const At at{p, o.begin};
            const auto bar = r.ptr(at, 264);
            if (!r.object(bar, kBarType)) continue;
            for (const cntc::Ref& ref : o.refs) {
                const auto skin = r.ptr(at, ref.field);
                if (!r.object(skin, kSkinType) || r.u32(*skin, 128) != kWeaponSkin) continue;
                if (const auto part = r.ptr(*skin, 136)) ++votes[{bar->pack, bar->off}][r.u32(*part, 72)];
                break;
            }
        }
    std::map<std::pair<size_t, uint32_t>, uint8_t> out;
    std::map<uint32_t, int> best;
    for (const auto& [bar, types] : votes) {
        const auto top = std::ranges::max_element(types, {}, [](const auto& t) { return t.second; });
        if (a_weapon(top->first)) out[bar] = uint8_t(top->first), best[top->first] = std::max(best[top->first], top->second);
    }
    // One bar holds a weapon's skills. The few items with a bar of their own (a toy sword) go.
    std::erase_if(out, [&](const auto& b) { return votes[b.first][b.second] < best[b.second]; });
    return out;
}

std::vector<BookSlot> read_slots(const Reader& r, const std::map<std::pair<size_t, uint32_t>, uint8_t>& bars) {
    std::vector<BookSlot> out;
    for (const auto& [where, weapon] : bars) {
        const At bar{where.first, where.second};
        const auto list = r.ptr(bar, 48);
        const uint32_t n = r.u32(bar, 56);
        if (!list || n > kMost) continue;
        for (uint32_t i = 0; i < n; ++i) {
            const At slot{list->pack, list->off + i * 24};
            const uint32_t profession = r.u32(slot, 0), place_on_bar = r.u32(slot, 4), m = r.u32(slot, 16);
            const auto entries = r.ptr(slot, 8);
            // The bar counts from 3 on for the five weapon skills.
            if (!entries || m > kMost || place_on_bar < 3 || place_on_bar > 7) continue;
            for (uint32_t j = 0; j < m; ++j) {
                const At entry{entries->pack, entries->off + j * 112};
                const auto skill = r.ptr(entry, 0);
                if (!r.object(skill, kSkillType)) continue;
                BookSlot b;
                b.weapon = weapon;
                b.profession = profession <= 9 ? uint8_t(profession) : 0;
                b.slot = uint8_t(place_on_bar - 2);
                const uint32_t element = r.u32(entry, 36);
                b.element = element >= 1 && element <= 4 ? uint8_t(element) : 0;
                b.skill = r.u32(*skill, 40);
                const auto same = [&](const BookSlot& x) {
                    return x.weapon == b.weapon && x.profession == b.profession && x.slot == b.slot && x.element == b.element &&
                           x.skill == b.skill;
                };
                if (std::ranges::none_of(out, same)) out.push_back(b);
            }
        }
    }
    std::ranges::stable_sort(out, {}, [](const BookSlot& b) { return std::tuple(b.weapon, b.profession, b.slot); });
    return out;
}

BookCreature read_creature(const Reader& r, At o) {
    BookCreature c;
    c.id = r.u32(o, 40);
    const auto mind = r.ptr(o, 424);
    if (!r.object(mind, kIntelligenceType)) return c;
    const auto list = r.ptr(*mind, 80);
    if (!r.object(list, kSkillListType)) return c;
    const auto entries = r.ptr(*list, 40);
    const uint32_t n = r.u32(*list, 48);
    if (!entries || n > kMost) return c;
    for (uint32_t i = 0; i < n; ++i)
        if (const auto skill = r.ptr(At{entries->pack, entries->off + i * 56}, 0); r.object(skill, kSkillType)) {
            const uint32_t id = r.u32(*skill, 40);
            if (std::ranges::find(c.skills, id) == c.skills.end()) c.skills.push_back(id);
        }
    return c;
}

template <class T> const T* by_id(const std::vector<T>& v, uint32_t id) {
    const auto it = std::ranges::lower_bound(v, id, {}, &T::id);
    return it != v.end() && it->id == id ? &*it : nullptr;
}

}  // namespace

std::vector<SkillPart> detail::read_effect(const Reader& r, At effect, const SkillPart& use) {
    std::vector<SkillPart> out;
    std::vector<At> open;
    read_effect_leaves(r, effect, use, out, open);
    return out;
}

BookSkill detail::read_one_skill(const Reader& r, At skill) { return read_skill(r, skill); }

const BookSkill* SkillBook::find(uint32_t id) const { return by_id(skills, id); }
const BookSkin* SkillBook::skin(uint32_t id) const { return by_id(skins, id); }

std::vector<uint32_t> SkillBook::chain_of(uint32_t skill) const {
    const BookSkill* at = find(skill);
    if (!at) return {};
    // To the first hit. The files list every hit of a chain in the weapon's slot, so what leads to a skill of a slot
    // counts only from the same slot: anything else that leads there does not make it a later hit.
    const auto same_place = [](const BookSlot& a, const BookSlot& b) {
        return a.weapon == b.weapon && a.profession == b.profession && a.slot == b.slot && a.element == b.element;
    };
    const auto leads = [&](uint32_t from, uint32_t to) {
        bool placed = false;
        for (const BookSlot& s : slots) {
            if (s.skill != to) continue;
            placed = true;
            if (std::ranges::any_of(slots, [&](const BookSlot& o) { return o.skill == from && same_place(o, s); })) return true;
        }
        return !placed;
    };
    std::vector<uint32_t> back{skill};
    while (back.size() < 8) {
        const auto before = std::ranges::find_if(skills, [&](const BookSkill& s) {
            return !s.next.empty() && s.next.front() == back.back() && s.id != back.back() && leads(s.id, back.back());
        });
        if (before == skills.end()) break;
        if (std::ranges::find(back, before->id) != back.end()) {
            // The last one leads to the first again: the first is the one the slots name first.
            const auto row = [&](uint32_t id) { return std::ranges::find(slots, id, &BookSlot::skill); };
            const uint32_t first = *std::ranges::min_element(back, {}, row);
            back.push_back(first);
            break;
        }
        back.push_back(before->id);
    }
    std::vector<uint32_t> out;
    for (uint32_t id = back.back(); out.size() < 8;) {
        const BookSkill* s = find(id);
        if (!s || std::ranges::find(out, id) != out.end()) break;
        out.push_back(id);
        if (s->next.empty()) break;
        id = s->next.front();
    }
    if (std::ranges::find(out, skill) == out.end()) return {skill};
    return out;
}

std::vector<const BookSlot*> SkillBook::slots_of(uint32_t skill) const {
    const auto rows = [&](uint32_t id) {
        std::vector<const BookSlot*> out;
        for (const BookSlot& s : slots)
            if (s.skill == id) out.push_back(&s);
        return out;
    };
    std::vector<const BookSlot*> out = rows(skill);
    if (!out.empty()) return out;
    const std::vector<uint32_t> chain = chain_of(skill);
    return chain.empty() ? out : rows(chain.front());
}

size_t SkillBook::bytes() const {
    const auto of = [](const std::vector<SkillPart>& v) {
        size_t n = v.capacity() * sizeof(SkillPart);
        for (const SkillPart& p : v)
            n += p.cues.capacity() * sizeof(p.cues[0]) + p.ties.capacity() * sizeof(p.ties[0]) + (p.glow ? sizeof(BodyGlow) : 0) + (p.shake ? sizeof(CameraShake) : 0);
        return n;
    };
    size_t n = skills.capacity() * sizeof(BookSkill) + slots.capacity() * sizeof(BookSlot) +
               creatures.capacity() * sizeof(BookCreature) + skins.capacity() * sizeof(BookSkin);
    for (const BookSkill& s : skills) n += of(s.parts) + s.next.capacity() * 4;
    for (const BookSkin& s : skins) n += of(s.parts);
    for (const BookCreature& c : creatures) n += c.skills.capacity() * 4;
    return n;
}

int weapon_of(uint32_t m) {
    if (m & (0x80 | moment::kStreakOff | moment::kStreakOff2 | moment::kBuffOff)) return 1;
    return m & (moment::kCastWeapon | 0x20 | 0x40 | moment::kHitWeapon | moment::kStreakMain | moment::kStreakMain2 | moment::kBuffMain) ? 0 : -1;
}

SkillBook read_skill_book(const cntc::PackSet& packs) {
    const Reader r(packs);
    // A few threads share the objects, a stretch of a pack at a time. What each stretch gives is joined in the order
    // of the files, as the first of two with one number counts.
    constexpr size_t kStretch = 4096;
    struct Stretch {
        size_t pack = 0, from = 0;
        SkillBook found;
    };
    std::vector<Stretch> parts;
    for (size_t p = 0; p < packs.packs.size(); ++p)
        for (size_t from = 0; from < packs.packs[p].objects.size(); from += kStretch) parts.push_back({p, from, {}});
    const auto read = [&](Stretch& s) {
        const std::vector<cntc::Object>& all = packs.packs[s.pack].objects;
        for (size_t i = s.from; i < std::min(all.size(), s.from + kStretch); ++i) {
            const cntc::Object& o = all[i];
            const At at{s.pack, o.begin};
            if (o.name_from_owner) continue;
            if (o.type == kSkillType) {
                s.found.skills.push_back(read_skill(r, at));
            } else if (o.type == kCreatureType) {
                BookCreature c = read_creature(r, at);
                if (!c.skills.empty()) s.found.creatures.push_back(std::move(c));
            } else if (o.type == kSkinType && r.u32(at, 128) == kWeaponSkin) {
                const auto weapon = r.ptr(at, 136);
                if (!weapon) continue;
                BookSkin k{r.u32(at, 40), read_uses(r, *weapon, 0x28, 0x30)};
                if (!k.parts.empty()) s.found.skins.push_back(std::move(k));
            }
        }
    };
    SkillBook book;
    {
        std::atomic<size_t> next{0};
        std::exception_ptr failed;
        std::mutex failing;
        const auto guarded = [&](const auto& job) {
            try {
                job();
            } catch (...) {
                std::lock_guard lock(failing);
                if (!failed) failed = std::current_exception();
            }
        };
        const auto work = [&] {
            for (size_t n; (n = next++) < parts.size();) guarded([&] { read(parts[n]); });
        };
        {
            std::vector<std::jthread> pool;
            const size_t most = std::min<size_t>(std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads), parts.size());
            for (size_t t = 1; t < most; ++t) pool.emplace_back(work);
            guarded([&] { book.slots = read_slots(r, weapon_bars(packs, r)); });
            work();
        }
        if (failed) std::rethrow_exception(failed);
    }
    const auto join = [&](auto SkillBook::*list) {
        size_t n = 0;
        for (const Stretch& s : parts) n += (s.found.*list).size();
        (book.*list).reserve(n);
        for (Stretch& s : parts) std::ranges::move(s.found.*list, std::back_inserter(book.*list));
    };
    join(&SkillBook::skills);
    join(&SkillBook::creatures);
    join(&SkillBook::skins);
    const auto sort = [](auto& v) {
        std::ranges::stable_sort(v, {}, [](const auto& x) { return x.id; });
        const auto twice = std::ranges::unique(v, {}, [](const auto& x) { return x.id; });
        v.erase(twice.begin(), twice.end());
        v.shrink_to_fit();
    };
    sort(book.skills);
    sort(book.creatures);
    sort(book.skins);
    return book;
}

cntc::PackSet read_content_packs(const std::function<std::vector<uint8_t>(uint32_t)>& read, const std::function<bool()>& stop) {
    // The packs lie side by side from the root's file id on. Reading and unpacking them is most of the wait, so a
    // few threads share it; each holds one pack's bytes at a time.
    constexpr uint32_t kMostPacks = 256;
    std::vector<std::optional<cntc::Pack>> got(kMostPacks);
    std::atomic<uint32_t> next{0}, end{kMostPacks};   // the end: the first file id that is no pack
    std::atomic<bool> stopped{false};
    std::exception_ptr failed;
    std::mutex failing;
    const auto work = [&] {
        for (uint32_t n; !stopped && (n = next++) < end;) {
            if (stop && stop()) {
                stopped = true;
                break;
            }
            try {
                const uint32_t id = cschema::CONTENT_ROOT_FILE_ID + n;
                got[n] = cntc::parse_pack(read(id), id, id);
            } catch (...) {
                std::lock_guard lock(failing);
                if (!failed) failed = std::current_exception();
                stopped = true;
            }
            if (!got[n])
                for (uint32_t was = end; n < was && !end.compare_exchange_weak(was, n);) {}
        }
    };
    {
        std::vector<std::jthread> pool;
        for (unsigned t = 1; t < std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads); ++t) pool.emplace_back(work);
        work();
    }
    if (failed) std::rethrow_exception(failed);
    if (stopped) return {};
    cntc::PackSet set;
    for (uint32_t n = 0; n < end && got[n]; ++n) set.packs.push_back(std::move(*got[n]));
    set.finish();
    return set;
}

std::vector<SkillPart> parts_with_skin(const BookSkill& skill, const BookSkin* skin) {
    if (!skin || skill.keeps_effects()) return skill.parts;
    uint32_t own = 0;
    for (const SkillPart& p : skin->parts) own |= p.moment;
    std::vector<SkillPart> out;
    uint32_t used = 0;
    for (const SkillPart& p : skill.parts) {
        if (p.moment & own) used |= p.moment;
        else out.push_back(p);
    }
    // Only in place of something: a skin's arrow does not make a shout an arrow.
    for (const SkillPart& p : skin->parts)
        if (p.moment & used) out.push_back(p);
    return out;
}

}  // namespace castlemist::skillfx
