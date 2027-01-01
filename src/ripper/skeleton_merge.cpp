#include "castlemist/ripper/skeleton_merge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <vector>

#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::ripper {
namespace {

using Mat = std::array<double, 16>;  // row-major, row vectors: p' = p * M

Mat load(const float* m) {
    Mat r;
    for (int i = 0; i < 16; ++i) r[i] = m[i];
    return r;
}

Mat mul(const Mat& a, const Mat& b) {  // a applied first, then b
    Mat r{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            for (int k = 0; k < 4; ++k) r[row * 4 + col] += a[row * 4 + k] * b[k * 4 + col];
    return r;
}

// General 4x4 inverse (Gauss-Jordan with partial pivoting).
Mat inverse(Mat a) {
    Mat inv{};
    for (int i = 0; i < 4; ++i) inv[i * 4 + i] = 1;
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r * 4 + c]) > std::fabs(a[pivot * 4 + c])) pivot = r;
        if (std::fabs(a[pivot * 4 + c]) < 1e-12) return inv;  // singular: leave as identity
        for (int k = 0; k < 4; ++k) {
            std::swap(a[c * 4 + k], a[pivot * 4 + k]);
            std::swap(inv[c * 4 + k], inv[pivot * 4 + k]);
        }
        const double d = a[c * 4 + c];
        for (int k = 0; k < 4; ++k) {
            a[c * 4 + k] /= d;
            inv[c * 4 + k] /= d;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r * 4 + c];
            for (int k = 0; k < 4; ++k) {
                a[r * 4 + k] -= f * a[c * 4 + k];
                inv[r * 4 + k] -= f * inv[c * 4 + k];
            }
        }
    }
    return inv;
}

int find_joint(const ModelPreview& m, const std::string& name) {
    for (size_t i = 0; i < m.joints.size(); ++i)
        if (m.joints[i].name == name) return static_cast<int>(i);
    return -1;
}

// Appends src's textures, materials and game materials (indices shifted) and returns the material offset. The game
// materials stay side by side with the materials (the views find both by position): the character's atlas has none.
uint32_t append_materials(ModelPreview& dst, const ModelPreview& src) {
    const int tex_off = static_cast<int>(dst.textures.size());
    const uint32_t mat_off = static_cast<uint32_t>(dst.materials.size());
    dst.textures.insert(dst.textures.end(), src.textures.begin(), src.textures.end());
    for (ModelMaterialCPU m : src.materials) {
        if (m.diffuseTex >= 0) m.diffuseTex += tex_off;
        if (m.normalTex >= 0) m.normalTex += tex_off;
        // 2026-12-20: these stayed relative to src, so a self-textured glowing hair merged after the body
        // glowed with one of the body's textures.
        if (m.emissiveTex >= 0) m.emissiveTex += tex_off;
        if (m.metalRoughTex >= 0) m.metalRoughTex += tex_off;
        if (m.surfaceTex >= 0) m.surfaceTex += tex_off;
        for (auto& ex : m.extraTextures)
            if (ex.texIndex >= 0) ex.texIndex += tex_off;
        m.index += mat_off;
        dst.materials.push_back(std::move(m));
    }
    // The views go by place: gameMaterials runs parallel to materials. A character's own atlas material has none, and
    // every weapon after it was drawn with the shader of the material before its own.
    if (!src.gameMaterials.empty())
        while (dst.gameMaterials.size() < mat_off) {
            const uint32_t at = static_cast<uint32_t>(dst.gameMaterials.size());
            dst.gameMaterials.emplace_back().index = at;
        }
    for (GameMaterial g : src.gameMaterials) {
        g.index += mat_off;
        for (GameSamplerCPU& s : g.samplers)
            if (s.gameTex >= 0) s.gameTex += tex_off;
        dst.gameMaterials.push_back(std::move(g));
    }
    return mat_off;
}

// A mesh's material after append_materials. One past the end of its own model's is no material at all (an editor's
// helper mesh) and stays that, whatever is added after it.
uint32_t joined_material(uint32_t own, const ModelPreview& src, uint32_t mat_off) {
    return own < src.materials.size() ? own + mat_off : std::numeric_limits<uint32_t>::max();
}

void add_totals(ModelPreview& dst, const ModelMeshCPU& mesh) {
    dst.totalVerts += static_cast<uint32_t>(mesh.vertices.size());
    dst.totalTris += static_cast<uint32_t>(mesh.indices.size() / 3);
}

