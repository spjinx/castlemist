/// @file
/// @brief WorldScene: one renderer-free description of a GW2 map (terrain,
///        props, collision, water, environment, zone scatter), in map space.
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/decal_look.h"
#include "castlemist/world/water_shape.h"
#include "castlemist/world/zones.h"

#include <cstdint>
#include <optional>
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
    /// `solidColor` of the layer 0 / 1 page when that page has no file, as R, G, B, A:
    /// the file stores B, G, R, A (gw2-world-frame.md §4.2, solid_page_rgba). Zero otherwise.
    uint8_t pickerSolid[4] = {0, 0, 0, 0}, picker2Solid[4] = {0, 0, 0, 0};
    /// This chunk's sub-rect in its page, in page-image UV: u from the image's
    /// first column (west edge), v from its first stored row (north edge).
    float pickerOffset[2] = {0, 0};
    /// Sub-rect size: 1 / chunks per page side, derived from the page grid
    /// (0.25 on every test map, §4.2); 0 = unknown (no pages resolved).
    float pickerScale = 0;
    /// Ground-texture repeats across this chunk, as stored: `tiling[1]` (0, 1, 2, 4 or 8). Only
    /// meaningful when tilingCount is 3; read it through ground_repeats (world/terrain_blend.h).
    float uvScale = 0;
    /// The chunk's `tiling` bytes as stored: one per vertex UV set (gw2-world-materials.md §1.6,
    /// read in the game program). [0] the page UV, never used; [1] and [2] the repeats per chunk
    /// of the second and third UV set.
    uint8_t tiling[3] = {0, 0, 0};
    int tilingCount = 0;                    ///< bytes the file stores: 3 = one per UV set; else the repeats are unknown
    /// The UV set (1 or 2) that colour slot k and its normal map are drawn with. 2 only for
    /// slot 0 of the shaders that give the first ground texture the third set (terrain_slot0_uv_set).
    uint8_t groundUvSet[4] = {1, 1, 1, 1};
    /// texFiles[texIndexArray[j]].fileId by position j; 0 for a page entry or an index past texFileArray.
    std::vector<uint32_t> texIndexFileIds;
    /// The role of position j, index-aligned with texIndexFileIds. The game's terrain shader binds its
    /// samplers by position (consistent with the DXBC, UNPROVEN in client code; gw2-world-materials.md §1.1).
    std::vector<TerrainTexRole> texIndexRoles;
    uint32_t hiResMaterialFileId = 0;       ///< hiResMaterial.materialFile
    bool hasUvData = false;                 ///< the chunk has a non-null `uvData`
    TerrainUvData uvData;                   ///< as stored
};

/// @brief "Not said": no row of MapExtras::surfaces' attributes.
inline constexpr uint16_t kNoSurface = 0xFFFF;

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
    /// A chunk is all holes or none (2026-12-21): the client never draws a chunk whose chunkFlags has
    /// bit 2 and builds no terrain collider for one with bit 4 (kTerrainChunkCut; read from Gw2-64.exe,
    /// TrnUpdate.cpp and CoScene.cpp, docs/research/gw2-terrain-to-unity.md §1.6). The 2-bit tile codes are
    /// surfaces, not holes. Kept per tile so every consumer asks terrain_tile_is_hole (terrain.h): the map
    /// window's draw and CollisionIndex, the exports and the manifest.
    std::vector<uint8_t> holes;
    /// (samples-1)^2 tiles as `holes`: which of `surfaces` the tile is made of (0 to 3); empty = not read.
    std::vector<uint8_t> tileCodes;
    /// Rows of MapExtras::surfaces' attributes, one for each tile code; kNoSurface = none.
    uint16_t surfaces[4] = {kNoSurface, kNoSurface, kNoSurface, kNoSurface};
};

/// @brief `trn.chunkArray[].chunkFlags` bits that remove a chunk in the client: 2 = not drawn, 4 = no terrain
///        collider. They come together on every map of the dat (values 6, 7 and 14; terrain-census).
constexpr uint32_t kTerrainChunkCut = 6u;

