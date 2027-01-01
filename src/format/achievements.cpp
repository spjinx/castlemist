/// @file
/// @brief Achievements out of the content packs (castlemist/format/achievements.h).
///
/// The offsets were found in the archive of 2026-12-29 and checked against the web API's lists
/// (docs/research/gw2-achievements.md).

#include "castlemist/format/achievements.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/map_names.h"
#include "content_place_view.h"

#include <algorithm>
#include <bit>
#include <compare>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::achieve {
namespace {

namespace cs = castlemist::cschema;
using cs::kNoRef;
using cs::Ref;

enum Type : uint32_t { kAchievement = 0, kCategory = 1, kGroup = 2, kItem = 35, kMap = 45, kMini = 48, kProgress = 53, kArea = 63, kSkin = 66,
                       kTitle = 73, kRegion = 74, kMastery = 75, kPoint = 76, kMapDetails = 277, kMapPage = 283, kMarker = 292 };

using Pack = cs::PlacedPack;

// What one pack has. Its pointers are followed once every pack is read.

struct FoundGift {
    Ref to = kNoRef;
    uint32_t count = 0;
};
struct FoundAchievement {
    Achievement a;
    Ref at = kNoRef, progress = kNoRef, before = kNoRef, title = kNoRef, point = kNoRef;
    FoundGift gift, daily_extra;
    std::vector<FoundGift> tier_gifts;
    std::vector<std::pair<uint32_t, uint32_t>> step_texts;   ///< step, text
};
struct FoundProgress {
    Achievement::Kind kind = Achievement::Kind::Once;
    uint32_t period = 0, needed = 0;
    std::vector<std::vector<Ref>> steps;
};
struct FoundCategory {
    Category c;
    Ref at = kNoRef, group = kNoRef, season_group = kNoRef;
    std::vector<Ref> members;
};
struct FoundGroup {
    Group g;
    Ref at = kNoRef;
};
struct FoundThing {
    Thing t;
    Ref at = kNoRef, item = kNoRef;
};
struct FoundTitle {
    Title t;
    Ref at = kNoRef;
};
struct FoundMastery {
    Mastery m;
    Ref region = kNoRef;
};
struct FoundRegion {
    MasteryRegion r;
    Ref at = kNoRef;
};
struct FoundPoint {
    MasteryPoint p;
    Ref at = kNoRef, region = kNoRef;
};
struct FoundMarker {
    Ref at = kNoRef, area = kNoRef, point = kNoRef;
    std::array<float, 3> pos{};
};
struct FoundPage {
    Ref details = kNoRef;
    std::vector<Ref> markers;
};
struct FoundMap {
    int rank = 0;       ///< an open-world map before an instance
    uint32_t id = kNone;
    auto operator<=>(const FoundMap&) const = default;
};
struct Part {
    std::vector<FoundAchievement> list;
    std::vector<std::pair<Ref, FoundProgress>> progress;
    std::vector<FoundCategory> categories;
    std::vector<FoundGroup> groups;
    std::vector<FoundThing> things;
    std::vector<FoundTitle> titles;
    std::vector<FoundMastery> masteries;
    std::vector<FoundRegion> regions;
    std::vector<FoundPoint> points;
    std::vector<FoundMarker> markers;
    std::vector<FoundPage> pages;
    std::vector<std::pair<Ref, Ref>> details;    ///< of a map, its map
    std::vector<std::pair<Ref, FoundMap>> maps;
};

FoundAchievement read_achievement(const Pack& p, Ref r) {
    FoundAchievement f;
    Achievement& a = f.a;
    f.at = r;
    a.id = p.u32(r, 40);
    a.icon = p.file(r, 48);
    a.flags = p.u32(r, 60);
    f.before = p.link(r, 64);
    f.progress = p.link(r, 72);
    a.repeats = p.link(r, 80) != kNoRef;
    if (a.repeats) a.point_cap = p.u32(r, 88);
    f.gift = {p.link(r, 96), p.u32(r, 184)};
    a.name_text = p.u32(r, 104);
    a.about_text = p.u32(r, 108);
    a.count_text = p.u32(r, 112);
    a.task_text = p.u32(r, 116);
    const Ref tiers = p.link(r, 120);
    for (uint32_t i = 0, n = p.count(tiers, p.u32(r, 128)); i < n; ++i) {
        a.tiers.push_back({p.u32(tiers, 32 * i), p.u32(tiers, 32 * i + 4), {}});
        f.tier_gifts.push_back({p.link(tiers, 32 * i + 16), p.u32(tiers, 32 * i + 24)});
    }
    f.title = p.link(r, 136);
    f.daily_extra = {p.link(r, 192), 1};
    f.point = p.link(r, 208);
    a.locked_text = p.u32(r, 216);
    if (const Ref texts = p.link(r, 224); texts != kNoRef) {
        const Ref rows = p.link(texts, 0);
        for (uint32_t i = 0, n = p.count(rows, p.u32(texts, 8)); i < n; ++i) f.step_texts.emplace_back(p.u32(rows, 8 * i + 4), p.u32(rows, 8 * i));
    }
    a.coins = p.u32(r, 232);
    a.order = static_cast<int32_t>(p.u32(r, 248));
    return f;
}

FoundProgress read_progress(const Pack& p, Ref r) {
    FoundProgress f;
    f.kind = static_cast<Achievement::Kind>(std::min(p.u32(r, 44), 3u));
    f.period = p.u32(r, 64);
    if (f.kind != Achievement::Kind::Steps) return f;   // the number at +128 is then the goal, not a list's length
    f.needed = p.u32(r, 112);
    const Ref steps = p.link(r, 120);
    for (uint32_t i = 0, n = p.count(steps, p.u32(r, 128)); i < n; ++i) {
        const Ref wants = p.link(steps, 80 * i + 32);
        const uint32_t m = p.count(wants, p.u32(steps, 80 * i + 40));
        std::vector<Ref> step;
        for (uint32_t k = 0; k < m; ++k)
            if (const Ref to = p.link(wants, 64 * k + 24); to != kNoRef) step.push_back(to);
        f.steps.push_back(std::move(step));
    }
    return f;
}

FoundCategory read_category(const Pack& p, Ref r) {
    FoundCategory f;
    Category& c = f.c;
    f.at = r;
    c.id = p.u32(r, 40);
    c.icon = p.file(r, 48);
    c.order = p.u32(r, 64);
    c.name_text = p.u32(r, 68);
    c.about_text = p.u32(r, 72);
    f.group = p.link(r, 80);
    f.season_group = p.link(r, 120);
    c.kind = static_cast<Category::Kind>(std::min(p.u32(r, 88), 2u));
    const auto add = [&](const std::vector<Ref>& refs) { f.members.insert(f.members.end(), refs.begin(), refs.end()); };
    // A list of lists: a pointer and a number each, at @p at of every @p stride bytes.
    const auto nested = [&](Ref outer, uint32_t many, uint32_t stride, uint32_t at, uint32_t each) {
        many = p.count(outer, many);
        for (uint32_t i = 0; i < many; ++i) add(p.links(p.link(outer, stride * i + at), p.u32(outer, stride * i + at + 8), each));
    };
    const Ref list = p.link(r, 152);
    const uint32_t n = p.u32(r, 160);
    switch (c.kind) {
    case Category::Kind::List: add(p.links(list, n, 8)); break;
    case Category::Kind::Rotation:
        nested(list, n, 24, 0, 32);
        nested(p.link(r, 200), p.u32(r, 208), 16, 0, 32);
        break;
    case Category::Kind::Seasons: nested(list, n, 24, 8, 8); break;
    }
    return f;
}

FoundMastery read_mastery(const Pack& p, Ref r) {
    FoundMastery f;
    f.m.id = p.u32(r, 40);
    f.region = p.link(r, 56);
    f.m.name_text = p.u32(r, 80);
    f.m.picture = p.file(r, 96);
    f.m.order = p.u32(r, 104);
    f.m.need_text = p.u32(r, 108);
    // A level has what it costs together with all before it: here each has its own.
    const auto own = [](uint32_t sum, uint32_t& before) {
        const uint32_t cost = sum > before ? sum - before : 0;
        before = std::max(before, sum);
        return cost;
    };
    uint32_t points = 0, experience = 0;
    const Ref levels = p.link(r, 64);
    for (uint32_t i = 0, n = p.count(levels, p.u32(r, 72)); i < n; ++i) {
        const uint32_t at = 128 * i;
        f.m.levels.push_back({own(p.u32(levels, at + 40), points), own(p.u32(levels, at + 44), experience), p.u32(levels, at + 56), p.u32(levels, at + 60),
                              p.u32(levels, at + 64), p.file(levels, at + 72)});
    }
    return f;
}

Part read_part(const cs::Pack& pack, uint32_t number) {
    Part out;
    const Pack p(pack, number);
    const uint32_t pack_file = cs::CONTENT_ROOT_FILE_ID + number;
    for (uint32_t row = 0; row < p.view.rows().size(); ++row) {
        const Ref r = p.view.ref(row);
        const cs::ContentObjectId place{pack_file, p.view.rows()[row].offset};
        const auto thing = [&](Thing::Kind kind, uint32_t text, uint32_t icon, Ref item = kNoRef) {
            out.things.push_back({{kind, p.u32(r, 40), text, 0, icon}, r, item});
        };
        switch (p.view.rows()[row].type) {
        case kAchievement: {
            FoundAchievement f = read_achievement(p, r);
            f.a.place = place;
            thing(Thing::Kind::Achievement, f.a.name_text, f.a.icon);
            out.list.push_back(std::move(f));
            break;
        }
        case kProgress: out.progress.emplace_back(r, read_progress(p, r)); break;
        case kCategory:
            out.categories.push_back(read_category(p, r));
            out.categories.back().c.place = place;
            break;
        case kGroup: out.groups.push_back({{place, p.u32(r, 72), p.u32(r, 76), p.u32(r, 68), p.u32(r, 64), {}}, r}); break;
        case kTitle: out.titles.push_back({{p.u32(r, 40), place, p.u32(r, 44), {}}, r}); break;
        case kMastery:
            out.masteries.push_back(read_mastery(p, r));
            out.masteries.back().m.place = place;
            break;
        case kRegion: out.regions.push_back({{p.u32(r, 40), place, p.u32(r, 44), p.u32(r, 176), p.file(r, 64), {}, {}}, r}); break;
        case kPoint: {
            FoundPoint f;
            f.p.id = p.u32(r, 40), f.p.place = place;
            f.at = r, f.region = p.link(r, 48);
            out.points.push_back(std::move(f));
            break;
        }
        case kMarker: {
            const auto f32 = [&](uint32_t at) { return std::bit_cast<float>(p.u32(r, at)); };
            out.markers.push_back({r, p.link(r, 40), p.link(r, 48), {f32(56), f32(60), f32(64)}});
            break;
        }
        case kMapPage:
            if (auto markers = p.links(p.link(r, 208), p.u32(r, 216), 8); !markers.empty()) out.pages.push_back({p.link(r, 40), std::move(markers)});
            break;
        case kMapDetails: out.details.emplace_back(r, p.link(r, 72)); break;
        case kMap: out.maps.emplace_back(r, FoundMap{castlemist::format::map_type_rank(p.u32(r, 44)), p.u32(r, 40)}); break;
        case kArea: thing(Thing::Kind::Area, p.u32(r, 48), 0); break;
        case kItem: thing(Thing::Kind::Item, p.u32(r, 128), p.file(r, 64)); break;
        case kSkin: thing(Thing::Kind::Skin, p.u32(r, 104), p.file(r, 88)); break;
        case kMini: thing(Thing::Kind::Mini, 0, p.file(r, 64), p.link(r, 72)); break;
        default: break;
        }
    }
    return out;
}

/// Makes the lists of what every pack has.
class Joiner {
public:
    explicit Joiner(const std::vector<Part>& parts) : parts_(parts) {
        for (const Part& p : parts_) {
            for (const FoundThing& t : p.things) things_.emplace(t.at, &t);
            for (const auto& [at, progress] : p.progress) progress_.emplace(at, &progress);
            for (const auto& [at, map] : p.details) details_.emplace(at, map);
            for (const auto& [at, map] : p.maps) maps_.emplace(at, map);
        }
    }

