/// @file
/// @brief The UI atlas bake's normal map against the plain export (render/atlas_resample.cpp).
///
/// bake_model_atlas needs a bgfx device for the diffuse, but its normal map and tangent
/// frame come from one CPU call, bake_normal_map, which runs here on synthetic meshes.
/// Both models go through export_model_gltf. The reference is the normal the plain
/// export gives a reader honouring its TANGENT. The atlas export must give the same
/// normal at every sample point twice over: read with its own TANGENT, and read with
/// tangents a reader regenerates from TEXCOORD_0 the way MikkTSpace does (computed
/// independently below), on upright and mirrored source charts under identity, rotated,
/// mirrored and general linear atlas layouts, on a curved triangle whose vertex frames
/// diverge, and through a source map bound to another UV set. Readers build their basis
/// from the interpolated attributes in MikkTSpace's way (the bake's target) unless a
/// test says otherwise.

#include "test_framework.h"

#include "detail/atlas_resample.h"

#include "castlemist/exportgltf/gltf_export.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

// Static so this test's private decoder never clashes with the copy the format
// layer builds.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace ab = castlemist::render::atlas_bake;
using nlohmann::json;

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Glb {
    json doc;
    std::vector<uint8_t> bin;
};

uint32_t u32(const std::vector<uint8_t>& b, size_t pos) {
    uint32_t v;
    std::memcpy(&v, b.data() + pos, 4);
    return v;
}

Glb parse_glb(const std::vector<uint8_t>& bytes) {
    Glb out;
    if (bytes.size() < 12 || u32(bytes, 0) != 0x46546C67u) throw std::runtime_error("not a .glb");
    for (size_t pos = 12; pos + 8 <= bytes.size();) {
        const uint32_t len = u32(bytes, pos), type = u32(bytes, pos + 4);
        const size_t start = pos + 8;
        if (start + len > bytes.size()) throw std::runtime_error("chunk past end");
        if (type == 0x4E4F534Au)
            out.doc = json::parse(std::string(reinterpret_cast<const char*>(&bytes[start]), len));
        else if (type == 0x004E4942u)
            out.bin.assign(bytes.begin() + static_cast<std::ptrdiff_t>(start),
                           bytes.begin() + static_cast<std::ptrdiff_t>(start + len));
        pos = start + len;
    }
    return out;
}

