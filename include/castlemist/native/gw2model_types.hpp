// gw2model_types.hpp -- what a decompressed GW2 .modl file holds, as plain types: meshes,
// materials, bones, clips, map data, and the small rules that need nothing else.
//
// Include this one where the types are enough. The reader that fills them
// (gw2model.hpp, class Extractor) is large and adds seconds to every file that includes it.
#ifndef GW2MODEL_TYPES_HPP
#define GW2MODEL_TYPES_HPP

#include <functional>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/core/tangent_frame.h"
#include "castlemist/native/amat_shader_stage.h"
#include "castlemist/native/bone_offset.hpp"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/gw2_reverb.hpp"
#include "castlemist/native/spring_bone.hpp"

namespace castlemist::model {

/// @brief GrFvf bits Extractor::decodeVertices has no decoder for and declines (no vertices, one
///        stderr line): 24 (+48 B), 25 (+4 B) and 29 (+12 B) by the client's DDI stride, whose place in
///        the vertex is unknown, and the undocumented 30-31. Bits 26 and 28 are declined separately.
///        docs/research/vertex-fvf.md §4.3 and §8 (the census).
inline constexpr uint32_t kFvfBitsWithoutDecoder = 0x01000000u | 0x02000000u | 0x20000000u | 0xC0000000u;

struct Vertex {
    float px, py, pz;         // offset 0
    float nx, ny, nz;         // 12
    float tx, ty, tz; // tangent from float3 or packed frame          // 24
    float bx, by, bz; // bitangent from float3 or packed frame        // 36
    float u, v;               // 48  UV0 (TEXCOORD0) — kept named for gw2viewer
    float uv[7][2];           // 56  UV1..UV7 (TEXCOORD1..7); channel c>=1 -> uv[c-1]
    // GrFvf supports 8 UV channels (bits 8-15); absent channels copy UV0.
    uint8_t boneIdx[4] = {0, 0, 0, 0};   // BlendIndices (FVF 0x4): index into Mesh.boneBindings
    float   boneWt[4] = {1, 0, 0, 0};    // BlendWeights (FVF 0x2): normalized [0,1]
    uint8_t color[4] = {255, 255, 255, 255}; // Color (FVF 0x10), RGBA (stored BGRA)
};

/// @brief One ModelMeshMorphTargetV*: a blend shape as the file stores it, the moved
///        vertices only. V47+ keep {word index, float3 vector} records and a token64
///        "mesh"; V17..V46 keep separate index and vector arrays (V18+ with a "meshName"
///        string). Both are read into the same lists.
struct MorphTargetRaw {
    struct Vert {
        uint32_t index = 0;            // into the mesh's vertices
        float v[3] = {0, 0, 0};
    };
    uint64_t token = 0;                // "mesh" (token64), V47+
    std::string name;                  // "meshName", V18..V46
    std::vector<Vert> positions, normals;
    uint32_t dropped = 0;              // records left out: index past the mesh, or not a finite number
};

struct Mesh {
    uint32_t fvf = 0;
    uint32_t vertexCount = 0;
    uint32_t materialIndex = 0;
    // ModelMeshDataV66.flags. Bit 2 (0x4) is set on every mesh named "lod" (token 0x11EC)
    // measured (2026-10-21, 10 Mists models): a low-detail stand-in covering the model's
    // bounds, textured from a shared atlas -- see extract/model_lod_view.h kMeshFlagLodProxy.
    // Bit 31 is not the file's: a copy marked here by its name (markNamedFarCopies).
    uint32_t flags = 0;
    bool hasTangents = false;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;         // LOD0 (full detail) index buffer
    // Additional lower-detail LOD index buffers (LOD1, LOD2, ...), each indexing
    // the SAME `vertices`. Empty when the mesh has no extra LODs. GW2 stores these
    // in ModelMeshGeometryV1.lods[]; LOD0 is `indices` above.
    std::vector<std::vector<uint32_t>> lods;
    float minB[3] = {0, 0, 0}, maxB[3] = {0, 0, 0};
    // Per-mesh bone binding table: a vertex's BlendIndices index into this, and
    // each entry is a token64 identifying a skeleton bone (matched by name hash).
    std::vector<uint64_t> boneBindings;
    std::vector<int> boneBindingSkelIndex; // boneBindings[k] -> skeleton bone index (-1 = unresolved)
    bool hasSkin = false;                 // FVF carries blend weights + indices
    bool hasColor = false;                // FVF carries a vertex colour (0x10)

