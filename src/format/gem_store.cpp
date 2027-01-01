/// @file
/// @brief The Gem Store out of the content packs (castlemist/format/gem_store.h).
///
/// The offsets were found in the archive of 2026-12-29 and proven on every object
/// (docs/research/gw2-gem-store.md).

#include "castlemist/format/gem_store.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_schema.h"
#include "content_place_view.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::gems {
namespace {

namespace cs = castlemist::cschema;
using cs::kNoRef;
using cs::Ref;
using Pack = cs::PlacedPack;
using Guid = std::array<uint32_t, 4>;

enum Type : uint32_t { kColor = 9, kRecipe = 12, kUpgrade = 22, kGlider = 23, kItem = 35, kJadeBotSkin = 38, kDoorway = 42, kMailCarrier = 44,
                       kMini = 48, kOutfit = 51, kFinisher = 55, kSkin = 66, kStory = 68, kShopItem = 200, kShopStory = 201, kPackage = 202,
                       kContents = 240, kMountSkin = 302, kNovelty = 410 };
/// An item's types (cschema::ItemType) as far as they matter here.
enum ItemType : uint32_t { kArmor = 0, kBack = 2, kConsumable = 4, kContainer = 5, kGathering = 9, kMiniItem = 15, kWeapon = 24 };
constexpr uint32_t kMountLicence = 15;   ///< a consumable's kind
/// The shop's sections, by what is in them.
enum ShopSection : uint32_t { kStyle = 6, kSupplies = 7, kServices = 8, kUpgrades = 9, kBoosts = 10, kToys = 11 };
/// "You already have that content unlocked.": of all consumables, only those for the home have it.
constexpr uint32_t kHomeUnlockedText = 264435;
constexpr char kEmoteFolder[] = "Gw2.Common.Emote", kHomesteadFolder[] = "Gw2.Common.Homestead";

// What one pack has. Its pointers are followed once every pack is read.

struct FoundMany {
    Ref to = kNoRef;
    uint32_t count = 1;
};
struct FoundSection {
    uint32_t title_text = 0;
    std::vector<FoundMany> things;
};
struct FoundThing {
    Thing t;
    Ref at = kNoRef;
    uint32_t type = 0, use = 0;         ///< of an item, and of a consumable
    uint32_t folder = 0, have_text = 0;
    std::array<Ref, 2> opens{kNoRef, kNoRef};
    Ref contents = kNoRef;              ///< of a container: a list of its own
    std::vector<FoundSection> inside;
    std::vector<Ref> items;             ///< a mini's or a novelty's
};
struct FoundOffer {
    Offer o;
    Ref at = kNoRef, of = kNoRef;       ///< of: its item or story
    Guid guid{};
    uint32_t section = 0;
    bool other_shop = false;
    std::vector<std::pair<Guid, uint32_t>> parts;
};
struct FoundStory {
    uint32_t id = 0, name_text = 0, about_text = 0;
};
struct Part {
    std::vector<FoundThing> things;
    std::vector<FoundOffer> offers;
    std::vector<std::pair<Ref, FoundStory>> stories;
    std::vector<std::pair<Ref, FoundSection>> contents;
    std::unordered_map<Ref, uint32_t> kinds;   ///< of a recipe or a colour: its type
};

Guid guid_at(const Pack& p, Ref r, uint32_t at) { return {p.u32(r, at), p.u32(r, at + 4), p.u32(r, at + 8), p.u32(r, at + 12)}; }

/// A list of things: a pointer at @p thing and how many at @p many of every @p stride bytes.
std::vector<FoundMany> read_many(const Pack& p, Ref list, uint32_t n, uint32_t stride, uint32_t thing, std::optional<uint32_t> many) {
    std::vector<FoundMany> out;
    n = p.count(list, n);
    for (uint32_t i = 0; i < n; ++i)
        if (const Ref to = p.link(list, i * stride + thing); to != kNoRef)
            out.push_back({to, many ? std::max(p.u32(list, i * stride + *many), 1u) : 1u});
    return out;
}

/// The lists of a preview or of a mount licence: 24 bytes each, their title, then a list.
void read_sections(const Pack& p, Ref list, uint32_t n, std::optional<uint32_t> many, std::vector<FoundSection>& out) {
    n = p.count(list, n);
    for (uint32_t i = 0; i < n; ++i) {
        FoundSection s{p.u32(list, 24 * i), read_many(p, p.link(list, 24 * i + 8), p.u32(list, 24 * i + 16), 16, 0, many)};
        if (!s.things.empty()) out.push_back(std::move(s));
    }
}

FoundThing read_item(const Pack& p, Ref r) {
    FoundThing f;
    f.type = p.u32(r, 44);
    f.t.icon = p.file(r, 64);
    f.t.rarity = p.u32(r, 96);
    f.t.name_text = p.u32(r, 128);
    f.t.about_text = p.u32(r, 132);
    switch (f.type) {
    case kArmor: case kBack: case kGathering: case kWeapon: f.opens[0] = p.link(r, 176); break;
    case kConsumable:
        f.use = p.u32(r, 176);
        f.have_text = p.u32(r, 240);
        f.opens = {p.link(r, 248), p.link(r, 264)};
        if (f.use == kMountLicence)
            if (const Ref part = p.link(r, 216); part != kNoRef) {
                read_sections(p, p.link(part, 8), p.u32(part, 16), std::nullopt, f.inside);
                f.t.some = true;
            }
        break;
    case kContainer:
        if (auto fixed = read_many(p, p.link(r, 184), p.u32(r, 192), 16, 8, 0); !fixed.empty()) f.inside.push_back({0, std::move(fixed)});
        if (const Ref part = p.link(r, 272); part != kNoRef) {
            const size_t before = f.inside.size();
            read_sections(p, p.link(part, 24), p.u32(part, 32), 8, f.inside);
            f.t.some = !before && f.inside.size() > before;
        }
        f.contents = p.link(r, 248);
        break;
    default: break;
    }
    return f;
}

std::optional<FoundThing> read_thing(const Pack& p, Ref r, uint32_t type) {
    FoundThing f;
    const auto is = [&](Thing::Kind kind, uint32_t name = 0, uint32_t icon = 0) {
        f.t.kind = kind;
        if (name) f.t.name_text = p.u32(r, name);
        if (icon) f.t.icon = p.file(r, icon);
    };
    switch (type) {
    case kItem: f = read_item(p, r); break;
    case kSkin:
        is(Thing::Kind::Skin, 104, 88);
        f.t.model = p.file(r, 48);
        f.t.skin_type = p.u32(r, 128);
        if (f.t.skin_type == kArmor) {
            const Ref look = p.link(r, 136);
            f.t.armor_slot = p.u32(look, 48), f.t.armor_weight = p.u32(look, 52);
        }
        break;
    case kMountSkin: is(Thing::Kind::MountSkin, 76, 56); break;
    case kGlider: is(Thing::Kind::Glider, 44, 56); break;
    case kOutfit: is(Thing::Kind::Outfit, 60, 48); break;
    case kMini:
        is(Thing::Kind::Mini, 0, 64);
        f.items.push_back(p.link(r, 72));
        break;
    case kNovelty:
        is(Thing::Kind::Novelty, 44, 56);
        f.items = p.links(p.link(r, 88), p.u32(r, 96), 8);
        break;
    case kFinisher: is(Thing::Kind::Finisher); break;
    case kMailCarrier: is(Thing::Kind::MailCarrier); break;
    case kJadeBotSkin: is(Thing::Kind::JadeBotSkin); break;
    case kDoorway: is(Thing::Kind::Doorway); break;
    default: return std::nullopt;
    }
    f.t.id = p.u32(r, 40);
    return f;
}

std::optional<FoundOffer> read_offer(const Pack& p, Ref r, uint32_t type) {
    FoundOffer f;
    Offer& o = f.o;
    f.at = r;
    f.guid = guid_at(p, r, 0);
    switch (type) {
    case kShopItem:
        f.section = p.u32(r, 40);
        f.of = p.link(r, 48);
        o.headline_text = p.u32(r, 72), o.about_text = p.u32(r, 76);
        f.other_shop = p.u32(r, 80) != 0;
        o.needs_text = p.u32(r, 84);
        break;
    case kShopStory:
        o.kind = Offer::Kind::Story;
        f.of = p.link(r, 64);
        f.other_shop = p.u32(r, 80) != 0;
        o.needs_text = p.u32(r, 84);
        break;
    case kUpgrade:
        o.kind = Offer::Kind::Upgrade;
        o.name_text = p.u32(r, 40), o.about_text = p.u32(r, 48);
        f.other_shop = p.u32(r, 60) != 0;
        break;
    case kPackage: {
        o.kind = Offer::Kind::Package;
        o.name_text = p.u32(r, 64), o.headline_text = p.u32(r, 68), o.about_text = p.u32(r, 72);
        f.other_shop = p.u32(r, 76) != 0;
        o.needs_text = p.u32(r, 80);
        const Ref parts = p.link(r, 88);
        for (uint32_t i = 0, n = p.count(parts, p.u32(r, 96)); i < n; ++i)
            f.parts.emplace_back(guid_at(p, parts, 40 * i + 16), std::max(p.u32(parts, 40 * i + 32), 1u));
        break;
    }
    default: return std::nullopt;
    }
    return f;
}

Part read_part(const cs::Pack& pack, uint32_t number) {
    Part out;
    const Pack p(pack, number);
    const uint32_t pack_file = cs::CONTENT_ROOT_FILE_ID + number;
    for (uint32_t row = 0; row < pack.rows().size(); ++row) {
        const cs::ContentObjectRow& object = pack.rows()[row];
        const Ref r = pack.ref(row);
        const cs::ContentObjectId place{pack_file, object.offset};
        if (auto t = read_thing(p, r, object.type)) {
            t->t.place = place, t->at = r, t->folder = object.namespace_index;
            out.things.push_back(std::move(*t));
        } else if (auto o = read_offer(p, r, object.type)) {
            o->o.place = place;
            out.offers.push_back(std::move(*o));
        } else if (object.type == kStory) {
            out.stories.emplace_back(r, FoundStory{p.u32(r, 40), p.u32(r, 44), p.u32(r, 48)});
        } else if (object.type == kContents) {
            out.contents.emplace_back(r, FoundSection{0, read_many(p, p.link(r, 40), p.u32(r, 48), 24, 8, 0)});
        } else if (object.type == kRecipe || object.type == kColor) {
            out.kinds.emplace(r, object.type);
        }
    }
    return out;
}

/// Which folders are of emotes and which of the homestead.
struct Folders {
    std::unordered_set<uint32_t> emotes, homestead;
};
Folders read_folders(const std::vector<uint8_t>& root) {
    Folders out;
    const auto meta = cs::parse_content_metadata(root);
    if (!meta || !meta->namespaces) return out;
    const cs::ContentObjectIndex index(*meta->namespaces, "");
    for (uint32_t i = 0; i < meta->namespaces->size(); ++i) {
        const std::string_view folder = index.folder(i);
        if (folder.starts_with(kEmoteFolder)) out.emotes.insert(i);
        if (folder.starts_with(kHomesteadFolder)) out.homestead.insert(i);
    }
    return out;
}

/// Makes the lists of what every pack has.
class Joiner {
public:
    Joiner(const std::vector<Part>& parts, Folders folders) : parts_(parts), folders_(std::move(folders)) {
        for (const Part& p : parts_) {
            for (const auto& [at, s] : p.contents) contents_.emplace(at, &s);
            for (const auto& [at, s] : p.stories) stories_.emplace(at, &s);
            kinds_.insert(p.kinds.begin(), p.kinds.end());
            for (const FoundThing& t : p.things) {
                found_.emplace(t.at, &t);
                for (const Ref item : t.items)
                    if (item != kNoRef) named_by_.emplace(item, &t);
            }
        }
    }

