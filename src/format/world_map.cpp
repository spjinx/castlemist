/// @file
/// @brief The game's world map from the content packs (castlemist/format/world_map.h).

#include "castlemist/format/world_map.h"

#include "castlemist/format/map_names.h"
#include "castlemist/format/strs_keys.h"
#include "map_links.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace castlemist::format {
namespace {

using links::At;
using links::Object;
using links::Packs;
using links::f32;
using links::u32;

constexpr uint32_t kMap = 45, kFloor = 275, kRegion = 276, kFloorMap = 277, kPage = 283, kInside = 286;

bool needed(uint32_t type) { return links::marker_needs(type) || type == kFloor || type == kRegion || type == kInside; }

int32_t i32(const Object& o, size_t at) { return static_cast<int32_t>(u32(o, at)); }

WorldRect rect_at(const Object& o, uint32_t at) { return {f32(o, at), f32(o, at + 4), f32(o, at + 8), f32(o, at + 12)}; }

/// Whether the game draws a map of the type on its world map (story and instance maps only while you are in one).
bool drawn_type(uint32_t type) { return type == 5 || (type >= 9 && type <= 12) || (type >= 14 && type <= 19); }

void add_label(const Packs& p, const Object& o, uint32_t text, uint32_t record, WorldLabel::Kind kind, int32_t place, WorldFloor& floor) {
    WorldLabel l;
    float x = 0, y = 0;
    l.name_text = u32(o, text);
    if (!l.name_text || !links::read_label(p, o, record, x, y, l.seen)) return;
    l.kind = kind;
    l.x = x;
    l.y = y;
    l.place = place;
    floor.labels.push_back(std::move(l));
}

/// "Tyria" of "Tyria (Surface)".
std::string before_bracket(const std::string& s) {
    const size_t at = s.find(" (");
    return at == std::string::npos ? s : s.substr(0, at);
}
std::string in_brackets(const std::string& s) {
    const size_t a = s.find(" ("), b = s.rfind(')');
    return a == std::string::npos || b == std::string::npos || b < a + 2 ? std::string() : s.substr(a + 2, b - a - 2);
}

constexpr int kNotMain = 99;
/// 0 the ground, 1 above it, -1 and -2 below: the game's order of its four main floors is 3, 0, 1, 2.
int main_order(const WorldFloor& f) {
    if (f.shown() < 20) return kNotMain;   // the same numbers mean one house or cave in the other worlds
    switch (f.number) {
    case 0: return -1;
    case 1: return 0;
    case 2: return 1;
    case 3: return -2;
    default: return kNotMain;
    }
}

double outline_size(const std::vector<std::array<float, 2>>& c) {
    double s = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        const auto &a = c[i], &b = c[(i + 1) % c.size()];
        s += (double(a[0]) - c[0][0]) * (double(b[1]) - c[0][1]) - (double(b[0]) - c[0][0]) * (double(a[1]) - c[0][1]);
    }
    return std::abs(s) / 2;
}

} // namespace

int WorldFloor::shown() const {
    return static_cast<int>(std::count_if(places.begin(), places.end(), [](const WorldPlace& p) { return p.shown; }));
}

MarkerPack world_map_part(castlemist::cntc::Pack&& pack) { return links::part_of(std::move(pack), needed); }

