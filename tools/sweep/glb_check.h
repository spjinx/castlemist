/// @file
/// @brief Reads a written .glb back and says what is wrong with it (gw2sweep).
///
/// Not a full glTF validator: the faults an importer trips over. Accessors inside their
/// buffer views, indices below the vertex count, joints below the skin's joint count, no
/// NaN or infinity, min / max as the data has them, images there and with a size, and every
/// node, mesh, material, texture and skin reference in range.

#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace castlemist::sweep {

struct GlbReport {
    std::vector<std::string> faults;   ///< "<code>: <where>"; empty for a sound file
    size_t meshes = 0, primitives = 0, vertices = 0, triangles = 0;
    size_t materials = 0, images = 0, joints = 0, animations = 0;
    size_t morphTargets = 0;
    float lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};  ///< POSITION, as stored
    bool ok() const { return faults.empty(); }
};

/// Width and height of an embedded PNG, JPEG or DDS; false when it is none of them or is cut off.
inline bool image_size(const uint8_t* d, size_t n, uint32_t& w, uint32_t& h) {
    if (n >= 33 && !std::memcmp(d, "\x89PNG\r\n\x1a\n", 8)) {
        w = uint32_t(d[16]) << 24 | uint32_t(d[17]) << 16 | uint32_t(d[18]) << 8 | d[19];
        h = uint32_t(d[20]) << 24 | uint32_t(d[21]) << 16 | uint32_t(d[22]) << 8 | d[23];
        return !std::memcmp(d + n - 8, "IEND", 4);
    }
    if (n >= 128 && !std::memcmp(d, "DDS ", 4)) {
        std::memcpy(&h, d + 12, 4);
        std::memcpy(&w, d + 16, 4);
        return true;
    }
    if (n >= 4 && d[0] == 0xFF && d[1] == 0xD8) {
        for (size_t i = 2; i + 9 < n && d[i] == 0xFF;) {
            const uint8_t m = d[i + 1];
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                h = uint32_t(d[i + 5]) << 8 | d[i + 6];
                w = uint32_t(d[i + 7]) << 8 | d[i + 8];
                return true;
            }
            i += 2 + (size_t(d[i + 2]) << 8 | d[i + 3]);
        }
    }
    return false;
}

