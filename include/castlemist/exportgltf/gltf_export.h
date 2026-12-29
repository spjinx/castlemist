/// @file
/// @brief Public API: ModelPreview -> binary glTF (.glb) on disk.
/// @ingroup exportgltf

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/extract/map_types.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/exportgltf/texture_issues.h"

/// @defgroup exportgltf exportgltf -- binary glTF (.glb) writer
/// @brief Turns already-extracted CPU model/map data into a Blender/Unity-ready .glb.
///
/// glTF rather than FBX: FBX's *binary* container (the only form Blender's
/// importer reliably reads -- ASCII FBX is technically legal but not
/// supported in practice) has no official public specification, and hand
/// matching it byte-for-byte against an undocumented format proved fragile.
/// glTF 2.0 is a precisely specified, Khronos-ratified format with
/// unambiguous skinning (a skin is just a joint list + inverse bind
/// matrices) and animation (channels target a node's translation/rotation/
/// scale directly, sampled from an explicit keyframe accessor -- no
/// implicit connection graph to get subtly wrong), and Blender's importer is
/// first-party/core rather than a community addon.
///
/// A single .glb embeds geometry, materials, textures, the skeleton/skin and
/// animation clips in one file. For the final Unity/VRChat hop, import the
/// .glb into Blender and use Blender's own FBX exporter -- one extra manual
/// step that trades a hand-rolled binary writer for Blender's battle-tested
/// one on that leg.
///
/// Pure CPU-in, files-out -- no UI or Direct3D dependency, safe to call from
/// a background thread exactly like `extract_entry`.
/// @{

namespace castlemist::exportgltf {

/// @brief A folder of dat textures shared by many exports (the world export's
///        `textures/`, ruling W8): each fileId is written once, as
///        `<dir>/<fileId>.png`. Thread-safe: the first caller for a fileId
///        encodes and writes it (atomically, core/write_atomic.h), and
///        concurrent callers for the same fileId wait until it is in place, so
///        nobody references a half-written file.
class SharedImagePool {
public:
    explicit SharedImagePool(std::string dirUtf8);
    ~SharedImagePool();
    SharedImagePool(const SharedImagePool&) = delete;
    SharedImagePool& operator=(const SharedImagePool&) = delete;

    /// @brief `<fileId>.png` exists in the pool after this returns true:
    ///        written now from @p encodePng (PNG bytes; empty = failure), or
    ///        earlier. False (with @p error) when encoding or writing failed;
    ///        a failed fileId stays failed.
    bool ensure(uint32_t fileId, const std::function<std::vector<uint8_t>()>& encodePng,
                std::string* error = nullptr);
    /// @brief The pool's file name of @p fileId: "<fileId>.png".
    static std::string file_name(uint32_t fileId);

    /// @brief Content-named images (Task 15d, the world export's `textures/gen/`):
    ///        @p png is written once as "<sha1(png)><suffix>.png", the SHA-1 of the
    ///        PNG bytes in lower-case hex, with the same claim, wait and temp-rename
    ///        as ensure(). Returns that file name, or "" (with @p error) when @p png
    ///        is empty or the write failed. Every call adds png.size() to
    ///        bytes_requested(); the one that writes a name adds it to bytes_written().
    ///        @p suffix (e.g. "_BaseColor") must be a legal file-name part; @p ext is
    ///        the file's extension (".dds" for a cubemap written as it is stored).
    std::string ensure_content(const std::vector<uint8_t>& png, const std::string& suffix = {},
                               std::string* error = nullptr, const std::string& ext = ".png");
    const std::string& dir() const;
    size_t written() const;   ///< files written successfully so far
    uint64_t bytes_requested() const;   ///< ensure_content: the bytes every call asked for
    uint64_t bytes_written() const;     ///< ensure_content: the bytes written once each

private:
    bool ensure_file(const std::string& name, const std::function<std::vector<uint8_t>()>& encodePng,
                     std::string* error, uint64_t* bytes);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct ExportPngs;   // png_cache.h

/// @brief The scene root turn of a model that stands on its own (xyzw quaternion). GW2 models
///        have their height along -Z: this stands them along glTF +Y, their front to +Z
///        (Blender: up +Z, front -Y), as the character exports do.
inline constexpr std::array<double, 4> kUprightRoot = {0.0, -0.70710678, 0.70710678, 0.0};
/// @brief The turn plain models had up to 0.6.2 (-90 degrees about X): they hang upside down.
///        Kept for files whose readers count on it: `gw2dat_cli model-export`'s folder (Unity's
///        Pumpkins.cs and Waypoints.cs flip it back) and the emitter meshes beside an NPC or a skill.
inline constexpr std::array<double, 4> kHangingRoot = {-0.70710678, 0.0, 0.0, 0.70710678};

/// @brief Tunables for one export call.
struct GltfExportOptions {

