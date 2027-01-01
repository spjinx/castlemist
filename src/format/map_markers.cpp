/// @file
/// @brief The world map's markers from the content packs (castlemist/format/map_markers.h).

#include "castlemist/format/map_markers.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "map_links.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

namespace castlemist::format {
namespace {

namespace cntc = castlemist::cntc;

// Content types and the fields read of them: docs/research/gw2-map-markers.md.
constexpr uint32_t kMap = 45, kPoint = 52, kArea = 63, kHeart = 72, kTrack = 74, kMastery = 76, kFloorMap = 277, kFloorArea = 279,
                   kFloorPoint = 278,
                   kPage = 283, kAdventureSpot = 285, kHeartSpot = 287, kPointSpot = 288, kAreaSpot = 289, kHeroSpot = 290,
                   kMasterySpot = 292, kIcon = 293;
constexpr uint32_t kId = 40;   // u32: what the web API and chat links call it

using links::At;
using links::Object;
using links::Packs;
using links::f32;
using links::u32;
using links::utf8;

std::vector<std::array<float, 2>> outline_at(const Packs& p, const Object& o, uint32_t field) {
    uint32_t n = 0;
    const size_t at = p.array(o, field, 8, n);
    std::vector<std::array<float, 2>> out;
    for (uint32_t i = 0; i < n; ++i) {
        const std::array<float, 2> c{f32(o, at + 8 * i), f32(o, at + 8 * i + 4)};
        if (std::isfinite(c[0]) && std::isfinite(c[1])) out.push_back(c);
    }
    if (out.size() < 3) out.clear();
    return out;
}

/// The middle of the outline's surface; of its corners when it has none (a line).
std::array<float, 2> middle(const std::vector<std::array<float, 2>>& c) {
    double area = 0, x = 0, y = 0, mx = 0, my = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        // From the first corner, so far-away coordinates lose nothing.
        const auto& a = c[i];
        const auto& b = c[(i + 1) % c.size()];
        const double ax = a[0] - c[0][0], ay = a[1] - c[0][1], bx = b[0] - c[0][0], by = b[1] - c[0][1], cross = ax * by - bx * ay;
        area += cross;
        x += (ax + bx) * cross;
        y += (ay + by) * cross;
        mx += ax;
        my += ay;
    }
    if (std::abs(area) < 1) return {static_cast<float>(c[0][0] + mx / c.size()), static_cast<float>(c[0][1] + my / c.size())};
    return {static_cast<float>(c[0][0] + x / (3 * area)), static_cast<float>(c[0][1] + y / (3 * area))};
}

bool place(const Object& o, uint32_t field, MapMarker& m) {
    for (uint32_t k = 0; k < 3; ++k) m.pos[k] = f32(o, field + 4 * k);
    return std::isfinite(m.pos[0]) && std::isfinite(m.pos[1]) && std::isfinite(m.pos[2]);
}

/// The game shows the marker from zoom 0 to @p last only.
void near_only(MapMarker& m, int last = 0) {
    for (int z = 0; z < 4; ++z) m.seen[z] = z <= last ? 1.f : 0.f;
}

/// One spot of a page as a marker; false when a link or a number of it does not hold.
bool read_spot(const Packs& p, const At& spot, MapMarker& m) {
    const Object& o = *spot.o;
    switch (o.type) {
    case kPointSpot: {
        const At point = p.follow(spot, 48, kPoint);
        if (!point || !place(o, 76, m)) return false;
        switch (u32(*point.o, 68)) {
        case 0: m.kind = MarkerKind::Landmark; break;
        case 1: m.kind = MarkerKind::Waypoint; break;
        case 2: m.kind = MarkerKind::Special; break;
        case 3: m.kind = MarkerKind::Vista; break;
        default: return false;
        }
        m.id = u32(*point.o, kId);
        m.name_text = u32(*point.o, 64);
        m.floor = static_cast<int32_t>(u32(*point.o, 48));
        if (m.kind == MarkerKind::Landmark) {
            if (const At on = p.follow(spot, 40, kFloorPoint)) links::read_label(p, *on.o, 56, m.shift[0], m.shift[1], m.seen);
        } else if (m.kind == MarkerKind::Vista) {
            near_only(m);
        }
        if (const At icon = p.follow(point, 88, kIcon)) {
            m.icon = p.file_at(*icon.o, 88);
            if (!m.name_text) m.name_text = u32(*icon.o, 112);   // "Raid entrance"
            constexpr uint32_t kHides[4] = {0x10000, 0x4, 0x8000, 0x8};
            for (int z = 0; z < 4; ++z) m.seen[z] = u32(*icon.o, 100) & kHides[z] ? 0.f : 1.f;
        }
        return m.kind != MarkerKind::Special || m.name_text || m.icon;   // some say nothing of themselves
    }
    case kHeartSpot: {
        const At heart = p.follow(spot, 40, kHeart);
        if (!heart || !place(o, 48, m)) return false;
        m.kind = MarkerKind::Heart;
        m.id = u32(*heart.o, kId);
        m.name_text = u32(*heart.o, 48);
        m.level = u32(*heart.o, 64);
        m.outline = outline_at(p, o, 64);
        near_only(m, 1);
        return true;
    }
    case kHeroSpot:
    case kMasterySpot:
    case kAdventureSpot: {
        const bool hero = o.type == kHeroSpot, mastery = o.type == kMasterySpot;
        if (!place(o, hero ? 64 : 56, m)) return false;
        near_only(m);
        m.kind = hero ? MarkerKind::HeroPoint : mastery ? MarkerKind::MasteryPoint : MarkerKind::Adventure;
        if (const At area = p.follow(spot, o.type == kAdventureSpot ? 72 : 40, kArea)) m.area = u32(*area.o, kId);
        if (mastery) {
            const At point = p.follow(spot, 48, kMastery);
            if (!point) return false;
            m.id = u32(*point.o, kId);
            if (const At track = p.follow(point, 48, kTrack)) m.icon = p.file(*track.o);
        }
        return true;
    }
    case kAreaSpot: {
        const At on = p.follow(spot, 40, kFloorArea), area = p.follow(on, 40, kArea);
        m.outline = outline_at(p, o, 48);
        if (!area || m.outline.empty()) return false;
        near_only(m);
        links::read_label(p, *on.o, 56, m.shift[0], m.shift[1], m.seen);
        m.kind = MarkerKind::Area;
        m.id = u32(*area.o, kId);
        m.name_text = u32(*area.o, 48);
        m.level = u32(*area.o, 64);
        const std::array<float, 2> c = middle(m.outline);
        m.pos[0] = c[0];
        m.pos[1] = c[1];
        return true;
    }
    default: return false;
    }
}

/// The lists of a page: where each is, and what it holds.
constexpr struct { uint32_t field, type; } kLists[] = {{112, kPointSpot}, {96, kHeartSpot},    {144, kHeroSpot},
                                                       {208, kMasterySpot}, {48, kAdventureSpot}, {128, kAreaSpot}};

} // namespace