/// An accessor of the first mesh's first primitive, as floats: an attribute by name
/// (FLOAT), or the index list (@p name null; UNSIGNED_INT). Empty when the primitive has
/// no such attribute.
std::vector<float> attribute(const Glb& g, const char* name) {
    const json& primitive = g.doc.at("meshes").at(0).at("primitives").at(0);
    const json& attributes = primitive.at("attributes");
    if (name && !attributes.contains(name)) return {};
    const json& acc = g.doc.at("accessors").at(name ? attributes.at(name).get<size_t>() : primitive.at("indices").get<size_t>());
    const int type = acc.at("componentType").get<int>();
    if (type != (name ? 5126 : 5125)) throw std::runtime_error("unexpected component type");
    const json& view = g.doc.at("bufferViews").at(acc.at("bufferView").get<size_t>());
    static const std::map<std::string, size_t> kComps{{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
    const size_t n = acc.at("count").get<size_t>() * kComps.at(acc.at("type").get<std::string>());
    const size_t offset = view.value("byteOffset", size_t{0}) + acc.value("byteOffset", size_t{0});
    std::vector<float> out(n);
    if (name) {
        std::memcpy(out.data(), g.bin.data() + offset, n * sizeof(float));
    } else {
        std::vector<uint32_t> idx(n);
        std::memcpy(idx.data(), g.bin.data() + offset, n * sizeof(uint32_t));
        for (size_t i = 0; i < n; ++i) out[i] = static_cast<float>(idx[i]);
    }
    return out;
}

using V3 = std::array<double, 3>;

V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 scale(V3 a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
V3 unit(V3 v) { return scale(v, 1.0 / std::sqrt(dot(v, v))); }
double degrees(double d) { return std::acos(std::clamp(d, -1.0, 1.0)) * 180.0 / kPi; }

/// The image the first material's normalTexture names, decoded from the GLB to RGBA8.
ModelTextureCPU embedded_normal_map(const Glb& g) {
    const json& normalTexture = g.doc.at("materials").at(0).at("normalTexture");
    const json& texture = g.doc.at("textures").at(normalTexture.at("index").get<size_t>());
    const json& image = g.doc.at("images").at(texture.at("source").get<size_t>());
    const json& view = g.doc.at("bufferViews").at(image.at("bufferView").get<size_t>());
    const size_t offset = view.value("byteOffset", size_t{0}), length = view.at("byteLength").get<size_t>();
    int w = 0, h = 0, comp = 0;
    unsigned char* px = stbi_load_from_memory(g.bin.data() + offset, static_cast<int>(length), &w, &h, &comp, 4);
    if (!px) throw std::runtime_error("embedded normal map does not decode");
    ModelTextureCPU map;
    map.width = w;
    map.height = h;
    map.channels = "RGBA";
    map.rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
    stbi_image_free(px);
    return map;
}

/// One export as a glTF reader sees it, its normal map decoded from the GLB.
struct Read {
    std::vector<float> position, normal, tangent, uv, sampleUv;
    std::vector<uint32_t> indices;
    ModelTextureCPU map;
};

Read read_glb(const std::vector<uint8_t>& glb) {
    const Glb g = parse_glb(glb);
    Read r;
    r.position = attribute(g, "POSITION");
    r.normal = attribute(g, "NORMAL");
    r.tangent = attribute(g, "TANGENT");
    r.uv = attribute(g, "TEXCOORD_0");
    // The normal texture's own UV set.
    const json& normalTexture = g.doc.at("materials").at(0).at("normalTexture");
    r.sampleUv = attribute(g, ("TEXCOORD_" + std::to_string(normalTexture.value("texCoord", 0))).c_str());
    for (const float i : attribute(g, nullptr)) r.indices.push_back(static_cast<uint32_t>(i));
    r.map = embedded_normal_map(g);
    return r;
}

Read read_export(const ModelPreview& model) {
    std::vector<uint8_t> glb;
    castlemist::exportgltf::GltfExportOptions options;
    options.glbBytes = &glb;
    options.unmirror = true;   // as the app writes it
    if (!castlemist::exportgltf::export_model_gltf(model, "atlas_normal.glb", options).ok)
        throw std::runtime_error("export failed");
    Read r = read_glb(glb);
    // The image bound is the material's own normal map, embedded losslessly.
    const ModelTextureCPU& own = model.textures.at(static_cast<size_t>(model.materials.at(0).normalTex));
    if (r.map.width != own.width || r.map.height != own.height || r.map.rgba != own.rgba)
        throw std::runtime_error("the embedded normal map is not the material's");
    return r;
}

/// A triangle's tangent as a reader without TANGENT regenerates it: MikkTSpace's
/// per-face construction on glTF's UVs, flipped to (s, t) = (u, 1 - v) as Blender and
/// three.js feed it. T is dP/ds; w is +1 when the triangle's (s, t) signed area is
/// positive. Written out here, apart from ab::uv_tangents, so the two can disagree.
struct FaceTangent {
    V3 t;
    double w;
};

FaceTangent regenerate(const Read& r, size_t face) {
    V3 p[3];
    double s[3], t[3];
    for (int k = 0; k < 3; ++k) {
        const size_t i = r.indices[face * 3 + k];
        p[k] = {r.position[i * 3], r.position[i * 3 + 1], r.position[i * 3 + 2]};
        s[k] = r.uv[i * 2];
        t[k] = 1.0 - r.uv[i * 2 + 1];
    }
    const V3 d1 = sub(p[1], p[0]), d2 = sub(p[2], p[0]);
    const double t21x = s[1] - s[0], t21y = t[1] - t[0], t31x = s[2] - s[0], t31y = t[2] - t[0];
    const double area = t21x * t31y - t21y * t31x;
    const V3 os = scale(sub(scale(d1, t31y), scale(d2, t21y)), area > 0 ? 1.0 : -1.0);
    return {unit(os), area > 0 ? 1.0 : -1.0};
}

/// How the tangent at a sample point is obtained.
enum class Mode { Exported, Regenerated };

/// How a reader builds its basis from the interpolated per-vertex unit N, unit T and
/// sign w. Mikk: MikkTSpace's contract (mikktspace.h), the bitangent w * (N x T) built
/// per vertex and all three columns left unnormalized (Unity's standard shader; the
/// bake's target). Cycles: Blender's, B = w * (N x T) from the interpolated,
/// unnormalized N and T. Columns: three.js's, the per-vertex bitangent interpolated and
/// each column normalized.
enum class Rule { Mikk, Cycles, Columns };

const char* name(Rule rule) {
    switch (rule) {
    case Rule::Mikk: return "MikkTSpace";
    case Rule::Cycles: return "Cycles";
    case Rule::Columns: return "normalized columns";
    }
    return "?";
}

/// The world-space normal at barycentric @p w of face @p face, decoded against the basis
/// @p rule builds there, with T and w from the export's TANGENT or regenerated per face
/// (@p mode; a regenerated T is projected onto each vertex normal, as MikkTSpace does).
V3 rebuild(const Read& r, size_t face, const double w[3], Mode mode, Rule rule = Rule::Mikk) {
    V3 n{}, t{}, bv{};
    double sign = 0, u = 0, v = 0;
    const FaceTangent f = mode == Mode::Regenerated ? regenerate(r, face) : FaceTangent{};
    for (int k = 0; k < 3; ++k) {
        const size_t i = r.indices[face * 3 + k];
        const V3 nk = unit({r.normal[i * 3], r.normal[i * 3 + 1], r.normal[i * 3 + 2]});
        V3 tk;
        double wk;
        if (mode == Mode::Exported) {
            tk = {r.tangent[i * 4], r.tangent[i * 4 + 1], r.tangent[i * 4 + 2]};
            wk = r.tangent[i * 4 + 3];
        } else {
            tk = unit(sub(f.t, scale(nk, dot(nk, f.t))));
            wk = f.w;
        }
        n = add(n, scale(nk, w[k]));
        t = add(t, scale(tk, w[k]));
        bv = add(bv, scale(cross(nk, tk), wk * w[k]));
        sign += wk * w[k];
        u += w[k] * r.sampleUv[i * 2];
        v += w[k] * r.sampleUv[i * 2 + 1];
    }
    V3 b = bv;
    if (rule == Rule::Cycles) b = scale(cross(n, t), sign);
    if (rule == Rule::Columns) { t = unit(t); b = unit(b); n = unit(n); }
    uint8_t px[4];
    ab::sample_wrap(r.map, static_cast<float>(u), static_cast<float>(v), px);
    const double x = px[0] / 127.5 - 1.0, y = px[1] / 127.5 - 1.0, z = px[2] / 127.5 - 1.0;
    return unit(add(add(scale(t, x), scale(b, y)), scale(n, z)));
}

/// A 16x16 GW2-convention normal map whose X and Y both vary and wrap smoothly.
ModelTextureCPU source_normal_map() {
    ModelTextureCPU t;
    t.fileId = 7;
    t.width = t.height = 16;
    t.channels = "RGBA";
    t.isNormal = true;
    t.rgba.resize(16 * 16 * 4);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const double u = (x + 0.5) / 16.0, v = (y + 0.5) / 16.0;
            const double nx = 0.35 * std::cos(2 * kPi * u), ny = 0.5 * std::sin(2 * kPi * v);
            const double nz = std::sqrt(1.0 - nx * nx - ny * ny);
            uint8_t* p = &t.rgba[(static_cast<size_t>(y) * 16 + x) * 4];
            p[0] = static_cast<uint8_t>(std::lround(nx * 127.5 + 127.5));
            p[1] = static_cast<uint8_t>(std::lround(ny * 127.5 + 127.5));
            p[2] = static_cast<uint8_t>(std::lround(nz * 127.5 + 127.5));
            p[3] = 255;
        }
    }
    return t;
}

/// A unit quad facing +Z. Its source chart runs u along +x (upright) or -x (mirrored), v
/// along +y; GW2's T and B point along +u and +v, so the mirrored chart's frame is
/// left-handed. @p reversedWinding lists both triangles clockwise about N.
ModelPreview plain_quad(bool mirroredSource, bool reversedWinding = false) {
    ModelPreview mp;
    ModelMeshCPU mesh;
    const float xy[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (const auto& p : xy) {
        GVertex g{};
        g.px = p[0]; g.py = p[1];
        g.nz = 1;
        g.tx = mirroredSource ? -1.0f : 1.0f;
        g.by = 1;
        g.u = mirroredSource ? 1.0f - p[0] : p[0];
        g.v = p[1];
        mesh.vertices.push_back(g);
    }
    mesh.indices = reversedWinding ? std::vector<uint32_t>{0, 2, 1, 0, 3, 2} : std::vector<uint32_t>{0, 1, 2, 0, 2, 3};
    mesh.vertexCount = 4;
    mesh.hasTangents = true;
    mp.meshes.push_back(mesh);
    mp.textures.push_back(source_normal_map());
    ModelMaterialCPU mat;
    mat.index = 0;
    mat.normalTex = 0;
    mp.materials.push_back(mat);
    return mp;
}

enum class Layout { Identity, Rotated90, Rotated180, Mirrored, MirroredRotated, Linear };

const char* name(Layout l) {
    switch (l) {
    case Layout::Identity: return "identity";
    case Layout::Rotated90: return "rotated 90";
    case Layout::Rotated180: return "rotated 180";
    case Layout::Mirrored: return "mirrored";
    case Layout::MirroredRotated: return "mirrored+rotated";
    case Layout::Linear: return "linear";
    }
    return "?";
}

/// Where @p layout puts source UV (u, v) inside a 64x64 atlas. Linear is a general
/// map (a rotation of about 30 degrees with shear and unequal scale), as a
/// parameterized chart can be.
std::array<float, 2> place(Layout layout, float u, float v) {
    float a = u, b = v;
    switch (layout) {
    case Layout::Identity: break;
    case Layout::Rotated90: a = v; b = 1.0f - u; break;
    case Layout::Rotated180: a = 1.0f - u; b = 1.0f - v; break;
    case Layout::Mirrored: a = 1.0f - u; break;
    case Layout::MirroredRotated: a = 1.0f - v; b = 1.0f - u; break;
    case Layout::Linear: {
        const float cu = u - 0.5f, cv = v - 0.5f;
        return {0.5f + 0.55f * cu + 0.2f * cv, 0.5f - 0.25f * cu + 0.5f * cv};
    }
    }
    return {0.125f + 0.75f * a, 0.125f + 0.75f * b};
}

/// Replaces @p plain's first mesh and normal map with what bake_model_atlas makes of
/// them, the new UV of each vertex given by @p atlasUv(vertex) instead of by xatlas and
/// the source map read through UV set @p uvSet. @p legacy runs the previous bake instead
/// (copied texels, green inverted, source frame with B negated), as a control.
template <class AtlasUv>
ModelPreview bake_atlas(const ModelPreview& plain, AtlasUv&& atlasUv, int size, uint8_t uvSet = 0,
                        bool legacy = false) {
    ModelPreview mp = plain;
    std::vector<ModelMeshCPU> baked{plain.meshes[0]};
    std::vector<std::vector<std::array<float, 2>>> srcUv(1), dstUv(1);
    for (GVertex& g : baked[0].vertices) {
        srcUv[0].push_back({g.u, g.v});
        const std::array<float, 2> uv = atlasUv(g);
        g.u = uv[0];
        g.v = uv[1];
        dstUv[0].push_back(uv);
    }
    std::vector<uint8_t> rgba;
    if (legacy) {
        rgba.assign(static_cast<size_t>(size) * size * 4, 0);
        std::vector<uint8_t> covered(static_cast<size_t>(size) * size, 0);
        ab::raster_uv_transfer(plain.textures[0], dstUv[0], srcUv[0], baked[0].indices.data(),
                               static_cast<uint32_t>(baked[0].indices.size()), rgba, covered, size, size);
        ab::dilate(rgba, covered, size, size, 4);
        for (size_t p = 1; p < rgba.size(); p += 4) rgba[p] = static_cast<uint8_t>(255 - rgba[p]);
        for (GVertex& g : baked[0].vertices) { g.bx = -g.bx; g.by = -g.by; g.bz = -g.bz; }
    } else {
        rgba = ab::bake_normal_map(&plain.textures[0], baked, srcUv, uvSet, size, size);
    }
    ModelTextureCPU map;
    map.fileId = 0x40000000u;
    map.width = map.height = size;
    map.channels = "RGBA";
    map.isNormal = true;
    map.rgba = std::move(rgba);
    mp.textures.push_back(std::move(map));
    mp.materials[0].normalTex = static_cast<int>(mp.textures.size()) - 1;
    mp.materials[0].normalUv = 0; // the atlas map follows the atlas UV, TEXCOORD_0
    mp.meshes[0] = std::move(baked[0]);
    return mp;
}

ModelPreview atlas_quad(const ModelPreview& plain, Layout layout, bool legacy = false, uint8_t uvSet = 0) {
    return bake_atlas(plain, [&](const GVertex& g) { return place(layout, g.u, g.v); }, 64, uvSet, legacy);
}

// Sample points (barycentric): interior ones, then ones within ~1% of an edge (the
// chart border, where bilinear reads reach into the dilated padding, or the seam
// between the two triangles of a quad) and of a corner.
constexpr double kPoints[][3] = {{0.2, 0.3, 0.5},     {0.6, 0.2, 0.2},     {0.25, 0.5, 0.25}, {0.15, 0.15, 0.7},
                                 {0.45, 0.45, 0.1},   {1.0 / 3, 1.0 / 3, 1.0 / 3},
                                 {0.01, 0.495, 0.495}, {0.495, 0.01, 0.495}, {0.495, 0.495, 0.01},
                                 {0.98, 0.01, 0.01}};

/// The smallest dot product, over every sample point of every face, between the plain
/// export's normal (its own TANGENT) and the atlas export's in @p mode, both read with
/// @p rule. The bake keeps the face order, though it may split vertices.
double worst_agreement(const Read& p, const Read& a, Mode mode, Rule rule = Rule::Mikk) {
    double worst = 1.0;
    for (size_t f = 0; f < p.indices.size() / 3; ++f)
        for (const auto& w : kPoints)
            worst = std::min(worst, dot(rebuild(p, f, w, Mode::Exported, rule), rebuild(a, f, w, mode, rule)));
    return worst;
}

/// A vertex at (x, y, 0) facing +Z with uv (u, v).
GVertex vertex(float x, float y, float u = 0, float v = 0) {
    GVertex g{};
    g.px = x; g.py = y; g.nz = 1;
    g.u = u; g.v = v;
    return g;
}

std::vector<std::array<float, 2>> uvs_of(const std::vector<GVertex>& verts) {
    std::vector<std::array<float, 2>> uv;
    for (const GVertex& g : verts) uv.push_back({g.u, g.v});
    return uv;
}

bool same_tangent(const castlemist::tangent_frame::GltfTangent& a, const castlemist::tangent_frame::GltfTangent& b) {
    return a.w == b.w && castlemist::tangent_frame::dot(a.t, b.t) > 0.99999f;
}

} // namespace

CM_TEST(render, atlas_normal_map_rebuilds_the_plain_normal_with_exported_and_regenerated_tangents) {
    constexpr Layout kLayouts[] = {Layout::Identity, Layout::Rotated90, Layout::Rotated180,
                                   Layout::Mirrored, Layout::MirroredRotated, Layout::Linear};
    for (const bool reversedWinding : {false, true}) {
        for (const bool mirroredSource : {false, true}) {
            const ModelPreview plain = plain_quad(mirroredSource, reversedWinding);
            const Read p = read_export(plain);
            // The plain export's handedness follows the GW2 frame.
            CHECK_EQ(p.tangent[3], mirroredSource ? 1.0f : -1.0f);  // turned round by the export (unmirror)
            for (const Layout layout : kLayouts) {
                const ModelPreview atlas = atlas_quad(plain, layout);
                const Read a = read_export(atlas);
                CHECK_EQ(a.indices.size(), p.indices.size());
                // The exported TANGENT is the one a reader regenerates from the atlas UVs.
                for (size_t f = 0; f < a.indices.size() / 3; ++f) {
                    const FaceTangent t = regenerate(a, f);
                    for (int k = 0; k < 3; ++k) {
                        const uint32_t i = a.indices[f * 3 + k];
                        CHECK(dot(t.t, {a.tangent[i * 4], a.tangent[i * 4 + 1], a.tangent[i * 4 + 2]}) > 0.99999);
                        CHECK_EQ(a.tangent[i * 4 + 3], static_cast<float>(t.w));
                    }
                }
                const double exported = worst_agreement(p, a, Mode::Exported);
                const double regenerated = worst_agreement(p, a, Mode::Regenerated);
                std::printf("    %s source, %s winding, %s atlas: worst dot %.5f exported, %.5f regenerated\n",
                            mirroredSource ? "mirrored" : "upright", reversedWinding ? "reversed" : "usual",
                            name(layout), exported, regenerated);
                // ~2.6 degrees: two bilinear resamples and 8-bit quantization.
                CHECK(exported > 0.999);
                CHECK(regenerated > 0.999);

                // Control: the previous bake was right for a reader honouring TANGENT but
                // turned the relief for one regenerating tangents on any chart xatlas
                // moved. (Usual winding only: with reversed winding the regenerated sign
                // flips even on the identity layout.)
                if (reversedWinding) continue;
                const ModelPreview legacy = atlas_quad(plain, layout, true);
                const Read old = read_export(legacy);
                CHECK(worst_agreement(p, old, Mode::Exported) > 0.999);
                const double oldRegenerated = worst_agreement(p, old, Mode::Regenerated);
                std::printf("      previous bake: worst dot %.5f regenerated\n", oldRegenerated);
                // Linear turns the slope only ~30 degrees (worst dot ~0.96).
                if (layout != Layout::Identity) CHECK(oldRegenerated < 0.99);
            }
        }
    }
}

CM_TEST(render, atlas_normal_map_without_a_stored_frame_uses_gw2s_uv_frame) {
    // A mesh with no stored frame exports no TANGENT. Its source texels are taken in
    // the frame GW2 stores (T along +u, B along +v), the same as the stored frame of
    // plain_quad, so the atlas rebuilds plain_quad's normal. The baked mesh exports
    // its atlas frame as TANGENT, so both kinds of reader agree on it.
    for (const bool mirroredSource : {false, true}) {
        const ModelPreview plain = plain_quad(mirroredSource);
        const Read p = read_export(plain);
        ModelPreview bare = plain;
        bare.meshes[0].hasTangents = false;
        for (GVertex& g : bare.meshes[0].vertices) g.tx = g.ty = g.tz = g.bx = g.by = g.bz = 0;
        CHECK(read_export(bare).tangent.empty());
        for (const Layout layout : {Layout::Identity, Layout::Rotated90, Layout::MirroredRotated, Layout::Linear}) {
            const ModelPreview atlas = atlas_quad(bare, layout);
            CHECK(atlas.meshes[0].hasTangents);
            const Read a = read_export(atlas);
            CHECK_EQ(a.tangent.size(), a.position.size() / 3 * 4);
            CHECK(worst_agreement(p, a, Mode::Exported) > 0.999);
            CHECK(worst_agreement(p, a, Mode::Regenerated) > 0.999);
        }
    }
}

CM_TEST(render, atlas_normal_map_inverts_the_mikktspace_basis_on_a_curved_triangle) {
    // The review's triangle: vertex normals +Z and (0, +-0.96, 0.28), 147 degrees
    // apart; the stored T along +X; the atlas's +u along X + Y, so the atlas frame
    // differs from the source frame at every vertex by a different turn; one constant
    // source texel. Normalizing the interpolated N and T before decoding (what the bake
    // did) left the center 8.3 degrees off for a MikkTSpace reader.
    ModelPreview plain;
    ModelMeshCPU mesh;
    mesh.vertices = {vertex(0, 0, 0, 0), vertex(1, 0, 1, 0), vertex(0, 1, 0, 1)};
    mesh.vertices[1].ny = 0.96f; mesh.vertices[1].nz = 0.28f;
    mesh.vertices[2].ny = -0.96f; mesh.vertices[2].nz = 0.28f;
    for (GVertex& g : mesh.vertices) {
        g.tx = 2;
        g.by = g.nz; g.bz = -g.ny; // N x T with T = +X: w = +1
    }
    mesh.indices = {0, 1, 2};
    mesh.vertexCount = 3;
    mesh.hasTangents = true;
    plain.meshes.push_back(mesh);
    ModelTextureCPU texel;
    texel.fileId = 9;
    texel.width = texel.height = 1;
    texel.channels = "RGBA";
    texel.isNormal = true;
    texel.rgba = {240, 170, 169, 173};
    plain.textures.push_back(texel);
    ModelMaterialCPU mat;
    mat.normalTex = 0;
    plain.materials.push_back(mat);
    const std::array<float, 2> kAtlas[3] = {{0.25f, 0.5f}, {0.625f, 0.125f}, {0.625f, 0.875f}};
    const ModelPreview atlas =
        bake_atlas(plain, [&](const GVertex& g) { return kAtlas[g.px > 0.5f ? 1 : g.py > 0.5f ? 2 : 0]; }, 129);
    const Read p = read_export(plain), a = read_export(atlas);
    CHECK_EQ(a.position.size(), p.position.size());
    for (const Rule rule : {Rule::Mikk, Rule::Cycles, Rule::Columns}) {
        double worst = 0;
        for (const Mode mode : {Mode::Exported, Mode::Regenerated})
            worst = std::max(worst, degrees(worst_agreement(p, a, mode, rule)));
        std::printf("    read as %s: worst %.3f degrees off\n", name(rule), worst);
        // The target: two bilinear reads and 8-bit rounding of a 70-degree slope.
        // Blender's per-pixel bitangent stays close (8.2 degrees before); the
        // normalized columns of three.js part furthest from it on this triangle.
        if (rule == Rule::Mikk) CHECK(worst < 0.6);
        if (rule == Rule::Cycles) CHECK(worst < 1.5);
    }
    // The alpha of the texel is carried.
    CHECK_EQ(static_cast<int>(atlas.textures.back().rgba[(64 * 129 + 64) * 4 + 3]), 173);
}

CM_TEST(render, atlas_normal_map_reads_a_stored_tangent_that_leans_off_the_surface) {
    // GW2's stored T need not be perpendicular to N; a reader then builds the
    // bitangent w * (N x T) per vertex at the length of that cross product, shorter
    // than unit, and the bake decodes against that same, shorter, column.
    ModelPreview plain = plain_quad(false);
    for (GVertex& g : plain.meshes[0].vertices) g.tz = 0.75f;
    const Read p = read_export(plain);
    for (const Layout layout : {Layout::Identity, Layout::Rotated90, Layout::Linear}) {
        const ModelPreview atlas = atlas_quad(plain, layout);
        const Read a = read_export(atlas);
        CHECK(worst_agreement(p, a, Mode::Exported) > 0.999);
        CHECK(worst_agreement(p, a, Mode::Regenerated) > 0.999);
    }
}

CM_TEST(render, atlas_normal_map_samples_the_source_through_its_uv_set) {
    // Stored frame: the map is bound to UV1, half a period along u from UV0, where its
    // X slope has the other sign.
    ModelPreview plain = plain_quad(false);
    for (GVertex& g : plain.meshes[0].vertices) { g.uv1[0][0] = g.u + 0.5f; g.uv1[0][1] = g.v; }
    plain.materials[0].normalUv = 1;
    const Read p = read_export(plain);
    for (const Layout layout : {Layout::Identity, Layout::Rotated90}) {
        const ModelPreview atlas = atlas_quad(plain, layout, false, 1);
        const Read a = read_export(atlas);
        CHECK(worst_agreement(p, a, Mode::Exported) > 0.999);
        CHECK(worst_agreement(p, a, Mode::Regenerated) > 0.999);
        // Control: through UV0 instead, as the bake read it before.
        CHECK(worst_agreement(p, read_export(atlas_quad(plain, layout, false, 0)), Mode::Exported) < 0.99);
    }

    // No stored frame: GW2's frame is rebuilt from the same UV set. UV0 runs upright,
    // UV1 mirrored, so the reference is the mirrored plain_quad (its UV0 is that UV1).
    const ModelPreview mirrored = plain_quad(true);
    const Read pm = read_export(mirrored);
    ModelPreview bare = plain_quad(false);
    bare.meshes[0].hasTangents = false;
    for (GVertex& g : bare.meshes[0].vertices) {
        g.tx = g.ty = g.tz = g.bx = g.by = g.bz = 0;
        g.uv1[0][0] = 1.0f - g.u;
        g.uv1[0][1] = g.v;
    }
    bare.materials[0].normalUv = 1;
    for (const Layout layout : {Layout::Identity, Layout::Rotated90}) {
        const ModelPreview atlas = atlas_quad(bare, layout, false, 1);
        const Read a = read_export(atlas);
        CHECK(worst_agreement(pm, a, Mode::Exported) > 0.999);
        CHECK(worst_agreement(pm, read_export(atlas_quad(bare, layout, false, 0)), Mode::Exported) < 0.99);
    }

    // source_uv itself.
    const auto uv0 = uvs_of(plain.meshes[0].vertices);
    CHECK(ab::source_uv(plain.meshes[0], uv0, 0) == uv0);
    CHECK(ab::source_uv(plain.meshes[0], uv0, 8) == uv0);
    const auto uv1 = ab::source_uv(plain.meshes[0], uv0, 1);
    CHECK_EQ(uv1.size(), uv0.size());
    CHECK_EQ(uv1[1][0], 1.5f);
}

CM_TEST(render, atlas_uv_tangents_weld_weight_and_take_their_sign_from_the_uvs) {
    using castlemist::tangent_frame::GltfTangent;
    // A quad whose two triangles each own their corners: 3 and 4 repeat 0 and 2 in
    // position, normal and uv. UVs run u along +x and v along +y, so (u, 1-v) winds
    // clockwise: w = -1. A skewed second triangle (dP/du along (1, -0.5)) makes a
    // welded sum differ from either face alone.
    ModelMeshCPU mesh;
    mesh.vertices = {vertex(0, 0), vertex(1, 0), vertex(1, 1), vertex(0, 0), vertex(1, 1), vertex(0, 1)};
    for (GVertex& g : mesh.vertices) { g.u = g.px; g.v = g.py; }
    mesh.vertices[5].py = 1.5f;
    mesh.vertices[3].tx = 1; // twins may differ in their frame
    mesh.indices = {0, 1, 2, 3, 4, 5};

    // Twins are not welded, as in Blender: vertex 0 keeps the first face's +x and its
    // twin 3 the skewed face's own direction.
    const std::vector<GltfTangent> apart = ab::uv_tangents(mesh.vertices, uvs_of(mesh.vertices), mesh.indices);
    CHECK_NEAR(apart[0].t.x, 1.0f, 1e-6f);
    CHECK_FALSE(same_tangent(apart[0], apart[3]));

    // merge_identical makes them one vertex each, and the shared edge runs opposite ways
    // in the two faces, so they are neighbours and their corners one group.
    CHECK(ab::merge_identical(mesh) == (std::vector<uint32_t>{0, 1, 2, 5}));
    CHECK(mesh.indices == (std::vector<uint32_t>{0, 1, 2, 0, 2, 3}));
    CHECK_EQ(mesh.vertexCount, 4u);
    const std::vector<std::array<float, 2>> uv = uvs_of(mesh.vertices);
    const std::vector<GltfTangent> t = ab::uv_tangents(mesh.vertices, uv, mesh.indices);
    CHECK_EQ(t.size(), mesh.indices.size());
    for (const GltfTangent& c : t) {
        CHECK_NEAR(std::hypot(c.t.x, c.t.y, c.t.z), 1.0f, 1e-5f);
        CHECK_NEAR(c.t.z, 0.0f, 1e-6f); // in the tangent plane
        CHECK_EQ(c.w, -1.0f);
    }
    CHECK(same_tangent(t[0], t[3])); // vertex 0 in both faces
    CHECK(same_tangent(t[2], t[4])); // vertex 2 in both faces
    CHECK(std::fabs(t[0].t.y) > 1e-3f); // the skewed face contributes to the shared corner
    CHECK_NEAR(t[1].t.x, 1.0f, 1e-6f);  // the first face alone: dP/du = +x
    CHECK_FALSE(same_tangent(t[0], t[5]));
    // Reversing the index order reverses the UV winding, and only the sign follows.
    const std::vector<uint32_t> reversed{0, 2, 1, 0, 3, 2};
    const std::vector<GltfTangent> r = ab::uv_tangents(mesh.vertices, uv, reversed);
    const int corner[6] = {0, 2, 1, 3, 5, 4}; // where each corner of t went
    for (int c = 0; c < 6; ++c) {
        CHECK_EQ(r[corner[c]].w, 1.0f);
        CHECK_NEAR(r[corner[c]].t.x, t[c].t.x, 1e-6f);
        CHECK_NEAR(r[corner[c]].t.y, t[c].t.y, 1e-6f);
    }
    // A vertex no triangle names: a perpendicular of its normal, w = +1.
    mesh.vertices.push_back(vertex(5, 5));
    mesh.vertices.back().nx = 1;
    mesh.vertices.back().nz = 0;
    std::vector<uint32_t> origin;
    const std::vector<GltfTangent> perVertex = ab::split_by_tangent(mesh, t, origin);
    CHECK_EQ(mesh.vertices.size(), size_t{5}); // nothing to split
    CHECK_NEAR(perVertex[4].t.x, 0.0f, 1e-6f);
    CHECK_EQ(perVertex[4].w, 1.0f);
}

CM_TEST(render, atlas_merge_identical_keeps_vertices_that_export_differently) {
    ModelMeshCPU mesh;
    mesh.vertices = {vertex(0, 0), vertex(1, 0), vertex(0, 1), vertex(0, 0), vertex(0, 0), vertex(0, 0), vertex(-0.0f, 0)};
    mesh.vertices[3].tx = 1;          // frame only: merged
    mesh.vertices[4].uv1[2][0] = 0.5f; // another UV set: kept
    mesh.vertices[5].bwt[0] = 0.5f;    // skin: kept
    // 6 is -0 in x: merged, as MikkTSpace compares
    mesh.indices = {0, 1, 2, 3, 1, 2, 4, 1, 2, 5, 1, 2, 6, 1, 2};
    mesh.lodIndices = {{3, 4, 6}};
    MorphTargetCPU morph;
    morph.delta.assign(mesh.vertices.size() * 3, 0.0f);
    morph.delta[2 * 3] = 7.0f; // vertex 2's x
    mesh.morphs.push_back(morph);
    const std::vector<uint32_t> origin = ab::merge_identical(mesh);
    CHECK(origin == (std::vector<uint32_t>{0, 1, 2, 4, 5}));
    CHECK(mesh.indices == (std::vector<uint32_t>{0, 1, 2, 0, 1, 2, 3, 1, 2, 4, 1, 2, 0, 1, 2}));
    CHECK(mesh.lodIndices[0] == (std::vector<uint32_t>{0, 3, 0}));
    CHECK_EQ(mesh.morphs[0].delta.size(), size_t{15});
    CHECK_EQ(mesh.morphs[0].delta[2 * 3], 7.0f);
    CHECK_EQ(mesh.vertexCount, 5u);
    // A blend-shape delta tells otherwise equal vertices apart.
    ModelMeshCPU shaped;
    shaped.vertices = {vertex(0, 0), vertex(0, 0)};
    shaped.indices = {0, 1, 1};
    MorphTargetCPU m2;
    m2.delta = {0, 0, 0, 1, 0, 0};
    shaped.morphs.push_back(m2);
    CHECK_EQ(ab::merge_identical(shaped).size(), size_t{2});
}

CM_TEST(render, atlas_uv_tangents_group_like_mikktspace_and_split_the_vertices_they_differ_on) {
    using castlemist::tangent_frame::GltfTangent;
    auto split = [](std::vector<GVertex> verts, std::vector<uint32_t> indices, std::vector<GltfTangent>& corner) {
        corner = ab::uv_tangents(verts, uvs_of(verts), indices);
        ModelMeshCPU mesh;
        mesh.vertices = std::move(verts);
        mesh.indices = std::move(indices);
        mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
        std::vector<uint32_t> origin;
        const std::vector<GltfTangent> perVertex = ab::split_by_tangent(mesh, corner, origin);
        CHECK_EQ(perVertex.size(), mesh.vertices.size());
        CHECK_EQ(origin.size(), mesh.vertices.size());
        CHECK_EQ(mesh.vertexCount, static_cast<uint32_t>(mesh.vertices.size()));
        // Every corner's vertex now carries exactly that corner's tangent.
        for (size_t c = 0; c < mesh.indices.size(); ++c) CHECK(same_tangent(perVertex[mesh.indices[c]], corner[c]));
        return mesh;
    };
    std::vector<GltfTangent> c;

    // The review's case: two triangles sharing only vertex 0, their UVs wound opposite
    // ways. Each face keeps one handedness; vertex 0 gets a copy for the second.
    {
        const std::vector<GVertex> verts{vertex(0, 0, .5f, .5f), vertex(1, 0, .8f, .5f), vertex(0, 1, .5f, .8f),
                                         vertex(-1, 0, .2f, .5f), vertex(0, -1, .5f, .8f)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 0, 3, 4}, c);
        for (int k = 0; k < 3; ++k) {
            CHECK_EQ(c[k].w, -1.0f);
            CHECK_EQ(c[3 + k].w, 1.0f);
        }
        CHECK_EQ(m.vertices.size(), size_t{6});
        CHECK_NE(m.indices[0], m.indices[3]);
        CHECK_EQ(m.vertices[m.indices[3]].px, 0.0f); // a copy of vertex 0
    }
    // A fold: two faces of one handedness that share vertex 0 but no edge, their u
    // running along +x and -y. MikkTSpace gives the two corners their own tangents
    // (the welded average would be 45 degrees off both).
    {
        const std::vector<GVertex> verts{vertex(0, 0, .5f, .5f), vertex(1, 0, .8f, .5f), vertex(0, 1, .5f, .8f),
                                         vertex(-1, 0, .5f, .2f), vertex(0, -1, .8f, .5f)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 0, 3, 4}, c);
        CHECK_EQ(c[0].w, c[3].w);
        CHECK_NEAR(c[0].t.x, 1.0f, 1e-6f);
        CHECK_NEAR(c[3].t.y, -1.0f, 1e-6f);
        CHECK_EQ(m.vertices.size(), size_t{6});
    }
    // An edge both faces list the same way round (1 to 2) is no MikkTSpace edge, even
    // with matching handedness: vertices 1 and 2 keep each face's own tangent.
    {
        const std::vector<GVertex> verts{vertex(0, 0, 0, 0), vertex(1, 0, 1, 0), vertex(0, 1, 0, 1),
                                         vertex(1, 1, 0, 0)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 1, 2, 3}, c);
        CHECK_EQ(c[1].w, c[3].w);
        CHECK_EQ(c[2].w, c[4].w);
        CHECK_NEAR(c[1].t.x, 1.0f, 1e-6f);
        CHECK_NEAR(c[3].t.y, -1.0f, 1e-6f);
        CHECK_EQ(m.vertices.size(), size_t{6});
    }
    // A UV fold: the faces share edge 1-2 the usual way round, but the second's UVs
    // fold back over it, so its handedness is the other one. Vertices 1 and 2 are
    // split, one copy per handedness.
    {
        const std::vector<GVertex> verts{vertex(0, 0, 0, 0), vertex(1, 0, 1, 0), vertex(0, 1, 0, 1),
                                         vertex(1, 1, 0, 0)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 2, 1, 3}, c);
        for (int k = 0; k < 3; ++k) {
            CHECK_EQ(c[k].w, -1.0f);
            CHECK_EQ(c[3 + k].w, 1.0f);
        }
        CHECK_EQ(m.vertices.size(), size_t{6});
    }
    // The same faces sharing the edge the usual way are one group: averaged, unsplit.
    {
        const std::vector<GVertex> verts{vertex(0, 0, 0, 0), vertex(1, 0, 1, 0), vertex(0, 1, 0, 1),
                                         vertex(1, 1, 1, 1)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 2, 1, 3}, c);
        CHECK(same_tangent(c[1], c[4]));
        CHECK(same_tangent(c[2], c[3]));
        CHECK_EQ(m.vertices.size(), size_t{4});
    }
    // A face without UV area joins the groups that reach it and takes their tangents;
    // its corner that no group reaches gets MikkTSpace's default, +X with w = -1.
    {
        const std::vector<GVertex> verts{vertex(0, 0, 0, 0), vertex(1, 0, 1, 0), vertex(0, 1, 0, 1),
                                         vertex(-1, 1, 0, 1)};
        const ModelMeshCPU m = split(verts, {0, 1, 2, 0, 2, 3}, c);
        CHECK(same_tangent(c[0], c[3]));
        CHECK(same_tangent(c[2], c[4]));
        CHECK(same_tangent(c[5], {{1, 0, 0}, -1.0f}));
        CHECK_EQ(m.vertices.size(), size_t{4});
    }
}

