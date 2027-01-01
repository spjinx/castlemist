/// @file
/// @brief Finds the flights of all vistas (format/vista_flights.h) in an open archive.
/// @ingroup world
#pragma once

#include "castlemist/format/vista_flights.h"
#include "castlemist/native/gw2dat.h"

#include <functional>
#include <string>

namespace castlemist::world {

/// "ValleyHill" and "Valley" of "Map\Valley\ValleyHill\ValleyHill.amap2".
void flight_map_names(const std::wstring& path, std::string& map, std::string& folder);

/// @brief Reads the cutscenes of @p files (some 560, a megabyte in all) and pairs them with the vistas
///        of @p markers. Runs on @p threads threads; call it on a worker.
/// @param stop asked between files; true gives up and returns nothing.
castlemist::format::VistaFlights read_vista_flights(Gw2Dat& dat, const castlemist::format::MapMarkers& markers,
                                                    const castlemist::format::FlightFiles& files, unsigned threads,
                                                    const std::function<bool()>& stop = {});

} // namespace castlemist::world
