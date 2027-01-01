/// @file
/// @brief The model compare (castlemist/extract/model_compare.h).

#include "castlemist/extract/model_compare.h"

#include <algorithm>
#include <cstdio>
#include <map>

#include "castlemist/extract/model_types.h"

namespace castlemist::extract {
namespace {

/// Those of one side first. A name that comes twice on a side is one thing.
template <class Key, class Name>
std::vector<SideItem> match(const std::vector<Key>& a, const std::vector<Key>& b, Name name) {
    std::map<Key, SideItem> all;
    for (const Key& k : a) all[k].left = true;
    for (const Key& k : b) all[k].right = true;
    std::vector<SideItem> out;
    for (auto& [k, item] : all) {
        name(item, k);
        out.push_back(std::move(item));
    }
    std::ranges::stable_sort(out, {}, [](const SideItem& i) { return i.left && i.right ? 2 : i.left ? 0 : 1; });
    return out;
}

std::string listed(const std::vector<const char*>& words) {
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) out += (i == 0 ? "" : i + 1 == words.size() ? " and " : ", ") + std::string(words[i]);
    return out;
}

} // namespace

ModelFacts model_facts(const ModelPreview& m, std::vector<MeshPrint> shapes) {
    ModelFacts f;
    f.meshes = m.meshes.size();
    f.vertices = m.totalVerts;
    f.triangles = m.totalTris;
    f.materials = m.materials.size();
    f.shapes = std::move(shapes);
    for (const ModelJoint& j : m.joints) f.bones.push_back(j.name);
    for (size_t i = 0; i < m.animClips.size(); ++i) {
        std::string name = m.animClips[i].name;
        if (name.empty() && i < m.animClipTokens.size()) {
            char hex[32];
            std::snprintf(hex, sizeof hex, "clip %llX", static_cast<unsigned long long>(m.animClipTokens[i]));
            name = hex;
        }
        f.clips.push_back(std::move(name));
    }
    for (const ModelMaterialCPU& mat : m.materials)
        for (const uint32_t id : mat.textureFileIds)
            if (id) f.textures.push_back(id);
    std::ranges::sort(f.textures);
    const auto rest = std::ranges::unique(f.textures);
    f.textures.erase(rest.begin(), rest.end());
    return f;
}

size_t one_sided(const std::vector<SideItem>& items) {
    return static_cast<size_t>(std::ranges::count_if(items, [](const SideItem& i) { return i.left != i.right; }));
}

ModelCompare compare_models(const ModelFacts& a, const ModelFacts& b) {
    ModelCompare c;
    const auto by_name = [](SideItem& i, const std::string& name) { i.name = name; };
    c.clips = match(a.clips, b.clips, by_name);
    c.bones = match(a.bones, b.bones, by_name);
    c.textures = match(a.textures, b.textures, [](SideItem& i, uint32_t id) { i.name = "File " + std::to_string(id), i.file_id = id; });
    c.left_shapes = a.shapes.size(), c.right_shapes = b.shapes.size();
    std::vector<uint64_t> x, y, both;
    for (const MeshPrint& s : a.shapes) x.push_back(s.hash);
    for (const MeshPrint& s : b.shapes) y.push_back(s.hash);
    std::ranges::sort(x);
    std::ranges::sort(y);
    std::ranges::set_intersection(x, y, std::back_inserter(both));
    c.shared_shapes = both.size();
    c.same_shapes = x == y && a.meshes == b.meshes;
    c.same_textures = one_sided(c.textures) == 0;
    c.same_bones = one_sided(c.bones) == 0 && a.bones.size() == b.bones.size();
    c.same_clips = one_sided(c.clips) == 0 && a.clips.size() == b.clips.size();
    c.same_counts = a.meshes == b.meshes && a.vertices == b.vertices && a.materials == b.materials;
    return c;
}

std::string model_words(const ModelCompare& c) {
    std::vector<const char*> other;
    if (!c.same_textures) other.push_back("textures");
    if (!c.same_bones) other.push_back("bones");
    if (!c.same_clips) other.push_back("clips");
    if (c.same_shapes) {
        if (!other.empty()) return "Same meshes, other " + listed(other);
        return c.same_counts ? "Same meshes, textures, bones and clips. Only details in the file differ" : "Same shape, stored in another way";
    }
    if (c.shared_shapes)
        return "Only " + std::to_string(c.shared_shapes) +   // no "of": far stand-ins are not looked at
               (c.shared_shapes == 1 ? " mesh is the same" : " meshes are the same") + (other.empty() ? "" : ", other " + listed(other));
    std::vector<const char*> same;
    if (c.same_textures && !c.textures.empty()) same.push_back("textures");
    if (c.same_bones && !c.bones.empty()) same.push_back("bones");
    if (c.same_clips && !c.clips.empty()) same.push_back("clips");
    return "Different meshes" + (same.empty() ? "" : ", same " + listed(same));
}

} // namespace castlemist::extract
