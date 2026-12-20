/// @file
/// @brief The Game Content Portal manifest (prlt container, mfst chunk): per map,
///        the start points the game loads content for and the models each loads.
/// @ingroup format
///
/// Layout, from the struct template (tools/templates, gw2_packfile.json, chunk mfst):
///
///   v2 ContentPortalManifest { ContentMap mapArray[] }
///      ContentMap      { byte16 mapGUID; ContentMapRedirector mapRedirectorArray[];
///                        ContentMapStart mapStartArray[] }
///      ContentMapRedirector { byte16 mapGUID; dword token; float3 position; float radius }
///      ContentMapStart { dword token; ContentMapModel modelArray[]; float3 position; float radius }
///      ContentMapModel { filename filename; dword flags; dword type; qword permutation }
///   v1 the same with a dword mapId in place of each mapGUID.
///   v0 as v1, and ContentMapModelV0 has no permutation.
///
/// Every array is {u32 count, self-relative pointer}; structs are packed. The game's
/// 89 prlt files of 2026-12 are all v2 (64-bit pointers).
///
/// What is read and what is not (2026-12-19):
///   - The field names and their order are the template's: read, not inferred.
///   - A map GUID is the content's GUID of a map (the cntc map object's GUID), not a
///     value stored in the map file. content_map_guid_text() prints it the way the
///     Windows GUID functions do (first three groups little-endian).
///   - What `type` and `flags` of a model mean is NOT in the template, and the archive
///     does not tell: over all 1,807,877 models of the 89 files of 2026-12 `type` is 0
///     every time, and `flags` is 0 or 1 with static meshes, animated meshes and
///     skeletons under both values (tests/test_format_portal_manifest_dat.cpp). The
///     viewer shows them as stored (UNPROVEN). Whether a model is static, animated or
///     a skeleton comes from the model file itself (the catalogue's classification),
///     not from this file.
///   - Position and radius are floats in the map's own space (+X east, +Y north,
///     up = -Z, castlemist/world/frame.h): on that archive 1,740 of the 1,877 start
///     points of maps with a map file lie inside its parm rect; 130 of the others
///     belong to maps whose content object names a 6,144-unit placeholder map
///     ("Dummy", file 184799), 7 to MadKingMaze2021.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format {

using ContentGuid = std::array<uint8_t, 16>;

struct PortalModel {
    uint32_t file_id = 0;       ///< 0: a null filename
    uint32_t flags = 0;
    uint32_t type = 0;
    uint64_t permutation = 0;   ///< v1 and v2 only
};

struct PortalStart {
    uint32_t token = 0;
    float position[3] = {0, 0, 0};
    float radius = 0;
    std::vector<PortalModel> models;
};

struct PortalRedirector {
    ContentGuid guid{};         ///< v2
    uint32_t map_id = 0;        ///< v0, v1
    uint32_t token = 0;
    float position[3] = {0, 0, 0};
    float radius = 0;
};

struct PortalMap {
    ContentGuid guid{};         ///< v2
    uint32_t map_id = 0;        ///< v0, v1
    std::vector<PortalRedirector> redirectors;
    std::vector<PortalStart> starts;
    size_t model_count = 0;     ///< over every start
};

struct PortalManifest {
    bool ok = false;
    std::string error;          ///< why it did not read
    uint16_t version = 0;       ///< the mfst chunk's version (0, 1, 2)
    int pointer_size = 0;
    std::vector<PortalMap> maps;
    size_t start_count = 0;
    size_t model_count = 0;
};

/// What read_portal_manifest() reads at most: the largest file of 2026-12 lists 23
/// maps and some 18,000 models.
inline constexpr size_t kPortalMaxMaps = 4096;
inline constexpr size_t kPortalMaxStarts = 65536;     ///< over every map
inline constexpr size_t kPortalMaxModels = 1u << 21;  ///< over every start
inline constexpr size_t kPortalMaxRedirectors = 65536;

/// Reads a decompressed prlt packfile. A file that is not one, or whose mfst chunk
/// is of an unknown version or does not read whole, gives ok false and the reason.
PortalManifest read_portal_manifest(const uint8_t* data, size_t size);
inline PortalManifest read_portal_manifest(const std::vector<uint8_t>& bytes) {
    return read_portal_manifest(bytes.data(), bytes.size());
}

/// "{2b89bae0-0472-48e9-a842-1f4096b975ca}".
std::string content_map_guid_text(const ContentGuid& guid);
/// The same 16 bytes from such a text (braces optional); false when it is not one.
bool parse_content_map_guid(const std::string& text, ContentGuid& out);
/// "map {guid}" for v2, "map 1234" for v0 and v1.
std::string portal_map_label(const PortalManifest& m, const PortalMap& map);

} // namespace castlemist::format
