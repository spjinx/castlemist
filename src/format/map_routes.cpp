/// @file
/// @brief The ways of the game's guide arrows (castlemist/format/map_routes.h).

#include "castlemist/format/map_routes.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/format/map_names.h"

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

// Content types and their fields: docs/research/gw2-map-routes.md.
constexpr uint32_t kMap = 45, kLink = 306, kPoint = 307;
constexpr uint32_t kNone = ~0u;

float f32(const cntc::Pack& p, const cntc::Object& o, uint32_t at) {
    float v = std::numeric_limits<float>::quiet_NaN();
    if (const uint64_t from = uint64_t{o.begin} + at; from + 4 <= std::min<uint64_t>(o.end, p.content.size())) std::memcpy(&v, p.content.data() + from, 4);
    return v;
}

const cntc::Ref* ref(const cntc::Object& o, uint32_t field) {
    const auto it = std::find_if(o.refs.begin(), o.refs.end(), [&](const cntc::Ref& r) { return r.field == field && !r.external; });
    return it == o.refs.end() ? nullptr : &*it;
}

float apart(const std::array<float, 3>& a, const std::array<float, 3>& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
std::array<float, 3> place(const RoutePoint& p) { return {p.pos[0], p.pos[1], p.pos[2]}; }

/// The line of a link: +56 leads to a {pointer, count} in the link's own bytes.
std::vector<std::array<float, 3>> line_of(const cntc::Pack& p, const cntc::Object& o) {
    std::vector<std::array<float, 3>> out;
    const cntc::Ref* head = ref(o, 56);
    if (!head || head->target_offset < o.begin || head->target_offset >= o.end) return out;
    const uint32_t at = head->target_offset - o.begin;
    const cntc::Ref* list = ref(o, at);
    const uint32_t n = p.u32(o, at + 8);
    if (!list || list->target_offset < o.begin || list->target_offset > o.end || (o.end - list->target_offset) / 12 < n) return out;
    const uint32_t from = list->target_offset - o.begin;
    for (uint32_t i = 0; i < n; ++i) {
        const std::array<float, 3> c{f32(p, o, from + 12 * i), f32(p, o, from + 12 * i + 4), f32(p, o, from + 12 * i + 8)};
        if (std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2])) out.push_back(c);
    }
    return out;
}

} // namespace

const char* route_kind_name(RouteKind k, bool many) {
    switch (k) {
    case RouteKind::Side: return many ? "Side ways" : "Side way";
    case RouteKind::Main: return many ? "Main ways" : "Main way";
    case RouteKind::OneWay: return many ? "One-way drops" : "One-way drop";
    case RouteKind::Carried: return many ? "Lifts and gates" : "Lift or gate";
    }
    return "";
}

float RouteNet::length(const RouteLink& l) const {
    std::array<float, 3> at = place(points[l.from]);
    float sum = 0;
    for (const auto& c : l.line) sum += apart(at, c), at = c;
    return sum + apart(at, place(points[l.to]));
}

const RouteNet* MapRoutes::of_map(uint32_t map_id) const {
    for (const RouteNet& n : nets)
        if (std::any_of(n.maps.begin(), n.maps.end(), [&](const RouteNet::Map& m) { return m.map_id == map_id; })) return &n;
    return nullptr;
}

RouteNet MapRoutes::of_file(uint32_t map_file) const {
    struct Has {
        const RouteNet* net;
        int rank;
    };
    std::vector<Has> on;
    RouteNet out;
    for (const RouteNet& n : nets) {
        int rank = std::numeric_limits<int>::max();
        for (const RouteNet::Map& m : n.maps)
            if (map_file && m.map_file == map_file) rank = std::min(rank, map_type_rank(m.type)), out.maps.push_back(m);
        if (rank != std::numeric_limits<int>::max()) on.push_back({&n, rank});
    }
    std::stable_sort(on.begin(), on.end(), [](const Has& a, const Has& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.net->points.size() > b.net->points.size();
    });
    std::set<std::pair<uint32_t, uint32_t>> pairs;
    for (const Has& h : on) {
        const size_t before = out.points.size();
        std::vector<uint32_t> to;   // this net's points in `out`
        for (const RoutePoint& p : h.net->points) {
            size_t best = before;
            float near_ = kSameRoutePoint;
            for (size_t i = 0; i < before; ++i)
                if (const float d = apart(place(out.points[i]), place(p)); d < near_) near_ = d, best = i;
            if (best == before) best = out.points.size(), out.points.push_back(p);
            to.push_back(static_cast<uint32_t>(best));
        }
        std::set<std::pair<uint32_t, uint32_t>> mine;
        for (RouteLink l : h.net->links) {
            l.from = to[l.from];
            l.to = to[l.to];
            const auto pair = std::minmax(l.from, l.to);
            if (l.from == l.to || pairs.contains(pair)) continue;
            mine.insert(pair);
            out.links.push_back(std::move(l));
        }
        pairs.merge(mine);
    }
    return out;
}

