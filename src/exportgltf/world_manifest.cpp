/// @file
/// @brief The world export's manifest.json v1 (world_manifest.h; spec
///        docs/superpowers/specs/2026-10-15-world-export-design.md
///        "manifest.json (version 1)", D3, D5, D7).

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/world_manifest.h"
#include "castlemist/exportgltf/world_lods.h"

#include "castlemist/exportgltf/world_cell.h"
#include "castlemist/exportgltf/world_export.h"
#include "castlemist/exportgltf/world_probe.h"
#include "castlemist/exportgltf/world_unity_terrain.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/terrain_blend.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/map_light.h"
#include "castlemist/world/surface_rules.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_bake.h"
#include "castlemist/world/zone_scatter.h"
#include "long_path.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <unordered_map>

#ifndef CASTLEMIST_VERSION_STRING
#define CASTLEMIST_VERSION_STRING "unknown"
#endif

namespace castlemist::exportgltf {

using nlohmann::json;
namespace cw = castlemist::world;

namespace {

bool finite_all(const float* v, size_t n) {
    for (size_t k = 0; k < n; ++k)
        if (!std::isfinite(v[k])) return false;
    return true;
}

json vec(const float* v, size_t n) {
    json a = json::array();
    for (size_t k = 0; k < n; ++k) a.push_back(v[k]);
    return a;
}

json str_or_null(const std::string& s) { return s.empty() ? json(nullptr) : json(s); }

/// WP07: a 64-bit id (guid, envID, qword value) as a decimal string, so no double-based JSON reader rounds it.
json u64_str(uint64_t v) { return std::to_string(v); }

/// A fileId, or null for 0.
json file_or_null(uint32_t f) { return f ? json(f) : json(nullptr); }

/// Rows of the 3x3 matrix of a frame.h vector conversion (row i = output axis i).
json conversion_rows(void (*conv)(const float*, float*)) {
    float cols[3][3];
    for (int j = 0; j < 3; ++j) {
        float e[3] = {0, 0, 0};
        e[j] = 1;
        conv(e, cols[j]);
    }
    json rows = json::array();
    for (int i = 0; i < 3; ++i) rows.push_back({int(cols[0][i]), int(cols[1][i]), int(cols[2][i])});
    return rows;
}

/// The JSON path of the first non-finite number under @p v, or "" when every number is finite.
std::string first_non_finite(const json& v, const std::string& path) {
    if (v.is_number_float()) return std::isfinite(v.get<double>()) ? std::string() : (path.empty() ? "<root>" : path);
    if (v.is_object()) {
        for (auto it = v.begin(); it != v.end(); ++it) {
            std::string p = first_non_finite(it.value(), path.empty() ? it.key() : path + "." + it.key());
            if (!p.empty()) return p;
        }
    } else if (v.is_array()) {
        for (size_t k = 0; k < v.size(); ++k) {
            std::string p = first_non_finite(v[k], path + "[" + std::to_string(k) + "]");
            if (!p.empty()) return p;
        }
    }
    return {};
}

/// Spec W6: an optional block holding a non-finite number is written as null,
/// with a warning naming the field. Returns the block (or null).
json finite_or_null(json block, const std::string& name, std::vector<std::string>& warnings) {
    const std::string bad = first_non_finite(block, name);
    if (bad.empty()) return block;
    warnings.push_back("manifest: non-finite number at " + bad + "; " + name + " written as null");
    return nullptr;
}

/// Three finite numbers from a JSON array, or false.
bool finite_vec3(const json& a, float out[3]) {
    if (!a.is_array() || a.size() != 3) return false;
    for (size_t k = 0; k < 3; ++k) {
        if (!a[k].is_number()) return false;
        out[k] = a[k].get<float>();
        if (!std::isfinite(out[k])) return false;
    }
    return true;
}

/// uvScroll entries with only the schema's keys; `unit` is always the const.
/// An entry without a string material, a non-negative integer uvIndex and two
/// finite scroll numbers is dropped with a warning.
json uv_scroll_json(const ManifestModel& m, std::vector<std::string>& warnings) {
    json uv = json::array();
    if (!m.uvScroll.is_array()) return uv;
    for (const json& e : m.uvScroll) {
        const bool ok = e.is_object() && e.contains("material") && e["material"].is_string() && e.contains("uvIndex") &&
                        e["uvIndex"].is_number_integer() && e["uvIndex"].get<int64_t>() >= 0 && e.contains("scroll") &&
                        e["scroll"].is_array() && e["scroll"].size() == 2 && e["scroll"][0].is_number() &&
                        e["scroll"][1].is_number() && std::isfinite(e["scroll"][0].get<double>()) &&
                        std::isfinite(e["scroll"][1].get<double>());
        if (!ok) {
            warnings.push_back("models: fileId " + std::to_string(m.fileId) + ": a malformed uvScroll entry dropped");
            continue;
        }
        uv.push_back({{"material", e["material"]}, {"uvIndex", e["uvIndex"]}, {"scroll", e["scroll"]},
                      {"unit", "per second, UNPROVEN"}});
    }
    return uv;
}

json model_json(const ManifestModel& m, std::vector<std::string>& warnings) {
    json j = {{"index", m.index},
              {"fileId", m.fileId},
              {"folder", str_or_null(m.folder)},
              {"glb", str_or_null(m.glb)},
              {"fbx", nullptr},
              {"materials", str_or_null(m.materials)},
              {"sounds", str_or_null(m.sounds)},
              {"triangles", m.triangles},
              {"textureBytes", m.textureBytes},
              {"clips", m.clips},
              {"darkDecalMaterials", m.darkDecalMaterials},
              {"uvScroll", uv_scroll_json(m, warnings)},
              {"status", m.ok ? "ok" : (m.empty ? "empty" : "failed")}};
    if (m.lods.is_object()) j["lods"] = m.lods;
    if (!m.materialKeys.empty()) j["materialKeys"] = m.materialKeys;   // Task 15d
    if (!m.looks.empty()) j["looks"] = m.looks;
    if (!m.permutation.empty()) j["permutation"] = m.permutation;
    if (!m.colorMaterials.empty()) j["colorMaterials"] = m.colorMaterials;
    if (m.colorLayers.is_array() && !m.colorLayers.empty()) j["colorLayers"] = m.colorLayers;
    if (m.hiddenParts.is_object()) j["hiddenParts"] = m.hiddenParts;
    if (!m.ok || !m.error.empty()) j["error"] = m.error;
    return j;
}

/// Whether the terrain has chunks in the cell's rect and every tile of them is a hole.
template <class Cell>
bool cell_ground_all_cut(const cw::Terrain& t, const Cell& cell) {
    bool any = false;
    for (const cw::TerrainChunk& c : t.chunks) {
        if (c.cx < cell.cx0 || c.cx >= cell.cx0 + cell.w || c.cy < cell.cy0 || c.cy >= cell.cy0 + cell.h) continue;
        any = true;
        for (int j = 0; j + 1 < c.samples; ++j)
            for (int i = 0; i + 1 < c.samples; ++i)
                if (!cw::terrain_tile_is_hole(c, i, j)) return false;
    }
    return any;
}

json terrain_json(const cw::Terrain& t, const cw::ChunkRegion& r, float fallbackRepeats, std::vector<std::string>& warnings) {
    if (!t.present || t.chunks.empty()) return {{"present", false}};
    const cw::TerrainChunk& k = t.chunks.front();
    json region = r.whole() ? json{0, 0, t.chunksX - 1, t.chunksY - 1} : json{r.cx0, r.cy0, r.cx1, r.cy1};
    json j = {{"present", true},
              {"chunksX", t.chunksX},
              {"chunksY", t.chunksY},
              {"segments", std::max(0, k.samples - 1)},
              {"region", region}};
    const float size[2] = {k.rect[2] - k.rect[0], k.rect[3] - k.rect[1]};
    if (finite_all(size, 2))
        j["chunkSize"] = vec(size, 2);
    else
        warnings.push_back("manifest: non-finite number at terrain.chunkSize; chunkSize left out");
    // WP07: the hole diagnostics. Every hole is a whole chunk the client leaves out (chunkFlags & 6: bit 2 not
    // drawn, bit 4 no terrain collider; read from the client, docs/research/gw2-terrain-to-unity.md
    // §1.6): ruleStatus "READ", status "client-rule". transferDefault stays "skip": whether the
    // terrain-project transfer now takes them is the owner's call.
    const cw::TerrainHoleStats& hs = t.holeStats;
    json flags = json::array();
    for (const auto& [v, n] : hs.chunkFlags) flags.push_back({{"flags", v}, {"chunks", n}});
    json chunks = json::array();
    for (const cw::TerrainChunk& c : t.chunks) {
        size_t n = 0;
        for (int j = 0; j + 1 < c.samples; ++j)
            for (int i = 0; i + 1 < c.samples; ++i) n += cw::terrain_tile_is_hole(c, i, j);
        if (n == 0) continue;
        const size_t ci = size_t(c.cy) * size_t(t.chunksX) + size_t(c.cx);
        chunks.push_back({{"chunk", {c.cx, c.cy}}, {"tiles", n},
                          {"chunkFlags", ci < t.chunkFlags.size() ? json(t.chunkFlags[ci]) : json(nullptr)},
                          {"status", "client-rule"}});
    }
    // The ground repeats the bake used, for the chunks that do not store the common 8 (materials note §1.6:
    // tiling[1], read in the game program). Left out when every chunk stores 8, so a manifest without the
    // block means 8 everywhere, as every export before 2026-12-22 was baked.
    {
        json odd = json::array();
        for (const cw::TerrainChunk& c : t.chunks) {
            const cw::TerrainMaterial& m = c.material;
            const float r1 = cw::ground_repeats_of_set(m, 1, fallbackRepeats), r0 = cw::ground_repeats(m, 0, fallbackRepeats);
            if (r1 == fallbackRepeats && r0 == fallbackRepeats) continue;
            json e = {{"chunk", {c.cx, c.cy}}, {"repeats", r1}};
            if (r0 != r1) e["firstLayerRepeats"] = r0;
            odd.push_back(std::move(e));
        }
        if (!odd.empty())
            j["groundRepeats"] = {{"default", fallbackRepeats},
                                  {"source", "docs/research/gw2-world-materials.md \xc2\xa7" "1.6"},
                                  {"chunks", std::move(odd)}};
    }
    j["holes"] = {{"rule", "a whole chunk with chunkFlags & 6 (bit 2: not drawn, bit 4: no terrain collider)"},
                  {"ruleStatus", "READ"},
                  {"source", "docs/research/gw2-terrain-to-unity.md \xc2\xa7" "1.6"},
                  {"read", hs.read},
                  {"why", str_or_null(hs.why)},
                  {"chunks", chunks},
                  {"holeChunks", hs.holeChunks},
                  {"holeTiles", hs.holeTiles},
                  {"chunkFlagsHistogram", flags},
                  {"tileCodes", {hs.tileCodes[0], hs.tileCodes[1], hs.tileCodes[2], hs.tileCodes[3]}},
                  {"tileCodesInFlaggedChunks",
                   {hs.tileCodesFlagged[0], hs.tileCodesFlagged[1], hs.tileCodesFlagged[2], hs.tileCodesFlagged[3]}},
                  {"transferDefault", "skip"}};
    return j;
}

/// The `lght` chunk's point and spot lights (2026-10-25). Colour: through lightColorFromStored,
/// the env lights' byte order ("colorBytes" keeps the file order). Positions and
/// directions through map_to_unity; distances in map units; the group's first flicker curve.
json map_lights_json(const castlemist::model::Extractor::MapLights& L, const castlemist::model::Extractor::MapLayers& layers) {
    std::unordered_map<uint64_t, const std::vector<uint32_t>*> groupLayers;
    for (const auto& [g, ids] : layers.lights)
        if (g && !ids.empty()) groupLayers[g] = &ids;
    json lights = json::array();
    for (const auto& l : L.lights) {
        float pu[3], du[3];
        cw::map_to_unity(l.position, pu);
        float rgb[3];
        castlemist::model::lightColorFromStored(l.color, rgb);
        json j = {{"unity", vec(pu, 3)},
                  {"color", {rgb[0], rgb[1], rgb[2]}},
                  {"colorBytes", {l.color[0], l.color[1], l.color[2]}},
                  {"intensity", l.intensity}, {"near", l.nearDistance}, {"far", l.farDistance},
                  {"flags", l.flags}, {"spot", l.spot}, {"map", vec(l.position, 3)}};
        // A group's two records are one light: its day state, then its night state.
        j["state"] = &l != L.lights.data() && l.groupIndex >= 0 && (&l)[-1].groupIndex == l.groupIndex ? 1 : 0;
        j["strength"] = cw::light_mean_strength(l.intensity, (l.flags & 2) != 0,
                                                l.curve >= 0 && size_t(l.curve) < L.curves.size() ? &L.curves[size_t(l.curve)] : nullptr);
        if (l.spot) {
            cw::map_to_unity(l.direction, du);
            j["unityDirection"] = vec(du, 3);
            j["mapDirection"] = vec(l.direction, 3);
            j["innerAngle"] = l.innerAngle;
            j["outerAngle"] = l.outerAngle;
        }
        if (const auto gl = groupLayers.find(l.group); l.group && gl != groupLayers.end()) j["layers"] = *gl->second;
        // WP07: the light's group (laye lights[] names groups by this guid; mapLights.groups[groupIndex]).
        j["group"] = u64_str(l.group);
        j["groupIndex"] = l.groupIndex;
        if (l.spot) {
            float uu[3];
            cw::map_to_unity(l.upDirection, uu);
            if (finite_all(uu, 3)) j["unityUp"] = vec(uu, 3);
            j["texture"] = file_or_null(l.textureFile);
            j["shadowTexture"] = file_or_null(l.shadowFile);
            json lods = json::array();
            for (const auto& d : l.lods) {
                const float f[6] = {d.distance, d.intensity, d.nearDist, d.farDist, d.innerAngle, d.outerAngle};
                if (!finite_all(f, 6)) { lods.push_back(nullptr); continue; }
                lods.push_back({{"distance", d.distance}, {"flags", d.flags}, {"lightFlags", d.lightFlags},
                                {"colorBytes", {d.color[0], d.color[1], d.color[2]}}, {"intensity", d.intensity},
                                {"near", d.nearDist}, {"far", d.farDist}, {"innerAngle", d.innerAngle},
                                {"outerAngle", d.outerAngle}});
            }
            j["lods"] = lods;
        }
        if (l.curve >= 0 && size_t(l.curve) < L.curves.size()) {
            const auto& c = L.curves[size_t(l.curve)];
            j["curve"] = {{"gust", c.gust}, {"gustFreq", c.gustFreq}, {"noise", c.noise}, {"phase", c.phase},
                          {"offset", c.offset}, {"amplitude", c.amplitude}, {"type", c.curveType}};
        }
        lights.push_back(std::move(j));
    }
    return {{"present", L.present}, {"lights", lights}, {"portalLights", L.portalLights}, {"volumeLights", L.volumeLights}};
}

/// WP07: the rest of the `lght` chunk, as stored, attached to mapLights after its own finite check: the
/// groups (guid, broadId, every curve), the portal and volume lights. Map space except `unity`; an
/// entry with a non-finite number is left out and named in @p notes. Meanings are UNPROVEN.
json map_lights_extra_json(const castlemist::model::Extractor::MapLights& L, std::vector<std::string>& notes) {
    size_t dropped = 0;
    auto keep = [&](json& arr, json item) {
        if (first_non_finite(item, "").empty()) arr.push_back(std::move(item));
        else ++dropped;
    };
    json groups = json::array();
    for (const auto& g : L.groups) {
        json curves = json::array();
        for (int k = 0; k < g.curveCount; ++k) {
            const size_t ci = size_t(g.firstCurve + k);
            if (g.firstCurve < 0 || ci >= L.curves.size()) break;
            const auto& c = L.curves[ci];
            curves.push_back({{"gust", c.gust}, {"gustFreq", c.gustFreq}, {"noise", c.noise}, {"phase", c.phase},
                              {"offset", c.offset}, {"amplitude", c.amplitude}, {"type", c.curveType}});
        }
        keep(groups, {{"guid", u64_str(g.guid)}, {"spot", g.spot}, {"broadId", g.broadId}, {"lights", g.lights},
                      {"curves", curves}});
    }
    json portals = json::array();
    for (const auto& p : L.portals) {
        json data = json::array();
        for (const auto& d : p.data)
            data.push_back({{"fadeCamera", d.fadeCamera}, {"fadeLight", d.fadeLight}, {"lighten", d.lighten},
                            {"darken", d.darken}});
        keep(portals, {{"guid", u64_str(p.guid)}, {"broadId", p.broadId}, {"points", p.points}, {"data", data}});
    }
    json volumes = json::array();
    for (const auto& v : L.volumes) {
        float pu[3];
        cw::map_to_unity(v.position, pu);
        json images = json::array();
        for (const auto& im : v.images)
            images.push_back({{"file", file_or_null(im.file)}, {"dims", {im.dims[0], im.dims[1]}}, {"format", im.format},
                              {"bytes", im.bytes}});
        keep(volumes, {{"guid", u64_str(v.guid)}, {"name", v.name}, {"position", vec(v.position, 3)},
                       {"unity", vec(pu, 3)}, {"extents", vec(v.extents, 3)}, {"rotation", vec(v.rotation, 3)},
                       {"intensities", vec(v.intensities, 2)}, {"pack", vec(v.pack, 4)}, {"flags", v.flags},
                       {"broadId", v.broadId}, {"floodPoints", v.floodPoints}, {"images", images}});
    }
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " mapLights groups / portals / volumes with a non-finite number left out");
    return {{"groups", groups}, {"portals", portals}, {"volumes", volumes},
            {"maxBroadId", L.maxBroadId}, {"maxLightVsConstants", L.maxLightVsConstants},
            {"unproven", "colour byte order (read B, G, R), flags, curve units, broadId, portal and volume records, spot lods"}};
}

/// WP07: the water data beyond the surfaces and the preset, as stored (map space, up = -Z), attached to
/// `water` after its own finite check: the rive rivers (guid, centreline, raw properties bags), the havk
/// waterVolumes and the shor chains. Everything here is UNPROVEN in meaning; nothing is built from it.
/// An entry with a non-finite number is left out and named in @p notes.
json water_extra_json(const cw::WorldScene& s, std::vector<std::string>& notes) {
    size_t dropped = 0;
    auto keep = [&](json& arr, json item) {
        if (first_non_finite(item, "").empty()) arr.push_back(std::move(item));
        else ++dropped;
    };
    auto bag = [](const std::vector<castlemist::model::Extractor::MapRivers::Property>& props) {
        json a = json::array();
        for (const auto& p : props) a.push_back({{"type", p.type}, {"val", u64_str(p.val)}, {"strVal", file_or_null(p.strVal)}});
        return a;
    };
    json rivers = json::array();
    for (const cw::River& r : s.water.rivers) {
        json reaches = json::array();
        for (const auto& rp : r.reaches) reaches.push_back(bag(rp));
        keep(rivers, {{"guid", u64_str(r.guid)}, {"name", r.name}, {"points", r.points},
                      {"properties", bag(r.properties)}, {"reaches", reaches}});
    }
    json volumes = json::array();
    for (const auto& v : s.water.volumes)
        keep(volumes, {{"guid", u64_str(v.guid)}, {"name", v.name}, {"flags", v.flags},
                       {"verticalRange", vec(v.verticalRange, 2)}, {"vertices", v.vertices}});
    json shore = json::array();
    for (const auto& c : s.water.shore.chains)
        keep(shore, {{"offset", c.offsetDist}, {"opacity", c.opacity}, {"animationSpeed", c.animationSpeed},
                     {"edgeSize", vec(c.edgeSize, 2)}, {"flags", c.flags}, {"points", c.points},
                     {"material", file_or_null(c.materialFileId)}, {"textures", c.textureFileIds}});
    json surfaceGuids = json::array();
    for (const auto& sf : s.water.surfaces) surfaceGuids.push_back(u64_str(sf.guid));
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " water rivers / volumes / shore chains with a non-finite number left out");
    return {{"rivers", rivers}, {"volumes", volumes}, {"shore", shore}, {"surfaceGuids", surfaceGuids},
            {"havkSurfaceZ", s.water.hasHavkSurfaceZ && std::isfinite(s.water.havkSurfaceZ) ? json(s.water.havkSurfaceZ) : json(nullptr)},
            {"unproven",
             {{"rivers", "rive centrelines and raw properties bags; the game draws them as ribbons of water, and what its keys mean is in gw2-proofs-maps.md \xc2\xa7" "5"},
              {"volumes", "havk waterVolumes: polygons with a vertical range: the bodies of water one can swim in (gw2-proofs-maps.md \xc2\xa7" "1)"},
              {"shore", "shor chains, read by the game's own field names; no map of the archive has any"},
              {"surfaceGuids", "watr waterSurfaces[].guid, parallel to surfaces[]"}}}};
}

