/// @file
/// @brief Compares two exports of one model, whole and without its far copies (gw2sweep --mode cut).

#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::sweep {

/// A .glb's JSON and binary chunk, and what each mesh node draws, as text without any index:
/// the bytes of its accessors, its material and that material's pictures.
struct GlbParts {
    using json = nlohmann::json;
    json j;
    const uint8_t* bin = nullptr;
    std::map<std::string, std::string> nodes;   ///< mesh node name -> what it draws
    std::set<size_t> usedMaterials, usedImages;

    static std::string hash(const uint8_t* p, size_t n) {
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
        return std::to_string(h) + "/" + std::to_string(n);
    }
    std::string view(size_t v) const {
        const json& b = j["bufferViews"][v];
        return hash(bin + b.value("byteOffset", size_t(0)), b["byteLength"].get<size_t>());
    }
    std::string accessor(size_t a) const {
        json x = j["accessors"][a];
        const std::string bytes = x.contains("bufferView") ? view(x["bufferView"].get<size_t>()) : "";
        x.erase("bufferView");
        return x.dump() + bytes;
    }
    std::string image(size_t i) const {
        const json& x = j["images"][i];
        return x.value("name", "") + ":" + (x.contains("bufferView") ? view(x["bufferView"].get<size_t>()) : x.value("uri", ""));
    }
    /// Every texture under @p v by its picture instead of its number.
    void name_pictures(json& v, std::set<size_t>* used) const {
        if (v.is_array())
            for (json& c : v) name_pictures(c, used);
        if (!v.is_object()) return;
        for (auto it = v.begin(); it != v.end(); ++it) {
            json& c = it.value();
            const std::string& k = it.key();
            if (c.is_object() && c.contains("index") && c["index"].is_number_integer() && k.size() > 7 && k.ends_with("Texture")) {
                const json& t = j["textures"][c["index"].get<size_t>()];
                const size_t img = t["source"].get<size_t>();
                if (used) used->insert(img);
                c["index"] = image(img) + (t.contains("sampler") ? j["samplers"][t["sampler"].get<size_t>()].dump() : "");
            } else name_pictures(c, used);
        }
    }
    std::string material(size_t m) const {
        json v = j["materials"][m];
        name_pictures(v, nullptr);
        return v.dump();
    }

    explicit GlbParts(const std::vector<uint8_t>& glb) {
        uint32_t jn = 0;
        std::memcpy(&jn, glb.data() + 12, 4);
        j = json::parse(glb.begin() + 20, glb.begin() + 20 + jn);
        bin = glb.data() + 20 + jn + 8;
        for (const json& n : j.value("nodes", json::array())) {
            if (!n.contains("mesh")) continue;
            json mesh = j["meshes"][n["mesh"].get<size_t>()];
            for (json& p : mesh["primitives"]) {
                if (p.contains("material")) {
                    const size_t m = p["material"].get<size_t>();
                    usedMaterials.insert(m);
                    p["material"] = material(m);
                }
                p["indices"] = accessor(p["indices"].get<size_t>());
                for (json& at : p["attributes"]) at = accessor(at.get<size_t>());
                if (p.contains("targets"))
                    for (json& t : p["targets"])
                        for (json& at : t) at = accessor(at.get<size_t>());
            }
            nodes[n["name"].get<std::string>()] += mesh.dump() + n.value("extras", json()).dump();
        }
        for (size_t m = 0; m < count("materials"); ++m) {
            json v = j["materials"][m];
            name_pictures(v, &usedImages);
            // A role glTF has no slot for: the extras name its picture by file id.
            const json extras = v.value("extras", json::object());
            for (const auto& [key, id] : extras.items())
                if (key.ends_with("_fileId") && id.is_number_unsigned())
                    for (size_t i = 0; i < count("images"); ++i)
                        if (j["images"][i].value("name", "") == std::to_string(id.get<uint32_t>())) usedImages.insert(i);
        }
    }
    size_t count(const char* k) const { return j.contains(k) ? j[k].size() : 0; }
    /// The materials no mesh draws with (an effect's), as text.
    std::multiset<std::string> undrawn() const {
        std::multiset<std::string> out;
        for (size_t m = 0; m < count("materials"); ++m)
            if (!usedMaterials.count(m)) out.insert(material(m));
        return out;
    }
    std::set<std::string> unused_images() const {
        std::set<std::string> out;
        for (size_t i = 0; i < count("images"); ++i)
            if (!usedImages.count(i)) out.insert(image(i));
        return out;
    }
};

using Bad = std::function<void(const std::string&, const std::string&)>;

