/// @file
/// @brief Transformations out of the content packs (castlemist/format/transformations.h).
///
/// The offsets were found in the archive of 2026-12-29 and checked against how the program uses
/// them (docs/research/gw2-transformations.md).

#include "castlemist/format/transformations.h"

#include "castlemist/format/content_schema.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::transform {
namespace {

namespace cs = castlemist::cschema;

enum Type : uint32_t { kItem = 35, kSkill = 64, kBar = 65, kSkin = 66, kCreature = 67, kConfiguration = 150, kGuild = 219, kHomestead = 223,
                       kCreatureSkills = 235, kSkillList = 236, kMount = 298, kMountSkin = 302, kPvp = 323, kNovelty = 410 };

/// A place in the content database: the pack from the root pack on, and the byte in it.
using Ref = uint64_t;
constexpr Ref kNoRef = ~Ref{0};
Ref ref_of(uint32_t pack, uint32_t offset) { return Ref{pack} << 32 | offset; }

/// More entries than any list here has; a count beyond it is not one.
constexpr uint32_t kMaxList = 4096;
/// A buff that more transformations or other objects name than this says nothing of one of them.
constexpr uint32_t kBuffShared = 6, kBuffNamed = 40;
constexpr size_t kMaxHints = 8;
/// A creature's name that more transformations have than this tells none of them apart.
constexpr size_t kCreatureShared = 12;
constexpr uint32_t kNoWeapon = 23;
/// Bit of a transformation's flags: its size multiplies the creature's own.
constexpr uint32_t kTimesOwnSize = 0x8000;

/// Skills that only say that a key does nothing.
constexpr uint32_t kNoSkills[] = {439, 672, 1099, 5565, 10586, 15460, 18088, 18125};
/// Skills that end a transformation.
constexpr uint32_t kWaysOut[] = {10700, 14349, 15732, 16949, 17650, 32777, 79249};
bool is_one_of(std::span<const uint32_t> list, uint32_t id) { return std::ranges::find(list, id) != list.end(); }

/// An object that something points at. What the fields mean goes by the type.
struct Thing {
    Ref at = 0;
    Named named;
    uint32_t file = 0;            ///< a creature's body
    float size = 1;               ///< a creature's
    Ref to = kNoRef;              ///< a weapon's bar, a mount's default skin
    Ref also = kNoRef;            ///< an item's skin, a mount's creature
    std::vector<Ref> items;       ///< a novelty's
    std::vector<uint8_t> bytes;   ///< of a creature without a body
    std::string rule;             ///< a settings object
    bool riding = false;          ///< of gliding
};

struct Choice {
    Ref skill = kNoRef;
    bool plain = false;   ///< it asks for no buff, no weapon and no profession
};
struct Bar {
    Ref at = 0;
    std::vector<std::pair<uint32_t, std::vector<Choice>>> slots;
};

struct Found {
    Transformation t;
    Ref at = 0, creature = kNoRef, buff = kNoRef, bar = kNoRef, second_bar = kNoRef;
    std::array<Ref, 2> weapons{kNoRef, kNoRef};
    std::vector<Ref> worn;
    float size = 0;
    uint32_t flags = 0;
};

struct Edge {
    Ref from = 0, to = 0;
    uint32_t type = 0;   ///< of the object it goes from
};

/// What one pack has of all this.
struct Part {
    std::vector<Found> found;
    std::vector<Thing> things;   ///< items, skills, skins, creatures, mounts, novelties, settings
    std::vector<Bar> bars;
    std::vector<Edge> edges;
    bool is_pack = false;
};

/// One pack with quick ways to its objects' fields. A place is a byte of its content.
class Pack {
public:
    Pack(std::span<const uint8_t> bytes, uint32_t number, std::span<const uint32_t> file_refs) : number_(number) {
        auto rows = cs::read_content_objects_untyped(bytes);
        auto links = cs::read_content_object_links(bytes, number);
        auto files = cs::read_content_object_files(bytes, file_refs, true);
        if (!rows || !links || !files) return;
        rows_ = std::move(*rows), links_ = std::move(*links), files_ = std::move(*files);
        content_ = cs::content_bytes(bytes);
        for (uint32_t i = 0; i < rows_.size(); ++i) starts_.emplace_back(rows_[i].offset, i);
        std::sort(starts_.begin(), starts_.end());
        ok_ = true;
    }
    bool ok() const { return ok_; }
    const std::vector<cs::ContentObjectRow>& rows() const { return rows_; }
    const std::vector<cs::ContentObjectLink>& links() const { return links_; }
    Ref ref(uint32_t row) const { return ref_of(number_, rows_[row].offset); }