    /// @brief Fixed sample rate used to bake every animation clip's keyframes.
    ///
    /// GW2's Granny curves come in a dozen native formats (constant, spline,
    /// dense keyframe); rather than translate each one into a glTF
    /// interpolation mode, every clip is resampled at this rate via
    /// `castlemist::granny::sample()`, which is format-agnostic and is what
    /// most game-asset exporters do.
    int animFps = 30;

    /// @brief Set: when it becomes true the export stops (ok false, error "export cancelled")
    ///        and writes no .glb.
    const std::atomic<bool>* cancel = nullptr;

    /// @brief The scene root's rotation (glTF xyzw quaternion).
    std::array<double, 4> rootRotation = kUprightRoot;
    /// @brief Uniform scale on the scene root; 1 writes no scale at all.
    ///        0.0254 turns GW2's inch units into glTF metres.
    double rootScale = 1.0;

    /// @brief GW2's data is left-handed: written as it is, a model is a mirror image, with its
    ///        writing backwards and its left bones on its right. Set: meshes, shape keys, skeleton
    ///        and clips are written mirrored in X (extract/mirror.h), which with kUprightRoot puts a
    ///        GW2 point where @ref rootMatrix's map_to_gltf_root does. The particle side file keeps
    ///        GW2's own coordinates either way. Every model export for people sets it. Leave it off
    ///        for a model that is mirrored already (ripper) and with @ref rootMatrix (a reflection).
    bool unmirror = false;

    /// @brief When set, the scene root is named `GW2_MapToGltf` and carries
    ///        this glTF (column-major) `matrix`; @ref rootRotation and
    ///        @ref rootScale are then ignored. The world export passes
    ///        `map_to_gltf_root(1)` (world_export.h), a reflection, which no
    ///        quaternion can express.
    std::optional<std::array<float, 16>> rootMatrix;

    /// @brief Non-empty: every image is written as a PNG file in this folder
    ///        (UTF-8; created if missing) and referenced by `uri` instead of
    ///        being embedded in the .glb. A dat texture's file is
    ///        `<fileId>.png`; a generated one (baked emissive, metal-rough,
    ///        atlas) is named by its image name. Empty (the default) embeds.
    std::string imageDirUtf8;
    /// @brief Prepended to the file name to form the image `uri`, e.g.
    ///        "Images/" for a folder beside the .glb. Only read with @ref imageDirUtf8.
    std::string imageUriPrefix;

    /// @brief Set (world export only): every dat texture of the model
    ///        (ModelPreview::textures, fileId != 0) goes into this pool once
    ///        and is referenced as @ref sharedImageUriPrefix + "<fileId>.png";
    ///        generated images still follow @ref imageDirUtf8. Null (the
    ///        default) changes nothing.
    std::shared_ptr<SharedImagePool> sharedImages;
    /// @brief The pool folder relative to the .glb, e.g. "../../textures/".
    std::string sharedImageUriPrefix;