CM_TEST(render, atlas_uv_tangents_group_a_fan_of_thousands_of_faces_without_recursing) {
    using castlemist::tangent_frame::GltfTangent;
    // The review's chart: an open, planar fan whose 30,000 faces all share the centre,
    // as xatlas leaves it with the UI's pack options. The centre's corners form one
    // group, connected through 30,000 neighbours in a chain; grouping them by recursion
    // overflowed the app's 2 MiB stack (0xC00000FD), in one winding or both. Here they
    // group, in both windings, and the whole bake goes through.
    constexpr uint32_t kFaces = 30000;
    for (const bool reversed : {false, true}) {
        ModelMeshCPU mesh;
        mesh.hasTangents = true;
        mesh.vertices.push_back(vertex(0, 0, .5f, .5f));
        for (uint32_t i = 0; i <= kFaces; ++i) {
            const double a = 3.0 * i / kFaces;
            const float x = static_cast<float>(std::cos(a)), y = static_cast<float>(std::sin(a));
            mesh.vertices.push_back(vertex(x, y, .5f + .4f * x, .5f + .4f * y));
            mesh.vertices.back().tx = 1;
            mesh.vertices.back().by = 1;
        }
        mesh.vertices[0].tx = 1;
        mesh.vertices[0].by = 1;
        for (uint32_t i = 1; i <= kFaces; ++i) {
            const uint32_t face[3] = {0, reversed ? i : i + 1, reversed ? i + 1 : i};
            mesh.indices.insert(mesh.indices.end(), face, face + 3);
        }
        mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
        // u runs along +x and v along +y, so dP/ds is +x; (u, 1-v) winds counter-
        // clockwise when the face winds clockwise in (x, y): faces (0, i + 1, i).
        const std::vector<GltfTangent> c = ab::uv_tangents(mesh.vertices, uvs_of(mesh.vertices), mesh.indices);
        CHECK_EQ(c.size(), mesh.indices.size());
        const GltfTangent want{{1, 0, 0}, reversed ? -1.0f : 1.0f};
        size_t agree = 0;
        for (const GltfTangent& t : c) agree += same_tangent(t, want) ? 1 : 0;
        CHECK_EQ(agree, c.size());

        std::vector<ModelMeshCPU> baked{mesh};
        ModelTextureCPU map;
        map.width = map.height = 1;
        map.rgba = {128, 128, 255, 255};
        const std::vector<std::vector<std::array<float, 2>>> uv0{uvs_of(mesh.vertices)};
        const std::vector<uint8_t> px = ab::bake_normal_map(&map, baked, uv0, 0, 64, 64);
        CHECK_EQ(px.size(), size_t{64 * 64 * 4});
        CHECK_EQ(baked[0].vertices.size(), mesh.vertices.size()); // one group: no vertex split
        CHECK(baked[0].hasTangents);
    }
}

