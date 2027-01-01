/// @file
/// @brief Loading a map into a WorldScene: load_world assembles terrain,
///        props, collision, zones, water and environment; the water and environment
///        steps are docs/research/gw2-world-frame.md §6.
/// @ingroup world
#pragma once

#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/world_scene.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::world {

/// @brief Everything attach_water reads from a map, as the Extractor parsed it.
struct WaterSources {
    castlemist::model::Extractor::MapWater watr;
    castlemist::model::Extractor::MapHavokWater havk;
    castlemist::model::Extractor::MapRivers rivers;
    castlemist::model::Extractor::MapShore shore;
    uint32_t envWaterPresets = 0;   ///< PackMapEnvDataWater entries in `env` (Extractor::countEnvWaterPresets)
};

/// @brief Fill `out.water` from parsed sources; the rules of attach_water,
///        without the dat. Replaces anything previously in `out.water`.
void build_water(const WaterSources& in, WorldScene& out);

/// @brief Fill `out.water` from the map's `watr`, `havk`, `rive` and `shor`
///        chunks, as stored (map space, up = -Z).
///
/// Reads the `watr` V1 water plane height and flags and its per-surface
/// outlines, the `havk` water surface height, river centrelines and shore
/// chains. As in the game, a map with no `watr` chunk has a water plane at
/// height 0, and one whose `waterFlags` lacks bit 0 has none
/// (docs/research/gw2-proofs-maps.md §1). What this does not read is named in
/// `out.warnings`: a V0 `watr` ("watr: V0 not read"), a chunk or struct the
/// template cannot read, river widths and materials, `havk` water volumes,
/// `env` water presets and the untested shore reader. Never throws for bad data.
/// Replaces anything previously in `out.water`. See build_water.
void attach_water(castlemist::model::Extractor& ex, WorldScene& out);

/// @brief Everything attach_environment reads from a map, as the Extractor parsed it.
struct EnvSources {
    castlemist::model::Extractor::MapSky sky;
    castlemist::model::Extractor::MapEnvLight light;
    castlemist::model::Extractor::MapEnvCounts counts;
    std::vector<castlemist::model::Extractor::MapEnvWater> water;   ///< dataGlobal water presets
};

/// @brief Fill `out.environment` from parsed sources; the rules of
///        attach_environment, without the dat.
///
/// Keeps the dataGlobal sky and the one auto lighting preset. Warns when
/// either is missing, and names what is not attached: the other dataGlobal
/// lighting presets and the per-zone `dataLocalArray` / `dataOverrideArray`
/// blocks (their own sky and lighting).
void build_environment(const EnvSources& in, WorldScene& out);

/// @brief Fill `out.environment`: the sky (parseMapSky) and the day light rig
///        (parseMapEnv with the auto preset: slot 0 when lit, else the brightest), with the
///        warnings of build_environment. Never throws for bad data.
void attach_environment(castlemist::model::Extractor& ex, WorldScene& out);

/// @brief Run one load step; an exception becomes the warning
///        "<name>: exception: <what>; section left empty" and the caller
///        carries on with the next step -- except DatIoError (dat_read.h),
///        which is rethrown: dat I/O failure is an error, not a warning.
void run_section(std::vector<std::string>& warnings, const char* name, const std::function<void()>& run);

/// @brief One "chunk <fourcc> v<ver> not read" warning per distinct chunk in
///        @p chunks (fourcc, version) that no section reads. The chunks that
///        are read: parm, trn, prp2, havk, watr, shor, rive, env, zon2, laye,
///        lght and cube (WP07: laye and lght were read before but listed as not read).
std::vector<std::string> unread_chunk_warnings(const std::vector<std::pair<std::string, uint16_t>>& chunks);

