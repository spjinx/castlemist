#include "castlemist/ripper/avatar_manifest.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <sstream>

#include "castlemist/exportgltf/humanoid_map.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/core/write_atomic.h"


namespace castlemist::ripper {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

using M3 = std::array<std::array<double, 3>, 3>;  // [row][col], column vectors

M3 quat_to_matrix(const double q[4]) {
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
             {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
             {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}}};
}

std::array<double, 4> matrix_to_quat(const M3& m) {
    std::array<double, 4> q{};
    const double tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0) {
        const double s = std::sqrt(tr + 1.0) * 2;
        q = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2;
        q = {0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s};
    } else if (m[1][1] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2;
        q = {(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s};
    } else {
        const double s = std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2;
        q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s};
    }
    const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 0)
        for (double& c : q) c /= n;
    if (q[3] < 0)  // one of the two equal quaternions, w >= 0
        for (double& c : q) c = -c;
    return q;
}

double r6(double v) { return std::round(v * 1e6) / 1e6; }

json vec(const std::array<double, 3>& v) { return json::array({r6(v[0]), r6(v[1]), r6(v[2])}); }
json quat(const std::array<double, 4>& q) { return json::array({r6(q[0]), r6(q[1]), r6(q[2]), r6(q[3])}); }

// token64: twelve five-bit letters, then a four-bit variant (ripper/animator.cpp).
char token_stance(uint64_t token) {
    const uint64_t v = token & 0x1Full;
    return v >= 1 && v <= 26 ? static_cast<char>('a' + v - 1) : 0;
}

fs::path from_u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_u8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

} // namespace

std::array<double, 3> gw2_to_export(const float p[3], double scale) {
    return {scale * p[0], -scale * p[2], -scale * p[1]};
}

std::array<double, 4> gw2_rotation_to_export(const float q[4]) {
    // What the .glb carries for a joint node: the root's turn R0 times the mirrored
    // rotation S R S (mirror_x: S = diag(-1, 1, 1)). With C = R0 S, the frame change
    // (x, y, z) -> (x, -z, -y), that is C R S.
    const double qd[4] = {q[0], q[1], q[2], q[3]};
    const M3 r = quat_to_matrix(qd);
    static const double c[3][3] = {{1, 0, 0}, {0, 0, -1}, {0, -1, 0}};
    static const double s[3] = {-1, 1, 1};
    M3 out{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j) {
            double sum = 0;
            for (size_t a = 0; a < 3; ++a) sum += c[i][a] * r[a][j];
            out[i][j] = sum * s[j];
        }
    return matrix_to_quat(out);
}

void joint_bind_rotation(const ModelJoint& j, float out[4]) {
    // invWorld is row-major model -> bone for row vectors (translation in row 3,
    // skeleton_merge.cpp); its 3x3 inverts to the bone's world axes as rows. As a
    // column-vector rotation that is the transpose: R = inverse(A)^T.
    double a[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) a[r][c] = j.invWorld[r * 4 + c];
    const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                       a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                       a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    out[0] = out[1] = out[2] = 0;
    out[3] = 1;
    if (std::fabs(det) < 1e-12) return;
    double inv[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            const int r1 = (c + 1) % 3, r2 = (c + 2) % 3, c1 = (r + 1) % 3, c2 = (r + 2) % 3;
            inv[r][c] = (a[r1][c1] * a[r2][c2] - a[r1][c2] * a[r2][c1]) / det;
        }
    // R = inv^T: column k of R is row k of inv (a bone axis). Gram-Schmidt strips scale and shear.
    std::array<std::array<double, 3>, 3> axis{};
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 3; ++i) axis[static_cast<size_t>(k)][static_cast<size_t>(i)] = inv[k][i];
    auto dot = [](const std::array<double, 3>& u, const std::array<double, 3>& v) {
        return u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
    };
    auto normalize = [&](std::array<double, 3>& u) {
        const double n = std::sqrt(dot(u, u));
        if (n > 0)
            for (double& x : u) x /= n;
        return n > 0;
    };
    if (!normalize(axis[0])) return;
    const double d01 = dot(axis[1], axis[0]);
    for (int i = 0; i < 3; ++i) axis[1][static_cast<size_t>(i)] -= d01 * axis[0][static_cast<size_t>(i)];
    if (!normalize(axis[1])) return;
    axis[2] = {axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1], axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2],
               axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0]};
    M3 rm{};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) rm[static_cast<size_t>(i)][static_cast<size_t>(k)] = axis[static_cast<size_t>(k)][static_cast<size_t>(i)];
    const std::array<double, 4> q = matrix_to_quat(rm);
    for (int k = 0; k < 4; ++k) out[k] = static_cast<float>(q[static_cast<size_t>(k)]);
}

