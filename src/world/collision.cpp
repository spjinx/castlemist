/// @file
/// @brief Collision meshes and placements in map space (docs/research/gw2-world-frame.md §7).
///
/// The placement rule is the game's (docs/research/gw2-proofs-maps.md §3): placement ->
/// geometries[g] -> the animation the placement names (collision_sequence) ->
/// collisionIndices[] -> hulls. The factor 32 and the turned z are the program's own: its collision
/// code works in physics units and brings every map position there with x, y * 1/32 and -z * 1/32
/// (0x1410a71b0, 0x1410a7460), and back with 32 (0x1410ae200). §7 measures both on real maps.

#include "castlemist/world/collision.h"

#include "castlemist/world/props.h"

#include <algorithm>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace castlemist::world {

uint64_t collision_sequence(const std::string& group, uint64_t stored) {
    constexpr uint64_t kZeropose = 0x2CDF07C8BA, kZoneprop = 0x83E502B9FA;
    if (group == "zone") return kZoneprop;
    return group == "prop" && stored != 0 ? stored : kZeropose;
}

namespace {

/// One stored hull as a mesh. A broken file must not make us read outside the vertices, so a triangle
/// with a corner past the end is left out, together with its surface; @p dropped counts them.
/// A hull has one surface for all of it, or one per triangle; any other count is not used.
CollisionMesh collision_mesh(const castlemist::model::Extractor::MapCollision& hull, size_t& dropped) {
    CollisionMesh m;
    m.verts = hull.verts;
    const std::span<const uint32_t> corners(hull.indices);
    const size_t vertices = hull.verts.size() / 3, triangles = corners.size() / 3;
    const auto usable = [&](size_t t) { return std::ranges::max(corners.subspan(t * 3, 3)) < vertices; };
    const bool one = hull.surfaces.size() == 1, perTriangle = !one && hull.surfaces.size() == triangles;

    std::vector<size_t> kept;
    kept.reserve(triangles);
    for (size_t t = 0; t < triangles; ++t)
        if (usable(t)) kept.push_back(t);
    dropped += triangles - kept.size();

    m.indices.reserve(kept.size() * 3);
    for (const size_t t : kept) {
        const auto tri = corners.subspan(t * 3, 3);
        m.indices.insert(m.indices.end(), tri.begin(), tri.end());
    }
    if (one) m.surfaces = hull.surfaces;
    if (perTriangle)
        for (const size_t t : kept) m.surfaces.push_back(hull.surfaces[t]);
    return m;
}

} // namespace

void build_collision(const castlemist::model::Extractor::MapHavok& h, WorldScene& out) {
    out.collision = {};

    // Meshes: one per hull, same index.
    size_t droppedFaces = 0;
    out.collision.meshes.reserve(h.hulls.size());
    for (const auto& hull : h.hulls) out.collision.meshes.push_back(collision_mesh(hull, droppedFaces));

    // Instances: obs, prop, zone placements as h.placements orders them.
    size_t badPlacements = 0, noAnimation = 0, noSequence = 0, zeroScale = 0;
    std::map<std::string, uint32_t> indexInGroup;
    for (const auto& p : h.placements) {
        const uint32_t placement = indexInGroup[p.group]++;
        if (p.geometryIndex >= h.geometryAnimations.size()) { ++badPlacements; continue; }
        const auto& anims = h.geometryAnimations[p.geometryIndex];
        if (anims.empty()) { ++noAnimation; continue; }   // no animation, no hull (§7.1)
        // The animation whose sequence the placement asks for, as the game picks it (§7.1).
        uint32_t anim = anims.back();           // a version that stores no sequences
        if (!h.animationSequences.empty()) {
            const uint64_t want = collision_sequence(p.group, p.sequence);
            const auto it = std::find_if(anims.begin(), anims.end(), [&](uint32_t a) {
                return a < h.animationSequences.size() && h.animationSequences[a] == want;
            });
            if (it == anims.end()) { ++noSequence; continue; }
            anim = *it;
        }
        if (anim >= h.animationCollisions.size()) { ++badPlacements; continue; }
        if (p.scale == 0) ++zeroScale;         // kept as stored: a degenerate matrix (§7.2)

        // §7.2-7.3: the client's placement transform at 32 * scale, then the
        // hull's own z (stored up = +Z) flipped into map space (up = -Z).
        float world[16];
        client_world_matrix(p.translate, p.rotate, 32.0f * p.scale, world);
        world[8] = -world[8]; world[9] = -world[9]; world[10] = -world[10];

        bool bad = false;
        for (uint32_t ci : h.animationCollisions[anim]) {
            if (ci >= h.hulls.size()) { bad = true; continue; }
            CollisionInstance inst;
            inst.mesh = ci;
            for (int k = 0; k < 16; ++k) inst.world[k] = world[k];
            inst.group = p.group;
            inst.placement = placement;
            inst.token = p.token;
            out.collision.instances.push_back(std::move(inst));
        }
        if (bad) ++badPlacements;
    }

    if (badPlacements)
        out.warnings.push_back("collision: " + std::to_string(badPlacements) +
                               " placements reference a geometry, animation or collision index out of "
                               "range; those references were skipped");
    if (noSequence)
        out.warnings.push_back("collision: " + std::to_string(noSequence) +
                               " placements name a sequence their geometry has no hulls for; the game "
                               "gives them none either");
    if (noAnimation)
        out.warnings.push_back("collision: " + std::to_string(noAnimation) +
                               " placements name a geometry with no animations; no hulls placed");
    if (zeroScale)
        out.warnings.push_back("collision: " + std::to_string(zeroScale) +
                               " placements have scale 0; kept, so their hulls collapse to a point");
    if (droppedFaces)
        out.warnings.push_back("collision: " + std::to_string(droppedFaces) +
                               " triangles index past their hull's vertices; dropped");
}

} // namespace castlemist::world

namespace castlemist::world {

void collision_instance_triangles(const WorldScene& s, size_t instance, std::vector<float>& out, std::vector<uint16_t>* surfaces) {
    if (instance >= s.collision.instances.size()) return;
    const CollisionInstance& inst = s.collision.instances[instance];
    if (inst.mesh >= s.collision.meshes.size()) return;
    const CollisionMesh& m = s.collision.meshes[inst.mesh];
    const size_t nv = m.verts.size() / 3;
    const float* w = inst.world;
    for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
        if (m.indices[k] >= nv || m.indices[k + 1] >= nv || m.indices[k + 2] >= nv) continue;
        for (int c = 0; c < 3; ++c) {
            const float* p = &m.verts[(size_t)m.indices[k + c] * 3];
            out.push_back(w[0] * p[0] + w[4] * p[1] + w[8] * p[2] + w[12]);
            out.push_back(w[1] * p[0] + w[5] * p[1] + w[9] * p[2] + w[13]);
            out.push_back(w[2] * p[0] + w[6] * p[1] + w[10] * p[2] + w[14]);
        }
        if (surfaces)
            surfaces->push_back(m.surfaces.size() == 1 ? m.surfaces[0] : k / 3 < m.surfaces.size() ? m.surfaces[k / 3] : kNoSurface);
    }
}

} // namespace castlemist::world
