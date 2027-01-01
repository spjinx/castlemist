#include "castlemist/core/long_path.h"
#include "castlemist/ripper/vrchat.h"

#include <optional>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <tuple>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_map>

#include "castlemist/character/key_store.h"
#include "castlemist/core/problem_report.h"
#include "castlemist/exportgltf/humanoid_map.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/exportgltf/world_manifest.h"
#include "castlemist/ripper/avatar_manifest.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/skeleton_merge.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace castlemist::ripper {
namespace fs = std::filesystem;

namespace {

std::mutex g_blender_locations_mutex;
fs::path g_blender_executable;
fs::path g_blender_scripts;

fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// Meshes of one avatar piece (meshName: Body, Hair, Coat, ...) sharing a
// material and skinning become one: vertices appended, indices offset, blend
// shapes unioned by name (zero where a part has none). Pieces stay apart.
void merge_meshes_by_piece(ModelPreview& model) {
    std::map<std::tuple<std::string, uint32_t, bool>, std::vector<size_t>> groups;
    for (size_t i = 0; i < model.meshes.size(); ++i)
        groups[{model.meshes[i].meshName, model.meshes[i].materialIndex, model.meshes[i].hasSkin}].push_back(i);
    std::vector<ModelMeshCPU> merged;
    for (const auto& [key, idx] : groups) {
        if (idx.size() == 1) {
            merged.push_back(std::move(model.meshes[idx[0]]));
            continue;
        }
        ModelMeshCPU out;
        out.meshName = std::get<0>(key);
        out.materialIndex = std::get<1>(key);
        out.hasSkin = std::get<2>(key);
        out.hasTangents = true;
        std::vector<std::string> names;  // union of blend shapes, first-seen order
        for (size_t i : idx)
            for (const MorphTargetCPU& t : model.meshes[i].morphs)
                if (std::find(names.begin(), names.end(), t.name) == names.end()) names.push_back(t.name);
        size_t total = 0;
        for (size_t i : idx) total += model.meshes[i].vertices.size();
        out.morphs.resize(names.size());
        for (size_t k = 0; k < names.size(); ++k) {
            out.morphs[k].name = names[k];
            out.morphs[k].delta.assign(total * 3, 0.0f);
        }
        size_t base = 0;
        for (size_t i : idx) {
            ModelMeshCPU& m = model.meshes[i];
            out.hasTangents = out.hasTangents && m.hasTangents;
            out.exportUv1 = out.exportUv1 || m.exportUv1;
            for (uint32_t ix : m.indices) out.indices.push_back(static_cast<uint32_t>(base + ix));
            for (const MorphTargetCPU& t : m.morphs) {
                const size_t k = static_cast<size_t>(std::find(names.begin(), names.end(), t.name) - names.begin());
                out.morphs[k].weight = std::max(out.morphs[k].weight, t.weight);
                std::copy(t.delta.begin(), t.delta.end(), out.morphs[k].delta.begin() + static_cast<std::ptrdiff_t>(base * 3));
            }
            out.vertices.insert(out.vertices.end(), m.vertices.begin(), m.vertices.end());
            base += m.vertices.size();
        }
        out.vertexCount = static_cast<uint32_t>(out.vertices.size());
        merged.push_back(std::move(out));
    }
    model.meshes = std::move(merged);
}

bool is_dynamic_name(const std::string& n) {
    for (const char* k : {"Hair", "Cloth", "Stem", "Cape", "Tail", "Skirt", "Ribbon", "Tassel"})
        if (n.find(k) != std::string::npos) return true;
    return false;
}

} // namespace

const std::vector<std::string> kVrchatActionpoints = {
    "actionpoint:RightHand",   "actionpoint:LeftHand",    "actionpoint:RHolsterBack", "actionpoint:LHolsterBack",
    "actionpoint:RHolsterHip", "actionpoint:LHolsterHip", "actionpoint:CHolsterBack",
};

std::string humanoid_name(const std::string& j) {
    // The one table is exportgltf's (humanoid_map.h); this is its view for the VRChat
    // export: "bone:" joints only, and the name each exported bone gets.
    // bone:Jaw is exported as "JawBone" (the name GW2Face and earlier exports
    // bind to) and mapped as the humanoid Jaw in the manifest (record_prep;
    // owner Q8). Lip sync still runs on the vrc.v_* blend shapes.
    if (j.rfind("bone:", 0) != 0) return std::string();
    const std::string h = exportgltf::humanoid_bone_name(j.substr(5));
    return h == "Jaw" ? std::string("JawBone") : h;
}