/// WP07: the map's own cubemap samples (cube chunk) and params, as stored, with the written files
/// (@p cubeFiles: fileId -> {file, format}). Samples are map space plus `unity`; envID is a string.
json cubemaps_json(const castlemist::model::Extractor::MapCubeMaps& C, const json& cubeFiles, std::vector<std::string>& notes) {
    if (!C.present) return nullptr;
    auto slot = [&](uint32_t f) -> json {
        if (!f) return nullptr;
        const std::string key = std::to_string(f);
        json j = {{"fileId", f}, {"file", nullptr}, {"format", nullptr}};
        if (cubeFiles.is_object() && cubeFiles.contains(key)) {
            j["file"] = cubeFiles[key].value("file", json(nullptr));
            j["format"] = cubeFiles[key].value("format", json(nullptr));
        }
        return j;
    };
    json samples = json::array();
    size_t dropped = 0;
    for (const auto& s : C.samples) {
        float pu[3];
        cw::map_to_unity(s.position, pu);
        if (!finite_all(s.position, 3)) { ++dropped; continue; }
        samples.push_back({{"map", vec(s.position, 3)}, {"unity", vec(pu, 3)}, {"envId", u64_str(s.envId)},
                           {"day", {{"default", slot(s.dayDefault)}, {"script", slot(s.dayScript)},
                                    {"defaultHiRes", slot(s.dayDefaultHiRes)}, {"scriptHiRes", slot(s.dayScriptHiRes)}}},
                           {"night", {{"default", slot(s.nightDefault)}, {"script", slot(s.nightScript)},
                                      {"defaultHiRes", slot(s.nightDefaultHiRes)}, {"scriptHiRes", slot(s.nightScriptHiRes)}}}});
    }
    json params = json::array();
    for (const auto& p : C.params) {
        const float f[2] = {p.brightness, p.contrast};
        if (!finite_all(f, 2)) { ++dropped; continue; }
        params.push_back({{"modulateColor", p.modulateColor}, {"brightness", p.brightness}, {"contrast", p.contrast},
                          {"blurPasses", p.blurPasses}, {"envVolume", p.envVolume}});
    }
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " cubemaps samples / params with a non-finite number left out");
    return {{"version", C.version}, {"samples", samples}, {"params", params},
            {"status", "UNPROVEN"},
            {"note", "cube chunk as stored: samples and params are separate arrays (how a sample picks its params is not "
                     "read); file = environment/cubemaps/cube_<fileId>.dds as stored when the file is a DDS cubemap"}};
}

/// WP13: the map content objects (map.contentObjects, map.apiMapIds): each type-45 object's dataId, strings
/// and file slots by field offset; apiMapIds = their dataIds, then the CLI's --api-map-id values.
void map_def_json(const cw::MapDef& d, json& map) {
    json objects = json::array(), ids = json::array();
    std::set<uint32_t> seen;
    for (const auto& o : d.objects) {
        json files = json::array();
        for (const auto& [field, f] : o.files) files.push_back({{"field", field}, {"fileId", f}});
        objects.push_back({{"dataId", o.dataId}, {"mapField", o.mapField ? json(o.mapField) : json(nullptr)},
                           {"strings", o.strings}, {"files", files},
                           {"ambientSurface", file_or_null(o.ambientSurface)},
                           {"ambientUnderwater", file_or_null(o.ambientUnderwater)}});
        if (seen.insert(o.dataId).second) ids.push_back(o.dataId);
    }
    json cli = json::array();
    for (uint32_t id : d.cliApiMapIds) {
        cli.push_back(id);
        if (seen.insert(id).second) ids.push_back(id);
    }
    map["apiMapIds"] = ids;
    map["apiMapIdsFromCli"] = cli;
    map["contentObjects"] = objects;
    map["contentObjectsSource"] = str_or_null(d.source);
    map["contentObjectsNote"] =
        "cntc type-45 objects whose file slots list this map file (field 104 on the Janthir maps); dataId is the GW2 "
        "API map id (checked against /v2/maps for 866, 1558 and the Janthir instances, 2026-11-19); one map file "
        "can serve several API maps (story instances); fields 56 / 64 = surface / underwater ambience AMSP "
        "(UNPROVEN beyond the Mad realm, homestead and Janthir objects)";
}