CM_TEST(render, atlas_uv_tangents_pair_a_non_manifold_edge_in_face_order) {
    using castlemist::tangent_frame::GltfTangent;
    // Five faces share edge 0-1: A and B run it 0 to 1, C, D and E 1 to 0, all with
    // the same handedness and each with its own dP/ds. MikkTSpace pairs each edge with
    // the first unpaired one after it that runs the other way: A with C, B with D, and
    // E with none. So vertex 0's corners form the groups {A, C}, {B, D} and {E}.
    const std::vector<GVertex> verts{vertex(0, 0, 0, 0),         vertex(1, 0, 1, .5f),
                                     vertex(.3f, 1, .2f, 1),     vertex(.7f, 1.5f, .6f, 1.2f),
                                     vertex(.4f, -1, .3f, -1),   vertex(.6f, -.8f, .7f, -.6f),
                                     vertex(.5f, -1.4f, .5f, -1.3f)};
    const std::vector<uint32_t> indices{0, 1, 2, 0, 1, 3, 1, 0, 4, 1, 0, 5, 1, 0, 6};
    const std::vector<GltfTangent> c = ab::uv_tangents(verts, uvs_of(verts), indices);
    for (const GltfTangent& t : c) CHECK_EQ(t.w, c[0].w);
    const GltfTangent a = c[0], b = c[3], cc = c[7], d = c[10], e = c[13]; // each face's corner on vertex 0
    CHECK(same_tangent(a, cc));
    CHECK(same_tangent(b, d));
    CHECK_FALSE(same_tangent(a, b));
    CHECK_FALSE(same_tangent(e, a));
    CHECK_FALSE(same_tangent(e, b));
}

