/// @file
/// @brief What the game's paged pictures (PIMG files) are: the world map's floors, the insides
///        of buildings and the terrain's paint, with a name for each, read from the archive alone.
///        And how the game draws the floors, whose alpha is the depth of the water.
/// @ingroup format
///
/// docs/research/gw2-engine-world-map.md, sections 3 and 4, says how it was found. In short:
///
///     275 a floor of the world map: its number, its name, and up to 12 pictures
///     283 a map's page on a floor -> 277 -> 45 the map
///      `- 286 a building's inside: its picture and its floor
///     a map file's trn chunk: the picture its terrain is painted with
///
/// A patch can move a field, so link_map_pictures() looks for pictures it knows and gives
/// nothing when most are not where they were, rather than wrong names.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/format/map_markers.h"   // MarkerPack: the part of a content pack to keep

namespace castlemist::format {

// ------------------------------------------------------------------ water --

/// @brief Paints one pixel of an explored floor picture as the game's map shader does: the alpha
///        is the depth of the water (0 land, 255 deep), never see-through. Land keeps its
///        colour; from about 0.3 on the water hides the ground. The result is solid.
void paint_map_water(uint8_t* rgba);
/// The same for @p pixels RGBA8 pixels.
void paint_map_water(uint8_t* rgba, size_t pixels);

// --------------------------------------------------------------- pictures --

enum class MapPictureKind : uint8_t {
    Explored,    ///< a floor as explored land shows it. Its alpha is water depth
    Unexplored,  ///< a floor before it is explored; the same few files for all
    Plain,       ///< the plain picture floors use in place of the unexplored ones
    Cloud,       ///< clouds over the unexplored land
    Inside,      ///< a building's inside, laid over the map while you stand in it
    Terrain,     ///< what a map's ground is painted with: blend weights, not a picture
};
inline constexpr size_t kMapPictureKinds = 6;
/// "explored", "not explored", "plain", "clouds", "inside a building", "terrain".
const char* map_picture_kind_name(MapPictureKind k);

struct MapPicture {
    static constexpr uint8_t kBackdrop = 0xff;   ///< zoom: the coarse picture under everything
    static constexpr uint8_t kNoZoom = 0xfe;     ///< zoom: this kind has none

    uint32_t file = 0;
    MapPictureKind kind = MapPictureKind::Explored;
    uint8_t zoom = kNoZoom;   ///< floors: zoom 0 is the finest, 3 the coarsest
    int32_t floor = 0;        ///< floors and insides; may be below zero
    uint32_t map = 0;         ///< insides and terrain: a map id; 0 when not known
    uint32_t uses = 1;        ///< how many floors, buildings or maps use the file
    std::string place;        ///< "Tyria (Surface)", "Divinity's Reach"; "" when it has no name
    std::string name;         ///< "Tyria (Surface), explored, zoom 1"

    /// Whether the alpha is the depth of the water, so that it is drawn with paint_map_water().
    bool water() const { return kind == MapPictureKind::Explored; }
};

/// Every paged picture that is known, by file id. Never changes once built.
class MapPictures {
public:
    MapPictures() = default;
    /// @p pages: {a page's texture, its picture's file}. A texture two pictures share stays with the first.
    MapPictures(std::vector<MapPicture> pictures, std::vector<std::pair<uint32_t, uint32_t>> pages);

    const std::vector<MapPicture>& all() const { return pictures_; }
    bool empty() const { return pictures_.empty(); }
    const MapPicture* find(uint32_t file) const;
    /// The picture a texture is a page of, or nullptr.
    const MapPicture* of_page(uint32_t texture) const;
    const std::vector<std::pair<uint32_t, uint32_t>>& pages() const { return pages_; }

    /// How many string keys (strs_keys.h) were loaded when the names were read.
    size_t string_keys = 0;
    std::string error;   ///< why there are none

private:
    std::vector<MapPicture> pictures_;                     // by file
    std::vector<std::pair<uint32_t, uint32_t>> pages_;     // by texture
};

/// The part of a content pack this needs. Threads may read packs side by side.
MarkerPack map_picture_part(castlemist::cntc::Pack&& pack);

/// A picture that must be found where it was.
struct MapPictureAnchor {
    uint32_t file = 0;
    MapPictureKind kind = MapPictureKind::Explored;
    uint8_t zoom = MapPicture::kNoZoom;
    int32_t floor = 0;
};
const std::vector<MapPictureAnchor>& known_picture_anchors();

/// What the content packs say, before the texts are read.
struct MapPictureLinks {
    struct Use {
        uint32_t file = 0;
        MapPictureKind kind = MapPictureKind::Explored;
        uint8_t zoom = MapPicture::kNoZoom;
        int32_t floor = 0;
        uint32_t map = 0;     ///< insides: the map's id
        uint32_t text = 0;    ///< the floor's or the map's name
        uint32_t world = 0;   ///< floors: the world's width in units; tells the Mists' floors from Tyria's
    };
    std::vector<Use> uses;
    struct Map {
        uint32_t map = 0, file = 0, type = 0xff, text = 0;
    };
    std::vector<Map> maps;   ///< every map, for the terrain pictures
    std::string error;
};
MapPictureLinks link_map_pictures(std::vector<MarkerPack> packs, const std::vector<MapPictureAnchor>& anchors = known_picture_anchors());

/// @brief Names them. @p terrain: {a map file, its terrain picture}. @p rest: files that are
///        paged pictures of two layers, terrain paint too, whose map did not say so.
/// @p stop is asked before each text file.
MapPictures name_map_pictures(const MapPictureLinks& links, const std::vector<std::pair<uint32_t, uint32_t>>& terrain,
                              const std::vector<uint32_t>& rest, std::vector<std::pair<uint32_t, uint32_t>> pages,
                              const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop = {});

/// What a list calls the picture: its name, and "  (+130)" when others use the same file.
std::string map_picture_label(const MapPicture& p);

/// The table as a small text file, for the archive @p revision (db::ArchiveIdentity).
std::string map_pictures_text(const MapPictures& pictures, const std::string& revision);
/// Reads it back; empty when @p text is of another revision, another version or damaged.
MapPictures parse_map_pictures(const std::string& text, const std::string& revision);

/// The open archive's pictures, for whoever draws one: never null, empty until they are read.
/// Safe from any thread.
std::shared_ptr<const MapPictures> loaded_map_pictures();
void set_loaded_map_pictures(std::shared_ptr<const MapPictures> pictures);

}  // namespace castlemist::format
