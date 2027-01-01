/// @file
/// @brief Collectibles out of the content packs (castlemist/format/collectibles.h).
///
/// The offsets were found in the archive of 2026-12-29 and checked against the web API's lists.
/// That a novelty's model hangs on effects of type 183 was first seen by Ridwan Hidayatullah;
/// the reading here is our own.

#include "castlemist/format/collectibles.h"

#include "content_pack_view.h"

#include "castlemist/format/chat_link.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace castlemist::collect {
namespace {

namespace cs = castlemist::cschema;
using cs::Pack, cs::Ref, cs::kNoRef, cs::ref_of;

enum Type : uint32_t { kColor = 9, kGlider = 23, kItem = 35, kMini = 48, kOutfit = 51, kSkin = 66, kCreature = 67, kEffect = 183,
                       kMount = 298, kMountSkin = 302, kNovelty = 410 };
/// A mount's kind +96: 0 jackal ... 9 siege turtle, and this for all else. The flag +72 tells the
/// chairs from the rest.
constexpr uint32_t kNoRealMount = 10, kSeatFlag = 0x8000;
constexpr std::array<uint32_t, kKinds> kTypes = {kMountSkin, kMini, kNovelty, kGlider, kOutfit};

/// An object that something points at. What the fields mean goes by the type.
struct Thing {
    Ref at = 0;
    uint32_t id = 0;
    uint32_t text = 0;
    uint32_t file = 0;        ///< a creature's body, an effect's model
    Ref to = kNoRef;          ///< what an item gives, a mount's default skin
    Ref creature = kNoRef;    ///< a mount's
    bool seat = false;        ///< a mount that is something to sit on
    std::vector<Ref> parts;   ///< a group of effects
    std::vector<uint8_t> bytes;   ///< of a creature without a body
};

struct Found {
    Collectible c;
    std::vector<Ref> effects, items, skins;
    std::array<Ref, 4> colors{kNoRef, kNoRef, kNoRef, kNoRef};
    Ref mount = kNoRef, creature = kNoRef;
};

/// What one pack has of all this.
struct Part {
    std::vector<Found> found;
    std::vector<Thing> colors, items, creatures, effects, mounts, skins;
};

Found read_found(const Pack& p, uint32_t row, uint32_t type, uint32_t pack_file) {
    Found f;
    Collectible& c = f.c;
    c.place = {pack_file, p.rows()[row].offset};
    c.id = p.u32(row, 40);
    const auto one = [&](std::vector<Ref>& to, uint32_t at) {
        if (const Ref r = p.link(row, at); r != kNoRef) to.push_back(r);
    };
    switch (type) {
    case kMountSkin:
        c.kind = Kind::Mount;
        c.name_text = p.u32(row, 76), c.about_text = p.u32(row, 72);
        c.icon = p.file(row, 56);
        if (const uint32_t model = p.file(row, 64)) c.models.push_back(model);
        c.sound = p.file(row, 184);
        f.mount = p.link(row, 48);
        for (uint32_t i = 0; i < 4; ++i) f.colors[i] = p.link(row, 80 + 8 * i), c.dyes[i].material = p.u32(row, 116 + 4 * i);
        break;
    case kMini:
        c.kind = Kind::Mini;
        c.icon = p.file(row, 64);
        f.creature = p.link(row, 48);
        one(f.items, 72);
        break;
    case kNovelty:
        c.kind = Kind::Novelty;
        c.name_text = p.u32(row, 44), c.about_text = p.u32(row, 48);
        c.icon = p.file(row, 56);
        c.group = static_cast<uint8_t>(p.u32(row, 72) < kSlots ? p.u32(row, 72) : static_cast<uint32_t>(Slot::Miscellaneous));
        f.items = p.list(row, 88, 96, 8);
        f.effects = p.list(row, 112, 120, 24);
        break;
    case kGlider:
        c.kind = Kind::Glider;
        c.name_text = p.u32(row, 44), c.about_text = p.u32(row, 48);
        c.icon = p.file(row, 56);
        one(f.effects, 64);
        one(f.effects, 72);
        for (uint32_t i = 0; i < 4; ++i) f.colors[i] = p.link(row, 120 + 8 * i);
        break;
    default:
        c.kind = Kind::Outfit;
        c.name_text = p.u32(row, 60), c.about_text = p.u32(row, 64);
        c.icon = p.file(row, 48);
        f.skins = p.list(row, 72, 80, 8);
        break;
    }
    return f;
}

Part read_part(const Pack& p, uint32_t number) {
    Part out;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        const uint32_t type = p.rows()[row].type;
        Thing t;
        t.at = p.ref(row);
        t.id = p.u32(row, 40);
        switch (type) {
        case kColor: out.colors.push_back(std::move(t)); break;
        case kSkin: out.skins.push_back(std::move(t)); break;
        case kItem:
            t.text = p.u32(row, 128);
            t.to = p.link(row, 264);
            out.items.push_back(std::move(t));
            break;
        case kCreature:
            t.text = p.u32(row, 404);
            t.file = p.file(row, 240);
            if (const auto b = p.bytes(row); !t.file) t.bytes.assign(b.begin(), b.end());
            out.creatures.push_back(std::move(t));
            break;
        case kEffect:
            switch (p.u32(row, 40)) {
            case 1: t.parts = p.list(row, 96, 104, 8); break;
            case 6: t.file = p.file(row, 120); break;
            default: continue;   // a sound, a light: no model
            }
            out.effects.push_back(std::move(t));
            break;
        case kMount:
            t.to = p.link(row, 160);
            t.creature = p.link(row, 64);
            t.seat = p.u32(row, 96) == kNoRealMount && (p.u32(row, 72) & kSeatFlag) != 0;
            out.mounts.push_back(std::move(t));
            break;
        case kMountSkin: case kMini: case kNovelty: case kGlider: case kOutfit:
            out.found.push_back(read_found(p, row, type, cs::CONTENT_ROOT_FILE_ID + number));
            break;
        default: break;
        }
    }
    return out;
}