// src model space -> dst model space, so src's `sj` lands on dst's `bj` (bind pose).
Mat attach_transform(const ModelPreview& src, int sj, const ModelPreview& dst, int bj) {
    return mul(load(src.joints[static_cast<size_t>(sj)].invWorld),
               inverse(load(dst.joints[static_cast<size_t>(bj)].invWorld)));
}

void transform_vertex(const Mat& t, GVertex& v) {
    auto point = [&](float& x, float& y, float& z) {
        const double nx = x * t[0] + y * t[4] + z * t[8] + t[12];
        const double ny = x * t[1] + y * t[5] + z * t[9] + t[13];
        const double nz = x * t[2] + y * t[6] + z * t[10] + t[14];
        x = static_cast<float>(nx); y = static_cast<float>(ny); z = static_cast<float>(nz);
    };
    auto direction = [&](float& x, float& y, float& z) {
        double nx = x * t[0] + y * t[4] + z * t[8];
        double ny = x * t[1] + y * t[5] + z * t[9];
        double nz = x * t[2] + y * t[6] + z * t[10];
        const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len > 1e-12) { nx /= len; ny /= len; nz /= len; }
        x = static_cast<float>(nx); y = static_cast<float>(ny); z = static_cast<float>(nz);
    };
    point(v.px, v.py, v.pz);
    direction(v.nx, v.ny, v.nz);
    direction(v.tx, v.ty, v.tz);
    direction(v.bx, v.by, v.bz);
}

// Sets a joint's bind local TRS from a row-vector local matrix (p_parent = p_bone * L).
// That is glTF's column-vector T*R*S transposed: row i of L's 3x3 is R's column i times s_i.
// A mirrored matrix gets a negative scale, on the axes where `mirror` has one if that fits.
void set_local(ModelJoint& j, const Mat& l, const float* mirror = nullptr) {
    double r[3][3], s[3];  // r[row][col], column-vector form
    for (int i = 0; i < 3; ++i) {
        s[i] = std::sqrt(l[i * 4] * l[i * 4] + l[i * 4 + 1] * l[i * 4 + 1] + l[i * 4 + 2] * l[i * 4 + 2]);
        for (int k = 0; k < 3; ++k) r[k][i] = s[i] > 1e-12 ? l[i * 4 + k] / s[i] : (k == i ? 1.0 : 0.0);
    }
    const double det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
                       r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    bool flip[3] = {det < 0, false, false};
    if (mirror && (mirror[0] * mirror[4] * mirror[8] < 0) == (det < 0))
        for (int i = 0; i < 3; ++i) flip[i] = mirror[i * 4] < 0;
    for (int i = 0; i < 3; ++i)
        if (flip[i]) {
            s[i] = -s[i];
            for (int k = 0; k < 3; ++k) r[k][i] = -r[k][i];
        }
    double q[4];  // x y z w
    const double tr = r[0][0] + r[1][1] + r[2][2];
    if (tr > 0) {
        const double w = std::sqrt(1 + tr) * 2;
        q[3] = w / 4; q[0] = (r[2][1] - r[1][2]) / w; q[1] = (r[0][2] - r[2][0]) / w; q[2] = (r[1][0] - r[0][1]) / w;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        const double w = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
        q[3] = (r[2][1] - r[1][2]) / w; q[0] = w / 4; q[1] = (r[0][1] + r[1][0]) / w; q[2] = (r[0][2] + r[2][0]) / w;
    } else if (r[1][1] > r[2][2]) {
        const double w = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
        q[3] = (r[0][2] - r[2][0]) / w; q[0] = (r[0][1] + r[1][0]) / w; q[1] = w / 4; q[2] = (r[1][2] + r[2][1]) / w;
    } else {
        const double w = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
        q[3] = (r[1][0] - r[0][1]) / w; q[0] = (r[0][2] + r[2][0]) / w; q[1] = (r[1][2] + r[2][1]) / w; q[2] = w / 4;
    }
    for (int i = 0; i < 4; ++i) j.localQuat[i] = static_cast<float>(q[i]);
    for (int i = 0; i < 3; ++i) j.localPos[i] = static_cast<float>(l[12 + i]);
    for (int i = 0; i < 9; ++i) j.localScale[i] = 0;
    for (int i = 0; i < 3; ++i) j.localScale[i * 4] = static_cast<float>(s[i]);
}

