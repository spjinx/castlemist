/// @file
/// @brief WP13: the map chunks read for interactables, audio and decals (audi, dcal, msn, area, surf, the env
///        spawn lists), the AMSP audio settings / script links, the map music resolution and the decal mesh.
///
/// Every fixture is a hand-built 32-bit-pointer packfile (pfVersion 1) with a minimal template, as in
/// test_world_chunks.cpp, so these tests need no Gw2.dat and never skip.

#include "test_framework.h"

#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/exportgltf/world_cell.h"
#include "castlemist/native/gw2model.hpp"

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using castlemist::model::Extractor;
using castlemist::model::json;
namespace eg = castlemist::exportgltf;

namespace {

void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8)); }
void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i))); }
void put4cc(std::vector<uint8_t>& v, const char* s) { for (int i = 0; i < 4; ++i) v.push_back(uint8_t(s[i])); }

/// @brief A 32-bit-pointer packfile holding one chunk of the given version.
std::vector<uint8_t> make_packfile(const char* chunk, uint16_t version, const std::vector<uint8_t>& payload,
                                   const char* container = "mapc") {
    std::vector<uint8_t> f;
    f.push_back('P'); f.push_back('F');
    put16(f, 0x0001);
    put16(f, 0);
    put16(f, 12);
    put4cc(f, container);
    put4cc(f, chunk);
    put32(f, uint32_t(8 + payload.size()));
    put16(f, version);
    put16(f, 16);
    put32(f, 0);
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

/// @brief A chunk payload laid out by hand; pointers are self-relative (4 bytes).
struct Payload {
    std::vector<uint8_t> b;
    size_t alloc(size_t n) { size_t at = b.size(); b.resize(at + n, 0); return at; }
    void u8(size_t at, uint8_t v) { b[at] = v; }
    void u16(size_t at, uint16_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void u64(size_t at, uint64_t v) { u32(at, uint32_t(v)); u32(at + 4, uint32_t(v >> 32)); }
    void f32(size_t at, float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(at, u); }
    void f3(size_t at, float x, float y, float z) { f32(at, x); f32(at + 4, y); f32(at + 8, z); }
    void ptr(size_t at, size_t target) { u32(at, uint32_t(target - at)); }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    size_t file(uint32_t id) { size_t at = alloc(8); u16(at, uint16_t(0x100 + id - 1)); u16(at + 2, 0x100); return at; }
    void fileAt(size_t at, uint32_t id) { ptr(at, file(id)); }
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
json arrayOfScalar(const char* name, const char* elem) { return json{{"name", name}, {"kind", "array_ptr"}, {"element", elem}}; }
json ptrTo(const char* name, const char* target) { return json{{"name", name}, {"kind", "ptr"}, {"target", json{{"struct", target}}}}; }

} // namespace

// audi v8: the four ambient slots, a region (type, scripts, points, radius, guid) and the deps.
CM_TEST(world_audio, audi_ambient_regions_deps) {
    json t;
    t["chunks"]["audi"]["8"] = "TAudi";
    t["types"]["TAudi"]["fields"] = json::array({field("filenameAmbientDaySurface", "filename"),
                                                 field("filenameAmbientDayUnderwater", "filename"),
                                                 field("filenameAmbientNightSurface", "filename"),
                                                 field("filenameAmbientNightUnderwater", "filename"),
                                                 arrayOf("audioRegions", "TRegion"), arrayOf("audioDepArray", "TDep")});
    t["types"]["TRegion"]["fields"] = json::array({field("regionType", "dword"), field("filenameAmbientDay", "filename"),
                                                   arrayOfScalar("points", "float3"), field("radius", "float"),
                                                   field("guid", "qword")});
    t["types"]["TDep"]["fields"] = json::array({field("dependency", "filename"), field("flags", "dword")});
    Payload q;   // root: 4 filenames (4 bytes each), 2 arrays (8 bytes each); region 28 bytes
    const size_t r2 = q.alloc(32);
    q.fileAt(r2, 11);            // day surface
    q.fileAt(r2 + 8, 12);        // night surface
    const size_t rg = q.alloc(28), pp = q.alloc(24), dp = q.alloc(8);
    q.arr(r2 + 16, 1, rg);
    q.arr(r2 + 24, 1, dp);
    q.u32(rg, 2);
    q.fileAt(rg + 4, 13);
    q.arr(rg + 8, 2, pp);
    q.f3(pp, 1, 2, 3);
    q.f3(pp + 12, 4, 5, 6);
    q.f32(rg + 16, 250.f);
    q.u64(rg + 20, 0xAABBCCDD11223344ull);
    q.fileAt(dp, 14);
    q.u32(dp + 4, 7);
    const auto a = Extractor(make_packfile("audi", 8, q.b), t).parseMapAudio();
    CHECK(a.present);
    CHECK_EQ(a.version, uint16_t(8));
    CHECK_EQ(a.ambientDaySurface, uint32_t(11));
    CHECK_EQ(a.ambientDayUnderwater, uint32_t(0));
    CHECK_EQ(a.ambientNightSurface, uint32_t(12));
    CHECK_EQ(a.regions.size(), size_t(1));
    CHECK_EQ(a.regions[0].regionType, uint32_t(2));
    CHECK_EQ(a.regions[0].ambientDay, uint32_t(13));
    CHECK_EQ(a.regions[0].points.size(), size_t(6));
    CHECK_EQ(a.regions[0].points[4], 5.f);
    CHECK_EQ(a.regions[0].radius, 250.f);
    CHECK_EQ(a.regions[0].guid, uint64_t(0xAABBCCDD11223344ull));
    CHECK_EQ(a.deps.size(), size_t(1));
    CHECK_EQ(a.deps[0].first, uint32_t(14));
    CHECK_EQ(a.deps[0].second, uint32_t(7));
    CHECK(!Extractor(make_packfile("watr", 1, {}), t).parseMapAudio().present);   // no audi chunk
}

// dcal v10: transform, material, texture filenames, propIds, projection, id; no stored mesh -> a +-extents box.
CM_TEST(world_audio, dcal_decal_and_extents_box) {
    json t;
    t["chunks"]["dcal"]["10"] = "TDecals";
    t["types"]["TDecals"]["fields"] = json::array({arrayOf("decals", "TDecal")});
    t["types"]["TDecal"]["fields"] = json::array({field("position", "float3"), field("extents", "float3"),
                                                  field("rotation", "float3"), field("materialFilename", "filename"),
                                                  arrayOfScalar("textureFilenames", "filename"),
                                                  arrayOfScalar("propIds", "qword"), field("projection", "byte"),
                                                  field("id", "qword")});
    Payload p;
    const size_t root = p.alloc(8);
    const size_t d = p.alloc(36 + 4 + 8 + 8 + 1 + 8);
    p.arr(root, 1, d);
    p.f3(d, 100, 200, -10);
    p.f3(d + 12, 5, 6, 7);
    p.f3(d + 24, 0, 0, 0);
    p.fileAt(d + 36, 21);
    const size_t tex = p.alloc(8), ids = p.alloc(16);
    p.arr(d + 40, 2, tex);
    p.fileAt(tex, 22);
    p.fileAt(tex + 4, 23);
    p.arr(d + 48, 2, ids);
    p.u64(ids, 42);
    p.u64(ids + 8, 43);
    p.u8(d + 56, 1);
    p.u64(d + 57, 0x0102030405060708ull);
    const auto D = Extractor(make_packfile("dcal", 10, p.b), t).parseMapDecals();
    CHECK(D.present);
    CHECK_EQ(D.decals.size(), size_t(1));
    const auto& dc = D.decals[0];
    CHECK_EQ(dc.position[1], 200.f);
    CHECK_EQ(dc.extents[2], 7.f);
    CHECK_EQ(dc.material, uint32_t(21));
    CHECK_EQ(dc.textures.size(), size_t(2));
    CHECK_EQ(dc.textures[1], uint32_t(23));
    CHECK_EQ(dc.propIds.size(), size_t(2));
    CHECK_EQ(dc.propIds[1], uint64_t(43));
    CHECK_EQ(dc.projection, uint8_t(1));
    CHECK_EQ(dc.id, uint64_t(0x0102030405060708ull));
    CHECK(dc.positions.empty());

    castlemist::world::Cell c;
    c.origin[0] = 50; c.origin[1] = 50; c.origin[2] = 0;
    bool stored = true;
    const eg::CellMesh m = eg::build_decal_mesh(dc, c, &stored);
    CHECK(!stored);
    CHECK_EQ(m.vertices(), size_t(24));
    CHECK_EQ(m.idx.size(), size_t(36));
    CHECK_EQ(m.uv.size(), size_t(48));
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i < m.vertices(); ++i)
        for (int k = 0; k < 3; ++k) { lo[k] = std::fmin(lo[k], m.pos[i * 3 + k]); hi[k] = std::fmax(hi[k], m.pos[i * 3 + k]); }
    CHECK(std::fabs(lo[0] - 45.f) < 1e-4f && std::fabs(hi[0] - 55.f) < 1e-4f);    // 100 +- 5 - 50
    CHECK(std::fabs(lo[1] - 144.f) < 1e-4f && std::fabs(hi[1] - 156.f) < 1e-4f);  // 200 +- 6 - 50
    CHECK(std::fabs(lo[2] + 17.f) < 1e-4f && std::fabs(hi[2] - -3.f) < 1e-4f);    // -10 +- 7

    // A stored mesh wins over the box (map space minus the cell origin).
    auto withMesh = dc;
    withMesh.positions = {50, 50, 0, 60, 50, 0, 50, 60, 0};
    withMesh.indices = {0, 1, 2};
    const eg::CellMesh s = eg::build_decal_mesh(withMesh, c, &stored);
    CHECK(stored);
    CHECK_EQ(s.vertices(), size_t(3));
    CHECK_EQ(s.pos[3], 10.f);
    // A non-finite number: no mesh.
    auto bad = dc;
    bad.extents[0] = NAN;
    CHECK_EQ(eg::build_decal_mesh(bad, c).vertices(), size_t(0));
}

// msn interestPoint, area polygon / volume, surf attributes.
CM_TEST(world_audio, msn_area_surf) {
    json t;
    t["chunks"]["msn"]["2"] = "TMsn";
    t["chunks"]["area"]["4"] = "TAreas";
    t["chunks"]["surf"]["2"] = "TSurf";
    t["types"]["TMsn"]["fields"] = json::array({arrayOf("interestPoint", "TPoint")});
    t["types"]["TPoint"]["fields"] = json::array({field("position", "float3"), field("forward", "float3"),
                                                  field("description", "wchar_ptr")});
    t["types"]["TAreas"]["fields"] = json::array({arrayOf("areas", "TArea")});
    t["types"]["TArea"]["fields"] = json::array({field("token", "qword"), field("type", "byte"), field("flags", "dword"),
                                                 json{{"name", "polygon"}, {"kind", "struct"}, {"type", "TPoly"}}});
    t["types"]["TPoly"]["fields"] = json::array({arrayOfScalar("points", "float3"), field("height", "float")});
    t["types"]["TSurf"]["fields"] = json::array({arrayOf("attributeData", "TAttr"), arrayOf("terrainArray", "TTerr")});
    t["types"]["TAttr"]["fields"] = json::array({field("Id", "qword"), field("Sound", "qword"), field("flags", "dword")});
    t["types"]["TTerr"]["fields"] = json::array({field("chunkCoord", "dword2")});

    Payload m;
    const size_t mr = m.alloc(8), mp = m.alloc(28);
    m.arr(mr, 1, mp);
    m.f3(mp, 1, 2, 3);
    m.f3(mp + 12, 0, 1, 0);
    m.ptr(mp + 24, m.wstr("Lookout"));
    const auto M = Extractor(make_packfile("msn", 2, m.b), t).parseMapMission();
    CHECK(M.present);
    CHECK_EQ(M.points.size(), size_t(1));
    CHECK_EQ(M.points[0].forward[1], 1.f);
    CHECK_EQ(M.points[0].description, std::string("Lookout"));

    Payload a;
    const size_t ar = a.alloc(8), ae = a.alloc(8 + 1 + 4 + 8 + 4), ap = a.alloc(36);
    a.arr(ar, 1, ae);
    a.u64(ae, 77);
    a.u8(ae + 8, 3);
    a.u32(ae + 9, 5);
    a.arr(ae + 13, 3, ap);
    a.f32(ae + 21, 400.f);
    a.f3(ap + 24, 7, 8, 9);
    const auto A = Extractor(make_packfile("area", 4, a.b), t).parseMapAreas();
    CHECK(A.present);
    CHECK_EQ(A.areas.size(), size_t(1));
    CHECK_EQ(A.areas[0].token, uint64_t(77));
    CHECK_EQ(A.areas[0].type, uint8_t(3));
    CHECK_EQ(A.areas[0].flags, uint32_t(5));
    CHECK_EQ(A.areas[0].points.size(), size_t(9));
    CHECK_EQ(A.areas[0].points[8], 9.f);
    CHECK_EQ(A.areas[0].height, 400.f);

    Payload s;
    const size_t sr = s.alloc(16), sa = s.alloc(20), st = s.alloc(16);
    s.arr(sr, 1, sa);
    s.arr(sr + 8, 2, st);
    s.u64(sa, 9);
    s.u64(sa + 8, eg::tokenize_name64("grass"));
    const auto F = Extractor(make_packfile("surf", 2, s.b), t).parseMapSurfaces();
    CHECK(F.present);
    CHECK_EQ(F.attributes.size(), size_t(1));
    CHECK_EQ(castlemist::model::detokenizeName64(F.attributes[0].sound), std::string("grass"));
    CHECK_EQ(F.terrainOverrides, uint32_t(2));
}

// env: dataGlobal spawns -> spawnGroups[].spawns[] (modelFile, animSequence, ranges), targets, audio tokens.
CM_TEST(world_audio, env_spawn_lists_and_audio_tokens) {
    json t;
    t["chunks"]["env"]["78"] = "TEnv";
    t["types"]["TEnv"]["fields"] = json::array({ptrTo("dataGlobal", "TGlobal")});
    t["types"]["TGlobal"]["fields"] = json::array({ptrTo("spawns", "TGroups"),
                                                   json{{"name", "audio"}, {"kind", "ptr_array_ptr"}, {"element", json{{"struct", "TAudio"}}}},
                                                   field("name", "wchar_ptr")});
    t["types"]["TGroups"]["fields"] = json::array({arrayOf("spawnGroups", "TList"), arrayOfScalar("targets", "qword")});
    t["types"]["TList"]["fields"] = json::array({arrayOf("spawns", "TModel")});
    t["types"]["TModel"]["fields"] = json::array({field("spawnRange", "dword2"), field("scaleRange", "float2"),
                                                  field("animSequence", "qword"), field("modelFile", "filename"),
                                                  field("maxConcurrent", "word")});
    t["types"]["TAudio"]["fields"] = json::array({field("token", "qword")});
    Payload p;
    const size_t root = p.alloc(4), g = p.alloc(16);
    p.ptr(root, g);
    const size_t grp = p.alloc(16), list = p.alloc(8), model = p.alloc(8 + 8 + 8 + 4 + 2), tg = p.alloc(8);
    p.ptr(g, grp);
    p.arr(grp, 1, list);
    p.arr(grp + 8, 1, tg);
    p.u64(tg, 555);
    p.arr(list, 1, model);
    p.u32(model, 2); p.u32(model + 4, 5);
    p.f32(model + 8, 0.5f); p.f32(model + 12, 1.5f);
    p.u64(model + 16, eg::tokenize_name64("idle"));
    p.fileAt(model + 24, 31);
    p.u16(model + 28, 4);
    const size_t aud = p.alloc(4), at = p.alloc(8);
    p.arr(g + 4, 1, aud);
    p.ptr(aud, at);
    p.u64(at, eg::tokenize_name64("birds"));
    p.ptr(g + 12, p.wstr("Global"));
    const auto P = Extractor(make_packfile("env", 78, p.b), t).parseMapEnvSpawns();
    CHECK(P.present);
    CHECK_EQ(P.blocks.size(), size_t(1));
    const auto& B = P.blocks[0];
    CHECK_EQ(B.kind, std::string("global"));
    CHECK_EQ(B.name, std::string("Global"));
    CHECK_EQ(B.groups.size(), size_t(1));
    CHECK_EQ(B.groups[0].size(), size_t(1));
    CHECK_EQ(B.groups[0][0].spawnRange[1], uint32_t(5));
    CHECK_EQ(B.groups[0][0].scaleRange[1], 1.5f);
    CHECK_EQ(castlemist::model::detokenizeName64(B.groups[0][0].animSequence), std::string("idle"));
    CHECK_EQ(B.groups[0][0].modelFile, uint32_t(31));
    CHECK_EQ(B.groups[0][0].maxConcurrent, uint32_t(4));
    CHECK_EQ(B.targets.size(), size_t(1));
    CHECK_EQ(B.targets[0], uint64_t(555));
    CHECK_EQ(B.audio.size(), size_t(1));
    CHECK_EQ(castlemist::model::detokenizeName64(B.audio[0]), std::string("birds"));
}

// AMSP: audioSettings (distanceScale, playlists with files, ranges), musicCue, scriptRef, handler byteCode.
CM_TEST(world_audio, amsp_audio_settings_and_links) {
    json t;
    t["chunks"]["AMSP"]["33"] = "TScript";
    t["types"]["TScript"]["fields"] = json::array({field("musicCue", "qword"), ptrTo("audioSettings", "TSettings"),
                                                   arrayOf("handler", "THandler"), arrayOf("scriptRef", "TRef")});
    t["types"]["TSettings"]["fields"] = json::array({field("distanceScale", "float"), arrayOf("musicPlaylist", "TPlaylist")});
    t["types"]["TPlaylist"]["fields"] = json::array({field("name", "qword"), arrayOf("fileName", "TFile"),
                                                     field("fadeOutTime", "float"),
                                                     json{{"name", "intervalSilence"}, {"kind", "struct"}, {"type", "TRange"}}});
    t["types"]["TFile"]["fields"] = json::array({field("weight", "float"), field("fileName", "filename")});
    t["types"]["TRange"]["fields"] = json::array({field("max", "float"), field("min", "float"), field("min", "byte")});
    t["types"]["THandler"]["fields"] = json::array({field("name", "qword"), arrayOfScalar("byteCode", "byte")});
    t["types"]["TRef"]["fields"] = json::array({field("name", "qword"), field("fileName", "filename")});
    Payload p;
    const size_t root = p.alloc(8 + 4 + 8 + 8);
    p.u64(root, eg::tokenize_name64("madkingmaze"));
    const size_t st = p.alloc(12), pl = p.alloc(2 * 29), fl = p.alloc(8);
    p.ptr(root + 8, st);
    p.f32(st, 2.5f);
    p.arr(st + 4, 2, pl);
    p.u64(pl, eg::tokenize_name64("madkingmaze"));
    p.arr(pl + 8, 1, fl);
    p.f32(fl, 3.f);
    p.fileAt(fl + 4, 41);
    p.f32(pl + 16, 5.f);
    p.f32(pl + 20, 180.f);   // intervalSilence max
    p.f32(pl + 24, 60.f);    // intervalSilence min
    p.u64(pl + 29, eg::tokenize_name64("other"));
    const size_t hd = p.alloc(16), code = p.alloc(12), rf = p.alloc(12);
    p.arr(root + 12, 1, hd);
    p.u64(hd, eg::tokenize_name64("automusic"));
    p.arr(hd + 8, 12, code);
    p.u64(code + 2, eg::tokenize_name64("other"));
    p.arr(root + 20, 1, rf);
    p.u64(rf, eg::tokenize_name64("sub"));
    p.fileAt(rf + 8, 42);
    const auto bytes = make_packfile("AMSP", 33, p.b, "AMSP");
    Extractor ex(bytes, t);
    const auto S = ex.parseAudioSettings();
    CHECK(S.present);
    CHECK_EQ(S.distanceScale, 2.5f);
    CHECK_EQ(S.playlists.size(), size_t(2));
    CHECK_EQ(castlemist::model::detokenizeName64(S.playlists[0].name), std::string("madkingmaze"));
    CHECK_EQ(S.playlists[0].files.size(), size_t(1));
    CHECK_EQ(S.playlists[0].files[0].fileId, uint32_t(41));
    CHECK_EQ(S.playlists[0].files[0].weight, 3.f);
    CHECK_EQ(S.playlists[0].fadeOut, 5.f);
    CHECK_EQ(S.playlists[0].intervalSilence[0], 60.f);
    CHECK_EQ(S.playlists[0].intervalSilence[1], 180.f);
    const auto L = ex.parseScriptLinks();
    CHECK(L.present);
    CHECK_EQ(castlemist::model::detokenizeName64(L.musicCue), std::string("madkingmaze"));
    CHECK_EQ(L.scriptRefs.size(), size_t(1));
    CHECK_EQ(L.scriptRefs[0].second, uint32_t(42));
    CHECK_EQ(L.handlerCode.size(), size_t(1));
    CHECK_EQ(L.handlerCode[0].second.size(), size_t(12));

    // (1) musicCue wins.
    auto picks = eg::resolve_map_music(S, {L}, {});
    CHECK_EQ(picks.size(), size_t(1));
    CHECK_EQ(picks[0].playlist, size_t(0));
    CHECK_EQ(picks[0].resolvedBy, std::string("musicCue"));
    // (2) without a musicCue, the token in the handler's byteCode.
    auto noCue = L;
    noCue.musicCue = 0;
    picks = eg::resolve_map_music(S, {noCue}, {});
    CHECK_EQ(picks.size(), size_t(1));
    CHECK_EQ(picks[0].playlist, size_t(1));
    CHECK_EQ(picks[0].resolvedBy, std::string("handlerToken"));
    // (3) <stem>day / <stem>ngt by the map's names (Hearth's Glow: "HomesteadBoreal" -> homesteadday / ngt).
    castlemist::model::Extractor::AudioSettings H;
    H.present = true;
    for (const char* n : {"homesteadday", "homesteadngt", "hmestdmagday", "wildday"}) {
        castlemist::model::Extractor::AudioSettings::Playlist q;
        q.name = eg::tokenize_name64(n);
        H.playlists.push_back(q);
    }
    picks = eg::resolve_map_music(H, {}, {"HomesteadBoreal", "y4oNX", "Homestead"});
    CHECK_EQ(picks.size(), size_t(2));
    CHECK_EQ(picks[0].when, std::string("day"));
    CHECK_EQ(picks[1].when, std::string("night"));
    CHECK_EQ(picks[1].resolvedBy, std::string("namePair"));
    CHECK(eg::resolve_map_music(H, {}, {"WildDelta"}).empty());   // stem "wild" is under 5 letters
}

#include "castlemist/world/map_sounds.h"

// The map's ambience: the map file's audi chunk where it names a script, else the map object's
// slots 56 (surface) and 64 (underwater), each for day and night.
CM_TEST(world_audio, map_ambience_from_the_map_object) {
    namespace cw = castlemist::world;
    using K = cw::MapSoundKind;
    cw::WorldScene s;
    // Nothing read: no ambience, nothing invented.
    cw::MapAmbience a = cw::map_ambience(s);
    CHECK(a.uses.empty());
    CHECK_FALSE(a.fromAudi);
    CHECK_EQ(a.objectDataId, uint32_t(0));

    // A placeholder object first (no script), then the one that names both beds.
    cw::MapDefObject none;
    none.dataId = 7;
    cw::MapDefObject o;
    o.dataId = 1558;
    o.ambientSurface = 499712;
    o.ambientUnderwater = 2666519;
    s.mapDef.objects = {none, o};
    a = cw::map_ambience(s);
    CHECK_EQ(a.uses.size(), size_t(4));
    CHECK_EQ(a.objectDataId, uint32_t(1558));
    CHECK_FALSE(a.objectsDisagree);
    for (K k : {K::AmbientDaySurface, K::AmbientNightSurface}) {
        const cw::MapSoundUse* u = a.find(k);
        CHECK(u != nullptr);
        if (!u) return;
        CHECK_EQ(u->script, uint32_t(499712));
        CHECK(u->source == "contentObject");
        CHECK_EQ(u->contentObject, uint32_t(1558));
        CHECK_EQ(u->field, uint32_t(56));
    }
    for (K k : {K::AmbientDayUnderwater, K::AmbientNightUnderwater}) {
        const cw::MapSoundUse* u = a.find(k);
        CHECK(u != nullptr);
        if (!u) return;
        CHECK_EQ(u->script, uint32_t(2666519));
        CHECK_EQ(u->field, uint32_t(64));
    }
    CHECK(std::string(cw::map_sound_key(K::AmbientDaySurface)) == "daySurface");
    CHECK(std::string(cw::map_sound_key(K::AmbientNightUnderwater)) == "nightUnderwater");

    // Only a surface script: the underwater kinds are left out.
    s.mapDef.objects[1].ambientUnderwater = 0;
    a = cw::map_ambience(s);
    CHECK_EQ(a.uses.size(), size_t(2));
    CHECK(a.find(K::AmbientDayUnderwater) == nullptr);

    // A second object with another script: the first is used, and the difference is flagged.
    cw::MapDefObject other;
    other.dataId = 1522;
    other.ambientSurface = 499710;
    s.mapDef.objects.push_back(other);
    a = cw::map_ambience(s);
    CHECK(a.objectsDisagree);
    CHECK_EQ(a.find(K::AmbientDaySurface)->script, uint32_t(499712));

    // A script in the map file's own audio chunk wins, and then the object fills no gap.
    s.extras.audio.ambientNightSurface = 12;
    a = cw::map_ambience(s);
    CHECK(a.fromAudi);
    CHECK_EQ(a.uses.size(), size_t(1));
    CHECK_EQ(a.uses[0].script, uint32_t(12));
    CHECK(a.uses[0].source == "audi");
    CHECK(a.uses[0].kind == K::AmbientNightSurface);
}

// Each bed comes from the first map object that names one; the placeholder script is no bed.
CM_TEST(world_audio, map_ambience_looks_through_all_map_objects) {
    namespace cw = castlemist::world;
    using K = cw::MapSoundKind;
    cw::WorldScene s;
    cw::MapDefObject first;    // lowest id: an underwater script only
    first.dataId = 10;
    first.ambientUnderwater = 729665;
    cw::MapDefObject placeholder;
    placeholder.dataId = 11;
    placeholder.ambientSurface = cw::kPlaceholderAmbience;
    placeholder.ambientUnderwater = cw::kPlaceholderAmbience;
    cw::MapDefObject later;    // the surface bed
    later.dataId = 12;
    later.ambientSurface = 234377;
    later.ambientUnderwater = 729665;
    s.mapDef.objects = {first, placeholder, later};
    const cw::MapAmbience a = cw::map_ambience(s);
    CHECK_EQ(a.uses.size(), size_t(4));
    CHECK_FALSE(a.objectsDisagree);
    const cw::MapSoundUse* surface = a.find(K::AmbientDaySurface);
    const cw::MapSoundUse* under = a.find(K::AmbientDayUnderwater);
    CHECK(surface && under);
    if (!surface || !under) return;
    CHECK_EQ(surface->script, uint32_t(234377));
    CHECK_EQ(surface->contentObject, uint32_t(12));
    CHECK_EQ(under->script, uint32_t(729665));
    CHECK_EQ(under->contentObject, uint32_t(10));
    CHECK_EQ(a.objectDataId, uint32_t(12));

    // Only placeholders: no ambience at all.
    s.mapDef.objects = {placeholder};
    CHECK(cw::map_ambience(s).uses.empty());
}

// Which sounds of a prop's script play by themselves.
CM_TEST(world_audio, prop_sound_plan_plays_loops_and_repeats) {
    namespace cw = castlemist::world;
    namespace cm = castlemist::model;
    auto sound = [](const char* name, uint8_t loopMode, float repeatMax = 0) {
        cm::MetaSound m;
        m.name = cm::tokenizeBoneName(name);
        m.loopMode = loopMode;
        m.repeatTime = {repeatMax / 2, repeatMax};
        m.files.push_back({});
        m.files[0].fileId = 5;
        return m;
    };
    auto trigger = [](const char* name, std::initializer_list<const char*> cues) {
        cm::SoundTrigger t;
        t.name = cm::tokenizeBoneName(name);
        for (const char* c : cues) { cm::SoundMarker k; k.cue = cm::tokenizeBoneName(c); t.markers.push_back(k); }
        return t;
    };
    // No trigger keys (a wall torch): the loop plays, the one-shot does not.
    cm::SoundScript torch;
    torch.sounds = {sound("fire", 1), sound("ignite", 0), sound("creak", 0, 12)};
    cw::PropSoundPlan p = cw::prop_sound_plan(torch, 0);
    CHECK(p.by == "auto");
    CHECK(p.play == (std::vector<size_t>{0, 2}));   // the loop and the repeating sound
    CHECK_EQ(p.leftOut.size(), size_t(1));
    CHECK_EQ(p.leftOut[0].first, size_t(1));
    CHECK(p.leftOut[0].second.find("one-shot") != std::string::npos);

    // Trigger keys: only what the prop's clip cues (zeropose when the prop has no clip of its own).
    cm::SoundScript machine;
    machine.sounds = {sound("hum", 1), sound("debris", 1), sound("alarm", 1)};
    machine.triggers = {trigger("zeropose", {"hum"}), trigger("alert", {"alarm"})};
    p = cw::prop_sound_plan(machine, 0);
    CHECK(p.by == "clip");
    CHECK(p.play == (std::vector<size_t>{0}));
    CHECK_EQ(p.leftOut.size(), size_t(2));
    p = cw::prop_sound_plan(machine, cm::tokenizeBoneName("alert"));
    CHECK(p.play == (std::vector<size_t>{2}));

    // A lamp: no zeropose, an `on` key.
    cm::SoundScript lamp;
    lamp.sounds = {sound("off", 0), sound("bulb", 1)};
    lamp.triggers = {trigger("on", {"bulb"}), trigger("off", {"off"})};
    p = cw::prop_sound_plan(lamp, 0);
    CHECK(p.by == "on");
    CHECK(p.play == (std::vector<size_t>{1}));

    // Trigger keys, none of them the prop's: only loops no key cues.
    cm::SoundScript door;
    door.sounds = {sound("wind", 1), sound("slide", 1)};
    door.triggers = {trigger("open", {"slide"})};
    p = cw::prop_sound_plan(door, 0);
    CHECK(p.by == "auto");
    CHECK(p.play == (std::vector<size_t>{0}));

    // Numbered keys: `on` 4 leads in, `on` 8 loops (1226352). Both are the prop's `on` key.
    cm::SoundScript numbered;
    numbered.sounds = {sound("turnon", 0), sound("onloop", 1), sound("offloop", 1)};
    numbered.triggers = {trigger("on", {"turnon"}), trigger("off", {"offloop"}), trigger("on", {"onloop"})};
    numbered.triggers[0].name |= uint64_t(4) << 60;
    numbered.triggers[2].name |= uint64_t(8) << 60;
    p = cw::prop_sound_plan(numbered, 0);
    CHECK(p.by == "on");
    CHECK(p.play == (std::vector<size_t>{1}));
    p = cw::prop_sound_plan(numbered, cm::tokenizeBoneName("on"));   // the prop's clip, without a number
    CHECK(p.by == "clip");
    CHECK(p.play == (std::vector<size_t>{1}));
    p = cw::prop_sound_plan(numbered, numbered.triggers[0].name);    // with one: that key alone
    CHECK(p.play.empty());
    // Cue and sound names stay exact: a sound `onloop` 8 is not the cue `onloop`.
    numbered.sounds[1].name |= uint64_t(8) << 60;
    CHECK(cw::prop_sound_plan(numbered, 0).play.empty());

    // A cue that names a handler (1195463): the handler's code plays `fire` unless it plays already.
    const uint64_t fire = cm::tokenizeBoneName("fire"), hfire = cm::tokenizeBoneName("hfire");
    std::vector<uint8_t> push = {0x04, 0x02}, start, guarded;
    for (int b = 0; b < 8; ++b) push.push_back(uint8_t(fire >> (8 * b)));
    start = push;
    for (uint8_t b : {0x12, 0x01, 0x00, 0x00, 0x00}) start.push_back(b);
    guarded = push;
    for (uint8_t b : {0x12, 0x0d, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x0f, 0x24, 0x00}) guarded.push_back(b);
    guarded.insert(guarded.end(), start.begin(), start.end());
    CHECK_EQ(cw::handler_started_sound(start), fire);
    CHECK_EQ(cw::handler_started_sound(guarded), fire);
    std::vector<uint8_t> stop = start;
    stop[11] = 0x09;   // hfrlpstop
    CHECK_EQ(cw::handler_started_sound(stop), uint64_t(0));
    std::vector<uint8_t> other = guarded;
    other[2] ^= 1;     // asks about another sound
    CHECK_EQ(cw::handler_started_sound(other), uint64_t(0));
    CHECK_EQ(cw::handler_started_sound({}), uint64_t(0));
    cm::SoundScript brazier;
    brazier.sounds = {sound("fire", 1)};
    brazier.triggers = {trigger("zeropose", {"hfire"}), trigger("off", {"hstopall"})};
    CHECK(cw::prop_sound_plan(brazier, 0).play.empty());   // the handlers' code is not known
    CHECK(cw::prop_sound_plan(brazier, 0, {{hfire, guarded}}).play == (std::vector<size_t>{0}));
    CHECK(cw::prop_sound_plan(brazier, 0, {{hfire, stop}}).play.empty());

    // A sound without a file is never played.
    cm::SoundScript mute;
    mute.sounds = {sound("mute", 1)};
    mute.sounds[0].files.clear();
    p = cw::prop_sound_plan(mute, 0);
    CHECK(p.play.empty());
    CHECK_EQ(p.leftOut.size(), size_t(1));
}

namespace {

/// A content pack holding 88-byte objects: (type, file slot index at 40, u64 at 48).
castlemist::cntc::Pack sound_pack(const std::vector<std::tuple<uint32_t, uint32_t, uint64_t>>& objects) {
    castlemist::cntc::Pack p;
    p.file_id = 1;
    p.file_refs = {0, 74620, 42803, 3442938, 600, 700};   // index -> file id
    p.content.assign(objects.size() * 88, 0);
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& [type, fileIndex, value] = objects[i];
        castlemist::cntc::Object o;
        o.type = type;
        o.begin = uint32_t(i * 88);
        o.end = o.begin + 88;
        o.files.emplace_back(40u, fileIndex);
        for (int b = 0; b < 8; ++b) p.content[o.begin + 48 + b] = uint8_t(value >> (8 * b));
        p.objects.push_back(std::move(o));
    }
    return p;
}

} // namespace