    GemStore join() {
        std::vector<const FoundOffer*> all;
        for (const Part& p : parts_)
            for (const FoundOffer& f : p.offers) all.push_back(&f);
        out_.entries = all.size();
        // One that both shops have shows the words of the first.
        std::ranges::stable_sort(all, {}, [](const FoundOffer* f) { return f->other_shop; });
        for (const FoundOffer* f : all)
            if (f->o.kind != Offer::Kind::Package) add(*f);
        for (const FoundOffer* f : all)   // once their parts are there
            if (f->o.kind == Offer::Kind::Package) add_package(*f);
        sort();
        for (uint32_t i = 0; i < out_.offers.size(); ++i) {
            for (const Many& m : out_.offers[i].parts) {
                std::vector<uint32_t>& in = out_.offers[m.at].packages;
                if (in.empty() || in.back() != i) in.push_back(i);
            }
            if (const uint32_t t = out_.offers[i].thing; t != kNone) out_.things[t].offer = i;
        }
        return std::move(out_);
    }

private:
    const std::vector<Part>& parts_;
    Folders folders_;
    std::unordered_map<Ref, const FoundThing*> found_;
    std::unordered_map<Ref, const FoundThing*> named_by_;   ///< by item: the mini or novelty that names it
    std::unordered_map<Ref, const FoundSection*> contents_;
    std::unordered_map<Ref, const FoundStory*> stories_;
    std::unordered_map<Ref, uint32_t> kinds_;
    std::unordered_map<Ref, uint32_t> thing_at_;
    std::unordered_map<Ref, std::optional<Group>> group_at_;
    std::map<std::pair<Offer::Kind, Ref>, uint32_t> offer_at_;
    std::map<std::vector<std::pair<uint32_t, uint32_t>>, uint32_t> package_at_;   ///< by what is in it
    std::map<Guid, uint32_t> by_guid_;
    GemStore out_;

