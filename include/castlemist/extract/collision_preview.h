/// @file
/// @brief A model's collision file (hvkC) as something the model viewer draws.
/// @ingroup extract
///
/// read_model_collision (format/model_collision.h) reads the file; this turns it into
/// a ModelPreview: one mesh per collision part in a colour of its own, the blockers as
/// red lines, and, when asked, the visual model in grey. Pure and data-free, so the
/// view's rules are tested without an archive.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/model_collision.h"

namespace castlemist::extract {

/// What an hvkC entry read as. Kept beside the entry's ModelPreview so the view can
/// be rebuilt for another state without reading the file again.
struct CollisionDoc {
    castlemist::format::ModelCollision data;
};

/// What the collision view draws.
struct CollisionView {
    /// -1: every part and blocker of the file. Else an index into ModelCollision::states:
    /// only the parts and blockers that state lists.
    int state = -1;
    bool blockers = true;
    /// The visual model to draw in grey with the collision, or null. Its meshes are
    /// taken at rest (bind pose), full detail only.
    const ModelPreview* overlay = nullptr;
};

/// A stored collision vertex (x, y, z) sits at (32x, 32y, -32z) in the model's own
/// space (docs/research/gw2-world-frame.md §7.2-7.3, gw2-model-collision.md).
inline constexpr float kCollisionScale = 32.0f;

struct CollisionColor {
    uint8_t r = 0, g = 0, b = 0;
};
/// Part @p part's colour: a fixed list, repeating. The same on every load.
CollisionColor collision_part_color(size_t part);
/// The blockers' red and the overlay model's grey.
inline constexpr CollisionColor kCollisionBlockerColor{226, 62, 62};
inline constexpr CollisionColor kCollisionOverlayColor{150, 152, 158};

/// The parts @p view shows, in file order (indices into ModelCollision::parts). A
/// state's out-of-range numbers and repeats are left out.
std::vector<uint32_t> collision_view_parts(const castlemist::format::ModelCollision& c, int state);
/// Likewise for blockers.
std::vector<uint32_t> collision_view_blockers(const castlemist::format::ModelCollision& c, int state);

/// The ModelPreview for @p view: one mesh per shown part ("part 3"), then one per shown
/// blocker with two points or more ("blocker 0"), then the overlay's meshes ("model").
/// Each part has a material tinted collision_part_color(part index). The centre and
/// radius frame every part and blocker of the file (and the overlay, when given), so
/// picking a state does not move the camera's target. Vertices that are not finite
/// numbers are drawn at the origin and left out of the framing. Never null; a file
/// with nothing to draw gives a preview without meshes.
std::shared_ptr<ModelPreview> build_collision_preview(const castlemist::format::ModelCollision& c,
                                                      const CollisionView& view);

/// One fact for the facts list ("Parts" / "6").
struct CollisionFact {
    std::string name;
    std::string value;
};
/// The facts list: version, parts, triangles, vertices, blockers, states, flags and the
/// file's box. Unknown numbers (flags, surface words, sequences) are shown as numbers.
std::vector<CollisionFact> collision_facts(const castlemist::format::ModelCollision& c);

/// A state's label for a picker: "open (464399): 1 part", or "State 2 (31): 1 part" when
/// the number is not a packed name.
std::string collision_state_label(const castlemist::format::ModelCollision& c, size_t state);

/// The distinct surface words of the file, ascending, with how many triangles (or, where
/// a part's list is not one word per triangle, entries) carry each.
std::vector<std::pair<uint16_t, size_t>> collision_surface_counts(const castlemist::format::ModelCollision& c);

} // namespace castlemist::extract