    /// The object's bytes, up to the next object.
    std::span<const uint8_t> bytes(uint32_t row) const {
        const uint32_t from = rows_[row].offset;
        const auto next = std::upper_bound(starts_.begin(), starts_.end(), std::pair{from, UINT32_MAX});
        const size_t end = next == starts_.end() ? content_.size() : std::min<size_t>(next->first, content_.size());
        return from < end ? content_.subspan(from, end - from) : std::span<const uint8_t>();
    }
    bool holds(uint32_t row, Ref r) const {
        return r >> 32 == number_ && static_cast<uint32_t>(r) >= rows_[row].offset && static_cast<uint32_t>(r) - rows_[row].offset < bytes(row).size();
    }

    uint32_t u32(size_t place) const {
        uint32_t v = 0;
        if (place + 4 <= content_.size()) std::memcpy(&v, content_.data() + place, 4);
        return v;
    }
    float f32(size_t place) const {
        const uint32_t v = u32(place);
        float f = 0;
        std::memcpy(&f, &v, 4);
        return f == f && f > -1e9f && f < 1e9f ? f : 0;
    }
    Ref link(size_t place) const {
        const auto owner = std::upper_bound(starts_.begin(), starts_.end(), place, [](size_t p, const auto& s) { return p < s.first; });
        if (owner == starts_.begin()) return kNoRef;
        const auto [first, row] = *(owner - 1);
        const std::pair key{row, static_cast<uint32_t>(place - first)};
        const auto it = std::lower_bound(links_.begin(), links_.end(), key,
                                         [](const cs::ContentObjectLink& l, const auto& k) { return std::pair{l.row, l.at} < k; });
        return it != links_.end() && it->row == key.first && it->at == key.second ? ref_of(it->pack, it->offset) : kNoRef;
    }
    /// Where a pointer inside this pack goes.
    std::optional<size_t> inside(size_t place) const {
        const Ref r = link(place);
        if (r == kNoRef || r >> 32 != number_) return std::nullopt;
        return static_cast<size_t>(static_cast<uint32_t>(r));
    }
    uint32_t file(uint32_t row, uint32_t at) const {
        const auto it = std::lower_bound(files_.begin(), files_.end(), std::pair{row, at},
                                         [](const cs::ContentObjectFile& f, const auto& key) { return std::pair{f.row, f.at} < key; });
        return it != files_.end() && it->row == row && it->at == at ? it->file_id : 0;
    }
    /// The entries of a list: its start is at @p pointer, how many at @p count.
    std::vector<size_t> list(size_t pointer, size_t count, uint32_t stride) const {
        std::vector<size_t> out;
        const auto start = inside(pointer);
        const uint32_t n = u32(count);
        if (!start || n > kMaxList) return out;
        for (uint32_t i = 0; i < n && *start + size_t{i} * stride < content_.size(); ++i) out.push_back(*start + size_t{i} * stride);
        return out;
    }

private:
    uint32_t number_ = 0;
    std::vector<cs::ContentObjectRow> rows_;
    std::vector<cs::ContentObjectLink> links_;
    std::vector<cs::ContentObjectFile> files_;
    std::vector<std::pair<uint32_t, uint32_t>> starts_;   ///< first byte, row
    std::span<const uint8_t> content_;
    bool ok_ = false;
};

Found read_found(const Pack& p, uint32_t row, uint32_t pack_file, const cs::ContentObjectIndex& index) {
    Found f;
    const cs::ContentObjectRow& r = p.rows()[row];
    const size_t o = r.offset;
    f.at = p.ref(row);
    f.t.place = {pack_file, r.offset};
    f.t.number = p.u32(o + 20);
    const cs::ContentObjectLabel label = index.label(r);
    f.t.folder = label.folder;
    if (label.name_proven) f.t.given = label.name;
    f.t.folder_kinds = kinds_of_folder(f.t.folder);
    if (const auto armor = p.inside(o + 40))
        for (const size_t at : p.list(*armor, *armor + 8, 8))
            if (const Ref item = p.link(at); item != kNoRef) f.worn.push_back(item);
    f.t.stats = p.inside(o + 48).has_value();
    f.buff = p.link(o + 56);
    f.t.camera = p.inside(o + 64).has_value();
    f.flags = p.u32(o + 72);
    if (const auto look = p.inside(o + 88)) {
        f.size = p.f32(*look + 4);
        f.creature = p.link(*look + 8);
    }
    if (const auto gear = p.inside(o + 104)) {
        f.weapons = {p.link(*gear), p.link(*gear + 8)};
        f.bar = p.link(*gear + 16), f.second_bar = p.link(*gear + 24);
    }
    return f;
}

Bar read_bar(const Pack& p, uint32_t row) {
    Bar out;
    out.at = p.ref(row);
    const size_t o = p.rows()[row].offset;
    for (const size_t slot : p.list(o + 48, o + 56, 24)) {
        std::vector<Choice> choices;
        for (const size_t c : p.list(slot + 8, slot + 16, 112))
            if (const Ref skill = p.link(c); skill != kNoRef)
                choices.push_back({skill, p.u32(slot) == 0 && p.link(c + 8) == kNoRef && p.u32(c + 36) == kNoWeapon && p.u32(c + 40) == kNoWeapon});
        if (!choices.empty()) out.slots.emplace_back(p.u32(slot + 4), std::move(choices));
    }
    return out;
}

Part read_part(std::span<const uint8_t> bytes, uint32_t number, std::span<const uint32_t> file_refs, const cs::ContentObjectIndex& index) {
    Part out;
    const Pack p(bytes, number, file_refs);
    if (!p.ok()) return out;
    out.is_pack = true;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        const cs::ContentObjectRow& r = p.rows()[row];
        const size_t o = r.offset;
        Thing t;
        t.at = p.ref(row);
        t.named = {r.type, p.u32(o + 40), 0, 0};
        switch (r.type) {
        case kType: out.found.push_back(read_found(p, row, cs::CONTENT_ROOT_FILE_ID + number, index)); continue;
        case kBar: out.bars.push_back(read_bar(p, row)); continue;
        case kItem:
            t.named.text = p.u32(o + 128), t.named.icon = p.file(row, 64);
            t.to = p.link(o + 264), t.also = p.link(o + 176);
            break;
        case kSkill: t.named.text = p.u32(o + 52), t.named.icon = p.file(row, 80); break;
        case kSkin: break;
        case kCreature:
            t.named.text = p.u32(o + 404);
            t.file = p.file(row, 240);
            t.size = p.f32(o + 356);
            if (const auto b = p.bytes(row); !t.file) t.bytes.assign(b.begin(), b.end());
            break;
        case kMount:
            t.named.id = p.u32(o + 20);   // it has no other number
            t.to = p.link(o + 160), t.also = p.link(o + 64);
            break;
        case kMountSkin: t.named.text = p.u32(o + 76), t.named.icon = p.file(row, 56); break;
        case kNovelty:
            t.named.text = p.u32(o + 44), t.named.icon = p.file(row, 56);
            for (const size_t at : p.list(o + 88, o + 96, 8))
                if (const Ref item = p.link(at); item != kNoRef) t.items.push_back(item);
            break;
        case kConfiguration: case kGuild: case kHomestead: case kPvp: {
            t.named.id = p.u32(o + 20);
            const cs::ContentObjectLabel label = index.label(r);
            t.riding = label.folder.ends_with(".Gliding");
            // Its name; else the folder's, or what the type is for.
            const std::string_view last = label.folder.substr(label.folder.rfind('.') + 1);
            t.rule = label.name_proven ? label.name
                     : r.type == kPvp  ? "PvP"
                     : last.empty() || last.starts_with('~') ? "Game settings"
                                                             : std::string(last);
            break;
        }
        default: continue;
        }
        out.things.push_back(std::move(t));
    }
    for (const cs::ContentObjectLink& l : p.links()) {
        switch (const uint32_t type = p.rows()[l.row].type) {
        case kItem: case kSkill: case kCreature: case kConfiguration: case kGuild: case kHomestead: case kCreatureSkills: case kSkillList:
        case kMount: case kMountSkin: case kPvp: case kNovelty:
            if (const Ref to = ref_of(l.pack, l.offset); !p.holds(l.row, to)) out.edges.push_back({p.ref(l.row), to, type});
            break;
        default: break;
        }
    }
    return out;
}