/// @brief WP07: every distinct (fourcc, version) of @p chunks in file order, with status "read" (a
///        load_world section reads it; owner "load_world") or "unread" (owner: the work package the
///        plan gives it, or ""). The manifest's `chunks` block.
std::vector<ChunkCoverage> chunk_coverage(const std::vector<std::pair<std::string, uint16_t>>& chunks);

/// @brief WP07: load_world switches; default-constructed, the behaviour before WP07.
struct LoadWorldOptions {
    /// --scatter-water-test: load the water before the zone scatter so the scatter's water test
    /// (pack flag 0x1000, UNPROVEN) runs. Off (the default): zones first, as before.
    bool scatterWaterTest = false;
};

/// @brief The warnings for a map that lacks a section's chunk: "props: no prp2
///        chunk; map has no props" and "collision: no havk chunk; map has no
///        collision". Such a map is valid; it is warned, never filled in.
///        (A map without terrain is warned by build_terrain.)
std::vector<std::string> absent_chunk_warnings(const std::vector<std::pair<std::string, uint16_t>>& chunks);

/// @brief Load a map packfile into a WorldScene.
///
/// Runs terrain, terrain materials, props, collision, zones, water and
/// environment, each in its own `try`: one failing leaves its part empty and
/// adds a named warning. The zones section (zones.h, build_zones) reads `zon2`
/// and links the havk `zoneModels` colliders, using the props and havk
/// placements the props and collision sections read; it appends zone-only
/// models to `models` after the prop models. `bounds` is `parm.rect` (§2). Every chunk in the packfile that no
/// section reads is listed as `"chunk <fourcc> v<ver> not read"`, a missing
/// `prp2` or `havk` chunk is warned (absent_chunk_warnings). Coordinates are
/// kept as stored: one map unit is one inch (world/frame.h, §1.3).
/// @throws DatIoError when the dat cannot be read, for the map file
///         ("file <id>: cannot read: ...") or any file a section reads (the
///         terrain's PIMG).
/// @throws std::runtime_error when @p tpl has no `types` ("struct template
///         missing 'types'", checked first), when the map file does not
///         decompress ("file <id>: cannot decompress: ..."), when @p mapFileId
///         is not in the dat, or when the file is not a map: no `trn`, `parm`,
///         `prp2` or `havk` chunk (`"file <id> is not a map packfile"`). Bad
///         map data never throws; a secondary file that does not decompress
///         or parse is a section warning.
WorldScene load_world(Gw2Dat& dat, uint32_t mapFileId, const nlohmann::json& tpl, const LoadWorldOptions& opts = {});

/// @brief The ground of a map alone, for a first picture while load_world reads the rest: `terrain` with its
///        materials and `bounds`, as load_world gives them; everything else is empty, the light too.
///
/// Reads only the start of the map file, up to the end of its `trn` chunk (3 to 5 MB of a 69 MB map: the
/// chunk comes second in the file, props and light last). May run beside load_world on the same @p dat.
/// @return std::nullopt for a map without terrain, and for anything that cannot be read: load_world says what.
std::optional<WorldScene> load_world_ground(Gw2Dat& dat, uint32_t mapFileId, const nlohmann::json& tpl);

/// @brief A compact JSON description of a scene (no geometry):
///        {map, bounds ([x0, y0, x1, y1] or null), terrain:{present,
///        chunks:[x, y], resolvedMaterials}, models, props, animatedProps,
///        collision:{meshes, instances}, zones:{present, placementsByType:
///        [t1, t2, t3], colliders:{entries, anchor, geometry, unlinked},
///        propCrossChecks, propDisagreements, instances: [collider, scatter,
///        density], scatter ("colliders" | "exact" |
///        "densityMatched")}, water:{plane, planeZ (null without
///        a plane), surfaces, rivers}, sky:{present, modes, clouds,
///        lightPresent}, warnings}. Counts only: no per-chunk materials and
///        no frame (map space as stored, frame.h).
nlohmann::json world_summary(const WorldScene& w);

} // namespace castlemist::world