bool links::marker_needs(uint32_t type) {
    switch (type) {
    case kMap: case kPoint: case kArea: case kHeart: case kTrack: case kMastery: case kFloorMap: case kFloorArea: case kFloorPoint: case kPage:
    case kAdventureSpot: case kHeartSpot: case kPointSpot: case kAreaSpot: case kHeroSpot: case kMasterySpot: case kIcon: return true;
    default: return false;
    }
}

bool links::read_label(const Packs& p, const Object& o, uint32_t field, float& x, float& y, float (&seen)[4]) {
    uint32_t at = 0;
    if (const castlemist::cntc::Ref* r = p.ref(o, field); r && !r->external && r->target_offset >= o.begin) at = r->target_offset - o.begin;
    if (!at || size_t{at} + 24 > o.bytes.size()) return false;
    float strong[4];
    for (uint32_t k = 0; k < 4; ++k) {
        strong[3 - k] = f32(o, at + 8 + 4 * k);   // the file goes from far to near
        if (!(strong[3 - k] >= 0 && strong[3 - k] <= 1)) return false;
    }
    x = static_cast<float>(static_cast<int32_t>(u32(o, at)));
    y = static_cast<float>(static_cast<int32_t>(u32(o, at + 4)));
    std::copy(std::begin(strong), std::end(strong), std::begin(seen));
    return true;
}

