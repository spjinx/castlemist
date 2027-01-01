/// @file
/// @brief Crafting recipes out of the content packs (castlemist/format/recipes.h).
///
/// The offsets were found in the archive of 2026-12-30. Every recipe that the web API has (13,217)
/// reads the same as its answer.

#include "castlemist/format/recipes.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_fields.h"
#include "content_pack_view.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <set>
#include <unordered_map>

namespace castlemist::recipes {
namespace {

namespace cs = castlemist::cschema;
using cs::kNoRef;
using cs::Ref;
using cs::Pack;

enum Type : uint32_t { kRecipe = 12, kCurrency = 14, kUpgrade = 27, kDecoration = 30, kItem = 35, kProgress = 53, kSkin = 66, kAccess = 152 };
constexpr std::array<uint32_t, 4> kTypes = {kItem, kCurrency, kUpgrade, kDecoration};

constexpr uint64_t kMostNeeded = 1'000'000'000'000'000;   // made-up data can ask for more than a number holds

uint64_t times(uint64_t a, uint64_t b) { return a && b > kMostNeeded / a ? kMostNeeded : std::min(a * b, kMostNeeded); }
uint64_t plus(uint64_t a, uint64_t b) { return std::min(a + b, kMostNeeded); }
/// How often a recipe that makes @p by at a time has to be made for @p count.
uint64_t rounds(uint64_t count, uint64_t by) { return by > 1 ? count / by + (count % by != 0) : count; }

/// An object that a recipe can name.
struct Named {
    Ref at = 0;
    Thing thing;
    Ref skin = kNoRef;           ///< an item's; its picture when the item has none
    std::vector<Ref> teaches;    ///< an item: the recipes it unlocks
};
struct Plain {                   ///< a skin's icon, the number of a progress step or an expansion
    Ref at = 0;
    uint32_t value = 0;
};
struct FoundPart {
    Ref what = kNoRef;
    uint64_t count = 0;
};
struct Found {
    Recipe recipe;
    Ref at = 0;
    Ref item = kNoRef, upgrade = kNoRef, decoration = kNoRef, progress = kNoRef, access = kNoRef, sheet = kNoRef;
    std::vector<FoundPart> parts;
};
struct Part {
    std::vector<Found> found;
    std::vector<Named> named;
    std::vector<Plain> plain;
};

Found read_recipe(const Pack& p, uint32_t row, uint32_t pack_file) {
    Found f;
    f.at = p.ref(row);
    Recipe& r = f.recipe;
    r.place = {pack_file, p.rows()[row].offset};
    r.id = p.u32(row, 40);
    const uint32_t bits = p.u32(row, 44);
    r.crafts = static_cast<uint16_t>(bits & ((1u << kCrafts) - 1));
    r.by_itself = bits >> 10 & 1;
    r.from_item = bits >> 11 & 1;
    r.makes.count = p.u32(row, 72);
    r.rating = p.u32(row, 76);
    r.text = p.u32(row, 80);
    r.ms = p.u32(row, 84);
    r.sort = p.u32(row, 88);
    f.item = p.link(row, 64);
    f.progress = p.link(row, 96);
    f.upgrade = p.link(row, 104);
    f.sheet = p.link(row, 136);
    f.access = p.link(row, 144);
    f.decoration = p.link(row, 168);
    // An ingredient is 24 bytes: how many, what (0 an item, 1 a currency), and a link for either.
    if (const auto start = p.list_start(row, 48); start && p.u32(row, 56) <= cs::kMaxList)
        for (uint32_t i = 0; i < p.u32(row, 56); ++i) {
            const auto [holder, first] = *start;
            const uint32_t at = first + 24 * i;
            const Ref what = p.link(holder, at + (p.u32(holder, at + 4) == 1 ? 16 : 8));
            if (what != kNoRef) f.parts.push_back({what, p.u32(holder, at)});
        }
    // Guild upgrades that go in: 16 bytes, how many and a link.
    if (const auto start = p.list_start(row, 120); start && p.u32(row, 128) <= cs::kMaxList)
        for (uint32_t i = 0; i < p.u32(row, 128); ++i)
            if (const Ref what = p.link(start->first, start->second + 16 * i + 8); what != kNoRef)
                f.parts.push_back({what, p.u32(start->first, start->second + 16 * i)});
    return f;
}

Named read_named(const Pack& p, uint32_t row, Kind kind, uint32_t pack_file) {
    Named n;
    n.at = p.ref(row);
    Thing& t = n.thing;
    t.key = {kind, p.u32(row, 40)};
    t.place = {pack_file, p.rows()[row].offset};
    switch (kind) {
    case Kind::Item:
        t.text = p.u32(row, 128), t.about = p.u32(row, 132);
        t.icon = p.file(row, 64);
        t.type = static_cast<uint8_t>(std::min(p.u32(row, 44), 0xffu));
        t.rarity = static_cast<uint8_t>(std::min(p.u32(row, 96), 0xffu));
        t.level = static_cast<uint8_t>(std::min(p.u32(row, 116), 0xffu));
        n.skin = p.link(row, 176);
        // What it unlocks: one, and a list of more. Which of them are recipes shows later.
        if (p.u32(row, 252) == 2) {
            n.teaches = p.list(row, 272, 280, 8);
            if (const Ref first = p.link(row, 264); first != kNoRef) n.teaches.insert(n.teaches.begin(), first);
        }
        break;
    case Kind::Currency:
        t.text = p.u32(row, 64), t.about = p.u32(row, 68);
        t.icon = p.file(row, 72);
        break;
    case Kind::GuildUpgrade:
        t.text = p.u32(row, 48), t.about = p.u32(row, 52);
        t.icon = p.file(row, 64);
        break;
    case Kind::Decoration:
        t.text = p.u32(row, 144), t.about = p.u32(row, 148);
        t.icon = p.file(row, 152);   // +64 is its model
        break;
    }
    return n;
}

Part read_part(const Pack& p, uint32_t number) {
    Part out;
    const uint32_t file = cs::CONTENT_ROOT_FILE_ID + number;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        switch (p.rows()[row].type) {
        case kRecipe: out.found.push_back(read_recipe(p, row, file)); break;
        case kItem: out.named.push_back(read_named(p, row, Kind::Item, file)); break;
        case kCurrency: out.named.push_back(read_named(p, row, Kind::Currency, file)); break;
        case kUpgrade: out.named.push_back(read_named(p, row, Kind::GuildUpgrade, file)); break;
        case kDecoration: out.named.push_back(read_named(p, row, Kind::Decoration, file)); break;
        case kSkin: out.plain.push_back({p.ref(row), p.file(row, 88)}); break;   // +48 is its model
        case kProgress:
        case kAccess: out.plain.push_back({p.ref(row), p.u32(row, 40)}); break;
        default: break;
        }
    }
    return out;
}

template <class T>
std::vector<T> gather(std::vector<Part>& parts, std::vector<T> Part::*which) {
    std::vector<T> out;
    size_t n = 0;
    for (const Part& p : parts) n += (p.*which).size();
    out.reserve(n);
    for (Part& p : parts) {
        std::ranges::move(p.*which, std::back_inserter(out));
        (p.*which) = {};
    }
    std::ranges::sort(out, {}, &T::at);
    return out;
}

template <class T>
const T* at(const std::vector<T>& sorted, Ref r) {
    const auto it = std::ranges::lower_bound(sorted, r, {}, &T::at);
    return it != sorted.end() && it->at == r ? &*it : nullptr;
}

} // namespace