namespace {

int joint_index(const ModelPreview& m, const std::string& name) {
    for (size_t i = 0; i < m.joints.size(); ++i)
        if (m.joints[i].name == name) return static_cast<int>(i);
    return -1;
}

// Re-derives a joint's bind local transform after its parent changed.
void relocal(ModelPreview& m, size_t ji) {
    float scale[3];
    const std::array<float, 7> l = local_from_bind(m, ji, scale);
    ModelJoint& j = m.joints[ji];
    for (int k = 0; k < 3; ++k) j.localPos[k] = l[static_cast<size_t>(k)];
    for (int k = 0; k < 4; ++k) j.localQuat[k] = l[static_cast<size_t>(3 + k)];
    for (int k = 0; k < 9; ++k) j.localScale[k] = 0.0f;
    // One but for a joint with a size of its own (a back item's bones).
    for (int k = 0; k < 3; ++k) j.localScale[k * 4] = std::fabs(scale[k] - 1.0f) < 1e-3f ? 1.0f : scale[k];
}

// Removes joint `name`: its skin weight goes to its parent, its children hang
// from that parent (bind pose unchanged). What CATS' "Fix Model" does for the
// extra spine, pelvis and twist bones VRChat's IK trips over.
// `origin` (when given) holds each joint's index in the skeleton make_vrchat_ready was
// handed; the folded joint's entry is recorded in `folded_into` (origin -> origin).
void fold_joint(ModelPreview& m, const std::string& name, std::vector<size_t>* origin = nullptr,
                std::vector<long>* folded_into = nullptr) {
    const int ji = joint_index(m, name);
    if (ji < 0) return;
    const int parent = m.joints[static_cast<size_t>(ji)].parent;
    // No parent, or a malformed one: nothing to fold into. prune_joints treats an
    // out-of-range parent as none (the joint is then kept only if weighted).
    if (parent < 0 || static_cast<size_t>(parent) >= m.joints.size()) return;
    if (origin && folded_into) {
        (*folded_into)[(*origin)[static_cast<size_t>(ji)]] = static_cast<long>((*origin)[static_cast<size_t>(parent)]);
        origin->erase(origin->begin() + ji);
    }
    for (ModelMeshCPU& mesh : m.meshes)
        for (GVertex& v : mesh.vertices) {
            for (int k = 0; k < 4; ++k)
                if (v.bidx[k] == static_cast<uint32_t>(ji)) v.bidx[k] = static_cast<uint32_t>(parent);
            for (int a = 0; a < 4; ++a)  // one bone, one slot
                for (int b = a + 1; b < 4; ++b)
                    if (v.bwt[b] > 0 && v.bidx[a] == v.bidx[b]) {
                        v.bwt[a] += v.bwt[b];
                        v.bwt[b] = 0;
                    }
        }
    for (size_t c = 0; c < m.joints.size(); ++c)
        if (m.joints[c].parent == ji) {
            m.joints[c].parent = parent;
            relocal(m, c);
        }
    // Erase it; shift every index past it.
    m.joints.erase(m.joints.begin() + ji);
    for (ModelJoint& j : m.joints)
        if (j.parent > ji) --j.parent;
    for (ModelMeshCPU& mesh : m.meshes)
        for (GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bidx[k] > static_cast<uint32_t>(ji)) --v.bidx[k];
}

// The humanoid chain VRChat wants: Hips > Spine > Chest > (Neck, Shoulders),
// Hips > UpperLeg, eyes straight under the Head, no twist bones in the arms.
void fix_hierarchy(ModelPreview& m, std::vector<size_t>* origin = nullptr, std::vector<long>* folded_into = nullptr) {
    for (const char* j : {"bone:Spine02", "bone:Pelvis", "bone:TwistElbowL", "bone:TwistElbowR", "bone:TwistWristL",
                          "bone:TwistWristR"})
        fold_joint(m, j, origin, folded_into);
    const int head = joint_index(m, "bone:Head");
    for (const char* eye : {"bone:EyeL", "bone:EyeR"}) {
        const int e = joint_index(m, eye);
        if (e >= 0 && head >= 0 && m.joints[static_cast<size_t>(e)].parent != head) {
            m.joints[static_cast<size_t>(e)].parent = head;
            relocal(m, static_cast<size_t>(e));
        }
    }
}

// Drops joints nothing needs: not humanoid, no skin weight, no kept child, not
// listed in `keep_named`. `origin` (when given) follows the kept joints.
void prune_joints(ModelPreview& model, const std::vector<std::string>& keep_named = {},
                  std::vector<size_t>* origin = nullptr) {
    const size_t n = model.joints.size();
    std::vector<bool> keep(n, false);
    for (const ModelMeshCPU& m : model.meshes)
        for (const GVertex& v : m.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < n) keep[v.bidx[k]] = true;
    for (size_t i = 0; i < n; ++i)
        if (!humanoid_name(model.joints[i].name).empty() ||
            std::find(keep_named.begin(), keep_named.end(), model.joints[i].name) != keep_named.end())
            keep[i] = true;
    for (size_t i = 0; i < n; ++i)  // ancestors of anything kept
        if (keep[i])
            for (int p = model.joints[i].parent; p >= 0 && static_cast<size_t>(p) < n && !keep[static_cast<size_t>(p)];
                 p = model.joints[static_cast<size_t>(p)].parent)
                keep[static_cast<size_t>(p)] = true;
    std::vector<int> remap(n, -1);
    std::vector<ModelJoint> kept;
    std::vector<size_t> kept_origin;
    for (size_t i = 0; i < n; ++i)
        if (keep[i]) {
            remap[i] = static_cast<int>(kept.size());
            kept.push_back(model.joints[i]);
            if (origin) kept_origin.push_back((*origin)[i]);
        }
    if (origin) *origin = std::move(kept_origin);
    for (ModelJoint& j : kept)
        j.parent = j.parent >= 0 && static_cast<size_t>(j.parent) < n ? remap[static_cast<size_t>(j.parent)] : -1;
    for (ModelMeshCPU& m : model.meshes)
        for (GVertex& v : m.vertices)
            for (int k = 0; k < 4; ++k)
                v.bidx[k] = v.bidx[k] < n && remap[v.bidx[k]] >= 0 ? static_cast<uint32_t>(remap[v.bidx[k]]) : 0;
    model.joints = std::move(kept);
}

// The joint map, chains, actionpoints and eyes for the avatar manifest. `input` is the
// skeleton make_vrchat_ready was given; `origin[i]` the input index of prepared joint i;
// `folded_into` input -> input (-1 = not folded); `renamed` the prepared joints' final names
// (model still carries the GW2 names).
void record_prep(VrchatPrep& prep, const std::vector<ModelJoint>& input, const std::vector<size_t>& origin,
                 const std::vector<long>& folded_into, const ModelPreview& model, const std::vector<std::string>& renamed,
                 const std::vector<std::pair<size_t, const char*>>& chain_roots) {
    prep = VrchatPrep{};
    prep.valid = true;
    std::vector<long> kept_as(input.size(), -1);  // input -> prepared joint
    for (size_t i = 0; i < origin.size(); ++i) kept_as[origin[i]] = static_cast<long>(i);
    // The exported joint an input joint ended up in: itself, the joint it was folded
    // into, or (pruned) its nearest surviving ancestor. -1 = none.
    auto surviving = [&](long o) {
        for (size_t guard = 0; o >= 0 && guard <= input.size(); ++guard) {
            const size_t u = static_cast<size_t>(o);
            if (kept_as[u] >= 0) return kept_as[u];
            o = folded_into[u] >= 0 ? folded_into[u] : static_cast<long>(input[u].parent);
            if (o >= static_cast<long>(input.size())) return -1L;
        }
        return -1L;
    };
    for (size_t o = 0; o < input.size(); ++o) {
        VrchatJointFate f;
        f.original = input[o].name;
        if (kept_as[o] >= 0) {
            f.kind = VrchatJointFate::Kind::Kept;
            f.final_name = renamed[static_cast<size_t>(kept_as[o])];
        } else if (const long s = folded_into[o] >= 0 ? surviving(folded_into[o]) : -1L; s >= 0) {
            // Folded, and the destination (followed through later folds and prunes) survives.
            f.kind = VrchatJointFate::Kind::Folded;
            f.folded_into = renamed[static_cast<size_t>(s)];
        } else {  // pruned, or folded into a branch that was pruned whole
            f.kind = VrchatJointFate::Kind::Pruned;
        }
        prep.joints.push_back(std::move(f));
    }
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const std::string h = humanoid_name(model.joints[i].name);
        // The jaw is the humanoid Jaw (owner Q8) although its bone keeps the name "JawBone".
        if (!h.empty() && h == renamed[i]) prep.humanoid.emplace_back(h == "JawBone" ? "Jaw" : h, model.joints[i].name);
        if (renamed[i] == "LeftEye" || renamed[i] == "RightEye") {
            const bool left = renamed[i] == "LeftEye";
            (left ? prep.left_eye : prep.right_eye) = renamed[i];
            float* dst = left ? prep.left_eye_pos : prep.right_eye_pos;
            for (int k = 0; k < 3; ++k) dst[k] = model.joints[i].pos[k];
        }
    }
    std::vector<std::vector<size_t>> children(model.joints.size());
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const int p = model.joints[i].parent;
        if (p >= 0 && static_cast<size_t>(p) < model.joints.size()) children[static_cast<size_t>(p)].push_back(i);
    }
    for (const auto& [root, kind] : chain_roots) {
        VrchatPhysBoneChain c;
        c.root = renamed[root];
        c.kind = kind;
        std::vector<size_t> stack = {root};
        while (!stack.empty()) {
            const size_t j = stack.back();
            stack.pop_back();
            c.members.push_back(renamed[j]);
            for (auto it = children[j].rbegin(); it != children[j].rend(); ++it) stack.push_back(*it);
        }
        prep.chains.push_back(std::move(c));
    }
    for (size_t o = 0; o < input.size(); ++o) {
        if (input[o].name.rfind("actionpoint:", 0) != 0) continue;
        VrchatActionpoint a;
        a.original = input[o].name;
        a.in_skeleton = kept_as[o] >= 0;
        a.name = a.in_skeleton ? renamed[static_cast<size_t>(kept_as[o])] : "AP_" + input[o].name.substr(12);
        std::replace(a.name.begin(), a.name.end(), ':', '_');
        const long s = surviving(input[o].parent);
        a.parent = s >= 0 ? renamed[static_cast<size_t>(s)] : std::string();
        for (int k = 0; k < 3; ++k) a.pos[k] = input[o].pos[k];
        joint_bind_rotation(input[o], a.rot);
        prep.actionpoints.push_back(std::move(a));
    }
}

} // namespace