    Achievements join() {
        // Groups and regions in the game's order, the rest by number.
        const Places groups = take(&Part::groups, &FoundGroup::g, out_.groups, [](const Group& g) { return std::tuple{g.order, g.place.pack_file_id, g.place.offset}; });
        const Places regions = take(&Part::regions, &FoundRegion::r, out_.regions, [](const MasteryRegion& r) { return std::tuple{r.order, r.id}; });
        const Places titles = take(&Part::titles, &FoundTitle::t, out_.titles, [](const Title& t) { return t.id; });
        Places points, list;

        auto found_points = all(&Part::points);
        std::ranges::sort(found_points, {}, [](const FoundPoint* f) { return f->p.id; });
        for (const FoundPoint* f : found_points) {
            const auto at = static_cast<uint32_t>(out_.points.size());
            points.emplace(f->at, at);
            out_.points.push_back(f->p);
            out_.points.back().region = place(regions, f->region);
            if (const uint32_t region = out_.points.back().region; region != kNone) out_.regions[region].points.push_back(at);
        }
        put_on_maps(points);

        auto found = all(&Part::list);
        std::ranges::sort(found, {}, [](const FoundAchievement* f) { return f->a.id; });
        for (uint32_t i = 0; i < found.size(); ++i) list.emplace(found[i]->at, i);
        for (uint32_t i = 0; i < found.size(); ++i) {
            const FoundAchievement& f = *found[i];
            Achievement a = f.a;
            a.before = place(list, f.before);
            a.gift = gift(f.gift);
            a.daily_extra = gift(f.daily_extra);
            for (size_t t = 0; t < a.tiers.size(); ++t) a.tiers[t].gift = gift(f.tier_gifts[t]);
            if (a.title = place(titles, f.title); a.title != kNone) out_.titles[a.title].givers.push_back(i);
            if (a.point = place(points, f.point); a.point != kNone) out_.points[a.point].givers.push_back(i);
            add_steps(a, f);
            out_.list.push_back(std::move(a));
        }
        add_categories(groups, list);

        auto masteries = all(&Part::masteries);
        std::ranges::sort(masteries, {}, [](const FoundMastery* f) { return f->m.id; });
        for (const FoundMastery* f : masteries) {
            const auto at = static_cast<uint32_t>(out_.masteries.size());
            out_.masteries.push_back(f->m);
            out_.masteries.back().region = place(regions, f->region);
            if (const uint32_t region = out_.masteries.back().region; region != kNone) out_.regions[region].masteries.push_back(at);
        }
        for (MasteryRegion& r : out_.regions) std::ranges::stable_sort(r.masteries, {}, [&](uint32_t i) { return out_.masteries[i].order; });
        return std::move(out_);
    }

private:
    using Places = std::unordered_map<Ref, uint32_t>;
    const std::vector<Part>& parts_;
    std::unordered_map<Ref, const FoundThing*> things_;
    std::unordered_map<Ref, const FoundProgress*> progress_;
    std::unordered_map<Ref, Ref> details_;
    std::unordered_map<Ref, FoundMap> maps_;
    Places thing_at_;
    Achievements out_;