RoutePack route_part(const cntc::Pack& pack, std::span<const uint8_t> bytes) {
    RoutePack out;
    out.file_id = pack.file_id;
    out.file_refs = pack.file_refs;
    if (!pack.file_refs.empty())
        if (const auto meta = cschema::parse_content_metadata(bytes); meta && meta->namespaces)
            for (const cschema::ContentNamespace& n : *meta->namespaces) {
                std::string code;
                for (const char16_t c : n.name_code) code += c < 0x80 ? static_cast<char>(c) : '?';
                out.folders.emplace_back(std::move(code), n.parent_index.value_or(kNone));
            }
    for (const cntc::Object& o : pack.objects) {
        if (o.type == kPoint) {
            RoutePack::Point p;
            p.begin = o.begin;
            p.folder = o.namespace_index;
            p.kind = pack.u32(o, 56);
            p.at.floor = pack.u32(o, 40);
            for (uint32_t k = 0; k < 3; ++k) p.at.pos[k] = f32(pack, o, 44 + 4 * k);
            p.at.kind = static_cast<RoutePointKind>(std::min(p.kind, 2u));
            out.points.push_back(p);
        } else if (o.type == kLink) {
            RoutePack::Link l;
            l.folder = o.namespace_index;
            const cntc::Ref *a = ref(o, 40), *b = ref(o, 48);
            l.a = a ? a->target_offset : kNone;
            l.b = b ? b->target_offset : kNone;
            l.way = pack.u32(o, 64);
            l.line = line_of(pack, o);
            out.links.push_back(std::move(l));
        } else if (o.type == kMap) {
            RoutePack::Map m;
            m.map_id = pack.u32(o, 40);
            m.type = pack.u32(o, 44);
            for (const auto& [field, slot] : o.files)
                if (field == 104) m.file_slot = slot;
            for (const auto& [field, text] : o.strings)
                if (field == 216) m.folder = text;
            if (!m.folder.empty()) out.maps.push_back(std::move(m));
        }
    }
    return out;
}

MapRoutes link_routes(std::vector<RoutePack> packs) {
    MapRoutes out;
    const auto root = std::find_if(packs.begin(), packs.end(), [](const RoutePack& p) { return !p.folders.empty(); });
    if (root == packs.end()) {
        out.error = "the content database did not read";
        return out;
    }
    const auto& folders = root->folders;

    // A map names its folder by the code alone; a code that two folders have names neither.
    std::unordered_map<std::string, uint32_t> row_of;
    for (uint32_t i = 0; i < folders.size(); ++i)
        if (const auto [it, fresh] = row_of.try_emplace(folders[i].first, i); !fresh) it->second = kNone;
    std::map<uint32_t, std::vector<RouteNet::Map>> maps_in;
    for (const RoutePack& p : packs)
        for (const RoutePack::Map& m : p.maps)
            if (const auto it = row_of.find(m.folder); it != row_of.end() && it->second != kNone)
                maps_in[it->second].push_back({m.map_id, m.file_slot < root->file_refs.size() ? root->file_refs[m.file_slot] : 0, m.type});
    const auto map_folder = [&](uint32_t f) {
        for (size_t steps = 0; f < folders.size() && steps < folders.size(); ++steps, f = folders[f].second)
            if (maps_in.contains(f)) return f;
        return kNone;
    };

    std::map<uint32_t, RouteNet> nets;   // by the map's folder
    size_t good = 0, all = 0;
    for (const RoutePack& p : packs) {
        struct Where {
            uint32_t folder, place;
        };
        std::unordered_map<uint32_t, Where> points;   // by begin
        const auto usable = [](const RoutePoint& q) {
            return std::all_of(q.pos, q.pos + 3, [](float v) { return std::isfinite(v) && std::abs(v) < 1e6f; });
        };
        for (const RoutePack::Point& q : p.points) {
            ++all;
            if (q.kind > 2 || q.at.floor > 255 || !usable(q.at)) continue;
            ++good;
            const uint32_t f = map_folder(q.folder);
            if (f == kNone) continue;
            auto& to = nets[f].points;
            points[q.begin] = {f, static_cast<uint32_t>(to.size())};
            to.push_back(q.at);
        }
        for (const RoutePack::Link& l : p.links) {
            const auto a = points.find(l.a), b = points.find(l.b);
            if (a == points.end() || b == points.end() || a->second.folder != b->second.folder) continue;
            RouteNet& net = nets[a->second.folder];
            RouteLink k{a->second.place, b->second.place, RouteKind::Side, l.line};
            if (k.from == k.to) continue;   // the game has some; they lead nowhere
            const RoutePoint &x = net.points[k.from], &y = net.points[k.to];
            ++all;
            const bool leads = l.way <= 2 && (l.line.empty() || apart(place(x), l.line.front()) + apart(place(y), l.line.back()) <=
                                                                    apart(place(y), l.line.front()) + apart(place(x), l.line.back()));
            good += leads;
            if (l.way > 2) continue;
            if (l.way) k.kind = RouteKind::OneWay;
            else if (x.kind == RoutePointKind::Gate && y.kind == RoutePointKind::Gate) k.kind = RouteKind::Carried;
            else if (x.kind != RoutePointKind::Plain && y.kind != RoutePointKind::Plain) k.kind = RouteKind::Main;
            if (!leads) std::reverse(k.line.begin(), k.line.end());   // a few run the other way round
            if (l.way == 2) {
                std::swap(k.from, k.to);
                std::reverse(k.line.begin(), k.line.end());
            }
            net.links.push_back(std::move(k));
        }
    }
    if (good * 10 < all * 9 || (all && nets.empty())) {
        out.error = "the game changed how it keeps its routes, so they cannot be read";
        return out;
    }
    for (auto& [folder, net] : nets) {
        net.maps = maps_in[folder];
        std::sort(net.maps.begin(), net.maps.end(), [](const auto& a, const auto& b) { return a.map_id < b.map_id; });
        if (!net.links.empty()) out.nets.push_back(std::move(net));
    }
    std::sort(out.nets.begin(), out.nets.end(), [](const RouteNet& a, const RouteNet& b) { return a.maps[0].map_id < b.maps[0].map_id; });
    return out;
}

}  // namespace castlemist::format
