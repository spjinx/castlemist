/// @file
/// @brief Reads what the game's paged pictures are (format/map_pictures.h) out of an open archive.
/// @ingroup world
#pragma once

#include "castlemist/format/map_pictures.h"
#include "castlemist/native/gw2dat.h"

#include <functional>
#include <vector>

namespace castlemist::world {

/// @brief The world map's floors, the buildings' insides and the terrain's paint, with their names
///        and the textures of their pages. Reads all content packs (some 300 MB) and the start of
///        every map file on @p threads threads, several seconds, so call it on a worker; it only
///        reads @p dat.
/// @param stop asked between files; true gives up and returns nothing.
/// @param map_files map files the caller knows of, besides the ones the content packs name.
///
/// The map files need the struct template (format/struct_template.h). Without it the terrain's
/// pictures are missing and MapPictures::error says so.
castlemist::format::MapPictures read_map_pictures(Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop = {},
                                                  const std::vector<uint32_t>& map_files = {});

} // namespace castlemist::world