struct RecipesBuilder {
    static void join(Recipes& out, std::vector<Part>& parts) {
        const std::vector<Named> named = gather(parts, &Part::named);
        const std::vector<Plain> plain = gather(parts, &Part::plain);
        std::vector<Found> found = gather(parts, &Part::found);

        std::unordered_map<Ref, std::set<uint32_t>> sheets;   // by recipe
        for (const Named& n : named)
            for (const Ref r : n.teaches) sheets[r].insert(n.thing.key.id);

        std::map<Key, const Named*> used;
        const auto use = [&](Ref r) -> const Named* {
            const Named* n = r == kNoRef ? nullptr : at(named, r);
            if (n) used.emplace(n->thing.key, n);
            return n;
        };
        const auto number = [&](Ref r) {
            const Plain* p = r == kNoRef ? nullptr : at(plain, r);
            return p ? p->value : 0;
        };
        for (Found& f : found) {
            Recipe& r = f.recipe;
            if (const Named* item = use(f.item)) r.item = item->thing.key.id, r.makes.what = item->thing.key;
            if (const Named* decoration = use(f.decoration)) r.makes.what = decoration->thing.key;
            if (const Named* upgrade = use(f.upgrade)) r.upgrade = upgrade->thing.key.id;
            r.progress = number(f.progress);
            r.expansion = static_cast<uint8_t>(std::min(number(f.access), 0xffu));
            for (const FoundPart& p : f.parts)
                if (const Named* n = use(p.what)) r.parts.push_back({n->thing.key, p.count});
            if (const auto it = sheets.find(f.at); it != sheets.end()) r.sheets.assign(it->second.begin(), it->second.end());
            if (const Named* sheet = f.sheet == kNoRef ? nullptr : at(named, f.sheet)) {   // the one it names itself comes first
                std::erase(r.sheets, sheet->thing.key.id);
                r.sheets.insert(r.sheets.begin(), sheet->thing.key.id);
            }
            out.list_.push_back(std::move(r));
        }
        std::ranges::sort(out.list_, {}, &Recipe::id);

        // The sheets are shown by name too.
        std::unordered_map<uint32_t, const Named*> items;
        for (const Named& n : named)
            if (n.thing.key.kind == Kind::Item) items.emplace(n.thing.key.id, &n);
        for (const Recipe& r : out.list_)
            for (const uint32_t s : r.sheets)
                if (const auto it = items.find(s); it != items.end()) used.emplace(it->second->thing.key, it->second);
        out.things_.reserve(used.size());
        for (const auto& [key, n] : used) {
            out.things_.push_back(n->thing);
            if (!n->thing.icon && n->skin != kNoRef) out.things_.back().icon = number(n->skin);
        }
        // An item without a name text is called what its recipe is called.
        for (const Recipe& r : out.list_) {
            const auto it = std::ranges::lower_bound(out.things_, r.makes.what, {}, &Thing::key);
            if (r.text && it != out.things_.end() && it->key == r.makes.what && !it->text) it->text = r.text;
        }

        for (uint32_t i = 0; i < out.list_.size(); ++i) {
            const Recipe& r = out.list_[i];
            if (r.makes.what.id) out.making_.emplace_back(r.makes.what, i);
            if (r.upgrade) out.making_.emplace_back(Key{Kind::GuildUpgrade, r.upgrade}, i);
            for (const Amount& p : r.parts) out.using_.emplace_back(p.what, i);
        }
        for (Recipes::Pairs* pairs : {&out.making_, &out.using_}) {
            std::ranges::sort(*pairs);
            pairs->erase(std::ranges::unique(*pairs).begin(), pairs->end());
        }
    }
};