/// The things of one type of every pack, found by their place.
class Lookup {
public:
    Lookup(std::vector<Part>& parts, std::vector<Thing> Part::*which) {
        size_t n = 0;
        for (const Part& p : parts) n += (p.*which).size();
        things_.reserve(n);
        for (Part& p : parts) {
            std::ranges::move(p.*which, std::back_inserter(things_));
            (p.*which) = {};
        }
        std::ranges::sort(things_, {}, &Thing::at);
    }
    const Thing* at(Ref r) const {
        const auto it = std::ranges::lower_bound(things_, r, {}, &Thing::at);
        return it != things_.end() && it->at == r ? &*it : nullptr;
    }
    const std::vector<Thing>& all() const { return things_; }

private:
    std::vector<Thing> things_;
};

/// Every model under an effect, in order; a group holds more effects.
void add_models(const Lookup& effects, Ref effect, std::set<Ref>& seen, std::vector<uint32_t>& out) {
    const Thing* e = effects.at(effect);
    if (!e || !seen.insert(effect).second) return;
    if (e->file && std::ranges::find(out, e->file) == out.end()) out.push_back(e->file);
    for (const Ref r : e->parts) add_models(effects, r, seen, out);
}

/// A mount of the game is known by its default skin. One that has other seats, or is part of a
/// story, has skins of its own but the same creature.
std::unordered_map<Ref, Mount> name_mounts(const Lookup& mounts, const Lookup& creatures, const std::unordered_map<Ref, uint32_t>& skins) {
    static const std::map<uint32_t, Mount> kBySkin = {
        {1, Mount::Raptor},        {2, Mount::Skimmer},   {3, Mount::Springer},  {4, Mount::Griffon},       {6, Mount::Jackal},
        {103, Mount::RollerBeetle}, {161, Mount::Warclaw}, {186, Mount::Skyscale}, {397, Mount::SiegeTurtle}, {410, Mount::Skiff}};
    static const std::map<uint32_t, Mount> kByCreature = {
        {18768, Mount::Raptor},  {19031, Mount::Skimmer}, {18208, Mount::Springer},     {19245, Mount::Griffon},
        {18281, Mount::Jackal},  {20759, Mount::RollerBeetle}, {21719, Mount::Warclaw}, {21722, Mount::Warclaw},
        {21738, Mount::Skyscale}, {23556, Mount::SiegeTurtle}, {24863, Mount::Skiff}};
    std::unordered_map<Ref, Mount> out;
    for (const Thing& m : mounts.all()) {
        Mount as = m.seat ? Mount::Chair : Mount::Other;
        const auto skin = skins.find(m.to);
        const auto by_skin = skin == skins.end() ? kBySkin.end() : kBySkin.find(skin->second);
        const Thing* c = creatures.at(m.creature);
        const auto by_creature = c ? kByCreature.find(c->id) : kByCreature.end();
        if (by_skin != kBySkin.end()) as = by_skin->second;
        else if (by_creature != kByCreature.end()) as = by_creature->second;
        out.emplace(m.at, as);
    }
    return out;
}

