/// @file
/// @brief load_world: a map packfile into one WorldScene -- terrain, terrain
///        materials, props, collision, zones, water and environment, each a section
///        whose failure is a warning, with the water and environment steps
///        (docs/research/gw2-world-frame.md §6), the error policy and the
///        summary the CLI prints.
/// @ingroup world

#include "castlemist/world/load_world.h"

#include "castlemist/core/packfile.h"
#include "castlemist/world/collision.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/decal_mesh.h"
#include "castlemist/world/props.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/zone_tint.h"
#include "castlemist/world/zones.h"
#include "castlemist/world/zone_scatter.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::world {

namespace {

/// @brief `v` with no trailing zeros ("0", "-12.5").
std::string num(float v) {
    std::string s = std::to_string(v);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

/// The baked shadow the `shex` chunk of a map names (PackMapShadowExtV1 {filename, shadowDims}), or 0.
uint32_t read_shadow_file(const std::vector<uint8_t>& map) {
    castlemist::core::PackfileReader r;
    size_t root = 0;
    return castlemist::core::open_chunk(map, "shex", r, root) ? r.fileref(root) : 0;
}

} // namespace

void build_water(const WaterSources& in, WorldScene& out) {
    Water w;
    std::vector<std::string>& warn = out.warnings;

    // watr (§6.1). V0 stores waterFoamData/waterChunks, which nothing reads.
    if (!in.watr.problem.empty()) warn.push_back("watr: " + in.watr.problem);
    if (in.watr.chunk && in.watr.problem.empty() && !in.watr.hasSurfacesField)
        warn.push_back("watr: V0 not read (version " + std::to_string(in.watr.version) +
                       ": no waterSurfaces field; its waterChunks/waterFoamData are not decoded)");
    // The game (gw2-proofs-maps.md §1): waterFlags bit 0 turns the plane on, at waterPlaneZ and with no edge.
    // A map with no watr chunk gets one at height 0.
    if (in.watr.hasPlane) {
        w.hasPlane = (in.watr.flags & 1u) != 0;
        w.planeZ = in.watr.planeZ;
        w.planeFlags = in.watr.flags;
        if (!w.hasPlane) warn.push_back("watr: waterFlags " + std::to_string(in.watr.flags) + ": this map has no water plane");
    } else if (!in.watr.chunk && in.watr.problem.empty()) {
        w.hasPlane = true;
        w.planeFlags = 1;
    }
    w.surfaces = in.watr.surfaces;

    // havk (§6.1).
    if (in.havk.hasSurfaceZ) {
        w.hasHavkSurfaceZ = true;
        w.havkSurfaceZ = in.havk.surfaceZ;
        w.havkFlags = in.havk.flags;
    }
    if (w.hasPlane && w.hasHavkSurfaceZ && w.planeZ != w.havkSurfaceZ)
        warn.push_back("water: watr waterPlaneZ " + num(w.planeZ) + " differs from havk waterSurfaceZ " +
                       num(w.havkSurfaceZ) + "; both kept, which one the game draws is UNPROVEN");
    // WP07: the waterVolumes are read by field name (guid, name, flags, verticalRange, vertices) and kept as
    // stored: pools and dry rooms (docs/research/gw2-day-night.md, "Under water"). The export's warning keeps its words.
    w.volumes = in.havk.volumes;
    if (in.havk.waterVolumes && w.volumes.size() != in.havk.waterVolumes)
        warn.push_back("havk: " + std::to_string(in.havk.waterVolumes - std::min<size_t>(in.havk.waterVolumes, w.volumes.size())) +
                       " of " + std::to_string(in.havk.waterVolumes) + " waterVolumes not read");
    if (!w.volumes.empty())
        warn.push_back("havk: " + std::to_string(w.volumes.size()) +
                       " waterVolumes read as stored (named polygons with a vertical range); what they drive is UNPROVEN");

    // rive (§6.3). WP07: guid and the properties bags (river and reaches) kept raw.
    for (const auto& r : in.rivers.rivers) {
        River rv;
        rv.name = r.name;
        rv.points = r.points;
        rv.guid = r.guid;
        rv.properties = r.properties;
        rv.reaches = r.reaches;
        w.rivers.push_back(std::move(rv));
    }
    if (in.rivers.droppedPoints)
        warn.push_back("rive: " + std::to_string(in.rivers.droppedPoints) +
                       " rivers' points not read (element size is not 12 bytes / float3)");

    // shor (§6.4).
    w.shore = in.shore;
    if (w.shore.present)
        warn.push_back("shor: " + std::to_string(w.shore.chains.size()) +
                       " shore chains read by the game's own field names, UNPROVEN on real data "
                       "(no map of the archive has a shor chunk)");

    // env (§6.5).
    if (in.envWaterPresets)
        warn.push_back("env: " + std::to_string(in.envWaterPresets) +
                       " water presets in all env blocks; the dataGlobal ones are in environment.water, the per-zone ones are not read");

    out.water = std::move(w);
}

void attach_water(castlemist::model::Extractor& ex, WorldScene& out) {
    WaterSources in;
    // Each reader is independent: a failure in one is named and the rest still load.
    // Each warning starts with the chunk it is about ("watr: not read: ...").
    auto guarded = [&](const char* what, auto&& read) {
        try {
            read();
        } catch (const std::exception& e) {
            out.warnings.push_back(std::string(what) + " not read: " + e.what());
        }
    };
    guarded("watr:", [&] { in.watr = ex.parseWater(); });
    guarded("havk: water", [&] { in.havk = ex.parseHavokWater(); });
    guarded("rive:", [&] { in.rivers = ex.parseRivers(); });
    guarded("shor:", [&] { in.shore = ex.parseShore(); });
    guarded("env: water presets", [&] { in.envWaterPresets = ex.countEnvWaterPresets(); });
    build_water(in, out);
}

void build_environment(const EnvSources& in, WorldScene& out) {
    Environment env;
    env.sky = in.sky;
    env.light = in.light;
    env.water = in.water;
    if (!env.sky.present) out.warnings.push_back("environment: no sky (no env chunk or no dataGlobal)");
    if (!env.light.present) out.warnings.push_back("environment: no light rig (no readable lighting preset)");
    if (env.water.empty())
        out.warnings.push_back("environment: no dataGlobal water presets; the view draws flat water");
    else
        out.warnings.push_back("environment: " + std::to_string(env.water.size()) +
                               " dataGlobal water presets kept as stored; the view pairs water preset k with the "
                               "chosen lighting preset k (presetIndex " + std::to_string(env.light.presetIndex) +
                               "), UNPROVEN (note §6)");
    const uint32_t otherPresets = in.counts.lightingPresets > 1 ? in.counts.lightingPresets - 1 : 0;
    const uint32_t zones = in.counts.localBlocks + in.counts.overrideBlocks;
    if (otherPresets || zones)
        out.warnings.push_back("environment: " + std::to_string(otherPresets) +
                               " other dataGlobal lighting presets and " + std::to_string(zones) +
                               " per-zone blocks (" + std::to_string(in.counts.localBlocks) + " dataLocalArray, " +
                               std::to_string(in.counts.overrideBlocks) +
                               " dataOverrideArray: their own sky and lighting) not attached; only the dataGlobal "
                               "sky and the day lighting preset are");
    out.environment = std::move(env);
}

void attach_environment(castlemist::model::Extractor& ex, WorldScene& out) {
    EnvSources in;
    try {
        in.sky = ex.parseMapSky();
    } catch (const std::exception& e) {
        out.warnings.push_back(std::string("environment: sky not read: ") + e.what());
    }
    try {
        in.light = ex.parseMapEnv();   // auto preset: the day rig
    } catch (const std::exception& e) {
        out.warnings.push_back(std::string("environment: light not read: ") + e.what());
    }
    try {
        in.counts = ex.countEnv();
    } catch (const std::exception& e) {
        out.warnings.push_back(std::string("environment: preset and zone counts not read: ") + e.what());
    }
    try {
        in.water = ex.parseMapEnvWater();
    } catch (const std::exception& e) {
        out.warnings.push_back(std::string("environment: water presets not read: ") + e.what());
    }
    build_environment(in, out);
}

void run_section(std::vector<std::string>& warnings, const char* name, const std::function<void()>& run) {
    try {
        run();
    } catch (const DatIoError&) {
        throw;   // dat I/O failure is an error everywhere, never a section warning
    } catch (const std::exception& what) {
        warnings.push_back(std::string(name) + ": exception: " + what.what() + "; section left empty");
    }
}

namespace {

// The chunks the sections read, by the findChunk calls of their readers: parm and trn
// (parseTerrain, parseTerrainMaterials), prp2 (parseMapProps), havk (parseHavok,
// parseHavokWater), watr, shor, rive (parseWater, parseShore, parseRivers), env
// (parseMapSky, parseMapEnv, countEnv, countEnvWaterPresets), zon2 (parseZon2), and
// (WP07) laye (parseMapLayers), lght (parseMapLights) and cube (parseMapCubeMaps).
const std::set<std::string>& read_chunks() {
    // WP13: dcal (parseMapDecals), msn (parseMapMission), area (parseMapAreas), audi (parseMapAudio) and surf
    // (parseMapSurfaces, report-only).
    static const std::set<std::string> kRead = {"parm", "trn",  "prp2", "havk", "watr", "shor", "rive", "env",
                                                "zon2", "laye", "lght", "cube", "dcal", "msn",  "area", "audi",
                                                "surf"};
    return kRead;
}

} // namespace

std::vector<ChunkCoverage> chunk_coverage(const std::vector<std::pair<std::string, uint16_t>>& chunks) {
    // The plan's owners for chunks nobody reads yet (docs/superpowers/plans/2026-11-19-exhaustive-importer.md):
    // WP13 reads dcal, msn, area, audi and (report-only) surf (now in kRead, so "load_world"). The rest have no owner.
    static const std::map<std::string, std::string> kOwner = {
        {"dcal", "WP13"}, {"msn", "WP13"}, {"area", "WP13"}, {"audi", "WP13"}, {"surf", "WP13"}};
    std::vector<ChunkCoverage> out;
    std::set<std::pair<std::string, uint16_t>> seen;
    for (const auto& [fourcc, ver] : chunks) {
        if (!seen.insert({fourcc, ver}).second) continue;
        ChunkCoverage c;
        c.fourcc = fourcc;
        c.version = ver;
        c.status = read_chunks().count(fourcc) ? "read" : "unread";
        if (c.status == "read") c.owner = "load_world";
        else if (const auto it = kOwner.find(fourcc); it != kOwner.end()) c.owner = it->second;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<std::string> unread_chunk_warnings(const std::vector<std::pair<std::string, uint16_t>>& chunks) {
    const std::set<std::string>& kRead = read_chunks();
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const auto& [fourcc, ver] : chunks) {
        if (kRead.count(fourcc)) continue;
        std::string line = "chunk " + fourcc + " v" + std::to_string(ver) + " not read";
        if (seen.insert(line).second) out.push_back(std::move(line));
    }
    return out;
}

std::vector<std::string> absent_chunk_warnings(const std::vector<std::pair<std::string, uint16_t>>& chunks) {
    // The spec: a map with no terrain or no props is valid, and warned. Terrain
    // says so itself (build_terrain); props and collision have no reader of
    // their own that could, so the chunk list does.
    auto has = [&](const char* fourcc) {
        return std::any_of(chunks.begin(), chunks.end(), [&](const auto& c) { return c.first == fourcc; });
    };
    std::vector<std::string> out;
    if (!has("prp2")) out.push_back("props: no prp2 chunk; map has no props");
    if (!has("havk")) out.push_back("collision: no havk chunk; map has no collision");
    return out;
}

namespace {

// load_world's first two sections, load_world_ground's only ones.
void read_terrain(castlemist::model::Extractor& ex, WorldScene& w) {
    const castlemist::model::Extractor::MapTerrain trn = ex.parseTerrain();
    w.terrain = build_terrain(trn, w.warnings);
    if (trn.hasRect) {   // bounds = parm.rect as stored (§2); build_terrain warns when there is none
        std::copy(trn.rect, trn.rect + 4, w.bounds);
        w.hasBounds = true;
    }
}

void read_terrain_materials(castlemist::model::Extractor& ex, Gw2Dat& dat, const nlohmann::json& tpl, WorldScene& w) {
    if (!w.terrain.present) return;
    resolve_terrain_materials(w.terrain, ex.parseTerrainMaterials(), dat, tpl, w.warnings);
}

/// Where the `trn` chunk of the packfile that starts with @p head ends; 0 when its header is not in @p head.
size_t terrain_end(const std::vector<uint8_t>& head) {
    if (head.size() < 8 || head[0] != 'P' || head[1] != 'F') return 0;
    uint16_t at = 0;
    std::memcpy(&at, &head[6], sizeof at);
    size_t pos = at;
    while (pos + 8 <= head.size()) {
        uint32_t size = 0;
        std::memcpy(&size, &head[pos + 4], sizeof size);
        const size_t end = pos + 8 + size;
        if (std::memcmp(&head[pos], "trn", 4) == 0) return end;
        pos = end;
    }
    return 0;
}

} // namespace

std::optional<WorldScene> load_world_ground(Gw2Dat& dat, uint32_t mapFileId, const nlohmann::json& tpl) {
    constexpr size_t kHead = 64 * 1024;   // parm, a few hundred bytes, is all that comes before trn
    try {
        const auto head = read_file_bytes(dat, mapFileId, kHead);
        const size_t end = head ? terrain_end(*head) : 0;
        if (end == 0) return std::nullopt;
        const auto bytes = read_file_bytes(dat, mapFileId, end);
        if (!bytes || bytes->size() < end) return std::nullopt;
        castlemist::model::Extractor ex(*bytes, tpl);
        WorldScene w;
        w.mapFileId = mapFileId;
        read_terrain(ex, w);
        if (!w.terrain.present) return std::nullopt;
        run_section(w.warnings, "terrain materials", [&] { read_terrain_materials(ex, dat, tpl, w); });
        return w;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

WorldScene load_world(Gw2Dat& dat, uint32_t mapFileId, const nlohmann::json& tpl, const LoadWorldOptions& opts) {
    using Ex = castlemist::model::Extractor;
    const std::string id = std::to_string(mapFileId);

    // A template problem is its own error, checked before anything is read.
    if (!tpl.is_object() || !tpl.contains("types") || !tpl["types"].is_object())
        throw std::runtime_error("struct template missing 'types'");

    // A read failure is a DatIoError ("file <id>: cannot read: ..."); a map
    // file that does not decompress is an error too, with its own message.
    // Neither is "not a map".
    std::optional<std::vector<uint8_t>> found;
    try {
        found = read_file_bytes(dat, mapFileId);
    } catch (const DatIoError&) {
        throw;
    } catch (const std::exception& what) {
        throw std::runtime_error("file " + id + ": cannot decompress: " + what.what());
    }
    if (!found) throw std::runtime_error("file " + id + " is not in the dat");
    const std::vector<uint8_t> bytes = std::move(*found);

    std::unique_ptr<Ex> ex;
    try {
        ex = std::make_unique<Ex>(bytes, tpl);   // throws "not a PF packfile" for anything else
    } catch (const std::exception&) {
        throw std::runtime_error("file " + id + " is not a map packfile");
    }
    const std::vector<std::pair<std::string, uint16_t>> chunks = ex->chunkList();

    // A file with none of the chunks a map is made of is not a map.
    auto has = [&](const char* fourcc) {
        return std::any_of(chunks.begin(), chunks.end(), [&](const auto& c) { return c.first == fourcc; });
    };
    if (!has("trn") && !has("parm") && !has("prp2") && !has("havk"))
        throw std::runtime_error("file " + id + " is not a map packfile");

    WorldScene w;
    w.mapFileId = mapFileId;
    // One failing section leaves its part empty and is named; the rest still load.
    auto section = [&](const char* name, const std::function<void()>& run) { run_section(w.warnings, name, run); };

    section("terrain", [&] { read_terrain(*ex, w); });
    section("terrain materials", [&] { read_terrain_materials(*ex, dat, tpl, w); });
    // The props and havk placements are kept for the zones section's link (zones.h).
    std::vector<Ex::MapProp> props;
    Ex::MapHavok havok;
    // A chunk that is present but whose reader returns nothing (no template root for its
    // version) is named, not counted as read.
    section("props", [&] {
        props = ex->parseMapProps();
        if (has("prp2") && props.empty()) w.warnings.push_back("props: prp2 chunk present but no props were read");
        build_props(props, w);
    });
    section("collision", [&] {
        havok = ex->parseHavok();
        if (has("havk") && !havok.present) w.warnings.push_back("collision: havk chunk present but not read");
        build_collision(havok, w);
    });
    // WP07 --scatter-water-test (default off): water before the zone scatter, so the scatter's water test
    // (pack flag 0x1000, UNPROVEN) has a water height. Off keeps the old order: zones, then water.
    w.scatterWaterTest = opts.scatterWaterTest;
    if (opts.scatterWaterTest) {
        section("water", [&] { attach_water(*ex, w); build_water_shapes(w); });
        w.warnings.push_back("zone: --scatter-water-test: water loaded before the zone scatter, so its water test "
                             "(pack flag 0x1000) runs; UNPROVEN, off by default");
    }
    section("zones", [&] {
        build_zones(ex->parseZon2(), havok, props, w);
        read_zone_layer_materials(dat, tpl, w.zones);
        // Phase 2 (world foliage spec D5): the placements without a collider, by the rule in force.
        scatter_instances(w, zone_scatter_rule_in_force());
    });
    if (!opts.scatterWaterTest) section("water", [&] { attach_water(*ex, w); build_water_shapes(w); });
    section("environment", [&] { attach_environment(*ex, w); });
    section("layers", [&] {
        w.environment.layers = ex->parseMapLayers();
        if (has("laye") && !w.environment.layers.present) w.warnings.push_back("layers: laye chunk present but not read");
    });
    section("lights", [&] {
        w.environment.lights = ex->parseMapLights();
        if (has("lght") && !w.environment.lights.present) w.warnings.push_back("lights: lght chunk present but not read");
        const auto& L = w.environment.lights;
        if (L.present)
            w.warnings.push_back("lights: " + std::to_string(L.lights.size()) + " point/spot lights in " +
                                 std::to_string(L.groups.size()) + " groups, " + std::to_string(L.portals.size()) +
                                 " portal and " + std::to_string(L.volumes.size()) +
                                 " volume lights read as stored; colour byte order (read B, G, R) and the flag bits "
                                 "beyond 2, 0x20 and 0x40 are UNPROVEN");
    });
    section("shadow", [&] { w.environment.shadowFile = read_shadow_file(bytes); });
    // WP07: the map's own cubemap samples (cube chunk), as stored.
    section("cubemaps", [&] {
        w.environment.cubemaps = ex->parseMapCubeMaps();
        const auto& C = w.environment.cubemaps;
        if (has("cube") && !C.present) w.warnings.push_back("cubemaps: cube chunk present but not read");
        if (C.present)
            w.warnings.push_back("cubemaps: " + std::to_string(C.samples.size()) + " cube samples and " +
                                 std::to_string(C.params.size()) + " params read as stored (cube v" +
                                 std::to_string(C.version) + "); which params a sample uses and the "
                                 "default/script/hiRes choice are UNPROVEN");
    });
    // WP13: the map chunks dcal, msn, area, audi, surf and the env spawn lists, as stored (meanings UNPROVEN).
    section("decals", [&] {
        auto& D = w.extras.decals;
        D = ex->parseMapDecals();
        if (has("dcal") && !D.present) w.warnings.push_back("decals: dcal chunk present but not read");
        if (D.present) {
            w.extras.decalLooks = read_decal_looks(dat, tpl, D.decals);
            w.extras.decalProps = decal_props(w);
            size_t drawn = 0, noSurface = 0, hidden = 0, bad = 0;
            std::map<std::string, size_t> unknown;
            for (size_t k = 0; k < D.decals.size(); ++k) switch (decal_skip(D.decals[k])) {
                case DecalSkip::None:
                    if (w.extras.decalLooks[k].ok) ++drawn;
                    else ++unknown["shader " + std::to_string(D.decals[k].material) + ": " + w.extras.decalLooks[k].why];
                    break;
                case DecalSkip::NoSurface: ++noSurface; break;
                case DecalSkip::Hidden: ++hidden; break;
                default: ++bad; break;
                }
            w.warnings.push_back("decals: " + std::to_string(drawn) + " of " + std::to_string(D.decals.size()) + " drawn (dcal v" +
                                 std::to_string(D.version) + "); " + std::to_string(noSurface) +
                                 " are set to print on neither ground nor props, " + std::to_string(hidden) + " start hidden, " +
                                 std::to_string(bad) + " have numbers or a projection that cannot be used");
            for (const auto& [why, n] : unknown)
                w.warnings.push_back("decals: " + std::to_string(n) + " not drawn: " + why);
        }
    });
    section("interest points", [&] {
        auto& M = w.extras.mission;
        M = ex->parseMapMission();
        if (has("msn") && !M.present) w.warnings.push_back("interest points: msn chunk present but not read");
        if (M.present)
            w.warnings.push_back("interest points: " + std::to_string(M.points.size()) +
                                 " msn interestPoint entries read as stored (position, forward, description); what "
                                 "they mark in game is UNPROVEN (waypoints, vistas and hearts are not in this chunk)");
    });
    section("areas", [&] {
        auto& A = w.extras.areas;
        A = ex->parseMapAreas();
        if (has("area") && !A.present) w.warnings.push_back("areas: area chunk present but not read");
        if (A.present)
            w.warnings.push_back("areas: " + std::to_string(A.areas.size()) + " areas and " +
                                 std::to_string(A.tools.size()) +
                                 " areaTools read as stored; type, floor, flags and the polygon / volume semantics are UNPROVEN");
    });
    section("audio", [&] {
        auto& U = w.extras.audio;
        U = ex->parseMapAudio();
        if (has("audi") && !U.present) w.warnings.push_back("audio: audi chunk present but not read");
        if (U.present) {
            const int slots = (U.ambientDaySurface != 0) + (U.ambientDayUnderwater != 0) + (U.ambientNightSurface != 0) +
                              (U.ambientNightUnderwater != 0);
            w.warnings.push_back("audio: audi v" + std::to_string(U.version) + " read: " + std::to_string(slots) +
                                 " of 4 ambient slots, " + std::to_string(U.regions.size()) + " audio regions, " +
                                 std::to_string(U.deps.size()) +
                                 " deps; regionType, overrideMode, flags and the region shape rule are UNPROVEN");
        }
    });
    section("surfaces", [&] {
        auto& F = w.extras.surfaces;
        F = ex->parseMapSurfaces();
        if (has("surf") && !F.present) w.warnings.push_back("surfaces: surf chunk present but not read");
        if (F.present)
            w.warnings.push_back("surfaces: surf v" + std::to_string(F.version) + " read report-only: " +
                                 std::to_string(F.attributes.size()) + " attributes, " +
                                 std::to_string(F.terrainOverrides) + " terrain and " + std::to_string(F.propOverrides) +
                                 " prop overrides (the per-chunk bit arrays are not decoded; sound token -> AMSP UNPROVEN)");
    });
    section("env spawns", [&] {
        auto& P = w.extras.spawns;
        P = ex->parseMapEnvSpawns();
        size_t groups = 0, models = 0, tokens = 0;
        for (const auto& b : P.blocks) {
            groups += b.groups.size();
            tokens += b.audio.size();
            for (const auto& g : b.groups) models += g.size();
        }
        if (P.present)
            w.warnings.push_back("env spawns: " + std::to_string(groups) + " spawn groups (" + std::to_string(models) +
                                 " spawn models) and " + std::to_string(tokens) + " env audio tokens in " +
                                 std::to_string(P.blocks.size()) +
                                 " env blocks, read as stored; what the client spawns from them is UNPROVEN");
    });
    w.chunks = chunk_coverage(chunks);

    for (std::string& line : absent_chunk_warnings(chunks)) w.warnings.push_back(std::move(line));
    for (std::string& line : unread_chunk_warnings(chunks)) w.warnings.push_back(std::move(line));

    return w;
}

nlohmann::json world_summary(const WorldScene& w) {
    using nlohmann::json;
    json j;
    j["map"] = w.mapFileId;
    j["bounds"] = w.hasBounds ? json::array({w.bounds[0], w.bounds[1], w.bounds[2], w.bounds[3]}) : json(nullptr);
    size_t resolved = 0;
    for (const auto& c : w.terrain.chunks) resolved += c.material.resolved;
    j["terrain"] = {{"present", w.terrain.present},
                    {"chunks", json::array({w.terrain.chunksX, w.terrain.chunksY})},
                    {"resolvedMaterials", resolved}};
    j["models"] = w.models.size();
    j["props"] = w.props.size();
    j["animatedProps"] = w.motion.animatedProps.size();
    j["collision"] = {{"meshes", w.collision.meshes.size()}, {"instances", w.collision.instances.size()}};
    {
        const ZoneScatter& z = w.zones;
        size_t byType[3] = {0, 0, 0};
        for (const ZonePlacement& p : z.placements)
            if (p.layer < z.layers.size() && z.layers[p.layer].type >= 1 && z.layers[p.layer].type <= 3)
                ++byType[z.layers[p.layer].type - 1];
        size_t bySource[3] = {0, 0, 0};   // Collider, Scatter, Density
        for (const ZoneInstance& i : z.instances)
            if (size_t(i.source) < 3) ++bySource[size_t(i.source)];
        const char* scatter = z.mode == ZoneScatterMode::Exact            ? "exact"
                              : z.mode == ZoneScatterMode::DensityMatched ? "densityMatched"
                                                                          : "colliders";
        j["zones"] = {{"present", z.present},
                      {"placementsByType", json::array({byType[0], byType[1], byType[2]})},
                      {"paintedPages", z.paintedPages},
                      {"paintedPlacements", z.paintedPlacements},
                      {"colliders",
                       {{"entries", z.colliderEntries},
                        {"anchor", z.zonePlacementsLinked},
                        {"geometry", z.collidersLinkedByGeometry},
                        {"unlinked", z.collidersUnlinked}}},
                      {"propCrossChecks", z.propCrossChecks},
                      {"propDisagreements", z.propDisagreements},
                      {"instances", json::array({bySource[0], bySource[1], bySource[2]})},
                      {"scatter", scatter}};
    }
    j["water"] = {{"plane", w.water.hasPlane},
                  {"planeZ", w.water.hasPlane ? json(w.water.planeZ) : json(nullptr)},
                  {"surfaces", w.water.surfaces.size()},
                  {"rivers", w.water.rivers.size()}};
    {   // WP13
        const auto& X = w.extras;
        size_t decalMeshes = 0, spawnGroups = 0;
        for (const auto& d : X.decals.decals) decalMeshes += (!d.positions.empty() && d.indices.size() >= 3) ? 1 : 0;
        for (const auto& b : X.spawns.blocks) spawnGroups += b.groups.size();
        j["extras"] = {{"decals", X.decals.decals.size()}, {"decalMeshes", decalMeshes},
                       {"interestPoints", X.mission.points.size()}, {"areas", X.areas.areas.size()},
                       {"audio", {{"present", X.audio.present}, {"regions", X.audio.regions.size()}, {"deps", X.audio.deps.size()},
                                  {"ambient", {X.audio.ambientDaySurface, X.audio.ambientDayUnderwater,
                                               X.audio.ambientNightSurface, X.audio.ambientNightUnderwater}}}},
                       {"surfaces", X.surfaces.attributes.size()}, {"spawnGroups", spawnGroups},
                       {"envBlocksWithSpawnsOrAudio", X.spawns.blocks.size()}};
    }
    j["sky"] = {{"present", w.environment.sky.present}, {"modes", w.environment.sky.modes.size()},
                {"clouds", w.environment.sky.clouds.size()}, {"lightPresent", w.environment.light.present}};
    j["warnings"] = w.warnings;
    return j;
}

} // namespace castlemist::world