namespace {

std::vector<uint32_t> of_key(const std::vector<std::pair<Key, uint32_t>>& pairs, Key key) {
    std::vector<uint32_t> out;
    for (auto it = std::ranges::lower_bound(pairs, std::pair{key, 0u}); it != pairs.end() && it->first == key; ++it) out.push_back(it->second);
    return out;
}

} // namespace

uint32_t content_type(Kind kind) { return kTypes[static_cast<size_t>(kind)]; }

const char* kind_word(Kind kind) {
    static constexpr const char* k[] = {"Item", "Currency", "Guild upgrade", "Decoration"};
    return k[static_cast<size_t>(kind)];
}

std::string craft_name(size_t craft) {
    return craft < kCrafts ? cs::field_word(cs::FieldWords::Discipline, static_cast<uint32_t>(craft)) : std::string();
}

std::string expansion_name(uint32_t expansion) {
    static constexpr const char* k[] = {"", "Path of Fire", "End of Dragons", "Secrets of the Obscure", "Janthir Wilds", "Visions of Eternity"};
    return expansion < std::size(k) ? k[expansion] : "expansion " + std::to_string(expansion);
}

std::string crafts_text(const Recipe& recipe) {
    std::string out;
    for (size_t i = 0; i < kCrafts; ++i)
        if (recipe.crafts >> i & 1) out += (out.empty() ? "" : ", ") + craft_name(i);
    return out.empty() ? "No craft named" : out;
}

std::string learned_text(const Recipe& recipe, const std::function<std::string(Key)>& name) {
    std::string sheets;
    constexpr size_t kMost = 3;
    for (size_t i = 0; i < std::min(recipe.sheets.size(), kMost); ++i) sheets += (i ? ", " : "") + name({Kind::Item, recipe.sheets[i]});
    if (recipe.sheets.size() > kMost) sheets += " and " + std::to_string(recipe.sheets.size() - kMost) + " more";
    if (recipe.by_itself) return sheets.empty() ? "Learned by itself" : "Learned by itself, or from an item: " + sheets;
    if (recipe.from_item) return sheets.empty() ? "Learned from an item, but the game's data does not say which" : "Learned from an item: " + sheets;
    if (!recipe.crafts || recipe.parts.empty()) return "The game's data does not say how it is learned";
    return sheets.empty() ? "Found by trying things out" : "Found by trying things out, or from an item: " + sheets;
}