// The content packs' prop sound objects (type 108) and weather sound objects (type 266).
CM_TEST(world_audio, read_map_content_binds_sounds_to_props) {
    namespace cw = castlemist::world;
    namespace cm = castlemist::model;
    const uint64_t rain = cm::tokenizeBoneName("rainheavy");
    castlemist::cntc::PackSet set;
    set.packs.push_back(sound_pack({{cw::kPropSoundType, 1, 0x1111},     // a torch of this map
                                    {cw::kPropSoundType, 1, 0x1111},     // the same pair again: one binding
                                    {cw::kPropSoundType, 3, 0x1111},     // a second script on the same prop
                                    {cw::kPropSoundType, 1, 0x9999},     // a prop of another map
                                    {cw::kPropSoundType, 3, 0x2222},
                                    {cw::kWeatherSoundType, 2, rain},
                                    {cw::kMapObjectType, 4, 0}}));       // the map object (file 600)
    set.finish();
    cw::WorldScene s;
    s.mapFileId = 600;
    s.models = {{72618}};
    for (uint64_t g : {uint64_t(0x1111), uint64_t(0x2222), uint64_t(0x2222), uint64_t(0x3333)}) {
        cw::PropInstance p;
        p.guid = g;   // 0x2222 twice: a propInstanceArray's transforms share their base record's id
        s.props.push_back(p);
    }
    cw::read_map_content(set, s, s.mapDef);
    CHECK(s.mapDef.soundsRead);
    CHECK(s.mapDef.source == "contentPacks");
    CHECK_EQ(s.mapDef.propSoundObjects, size_t(5));
    CHECK_EQ(s.mapDef.propSounds.size(), size_t(3));
    CHECK_EQ(s.mapDef.objects.size(), size_t(1));
    CHECK_EQ(s.mapDef.weatherSounds.size(), size_t(1));
    CHECK_EQ(cw::weather_sound_script(s.mapDef, rain), uint32_t(42803));
    CHECK_EQ(cw::weather_sound_script(s.mapDef, cm::tokenizeBoneName("rnrklt")), uint32_t(0));

    const std::vector<cw::PropSoundEmitter> em = cw::prop_sound_emitters(s);
    CHECK_EQ(em.size(), size_t(4));   // prop 0 twice (two scripts), props 1 and 2 once; prop 3 has none
    if (em.size() != 4) return;
    CHECK_EQ(em[0].prop, uint32_t(0)); CHECK_EQ(em[0].script, uint32_t(74620));
    CHECK_EQ(em[1].prop, uint32_t(0)); CHECK_EQ(em[1].script, uint32_t(3442938));
    CHECK_EQ(em[2].prop, uint32_t(1)); CHECK_EQ(em[2].script, uint32_t(3442938));
    CHECK_EQ(em[3].prop, uint32_t(2));
}