// The matrix of a joint's bind local TRS, the way set_local() splits one.
Mat local_matrix(const ModelJoint& j) {
    const double x = j.localQuat[0], y = j.localQuat[1], z = j.localQuat[2], w = j.localQuat[3];
    const double r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
    Mat l{};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) l[row * 4 + col] = r[row][col] * j.localScale[row * 4];
    for (int k = 0; k < 3; ++k) l[12 + k] = j.localPos[k];
    l[15] = 1;
    return l;
}

// Whether two local binds are the same place, turn and size, but for the file's rounding.
bool same_local(const Mat& a, const Mat& b) {
    for (int i = 0; i < 15; ++i)
        if (std::fabs(a[i] - b[i]) > (i < 12 ? 1e-3 : 1e-2)) return false;
    return true;
}

// Takes the size out of the bind of `m`'s skinned joints from `first` on that hang, however deep, from
// one in `resized`, and of the joints between; the place, turn and geometry stay. A vertex shared by a
// body bone and a bone of another size is right by the glTF rules, but Blender (which also writes the
// .fbx) gives its rest bones no size and blends the two wrongly: the Springer Kit came out three times
// too wide there. A joint nothing is skinned to keeps its size, for the effects on it.
void take_out_size(ModelPreview& m, size_t first, const std::vector<bool>& resized, const std::vector<bool>& skinned) {
    const size_t n = m.joints.size();
    std::vector<bool> under = resized, unit = skinned;
    for (size_t i = first; i < n; ++i)
        if (const int p = m.joints[i].parent; p >= 0 && under[static_cast<size_t>(p)]) under[i] = true;
    for (size_t i = n; i-- > first;) {
        unit[i] = unit[i] && under[i];
        if (const int p = m.joints[i].parent; unit[i] && p >= 0) unit[static_cast<size_t>(p)] = true;
    }
    for (size_t i = first; i < n; ++i) {
        if (!unit[i]) continue;
        Mat w = inverse(load(m.joints[i].invWorld));
        for (int row = 0; row < 3; ++row) {
            double* a = &w[static_cast<size_t>(row) * 4];
            const double len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            if (len > 1e-12)
                for (int k = 0; k < 3; ++k) a[k] /= len;
        }
        const Mat inv = inverse(w);
        for (int k = 0; k < 16; ++k) m.joints[i].invWorld[k] = static_cast<float>(inv[static_cast<size_t>(k)]);
    }
    for (size_t i = first; i < n; ++i) {
        ModelJoint& j = m.joints[i];
        if (!under[i] || j.parent < 0) continue;
        const float mirror[9] = {j.localScale[0], 0, 0, 0, j.localScale[4], 0, 0, 0, j.localScale[8]};
        set_local(j, mul(inverse(load(j.invWorld)), load(m.joints[static_cast<size_t>(j.parent)].invWorld)), mirror);
    }
}

} // namespace

std::array<float, 7> local_from_bind(const ModelPreview& m, size_t joint, float* scale) {
    const ModelJoint& j = m.joints[joint];
    Mat l = inverse(load(j.invWorld));
    if (j.parent >= 0) l = mul(l, load(m.joints[static_cast<size_t>(j.parent)].invWorld));
    ModelJoint tmp;
    set_local(tmp, l, j.localScale);  // the callers keep the joint's scale, with its mirror
    if (scale)
        for (int i = 0; i < 3; ++i) scale[i] = tmp.localScale[i * 4];
    return {tmp.localPos[0], tmp.localPos[1], tmp.localPos[2],
            tmp.localQuat[0], tmp.localQuat[1], tmp.localQuat[2], tmp.localQuat[3]};
}