std::string needs_text(const Recipe& recipe) {
    std::string out;
    if (recipe.expansion) out = "Needs " + expansion_name(recipe.expansion);
    if (recipe.progress) out += (out.empty() ? "Needs" : ", and") + std::string(" a step in the game done first (progress ") + std::to_string(recipe.progress) + ")";
    return out;
}

const char* sort_name(uint32_t sort) {
    // The web API's "type" of the recipes with each number. It has none of 54 to 60: decorations for a homestead.
    static constexpr const char* k[] = {
        "Amulet",     "Back item",  "Bag",         "Boots",      "Bulk",       "Coat",        "Component", "Consumable", "Dessert",   "Dye",
        "Earring",    "Feast",      "",            "Gloves",     "Helm",       "Cooking ingredient", "Inscription", "Insignia", "", "Legendary component",
        "Leggings",   "Meal",       "Potion",      "Refinement", "Refinement (ectoplasm)", "Refinement (obsidian)", "Ring", "Seasoning", "Shoulders", "Snack",
        "Soup",       "Upgrade",    "Axe",         "Longbow",    "Short bow",  "Dagger",      "Focus",    "Greatsword", "Hammer",    "Spear",
        "Mace",       "Pistol",     "Rifle",       "Scepter",    "Shield",     "Harpoon gun", "Staff",    "Sword",      "Torch",     "Trident",
        "Warhorn",    "Guild consumable", "Guild decoration", "Guild item (WvW)", "Decoration", "Decoration", "Decoration", "Decoration", "Decoration", "Decoration",
        "Decoration"};
    return sort < std::size(k) ? k[sort] : "";
}

std::string Recipe::link() const { return chat::encode_id(0x09, id); }

int Recipes::find(uint32_t recipe) const {
    const auto it = std::ranges::lower_bound(list_, recipe, {}, &Recipe::id);
    return it != list_.end() && it->id == recipe ? static_cast<int>(it - list_.begin()) : -1;
}

const Thing* Recipes::thing(Key key) const {
    const auto it = std::ranges::lower_bound(things_, key, {}, &Thing::key);
    return it != things_.end() && it->key == key ? &*it : nullptr;
}

std::vector<uint32_t> Recipes::making(Key key) const { return of_key(making_, key); }
std::vector<uint32_t> Recipes::using_it(Key key) const { return of_key(using_, key); }

bool Recipes::is_made(Key key) const {
    const auto it = std::ranges::lower_bound(making_, std::pair{key, 0u});
    return it != making_.end() && it->first == key;
}

Recipes load_recipes(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    Recipes out;
    cs::PackParts<Part> got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    if (got.stopped || !got.error.empty()) {
        out.stopped = got.stopped;
        out.error = got.error;
        return out;
    }
    RecipesBuilder::join(out, got.parts);
    if (out.list().empty()) out.error = "This archive has no recipes.";
    return out;
}

std::vector<collect::Name> name_things(const std::vector<Thing>& things, const cmap::TextSource& texts,
                                       const std::function<std::string(uint32_t, uint32_t)>& known, const std::function<bool()>& stop) {
    using From = collect::Name::From;
    std::vector<collect::Name> out(things.size());
    std::vector<std::pair<uint32_t, size_t>> asks;   // by text, so each text file is read once
    for (size_t i = 0; i < things.size(); ++i) {
        if (known) out[i].text = known(content_type(things[i].key.kind), things[i].key.id);
        if (!out[i].text.empty()) out[i].from = From::Known;
        else if (things[i].text) asks.emplace_back(things[i].text, i);
    }
    std::ranges::sort(asks);
    cmap::GameTexts reader(texts);
    for (const auto& [text, i] : asks) {
        if (stop && stop()) return {};
        const cmap::GameText t = reader.read(text);
        if (t.locked) {
            out[i].locked = text;
            continue;
        }
        out[i].text = t.text.substr(0, t.text.find('\n'));
        if (!out[i].text.empty()) out[i].from = From::Own;
    }
    return out;
}

// ---------------------------------------------------------------- the tree --

int recipe_for(const Recipes& recipes, Key key, const Choices& choices) {
    const std::vector<uint32_t> all = recipes.making(key);
    if (const auto it = choices.find(key); it != choices.end() && it->second < all.size()) return static_cast<int>(all[it->second]);
    for (const uint32_t r : all)
        if (!recipes.list()[r].parts.empty()) return static_cast<int>(r);
    return -1;
}

Tree::Tree(const Recipes& recipes, uint32_t recipe, const Choices& choices) : recipes_(&recipes), choices_(choices) {
    if (recipe >= recipes.list().size()) return;
    Row top;
    top.what = recipes.list()[recipe].makes;
    top.recipe = static_cast<int>(recipe);
    rows_.push_back(top);
    insert(0);
}