/// @p whole and @p cut: @p gone mesh nodes fewer, the rest the same, nothing newly without a user.
inline void compare_glb_parts(const std::vector<uint8_t>& whole, const std::vector<uint8_t>& cut, size_t gone, const Bad& bad) {
    const GlbParts a(whole), b(cut);
    if (a.nodes.size() != b.nodes.size() + gone) bad("COUNT", std::to_string(a.nodes.size()) + " - " + std::to_string(gone) + " is not " + std::to_string(b.nodes.size()));
    for (const auto& [name, what] : b.nodes) {
        const auto it = a.nodes.find(name);
        if (it == a.nodes.end()) bad("NAME", name);
        else if (it->second != what) {
            size_t at = 0;
            while (at < what.size() && at < it->second.size() && what[at] == it->second[at]) ++at;
            const size_t from = at < 60 ? 0 : at - 60;
            bad("MESH", name + " was ..." + it->second.substr(from, 160) + "... is ..." + what.substr(from, 160));
        }
    }
    const auto before = a.undrawn(), after = b.undrawn();
    if (before != after) bad("MATERIAL_LEFT", std::to_string(before.size()) + " materials without a mesh, now " + std::to_string(after.size()));
    const auto had = a.unused_images();
    for (const std::string& i : b.unused_images())
        if (!had.count(i)) bad("PICTURE_LEFT", i.substr(0, i.find(':')));
    if (b.count("materials") > a.count("materials") || b.count("images") > a.count("images")) bad("MORE", "materials or pictures");
    if (a.count("skins") != b.count("skins") || a.count("animations") != b.count("animations")) bad("RIG", "skins or animations");
}

/// The same for two VRChat folders: what is still in materials.json is the same by content, in the
/// .glb's order; the effects name the same materials; every picture there is named, and is there.
inline std::vector<std::string> compare_folders(const std::map<std::string, std::vector<uint8_t>>& whole,
                                                const std::map<std::string, std::vector<uint8_t>>& cut) {
    using json = nlohmann::json;
    std::vector<std::string> out;
    if (!whole.count("materials.json") || !cut.count("materials.json")) return {"no materials.json"};
    struct Side {
        std::vector<std::string> materials, names;
        std::vector<std::string> effects;   ///< the material of each cloud and streak
        std::set<std::string> named;
    };
    auto read = [&](const std::map<std::string, std::vector<uint8_t>>& files) {
        Side s;
        const json doc = json::parse(files.at("materials.json"));
        for (json m : doc["materials"]) {
            s.names.push_back(m["name"].get<std::string>());
            m.erase("fileName");
            std::function<void(json&)> pictures = [&](json& v) {
                if (v.is_object())
                    for (auto it = v.begin(); it != v.end(); ++it) {
                        if (it.key() == "file" && it.value().is_string()) {
                            const std::string f = it.value().get<std::string>();
                            s.named.insert(f);
                            if (!files.count(f)) out.push_back(f + " is not there");
                            else it.value() = GlbParts::hash(files.at(f).data(), files.at(f).size());
                        } else pictures(it.value());
                    }
                else if (v.is_array())
                    for (json& c : v) pictures(c);
            };
            pictures(m);
            s.materials.push_back(m.dump());
        }
        const GlbParts glb(files.at("model.glb"));
        for (size_t i = 0; i < s.names.size(); ++i)
            if (i >= glb.count("materials") || glb.j["materials"][i].value("name", "") != s.names[i]) out.push_back("material " + std::to_string(i) + " is another in the .glb");
        if (glb.count("materials") != s.names.size()) out.push_back("not the .glb's materials");
        if (const auto it = files.find("model_particles.json"); it != files.end()) {
            const json p = json::parse(it->second);
            for (const char* k : {"clouds", "streaks"})
                for (const json& c : p.value(k, json::array())) {
                    const size_t at = c.value("materialIndex", size_t(-1)), gl = c.value("gltfMaterial", at);
                    if (at != gl) out.push_back("an effect names two materials");
                    s.effects.push_back(at < s.materials.size() ? s.materials[at] : "none");
                }
        }
        return s;
    };
    const Side a = read(whole), b = read(cut);
    size_t at = 0;   // b is a with some left out, in order
    for (const std::string& m : b.materials) {
        while (at < a.materials.size() && a.materials[at] != m) ++at;
        if (at++ >= a.materials.size()) { out.push_back("a material changed"); break; }
    }
    if (a.effects != b.effects) out.push_back("an effect changed its material");
    for (const auto& [name, bytes] : cut)
        if (name.starts_with("Textures/") && !b.named.count(name)) out.push_back(name + " has no user");
    return out;
}

} // namespace castlemist::sweep
