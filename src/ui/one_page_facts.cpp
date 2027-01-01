/// @file
/// @brief What the pages of "All about it" are made of, read part by part (castlemist/ui/one_page.h).

#include "castlemist/ui/one_page.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_type_names.h"
#include "castlemist/ui/favorite_things.h"

#include <algorithm>
#include <exception>
#include <iterator>

namespace castlemist::ui::shell {
namespace {

struct KindRow {
    const char* kind;
    uint32_t type;
};
// One row for each content type with a kind of its own.
constexpr KindRow kKinds[] = {
    {favorite::kItem, 35}, {favorite::kSkin, 66}, {favorite::kSkill, 64}, {favorite::kTrait, 77}, {favorite::kNpc, 67},
    {favorite::kAchievement, 0}, {favorite::kTitle, 73}, {favorite::kRecipe, 12}, {favorite::kMapPoint, 52}, {page::kMap, 45},
    {"outfit", 51}, {"mini", 48}, {"mount-skin", 302}, {"glider", 23}, {"novelty", 410},
    {favorite::kQuest, 57}, {favorite::kStory, 68}, {favorite::kTransformation, transform::kType},
    {favorite::kCurrency, 14}, {favorite::kGuildUpgrade, 27}, {favorite::kDecoration, 30},
    {favorite::kMastery, 75}, {favorite::kMasteryPoint, 76}, {favorite::kBook, 131}, {favorite::kDialog, 174},
    {favorite::kJadeBot, 38}, {favorite::kMailCarrier, 44}, {favorite::kMagicDoor, 42}, {favorite::kFinisher, 55},
    {page::kGadget, cschema::kGadgetType},
};
// Other kinds of the same thing.
constexpr std::pair<const char*, const char*> kSame[] = {
    {favorite::kGemItem, favorite::kItem}, {favorite::kMaterial, favorite::kItem}, {favorite::kGemStory, favorite::kStory},
    {favorite::kFishingRod, favorite::kSkin}, {favorite::kGatheringTool, favorite::kSkin}, {favorite::kMusic, character::kFileKind},
};

} // namespace

std::optional<PageThing> page_of(const character::FavoriteThing& t) {
    if (t.kind == character::kFileKind || t.kind == page::kContent) return PageThing{t.kind, t.id};
    for (const auto& [kind, page] : kSame)
        if (t.kind == kind) return PageThing{page, t.id};
    for (const KindRow& r : kKinds)
        if (t.kind == r.kind) return PageThing{t.kind, t.id};
    return std::nullopt;
}

PageThing page_of_content(uint32_t type, uint32_t id) {
    for (const KindRow& r : kKinds)
        if (r.type == type) return {r.kind, favorite_id(id)};
    return {page::kContent, static_cast<int64_t>(uint64_t{type} << 32 | id)};
}

PageObject object_of(const PageThing& t) {
    if (t.kind == page::kContent) return {true, static_cast<uint32_t>(static_cast<uint64_t>(t.id) >> 32), static_cast<uint32_t>(t.id)};
    for (const KindRow& r : kKinds)
        if (t.kind == r.kind) return {true, r.type, favorite_number(t.id)};
    return {};
}

std::string page_word(const PageThing& t) {
    if (t.kind == page::kMap) return "Map";
    if (t.kind == page::kGadget) return "Object";
    if (t.kind == favorite::kNpc) return "Creature";
    if (t.kind == page::kContent) return cschema::content_type_label(object_of(t).type);
    return favorite_kind_word(t.kind);
}

// ----------------------------------------------------------------- web --

std::optional<uint32_t> ObjectWeb::number(const cschema::ContentObjectStore& all, uint32_t object) {
    const std::optional<uint32_t> own = all.data_id(object);
    return own || all.type(object) != cschema::kGadgetType ? own : all.uid(object);
}

uint32_t ObjectWeb::find(uint32_t type, uint32_t id) const {
    const std::pair<uint64_t, uint32_t> want{uint64_t{type} << 32 | id, 0};
    const auto it = std::ranges::lower_bound(by_id_, want);
    return it != by_id_.end() && it->first == want.first ? it->second : kNone;
}

std::span<const uint32_t> ObjectWeb::names(uint32_t o) const {
    if (size_t{o} + 1 >= out_at_.size()) return {};
    return std::span(out_).subspan(out_at_[o], out_at_[o + 1] - out_at_[o]);
}
std::span<const uint32_t> ObjectWeb::named_by(uint32_t o) const {
    if (size_t{o} + 1 >= in_at_.size()) return {};
    return std::span(in_).subspan(in_at_[o], in_at_[o + 1] - in_at_[o]);
}

void ObjectWeb::set_links(std::vector<std::pair<uint32_t, uint32_t>> links) {
    const size_t n = store ? store->size() : 0;
    std::erase_if(links, [n](const auto& l) { return l.first >= n || l.second >= n || l.first == l.second; });
    const auto lay = [n](std::vector<std::pair<uint32_t, uint32_t>>& all, std::vector<uint32_t>& at, std::vector<uint32_t>& to) {
        std::ranges::sort(all);
        all.erase(std::ranges::unique(all).begin(), all.end());
        at.assign(n + 1, 0);
        to.clear();
        to.reserve(all.size());
        for (const auto& [from, target] : all) ++at[from + 1], to.push_back(target);
        for (size_t i = 0; i < n; ++i) at[i + 1] += at[i];
    };
    lay(links, out_at_, out_);
    for (auto& [from, to] : links) std::swap(from, to);
    lay(links, in_at_, in_);
}

void ObjectWeb::index() {
    by_id_.clear();
    for (uint32_t o = 0; store && o < store->size(); ++o)
        if (store->top(o) == kNone)
            if (const auto id = number(*store, o)) by_id_.emplace_back(uint64_t{store->type(o)} << 32 | *id, o);
    std::ranges::sort(by_id_);
}

// --------------------------------------------------------------- parts --

const char* part_word(OnePart part) {
    static constexpr const char* k[] = {"the chat links", "the skills and creatures", "the recipes", "the achievements", "the Gem Store", "the mounts, minis and outfits",
                                        "the tools and jade bots", "the stories", "the transformations", "the map markers", "what names what"};
    static_assert(std::size(k) == kOneParts);
    return k[static_cast<size_t>(part)];
}

std::vector<OnePart> part_order(const PageThing& t) {
    using P = OnePart;
    std::vector<P> first;
    const auto is = [&](std::initializer_list<const char*> kinds) { return std::ranges::any_of(kinds, [&](const char* k) { return t.kind == k; }); };
    if (is({favorite::kItem})) first = {P::Links, P::Recipes, P::Achievements, P::GemStore, P::Packs, P::Web};
    else if (is({favorite::kSkin})) first = {P::Links, P::GemStore, P::Achievements, P::Packs, P::Web};
    else if (is({favorite::kSkill, favorite::kTrait, favorite::kNpc})) first = {P::Packs, P::Links, P::Forms, P::Collectibles, P::Web};
    else if (is({favorite::kAchievement, favorite::kTitle, favorite::kMastery, favorite::kMasteryPoint})) first = {P::Achievements, P::Links};
    else if (is({favorite::kRecipe, favorite::kCurrency, favorite::kGuildUpgrade, favorite::kDecoration})) first = {P::Recipes, P::Links};
    else if (is({favorite::kQuest, favorite::kStory})) first = {P::Stories, P::Links};
    else if (is({page::kMap, favorite::kMapPoint})) first = {P::Markers, P::Links, P::Stories, P::Achievements};
    else if (is({favorite::kTransformation})) first = {P::Forms, P::Links};
    else if (is({"outfit", "mini", "mount-skin", "glider", "novelty"})) first = {P::Collectibles, P::GemStore, P::Achievements, P::Links};
    else if (is({favorite::kJadeBot, favorite::kMailCarrier, favorite::kMagicDoor, favorite::kFinisher})) first = {P::MoreSkins, P::GemStore, P::Links};
    else first = {P::Packs, P::Web, P::Links};   // a file, an object
    for (size_t i = 0; i < kOneParts; ++i)
        if (const auto p = static_cast<P>(i); std::ranges::find(first, p) == first.end()) first.push_back(p);
    return first;
}

namespace {

// A loader's list: kept when it has something, else its reason.
template <class T, class Has>
bool keep(T got, std::shared_ptr<const T>& to, OneFacts& facts, Has has) {
    if (got.stopped) return false;
    if (has(got)) to = std::make_shared<const T>(std::move(got));
    else if (!got.error.empty()) facts.errors.push_back(got.error);
    return true;
}

bool read_packs(const OneSource& from, OneFacts& facts, const std::function<bool()>& stop) {
    cntc::PackSet set = skillfx::read_content_packs(from.read_pack, stop);
    if (stop && stop()) return false;
    if (set.packs.empty()) {
        facts.errors.emplace_back("The game's content packs did not read.");
        return true;
    }
    facts.skills = std::make_shared<const skillfx::SkillBook>(skillfx::read_skill_book(set));
    npc::CreatureBookScan scan;
    const std::vector<uint8_t> root = from.read_pack(cschema::CONTENT_ROOT_FILE_ID);
    for (size_t i = 0; i < set.packs.size(); ++i) scan.add_pack(static_cast<uint32_t>(i), set.packs[i], i ? std::span<const uint8_t>() : std::span(root));
    facts.creatures = std::make_shared<const npc::CreatureBook>(scan.finish());
    for (cntc::Pack& p : set.packs) facts.packs.push_back(std::make_shared<const cntc::Pack>(std::move(p)));
    facts.tips = std::make_shared<tooltip::Tooltips>(facts.packs, 0, from.texts);
    return true;
}

bool read_web(const OneSource& from, OneFacts& facts, const std::function<bool()>& stop) {
    auto web = std::make_shared<ObjectWeb>();
    const cschema::ContentStoreLoad got = cschema::load_content_objects(from.read_pack, {}, stop);
    if (got.stopped) return false;
    if (!got.store) {
        facts.errors.push_back(got.error);
        return true;
    }
    web->store = got.store;
    web->index();
    std::vector<std::pair<uint32_t, uint32_t>> links;
    // Where each object is, with the top object it counts as: the store's own find() goes through a whole pack.
    std::vector<std::pair<uint64_t, uint32_t>> places(got.store->size());
    for (uint32_t o = 0; o < places.size(); ++o) {
        const cschema::ContentObjectId id = got.store->id(o);
        const uint32_t above = got.store->top(o);
        places[o] = {uint64_t{id.pack_file_id} << 32 | id.offset, above == ObjectWeb::kNone ? o : above};
    }
    std::ranges::sort(places);
    const auto top = [&](uint32_t pack, uint32_t begin) {
        const std::pair<uint64_t, uint32_t> want{uint64_t{pack} << 32 | begin, 0};
        const auto it = std::ranges::lower_bound(places, want);
        return it != places.end() && it->first == want.first ? it->second : ObjectWeb::kNone;
    };
    for (size_t i = 0; i < facts.packs.size(); ++i) {
        if (stop && stop()) return false;
        const cntc::Pack& pack = *facts.packs[i];
        for (const cntc::Object& o : pack.objects) {
            if (o.refs.empty()) continue;
            const uint32_t me = top(pack.file_id, o.begin);
            if (me == ObjectWeb::kNone) continue;
            for (const cntc::Ref& r : o.refs) {
                const size_t at = r.external ? r.target_file_index : i;   // counted from the root, which is the first
                if (at >= facts.packs.size()) continue;
                if (const uint32_t to = top(facts.packs[at]->file_id, r.target_offset); to != ObjectWeb::kNone && to != me) links.emplace_back(me, to);
            }
        }
    }
    web->set_links(std::move(links));
    web->gadgets = cschema::read_gadgets(from.read_pack, stop);
    facts.web = std::move(web);
    return !(stop && stop());
}

bool read_it(OnePart part, const OneSource& from, OneFacts& f, const std::function<bool()>& stop) {
    const auto listed = [](const auto& l) { return !l.list.empty(); };
    switch (part) {
    case OnePart::Links: {
        chat::LinkListLoad got = chat::load_link_list(from.read_pack, {}, stop);
        if (got.stopped) return false;
        f.links = std::move(got.list);
        if (!f.links) f.errors.push_back(got.error);
        return true;
    }
    case OnePart::Packs: return read_packs(from, f, stop);
    case OnePart::Recipes: return keep(recipes::load_recipes(from.read_pack, {}, stop), f.recipes, f, [](const auto& r) { return !r.list().empty(); });
    case OnePart::Achievements: return keep(achieve::load_achievements(from.read_pack, {}, stop), f.achievements, f, listed);
    case OnePart::GemStore: return keep(gems::load_gem_store(from.read_pack, {}, stop), f.gems, f, [](const auto& g) { return !g.offers.empty(); });
    case OnePart::Collectibles: return keep(collect::load_collectibles(from.read_pack, {}, stop), f.collectibles, f, listed);
    case OnePart::MoreSkins: return keep(collect::load_more_skins(from.read_pack, {}, stop), f.more, f, listed);
    case OnePart::Stories: return keep(story::load_stories(from.read_pack, {}, stop), f.stories, f, [](const auto& s) { return !s.quests.empty(); });
    case OnePart::Forms: return keep(transform::load_transformations(from.read_pack, {}, stop), f.forms, f, listed);
    case OnePart::Markers: {
        if (!from.markers) return true;
        format::MapMarkers got = from.markers(stop);
        if (stop && stop()) return false;
        if (!got.maps.empty()) f.markers = std::make_shared<const format::MapMarkers>(std::move(got));
        else f.errors.push_back(got.error);
        return true;
    }
    case OnePart::Web: return f.packs.empty() || read_web(from, f, stop);
    }
    return true;
}

} // namespace

bool read_one_part(OnePart part, const OneSource& source, OneFacts& facts, const std::function<bool()>& stop) {
    if (part == OnePart::Web && !facts.has(OnePart::Packs) && !read_one_part(OnePart::Packs, source, facts, stop)) return false;
    if (facts.has(part)) return true;
    try {
        if (!read_it(part, source, facts, stop)) return false;
    } catch (const std::exception& e) {
        facts.errors.push_back(std::string(part_word(part)) + " did not read: " + e.what());
    }
    std::erase(facts.errors, "");
    facts.read |= 1u << static_cast<int>(part);
    return true;
}

} // namespace castlemist::ui::shell
