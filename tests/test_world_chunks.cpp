/// @file
/// @brief WP07: the map-chunk readers and diagnostics added for the exhaustive export: the `cube`
///        cubemap samples, the `rive` properties bags, the `havk` waterVolumes, the rest of the `lght`
///        chunk (groups, spot texture / shadow / LODs, portal and volume lights) and the terrain hole
///        statistics.
///
/// Every fixture is a hand-built 32-bit-pointer packfile (pfVersion 1) with a minimal template (the
/// pattern of test_native_materials.cpp), so these tests need no Gw2.dat and never skip.

#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/terrain.h"

#include <cstring>
#include <string>
#include <utility>
#include <vector>

using castlemist::model::Extractor;
using castlemist::model::json;

namespace {

void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8));
}
void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}
void put4cc(std::vector<uint8_t>& v, const char* s) {
    for (int i = 0; i < 4; ++i) v.push_back(uint8_t(s[i]));
}

/// @brief A 32-bit-pointer packfile holding one chunk of the given version.
std::vector<uint8_t> make_packfile(const char* chunk, uint16_t version, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> f;
    f.push_back('P'); f.push_back('F');
    put16(f, 0x0001);                   // pfVersion 1: 4-byte self-relative pointers
    put16(f, 0);
    put16(f, 12);                       // headerSize -> first chunk
    put4cc(f, "mapc");
    put4cc(f, chunk);
    put32(f, uint32_t(8 + payload.size()));
    put16(f, version);
    put16(f, 16);                       // chunk headerSize
    put32(f, 0);
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

/// @brief A chunk payload laid out by hand; pointers are self-relative.
struct Payload {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u8(size_t at, uint8_t v) { b[at] = v; }
    void u16(size_t at, uint16_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void ptr(size_t at, size_t target) { u32(at, uint32_t(target - at)); }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    /// A filename target naming fileId @p id (1..0xFF00): lo = 0x100 + id - 1, hi = 0x100.
    size_t file(uint32_t id) { size_t at = alloc(8); u16(at, uint16_t(0x100 + id - 1)); u16(at + 2, 0x100); return at; }
    /// A filename field at @p at naming @p id.
    void fileAt(size_t at, uint32_t id) { ptr(at, file(id)); }
    /// A UTF-16 string, 0-terminated.
    size_t wstr(const char* s) {
        const size_t n = std::strlen(s);
        size_t at = alloc(2 * (n + 1));
        for (size_t i = 0; i < n; ++i) u16(at + 2 * i, uint16_t(s[i]));
        return at;
    }
};

json field(const char* name, const char* kind) { return json{{"name", name}, {"kind", kind}}; }
json arrayOf(const char* name, const char* elemStruct) {
    return json{{"name", name}, {"kind", "array_ptr"}, {"element", json{{"struct", elemStruct}}}};
}
json arrayOfScalar(const char* name, const char* elem) {
    return json{{"name", name}, {"kind", "array_ptr"}, {"element", elem}};
}

} // namespace

// cube v4: every sample's position, eight filename slots and envID; params with their wchar envVolume.
CM_TEST(world_chunks, cube_samples_and_params) {
    json t;
    t["chunks"]["cube"]["4"] = "TCube";
    t["types"]["TCube"]["fields"] = json::array({arrayOf("sampleArray", "TSample"), arrayOf("paramsArray", "TParams")});
    json sf = json::array({field("position", "float3")});
    for (const char* n : {"filenameDayDefault", "filenameNightDefault", "filenameDayScript", "filenameNightScript",
                          "filenameDayDefaultHiRes", "filenameNightDefaultHiRes", "filenameDayScriptHiRes",
                          "filenameNightScriptHiRes"})
        sf.push_back(field(n, "filename"));
    sf.push_back(field("envID", "qword"));
    t["types"]["TSample"]["fields"] = sf;
    t["types"]["TParams"]["fields"] = json::array({field("modulateColor", "dword"), field("brightness", "float"),
                                                   field("contrast", "float"), field("blurPasses", "dword"),
                                                   field("envVolume", "wchar_ptr")});
    Payload p;
    const size_t root = p.alloc(16);
    const size_t s = p.alloc(2 * 52), pr = p.alloc(20);
    p.arr(root, 2, s);
    p.arr(root + 8, 1, pr);
    p.f32(s, 10.f); p.f32(s + 4, -20.f); p.f32(s + 8, -30.f);
    p.fileAt(s + 12, 5);            // dayDefault
    p.fileAt(s + 16, 6);            // nightDefault
    p.u64(s + 44, 0x1122334455667788ull);
    p.fileAt(s + 52 + 12, 7);       // sample 1 dayDefault only
    p.u32(pr, 0x80FF8040u); p.f32(pr + 4, 1.5f); p.f32(pr + 8, 0.75f); p.u32(pr + 12, 3);
    p.ptr(pr + 16, p.wstr("Cave"));
    const auto bytes = make_packfile("cube", 4, p.b);

    const auto c = Extractor(bytes, t).parseMapCubeMaps();
    CHECK(c.present);
    CHECK_EQ(c.version, uint16_t(4));
    CHECK_EQ(c.samples.size(), size_t(2));
    CHECK_EQ(c.samples[0].position[1], -20.f);
    CHECK_EQ(c.samples[0].dayDefault, uint32_t(5));
    CHECK_EQ(c.samples[0].nightDefault, uint32_t(6));
    CHECK_EQ(c.samples[0].dayScript, uint32_t(0));
    CHECK_EQ(c.samples[0].envId, uint64_t(0x1122334455667788ull));
    CHECK_EQ(c.samples[1].dayDefault, uint32_t(7));
    CHECK_EQ(c.params.size(), size_t(1));
    CHECK_EQ(c.params[0].blurPasses, uint32_t(3));
    CHECK_EQ(c.params[0].brightness, 1.5f);
    CHECK_EQ(c.params[0].envVolume, std::string("Cave"));
    CHECK(!Extractor(make_packfile("watr", 1, {}), t).parseMapCubeMaps().present);   // no cube chunk
}

// rive v6: guid, name, points and the raw properties bags of the river and its reaches.
CM_TEST(world_chunks, rive_properties_bags_kept_raw) {
    json t;
    t["chunks"]["rive"]["6"] = "TRivers";
    t["types"]["TRivers"]["fields"] = json::array({arrayOf("rivers", "TRiver")});
    t["types"]["TRiver"]["fields"] = json::array({field("guid", "qword"), field("name", "wchar_ptr"),
                                                  arrayOf("properties", "TProp"), arrayOfScalar("points", "float3"),
                                                  arrayOf("reaches", "TReach")});
    t["types"]["TProp"]["fields"] = json::array({field("type", "dword"), field("val", "qword"), field("strVal", "filename")});
    t["types"]["TReach"]["fields"] = json::array({arrayOf("properties", "TProp")});
    Payload p;
    const size_t root = p.alloc(8);
    const size_t r = p.alloc(36);
    p.arr(root, 1, r);
    p.u64(r, 0xFEDCBA9876543210ull);
    p.ptr(r + 8, p.wstr("Brook"));
    const size_t props = p.alloc(2 * 16);
    p.arr(r + 12, 2, props);
    p.u32(props, 0xABCD); p.u64(props + 4, 42);
    p.u32(props + 16, 0x1234); p.fileAt(props + 16 + 12, 9);
    const size_t pts = p.alloc(24);
    p.arr(r + 20, 2, pts);
    p.f32(pts, 1.f); p.f32(pts + 12, 4.f); p.f32(pts + 20, 6.f);
    const size_t reach = p.alloc(8), rprops = p.alloc(16);
    p.arr(r + 28, 1, reach);
    p.arr(reach, 1, rprops);
    p.u32(rprops, 77); p.u64(rprops + 4, 0xFFFFFFFFFFFFFFFFull);
    const auto bytes = make_packfile("rive", 6, p.b);

    const auto rv = Extractor(bytes, t).parseRivers();
    CHECK(rv.present);
    CHECK_EQ(rv.rivers.size(), size_t(1));
    const auto& river = rv.rivers[0];
    CHECK_EQ(river.name, std::string("Brook"));
    CHECK_EQ(river.guid, uint64_t(0xFEDCBA9876543210ull));
    CHECK_EQ(river.points.size(), size_t(6));
    CHECK_EQ(river.points[5], 6.f);
    CHECK_EQ(river.properties.size(), size_t(2));
    CHECK_EQ(river.properties[0].type, uint32_t(0xABCD));
    CHECK_EQ(river.properties[0].val, uint64_t(42));
    CHECK_EQ(river.properties[0].strVal, uint32_t(0));
    CHECK_EQ(river.properties[1].strVal, uint32_t(9));
    CHECK_EQ(river.reaches.size(), size_t(1));
    CHECK_EQ(river.reaches[0].size(), size_t(1));
    CHECK_EQ(river.reaches[0][0].type, uint32_t(77));
    CHECK_EQ(river.reaches[0][0].val, uint64_t(0xFFFFFFFFFFFFFFFFull));
}

// havk v16: waterVolumes read by field name.
CM_TEST(world_chunks, havk_water_volumes) {
    json t;
    t["chunks"]["havk"]["16"] = "THavk";
    t["types"]["THavk"]["fields"] = json::array({field("waterSurfaceZ", "float"), arrayOf("waterVolumes", "TVol")});
    t["types"]["TVol"]["fields"] = json::array({field("guid", "qword"), field("name", "wchar_ptr"), field("flags", "dword"),
                                                field("verticalRange", "float2"), arrayOfScalar("vertices", "float2")});
    Payload p;
    const size_t root = p.alloc(12);
    p.f32(root, -5.f);
    const size_t v = p.alloc(2 * 32);
    p.arr(root + 4, 2, v);
    p.u64(v, 99);
    p.ptr(v + 8, p.wstr("Lake"));
    p.u32(v + 12, 3);
    p.f32(v + 16, -100.f); p.f32(v + 20, 50.f);
    const size_t vx = p.alloc(24);
    p.arr(v + 24, 3, vx);
    p.f32(vx, 1.f); p.f32(vx + 20, 6.f);
    const auto bytes = make_packfile("havk", 16, p.b);

    const auto w = Extractor(bytes, t).parseHavokWater();
    CHECK(w.hasSurfaceZ);
    CHECK_EQ(w.waterVolumes, uint32_t(2));
    CHECK_EQ(w.volumes.size(), size_t(2));
    CHECK_EQ(w.volumes[0].guid, uint64_t(99));
    CHECK_EQ(w.volumes[0].name, std::string("Lake"));
    CHECK_EQ(w.volumes[0].flags, uint32_t(3));
    CHECK_EQ(w.volumes[0].verticalRange[0], -100.f);
    CHECK_EQ(w.volumes[0].verticalRange[1], 50.f);
    CHECK_EQ(w.volumes[0].vertices.size(), size_t(6));
    CHECK_EQ(w.volumes[0].vertices[5], 6.f);
    CHECK(w.volumes[1].vertices.empty());
}

// lght: a spot group (curve, texture, shadow file, the inline lodData[2]), a portal light and a volume light.
CM_TEST(world_chunks, lght_groups_spots_portals_volumes) {
    json t;
    t["chunks"]["lght"]["19"] = "TLights";
    t["types"]["TLights"]["fields"] = json::array({arrayOf("pointLights", "TGroup"), arrayOf("portalLights", "TPortal"),
                                                   arrayOf("spotLights", "TSGroup"), arrayOf("volumeLights", "TVolL"),
                                                   field("maxBroadId", "word")});
    t["types"]["TGroup"]["fields"] = json::array({field("guid", "qword"), arrayOf("lights", "TPL"),
                                                  arrayOf("curves", "TCurve"), field("broadId", "word")});
    t["types"]["TPL"]["fields"] = json::array({field("position", "float3"), field("color", "byte3"), field("intensity", "float"),
                                               field("nearDistance", "float"), field("farDistance", "float"),
                                               field("flags", "dword")});
    t["types"]["TSGroup"]["fields"] = json::array({field("guid", "qword"), arrayOf("lights", "TSL"),
                                                   arrayOf("curves", "TCurve"), field("broadId", "word")});
    t["types"]["TSL"]["fields"] = json::array({
        field("position", "float3"), field("color", "byte3"), field("intensity", "float"), field("nearDistance", "float"),
        field("farDistance", "float"), field("flags", "dword"), field("direction", "float3"), field("upDirection", "float3"),
        field("innerAngle", "float"), field("outerAngle", "float"), field("textureName", "filename"),
        json{{"name", "shadowData"}, {"kind", "ptr"}, {"target", json{{"struct", "TShadow"}}}},
        json{{"name", "lodData"}, {"kind", "array"}, {"element", json{{"struct", "TLod"}}}, {"count", 2}}});
    t["types"]["TShadow"]["fields"] = json::array({field("shadowFilename", "filename")});
    t["types"]["TLod"]["fields"] = json::array({field("distance", "float"), field("flags", "dword"),
                                                field("lightFlags", "dword"), field("color", "byte3"),
                                                field("intensity", "float"), field("nearDist", "float"),
                                                field("farDist", "float"), field("innerAngle", "float"),
                                                field("outerAngle", "float")});
    t["types"]["TCurve"]["fields"] = json::array({field("gust", "float"), field("gustFreq", "float"), field("noise", "float"),
                                                  field("phase", "float"), field("offset", "float"),
                                                  field("amplitude", "float"), field("curveType", "dword")});
    t["types"]["TPortal"]["fields"] = json::array({field("guid", "qword"), arrayOfScalar("points", "float3"),
                                                   arrayOf("portalData", "TPD"), field("broadId", "word")});
    t["types"]["TPD"]["fields"] = json::array({field("fadeCamera", "float"), field("fadeLight", "float"),
                                               field("lighten", "float"), field("darken", "float")});
    t["types"]["TVolL"]["fields"] = json::array({
        field("guid", "qword"), field("position", "float3"), field("extents", "float3"), field("rotation", "float3"),
        field("intensities", "float2"), field("pack", "float4"), field("name", "wchar_ptr"),
        arrayOfScalar("floodPoints", "float3"), field("flags", "dword"), arrayOf("images", "TImg"), field("broadId", "word")});
    t["types"]["TImg"]["fields"] = json::array({field("filename", "filename"), field("dims", "dword2"),
                                                field("format", "dword"), arrayOfScalar("image", "byte")});
    constexpr size_t kGroup = 26, kSpot = 141, kLod = 35, kCurve = 28, kPortal = 26, kVol = 94, kImg = 24;
    Payload p;
    const size_t root = p.alloc(34);
    p.u16(root + 32, 9);                            // maxBroadId
    // one spot group, one spot, one curve
    const size_t g = p.alloc(kGroup);
    p.arr(root + 16, 1, g);
    p.u64(g, 0x0102030405060708ull);
    p.u16(g + 24, 4);
    const size_t sl = p.alloc(kSpot);
    p.arr(g + 8, 1, sl);
    const size_t cv = p.alloc(kCurve);
    p.arr(g + 16, 1, cv);
    p.f32(cv + 20, 0.5f); p.u32(cv + 24, 262145);
    p.f32(sl, 1.f); p.u8(sl + 12, 10); p.u8(sl + 13, 20); p.u8(sl + 14, 30);
    p.f32(sl + 15, 2.f); p.f32(sl + 23, 300.f); p.u32(sl + 27, 40);
    p.f32(sl + 43 + 8, 1.f);                        // upDirection z = 1
    p.f32(sl + 59, 0.7f);
    p.fileAt(sl + 63, 11);                          // textureName
    const size_t sh = p.alloc(4);
    p.ptr(sl + 67, sh);
    p.fileAt(sh, 12);                               // shadowData->shadowFilename
    const size_t lod = sl + 71;
    p.f32(lod, 1000.f); p.u32(lod + 8, 8); p.u8(lod + 12, 255);
    p.f32(lod + kLod, 2000.f); p.f32(lod + kLod + 23, 50.f);   // LOD 1: distance, farDist
    // a portal light
    const size_t pl = p.alloc(kPortal);
    p.arr(root + 8, 1, pl);
    p.u64(pl, 5);
    const size_t pp = p.alloc(24);
    p.arr(pl + 8, 2, pp);
    p.f32(pp + 12, 3.f);
    const size_t pd = p.alloc(16);
    p.arr(pl + 16, 1, pd);
    p.f32(pd + 12, 0.25f);                          // darken
    // a volume light with one image of 64 bytes
    const size_t vl = p.alloc(kVol);
    p.arr(root + 24, 1, vl);
    p.u64(vl, 6);
    p.f32(vl + 20, 100.f);                          // extents.x
    p.ptr(vl + 68, p.wstr("Vol"));
    p.u32(vl + 80, 2);
    const size_t img = p.alloc(kImg);
    p.arr(vl + 84, 1, img);
    p.fileAt(img, 13);
    p.u32(img + 4, 8); p.u32(img + 8, 4); p.u32(img + 12, 21);
    const size_t pix = p.alloc(64);
    p.arr(img + 16, 64, pix);
    const auto bytes = make_packfile("lght", 19, p.b);

    const auto L = Extractor(bytes, t).parseMapLights();
    CHECK(L.present);
    CHECK_EQ(L.maxBroadId, uint32_t(9));
    CHECK_EQ(L.groups.size(), size_t(1));
    CHECK_EQ(L.groups[0].guid, uint64_t(0x0102030405060708ull));
    CHECK(L.groups[0].spot);
    CHECK_EQ(L.groups[0].broadId, uint32_t(4));
    CHECK_EQ(L.groups[0].curveCount, 1);
    CHECK_EQ(L.groups[0].lights, uint32_t(1));
    CHECK_EQ(L.lights.size(), size_t(1));
    const auto& s = L.lights[0];
    CHECK(s.spot);
    CHECK_EQ(s.groupIndex, 0);
    CHECK_EQ(s.flags, uint32_t(40));
    CHECK_EQ(s.upDirection[2], 1.f);
    CHECK_EQ(s.textureFile, uint32_t(11));
    CHECK_EQ(s.shadowFile, uint32_t(12));
    CHECK_EQ(s.lods.size(), size_t(2));
    CHECK_EQ(s.lods[0].distance, 1000.f);
    CHECK_EQ(s.lods[0].lightFlags, uint32_t(8));
    CHECK_EQ(int(s.lods[0].color[0]), 255);
    CHECK_EQ(s.lods[1].distance, 2000.f);
    CHECK_EQ(s.lods[1].farDist, 50.f);
    CHECK_EQ(L.curves.size(), size_t(1));
    CHECK_EQ(L.curves[0].curveType, uint32_t(262145));
    CHECK_EQ(L.portals.size(), size_t(1));
    CHECK_EQ(L.portals[0].guid, uint64_t(5));
    CHECK_EQ(L.portals[0].points.size(), size_t(6));
    CHECK_EQ(L.portals[0].points[3], 3.f);
    CHECK_EQ(L.portals[0].data.size(), size_t(1));
    CHECK_EQ(L.portals[0].data[0].darken, 0.25f);
    CHECK_EQ(L.volumes.size(), size_t(1));
    CHECK_EQ(L.volumes[0].name, std::string("Vol"));
    CHECK_EQ(L.volumes[0].extents[0], 100.f);
    CHECK_EQ(L.volumes[0].flags, uint32_t(2));
    CHECK_EQ(L.volumes[0].images.size(), size_t(1));
    CHECK_EQ(L.volumes[0].images[0].file, uint32_t(13));
    CHECK_EQ(L.volumes[0].images[0].dims[0], uint32_t(8));
    CHECK_EQ(L.volumes[0].images[0].format, uint32_t(21));
    CHECK_EQ(L.volumes[0].images[0].bytes, uint32_t(64));
    CHECK_EQ(L.portalLights, uint32_t(1));
    CHECK_EQ(L.volumeLights, uint32_t(1));
}

namespace {

/// A 2 x 2-chunk terrain of 4 segments a side (dims 8 x 8, 64 tiles in 4 dwords).
castlemist::model::Extractor::MapTerrain holes_terrain() {
    castlemist::model::Extractor::MapTerrain t;
    t.present = true;
    t.dimX = t.dimY = 8;
    t.vertsPerChunkSide = 4;
    t.heights.assign(4 * 7 * 7, 0.f);
    t.rect[0] = 0; t.rect[1] = 0; t.rect[2] = 8; t.rect[3] = 8;
    t.hasRect = true;
    t.tileFlags.assign(4, 0);
    t.tileFlags[0] |= 3u << 0;    // tile (0, 0), chunk (0, 0): code 3, chunk not flagged
    t.tileFlags[0] |= 2u << 8;    // tile (4, 0), chunk (1, 0): code 2, chunk flagged
    t.chunkFlags = {1, 7, 1, 0};
    return t;
}

} // namespace

// The client leaves out whole chunks (chunkFlags bit 2: not drawn, bit 4: no terrain collider), never
// single tiles; the 2-bit tile codes are surfaces. So the flagged chunk is all holes whatever its codes say,
// and codes 2 and 3 in an unflagged chunk cut nothing. The inputs are counted for the manifest.
CM_TEST(world_chunks, terrain_hole_stats) {
    std::vector<std::string> warnings;
    const auto terrain = castlemist::world::build_terrain(holes_terrain(), warnings);
    CHECK(terrain.present);
    const auto& hs = terrain.holeStats;
    CHECK(hs.read);
    CHECK(hs.gridOk);
    CHECK(hs.why.empty());
    CHECK_EQ(hs.holeChunks, uint64_t(1));
    CHECK_EQ(hs.holeTiles, uint64_t(16));
    CHECK_EQ(hs.oneBitChunks, uint64_t(0));
    CHECK_EQ(hs.tileCodes[0], uint64_t(62));
    CHECK_EQ(hs.tileCodes[2], uint64_t(1));
    CHECK_EQ(hs.tileCodes[3], uint64_t(1));
    CHECK_EQ(hs.tileCodesFlagged[0], uint64_t(15));
    CHECK_EQ(hs.tileCodesFlagged[2], uint64_t(1));
    CHECK_EQ(hs.chunkFlags.size(), size_t(3));   // 0, 1, 7
    CHECK_EQ(hs.chunkFlags[1].first, uint32_t(1));
    CHECK_EQ(hs.chunkFlags[1].second, uint32_t(2));
    CHECK_EQ(terrain.chunkFlags.size(), size_t(4));
    auto cut = [&](size_t chunk) {
        size_t n = 0;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) n += castlemist::world::terrain_tile_is_hole(terrain.chunks[chunk], i, j);
        return n;
    };
    CHECK_EQ(cut(0), size_t(0));    // flags 1, a code-3 tile: solid
    CHECK_EQ(cut(1), size_t(16));   // flags 7: every tile, the fifteen code-0 ones too
    CHECK_EQ(cut(2), size_t(0));
    CHECK_EQ(cut(3), size_t(0));
    CHECK(terrain.chunks[0].holes.empty());
    CHECK(warnings.empty());

    // The tile codes decide nothing: without a usable tileFlagArray the same chunk is cut, and nothing warns.
    auto noTiles = holes_terrain();
    noTiles.tileFlags.resize(3);
    std::vector<std::string> w2;
    const auto t2 = castlemist::world::build_terrain(noTiles, w2);
    CHECK(t2.holeStats.read);
    CHECK(!t2.holeStats.gridOk);
    CHECK_EQ(t2.holeStats.holeTiles, uint64_t(16));
    CHECK_EQ(t2.chunks[1].holes.size(), size_t(16));
    CHECK(w2.empty());

    // chunkFlags that do not fit the grid: named, nothing cut. None at all: nothing to read, no warning.
    auto bad = holes_terrain();
    bad.chunkFlags.resize(3);
    std::vector<std::string> w3;
    const auto t3 = castlemist::world::build_terrain(bad, w3);
    CHECK(!t3.holeStats.read);
    CHECK_EQ(t3.holeStats.holeTiles, uint64_t(0));
    for (const auto& c : t3.chunks) CHECK(c.holes.empty());
    size_t named = 0;
    for (const auto& w : w3) named += w.rfind("terrain: hole chunks not read", 0) == 0;
    CHECK_EQ(named, size_t(1));
    auto none = holes_terrain();
    none.chunkFlags.clear();
    std::vector<std::string> w4;
    const auto t4 = castlemist::world::build_terrain(none, w4);
    CHECK(!t4.holeStats.read);
    CHECK_EQ(t4.holeStats.why, std::string("trn chunkArray has no chunkFlags"));
    CHECK(w4.empty());
}