/// WP13: the msn chunk's interest points (top-level interestPoints): map / unity position, forward, description.
json interest_points_json(const castlemist::model::Extractor::MapMission& M, std::vector<std::string>& notes) {
    if (!M.present) return nullptr;
    json pts = json::array();
    size_t dropped = 0;
    for (const auto& p : M.points) {
        if (!finite_all(p.position, 3) || !finite_all(p.forward, 3)) { ++dropped; continue; }
        float pu[3], fu[3];
        cw::map_to_unity(p.position, pu);
        cw::map_to_unity(p.forward, fu);
        pts.push_back({{"map", vec(p.position, 3)}, {"unity", vec(pu, 3)}, {"forward", vec(p.forward, 3)},
                       {"unityForward", vec(fu, 3)}, {"description", p.description}});
    }
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " interest points with a non-finite number left out");
    return {{"version", M.version}, {"points", pts}, {"status", "UNPROVEN"},
            {"note", "msn interestPoint[] as stored; what a point marks in game is UNPROVEN. Waypoints, vistas, hearts "
                     "and hero points are not in the map file: the game's content packs have them (gw2dat_cli map-markers)"}};
}

/// WP13: the area chunk (top-level areas): token, type, floor, flags, polygon {points, height}, volume.
/// The meaning is known since (docs/research/gw2-engine-world-map.md, section 4): an area says which floor
/// of the world map its ground belongs to; the polygon goes up from its corners by the height. The status
/// and note below still say UNPROVEN, so that exports keep their bytes.
json areas_json(const castlemist::model::Extractor::MapAreas& A, std::vector<std::string>& notes) {
    if (!A.present) return nullptr;
    json areas = json::array();
    size_t dropped = 0;
    for (const auto& a : A.areas) {
        json pts = json::array(), upts = json::array();
        bool ok = finite_all(a.points.data(), a.points.size());
        for (size_t i = 0; ok && i + 2 < a.points.size(); i += 3) {
            float u[3];
            cw::map_to_unity(&a.points[i], u);
            pts.push_back(vec(&a.points[i], 3));
            upts.push_back(vec(u, 3));
        }
        json portals = json::array();
        for (const auto& p : a.portals) {
            ok = ok && finite_all(p.position, 3) && finite_all(p.extents, 3) && finite_all(p.rotation, 3);
            portals.push_back({{"map", vec(p.position, 3)}, {"extents", vec(p.extents, 3)}, {"rotation", vec(p.rotation, 3)}});
        }
        const float h[1] = {a.height};
        ok = ok && finite_all(h, 1) && finite_all(a.position, 3) && finite_all(a.extents, 3) &&
             finite_all(a.pointInterior, 3) && finite_all(a.pointExterior, 3);
        if (!ok) { ++dropped; continue; }
        float vu[3];
        cw::map_to_unity(a.position, vu);
        areas.push_back({{"token", u64_str(a.token)}, {"type", a.type}, {"floor", a.floor}, {"flags", a.flags},
                         {"polygon", {{"points", pts}, {"unityPoints", upts}, {"height", a.height}}},
                         {"volume", {{"map", vec(a.position, 3)}, {"unity", vec(vu, 3)}, {"extents", vec(a.extents, 3)},
                                     {"pointInterior", vec(a.pointInterior, 3)}, {"pointExterior", vec(a.pointExterior, 3)},
                                     {"portals", portals}}}});
    }
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " areas with a non-finite number left out");
    json tools = json::array();
    for (const auto& t : A.tools) tools.push_back({{"annotation", t.annotation}, {"renderOffset", std::isfinite(t.renderOffset) ? t.renderOffset : 0.f}});
    return {{"version", A.version}, {"areas", areas}, {"tools", tools}, {"status", "UNPROVEN"},
            {"note", "area chunk as stored (map space plus unity); type, floor, flags, the polygon (points + height "
                     "prism?) and volume / portal meaning are UNPROVEN"}};
}

/// WP13: the env chunk's spawn lists (environment.spawns): per env block with spawn groups.
json env_spawns_json(const castlemist::model::Extractor::MapEnvSpawns& P, std::vector<std::string>& notes) {
    json blocks = json::array();
    size_t dropped = 0;
    for (const auto& b : P.blocks) {
        if (b.groups.empty() && b.targets.empty()) continue;
        json groups = json::array();
        for (const auto& g : b.groups) {
            json models = json::array();
            for (const auto& m : g) {
                json j = {{"modelFile", file_or_null(m.modelFile)},
                          {"animSequence", {{"id", u64_str(m.animSequence)}, {"name", castlemist::model::detokenizeName64(m.animSequence)}}},
                          {"spawnRange", {m.spawnRange[0], m.spawnRange[1]}}, {"lifeSpan", {m.lifeSpan[0], m.lifeSpan[1]}},
                          {"scaleRange", vec(m.scaleRange, 2)}, {"heightRange", vec(m.heightRange, 2)},
                          {"rotXRange", vec(m.rotXRange, 2)}, {"rotYRange", vec(m.rotYRange, 2)}, {"rotZRange", vec(m.rotZRange, 2)},
                          {"probability", m.probability}, {"delay", m.delay}, {"flags", m.flags},
                          {"maxConcurrent", m.maxConcurrent}};
                if (!first_non_finite(j, "").empty()) { ++dropped; continue; }
                models.push_back(std::move(j));
            }
            groups.push_back({{"spawns", models}});
        }
        json targets = json::array();
        for (uint64_t t : b.targets) targets.push_back(u64_str(t));
        blocks.push_back({{"block", b.kind}, {"index", b.index}, {"name", b.name}, {"groups", groups}, {"targets", targets}});
    }
    if (dropped) notes.push_back("manifest: " + std::to_string(dropped) + " env spawn models with a non-finite number left out");
    return {{"blocks", blocks}, {"status", "UNPROVEN"},
            {"note", "env spawns -> spawnGroups[].spawns[] per env block (global, dataLocalArray[index] = environment.zones "
                     "order, dataOverrideArray[index]) as stored; zone = the block. Report-only: what the client spawns "
                     "(ambient critters, birds, fish) and the range units are UNPROVEN"}};
}

/// WP07: the `chunks` coverage block: every chunk of the map file and whether load_world reads it.
json chunks_json(const std::vector<cw::ChunkCoverage>& chunks) {
    json a = json::array();
    for (const auto& c : chunks)
        a.push_back({{"fourcc", c.fourcc}, {"version", c.version}, {"status", c.status}, {"owner", str_or_null(c.owner)}});
    return a;
}

json water_json(const cw::WorldScene& s, const json& waterTextures) {
    // 2026-11-11 (Comosus Isle's two hillside pools, the user: "there's supposed to be water here"): the `watr` V1
    // waterSurfaces as stored, map space: z, waterSurfaceFlags (meaning UNPROVEN) and the outline's x,y pairs. That they
    // are drawn as flat water at z over their outline is castlemist's reading (UNPROVEN; it matches the pools' banks).
    json surfaces = json::array();
    for (const auto& sf : s.water.surfaces) surfaces.push_back({{"z", sf.z}, {"flags", sf.flags}, {"points", sf.points}});
    if (!s.water.hasPlane) return {{"plane", false}, {"surfaces", surfaces}};
    json w = {{"plane", true}, {"z", s.water.planeZ}, {"surfaces", surfaces}};
    if (cw::water_has_preset(s)) {
        const int pi = s.environment.light.presetIndex;
        const auto& p = s.environment.water[size_t(pi)];
        auto colour = [](const uint8_t stored[4]) {
            float rgb[3];
            cw::water_colour(stored, rgb);   // bytes 2, 1, 0 as R, G, B (surface_rules.cpp)
            return json{rgb[0], rgb[1], rgb[2], float(stored[3]) / 255.0f};
        };
        w["preset"] = pi;
        w["shallow"] = colour(p.surfaceShallowColor);
        w["deep"] = colour(p.surfaceDeepColor);
        w["depthAttenuation"] = p.depthAttenuation;
        // 2026-10-25: the preset's surface for a water shader, as stored (units: gw2-proofs-maps.md §1:
        // bumpTile repeats per tileUnit map units (32 ground cells), bumpSpeed x 32 units a second, angles in degrees). textures[k] is
        // textureFilenames[k]'s written file or null (0: the runtime reflection target).
        json tex = json::array();
        for (uint32_t id : p.textureFileIds) {
            const std::string key = std::to_string(id);
            tex.push_back(id && waterTextures.is_object() && waterTextures.contains(key) ? waterTextures[key] : json(nullptr));
        }
        const int cells = s.terrain.chunks.empty() ? 32 : std::max(1, s.terrain.chunks[0].samples - 1);
        w["material"] = {{"amat", p.materialFileId}, {"tileUnit", 3072.0 * 32 / cells}, {"textures", tex}, {"textureFileIds", p.textureFileIds},
                         {"bumpAmount", p.bumpAmount}, {"bumpAngle", {p.bumpAngle[0], p.bumpAngle[1]}},
                         {"bumpScale", {p.bumpScale[0], p.bumpScale[1]}}, {"bumpSpeed", {p.bumpSpeed[0], p.bumpSpeed[1]}},
                         {"bumpTile", {p.bumpTile[0], p.bumpTile[1]}}, {"patternAngle", p.patternAngle},
                         {"patternTile", p.patternTile}, {"patternSpeed", p.patternSpeed}, {"patternEdge", p.patternEdge},
                         {"patternColor", colour(p.patternColor)}, {"fresnel", p.surfaceFresnel},
                         {"distortAmount", p.distortAmount}, {"animAmplitude", p.animAmplitude},
                         {"animChoppiness", p.animChoppiness}, {"animWind", {p.animWind[0], p.animWind[1]}},
                         {"foamColor0", colour(p.foamColor0)}, {"foamColor1", colour(p.foamColor1)},
                         {"foamDepthAttenuation", p.foamDepthAttenuation}};
    } else {
        w["preset"] = nullptr;
        w["flatColour"] = {cw::kFlatWaterTint[0], cw::kFlatWaterTint[1], cw::kFlatWaterTint[2], cw::kFlatWaterAlpha};
        w["note"] = kFlatWaterNote;
    }
    return w;
}

} // namespace