CM_TEST(render, atlas_split_by_tangent_takes_the_first_same_tangent_among_thousands) {
    using castlemist::tangent_frame::GltfTangent;
    // 4,000 corners of vertex 0 whose tangents turn 0.05 degrees apart, within the
    // split's 0.08-degree tolerance of their neighbours but not of each other two
    // apart, in both handednesses, with a few off unit length. Each corner takes the
    // first of the vertex's tangents that is the same as its own, as a plain scan of
    // them in order finds it.
    ModelMeshCPU mesh;
    mesh.vertices = {vertex(0, 0), vertex(1, 0)};
    mesh.vertexCount = 2;
    std::vector<GltfTangent> corners;
    for (uint32_t k = 0; k < 4000; ++k) {
        const double a = (k * 7919 % 4000) * 0.05 * kPi / 180;
        const float len = k % 97 == 0 ? 2.0f : 1.0f;
        corners.push_back({{len * static_cast<float>(std::cos(a)), len * static_cast<float>(std::sin(a)), 0},
                           k % 3 == 0 ? -1.0f : 1.0f});
        mesh.indices.push_back(k % 50 == 0 ? 1 : 0);
    }
    auto same = [](const GltfTangent& p, const GltfTangent& q) {
        return p.w == q.w && castlemist::tangent_frame::dot(p.t, q.t) >= 1.0f - 1e-6f;
    };
    // The reference: per vertex, its tangents in the order they appeared.
    std::vector<std::vector<GltfTangent>> seen(2);
    std::vector<std::pair<uint32_t, size_t>> want; // (vertex, which of its tangents)
    for (size_t c = 0; c < corners.size(); ++c) {
        std::vector<GltfTangent>& s = seen[mesh.indices[c]];
        size_t k = 0;
        while (k < s.size() && !same(s[k], corners[c])) ++k;
        if (k == s.size()) s.push_back(corners[c]);
        want.push_back({mesh.indices[c], k});
    }
    std::vector<uint32_t> origin;
    const std::vector<GltfTangent> perVertex = ab::split_by_tangent(mesh, corners, origin);
    CHECK_EQ(mesh.vertices.size(), seen[0].size() + seen[1].size());
    CHECK(seen[0].size() > 100); // the case is worth the search
    // A vertex's copies are numbered in the order they appear, after the originals.
    std::vector<std::vector<uint32_t>> copies(2);
    for (uint32_t v = 0; v < 2; ++v) copies[v].push_back(v);
    for (uint32_t i = 2; i < origin.size(); ++i) copies[origin[i]].push_back(i);
    size_t agree = 0;
    for (size_t c = 0; c < corners.size(); ++c) {
        const uint32_t got = mesh.indices[c];
        agree += want[c].second < copies[want[c].first].size() && copies[want[c].first][want[c].second] == got &&
                 same(perVertex[got], seen[want[c].first][want[c].second]);
    }
    CHECK_EQ(agree, corners.size());
}

