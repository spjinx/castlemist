/// @file
/// @brief Reads the world map's markers (format/map_markers.h) out of an open archive.
/// @ingroup world
#pragma once

#include "castlemist/format/map_markers.h"
#include "castlemist/format/map_routes.h"
#include "castlemist/format/vista_flights.h"
#include "castlemist/native/gw2dat.h"

#include <functional>

namespace castlemist::world {

/// @brief The markers of every map, with their names. Reads and unpacks all content packs (some
///        300 MB, a few seconds) on @p threads threads, so call it on a worker; it only reads
///        @p dat. The packs are found by file id: no index is needed.
/// @param stop asked between packs and text files; true gives up and returns nothing.
/// @param routes also the ways of the guide arrows (map_routes.h), from the same reading.
/// @param flights also which cutscenes are flights of vistas (vista_flights.h), from the same reading.
castlemist::format::MapMarkers read_map_markers(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop = {},
                                               castlemist::format::MapRoutes* routes = nullptr,
                                               castlemist::format::FlightFiles* flights = nullptr);

} // namespace castlemist::world