std::string fbx_object_name(const std::string& node) {
    // castlemist_vrchat.py join_pieces: o.name.rsplit("_", 1)[0] if "_" in o.name else o.name
    const size_t us = node.rfind('_');
    return us == std::string::npos ? node : node.substr(0, us);
}

void describe_avatar_export(const ModelPreview& model, const exportgltf::GltfExportResult& written,
                            const std::vector<std::pair<std::string, std::string>>& maps,
                            const std::vector<AvatarClip>& clips, VrchatPrep& prep) {
    prep.meshes.clear();
    prep.omitted_meshes.clear();
    prep.materials.clear();
    prep.clips.clear();
    std::vector<bool> emitted(model.meshes.size(), false);
    for (const exportgltf::GltfEmittedMesh& n : written.meshNodes) {
        if (n.sourceIndex >= model.meshes.size()) continue;
        emitted[n.sourceIndex] = true;
        const ModelMeshCPU& m = model.meshes[n.sourceIndex];
        VrchatMeshInfo info;
        info.piece = m.meshName;
        info.node = n.name;
        info.node_index = n.node;
        info.fbx_object = fbx_object_name(n.name);
        info.material = m.materialIndex;
        info.vertices = m.vertices.size();
        info.blend_shapes = n.morphTargets;  // what the .glb carries, not the prepared mesh's list
        prep.meshes.push_back(std::move(info));
    }
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        if (emitted[i]) continue;
        const ModelMeshCPU& m = model.meshes[i];
        // mesh_export.cpp write_meshes' skip rules, for the reason only.
        const char* reason = m.vertices.empty() || m.indices.size() < 3       ? "empty"
                             : m.materialIndex >= model.materials.size() ? "no material"
                                                                          : "not written";
        prep.omitted_meshes.push_back({m.meshName, m.materialIndex, reason});
    }
    for (const exportgltf::GltfEmittedAnimation& a : written.animations) {
        AvatarClip c;
        c.name = a.name;
        if (a.sourceIndex < clips.size()) {
            c.duration = clips[a.sourceIndex].duration;
            c.token = clips[a.sourceIndex].token;
        }
        prep.clips.push_back(std::move(c));
    }
    for (const ModelMaterialCPU& mat : model.materials) {
        VrchatMaterialInfo info;
        info.name = mat.materialName;
        for (const auto& [material, file] : maps)
            if (material == mat.materialName) info.maps.push_back(file);
        prep.materials.push_back(std::move(info));
    }
}