std::vector<std::string> make_vrchat_ready(ModelPreview& model, VrchatPrep* prep,
                                           const std::vector<std::string>& keep_joints, ClipRebaseReport* clips) {
    // The input skeleton, for the joint map: names, parents, bind transforms.
    const std::vector<ModelJoint> input = prep ? model.joints : std::vector<ModelJoint>{};
    std::vector<size_t> origin(input.size());
    for (size_t i = 0; i < origin.size(); ++i) origin[i] = i;
    std::vector<long> folded_into(input.size(), -1);

    // The same two UV sets on every mesh -- UV0, and UV1 (tile 0 unless a body
    // part already has its discard tile) -- so joined meshes keep them aligned.
    for (ModelMeshCPU& m : model.meshes) {
        if (m.exportUv1) continue;
        m.exportUv1 = true;
        for (GVertex& v : m.vertices) {
            v.uv1[0][0] = std::clamp(v.u - std::floor(v.u), 1e-4f, 1 - 1e-4f);
            v.uv1[0][1] = std::clamp(v.v - std::floor(v.v), 1e-4f, 1 - 1e-4f);
        }
    }
    add_vrchat_face_keys(model);
    // VRChat drives one face renderer. The beard shares BodyAtlas and the body skin,
    // so the existing merge puts its slider and viseme deltas into the Body keys.
    for (ModelMeshCPU& m : model.meshes)
        if (m.meshName == "Beard") m.meshName = "Body";
    merge_meshes_by_piece(model);
    // The skeleton the clips were authored for, before folding moves joints under new parents.
    const std::vector<ModelJoint> authored = model.animClips.empty() ? std::vector<ModelJoint>{} : model.joints;
    fix_hierarchy(model, prep ? &origin : nullptr, prep ? &folded_into : nullptr);
    prune_joints(model, keep_joints, prep ? &origin : nullptr);
    if (!authored.empty()) {  // by GW2 name, before the renaming below (T05-F01)
        ClipRebaseReport r = rebase_clips(model, authored);
        if (clips) *clips = std::move(r);
    }
    for (ModelMaterialCPU& m : model.materials) {  // "import2:AmatShader1" -> "AmatShader1"
        const size_t c = m.materialName.rfind(':');
        if (c != std::string::npos) m.materialName = m.materialName.substr(c + 1);
    }

    // Rename: humanoid names first, then the rest without prefixes, unique.
    std::set<std::string> used;
    std::vector<std::string> renamed(model.joints.size());
    for (size_t i = 0; i < model.joints.size(); ++i) {
        renamed[i] = humanoid_name(model.joints[i].name);
        if (!renamed[i].empty()) used.insert(renamed[i]);
    }
    for (size_t i = 0; i < model.joints.size(); ++i) {
        if (!renamed[i].empty()) continue;
        std::string n = model.joints[i].name;
        if (n.rfind("actionpoint:", 0) == 0) n = "AP_" + n.substr(12);
        else if (n.rfind("bone:", 0) == 0) n = n.substr(5);
        std::replace(n.begin(), n.end(), ':', '_');
        if (n.empty()) n = "Joint";
        std::string unique = n;
        for (int k = 2; used.count(unique); ++k) unique = n + "_" + std::to_string(k);
        used.insert(unique);
        renamed[i] = unique;
    }
    // PhysBone chain roots: dynamic bones whose parent isn't one, and a back
    // item's own bones (hung under a holster point).
    std::vector<std::string> chains;
    std::vector<std::pair<size_t, const char*>> chain_roots;  // joint, kind (for the manifest)
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const int p = model.joints[i].parent;
        const bool has_parent = p >= 0 && static_cast<size_t>(p) < model.joints.size();
        const bool under_holster = has_parent &&
                                   model.joints[static_cast<size_t>(p)].name.rfind("actionpoint:", 0) == 0 &&
                                   model.joints[i].name.rfind("actionpoint:", 0) != 0;
        if (under_holster) {
            chains.push_back(renamed[i]);
            chain_roots.emplace_back(i, "back item");
            continue;
        }
        if (!is_dynamic_name(renamed[i])) continue;
        if (has_parent && is_dynamic_name(renamed[static_cast<size_t>(p)])) continue;
        chains.push_back(renamed[i]);
        chain_roots.emplace_back(i, renamed[i].find("Hair") != std::string::npos   ? "hair"
                                    : renamed[i].find("Stem") != std::string::npos ? "stem"
                                                                                   : "cloth");
    }
    if (prep) record_prep(*prep, input, origin, folded_into, model, renamed, chain_roots);
    // Clip tracks find their joint by name (skeleton_anim_export.cpp), so they are renamed with it;
    // otherwise every clip keeps only the tracks of joints whose names did not change. A track that
    // matches no surviving joint (folded, pruned: its motion already rebased onto the kept joints)
    // is dropped here, before the renaming: kept under its old name it could take a joint's new
    // name (a pruned leaf "Head" and bone:Head renamed "Head") and animate the wrong joint.
    std::map<std::string, std::string> rename;
    for (size_t i = 0; i < model.joints.size(); ++i) rename[model.joints[i].name] = renamed[i];
    for (castlemist::granny::Anim& clip : model.animClips) {
        std::vector<castlemist::granny::Track> kept;
        kept.reserve(clip.tracks.size());
        for (castlemist::granny::Track& t : clip.tracks)
            if (auto it = rename.find(t.name); it != rename.end()) {
                t.name = it->second;
                kept.push_back(std::move(t));
            }
        clip.tracks = std::move(kept);
    }
    for (size_t i = 0; i < model.joints.size(); ++i) model.joints[i].name = renamed[i];
    return chains;
}