    /// @brief World export only (Task 15b): every mesh's own LOD1/LOD2 index sets
    ///        (ModelMeshCPU::lodIndices, at most world_lods.h kMaxLodLevels levels)
    ///        are written as extra meshes sharing the LOD0 vertex accessors, on nodes
    ///        named "<LOD0 node name>_LOD<k>" after the LOD0 nodes. False (the
    ///        default) writes LOD0 only, byte for byte as before.
    bool exportLods = false;

    /// @brief World export only: a mesh that has a GW2 UV1 also gets it copied to
    ///        TEXCOORD_4 (with TEXCOORD_1..3 all written, so Blender keeps the slots in
    ///        order). Unity's lightmapper owns UV1 ("Generate Lightmap UVs" overwrites it);
    ///        the castlemist shaders read GW2's UV1 from UV4 instead. False writes as before.
    bool uv1CopyToUv4 = false;

    /// @brief World export only: every UV set a mesh's vertex format has (fvf bits
    ///        0x100 << i / 0x10000 << i) is written, not only those its textures name.
    ///        A texture's uvPSInputIndex is the pixel shader's input register, which its
    ///        vertex shader may fill from another set: GW2 189632 (map 506592's ground
    ///        cover) samples its grass and normal at register 0's xy = UV1 and its mask at
    ///        zw = UV0, and every texture says 0. False writes as before.
    bool allUvSets = false;

    /// @brief World export only: a mesh with a GW2 vertex colour writes it as COLOR_0
    ///        (as stored: GW2's effect shaders read it as parameters, see GVertex::col).
    ///        Off by default, since glTF viewers multiply the base colour by COLOR_0.
    bool vertexColors = false;

    /// @brief Set (world export only, Task 15d): generated images (the emissive
    ///        bake, the metal-rough map) go into this content pool once each, as
    ///        "<sha1 of the PNG>.png" (SharedImagePool::ensure_content), referenced
    ///        as @ref generatedImageUriPrefix + that name, instead of into
    ///        @ref imageDirUtf8. Null (the default) changes nothing.
    std::shared_ptr<SharedImagePool> generatedImages;
    /// @brief The content pool folder relative to the .glb, e.g. "../../textures/gen/".
    std::string generatedImageUriPrefix;

    /// @brief World export only (Task 15d): one key input per model material (the
    ///        caller's side of the key, e.g. its materials.json entry). When it has
    ///        exactly ModelPreview::materials.size() entries, each glTF material gets
    ///        `extras.castlemistMaterialKey` = SHA-1 of {gltf: the material without
    ///        its name, every texture as its image URI, vrchat: the input}, and
    ///        GltfExportResult::materialKeys lists them. Empty (the default) writes no key.
    std::vector<std::string> materialKeyInputs;