bool unity_trs(const float mapWorld[16], const float cellOrigin[3], UnityTrs& out) {
    if (!finite_all(mapWorld, 16) || !finite_all(cellOrigin, 3)) return false;
    float local[16], U[16];
    std::copy(mapWorld, mapWorld + 16, local);
    for (int k = 0; k < 3; ++k) local[12 + k] = float(double(mapWorld[12 + k]) - double(cellOrigin[k]));
    cw::map_matrix_to_unity(local, U);
    if (!finite_all(U, 16)) return false;
    // An affine matrix: bottom row (0, 0, 0, 1).
    if (std::fabs(U[3]) > 1e-6f || std::fabs(U[7]) > 1e-6f || std::fabs(U[11]) > 1e-6f ||
        std::fabs(U[15] - 1.0f) > 1e-6f)
        return false;

    // Column-major: element (row r, col c) is U[c * 4 + r].
    double col[3][3];
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) col[c][r] = U[c * 4 + r];
    auto dot = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const double len[3] = {std::sqrt(dot(col[0], col[0])), std::sqrt(dot(col[1], col[1])),
                           std::sqrt(dot(col[2], col[2]))};
    const double s = len[0];
    if (!(s > 0) || !std::isfinite(s)) return false;
    constexpr double kTol = 1e-4;
    for (int c = 1; c < 3; ++c)
        if (std::fabs(len[c] - s) > kTol * s) return false;           // non-uniform
    if (std::fabs(dot(col[0], col[1])) > kTol * s * s || std::fabs(dot(col[0], col[2])) > kTol * s * s ||
        std::fabs(dot(col[1], col[2])) > kTol * s * s)
        return false;                                                // shear
    const double det = col[0][0] * (col[1][1] * col[2][2] - col[2][1] * col[1][2]) -
                       col[1][0] * (col[0][1] * col[2][2] - col[2][1] * col[0][2]) +
                       col[2][0] * (col[0][1] * col[1][2] - col[1][1] * col[0][2]);
    if (!(det > 0)) return false;                                    // mirror (or degenerate)

    // R = U3 / s, R[r][c]; Shepperd's method picks the largest of w, x, y, z.
    double R[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) R[r][c] = col[c][r] / s;
    const double tr = R[0][0] + R[1][1] + R[2][2];
    double x, y, z, w;
    if (tr >= R[0][0] && tr >= R[1][1] && tr >= R[2][2]) {
        w = 0.5 * std::sqrt(std::max(0.0, 1.0 + tr));
        const double f = 0.25 / w;
        x = (R[2][1] - R[1][2]) * f; y = (R[0][2] - R[2][0]) * f; z = (R[1][0] - R[0][1]) * f;
    } else if (R[0][0] >= R[1][1] && R[0][0] >= R[2][2]) {
        x = 0.5 * std::sqrt(std::max(0.0, 1.0 + R[0][0] - R[1][1] - R[2][2]));
        const double f = 0.25 / x;
        w = (R[2][1] - R[1][2]) * f; y = (R[0][1] + R[1][0]) * f; z = (R[0][2] + R[2][0]) * f;
    } else if (R[1][1] >= R[2][2]) {
        y = 0.5 * std::sqrt(std::max(0.0, 1.0 + R[1][1] - R[0][0] - R[2][2]));
        const double f = 0.25 / y;
        w = (R[0][2] - R[2][0]) * f; x = (R[0][1] + R[1][0]) * f; z = (R[1][2] + R[2][1]) * f;
    } else {
        z = 0.5 * std::sqrt(std::max(0.0, 1.0 + R[2][2] - R[0][0] - R[1][1]));
        const double f = 0.25 / z;
        w = (R[1][0] - R[0][1]) * f; x = (R[0][2] + R[2][0]) * f; y = (R[1][2] + R[2][1]) * f;
    }
    if (w < 0) { x = -x; y = -y; z = -z; w = -w; }
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(n > 0) || !std::isfinite(n)) return false;
    UnityTrs t{};
    for (int k = 0; k < 3; ++k) t.t[k] = U[12 + k];
    t.r[0] = float(x / n); t.r[1] = float(y / n); t.r[2] = float(z / n); t.r[3] = float(w / n);
    t.s = float(s);
    if (!finite_all(t.t, 3) || !finite_all(t.r, 4) || !std::isfinite(t.s)) return false;
    out = t;
    return true;
}

std::vector<ManifestSetting> world_export_settings(const WorldFolderOptions& o, const cw::WorldScene* scene) {
    const std::string kU = "UNPROVEN", kC = "castlemist's choice", kM = "measured";
    std::vector<ManifestSetting> v = {
        {"groundRepeatsPerChunk", o.groundRepeats, kC,
         "only for a chunk that stores no repeat; every other chunk uses its stored number, terrain.groundRepeats "
         "(docs/research/gw2-world-materials.md \xc2\xa7" "1.6)"},
        {"srgbColourTextures", o.srgbColour, kC, "the map window's srgbColourTextures (sub-project 3)"},
        {"pickerSolidByteOrder", "B, G, R, A in the file, read as R, G, B, A", kM, "docs/research/gw2-world-frame.md \xc2\xa7" "4.2"},
        {"waterPresetPairing", "preset k with lighting preset k", kM,
         "the game's own rule: 0 day, 1 night, 2 seen from under water (docs/research/gw2-proofs-maps.md \xc2\xa7" "1)"},
        {"waterArea", "whole cell, depth-tested", kM, "the game's plane has no edge; the ground hides it (docs/research/gw2-proofs-maps.md \xc2\xa7" "1)"},
        {"waterAlpha", cw::kFlatWaterAlpha, kC, "the map window's flat-water alpha (world/surface_rules.h)"},
        {"uvScrollUnitSeconds", 1, kM, "docs/research/gw2-proofs-maps.md \xc2\xa7" "3"},
        {"darkDecalRule", true, kC,
         "castlemist's own rule (sub-project 3 amendments); it can misfire on black cutout props"},
        {"blendModes", "the VRChat export's renderPreset and raw factors (exact: false where approximated)", kC,
         "exportgltf/blend_mode.h; the map window's exact-factor table (sub-project 3 P7/P8) governs only the renderer"},
        {"collisionHullSelection", "the animation the placement names (none: zeropose; zone placements: zoneprop)", kM, "docs/research/gw2-proofs-maps.md \xc2\xa7" "3"},
        {"unityScale", o.unityScale, kM,
         "one map unit is one inch: the game's audio scale is 1 / 39.37 (docs/research/gw2-world-frame.md \xc2\xa7" "1.3); spec D7"},
        {"clipPhase", "all start at t = 0 and loop; a sequence \"a+b\" (world/anim.h resolve_prop_sequence: the 04 intro, then the 08 loop) plays a once, then loops b; instances[].once: the last clip plays once and holds its end", kM, "docs/research/gw2-proofs-maps.md \xc2\xa7" "3"},
        {"texelsPerChunk", o.texelsPerChunk, kC, "spec D3 (allowed 64, 128, 256, 512; 1024 added 2026-10-25 for close-up ground)"},
        {"waterTexelsPerChunk", o.waterTexelsPerChunk, kC, "spec D3"},
        {"maxTextureSize", o.maxTextureSize, kC, "the map window's texture cap (sub-project 3); spec Performance"},
        {"cellMaxChunks", o.budget.maxChunks, kC, "spec D1 (or 1/pickerScale)"},
        {"cellMaxTriangles", o.budget.maxTriangles, kC,
         "spec D1 budget rule: Queensdale p90 block rounded up to 500 000 (world export Task 13); VRChat states no per-area limit"},
        {"cellMaxTextureMB", o.budget.maxTextureMB, kC, "spec D1; VRChat states no per-area limit"},
        {"ambient", "fillColor * min(fillIntensity, 1)", kC, "spec D5 (raw intensities, flat ambient)"},
        {"unityAxisConversion", "ModelImporter.bakeAxisConversion = true: east +X, north +Z, up +Y", kM,
         "frame probe on Unity 6000.0.42f1 (world export Task 1) and 2022.3.22f1 (Task 12); bake off fails it, on passes"},
        {"lodDistances",
         "models[].lods.distances = lodOverride[k] when > 0 (clamped to 100000), else 3500 / 7500; instances[].lod = "
         "prp2 lod1 / lod2 when flag bit 16 (OVERRIDE_LOD) is set and they are not both 0 (negatives 0, clamped)",
         kM, "docs/research/gw2-model-lods.md amendment 2026-10-17: static disassembly of Gw2-64.exe (0x140cf8184, 0x140cf7b50, 0x140cb3f05, 0x140cfa0e0)"},
        {"lodDistanceScale", "switch at distance x the instance's largest axis scale x a client global (1.0 at start)",
         kU, "docs/research/gw2-model-lods.md amendment 2026-10-17: Gw2-64.exe 0x140cf9010; the global (.data 0x1425927f8) may be a quality setting, its runtime "
             "value is not read; the client's 75-unit hysteresis has no Unity counterpart"},
        {"lodMissingLevel", "a mesh without its own LOD1 / LOD2 repeats its coarser level", kU,
         "docs/research/gw2-model-lods.md amendment 2026-10-17; the map renderer's flatten does the same, whether the client hides the mesh is not traced"},
        {"lodFarMeshes",
         "models[].lods.farMeshes: meshes with ModelMeshDataV66.flags bit 2 (0x4, every mesh named \"lod\"); the importer draws "
         "them only as the model's last level, from the last switch distance its other meshes have (d1 with one level, else d2)",
         kU, "docs/research/gw2-model-lods.md amendment 2026-10-21: measured on eleven Mists models; when the client draws them is not traced"},
        {"uv1InUv4", true, kC,
         "models: a mesh with a GW2 UV1 carries a copy in TEXCOORD_4 (TEXCOORD_1..3 all written): Unity's lightmapper "
         "owns UV1 (Generate Lightmap UVs overwrites it), so the castlemist shaders read GW2's UV1 from UV4"},
        {"lodPropCullHeight", 0.01, kC,
         "docs/research/gw2-model-lods.md amendment 2026-10-21: every prop's LODGroup culls below 1% screen height (divided by the "
         "importer's Distance); GW2's prop fade distance is not traced"},
        {"skyApproximate", o.skyApproximate, o.skyApproximate ? kU : kC,
         o.skyApproximate ? "docs/research/gw2-sky.md amendment 2026-10-17: haze, sun glow, haze-dominated and "
                            "material cards and clouds baked with the labelled inputs in sky/sky.json approxInputs"
                          : "the proven-only sky bake (docs/research/gw2-sky.md); --sky-approx bakes the approximate one"},
    };
    // World foliage (docs/superpowers/specs/2026-10-16-world-foliage-design.md D11; the
    // terrain rows come with the unityTerrain block).
    const std::string F = "docs/superpowers/specs/2026-10-16-world-foliage-design.md ";
    const cw::ZoneScatterMode mode = scene ? scene->zones.mode : cw::ZoneScatterMode::Colliders;
    const bool colliders = mode == cw::ZoneScatterMode::Colliders;
    const char* scatter = mode == cw::ZoneScatterMode::Exact            ? "exact"
                          : mode == cw::ZoneScatterMode::DensityMatched ? "densityMatched"
                                                                        : "colliders";
    // The D5 rule rows. Colliders (phase 1): each collider entry at its own stored transform.
    // exact: the client's rule (docs/research/gw2-terrain-to-unity.md §1.3, 2026-10-16); its
    // single-instance path (type 3) reproduces 4750 / 4750 colliders, so those rows are
    // measured, and the tiling path's rows are UNPROVEN (ruling S3). densityMatched: UNPROVEN.
    const bool exact = mode == cw::ZoneScatterMode::Exact;
    const std::string R = "docs/research/gw2-terrain-to-unity.md Â§" "1.3 (2026-10-16), ";
    auto rule = [&](const char* name, const std::string& exactValue, const std::string& exactSource) {
        if (colliders)
            return ManifestSetting{name, "the collider entry's own transform (no scatter rule in force)", kM,
                                   F + "D5; phase 1 places the havk zoneModels entries only"};
        if (exact) return ManifestSetting{name, exactValue, kM, R + exactSource + "; 4750 / 4750 colliders"};
        return ManifestSetting{name, "the D5 step 4 rule (castlemist's own)", kU, F + "D5 step 4"};
    };
    const std::vector<ManifestSetting> foliage = {
        {"zoneGrid", "48 units, origin parm (x0, y0), rows north; cell p of vertRect at vertex (vr0 + p mod w, vr1 + p / w)",
         kM, F + "M2, with " + R + "the client decode (0x140cd0410 / 0x140cd0660, 0x140cc8150)"},
        {"zoneModelSlot", "(flag >> 1) & 7 into modelArray", kM, F + "M3"},
        {"zoneFlagBit0", "selects the path: 1 = tiling (0x140cc1900), 0 = single instance (0x140cc1f50)", kM,
         R + "read in the code (0x140cc23c0); set on every type-1/2 cell, clear on every type-3 cell"},
        {"zoneTreeLink", "anchor Â±" "24, then geometry vote", kM,
         F + "D3 (anchor candidates are type-3 placements, ruling S1)"},
        {"zoneVisualTransform", "client_world_matrix(translate, rotate, scale)", kU, F + "D4"},
        {"zoneScatter", scatter, mode == cw::ZoneScatterMode::DensityMatched ? kU : kM,
         exact ? R + "reproduces 4750 / 4750 colliders (single-instance path); the tiling path is UNPROVEN, "
                     "see zoneTiling"
               : F + "D5"},
        {"zonePlacementMultiplicity",
         exact ? "type 3: 1, plus the subModel instance; types 1-2: irange(1, T) by the tiling path"
               : "1 instance per placement",
         kU, F + "M2 (measured for type 3; UNPROVEN for types 1-2 and the subModel)"},
        rule("zoneJitter", "P + (24 - 48 fB(), 24 - 48 fB()) unless pack flag 0x1; Park-Miller 48271 reseeded per cell",
             "0x140cc2880, seed table 0x142592280"),
        rule("zoneYaw", "(rotRange.z0 + fB() (z1 - z0)) * pi / 180", "0x140cc2af0"),
        rule("zoneScale", "scaleRange[0] + roundEven((s - s0) / (99/1280)) (99/1280), s uniform", "0x140cc1f50, 0x141e449c4"),
        rule("zoneTilt",
             "per model flag: random from rotRange x/y, or the ground normal (terrain plane NW,NE,SW when fx <= fy, else "
             "NE,SW,SE; collideData under zoneFlags bit 1), x0.35 with pack flag 0x4; else upright",
             "0x140cc2af0"),
        rule("zoneZ", "terrain triangle (split NE-SW) + zOffset; collideData.zPos under zoneFlags bit 1",
             "0x140cc2880, 0x140cbc110"),
    };
    std::vector<ManifestSetting> exactRows;
    if (exact)
        exactRows = {
            {"zoneTiling", "types 1-2: pattern irange(0, 24), count irange(1, T), offsets from the 2/3/4 tables, "
                           "no jitter when count > 1",
             kU, R + "transcribed from 0x140cc1900 (tables 0x141e44210 / 0x141e443a0 / 0x141e44600); no collider checks it"},
            {"zoneGraphicsQuality", 2, kU, R + "the tiling count and subModel input (getter 0x140c58c10 not read); ruling S3"},
            {"zoneGroundcoverOffset", "+(24, 24) from the vertex on the tiling path", kU, R + "0x140cc1900; ruling S3"},
            {"zoneQueryFlags", 0, kU,
             R + "the client's query flags (noGroundcover / onlyGroundcover assert, param_9 & 1 in 0x140cc1f50) are taken "
                 "as 0, an unfiltered query: every instance is emitted; transcribed, not measured"},
            {"zoneUnprovenBranches",
             "clamp to parm rect inset 1, zone matrix = identity, water test (pack 0x1000), random z (0x10 + 0x800), "
             "yaw from normal (0x200), 90Â° snap (0x200000), subModel second instance",
             kU, R + "transcribed; none of the 4750 colliders takes them"},
        };
    const std::vector<ManifestSetting> foliageTail = {
        {"zoneProbability", "applied offline (not re-applied)", kU, F + "D5"},
        {"zoneTint", "one colour per plant from its layer's hslRanges (cells[].foliage.colors), x 2, on foliage.models[].tintMaterials", kC,
         "docs/research/gw2-zone-tint.md: the ranges, flags and conversion are the game's; which colour of the range a plant "
         "gets is ours. hslOffset and the layer's own material are not applied"},
        {"zoneFade", "fadeRange = camera distance, map units", kU, F + "D6"},
        {"zoneFadeQualityScale", cw::zone_fade_quality_scale(cw::zone_scatter_rule_in_force().graphicsQuality), kU,
         R + "the client's fadeRange x {0.85, 1, 1.5, 2}[quality] at the quality of zoneGraphicsQuality (2); the Map "
             "Window applies it, the layers' fadeRange and the models' fadeFar here are the stored values"},
        {"zoneLayerTypeTarget", "1-2 detail, 3 tree", kC,
         F + "D11, from measured sizes (docs/research/gw2-terrain-to-unity.md \xc2\xa7" "1.3)"},
        {"foliageWind", "none", kC, F + "D10"},
        {"foliagePatchUnits", 1536, kC, F + "D11"},
        {"foliageTileUnits", 1536, kC, F + "D11 (the Map Window's foliage tiles)"},
        {"foliageThinHash", "fmix32(placement)", kC, F + "D9"},
        {"lodCullFovDeg", 60, kC, F + "D11; the VRChat FOV is UNPROVEN"},
    };
    v.insert(v.end(), foliage.begin(), foliage.end());
    v.insert(v.end(), exactRows.begin(), exactRows.end());
    v.insert(v.end(), foliageTail.begin(), foliageTail.end());
    // WP07: --scatter-water-test (default off): water loaded before the zone scatter, so its water test runs.
    const bool waterTest = scene && scene->scatterWaterTest;
    v.push_back({"scatterWaterTest", waterTest, waterTest ? kU : kC,
                 waterTest ? "--scatter-water-test: the zone scatter's water test (pack flag 0x1000) ran against the "
                             "water height; transcribed, UNPROVEN (plan WP07 default: off)"
                           : "off (the default): the zone scatter runs before the water is loaded, so its water test is "
                             "skipped (plan WP07 default)"});
    return v;
}