CM_TEST(render, atlas_gw2_uv_frame_ignores_faces_without_area) {
    using castlemist::tangent_frame::GltfTangent;
    // Vertex 0 sits on an ordinary triangle (u along +y, v along +x: T = +Y, and B = +X
    // is -(N x T), so w = -1), in the middle of a straight line whose UVs span an area
    // (its corner angle there is 180 degrees), and on a triangle whose UVs collapse to a
    // point. Only the first counts, and the other two take its frame on vertex 0.
    const std::vector<GVertex> verts{vertex(0, 0, 0, 0),         vertex(1, 0, 0, 1),        vertex(0, 1, 1, 0),
                                     vertex(-1, -1, 0.3f, 0.9f), vertex(1, 1, 0.9f, 0.2f),  vertex(0, -1, 0, 0),
                                     vertex(-1, 0, 0, 0)};
    const std::vector<GltfTangent> f = ab::gw2_uv_frame(verts, uvs_of(verts), {0, 1, 2, 3, 0, 4, 0, 5, 6});
    CHECK_EQ(f.size(), size_t{9});
    CHECK(same_tangent(f[0], {{0, 1, 0}, -1.0f}));
    CHECK(same_tangent(f[4], f[0]));
    CHECK(same_tangent(f[6], f[0]));
    // The line and the collapsed triangle reach nothing else: no T (a perpendicular of
    // N) and no B (w = +1).
    CHECK(same_tangent(f[3], {{1, 0, 0}, 1.0f}));
    CHECK(same_tangent(f[7], {{1, 0, 0}, 1.0f}));
}