const char* marker_kind_name(MarkerKind k, bool many) {
    switch (k) {
    case MarkerKind::Waypoint: return many ? "Waypoints" : "Waypoint";
    case MarkerKind::Vista: return many ? "Vistas" : "Vista";
    case MarkerKind::Landmark: return many ? "Landmarks" : "Landmark";
    case MarkerKind::Special: return many ? "Special places" : "Special place";
    case MarkerKind::Heart: return many ? "Hearts" : "Heart";
    case MarkerKind::HeroPoint: return many ? "Hero points" : "Hero point";
    case MarkerKind::MasteryPoint: return many ? "Mastery points" : "Mastery point";
    case MarkerKind::Adventure: return many ? "Adventures" : "Adventure";
    case MarkerKind::Area: return many ? "Areas" : "Area";
    case MarkerKind::Route: return many ? "Routes" : "Route";
    case MarkerKind::Spectator: return many ? "Spectator views" : "Spectator view";
    }
    return "";
}

uint32_t marker_kind_icon(MarkerKind k) {
    switch (k) {
    case MarkerKind::Waypoint: return 157353;
    case MarkerKind::Vista: return 358415;
    case MarkerKind::Landmark: return 97461;
    case MarkerKind::Special: return 97461;
    case MarkerKind::Heart: return 102439;
    case MarkerKind::HeroPoint: return 156626;
    case MarkerKind::MasteryPoint: return 962063;
    case MarkerKind::Adventure: return 961368;
    case MarkerKind::Area:
    case MarkerKind::Route:
    case MarkerKind::Spectator: return 0;
    }
    return 0;
}

bool marker_has_link(MarkerKind k) {
    return k == MarkerKind::Waypoint || k == MarkerKind::Vista || k == MarkerKind::Landmark || k == MarkerKind::Special;
}

std::string marker_chat_link(const MapMarker& m) {
    return marker_has_link(m.kind) && m.id ? castlemist::chat::encode_id(0x04, m.id) : std::string();
}

std::vector<const MarkerMap*> MapMarkers::of_file(uint32_t map_file) const {
    std::vector<const MarkerMap*> out;
    for (const MarkerMap& m : maps)
        if (map_file && m.map_file == map_file) out.push_back(&m);
    std::stable_sort(out.begin(), out.end(), [](const MarkerMap* a, const MarkerMap* b) { return map_type_rank(a->type) < map_type_rank(b->type); });
    return out;
}

MarkerPack marker_part(cntc::Pack&& pack) {
    return links::part_of(std::move(pack), links::marker_needs);
}

const std::vector<MarkerAnchor>& known_marker_anchors() {
    static const std::vector<MarkerAnchor> anchors = {
        {15, MarkerKind::Waypoint, 247, 31758, 13042, -24583},     // Swamplost Haven Waypoint, Queensdale
        {50, MarkerKind::Waypoint, 1069, 32653, -22129, -4811},    // Diverse Ledges Waypoint, Lion's Arch
        {15, MarkerKind::Landmark, 137, 197446, 29818, -7384},     // Cliffwatch Camp
        {15, MarkerKind::Vista, 1385, 0, 37867, 18794},
        {50, MarkerKind::Vista, 1395, 0, -12421, -14557},
        {15, MarkerKind::Heart, 220, 45702, -38241, 12767},
        {17, MarkerKind::Heart, 205, 45686, 25742, -29708},
        {15, MarkerKind::HeroPoint, 0, 0, -29333, -3913},
        {34, MarkerKind::HeroPoint, 0, 0, 21779, 9058},
        {1052, MarkerKind::MasteryPoint, 43, 0, 23017, -1913},
        {1210, MarkerKind::MasteryPoint, 380, 0, -8933, 24712},
        {1052, MarkerKind::Adventure, 0, 0, 25199, 14224},
        {1045, MarkerKind::Adventure, 0, 0, 16997, 5048},
        {15, MarkerKind::Area, 60, 245143, 22031, 3321},           // Krytan Freeholds
        {50, MarkerKind::Area, 865, 331113, 7029, 11320},          // Eastern Ward
    };
    return anchors;
}