WorldMap link_world_map(std::vector<MarkerPack> packs, const std::vector<MarkerAnchor>& anchors) {
    WorldMap out;
    const Packs p(std::move(packs));
    if (!p.usable()) {
        out.error = "the content database did not read";
        return out;
    }
    links::PageMarkers of_page;
    out.markers = links::link_markers_in(p, anchors, &of_page);   // without them the map still draws

    std::map<At, At> page_of;   // 277 -> its page
    for (size_t k = 0; k < p.list.size(); ++k)
        for (const Object& o : p.list[k].objects)
            if (o.type == kPage)
                if (const At on = p.follow(At{k, &o}, 40, kFloorMap)) page_of.try_emplace(on, At{k, &o});

    size_t fits = 0, wrong = 0;
    for (size_t k = 0; k < p.list.size(); ++k)
        for (const Object& o : p.list[k].objects) {
            if (o.type != kFloor) continue;
            WorldFloor f;
            f.number = i32(o, 56);
            f.width = u32(o, 60);
            f.height = u32(o, 64);
            if (f.width < 512 || f.height < 512 || f.width > 1 << 20 || f.height > 1 << 20) continue;
            f.name_text = u32(o, 68);
            f.view = {double(i32(o, 80)), double(i32(o, 84)), double(i32(o, 88)), double(i32(o, 92))};
            const WorldRect whole{0, 0, f.width, f.height};
            if (f.view.empty() || f.view.x0 < 0 || f.view.y0 < 0 || f.view.x1 > f.width || f.view.y1 > f.height) f.view = whole;
            for (const auto& pic : links::kFloorPictures) {
                const uint32_t file = p.file_at(o, pic.field);
                if (pic.kind == MapPictureKind::Plain) f.plain = file;
                if (pic.kind != MapPictureKind::Explored && pic.kind != MapPictureKind::Unexplored) continue;
                WorldPictures& set = pic.kind == MapPictureKind::Explored ? f.explored : f.painted;
                (pic.zoom == MapPicture::kBackdrop ? set.backdrop : set.zoom[pic.zoom]) = file;
            }
            if (!f.painted.zoom[1]) f.painted.zoom[1] = f.painted.zoom[0];   // one picture serves both
            add_label(p, o, 68, 72, WorldLabel::Kind::World, -1, f);
            uint32_t regions = 0;
            const size_t from = p.array(o, 40, 8, regions);
            for (uint32_t i = 0; i < regions; ++i) {
                const At region = p.follow(At{k, &o}, static_cast<uint32_t>(from) + 8 * i, kRegion);
                if (!region) continue;
                uint32_t maps = 0;
                const size_t at = p.array(*region.o, 40, 8, maps);
                bool drawn = false;
                for (uint32_t j = 0; j < maps; ++j) {
                    const At on = p.follow(region, static_cast<uint32_t>(at) + 8 * j, kFloorMap), map = p.follow(on, 72, kMap);
                    const auto page = page_of.find(on);
                    if (!on || !map || page == page_of.end()) continue;
                    WorldPlace m;
                    m.map_id = u32(*map.o, 40);
                    m.type = u32(*map.o, 44);
                    m.map_file = p.file_at(*map.o, 104);
                    m.name_text = u32(*map.o, 360);
                    m.level_min = u32(*map.o, 168);
                    m.level_max = u32(*map.o, 172);
                    if (m.level_max > 80 || m.level_min > m.level_max) m.level_min = m.level_max = 0;
                    m.usual_floor = i32(*map.o, 392);
                    uint32_t n = 0;
                    const size_t list = p.array(*map.o, 400, 4, n);
                    for (uint32_t q = 0; q < n && n < 100; ++q) m.floors.push_back(i32(*map.o, list + 4 * q));
                    const Object& pg = *page->second.o;
                    m.world = rect_at(pg, 176);
                    m.ground = rect_at(pg, 192);
                    if (m.world.empty() || m.ground.empty()) continue;   // some have no place of their own
                    if (std::abs(m.ground.width() / 24 - m.world.width()) > 2 || std::abs(m.ground.height() / 24 - m.world.height()) > 2) {
                        ++wrong;
                        continue;
                    }
                    ++fits;
                    m.shown = drawn_type(m.type) && m.map_file && m.map_file != kDummyMapFile;
                    drawn |= m.shown;
                    if (const auto has = of_page.find(page->second); has != of_page.end()) m.markers = has->second;
                    uint32_t insides = 0;
                    const size_t in = p.array(pg, 80, 8, insides);
                    for (uint32_t q = 0; q < insides; ++q) {
                        const At inside = p.follow(page->second, static_cast<uint32_t>(in) + 8 * q, kInside);
                        if (!inside) continue;
                        WorldInside b;
                        b.picture = p.file_at(*inside.o, 40);
                        b.floor = i32(*inside.o, 48);
                        b.px_per_unit = f32(*inside.o, 64);
                        const WorldRect g = rect_at(*inside.o, 68);
                        if (!b.picture || g.empty() || !(b.px_per_unit >= 0.25f && b.px_per_unit <= 8)) continue;
                        const auto a = m.to_world(g.x0, g.y1), z = m.to_world(g.x1, g.y0);
                        b.at = {a[0], a[1], z[0], z[1]};
                        m.insides.push_back(b);
                    }
                    if (m.shown || drawn_type(m.type)) add_label(p, *on.o, 80, 88, WorldLabel::Kind::Map, static_cast<int32_t>(f.places.size()), f);
                    f.places.push_back(std::move(m));
                }
                if (drawn) add_label(p, *region.o, 64, 72, WorldLabel::Kind::Region, -1, f);
            }
            out.floors.push_back(std::move(f));
        }
    if (fits <= wrong) {
        out = {};
        out.error = "the game changed how it keeps its world map, so it cannot be read";
        return out;
    }

    std::map<uint32_t, const MarkerMap*> maps;
    for (const MarkerMap& m : out.markers.maps) maps[m.map_id] = &m;
    for (WorldFloor& f : out.floors) {
        // A floor that is a story's alone shows what it has, as the game does while you are in it.
        if (!f.shown())
            for (WorldPlace& m : f.places) m.shown = m.map_file && m.map_file != kDummyMapFile;
        std::erase_if(f.labels, [&](const WorldLabel& l) { return l.kind == WorldLabel::Kind::Map && !f.places[static_cast<size_t>(l.place)].shown; });
        for (WorldPlace& m : f.places) {
            const auto of = maps.find(m.map_id);
            if (of == maps.end()) continue;
            std::set<std::pair<MarkerKind, uint32_t>> here;
            for (const uint32_t i : m.markers) here.insert({out.markers.all[i].kind, out.markers.all[i].id});
            for (const uint32_t i : of->second->markers) {
                const MapMarker& x = out.markers.all[i];
                if (marker_has_link(x.kind) && x.floor != f.number && here.insert({x.kind, x.id}).second) m.elsewhere.push_back(i);
            }
        }
    }
    return out;
}

