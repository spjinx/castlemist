/// @file
/// @brief What a skeleton's nodes are (castlemist/extract/skeleton_nodes.h).

#include "castlemist/extract/skeleton_nodes.h"

#include <algorithm>
#include <cmath>

namespace castlemist::extract {

RigNodeKind rig_node_kind(std::string_view name) {
    // The tag is one of the ':' parts before the name itself: "Rig10:bone:chain01".
    for (size_t at = 0;;) {
        const size_t colon = name.find(':', at);
        if (colon == std::string_view::npos) return RigNodeKind::Helper;
        std::string_view part = name.substr(at, colon - at);
        while (!part.empty() && part.back() >= '0' && part.back() <= '9') part.remove_suffix(1);  // "actionpoint1"
        if (part == "bone") return RigNodeKind::Bone;
        if (part == "actionpoint") return RigNodeKind::Attach;
        at = colon + 1;
    }
}

std::vector<RigNodeKind> rig_node_kinds(const ModelPreview& m) {
    std::vector<RigNodeKind> kinds;
    kinds.reserve(m.joints.size());
    bool helpers = false;
    for (const ModelJoint& j : m.joints) {
        kinds.push_back(rig_node_kind(j.name));
        helpers |= kinds.back() == RigNodeKind::Helper;
    }
    if (!helpers) return kinds;
    // Not one tag in the whole rig: nothing sets a helper apart, so nothing is hidden.
    if (std::all_of(kinds.begin(), kinds.end(), [](RigNodeKind k) { return k == RigNodeKind::Helper; }))
        return std::vector<RigNodeKind>(kinds.size(), RigNodeKind::Bone);
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices)
            for (int c = 0; c < 4; ++c)
                // Not the root "ArenaExport": a vertex without a bone of its own is put on joint 0.
                if (v.bwt[c] > 0.0f && v.bidx[c] < kinds.size() && kinds[v.bidx[c]] == RigNodeKind::Helper &&
                    m.joints[v.bidx[c]].parent >= 0)
                    kinds[v.bidx[c]] = RigNodeKind::Bone;
    }
    const auto up = [&](int joint) {  // a tagless node, and never the root
        return joint >= 0 && joint < static_cast<int>(kinds.size()) && m.joints[joint].parent >= 0 && kinds[joint] == RigNodeKind::Helper;
    };
    const auto carries = [&](int joint) {
        if (up(joint)) kinds[joint] = RigNodeKind::Bone;
    };
    // An effect hangs on it as a mesh would.
    for (const ParticleCloudCPU& c : m.clouds) carries(c.boneJoint);
    for (const ParticleEmitterCPU& e : m.emitters) carries(e.boneJoint);
    for (const EffectLightCPU& l : m.effectLights) carries(l.boneJoint);
    for (const LightningBoltCPU& l : m.lightning)
        for (const auto& [a, b] : l.edges) {
            carries(a);
            carries(b);
        }
    // A link of a chain: what is below it follows it. A node already seen as a bone passes
    // the walk on, since its own parents may not have been.
    for (size_t i = 0; i < kinds.size(); ++i) {
        if (kinds[i] == RigNodeKind::Helper) continue;
        int p = m.joints[i].parent;
        for (size_t steps = 0; up(p) && steps < kinds.size(); ++steps) {
            kinds[p] = RigNodeKind::Bone;
            p = m.joints[p].parent;
        }
    }
    return kinds;
}

RigNodeCounts rig_node_counts(const std::vector<RigNodeKind>& kinds) {
    RigNodeCounts n;
    for (RigNodeKind k : kinds) ++(k == RigNodeKind::Bone ? n.bones : k == RigNodeKind::Attach ? n.attach : n.helpers);
    return n;
}

bool rig_frame(const std::vector<RigNodeKind>& kinds, const std::vector<const float*>& positions, float center[3], float& radius) {
    const size_t count = std::min(kinds.size(), positions.size());
    if (!count) return false;
    const bool bones = std::find(kinds.begin(), kinds.begin() + static_cast<long>(count), RigNodeKind::Bone) !=
                       kinds.begin() + static_cast<long>(count);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < count; ++i) {
        if (bones && kinds[i] != RigNodeKind::Bone) continue;
        for (int a = 0; a < 3; ++a) {
            lo[a] = std::min(lo[a], positions[i][a]);
            hi[a] = std::max(hi[a], positions[i][a]);
        }
    }
    float sum = 0.0f;
    for (int a = 0; a < 3; ++a) {
        center[a] = (lo[a] + hi[a]) * 0.5f;
        sum += (hi[a] - lo[a]) * (hi[a] - lo[a]);
    }
    // A stick figure as tall as its sphere would touch the frame at the default zoom.
    constexpr float kRoom = 1.25f;
    radius = 0.5f * std::sqrt(sum) * kRoom;
    if (!(radius > 1e-3f)) radius = 1.0f;
    return true;
}

} // namespace castlemist::extract