bool attach_skinned(ModelPreview& dst, const ModelPreview& src, const std::string& src_joint,
                    const std::string& body_joint, bool even_bones) {
    const int sj = find_joint(src, src_joint);
    const int bj = find_joint(dst, body_joint);
    if ((sj < 0 && !src_joint.empty()) || bj < 0) return false;
    const Mat t = sj >= 0 ? attach_transform(src, sj, dst, bj) : inverse(load(dst.joints[static_cast<size_t>(bj)].invWorld));
    const Mat t_inv = inverse(t);
    std::vector<bool> weighted(src.joints.size(), false);
    for (const ModelMeshCPU& mesh : src.meshes)
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < weighted.size()) weighted[v.bidx[k]] = true;
    const size_t first_joint = dst.joints.size();
    bool named_like_the_body = false;

    // src joints dst already has (the shared root) collapse onto the body joint;
    // the rest are appended with their bind moved by t, roots re-parented to it.
    std::unordered_map<std::string, int> in_dst;
    for (size_t i = 0; i < dst.joints.size(); ++i) in_dst.emplace(dst.joints[i].name, static_cast<int>(i));
    std::vector<int> remap(src.joints.size(), bj);
    std::vector<bool> appended(src.joints.size(), false);
    for (size_t i = 0; i < src.joints.size(); ++i) {
        ModelJoint j = src.joints[i];
        if (in_dst.count(j.name)) {
            if (j.parent < 0 || !weighted[i]) continue;
            j.name = "back:" + j.name;
            named_like_the_body = true;
        }
        const int sp = j.parent;
        const bool parent_appended = sp >= 0 && static_cast<size_t>(sp) < i && appended[static_cast<size_t>(sp)];
        const Mat inv_world = mul(t_inv, load(j.invWorld));  // new model -> old model -> bone
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv_world[k]);
        const Mat world = inverse(inv_world);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(world[12 + k]);
        if (parent_appended) {
            j.parent = remap[static_cast<size_t>(sp)];  // local bind unchanged: both moved by t
        } else {
            j.parent = bj;
            set_local(j, mul(world, load(dst.joints[static_cast<size_t>(bj)].invWorld)));
        }
        remap[i] = static_cast<int>(dst.joints.size());
        appended[i] = true;
        dst.joints.push_back(std::move(j));
    }

    const uint32_t mat_off = append_materials(dst, src);
    for (ModelMeshCPU mesh : src.meshes) {
        mesh.materialIndex = joined_material(mesh.materialIndex, src, mat_off);
        const bool rigid = !mesh.hasSkin;
        mesh.hasSkin = true;
        for (GVertex& v : mesh.vertices) {
            transform_vertex(t, v);
            if (rigid) {
                v.bidx[0] = static_cast<uint32_t>(bj);
                v.bidx[1] = v.bidx[2] = v.bidx[3] = 0;
                v.bwt[0] = 1;
                v.bwt[1] = v.bwt[2] = v.bwt[3] = 0;
            } else {
                for (uint32_t& b : v.bidx)
                    if (b < remap.size()) b = static_cast<uint32_t>(remap[b]);
            }
        }
        add_totals(dst, mesh);
        dst.meshes.push_back(std::move(mesh));
    }
    // Its bones can have another size than the holster (the Griffon Hatchling's 0.18): see take_out_size().
    if (named_like_the_body || even_bones) {
        std::vector<bool> resized(dst.joints.size(), false), skinned(dst.joints.size(), false);
        for (size_t i = 0; i < src.joints.size(); ++i)
            if (appended[i]) {
                resized[static_cast<size_t>(remap[i])] = true;
                skinned[static_cast<size_t>(remap[i])] = weighted[i];
            }
        take_out_size(dst, first_joint, resized, skinned);
    }
    return true;
}