    static uint32_t place(const Places& by, Ref r) {
        const auto it = r == kNoRef ? by.end() : by.find(r);
        return it == by.end() ? kNone : it->second;
    }
    template <class Found>
    std::vector<const Found*> all(std::vector<Found> Part::*list) const {
        std::vector<const Found*> out;
        for (const Part& p : parts_)
            for (const Found& f : p.*list) out.push_back(&f);
        return out;
    }
    template <class Found, class Value, class Key>
    Places take(std::vector<Found> Part::*from, Value Found::*value, std::vector<Value>& to, const Key& key) const {
        auto found = all(from);
        std::ranges::sort(found, {}, [&](const Found* f) { return key(f->*value); });
        Places by;
        for (const Found* f : found) {
            by.emplace(f->at, static_cast<uint32_t>(to.size()));
            to.push_back(f->*value);
        }
        return by;
    }

    /// The thing at a place, put into the list the first time it is met.
    uint32_t thing(Ref r) {
        const auto it = r == kNoRef ? things_.end() : things_.find(r);
        if (it == things_.end()) return kNone;
        const auto [at, fresh] = thing_at_.emplace(r, static_cast<uint32_t>(out_.things.size()));
        if (!fresh) return at->second;
        Thing t = it->second->t;
        if (const auto item = it->second->item == kNoRef ? things_.end() : things_.find(it->second->item); item != things_.end()) {
            t.item = item->second->t.id;
            t.name_text = item->second->t.name_text;
            if (!t.icon) t.icon = item->second->t.icon;
        }
        out_.things.push_back(t);
        return at->second;
    }
    Gift gift(const FoundGift& f) {
        const uint32_t at = thing(f.to);
        return at == kNone ? Gift{} : Gift{at, std::max(f.count, 1u)};
    }