void name_world_map(WorldMap& map, const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop) {
    map.string_keys = castlemist::skeys::key_count();
    if (!map.markers.maps.empty()) name_markers(map.markers, texts, stop);
    std::set<uint32_t> wanted;
    for (const WorldFloor& f : map.floors) {
        wanted.insert(f.name_text);
        for (const WorldLabel& l : f.labels) wanted.insert(l.name_text);
        for (const WorldPlace& p : f.places) wanted.insert(p.name_text);
    }
    wanted.erase(0);
    const std::map<uint32_t, std::string> names = links::read_texts(wanted, texts, stop);
    const auto name = [&](uint32_t text) {
        const auto it = names.find(text);
        return it == names.end() ? std::string() : it->second;
    };
    for (WorldFloor& f : map.floors) {
        f.name = name(f.name_text);
        for (WorldLabel& l : f.labels) {
            l.name = name(l.name_text);
            for (size_t at; (at = l.name.find("<br>")) != std::string::npos;) l.name.replace(at, 4, "\n");
        }
        for (WorldPlace& p : f.places) p.name = name(p.name_text);
        std::erase_if(f.labels, [](const WorldLabel& l) { return l.name.empty(); });
    }
}

std::vector<WorldChoice> world_choices(const WorldMap& map) {
    std::map<std::pair<double, double>, WorldChoice> worlds;
    std::map<std::pair<double, double>, std::tuple<bool, bool, int, std::string>> named;   // the best floor to call it after
    for (size_t i = 0; i < map.floors.size(); ++i) {
        const WorldFloor& f = map.floors[i];
        if (!f.shown()) continue;
        const std::pair size(-f.width * f.height, f.width);
        WorldChoice& w = worlds[size];
        w.width = f.width;
        w.height = f.height;
        std::string first;   // the largest of its maps that has a name
        double largest = 0;
        for (const WorldPlace& p : f.places)
            if (p.shown && !p.name.empty() && p.world.width() * p.world.height() > largest) first = p.name, largest = p.world.width() * p.world.height();
        WorldChoice::Floor c;
        c.index = i;
        c.more = f.name;
        const int order = main_order(f);
        if (order != kNotMain) {
            c.main = true;
            c.order = order;
            c.name = order == 0 ? "Ground" : (order > 0 ? "+" : "") + std::to_string(order);
        } else {
            // "Tyria (Surface)" says little about a floor made for one city.
            const std::string own = in_brackets(f.name).empty() && f.name != "Mists" ? f.name : std::string();
            c.name = !own.empty() ? own : !first.empty() ? first : !f.name.empty() ? f.name : "No name";
            c.name += " (floor " + std::to_string(f.number) + ")";
        }
        // A bracketed name on floor 1 is the world's own; an odd floor's name is not.
        const std::string own = before_bracket(f.name);
        const std::tuple rank(own.empty(), f.number != 1, -f.shown(), !own.empty() ? own : first);
        const auto [it, fresh] = named.try_emplace(size, rank);
        if (!fresh && rank < it->second) it->second = rank;
        w.floors.push_back(std::move(c));
    }
    std::vector<WorldChoice> out;
    for (auto& [size, w] : worlds) {
        const auto& [bare, not_ground, shown, name] = named[size];
        w.name = !name.empty() ? name : "World " + std::to_string(out.size() + 1);
        // A second world of that name is called after the map players walk into.
        if (std::any_of(out.begin(), out.end(), [&](const WorldChoice& o) { return o.name == w.name; }))
            for (const WorldChoice::Floor& c : w.floors)
                for (const WorldPlace& p : map.floors[c.index].places)
                    if (drawn_type(p.type) && !p.name.empty()) w.name = p.name;
        std::sort(w.floors.begin(), w.floors.end(), [](const WorldChoice::Floor& a, const WorldChoice::Floor& b) {
            return std::tuple(!a.main, a.main ? a.order : 0, a.name, a.index) < std::tuple(!b.main, b.main ? b.order : 0, b.name, b.index);
        });
        out.push_back(std::move(w));
    }
    return out;
}