json world_light_json(const castlemist::model::Extractor::MapEnvLight& l) {
    // The env chunk's direction is the one the light travels (map space, up = -Z;
    // every measured day preset has z > 0, Task 13), so it maps straight to a
    // Unity light's forward and a Blender sun's -Z; toward the sun is its negation.
    float uf[3], bd[3], toSun[3];
    cw::map_to_unity(l.sunDir, uf);
    cw::map_to_blender(l.sunDir, bd);
    for (int k = 0; k < 3; ++k) toSun[k] = -l.sunDir[k];
    const float a = std::min(l.fillIntensity, 1.0f);
    const float ambient[3] = {l.fillColor[0] * a, l.fillColor[1] * a, l.fillColor[2] * a};
    return {{"present", l.present},
            {"presetIndex", l.presetIndex},
            {"sun",
             {{"toSun", vec(toSun, 3)},
              {"unityForward", vec(uf, 3)},
              {"blenderDirection", vec(bd, 3)},
              {"color", vec(l.sunColor, 3)},
              {"intensity", l.sunIntensity}}},
            {"fill", {{"color", vec(l.fillColor, 3)}, {"intensity", l.fillIntensity}}},
            {"ambient", vec(ambient, 3)}};
}

namespace {

json haze_json(const castlemist::model::Extractor::MapHaze& h) {
    // Height in the Unity frame: map_to_unity(0, 0, z) has y = -z (up = -Z).
    const float hu[2] = {std::min(-h.heightRange[0], -h.heightRange[1]) + 0.0f,   // + 0: no -0 in the JSON
                         std::max(-h.heightRange[0], -h.heightRange[1]) + 0.0f};
    return {{"near", vec(h.nearColor, 4)},
            {"far", vec(h.farColor, 4)},
            {"height", vec(h.heightColor, 4)},
            {"distRange", vec(h.distRange, 2)},
            {"heightRange", vec(h.heightRange, 2)},
            {"heightRangeUnity", vec(hu, 2)},
            {"sunDirRange", vec(h.sunDirRange, 2)},
            {"depthCue", h.depthCue}};
}

/// Slot @p p of @p v, else slot 0, else null.
template <class T> const T* slot_or_first(const std::vector<T>& v, int p) {
    if (p >= 0 && size_t(p) < v.size()) return &v[size_t(p)];
    return v.empty() ? nullptr : &v.front();
}

} // namespace