/// The things of every pack, found by their place.
template <class T> class Lookup {
public:
    Lookup(std::vector<Part>& parts, std::vector<T> Part::*which) {
        size_t n = 0;
        for (const Part& p : parts) n += (p.*which).size();
        things_.reserve(n);
        for (Part& p : parts) {
            std::ranges::move(p.*which, std::back_inserter(things_));
            (p.*which) = {};
        }
        std::ranges::sort(things_, {}, &T::at);
    }
    const T* at(Ref r) const {
        const auto it = std::ranges::lower_bound(things_, r, {}, &T::at);
        return it != things_.end() && it->at == r ? &*it : nullptr;
    }

private:
    std::vector<T> things_;
};

uint8_t key_of(uint32_t slot) {
    if (slot >= 3 && slot <= 7) return static_cast<uint8_t>(slot - 2);      // the weapon's five
    if (slot >= 18 && slot <= 22) return static_cast<uint8_t>(slot - 12);   // heal, three utilities, elite
    return 0;
}

/// The skills of all bars it gets, those of one key together. Of a key's skills the first that
/// asks for nothing is the one to show.
std::vector<BarSkill> read_skills(const Found& f, const Lookup<Thing>& things, const Lookup<Bar>& bars) {
    std::array<const Bar*, 4> from{};   // its own bar, main hand, off hand, second bar
    from[0] = bars.at(f.bar);
    for (size_t i = 0; i < 2; ++i)
        if (const Thing* w = things.at(f.weapons[i])) from[1 + i] = bars.at(w->to);
    from[3] = bars.at(f.second_bar);

    struct Seen {
        BarSkill skill;
        bool plain = false;
        size_t bar = 0;
    };
    std::vector<Seen> all;
    for (size_t b = 0; b < from.size(); ++b) {
        if (!from[b]) continue;
        for (const auto& [slot, choices] : from[b]->slots) {
            const uint8_t key = key_of(slot);
            // Of two weapons the main hand has the first three keys, the off hand the next two.
            size_t rank = b;
            if (from[1] && from[2] && (key == 4 || key == 5)) rank = b == 1 ? 2 : b == 2 ? 1 : b;
            for (const Choice& c : choices) {
                const Thing* s = things.at(c.skill);
                if (!s || s->named.type != kSkill || is_one_of(kNoSkills, s->named.id)) continue;
                all.push_back({{s->named, key, false}, c.plain, rank});
            }
        }
    }
    std::ranges::stable_sort(all, {}, [](const Seen& s) { return std::pair{s.skill.key ? s.skill.key : 99, s.bar}; });
    std::vector<BarSkill> out;
    for (size_t i = 0; i < all.size();) {
        const uint8_t key = all[i].skill.key;
        size_t end = i;
        while (end < all.size() && all[end].skill.key == key) ++end;
        size_t first = i;
        for (size_t k = i; key && k < end && all[k].bar == all[i].bar; ++k)
            if (all[k].plain) {
                first = k;
                break;
            }
        const size_t start = out.size();
        const auto add = [&](const Seen& s) {
            for (size_t k = start; k < out.size(); ++k)
                if (out[k].skill == s.skill.skill) return;
            out.push_back(s.skill);
            out.back().other = key != 0 && out.size() > start + 1;
        };
        add(all[first]);
        for (size_t k = i; k < end; ++k) add(all[k]);
        i = end;
    }
    return out;
}