inline GlbReport check_glb(const std::vector<uint8_t>& glb) {
    using nlohmann::json;
    GlbReport r;
    std::set<std::string> said;   // one line per kind of fault and place
    auto bad = [&](const std::string& code, const std::string& where) {
        if (r.faults.size() < 40 && said.insert(code + where).second) r.faults.push_back(code + ": " + where);
    };
    auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, glb.data() + at, 4); return v; };
    if (glb.size() < 20 || std::memcmp(glb.data(), "glTF", 4) || u32(4) != 2) { bad("header", "not a glTF 2 binary"); return r; }
    if (u32(8) != glb.size()) bad("header", "length " + std::to_string(u32(8)) + ", file " + std::to_string(glb.size()));
    const size_t jn = u32(12);
    if (u32(16) != 0x4E4F534A || jn > glb.size() - 20) { bad("header", "JSON chunk"); return r; }
    const json j = json::parse(glb.begin() + 20, glb.begin() + 20 + static_cast<ptrdiff_t>(jn), nullptr, false);
    if (j.is_discarded() || !j.is_object()) { bad("json", "does not parse"); return r; }
    const uint8_t* bin = nullptr;
    size_t binN = 0;
    if (const size_t at = 20 + jn; at + 8 <= glb.size()) {
        if (u32(at + 4) != 0x004E4942 || u32(at) > glb.size() - at - 8) { bad("header", "BIN chunk"); return r; }
        bin = glb.data() + at + 8;
        binN = u32(at);
    }
    static const json none = json::array();
    auto list = [&](const char* k) -> const json& { auto it = j.find(k); return it != j.end() && it->is_array() ? *it : none; };
    const json &views = list("bufferViews"), &accs = list("accessors"), &meshes = list("meshes"), &nodes = list("nodes"),
               &mats = list("materials"), &texs = list("textures"), &imgs = list("images"), &skins = list("skins"),
               &anims = list("animations");
    if (const json& b = list("buffers"); !b.empty() && b[0].value("byteLength", size_t(0)) > binN) bad("buffer", "longer than the BIN chunk");

    struct View { const uint8_t* p = nullptr; size_t count = 0, stride = 0; int comps = 0, type = 0; bool norm = false; };
    auto comp_size = [](int t) { return t == 5120 || t == 5121 ? 1 : t == 5122 || t == 5123 ? 2 : t == 5125 || t == 5126 ? 4 : 0; };
    auto open = [&](int a, const std::string& where) {
        View v;
        if (a < 0 || size_t(a) >= accs.size()) { bad("accessor-range", where); return v; }
        const json& ac = accs[size_t(a)];
        const std::string t = ac.value("type", "");
        v.comps = t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : t == "MAT4" ? 16 : 0;
        v.type = ac.value("componentType", 0);
        v.norm = ac.value("normalized", false);
        const size_t elem = size_t(v.comps) * size_t(comp_size(v.type)), count = ac.value("count", size_t(0));
        if (!elem) { bad("accessor-type", where); return v; }
        if (!count) { bad("accessor-empty", where); return v; }
        if (!ac.contains("bufferView")) return v;   // all zero, or sparse: nothing stored to check
        const size_t bv = ac["bufferView"].get<size_t>();
        if (bv >= views.size()) { bad("view-range", where); return v; }
        const size_t vo = views[bv].value("byteOffset", size_t(0)), vl = views[bv].value("byteLength", size_t(0));
        const size_t off = ac.value("byteOffset", size_t(0));
        v.stride = views[bv].value("byteStride", elem);
        if (vo > binN || vl > binN - vo || off > vl || elem > vl - off || (count - 1) > (vl - off - elem) / v.stride) {
            bad("accessor-bounds", where);
            return v;
        }
        if ((vo + off) % size_t(comp_size(v.type))) bad("accessor-align", where);
        v.p = bin + vo + off;
        v.count = count;
        if (v.type == 5126) {
            std::vector<float> lo(size_t(v.comps), INFINITY), hi(size_t(v.comps), -INFINITY);
            for (size_t i = 0; i < count; ++i)
                for (int c = 0; c < v.comps; ++c) {
                    float f;
                    std::memcpy(&f, v.p + i * v.stride + size_t(c) * 4, 4);
                    if (!std::isfinite(f)) { bad("not-finite", where); return v; }
                    lo[size_t(c)] = std::min(lo[size_t(c)], f), hi[size_t(c)] = std::max(hi[size_t(c)], f);
                }
            for (const char* k : {"min", "max"})
                if (ac.contains(k) && ac[k].size() == size_t(v.comps))
                    for (int c = 0; c < v.comps; ++c) {
                        const float want = (*k == 'm' && k[1] == 'i' ? lo : hi)[size_t(c)];
                        if (std::fabs(ac[k][size_t(c)].get<double>() - want) > 1e-3 * std::max(1.0f, std::fabs(want))) bad("min-max", where);
                    }
        }
        return v;
    };
    auto idx = [](const View& v, size_t i, int c) -> uint32_t {
        const uint8_t* p = v.p + i * v.stride + size_t(c) * (v.type == 5125 ? 4 : v.type == 5123 ? 2 : 1);
        if (v.type == 5125) { uint32_t x; std::memcpy(&x, p, 4); return x; }
        if (v.type == 5123) { uint16_t x; std::memcpy(&x, p, 2); return x; }
        return *p;
    };
    auto flt = [&](const View& v, size_t i, int c) -> float {
        if (v.type == 5126) { float f; std::memcpy(&f, v.p + i * v.stride + size_t(c) * 4, 4); return f; }
        return float(idx(v, i, c)) / (v.type == 5123 ? 65535.0f : 255.0f);
    };

    // A mesh's joints index the skin of the node that draws it.
    std::vector<size_t> jointLimit(meshes.size(), SIZE_MAX);
    std::vector<char> drawn(meshes.size(), 0);
    std::vector<int> parent(nodes.size(), -1);
    for (size_t i = 0; i < nodes.size(); ++i) {
        const json& n = nodes[i];
        const std::string where = "node " + std::to_string(i);
        for (const json& c : n.value("children", json::array())) {
            const size_t k = c.get<size_t>();
            if (k >= nodes.size() || parent[k] >= 0) bad("node-tree", where); else parent[k] = int(i);
        }
        for (const char* k : {"translation", "rotation", "scale", "matrix"})
            if (n.contains(k)) for (const json& f : n[k]) if (!f.is_number() || !std::isfinite(f.get<double>())) bad("node-not-finite", where);
        if (n.contains("rotation")) {
            double q = 0;
            for (const json& f : n["rotation"]) if (f.is_number()) q += f.get<double>() * f.get<double>();
            if (std::fabs(q - 1) > 0.01) bad("node-rotation", where);
        }
        const int m = n.value("mesh", -1), s = n.value("skin", -1);
        if (m >= 0) {
            if (size_t(m) >= meshes.size()) { bad("mesh-range", where); continue; }
            drawn[size_t(m)] = 1;
            if (s >= 0) {
                if (size_t(s) >= skins.size()) bad("skin-range", where);
                else jointLimit[size_t(m)] = std::min(jointLimit[size_t(m)], skins[size_t(s)].value("joints", none).size());
            }
        }
    }
    for (size_t i = 0; i < parent.size(); ++i) {
        size_t steps = 0;
        for (int p = int(i); p >= 0 && steps <= nodes.size(); p = parent[size_t(p)]) ++steps;
        if (steps > nodes.size()) { bad("node-cycle", "node " + std::to_string(i)); break; }
    }
    for (size_t s = 0; s < skins.size(); ++s) {
        const std::string where = "skin " + std::to_string(s);
        const json& js = skins[s].value("joints", none);
        r.joints = std::max(r.joints, js.size());
        for (const json& x : js) if (x.get<size_t>() >= nodes.size()) bad("joint-node-range", where);
        if (skins[s].contains("inverseBindMatrices") && open(skins[s]["inverseBindMatrices"].get<int>(), where).count < js.size())
            bad("inverse-bind-count", where);
    }
    r.meshes = meshes.size();
    for (size_t m = 0; m < meshes.size(); ++m) {
        const std::string mw = "mesh " + std::to_string(m) + " " + meshes[m].value("name", "");
        if (!drawn[m]) bad("mesh-unused", mw);
        if (meshes[m].value("primitives", none).empty()) bad("mesh-empty", mw);
        std::set<int> counted;
        for (const json& p : meshes[m].value("primitives", none)) {
            ++r.primitives;
            const json at = p.value("attributes", json::object());
            const View pos = open(at.value("POSITION", -1), mw + " POSITION");
            if (counted.insert(at.value("POSITION", -1)).second) r.vertices += pos.count;
            for (size_t i = 0; i < pos.count && pos.type == 5126; ++i)
                for (int c = 0; c < 3; ++c) r.lo[c] = std::min(r.lo[c], flt(pos, i, c)), r.hi[c] = std::max(r.hi[c], flt(pos, i, c));
            for (auto it = at.begin(); it != at.end(); ++it) {
                if (it.key() == "POSITION") continue;
                const View v = open(it.value().get<int>(), mw + " " + it.key());
                if (v.p && pos.p && v.count != pos.count) bad("attribute-count", mw + " " + it.key());
                if (v.p && (it.key() == "NORMAL" || it.key() == "TANGENT"))
                    for (size_t i = 0; i < v.count; ++i) {
                        // The game packs normals into bytes: up to 1.5 % short, which importers put right.
                        const float x = flt(v, i, 0), y = flt(v, i, 1), z = flt(v, i, 2), l = x * x + y * y + z * z;
                        // A normal of nothing (byte 127 or 128 on every axis) is so in the game file.
                        if (l < 1e-3f) { bad("zero-normal", mw + " " + it.key()); continue; }
                        if (l < 0.9f || l > 1.1f) { bad("not-unit", mw + " " + it.key()); break; }
                    }
            }
            if (at.contains("JOINTS_0")) {
                const View jv = open(at["JOINTS_0"].get<int>(), mw + " JOINTS_0"), wv = open(at.value("WEIGHTS_0", -1), mw + " WEIGHTS_0");
                for (size_t i = 0; jv.p && wv.p && i < std::min(jv.count, wv.count); ++i) {
                    float sum = 0;
                    for (int c = 0; c < 4; ++c) {
                        sum += flt(wv, i, c);
                        if (idx(jv, i, c) >= jointLimit[m]) bad("joint-range", mw);
                    }
                    if (std::fabs(sum - 1) > 0.02f) bad("weight-sum", mw);
                }
            }
            size_t n = pos.count;
            if (p.contains("indices")) {
                const View iv = open(p["indices"].get<int>(), mw + " indices");
                n = iv.count;
                for (size_t i = 0; iv.p && i < iv.count; ++i) if (idx(iv, i, 0) >= pos.count) { bad("index-range", mw); break; }
            }
            if (p.value("mode", 4) == 4) { r.triangles += n / 3; if (n % 3) bad("index-count", mw); }
            if (const int mt = p.value("material", -1); mt >= int(mats.size())) bad("material-range", mw);
            for (const json& t : p.value("targets", none)) {
                ++r.morphTargets;
                for (auto it = t.begin(); it != t.end(); ++it)
                    if (const View v = open(it.value().get<int>(), mw + " target " + it.key()); v.p && v.count != pos.count) bad("target-count", mw);
            }
        }
    }
    r.materials = mats.size();
    for (size_t i = 0; i < mats.size(); ++i) {
        const std::string where = "material " + std::to_string(i) + " " + mats[i].value("name", "");
        auto tex = [&](const json& o, const char* k) {
            if (o.contains(k) && o[k].value("index", 0) >= int(texs.size())) bad("texture-range", where);
        };
        for (const char* k : {"normalTexture", "emissiveTexture", "occlusionTexture"}) tex(mats[i], k);
        if (mats[i].contains("pbrMetallicRoughness"))
            for (const char* k : {"baseColorTexture", "metallicRoughnessTexture"}) tex(mats[i]["pbrMetallicRoughness"], k);
    }
    for (size_t i = 0; i < texs.size(); ++i)
        if (texs[i].value("source", 0) >= int(imgs.size())) bad("image-range", "texture " + std::to_string(i));
    r.images = imgs.size();
    for (size_t i = 0; i < imgs.size(); ++i) {
        const std::string where = "image " + std::to_string(i);
        if (!imgs[i].contains("bufferView")) { if (!imgs[i].contains("uri")) bad("image-empty", where); continue; }
        const size_t bv = imgs[i]["bufferView"].get<size_t>();
        if (bv >= views.size()) { bad("view-range", where); continue; }
        const size_t vo = views[bv].value("byteOffset", size_t(0)), vl = views[bv].value("byteLength", size_t(0));
        uint32_t w = 0, h = 0;
        if (vo > binN || vl > binN - vo || !image_size(bin + vo, vl, w, h) || !w || !h || w > 16384 || h > 16384) bad("image-bad", where);
    }
    r.animations = anims.size();
    for (size_t a = 0; a < anims.size(); ++a) {
        const std::string where = "animation " + std::to_string(a) + " " + anims[a].value("name", "");
        const json& sm = anims[a].value("samplers", none);
        if (anims[a].value("channels", none).empty()) bad("animation-empty", where);
        std::set<std::string> targets;
        for (const json& c : anims[a].value("channels", none)) {
            const size_t si = c.value("sampler", size_t(0));
            const json t = c.value("target", json::object());
            const int node = t.value("node", -1);
            if (si >= sm.size() || node >= int(nodes.size())) { bad("channel-range", where); continue; }
            const std::string path = t.value("path", "");
            if (node >= 0 && !targets.insert(std::to_string(node) + path).second) bad("channel-twice", where);
            const View in = open(sm[si].value("input", -1), where + " input"), out = open(sm[si].value("output", -1), where + " output");
            if (!in.p || !out.p) continue;
            for (size_t i = 1; i < in.count; ++i) if (!(flt(in, i, 0) > flt(in, i - 1, 0))) { bad("time-order", where); break; }
            const size_t per = sm[si].value("interpolation", "") == "CUBICSPLINE" ? 3 : 1;
            if (path != "weights" && out.count != in.count * per) bad("sampler-count", where);
            if (path == "rotation" && per == 1)
                for (size_t i = 0; i < out.count; ++i) {
                    float q = 0;
                    for (int k = 0; k < 4; ++k) q += flt(out, i, k) * flt(out, i, k);
                    if (std::fabs(q - 1) > 0.02f) { bad("rotation-not-unit", where); break; }
                }
        }
    }
    return r;
}

} // namespace castlemist::sweep
