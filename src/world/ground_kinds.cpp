/// @file
/// @brief The kinds of ground: their names, colours and numbers (ground_kinds.h).

#include "castlemist/world/ground_kinds.h"

#include <algorithm>

namespace castlemist::world {

const std::vector<GroundKind>& known_ground_kinds() {
    // The colours were picked together, so that any two stay apart for normal, red-blind and green-blind eyes.
    // The kinds with the most triangles are the furthest apart.
    static const std::vector<GroundKind> all = {
        {"icesliding", "Sliding ice", "You slide on it. Plain ice does not slide.", 0xFF4DB7, true},
        {"lava", "Lava", "It likely hurts.", 0xFF5F13, true},
        {"navblocker", "Path blocker", "Likely keeps creatures off a path. It stops you like any wall.", 0x5100B6, true},
        {"stone", "Stone", "", 0x9C8E84},
        {"rock", "Rock", "", 0x53514D},
        {"woodsolid", "Wood, solid", "", 0xC19C71},
        {"woodhollow", "Wood, hollow", "", 0xF2B875},
        {"woodthin", "Wood, thin", "", 0xFFDE91},
        {"metalsolid", "Metal, solid", "", 0x505CA7},
        {"metalhollow", "Metal, hollow", "", 0x75ADF8},
        {"metalgrate", "Metal grate", "", 0x283F7C},
        {"ice", "Ice", "You do not slide on it.", 0xBBE2FF},
        {"snow", "Snow", "", 0xFFFFFF},
        {"dirt", "Dirt", "", 0xA04700},
        {"mud", "Mud", "", 0x5B3300},
        {"sand", "Sand", "", 0xD7D0B0},
        {"clay", "Clay", "", 0xB1674D},
        {"grass", "Grass", "", 0x5F9F1D},
        {"weeds", "Weeds", "", 0x166E00},
        {"leaves", "Leaves", "", 0xB3C500},
        {"water", "Water", "", 0x2392EA},
        {"wading", "Shallow water", "", 0x69CCE0},
        {"puddle", "Puddle", "", 0x04577A},
        {"cloth", "Cloth", "", 0x9F5F83},
        {"ceramic", "Ceramic", "", 0xE8A2A8},
        {"glass", "Glass", "", 0xB9F6CE},
        {"jade", "Jade", "", 0x00A1B1},
        {"coin", "Coins", "", 0xF5DA01},
        {"branded", "Branded", "", 0x9348D7},
        {"none", "No kind", "The map does not say what it is made of.", 0x313947},
    };
    return all;
}

GroundKind ground_kind(const std::string& code) {
    for (const GroundKind& k : known_ground_kinds())
        if (k.code == code) return k;
    if (code.empty()) return ground_kind("none");
    GroundKind k{code, code, "", 0xB9BEC8, false};
    if (k.name[0] >= 'a' && k.name[0] <= 'z') k.name[0] = static_cast<char>(k.name[0] - 'a' + 'A');
    return k;
}

GroundTable ground_table(const WorldScene& scene) {
    GroundTable t;
    std::vector<std::string> codes;
    for (const auto& a : scene.extras.surfaces.attributes) codes.push_back(ground_kind(castlemist::model::detokenizeName64(a.id)).code);
    const auto add = [&t](const std::string& code) {
        for (const GroundKind& k : t.kinds)
            if (k.code == code) return;
        if (t.kinds.size() < 255) t.kinds.push_back(ground_kind(code));
    };
    add("none");
    for (const std::string& c : codes) add(c);
    std::stable_sort(t.kinds.begin(), t.kinds.end(), [](const GroundKind& a, const GroundKind& b) { return a.stands_out > b.stands_out; });
    const auto place = [&t](const std::string& code) -> uint8_t {
        for (size_t i = 0; i < t.kinds.size(); ++i)
            if (t.kinds[i].code == code) return static_cast<uint8_t>(i);
        return 0;
    };
    t.none = place("none");
    for (const std::string& c : codes) t.of_row.push_back(place(c));
    return t;
}

std::vector<uint64_t> count_ground(const WorldScene& scene, const GroundTable& t, const std::vector<uint8_t>* away) {
    std::vector<uint64_t> out(t.kinds.size(), 0);
    std::vector<uint64_t> placed(scene.collision.meshes.size(), 0);   // how often each hull is there
    for (size_t i = 0; i < scene.collision.instances.size(); ++i) {
        const CollisionInstance& inst = scene.collision.instances[i];
        if (is_unseen_wall(inst) || inst.mesh >= placed.size()) continue;
        if (away && i < away->size() && (*away)[i]) continue;
        ++placed[inst.mesh];
    }
    for (size_t m = 0; m < placed.size(); ++m) {
        if (!placed[m]) continue;
        const CollisionMesh& mesh = scene.collision.meshes[m];
        const size_t tris = mesh.indices.size() / 3;
        if (mesh.surfaces.size() <= 1) {
            out[t.of(triangle_surface(mesh, 0))] += placed[m] * tris;
            continue;
        }
        for (size_t k = 0; k < tris; ++k) out[t.of(triangle_surface(mesh, k))] += placed[m];
    }
    return out;
}

UnseenWalls count_unseen_walls(const WorldScene& scene) {
    UnseenWalls w;
    for (const CollisionInstance& i : scene.collision.instances) {
        if (!is_unseen_wall(i) || i.mesh >= scene.collision.meshes.size()) continue;
        ++w.walls;
        w.triangles += scene.collision.meshes[i.mesh].indices.size() / 3;
    }
    return w;
}

} // namespace castlemist::world
