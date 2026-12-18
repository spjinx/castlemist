#pragma once
/// @file
/// @brief Synthetic MODL packfiles and a small struct template for the bounded
///        guess reader (name_guess.h), data-free. Shared by test_extract_name_guess.cpp
///        and test_ui_name_guesses.cpp.
///
/// The template mirrors the fields the reader uses of the retail one
/// (ModelFileGeometryV1 -> ModelMeshDataV66 -> ModelMeshGeometryV1 ->
/// ModelMeshVertexDataV1, and SKEL ModelFileSkeletonV1 -> ModelSkeletonDataV63 ->
/// ModelGrannyModelV1 -> ModelGrannySkeletonV1 -> ModelBoneData), with fields the
/// reader must step over (visBone, morphTargets, ...) in the same places. SKEL
/// resolves through strucTabs with a PHYS tab listed first, as in the retail one.
///
/// GuardedBytes puts a buffer's last byte right before a no-access page, so a read
/// one byte past the data faults instead of reading the heap.

#include "castlemist/native/gw2model.hpp"  // tokenizeBoneName

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace castlemist::test_guess {

inline const nlohmann::json& mini_template() {
    static const nlohmann::json t = nlohmann::json::parse(R"({
      "format": "test", "pointerSize": 64,
      "fileTypes": {"MODL": {"MODL": {"1": "TModelData"}}},
      "chunks": {"GEOM": {"1": "TGeom"}},
      "strucTabs": {"SKEL": [
          {"usedBy": ["PHYS"], "versions": {"1": "TSceneSkel"}},
          {"usedBy": ["ROOT"], "versions": {"1": "TSkel"}}]},
      "types": {
        "TModelData": {"fields": [{"name": "flags", "kind": "dword"}]},
        "TGeom": {"fields": [{"name": "meshes", "kind": "ptr_array_ptr", "element": {"struct": "TMesh"}}]},
        "TMesh": {"fields": [
          {"name": "visBone", "kind": "token64"},
          {"name": "morphTargets", "kind": "array_ptr", "element": {"struct": "TMorph"}},
          {"name": "flags", "kind": "dword"},
          {"name": "meshName", "kind": "token64"},
          {"name": "minBound", "kind": "float3"},
          {"name": "maxBound", "kind": "float3"},
          {"name": "materialIndex", "kind": "dword"},
          {"name": "materialName", "kind": "char_ptr"},
          {"name": "boneBindings", "kind": "array_ptr", "element": "token64"},
          {"name": "geometry", "kind": "ptr", "target": {"struct": "TGeo"}}]},
        "TMorph": {"fields": [{"name": "x", "kind": "dword"}]},
        "TGeo": {"fields": [
          {"name": "verts", "kind": "struct", "type": "TVerts"},
          {"name": "indices", "kind": "array_ptr", "element": "word"}]},
        "TVerts": {"fields": [{"name": "vertexCount", "kind": "dword"}, {"name": "fvf", "kind": "dword"}]},
        "TSceneSkel": {"fields": [{"name": "unrelated", "kind": "dword"}]},
        "TSkel": {"fields": [
          {"name": "skeletonData", "kind": "ptr", "target": {"struct": "TSkelData"}},
          {"name": "fileReference", "kind": "filename"}]},
        "TSkelData": {"fields": [{"name": "grannyModel", "kind": "ptr", "target": {"struct": "TGrannyModel"}}]},
        "TGrannyModel": {"fields": [
          {"name": "Name", "kind": "char_ptr"},
          {"name": "Skeleton", "kind": "ptr", "target": {"struct": "TGrannySkel"}}]},
        "TGrannySkel": {"fields": [
          {"name": "Name", "kind": "char_ptr"},
          {"name": "Bones", "kind": "array_ptr", "element": {"struct": "TBone"}}]},
        "TBone": {"fields": [
          {"name": "Name", "kind": "char_ptr"},
          {"name": "ParentIndex", "kind": "dword"},
          {"name": "InverseWorld4x4", "kind": "array", "element": "float4", "count": 4}]}
      }})");
    return t;
}

