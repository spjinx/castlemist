/// @file
/// @brief The routes in the Map window (detail/map_window_routes.h).

#include "detail/map_window_routes.h"

#include "detail/app_state.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace castlemist::ui {

namespace fmt = castlemist::format;
namespace cr = castlemist::render;
using fmt::RouteKind;
using fmt::RoutePointKind;

namespace {

constexpr float kOverGround = 30;                 // the points lie on the ground to the unit
constexpr float kArrow = 130, kUnitsPerMetre = 39.37f;
constexpr uint8_t kKind = static_cast<uint8_t>(fmt::MarkerKind::Route);
using Point = std::array<float, 3>;

std::array<float, 3> color_of(RouteKind k) {
    switch (k) {
    case RouteKind::Main: return {0.25f, 0.95f, 0.50f};
    case RouteKind::OneWay: return {1.0f, 0.50f, 0.12f};
    case RouteKind::Carried: return {0.90f, 0.45f, 1.0f};
    case RouteKind::Side: break;
    }
    return {0.45f, 0.75f, 1.0f};
}

const char* point_name(RoutePointKind k) {
    switch (k) {
    case RoutePointKind::Main: return "Point on a main way";
    case RoutePointKind::Gate: return "Point at a gate or lift";
    case RoutePointKind::Plain: break;
    }
    return "Point on a side way";
}

cr::WorldMarkerLine line(const std::array<float, 3>& color, int marker) {
    cr::WorldMarkerLine l;
    l.marker = marker;
    l.kind = kKind;
    std::copy(color.begin(), color.end(), l.color);
    l.apart = true;
    l.quiet = marker >= 0;
    l.strength = 0.85f;
    return l;
}

} // namespace

void add_routes(MapWinMarkerSet& set, const fmt::RouteNet& net) {
    if (net.links.empty()) return;
    auto draw = set.draw ? std::make_shared<cr::WorldMarkerSet>(*set.draw) : std::make_shared<cr::WorldMarkerSet>();
    const auto over = [](const float* p) { return Point{p[0], p[1], p[2] - kOverGround}; };
    // A row, its name in the view and its line for the pointer.
    const auto add = [&](std::string name, std::string note, const Point& at, const std::array<float, 3>& color, std::vector<Point> pieces, float width) {
        const int row = static_cast<int>(set.rows.size());
        MapWinMarkerRow r;
        r.kind = fmt::MarkerKind::Route;
        r.name = std::move(name);
        r.note = std::move(note);
        std::copy(at.begin(), at.end(), r.pos);
        cr::WorldMarker m;
        std::copy(at.begin(), at.end(), m.pos);
        m.kind = kKind;
        m.quiet = true;
        m.label = utf8_to_wide(r.name + ", " + r.note);
        draw->markers.push_back(std::move(m));
        set.rows.push_back(std::move(r));
        cr::WorldMarkerLine l = line(color, row);
        l.points = std::move(pieces);
        l.width = width;
        draw->lines.push_back(std::move(l));
    };

    std::array<cr::WorldMarkerLine, fmt::kRouteKinds> all;
    for (size_t k = 0; k < all.size(); ++k) all[k] = line(color_of(static_cast<RouteKind>(k)), -1);
    all[static_cast<size_t>(RouteKind::Main)].width = 1.5f;
    std::vector<int> ways(net.points.size());
    for (const fmt::RouteLink& l : net.links) {
        const fmt::RoutePoint &a = net.points[l.from], &b = net.points[l.to];
        ++ways[l.from], ++ways[l.to];
        std::vector<Point> path{over(a.pos)};
        for (const Point& p : l.line) path.push_back(over(p.data()));
        path.push_back(over(b.pos));
        std::vector<Point> pieces;
        size_t longest = 0;
        float len = 0;
        for (size_t k = 0; k + 1 < path.size(); ++k) {
            pieces.push_back(path[k]);
            pieces.push_back(path[k + 1]);
            const float d = std::hypot(path[k + 1][0] - path[k][0], path[k + 1][1] - path[k][1]);
            if (d > len) len = d, longest = k;
        }
        const Point &p = path[longest], &q = path[longest + 1];
        const Point mid{(p[0] + q[0]) / 2, (p[1] + q[1]) / 2, (p[2] + q[2]) / 2};
        if (l.kind == RouteKind::OneWay && len > 1) {   // an arrow head in the middle of its longest piece
            const Point d{(q[0] - p[0]) / len, (q[1] - p[1]) / len, (q[2] - p[2]) / len};
            const float s = std::min(kArrow, len / 2);
            for (const float side : {-0.6f, 0.6f}) {
                pieces.push_back(mid);
                pieces.push_back({mid[0] - s * (d[0] + side * d[1]), mid[1] - s * (d[1] - side * d[0]), mid[2] - s * d[2]});
            }
        }
        auto& batch = all[static_cast<size_t>(l.kind)];
        batch.points.insert(batch.points.end(), pieces.begin(), pieces.end());
        std::string note = std::to_string(std::lround(net.length(l) / kUnitsPerMetre)) + " m";
        if (a.floor != b.floor) note += ", from floor " + std::to_string(a.floor) + " to " + std::to_string(b.floor);
        add(fmt::route_kind_name(l.kind), std::move(note), mid, color_of(l.kind), std::move(pieces), batch.width);
    }
    cr::WorldMarkerLine dots = line({1, 1, 1}, -1);
    dots.width = 3;
    for (size_t i = 0; i < net.points.size(); ++i) {
        const fmt::RoutePoint& p = net.points[i];
        if (!ways[i]) continue;   // nothing leads there
        const Point at = over(p.pos);
        dots.points.push_back(at);
        dots.points.push_back(at);
        add(point_name(p.kind), "floor " + std::to_string(p.floor) + ", " + std::to_string(ways[i]) + (ways[i] == 1 ? " way" : " ways"), at, {1, 1, 1},
            {at, at}, dots.width);
    }
    for (cr::WorldMarkerLine& l : all)
        if (!l.points.empty()) draw->lines.push_back(std::move(l));
    draw->lines.push_back(std::move(dots));   // over the ways
    set.counts[kKind] = static_cast<int>(net.links.size());
    set.maps = std::max(set.maps, net.maps.size());
    set.draw = std::move(draw);
}

} // namespace castlemist::ui