size_t move_sockets(ModelPreview& m, const std::vector<castlemist::model::BoneOffset>& moves) {
    const size_t n = m.joints.size();
    std::vector<const castlemist::model::BoneOffset*> own(n, nullptr);
    size_t moved = 0;
    for (size_t j = 0; j < n && !moves.empty(); ++j) {
        const uint64_t token = castlemist::model::tokenizeBoneName(m.joints[j].name);
        for (const castlemist::model::BoneOffset& o : moves)
            if (o.bone == token) own[j] = &o;
        moved += own[j] != nullptr;
    }
    if (!moved) return 0;
    std::vector<Mat> was(n);
    for (size_t j = 0; j < n; ++j) was[j] = inverse(load(m.joints[j].invWorld));
    std::vector<std::optional<Mat>> now(n);   // bone -> model; what does not move keeps its bytes
    const auto place = [&](auto&& self, size_t j) -> const Mat& {
        if (now[j]) return *now[j];
        const int p = m.joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < n && static_cast<size_t>(p) != j;
        const Mat above = child ? self(self, static_cast<size_t>(p)) : Mat{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (!own[j] && (!child || above == was[static_cast<size_t>(p)])) return *(now[j] = was[j]);
        Mat local = child ? mul(was[j], load(m.joints[static_cast<size_t>(p)].invWorld)) : was[j];
        if (own[j]) {
            ModelJoint turn;
            std::copy_n(own[j]->turn, 4, turn.localQuat);
            const double at[3] = {local[12], local[13], local[14]};
            local[12] = local[13] = local[14] = 0;
            local = mul(local_matrix(turn), local);
            for (int k = 0; k < 3; ++k) local[12 + k] = at[k] + own[j]->move[k];
        }
        return *(now[j] = mul(local, above));
    };
    for (size_t j = 0; j < n; ++j) place(place, j);
    for (size_t j = 0; j < n; ++j) {
        ModelJoint& joint = m.joints[j];
        if (own[j]) {
            for (int k = 0; k < 3; ++k) joint.localPos[k] += own[j]->move[k];
            castlemist::model::turn_bone(*own[j], joint.localQuat);
        }
        if (*now[j] == was[j]) continue;
        const Mat inv = inverse(*now[j]);
        for (int k = 0; k < 16; ++k) joint.invWorld[k] = static_cast<float>(inv[static_cast<size_t>(k)]);
        for (int k = 0; k < 3; ++k) joint.pos[k] = static_cast<float>((*now[j])[static_cast<size_t>(12 + k)]);
    }
    for (granny::Anim& clip : m.animClips)
        for (granny::Track& t : clip.tracks)
            for (size_t j = 0; j < n; ++j) {
                if (!own[j] || m.joints[j].name != t.name) continue;
                if (t.pos.dim == 3)
                    for (size_t i = 0; i < t.pos.controls.size(); ++i) t.pos.controls[i] += own[j]->move[i % 3];
                if (t.ori.dim == 4)
                    for (size_t i = 0; i + 3 < t.ori.controls.size(); i += 4) castlemist::model::turn_bone(*own[j], &t.ori.controls[i]);
                break;
            }
    return moved;
}

void size_sockets(ModelPreview& m, const std::vector<std::string>& names, float size) {
    if (!(size > 0) || std::fabs(size - 1) < 1e-4f) return;
    // By joint: how much its own size changes, and how much what its parent's axes measure does.
    const size_t n = m.joints.size();
    std::vector<float> own(n, 1), under(n, 1);
    for (size_t j = 0; j < n; ++j)
        if (std::find(names.begin(), names.end(), m.joints[j].name) != names.end()) own[j] = size;
    for (size_t j = 0; j < n; ++j)
        if (const int p = m.joints[j].parent; p >= 0 && static_cast<size_t>(p) < n && own[static_cast<size_t>(p)] != 1) under[j] = 1 / size;
    for (size_t j = 0; j < n; ++j) {
        ModelJoint& joint = m.joints[j];
        if (own[j] != 1)   // model -> bone: the bone's axes are longer, what is measured in them smaller
            for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 3; ++col) joint.invWorld[row * 4 + col] /= own[j];
        for (float& v : joint.localScale) v *= own[j] * under[j];
        for (float& v : joint.localPos) v *= under[j];
    }
    for (granny::Anim& clip : m.animClips)
        for (granny::Track& t : clip.tracks)
            for (size_t j = 0; j < n; ++j) {
                if (m.joints[j].name != t.name) continue;
                for (float& v : t.sca.controls) v *= own[j] * under[j];
                for (float& v : t.pos.controls) v *= under[j];
                break;
            }
}