std::vector<Transformation> join(std::vector<Part>& parts) {
    const Lookup<Thing> things(parts, &Part::things);
    const Lookup<Bar> bars(parts, &Part::bars);
    std::vector<Found> found;
    for (Part& p : parts) std::ranges::move(p.found, std::back_inserter(found));
    std::ranges::sort(found, {}, [](const Found& f) { return std::pair{f.t.number, f.at}; });
    std::unordered_map<Ref, size_t> index;
    std::unordered_map<Ref, uint32_t> shared;
    for (size_t i = 0; i < found.size(); ++i) index.emplace(found[i].at, i), ++shared[found[i].buff];

    // What points at them, and at what points at them. First the ends, then two steps back.
    std::unordered_map<Ref, std::set<std::pair<Ref, uint32_t>>> direct, to_buff, to_skill, to_list, to_owner;
    const auto each_edge = [&](auto&& fn) {
        for (const Part& p : parts)
            for (const Edge& e : p.edges) fn(e);
    };
    std::unordered_set<Ref> skills, lists, owners;
    each_edge([&](const Edge& e) {
        if (index.contains(e.to)) {
            direct[e.to].insert({e.from, e.type});
            if (e.type == kSkill) skills.insert(e.from);
            if (e.type == kSkillList) lists.insert(e.from);
        }
        if (e.from != e.to && shared.contains(e.to)) to_buff[e.to].insert({e.from, e.type});
    });
    each_edge([&](const Edge& e) {
        if (skills.contains(e.to) && (e.type == kItem || e.type == kNovelty || e.type == kCreature)) to_skill[e.to].insert({e.from, e.type});
        if (lists.contains(e.to) && e.type == kCreatureSkills) to_list[e.to].insert({e.from, e.type}), owners.insert(e.from);
    });
    each_edge([&](const Edge& e) {
        if (e.type == kCreature && owners.contains(e.to)) to_owner[e.to].insert({e.from, e.type});
    });

    const auto named = [&](Ref r) {
        const Thing* t = things.at(r);
        return t ? t->named : Named{};
    };
    std::vector<Transformation> out;
    out.reserve(found.size());
    for (Found& f : found) {
        Transformation& t = f.t;
        if (const Thing* c = things.at(f.creature); c && c->named.type == kCreature) {
            t.creature = c->named;
            t.body = c->file;
            t.look = c->bytes;
            const float own = c->size > 0 ? c->size : 1;
            t.own_size = f.size > 0;
            t.size = !t.own_size ? own : f.flags & kTimesOwnSize ? f.size * own : f.size;
        }
        for (const Ref r : f.worn)
            if (const Thing* i = things.at(r); i && i->named.type == kItem) t.worn.push_back({i->named, named(i->also).id});
        t.skills = read_skills(f, things, bars);
        for (const Ref r : f.weapons)
            if (const Named w = named(r)) t.weapons.push_back(w);
        t.buff = named(f.buff);
        t.buff_shared = shared[f.buff];

        std::set<std::pair<uint32_t, uint32_t>> seen;
        const auto cause = [&](Kind kind, const Named& what, uint32_t skill, const Thing* by = nullptr) {
            if (!what || !seen.insert({what.type, what.id}).second) return;
            Cause c{kind, what, {}, {}, skill};
            if (by)
                for (const Ref r : by->items)
                    if (const Named i = named(r); i && (!c.item || i.id < c.item.id)) c.item = i;
            if (by) c.rule = by->rule;
            t.causes.push_back(std::move(c));
        };
        for (const auto& [from, type] : direct[f.at]) {
            const Thing* by = things.at(from);
            switch (type) {
            case kNovelty: case kItem: cause(Kind::Item, by->named, 0, by); break;
            case kSkill:
                cause(Kind::Skill, by->named, 0);
                for (const auto& [user, user_type] : to_skill[from])
                    cause(user_type == kCreature ? Kind::Creature : Kind::Item, named(user), by->named.id, things.at(user));
                break;
            case kMountSkin: cause(Kind::Mount, by->named, 0); break;
            case kMount: {
                const Named skin = named(by->to), rides = named(by->also);
                cause(Kind::Mount, skin ? skin : rides ? rides : by->named, 0);
                break;
            }
            case kCreature: cause(Kind::Creature, by->named, 0); break;
            case kSkillList:
                for (const auto& [owner, owner_type] : to_list[from])
                    for (const auto& [who, who_type] : to_owner[owner]) cause(Kind::Creature, named(who), 0);
                break;
            case kCreatureSkills: break;
            default: cause(by->riding ? Kind::Mount : Kind::Story, by->named, 0, by); break;
            }
        }
        std::ranges::stable_sort(t.causes, {}, [](const Cause& c) { return std::tuple{c.kind, c.what.type != kNovelty, c.what.id}; });
        for (const Cause& c : t.causes) t.kinds |= static_cast<uint8_t>(1u << static_cast<int>(c.kind));

        const auto& namers = to_buff[f.buff];
        t.buff_common = !t.buff || t.buff_shared > kBuffShared || namers.size() > kBuffNamed;
        if (!t.buff_common)
            for (const auto& [from, type] : namers)
                if (const Named n = named(from); (type == kSkill || type == kItem) && n && from != f.buff && !seen.contains({n.type, n.id})) t.hints.push_back(n);
        if (t.hints.size() > kMaxHints) t.hints.clear();   // a common effect
        std::ranges::sort(t.hints, {}, [](const Named& n) { return std::pair{n.type, n.id}; });
        out.push_back(std::move(t));
    }
    return out;
}

