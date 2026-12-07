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
#include <string>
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