bool pose_at_rest(ModelPreview& m, const granny::Anim& clip, float t) {
    const size_t n = m.joints.size();
    std::vector<granny::PoseBone> bones;
    for (const ModelJoint& j : m.joints)
        bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    std::vector<granny::PoseXform> pose;
    granny::composePose(bones, &clip, t, pose);

    std::vector<Mat> posed(n), skin(n), turn(n);  // turn: skin for normals, its cofactors (a size of 0 has no inverse)
    std::vector<bool> moved(n, false);
    bool any = false;
    for (size_t i = 0; i < n; ++i) {
        const granny::PoseXform& p = pose[i];
        Mat w{};
        for (size_t r = 0; r < 3; ++r)
            for (size_t c = 0; c < 3; ++c) w[r * 4 + c] = p.lin[c * 3 + r];
        for (size_t c = 0; c < 3; ++c) w[12 + c] = p.pos[c];
        w[15] = 1;
        posed[i] = w;
        const Mat s = skin[i] = mul(load(m.joints[i].invWorld), w);
        for (size_t k = 0; k < 15; ++k)
            if (std::fabs(s[k] - (k % 5 == 0 ? 1.0 : 0.0)) > (k < 12 ? 1e-3 : 1e-2)) moved[i] = true;
        any = any || moved[i];
        for (size_t r = 0; r < 3; ++r)
            for (size_t c = 0; c < 3; ++c) {
                const size_t r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
                turn[i][r * 4 + c] = s[r1 * 4 + c1] * s[r2 * 4 + c2] - s[r1 * 4 + c2] * s[r2 * 4 + c1];
            }
        const double det = s[0] * turn[i][0] + s[1] * turn[i][1] + s[2] * turn[i][2];
        const double by = std::fabs(det) > 1e-9 ? std::copysign(std::pow(std::fabs(det), -2.0 / 3), det) : 1.0;
        for (double& v : turn[i]) v *= by;
    }
    if (!any) return false;

    for (ModelMeshCPU& mesh : m.meshes) {
        if (!mesh.hasSkin) continue;
        for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
            GVertex& v = mesh.vertices[vi];
            Mat by{}, by_n{};
            double total = 0;
            bool still = true;
            for (int k = 0; k < 4; ++k) {
                if (v.bwt[k] <= 0 || v.bidx[k] >= n) continue;
                total += v.bwt[k];
                still = still && !moved[v.bidx[k]];
                for (size_t c = 0; c < 16; ++c) {
                    by[c] += v.bwt[k] * skin[v.bidx[k]][c];
                    by_n[c] += v.bwt[k] * turn[v.bidx[k]][c];
                }
            }
            if (total <= 0 || still) continue;
            for (double& c : by) c /= total;
            const auto through = [](const Mat& a, float& x, float& y, float& z, bool point) {
                double o[3], len = 0;
                for (size_t c = 0; c < 3; ++c) {
                    o[c] = x * a[c] + y * a[4 + c] + z * a[8 + c] + (point ? a[12 + c] : 0.0);
                    len += o[c] * o[c];
                }
                len = point ? 1.0 : std::sqrt(len);
                if (len < 1e-12) return;  // flattened to a point: the direction it had
                x = static_cast<float>(o[0] / len); y = static_cast<float>(o[1] / len); z = static_cast<float>(o[2] / len);
            };
            through(by, v.px, v.py, v.pz, true);
            through(by_n, v.nx, v.ny, v.nz, false);
            through(by, v.tx, v.ty, v.tz, false);
            through(by, v.bx, v.by, v.bz, false);
            for (MorphTargetCPU& shape : mesh.morphs) {
                if (shape.delta.size() != mesh.vertices.size() * 3) continue;
                float* d = &shape.delta[vi * 3];
                double o[3];
                for (size_t c = 0; c < 3; ++c) o[c] = d[0] * by[c] + d[1] * by[4 + c] + d[2] * by[8 + c];
                for (size_t c = 0; c < 3; ++c) d[c] = static_cast<float>(o[c]);
            }
        }
    }

    // The joints: the pose's place and turn, at the size each had, so a hidden part (size 0) keeps a usable bone.
    std::vector<Mat> was(n), rest(n);
    for (size_t i = 0; i < n; ++i) {
        ModelJoint& j = m.joints[i];
        const int p = j.parent >= 0 && static_cast<size_t>(j.parent) < i ? j.parent : -1;
        was[i] = rest[i] = inverse(load(j.invWorld));
        if (moved[i]) {
            const Mat along = p >= 0 ? mul(mul(was[i], load(m.joints[static_cast<size_t>(p)].invWorld)), rest[static_cast<size_t>(p)])
                                     : was[i];
            for (size_t r = 0; r < 3; ++r) {
                double* a = &rest[i][r * 4];
                double had = 0, len = 0;
                for (size_t c = 0; c < 3; ++c) had += a[c] * a[c];
                const auto square = [&](const Mat& from) {  // row r, at right angles to the rows before it
                    for (size_t c = 0; c < 3; ++c) a[c] = from[r * 4 + c];
                    double full = 0;
                    for (size_t c = 0; c < 3; ++c) full += a[c] * a[c];
                    for (size_t q = 0; q < r; ++q) {
                        const double* b = &rest[i][q * 4];
                        double dot = 0, bb = 0;
                        for (size_t c = 0; c < 3; ++c) dot += a[c] * b[c], bb += b[c] * b[c];
                        if (bb > 0)
                            for (size_t c = 0; c < 3; ++c) a[c] -= b[c] * dot / bb;
                    }
                    len = 0;
                    for (size_t c = 0; c < 3; ++c) len += a[c] * a[c];
                    return len > 1e-8 * had && len > 1e-6 * full;
                };
                if (!square(posed[i]) && !square(along)) square(was[i]);
                if (len > 0)
                    for (size_t c = 0; c < 3; ++c) a[c] *= std::sqrt(had / len);
            }
            for (size_t c = 0; c < 3; ++c) {
                rest[i][12 + c] = posed[i][12 + c];
                j.pos[c] = static_cast<float>(rest[i][12 + c]);
            }
        }
    }
    for (size_t i = 0; i < n; ++i) {
        ModelJoint& j = m.joints[i];
        const int p = j.parent >= 0 && static_cast<size_t>(j.parent) < n && j.parent != static_cast<int>(i) ? j.parent : -1;
        if (moved[i]) {
            const Mat inv = inverse(rest[i]);
            for (size_t k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv[k]);
        }
        if (!moved[i] && (p < 0 || !moved[static_cast<size_t>(p)])) continue;
        const float mirror[9] = {j.localScale[0], 0, 0, 0, j.localScale[4], 0, 0, 0, j.localScale[8]};
        set_local(j, p >= 0 ? mul(rest[i], inverse(rest[static_cast<size_t>(p)])) : rest[i], mirror);
    }
    return true;
}