struct MeshSpec {
    std::string mesh_name;      // tokenized (lowercase letters, up to 12)
    uint64_t mesh_token = 0;    // nonzero: written as the meshName token instead of mesh_name's
    std::string material_name;  // "" = null pointer
    uint32_t material_index = 0;
    uint32_t vertex_count = 3;
    float min[3] = {0, 0, 0}, max[3] = {1, 1, 1};
    bool null_geometry = false;
};

struct ModelSpec {
    std::vector<MeshSpec> meshes;
    bool skel = false;
    uint32_t external_rig = 0;          // fileReference (0 = none)
    std::vector<std::string> bones;     // inline skeleton bone names
    uint32_t declared_meshes = 0;       // 0 = meshes.size(); else written as the mesh count
    uint32_t declared_bones = 0;        // 0 = bones.size()
    bool last_bone_at_end = false;      // the last bone name ends the file, without its NUL
};

/// Builds a whole PF/MODL file: header, GEOM chunk, optional SKEL and ROOT chunks.
class ModlBuilder {
public:
    std::vector<uint8_t> b;

    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(v & 0xFF); u8(v >> 8); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8((v >> (8 * i)) & 0xFF); }
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) u8((v >> (8 * i)) & 0xFF); }
    void f32(float f) { uint32_t u; std::memcpy(&u, &f, 4); u32(u); }
    void put32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    void put64(size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    // A self-relative 8-byte pointer field at `at` to `target`.
    void ptr(size_t at, size_t target) { put64(at, static_cast<uint64_t>(static_cast<int64_t>(target) - static_cast<int64_t>(at))); }
    size_t zeros(size_t n) { const size_t at = b.size(); b.resize(b.size() + n, 0); return at; }
    size_t cstr(const std::string& s) { const size_t at = b.size(); for (char c : s) u8(static_cast<uint8_t>(c)); u8(0); return at; }

    size_t begin_chunk(const char* fourcc, uint16_t version) {
        const size_t at = b.size();
        for (int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(fourcc[i]));
        u32(0);        // size, patched in end_chunk
        u16(version);
        u16(16);       // chunk header size
        u32(0);        // descriptor offset (unused)
        return at;
    }
    void end_chunk(size_t at) { put32(at + 4, static_cast<uint32_t>(b.size() - at - 8)); }

    static std::vector<uint8_t> build(const ModelSpec& m) {
        ModlBuilder w;
        w.u8('P'); w.u8('F'); w.u16(4);  // flags: 64-bit pointers
        w.u16(0); w.u16(12);             // headerSize
        w.u8('M'); w.u8('O'); w.u8('D'); w.u8('L');
        // A MODL chunk the reader never needs (as in a retail file: first).
        size_t c = w.begin_chunk("MODL", 1);
        w.u32(7);
        w.end_chunk(c);

        c = w.begin_chunk("GEOM", 1);
        const size_t root = w.zeros(12);  // TGeom: meshes {count, ptr}
        const uint32_t n = static_cast<uint32_t>(m.meshes.size());
        w.put32(root, m.declared_meshes ? m.declared_meshes : n);
        if (n) {
            const size_t arr = w.zeros(8 * n);
            w.ptr(root + 4, arr);
            for (uint32_t i = 0; i < n; ++i) {
                const MeshSpec& s = m.meshes[i];
                // TMesh: visBone 8, morphTargets 12, flags 4, meshName 8, minBound 12,
                // maxBound 12, materialIndex 4, materialName 8, boneBindings 12, geometry 8
                const size_t mesh = w.zeros(88);
                w.ptr(arr + 8 * i, mesh);
                w.put64(mesh + 24, s.mesh_token ? s.mesh_token : castlemist::model::tokenizeBoneName(s.mesh_name));
                for (int k = 0; k < 3; ++k) {
                    uint32_t u;
                    std::memcpy(&u, &s.min[k], 4); w.put32(mesh + 32 + 4 * k, u);
                    std::memcpy(&u, &s.max[k], 4); w.put32(mesh + 44 + 4 * k, u);
                }
                w.put32(mesh + 56, s.material_index);
                if (!s.material_name.empty()) w.ptr(mesh + 60, w.cstr(s.material_name));
                if (!s.null_geometry) {
                    const size_t geo = w.zeros(20);  // verts {vertexCount, fvf}, indices {count, ptr}
                    w.put32(geo, s.vertex_count);
                    w.ptr(mesh + 80, geo);
                }
            }
        }
        w.end_chunk(c);

        size_t last_name_slot = 0;
        if (m.skel) {
            c = w.begin_chunk("SKEL", 1);
            const size_t root2 = w.zeros(16);  // TSkel: skeletonData ptr, fileReference ptr
            if (m.external_rig) {
                // GW2 filename: {lo, hi, 0} with fileId = 0xFF00 * (hi - 0x100) + (lo - 0xFF) ...
                const uint32_t id = m.external_rig;
                const uint16_t hi = static_cast<uint16_t>(0x100 + (id - 1) / 0xFF00);
                const uint16_t lo = static_cast<uint16_t>(id + 0xFF00FF - 0xFF00u * hi);
                const size_t fn = w.zeros(8);
                w.b[fn] = lo & 0xFF; w.b[fn + 1] = lo >> 8; w.b[fn + 2] = hi & 0xFF; w.b[fn + 3] = hi >> 8;
                w.ptr(root2 + 8, fn);
            }
            if (!m.bones.empty() || m.declared_bones) {
                const size_t sd = w.zeros(8);
                w.ptr(root2, sd);
                const size_t gm = w.zeros(16);
                w.ptr(sd, gm);
                const size_t gs = w.zeros(20);  // Name ptr, Bones {count, ptr}
                w.ptr(gm + 8, gs);
                const uint32_t bn = static_cast<uint32_t>(m.bones.size());
                w.put32(gs + 8, m.declared_bones ? m.declared_bones : bn);
                const size_t bones = w.zeros(76 * std::max<uint32_t>(bn, 1));  // Name 8, Parent 4, 4x float4 64
                w.ptr(gs + 12, bones);
                const uint32_t in_chunk = m.last_bone_at_end && bn ? bn - 1 : bn;
                for (uint32_t i = 0; i < in_chunk; ++i) w.ptr(bones + 76 * i, w.cstr(m.bones[i]));
                if (in_chunk < bn) last_name_slot = bones + 76 * in_chunk;
            }
            w.end_chunk(c);
            c = w.begin_chunk("ROOT", 1);
            w.u32(0);
            if (last_name_slot) {  // the last chunk, and so the file, ends inside the name
                w.ptr(last_name_slot, w.b.size());
                for (char ch : m.bones.back()) w.u8(static_cast<uint8_t>(ch));
            }
            w.end_chunk(c);
        }
        return w.b;
    }
};

/// A copy of some bytes whose end touches a no-access page.
class GuardedBytes {
public:
    explicit GuardedBytes(const std::vector<uint8_t>& src) : n_(src.size()) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        const size_t page = si.dwPageSize;
        const size_t pages = (n_ + page - 1) / page + 1;
        base_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, pages * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD old = 0;
        VirtualProtect(base_ + (pages - 1) * page, page, PAGE_NOACCESS, &old);
        data_ = base_ + (pages - 1) * page - n_;
        if (n_) std::memcpy(data_, src.data(), n_);
    }
    ~GuardedBytes() { VirtualFree(base_, 0, MEM_RELEASE); }
    GuardedBytes(const GuardedBytes&) = delete;
    GuardedBytes& operator=(const GuardedBytes&) = delete;
    const uint8_t* data() const { return data_; }
    size_t size() const { return n_; }

private:
    uint8_t* base_ = nullptr;
    uint8_t* data_ = nullptr;
    size_t n_ = 0;
};

} // namespace castlemist::test_guess