bool blender_folder_newer(const std::string& a, const std::string& b) {
    // The numbers in each name, compared as numbers ("Blender 4.10" > "Blender 4.5").
    auto nums = [](const std::string& s) {
        std::vector<long> v;
        for (size_t i = 0; i < s.size();) {
            if (s[i] >= '0' && s[i] <= '9') {
                long n = 0;
                for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i) n = n * 10 + (s[i] - '0');
                v.push_back(n);
            } else {
                ++i;
            }
        }
        return v;
    };
    const std::vector<long> va = nums(a), vb = nums(b);
    if (va != vb) return std::lexicographical_compare(vb.begin(), vb.end(), va.begin(), va.end());
    return a > b;
}

void set_blender_locations(fs::path executable, fs::path scripts) {
    std::lock_guard<std::mutex> lock(g_blender_locations_mutex);
    g_blender_executable = std::move(executable);
    g_blender_scripts = std::move(scripts);
}

std::string find_blender() {
    fs::path configured;
    {
        std::lock_guard<std::mutex> lock(g_blender_locations_mutex);
        configured = g_blender_executable;
    }
    std::error_code configured_error;
    if (fs::is_regular_file(configured, configured_error)) return to_utf8(configured);
    fs::path best;
    std::error_code ec;
    for (const char* root : {"C:\\Program Files\\Blender Foundation", "C:\\Program Files (x86)\\Blender Foundation"}) {
        if (!fs::exists(root, ec)) continue;
        for (const auto& d : fs::directory_iterator(root, ec)) {
            const fs::path exe = d.path() / "blender.exe";
            if (fs::exists(exe, ec) &&
                (best.empty() ||
                 blender_folder_newer(d.path().filename().string(), best.parent_path().filename().string())))
                best = exe;
        }
    }
    return best.empty() ? std::string() : to_utf8(best);
}

namespace {

// One argument for CreateProcessW's command line, quoted as the MSVC runtime
// (and Blender's argv) reads it: backslashes before a quote are doubled.
std::wstring quote_arg(const std::wstring& a) {
    std::wstring q = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'"') q.append(slashes * 2 + 1, L'\\');
        else q.append(slashes, L'\\');
        slashes = 0;
        q += c;
    }
    q.append(slashes * 2, L'\\');
    return q + L"\"";
}

// Follows Blender's output file while it runs: whole new lines go to read_blender_line.
class BlenderOutput {
public:
    BlenderOutput(const std::string& pathUtf8, core::JobProgress* progress) : path_(from_utf8(pathUtf8)), progress_(progress) {}
    void poll() {
        if (!progress_) return;
        std::ifstream f(path_, std::ios::binary);
        if (!f || !f.seekg(at_)) return;
        char buf[16384];
        for (;;) {
            f.read(buf, sizeof buf);
            const std::streamsize n = f.gcount();
            if (n <= 0) return;
            at_ += n;
            for (std::streamsize i = 0; i < n; ++i) {
                if (buf[i] != '\n') { if (line_.size() < 512) line_ += buf[i]; continue; }
                read_blender_line(line_, *progress_);
                line_.clear();
            }
        }
    }

private:
    fs::path path_;
    core::JobProgress* progress_;
    std::streamoff at_ = 0;
    std::string line_;
};

// Runs `<blender> -b --factory-startup --python-exit-code 1 -P <script> -- <args...>` headless;
// true when it exits with 0 inside `timeoutMs`, else false + `log`. With
// `logPath`, Blender's stdout and stderr go to that file, and on failure
// castlemist's reason is appended after them. `progress` follows what the script prints.
bool run_blender(const std::string& blender, const std::string& script, const std::vector<std::string>& args,
                 std::string& log, const std::string& logPathIn, unsigned long timeoutMs,
                 const std::atomic<bool>* cancel = nullptr, core::JobProgress* progress = nullptr) {
    // Progress is read from the output, so an export that keeps no log gets one in the temp folder.
    std::string logPath = logPathIn;
    struct TempLog {
        fs::path path;
        ~TempLog() {
            std::error_code ec;
            if (!path.empty()) fs::remove(path, ec);
        }
    } temp;
    if (progress && logPath.empty()) {
        static std::atomic<unsigned> serial{0};
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec);
        if (!ec) {
            temp.path = dir / ("castlemist_blender_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++serial) + ".log");
            logPath = to_utf8(temp.path);
        }
    }
    if (cancel && cancel->load()) {
        log = "Blender stopped: export cancelled";
        return false;
    }
    // The log stays in the export, and Blender writes whole paths: without the user's folders.
    struct TidyLog {
        fs::path path;
        ~TidyLog() {
            if (path.empty()) return;
            try {
                std::ifstream in(path, std::ios::binary);
                const std::string text(std::istreambuf_iterator<char>(in), {});
                in.close();
                const std::string clean = report::log_text(text, path.parent_path());
                if (clean != text) std::ofstream(path, std::ios::binary | std::ios::trunc) << clean;
            } catch (const std::exception&) {}   // the log only
        }
    } tidy{from_utf8(logPathIn)};
    // --python-exit-code: an uncaught exception in the script exits non-zero
    // (Blender's default is 0).
    std::wstring cmd = quote_arg(from_utf8(blender).wstring()) + L" -b --factory-startup --python-exit-code 1 -P " +
                       quote_arg(from_utf8(script).wstring()) + L" --";
    for (const std::string& a : args) cmd += L" " + quote_arg(from_utf8(a).wstring());

    HANDLE out = INVALID_HANDLE_VALUE;
    if (!logPath.empty()) {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof sa;
        sa.bInheritHandle = TRUE;
        out = CreateFileW(from_utf8(logPath).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    const bool capture = out != INVALID_HANDLE_VALUE;
    // The reason goes after whatever Blender wrote.
    auto fail = [&](std::string why) {
        log = std::move(why);
        if (capture) {
            const std::string line = "\r\n[castlemist] " + log + "\r\n";
            DWORD written = 0;
            SetFilePointer(out, 0, nullptr, FILE_END);
            WriteFile(out, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
            CloseHandle(out);
        }
        return false;
    };

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (capture) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = nullptr;
        si.hStdOutput = out;
        si.hStdError = out;
    }
    // Blender runs in a job object that kills it when the job's last handle
    // closes: if castlemist exits (or dies) during a conversion, Blender goes
    // with it instead of converting on, invisible, for up to the limit (review I5).
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim)) {
            CloseHandle(job);
            job = nullptr;
        }
    }
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, capture ? TRUE : FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
        if (job) CloseHandle(job);
        return fail("could not start Blender (" + std::to_string(GetLastError()) + ")");
    }
    if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
        CloseHandle(job);   // still runs, only without the kill-on-exit guarantee
        job = nullptr;
    }
    ResumeThread(pi.hThread);
    // Waits in slices so a cancel (the app closing) stops Blender promptly.
    BlenderOutput output(logPath, capture ? progress : nullptr);
    const ULONGLONG start = GetTickCount64();
    DWORD w = WAIT_TIMEOUT;
    bool cancelled = false;
    for (;;) {
        const ULONGLONG used = GetTickCount64() - start;
        if (used >= timeoutMs) break;
        w = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(std::min<ULONGLONG>(250, timeoutMs - used)));
        if (w != WAIT_TIMEOUT) break;
        if (cancel && cancel->load()) { cancelled = true; break; }
        output.poll();
    }
    output.poll();
    if (w != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 10 * 1000);   // let it go before the log is appended to
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
    if (cancelled) return fail("Blender stopped: export cancelled");
    if (w != WAIT_OBJECT_0) return fail("Blender timed out after " + std::to_string(timeoutMs / 1000) + " s");
    if (code != 0) return fail("Blender exited with " + std::to_string(code));
    if (capture) CloseHandle(out);
    return true;
}

