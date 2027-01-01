/// @file
/// @brief A model as a small .obj without textures, for programs that draw a guide in the
///        game's own world, such as the addon RefOBJ (https://github.com/Girbilcannon/RefOBJ, MIT).
///
/// What the addon reads (its LoadObjFile, 2026-12-30): `v x y z` and `f` lines, nothing else. A
/// face corner is a point's number, counted from 1. It moves nothing and scales nothing: one unit is
/// one metre of the game's own MumbleLink position, Y is up, and x is turned over when it is drawn.
/// It keeps the triangles whose corners go anticlockwise seen from outside in a right-handed space.
/// So the file is a normal right-handed one, and a model drawn without a turn stands as the game
/// places it without one: east, up and north are -x, y and z of the file.
/// @ingroup exportgltf

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ModelPreview;

namespace castlemist::exportgltf {

/// Game units in a metre: the number the game divides its MumbleLink position by.
inline constexpr double kGameUnitsPerMetre = 39.37;
/// The face count a simple model starts with, and the least and most a user can ask for.
inline constexpr int kSimpleFaces = 1000;
inline constexpr int kSimpleFacesMin = 20, kSimpleFacesMax = 50000;

/// Points and triangles in the file's space: metres, right-handed, Y up.
struct SimpleMesh {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<uint32_t, 3>> faces;
    bool empty() const { return faces.empty(); }
    /// Width (x), height (y) and depth (z).
    std::array<double, 3> size() const;
};

/// The parts of a model on show, at each of the game's own detail levels.
struct SimpleSource {
    std::vector<SimpleMesh> levels;   ///< finest first, each with fewer faces than the one before
    std::vector<int> numbers;         ///< the game's number of each: 0 is the finest
    int light_parts = 0;              ///< parts left out because they are only light (a glow, a shine)
    bool empty() const { return levels.empty() || levels.front().empty(); }
};

/// The triangles of @p model at rest, points at one place joined. @p picked: per mesh of the
/// model, below 0 = the user hid it, above 0 = shows it, 0 (and null) = as the model view starts.
/// Parts that only add or take away light are left out, unless there is nothing else.
SimpleSource simple_source(const ModelPreview& model, const std::vector<int8_t>* picked = nullptr);

struct SimpleResult {
    SimpleMesh mesh;
    int level = 0;            ///< the game's detail level it was made from
    int level_faces = 0;      ///< that level's faces
    int model_faces = 0;      ///< the finest level's faces
};
/// @p source with at most @p faces triangles: the game's coarsest level that still has that many, then
/// simplified (simplify_mesh). @p cancelled is asked now and then; once true the result is empty.
SimpleResult make_simple(const SimpleSource& source, int faces, const std::function<bool()>& cancelled = {});

/// @p mesh with at most @p faces triangles (Garland and Heckbert, "Surface Simplification Using Quadric
/// Error Metrics", 1997). Points are moved together, never apart, so no gap opens between triangles
/// that shared one. Edges of sheets stay where they are as long as they can.
SimpleMesh simplify_mesh(const SimpleMesh& mesh, size_t faces, const std::function<bool()>& cancelled = {});

/// The .obj text: `v` and `f` lines after one comment line.
std::string simple_obj_text(const SimpleMesh& mesh);
/// A file name the addon can list and open: plain letters, digits, space, dot, dash and underscore.
std::string simple_obj_name(const std::string& name);
bool write_simple_obj(const SimpleMesh& mesh, const std::string& path_utf8, std::string* error);

/// Where the addon looks, in one line for the user.
inline constexpr const char* kSimpleObjWhere =
    "RefOBJ looks in the game's folder, under addons\\ReferenceObjects.";

} // namespace castlemist::exportgltf