CM_TEST(render, atlas_gw2_uv_frame_keeps_each_side_of_a_mirror_seam) {
    using castlemist::tangent_frame::GltfTangent;
    // Two triangles share the seam edge 0-1 and its UVs; u runs along +x on the right
    // and along -x on the left (mirrored), v along +y on both. A weld across the seam
    // would cancel +x against -x; the two windings keep their own sums instead.
    const std::vector<GVertex> verts{vertex(0, 0, 0, 0), vertex(0, 1, 0, 1), vertex(1, 0, 1, 0), vertex(-1, 0, 1, 0)};
    const std::vector<GltfTangent> f = ab::gw2_uv_frame(verts, uvs_of(verts), {0, 2, 1, 0, 1, 3});
    for (const int c : {0, 1, 2}) CHECK(same_tangent(f[c], {{1, 0, 0}, 1.0f}));
    for (const int c : {3, 4, 5}) CHECK(same_tangent(f[c], {{-1, 0, 0}, -1.0f}));
}

CM_TEST(render, atlas_normal_map_keeps_each_charts_texels_at_a_seam) {
    // The review's two charts, at half size: their long edges run 7 texels apart along
    // x + y, closer than chart B's 1% barycentric tolerance (about 9). Each chart samples
    // one texel of a two-texel map with its own RGBA. Texel (499, 499) is inside chart A
    // and within B's tolerance; (504, 504) is inside B. Each keeps its own chart's texel
    // whichever chart is drawn last, in the normal map and in the alpha transfer alike,
    // and the exported image holds the same bytes.
    constexpr int kSize = 1024;
    ModelTextureCPU src;
    src.fileId = 11;
    src.width = 2;
    src.height = 1;
    src.channels = "RGBA";
    src.isNormal = true;
    src.rgba = {128, 26, 204, 51, 128, 229, 204, 173};
    const float corners[2][3][2] = {{{50, 50}, {950, 50}, {50, 950}}, {{950, 950}, {50, 957}, {957, 50}}};
    const float sourceU[2] = {0.25f, 0.75f};
    std::vector<ModelMeshCPU> charts(2);
    std::vector<std::vector<std::array<float, 2>>> srcUv(2), dstUv(2);
    for (int j = 0; j < 2; ++j) {
        ModelMeshCPU& m = charts[j];
        m.hasTangents = true;
        m.indices = {0, 1, 2};
        m.vertexCount = 3;
        for (const auto& c : corners[j]) {
            GVertex g = vertex(c[0], c[1], c[0] / kSize, c[1] / kSize);
            g.tx = 1;
            g.by = 1;
            m.vertices.push_back(g);
            srcUv[j].push_back({sourceU[j], 0.5f});
            dstUv[j].push_back({g.u, g.v});
        }
    }
    auto at = [&](const std::vector<uint8_t>& px, int x, int y) { return &px[(static_cast<size_t>(y) * kSize + x) * 4]; };
    for (const bool reversed : {false, true}) {
        std::vector<ModelMeshCPU> meshes = charts;
        std::vector<std::vector<std::array<float, 2>>> uv = srcUv, duv = dstUv;
        if (reversed) {
            std::swap(meshes[0], meshes[1]);
            std::swap(uv[0], uv[1]);
            std::swap(duv[0], duv[1]);
        }
        std::vector<uint8_t> alpha(static_cast<size_t>(kSize) * kSize * 4, 0), covered(static_cast<size_t>(kSize) * kSize, 0);
        for (int j = 0; j < 2; ++j)
            ab::raster_uv_transfer(src, duv[j], uv[j], meshes[j].indices.data(), 3, alpha, covered, kSize, kSize);
        const std::vector<uint8_t> normal = ab::bake_normal_map(&src, meshes, uv, 0, kSize, kSize);
        for (const std::vector<uint8_t>* px : std::array<const std::vector<uint8_t>*, 2>{&alpha, &normal}) {
            CHECK_EQ(static_cast<int>(at(*px, 499, 499)[3]), 51);
            CHECK_EQ(static_cast<int>(at(*px, 504, 504)[3]), 173);
        }
        // Frames that only turn GW2's +v green into glTF's +Y: each chart's source
        // texel with its green inverted.
        CHECK_EQ(static_cast<int>(at(normal, 499, 499)[1]), 255 - 26);
        CHECK_EQ(static_cast<int>(at(normal, 504, 504)[1]), 255 - 229);

        ModelPreview mp;
        mp.meshes = meshes;
        ModelTextureCPU map;
        map.fileId = 0x40000000u;
        map.width = map.height = kSize;
        map.channels = "RGBA";
        map.isNormal = true;
        map.rgba = normal;
        mp.textures.push_back(std::move(map));
        ModelMaterialCPU mat;
        mat.normalTex = 0;
        mp.materials.push_back(mat);
        CHECK(read_export(mp).map.rgba == normal);
    }
}

