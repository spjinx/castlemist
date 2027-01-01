/// @file
/// @brief GW2's left-handed model data made right-handed (castlemist/extract/mirror.h).

#include "castlemist/extract/mirror.h"

#include <utility>

namespace castlemist::extract {

void mirror_x(ModelPreview& model) {
    for (ModelMeshCPU& mesh : model.meshes) {
        for (GVertex& v : mesh.vertices) {
            v.px = -v.px;
            v.nx = -v.nx;
            v.tx = -v.tx;
            v.bx = -v.bx;
        }
        auto flip = [](std::vector<uint32_t>& idx) {
            for (size_t i = 0; i + 2 < idx.size(); i += 3) std::swap(idx[i + 1], idx[i + 2]);
        };
        flip(mesh.indices);
        for (auto& lod : mesh.lodIndices) flip(lod);
        for (MorphTargetCPU& t : mesh.morphs)
            for (size_t i = 0; i < t.delta.size(); i += 3) t.delta[i] = -t.delta[i];
        mesh.fileShapes.reset();   // the clips go too
    }
    for (ModelJoint& j : model.joints) {
        j.pos[0] = -j.pos[0];
        j.localPos[0] = -j.localPos[0];
        j.localQuat[1] = -j.localQuat[1];
        j.localQuat[2] = -j.localQuat[2];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                if ((r == 0) != (c == 0)) j.localScale[r * 3 + c] = -j.localScale[r * 3 + c];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if ((r == 0) != (c == 0)) j.invWorld[r * 4 + c] = -j.invWorld[r * 4 + c];
    }
    model.animClips.clear();
    model.animClipBank.clear();
    model.hasAnimation = false;
}

void mirror_x(std::vector<castlemist::granny::Anim>& clips) {
    for (castlemist::granny::Anim& clip : clips)
        for (castlemist::granny::Track& t : clip.tracks) {
            if (t.pos.dim == 3)
                for (size_t i = 0; i < t.pos.controls.size(); i += 3) t.pos.controls[i] = -t.pos.controls[i];
            if (t.ori.dim == 4)
                for (size_t i = 0; i + 2 < t.ori.controls.size(); i += 4) {
                    t.ori.controls[i + 1] = -t.ori.controls[i + 1];
                    t.ori.controls[i + 2] = -t.ori.controls[i + 2];
                }
            if (t.sca.dim == 9)
                for (size_t i = 0; i + 8 < t.sca.controls.size(); i += 9)
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 3; ++c)
                            if ((r == 0) != (c == 0)) t.sca.controls[i + r * 3 + c] = -t.sca.controls[i + r * 3 + c];
        }
}

ModelPreview mirrored_geometry(const ModelPreview& model) {
    ModelPreview m;
    m.meshes = model.meshes;
    m.materials = model.materials;
    m.joints = model.joints;
    mirror_x(m);
    m.animClips = model.animClips;
    mirror_x(m.animClips);
    m.hasAnimation = model.hasAnimation;
    return m;
}

}  // namespace castlemist::extract