namespace {

template <class Is>
WorldSpot best_place(const WorldMap& map, int floor, const Is& is) {
    WorldSpot best;
    std::tuple<bool, bool, bool, int, bool, int32_t> rank;
    for (size_t i = 0; i < map.floors.size(); ++i)
        for (size_t k = 0; k < map.floors[i].places.size(); ++k) {
            const WorldPlace& p = map.floors[i].places[k];
            if (!is(p)) continue;
            const int32_t number = map.floors[i].number;
            const std::tuple r(!p.shown, static_cast<int>(i) != floor, number != p.usual_floor, map_type_rank(p.type), number != 1, number);
            if (best.floor < 0 || r < rank) best = {static_cast<int>(i), static_cast<int>(k)}, rank = r;
        }
    return best;
}

} // namespace

WorldSpot world_place_of(const WorldMap& map, uint32_t map_id, int floor) {
    return best_place(map, floor, [&](const WorldPlace& p) { return p.map_id == map_id; });
}
WorldSpot world_place_of_file(const WorldMap& map, uint32_t map_file, int floor) {
    return best_place(map, floor, [&](const WorldPlace& p) { return map_file && p.map_file == map_file; });
}

int world_place_at(const WorldMap& map, const WorldFloor& floor, double x, double y) {
    int best = -1, loose = -1;
    double size = 0, loose_size = 0;
    for (size_t i = 0; i < floor.places.size(); ++i) {
        const WorldPlace& p = floor.places[i];
        if (!p.shown || !p.world.holds(x, y)) continue;
        const auto g = p.to_ground(x, y);
        const int area = marker_area_at(map.markers.all, p.markers, static_cast<float>(g[0]), static_cast<float>(g[1]));
        if (area >= 0) {
            const double s = outline_size(map.markers.all[static_cast<size_t>(area)].outline);
            if (best < 0 || s < size) best = static_cast<int>(i), size = s;
        }
        const double s = p.world.width() * p.world.height();
        if (loose < 0 || s < loose_size) loose = static_cast<int>(i), loose_size = s;
    }
    return best >= 0 ? best : loose;
}

// ------------------------------------------------------------------ arithmetic --

namespace {
constexpr double kSteps[4] = {1, 3, 12, 20};
constexpr double kBeyond = 3;   // the factor for one whole zoom step outside the game's range
}

double world_scale(double zoom) {
    if (zoom <= 0) return std::pow(kBeyond, zoom);
    if (zoom >= 3) return kSteps[3] * std::pow(kBeyond, zoom - 3);
    const int i = static_cast<int>(zoom);
    return kSteps[i] + (kSteps[i + 1] - kSteps[i]) * (zoom - i);
}

double world_zoom(double s) {
    if (!(s > 0)) return 0;
    if (s <= 1) return std::log(s) / std::log(kBeyond);
    if (s >= kSteps[3]) return 3 + std::log(s / kSteps[3]) / std::log(kBeyond);
    int i = 0;
    while (s > kSteps[i + 1]) ++i;
    return i + (s - kSteps[i]) / (kSteps[i + 1] - kSteps[i]);
}

float world_strength(const float (&seen)[4], double zoom) {
    if (zoom <= 0) return seen[0];
    if (zoom >= 3) return seen[3];
    const int i = static_cast<int>(zoom);
    return static_cast<float>(seen[i] + (seen[i + 1] - seen[i]) * (zoom - i));
}

double world_name_size(double units_per_px, double until) { return units_per_px <= until ? 1 : until / units_per_px; }

double world_marker_size(double zoom, double closest) {
    if (zoom >= 1) return 1;
    return zoom <= 0 ? closest : closest + (1 - closest) * zoom;
}

}  // namespace castlemist::format
