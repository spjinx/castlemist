/// @file
/// @brief The UI atlas bake's normal map against the plain export (render/atlas_resample.cpp).
///
/// bake_model_atlas needs a bgfx device for the diffuse, but its normal map is a CPU
/// resample: the same raster_uv_transfer, dilate and flip_normal_green_with_bitangent
/// calls run here on a synthetic quad. Both models go through export_model_gltf, and the
/// normal an importer honouring TANGENT rebuilds (x*T + y*w*(N x T) + z*N) must agree
/// between them at every sample point, on mirrored source charts and rotated or mirrored
/// atlas charts alike.

#include "test_framework.h"

#include "detail/atlas_resample.h"

#include "castlemist/exportgltf/gltf_export.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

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

/// A FLOAT accessor of the first mesh's first primitive, by attribute name.
std::vector<float> attribute(const Glb& g, const char* name) {
    const int index = g.doc.at("meshes").at(0).at("primitives").at(0).at("attributes").at(name).get<int>();
    const json& acc = g.doc.at("accessors").at(static_cast<size_t>(index));
    if (acc.at("componentType").get<int>() != 5126) throw std::runtime_error("not FLOAT");
    const json& view = g.doc.at("bufferViews").at(acc.at("bufferView").get<size_t>());
    static const std::map<std::string, size_t> kComps{{"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}};
    const size_t n = acc.at("count").get<size_t>() * kComps.at(acc.at("type").get<std::string>());
    const size_t offset = view.value("byteOffset", size_t{0}) + acc.value("byteOffset", size_t{0});
    std::vector<float> out(n);
    std::memcpy(out.data(), g.bin.data() + offset, n * sizeof(float));
    return out;
}

using V3 = std::array<double, 3>;

V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 unit(V3 v) {
    const double l = std::sqrt(dot(v, v));
    return {v[0] / l, v[1] / l, v[2] / l};
}

/// One export as an importer honouring TANGENT reads it.
struct Read {
    std::vector<float> normal, tangent, uv;
    const ModelTextureCPU* map = nullptr;
};

Read read_export(const ModelPreview& model) {
    std::vector<uint8_t> glb;
    castlemist::exportgltf::GltfExportOptions options;
    options.glbBytes = &glb;
    if (!castlemist::exportgltf::export_model_gltf(model, "atlas_normal.glb", options).ok)
        throw std::runtime_error("export failed");
    const Glb g = parse_glb(glb);
    Read r;
    r.normal = attribute(g, "NORMAL");
    r.tangent = attribute(g, "TANGENT");
    r.uv = attribute(g, "TEXCOORD_0");
    // The writer embeds the material's normal texture's RGBA losslessly (PNG).
    r.map = &model.textures.at(static_cast<size_t>(model.materials.at(0).normalTex));
    return r;
}

/// The world-space normal at barycentric @p w of triangle (@p ia, @p ib, @p ic), as
/// x*T + y*w*(N x T) + z*N with the interpolated attributes. @p tangentFrom, when set,
/// supplies TANGENT instead (the control below: atlas pixels under the source frame).
V3 rebuild(const Read& r, const uint32_t idx[3], const double w[3], const Read* tangentFrom = nullptr) {
    const Read& tf = tangentFrom ? *tangentFrom : r;
    V3 n{}, t{};
    double sign = 0, u = 0, v = 0;
    for (int k = 0; k < 3; ++k) {
        const size_t i = idx[k];
        for (int c = 0; c < 3; ++c) {
            n[c] += w[k] * r.normal[i * 3 + c];
            t[c] += w[k] * tf.tangent[i * 4 + c];
        }
        sign += w[k] * tf.tangent[i * 4 + 3];
        u += w[k] * r.uv[i * 2];
        v += w[k] * r.uv[i * 2 + 1];
    }
    n = unit(n);
    t = unit(t);
    const V3 nxt = cross(n, t);
    const V3 b{nxt[0] * (sign < 0 ? -1 : 1), nxt[1] * (sign < 0 ? -1 : 1), nxt[2] * (sign < 0 ? -1 : 1)};
    uint8_t px[4];
    ab::sample_wrap(*r.map, static_cast<float>(u), static_cast<float>(v), px);
    const double x = px[0] / 127.5 - 1.0, y = px[1] / 127.5 - 1.0, z = px[2] / 127.5 - 1.0;
    return unit({x * t[0] + y * b[0] + z * n[0], x * t[1] + y * b[1] + z * n[1], x * t[2] + y * b[2] + z * n[2]});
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
/// left-handed.
ModelPreview plain_quad(bool mirroredSource) {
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
    mesh.indices = {0, 1, 2, 0, 2, 3};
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

enum class Layout { Rotated, Mirrored, RotatedMirrored };

/// What bake_model_atlas does to the normal map and the exported vertices, with the new
/// UV laid out by @p layout inside a 64x64 atlas instead of by xatlas.
ModelPreview atlas_quad(const ModelPreview& plain, Layout layout) {
    constexpr int kSize = 64;
    ModelPreview mp = plain;
    std::vector<ModelMeshCPU> baked{plain.meshes[0]};
    std::vector<std::array<float, 2>> srcUv, dstUv;
    for (GVertex& g : baked[0].vertices) {
        srcUv.push_back({g.u, g.v});
        float a = g.u, b = g.v;
        if (layout == Layout::Rotated) { a = g.v; b = 1.0f - g.u; }
        if (layout == Layout::Mirrored) { a = 1.0f - g.u; }
        if (layout == Layout::RotatedMirrored) { a = 1.0f - g.v; b = 1.0f - g.u; }
        g.u = 0.125f + 0.75f * a;
        g.v = 0.125f + 0.75f * b;
        dstUv.push_back({g.u, g.v});
    }
    std::vector<uint8_t> rgba(kSize * kSize * 4, 0), covered(kSize * kSize, 0);
    ab::raster_uv_transfer(plain.textures[0], dstUv, srcUv, baked[0].indices.data(),
                           static_cast<uint32_t>(baked[0].indices.size()), rgba, covered, kSize, kSize);
    ab::dilate(rgba, covered, kSize, kSize, 4);
    ab::flip_normal_green_with_bitangent(rgba, baked);
    ModelTextureCPU map;
    map.fileId = 0x40000000u;
    map.width = map.height = kSize;
    map.channels = "RGBA";
    map.isNormal = true;
    map.rgba = std::move(rgba);
    mp.textures.push_back(std::move(map));
    mp.materials[0].normalTex = 1;
    mp.meshes[0] = std::move(baked[0]);
    return mp;
}

} // namespace

CM_TEST(render, atlas_normal_map_rebuilds_the_plain_normal_with_tangents) {
    // Interior sample points (barycentric), away from the chart border.
    const double kPoints[][3] = {{0.2, 0.3, 0.5}, {0.6, 0.2, 0.2}, {0.25, 0.5, 0.25}, {0.15, 0.15, 0.7},
                                 {0.45, 0.45, 0.1}, {1.0 / 3, 1.0 / 3, 1.0 / 3}};
    const uint32_t kTris[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (const bool mirroredSource : {false, true}) {
        const ModelPreview plain = plain_quad(mirroredSource);
        const Read p = read_export(plain);
        // The plain export's handedness follows the GW2 frame.
        CHECK_EQ(p.tangent[3], mirroredSource ? -1.0f : 1.0f);
        for (const Layout layout : {Layout::Rotated, Layout::Mirrored, Layout::RotatedMirrored}) {
            const ModelPreview atlas = atlas_quad(plain, layout);
            const Read a = read_export(atlas);
            CHECK_EQ(a.tangent[3], -p.tangent[3]);
            double worst = 1.0, controlWorst = 1.0;
            for (const auto& tri : kTris) {
                for (const auto& w : kPoints) {
                    const V3 np = rebuild(p, tri, w);
                    worst = std::min(worst, dot(np, rebuild(a, tri, w)));
                    // Control: the flipped map under the source frame (the bake before
                    // flip_normal_green_with_bitangent touched the vertices).
                    controlWorst = std::min(controlWorst, dot(np, rebuild(a, tri, w, &p)));
                }
            }
            // ~2 degrees: two bilinear resamples and 8-bit quantization.
            CHECK(worst > 0.999);
            CHECK(controlWorst < 0.9);
        }
    }
}

CM_TEST(render, atlas_normal_flip_inverts_green_and_bitangents_only) {
    std::vector<uint8_t> rgba{10, 20, 30, 40, 200, 0, 255, 128};
    std::vector<ModelMeshCPU> meshes(1);
    GVertex g{};
    g.nz = 1; g.tx = 1; g.by = -0.5f; g.bz = 0.25f; g.u = 0.3f; g.v = 0.7f;
    meshes[0].vertices = {g};
    ab::flip_normal_green_with_bitangent(rgba, meshes);
    CHECK(rgba == (std::vector<uint8_t>{10, 235, 30, 40, 200, 255, 255, 128}));
    const GVertex& o = meshes[0].vertices[0];
    CHECK_EQ(o.bx, -0.0f);
    CHECK_EQ(o.by, 0.5f);
    CHECK_EQ(o.bz, -0.25f);
    CHECK_EQ(o.tx, 1.0f);
    CHECK_EQ(o.nz, 1.0f);
    CHECK_EQ(o.u, 0.3f);
    CHECK_EQ(o.v, 0.7f);
}
