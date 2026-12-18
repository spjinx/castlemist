/// @file
/// @brief WorldScene: one renderer-free description of a GW2 map (terrain,
///        props, collision, water, environment, zone scatter), in map space.
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/zones.h"

#include <cstdint>
#include <utility>
#include <string>
#include <vector>

namespace castlemist::world {

/// @brief A chunk's `uvData`, as stored (note §1.5-1.6); not interpreted.
struct TerrainUvData {
    float translation[2]{}, xScaleRange[2]{}, yScaleRange[2]{}, scaleSpeed[2]{};
    float rotation = 0;
};

/// @brief What the texture at one `texIndexArray` position is, by its token
///        (TerrainMaterial::texIndexRoles; docs/research/gw2-world-frame.md §4.1).
enum class TerrainTexRole : uint8_t {
    Other = 0,   ///< any other token ("ramp", ...), or an entry past texFileArray
    Color,       ///< "color", "colorb", "colorc", "colord"
    Normal,      ///< "normal", "normalb", "normalc", "normald"
    Blend,       ///< the layer 0 page ("blend")
    Modx,        ///< the layer 1 page ("modx")
};

/// @brief The textures and blend pages one terrain chunk is painted with
///        (docs/research/gw2-world-frame.md §4).
struct TerrainMaterial {
    bool resolved = false;
    /// Ground colour textures bound to the material tokens "color", "colorb",
    /// "colorc", "colord" (slots 0-3, dat order on every test map); 0 where the
    /// chunk binds none.
    std::vector<uint32_t> textureFileIds;
    /// Normal maps bound to "normal", "normalb", "normalc", "normald" (slot k
    /// pairs with textureFileIds[k]); 0 where the chunk binds none.
    std::vector<uint32_t> normalFileIds;
    uint32_t materialFileId = 0;            ///< loResMaterial.materialFile (the terrain shader, AMAT)
    uint32_t pickerFileId = 0, picker2FileId = 0;  ///< blend pages: PIMG layer 0 ("blend") / 1 ("modx"); 0 = none
    /// Stored `solidColor` of the layer 0 / 1 page when that page has no file
    /// (byte order as stored, channel meaning UNPROVEN); zero otherwise.
    uint8_t pickerSolid[4] = {0, 0, 0, 0}, picker2Solid[4] = {0, 0, 0, 0};
    /// This chunk's sub-rect in its page, in page-image UV: u from the image's
    /// first column (west edge), v from its first stored row (north edge).
    float pickerOffset[2] = {0, 0};
    /// Sub-rect size: 1 / chunks per page side, derived from the page grid
    /// (0.25 on every test map, §4.2); 0 = unknown (no pages resolved).
    float pickerScale = 0;
    float uvScale = 0;                      ///< ground-texture tiling per chunk; 0 = unknown (UNPROVEN, §4.4)
    uint8_t tiling[3] = {0, 0, 0};          ///< the chunk's `tiling` bytes as stored (meaning UNPROVEN, §4.4)
    /// texFiles[texIndexArray[j]].fileId by position j; 0 for a page entry or an index past texFileArray.
    std::vector<uint32_t> texIndexFileIds;
    /// The role of position j, index-aligned with texIndexFileIds. The game's terrain shader binds its
    /// samplers by position (consistent with the DXBC, UNPROVEN in client code; gw2-world-materials.md §1.1).
    std::vector<TerrainTexRole> texIndexRoles;
    uint32_t hiResMaterialFileId = 0;       ///< hiResMaterial.materialFile
    bool hasUvData = false;                 ///< the chunk has a non-null `uvData`
    TerrainUvData uvData;                   ///< as stored
};

/// @brief One heightfield chunk (layout: docs/research/gw2-world-frame.md §3).
struct TerrainChunk {
    int cx = 0, cy = 0;                     ///< cx counts east from the map's west edge, cy south from its north edge
    float rect[4] = {0, 0, 0, 0};           ///< x0, y0, x1, y1 in map space
    int samples = 0;                        ///< per side (segments + 1)
    /// samples*samples, row-major, map-space Z as stored (up = -Z). Row 0 is
    /// the north edge (y = rect[3]), column 0 the west edge (x = rect[0]);
    /// sample (i, j) sits at (x0 + i*(x1-x0)/(samples-1), y1 - j*(y1-y0)/(samples-1)).
    std::vector<float> heights;
    TerrainMaterial material;
    /// (samples-1)^2 tiles, row 0 north, column 0 west: 1 = a hole (no terrain drawn or collided); empty = none.
    /// Read from trn: tile code 2 or 3 (tileFlagArray) in a chunk whose chunkFlags has bit 2 or 4 (2026-11-10).
    /// The client's tile getter and chunk-flag copy are read (Gw2-64.exe); which code / bit means "hole" is not:
    /// matched on Comosus Isle (a hand-cut cave mouth: code 2; the Leyspire cave's terrain walls: code 3; no
    /// seabed opened elsewhere). UNPROVEN. Not cut in a chunk whose rule mask is scattered noise (many pieces and
    /// single tiles, TerrainHoleStats::noiseChunks; all of Spirit Vale's). Every consumer asks
    /// terrain_tile_is_hole (terrain.h): the map window's draw and CollisionIndex, the exports and the manifest.
    std::vector<uint8_t> holes;
};

/// @brief WP07: what build_terrain saw of the hole data (diagnostics; the rule stays UNPROVEN,
///        docs/research/gw2-terrain-to-unity.md §1.6).
struct TerrainHoleStats {
    /// tileFlags and chunkFlags were present and the grid matched: the rule ran (per chunk; see noiseChunks)
    bool read = false;
    bool gridOk = false;                    ///< tileFlagArray size and dims agree with the chunk grid
    std::string why;                        ///< why the hole rule did not run ("" when it did)
    std::vector<std::pair<uint32_t, uint32_t>> chunkFlags;   ///< (chunkFlags value, chunks), ascending value
    uint64_t tileCodes[4] = {0, 0, 0, 0};   ///< tiles per 2-bit code, over the whole grid
    uint64_t tileCodesFlagged[4] = {0, 0, 0, 0};   ///< the same, in chunks with chunkFlags & 6 only
    uint64_t holeChunks = 0, holeTiles = 0; ///< chunks with a hole tile, and hole tiles, by the rule
    /// Flagged chunks whose rule mask is noise (R13-1, an inference: at least 16 pieces with at least 8 single
    /// tiles; genuine masks on Comosus, Lion's Arch and Janthir have at most 10 and 3), and their code-2|3 tiles,
    /// left solid. Decided per chunk, so a map may mix cut and uncut flagged chunks.
    uint64_t noiseChunks = 0, noiseTiles = 0;
    /// Tiles in flagged chunks whose tileFlagArray word reads as a float (exponent byte 0x70-0x88): diagnostics
    /// only (Spirit Vale 80.9 %, the others 0.6-2.3 %); it decides nothing, as a word can read as both.
    uint64_t floatTilesFlagged = 0;
};

/// @brief The map's terrain as a grid of chunks.
struct Terrain {
    bool present = false;
    int chunksX = 0, chunksY = 0;
    float swapDistance = 0;                 ///< trn.swapDistance as stored
    std::vector<TerrainChunk> chunks;
    /// chunkArray[].chunkFlags by chunk index (cy * chunksX + cx), as stored (WP07; empty when not read).
    std::vector<uint32_t> chunkFlags;
    TerrainHoleStats holeStats;             ///< WP07
};

/// @brief A distinct prop model, referenced by PropInstance::model.
struct PropModel { uint32_t fileId = 0; };

/// @brief One placed prop.
struct PropInstance {
    uint32_t model = 0;                     ///< index into WorldScene::models
    float world[16] = {};                   ///< column-major, map space
    float pos[3] = {}, rot[3] = {}; float scale = 1;  ///< as stored, for references
    uint64_t animSequence = 0;              ///< propAnimArray: the clip's token64 name, as stored
    uint8_t color[4] = {0, 0, 0, 0};        ///< `color` as stored (meaning UNPROVEN)
    /// `lod1`, `lod2`, `flags` as stored (prp2; a propInstanceArray transform has its
    /// base record's). world/lods.h prop_lod_override reads them.
    float lod1 = 0, lod2 = 0;
    uint32_t flags = 0;
    std::string group;                      ///< "propArray" | "propAnimArray" | "propMetaArray" | "propInstanceArray"
    uint64_t guid = 0;                      ///< prp2 `guid`, as stored (a propInstanceArray transform: its base record's)
    uint32_t blit[8] = {};                  ///< prp2 `blitTextures`, as stored (0 = no swap; MapProp::blit)
    uint32_t blitCount = 0;
};

/// @brief A collision mesh in local space.
struct CollisionMesh { std::vector<float> verts; std::vector<uint32_t> indices; };

/// @brief One placed collision mesh (docs/research/gw2-world-frame.md §7).
struct CollisionInstance {
    uint32_t mesh = 0;                      ///< index into Collision::meshes (= havk collision index)
    float world[16] = {};                   ///< column-major, hull-local -> map space
    std::string group;                      ///< "obs" | "prop" | "zone"
    uint32_t placement = 0;                 ///< index of the placement in its group's havk model array
};

struct Collision { std::vector<CollisionMesh> meshes; std::vector<CollisionInstance> instances; };

/// @brief A river's centreline (`rive` chunk), as stored.
struct River {
    std::string name;                       ///< `name` as stored ("" where the version has none)
    std::vector<float> points;              ///< x,y,z triples, map space (up = -Z)
    uint64_t guid = 0;                      ///< WP07: `guid` as stored
    /// WP07: the `properties` bag and each reach's, raw (hash keys not decoded; meaning UNPROVEN).
    std::vector<castlemist::model::Extractor::MapRivers::Property> properties;
    std::vector<std::vector<castlemist::model::Extractor::MapRivers::Property>> reaches;
};

/// @brief The map's water as the dat describes it (docs/research/gw2-world-frame.md §6).
struct Water {
    /// `watr` V1 `waterPlaneZ` as stored, map-space z. A height only; no
    /// chunk outlines the area it covers, and that the game draws its water
    /// at this value is UNPROVEN (every test map stores 0, §6.2).
    bool hasPlane = false;
    float planeZ = 0;
    uint32_t planeFlags = 0;                ///< `watr` V1 `waterFlags` as stored (meaning UNPROVEN)
    /// `havk` `waterSurfaceZ` (collision versions 15+), map-space z.
    bool hasHavkSurfaceZ = false;
    float havkSurfaceZ = 0;
    std::vector<castlemist::model::Extractor::MapWaterSurface> surfaces;   ///< `watr` V1 `waterSurfaces`
    std::vector<River> rivers;
    castlemist::model::Extractor::MapShore shore;
    /// WP07: `havk` waterVolumes, as stored (what they drive is UNPROVEN).
    std::vector<castlemist::model::Extractor::MapWaterVolume> volumes;
};

struct Environment {
    castlemist::model::Extractor::MapSky sky;
    castlemist::model::Extractor::MapEnvLight light;
    /// dataGlobal water presets as stored; light.presetIndex picks one (pairing UNPROVEN).
    std::vector<castlemist::model::Extractor::MapEnvWater> water;
    /// The `lght` chunk's point and spot lights, as stored (2026-10-25).
    castlemist::model::Extractor::MapLights lights;
    /// The `laye` chunk (2026-10-25): which layers each prop / light group is on, and the layers.
    castlemist::model::Extractor::MapLayers layers;
    /// WP07: the `cube` chunk's cubemap samples and params, as stored.
    castlemist::model::Extractor::MapCubeMaps cubemaps;
};

/// @brief WP07: one packfile chunk and whether load_world reads it (the manifest's `chunks` block).
struct ChunkCoverage {
    std::string fourcc;
    uint16_t version = 0;
    std::string status;                     ///< "read" | "counted" | "unread"
    std::string owner;                      ///< the work package or area planned to read it ("" = none)
};

/// @brief WP13: one map content object (cntc type 45) that lists the map file among its assets: its dataId
///        (the GW2 API map id: 866, 1558 and the Janthir instances checked against /v2/maps, 2026-11-19), its
///        strings and file slots by byte offset. Fields 56 / 64 hold the surface / underwater ambience AMSPs
///        (Ambience.cs, Labyrinth / Mad realm / homesteads; UNPROVEN in general).
struct MapDefObject {
    uint32_t dataId = 0;
    uint32_t mapField = 0;                          ///< the byte offset whose file slot is the map file (0 = unknown)
    std::vector<std::string> strings;               ///< the object's string slots, in order
    std::vector<std::pair<uint32_t, uint32_t>> files;   ///< (field offset, fileId), in order
    uint32_t ambientSurface = 0, ambientUnderwater = 0;  ///< fields 56 / 64 (0 = none)
};

/// @brief WP13: the map's content objects, read once by the CLI (world-export) from the content packs or the
///        content map; empty when neither is available. `source` names where they came from.
struct MapDef {
    std::string source;                             ///< "contentPacks" | "contentMap" | "" (not read)
    std::vector<MapDefObject> objects;
    std::vector<uint32_t> cliApiMapIds;             ///< --api-map-id values, appended by the CLI
    std::vector<std::string> warnings;
};

/// @brief WP13: the map chunks read as stored (dcal, msn, area, audi, surf) and the env spawn lists.
struct MapExtras {
    castlemist::model::Extractor::MapDecals decals;
    castlemist::model::Extractor::MapMission mission;
    castlemist::model::Extractor::MapAreas areas;
    castlemist::model::Extractor::MapAudio audio;
    castlemist::model::Extractor::MapSurfaces surfaces;
    castlemist::model::Extractor::MapEnvSpawns spawns;
};

/// @brief Animated content.
struct Motion { std::vector<uint32_t> animatedProps; };   ///< indices into props

/// @brief Everything known about one map.
struct WorldScene {
    uint32_t mapFileId = 0;
    float bounds[4] = {0, 0, 0, 0}; bool hasBounds = false;   ///< parm rect, map space
    Terrain terrain;
    std::vector<PropModel> models;
    std::vector<PropInstance> props;
    Collision collision;
    Water water;
    Environment environment;
    Motion motion;
    ZoneScatter zones;                      ///< zon2 scatter and the zone collider trees (zones.h)
    std::vector<ChunkCoverage> chunks;      ///< WP07: every chunk of the map file, file order, deduplicated
    bool scatterWaterTest = false;          ///< WP07: water was loaded before the zone scatter (--scatter-water-test)
    MapExtras extras;                       ///< WP13: dcal, msn, area, audi, surf and the env spawn lists
    MapDef mapDef;                          ///< WP13: the map content objects (filled by the CLI, not load_world)
    uint32_t audioSettingsScript = 0;       ///< WP13: the global audio settings AMSP (--audio-settings; 0 = no music)
    std::vector<std::string> warnings;
};

} // namespace castlemist::world