    void add_steps(Achievement& a, const FoundAchievement& f) {
        const auto it = f.progress == kNoRef ? progress_.end() : progress_.find(f.progress);
        if (it == progress_.end()) return;
        const FoundProgress& p = *it->second;
        a.kind = p.kind, a.period = p.period, a.needed = p.needed;
        for (const std::vector<Ref>& wants : p.steps) {
            Step s;
            for (const Ref r : wants)
                if (const uint32_t t = thing(r); t != kNone) s.things.push_back(t);
            a.steps.push_back(std::move(s));
        }
        for (const auto& [step, text] : f.step_texts)
            if (step < a.steps.size()) a.steps[step].text = text;
    }

    void add_categories(const Places& groups, const Places& list) {
        std::vector<std::pair<const FoundCategory*, uint32_t>> found;
        for (const FoundCategory* f : all(&Part::categories)) {
            const uint32_t own = place(groups, f->group);
            found.emplace_back(f, own != kNone ? own : place(groups, f->season_group));
        }
        std::ranges::sort(found, {}, [](const auto& f) { return std::tuple{f.second, f.first->c.order, f.first->c.id}; });
        for (const auto& [f, group] : found) {
            const auto at = static_cast<uint32_t>(out_.categories.size());
            out_.categories.push_back(f->c);
            Category& c = out_.categories.back();
            c.group = group;
            if (group != kNone) out_.groups[group].categories.push_back(at);
            std::unordered_set<uint32_t> seen;
            for (const Ref r : f->members)
                if (const uint32_t i = place(list, r); i != kNone && seen.insert(i).second) c.members.push_back(i);
            // As the game puts them, before it looks at what the player has done.
            constexpr uint32_t kTop = Achievement::OnTop | 0x2000;
            std::ranges::stable_sort(c.members, {}, [&](uint32_t i) {
                const Achievement& a = out_.list[i];
                return std::tuple{!a.has(Achievement::InSummary), (a.flags & kTop) == 0, -int64_t{a.order}};
            });
            for (const uint32_t i : c.members) out_.list[i].categories.push_back(at);
        }
    }