// Blender's binary FBX writer (io_scene_fbx/encode_bin.py) writes these bytes first
// and last. A file interrupted after the header must not count as a finished export.
bool complete_fbx(const fs::path& path) {
    constexpr char header[] = "Kaydara FBX Binary  \0\x1a\0";
    constexpr char footer[] = "\xf8\x5a\x8c\x6a\xde\xf5\xd9\x7e\xec\xe9\x0c\xe3\x75\x8f\x29\x0b";
    char head[sizeof(header) - 1], tail[sizeof(footer) - 1];
    std::ifstream f(path, std::ios::binary);
    return f.read(head, sizeof head) && std::memcmp(head, header, sizeof head) == 0 &&
           f.seekg(-static_cast<std::streamoff>(sizeof tail), std::ios::end) &&
           f.read(tail, sizeof tail) && std::memcmp(tail, footer, sizeof tail) == 0;
}

// The model / avatar conversion: <glb> <fbx> [--mode <mode>]; it must also leave the .fbx.
bool run_blender(const std::string& blender, const std::string& script, const std::string& glb, const std::string& fbx,
                 std::string& log, const char* mode, const std::string& logPath, const VrchatOptions& vrc,
                 unsigned long timeoutMs = 10 * 60 * 1000) {
    std::vector<std::string> args = {glb, fbx};
    if (mode) {
        args.push_back("--mode");
        args.push_back(mode);
    }
    if (!vrc.save_blend) args.push_back("--no-blend");
    std::string why;
    const bool ran = run_blender(blender, script, args, why, logPath, timeoutMs, vrc.cancel, vrc.progress);
    if (ran && complete_fbx(from_utf8(fbx))) return true;
    if (!ran) {   // the reason is already in the log
        std::error_code ec;   // stopped or crashed while writing: no cut-off .fbx stays
        if (!complete_fbx(from_utf8(fbx))) fs::remove(from_utf8(fbx), ec);
        log = why;
        return false;
    }
    log = "Blender left a missing or incomplete .fbx";
    if (!logPath.empty()) std::ofstream(from_utf8(logPath), std::ios::binary | std::ios::app) << "\r\n[castlemist] " << log << "\r\n";
    return false;
}

// tools/blender/<name> in the castlemist tree the running executable sits in.
std::string default_script(const char* name = "castlemist_vrchat.py") {
    {
        std::lock_guard<std::mutex> lock(g_blender_locations_mutex);
        if (!g_blender_scripts.empty()) return to_utf8(g_blender_scripts / name);
    }
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return to_utf8(character::find_castlemist_root(fs::path(exe).parent_path()) / "tools" / "blender" / name);
}

std::string safe_name(std::string s) {
    for (char& c : s)
        if (std::string("\\/:*?\"<>|").find(c) != std::string::npos) c = '_';
    return s.empty() ? "avatar" : s;
}

// The steps the model / avatar script takes: open, textures, .blend, animations, .fbx.
int blender_steps(bool blend, bool clips) { return 3 + (blend ? 1 : 0) + (clips ? 1 : 0); }

constexpr char kOpenInBlender[] = "Opening the model in Blender";

} // namespace

bool read_blender_line(const std::string& raw, core::JobProgress& p) {
    std::istringstream in(raw);
    std::string key;
    in >> key;
    if (key == "CM_COUNT") {
        size_t done = 0, total = 0;
        std::string unit;
        if (!(in >> done >> total) || !total) return false;
        in >> unit;
        p.count(done, total, unit);
        return true;
    }
    if (key != "CM_STEP") return false;
    std::string step;
    in >> step;
    if (step == "textures") p.next("Saving the textures in Blender");
    else if (step == "blend") p.next("Saving the .blend file");
    else if (step == "clips") p.next("Adding the animations in Blender");
    else if (step == "fbx") p.last("Making the FBX in Blender");
    else return false;
    return true;
}