uint64_t name_key(const Named& n) { return uint64_t{n.type} << 32 | n.id; }

/// Everything of a transformation that has a name.
template <class Fn> void each_named(const Transformation& t, Fn&& fn) {
    fn(t.buff), fn(t.creature);
    for (const Cause& c : t.causes) fn(c.what), fn(c.item);
    for (const BarSkill& s : t.skills) fn(s.skill);
    for (const WornItem& w : t.worn) fn(w.item);
    for (const Named& w : t.weapons) fn(w);
    for (const Named& h : t.hints) fn(h);
}

} // namespace

const char* kind_name(Kind kind) {
    static constexpr const char* k[kKinds] = {"Tonic or item", "Skill", "Mount or glider", "Creature", "Map or story", "Not known"};
    return k[static_cast<size_t>(kind)];
}

uint8_t kinds_of_folder(std::string_view folder) {
    static const std::set<std::string_view> kItems = {"Tonic", "MTX", "Toy", "Item", "Items", "Karma", "Consumable", "Bundles"};
    static const std::set<std::string_view> kStories = {
        "Quest", "Story", "Event", "Events", "Living World", "Raid", "Strike Missions", "Fractal", "Fractals", "Dungeon", "Tutorial",
        "Festival", "Festivals", "Meta", "WvW", "WvW Puzzle", "Wvw", "Pvp", "Activity", "Activities", "Expansion 1", "Expansion 2", "Expansion 3",
        "Expansion 4", "Expansion 5", "Expansion 6", "Desert", "Mystic Forge", "Bonus Events"};
    bool story = false;
    while (!folder.empty()) {
        const size_t dot = std::min(folder.find('.'), folder.size());
        const std::string_view word = folder.substr(0, dot);
        if (kItems.contains(word)) return 1u << static_cast<int>(Kind::Item);   // an item of a story is an item
        story |= kStories.contains(word);
        folder.remove_prefix(std::min(dot + 1, folder.size()));
    }
    return story ? 1u << static_cast<int>(Kind::Story) : 0;
}