    void put_on_maps(const Places& points) {
        // A marker can be on more than one map: then its open-world one counts.
        std::unordered_map<Ref, FoundMap> map_of;
        for (const FoundPage* page : all(&Part::pages)) {
            const auto details = page->details == kNoRef ? details_.end() : details_.find(page->details);
            const auto map = details == details_.end() ? maps_.end() : maps_.find(details->second);
            if (map == maps_.end()) continue;
            for (const Ref m : page->markers)
                if (const auto [it, fresh] = map_of.emplace(m, map->second); !fresh) it->second = std::min(it->second, map->second);
        }
        for (const FoundMarker* m : all(&Part::markers)) {
            const uint32_t at = place(points, m->point);
            if (at == kNone) continue;
            MasteryPoint& p = out_.points[at];
            const auto map = map_of.find(m->at);
            if (p.on_map && (p.map || map == map_of.end())) continue;   // the first that has a map
            p.on_map = true;
            p.pos = m->pos;
            p.map = map == map_of.end() ? 0 : map->second.id;
            const auto area = m->area == kNoRef ? things_.end() : things_.find(m->area);
            p.area_text = area == things_.end() ? 0 : area->second->t.name_text;
        }
    }
};

} // namespace

const char* thing_word(Thing::Kind kind) {
    static constexpr const char* k[] = {"Item", "Skin", "Mini", "Achievement", "Place"};
    return k[static_cast<size_t>(kind)];
}

uint32_t content_type(Thing::Kind kind) {
    static constexpr uint32_t k[] = {kItem, kSkin, kMini, kAchievement, kArea};
    return k[static_cast<size_t>(kind)];
}