std::string write_vrchat_maps(const ModelPreview& model, const std::string& glb_path,
                              std::vector<std::pair<std::string, std::string>>* written, std::string* error,
                              exportgltf::ExportPngs* shared) {
    const fs::path glb = from_utf8(glb_path);
    const fs::path dir = glb.parent_path() / (glb.stem().wstring() + L" Textures");
    std::error_code ec;
    bool any = false;
    auto failed = [&](const std::string& why) {
        if (error && error->empty()) *error = why;
    };
    // The maps in the order they are written; their PNGs come from the .glb's own where they are the
    // same picture, else they are made on all cores.
    struct Map { std::string file; int w, h, tex; std::vector<uint8_t> rgba; exportgltf::PngBytes png; };
    std::vector<Map> maps;
    auto save = [&](const std::string& file, int w, int h, int i, std::vector<uint8_t> rgba = {}) {
        const std::vector<uint8_t>& px = rgba.empty() ? model.textures[static_cast<size_t>(i)].rgba : rgba;
        if (w <= 0 || h <= 0 || px.size() < static_cast<size_t>(w) * h * 4) return;
        maps.push_back({file, w, h, i, std::move(rgba), nullptr});
    };
    auto write = [&](const Map& m) {
        core::make_dirs(dir, ec);
        const fs::path path = dir / from_utf8(m.file + ".png");
        if (m.png->empty()) return failed("cannot encode " + to_utf8(path));
        bool ok = false;
        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (out) {
                out.write(reinterpret_cast<const char*>(m.png->data()), static_cast<std::streamsize>(m.png->size()));
                out.close();
                ok = !out.fail();
            }
        }
        if (!ok) {  // listed only when written; a partial file is not left behind
            if (fs::is_regular_file(path, ec)) fs::remove(path, ec);
            return failed("cannot write " + to_utf8(path));
        }
        any = true;
        if (written) written->emplace_back(m.file.substr(0, m.file.find(" - ")), m.file + ".png");
    };
    auto tex = [&](int i) -> const ModelTextureCPU* {
        return i >= 0 && static_cast<size_t>(i) < model.textures.size() ? &model.textures[static_cast<size_t>(i)] : nullptr;
    };
    for (const ModelMaterialCPU& mat : model.materials) {
        // CharacterAtlas, and its extra pages (CharacterAtlas2, ...: armor on another layout, assemble.cpp);
        // a glow material shares its page's maps.
        const std::string n = mat.materialName;
        if (n != "BodyAtlas" && (n.rfind("CharacterAtlas", 0) != 0 || n.rfind("CharacterAtlasGlow", 0) == 0)) continue;
        if (const ModelTextureCPU* t = tex(mat.diffuseTex)) save(n + " - BaseColor", t->width, t->height, mat.diffuseTex);
        if (const ModelTextureCPU* t = tex(mat.normalTex)) save(n + " - Normal", t->width, t->height, mat.normalTex);
        if (const ModelTextureCPU* t = tex(mat.emissiveTex)) save(n + " - Emission", t->width, t->height, mat.emissiveTex);
        if (const ModelTextureCPU* t = tex(mat.metalRoughTex)) {
            // glTF (G = roughness, B = metal) -> Unity (R = metal, A = smoothness).
            std::vector<uint8_t> ms(t->rgba.size());
            for (size_t i = 0; i + 3 < ms.size(); i += 4) {
                ms[i] = ms[i + 1] = ms[i + 2] = t->rgba[i + 2];
                ms[i + 3] = static_cast<uint8_t>(255 - t->rgba[i + 1]);
            }
            save(n + " - MetallicSmoothness", t->width, t->height, mat.metalRoughTex, std::move(ms));
        }
        for (const auto& ex : mat.extraTextures)
            if (ex.role == "decal")
                if (const ModelTextureCPU* t = tex(ex.texIndex)) save(n + " - Detail", t->width, t->height, ex.texIndex);
    }
    exportgltf::ExportPngs own;
    exportgltf::ExportPngs& pngs = shared ? *shared : own;
    exportgltf::parallel_for(maps.size(), [&](size_t k) {
        Map& m = maps[k];
        const size_t i = static_cast<size_t>(m.tex);
        if (!m.rgba.empty()) m.png = pngs.cache.get(m.w, m.h, m.rgba);
        else if (i < pngs.textures.size() && pngs.textures[i]) m.png = pngs.textures[i];
        else m.png = pngs.cache.get(m.w, m.h, model.textures[i].rgba);
    });
    for (const Map& m : maps) write(m);
    return any ? to_utf8(dir) : std::string();
}

VrchatModelReport export_vrchat_model(const ModelPreview& full, const std::string& parentDirUtf8,
                                      const std::string& name, uint32_t modelFileId, const VrchatOptions& vrcIn) {
    VrchatModelReport r;
    // The clip choice: a copy without the clips left out, only when some are.
    const ClipPickResult pick = plan_clip_pick(full, vrcIn.clips);
    if (r.error = clip_pick_error(full, pick); !r.error.empty()) return r;
    std::optional<ModelPreview> slim;
    if (pick.kept < pick.total) {
        slim.emplace(full);
        keep_clips(*slim, pick.keep);
    }
    const ModelPreview& model = slim ? *slim : full;
    r.clipsTotal = pick.total;
    r.clipNote = pick.note;
    VrchatOptions vrc = vrcIn;
    if (pick.kept < pick.total && !vrc.clips_hint.empty()) r.clipNote += " " + vrc.clips_hint;
    // A very big set: no .blend unless asked for.
    if (pick.kept > kBlendClips && vrc.save_blend && !vrc.big_blend) {
        vrc.save_blend = false;
        r.clipNote += " No .blend was written: with " + std::to_string(pick.kept) + " animations it would be about " +
                      blend_size_text(pick.kept) + ".";
    }
    const unsigned long timeoutMs = vrchat_model_timeout_ms(pick.kept);
    const std::string blender = vrc.blender_exe == "-" ? std::string() : vrc.blender_exe.empty() ? find_blender() : vrc.blender_exe;
    const std::string script = vrc.script.empty() ? default_script() : vrc.script;
    std::error_code ec;
    if (vrc.progress) {
        const bool converts = !blender.empty() && fs::exists(from_utf8(script), ec);
        vrc.progress->plan(1 + (converts ? blender_steps(vrc.save_blend, pick.kept > 0) : 0));
        vrc.progress->next("Saving the model and its textures");
    }
    const std::string safe = exportgltf::safe_file_name(name);
    const fs::path dir = from_utf8(parentDirUtf8) / from_utf8(safe);
    exportgltf::VrchatFolderOptions folder;
    folder.gltf.unmirror = true;
    folder.gltf.cancel = vrc.cancel;
    const exportgltf::VrchatFolderResult f = exportgltf::write_vrchat_folder(model, to_utf8(dir), safe, modelFileId, folder);
    r.folder = f.folder.empty() ? to_utf8(dir) : f.folder;
    r.glb = f.glb;
    r.materials = f.materials;
    r.clips = f.clips;
    r.warnings = f.warnings;
    r.missingTextures = f.missingTextures;
    r.textureLogPath = f.textureLogPath;
    if (!f.ok) {
        r.error = f.error;
        return r;
    }
    r.ok = true;
    // The humanoid bone map, when the rig is one. Blender's script reads it.
    auto humanoid = [&](const std::string& fbxName) {
        const ModelHumanoidReport h = write_model_humanoid_manifest(model, r.glb, fbxName);
        r.avatarManifest = h.manifest;
        r.humanoidNote = h.note;
        return h.humanoid;
    };
    const bool isHumanoid = humanoid({});
    if (vrc.blender_exe == "-") {
        r.blender = "Blender skipped (disabled)";
        return r;
    }
    if (blender.empty()) {
        r.blender = "Blender not found -- open the .glb in Blender and run tools/blender/castlemist_vrchat.py --mode model";
    } else if (!fs::exists(from_utf8(script), ec)) {
        r.blender = "conversion script missing: " + script;
    } else {
        const std::string fbx = to_utf8(dir / from_utf8(safe + ".fbx"));
        // Blender's own output lands in the log; a stale one from an earlier run never survives.
        const fs::path logPath = dir / from_utf8(safe + " blender.log");
        fs::remove(logPath, ec);
        if (vrc.progress) vrc.progress->next(kOpenInBlender);
        std::string log;
        if (run_blender(blender, script, r.glb, fbx, log, "model", to_utf8(logPath), vrc, timeoutMs)) {
            r.fbx = fbx;
            r.blender = blender;
            fs::remove(logPath, ec);
            if (isHumanoid) humanoid(safe + ".fbx");  // the manifest now names the .fbx
        } else {
            r.blender = log;
            if (!fs::exists(logPath, ec))  // the log could not be opened for Blender
                std::ofstream(logPath, std::ios::binary) << log << '\n';
            r.blenderLog = to_utf8(logPath);
        }
    }
    return r;
}

