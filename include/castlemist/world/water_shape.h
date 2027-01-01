/// @file
/// @brief A map's rivers and its extra water surfaces as shapes ready to draw
///        (docs/research/gw2-engine-map-parts.md §3, gw2-proofs-maps.md §5, gw2-engine-map-drawing.md §7).
///
/// The `rive` chunk stores a river as a line of points with a bag of numbers for the river and one for each piece
/// between two points (a reach). river_shape() lays the ribbon of water along that line the way the game does; the
/// `watr` chunk's surfaces are flat outlines at a height of their own. No Direct3D, no window: the Map Window and
/// the exports both take their water from here.
/// @ingroup world

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::world {

struct River;
struct Terrain;
struct WorldScene;

/// @brief What a river's material does, told from the shader values it brings.
enum class RiverStyle : uint8_t {
    Colour,   ///< a colour picture that flows, with ripples (rapids, falls, sand)
    Glass,    ///< clear water: only ripples, the ground shows through (`dpthcol`)
    Glow,     ///< solid and glowing: lava (`glowcol`)
};

/// @brief A named shader value of a river's own list.
struct RiverConstant {
    uint32_t token = 0;
    float value[4] = {0, 0, 0, 0};
};

/// @brief What all reaches of one river share. The defaults are the game's.
struct RiverLook {
    uint32_t kind = 0;                  ///< key 3024587102 as stored: where the textures come from (0 to 3)
    RiverStyle style = RiverStyle::Colour;
    uint32_t materialFileId = 980466;
    /// The textures by their place in the material; 0 where a reach's own picture goes (@ref picturePlace).
    std::vector<uint32_t> textures;
    int picturePlace = -1;              ///< the place in @ref textures the reach's picture takes; -1: it takes none
    bool ownList = false;               ///< the textures are the river's list, not its three named ones
    /// Kind 2 with nothing chosen for the three named textures but a list of its own: the list is taken. The game
    /// program reads the three there, so this is LIKELY, not proven (gw2-engine-map-parts.md §3).
    bool listGuessed = false;
    std::vector<RiverConstant> constants;   ///< the values that belong to the list
    float scroll[3][2] = {{0, -0.1f}, {0, -0.15f}, {0, -0.1f}};   ///< texture lengths a second of each UV set
    float tint[3] = {1, 1, 1};
    float tintShare = 0;                ///< `rvrtntd`
    float mirror = 0.9f;                ///< `rvrrefl`
    float opacity = 0.8f;               ///< `rvropac`
    float step = 64;                    ///< length of one ribbon step, units
    float across = 512, along = 512;    ///< size of one texture, units

    /// @brief The value named @p name (as its shader spells it), or null.
    const float* constant(const char* name) const;
};

/// @brief One corner of the ribbon.
struct RiverVertex {
    float pos[3];           ///< map space, up = -Z
    float normal[3];        ///< out of the water
    float side[3];          ///< toward the left bank, along u
    float flow[3];          ///< the way the water runs, along v
    float uv[2];            ///< texture lengths; v grows with the flow
    uint8_t alpha = 255;    ///< how much water there is over the ground here, without a picture (255 with one)
    uint8_t edge = 255;     ///< with a picture: the depth in units where the water is full
};

/// @brief The ribbon between two points of the river.
struct RiverReachShape {
    float width = 100, speed = 1, edge = 16, roll = 0;
    float depthMax = 10000;             ///< the depth in units where the picture is full red
    uint32_t depthPicture = 0;          ///< the reach's own picture of the depth, seen from above; 0 = none
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};   ///< the box round the ribbon: the picture lies over it
    std::vector<RiverVertex> vertices;  ///< ten to a step: five across at its start and at its end
    std::vector<uint32_t> indices;      ///< triangles, into @ref vertices
};

/// @brief One river, ready to draw, or why it is not.
struct RiverShape {
    size_t river = 0;                   ///< index into Water::rivers
    RiverLook look;
    std::vector<RiverReachShape> reaches;
    std::string problem;                ///< "" = it has a shape
    bool ok() const { return problem.empty() && !reaches.empty(); }
};

/// @brief One extra water surface as triangles.
struct WaterSurfaceShape {
    size_t surface = 0;                 ///< index into Water::surfaces
    float z = 0;                        ///< map-space height
    bool mayMirror = false;             ///< `waterSurfaceFlags` bit 0
    bool softEdge = false;              ///< bit 1: a fine mesh that fades out where the ground comes up
    std::vector<float> points;          ///< x, y pairs
    std::vector<uint32_t> indices;
    float lo[2] = {0, 0}, hi[2] = {0, 0};
    std::string problem;                ///< "" = it has a shape
    bool ok() const { return problem.empty() && !indices.empty(); }
};

/// @brief The numbers and textures of @p r that its reaches share.
RiverLook river_look(const River& r);

/// @brief The shape of @p r over @p ground (null, or no ground there: the water counts as deep).
RiverShape river_shape(const River& r, const Terrain* ground);

/// @brief The triangles of an outline (x, y pairs, either way round, corners may point in). Empty when it has no area.
std::vector<uint32_t> outline_triangles(const std::vector<float>& xy);

/// @brief One surface at height @p z with outline @p xy and the stored @p flags. A soft edge gets a mesh of cells
///        no longer than @p cell units.
WaterSurfaceShape water_surface_shape(const std::vector<float>& xy, float z, uint32_t flags, float cell);

/// @brief Fills Water::riverShapes and Water::surfaceShapes from what the scene stores, and notes what has no shape.
void build_water_shapes(WorldScene& s);

}  // namespace castlemist::world
