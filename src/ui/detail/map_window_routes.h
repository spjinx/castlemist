/// @file
/// @brief The ways of the game's guide arrows (format/map_routes.h) among the Map window's markers.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include "castlemist/format/map_routes.h"
#include "detail/map_window_markers.h"

namespace castlemist::ui {

/// @brief Adds @p net to @p set: one line in the view for each kind of way and one for the points, and a row
///        for every way and point, which the pointer finds. The marker list leaves these rows out.
void add_routes(MapWinMarkerSet& set, const castlemist::format::RouteNet& net);

} // namespace castlemist::ui
