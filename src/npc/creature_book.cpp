/// @file
/// @brief The creature book's scan and cache (castlemist/npc/creature_book.h).

#include "castlemist/npc/creature_book.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_schema.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

namespace castlemist::npc {
namespace {

// The types of the content database this reads.
constexpr uint32_t kPet = 10, kItem = 35, kMini = 48, kSkill = 64, kSkillBar = 65, kCreature = 67, kSkillRule = 171,
                   kFamily = 192, kBrain = 235, kSkillList = 236, kMount = 298, kSummon = 390, kForm = 414;
constexpr uint32_t kWeaponItem = 24;       // an item's type at +44
constexpr uint32_t kMostEntries = 4096;    // no list of the game comes near it; a damaged count stops here
constexpr char kMagic[] = "CMNPCB01";
constexpr size_t kMagicSize = 8;

float as_float(uint32_t v) {
    const float f = std::bit_cast<float>(v);
    return std::isfinite(f) ? f : 0.0f;
}

// One pack's bytes and pointers by place, also inside the parts of an object.
struct Places {
    uint32_t ordinal;
    const cntc::Pack& pack;

    uint64_t key(uint32_t place) const { return (uint64_t(ordinal) << 32) | place; }
    uint32_t u32(uint64_t at) const {
        uint32_t v = 0;
        if (at + 4 <= pack.content.size()) std::memcpy(&v, pack.content.data() + at, 4);
        return v;
    }
    /// Where the pointer at @p at leads; 0 when there is none.
    uint64_t target(uint64_t at) const {
        const auto& all = pack.objects;
        auto o = std::upper_bound(all.begin(), all.end(), at, [](uint64_t v, const cntc::Object& x) { return v < x.begin; });
        if (o == all.begin()) return 0;
        --o;
        if (at >= o->end) return 0;
        for (const cntc::Ref& r : o->refs)
            if (o->begin + uint64_t(r.field) == at)
                return (uint64_t(r.external ? r.target_file_index : ordinal) << 32) | r.target_offset;
        return 0;
    }
    /// The place in this pack a pointer leads to, for a list or a part; 0 when it is elsewhere.
    uint32_t part(uint64_t at) const {
        const uint64_t t = target(at);
        return (t >> 32) == ordinal ? static_cast<uint32_t>(t) : 0;
    }
};

uint32_t table_mark() {   // another set of shipped names makes another book
    uint32_t h = 2166136261u;
    for (std::string_view t : {cschema::known_object_table(), cschema::known_namespace_table()}) {
        h = (h ^ static_cast<uint32_t>(t.size())) * 16777619u;
        for (size_t i = 0; i < t.size(); i += 997) h = (h ^ static_cast<unsigned char>(t[i])) * 16777619u;
    }
    return h;
}

struct Writer {
    std::string out;
    void u32(uint32_t v) {
        for (int k = 0; k < 4; ++k) out += static_cast<char>(v >> (8 * k));
    }
    void f32(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void text(const std::string& s) {
        u32(static_cast<uint32_t>(s.size()));
        out += s;
    }
};

struct Reader {
    const std::string& in;
    size_t at = 0;
    bool ok = true;
    uint32_t u32() {
        if (in.size() - at < 4) {
            ok = false;
            return 0;
        }
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) v |= static_cast<uint32_t>(static_cast<uint8_t>(in[at + static_cast<size_t>(k)])) << (8 * k);
        at += 4;
        return v;
    }
    float f32() { return as_float(u32()); }
    std::string text() {
        const uint32_t n = u32();
        if (!ok || n > in.size() - at) {
            ok = false;
            return {};
        }
        std::string s = in.substr(at, n);
        at += n;
        return s;
    }
    /// How many rows of at least @p size bytes follow.
    uint32_t count(size_t size) {
        const uint32_t n = u32();
        if (!ok || n > (in.size() - at) / size) ok = false;
        return ok ? n : 0;
    }
};

} // namespace

Rank rank_of(uint32_t flags) {
    if (flags & (1u << 11)) return Rank::Legendary;
    if (flags & (1u << 1)) return Rank::Champion;
    if (flags & (1u << 5)) return Rank::Elite;
    if (flags & (1u << 29)) return Rank::Veteran;
    if (flags & (1u << 31)) return Rank::Ambient;
    return Rank::Normal;
}

const char* rank_name(Rank rank) {
    constexpr const char* kNames[kRanks] = {"Normal", "Veteran", "Elite", "Champion", "Legendary", "Ambient"};
    const auto i = static_cast<size_t>(rank);
    return i < kRanks ? kNames[i] : "";
}

const Creature* CreatureBook::find(uint32_t id) const {
    const auto it = std::lower_bound(creatures.begin(), creatures.end(), id, [](const Creature& c, uint32_t v) { return c.id < v; });
    return it != creatures.end() && it->id == id ? &*it : nullptr;
}

const SkillFacts* CreatureBook::skill(uint32_t id) const {
    const auto it = std::lower_bound(skill_facts.begin(), skill_facts.end(), id, [](const SkillFacts& s, uint32_t v) { return s.id < v; });
    return it != skill_facts.end() && it->id == id ? &*it : nullptr;
}

std::span<const CreatureSkill> CreatureBook::skills_of(const Creature& c) const {
    if (c.first_skill > skills.size() || c.skills > skills.size() - c.first_skill) return {};
    return std::span(skills).subspan(c.first_skill, c.skills);
}

std::vector<uint32_t> CreatureBook::texts() const {
    std::vector<uint32_t> out;
    for (const CreatureFamily& f : families) out.push_back(f.name_text);
    for (const SkillFacts& s : skill_facts) out.push_back(s.name_text);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (!out.empty() && out.front() == 0) out.erase(out.begin());
    return out;
}

std::string folder_words(const std::string& path) {
    std::string out;
    size_t at = 0;
    while (at < path.size()) {
        const size_t dot = std::min(path.find('.', at), path.size());
        const std::string part = path.substr(at, dot - at);
        const bool top = at == 0 || (part == "Common" && out.empty());   // "Gw2.Common" is over every creature
        at = dot + 1;
        if (part.starts_with("~")) break;
        if (!top) out += (out.empty() ? "" : ", ") + part;
    }
    return out;
}

void CreatureBookScan::add_pack(uint32_t ordinal, const cntc::Pack& pack, std::span<const uint8_t> bytes) {
    const Places p{ordinal, pack};
    if (ordinal == 0) root_.assign(bytes.begin(), bytes.end());
    for (const cntc::Object& o : pack.objects) {
        const uint64_t at = o.begin;
        const Key key = p.key(o.begin);
        switch (o.type) {
        case kCreature: {
            Raw r;
            r.at = key;
            r.c.id = pack.u32(o, 40);
            if (!r.c.id) break;
            r.c.rank = rank_of(pack.u32(o, 256));
            r.c.size = as_float(pack.u32(o, 356));
            r.c.run = as_float(pack.u32(o, 364));
            r.c.walk = as_float(pack.u32(o, 372));
            r.folder_row = o.namespace_index;
            for (const cntc::Ref& ref : o.refs) {
                const Key to = (uint64_t(ref.external ? ref.target_file_index : ordinal) << 32) | ref.target_offset;
                switch (ref.field) {
                case 120: r.buff = to; break;
                case 168: r.own = to; break;
                case 192: r.weapons[0] = to; break;
                case 200: r.weapons[1] = to; break;
                case 208: r.weapons[2] = to; break;
                case 216: r.family = to; break;
                case 408: r.c.break_bar = true; break;
                case 424: r.brain = to; break;
                default: break;
                }
            }
            raw_.push_back(std::move(r));
            break;
        }
        case kItem:
            if (pack.u32(o, 44) == kWeaponItem)
                if (const Key bar = p.target(at + 264)) bar_of_[key] = bar;
            break;
        case kSkillBar: {
            const uint32_t slots = p.part(at + 48), n = std::min(p.u32(at + 56), kMostEntries);
            std::vector<Key> found;
            for (uint32_t i = 0; slots && i < n; ++i) {
                const uint64_t slot = slots + uint64_t(24) * i;
                const uint32_t entries = p.part(slot + 8), m = std::min(p.u32(slot + 16), kMostEntries);
                for (uint32_t j = 0; entries && j < m; ++j)
                    if (const Key s = p.target(entries + uint64_t(112) * j)) found.push_back(s);
            }
            if (!found.empty()) bars_[key] = std::move(found);
            break;
        }
        case kBrain: brains_[key] = {p.target(at + 80), p.target(at + 88)}; break;
        case kSkillList: {
            const uint32_t entries = p.part(at + 40), n = std::min(p.u32(at + 48), kMostEntries);
            std::vector<Entry> found;
            for (uint32_t i = 0; entries && i < n; ++i) {
                const uint64_t e = entries + uint64_t(56) * i;
                if (const Key s = p.target(e)) found.push_back({s, p.target(e + 8), p.target(e + 40), p.u32(e + 32) == 1, p.u32(e + 48)});
            }
            if (!found.empty()) lists_[key] = std::move(found);
            break;
        }
        case kSkillRule: weights_[key] = as_float(pack.u32(o, 56)); break;
        case kSkill: {
            Skill s;
            s.facts.id = pack.u32(o, 40);
            s.facts.name_text = pack.u32(o, 52);
            s.buff = pack.u32(o, 88) == 1;
            if (const uint32_t part = s.buff ? 0 : p.part(at + 96)) {
                s.facts.recharge = p.u32(uint64_t(part) + 144);
                s.facts.shortest = as_float(p.u32(uint64_t(part) + 160));
                s.facts.range = as_float(p.u32(uint64_t(part) + 164));
            }
            if (s.facts.id) skills_[key] = s;
            break;
        }
        case kFamily: families_[key] = {pack.u32(o, 40), o.code_name}; break;
        case kPet:
        case kMini:
        case kMount:
        case kSummon:
        case kForm: {
            const uint8_t use = o.type == kPet ? kUsedAsPet : o.type == kMini ? kUsedAsMini : o.type == kMount ? kUsedAsMount
                              : o.type == kSummon ? kUsedAsSummon : kUsedAsForm;
            for (const cntc::Ref& ref : o.refs) uses_[(uint64_t(ref.external ? ref.target_file_index : ordinal) << 32) | ref.target_offset] |= use;
            break;
        }
        default: break;
        }
    }
}

CreatureBook CreatureBookScan::finish() {
    CreatureBook out;
    out.unread = unread_;
    std::vector<cschema::ContentNamespace> rows;
    if (const auto root = cschema::parse_content_metadata(root_); root && root->namespaces) rows = *root->namespaces;
    root_.clear();
    root_.shrink_to_fit();
    const cschema::ContentObjectIndex names(rows);

    std::stable_sort(raw_.begin(), raw_.end(), [](const Raw& a, const Raw& b) { return a.c.id < b.c.id; });
    std::unordered_map<Key, int> family_at;
    std::unordered_map<uint32_t, int> folder_at;
    std::set<uint32_t> named;
    for (const Raw& r : raw_) {
        if (!out.creatures.empty() && out.creatures.back().id == r.c.id) continue;
        Creature c = r.c;
        if (const auto use = uses_.find(r.at); use != uses_.end()) c.uses = use->second;
        if (const auto f = families_.find(r.family); f != families_.end()) {
            const auto [it, fresh] = family_at.try_emplace(r.family, static_cast<int>(out.families.size()));
            if (fresh) {
                CreatureFamily family{f->second.name_text, {}};
                if (const size_t dot = f->second.code.find('.'); dot != std::string::npos) {
                    const std::string folder = f->second.code.substr(0, dot);
                    family.code_name = names.names().find(std::u16string(folder.begin(), folder.end()), std::string_view(f->second.code).substr(dot + 1));
                }
                out.families.push_back(std::move(family));
            }
            c.family = it->second;
        }
        if (const std::string_view path = names.folder(r.folder_row); !path.empty()) {
            const auto [it, fresh] = folder_at.try_emplace(r.folder_row, static_cast<int>(out.folders.size()));
            if (fresh) out.folders.emplace_back(path);
            c.folder = it->second;
        }

        // Its skills: the list first, the strongest on top; then the weapons'; then its own. Each skill once.
        c.first_skill = static_cast<uint32_t>(out.skills.size());
        std::set<uint32_t> seen;
        std::vector<CreatureSkill> buffs;
        const auto skill = [&](Key k) -> const Skill* {
            const auto it = skills_.find(k);
            return it == skills_.end() ? nullptr : &it->second;
        };
        const auto add = [&](Key k, CreatureSkill s) {
            const Skill* of = skill(k);
            if (!of || !seen.insert(of->facts.id).second) return;
            s.skill = of->facts.id;
            named.insert(s.skill);
            if (s.buff) named.insert(s.buff);
            if (of->buff) {
                s.from = SkillFrom::Buff;
                buffs.push_back(s);
            } else {
                out.skills.push_back(s);
            }
        };
        if (const auto brain = brains_.find(r.brain); brain != brains_.end()) {
            std::vector<std::pair<float, const Entry*>> entries;
            for (Key list : {brain->second.first, brain->second.second})
                if (const auto l = lists_.find(list); l != lists_.end())
                    for (const Entry& e : l->second) {
                        const auto w = weights_.find(e.rule);
                        entries.emplace_back(w == weights_.end() ? 0.0f : w->second, &e);
                    }
            const auto left_out = [&](const Entry& e) { return static_cast<int>(c.rank) < 5 && (e.not_ranks >> static_cast<int>(c.rank) & 1u); };
            // One skill can stand there twice, once for each rank: the one for this rank first.
            std::stable_sort(entries.begin(), entries.end(), [&](const auto& a, const auto& b) {
                if (left_out(*a.second) != left_out(*b.second)) return !left_out(*a.second);
                return a.first > b.first;
            });
            for (const auto& [weight, e] : entries) {
                const Skill* buff = skill(e->buff);
                add(e->skill, {0, SkillFrom::List, left_out(*e), e->needs, buff ? buff->facts.id : 0, weight});
            }
        }
        for (Key weapon : r.weapons)
            if (const auto bar = bar_of_.find(weapon); bar != bar_of_.end())
                if (const auto on = bars_.find(bar->second); on != bars_.end())
                    for (Key s : on->second) add(s, {0, SkillFrom::Weapon});
        add(r.own, {0, SkillFrom::Own});
        add(r.buff, {0, SkillFrom::Buff});
        out.skills.insert(out.skills.end(), buffs.begin(), buffs.end());
        c.buffs = static_cast<uint32_t>(buffs.size());
        c.skills = static_cast<uint32_t>(out.skills.size()) - c.first_skill;
        out.creatures.push_back(c);
    }
    for (const auto& [key, s] : skills_)
        if (named.erase(s.facts.id)) out.skill_facts.push_back(s.facts);
    std::sort(out.skill_facts.begin(), out.skill_facts.end(), [](const SkillFacts& a, const SkillFacts& b) { return a.id < b.id; });
    return out;
}

bool save_creature_book(const CreatureBook& book, const std::filesystem::path& file) {
    Writer w;
    w.out.assign(kMagic, kMagicSize);
    w.text(book.revision);
    w.u32(table_mark());
    w.u32(book.unread);
    w.u32(static_cast<uint32_t>(book.families.size()));
    for (const CreatureFamily& f : book.families) {
        w.u32(f.name_text);
        w.text(f.code_name);
    }
    w.u32(static_cast<uint32_t>(book.folders.size()));
    for (const std::string& f : book.folders) w.text(f);
    w.u32(static_cast<uint32_t>(book.skill_facts.size()));
    for (const SkillFacts& s : book.skill_facts) {
        for (uint32_t v : {s.id, s.name_text, s.recharge}) w.u32(v);
        w.f32(s.range);
        w.f32(s.shortest);
    }
    w.u32(static_cast<uint32_t>(book.skills.size()));
    for (const CreatureSkill& s : book.skills) {
        w.u32(s.skill);
        w.u32(static_cast<uint32_t>(s.from) | (s.not_at_rank ? 256u : 0u) | (s.needs ? 512u : 0u));
        w.u32(s.buff);
        w.f32(s.weight);
    }
    w.u32(static_cast<uint32_t>(book.creatures.size()));
    for (const Creature& c : book.creatures) {
        w.u32(c.id);
        w.u32(static_cast<uint32_t>(c.rank) | (uint32_t(c.uses) << 8) | (c.break_bar ? 1u << 16 : 0u));
        for (float v : {c.size, c.walk, c.run}) w.f32(v);
        for (uint32_t v : {static_cast<uint32_t>(c.family + 1), static_cast<uint32_t>(c.folder + 1), c.first_skill, c.skills, c.buffs}) w.u32(v);
    }
    std::string error;
    return core::write_atomic(file, w.out, error);
}

std::optional<CreatureBook> load_creature_book(const std::filesystem::path& file, const std::string& revision) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return std::nullopt;
    const std::string in((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (in.size() < kMagicSize || std::memcmp(in.data(), kMagic, kMagicSize) != 0) return std::nullopt;
    Reader r{in, kMagicSize};
    CreatureBook out;
    out.revision = r.text();
    if (!r.ok || out.revision != revision || r.u32() != table_mark()) return std::nullopt;
    out.unread = r.u32();
    out.families.resize(r.count(8));
    for (CreatureFamily& f : out.families) {
        f.name_text = r.u32();
        f.code_name = r.text();
    }
    out.folders.resize(r.count(4));
    for (std::string& f : out.folders) f = r.text();
    out.skill_facts.resize(r.count(20));
    for (SkillFacts& s : out.skill_facts) {
        s.id = r.u32();
        s.name_text = r.u32();
        s.recharge = r.u32();
        s.range = r.f32();
        s.shortest = r.f32();
    }
    out.skills.resize(r.count(16));
    for (CreatureSkill& s : out.skills) {
        s.skill = r.u32();
        const uint32_t v = r.u32();
        if ((v & 255) > 3) return std::nullopt;
        s.from = static_cast<SkillFrom>(v & 255);
        s.not_at_rank = v & 256;
        s.needs = v & 512;
        s.buff = r.u32();
        s.weight = r.f32();
    }
    out.creatures.resize(r.count(40));
    for (size_t i = 0; i < out.creatures.size(); ++i) {
        Creature& c = out.creatures[i];
        c.id = r.u32();
        const uint32_t v = r.u32();
        c.rank = static_cast<Rank>(v & 255);
        c.uses = static_cast<uint8_t>(v >> 8);
        c.break_bar = v >> 16 & 1;
        c.size = r.f32();
        c.walk = r.f32();
        c.run = r.f32();
        c.family = static_cast<int>(r.u32()) - 1;
        c.folder = static_cast<int>(r.u32()) - 1;
        c.first_skill = r.u32();
        c.skills = r.u32();
        c.buffs = r.u32();
        if ((v & 255) >= kRanks || c.family < -1 || c.family >= static_cast<int>(out.families.size()) || c.folder < -1 ||
            c.folder >= static_cast<int>(out.folders.size()) || c.first_skill > out.skills.size() ||
            c.skills > out.skills.size() - c.first_skill || c.buffs > c.skills || (i && out.creatures[i - 1].id >= c.id))
            return std::nullopt;
    }
    if (!r.ok || r.at != in.size()) return std::nullopt;
    return out;
}

} // namespace castlemist::npc