std::string blend_size_text(size_t clips) {
    const size_t mb = clips * kBlendMbPerClip;
    if (mb < 950) return std::to_string(std::max<size_t>(mb < 100 ? (mb + 5) / 10 * 10 : (mb + 50) / 100 * 100, 10)) + " MB";
    const size_t tenths = (mb + 50) / 100;
    return std::to_string(tenths / 10) + (tenths % 10 ? "." + std::to_string(tenths % 10) : "") + " GB";
}

unsigned long vrchat_model_timeout_ms(size_t clips) {
    // Ten minutes as before, plus three seconds for each clip past the first kManyClips
    // (a bake takes about half a second per clip while Blender has memory to spare).
    const unsigned long base = 10ul * 60ul * 1000ul;
    return clips > kManyClips ? base + static_cast<unsigned long>(clips - kManyClips) * 3000ul : base;
}

bool convert_world_to_fbx(const std::string& exportDirUtf8, std::string& log, const std::string& blenderExe,
                          size_t* fbxSet, const std::atomic<bool>* cancel, core::JobProgress* progress) {
    if (fbxSet) *fbxSet = 0;
    const std::string blender = blenderExe.empty() ? find_blender() : blenderExe;
    if (blender.empty()) {
        log = "Blender not found";
        return false;
    }
    std::error_code ec;
    const std::string script = default_script("castlemist_world.py");
    if (!fs::exists(from_utf8(script), ec)) {
        log = "conversion script missing: " + script;
        return false;
    }
    const fs::path dir = from_utf8(exportDirUtf8);
    if (!fs::is_regular_file(dir / "manifest.json", ec)) {
        log = "no manifest.json in " + exportDirUtf8;
        return false;
    }
    const std::string logPath = to_utf8(dir / "blender.log");
    std::string why;
    // One session for the whole folder (spec D6); Spirit Vale's time is the
    // plan's measurement, so the limit is generous.
    const bool ran = run_blender(blender, script, {"--to-fbx", exportDirUtf8}, why, logPath, 4ul * 60 * 60 * 1000, cancel, progress);
    // Whatever was converted is recorded, also after a failure part-way.
    const size_t n = exportgltf::set_manifest_fbx(exportDirUtf8);
    if (fbxSet) *fbxSet = n;
    if (!ran) {
        log = why + " (log: " + logPath + "); " + std::to_string(n) + " .fbx recorded in the manifest";
        return false;
    }
    log = "Blender " + blender + ": " + std::to_string(n) + " .fbx recorded in the manifest (log: " + logPath + ")";
    return true;
}

bool convert_folder_to_fbx(const std::string& dirUtf8, std::string& log, const std::string& blenderExe,
                           const std::atomic<bool>* cancel) {
    const std::string blender = blenderExe.empty() ? find_blender() : blenderExe;
    if (blender.empty()) {
        log = "Blender not found";
        return false;
    }
    std::error_code ec;
    const std::string script = default_script("castlemist_world.py");
    if (!fs::exists(from_utf8(script), ec)) {
        log = "conversion script missing: " + script;
        return false;
    }
    const std::string logPath = to_utf8(from_utf8(dirUtf8) / "blender.log");
    std::string why;
    if (!run_blender(blender, script, {"--to-fbx", dirUtf8}, why, logPath, 60ul * 60 * 1000, cancel)) {
        log = why + " (log: " + logPath + ")";
        return false;
    }
    log = "Blender " + blender + " (log: " + logPath + ")";
    return true;
}

bool convert_files_to_fbx(const std::string& dirUtf8, const std::vector<std::string>& glbsUtf8, std::string& log,
                          const std::string& blenderExe, const std::atomic<bool>* cancel, core::JobProgress* progress) {
    if (glbsUtf8.empty()) {
        log = "no .glb to convert";
        return false;
    }
    const std::string blender = blenderExe.empty() ? find_blender() : blenderExe;
    if (blender.empty()) {
        log = "Blender not found";
        return false;
    }
    std::error_code ec;
    const std::string script = default_script("castlemist_world.py");
    if (!fs::exists(from_utf8(script), ec)) {
        log = "conversion script missing: " + script;
        return false;
    }
    const std::string logPath = to_utf8(from_utf8(dirUtf8) / "blender.log");
    std::vector<std::string> args;
    for (const std::string& g : glbsUtf8) {
        args.push_back("--to-fbx-file");
        args.push_back(g);
    }
    std::string why;
    if (!run_blender(blender, script, args, why, logPath, 60ul * 60 * 1000, cancel, progress)) {
        log = why + " (log: " + logPath + ")";
        return false;
    }
    for (const std::string& g : glbsUtf8) {
        const fs::path fbx = from_utf8(g).replace_extension(".fbx");
        if (!complete_fbx(fbx)) {
            log = "Blender left a missing or incomplete .fbx: " + to_utf8(fbx.filename());
            return false;
        }
    }
    log = "Blender " + blender + " (log: " + logPath + ")";
    return true;
}

