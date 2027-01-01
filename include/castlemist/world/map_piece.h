/// @file
/// @brief A piece of a map: a rectangle in the map's own numbers, and the scene cut down to it.
///
/// cut_to_piece() runs once the scene is complete (what is on the map, homestead decorations, content
/// objects) and before an exporter sees it, so every map export gets the piece without a rule of its own:
///  - a thing that stands on a spot (prop, plant, lamp, decal, point) is in when its spot is in, and then whole;
///  - an area (weather, sound, named area) is in when it reaches into the piece, and then whole;
///  - what is one long body (rivers, shore, water surfaces, walls of the map) is cut at the edge;
///  - the ground keeps its chunks that reach in. Their tiles outside become holes, and the exporters cut the
///    tiles on the edge with clip_to_rect(). Unity's Terrain cannot be cut finer than a tile.
/// Models nothing uses any more leave the scene, so neither they nor their textures are written.
#pragma once

#include "castlemist/world/world_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::world {

/// @brief x0, y0, x1, y1 in map units (x east, y north), x0 < x1 and y0 < y1.
using PieceRect = std::array<float, 4>;

/// @brief The rectangle of "x0,y0,x1,y1" (any two opposite corners); false with a plain reason in @p why.
bool parse_piece(const std::string& text, PieceRect& rect, std::string& why);
/// @brief The square of "x,y,size": its middle and the length of a side.
bool parse_piece_around(const std::string& text, PieceRect& rect, std::string& why);
PieceRect piece_around(float x, float y, float size);

/// @brief Whether a spot is in the piece, its edges included.
inline bool in_piece(const PieceRect& r, float x, float y) { return x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3]; }

/// @brief For a file name: where the piece begins (its south-west corner) and how large it is, in whole map
///        units: "piece_-1200_340_4000x4000".
std::string piece_name(const PieceRect& r);

/// @brief What a piece holds, counted without cutting anything.
struct PieceCounts {
    size_t props = 0;           ///< placed props, homestead decorations included
    size_t plants = 0;          ///< zone plants
    size_t models = 0;          ///< different models of both
    size_t propModels = 0;      ///< different models of the props alone
    size_t lamps = 0, decals = 0, collision = 0;
    size_t tiles = 0;           ///< ground tiles that reach in and are not holes
    size_t chunks = 0;          ///< ground chunks that reach in
    /// Nothing an export could show or stand on.
    bool empty() const { return !props && !plants && !tiles && !collision; }
};
PieceCounts count_piece(const WorldScene& scene, const PieceRect& r);

/// @brief What cut_to_piece did.
struct PieceCut {
    bool ok = false;
    std::string why;                   ///< plain words when not ok; the scene is then as it was
    std::vector<uint32_t> propNow;     ///< by the old number of a prop: its new one, UINT32_MAX = left out
};

/// @brief Cuts @p scene down to @p r and notes it in WorldScene::piece. With @p toMiddle everything moves so
///        that the middle of the piece is at x = 0, y = 0. Heights stay: the sea is at a height of its own.
PieceCut cut_to_piece(WorldScene& scene, const PieceRect& r, bool toMiddle);

/// @brief The same cut for a sky read apart from the scene (its places, their areas, the map's rectangle).
///        @p old gets the places' old numbers when given.
void cut_sky(castlemist::model::Extractor::MapSky& sky, const MapPiece& p, std::vector<uint32_t>* old = nullptr);

/// @brief Cuts a triangle mesh at a rectangle: what is outside goes, triangles on the edge are cut there.
///
/// @p pos has x, y, z per vertex, @p nrm x, y, z and @p uv two numbers per vertex, or they are empty. Vertices
/// nothing uses go too. A mesh that is inside already comes out the same.
void clip_to_rect(const float rect[4], std::vector<float>& pos, std::vector<float>& nrm, std::vector<float>& uv,
                  std::vector<uint32_t>& idx);

/// @brief Fills every pixel of a ground picture that lies outside @p rect, one pixel of margin kept.
/// @param cell the picture's rectangle in the scene; row 0 is its north edge
/// @param fill one byte per channel
void blank_outside(const float rect[4], const float cell[4], int width, int height, int channels, const uint8_t* fill,
                   std::vector<uint8_t>& px);

} // namespace castlemist::world