#include "castlemist/exportgltf/map_sound_export.h"

// audio/map_sounds.json: emitters at the props, the played sounds with their files, the reasons.
CM_TEST(world_audio, map_sounds_json_lists_what_plays) {
    namespace cw = castlemist::world;
    namespace cm = castlemist::model;
    json t;
    t["chunks"]["AMSP"]["33"] = "TScript";
    t["types"]["TScript"]["fields"] = json::array({arrayOf("metaSound", "TMeta")});
    t["types"]["TMeta"]["fields"] = json::array({field("name", "qword"), arrayOf("fileName", "TFile"),
                                                 json{{"name", "repeatTime"}, {"kind", "struct"}, {"type", "TRange"}},
                                                 field("loopMode", "byte")});
    t["types"]["TRange"]["fields"] = json::array({field("max", "float"), field("min", "float"), field("min", "byte")});
    t["types"]["TFile"]["fields"] = json::array({field("fileName", "filename")});
    // Script 74620: "fire" loops (two files), "ignite" is a one-shot, "creak" repeats every 5 to 12 s.
    Payload p;
    const size_t root = p.alloc(8), metas = p.alloc(3 * 26);
    p.arr(root, 3, metas);
    const size_t f0 = p.alloc(8), f1 = p.alloc(4), f2 = p.alloc(4);
    p.u64(metas, cm::tokenizeBoneName("fire"));
    p.arr(metas + 8, 2, f0);
    p.fileAt(f0, 901); p.fileAt(f0 + 4, 902);
    p.u8(metas + 25, 1);
    p.u64(metas + 26, cm::tokenizeBoneName("ignite"));
    p.arr(metas + 26 + 8, 1, f1);
    p.fileAt(f1, 903);
    p.u64(metas + 52, cm::tokenizeBoneName("creak"));
    p.arr(metas + 52 + 8, 1, f2);
    p.fileAt(f2, 904);
    p.f32(metas + 52 + 16, 12.f);
    p.f32(metas + 52 + 20, 5.f);
    const std::vector<uint8_t> script = make_packfile("AMSP", 33, p.b, "AMSP");
    auto readFile = [&](uint32_t id) { return id == 74620 || id == 42803 ? script : std::vector<uint8_t>(); };
    std::set<uint32_t> asked;
    auto pathOf = [&](uint32_t id) {
        asked.insert(id);
        return id == 904 ? std::string() : "audio/map_sounds/" + std::to_string(id) + ".mp3";   // 904 does not decode
    };

    cw::WorldScene s;
    s.mapFileId = 600;
    s.models = {{72618}};
    for (int i = 0; i < 3; ++i) {
        cw::PropInstance pr;
        pr.guid = i < 2 ? 0x1111 + uint64_t(i) : 0x7777;
        pr.world[0] = pr.world[5] = pr.world[10] = pr.world[15] = 1;
        pr.world[12] = 100.f * float(i + 1); pr.world[13] = 200; pr.world[14] = -300;   // map: up is -z
        s.props.push_back(pr);
    }
    s.mapDef.soundsRead = true;
    s.mapDef.propSounds = {{0x1111, 74620}, {0x1112, 74620}, {0x7777, 555}};   // 555 is not in the archive
    s.mapDef.weatherSounds = {{cm::tokenizeBoneName("rainheavy"), 42803}};
    cm::Extractor::MapEnvSpawns::Block b;
    b.kind = "global";
    b.audio = {cm::tokenizeBoneName("rainheavy"), 0, cm::tokenizeBoneName("rnrklt")};
    s.extras.spawns.blocks.push_back(b);

    eg::MapSoundsReport rep;
    const json j = eg::map_sounds_json(s, readFile, t, {{72618u, 74620u}}, pathOf, rep);
    CHECK(j["format"] == "castlemist-map-sounds");
    CHECK_EQ(rep.emitters, size_t(2));
    CHECK_EQ(rep.silentEmitters, size_t(1));
    CHECK_EQ(rep.weather, size_t(1));
    CHECK_EQ(rep.weatherUnknown, size_t(1));
    CHECK_EQ(rep.files, size_t(2));          // 901 and 902, once each though two props and the rain use them
    CHECK_EQ(rep.filesMissing, size_t(1));   // 904
    CHECK_FALSE(asked.count(903));           // the one-shot's file is not copied
    CHECK_EQ(j["emitters"].size(), size_t(2));
    const json& e0 = j["emitters"][0];
    CHECK_EQ(e0["prop"].get<int>(), 0);
    CHECK(e0["guid"] == "4369");
    CHECK(e0["play"] == json({0, 2}));
    CHECK(e0["by"] == "auto");
    CHECK(e0["alsoModelScript"] == true);
    CHECK(e0["map"] == json({100.0, 200.0, -300.0}));
    CHECK_EQ(e0["unity"][0].get<float>(), 100.f * 0.0254f);
    CHECK_EQ(e0["unity"][1].get<float>(), 300.f * 0.0254f);   // up
    CHECK_EQ(e0["unity"][2].get<float>(), 200.f * 0.0254f);
    const json& sc = j["scripts"]["74620"];
    CHECK_EQ(sc["sounds"].size(), size_t(2));
    CHECK(sc["sounds"][0]["name"] == "fire");
    CHECK(sc["sounds"][0]["mode"] == "loop");
    CHECK(sc["sounds"][0]["pick"] == "random");
    CHECK(sc["sounds"][0]["files"][1]["path"] == "audio/map_sounds/902.mp3");
    CHECK(sc["sounds"][0]["repeatTime"].is_null());
    CHECK(sc["sounds"][1]["name"] == "creak");
    CHECK(sc["sounds"][1]["mode"] == "repeat");
    CHECK(sc["sounds"][1]["repeatTime"] == json({5.0, 12.0}));
    CHECK(sc["sounds"][1]["files"][0]["path"].is_null());
    CHECK(sc["sounds"][1]["range"].is_null());
    CHECK_EQ(sc["leftOut"].size(), size_t(1));
    CHECK(sc["leftOut"][0]["name"] == "ignite");
    CHECK(j["scripts"]["555"]["read"] == false);
    CHECK_EQ(j["weather"].size(), size_t(1));
    CHECK(j["weather"][0]["token"] == "rainheavy");
    CHECK(j["weather"][0]["play"] == json({0, 2}));
    // The log names every thing left out.
    auto logged = [&](const char* text) {
        for (const std::string& l : rep.log)
            if (l.find(text) != std::string::npos) return true;
        return false;
    };
    CHECK(logged("2 props with a sound"));
    CHECK(logged("1 props with a sound script stay silent"));
    CHECK(logged("script 555: the script is not in the archive"));
    CHECK(logged("2 x a one-shot that the script's own code plays"));   // "ignite" of the prop script and of the rain script
    CHECK(logged("weather word 'rnrklt'"));
    CHECK(logged("1 sound files did not read or decode"));

    // A region: only the kept props count, and the others' scripts are not read.
    std::set<uint32_t> read;
    auto spy = [&](uint32_t id) { read.insert(id); return readFile(id); };
    const std::set<uint32_t> kept = {1};
    eg::MapSoundsReport part;
    const json r = eg::map_sounds_json(s, spy, t, {}, pathOf, part, &kept);
    CHECK_EQ(part.emitters, size_t(1));
    CHECK_EQ(part.bindings, size_t(1));
    CHECK_EQ(part.silentEmitters, size_t(0));
    CHECK_EQ(part.outside, size_t(2));
    CHECK_EQ(r["emitters"][0]["prop"].get<int>(), 1);
    CHECK_FALSE(read.count(555));
    CHECK_FALSE(r["scripts"].contains("555"));
    rep.log = part.log;
    CHECK(logged("2 sounds of props outside this export"));

    // Two scripts with the same files on one prop: one plays.
    s.mapDef.propSounds = {{0x1111, 42803}, {0x1111, 74620}};
    eg::MapSoundsReport twice;
    const json d = eg::map_sounds_json(s, readFile, t, {}, pathOf, twice);
    CHECK_EQ(twice.emitters, size_t(1));
    CHECK_EQ(twice.bindings, size_t(2));
    CHECK_EQ(twice.repeated, size_t(2));   // fire and creak
    CHECK_EQ(twice.silentEmitters, size_t(0));
    CHECK_EQ(d["emitters"][0]["script"].get<int>(), 42803);
}
