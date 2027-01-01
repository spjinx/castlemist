/// @file
/// @brief A model's blend shapes as its clips move them: the shapes, the weights the playing clips
///        give them, and the vertices that come out.
///
/// Device-free, shared by both 3D views (render/shape_view.cpp, render/gw2bgfx_view.cpp).
///
/// The rules are the client's (docs/research/gw2-blend-shapes.md):
///   - A clip names track groups (ModelAnimationData.morphTrackGroups). Every vector track of them
///     is a weight over time, for each shape whose token64 is the track's name.
///   - Tracks of one name, in one clip or in clips that play together, are averaged by how strongly
///     each plays. A clip without the track has no say. With no track at all the weight is 0.
///   - weight x offset is added to the places and the normals. The weight has no limit at 0 or 1.
///   - A mesh is made again when a weight changed by 0.001 or more.
///   - A mesh with its normals and tangents packed in bytes gets them made one long again; one
///     with plain numbers does not.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/extract/model_types.h"

namespace castlemist::model { struct AnimClip; struct Mesh; }
namespace castlemist::granny { struct Anim; }

namespace castlemist::extract {

/// @brief What a shape does to one vertex at full weight, or some shapes together.
struct ShapeOffset {
    float place[3] = {0, 0, 0};
    float normal[3] = {0, 0, 0};
};

/// @brief One mesh's shapes as its file has them.
struct FileShapes {
    struct Shape {
        uint64_t token = 0;
        std::string name;   ///< as the shapes list shows it, one of its own in the mesh
        std::vector<std::pair<uint32_t, ShapeOffset>> moves;   ///< first: a place in `vertices`
    };
    std::vector<Shape> shapes;
    std::vector<uint32_t> vertices;   ///< the mesh's vertices some shape changes, in order
    bool packedFrame = false;         ///< its normals and tangents are bytes (FVF 0x80)
};

/// @brief The names of @p mesh's shapes, each once: two that read the same get a number.
std::vector<std::string> shape_names(const castlemist::model::Mesh& mesh);
/// @brief @p mesh's shapes, or null when it has none that changes a vertex.
std::shared_ptr<const FileShapes> file_shapes(const castlemist::model::Mesh& mesh);

/// @brief The weights the playing clips give, by the shapes' token.
class ClipShapeWeights {
public:
    void clear() { sums_.clear(); }
    /// @p clip at @p seconds (past its last key: that key), playing with @p strength.
    void add(const castlemist::granny::Anim& clip, float seconds, float strength = 1.0f);
    float of(uint64_t token) const;   ///< 0 when no clip has a track for it

private:
    struct Sum {
        uint64_t token = 0;
        float value = 0, strength = 0;
    };
    std::vector<Sum> sums_;
};

/// @brief True when any of @p clips lists a morph track group: decoding them can move a shape.
bool clips_touch_shapes(const std::vector<castlemist::model::AnimClip>& clips);

/// @brief A shape the user set by hand.
struct HeldShape {
    std::string name;
    float weight = 0;
    bool operator==(const HeldShape&) const = default;
};

/// @brief The shapes of the model a view shows and their weights now.
///
/// A shape held by hand keeps its weight, whatever the clip says, until release().
class ModelShapes {
public:
    void clear() { *this = ModelShapes{}; }
    /// The next mesh; null for one without shapes, which costs nothing from then on.
    void add(std::shared_ptr<const FileShapes> shapes);
    bool any() const { return any_; }
    size_t meshes() const { return meshes_.size(); }
    const FileShapes* shapes(size_t mesh) const { return mesh < meshes_.size() ? meshes_[mesh].shapes.get() : nullptr; }

    void hold(const std::string& name, float weight);
    void release() { held_.clear(); }
    void set_held(std::vector<HeldShape> held) { held_ = std::move(held); }
    const std::vector<HeldShape>& held() const { return held_; }

    /// @brief Takes the clips' weights and what is held. Returns the meshes to make again.
    const std::vector<size_t>& update(const ClipShapeWeights& clips);
    /// The weight shape @p name was last drawn with (0: none of that name).
    float weight(const std::string& name) const;
    /// The mesh is drawn at rest: the next update() makes it again if a shape is on.
    void at_rest(size_t mesh);
    /// @brief True when @p clip changes the weight of one of these shapes while it plays.
    bool moved_by(const castlemist::granny::Anim& clip) const;

    /// @brief What mesh @p mesh's shapes add at their weights now, one for each of its
    ///        FileShapes::vertices. The storage is used again by the next call.
    const std::vector<ShapeOffset>& offsets(size_t mesh);

private:
    struct Mesh {
        std::shared_ptr<const FileShapes> shapes;
        std::vector<float> now;   ///< by shape
    };
    std::vector<Mesh> meshes_;
    std::vector<HeldShape> held_;
    std::vector<size_t> changed_;
    std::vector<ShapeOffset> sum_;
    std::vector<float> next_;
    bool any_ = false;
};

/// @brief Turns the frame @p n, @p t, @p b (one long each) as the client does for a packed mesh
///        whose normal gets @p add: all three are at right angles and one long again.
void turn_packed_frame(float n[3], float t[3], float b[3], const float add[3]);

/// @brief @p v (the vertex at rest) with @p o added; @p packedFrame as FileShapes has it.
void shape_vertex(GVertex& v, const ShapeOffset& o, bool packedFrame);

/// @brief Where a raw vertex of the game keeps what a shape changes; -1: it has none.
struct ShapeVertexLayout {
    size_t stride = 0;
    int place = -1;        ///< three floats
    int normal = -1;       ///< three floats
    int packedFrame = -1;  ///< normal, tangent, bitangent: four bytes each, z y x and one spare
};
/// @brief shape_vertex() for raw vertex @p at of @p layout.
void shape_raw_vertex(uint8_t* at, const ShapeVertexLayout& layout, const ShapeOffset& o);

} // namespace castlemist::extract