VrchatReport export_vrchat(const character::CharacterManifest& manifest, const std::string& dat_path,
                           const std::string& out_dir, AssemblyOptions options, const VrchatOptions& vrc) {
    VrchatReport r;
    std::error_code ec;
    const fs::path dir = from_utf8(out_dir);
    core::make_dirs(dir, ec);
    const std::string name = safe_name(manifest.name);
    r.glb = to_utf8(dir / from_utf8(name + ".glb"));
    options.metres = true;
    options.vrchat = true;
    const std::string blender = vrc.blender_exe.empty() ? find_blender() : vrc.blender_exe;
    std::string script = vrc.script;
    if (script.empty()) script = default_script();
    if (vrc.progress) {
        const bool converts = !blender.empty() && fs::exists(from_utf8(script), ec);
        vrc.progress->plan(1 + (converts ? blender_steps(vrc.save_blend, false) : 0));
        vrc.progress->next("Building the character");
    }
    r.assembly = assemble_character(manifest, dat_path, r.glb, options);
    if (!r.assembly.ok) {
        r.error = r.assembly.error;
        return r;
    }
    r.physbone_chains = r.assembly.physbone_chains;
    r.joints = r.assembly.joints;

    if (blender.empty()) {
        r.blender = "Blender not found -- open the .glb in Blender and run tools/blender/castlemist_vrchat.py";
    } else if (!fs::exists(from_utf8(script), ec)) {
        r.blender = "conversion script missing: " + script;
    } else {
        const std::string fbx = to_utf8(dir / from_utf8(name + ".fbx"));
        if (vrc.progress) vrc.progress->next(kOpenInBlender);
        std::string log;
        if (run_blender(blender, script, r.glb, fbx, log, nullptr, {}, vrc)) {
            r.fbx = fbx;
            r.blender = blender;
        } else {
            r.blender = log;
        }
    }

    // Files that could not be written: the export then fails (ok = false) naming them,
    // after writing what it could.
    std::vector<std::string> write_errors;

    // The setup note: what to do in Unity, and the chains to give PhysBones. It names the extra atlas pages
    // (assemble.cpp) only when the model has them: without a layout collision it reads as it always did.
    const bool extra_pages =
        std::any_of(r.assembly.vrchat_prep.materials.begin(), r.assembly.vrchat_prep.materials.end(),
                    [](const VrchatMaterialInfo& m) { return m.name == "CharacterAtlas2"; });
    r.notes = to_utf8(dir / from_utf8(name + " - VRChat setup.txt"));
    std::ofstream n(from_utf8(r.notes), std::ios::binary | std::ios::trunc);
    n << manifest.name << " -- VRChat avatar from castlemist\n\n"
      << "Files\n"
      << "  " << name << (r.fbx.empty() ? ".glb  (no Blender found: run tools/blender/castlemist_vrchat.py on it)\n"
                                         : ".fbx  (import this into Unity; the .glb is the same avatar for Blender)\n")
      << "\nUnity (VRChat Creator Companion project, Avatars SDK)\n"
      << "  1. Drag the .fbx into Assets. Select it > Rig > Animation Type: Humanoid > Apply.\n"
      << "     The bones are named for Unity's auto-mapper (Hips, Spine, Chest, Neck, Head,\n"
      << "     LeftShoulder / LeftUpperArm / LeftLowerArm / LeftHand, LeftUpperLeg / LeftLowerLeg / LeftFoot /\n"
      << "     LeftToes, fingers, LeftEye / RightEye, Jaw). Configure... should show every bone green.\n"
      << "  2. Materials tab > Extract Textures, then give the materials Poiyomi (or VRChat/Mobile/Toon Lit).\n"
      << "     CharacterAtlas: base colour + normal map, alpha cutout 0.25; its emissive map is the glow.\n"
      << "     Every map is also in the \"" << name << " Textures\" folder: BaseColor, Normal, Emission,\n"
      << "     MetallicSmoothness (Unity layout: R = metal, A = smoothness) and Detail (a set's highlight\n"
      << "     layer, if any). Armor alpha is already a clean cut-out; the shine it carried is in\n"
      << "     MetallicSmoothness. How each armor piece is made:\n"
      ;
    for (const AssemblyPart& p : r.assembly.parts)
        if (!p.reason.empty() && p.reason.find('(') != std::string::npos && p.name.rfind("Weapon", 0) != 0)
            n << "       " << p.name << ": " << p.reason << "\n";
    n << "  3. Drag the model into the scene, add a VRC Avatar Descriptor:\n"
      << "     View Position: between the eyes.  LipSync: Viseme Blend Shape, mesh Body -- the vrc.v_* keys\n"
      << "     are already named so 'Auto Detect' fills them.  Eye Look: eyes LeftEye / RightEye,\n"
      << "     Eyelids: Blendshapes, Blink = Blink.\n"
      << "  4. Add a VRC Phys Bone on each chain root below (hair, cloth, stems):\n";
    for (const std::string& c : r.physbone_chains) n << "       " << c << "\n";
    if (r.physbone_chains.empty()) n << "       (none found)\n";
    n << "  5. Each armor piece is its own mesh (Coat, Gloves, Boots, Helm, ...) -- toggle them with\n"
      << "     animations. The whole body is kept; hide skin under armor with Poiyomi's UV Tile Discard on\n"
      << "     the BodyAtlas material, UV channel UVDiscard (UV1). Tiles count from the bottom-left,\n"
      << "     head = (0,0), chest = (1,0), legs = (2,0), hands = (3,0), feet = (0,1),\n"
      << "     undergarments = (1,1), beard geometry = (3,3). Animate (3,3) with a helm that covers\n"
      << "     the beard. Painted stubble shares the face texture and follows the head tile.\n"
      << "     The Undergarments mesh is the race's underwear (worn wherever no armor covers it in game);\n"
      << "     it stays when the body tiles are discarded -- toggle or discard it with the armor if it pokes through.\n"
      << "     Body (including the beard), Hair and Undergarments use the pre-armor BodyAtlas;\n"
      << "     the armor uses CharacterAtlas"
      << (extra_pages ? " (CharacterAtlas2, ... for pieces on another atlas layout)" : "") << ".\n"
      << "  6. Face details: the Body mesh carries <slider>+ / <slider>- blend shapes (Cheeks+, Jaw Width-, ...)\n"
      << "     already set to the saved look; adjust them in the SkinnedMeshRenderer if you like.\n";
    if (!r.assembly.infusion_notes.empty()) n << "\nInfusion\n";
    for (const std::string& note : r.assembly.infusion_notes) n << "  " << note << "\n";
    if (!r.assembly.back_note.empty()) n << "\nBack item\n  " << r.assembly.back_note << "\n";
    n << "\nBones and blend shapes are generated from the game's own rig; visemes and blink are\n"
      << "approximations (GW2 has none) -- tweak in Blender if a mouth shape looks off.\n";
    n.close();
    if (n.fail()) {
        write_errors.push_back("cannot write " + r.notes);
        r.notes.clear();
    }

    // The avatar manifest: what the Unity builders would otherwise rediscover by name.
    AvatarManifestInput mi;
    mi.character = &manifest;
    mi.prep = &r.assembly.vrchat_prep;
    mi.glb = name + ".glb";
    if (!r.fbx.empty()) mi.fbx = name + ".fbx";
    if (!r.notes.empty()) mi.notes = name + " - VRChat setup.txt";
    mi.textures_dir = name + " Textures";  // write_vrchat_maps' folder (listed only when it wrote maps)
    mi.scale = 0.0254;  // options.metres, forced above
    mi.animations = options.animations;
    mi.clips = r.assembly.vrchat_prep.clips;  // the .glb's animations, as written
    mi.commit = castlemist_build_commit();    // the binary's, not the checkout's
    mi.commit_dirty = castlemist_build_dirty();
    const std::string manifestPath = to_utf8(dir / from_utf8(name + ".avatar.json"));
    std::string why;
    if (write_avatar_manifest(manifestPath, avatar_manifest_json(mi), why))
        r.avatar_manifest = manifestPath;
    else
        write_errors.push_back(why);
    if (!write_errors.empty()) {
        r.error = "VRChat export incomplete (the .glb" + std::string(r.fbx.empty() ? "" : " and .fbx") +
                  " were written): ";
        for (size_t i = 0; i < write_errors.size(); ++i) r.error += (i ? "; " : "") + write_errors[i];
        return r;
    }
    r.ok = true;
    return r;
}

} // namespace castlemist::ripper