MapMarkers link_markers(std::vector<MarkerPack> packs, const std::vector<MarkerAnchor>& anchors) {
    return links::link_markers_in(Packs(std::move(packs)), anchors);
}

MapMarkers links::link_markers_in(const Packs& p, const std::vector<MarkerAnchor>& anchors, PageMarkers* of_page) {
    MapMarkers out;
    if (!p.usable()) {
        out.error = "the content database did not read";
        return out;
    }
    std::map<At, int> places;                          // spot -> its place in out.all, -1: not readable
    std::map<uint32_t, std::set<uint32_t>> of_map;     // map id -> places
    std::map<uint32_t, MarkerMap> maps;
    for (size_t k = 0; k < p.list.size(); ++k)
        for (const Object& page : p.list[k].objects) {
            if (page.type != kPage) continue;
            const At at{k, &page};
            const At map = p.follow(p.follow(at, 40, kFloorMap), 72, kMap);
            if (!map) continue;
            const uint32_t id = u32(*map.o, kId);
            MarkerMap& info = maps[id];
            info.map_id = id;
            info.map_file = p.file_at(*map.o, 104);
            info.type = u32(*map.o, 44);
            info.name_text = u32(*map.o, 360);
            for (const auto& list : kLists) {
                uint32_t n = 0;
                const size_t from = p.array(page, list.field, 8, n);
                for (uint32_t i = 0; i < n; ++i) {
                    const At spot = p.follow(at, static_cast<uint32_t>(from) + 8 * i, list.type);
                    if (!spot) continue;
                    const auto [it, fresh] = places.emplace(spot, -1);
                    if (fresh)
                        if (MapMarker m; read_spot(p, spot, m)) {
                            it->second = static_cast<int>(out.all.size());
                            out.all.push_back(std::move(m));
                        }
                    if (it->second < 0) continue;
                    of_map[id].insert(static_cast<uint32_t>(it->second));
                    if (of_page) (*of_page)[at].push_back(static_cast<uint32_t>(it->second));
                }
            }
        }
    for (auto& [id, m] : maps) {
        const auto on = of_map.find(id);
        if (on == of_map.end()) continue;
        m.markers.assign(on->second.begin(), on->second.end());
        std::stable_sort(m.markers.begin(), m.markers.end(), [&](uint32_t a, uint32_t b) {
            return std::pair(out.all[a].kind, out.all[a].id) < std::pair(out.all[b].kind, out.all[b].id);
        });
        out.maps.push_back(std::move(m));
    }
    std::array<int, kMarkerKinds> asked{}, found{};
    int all = 0, kept = 0;
    for (const MarkerAnchor& a : anchors) {
        const bool here = std::any_of(out.maps.begin(), out.maps.end(), [&](const MarkerMap& m) {
            return m.map_id == a.map_id && std::any_of(m.markers.begin(), m.markers.end(), [&](uint32_t i) {
                const MapMarker& x = out.all[i];
                return x.kind == a.kind && x.id == a.id && x.name_text == a.name_text && std::abs(x.pos[0] - a.x) < 1000 && std::abs(x.pos[1] - a.y) < 1000;
            });
        });
        const size_t k = static_cast<size_t>(a.kind);
        ++asked[k], ++all;
        found[k] += here, kept += here;
    }
    if (kept * 2 < all) {   // a patch can move a marker or two, not most
        out = {};
        if (of_page) of_page->clear();
        out.error = "the game changed how it keeps its map markers, so they cannot be read";
        return out;
    }
    const auto moved = [&](uint32_t i) {
        const size_t k = static_cast<size_t>(out.all[i].kind);
        return asked[k] > 0 && found[k] == 0;
    };
    for (MarkerMap& m : out.maps) std::erase_if(m.markers, moved);
    if (of_page)
        for (auto& [page, on] : *of_page) std::erase_if(on, moved);
    std::erase_if(out.maps, [](const MarkerMap& m) { return m.markers.empty(); });
    return out;
}

