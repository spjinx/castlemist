/// @file
/// @brief Blend shapes of a MODL mesh (ModelMeshDataV*.morphTargets): the current record
///        layout (V47+), the older one with separate index lists, and damaged files.
///
/// Hand-built 32-bit-pointer packfiles with the template's field lists: no Gw2.dat needed.

#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"

#include <cstring>
#include <limits>
#include <string>
#include <vector>

using castlemist::model::Extractor;
using castlemist::model::json;
using castlemist::model::tokenizeBoneName;

namespace {

struct File {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { const size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u16(size_t at, uint32_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void ptr(size_t at, size_t target) { u32(at, uint32_t(target - at)); }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
};

json field(const char* name, const char* kind) { return json{{"name", name}, {"kind", kind}}; }
json list(const char* name, const char* kind, const char* type) {
    return json{{"name", name}, {"kind", kind}, {"element", json{{"struct", type}}}};
}
json scalars(const char* name, const char* scalar) { return json{{"name", name}, {"kind", "array_ptr"}, {"element", scalar}}; }
json inlined(const char* name, const char* type) { return json{{"name", name}, {"kind", "struct"}, {"type", type}}; }

/// GEOM: root{meshes} -> mesh{morphTargets, geometry} -> {verts{vertexCount, {fvf, vertices}}}.
json geometry_template(bool old_layout) {
    json t;
    t["chunks"]["GEOM"]["1"] = "Root";
    json& y = t["types"];
    y["Root"]["fields"] = json::array({list("meshes", "ptr_array_ptr", "Mesh")});
    y["Mesh"]["fields"] = json::array({list("morphTargets", "array_ptr", "Target"), field("meshName", "token64"),
                                       json{{"name", "geometry"}, {"kind", "ptr"}, {"target", json{{"struct", "Geo"}}}}});
    y["Geo"]["fields"] = json::array({inlined("verts", "Verts")});
    y["Verts"]["fields"] = json::array({field("vertexCount", "dword"), inlined("mesh", "Buffer")});
    y["Buffer"]["fields"] = json::array({field("fvf", "dword"), scalars("vertices", "byte")});
    y["Moved"]["fields"] = json::array({field("index", "word"), field("vector", "float3")});
    if (old_layout)
        y["Target"]["fields"] = json::array({scalars("positionIndices", "word"), scalars("positions", "float3"),
                                             scalars("normalIndices", "word"), scalars("normals", "float3"),
                                             field("meshName", "char_ptr")});
    else
        y["Target"]["fields"] = json::array({list("positions", "array_ptr", "Moved"), list("normals", "array_ptr", "Moved"),
                                             field("mesh", "token64")});
    return t;
}

constexpr size_t kHeader = 12, kChunk = 16;
constexpr size_t kTarget = 24;   // V47+: two arrays and a token64

/// One mesh of @p vertices positions (fvf 1: 12 bytes each) and room for its targets.
struct Built {
    File f;
    size_t mesh = 0;
    explicit Built(uint32_t vertices) {
        f.alloc(kHeader + kChunk);
        std::memcpy(f.b.data(), "PF\x01\x00\x00\x00\x0c\x00MODLGEOM", 16);
        f.u16(20, 1);
        f.u16(22, 16);
        const size_t root = f.alloc(8), slot = f.alloc(4);
        mesh = f.alloc(8 + 8 + 4);
        f.arr(root, 1, slot);
        f.ptr(slot, mesh);
        f.u64(mesh + 8, tokenizeBoneName("face"));
        const size_t geo = f.alloc(16);
        f.ptr(mesh + 16, geo);
        f.u32(geo, vertices);
        f.u32(geo + 4, 1);
        const size_t data = f.alloc(vertices * 12);
        f.arr(geo + 8, vertices * 12, data);
    }
    const std::vector<uint8_t>& bytes() {
        f.u32(16, uint32_t(f.b.size() - 20));
        return f.b;
    }
    void record(size_t at, uint32_t index, float x, float y, float z) {
        f.u16(at, index);
        f.f32(at + 2, x);
        f.f32(at + 6, y);
        f.f32(at + 10, z);
    }
};

} // namespace

CM_TEST(native_morphs, reads_the_moved_vertices_and_the_name) {
    Built m(4);
    const size_t t = m.f.alloc(2 * kTarget);
    m.f.arr(m.mesh, 2, t);
    const size_t pos = m.f.alloc(2 * 14), nor = m.f.alloc(14);
    m.f.arr(t, 2, pos);
    m.f.arr(t + 8, 1, nor);
    m.f.u64(t + 16, tokenizeBoneName("mouthopen"));
    m.record(pos, 1, 0.5f, 0, -2);
    m.record(pos + 14, 3, 0, 1, 0);
    m.record(nor, 1, 0, 0, 1);
    m.f.u64(t + kTarget + 16, tokenizeBoneName("empty"));

    const auto model = Extractor(m.bytes(), geometry_template(false)).extract();
    CHECK_EQ(model.meshes.size(), size_t{1});
    const auto& mesh = model.meshes[0];
    CHECK_EQ(mesh.vertices.size(), size_t{4});
    CHECK_EQ(mesh.morphTargets.size(), size_t{2});
    const auto& a = mesh.morphTargets[0];
    CHECK_EQ(castlemist::model::labelName64(a.token), std::string("mouthopen"));
    CHECK_EQ(a.positions.size(), size_t{2});
    CHECK_EQ(a.normals.size(), size_t{1});
    CHECK_EQ(a.dropped, 0u);
    CHECK_EQ(a.positions[0].index, 1u);
    CHECK_EQ(a.positions[0].v[2], -2.0f);
    CHECK_EQ(a.positions[1].index, 3u);
    CHECK_EQ(a.positions[1].v[1], 1.0f);
    CHECK(mesh.morphTargets[1].positions.empty());

    // The census walk sees the same without the vertices.
    uint16_t version = 0;
    const auto rows = Extractor(m.bytes(), geometry_template(false)).meshMorphs(&version);
    CHECK_EQ(version, uint16_t{1});
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].declared, 2u);
    CHECK_EQ(rows[0].vertexCount, 4u);
    CHECK_EQ(rows[0].targets.size(), size_t{2});
    CHECK_EQ(rows[0].targets[0].positions.size(), size_t{2});
}