json avatar_manifest_json(const AvatarManifestInput& in) {
    static const VrchatPrep kEmpty;
    const VrchatPrep& p = in.prep ? *in.prep : kEmpty;
    json j;
    j["format"] = "castlemist-avatar";
    j["manifestVersion"] = kAvatarManifestVersion;
    if (!in.kind.empty()) j["kind"] = in.kind;
    j["castlemistCommit"] = in.commit.empty() ? "unknown" : in.commit;
    j["castlemistCommitDirty"] = in.commit_dirty ? json(*in.commit_dirty) : json(nullptr);
    j["frame"] = {{"space", "gltf"}, {"up", "+Y"}, {"handedness", "right"},
                  {"units", in.scale == 0.0254 ? "metres" : in.scale == 1.0 ? "gw2" : "scaled"},
                  {"scale", in.scale}};
    j["files"] = {{"glb", in.glb}, {"fbx", in.fbx.empty() ? json(nullptr) : json(in.fbx)},
                  {"notes", in.notes.empty() ? json(nullptr) : json(in.notes)}};
    bool any_map = false;
    for (const VrchatMaterialInfo& m : p.materials) any_map = any_map || !m.maps.empty();
    j["files"]["textures"] = any_map && !in.textures_dir.empty() ? json(in.textures_dir) : json(nullptr);

    // Source ids.
    json src = json::object();
    if (in.character) {
        const character::CharacterManifest& c = *in.character;
        src = {{"name", c.name}, {"race", c.race}, {"gender", c.gender}, {"profession", c.profession},
               {"pieces", json::array()}};
        for (const character::ManifestPiece& piece : c.pieces) {
            json dyes = json::array();
            for (const character::ManifestDye& d : piece.dyes)
                dyes.push_back({{"slot", d.slot}, {"colorId", d.color_id}, {"colorName", d.color_name},
                                {"material", d.material}});
            src["pieces"].push_back({{"slot", piece.slot},
                                     {"itemId", piece.item_id},
                                     {"skinId", piece.skin_id},
                                     {"skinName", piece.skin_name},
                                     {"skinType", piece.skin_type},
                                     {"fileIds", piece.file_ids},
                                     {"dyes", std::move(dyes)}});
        }
        if (!c.look_slots.empty()) src["dressUp"] = {{"look", c.look}, {"changed", c.look_slots}};
        if (c.infusion) src["infusion"] = {{"itemId", c.infusion}, {"name", c.infusion_name}};
    }
    j["source"] = std::move(src);

    // Meshes and materials.
    j["materials"] = json::array();
    for (size_t i = 0; i < p.materials.size(); ++i)
        j["materials"].push_back({{"index", i}, {"name", p.materials[i].name}, {"maps", p.materials[i].maps}});
    j["meshes"] = json::array();
    for (const VrchatMeshInfo& m : p.meshes) {
        json mj = {{"piece", m.piece},           {"gltfNode", m.node},     {"gltfNodeIndex", m.node_index},
                   {"fbxObject", m.fbx_object}, {"material", m.material}, {"vertices", m.vertices},
                   {"blendShapes", m.blend_shapes}};
        mj["materialName"] = m.material < p.materials.size() ? json(p.materials[m.material].name) : json(nullptr);
        j["meshes"].push_back(std::move(mj));
    }
    j["omittedMeshes"] = json::array();
    for (const VrchatOmittedMesh& m : p.omitted_meshes)
        j["omittedMeshes"].push_back({{"piece", m.piece}, {"material", m.material}, {"reason", m.reason}});

    // Skeleton.
    j["humanoid"] = json::object();
    for (const auto& [unity, gw2] : p.humanoid) j["humanoid"][unity] = gw2;
    j["joints"] = json::array();
    for (const VrchatJointFate& f : p.joints) {
        std::string to;
        switch (f.kind) {
        case VrchatJointFate::Kind::Kept: to = f.final_name; break;
        case VrchatJointFate::Kind::Folded: to = "folded-into:" + f.folded_into; break;
        case VrchatJointFate::Kind::Pruned: to = "pruned"; break;
        }
        j["joints"].push_back({{"original", f.original}, {"to", to}});
    }
    j["physBones"] = json::array();
    for (const VrchatPhysBoneChain& c : p.chains)
        j["physBones"].push_back({{"root", c.root}, {"kind", c.kind}, {"members", c.members}});

    // Face: the mesh carrying the most VRChat keys, and the keys it carries, in
    // vrchat_face_key_names() order.
    auto has = [](const VrchatMeshInfo& m, const std::string& key) {
        return std::find(m.blend_shapes.begin(), m.blend_shapes.end(), key) != m.blend_shapes.end();
    };
    const VrchatMeshInfo* face = nullptr;
    size_t best = 0;
    for (const VrchatMeshInfo& m : p.meshes) {
        size_t n = 0;
        for (const std::string& key : vrchat_face_key_names()) n += has(m, key) ? 1 : 0;
        if (n > best) {
            best = n;
            face = &m;
        }
    }
    std::vector<std::string> visemes, blinks;
    if (face)
        for (const std::string& key : vrchat_face_key_names())
            if (has(*face, key)) (key.rfind("vrc.v_", 0) == 0 ? visemes : blinks).push_back(key);
    // The face as each file names it: the .glb node (name and index) and the .fbx object.
    j["face"] = {{"mesh", face ? json(face->fbx_object) : json(nullptr)},
                 {"gltfNode", face ? json(face->node) : json(nullptr)},
                 {"gltfNodeIndex", face ? json(face->node_index) : json(nullptr)},
                 {"visemes", visemes},
                 {"blink", blinks}};

    // Eyes and the viewpoint (their midpoint).
    json eyes = {{"left", nullptr}, {"right", nullptr}};
    if (!p.left_eye.empty()) eyes["left"] = {{"bone", p.left_eye}, {"position", vec(gw2_to_export(p.left_eye_pos, in.scale))}};
    if (!p.right_eye.empty())
        eyes["right"] = {{"bone", p.right_eye}, {"position", vec(gw2_to_export(p.right_eye_pos, in.scale))}};
    j["eyes"] = std::move(eyes);
    if (!p.left_eye.empty() && !p.right_eye.empty()) {
        const float mid[3] = {(p.left_eye_pos[0] + p.right_eye_pos[0]) / 2, (p.left_eye_pos[1] + p.right_eye_pos[1]) / 2,
                              (p.left_eye_pos[2] + p.right_eye_pos[2]) / 2};
        j["viewpoint"] = vec(gw2_to_export(mid, in.scale));
    } else {
        j["viewpoint"] = nullptr;
    }

    j["actionpoints"] = json::array();
    for (const VrchatActionpoint& a : p.actionpoints)
        j["actionpoints"].push_back({{"name", a.name},
                                     {"original", a.original},
                                     {"parent", a.parent.empty() ? json(nullptr) : json(a.parent)},
                                     {"inSkeleton", a.in_skeleton},
                                     {"position", vec(gw2_to_export(a.pos, in.scale))},
                                     {"rotation", quat(gw2_rotation_to_export(a.rot))}});

    // Clips (the .glb's animations, as written): stance letter and intro/loop/outro part from
    // the token. A plain clip (variant 0) may or may not cycle: "loop" is then null.
    j["clips"] = json::array();
    if (in.animations)
        for (const AvatarClip& c : in.clips) {
            json cj = {{"name", c.name}, {"duration", r6(c.duration)}};
            const char stance = c.token ? token_stance(c.token) : 0;
            cj["stance"] = stance ? json(std::string(1, stance)) : json(nullptr);
            const uint64_t variant = c.token >> 60;
            if (!c.token) {
                cj["part"] = nullptr;
                cj["loop"] = nullptr;
            } else if (variant == 4 || variant == 8 || variant == 12) {
                cj["part"] = variant == 4 ? "intro" : variant == 8 ? "loop" : "outro";
                cj["loop"] = variant == 8;
            } else {
                cj["part"] = variant == 0 ? "whole" : "other";
                cj["loop"] = nullptr;
            }
            j["clips"].push_back(std::move(cj));
        }
    return j;
}

