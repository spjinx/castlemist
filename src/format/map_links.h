/// @file
/// @brief What the readers of the world map share (map_markers.cpp, map_pictures.cpp, world_map.cpp).
///        Internal to src/format/.
#pragma once

#include "castlemist/format/map_pictures.h"
#include "pack_links.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::format::links {

/// The content types the markers need.
bool marker_needs(uint32_t type);

/// Each page of the world map (type 283) and its markers, as places in MapMarkers::all.
using PageMarkers = std::map<At, std::vector<uint32_t>>;
/// link_markers() on packs that are already linked. @p of_page: also which page each marker is on.
MapMarkers link_markers_in(const Packs& p, const std::vector<MarkerAnchor>& anchors, PageMarkers* of_page = nullptr);

/// The record a name of the world map points to: a spot (or a shift), and how strongly the name
/// shows at zoom 0, 1, 2 and 3. False when there is none or its numbers make no sense.
bool read_label(const Packs& p, const Object& o, uint32_t field, float& x, float& y, float (&seen)[4]);

/// A floor's pictures: where each is and what it is. +152 serves zoom 0 and 1.
struct FloorPicture { uint32_t field; MapPictureKind kind; uint8_t zoom; };
inline constexpr FloorPicture kFloorPictures[] = {
    {184, MapPictureKind::Explored, 0},   {160, MapPictureKind::Explored, 1},   {176, MapPictureKind::Explored, 2},
    {144, MapPictureKind::Explored, 3},   {104, MapPictureKind::Explored, MapPicture::kBackdrop},
    {152, MapPictureKind::Unexplored, 0}, {168, MapPictureKind::Unexplored, 2}, {136, MapPictureKind::Unexplored, 3},
    {112, MapPictureKind::Unexplored, MapPicture::kBackdrop},
    {192, MapPictureKind::Plain, MapPicture::kNoZoom},
    {120, MapPictureKind::Cloud, MapPicture::kNoZoom}, {128, MapPictureKind::Cloud, MapPicture::kNoZoom}};

/// The texts of @p wanted as names of places (clean_map_name). @p stop is asked before each text file.
std::map<uint32_t, std::string> read_texts(const std::set<uint32_t>& wanted, const castlemist::cmap::TextSource& texts,
                                           const std::function<bool()>& stop);

} // namespace castlemist::format::links