bool Transformation::empty() const {
    return !has_model() && causes.empty() && std::ranges::all_of(skills, [](const BarSkill& s) { return is_one_of(kWaysOut, s.skill.id); });
}

std::string shown_name(const Name& name) {
    if (!name.text.empty()) return name.text;
    return name.locked ? "Locked (text " + std::to_string(name.locked) + ")" : "No name";
}

Name Names::of(const Named& what) const {
    const auto it = std::ranges::lower_bound(names_, name_key(what), {}, &std::pair<uint64_t, Name>::first);
    return what && it != names_.end() && it->first == name_key(what) ? it->second : Name{};
}

Name Names::of(const Transformation& t) const {
    Name out;
    const auto take = [&](const Named& what) {
        if (!what || !out.text.empty()) return;
        const Name n = of(what);
        if (!n.text.empty()) out = {n.text, 0};
        else if (!out.locked) out.locked = n.locked;
    };
    const auto is_common = [&](const std::vector<std::string>& list, const Named& what) { return std::ranges::binary_search(list, of(what).text); };
    if (!t.buff_common && !is_common(common_buffs_, t.buff)) take(t.buff);
    if (!is_common(common_creatures_, t.creature)) take(t.creature);
    for (const Cause& c : t.causes) {
        take(c.what), take(c.item);
        if (out.text.empty() && !c.rule.empty()) out = {c.rule, 0};
    }
    if (out.text.empty() && !t.given.empty()) out = {t.given, 0};
    take(t.creature);
    return out;
}

std::string Names::of_buff(const Transformation& t) const {
    const Name n = of(t.buff);
    return t.buff_common || std::ranges::binary_search(common_buffs_, n.text) ? std::string() : n.text;
}