VrchatPrep model_humanoid_prep(const ModelPreview& model) {
    VrchatPrep prep;
    const exportgltf::HumanoidMap map = exportgltf::humanoid_map(model.joints);
    prep.valid = map.humanoid;
    if (!map.humanoid) return prep;
    const size_t n = model.joints.size();
    for (const ModelJoint& j : model.joints) {
        VrchatJointFate f;
        f.original = j.name;
        f.kind = VrchatJointFate::Kind::Kept;
        f.final_name = j.name;  // the .glb node's name (skeleton_anim_export.cpp write_skeleton)
        prep.joints.push_back(std::move(f));
    }
    for (const exportgltf::HumanoidBone& b : map.bones) {
        prep.humanoid.emplace_back(b.human, b.name);
        if (b.human != "LeftEye" && b.human != "RightEye") continue;
        const bool left = b.human == "LeftEye";
        (left ? prep.left_eye : prep.right_eye) = b.name;
        float* dst = left ? prep.left_eye_pos : prep.right_eye_pos;
        for (int k = 0; k < 3; ++k) dst[k] = model.joints[static_cast<size_t>(b.joint)].pos[k];
    }
    for (const ModelJoint& j : model.joints) {
        if (j.name.rfind("actionpoint:", 0) != 0) continue;
        VrchatActionpoint a;
        a.original = a.name = j.name;
        a.in_skeleton = true;
        if (j.parent >= 0 && static_cast<size_t>(j.parent) < n) a.parent = model.joints[static_cast<size_t>(j.parent)].name;
        for (int k = 0; k < 3; ++k) a.pos[k] = j.pos[k];
        joint_bind_rotation(j, a.rot);
        prep.actionpoints.push_back(std::move(a));
    }
    return prep;
}