size_t merge_into(ModelPreview& dst, const ModelPreview& src, bool even_bones) {
    const size_t first = dst.meshes.size();
    if (dst.joints.empty()) {
        dst.joints = src.joints;
        dst.skeletonVersion = src.skeletonVersion;
        dst.skeletonType = src.skeletonType;
        dst.externalSkeletonRef = src.externalSkeletonRef;
        dst.rigProps = src.rigProps;
    }

    // src joint index -> dst joint index, appending the ones dst lacks in src
    // order (so a parent is always mapped before its children).
    std::unordered_map<std::string, int> by_name;
    for (size_t i = 0; i < dst.joints.size(); ++i) by_name.emplace(dst.joints[i].name, static_cast<int>(i));
    const int own = static_cast<int>(dst.joints.size());
    std::vector<int> remap(src.joints.size(), 0);
    std::vector<bool> resized(dst.joints.size(), false);
    for (size_t i = 0; i < src.joints.size(); ++i) {
        auto it = by_name.find(src.joints[i].name);
        if (it != by_name.end()) {
            remap[i] = it->second;
            // How the bone swings: as the body has it, unless this piece has its own say.
            std::shared_ptr<const castlemist::model::SpringBone>& had = dst.joints[static_cast<size_t>(it->second)].spring;
            if (const auto& own = src.joints[i].spring; own && (own->own || !had)) had = own;
            continue;
        }
        ModelJoint j = src.joints[i];
        j.parent = (j.parent >= 0 && static_cast<size_t>(j.parent) < i) ? remap[static_cast<size_t>(j.parent)] : -1;
        // Hung from a joint dst has: its local bind is measured from dst's copy. src's own can have another
        // size (the Holographic Dragon Wings' spine is 0.36 of the body's), and then the bones stood
        // 2.78 times too far out while the geometry was right.
        bool other_size = false;
        if (j.parent >= 0 && j.parent < own) {
            const Mat l = mul(inverse(load(j.invWorld)), load(dst.joints[static_cast<size_t>(j.parent)].invWorld));
            if (!same_local(l, local_matrix(j))) {
                const float was[9] = {j.localScale[0], 0, 0, 0, j.localScale[4], 0, 0, 0, j.localScale[8]};
                set_local(j, l, was);
                for (int k = 0; k < 3; ++k) other_size |= std::fabs(j.localScale[k * 4] - was[k * 4]) > 1e-3f;
            }
        }
        resized.push_back(other_size || even_bones);
        remap[i] = static_cast<int>(dst.joints.size());
        by_name.emplace(j.name, remap[i]);
        dst.joints.push_back(std::move(j));
    }

    const uint32_t mat_off = append_materials(dst, src);
    for (ModelMeshCPU mesh : src.meshes) {
        mesh.materialIndex = joined_material(mesh.materialIndex, src, mat_off);
        if (!remap.empty())
            for (GVertex& v : mesh.vertices)
                for (uint32_t& b : v.bidx)
                    if (b < remap.size()) b = static_cast<uint32_t>(remap[b]);
        add_totals(dst, mesh);
        dst.meshes.push_back(std::move(mesh));
    }
    if (std::find(resized.begin(), resized.end(), true) != resized.end()) {
        std::vector<bool> skinned(dst.joints.size(), false);
        for (size_t i = first; i < dst.meshes.size(); ++i)
            for (const GVertex& v : dst.meshes[i].vertices)
                for (int k = 0; k < 4; ++k)
                    if (v.bwt[k] > 0 && v.bidx[k] < skinned.size()) skinned[v.bidx[k]] = true;
        take_out_size(dst, static_cast<size_t>(own), resized, skinned);
    }
    return first;
}