CM_TEST(render, atlas_padding_at_a_seam_belongs_to_the_nearer_chart_in_either_draw_order) {
    // R42b's two charts at full size: A's long edge runs along x + y = 2000 and B's
    // along x + y = 2014, each chart reading its own texel of a two-texel map. A
    // bilinear read at (999.9, 999.9), just inside A, also takes texel (1000, 1000),
    // whose centre is inside neither chart but within both charts' 1% barycentric
    // tolerance: 0.7 texels from A and 9.2 from B. It went to whichever chart was
    // drawn first, so the read gave alpha 70.36 instead of 51 with B first. It belongs
    // to A, the nearer, in either order; and (1006, 1006), in the read at (1007.1,
    // 1007.1) just inside B, belongs to B. So both reads see only their own chart's
    // texels, in the normal map and the alpha transfer alike.
    constexpr int kSize = 2048;
    ModelTextureCPU src;
    src.width = 2;
    src.height = 1;
    src.rgba = {128, 26, 204, 51, 128, 229, 204, 173};
    const float corners[2][3][2] = {{{100, 100}, {1900, 100}, {100, 1900}}, {{1900, 1900}, {100, 1914}, {1914, 100}}};
    const float sourceU[2] = {0.25f, 0.75f};
    std::vector<ModelMeshCPU> charts(2);
    std::vector<std::vector<std::array<float, 2>>> srcUv(2), dstUv(2);
    for (int j = 0; j < 2; ++j) {
        ModelMeshCPU& m = charts[j];
        m.hasTangents = true;
        m.indices = {0, 1, 2};
        m.vertexCount = 3;
        for (const auto& c : corners[j]) {
            GVertex g = vertex(c[0], c[1], c[0] / kSize, c[1] / kSize);
            g.tx = 1;
            g.by = 1;
            m.vertices.push_back(g);
            srcUv[j].push_back({sourceU[j], 0.5f});
            dstUv[j].push_back({g.u, g.v});
        }
    }
    struct Read {
        float x, y; // in texels
        int chart;
    };
    const Read reads[2] = {{999.9f, 999.9f, 0}, {1007.1f, 1007.1f, 1}};
    const int inside[2] = {900, 1100}; // (inside, inside) is well inside each chart
    auto texel = [&](const std::vector<uint8_t>& px, int x, int y) {
        std::array<uint8_t, 4> t;
        std::memcpy(t.data(), &px[(static_cast<size_t>(y) * kSize + x) * 4], 4);
        return t;
    };
    std::vector<std::array<uint8_t, 4>> filtered[2]; // per order
    for (const bool reversed : {false, true}) {
        std::vector<ModelMeshCPU> meshes = charts;
        std::vector<std::vector<std::array<float, 2>>> uv = srcUv, duv = dstUv;
        if (reversed) {
            std::swap(meshes[0], meshes[1]);
            std::swap(uv[0], uv[1]);
            std::swap(duv[0], duv[1]);
        }
        std::vector<uint8_t> alpha(static_cast<size_t>(kSize) * kSize * 4, 0), covered(static_cast<size_t>(kSize) * kSize, 0);
        for (int j = 0; j < 2; ++j)
            ab::raster_uv_transfer(src, duv[j], uv[j], meshes[j].indices.data(), 3, alpha, covered, kSize, kSize);
        ab::dilate(alpha, covered, kSize, kSize, 4);
        const std::vector<uint8_t> normal = ab::bake_normal_map(&src, meshes, uv, 0, kSize, kSize);
        for (const std::vector<uint8_t>* px : std::array<const std::vector<uint8_t>*, 2>{&alpha, &normal}) {
            ModelTextureCPU image;
            image.width = image.height = kSize;
            image.rgba = *px;
            for (const Read& r : reads) {
                const std::array<uint8_t, 4> own = texel(*px, inside[r.chart], inside[r.chart]);
                const int x0 = static_cast<int>(std::floor(r.x - 0.5f)), y0 = static_cast<int>(std::floor(r.y - 0.5f));
                int agree = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) agree += texel(*px, x0 + dx, y0 + dy) == own ? 1 : 0;
                CHECK_EQ(agree, 4);
                std::array<uint8_t, 4> f;
                ab::sample_wrap(image, r.x / kSize, r.y / kSize, f.data());
                filtered[reversed ? 1 : 0].push_back(f);
            }
        }
        // The reads' own chart's alpha, which the old order-dependent padding broke.
        CHECK_EQ(static_cast<int>(texel(alpha, 1000, 1000)[3]), 51);
        CHECK_EQ(static_cast<int>(texel(alpha, 1006, 1006)[3]), 173);
    }
    CHECK(filtered[0] == filtered[1]);
}