std::string Thing::link() const {
    switch (kind) {
    case Kind::Item: return chat::encode_id(chat::kItemLink, id);
    case Kind::Skin: return chat::encode_id(chat::kSkinLink, id);
    case Kind::Mini: return item ? chat::encode_id(chat::kItemLink, item) : std::string();
    case Kind::Achievement: return chat::encode_id(chat::kAchievementLink, id);
    case Kind::Area: break;
    }
    return {};
}

uint32_t Achievement::points() const {
    uint32_t sum = 0;
    for (const Tier& t : tiers) sum += t.points;
    return sum;
}

std::string Achievement::link() const { return chat::encode_id(chat::kAchievementLink, id); }

uint32_t Achievements::find(uint32_t id) const {
    const auto it = std::ranges::lower_bound(list, id, {}, &Achievement::id);
    return it != list.end() && it->id == id ? static_cast<uint32_t>(it - list.begin()) : kNone;
}

uint32_t Achievements::icon_of(const Achievement& a) const {
    if (a.icon) return a.icon;
    for (const uint32_t c : a.categories)
        if (categories[c].icon) return categories[c].icon;
    return 0;
}

Achievements load_achievements(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    const auto got = cs::read_pack_parts<Part>(read_pack, read_part, progress, stop);
    Achievements out;
    if (got.stopped || !got.error.empty()) {
        out.stopped = got.stopped, out.error = got.error;
        return out;
    }
    out = Joiner(got.parts).join();
    if (out.list.empty()) out.error = "This archive has no achievements.";
    return out;
}

Names name_achievements(const Achievements& all, const cmap::TextSource& texts, const std::function<std::string(uint32_t, uint32_t)>& known,
                        const std::function<bool()>& stop) {
    Names out;
    // The texts by number, so each text file is read once.
    std::vector<std::pair<uint32_t, Name*>> asks;
    const auto want = [&](Name& n, uint32_t text) {
        if (!n.text.empty()) n.from = Name::From::Known;
        else if (text) asks.emplace_back(text, &n);
    };
    const auto each = [&](const auto& list, std::vector<Name>& names, uint32_t type) {
        names.resize(list.size());
        for (size_t i = 0; i < list.size(); ++i) {
            if (known) names[i].text = known(type, list[i].id);
            want(names[i], list[i].name_text);
        }
    };
    each(all.list, out.list, kAchievement);
    each(all.categories, out.categories, kCategory);
    each(all.titles, out.titles, kTitle);
    each(all.regions, out.regions, kRegion);
    each(all.masteries, out.masteries, kMastery);
    out.groups.resize(all.groups.size());   // a group has no number of its own
    for (size_t i = 0; i < all.groups.size(); ++i) want(out.groups[i], all.groups[i].name_text);
    out.points.resize(all.points.size());
    for (size_t i = 0; i < all.points.size(); ++i) want(out.points[i], all.points[i].area_text);
    out.things.resize(all.things.size());
    for (size_t i = 0; i < all.things.size(); ++i) {
        const Thing& t = all.things[i];
        if (known) out.things[i].text = known(content_type(t.kind), t.id);
        if (known && t.item && out.things[i].text.empty()) out.things[i].text = known(kItem, t.item);
        want(out.things[i], t.name_text);
    }
    std::ranges::sort(asks, {}, &std::pair<uint32_t, Name*>::first);
    cmap::GameTexts reader(texts);
    for (const auto& [text, name] : asks) {
        if (stop && stop()) return {};
        const cmap::GameText t = reader.read(text);
        if (t.locked) {
            name->locked = text;
            continue;
        }
        name->text = t.text.substr(0, t.text.find('\n'));
        if (!name->text.empty()) name->from = Name::From::Own;
    }
    return out;
}

std::string fill_goal(std::string text, uint32_t goal, bool counts) {
    static constexpr std::string_view kGap = "\xE2\x80\xA6", kBoth = "\xE2\x80\xA6/\xE2\x80\xA6";
    const auto put = [&](std::string_view what, const std::string& with) {
        for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += with.size()) text.replace(at, what.size(), with);
    };
    if (!goal) return text;
    put(kBoth, "0/" + std::to_string(goal));
    put(kGap, counts ? "0" : std::to_string(goal));
    return text;
}

} // namespace castlemist::achieve