json world_environment_json(const castlemist::model::Extractor::MapSky& sky, int presetIndex, const json& clut,
                            const json& fieldTextures, const json& cloudTextures, const json& cardTextures) {
    using E = castlemist::model::Extractor::MapEnvEffect;
    if (!sky.present) return nullptr;
    const int p = presetIndex >= 0 ? presetIndex : 0;
    json env = {{"preset", p}};

    // lighting[p] (MapSky::lighting holds parseMapEnv(0..2); a slot past the
    // map's preset count is the auto pick, so its presetIndex differs: no lights).
    json lights = json::array();
    json backlight = nullptr;
    float shadow = 0;
    if (size_t(p) < sky.lighting.size() && sky.lighting[size_t(p)].present && sky.lighting[size_t(p)].presetIndex == p) {
        const auto& L = sky.lighting[size_t(p)];
        for (const auto& l : L.lights) {
            // The same conversion as light.sun.unityForward: the normalised
            // travel direction through map_to_unity.
            float d[3] = {l.direction[0], l.direction[1], l.direction[2]}, uf[3];
            const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len > 1e-6f) for (float& c : d) c /= len;
            cw::map_to_unity(d, uf);
            lights.push_back({{"color", vec(l.color, 3)}, {"intensity", l.intensity}, {"unityForward", vec(uf, 3)}});
        }
        shadow = L.shadowInfluence;
        if (L.hasBacklight) backlight = {{"color", vec(L.backlightColor, 3)}, {"intensity", L.backlightIntensity}};
    }
    env["lights"] = lights;
    env["shadowInfluence"] = shadow;
    env["backlight"] = backlight;

    // Haze and effect come from the day slot (0): the client takes slot 0 at t = 1 and slot 2
    // only on an env flag (docs/research/gw2-sky.md A.2); light.presetIndex is slot 0 too unless
    // slot 0 has no lit light (then the brightest; the Mists vault's slot 2 has an all-zero haze
    // and its CLUT sits in slots 0 and 1). Slot p when the map has no slot 0.
    const int daySlot = 0;
    env["hazeEffectPreset"] = daySlot;
    const auto* h = slot_or_first(sky.haze, daySlot);
    env["haze"] = h ? haze_json(*h) : json(nullptr);

    // Wind: the day slot's raw bytes (the Unity vegetation wind reads them; how the client
    // makes its Wind / WindGust uniforms from them is not traced).
    json wind = nullptr;
    if (const auto* w = slot_or_first(sky.wind, daySlot)) {
        wind = {{"azimuth", w->azimuth}, {"elevation", w->elevation}, {"noise", w->noise}, {"speed", w->speed},
                {"gust", w->gust}, {"gustFreq", w->gustFreq}};
        wind["gustSpeed"] = w->hasGustSpeed ? json(w->gustSpeed) : json(nullptr);
    }
    env["wind"] = wind;

    // 2026-10-25: the night slot (1) for a day / night cycle: the client blends haze slot 0 (t = 1)
    // and slot 1 (t = 0) by the day weight (gw2-sky.md A.2, derived); lighting slot 1 as night is
    // the same three-slot layout, UNPROVEN for the lights. Null when the map has no slot 1.
    json night = nullptr;
    if (sky.lighting.size() > 1 && sky.lighting[1].present) {
        json nl = json::array();
        for (const auto& l : sky.lighting[1].lights) {
            float d[3] = {l.direction[0], l.direction[1], l.direction[2]}, uf[3];
            const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len > 1e-6f) for (float& c : d) c /= len;
            cw::map_to_unity(d, uf);
            nl.push_back({{"color", vec(l.color, 3)}, {"intensity", l.intensity}, {"unityForward", vec(uf, 3)}});
        }
        const auto* nh = sky.haze.size() > 1 ? &sky.haze[1] : nullptr;
        night = {{"lights", nl}, {"haze", nh ? haze_json(*nh) : json(nullptr)}};
    }
    env["night"] = night;

    // One effect block as JSON; its clut path from @p cl ({fileId, path, layout}) when the fileIds match.
    auto effect_json = [&](const E* e, const json& cl) -> json {
        if (!e) return nullptr;
        json effect = json::object();
        auto put4 = [&](const char* k, uint32_t bit, const float* v) { if (e->has & bit) effect[k] = vec(v, 4); };
        auto put1 = [&](const char* k, uint32_t bit, float v) { if (e->has & bit) effect[k] = v; };
        put4("glow", E::Glow, e->glow);
        put4("glowLevel", E::GlowLevel, e->glowLevel);
        put1("glowAmplify", E::GlowAmplify, e->glowAmplify);
        put4("tintColor", E::TintColor, e->tintColor);
        put4("tintTargetColor", E::TintTargetColor, e->tintTargetColor);
        put1("tintAmount", E::TintAmount, e->tintAmount);
        put1("tintFocus", E::TintFocus, e->tintFocus);
        put1("saturation", E::Saturation, e->saturation);
        put1("focalDepth", E::FocalDepth, e->focalDepth);
        put1("focalRange", E::FocalRange, e->focalRange);
        put1("ssaoAmount", E::SsaoAmount, e->ssaoAmount);
        put1("ssaoBrighten", E::SsaoBrighten, e->ssaoBrighten);
        put1("ssaoContrast", E::SsaoContrast, e->ssaoContrast);
        put1("ssaoSunScale", E::SsaoSunScale, e->ssaoSunScale);
        if (e->has & E::Flags) effect["flags"] = e->flags;
        if (e->has & E::Clut) {
            const bool ok = e->clutFile && cl.is_object() && cl.value("fileId", 0u) == e->clutFile &&
                            cl.contains("path") && cl["path"].is_string();
            effect["clutFileId"] = e->clutFile ? json(e->clutFile) : json(nullptr);
            effect["clut"] = ok ? cl["path"] : json(nullptr);
            effect["clutLayout"] = ok && cl.contains("layout") ? cl["layout"] : json(nullptr);
        }
        return effect;
    };
    env["effect"] = effect_json(slot_or_first(sky.effect, daySlot), clut);

    // Per-zone haze (dataLocalArray): the zone's own slot (else its slot 0) and
    // the Unity-frame (x, z) box of its shapes; zones without haze or shapes are left out.
    json zones = json::array();
    for (const auto& z : sky.zones) {
        const auto* zh = slot_or_first(z.haze, daySlot);
        if (!zh) continue;
        float b[4] = {0, 0, 0, 0};
        bool any = false;
        for (const auto& poly : z.shapes)
            for (const auto& v : poly) {
                if (!std::isfinite(v[0]) || !std::isfinite(v[1])) continue;
                // map (x, y, z) -> Unity (x, -z, y): Unity x = map x, Unity z = map y.
                if (!any) { b[0] = b[2] = v[0]; b[1] = b[3] = v[1]; any = true; }
                b[0] = std::min(b[0], v[0]); b[1] = std::min(b[1], v[1]);
                b[2] = std::max(b[2], v[0]); b[3] = std::max(b[3], v[1]);
            }
        if (!any) continue;
        json zj = {{"name", z.name}, {"haze", haze_json(*zh)}, {"boundsUnity", vec(b, 4)}};
        // 2026-11-10: the zone's own night haze, post effect, lights and shapes (Comosus Isle's cave: a purple
        // rig, its own clut). shapes: the polygons as boundsUnity (Unity x = map x, Unity z = map y, map units).
        zj["hazeNight"] = z.haze.size() > 1 ? haze_json(z.haze[1]) : json(nullptr);
        auto zclut = [&](const E* e) -> json {
            if (!e || !clut.is_object() || !clut.contains("zones")) return nullptr;
            const std::string key = std::to_string(e->clutFile);
            return clut["zones"].contains(key) ? clut["zones"][key] : json(nullptr);
        };
        const E* zd = slot_or_first(z.effect, daySlot);
        const E* zn = z.effect.size() > 1 ? &z.effect[1] : nullptr;
        zj["effect"] = effect_json(zd, zclut(zd));
        zj["effectNight"] = effect_json(zn, zclut(zn));
        auto lights_json = [&](size_t k) -> json {
            if (k >= z.lighting.size() || !z.lighting[k].present) return nullptr;
            json ls = json::array();
            for (const auto& l : z.lighting[k].lights) {
                float d[3] = {l.direction[0], l.direction[1], l.direction[2]}, uf[3];
                const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (len > 1e-6f) for (float& c : d) c /= len;
                cw::map_to_unity(d, uf);
                ls.push_back({{"color", vec(l.color, 3)}, {"intensity", l.intensity}, {"unityForward", vec(uf, 3)}});
            }
            return ls;
        };
        zj["lights"] = lights_json(0);
        zj["lightsNight"] = lights_json(1);
        // shapes: {points [[x, y], ...] map units, Unity x = map x / z = map y; yRange [lo, hi] Unity up in map units
        // (center.z -/+ height / 2, up = -z); fadeInner / fadeOuter / fadeVertical map units; type}
        json shapes = json::array();
        for (size_t k = 0; k < z.shapes.size(); ++k) {
            json pj = json::array();
            for (const auto& v : z.shapes[k])
                if (std::isfinite(v[0]) && std::isfinite(v[1])) pj.push_back({v[0], v[1]});
            if (pj.size() < 3) continue;
            json sj = {{"points", pj}};
            if (k < z.shapeInfo.size()) {
                const auto& si = z.shapeInfo[k];
                const float up = -si.center[2], half = 0.5f * si.height;
                if (std::isfinite(up) && std::isfinite(half) && half > 0) sj["yRange"] = {up - half, up + half};
                sj["fadeInner"] = std::isfinite(si.fadeInner) ? si.fadeInner : 0.f;
                sj["fadeOuter"] = std::isfinite(si.fadeOuter) ? si.fadeOuter : 0.f;
                sj["fadeVertical"] = std::isfinite(si.fadeVertical) ? si.fadeVertical : 0.f;
                sj["type"] = si.type;
            }
            shapes.push_back(std::move(sj));
        }
        zj["shapes"] = shapes;
        zones.push_back(std::move(zj));
    }
    env["zones"] = zones;

    // 2026-11-10: dataOverrideArray, whole-map presets switched on by name (Comosus Isle's homestead atmospheres):
    // their haze, effect (clut from clut["zones"]) and lighting rig, day and night slots, as the zones'.
    json overrides = json::array();
    for (const auto& o : sky.overrides) {
        auto oclut = [&](const E* e) -> json {
            if (!e || !clut.is_object() || !clut.contains("zones")) return nullptr;
            const std::string key = std::to_string(e->clutFile);
            return clut["zones"].contains(key) ? clut["zones"][key] : json(nullptr);
        };
        auto olights = [&](size_t k) -> json {
            if (k >= o.lighting.size() || !o.lighting[k].present) return nullptr;
            json ls = json::array();
            for (const auto& l : o.lighting[k].lights) {
                float d[3] = {l.direction[0], l.direction[1], l.direction[2]}, uf[3];
                const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (len > 1e-6f) for (float& c : d) c /= len;
                cw::map_to_unity(d, uf);
                ls.push_back({{"color", vec(l.color, 3)}, {"intensity", l.intensity}, {"unityForward", vec(uf, 3)}});
            }
            return ls;
        };
        const E* od = slot_or_first(o.effect, daySlot);
        const E* on = o.effect.size() > 1 ? &o.effect[1] : nullptr;
        const auto* oh = slot_or_first(o.haze, daySlot);
        overrides.push_back({{"name", o.name}, {"token", std::to_string(o.token)},
                             {"haze", oh ? haze_json(*oh) : json(nullptr)},
                             {"hazeNight", o.haze.size() > 1 ? haze_json(o.haze[1]) : json(nullptr)},
                             {"effect", effect_json(od, oclut(od))}, {"effectNight", effect_json(on, oclut(on))},
                             {"lights", olights(0)}, {"lightsNight", olights(1)}});
    }
    env["overrides"] = overrides;

    // Ambient particle fields (dataGlobal; docs/research/gw2-particle-fields.md): raw values,
    // pairs {min, max}; the direction also in the Unity frame; the texture as @p fieldTextures
    // wrote it ({fileId: path}), else null.
    json fields = json::array();
    for (const auto& f : sky.particleFields) {
        float uf[3];
        cw::map_to_unity(f.fieldDirection, uf);
        const std::string key = std::to_string(f.texFile);
        const bool tex = f.texFile && fieldTextures.is_object() && fieldTextures.contains(key);
        fields.push_back({{"name", f.name}, {"type", f.type}, {"flags", f.flags},
                          {"particleCount", f.particleCount}, {"extent", f.extent}, {"seed", f.seed},
                          {"altitude", f.altitude}, {"depth", f.depth}, {"fade", f.fade},
                          {"clusterCount", f.clusterCount}, {"clustering", vec(f.clustering, 2)},
                          {"deviation", f.deviation}, {"deviationSpeed", vec(f.deviationSpeed, 2)},
                          {"speed", vec(f.speed, 2)}, {"fieldDirection", vec(f.fieldDirection, 3)},
                          {"fieldDirectionUnity", vec(uf, 3)}, {"lifetime", vec(f.lifetime, 2)},
                          {"period", vec(f.period, 2)}, {"opacity", vec(f.opacity, 2)},
                          {"angle", vec(f.angle, 2)}, {"rotation", vec(f.rotation, 2)},
                          {"scaleX", vec(f.scaleX, 2)}, {"scaleY", vec(f.scaleY, 2)},
                          {"texColRow", {f.texColRow[0], f.texColRow[1]}}, {"texFPS", f.texFPS},
                          {"texFileId", f.texFile ? json(f.texFile) : json(nullptr)},
                          {"texture", tex ? fieldTextures[key] : json(nullptr)}});
    }
    env["particleFields"] = fields;
    json cutouts = json::array();
    for (const auto& c : sky.particleFieldCutouts)
        cutouts.push_back({{"name", c.name}, {"x", vec(c.x, 4)}, {"y", vec(c.y, 4)}, {"z", vec(c.z, 4)}});
    env["particleFieldCutouts"] = cutouts;

    // Cloud layers (dataGlobal; docs/research/gw2-sky.md §10): raw values, every attribute set
    // (0 day, 1 night, 2 the camera.z > level set), the plane factor m = 0.5925 + 0.4075 extent
    // (§10.2), fadeEnd / fadeWidth from the last set (the client's import keeps those, §10.1),
    // the sky distance F0 the plane size scales with (§7.1); the texture as @p cloudTextures wrote it.
    json clouds = json::array();
    for (const auto& L : sky.clouds) {
        const std::string key = std::to_string(L.texture);
        const bool tex = L.texture && cloudTextures.is_object() && cloudTextures.contains(key);
        json attrs = json::array();
        for (const auto& A : L.attributes)
            attrs.push_back({{"brightness", A.brightness}, {"density", A.density}, {"haze", A.haze},
                             {"lightIntensity", A.lightIntensity}, {"velocity", vec(A.velocity, 2)},
                             {"fadeEnd", A.fadeEnd}, {"fadeWidth", A.fadeWidth}});
        const float fadeEnd = L.attributes.empty() ? 0.0f : L.attributes.back().fadeEnd;
        const float fadeWidth = L.attributes.empty() ? 0.0f : L.attributes.back().fadeWidth;
        clouds.push_back({{"name", L.name}, {"altitude", L.altitude}, {"cutOut", L.cutOut}, {"depth", L.depth},
                          {"extent", L.extent}, {"scale", L.scale}, {"m", 0.5925f + 0.4075f * L.extent},
                          {"fadeEnd", fadeEnd}, {"fadeWidth", fadeWidth}, {"attributes", attrs},
                          {"texFileId", L.texture ? json(L.texture) : json(nullptr)},
                          {"texture", tex ? cloudTextures[key] : json(nullptr)}});
    }
    env["skyDistance"] = sky.skyDistance;
    env["skyLightIntensity"] = {sky.params.dayLightIntensity, sky.params.nightLightIntensity};   // sunClr.w factor (§10.3)
    env["clouds"] = clouds;

    // Sky cards (dataGlobal; gw2-sky.md §9): raw, day and night attribute sets (latitude as stored,
    // 0..1 = horizon..zenith; azimuth radians; speed the spin, radians per second), flags and
    // location as stored, the material's fileId (material cards have no texture); each texture as
    // @p cardTextures wrote it. The sky params' haze terms the cards' haze reads (§9.4 skypara).
    auto card_attr = [&](const castlemist::model::Extractor::MapSkyCardAttr& A) {
        const std::string key = std::to_string(A.texture);
        const bool tex = A.texture && cardTextures.is_object() && cardTextures.contains(key);
        return json{{"texFileId", A.texture ? json(A.texture) : json(nullptr)},
                    {"texture", tex ? cardTextures[key] : json(nullptr)},
                    {"azimuth", A.azimuth}, {"latitude", A.latitude}, {"speed", A.speed},
                    {"scale", vec(A.scale, 2)}, {"textureUV", vec(A.textureUV, 4)},
                    {"brightness", A.brightness}, {"density", A.density}, {"hazeDensity", A.hazeDensity},
                    {"minHaze", A.minHaze}, {"lightIntensity", A.lightIntensity}};
    };
    json cards = json::array();
    for (const auto& k : sky.cards)
        cards.push_back({{"name", k.name}, {"flags", k.flags}, {"location", vec(k.location, 3)},
                         {"materialFileId", k.materialFile ? json(k.materialFile) : json(nullptr)},
                         {"day", card_attr(k.day)}, {"night", card_attr(k.night)}});
    env["skyCards"] = cards;
    const auto& sp = sky.params;
    env["skyHaze"] = {{"bottom", {sp.dayHazeBottom, sp.nightHazeBottom}},
                      {"falloff", {sp.dayHazeFalloff, sp.nightHazeFalloff}},
                      {"density", {sp.dayHazeDensity, sp.nightHazeDensity}}};
    return env;
}