std::vector<Collectible> join(std::vector<Part>& parts) {
    const Lookup colors(parts, &Part::colors), items(parts, &Part::items), creatures(parts, &Part::creatures),
        effects(parts, &Part::effects), mounts(parts, &Part::mounts), skins(parts, &Part::skins);

    std::vector<Found> found;
    for (Part& p : parts) std::ranges::move(p.found, std::back_inserter(found));
    std::unordered_map<Ref, uint32_t> mount_skins;
    std::unordered_map<Ref, size_t> by_place;
    for (size_t i = 0; i < found.size(); ++i) {
        const Ref at = ref_of(found[i].c.place.pack_file_id - cs::CONTENT_ROOT_FILE_ID, found[i].c.place.offset);
        by_place.emplace(at, i);
        if (found[i].c.kind == Kind::Mount) mount_skins.emplace(at, found[i].c.id);
    }
    // What gives them: a mini and a novelty name their items themselves, the others are named
    // by the item. The oldest item wins.
    std::vector<const Thing*> given(found.size());
    const auto better = [](const Thing* a, const Thing* b) { return a && (!b || a->id < b->id); };
    for (const Thing& i : items.all())
        if (const auto it = by_place.find(i.to); it != by_place.end())
            if (better(&i, given[it->second])) given[it->second] = &i;

    const auto mount_of = name_mounts(mounts, creatures, mount_skins);
    std::vector<Collectible> out;
    out.reserve(found.size());
    for (size_t i = 0; i < found.size(); ++i) {
        Found& f = found[i];
        Collectible& c = f.c;
        const Thing* item = nullptr;
        for (const Ref r : f.items)
            if (const Thing* t = items.at(r); better(t, item)) item = t;
        if (!item) item = given[i];
        if (item) c.item = item->id, c.item_text = item->text;
        for (size_t k = 0; k < 4; ++k)
            if (const Thing* color = colors.at(f.colors[k])) c.dyes[k].color = color->id;
        for (Dye& d : c.dyes)
            if (d.material > 3) d.material = 0;
        for (const Ref r : f.skins)
            if (const Thing* s = skins.at(r)) c.skins.push_back(s->id);

        switch (c.kind) {
        case Kind::Mount: {
            const auto m = mount_of.find(f.mount);
            c.group = static_cast<uint8_t>(m == mount_of.end() ? Mount::Other : m->second);
            break;
        }
        case Kind::Mini:
            if (const Thing* who = creatures.at(f.creature)) {
                c.creature = who->id, c.creature_text = who->text;
                if (who->file) c.models.push_back(who->file);
                else c.look = who->bytes, c.no_model = NoModel::Dressed;
            }
            break;
        case Kind::Novelty:
        case Kind::Glider: {
            std::set<Ref> seen;
            for (const Ref r : f.effects) add_models(effects, r, seen, c.models);
            if (c.models.empty()) c.no_model = f.effects.empty() ? NoModel::NoEffect : NoModel::EmptyEffect;
            break;
        }
        case Kind::Outfit: c.no_model = NoModel::Worn; break;
        }
        if (c.models.empty() && c.no_model == NoModel::HasOne) c.no_model = NoModel::NotNamed;
        out.push_back(std::move(c));
    }
    std::ranges::sort(out, {}, [](const Collectible& c) { return std::pair{c.kind, c.id}; });
    return out;
}

} // namespace

uint32_t content_type(Kind kind) { return kTypes[static_cast<size_t>(kind)]; }

const char* kind_name(Kind kind) {
    static constexpr const char* k[kKinds] = {"Mount skins", "Minis", "Novelties", "Gliders", "Outfits"};
    return k[static_cast<size_t>(kind)];
}