// Every chunkFlags value the dat holds (gw2dat_cli terrain-census, 289 maps, 2026-12-21): 0, 1, 8 and 9 are
// solid ground (bit 1 is a vertex-format switch, bit 8 a scrolling-texture chunk); 6, 7 and 14 are left out.
// A tile mask that used to read as "noise" (Spirit Vale's float-like words) or as a "genuine" packed mask
// changes nothing either way.
CM_TEST(world_chunks, terrain_holes_are_whole_chunks) {
    castlemist::model::Extractor::MapTerrain t;
    t.present = true;
    t.dimX = 7 * 32;
    t.dimY = 32;
    t.vertsPerChunkSide = 32;
    t.heights.assign(7 * 35 * 35, 0.f);
    t.rect[0] = 0; t.rect[1] = 0; t.rect[2] = 7 * 32; t.rect[3] = 32;
    t.hasRect = true;
    t.chunkFlags = {0, 1, 8, 9, 6, 7, 14};
    t.tileFlags.assign(size_t(t.dimX) * t.dimY / 16, 0);
    uint32_t lcg = 12345;
    for (uint32_t& w : t.tileFlags) { lcg = lcg * 1664525u + 1013904223u; w = lcg; }   // every code, scattered
    std::vector<std::string> warnings;
    const auto tr = castlemist::world::build_terrain(t, warnings);
    CHECK(tr.holeStats.read);
    CHECK(warnings.empty());
    for (int cx = 0; cx < 7; ++cx) {
        size_t n = 0;
        for (int j = 0; j < 32; ++j)
            for (int i = 0; i < 32; ++i) n += castlemist::world::terrain_tile_is_hole(tr.chunks[size_t(cx)], i, j);
        CHECK_EQ(n, size_t(cx >= 4 ? 1024 : 0));
        // a cut chunk draws nothing; a kept one draws every tile, up to its shared edge
        CHECK_EQ(castlemist::world::terrain_grid_indices(tr.chunks[size_t(cx)]).size(), size_t(cx >= 4 ? 0 : 1024 * 6));
    }
    CHECK_EQ(tr.holeStats.holeChunks, uint64_t(3));
    CHECK_EQ(tr.holeStats.holeTiles, uint64_t(3 * 1024));
    CHECK_EQ(tr.holeStats.oneBitChunks, uint64_t(0));

    // Only one of the two bits (no map has it): still cut from both, counted and warned about once.
    t.chunkFlags = {2, 4, 3, 5, 1, 1, 1};
    std::vector<std::string> w2;
    const auto t2 = castlemist::world::build_terrain(t, w2);
    CHECK_EQ(t2.holeStats.holeChunks, uint64_t(4));
    CHECK_EQ(t2.holeStats.oneBitChunks, uint64_t(4));
    size_t warned = 0;
    for (const auto& w : w2) warned += w.find("only one of the no-draw") != std::string::npos;
    CHECK_EQ(warned, size_t(1));
}