/// @brief What build_terrain saw of the hole data (WP07 diagnostics; rule read from the client,
///        docs/research/gw2-terrain-to-unity.md §1.6).
struct TerrainHoleStats {
    bool read = false;                      ///< one chunkFlags per chunk was present: the rule ran
    bool gridOk = false;                    ///< tileFlagArray size and dims agree with the chunk grid (tileCodes counted)
    std::string why;                        ///< why the hole rule did not run ("" when it did)
    std::vector<std::pair<uint32_t, uint32_t>> chunkFlags;   ///< (chunkFlags value, chunks), ascending value
    uint64_t tileCodes[4] = {0, 0, 0, 0};   ///< tiles per 2-bit surface code, over the whole grid (diagnostics)
    uint64_t tileCodesFlagged[4] = {0, 0, 0, 0};   ///< the same, in chunks with chunkFlags & 6 only
    uint64_t holeChunks = 0, holeTiles = 0; ///< chunks cut (chunkFlags & 6), and their tiles (all of them)
    /// Cut chunks with only one of bits 2 and 4: drawn but not solid, or solid but not drawn, in the client.
    /// Cut from both here (one decision for every consumer) and warned about; none in the dat (2026-12-21).
    uint64_t oneBitChunks = 0;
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
struct PropModel {
    uint32_t fileId = 0;
    /// prp2 `permutation` (token64): the named set of the model's materials these placements
    /// use; 0 = its first set. The same file under two sets is two models.
    uint64_t permutation = 0;
    /// What a homestead stand holds (world/homestead_lookup.h HomesteadPlan::stands, by index): built,
    /// not a file of the archive (fileId 0). -1: a model file.
    int32_t stand = -1;
};

/// @brief One shader value a placement sets for itself (prp2 `constants`).
struct PropConstant {
    std::string name;            ///< decoded token: a MODL material constant, "prkfall"
    float value[4] = {};
    uint32_t mesh = 0;           ///< `submodel`: the model file's mesh number (LIKELY, gw2-world-materials.md §3)
    auto operator<=>(const PropConstant&) const = default;
};

/// @brief One placed prop.
struct PropInstance {
    uint32_t model = 0;                     ///< index into WorldScene::models
    float world[16] = {};                   ///< column-major, map space
    float pos[3] = {}, rot[3] = {}; float scale = 1;  ///< as stored, for references
    uint64_t animSequence = 0;              ///< propAnimArray: the clip's token64 name, as stored
    uint8_t color[4] = {0, 0, 0, 0};        ///< `color` as stored: the shaders' ModelColor (world/prop_swaps.h prop_model_color)
    /// `lod1`, `lod2`, `flags` as stored (prp2; a propInstanceArray transform has its
    /// base record's). world/lods.h prop_lod_override reads them.
    float lod1 = 0, lod2 = 0;
    uint32_t flags = 0;
    std::string group;                      ///< "propArray" | "propAnimArray" | "propMetaArray" | "propInstanceArray"
    uint64_t guid = 0;                      ///< prp2 `guid`, as stored (a propInstanceArray transform: its base record's)
    uint64_t own = 0;                       ///< the placement's own number: `guid`, or a transform's entry of `origGuidArray`
    uint32_t blit[8] = {};                  ///< prp2 `blitTextures`, as stored (0 = no swap; MapProp::blit)
    uint32_t blitCount = 0;
    std::vector<PropConstant> constants;    ///< prp2 `constants`, stored order
    uint32_t on = UINT32_MAX;               ///< what a stand holds: the stand's place in WorldScene::props
    uint32_t sound = 0;                     ///< a decoration's sound script, 0 = none (homestead_lookup.h play_pieces)
};

/// @brief A collision mesh in local space.
struct CollisionMesh {
    std::vector<float> verts;
    std::vector<uint32_t> indices;
    /// What each triangle is made of: an index into Extras::surfaces' attributes, kNoSurface = not said.
    /// One entry stands for the whole hull; empty = none stored.
    std::vector<uint16_t> surfaces;
};
/// @brief One placed collision mesh (docs/research/gw2-world-frame.md §7).
struct CollisionInstance {
    uint32_t mesh = 0;                      ///< index into Collision::meshes (= havk collision index)
    float world[16] = {};                   ///< column-major, hull-local -> map space
    std::string group;                      ///< "obs" | "prop" | "zone"
    uint32_t placement = 0;                 ///< index of the placement in its group's havk model array
    uint64_t token = 0;                     ///< "prop": the PropInstance::own of the prop it belongs to; 0 elsewhere
};

struct Collision { std::vector<CollisionMesh> meshes; std::vector<CollisionInstance> instances; };

/// @brief A river's centreline (`rive` chunk), as stored. Its shape: water_shape.h.
struct River {
    std::string name;                       ///< `name` as stored ("" where the version has none)
    std::vector<float> points;              ///< x,y,z triples, map space (up = -Z)
    uint64_t guid = 0;                      ///< WP07: `guid` as stored
    /// WP07: the `properties` bag and each reach's, raw (what the keys mean: gw2-proofs-maps.md §5).
    std::vector<castlemist::model::Extractor::MapRivers::Property> properties;
    std::vector<std::vector<castlemist::model::Extractor::MapRivers::Property>> reaches;
};

/// @brief The map's water as the dat describes it (docs/research/gw2-world-frame.md §6).
struct Water {
    /// The map-wide water plane: `watr` V1 `waterPlaneZ`, map-space z, on when
    /// waterFlags has bit 0; height 0 for a map with no `watr` chunk. It has no
    /// outline: the ground hides it where it is dry (gw2-proofs-maps.md §1).
    bool hasPlane = false;
    float planeZ = 0;
    uint32_t planeFlags = 0;                ///< `watr` V1 `waterFlags` as stored: 1 = plane, 2 = deep over cut ground
    /// `havk` `waterSurfaceZ` (collision versions 15+), map-space z.
    bool hasHavkSurfaceZ = false;
    float havkSurfaceZ = 0;
    uint32_t havkFlags = 0;                 ///< `havk` `flags`; bit 0: the game has water everywhere below `havkSurfaceZ`
    std::vector<castlemist::model::Extractor::MapWaterSurface> surfaces;   ///< `watr` V1 `waterSurfaces`
    std::vector<River> rivers;
    castlemist::model::Extractor::MapShore shore;
    /// `havk` waterVolumes, as stored: pools, and with flag bit 0 dry rooms in the sea (gw2-day-night.md).
    std::vector<castlemist::model::Extractor::MapWaterVolume> volumes;
    /// The rivers and the extra surfaces ready to draw, one for each entry above (build_water_shapes).
    std::vector<RiverShape> riverShapes;
    std::vector<WaterSurfaceShape> surfaceShapes;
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
    /// The `shex` chunk's file: the map's baked sun shadow (format/map_shadow.h). 0: the map has none.
    uint32_t shadowFile = 0;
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
///        strings and file slots by byte offset. Slots 56 / 64 hold the surface / underwater ambience sound
///        scripts (world/map_sounds.h; likely on all 1,560 map objects, the client's reader was not read).
struct MapDefObject {
    uint32_t dataId = 0;
    uint32_t mapField = 0;                          ///< the byte offset whose file slot is the map file (0 = unknown)
    std::vector<std::string> strings;               ///< the object's string slots, in order, and its code name
    std::vector<std::pair<uint32_t, uint32_t>> files;   ///< (field offset, fileId), in order
    uint32_t ambientSurface = 0, ambientUnderwater = 0;  ///< fields 56 / 64 (0 = none)
};

/// @brief A sound script bound to one placed prop (content type 108: the script's file slot at
///        offset 40, the prop's prp2 `guid` at offset 48). That the client plays the script at the
///        prop is likely; its reader was not read (docs/research/gw2-map-audio.md).
struct MapPropSound { uint64_t guid = 0; uint32_t script = 0; };

/// @brief A weather sound (content type 266: a sound script at offset 40 and the env audio
///        token that names it at offset 48; 8 objects in the archive).
struct MapWeatherSound { uint64_t token = 0; uint32_t script = 0; };

/// @brief WP13: the map's content objects, read once by the CLI (world-export) from the content packs or the
///        content map; empty when neither is available. `source` names where they came from.
struct MapDef {
    std::string source;                             ///< "contentPacks" | "contentMap" | "" (not read)
    std::vector<MapDefObject> objects;
    /// The prop sound objects (content type 108) whose prop id is a prop of this map, one per
    /// (prop, script) pair, in prop id order; and every weather sound object (type 266). Filled by
    /// world::read_map_content from the content packs only (soundsRead says it ran).
    std::vector<MapPropSound> propSounds;
    std::vector<MapWeatherSound> weatherSounds;
    size_t propSoundObjects = 0;                    ///< type-108 objects in the archive
    bool soundsRead = false;
    std::vector<uint32_t> cliApiMapIds;             ///< --api-map-id values, appended by the CLI
    std::vector<std::string> warnings;
};

/// @brief WP13: the map chunks read as stored (dcal, msn, area, audi, surf) and the env spawn lists.
struct MapExtras {
    castlemist::model::Extractor::MapDecals decals;
    std::vector<DecalLook> decalLooks;                ///< per decal: its colour, opacity and blend (decal_look.h)
    std::vector<DecalOnProp> decalProps;              ///< which decals print on which props, by model (decal_props)
    castlemist::model::Extractor::MapMission mission;
    castlemist::model::Extractor::MapAreas areas;
    castlemist::model::Extractor::MapAudio audio;
    castlemist::model::Extractor::MapSurfaces surfaces;
    castlemist::model::Extractor::MapEnvSpawns spawns;
};

/// @brief Animated content.
struct Motion { std::vector<uint32_t> animatedProps; };   ///< indices into props

/// @brief The piece of the map a scene was cut down to (map_piece.h).
struct MapPiece {
    float rect[4] = {0, 0, 0, 0};           ///< x0, y0, x1, y1 in the map's own numbers
    float shift[2] = {0, 0};                ///< the scene's x, y + this = the place in the map; 0 when nothing was moved
    float mapBounds[4] = {0, 0, 0, 0}; bool hasMapBounds = false;   ///< the whole map's, in its own numbers
};

/// @brief Everything known about one map.
struct WorldScene {
    uint32_t mapFileId = 0;
    std::string mapName;                    ///< the map's in-game name (format/map_names.h); "" = not known. Set by the exporters, not load_world
    uint32_t mapNameId = 0;                 ///< the map id that name belongs to (one file can serve several maps)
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
    std::optional<MapPiece> piece;          ///< set by cut_to_piece(): only this piece of the map is here
    std::vector<std::string> warnings;
};

} // namespace castlemist::world