    const FoundThing* found(Ref r) const {
        const auto it = r == kNoRef ? found_.end() : found_.find(r);
        return it == found_.end() ? nullptr : it->second;
    }
    /// What an item unlocks or looks like.
    const FoundThing* opened(const FoundThing& item) const {
        for (const Ref r : item.opens)
            if (const FoundThing* t = found(r); t && t->t.kind != Thing::Kind::Item) return t;
        const auto it = named_by_.find(item.at);
        return it == named_by_.end() ? nullptr : it->second;
    }
    /// The lists of a box; one without lists of its own can have a table.
    std::vector<FoundSection> inside(const FoundThing& item) const {
        if (!item.inside.empty()) return item.inside;
        const auto it = item.contents == kNoRef ? contents_.end() : contents_.find(item.contents);
        if (it == contents_.end() || it->second->things.empty()) return {};
        return {*it->second};
    }

    /// The thing at a place, put into the list the first time it is met, with all that is in it.
    uint32_t thing(Ref r) {
        const FoundThing* f = found(r);
        if (!f) return kNone;
        const auto [place, fresh] = thing_at_.emplace(r, static_cast<uint32_t>(out_.things.size()));
        const uint32_t at = place->second;
        if (!fresh) return at;
        out_.things.push_back(f->t);
        if (f->t.kind != Thing::Kind::Item) return at;
        const FoundThing* opens = opened(*f);
        const uint32_t to = opens ? thing(opens->at) : kNone;
        std::vector<Section> in;
        for (const FoundSection& s : inside(*f)) {
            Section made{s.title_text, {}};
            for (const FoundMany& m : s.things)
                if (const uint32_t t = thing(m.to); t != kNone) made.things.push_back({t, m.count});
            if (!made.things.empty()) in.push_back(std::move(made));
        }
        Thing& t = out_.things[at];   // only now: the list grew meanwhile
        t.opens = to;
        t.some = t.some || (f->inside.empty() && !in.empty());
        t.inside = std::move(in);
        if (to != kNone) {   // a mini has no name of its own, a finisher no picture
            if (!out_.things[to].name_text) out_.things[to].name_text = t.name_text;
            if (!out_.things[to].icon) out_.things[to].icon = t.icon;
        }
        return at;
    }