    // ModelMeshDataV66.meshName (token64, decoded via detokenizeName64 below)
    // and .materialName (a real char_ptr C string) -- an artist-authored label
    // per submesh/material, e.g. "hull_plank_04". Our exports name a material by
    // materialName (material_export.cpp). Both are frequently empty/zero on real models (not every mesh is named),
    // in which case the caller falls back to a numeric identifier.
    std::string meshName;      // decoded from the token64, letters only (see detokenizeName64)
    // The same token as the engine prints it (labelName64): "rig  shield01" where meshName is
    // "rig". For display and the name guesses only; meshName stays the glTF node name.
    std::string meshLabel;
    std::string materialName;  // read directly, whatever the file stores
    // ModelMeshDataV34+.visBone (token64, the tokenizeBoneName packing): the bone whose clip
    // visibility keys (AnimClip::visTracks) show and hide this mesh, e.g. 84108's "good" /
    // "demolish" sets (2026-10-25). 0 when absent.
    uint64_t visBone = 0;
    uint64_t meshToken = 0;    // meshName as stored (token64); bindingToken reads it
    int sourceIndex = -1;      // its place in GEOM.meshes; a mesh that does not parse leaves a gap
    std::vector<MorphTargetRaw> morphTargets;  // ModelMeshDataV*.morphTargets
};

/// @brief The bone token of @p mesh 's binding @p slot, as stored, or the one a rigid detail
///        takes from the piece around it.
///
/// A small rigid mesh can store a null binding though the prop it sits on is animated: the food
/// (TraySnack / TraySnck) on the Tray of 17582 and 17576, which stayed in the air while the tray
/// moved. It takes the binding of a rigid mesh that is bound to a bone of its own name, whose
/// name starts the detail's name, which shares its material and whose bounds hold it. No such
/// mesh, or two that disagree: null, as stored. Works on Mesh and GeosetRaw.
/// After upstream castlemist 2551388 (Ridwan Hidayatullah, MIT).
template <class M>
uint64_t bindingToken(const M& mesh, size_t slot, const std::vector<M>& meshes) {
    constexpr uint32_t kSkinned = 0x6, kStandIn = 0x5;   // fvf weights | group; flags: a LOD stand-in
    const uint64_t token = mesh.boneBindings[slot];
    if (token || mesh.boneBindings.size() != 1 || (mesh.fvf & kSkinned) || !mesh.meshToken) return token;
    uint64_t parent = 0;
    for (const M& other : meshes) {
        const uint64_t name = other.meshToken;
        if (!name || name >> 60 || name == mesh.meshToken || (other.flags & kStandIn) || (other.fvf & kSkinned) ||
            other.materialIndex != mesh.materialIndex || other.boneBindings.size() != 1 || other.boneBindings[0] != name)
            continue;
        uint64_t mask = 31;   // five bits a letter, the first one lowest
        while (mask < name) mask = (mask << 5) | 31;
        if ((mesh.meshToken & mask) != name) continue;
        bool inside = true;
        for (int k = 0; k < 3; ++k) inside = inside && other.minB[k] <= mesh.minB[k] && mesh.maxB[k] <= other.maxB[k];
        if (!inside) continue;
        if (parent && parent != name) return 0;
        parent = name;
    }
    return parent;
}

// GW2 bone-name -> token64 (reverse of engine sub_140E3B5E0, ModelBones.cpp).
// The engine tokenizes a bone name by 5-bit-packing its letters (a-z/A-Z -> 1..26,
// LSB-first, up to 12 chars) and, if the name ends in two decimal digits, storing
// that number in the top nibble (bits 60-63). The "bone:" display prefix is
// stripped first. Verified: matches every boneBindings entry on real models.
inline uint64_t tokenizeBoneName(const std::string& name) {
    const char* s = name.c_str();
    size_t n = name.size();
    // Strip the namespace prefix up to and including the LAST ':' and tokenize only
    // the leaf. GW2 bone names are namespaced ("bone:COG", "Rig1:bone:BCOG" for a
    // merged multi-rig model, "ignore:FK_LowTeeth"/"actionpoint:MountA" for facial /
    // helper bones); the engine keys on the leaf, and only the leaf is unique. A prior
    // "strip up to last 'bone:'" left non-"bone:" namespaces mis-tokenized: their long
    // prefixes overflowed the 12-char/60-bit pack and COLLIDED (e.g. "ignore:FK_LowTeeth"
    // aliased "ignore:FK_LowlidR"), so a mesh vertex bound to the jaw/teeth bone resolved
    // to the wrong bone and the mouth geometry skinned onto the body. Verified: fileId
    // 1762011 (springer) 88/101 -> 101/101 bindings resolve with 0 collisions; fileId
    // 904350 (Marjory & Kasmeer) 200/203 -> 203/203, 0 collisions. Unprefixed names
    // (rfind == npos) are unchanged.
    if (size_t p = name.rfind(':'); p != std::string::npos) { s += p + 1; n -= p + 1; }
    size_t end = n;
    uint64_t top = 0;
    if (n >= 2) {
        unsigned char last = (unsigned char)s[n - 1], sec = (unsigned char)s[n - 2];
        if (last >= '0' && last <= '9' && sec >= '0' && sec <= '9') {
            end = n - 2;
            top = ((uint64_t)last + 10ull * (uint64_t)sec) & 0xFull; // engine's v6<<60 keeps low nibble
        }
    }
    uint64_t tok = top << 60;
    int i = 0;
    for (size_t k = 0; k < end && i < 60; ++k, i += 5) {
        unsigned char c = (unsigned char)s[k];
        uint64_t val = (c >= 'a' && c <= 'z') ? (c - 96) : (c >= 'A' && c <= 'Z') ? (c - 64) : 0;
        tok |= val << i;
    }
    return tok;
}

/// @brief Inverse of ::tokenizeBoneName, for any token64 built the same way --
///        used on `ModelMeshDataV66.meshName` (see the Mesh::meshName doc
///        comment), which is the same field family (token64, alongside
///        `visBone` and `boneBindings[]`) and almost certainly the same
///        engine-wide name-packing scheme, not the unrelated base-23
///        ::decodeToken23 used for short shader-constant names.
///
/// Lossy in one respect the forward direction is too: a-z and A-Z pack to the
/// same 1..26 codes, so the original capitalization never round-trips and
/// this always returns lowercase. The two-digit numeric suffix (top nibble)
/// is lossier still -- `tokenizeBoneName` folds it through `(last + 10*sec) &
/// 0xF`, a many-to-one hash of the two ASCII digit bytes into 4 bits, which
/// has no unique inverse -- so it is not reconstructed here at all; a name
/// like "Wing01" decodes back as "wing" with the suffix silently dropped.
/// Empty for a zero token (GW2's own "unnamed" convention).
///
/// It also stops at the first 0 group, which the encoder writes for any
/// non-letter, so "mod2x" comes back as "mod". Texture roles, the sound and
/// effect exports and the glTF node names rely on that result; labels people
/// read use ::labelName64, which keeps the rest.
inline std::string detokenizeName64(uint64_t tok) {
    std::string out;
    for (int i = 0; i < 60; i += 5) {
        uint64_t val = (tok >> i) & 0x1Full;
        if (val == 0) break; // encoder never writes 0 for a real character; 0 = end of name
        if (val <= 26) out.push_back(static_cast<char>('a' + val - 1));
    }
    return out;
}

/// @brief A token64 as the engine prints it, for labels people read: the
///        whole name, where ::detokenizeName64 stops at the first 0 group.
///
/// Token_Decode64 (tools/gw2_ida_symbols.json, 0x140e46e50) maps 1..26 to
/// 'a'..'z' and 0 to a space, and prints the top nibble as two decimal digits.
/// The encoder writes 0 for any non-letter (::tokenizeBoneName), so a 0 group
/// marks a lost character ("mod2x" is stored as "mod", 0, "x") and the name
/// goes on after it. Here each 0 group is one space, trailing spaces (the
/// padding of a short name) are stripped, and a nonzero top nibble is
/// appended as "01".."15". Groups 27..31 never occur in the archive (GV2
/// census) and are skipped, as ::detokenizeName64 skips them. So
/// ::detokenizeName64's result is always this one's up to its first space,
/// without the digits.
///
///   0x1011854A26001D32 -> "rig  shield01"  (detokenizeName64: "rig")
///   0x0905032148E0C840 -> " brandedchar"   (detokenizeName64: "")
///
/// Display and the name guesses only. detokenizeName64 stays the key that
/// texture roles, the sound and effect exports and the exported glTF node
/// names compare and write (GV3 item 3): about 532k texture-slot comparisons
/// depend on its cut-off result ("diffuse", not "diffuse tex").
inline std::string labelName64(uint64_t tok) {
    std::string out;
    for (int i = 0; i < 60; i += 5) {
        const uint64_t val = (tok >> i) & 0x1Full;
        if (val == 0) out.push_back(' ');
        else if (val <= 26) out.push_back(static_cast<char>('a' + val - 1));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (const unsigned top = static_cast<unsigned>(tok >> 60)) {
        out.push_back(static_cast<char>('0' + top / 10));
        out.push_back(static_cast<char>('0' + top % 10));
    }
    return out;
}

/// @brief True when the name @p tok says "lod" (level of detail) and not "lodge", a house.
inline bool nameSaysLod(uint64_t tok) {
    const std::string name = tok ? labelName64(tok) : std::string();
    for (size_t at = name.find("lod"); at != std::string::npos; at = name.find("lod", at + 1))
        if (name.compare(at, 5, "lodge") != 0) return true;
    return false;
}

/// @brief True for the material files (AMAT) that nearly every marked far copy uses: 12 files,
///        99.6 % of the 7,502 marked meshes (all 201,165 models, 2026-12-29).
inline bool isFarCopyMaterial(uint32_t amatFile) {
    switch (amatFile) {
        case 27352: case 47469: case 57606: case 72532: case 72583: case 75035:
        case 79748: case 81779: case 415464: case 512093: case 512112: case 2597500: return true;
        default: return false;
    }
}

/// Mesh::flags bit 31: the file does not mark this far copy, ::markNamedFarCopies did. No marked
/// mesh of the game has the bit (2026-12-29). Same as extract/model_lod_view.h kMeshFlagLodByName.
inline constexpr uint32_t kFarCopyByName = 0x80000000u;

/// @brief Marks the far copies the file forgot to mark. Works on Mesh and GeosetRaw.
///
/// A mesh without a mark is a far copy when its name or its visibility bone says "lod", it uses a
/// far copy's material (::isFarCopyMaterial), and the model has another ordinary mesh: one
/// without a mark that is no such copy itself and has a material. That is 12 meshes in 8 models
/// (docs/research/gw2-model-lods.md, 2026-12-29); drawn as ordinary meshes they lay on top of the
/// model. Each gets flag 0x4, the plain far copy, plus ::kFarCopyByName; in a model whose own
/// far copies are all of the 0x1 kind it gets 0x1, so that they stay one level (2202263: two
/// squares that cross).
/// @param materials The model's materials: `index` is the slot, `materialFile` the AMAT file.
template <class M, class Mat>
void markNamedFarCopies(std::vector<M>& meshes, const std::vector<Mat>& materials) {
    constexpr uint32_t kMarked = 0x5;
    auto file = [&](const M& mesh) -> const uint32_t* {
        for (const Mat& m : materials)
            if (m.index == mesh.materialIndex) return &m.materialFile;
        return nullptr;
    };
    std::vector<size_t> copies;
    bool ordinary = false, flag4 = false, flag1 = false;
    for (size_t i = 0; i < meshes.size(); ++i) {
        const M& mesh = meshes[i];
        if (mesh.indices.empty()) continue;
        flag4 = flag4 || (mesh.flags & 0x4);
        flag1 = flag1 || (mesh.flags & kMarked) == 0x1;
        if (mesh.flags & kMarked) continue;
        const uint32_t* amat = file(mesh);
        if (!amat) continue;
        if ((nameSaysLod(mesh.meshToken) || nameSaysLod(mesh.visBone)) && isFarCopyMaterial(*amat)) copies.push_back(i);
        else ordinary = true;
    }
    if (!ordinary) return;
    for (size_t i : copies) meshes[i].flags |= kFarCopyByName | (flag1 && !flag4 ? 0x1u : 0x4u);
}

struct MatTexture {
    uint32_t fileId = 0;    // decoded texture reference
    uint64_t token = 0;     // sampler token (binds to the shader's AmatSamplerConstant)
    uint32_t flags = 0;     // textureFlags
    uint8_t  uvIndex = 0;   // uvPSInputIndex (which UV channel)
    uint8_t  uvAnimId = 0;  // uvAnimId: the clips' uvAnimData entry that moves this texture's UVs
    // blitId (token64 name, "propmata".."propmatf" on map props, 0 = not replaceable): a map placement's
    // blitTextures[] swaps this texture (2026-11-10, Comosus Isle's rock tops; see MapProp::blit)
    uint64_t blitId = 0;
};
/// A character's glow mask that names no file: the game puts the glow of the skin pattern there, and black without one.
inline bool is_empty_glow_mask(const MatTexture& t) { return t.fileId == 0 && detokenizeName64(t.blitId) == "glowmask"; }
struct MatConstant {
    uint32_t name = 0;      // token32 hash of the constant name
    float    value[4] = {0, 0, 0, 0};
};
// One `matConstLinks` entry (ModelMatConstLinkV*), as stored: the constant
// `constantToken` (a MatConstant name) is linked to `linkToken`, which names what
// drives it at runtime (map 506583's vortex links every constant it has).
struct MatConstLink {
    uint64_t linkToken = 0;
    uint32_t constantToken = 0;
};
// One `texTransforms` entry of a MODL material (ModelMaterialTexTransformV*),
// as stored; a field the version lacks stays 0 (V45-V62 have `random` where
// V63+ have `flags`, and V45-V63 have no scrollFreq..rotate). Static per-UV-set
// animation: docs/research/gw2-proofs-maps.md §3 has the game's formula.
struct MatTexTransform {
    uint32_t flags = 0;
    uint8_t  uvIndex = 0, columns = 0, rows = 0;
    uint16_t count = 0;
    float    fps = 0;
    float    scroll[2] = {0, 0}, scrollFreq[2] = {0, 0}, scale[2] = {0, 0}, scaleFreq[2] = {0, 0};
    float    rotate = 0, rotate2 = 0;  // the template names two fields `rotate`: first, second
};
struct Material {
    uint32_t index = 0;
    // The material's own token64 -- the key the engine matches against
    // AmatEffectV1::token to choose which shader in the AMAT draws this material
    // (sub_140BFAD20, passed as `materialToken64` from the draw object at +64).
    // Without it, effect selection has to guess from shader content.
    uint64_t token = 0;
    uint32_t materialId = 0;    // selects the built-in shader (0..57) or 58=custom
    uint32_t materialFile = 0;  // fileId of the material's .amat/GRMT file (0 if none)
    uint32_t materialFlags = 0;
    uint32_t sortOrder = 0;     // draw/render order
    uint32_t sortLayer = 0;     // transparent/sort hint
    std::vector<MatTexture> textures;
    std::vector<MatConstant> constants;
    std::vector<MatConstLink> constLinks;        // matConstLinks[], stored order
    std::vector<MatTexTransform> texTransforms;  // texTransforms[], stored order
    // convenience: just the fileIds, file order
    std::vector<uint32_t> textureFileIds() const {
        std::vector<uint32_t> v; for (auto& t : textures) v.push_back(t.fileId); return v;
    }
};

// --- skeleton (bind pose) ---
// One rig bone. Bind-pose joint origin in model space (worldPos) is what the
// viewer draws; localPos/localQuat/scaleShear + parent are kept so an animation
// system can later re-pose the hierarchy per frame.
struct Bone {
    std::string name;
    int32_t parent = -1;                                  // index into bones[]; <0 or out-of-range = root
    float localPos[3] = {0, 0, 0};                        // LocalTransform.Position
    float localQuat[4] = {0, 0, 0, 1};                    // LocalTransform.Orientation (x,y,z,w)
    float scaleShear[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};    // LocalTransform.ScaleShear (row-major 3x3)
    float invWorld[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; // InverseWorld4x4 (bind, model->bone), row-major
    float worldPos[3] = {0, 0, 0};                        // bind-pose joint origin in model space
    uint32_t flags = 0;                                   // skeletonData.boneFlags: 1 = turns to the camera about the up axis, 2 = faces it fully
    std::shared_ptr<const SpringBone> spring;             // how it swings (spring_bone.hpp); null = it does not
};
// Nearly half of the models have one root bone, "Invalid", whose LocalTransform is all zero while
// its InverseWorld is a plain shift. Used as it is, a zero scale folds the whole mesh into one
// point. Such a transform is "not set": the bone rests where InverseWorld puts it (worldPos).
inline void fillUnsetTransform(Bone& b) {
    for (float v : b.localQuat) if (v != 0) return;
    for (float v : b.scaleShear) if (v != 0) return;
    b.localQuat[3] = 1;
    b.scaleShear[0] = b.scaleShear[4] = b.scaleShear[8] = 1;
    if (b.parent < 0) for (int k = 0; k < 3; ++k) b.localPos[k] = b.worldPos[k];
}
struct Skeleton {
    bool present = false;
    int fileVersion = -1;             // ModelFileSkeletonV0/V1 chunk version (0 or 1)
    std::string skelDataType;         // resolved ModelSkeletonDataV* type key
    uint32_t externalRef = 0;         // fileId of a referenced external skeleton (0 = inline)
    std::vector<Bone> bones;
    std::vector<SpringBone> springOverrides;  // overrides.boneConstraints: this file's own say on the rig's springs
};
// Lets the overrides of the file with the meshes replace, add or (no active flag) take away springs of its rig.
inline void applySpringOverrides(Skeleton& rig, const std::vector<SpringBone>& overrides) {
    if (overrides.empty()) return;
    std::unordered_map<uint64_t, Bone*> byToken;
    for (Bone& b : rig.bones) byToken.try_emplace(tokenizeBoneName(b.name), &b);
    for (const SpringBone& s : overrides)
        if (const auto it = byToken.find(s.bone); it != byToken.end())
            it->second->spring = s.active() ? std::make_shared<const SpringBone>(s) : nullptr;
}

// --- embedded animation bank (MODL ANIM chunk) ---
// The actual keyframe curves are Granny-compressed (not decoded here); we expose
// the chunk version and the per-clip token so a UI can list/select clips and a
// future decoder can fill in the curves.
struct AnimClip {
    uint64_t token = 0;               // token64 name hash of the clip
    float moveSpeed = 0;              // ModelAnimationData.moveSpeed (if present)
    // Raw serialized Granny animation blob (self-relative pointers unresolved)
    // + the pointer-fixup table. Decoded lazily by the granny reader.
    std::vector<uint8_t> rawGranny;
    std::vector<uint32_t> fixups;     // byte offsets into rawGranny holding pointers
    size_t grannyFileOffset = 0;      // absolute offset of rawGranny[0] within the packfile
    int ptrSize = 4;                  // blob pointer width (4=32-bit packfile, 8=64-bit)
    uint32_t bankFileId = 0;          // 0 = this file's own bank; else the imported file it came from
    // ModelAnimationData.animLod (ModelAnimationLodV25): `fileFull` names an
    // animation-only file holding the full-quality clip, streamed in by the
    // client. Imported banks keep no inline `data` at all, only this, so their
    // clips are empty until resolveAnimImports loads the file. `lodOnly`: the
    // blob above is animLod.data (the reduced clip) standing in until then.
    uint32_t lodFileId = 0;
    bool lodOnly = false;
    // ModelAnimationData.visTrackData: per bone, the clip times (seconds) its
    // visibility toggles at. GW2 switches a bone's particle clouds with it
    // (GrCloud: an emitter spawns while its bone is visible; a burst emitter
    // fires on each hidden -> visible change). castlemist's reading of the keys,
    // from the data (an "on" clip keys nothing, an "off" clip keys 0 alone):
    // visible at the start, each key toggles.
    struct VisTrack { uint64_t bone = 0; std::vector<float> keys; };
    std::vector<VisTrack> visTracks;
    // The clip's property `aimikpreset`: the aim setting (token64) the client turns the spine
    // and head with while it plays; 0 when it asks for none (docs/research/gw2-aim-ik.md).
    uint64_t aimPreset = 0;
    // Its property `ikenabled`: the rig's leg chains reach for the ground while it plays (1) or not (0);
    // -1: it does not say.
    int legChains = -1;
    // ModelAnimationData.matConstAnim (ModelMatConstAnimV25), as stored: the
    // material constant `constToken` of material `materialId` follows the granny
    // vector track (trackGroupIndex, vectorTrackIndex) of this clip; initialValue
    // is its value before the clip runs.
    struct MatConstAnim {
        uint32_t materialId = 0, constToken = 0, trackGroup = 0, vectorTrack = 0;
        float initial[4] = {0, 0, 0, 0};
    };
    std::vector<MatConstAnim> matConstAnims;
    // ModelAnimationData cloudAnim / lightAnimData / streakAnim (per anchor) / lightningAnim /
    // windAnimData: each ModelTrackTypeData follows the granny vector track (trackGroup,
    // vectorTrack) from `initial`; `type` is as stored (what it drives: research note).
    struct EffectTrack {
        uint8_t target = 0;   // 0 cloud, 1 light, 2 streak anchor, 3 lightning, 4 wind
        uint64_t bone = 0;    // the anim entry's bone (the anchor's, for streaks)
        uint8_t type = 0;
        uint32_t trackGroup = 0, vectorTrack = 0;
        float initial[4] = {0, 0, 0, 0};
    };
    std::vector<EffectTrack> effectTracks;
    // ModelAnimationData.uvAnimData, as stored: each uvTransformData of entry
    // `uvAnimId` (the MatTexture::uvAnimId of the textures it moves) follows the
    // granny vector track (trackGroupIndex, vectorTrackIndex), initialValue before
    // the clip runs. `type` 4 is a V translation by initial[0] (castlemist's
    // reading: haunted door 499261's vines, on the texture's bottom half, show at
    // -0.5 in Open / Close and hide at 0 in zeropose; UNPROVEN for other types).
    struct UvAnim {
        uint32_t uvAnimId = 0, type = 0, trackGroup = 0, vectorTrack = 0;
        float initial[4] = {0, 0, 0, 0};
    };
    std::vector<UvAnim> uvAnims;
    // ModelAnimationData.morphTrackGroups: the track groups of the granny blob whose vector tracks
    // are weights of the mesh's blend shapes, each named after its shape.
    std::vector<uint16_t> morphGroups;
    // ModelAnimationData.bcAnim: what the clip does to the rig's spring bones while it plays. `value` is a
    // SpringValue; it follows the granny vector track (trackGroup, vectorTrack), or stays at `initial`.
    struct SpringTrack {
        uint64_t bone = 0;
        uint8_t value = 0;
        uint32_t trackGroup = 0, vectorTrack = 0;
        float initial = 0;
    };
    std::vector<SpringTrack> springTracks;
    // Of triggerTokens/triggerTimes the moments a hand or a foot leaves something behind (readMarks).
    struct Mark {
        uint64_t token = 0;
        float at = 0;                 // part of the clip, 0..1
    };
    std::vector<Mark> marks;
};

// One entry of ModelFileAnimationBank.imports -- the geometry<->animation link.
// A character/weapon MODL ships GEOM plus at most a couple of local clips and
// names the animation-only .modl files holding the rest of its locomotion here.
// That is why some MODLs are "geometry only" and others "animation only": same
// container, different chunks, joined by this array.
//
// Engine side (Gw2-64.exe): Model_CreateAnimationBanksFromImports @0x140CDB750
// walks it and calls Model_AddAnimationBank @0x140CDA760 per entry, which loads
// `filename` as another ModelFile and chains it onto the model's
// m_animationBanks list. Clip lookup then walks that chain, root bank first
// (ModelAnimBank_FindAnimation @0x140D327A0).
struct AnimImportSequence {
    uint64_t token = 0;   // token64 clip name the import declares
    float duration = 0;   // seconds; 0 on <=V24, whose imports list bare tokens
};
struct AnimImport {
    uint32_t fileId = 0;                        // MODL fileId of the animation-only file
    std::vector<AnimImportSequence> sequences;  // clips it is declared to provide
};

struct AnimInfo {
    bool present = false;
    uint16_t chunkVersion = 0;        // ANIM chunk version (selects the format variant)
    std::string typeKey;              // resolved ModelFileAnimation*/Bank* type key
    // Clips readable from this file alone. resolveAnimImports() appends the
    // imported banks' clips here, each tagged with its AnimClip::bankFileId.
    std::vector<AnimClip> clips;
    std::vector<AnimImport> imports;  // external banks, unresolved (fileId only)
    uint32_t modelReference = 0;      // BankV19..V21 only: the model this anim file animates
};

// --- particle / effect system (MODL cloudData + lightData) ---
// GW2 bakes runtime visual effects into the model file: particle clouds
// (fire/spark/smoke/infusion shimmer), effect lights (glow), streaks and
// lightning. These run on their own timers, so they animate even on an idle,
// un-posed model. Parsed straight from ModelFileData.cloudData/lightData.
//
// KEY (reverse-engineered from GrCloud.cpp, sub_140ACA4B0 / sub_140AC5A40):
//  * every emitter float2 is a {base, span} range, sampled as base + rand01()*span
//    (engine helper sub_140E12DE0: r.x + rand()*r.y), NOT {min,max}.
//  * velocity[4]/acceleration[4] = (dirX, dirY, dirZ, magnitude) each {base,span};
//    direction is normalized then scaled by magnitude.
//  * colorBegin/colorEnd = {min RGBA, max RGBA} (GrCloud.cpp loads them as base = min, span = max - min);
//    the single-colour layout (V<=66) is min = max.
//  * spawnShape: 0 cylinder, 1 disc, 2 line, 3 box, 4/5 mesh-surface, 6 point.
struct ParticleFlipbook {
    bool present = false;
    uint8_t columns = 1, count = 1, rows = 1, start = 0;
    float fps = 0;
};
struct ParticleEmitter {
    // spawning
    float spawnPeriod = 0, spawnProbability = 1;
    float spawnGroupSize[2] = {1, 0};   // {base, span}
    float spawnRadius[2] = {0, 0};
    uint8_t spawnShape = 6;
    float lifetime[2] = {1, 0};
    // motion (each row = {base, span})
    float velocity[4][2] = {};          // dirX, dirY, dirZ, speed
    float acceleration[4][2] = {};      // dirX, dirY, dirZ, magnitude
    float drag = 0;
    // color
    float colorBegin[2][4] = {};        // {min rgba, max rgba}; min = max on the old float4 layout
    float colorEnd[2][4] = {};
    float colorPeriod = 0;              // in life fractions (0x140ad3a30: colour ping-pongs every period)
    float colorFalloff[2] = {0, 0};
    float offset = 0;                   // sprite moved along the camera ray, world units (0x140ad11b0)
    // wind: sand/dust/leaves blown by the environment wind. windInfluence (byte)
    // scales how strongly the global wind pushes the particle. With emitterFlags 0x2
    // (wind) or 0x4 (the emitter's own speed) the spawn rate goes from spawnWindEmit[0]
    // at spawnWindSpeed[0] to spawnWindEmit[1] at spawnWindSpeed[1] (0x140ac9f10).
    float spawnWindEmit[2] = {0, 0}, spawnWindSpeed[2] = {0, 0};
    uint8_t windInfluence = 0;
    // lifetime curves: keys (t in [0,1], value); empty -> use preset / linear
    std::vector<std::pair<float, float>> opacityCurve;
    std::vector<std::pair<float, float>> scaleCurve;
    uint32_t opacityCurvePreset = 0, scaleCurvePreset = 0;
    uint32_t emitterFlags = 0, flags = 0;
    uint64_t bone = 0;                   // attachment bone (token64), 0 = model origin
    float transform[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0}; // ModelMatrix43 (3 rows of float4)
    bool hasTransform = false;
    // plane (billboard) emitter
    bool hasPlane = false;
    uint8_t alignmentType = 0;
    float alignmentDir[3] = {0, 0, 1};
    float rotationInitial[2] = {0, 0}, rotationChange[2] = {0, 0}, rotationDrag = 0;
    float scaleInitial[2][2] = {{1,0},{1,0}}; // 2 axes, each {base, span}
    float scaleChange[2][2] = {};
    float texCoordRect[4] = {0, 0, 1, 1};
    ParticleFlipbook flipbook;
    // mesh emitter
    bool hasMesh = false;
    uint32_t meshFileId = 0;
    // V70 fields, as stored ({min, max} pairs); hasV70Extras = the version has them
    float accelerationDistRange[2] = {0, 0}, accelerationDistSpeed[2] = {0, 0};
    float velocityDistRange[2] = {0, 0}, velocityDistSpeed[2] = {0, 0};
    float velocityInherit[2] = {0, 0};
    uint32_t affinity = 0;
    bool hasV70Extras = false;
    // MeshEmitterSettingsV*, whole; present = the pointer is set (hasMesh / meshFileId mirror it)
    struct MeshEmitter {
        bool present = false;
        uint32_t fileId = 0, alignment = 0;
        float bankThreshold = 0, bankScale = 0, obstacleRadius = 0;
        float rotation[3][2] = {}, rotationDrag[3] = {}, scaleChange[3][2] = {}, scaleInitial[3][2] = {}, spin[3][2] = {};
    } mesh;
};
struct ParticleCloud {
    uint32_t materialIndex = 0, flags = 0, fvf = 0;
    uint64_t bone = 0;
    float acceleration[3] = {0, 0, 0};  // external/gravity accel on the whole cloud
    float velocity[3] = {0, 0, 0};
    float drag = 0;
    std::vector<uint32_t> emitterIndices; // -> indices into CloudSystem.emitters
    std::vector<uint32_t> obstacleIndices; // -> indices into CloudSystem.obstacles
};
// MODL streakData (ModelStreakDataV*): a streak is a ribbon through its anchors.
struct StreakAnchor {
    uint64_t bone = 0;
    uint32_t colorStart = 0, colorEnd = 0;   // packed colours, as stored
    float falloff = 0, lifetime = 0, texV = 0;
    uint32_t flags = 0;
};
struct Streak {
    uint64_t bone = 0;
    float acceleration[3] = {0, 0, 0}, velocity[3] = {0, 0, 0};
    std::vector<uint32_t> anchorIndices;     // -> CloudSystem.streakAnchors
    uint32_t flags = 0, materialIndex = 0;
    float jitter = 0, noise = 0, spawnDist = 0, texScale = 0, wind = 0;
};
// ModelFileData.obstacles (ModelObstacleDataV*): shapes particles collide with.
struct Obstacle {
    uint64_t bone = 0;
    uint32_t affinity = 0, flags = 0;
    uint8_t type = 0, response = 0;
    float dragCoef = 0, gravityCoef = 0, length = 0, width = 0, height = 0, radius = 0;
    float transform[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
    bool hasTransform = false;
};
// ModelFileData.windData.effectWind (ModelEffectWindV*).
struct EffectWind {
    uint64_t bone = 0;
    float farDistance = 0, intensity = 0, nearDistance = 0;
};
struct EffectLight {
    uint64_t bone = 0;
    float color[3] = {1, 1, 1};         // 0..1
    float intensity = 1, nearDistance = 0, farDistance = 1;
};
// MODL lightningData (ModelLightningDataV*): a system draws its bolts with one
// material; a bolt runs along a tree of nodes, each node at a bone.
struct LightningNode {
    uint64_t bone = 0;
    std::vector<uint16_t> children;     // -> indices into CloudSystem.lightningNodes
    uint32_t flags = 0;
    uint8_t shape = 0;
    float radius[2] = {0, 0};           // {min, max}
    float probability = 100;            // percent
    float updatePos = 0;                // 1: the point goes with its bone, 0: it stays where it struck
};
struct LightningBolt {
    uint64_t bone = 0;
    std::vector<uint16_t> nodes;        // -> CloudSystem.lightningNodes; nodes[0] is the root
    uint32_t colorBegin[3] = {0, 0, 0}, colorEnd[3] = {0, 0, 0};   // packed colours, as stored
    uint32_t flags = 0;
    float lifetime[2] = {0, 0}, opacity[2] = {1, 1};
    float texOffset = 0, texRange[2] = {0, 1}, texScale = 0, texSpeed = 0;
    float thicknessRange[2] = {0, 0}, variance = 0, noise = 0;
    uint16_t numSegments = 0;
    uint8_t type = 0;
    float colorPeriod = 0, colorFalloff[2] = {0, 0};
    float fps = 0, frequency = 0, probability = 0;   // new shapes a second, strikes a second, percent
    uint32_t groupMin = 0, groupMax = 0;             // bolts a strike
    uint8_t opacityPreset = 0, thicknessPreset = 0, variancePreset = 0;
    ParticleFlipbook flipbook;
};
struct LightningSystem {
    uint64_t bone = 0;
    std::vector<uint16_t> bolts;        // -> CloudSystem.lightningBolts
    uint32_t flags = 0, materialIndex = 0;
};
struct CloudSystem {
    std::vector<ParticleCloud> clouds;
    std::vector<ParticleEmitter> emitters;
    std::vector<EffectLight> lights;
    std::vector<LightningSystem> lightningSystems;
    std::vector<LightningBolt> lightningBolts;
    std::vector<LightningNode> lightningNodes;
    std::vector<Streak> streaks;
    std::vector<StreakAnchor> streakAnchors;
    std::vector<Obstacle> obstacles;
    std::vector<EffectWind> winds;
    bool present() const {
        return !clouds.empty() || !lights.empty() || !lightningSystems.empty() || !streaks.empty();
    }
};

// One authored cloth simulation piece (ModelFileData.clothData[i]). GW2 cloth is
// a self-contained low-res proxy: it carries its OWN vertex mesh (positions +
// tangent frame), triangle indices, and distance constraints. `lockCount` verts
// at the FRONT are skeleton-driven anchors (the runtime treats the front prefix
// as locked); the rest are simulated. `materialIndex` binds the piece to the
// render submesh(es) it deforms (via barycentric/binding at draw time).
struct ClothEdge {
    uint16_t a = 0, b = 0;
    uint16_t relationship = 0;   // 0/1 = distance edge, 2 = weld (GR_..RELATIONSHIP_WELD)
    float    restLength = 0.0f;  // decoded from the half-float `distance`
};
struct ClothPiece {
    uint32_t materialIndex = 0;
    uint32_t lockCount = 0;
    float drag = 0, gravity = 0, wind = 0, weight = 1, rigidness = 0, translateWeight = 0;
    std::vector<Vertex>   verts;    // the cloth's own proxy mesh (locked verts first)
    std::vector<uint32_t> indices;  // proxy triangle list
    std::vector<ClothEdge> edges;   // lod0Constraints
    // The file's own skin weights (ModelClothData.groups: one ModelClothMeshGroup per vertex, each a
    // list of {bone token64, weight byte}). hasWeights: every vertex had a group and verts[i].boneIdx /
    // boneWt hold its four heaviest bones, boneIdx indexing boneBindings exactly as on a Mesh.
    // docs/research/gw2-cloth-weights.md. Reading them follows upstream castlemist 92f9ed7
    // (Ridwan Hidayatullah, MIT).
    bool hasWeights = false;
    std::vector<uint64_t> boneBindings;
    std::vector<int> boneBindingSkelIndex; // boneBindings[k] -> skeleton bone index (-1 = unresolved)
    // Census facts, as stored: groups in the file, the most bones on one vertex (before the cut to
    // four), vertices whose weight bytes do not add up to 255, and vertices with no bone at all.
    uint32_t groupCount = 0, maxInfluences = 0, offSumVerts = 0, unweightedVerts = 0;
    uint32_t groupBindingCount = 0;        // ModelClothData.groupBindings (V60+), not used for skinning
    uint32_t weightedVerts = 0;            // verts[0 .. weightedVerts) have a group; the rest copy the nearest of those
    uint32_t fvf = 0;                      // its vertex format, as Mesh::fvf
    bool hasColor = false;                 // Mesh::hasColor
    uint64_t visBone = 0;                  // as Mesh::visBone: the bone whose clip keys show and hide the piece
    uint32_t barycentricCoordCount = 0, barycentricCount = 0, lod1VertexCount = 0;   // barycentricCoords, barycentricIndices
};

struct Model {
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<uint64_t> permutations;    // MODL permutations[].token, stored order: each one a set of materials
    uint64_t permutation = 0;              // the one `materials` is of, when one was asked for by name; else 0 (the first)
    Skeleton skeleton;
    AnimInfo anim;
    CloudSystem effects;
    std::vector<ClothPiece> clothPieces;   // ModelFileData.clothData
    uint16_t modlVersion = 0;              // the MODL chunk's version, set by parseCloth
    std::vector<BoneOffset> boneOffsets;   // ModelFileData.boneOffsetData (V49+): sockets this armor pushes out
    float gearSize = 1.0f;                 // gearSizeOfBody(): of a skeleton file
    // ModelFileData.lodOverride (V16+, float[2]) as stored: the LOD0->LOD1 and
    // LOD1->LOD2 switch distances in model units (docs/research/gw2-model-lods.md).
    // 0 where the version has no field; the client then uses 3500 / 7500.
    float lodOverride[2] = {0, 0};
    bool hasLodOverride = false;           // the field exists in this version
    // ModelFileData.soundScript: the AMSP sound script (fileId) the model's clips trigger
    // sounds from (Extractor::parseSoundScript; 2026-10-25). 0 = none.
    uint32_t soundScript = 0;
};

// --- AMSP sound scripts (ScriptFileData; 2026-10-25) ---
// What a model's soundScript holds, as stored. Names (sounds, trigger keys, cues, categories)
// are token64 values in the bone-name packing (tokenizeBoneName); a trigger key whose token is
// a clip's token plays its markers' cues (metaSound names) at their times into that clip.
/// RangeData: `max:float, min:float, min:byte`. The template names the byte `min` a second
/// time; ArenaNet's audio tool labels it "Bias" (a dropdown beside every Min / Max pair).
/// Real files hold 0..4 there: even, mostly low, near the middle, mostly high, near both ends.
struct SoundRange { float min = 0, max = 0; uint8_t bias = 0; };
/// EnvelopeData: straight lines through (inputOffset + inputScale * point.first, outputOffset +
/// outputScale * point.second); before the first and after the last point their value is held.
struct SoundEnvelope {
    uint8_t inputType = 0;
    float inputScale = 1, inputOffset = 0, outputScale = 1, outputOffset = 0;
    std::vector<std::pair<float, float>> points;
    /// The named value that drives the envelope (token64: "timeofday", "smoothspeed" ...); 0 = none.
    uint64_t inputParameter = 0;
    /// Script properties that replace the four scale / offset numbers (token64); 0 = none.
    uint64_t inputOffsetProperty = 0, inputScaleProperty = 0, outputOffsetProperty = 0, outputScaleProperty = 0;
    /// Before AMSP version 30 the struct held only `offsetType` and `offsetParameter`; they are
    /// read into inputType / inputParameter and this is set. That the old pair means the same
    /// as the new one is a GUESS.
    bool legacy = false;
};
struct SoundParam {                          // DynamicParamData: type 0 value, 1 random, 2 envelope
    float value = 0;
    uint8_t type = 0;
    float randomMin = 0, randomMax = 0;      // RandomParamData.value (type 1)
    bool hasEnvelope = false;
    SoundEnvelope envelope;                  // type 2
    bool hasRandom = false;                  // randomParamData is set
    SoundRange randomValue;                  // RandomParamData.value, with its bias (min / max as randomMin / randomMax)
    SoundRange randomTime;                   // RandomParamData.time: the tool's "Time Min / Max": seconds until a new value is drawn (docs/research/gw2-proofs-sound.md)
};
/// The curves of AttenuationData, in the order of the tool's "Override ..." rows.
enum SoundCurve { kCurveLowPass, kCurveHighPass, kCurvePan3D, kCurveReverb, kCurveSpread3D, kCurveVolumeA, kCurveVolumeB, kCurveLfe, kSoundCurveCount };
inline const char* soundCurveField(int c) {
    static const char* const n[kSoundCurveCount] = {"lowPass", "highPass", "pan3D", "reverb", "spread3D", "volumeA", "volumeB", "lfe"};
    return c >= 0 && c < kSoundCurveCount ? n[c] : "";
}
struct SoundAttenuation {                    // AttenuationData (MetaSoundData.attenuation ->)
    bool hasDoppler = false;                 // version 14+
    float doppler = 0;
    bool has[kSoundCurveCount] = {};         // the file's version has this curve
    SoundParam curve[kSoundCurveCount];
    bool hasCone = false;                    // versions before 14
    float coneInsideAngle = 0, coneOutsideAngle = 0, coneOutsideVolume = 0;
};
struct SoundFile {
    uint32_t fileId = 0; float weight = 1, volume = 1; uint64_t language = 0, condition = 0;
    uint8_t audioType = 0, noteBase = 0, noteMin = 0, noteMax = 0;
};
struct MetaSound {                           // MetaSoundData
    uint64_t name = 0, category = 0;
    std::vector<SoundFile> files;
    SoundParam volume, pitch;
    bool hasAttenuation = false;
    SoundParam attenuationVolume;            // attenuation->volumeA: the distance falloff
    float fadeIn = 0, fadeOut = 0;
    float playLength[2] = {0, 0}, replayDelay[2] = {0, 0}, initialDelay[2] = {0, 0};   // {min, max}
    uint32_t loopCount = 1, flags = 0;
    uint8_t loopMode = 0, playbackMode = 0, fileIterateMode = 0;
    // --- 2026-12-22: the rest of the struct, as stored. A field the file's version
    // does not have keeps its default; the has* flags say which groups the version carries.
    uint8_t playLengthBias = 0, replayDelayBias = 0, initialDelayBias = 0;
    bool hasOffsetBone = false;              // version 7+
    uint64_t offsetBone = 0;                 // token64 of a skeleton name, lower case ("mouth"); 0 = none
    uint8_t positionMode = 0;
    float positionOffset[3] = {0, 0, 0};
    SoundRange positionOffsetAngle, positionRange;
    bool hasChannelLimit = false;            // version 17+: channelMax and the two channel fades
    uint32_t channelMax = 0;
    float channelFadeIn = 0, channelFadeOut = 0;
    uint8_t channelMode = 0, channelPriority = 0, musicPriority = 0, repeatTimeFrom = 0;
    SoundRange startTimeOffset;
    // How often the sound plays again by itself: how many times, and the seconds between plays.
    SoundRange repeatCount, repeatTime;
    bool hasReplayDelay = false;             // version 28+
    uint64_t endCue = 0, playlistId = 0;
    float endCueOffset = 0, modelScaleSizeFactor = 0;
    SoundParam pan, depth, pitchMS, volumeMS;
    uint32_t dspCount = 0;
    SoundAttenuation attenuationData;        // every curve; valid when hasAttenuation
};
struct SoundMarker { uint64_t cue = 0; float time = 0; uint8_t type = 0; uint64_t end = 0; };   // end: TriggerMarkerData.end
struct SoundTrigger { uint64_t name = 0; std::vector<SoundMarker> markers; };
struct SoundScript {
    bool present = false;
    float volume = 1;                        // ScriptFileData.volume
    std::vector<MetaSound> sounds;
    std::vector<SoundTrigger> triggers;
    std::vector<uint64_t> handlers;          // handler names (bytecode not decoded)
    // Root tokens: the echo of the audio settings the script turns on while it plays, and a snapshot of theirs; 0 = none.
    uint64_t reverbOverride = 0, snapshot = 0;
    /// Its places on a map share one voice that slides along between the two nearest (root flag 0x20 with interpolation 2),
    /// of those nearer to the listener than this many metres (radialLimit); 0 = each place has its own.
    float joinMetres = 0;
};

// --- AMAT (bgfx shader package) extraction ---
struct AmatSamplerBind {
    uint64_t token = 0;
    uint32_t stateIndex = 0;   // -> AmatTree::samplerStates[] (bgfx sampler flags)
    /// @brief Which material texture to bind.
    ///
    /// `0xFFFFFFFF` is meaningful, not "absent": the engine's uniform-count
    /// assert (BgfxShader.cpp:336) subtracts exactly these, because a sampler
    /// with textureIndex -1 consumes no bgfx uniform. Getting that wrong
    /// shifts every later sampler binding by one.
    uint32_t textureIndex = 0;
    uint32_t textureSlot = 0;  // -> sampler register (t#/s#)
};
struct AmatShader {
    bool isPixel = false;
    AmatShaderStage stage = AmatShaderStage::Unknown;
    std::vector<uint8_t> dxbc;  // bgfx VSH/FSH blob (contains DXBC)
    std::vector<AmatSamplerBind> samplers;
    // Ordered list of material-constant name tokens (AmatShaderConstant.token,
    // token32). Same order as the shader's material-constant uniforms in the bgfx
    // uniform table, so index i pairs constantTokens[i] <-> the i-th non-global
    // uniform. A MODL MatConstant whose token matches one of these binds its value
    // to that uniform (no name-hash needed: token-to-token match).
    std::vector<uint32_t> constantTokens;

    // ---- role classification (filled by classifyShader) --------------------
    // An AMAT holds every shader the engine may bind for this material across the
    // whole frame, not just the one that paints it: the deferred NORMAL PREPASS
    // (frame pass 1), depth-only and depth-peel passes, and the real COLOUR pass
    // (frame pass 4). Only the colour pass may be used to draw the model; picking
    // a prepass renders the world-space normal as RGB, which is the flat
    // green/yellow/blue "normal map" look. See classifyShader for how each is told
    // apart.
    bool writesNormalEncode = false; // outputs normal*0.5+0.5 -> G-buffer prepass, NOT a colour pass
    bool hasShLighting = false;      // uniform table carries the SH sun/ambient rig -> real lit material
    bool samplesSlot0 = false;       // binds a material texture at t0 (depth-only passes do not)
    bool usesBones = false;          // vertex shader reads the `grbones` matrix palette (GPU skinning)
    bool hasDiscard = false;         // contains a `discard` (alpha cutout / stipple fade)
    bool hasTextureDiscard = false;  // a `discard` after a material texture sample (cutout, not the stipple)
    // The pixel shader's SV_TARGET alpha is a CONSTANT -- `mov o0.w, cb0[k].x` (the
    // engine's StencilId / submodel id) or a literal -- rather than a computed
    // opacity. Such a shader must never be blended by a SRC_ALPHA-family factor: the
    // id is not coverage, so the whole surface would come out uniformly see-through.
    // See dxbcAlphaIsConstant.
    bool alphaIsConstant = false;
    // That constant is a real opacity: a literal below 1 (0 = the material only adds light) or one of
    // the material's own values (`opacity`, ModelColor.w), not the StencilId. Such a shader blends as stored.
    bool constantAlphaFades = false;
};
struct AmatSet {
    int vsIndex = -1, psIndex = -1;      // best OPAQUE colour effect
    uint64_t renderState = 0;            // bgfx 64-bit state word of the picked opaque effect
    uint32_t passFlags = 0;              // shaderPassFlags of the picked opaque effect
    // best BLENDED colour effect, if the AMAT defines one whose renderState carries
    // real blend bits (see isBlendState).
    bool hasTrans = false;
    int transVsIndex = -1, transPsIndex = -1;
    uint64_t transRenderState = 0;
    uint32_t transPassFlags = 0;         // shaderPassFlags of the picked blended effect
    /// The same effects' GPU-skinned vertex shader: the variant whose id is 1
    /// (kVsSkinned, the one BgfxDraw_MeshDrawLoop @ 0x140AB2CA0 asks for when a
    /// mesh carries weights and indices) when its shader reads `grbones`; -1
    /// when the effect offers none (the client then draws variant 0, unskinned,
    /// BgfxShader_FindVsVariant's fallback).
    int skinVsIndex = -1, transSkinVsIndex = -1;
    /// The effect for the normal pass (kAmatNormalEffectToken) at the picked quality: its shaders write the direction
    /// and, in alpha, the gloss. -1: the AMAT has none.
    int normalVsIndex = -1, normalPsIndex = -1, normalSkinVsIndex = -1;
    uint32_t normalPassFlags = 0;
    std::vector<AmatShader> shaders;     // full shader list
    std::vector<uint32_t> samplerStates; ///< the shared sampler states a shader's samplers name (bgfx sampler flags)
    // Does this material's own deferred NORMAL PREPASS cut geometry away? True only
    // when the AMAT actually ships a prepass shader containing a `discard`. This is
    // the authority on whether a reconstructed prepass should alpha-test: guessing it
    // from the albedo's alpha histogram misfires on the many materials that store a
    // GLOSS map in alpha, and punching those full of holes corrupts the light buffer.
    bool prepassCutout = false;
    /// A normal-prepass shader discards based on a material texture (dxbcHasTextureDiscard):
    /// a real cutout; prepassCutout is also true for the stipple fade every world prepass has.
    bool prepassTextureCutout = false;
    bool hasPrepass = false;             // a normal-prepass shader was found at all
    /// @brief The effect was chosen by the engine's token rule, not by heuristic.
    ///
    /// False means this AMAT offered no effect matching the material's token, the
    /// remap chain, or the default -- so the content heuristic picked instead.
    /// Tracking it is what makes "how often are we still guessing?" measurable.
    bool tokenMatched = false;
    /// @name Structure counts (for surveying the archive, not for rendering)
    /// @{
    uint32_t techniqueCount = 0;  ///< quality levels present
    uint32_t maxPassCount = 0;    ///< largest `passes[]` across techniques
    uint32_t effectCount = 0;     ///< total effects across every technique/pass
    int selectedQuality = -1;     ///< ::amatQualityRank of the tier selection used
    /// @}
    /// It has effects and every one has the colour write off: the game paints nothing with it (AMAT 1465535, 53360).
    bool paintsNothing = false;
    std::string error;
};

// --- AMAT, whole tree ------------------------------------------------------
//
// `AmatSet` above is a *decision*: it walks the tree and hands back one
// vs/ps pair chosen by content heuristics. That is the right shape for the
// reconstruction renderer, which has no material token to work with.
//
// `AmatTree` is the tree itself, unflattened, so a renderer that DOES have the
// MODL material's token can run the engine's own selection over it -- technique
// by quality, effect by token64 with the remap chain, vertex shader by the
// mesh-derived variant id. See docs/research/gw2-amat-draw-state.md and
// tools/viewer/gw2bgfx.
//
// Field names and nesting are the packfile schema's; the layouts were
// cross-checked against the runtime structs the client indexes (AmatEffectV1 is
// 36 bytes: 8+8+4+4+12).

/// @brief `AmatVertexShaderVariantV1`. `variant` is the small integer 0..4 the
///        draw loop derives from mesh flags, NOT a Token.
struct AmatVsVariantRaw {
    uint32_t variant = 0;
    uint32_t vertexShaderIndex = 0;
};

/// @brief `AmatEffectV1`.
struct AmatEffectRaw {
    uint64_t token = 0;            ///< The engine's selection key.
    uint64_t renderState = 0;      ///< PARTIAL bgfx state: blend + ALPHA_REF only.
    uint32_t shaderPassFlags = 0;  ///< Write-mask / depth / cull bits.
    uint32_t pixelShaderIndex = 0;
    std::vector<AmatVsVariantRaw> vertexShaderVariants;
};

/// @brief `AmatPassV1`.
struct AmatPassRaw { std::vector<AmatEffectRaw> effects; };

/// @brief `AmatTechniqueV1` -- a quality level, not a frame pass.
struct AmatTechniqueRaw {
    uint32_t quality = 0;          ///< token32 decoding to ultra/high/medium/low
    std::vector<AmatPassRaw> passes;
};

/// @brief `AmatShaderBinaryV1`.
struct AmatShaderBinaryRaw {
    std::vector<uint8_t> data;              ///< bgfx blob: 'VSH'/'FSH' + 0x0b, then DXBC
    std::vector<uint32_t> constants;        ///< one token32 per non-sampler uniform
    std::vector<AmatSamplerBind> samplers;  ///< one per sampler uniform
};

/// @brief `AmatShaderV1`.
///
/// The second binary is `osxShader` (Metal), not a shading-model variant; the
/// client selects it on a platform flag that is clear on the D3D11 backend.
struct AmatShaderRaw {
    bool isPixelShader = false;
    uint32_t isPixelShaderRaw = 0;   ///< the dword as stored (the material viewer reports it)
    AmatShaderBinaryRaw dx11Shader;
    AmatShaderBinaryRaw osxShader;
};

/// @brief `AmatMaterialV1` -- the AMAT's whole BGFX chunk.
struct AmatTree {
    std::vector<AmatShaderRaw> shaders;
    std::vector<uint32_t> samplerStates;   ///< AmatSamplerStateV1::state, bgfx sampler flags
    std::vector<AmatTechniqueRaw> techniques;
    std::string error;
    bool ok() const { return error.empty() && !shaders.empty(); }
};

/// @brief An AMAT's other chunks, as stored: the material header (`GRMT`,
///        AmatGrV*), the tool parameters (`TOOL`, AmatToolParamsV*) and every
///        chunk's fourcc and version. Read by template field name, so a field
///        an older version lacks stays zero. The material viewer shows these
///        beside ::AmatTree (castlemist/extract/material_view.h).
struct AmatHeader {
    struct Chunk { std::string fourcc; uint16_t version = 0; uint32_t size = 0; };
    std::vector<Chunk> chunks;
    bool hasGrmt = false;
    uint8_t texArrayRange = 0, texCount = 0, sortOrder = 0, sortTri = 0, procAnim = 0;
    uint32_t debugFlags = 0, flags = 0;
    std::vector<uint64_t> texTokens;     ///< GRMT texTokens: one token64 per texture slot
    bool hasTool = false;
    std::string toolDescription;
    uint32_t toolFlags = 0;
    uint8_t texCoordCount = 0, texTransformCount = 0;
    struct ToolTexture { std::string name, defaultFile; uint32_t flags = 0; };
    std::vector<ToolTexture> toolTextures;
    struct ToolConstant {
        uint32_t token = 0;
        std::string displayName;
        float defaultValue[4] = {0, 0, 0, 0}, minValue[4] = {0, 0, 0, 0}, maxValue[4] = {0, 0, 0, 0};
        uint32_t flags = 0;
    };
    std::vector<ToolConstant> toolConstants;
    /// The second binary of each BGFX shader (`osxShader`, or `pbrShader` in
    /// templates that name it so): which field the template has, and each size.
    std::string secondBinaryField;
    std::vector<uint32_t> secondBinarySizes;
};

// --- Geometry, undecoded ---------------------------------------------------

/// @brief One geoset with its vertex buffer left exactly as the file stores it.
///
/// `Mesh` above decodes into the fat 144-byte ::Vertex, which is what the
/// reconstruction renderer wants. This does not decode at all, because it does
/// not have to: `GrFvf_CreateVertexLayout` asserts, in the shipping client,
/// that `DDI_STRIDE(fvf) == vertexLayout->CalcStride()`, so the bytes in the
/// file are already in GPU layout. Repacking them can only lose information --
/// packed tangent frames and half-precision UVs both widen on the way through
/// ::Vertex.
struct GeosetRaw {
    uint32_t fvf = 0;
    uint32_t vertexCount = 0;
    uint32_t materialIndex = 0;
    /// @brief ModelMeshDataV66.flags, as Mesh::flags (0x4, 0x1: LOD stand-ins; bit 31: by name).
    uint32_t flags = 0;
    /// @brief `vertexCount * DDI_STRIDE(fvf)` bytes, verbatim.
    std::vector<uint8_t> vertexBytes;
    /// @brief LOD0 indices, 16-bit as stored. Index 0 of ::lodIndices.
    std::vector<uint16_t> indices;
    /// @brief LOD1..N over the same vertices. Empty entries are kept so the
    ///        LOD numbering stays meaningful.
    std::vector<std::vector<uint16_t>> lodIndices;
    /// @brief token64 per bone slot; vertex BlendIndices index into this.
    std::vector<uint64_t> boneBindings;
    float minB[3] = {0, 0, 0}, maxB[3] = {0, 0, 0};
    /// @brief ModelMeshDataV66.meshName as stored (token64), for ::bindingToken.
    uint64_t meshToken = 0;
    uint64_t visBone = 0;    ///< Mesh::visBone.
    int sourceIndex = -1;    ///< Mesh::sourceIndex: its place in GEOM.meshes.

    /// @brief Byte stride implied by the buffer, or 0 when the file disagrees
    ///        with itself. Compare against `grFvfDdiStride(fvf)`.
    uint32_t stride() const {
        return vertexCount ? (uint32_t)(vertexBytes.size() / vertexCount) : 0;
    }
};

// --- Animation machine ("mach") ----------------------------------------------
//
// PackAnimMachinesV0/V1: binds a model to a named-state graph -- states,
// transitions between them, and "action blocks" attached to both (see
// docs/research/gw2-anim-blend-trees.md). Each action's `actionData` is a
// template "variant": {u32 index; ptr} to one of five structs, named by the
// template's `alternatives` list (PackAnimMachineActionPlayAnimationV1, ...).
// Consumers: gw2dat_cli's `animmach` command and the anic preview.
struct AnimMachineAction {
    enum Kind : uint32_t {
        PlayAnimation = 0,       ///< sequence, blendIn, blendOut, flags
        PlayBlendTree = 1,       ///< blendTree (content GUID), blendIn
        PlayBlendTreeAlias = 2,  ///< blendTreeAlias (token64 name), blendIn
        SetAnimationOptions = 3, ///< blendIn, blendOut, flags
        SetRotation = 4,         ///< rotation
    };
    uint32_t kind = 0;          ///< the variant index
    std::string type;           ///< alternatives[kind], empty if out of range or null
    uint64_t sequence = 0;      ///< PlayAnimation.sequence, or PlayBlendTreeAlias.blendTreeAlias
    uint8_t blendTree[16] = {}; ///< PlayBlendTree.blendTree
    float blendInTime = 0.0f;
    float blendOutTime = 0.0f;
    uint32_t flags = 0;
    float rotation[4] = {0, 0, 0, 0};
};

/// @brief Shared shape of `PackAnimMachineActionVariantV*` (per action-block
///        variant) and `PackAnimMachineTransitionVariantV*` (per transition
///        variant): a token64 selector plus the action block it swaps in.
struct AnimMachineActionVariant {
    uint64_t token = 0;
    std::vector<AnimMachineAction> actions;
};

struct AnimMachineTransition {
    std::string name;
    std::string targetStateName;
    std::vector<AnimMachineAction> actions;
    std::vector<AnimMachineActionVariant> variants; ///< PackAnimMachineTransitionVariantV*
};

struct AnimMachineStateVariant {
    uint64_t token = 0;
    std::vector<AnimMachineAction> actions;
    std::vector<AnimMachineActionVariant> actionVariants;
    std::vector<AnimMachineTransition> transitions;
};

struct AnimMachineState {
    std::string name;
    std::vector<AnimMachineAction> actions;
    std::vector<AnimMachineActionVariant> actionVariants;
    std::vector<AnimMachineTransition> transitions;
    std::vector<AnimMachineStateVariant> variants;
};

struct AnimMachine {
    std::vector<AnimMachineState> states;
};

/// @brief `PackAnimModelV0/V1` -- binds one model file to `machines[machineIndex]`.
struct AnimMachineModelRef {
    /// @brief The model's fileId. `fileref` is a self-relative pointer to the
    ///        compressed fileId pair, decoded like `filename` (decodeFilenameAt).
    uint32_t modelFileId = 0;
    uint32_t machineIndex = 0;
    /// @brief The content object (type 100) with what the model's clips leave and show; all 0: none.
    uint8_t listeners[16] = {};
};

/// @brief One emote of the `emoc` file's `anim` chunk (PackEmoteAnimationsV*):
///        the clip token it plays and, per model (a race's skeleton file), how.
struct EmoteAnimation {
    uint64_t token = 0;  ///< token64 of the clip (the variant nibble included)
    struct Timing {
        uint32_t modelFileId = 0;   ///< the model these timings are for
        float blendIn = 0, blendOut = 0;
        /// Milliseconds into the clip: the intro, then a loop played while the emote
        /// lasts (0 = none: a one-shot), then the outro; startOffset as stored.
        uint32_t intro = 0, loop = 0, outro = 0, startOffset = 0;
    };
    std::vector<Timing> timings;
};

/// @brief `mach` chunk (PackAnimMachinesV0/V1) -- the whole moveset graph.
struct AnimMachineSet {
    std::vector<AnimMachine> machines;
    std::vector<AnimMachineModelRef> models;
    std::string machineType;  ///< resolved struct name, e.g. "PackAnimMachinesV1"; empty if no mach chunk
    uint16_t chunkVersion = 0;
};

// --- Animation events: what a banked clip and an anic sequence key on a time ---
//
// Read for the animation viewer (2026-12-18). Everything here is stored data, by
// template field name; what a field MEANS is stated only where it was checked, and
// the rest is passed through as stored for the viewer to label UNPROVEN.

/// @brief One `ModelAnimPropertyData*` of a banked clip: a named value keyed on a time.
struct AnimClipProperty {
    uint64_t id = 0;       ///< token64 name
    uint32_t type = 0;     ///< as stored
    float time = 0.0f;     ///< as stored
    uint64_t val = 0;      ///< as stored
    uint32_t strFile = 0;  ///< `strVal`, a file reference; 0 = none
};

/// @brief The fields of one `ModelAnimationData*` that Extractor::extract leaves out:
///        the clip's triggers and properties, its variant and bounds fields, and how
///        many entries its other per-clip tables hold.
struct AnimClipExtras {
    uint64_t token = 0;
    std::vector<float> triggerTimes;      ///< as stored, one float per entry
    std::vector<uint64_t> triggerTokens;  ///< as stored, one qword per entry
    std::vector<AnimClipProperty> properties;
    uint32_t isAdditive = 0;              ///< a token32; 0 = not additive
    uint32_t variantCount = 0;
    uint32_t variantIndices[3] = {0, 0, 0};
    float center[3] = {0, 0, 0};
    float radius = 0.0f;
    std::vector<uint64_t> tokenMapLinks;  ///< `tokenMapAnims[].linkToken`
    std::vector<uint64_t> constraintBones; ///< `bcAnim[].bone`
    std::vector<uint16_t> morphGroups;    ///< `morphTrackGroups`: word[], indices of the Granny blob's track groups
    uint32_t morphTrackGroups = 0;        ///< entry counts of the tables not read further
    uint32_t lightAnims = 0, cloudAnims = 0, streakAnims = 0, lightningAnims = 0, windAnims = 0;
};

/// @brief `ModelCompoundAnimationData*`: one name that plays three clips in a row.
struct AnimCompound {
    uint64_t token = 0, start = 0, loop = 0, end = 0;
};

/// @brief The ANIM bank's tables beside the clips' curves (Extractor::parseAnimBankExtras).
struct AnimBankExtras {
    bool hasBank = false;  ///< false for an animation-only file (one inline clip, no bank)
    /// One per bank animation, in the order of AnimInfo::clips before imports resolve.
    std::vector<AnimClipExtras> clips;
    std::vector<AnimCompound> compounds;
    std::vector<uint64_t> fallbacks;  ///< `fallbacks`: token64[], as stored
};

/// @brief `PackAnimSequenceStepV0`. `action` and `move` are optional sub-structs.
struct AnimSequenceStep {
    uint8_t type = 0;            ///< as stored
    float animationSpeed = 0.0f;
    uint32_t flags = 0;
    bool hasAction = false, hasMove = false;
    uint32_t actionDuration = 0; ///< `action.duration`
    uint32_t moveDuration = 0;   ///< `move.duration`
    float moveRotation[4] = {0, 0, 0, 0};
    float facingRotation[4] = {0, 0, 0, 0};
    float velocity[2] = {0, 0};
};

/// @brief `PackAnimSequenceTriggerV0`: a trigger number keyed on a time.
struct AnimSequenceTrigger {
    uint8_t trigger = 0;  ///< as stored
    uint32_t time = 0;    ///< as stored (a dword)
    uint32_t flags = 0;
};

struct AnimSequenceChargeStage {
    uint16_t duration = 0;
    uint8_t endingChargeLevel = 0;
};

/// @brief `PackAnimSequenceDataV0`: one clip of a sequence, with its steps and triggers.
struct AnimSequenceData {
    uint64_t token = 0;
    uint32_t flags = 0;
    float blendInTime = 0.0f, blendOutTime = 0.0f;
    std::vector<AnimSequenceChargeStage> chargeStages;
    std::vector<AnimSequenceStep> steps;
    std::vector<AnimSequenceTrigger> triggers;
};

/// @brief `PackAnimSequenceV0`: the sequence id a machine's PlayAnimation names.
struct AnimSequence {
    uint64_t sequence = 0;
    std::vector<AnimSequenceData> animationData;
};

/// @brief `PackAnimFallbackV0`: the clips to try when `source` is missing.
struct AnimFallback {
    uint64_t source = 0;
    std::vector<uint64_t> targets;
};

/// @brief The anic file's chunks beside `mach` (Extractor::parseAnimGraphExtras).
struct AnimGraphExtras {
    bool hasSeqn = false, hasFall = false, hasCnfg = false;
    std::vector<AnimSequence> sequences;  ///< chunk `seqn`
    std::vector<AnimFallback> fallbacks;  ///< chunk `fall`
    std::vector<uint64_t> aimIkConfigs;   ///< chunk `cnfg`: aimIKConfigs[].name
    std::vector<uint64_t> ikChainGroups;  ///< chunk `cnfg`: chainGroups[].name
};

// shaderPassFlags decoded from the engine's own draw path (Gw2-64
// sub_140AAFDB0, BgfxDraw.cpp). It is a bag of RENDER-TARGET/DEPTH bits, which
// is why it never worked as an opaque/transparent or colour/prepass label:
//
//   0x0004  colour write mask = 0   -> depth-only pass, never a colour shader
//   0x0008  do not write RGB
//   0x0020  depth test off
//   0x0040  depth write off         (the translucent marker)
//   0x4000  do not write ALPHA      -> D3D11 write mask 7
//   0x8000  depth bias -65          (decal push)
//
// The engine builds the write mask as
//     (flags & 4) ? 0 : ((noRGB ? 0 : 7) | (noAlpha ? 0 : 8))
// and takes blending purely from the effect's renderState.
enum : uint32_t {
    kAmatPassNoColor = 0x0004,
    kAmatPassNoRGB   = 0x0008,
    kAmatPassNoDepthTest = 0x0020,
    kAmatPassNoDepthWrite = 0x0040,
    kAmatPassNoAlpha = 0x4000,
    kAmatPassDepthBias = 0x8000,
};
// The old note, kept because the conclusion still stands for effect SELECTION:
// bit 0x4000 marks the colour effects in some AMATs (135429:
// colour=0xc041, prepass=0x8041) and is absent from the colour effects in others
// (643276: colour=0x1). Measured over 40 AMATs / 999 pixel shaders it disagreed
// with the shaders' own content 48 times out of 80. The split is therefore taken
// from the effect's bgfx renderState blend bits instead -- see isBlendState.
inline bool isBlendState(uint64_t st) { return ((st >> 12) & 0xffffu) != 0; }
// BGFX_STATE_BLEND_MASK -- the four blend-factor nibbles at BLEND_SHIFT 12.
inline constexpr uint64_t kBgfxBlendMask = 0x000000000ffff000ull;
// Does the COLOUR (rgb) side of this blend read the source alpha? Only these
// factors turn the pixel shader's o0.w into coverage; ONE/INV_SRC_COLOR-style
// premultiplied blends do not care what alpha holds. Table indices match
// bgfx's s_blendFactor: 5 = SRC_ALPHA, 6 = INV_SRC_ALPHA, 11 = SRC_ALPHA_SAT.
inline bool blendFactorUsesSrcAlpha(uint32_t f) { return f == 5 || f == 6 || f == 11; }
inline bool blendReadsSrcAlpha(uint64_t st) {
    uint32_t blend = (uint32_t)((st >> 12) & 0xffffu);
    return blendFactorUsesSrcAlpha(blend & 0xf) || blendFactorUsesSrcAlpha((blend >> 4) & 0xf);
}

// --- effect selection by token (the engine's own rule) ---------------------
//
// `sub_140BFAD20` (BgfxShader.cpp ~1069-1200) picks the effect inside
// `techniques[quality].passes[passIdx]` by looking its **token** up
// (`sub_140BF4630(pass, token, &idx)`) -- never by sampler count or shader
// content. The token comes from the draw object at +64, which is
// `ModelMaterialDataV*::token`.
//
// A token that is not present in the pass falls through a hardcoded remap chain
// and finally to the default below. That default is not a rare edge case: in
// every AMAT sampled it is `effects[0]`, and on AMAT 19896 it resolves to
// pixelShaderIndex 3 -- independently confirmed as that material's real colour
// shader. So honouring the default alone already beats guessing.
inline constexpr uint64_t kAmatDefaultEffectToken = 183330ull;

/// @brief The token of the effect the engine draws a solid surface with in its normal pass.
///
/// 0x2C26C0B64F711EC is the same for a surface that fades (with the stipple) and falls back to this one
/// (::amatRemapEffectToken). In 108 of 261 AMATs picked at random its pixel shader writes normal * 0.5 + 0.5
/// and the gloss, in 15 a fixed direction; the others do not have it.
inline constexpr uint64_t kAmatNormalEffectToken = 0x6584D816C9EEull;

/// @brief Decode a base-23 packed GW2 token32 to its lowercase name.
///
/// Engine: `Token::Decode` (sub_140E3B360, Token.cpp:30). The alphabet has 23
/// letters -- no j/q/z -- and the subtraction wraps unsigned exactly as there.
/// Verified against known values: 805394902 -> "high", 881522146 -> "medium",
/// 805317257 -> "low".
inline std::string decodeToken23(uint32_t token) {
    static const char* kAlpha = "abcdefghiklmnopvrstuwxy";
    uint32_t v = token - 0x30000000u;
    std::string out;
    while (v) { out.push_back(kAlpha[v % 23]); v /= 23; }
    return out;
}

/// @brief A name as its token would decode: lowercase, with `q` read as `v`,
///        `j` as `k` and `z` as `x`.
///
/// The decode alphabet has 23 letters and lacks exactly `j`, `q` and `z`, so no
/// token can give those back; the encoder sends each to another letter's digit.
/// Which one is not in the alphabet itself: it is read off the AMATs, whose
/// per-shader `constants[]` tokens sit in the same order as the DXBC uniforms
/// they name.
///
/// - `q` -> `v` (digit 15). The alphabet carries `v` in the slot alphabetical
///   order gives `q` ("...p v r s t u w x y"). AMAT 543769's `stafreq` is fed
///   by token 0xB628D31D, which decodes to `stafrev`.
/// - `j` -> `k` (digit 9). AMAT 69856 ps 64 lists token 2350094666 (`prkfall`)
///   where its uniform is `prjfall`.
/// - `z` -> `x` (digit 21). AMAT 728777 ps 12 lists token 833957328 (`xotile`)
///   where its uniform is `zotile`.
///
/// A shader uniform spelled with one of the three therefore shares its token
/// with the MODL constant that feeds it, yet ::decodeToken23 can only give back
/// the other letter. Compare names through this, never raw, or every such
/// uniform stays unbound. Over the whole dat (census of 2026-12-15) every AMAT
/// uniform of at most seven letters pairs this way: 1,715 `j`, 718 `z`. The
/// client's encoder is not annotated, so its alias rule is inferred from those
/// serialized pairs, not read off code. Castlemist's own inverse,
/// `gw2bgfx::tokenEncode32` (tools/viewer/gw2bgfx/gr_token.h), takes only a
/// spelling the alphabet can hold and returns 0 for any `j`, `q` or `z`
/// (`prjfall`): to get a uniform's token, encode this function's result.
///
/// Trailing `a`s are dropped too. `a` is digit 0 and the last letter is the most
/// significant digit, so a trailing `a` adds nothing: `hsmnta` packs to the same
/// token as `hsmnt`, and ::decodeToken23 gives back `hsmnt`. Without this the
/// first mount-dye row (`hsmnta`) and the prism colour (`layera`) never bound.
inline std::string canonicalTokenName23(std::string name) {
    for (char& ch : name) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ch == 'q') ch = 'v';
        else if (ch == 'j') ch = 'k';
        else if (ch == 'z') ch = 'x';
    }
    while (!name.empty() && name.back() == 'a') name.pop_back();
    return name;
}

/// @brief Rank an AMAT technique's quality token; higher is better.
///
/// `techniques[]` are QUALITY LEVELS, not passes (selector `sub_140BFBFD0`
/// against GR_SHADER_QUALITIES; the game picks one via `m_techniqueIndex` from
/// the graphics settings). A viewer has no such slider, so it takes the best on
/// offer. Unknown tokens rank lowest but stay usable.
///
/// @par Switch on the FIRST CHARACTER, never the whole word
///
/// `BgfxShader_BuildPasses` (0x140BFFB20) decodes the token and switches on
/// `name[0]` alone -- `u`/`h`/`m`/`l` -- and that is not a shortcut we may
/// "improve" on, because the full words are not all recoverable.
/// ::decodeToken23 peels base-23 digits while `v != 0`, and `a` is digit **0**,
/// so a trailing `a` contributes nothing to the token and cannot be decoded
/// back: `ultra` and `ultr` both encode to 805510811, which decodes to `ultr`.
///
/// Comparing against the string `"ultra"` therefore never matched. The top tier
/// fell through to 0 -- ranked *below* `low` -- and the tier filter in
/// ::Extractor::extractAmat, which keeps only candidates at the best rank,
/// silently discarded every ultra technique and drew `high` instead. Measured
/// over 30 models / 63 materials: 18 AMATs carry 4 techniques, and the
/// `selectedQualityHistogram` contained no 4 at all before this fix.
inline int amatQualityRank(uint32_t qualityToken) {
    const std::string q = decodeToken23(qualityToken);
    if (q.empty()) return 0;
    switch (q[0]) {
        case 'u': return 4;   // "ultr" -- see above, the trailing 'a' is unrecoverable
        case 'h': return 3;
        case 'm': return 2;
        case 'l': return 1;
        default:  return 0;   // client logs "Invalid shader technique name '%s'."
    }
}

/// @brief One hop of the engine's hardcoded effect-token fallback chain.
/// @return The token to try next, or ::kAmatDefaultEffectToken to stop.
inline uint64_t amatRemapEffectToken(uint64_t t) {
    switch (t) {
        case 0x1481311ECull:       return 0x51C59061370654ull;
        case 0x1779028991ECull:    return 0x5DE40A268A40A4ull;
        case 0x2C26C0B64F711ECull: return 0x6584D816C9EEull;
        default:                   return kAmatDefaultEffectToken;
    }
}

// The uniforms that only a forward-lit GW2 material shader declares: the SH
// ambient rig plus the sun. Verified across 40 AMATs -- 291 shaders carry these
// and not one of them is a normal prepass.
inline bool isShLightingUniform(const std::string& n) {
    return n == "shRed" || n == "shGreen" || n == "shBlue" ||
           n == "shSun" || n == "shSunColor" || n == "shSunData";
}


// --- shader role classification -------------------------------------------
//
// Walks the DXBC container of a bgfx blob and reports whether its pixel shader
// ends by writing an ENCODED WORLD NORMAL, i.e.
//
//     mad o0.xyz, r?.xyzx, l(0.5,0.5,0.5,0.0), l(0.5,0.5,0.5,0.0)
//
// which is the signature of GW2's deferred normal G-buffer prepass (frame pass 1
// in a real capture; its output feeds the light-accumulation pass that every
// colour material then samples). Such a shader must never be chosen to draw a
// model -- doing so paints the normal buffer, which reads as flat green/yellow.
//
// Detected on the raw SHEX token stream rather than by disassembling: an
// immediate32 4-component operand is 16 bytes of float, and the two literals in
// that `mad` are separated by exactly one 4-byte operand token, so the pattern is
// two copies of {0.5,0.5,0.5,0.0} exactly 20 bytes apart. Validated against
// D3DDisassemble output over 999 pixel shaders from 40 AMATs: 91 prepass, 908
// not, ZERO disagreements.
inline bool dxbcWritesNormalEncode(const uint8_t* d, size_t n) {
    if (!d || n < 32 || std::memcmp(d, "DXBC", 4) != 0) return false;
    uint32_t chunkCount;
    std::memcpy(&chunkCount, d + 28, 4);
    if (chunkCount > 32 || 32 + (size_t)chunkCount * 4 > n) return false;
    static const uint8_t kHalfHalfHalfZero[16] = {
        0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x3f,
        0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00};
    for (uint32_t i = 0; i < chunkCount; ++i) {
        uint32_t off;
        std::memcpy(&off, d + 32 + i * 4, 4);
        if ((size_t)off + 8 > n) continue;
        if (std::memcmp(d + off, "SHEX", 4) != 0 && std::memcmp(d + off, "SHDR", 4) != 0) continue;
        uint32_t sz;
        std::memcpy(&sz, d + off + 4, 4);
        const uint8_t* b = d + off + 8;
        if ((size_t)off + 8 + sz > n) sz = (uint32_t)(n - off - 8);
        if (sz < 36) continue;
        for (size_t p = 0; p + 36 <= sz; ++p) {
            if (std::memcmp(b + p, kHalfHalfHalfZero, 16) == 0 &&
                std::memcmp(b + p + 20, kHalfHalfHalfZero, 16) == 0)
                return true;
        }
    }
    return false;
}

// Does this shader contain a `discard`? Walks the SHEX/SHDR instruction stream
// without decoding operands. CUSTOMDATA carries its length in the next DWORD.
//
// Used to decide whether a material's NORMAL PREPASS really cuts geometry away.
// That cannot be inferred from the albedo's alpha histogram: plenty of GW2 materials
// put a GLOSS map in alpha (the shader feeds it to `pow` as a specular exponent), and
// a gloss map is mostly-low and near-binary, so a histogram test calls it a coverage
// mask and the prepass then punches the surface full of holes.
inline bool dxbcHasDiscard(const uint8_t* d, size_t n) {
    if (!d || n < 32 || std::memcmp(d, "DXBC", 4) != 0) return false;
    uint32_t chunkCount;
    std::memcpy(&chunkCount, d + 28, 4);
    if (chunkCount > 32 || 32 + (size_t)chunkCount * 4 > n) return false;
    for (uint32_t i = 0; i < chunkCount; ++i) {
        uint32_t off;
        std::memcpy(&off, d + 32 + i * 4, 4);
        if ((size_t)off + 8 > n) continue;
        if (std::memcmp(d + off, "SHEX", 4) != 0 && std::memcmp(d + off, "SHDR", 4) != 0) continue;
        uint32_t sz;
        std::memcpy(&sz, d + off + 4, 4);
        if ((size_t)off + 8 + sz > n) sz = (uint32_t)(n - off - 8);
        const dxbc::detail::Reader code{d + off + 8, sz / 4};
        size_t words = code.at(1);
        if (words > code.words || words < 2) words = code.words;
        for (size_t w = 2; w < words;) {   // skip the version + length header tokens
            const uint32_t len = dxbc::detail::instructionLength(code, w, words);
            if (len == 0) break;
            if ((code.at(w) & 0x7ff) == dxbc::kDiscard) return true;
            w += len;
        }
    }
    return false;
}

// The engine's t12 screen-door fade does not make a material a texture cutout.
inline bool dxbcHasTextureDiscard(const uint8_t* d, size_t n) {
    return dxbc::legacyHasTextureDiscard(dxbc::decode(d, n));
}

// Is this pixel shader's SV_TARGET alpha a CONSTANT rather than a computed opacity?
//
// GW2's ordinary world materials end with `mov o0.w, cb0[k].x` -- the engine's
// StencilId / submodel id, an IDENTIFIER the later passes read, not coverage.
// Confirmed against a real frame (sample1.rdc, material pass eid 1650, PS 17726:
// instruction 33 is exactly `mov o0.w, cb0[1].x`) where the game draws that shader
// with BLENDING DISABLED and write mask 15. Blending such a shader by a
// SRC_ALPHA-family factor multiplies the whole surface by an id -- typically a
// fraction near zero -- and the model turns uniformly see-through. That is the
// "everything went transparent" failure, and this is the test that tells the two
// kinds of alpha apart. A shader that computes its alpha (glass fresnel, particle
// falloff, an alpha-cutout mask) is genuinely translucent and keeps its blend.
//
// Walks the SHEX/SHDR token stream: every instruction whose FIRST (destination)
// operand is an OUTPUT register with the .w component in its write mask must be a
// `mov` sourced from a constant buffer or an immediate. Anything else -- a `mul`,
// a `mad`, a `mov` from a temp -- means alpha is computed. A shader that never
// writes o#.w leaves alpha undefined, which is equally not an opacity, so it
// counts as constant too. Anything the scanner cannot decode with certainty
// (extended operand tokens, non-immediate register indices) returns false, i.e.
// keeps the material's declared blend -- the conservative direction.
// `value` gets the literal, or -1 when a constant buffer is the source; it is left alone without a write.
inline bool dxbcAlphaIsConstant(const uint8_t* d, size_t n, float* value = nullptr) {
    if (!d || n < 32 || std::memcmp(d, "DXBC", 4) != 0) return false;
    uint32_t chunkCount;
    std::memcpy(&chunkCount, d + 28, 4);
    if (chunkCount > 32 || 32 + (size_t)chunkCount * 4 > n) return false;
    enum : uint32_t { kOpMov = 54, kOpDclOutput = 101, kOpDclOutputSgv = 102, kOpDclOutputSiv = 103 };
    enum : uint32_t { kTypeImmediate32 = 4, kTypeOutput = 2, kTypeConstantBuffer = 8 };
    for (uint32_t i = 0; i < chunkCount; ++i) {
        uint32_t off;
        std::memcpy(&off, d + 32 + i * 4, 4);
        if ((size_t)off + 8 > n) continue;
        if (std::memcmp(d + off, "SHEX", 4) != 0 && std::memcmp(d + off, "SHDR", 4) != 0) continue;
        uint32_t sz;
        std::memcpy(&sz, d + off + 4, 4);
        if ((size_t)off + 8 + sz > n) sz = (uint32_t)(n - off - 8);
        const uint8_t* b = d + off + 8;
        size_t words = sz / 4;
        auto word = [&](size_t w) { uint32_t v = 0; std::memcpy(&v, b + w * 4, 4); return v; };
        for (size_t w = 2; w + 1 < words;) {   // skip the version + length header tokens
            uint32_t tok = word(w);
            uint32_t op = tok & 0x7ff;
            uint32_t len = (tok >> 24) & 0x7f;
            if (len == 0 || w + len > words) break;
            if (op == kOpDclOutput || op == kOpDclOutputSgv || op == kOpDclOutputSiv) { w += len; continue; }
            uint32_t dst = word(w + 1);
            uint32_t dstType = (dst >> 12) & 0xff;
            uint32_t selMode = (dst >> 2) & 3;
            uint32_t mask = (dst >> 4) & 0xf;
            // Not a write to o#.w -> irrelevant to the alpha question.
            if (dstType != kTypeOutput || selMode != 0 || !(mask & 0x8)) { w += len; continue; }
            if (op != kOpMov) return false;              // alpha is computed
            if (dst & 0x80000000u) return false;         // extended dest token: cannot locate the source
            if (((dst >> 20) & 3) != 1) return false;    // expect exactly one register index
            if (((dst >> 22) & 7) != 0) return false;    // ... encoded as a plain immediate32
            if (w + 3 >= words) return false;
            uint32_t src = word(w + 3);                  // opcode, dest token, dest index, source token
            uint32_t srcType = (src >> 12) & 0xff;
            if (srcType != kTypeConstantBuffer && srcType != kTypeImmediate32) return false;
            if (value) {
                *value = -1.0f;
                const size_t at = w + 4 + ((src & 3) == 2 ? 3 : 0);   // four numbers: the last one is .w
                if (srcType == kTypeImmediate32 && at < w + len) { const uint32_t v = word(at); std::memcpy(value, &v, 4); }
            }
            w += len;
        }
    }
    return true;
}

// Reads a bgfx shader blob's uniform-name table and locates the inner DXBC, then
// fills in the AmatShader's role flags. Mirrors the blob layout parsed in
// castlemist's game_shader.cpp::parse_bgfx (magic+ver, hashes, uniform table,
// codeSize, DXBC, attrs, constBufSize) but reads only what classification needs.
inline void classifyShader(AmatShader& sh) {
    const std::vector<uint8_t>& d = sh.dxbc;
    for (const auto& b : sh.samplers)
        if (b.textureSlot == 0) { sh.samplesSlot0 = true; break; }
    if (d.size() < 8 || (d[0] != 'V' && d[0] != 'F' && d[0] != 'C')) return;
    size_t p = 3;
    int ver = d[p++];
    p += 4;
    if (ver >= 6) p += 4;
    if (p + 2 > d.size()) return;
    uint16_t cnt = (uint16_t)(d[p] | (d[p + 1] << 8));
    p += 2;
    bool stencilId = false;
    for (int i = 0; i < cnt; ++i) {
        if (p >= d.size()) return;
        int nl = d[p++];
        if (p + (size_t)nl > d.size()) return;
        std::string nm((const char*)&d[p], (size_t)nl);
        p += nl;
        if (p + 6 > d.size()) return;
        p += 2;      // type, pad
        p += 2 + 2;  // reg, regCount
        if (ver >= 8) p += 2;
        if (ver >= 10) p += 2;
        if (isShLightingUniform(nm)) sh.hasShLighting = true;
        if (nm == "grbones") sh.usesBones = true;
        if (nm == "StencilId") stencilId = true;
    }
    if (p + 4 > d.size()) return;
    uint32_t cs = (uint32_t)(d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24));
    p += 4;
    if (p + cs > d.size()) return;
    sh.writesNormalEncode = dxbcWritesNormalEncode(d.data() + p, cs);
    sh.hasDiscard = dxbcHasDiscard(d.data() + p, cs);
    sh.hasTextureDiscard = sh.hasDiscard && dxbcHasTextureDiscard(d.data() + p, cs);
    float alpha = 1.0f;
    sh.alphaIsConstant = dxbcAlphaIsConstant(d.data() + p, cs, &alpha);
    sh.constantAlphaFades = sh.alphaIsConstant && (alpha < 0.0f ? !stencilId : alpha < 1.0f);
}

/// Re-evaluate the DXBC flags from the native decoder and retain the uniform-table
/// facts from classifyShader. Both paths use the same texture-discard analysis.
/// Returns false (and keeps the scanner answers) when the decoder stops on an unhandled opcode.
inline bool classifyShaderIR(AmatShader& sh) {
    classifyShader(sh);  // uniform-table facts, and the scanner flags as the fallback
    castlemist::dxbc::Program p = castlemist::dxbc::decodeBgfx(sh.dxbc.data(), sh.dxbc.size());
    if (!p.complete) return false;
    sh.writesNormalEncode = castlemist::dxbc::legacyWritesNormalEncode(p);
    sh.hasDiscard = castlemist::dxbc::legacyHasDiscard(p);
    sh.hasTextureDiscard = sh.hasDiscard && castlemist::dxbc::legacyHasTextureDiscard(p);
    sh.alphaIsConstant = castlemist::dxbc::legacyAlphaIsConstant(p);
    return true;
}

/// @brief A light's colour bytes as stored (B, G, R) -> R, G, B 0..1. The one place that
///        decides the byte order of light colours: the env lights (read in the client's
///        lighting import, 0x140c8f60e: byte 2 is red), the env backlight, and the map's
///        `lght` point and spot lights and a model's own lights (both read in the client too:
///        docs/research/gw2-map-lighting.md, "The light maths"). For the backlight the
///        order is likely, not read in the client.
inline void lightColorFromStored(const uint8_t bgr[3], float rgb[3]) {
    rgb[0] = bgr[2] / 255.f;
    rgb[1] = bgr[1] / 255.f;
    rgb[2] = bgr[0] / 255.f;
}

/// @brief How much bigger a body carries its weapons and back items than their files have them: `masterscale`, one of
///        the named values in the PRPS chunk of its skeleton file (norn 1.5, charr 1.33, asura 0.75). 1 when it has none.
///        docs/research/gw2-engine-body-and-gear.md section 5.
inline float gearSizeOfBody(const uint8_t* d, size_t n) {
    const auto rd = [&](size_t p, size_t size) {
        uint64_t v = 0;
        if (p <= n && size <= n - p) std::memcpy(&v, d + p, size);
        return v;
    };
    if (n < 12 || d[0] != 'P' || d[1] != 'F') return 1.0f;
    const size_t ptr = (rd(2, 2) & 4) ? 8 : 4;
    const uint64_t want = tokenizeBoneName("masterscale");
    for (size_t p = static_cast<size_t>(rd(6, 2)); p + 16 <= n;) {
        if (std::memcmp(d + p, "PRPS", 4) == 0) {
            // Two lists: fixedOffsetData, then properties {token64 id, u32 type, u32 mergeIndex, f32 time, u64 value, file name}.
            const size_t list = p + static_cast<size_t>(rd(p + 10, 2)) + 4 + ptr, at = list + 4, each = 28 + ptr;
            const uint64_t raw = rd(at, ptr);
            const int64_t rel = ptr == 8 ? static_cast<int64_t>(raw) : static_cast<int32_t>(raw);
            const uint64_t count = rel ? rd(list, 4) : 0, first = at + static_cast<uint64_t>(rel);
            for (uint64_t i = 0; i < count && first < n && each <= (n - first) / (i + 1); ++i) {
                const size_t e = static_cast<size_t>(first + i * each);
                constexpr uint32_t kNumber = 1;
                if (rd(e, 8) != want || rd(e + 8, 4) != kNumber) continue;
                const uint32_t bits = static_cast<uint32_t>(rd(e + 20, 4));
                float size;
                std::memcpy(&size, &bits, 4);
                return size > 0.01f && size < 100.0f ? size : 1.0f;
            }
            return 1.0f;
        }
        const uint64_t next = p + 8 + rd(p + 4, 4);
        if (next <= p || next > n) break;
        p = static_cast<size_t>(next);
    }
    return 1.0f;
}

class Extractor;   // gw2model.hpp

} // namespace castlemist::model
#endif