Names read_names(const std::vector<Transformation>& list, const cmap::TextSource& texts,
                 const std::function<std::string(uint32_t, uint32_t)>& known, const std::function<bool()>& stop) {
    std::unordered_map<uint64_t, uint32_t> wanted;
    for (const Transformation& t : list)
        each_named(t, [&](const Named& n) {
            if (n) wanted.emplace(name_key(n), n.text);
        });
    Names out;
    std::vector<std::pair<uint32_t, uint64_t>> asks;   // by text, so each text file is read once
    for (const auto& [key, text] : wanted) {
        std::string there = known ? known(static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key)) : std::string();
        if (!there.empty()) out.names_.push_back({key, {std::move(there), 0}});
        else if (text) asks.emplace_back(text, key);
    }
    std::ranges::sort(asks);
    cmap::GameTexts reader(texts);
    for (const auto& [text, key] : asks) {
        if (stop && stop()) return {};
        const cmap::GameText t = reader.read(text);
        if (t.locked) out.names_.push_back({key, {{}, text}});
        else if (std::string line = t.text.substr(0, t.text.find('\n')); !line.empty()) out.names_.push_back({key, {std::move(line), 0}});
    }
    std::ranges::sort(out.names_, {}, &std::pair<uint64_t, Name>::first);

    std::map<std::string, size_t> buffs, creatures;
    for (const Transformation& t : list) ++buffs[out.of(t.buff).text], ++creatures[out.of(t.creature).text];
    const auto common = [](const std::map<std::string, size_t>& counts, size_t most, std::vector<std::string>& to) {
        for (const auto& [name, count] : counts)
            if (count > most && !name.empty()) to.push_back(name);
    };
    common(buffs, kBuffShared, out.common_buffs_);
    common(creatures, kCreatureShared, out.common_creatures_);
    return out;
}

Transformations load_transformations(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress,
                                     const std::function<bool()>& stop, std::string_view object_table, std::string_view namespace_table) {
    Transformations out;
    if (stop && stop()) {
        out.stopped = true;
        return out;
    }
    const std::vector<uint8_t> root = read_pack(cs::CONTENT_ROOT_FILE_ID);
    if (root.empty()) {
        out.error = "This archive has no content database.";
        return out;
    }
    const std::vector<uint32_t> file_refs = cs::read_content_file_refs(root);
    const auto metadata = cs::parse_content_metadata(root);
    const cs::ContentObjectIndex index(metadata && metadata->namespaces ? std::span<const cs::ContentNamespace>(*metadata->namespaces)
                                                                        : std::span<const cs::ContentNamespace>(),
                                       object_table, namespace_table);

    // The packs follow each other; the first number that is none ends them.
    std::mutex lock;
    std::vector<Part> parts(1);
    std::exception_ptr failed;
    std::atomic<uint32_t> next{0}, end{UINT32_MAX};
    std::atomic<bool> stopped{false};
    size_t done = 0;
    const auto work = [&] {
        try {
            for (;;) {
                const uint32_t n = next++;
                if (n >= end) return;
                if (stop && stop()) {
                    stopped = true;
                    end = 0;
                    return;
                }
                Part p = n == 0 ? read_part(root, 0, file_refs, index) : read_part(read_pack(cs::CONTENT_ROOT_FILE_ID + n), n, file_refs, index);
                const std::lock_guard hold(lock);
                if (!p.is_pack) {
                    end = std::min<uint32_t>(end, n);
                    return;
                }
                if (parts.size() <= n) parts.resize(n + 1);
                parts[n] = std::move(p);
                if (progress) progress(++done);
            }
        } catch (...) {
            const std::lock_guard hold(lock);
            if (!failed) failed = std::current_exception();
            end = 0;
        }
    };
    {
        std::vector<std::jthread> threads;
        const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        for (unsigned i = 1; i < count; ++i) threads.emplace_back(work);
        work();
    }
    if (failed) std::rethrow_exception(failed);
    if (stopped) {
        out.stopped = true;
        return out;
    }
    if (!parts[0].is_pack) {
        out.error = "The first content pack did not read.";
        return out;
    }
    parts.erase(std::ranges::find(parts, false, &Part::is_pack), parts.end());
    out.list = join(parts);
    if (out.list.empty()) out.error = "This archive has no transformations.";
    return out;
}

} // namespace castlemist::transform