    static std::optional<Group> group_of_target(const Thing& t) {
        switch (t.kind) {
        case Thing::Kind::Item: break;
        case Thing::Kind::Skin:
            switch (t.skin_type) {
            case kArmor: return Group::Armor;
            case kBack: return Group::Backs;
            case kGathering: return Group::Tools;
            case kWeapon: return Group::Weapons;
            default: break;
            }
            break;
        case Thing::Kind::MountSkin: return Group::Mounts;
        case Thing::Kind::Glider: return Group::Gliders;
        case Thing::Kind::Outfit: return Group::Outfits;
        case Thing::Kind::Mini: return Group::Minis;
        case Thing::Kind::Novelty: return Group::Toys;
        case Thing::Kind::Finisher: return Group::Finishers;
        case Thing::Kind::MailCarrier: return Group::MailCarriers;
        case Thing::Kind::JadeBotSkin:
        case Thing::Kind::Doorway: return Group::JadeAndDoorways;
        }
        return std::nullopt;
    }
    std::optional<Group> group_of_item(const FoundThing& f) const {
        if (f.type == kGathering) return Group::Tools;
        if (f.type == kMiniItem) return Group::Minis;
        if (const FoundThing* t = opened(f))
            if (const auto g = group_of_target(t->t)) return g;
        if (f.type == kConsumable) {
            if (f.use == kMountLicence) return Group::Mounts;
            for (const Ref r : f.opens)
                if (const auto it = r == kNoRef ? kinds_.end() : kinds_.find(r); it != kinds_.end()) return it->second == kRecipe ? Group::Home : Group::Dyes;
            if (f.have_text == kHomeUnlockedText) return Group::Home;
        }
        if (folders_.emotes.contains(f.folder)) return Group::Emotes;
        if (folders_.homestead.contains(f.folder)) return Group::Home;
        switch (f.type) {
        case kArmor: return Group::Armor;
        case kBack: return Group::Backs;
        case kWeapon: return Group::Weapons;
        default: return std::nullopt;
        }
    }
    /// A box is of the group that more than half of its things are of.
    std::optional<Group> group(Ref r) {
        const FoundThing* f = found(r);
        if (!f) return std::nullopt;
        if (f->t.kind != Thing::Kind::Item) return group_of_target(f->t);
        if (const auto it = group_at_.find(r); it != group_at_.end()) return it->second;
        group_at_[r] = std::nullopt;   // a box in itself ends here
        std::optional<Group> g = group_of_item(*f);
        if (!g && f->type == kContainer) {
            std::map<std::optional<Group>, size_t> n;
            size_t all = 0;
            for (const FoundSection& s : inside(*f))
                for (const FoundMany& m : s.things) ++n[group(m.to)], ++all;
            for (const auto& [of, many] : n)
                if (of && many * 2 > all) g = of;
        }
        group_at_[r] = g;
        return g;
    }
    static Group group_of_section(uint32_t section) {
        switch (section) {
        case kStyle: return Group::OtherLooks;
        case kServices: return Group::Services;
        case kUpgrades: return Group::Upgrades;
        case kBoosts: return Group::Boosts;
        case kToys: return Group::Toys;
        default: return Group::Supplies;
        }
    }