json map_piece_json(const cw::MapPiece& p) {
    const double m = cw::kMapUnitsPerMetre;
    json j = {{"rect", vec(p.rect, 4)},
              {"sizeMetres", {std::round((double(p.rect[2]) - p.rect[0]) / m * 100) / 100, std::round((double(p.rect[3]) - p.rect[1]) / m * 100) / 100}},
              {"moved", vec(p.shift, 2)},
              {"mapBounds", nullptr},
              {"note", "only this piece of the map is here. rect and mapBounds are x0, y0, x1, y1 in the map's own numbers; "
                       "a place in these files plus moved is its place in the map"}};
    if (p.hasMapBounds && finite_all(p.mapBounds, 4)) j["mapBounds"] = vec(p.mapBounds, 4);
    return j;
}

json world_manifest_json(const WorldManifestInput& in) {
    static const cw::WorldScene kNoScene;
    static const WorldFolderOptions kDefaults;
    const cw::WorldScene& s = in.scene ? *in.scene : kNoScene;
    std::vector<std::string> notes;   // the writer's own warnings, after the input's

    // Options are numbers the user can set; a non-finite one falls back to its
    // default so every settings value stays finite (ruling W6).
    WorldFolderOptions o = in.opts ? *in.opts : kDefaults;
    auto finite_option = [&](float& v, float def, const char* name) {
        if (std::isfinite(v)) return;
        notes.push_back(std::string("manifest: option ") + name + " is not finite; the default is written");
        v = def;
    };
    finite_option(o.unityScale, kDefaults.unityScale, "unityScale");
    finite_option(o.groundRepeats, kDefaults.groundRepeats, "groundRepeats");
    if (!std::isfinite(o.budget.maxTextureMB)) {
        notes.push_back("manifest: option budget.maxTextureMB is not finite; the default is written");
        o.budget.maxTextureMB = kDefaults.budget.maxTextureMB;
    }

    json man;
    man["format"] = "castlemist-world";
    man["version"] = kWorldManifestVersion;
    man["castlemist"] = CASTLEMIST_VERSION_STRING;
    const bool boundsOk = s.hasBounds && finite_all(s.bounds, 4);
    if (s.hasBounds && !boundsOk) notes.push_back("manifest: non-finite number at map.bounds; bounds written as null");
    man["map"] = {{"fileId", s.mapFileId}, {"bounds", boundsOk ? vec(s.bounds, 4) : json(nullptr)}};
    if (!s.mapName.empty()) {   // the game's own text, never a guess; left out when not known
        man["map"]["name"] = s.mapName;
        man["map"]["nameMapId"] = s.mapNameId;
    }
    map_def_json(s.mapDef, man["map"]);   // WP13
    if (s.piece) man["piece"] = map_piece_json(*s.piece);

    const auto root = map_to_gltf_root(1);
    man["frame"] = {
        {"space", "gw2-map"}, {"handedness", "left"}, {"east", "+X"}, {"north", "+Y"}, {"up", "-Z"},
        {"toUnity", conversion_rows(&cw::map_to_unity)},
        {"toBlender", conversion_rows(&cw::map_to_blender)},
        {"gltfRoot", vec(root.data(), 16)},
        {"units",
         {{"perMetre", cw::kMapUnitsPerMetre},
          {"status", "measured"},
          {"source", "docs/research/gw2-world-frame.md \xc2\xa7" "1.3"},
          {"unityScale",
           {{"value", o.unityScale}, {"status", "measured"}, {"source", "one map unit is one inch (0.0254 m)"}}}}}};

    std::vector<std::string> settingWarnings;
    json settings = json::object();
    std::vector<ManifestSetting> settingRows = world_export_settings(o, &s);
    if (in.unityTerrain.is_object()) {   // the terrain rows come with the block (world-foliage spec D11)
        const std::vector<ManifestSetting> ut = unity_terrain_settings();
        settingRows.insert(settingRows.end(), ut.begin(), ut.end());
    }
    for (const ManifestSetting& st : settingRows) {
        assert(first_non_finite(st.value, st.name).empty());   // code constants and the finite options above
        settings[st.name] = {{"value", st.value}, {"status", st.status}, {"source", st.source}};
        if (st.status == "UNPROVEN")
            settingWarnings.push_back("settings: " + st.name + " = " + st.value.dump() + " is UNPROVEN (" +
                                      st.source + ")");
    }
    man["settings"] = settings;
    man["terrain"] = terrain_json(s.terrain, o.region, o.groundRepeats, notes);

    std::unordered_map<uint32_t, size_t> modelPos;   // scene index -> position in models[]
    json models = json::array();
    size_t modelsFailed = 0, modelsEmpty = 0;   // modelsFailed: every model not ok, the empty ones too
    for (size_t k = 0; k < in.models.size(); ++k) {
        const ManifestModel& m = in.models[k];
        modelPos.emplace(m.index, k);
        if (!m.ok) ++modelsFailed;
        if (!m.ok && m.empty) ++modelsEmpty;
        models.push_back(model_json(m, notes));
    }
    man["models"] = models;

    size_t props = 0, written = 0, skippedTrs = 0, skippedModel = 0, skippedEmpty = 0, skippedCell = 0, chunks = 0,
           collisionInstances = 0;
    bool flatWater = false, waterZWarned = false;
    const bool hasPreset = cw::water_has_preset(s);
    const bool planeZOk = std::isfinite(s.water.planeZ);
    float lo[2] = {0, 0}, hi[2] = {0, 0};   // the kept cells' extent, for the probe
    bool anyRect = false;
    json cells = json::array();
    std::unordered_map<uint64_t, const std::vector<uint32_t>*> propLayers;   // laye: prop guid -> layer ids
    for (const auto& [g, ids] : s.environment.layers.props)
        if (g && !ids.empty()) propLayers[g] = &ids;
    const bool foliageOn = in.foliage.is_object();
    uint64_t foliageRecords = 0, foliageColliderTrees = 0;
    size_t looked = 0;   // instances with a look
    std::vector<char> propModel(in.models.size(), 0);   // models[] positions a written cell's prop uses
    for (const ManifestCell& mc : in.cells) {
        if (!mc.cell) continue;
        const cw::Cell& c = *mc.cell;
        // Ruling W6: a cell whose rect, origin or budget is not finite is dropped.
        const char* bad = !finite_all(c.rect, 4)        ? "rect"
                          : !finite_all(c.origin, 3)    ? "origin"
                          : !std::isfinite(c.textureMB) ? "budget.textureMB"
                                                        : nullptr;
        if (bad) {
            props += c.props.size();
            skippedCell += c.props.size();
            notes.push_back("cells: " + c.id + " dropped: non-finite number in " + bad);
            continue;
        }
        if (!c.all) {
            chunks += size_t(std::max(0, c.w)) * size_t(std::max(0, c.h));
            if (!anyRect) { lo[0] = c.rect[0]; lo[1] = c.rect[1]; hi[0] = c.rect[2]; hi[1] = c.rect[3]; anyRect = true; }
            lo[0] = std::min(lo[0], c.rect[0]); lo[1] = std::min(lo[1], c.rect[1]);
            hi[0] = std::max(hi[0], c.rect[2]); hi[1] = std::max(hi[1], c.rect[3]);
        }
        if (o.collision) collisionInstances += c.collision.size();
        json water = nullptr;
        const bool flat = mc.water.empty() && s.water.hasPlane && !hasPreset && build_cell_water(s, c, o.waterTexelsPerChunk).vertices() > 0;
        if ((!mc.water.empty() || flat) && !planeZOk) {
            if (!waterZWarned) notes.push_back("manifest: non-finite number at water.z; cell water written as null");
            waterZWarned = true;
        } else if (!mc.water.empty()) {
            water = {{"texture", mc.water}, {"z", s.water.planeZ}};
        } else if (flat) {
            water = {{"texture", nullptr}, {"z", s.water.planeZ}, {"note", kFlatWaterNote}};
            flatWater = true;
        }
        json instances = json::array();
        for (uint32_t pi : c.props) {
            ++props;
            const auto mp = pi < s.props.size() ? modelPos.find(s.props[pi].model) : modelPos.end();
            if (mp != modelPos.end()) propModel[mp->second] = 1;
            if (mp == modelPos.end() || !in.models[mp->second].ok) {
                // An empty model (no drawable meshes) is not a failure (final review M1).
                if (mp != modelPos.end() && in.models[mp->second].empty) ++skippedEmpty;
                else ++skippedModel;
                continue;
            }
            const cw::PropInstance& p = s.props[pi];
            UnityTrs u{};
            if (!unity_trs(p.world, c.origin, u)) { ++skippedTrs; continue; }   // also every non-finite m
            const std::string clip = in.clipOf ? in.clipOf(pi) : std::string();
            instances.push_back({{"prop", pi},
                                 {"model", mp->second},
                                 {"group", p.group},
                                 {"m", vec(p.world, 16)},
                                 {"unity", {{"t", vec(u.t, 3)}, {"r", vec(u.r, 4)}, {"s", u.s}}},
                                 {"clip", str_or_null(clip)}});
            // A clip that plays once and holds its end (gw2-proofs-maps.md section 3).
            if (!clip.empty() && (p.flags & cw::kPropPlayOnce)) instances.back()["once"] = true;
            // Task 15b: the placement's own LOD distances (OVERRIDE_LOD), model units.
            float lod[2];
            if (prop_lod_override(p.lod1, p.lod2, p.flags, lod)) instances.back()["lod"] = {lod[0], lod[1]};
            // 2026-10-27: the prop's colour (PackMapPropObj.color, byte4) as stored, when it is not the
            // neutral 0x80 x 4 nor 0 x 4 (propInstanceArray's unset): the shaders' ModelColor (x 2 in
            // them; Mad King's Labyrinth's green torch fires 233262 are 00 B9 22 80; byte order read as
            // B, G, R, A, UNPROVEN).
            const bool neutral = p.color[0] == 0x80 && p.color[1] == 0x80 && p.color[2] == 0x80 && p.color[3] == 0x80;
            const bool unset = !p.color[0] && !p.color[1] && !p.color[2] && !p.color[3];
            if (!neutral && !unset)
                instances.back()["color"] = {p.color[0], p.color[1], p.color[2], p.color[3]};
            // 2026-11-10: the placement's texture swaps (prp2 blitTextures, fileIds, 0 = none) when any; the
            // files are in textures/<fileId>.png (world_folder.cpp), the model's materials.json "blit" names them.
            if (std::any_of(std::begin(p.blit), std::end(p.blit), [](uint32_t f) { return f != 0; }))
                instances.back()["blit"] = std::vector<uint32_t>(p.blit, p.blit + std::max<uint32_t>(p.blitCount, 1));
            if (const int look = in.lookOf ? in.lookOf(pi) : -1; look >= 0) {
                instances.back()["look"] = look;
                ++looked;
            }
            // The placement's own shader values (prp2 constants), by mesh of the model's file.
            if (!p.constants.empty()) {
                json& own = instances.back()["constants"] = json::array();
                for (const cw::PropConstant& k : p.constants)
                    own.push_back({{"name", k.name}, {"value", {k.value[0], k.value[1], k.value[2], k.value[3]}}, {"mesh", k.mesh}});
            }
            // 2026-10-25: the laye chunk's layers of this prop (festivals, story states), as stored.
            if (const auto pl = propLayers.find(p.guid); p.guid && pl != propLayers.end()) instances.back()["layers"] = *pl->second;
            // WP07: the prp2 placement's flags (MapPropFlags, when non-zero) and guid (a decimal string; the key laye
            // props[] and havk propModels' token use), as stored.
            if (p.flags) instances.back()["flags"] = p.flags;
            if (p.guid) instances.back()["guid"] = u64_str(p.guid);
            ++written;
        }
        json foliage = nullptr;
        if (foliageOn && !mc.foliageFile.empty()) {
            foliage = {{"file", mc.foliageFile}, {"records", mc.foliageRecords}, {"colliderTrees", mc.colliderTrees},
                       {"triangles", mc.foliageTriangles}};
            if (!mc.foliageColors.empty()) foliage["colors"] = mc.foliageColors;
            foliageRecords += mc.foliageRecords;
            foliageColliderTrees += mc.colliderTrees;
        }
        cells.push_back(
            {{"id", c.id},
             {"chunks", c.all ? json(nullptr) : json{c.cx0, c.cy0, c.cx0 + c.w - 1, c.cy0 + c.h - 1}},
             {"rect", vec(c.rect, 4)},
             {"origin", vec(c.origin, 3)},
             {"glb", mc.glb},
             {"fbx", nullptr},
             {"albedo", str_or_null(mc.albedo)},
             {"albedoSize", mc.albedo.empty() ? json(nullptr) : json{mc.albedoW, mc.albedoH}},
             {"water", water},
             {"colliderParts", mc.colliderParts},
             {"colliderTriangles", mc.colliderTriangles},
             {"propColliders", mc.propColliders},
             {"budget", {{"triangles", c.triangles}, {"textureMB", c.textureMB}, {"split", c.split},
                         {"overBudget", c.overBudget}}},
             {"instances", instances},
             {"foliage", foliage}});
        // 2026-12-21: every chunk of the cell is a hole, so its glb has no Terrain node: the importers
        // must not look for one. Left out otherwise.
        if (!c.all && cell_ground_all_cut(s.terrain, c)) cells.back()["terrain"] = false;
    }
    man["cells"] = cells;
    // World foliage (world-foliage spec "manifest.json additions"): the block as given,
    // null when a stored layer value is not finite (ruling W6, warned).
    json foliageBlock = foliageOn ? finite_or_null(in.foliage, "foliage", notes) : json(nullptr);
    if (foliageBlock.is_object()) man["foliage"] = foliageBlock;
    // unityTerrain (world-foliage spec D7): the block as given, left out when not finite (warned).
    const json unityTerrain =
        in.unityTerrain.is_object() ? finite_or_null(in.unityTerrain, "unityTerrain", notes) : json(nullptr);
    if (unityTerrain.is_object()) man["unityTerrain"] = unityTerrain;
    man["water"] = finite_or_null(water_json(s, in.waterTextures), "water", notes);
    if (man["water"].is_object()) man["water"]["data"] = water_extra_json(s, notes);   // WP07

    // sky: only the schema's keys (json, default: strings; equirect: string or null).
    json sky = nullptr;
    if (in.sky.is_object()) {
        const json& k = in.sky;
        const bool ok = k.contains("json") && k["json"].is_string() && k.contains("default") && k["default"].is_string() &&
                        (!k.contains("equirect") || k["equirect"].is_string() || k["equirect"].is_null());
        if (ok) {
            sky = {{"json", k["json"]}, {"default", k["default"]}};
            if (k.contains("equirect")) sky["equirect"] = k["equirect"];
        } else {
            notes.push_back("manifest: sky lacks a string json / default; sky written as null");
        }
    }
    man["sky"] = sky;
    // textures (optional, ruling W8): only the schema's keys; a malformed block is left out.
    if (in.textures.is_object()) {
        const json& t = in.textures;
        if (t.contains("dir") && t["dir"].is_string() && t.contains("count") && t["count"].is_number_integer() &&
            t["count"].get<int64_t>() >= 0)
            man["textures"] = {{"dir", t["dir"]}, {"count", t["count"]}};
        else
            notes.push_back("manifest: textures lacks a string dir / count; textures left out");
    }
    if (in.lookOf) {
        size_t looks = 0;
        for (const ManifestModel& m : in.models) looks += m.looks.size();
        man["propLooks"] = {{"looks", looks}, {"instances", looked}};
    }
    // sharedMaterials (optional, Task 15d): as the writer built it.
    if (in.sharedMaterials.is_object()) man["sharedMaterials"] = in.sharedMaterials;
    man["light"] = finite_or_null(in.light.is_object() ? in.light : world_light_json(s.environment.light), "light", notes);
    // environment (lights, haze, effect): the slot of light.presetIndex, else 0.
    man["environment"] = finite_or_null(
        world_environment_json(s.environment.sky, s.environment.light.presetIndex, in.environmentClut,
                               in.particleFieldTextures, in.cloudTextures, in.cardTextures), "environment",
        notes);
    if (in.liveStars.is_object()) {
        if (man["environment"].is_object()) man["environment"]["stars"] = in.liveStars;
        else notes.push_back("manifest: no environment block, so the 3D stars are left out; the baked sky has none either");
    }

    // spawn: only map (three finite numbers) and unity = map_to_unity(map), always recomputed.
    json spawn = nullptr;
    float spawnMap[3];
    const bool spawnOk = in.spawn.is_object() && in.spawn.contains("map") && finite_vec3(in.spawn["map"], spawnMap);
    if (spawnOk) {
        float up[3];
        cw::map_to_unity(spawnMap, up);
        spawn = {{"map", vec(spawnMap, 3)}, {"unity", vec(up, 3)}};
    } else if (in.spawn.is_object()) {
        notes.push_back("manifest: spawn.map is not three finite numbers; spawn written as null");
    }
    man["spawn"] = spawn;
    man["mapLights"] = finite_or_null(map_lights_json(s.environment.lights, s.environment.layers), "mapLights", notes);
    if (man["mapLights"].is_object()) man["mapLights"]["data"] = map_lights_extra_json(s.environment.lights, notes);   // WP07
    man["cubemaps"] = cubemaps_json(s.environment.cubemaps, in.cubemapFiles, notes);                                  // WP07
    man["chunks"] = chunks_json(s.chunks);                                                                            // WP07
    man["interestPoints"] = interest_points_json(s.extras.mission, notes);                                           // WP13
    man["areas"] = areas_json(s.extras.areas, notes);                                                                // WP13
    if (man["environment"].is_object() && s.extras.spawns.present)
        man["environment"]["spawns"] = env_spawns_json(s.extras.spawns, notes);                                      // WP13
    // 2026-10-25: the laye chunk's layers: id, metaData as stored, and how many props / light
    // groups name each (instances[].layers, mapLights.lights[].layers).
    {
        std::unordered_map<uint32_t, std::pair<size_t, size_t>> uses;
        for (const auto& pr : s.environment.layers.props) for (uint32_t id : pr.second) ++uses[id].first;
        for (const auto& lg : s.environment.layers.lights) for (uint32_t id : lg.second) ++uses[id].second;
        json ls = json::array();
        for (const auto& L : s.environment.layers.layers) {
            json meta = json::array();
            for (const auto& q : L.meta) meta.push_back({q[0], q[1], q[2], q[3]});
            ls.push_back({{"id", L.id}, {"meta", meta}, {"props", uses[L.id].first}, {"lightGroups", uses[L.id].second}});
        }
        man["layers"] = ls;
    }

    // The probe sits at the spawn, or at the centre of the kept cells (else the bounds) with z 0.
    float pm[3] = {0, 0, 0};
    if (spawnOk) {
        std::copy(spawnMap, spawnMap + 3, pm);
    } else {
        if (!anyRect && boundsOk) { lo[0] = s.bounds[0]; lo[1] = s.bounds[1]; hi[0] = s.bounds[2]; hi[1] = s.bounds[3]; }
        pm[0] = 0.5f * (lo[0] + hi[0]);
        pm[1] = 0.5f * (lo[1] + hi[1]);
    }
    float pu[3];
    cw::map_to_unity(pm, pu);
    man["frameProbe"] = finite_or_null({{"glb", "probe.glb"}, {"fbx", nullptr}, {"map", vec(pm, 3)}, {"unity", vec(pu, 3)},
                                        {"expect", frame_probe_expect()}},
                                       "frameProbe", notes);

    auto given = [&](const char* key) -> uint64_t {
        if (in.counts.is_object() && in.counts.contains(key) && in.counts[key].is_number_integer() &&
            in.counts[key].get<int64_t>() >= 0)
            return in.counts[key].get<uint64_t>();
        return 0;
    };
    man["counts"] = {{"props", props},
                     {"propsWritten", written},
                     {"propsSkipped", props - written},
                     {"models", in.models.size()},
                     {"modelsFailed", modelsFailed},
                     {"modelsEmpty", modelsEmpty},
                     {"collisionInstances", collisionInstances},
                     {"cells", cells.size()},
                     {"chunks", chunks},
                     {"chunksUnbaked", given("chunksUnbaked")},
                     {"animated", given("animated")},
                     {"animatedResolved", given("animatedResolved")},
                     {"clipsFailedDecode", given("clipsFailedDecode")}};
    if (foliageOn) {
        const json gf = in.counts.is_object() && in.counts.contains("foliage") && in.counts["foliage"].is_object()
                            ? in.counts["foliage"] : json::object();
        auto fgiven = [&](const char* key) -> uint64_t {
            if (gf.contains(key) && gf[key].is_number_integer() && gf[key].get<int64_t>() >= 0) return gf[key].get<uint64_t>();
            return 0;
        };
        // modelsFoliageOnly: foliage models that no written prop instance uses.
        uint64_t foliageOnly = 0;
        if (foliageBlock.is_object())
            for (const json& fm : foliageBlock["models"]) {
                const size_t k = fm["model"].get<size_t>();
                if (k < propModel.size() && !propModel[k]) ++foliageOnly;
            }
        man["counts"]["foliage"] = {{"records", foliageRecords},
                                    {"colliderTrees", foliageColliderTrees},
                                    {"scatter", fgiven("scatter")},
                                    {"density", fgiven("density")},
                                    {"modelsFoliageOnly", foliageOnly},
                                    {"skipped", fgiven("skipped")},
                                    {"failedModel", fgiven("failedModel")},
                                    {"emptyModel", fgiven("emptyModel")}};
        if (unityTerrain.is_object()) {
            uint64_t terrainTrees = 0, detailRecords = 0;
            for (const json& t : unityTerrain["tiles"]) {
                if (t["trees"].is_object()) terrainTrees += t["trees"]["records"].get<uint64_t>();
                for (const json& d : t["details"]) detailRecords += d["records"].get<uint64_t>();
            }
            man["counts"]["foliage"]["terrainTrees"] = terrainTrees;
            man["counts"]["foliage"]["detailRecords"] = detailRecords;
        }
    }

    std::vector<std::string> warnings = s.warnings;
    warnings.insert(warnings.end(), in.warnings.begin(), in.warnings.end());
    warnings.insert(warnings.end(), settingWarnings.begin(), settingWarnings.end());
    warnings.insert(warnings.end(), notes.begin(), notes.end());
    if (flatWater) warnings.push_back(kFlatWaterNote);
    if (skippedTrs)
        warnings.push_back("props: " + std::to_string(skippedTrs) +
                           " placements with a non-uniform or degenerate transform skipped");
    if (skippedModel)
        warnings.push_back("props: " + std::to_string(skippedModel) + " placements of failed or missing models skipped");
    if (skippedEmpty)
        warnings.push_back("props: " + std::to_string(skippedEmpty) +
                           " placements of empty models (no drawable meshes) skipped");
    if (skippedCell)
        warnings.push_back("props: " + std::to_string(skippedCell) + " placements in dropped cells skipped");
    man["warnings"] = warnings;
    assert(first_non_finite(man, "").empty());
    return man;
}