void name_markers(MapMarkers& markers, const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop) {
    const uint32_t per_file = texts.manifest.per_file;
    if (!per_file || !texts.read) return;
    std::map<uint32_t, std::vector<uint32_t>> by_file;   // so each text file is read once
    for (uint32_t i = 0; i < markers.all.size(); ++i)
        if (const uint32_t t = markers.all[i].name_text) by_file[t / per_file].push_back(i);
    const castlemist::skeys::Snapshot keys = castlemist::skeys::snapshot();
    for (const auto& [at, who] : by_file) {
        if (stop && stop()) return;
        std::vector<uint8_t> bytes;
        try {
            if (const uint32_t f = texts.manifest.file_of(at * per_file, texts.language)) bytes = texts.read(f);
        } catch (const std::exception&) {}   // those names stay unknown
        const std::vector<castlemist::strs::Record> records = castlemist::strs::records(bytes.data(), bytes.size());
        for (const uint32_t i : who) {
            MapMarker& m = markers.all[i];
            const uint32_t row = m.name_text % per_file;
            if (row >= records.size()) continue;
            std::wstring text = records[row].text;
            if (records[row].locked) {
                text = castlemist::skeys::decode_record_text(keys, bytes.data(), bytes.size(), static_cast<long long>(at) * per_file, row);
                m.locked = text.empty();
            }
            m.name = castlemist::cmap::clean_text_name(utf8(text));
        }
    }
}

std::vector<uint32_t> markers_of_file(const MapMarkers& markers, uint32_t map_file) {
    std::vector<uint32_t> out;
    std::set<uint32_t> in;
    for (const MarkerMap* map : markers.of_file(map_file)) {
        const size_t before = out.size();   // one map's own are all its own, however near each other
        for (const uint32_t i : map->markers) {
            const MapMarker& m = markers.all[i];
            const bool again = std::any_of(out.begin(), out.begin() + static_cast<ptrdiff_t>(before), [&](uint32_t j) {
                const MapMarker& o = markers.all[j];
                return o.kind == m.kind && std::hypot(o.pos[0] - m.pos[0], o.pos[1] - m.pos[1], o.pos[2] - m.pos[2]) < kSameSpot;
            });
            if (!again && in.insert(i).second) out.push_back(i);
        }
    }
    std::stable_sort(out.begin(), out.end(), [&](uint32_t a, uint32_t b) { return markers.all[a].kind < markers.all[b].kind; });
    return out;
}

std::vector<MapView> views_of_file(const MapMarkers& markers, uint32_t map_file) {
    std::vector<MapView> out;
    for (const MapView& v : markers.views)
        if (std::any_of(markers.maps.begin(), markers.maps.end(), [&](const MarkerMap& m) { return m.map_id == v.map_id && m.map_file == map_file; }))
            out.push_back(v);
    return out;
}

bool inside_outline(const std::vector<std::array<float, 2>>& c, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = c.size() - 1; i < c.size(); j = i++)
        if ((c[i][1] > y) != (c[j][1] > y) && x < (c[j][0] - c[i][0]) * (y - c[i][1]) / (c[j][1] - c[i][1]) + c[i][0]) in = !in;
    return in;
}

int marker_area_at(const std::vector<MapMarker>& all, const std::vector<uint32_t>& of, float x, float y) {
    int best = -1;
    float size = 0;
    for (const uint32_t i : of) {
        const MapMarker& m = all[i];
        if (m.kind != MarkerKind::Area || !inside_outline(m.outline, x, y)) continue;
        double area = 0;
        for (size_t k = 0; k < m.outline.size(); ++k) {
            const auto &a = m.outline[k], &b = m.outline[(k + 1) % m.outline.size()];
            area += (double(a[0]) - x) * (double(b[1]) - y) - (double(b[0]) - x) * (double(a[1]) - y);
        }
        const float s = static_cast<float>(std::abs(area));
        if (best < 0 || s < size) best = static_cast<int>(i), size = s;
    }
    return best;
}

}  // namespace castlemist::format