    void add(const FoundOffer& f) {
        Offer o = f.o;
        o.shops = f.other_shop ? kOtherShop : kMainShop;
        Ref key = f.of;
        switch (o.kind) {
        case Offer::Kind::Item: {
            const FoundThing* item = found(f.of);
            if (!item || item->t.kind != Thing::Kind::Item) return;
            if (offer_at_.contains({o.kind, key})) break;
            o.thing = thing(f.of);
            o.id = item->t.id, o.icon = item->t.icon;
            o.group = group(f.of).value_or(group_of_section(f.section));
            break;
        }
        case Offer::Kind::Story: {
            const auto story = stories_.find(f.of);
            if (story == stories_.end()) return;
            o.id = story->second->id, o.name_text = story->second->name_text, o.about_text = story->second->about_text;
            o.group = Group::Stories;
            break;
        }
        default:
            key = f.at;   // nothing says which are the same
            o.group = Group::Upgrades;
            break;
        }
        const auto [place, fresh] = offer_at_.emplace(std::pair{o.kind, key}, static_cast<uint32_t>(out_.offers.size()));
        by_guid_.emplace(f.guid, place->second);
        put(std::move(o), place->second, fresh);
    }
    void add_package(const FoundOffer& f) {
        Offer o = f.o;
        o.group = Group::Packages;
        o.shops = f.other_shop ? kOtherShop : kMainShop;
        std::vector<std::pair<uint32_t, uint32_t>> key;
        for (const auto& [guid, count] : f.parts)
            if (const auto it = by_guid_.find(guid); it != by_guid_.end()) {
                o.parts.push_back({it->second, count});
                key.emplace_back(it->second, count);
                if (!o.icon) o.icon = out_.offers[it->second].icon;
            }
        std::ranges::sort(key);
        const auto here = static_cast<uint32_t>(out_.offers.size());
        if (key.empty()) key.emplace_back(kNone, here);   // nothing to know it by
        const auto [place, fresh] = package_at_.emplace(std::move(key), here);
        put(std::move(o), place->second, fresh);
    }
    /// A new offer, or what another entry adds to one that is there.
    void put(Offer o, uint32_t at, bool fresh) {
        if (fresh) return out_.offers.push_back(std::move(o));
        Offer& have = out_.offers[at];
        have.shops |= o.shops;
        for (const auto text : {&Offer::headline_text, &Offer::about_text, &Offer::needs_text})
            if (!(have.*text)) have.*text = o.*text;
    }
    void sort() {
        std::vector<uint32_t> order(out_.offers.size()), now(out_.offers.size());
        for (uint32_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::sort(order, {}, [&](uint32_t i) {
            const Offer& o = out_.offers[i];
            return std::tuple{o.kind, o.id, o.place.pack_file_id, o.place.offset};
        });
        std::vector<Offer> sorted;
        sorted.reserve(order.size());
        for (uint32_t i = 0; i < order.size(); ++i) {
            now[order[i]] = i;
            sorted.push_back(std::move(out_.offers[order[i]]));
        }
        for (Offer& o : sorted)
            for (Many& m : o.parts) m.at = now[m.at];
        out_.offers = std::move(sorted);
    }
};

/// Every item an offer is or has in it, a box's things after it; each once.
std::vector<uint32_t> items_of(const GemStore& all, const Offer& offer) {
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> seen;
    const auto walk = [&](const auto& self, uint32_t t) -> void {
        if (t == kNone || !seen.insert(t).second) return;
        out.push_back(t);
        for (const Section& s : all.things[t].inside)
            for (const Many& m : s.things) self(self, m.at);
    };
    walk(walk, offer.thing);
    for (const Many& m : offer.parts) walk(walk, all.offers[m.at].thing);
    return out;
}

struct GroupWords {
    const char* name;
    const char* key;
};
constexpr std::array<GroupWords, kGroups> kGroupWords = {{
    {"Outfits", "outfits"}, {"Armor skins", "armor"}, {"Backpacks and capes", "back"}, {"Weapon skins", "weapons"}, {"Other looks", "looks"},
    {"Gliders", "gliders"}, {"Mounts and skiffs", "mounts"}, {"Minis", "minis"}, {"Toys, chairs and music", "toys"}, {"Emotes", "emotes"},
    {"Gathering tools", "tools"}, {"Finishers", "finishers"}, {"Mail carriers", "mail"}, {"Jade bots and doorways", "jade"}, {"Dyes", "dyes"},
    {"Home and homestead", "home"}, {"Boosters", "boosts"}, {"Services and passes", "services"}, {"Account upgrades", "upgrades"},
    {"Supplies and boxes", "supplies"}, {"Story episodes", "stories"}, {"Packages", "packages"},
}};

} // namespace

const char* group_name(Group group) { return kGroupWords[static_cast<size_t>(group)].name; }
const char* group_key(Group group) { return kGroupWords[static_cast<size_t>(group)].key; }

const char* thing_word(Thing::Kind kind) {
    static constexpr const char* k[] = {"Item", "Skin", "Mount skin", "Glider", "Outfit", "Mini", "Novelty", "Finisher", "Mail carrier", "Jade bot skin", "Doorway"};
    return k[static_cast<size_t>(kind)];
}

uint32_t content_type(Thing::Kind kind) {
    static constexpr uint32_t k[] = {kItem, kSkin, kMountSkin, kGlider, kOutfit, kMini, kNovelty, kFinisher, kMailCarrier, kJadeBotSkin, kDoorway};
    return k[static_cast<size_t>(kind)];
}

std::string Thing::link() const {
    switch (kind) {
    case Kind::Item: return chat::encode_id(chat::kItemLink, id);
    case Kind::Skin: return chat::encode_id(chat::kSkinLink, id);
    case Kind::Outfit: return chat::encode_id(chat::kOutfitLink, id);
    default: return {};
    }
}

uint32_t GemStore::find_item(uint32_t item) const {
    const auto end = std::ranges::find_if(offers, [](const Offer& o) { return o.kind != Offer::Kind::Item; });
    const auto it = std::lower_bound(offers.begin(), end, item, [](const Offer& o, uint32_t id) { return o.id < id; });
    return it != end && it->id == item ? static_cast<uint32_t>(it - offers.begin()) : kNone;
}

std::vector<uint32_t> GemStore::worn_skins(const Offer& offer) const {
    constexpr uint32_t kBackSlot = UINT32_MAX;
    std::vector<uint32_t> out;
    std::unordered_set<uint32_t> slots;
    uint32_t weight = 0;
    for (const uint32_t i : items_of(*this, offer)) {
        const uint32_t to = things[i].opens;
        if (to == kNone || things[to].kind != Thing::Kind::Skin) continue;
        const Thing& s = things[to];
        if (s.skin_type != kArmor && s.skin_type != kBack) continue;
        if (s.skin_type == kArmor && s.armor_weight) {   // 0: for all three
            if (!weight) weight = s.armor_weight;
            if (weight != s.armor_weight) continue;
        }
        if (slots.insert(s.skin_type == kBack ? kBackSlot : s.armor_slot).second) out.push_back(to);
    }
    return out;
}

uint32_t GemStore::outfit(const Offer& offer) const {
    for (const uint32_t i : items_of(*this, offer))
        if (const uint32_t to = things[i].opens; to != kNone && things[to].kind == Thing::Kind::Outfit) return to;
    return kNone;
}

GemStore load_gem_store(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    const auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    GemStore out;
    if (got.stopped || !got.error.empty()) {
        out.stopped = got.stopped, out.error = got.error;
        return out;
    }
    out = Joiner(got.parts, read_folders(read_pack(cs::CONTENT_ROOT_FILE_ID))).join();
    if (out.offers.empty()) out.error = "This archive has no Gem Store.";
    return out;
}

bool is_placeholder(const std::string& text) { return text.starts_with("[["); }

Names name_gem_store(const GemStore& all, const cmap::TextSource& texts, const std::function<std::string(uint32_t, uint32_t)>& known,
                     const std::function<bool()>& stop) {
    Names out;
    out.offers.resize(all.offers.size()), out.things.resize(all.things.size());
    // The texts by number, so each text file is read once.
    std::vector<std::pair<uint32_t, Name*>> asks;
    const auto want = [&](Name& n, uint32_t text) {
        if (!n.text.empty()) n.from = Name::From::Known;
        else if (text) asks.emplace_back(text, &n);
    };
    for (size_t i = 0; i < all.things.size(); ++i) {
        if (known) out.things[i].text = known(content_type(all.things[i].kind), all.things[i].id);
        want(out.things[i], all.things[i].name_text);
    }
    for (size_t i = 0; i < all.offers.size(); ++i)
        if (all.offers[i].thing == kNone) want(out.offers[i], all.offers[i].name_text);
    std::ranges::sort(asks, {}, &std::pair<uint32_t, Name*>::first);
    cmap::GameTexts reader(texts);
    for (const auto& [text, name] : asks) {
        if (stop && stop()) return {};
        const cmap::GameText t = reader.read(text);
        if (t.locked) {
            name->locked = text;
            continue;
        }
        if (is_placeholder(t.text)) continue;
        name->text = t.text.substr(0, t.text.find('\n'));
        if (!name->text.empty()) name->from = Name::From::Own;
    }
    for (size_t i = 0; i < all.offers.size(); ++i)
        if (all.offers[i].thing != kNone) out.offers[i] = out.things[all.offers[i].thing];
    return out;
}

} // namespace castlemist::gems