size_t set_manifest_fbx(const std::string& exportDirUtf8) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(std::u8string(exportDirUtf8.begin(), exportDirUtf8.end()));
    json man;
    {
        std::ifstream f(long_path(dir / "manifest.json"), std::ios::binary);
        if (!f) return 0;
        man = json::parse(f, nullptr, false);
    }
    if (man.is_discarded() || !man.is_object()) return 0;
    size_t set = 0;
    // `glb` is relative to the folder; the .fbx beside it has the same stem.
    auto fill = [&](json& block) {
        if (!block.is_object() || !block.contains("glb") || !block["glb"].is_string()) return;
        const std::string glb = block["glb"].get<std::string>();
        const fs::path rel = fs::path(std::u8string(glb.begin(), glb.end())).replace_extension(".fbx");
        std::error_code ec;
        if (fs::is_regular_file(long_path(dir / rel), ec)) {
            const std::u8string u = rel.generic_u8string();
            block["fbx"] = std::string(u.begin(), u.end());
            ++set;
        } else {
            block["fbx"] = nullptr;
        }
    };
    for (const char* list : {"cells", "models"})
        if (man.contains(list) && man[list].is_array())
            for (json& b : man[list]) fill(b);
    if (man.contains("frameProbe")) fill(man["frameProbe"]);

    // The shared atomic writer (core/write_atomic.h, C2 item 3).
    std::string why;
    if (!core::write_atomic(dir / "manifest.json", man.dump(2) + '\n', why)) return 0;
    return set;
}

} // namespace castlemist::exportgltf