// Mistlock Sanctuary had a bright sea under it: its ground lies above the sea everywhere, but most of it is cut out.
CM_TEST(world_terrain, a_sea_below_all_the_ground_is_not_seen_through_cut_out_ground) {
    castlemist::world::Terrain t;
    t.present = true;
    t.chunksX = 2;
    t.chunksY = 1;
    for (int cx = 0; cx < 2; ++cx) {
        castlemist::world::TerrainChunk c;
        c.cx = cx;
        c.samples = 2;
        c.rect[0] = 100.0f * static_cast<float>(cx);
        c.rect[2] = c.rect[0] + 100;
        c.rect[3] = 100;
        c.heights = {-50, -50, -50, 0};   // up is -Z: on the sea's height is not below it
        c.holes = {1};
        t.chunks.push_back(c);
    }
    const float whole[4] = {0, 100, 200, 0}, wider[4] = {0, 0, 300, 100};
    CHECK(castlemist::world::ground_hides_sea(t, 0));
    CHECK(castlemist::world::ground_hides_sea(t, 0, whole));
    CHECK_FALSE(castlemist::world::ground_hides_sea(t, 0, wider));   // open sea beside the ground
    CHECK_FALSE(castlemist::world::ground_hides_sea(t, -10));        // one corner is under water
    t.chunks.pop_back();
    CHECK_FALSE(castlemist::world::ground_hides_sea(t, 0));          // no ground at all there: deep
    CHECK_FALSE(castlemist::world::ground_hides_sea({}, 0));
}
