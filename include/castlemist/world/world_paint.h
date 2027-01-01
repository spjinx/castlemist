/// @file
/// @brief Draws the world map in square tiles: the land with the game's own water, the painted map
///        where no map is, the insides of buildings, borders and floor shapes.
/// @ingroup world
///
/// A tile is ready to show: everything but names and markers is in it. Tiles of one level share no
/// pixel and leave no gap. Coordinates are units of the world map (format/world_map.h).
#pragma once

#include "castlemist/world/world_map.h"

#include <atomic>
#include <compare>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::world {

inline constexpr int kWorldTileSide = 512;   ///< pixels a side
inline constexpr size_t kWorldTileBytes = size_t{4} * kWorldTileSide * kWorldTileSide;
inline constexpr int kWorldTopLevel = 8;     ///< the whole of Tyria is one tile

struct WorldTile {
    int set = 0;     ///< whose pictures: zoom 0 to 3 of the floor
    int level = 0;   ///< a pixel is 2^level units
    int x = 0, y = 0;
    auto operator<=>(const WorldTile&) const = default;
};

/// The pictures the game shows at a zoom: the whole step nearest to it.
int world_picture_set(double zoom);
/// The level whose pixels are about as large as the screen's: from three fifths of a screen pixel to a little over one.
int world_tile_level(double units_per_px);
castlemist::format::WorldRect world_tile_rect(const WorldTile& t);
/// The tiles of @p level that touch @p view inside @p bounds, the nearest to the view's middle first.
std::vector<WorldTile> world_tiles_in(const castlemist::format::WorldRect& bounds, const castlemist::format::WorldRect& view, int set, int level);

struct WorldLayers {
    bool insides = true;    ///< the insides of buildings on this floor, up close (level 0 and 1)
    bool borders = false;   ///< borders of maps and areas
    bool shapes = false;    ///< where the maps' own floors and buildings are (their `area` chunk), up to level 2
    bool operator==(const WorldLayers&) const = default;
};

/// @brief Fills @p label (@p w x @p h) with @p value inside the outline (even-odd rule, at pixel middles).
///        @p outline is in pixels.
void fill_outline(const std::vector<std::array<double, 2>>& outline, uint32_t value, uint32_t* label, int w, int h);

/// Draws tiles of one world map. Its functions may run on several threads at once.
class WorldPainter {
public:
    WorldPainter(std::shared_ptr<Gw2Dat> dat, std::shared_ptr<const castlemist::format::WorldMap> map);
    ~WorldPainter();
    WorldPainter(const WorldPainter&) = delete;
    WorldPainter& operator=(const WorldPainter&) = delete;

    /// @brief One tile into @p rgba (kWorldTileBytes, solid). False when @p cancel became true.
    /// @p missing counts pictures or pages that could not be read.
    bool paint(size_t floor, const WorldTile& tile, const WorldLayers& layers, uint8_t* rgba,
               const std::atomic<bool>* cancel = nullptr, int* missing = nullptr) const;

    /// @brief A piece of a floor as one picture: @p at in units, a pixel is 2^@p level units.
    bool paint_piece(size_t floor, const castlemist::format::WorldRect& at, int set, int level, const WorldLayers& layers,
                     unsigned threads, std::vector<uint8_t>& rgba, int& width, int& height, int* missing = nullptr) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace castlemist::world