size_t merge_aligned(ModelPreview& dst, const ModelPreview& src, const std::string& joint, bool even_bones) {
    const int sj = find_joint(src, joint);
    const int bj = find_joint(dst, joint);
    if (sj < 0 || bj < 0) return merge_into(dst, src, even_bones);
    // Turned and moved, never resized: a joint with a scaled bind (the Springer Kit's holster
    // made it 20 times wider, 2026-12-21) must not scale the piece.
    Mat t = attach_transform(src, sj, dst, bj);
    for (int row = 0; row < 3; ++row) {  // Gram-Schmidt over the three axes
        double* a = &t[static_cast<size_t>(row) * 4];
        for (int prev = 0; prev < row; ++prev) {
            const double* b = &t[static_cast<size_t>(prev) * 4];
            const double d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
            for (int k = 0; k < 3; ++k) a[k] -= d * b[k];
        }
        const double len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(len > 1e-9) || !std::isfinite(len)) return merge_into(dst, src, even_bones);  // no usable frame
        for (int k = 0; k < 3; ++k) a[k] /= len;
    }
    const Mat from = inverse(load(src.joints[static_cast<size_t>(sj)].invWorld));
    const Mat to = inverse(load(dst.joints[static_cast<size_t>(bj)].invWorld));
    for (int k = 0; k < 3; ++k)  // the joint's place in src lands on its place in dst
        t[12 + static_cast<size_t>(k)] = to[12 + static_cast<size_t>(k)] -
            (from[12] * t[static_cast<size_t>(k)] + from[13] * t[4 + static_cast<size_t>(k)] + from[14] * t[8 + static_cast<size_t>(k)]);
    double off = 0;
    for (int i = 0; i < 16; ++i) off = std::max(off, std::fabs(t[i] - (i % 5 == 0 ? 1.0 : 0.0)));
    if (off < 1e-4) return merge_into(dst, src, even_bones);  // already there

    ModelPreview moved = src;
    const Mat t_inv = inverse(t);
    for (ModelMeshCPU& mesh : moved.meshes)
        for (GVertex& v : mesh.vertices) transform_vertex(t, v);
    // The joints dst lacks move with the geometry; one hung from a joint dst has
    // gets its local bind from dst's copy of that joint.
    for (ModelJoint& j : moved.joints) {
        if (find_joint(dst, j.name) >= 0) continue;
        const Mat inv_world = mul(t_inv, load(j.invWorld));
        for (int k = 0; k < 16; ++k) j.invWorld[k] = static_cast<float>(inv_world[k]);
        const Mat world = inverse(inv_world);
        for (int k = 0; k < 3; ++k) j.pos[k] = static_cast<float>(world[12 + k]);
        if (j.parent < 0 || static_cast<size_t>(j.parent) >= src.joints.size()) continue;
        const int dp = find_joint(dst, src.joints[static_cast<size_t>(j.parent)].name);
        if (dp >= 0) set_local(j, mul(world, load(dst.joints[static_cast<size_t>(dp)].invWorld)));
    }
    return merge_into(dst, moved, even_bones);
}

bool attach_rigid(ModelPreview& dst, const ModelPreview& weapon, const std::string& weapon_joint,
                  const std::string& body_joint) {
    const int wj = find_joint(weapon, weapon_joint);
    const int bj = find_joint(dst, body_joint);
    if ((wj < 0 && !weapon_joint.empty()) || bj < 0) return false;

    // Weapon model space -> weapon point space -> body model space.
    const Mat t = wj >= 0 ? attach_transform(weapon, wj, dst, bj) : inverse(load(dst.joints[static_cast<size_t>(bj)].invWorld));

    const uint32_t mat_off = append_materials(dst, weapon);
    for (ModelMeshCPU mesh : weapon.meshes) {
        mesh.materialIndex = joined_material(mesh.materialIndex, weapon, mat_off);
        mesh.hasSkin = true;
        for (GVertex& v : mesh.vertices) {
            transform_vertex(t, v);
            v.bidx[0] = static_cast<uint32_t>(bj);
            v.bidx[1] = v.bidx[2] = v.bidx[3] = 0;
            v.bwt[0] = 1;
            v.bwt[1] = v.bwt[2] = v.bwt[3] = 0;
        }
        add_totals(dst, mesh);
        dst.meshes.push_back(std::move(mesh));
    }
    return true;
}

} // namespace castlemist::ripper
