/// @file
/// @brief The world map's markers of an open archive (castlemist/world/map_markers.h).

#include "castlemist/world/map_markers.h"

#include "castlemist/format/content_text_names.h"
#include "content_packs.h"

#include <vector>

namespace castlemist::world {

namespace fmt = castlemist::format;

fmt::MapMarkers read_map_markers(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop, fmt::MapRoutes* routes,
                                fmt::FlightFiles* flights) {
    std::vector<fmt::RoutePack> ways(routes ? kMostPacks : 0);
    std::vector<std::vector<fmt::MapView>> views(kMostPacks);
    std::vector<fmt::FlightPack> flown(flights ? kMostPacks : 0);
    auto packs = read_packs(dat, threads, stop, [&](castlemist::cntc::Pack&& p, const std::vector<uint8_t>& bytes, size_t i) {
        views[i] = fmt::views_of_pack(p);
        if (routes) ways[i] = fmt::route_part(p, bytes);
        if (flights) flown[i] = fmt::flight_part(p);
        return fmt::marker_part(std::move(p));
    });
    if (!packs) return {};
    if (routes) *routes = fmt::link_routes(std::move(ways));
    if (flights) *flights = fmt::link_flights(flown);
    fmt::MapMarkers out = fmt::link_markers(std::move(*packs));
    out.views = fmt::join_views(std::move(views));
    if (!out.maps.empty()) fmt::name_markers(out, castlemist::cmap::text_source_of(dat), stop);
    return out;
}

} // namespace castlemist::world