const char* kind_word(Kind kind) {
    static constexpr const char* k[kKinds] = {"Mount skin", "Mini", "Novelty", "Glider", "Outfit"};
    return k[static_cast<size_t>(kind)];
}

const char* mount_name(Mount mount) {
    static constexpr const char* k[kMounts] = {"Raptor", "Springer", "Skimmer", "Jackal", "Griffon", "Roller Beetle",
                                               "Skyscale", "Warclaw", "Siege Turtle", "Skiff", "Chairs", "Other mounts"};
    return k[static_cast<size_t>(mount)];
}

const char* slot_name(Slot slot) {
    static constexpr const char* k[kSlots] = {"Chairs", "Music", "Held items", "Other novelties", "Tonics"};
    return k[static_cast<size_t>(slot)];
}

const char* no_model_text(NoModel why) {
    switch (why) {
    case NoModel::HasOne: return "";
    case NoModel::NotNamed: return "The game's data names no model for it.";
    case NoModel::Dressed: return "Its character has no body model of its own. It is put together from its look.";
    case NoModel::NoEffect: return "The game's data names no effect for it, so there is no model.";
    case NoModel::EmptyEffect: return "Its effect has no model.";
    case NoModel::Worn: return "An outfit is worn by a character.";
    }
    return "";
}

std::string shown_name(const Name& name) {
    if (!name.text.empty()) return name.text;
    return name.locked ? "Locked (text " + std::to_string(name.locked) + ")" : "No name";
}

std::vector<Name> name_collectibles(const std::vector<Collectible>& list, const cmap::TextSource& texts,
                                    const std::function<std::string(uint32_t, uint32_t)>& known, const std::function<bool()>& stop) {
    std::vector<Name> out(list.size());
    // The texts by number, so each text file is read once.
    struct Ask {
        uint32_t text;
        size_t at;
        Name::From from;
    };
    std::vector<Ask> asks;
    for (size_t i = 0; i < list.size(); ++i) {
        const Collectible& c = list[i];
        if (known) out[i].text = known(content_type(c.kind), c.id);
        if (out[i].text.empty() && known && c.item && !c.name_text) out[i].text = known(kItem, c.item);
        if (!out[i].text.empty()) {
            out[i].from = Name::From::Known;
            continue;
        }
        if (c.name_text) asks.push_back({c.name_text, i, Name::From::Own});
        if (c.item_text) asks.push_back({c.item_text, i, Name::From::Item});
        if (c.creature_text) asks.push_back({c.creature_text, i, Name::From::Creature});
    }
    std::ranges::sort(asks, {}, &Ask::text);
    cmap::GameTexts reader(texts);
    std::vector<Name::From> locked_by(list.size(), Name::From::None);
    for (const Ask& a : asks) {
        if (stop && stop()) return {};
        const cmap::GameText t = reader.read(a.text);
        Name& n = out[a.at];
        if (t.locked) {
            // The text that would be the name first of all is the one to tell of.
            if (locked_by[a.at] == Name::From::None || a.from < locked_by[a.at]) n.locked = a.text, locked_by[a.at] = a.from;
            continue;
        }
        if (n.from != Name::From::None && n.from <= a.from) continue;
        const std::string line = t.text.substr(0, t.text.find('\n'));
        if (!line.empty()) n.text = line, n.from = a.from;
    }
    for (Name& n : out)
        if (!n.text.empty()) n.locked = 0;
    return out;
}

std::vector<const char*> public_lists(Kind kind) {
    switch (kind) {
    case Kind::Mount: return {"mounts/skins", "skiffs"};
    case Kind::Mini: return {"minis"};
    case Kind::Novelty: return {"novelties"};
    case Kind::Glider: return {"gliders"};
    case Kind::Outfit: return {"outfits"};
    }
    return {};
}

std::string Collectible::link() const {
    if (kind == Kind::Outfit) return chat::encode_id(0x0B, id);
    return item ? chat::encode_id(0x02, item) : std::string();
}

Collectibles load_collectibles(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress,
                               const std::function<bool()>& stop) {
    Collectibles out;
    auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    out.error = std::move(got.error), out.stopped = got.stopped;
    if (got.parts.empty()) return out;
    out.list = join(got.parts);
    if (out.list.empty()) out.error = "This archive has no collectibles.";
    return out;
}

} // namespace castlemist::collect