CM_TEST(native_morphs, reads_the_older_layout) {
    Built m(3);
    const size_t t = m.f.alloc(4 * 8 + 4);
    m.f.arr(m.mesh, 1, t);
    const size_t idx = m.f.alloc(4), vec = m.f.alloc(24), name = m.f.alloc(8);
    m.f.arr(t, 2, idx);
    m.f.arr(t + 8, 2, vec);
    m.f.ptr(t + 32, name);
    std::memcpy(&m.f.b[name], "Blink", 5);
    m.f.u16(idx + 2, 2);
    m.f.f32(vec + 12, 7);
    const auto model = Extractor(m.bytes(), geometry_template(true)).extract();
    CHECK_EQ(model.meshes.size(), size_t{1});
    CHECK_EQ(model.meshes[0].morphTargets.size(), size_t{1});
    const auto& a = model.meshes[0].morphTargets[0];
    CHECK_EQ(a.name, std::string("Blink"));
    CHECK_EQ(a.positions.size(), size_t{2});
    CHECK_EQ(a.positions[1].index, 2u);
    CHECK_EQ(a.positions[1].v[0], 7.0f);
}

CM_TEST(native_morphs, damaged_records_are_left_out) {
    Built m(2);
    const size_t t = m.f.alloc(kTarget);
    m.f.arr(m.mesh, 1, t);
    const size_t pos = m.f.alloc(3 * 14), nor = m.f.alloc(2 * 14);
    m.f.arr(t, 3, pos);                                   // more records than the mesh has vertices
    m.record(pos, 2, 1, 1, 1);                            // one past the last vertex
    m.record(pos + 14, 1, 1, 2, 3);
    m.record(pos + 28, 0, 1, 1, 1);
    m.f.arr(t + 8, 2, nor);
    m.record(nor, 0, std::numeric_limits<float>::quiet_NaN(), 0, 0);
    m.record(nor + 14, 0xFFFF, 0, 0, 0);
    const auto model = Extractor(m.bytes(), geometry_template(false)).extract();
    CHECK_EQ(model.meshes.size(), size_t{1});
    const auto& a = model.meshes[0].morphTargets.at(0);
    CHECK_EQ(a.positions.size(), size_t{1});
    CHECK_EQ(a.positions[0].index, 1u);
    CHECK(a.normals.empty());
    CHECK_EQ(a.dropped, 4u);
}

CM_TEST(native_morphs, many_meshes_that_name_one_list_end_early) {
    // 50000 mesh pointers to the same 200000 vertices: 10 billion vertices from a file of 3 MB.
    constexpr uint32_t kVertices = 200000, kMeshes = 50000;
    Built m(kVertices);
    const size_t slots = m.f.alloc(kMeshes * 4);
    for (uint32_t i = 0; i < kMeshes; ++i) m.f.ptr(slots + 4 * i, m.mesh);
    m.f.arr(kHeader + kChunk, kMeshes, slots);
    const auto model = Extractor(m.bytes(), geometry_template(false)).extract();
    CHECK(!model.meshes.empty());
    CHECK(model.meshes.size() < 10);
    CHECK_EQ(model.meshes[0].vertices.size(), size_t{kVertices});
}

CM_TEST(native_morphs, damaged_counts_keep_the_mesh) {
    // A target count, then a record count, that run past the file; then a pointer outside it.
    for (int kind = 0; kind < 4; ++kind) {
        Built m(2);
        const size_t t = m.f.alloc(kTarget);
        m.f.arr(m.mesh, kind == 0 ? 0xFFFFFFFFu : kind == 1 ? 1000u : 1u, t);
        const size_t pos = m.f.alloc(14);
        m.f.arr(t, kind == 2 ? 0x40000000u : 1u, pos);
        if (kind == 3) m.f.u32(t + 4, 0x7FFFFFF0u);
        const auto model = Extractor(m.bytes(), geometry_template(false)).extract();
        CHECK_EQ(model.meshes.size(), size_t{1});
        CHECK_EQ(model.meshes[0].vertices.size(), size_t{2});
        size_t records = 0;
        for (const auto& a : model.meshes[0].morphTargets) records += a.positions.size();
        CHECK_EQ(records, size_t{0});
    }
    // Cut off at every length: no crash, and nothing read from outside.
    Built m(2);
    const size_t t = m.f.alloc(kTarget), pos = m.f.alloc(14);
    m.f.arr(m.mesh, 1, t);
    m.f.arr(t, 1, pos);
    const std::vector<uint8_t> whole = m.bytes();
    for (size_t n = kHeader + kChunk; n < whole.size(); ++n) {
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        try { (void)Extractor(cut, geometry_template(false)).extract(); } catch (const std::exception&) {}
        try { (void)Extractor(cut, geometry_template(false)).meshMorphs(); } catch (const std::exception&) {}
    }
    CHECK(true);
}