namespace {

ModelHumanoidReport write_model_manifest(const ModelPreview& model, const std::string& glb_path_utf8,
                                         const std::string& fbx_name) {
    ModelHumanoidReport r;
    const fs::path glb = from_u8(glb_path_utf8);
    fs::path path = glb;
    path.replace_extension();
    path += ".avatar.json";
    const exportgltf::HumanoidMap map = exportgltf::humanoid_map(model.joints);
    if (!map.humanoid) {
        r.note = map.reason + " No humanoid bone map was written.";
        // A map an earlier export of another model left under this name would now lie.
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) {
            std::string text;
            if (FILE* f = _wfopen(path.c_str(), L"rb")) {
                char buf[4096];
                for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, got);
                std::fclose(f);
            }
            const json old = json::parse(text, nullptr, false);
            auto is = [&](const char* key, const char* value) {   // whatever type the file has there
                const auto it = old.find(key);
                return it != old.end() && it->is_string() && it->get_ref<const std::string&>() == value;
            };
            if (old.is_object() && is("format", "castlemist-avatar") && is("kind", "model"))
                fs::remove(path, ec);
        }
        return r;
    }
    const VrchatPrep prep = model_humanoid_prep(model);
    AvatarManifestInput in;
    in.prep = &prep;
    in.glb = to_u8(glb.filename());
    in.fbx = fbx_name;
    in.scale = 1.0;
    in.kind = "model";
    in.commit = castlemist_build_commit();
    in.commit_dirty = castlemist_build_dirty();
    r.bones = prep.humanoid.size();
    if (!write_avatar_manifest(to_u8(path), avatar_manifest_json(in), r.error)) {
        r.note = "Humanoid rig, but the bone map could not be written: " + r.error;
        return r;
    }
    r.humanoid = true;
    r.manifest = to_u8(path);
    r.note = "Humanoid rig: wrote the bone map " + to_u8(path.filename()) + " (" + std::to_string(r.bones) + " bones). "
             "To use it as a Humanoid in Unity: Castlemist > Make Humanoid.";
    return r;
}

} // namespace

ModelHumanoidReport write_model_humanoid_manifest(const ModelPreview& model, const std::string& glb_path_utf8,
                                                  const std::string& fbx_name) {
    // The export threads that call this catch nothing, and the map is an extra: it never ends an export.
    try {
        return write_model_manifest(model, glb_path_utf8, fbx_name);
    } catch (const std::exception& e) {
        ModelHumanoidReport r;
        r.error = e.what();
        r.note = "The bone map could not be written: " + r.error;
        return r;
    }
}

bool write_avatar_manifest(const std::string& path_utf8, const json& manifest, std::string& error) {
    // The shared atomic writer (core/write_atomic.h, C2 item 3): an exclusively created temporary
    // file beside the manifest, never a fixed name, whose name falls back to a short one of its own
    // when the manifest's name leaves no room (review A11); paths past MAX_PATH work.
    // A name that is not UTF-8 is written with U+FFFD, as the exporters do.
    const std::string text = manifest.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
    return core::write_atomic(from_u8(path_utf8), text, error);
}

} // namespace castlemist::ripper
