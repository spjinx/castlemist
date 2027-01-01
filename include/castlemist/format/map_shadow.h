/// @file
/// @brief A map's baked sun shadow (`mpsd` packfile, chunk `shad`,
///        docs/research/gw2-map-shadows.md): the header and tile table read with
///        every bound checked, the tiles decoded into one depth picture, and
///        that picture as RGBA8 for the image viewer.
///
/// The file is a depth map seen from the sun, cut into tiles (64 x 64 in every
/// retail file). A tile is either one float for the whole tile, or a CmpDecompress
/// Method 0 stream that unpacks to {float lo, float hi, u16 delta[w * h]}.
/// Needs no struct template: the chunk layout is fixed.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::format {

/// @brief One entry of the tile table.
struct MapShadowTile {
    uint32_t mode = 0;    ///< `compressionMode`: 0 one float, 2 a Method 0 stream
    uint32_t size = 0;    ///< bytes stored
    size_t offset = 0;    ///< where they start in the file (checked to lie inside it)
};

/// @brief An `mpsd` file's `shad` chunk: everything but the pixels.
struct MapShadow {
    uint16_t version = 0;              ///< chunk version (0 or 1; retail files are all 1)
    int pointer_size = 4;              ///< 4 or 8, from the packfile header
    uint32_t width = 0, height = 0;    ///< `shadowDims`, in pixels
    uint32_t tile_width = 0, tile_height = 0;   ///< `tileDims`
    uint32_t columns = 0, rows = 0;    ///< the tile grid: width / tile_width, height / tile_height
    /// `worldToShadow`, 16 floats as stored. A map-space point p = (x, y, z, 1) as a
    /// row vector times this matrix gives (u, v, depth, 1): u and v in -1..1 (v up),
    /// depth in 0..1 from the sun.
    float world_to_shadow[16] = {};
    float s[2] = {}, t[2] = {}, u[2] = {};   ///< the baked box along the sun's right, up and forward axes
    bool has_light = false;                   ///< version 1 and up: the three vectors below
    float eye[3] = {}, dir[3] = {}, up[3] = {};
    std::vector<MapShadowTile> tiles;         ///< columns * rows, row by row from the top
    size_t flat_tiles = 0;                    ///< mode 0
    size_t packed_tiles = 0;                  ///< mode 2
    /// Why the file did not read; empty when it did. When set, @ref tiles is empty.
    std::string error;

    bool ok() const { return error.empty(); }
    /// A file that reads but holds no picture (no size or no tiles).
    bool empty() const { return width == 0 || height == 0 || tiles.empty(); }
};

/// @brief Read the `shad` chunk's header and tile table. Never throws and never
///        reads outside @p data: a file that is not a packfile, has no `shad`
///        chunk, is cut off or does not hold together comes back with
///        MapShadow::error set.
MapShadow read_map_shadow(const uint8_t* data, size_t size);

/// @brief What a pixel of the decoded picture is.
enum MapShadowPixel : uint8_t {
    kShadowDepth = 0,     ///< a depth from the sun: something here casts a shadow
    kShadowOpen = 1,      ///< nothing casts a shadow here: a depth of 1.0
    kShadowOutside = 2,   ///< outside the baked area (code 65535)
    kShadowNoData = 3,    ///< a flat tile of exactly 0.0: no depth was stored (UNPROVEN)
};

/// @brief The tiles put together.
struct MapShadowImage {
    int width = 0, height = 0;    ///< pixels of this picture (the file's size divided by @ref step)
    int step = 1;                 ///< every step-th pixel of the file was kept
    std::vector<float> depth;     ///< width * height, top row first; 1.0 where kind is not kShadowDepth
    std::vector<uint8_t> kind;    ///< width * height, a MapShadowPixel each
    float depth_min = 0, depth_max = 0;   ///< over the kShadowDepth pixels (0, 0 when there are none)
    size_t counts[4] = {};        ///< pixels of each MapShadowPixel
    /// Why the tiles did not decode; empty when they did.
    std::string error;

    bool ok() const { return error.empty(); }
};

/// @brief Decode every tile of @p shadow (as read from the same @p data) into one
///        picture, keeping every @p step-th pixel (1: all of them). Never throws: a
///        tile that is damaged, or stored in a way this reader does not know, sets
///        MapShadowImage::error and names the tile.
MapShadowImage decode_map_shadow(const uint8_t* data, size_t size, const MapShadow& shadow, int step = 1);

/// @brief Every pixel's depth as the game's shadows use it, in 16 bits: 0 at the sun's end of the box, 65535 at
///        the far end, which is also what a pixel without anything holds.
struct MapShadowDepths {
    uint32_t width = 0, height = 0;
    std::vector<uint16_t> depth;   ///< width * height, top row first
    std::string error;             ///< why the tiles did not decode; empty when they did

    bool ok() const { return error.empty(); }
};

/// @brief Decode every tile of @p shadow (as read from the same @p data) for drawing shadows. A flat tile of 0.0 stays
///        0, as in the client. Never throws. @p stop, when given, is asked now and then; true gives up.
MapShadowDepths decode_map_shadow_depths(const uint8_t* data, size_t size, const MapShadow& shadow,
                                         const std::function<bool()>& stop = {});

/// @brief The smallest step at which the picture has at most @p max_pixels pixels.
int map_shadow_step(const MapShadow& shadow, size_t max_pixels);

/// @brief The picture as RGBA8, top row first: depth as grey from black (nearest
///        the sun) to white (farthest), opaque; every other kind
///        white and fully transparent.
std::vector<uint8_t> map_shadow_rgba(const MapShadowImage& image);

/// @brief The fileId of the map whose `shex` chunk names the shadow file
///        @p shadow_file_id, or 0 when it is not in the built-in list
///        (docs/research/gw2-map-shadows.md: the list is from one game build).
uint32_t map_shadow_owner(uint32_t shadow_file_id);

} // namespace castlemist::format