void Tree::insert(size_t at) {
    Row& up = rows_[at];
    if (up.recipe < 0 || up.open) return;
    up.open = true;
    const Recipe& r = recipes_->list()[static_cast<size_t>(up.recipe)];
    const uint64_t n = up.depth ? rounds(up.what.count, r.makes.count) : 1;
    // What stands above the new rows.
    std::vector<Key> above{up.what.what};
    for (size_t i = at, depth = static_cast<size_t>(up.depth); i-- > 0 && depth > 0;)
        if (static_cast<size_t>(rows_[i].depth) < depth) above.push_back(rows_[i].what.what), depth = static_cast<size_t>(rows_[i].depth);
    std::vector<Row> made;
    for (const Amount& p : r.parts) {
        Row row;
        row.what = {p.what, times(n, p.count)};
        row.depth = up.depth + 1;
        const std::vector<uint32_t> all = recipes_->making(p.what);
        row.recipe = recipe_for(*recipes_, p.what, choices_);
        row.choices = static_cast<uint32_t>(all.size());
        if (row.recipe >= 0) row.choice = static_cast<uint32_t>(std::ranges::find(all, static_cast<uint32_t>(row.recipe)) - all.begin());
        row.circle = std::ranges::find(above, p.what) != above.end();
        made.push_back(row);
    }
    rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(at) + 1, made.begin(), made.end());
}

void Tree::remove(size_t at) {
    rows_[at].open = false;
    size_t end = at + 1;
    while (end < rows_.size() && rows_[end].depth > rows_[at].depth) ++end;
    rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(at) + 1, rows_.begin() + static_cast<std::ptrdiff_t>(end));
}

void Tree::toggle(size_t row) {
    if (row >= rows_.size() || !rows_[row].can_open()) return;
    rows_[row].open ? remove(row) : insert(row);
}

bool Tree::open_all() {
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!rows_[i].can_open() || rows_[i].open) continue;
        if (rows_.size() >= kMostRows) return false;
        insert(i);
    }
    return true;
}

void Tree::close_all() {
    for (size_t i = 1; i < rows_.size(); ++i)
        if (rows_[i].open) remove(i);
}

RawMaterials raw_materials(const Recipes& recipes, uint32_t recipe, const Choices& choices) {
    RawMaterials out;
    if (recipe >= recipes.list().size()) return out;

    // Every thing that is made, after all it goes into. What stands above itself is not made again.
    struct Step {
        Key key;
        int recipe = -1;
        size_t next = 0;   ///< its part to look at
    };
    enum class Seen : uint8_t { Above, Done };
    std::map<Key, Seen> seen;
    std::set<std::pair<Key, Key>> circles;
    std::vector<std::pair<Key, int>> order;
    std::vector<Step> stack{{recipes.list()[recipe].makes.what, static_cast<int>(recipe)}};
    seen[stack.back().key] = Seen::Above;
    while (!stack.empty()) {
        Step& s = stack.back();
        if (s.recipe < 0 || s.next == recipes.list()[static_cast<size_t>(s.recipe)].parts.size()) {
            seen[s.key] = Seen::Done;
            order.emplace_back(s.key, s.recipe);
            stack.pop_back();
            continue;
        }
        const Key part = recipes.list()[static_cast<size_t>(s.recipe)].parts[s.next++].what;
        if (const auto it = seen.find(part); it != seen.end()) {
            if (it->second == Seen::Above) circles.emplace(s.key, part);
            continue;
        }
        seen[part] = Seen::Above;
        stack.push_back({part, recipe_for(recipes, part, choices)});   // s is gone
    }
    std::ranges::reverse(order);

    std::map<Key, uint64_t> needed, raw;
    for (size_t i = 0; i < order.size(); ++i) {
        const auto [key, made_with] = order[i];
        if (made_with < 0) {
            raw[key] = plus(raw[key], needed[key]);
            continue;
        }
        const Recipe& r = recipes.list()[static_cast<size_t>(made_with)];
        const uint64_t n = i ? rounds(needed[key], r.makes.count) : 1;
        out.steps = plus(out.steps, n);
        out.ms = plus(out.ms, times(n, r.ms));
        for (const Amount& p : r.parts) {
            const bool circle = circles.contains({key, p.what});
            out.circle |= circle;
            uint64_t& to = circle ? raw[p.what] : needed[p.what];
            to = plus(to, times(n, p.count));
        }
    }
    for (const auto& [key, count] : raw) out.list.push_back({key, count});
    return out;
}

} // namespace castlemist::recipes