    /// @brief Set: the finished .glb goes into this buffer instead of a file at
    ///        `glbPath` (whose stem still names unnamed joints and mesh nodes, and
    ///        beside which a particle sidecar is still written). The bytes are the
    ///        ones the file would hold. Null (the default) writes the file.
    std::vector<uint8_t>* glbBytes = nullptr;
    /// @brief PNGs already made from this very model (png_cache.h), so no picture is
    ///        encoded twice. Null (the default): made here. The bytes written are the same.
    std::shared_ptr<ExportPngs> pngs;
    uint32_t modelFileId = 0;   ///< For texture reports when the preview's source ID is unknown.
    bool writeTextureLog = false;  ///< Write <stem>_export.log if an image is missing.
};

/// @brief One LOD0 mesh node export_model_gltf wrote (a source mesh it skipped has none).
struct GltfEmittedMesh {
    size_t sourceIndex = 0;  ///< index into ModelPreview::meshes
    int node = -1;           ///< glTF node index
    std::string name;        ///< the node's name (mesh_node_name)
    /// The morph targets its mesh carries (extras.targetNames), in order; a source morph
    /// the writer skipped (its delta does not match the vertex count) is not listed.
    std::vector<std::string> morphTargets;
};

/// @brief One animation export_model_gltf wrote (a clip clip_emits_animation rejects:
///        no channel on an exported joint, or an invalid one, has none).
struct GltfEmittedAnimation {
    size_t sourceIndex = 0;  ///< index into ModelPreview::animClips
    std::string name;        ///< the animation's name as written (sanitised, "Clip_<i>" when unnamed)
};

/// @brief Result of one export call.
struct GltfExportResult {
    bool ok = false;             ///< False on any hard failure; see @ref error.
    std::string error;           ///< Human-readable failure reason when !ok.
    std::string glbPath;         ///< The .glb actually written.
    std::vector<TextureIssue> missingTextures;
    std::string textureLogPath;  ///< The texture report, if requested and written.
    /// @brief `<stem>_particles.json` written alongside the .glb when the
    ///        model carries baked particle clouds/effect lights (see
    ///        exportgltf's particle_export.cpp). Empty when the model has
    ///        none -- not an error, just nothing to export.
    std::string particlesJsonPath;
    /// @brief Per model material, its key (GltfExportOptions::materialKeyInputs);
    ///        empty when no inputs were given.
    std::vector<std::string> materialKeys;
    /// @brief What the .glb carries, in glTF order: its LOD0 mesh nodes and its
    ///        animations (one per clip clip_emits_animation accepts). Reporting
    ///        only; nothing written depends on them.
    std::vector<GltfEmittedMesh> meshNodes;
    std::vector<GltfEmittedAnimation> animations;
    /// @brief Per model joint, its glTF node index (the skin's joints, in model order).
    std::vector<int> jointNodes;
    /// @brief Per glTF animation, in order, the model clip it was written from:
    ///        `animations[k].sourceIndex` (clip_emits_animation: the one predicate
    ///        the writer itself uses).
    std::vector<size_t> animationClips;
    /// @brief Per model texture, the glTF image index it was written as (several
    ///        textures with one fileId share one image); -1 = not written.
    std::vector<int> textureImages;
    /// @brief Per model material, each glTF texture slot written -> the model map
    ///        in it ("diffuse", "normal", "emissive", "metalRough", "extra<i>",
    ///        "generated"); a slot not written is absent.
    std::vector<std::map<std::string, std::string>> materialSlotMaps;
};

/// @brief True when the exporter writes clip `clip` of `model` as a glTF
///        animation: the model has animation and joints, the clip is valid with
///        a positive duration, and one of its tracks names a joint of the rig.
///        The writer decides with this function; callers that index the .glb's
///        animations must use it too.
bool clip_emits_animation(const ModelPreview& model, size_t clip);

/// @brief The times (seconds) the writer samples a clip of `duration` at, for
///        GltfExportOptions::animFps `fps` (< 1 means 30): every 1/fps from 0,
///        and always a last sample at the exact duration, strictly increasing
///        (a clip with no positive finite duration: just 0). ripper's clip
///        rebasing keys its curves at exactly these times.
std::vector<float> animation_sample_times(float duration, int fps);

/// @brief Export one model (as shown in the Model preview tab) to a .glb.
///
/// @param model   A fully built model preview (meshes, materials, textures,
///                skeleton and animation clips already decoded).
/// @param glbPath Destination .glb path, UTF-8.
GltfExportResult export_model_gltf(const ModelPreview& model, const std::string& glbPath,
                                   const GltfExportOptions& opts = {});

/// @brief Result of one standalone texture save.
struct TextureSaveResult {
    bool ok = false;    ///< False on any hard failure; see @ref error.
    std::string error;  ///< Human-readable failure reason when !ok.
};

/// @brief Encodes one already-decoded model texture as a standalone PNG file.
///
/// Reuses the same stb_image_write path the glTF exporter embeds textures
/// with (the sole stb_image_write "implementation" translation unit lives in
/// this layer -- see texture_export.cpp), so a texture saved this way is
/// pixel-identical to what a full model export would have embedded.
///
/// @param tex     An already-decoded texture (`ModelPreview::textures[i]`).
/// @param pngPath Destination .png path.
TextureSaveResult save_texture_png(const ModelTextureCPU& tex, const std::string& pngPath);

} // namespace castlemist::exportgltf

/// @}
