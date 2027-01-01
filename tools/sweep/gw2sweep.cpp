/// @file
/// @brief gw2sweep -- runs archive entries through every reader (and models, NPCs and armor
///        sets through the .glb export) and writes one line per entry saying what came out.
///
/// The worker half: it takes a list of ids and does them in order, one flushed line each, so
/// a crash or a hang costs one id. tools/sweep/sweep.py picks the ids, runs many workers,
/// restarts them after a crash and adds the results up. The archive is only read.
///
///   gw2sweep --mode read|glb|cut|npc|armor|list-npc|list-armor --dat D --index DB --template T
///            --ids FILE --out FILE [--cmap FILE] [--tmp DIR] [--limit SECONDS] [--limit-mb MB] [--lods 1]
///
/// A line: id, type, outcome codes ("ok" or "CODE,CODE"), milliseconds, peak MB, detail; for a
/// model also how it stores its levels of detail (say_lods). --lods 1 writes only that, quickly.
/// cut: each model exported as it is and without its far copies, compared (far_copies.h).

#include "glb_check.h"
#include "glb_parts.h"
#include "lod_copies.h"

#include "castlemist/armor/set_assembly.h"
#include "castlemist/armor/sets.h"
#include "castlemist/core/packfile.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/asset_age.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/sniff.h"
#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/material_view.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/extract/pimg_paged.h"
#include "castlemist/format/collision_manifest.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/dds.h"
#include "castlemist/format/font_files.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/format/portal_manifest.h"
#include "castlemist/format/strs_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/text_variants.h"
#include "castlemist/format/text_voices.h"
#include "castlemist/format/web_icu.h"
#include "../../src/exportgltf/long_path.h"
#include "castlemist/format/web_pak.h"
#include "castlemist/format/web_swf.h"
#include "castlemist/format/web_v8.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2_atex.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/export.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/world/load_world.h"

#include <windows.h>
#include <io.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace ex = castlemist::extract;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

// ---------------------------------------------------------------- the current entry
FILE* g_out = nullptr;
std::atomic<uint32_t> g_id{0};
std::atomic<int64_t> g_started{0};
std::atomic<size_t> g_peak{0};
std::atomic<bool> g_done{false};
char g_type[16] = "?";

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
size_t private_mb() {
    PROCESS_MEMORY_COUNTERS_EX c{};
    c.cb = sizeof c;
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c);
    return c.PrivateUsage >> 20;
}
/// The last line of a worker that cannot go on. Uses no allocation: the heap may be broken.
void die(const char* code, const char* detail) {
    char line[512];
    const int n = std::snprintf(line, sizeof line, "%u\t%s\t%s\t%lld\t%llu\t%s\n", g_id.load(), g_type, code,
                                static_cast<long long>(now_ms() - g_started.load()),
                                static_cast<unsigned long long>(g_peak.load()), detail);
    DWORD wrote = 0;
    WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(g_out))), line, static_cast<DWORD>(n), &wrote, nullptr);
    TerminateProcess(GetCurrentProcess(), 3);
}
LONG WINAPI on_crash(EXCEPTION_POINTERS* p) {
    char detail[MAX_PATH + 160], name[MAX_PATH] = "?";
    HMODULE m = nullptr;
    const auto at = reinterpret_cast<uintptr_t>(p->ExceptionRecord->ExceptionAddress);
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(at), &m))
        GetModuleFileNameA(m, name, MAX_PATH);
    const char* base = std::strrchr(name, '\\');
    std::snprintf(detail, sizeof detail, "0x%08lx at %s+0x%llx", p->ExceptionRecord->ExceptionCode, base ? base + 1 : name,
                  static_cast<unsigned long long>(at - reinterpret_cast<uintptr_t>(m)));
    die("CRASH", detail);
    return EXCEPTION_EXECUTE_HANDLER;
}

// ---------------------------------------------------------------- one entry's findings
struct Findings {
    std::set<std::string> codes;
    std::string faults, detail;   ///< the faults come first in the line, the notes fill what is left
    std::set<std::string> said;
    std::string lods;             ///< say_lods
    void bad(const std::string& code, const std::string& what = {}) {
        if (codes.insert(code).second && !what.empty()) faults += clean(code + ":" + what);
    }
    void note(const std::string& s) {
        if (detail.size() < 900 && said.insert(s).second) detail += clean(s);
    }
    static std::string clean(const std::string& s) {
        std::string o;
        for (char c : s.substr(0, 300)) o += static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126 ? '?' : c;
        return o + "; ";
    }
};
bool fin(const float* f, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (!std::isfinite(f[i])) return false;
    return true;
}
std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
std::string str(size_t v) { return std::to_string(v); }
std::string dims(double w, double h) { return num(w) + "x" + num(h); }

struct Env {
    Gw2Dat dat;
    std::shared_ptr<const nlohmann::json> tpl;
    std::string cmap, tmp;
    bool lodsOnly = false;
};

// ---------------------------------------------------------------- textures and images
void check_pixels(Findings& f, uint32_t w, uint32_t h, const Bytes& px, size_t source) {
    if (!w || !h || w > 16384 || h > 16384) return f.bad("SIZE", dims(w, h));
    if (px.size() != size_t(w) * h * 4) return f.bad("PIXELS", str(px.size()) + " bytes for " + dims(w, h));
    if (px.size() < 64) return;
    bool flat = true, clear = true;
    for (size_t i = 0; i < px.size() && (flat || clear); i += 4) {
        if (std::memcmp(&px[i], &px[0], 4)) flat = false;
        if (px[i + 3]) clear = false;
    }
    // One colour out of a file far larger than one colour needs.
    if (flat && source > 256 + size_t(w) * h / 16) f.bad("FLAT", dims(w, h) + " from " + str(source));
    else if (clear) f.note("clear");
}
/// Level 1 against level 0 halved: a block read wrong at one level shows as a large difference.
double mip_difference(const castlemist::atex::Image& a, const castlemist::atex::Image& b) {
    if (a.width != b.width * 2 || a.height != b.height * 2 || b.width < 8 || b.height < 8) return -1;
    double sum = 0;
    size_t n = 0;
    for (int y = 0; y < b.height; ++y)
        for (int x = 0; x < b.width; ++x)
            for (int c = 0; c < 4; ++c) {
                int s = 0;
                for (int k = 0; k < 4; ++k) s += a.rgba[(size_t(y * 2 + k / 2) * size_t(a.width) + size_t(x * 2 + k % 2)) * 4 + size_t(c)];
                sum += std::abs(s / 4.0 - b.rgba[(size_t(y) * size_t(b.width) + size_t(x)) * 4 + size_t(c)]);
                ++n;
            }
    return n ? sum / double(n) : -1;
}
void read_atex(Findings& f, Bytes d) {
    if (d.size() < 12) return f.bad("SHORT");
    const uint32_t w = uint32_t(d[8] | d[9] << 8), h = uint32_t(d[10] | d[11] << 8);
    const std::string magic(d.begin(), d.begin() + 4);
    if (d[0] == 'C') d[0] = 'A';
    const castlemist::atex::Texture t = castlemist::atex::parse(d.data(), d.size());
    const castlemist::atex::Image im = castlemist::atex::decode(t, 0);
    f.note(magic + " " + t.fmt_name + " " + dims(im.width, im.height) + " mips " + str(t.mips.size()));
    if (uint32_t(im.width) != w || uint32_t(im.height) != h) f.bad("SIZE", "header " + dims(w, h) + " read " + dims(im.width, im.height));
    if (!t.complete) f.bad("INCOMPLETE");
    check_pixels(f, uint32_t(im.width), uint32_t(im.height), im.rgba, d.size());
    if (t.mips.size() > 1) {
        const double diff = mip_difference(im, castlemist::atex::decode(t, 1));
        if (diff >= 0) f.note("mipdiff " + num(diff));
        if (diff > 40) f.bad("MIPS", num(diff));
    }
}

// ---------------------------------------------------------------- models
void check_mesh(Findings& f, const ModelPreview& m, const ModelMeshCPU& s, const std::string& at) {
    if (s.vertices.empty() || s.indices.empty()) f.bad("MESH_EMPTY", at);
    if (s.vertexCount != s.vertices.size()) f.bad("VERTEX_COUNT", at + " " + str(s.vertexCount) + " vs " + str(s.vertices.size()));
    if (s.indices.size() % 3) f.bad("INDEX_COUNT", at);
    if (s.materialIndex >= m.materials.size() && !m.materials.empty()) f.bad("MATERIAL_RANGE", at);
    auto range = [&](const std::vector<uint32_t>& ix, const char* what) {
        for (uint32_t k : ix)
            if (k >= s.vertices.size()) return f.bad(what, at + " " + str(k) + " of " + str(s.vertices.size()));
    };
    range(s.indices, "INDEX_RANGE");
    for (const auto& l : s.lodIndices) range(l, "LOD_INDEX_RANGE");
    size_t shortNormals = 0;
    for (const GVertex& v : s.vertices) {
        if (!fin(&v.px, 3)) f.bad("NAN_POS", at);
        else if (std::max({std::fabs(v.px), std::fabs(v.py), std::fabs(v.pz)}) > 1e6f) f.bad("HUGE_POS", at);
        if (!fin(&v.nx, 3)) f.bad("NAN_NORMAL", at);
        else if (v.nx * v.nx + v.ny * v.ny + v.nz * v.nz < 0.25f) ++shortNormals;
        if (!fin(&v.tx, 6)) f.bad("NAN_TANGENT", at);
        if (!fin(&v.u, 2) || !fin(&v.uv1[0][0], 14)) f.bad("NAN_UV", at);
        if (!s.hasSkin) continue;
        if (!fin(v.bwt, 4)) {
            f.bad("NAN_WEIGHT", at);
            continue;
        }
        if (std::fabs(v.bwt[0] + v.bwt[1] + v.bwt[2] + v.bwt[3] - 1) > 0.02f) f.bad("WEIGHT_SUM", at);
        for (int k = 0; k < 4; ++k)
            if (v.bwt[k] > 0 && v.bidx[k] >= m.joints.size()) f.bad("BONE_RANGE", at);
    }
    if (shortNormals) f.note("short normals " + str(shortNormals) + " of " + str(s.vertices.size()) + " in " + at);
    for (const MorphTargetCPU& t : s.morphs)
        if (t.delta.size() != s.vertices.size() * 3 || !fin(t.delta.data(), t.delta.size())) f.bad("MORPH", at + " " + t.name);
}
void check_clip(Findings& f, const castlemist::granny::Anim& c) {
    if (!std::isfinite(c.duration) || c.duration < 0 || c.duration > 36000) f.bad("CLIP_LENGTH", c.name + " " + num(c.duration));
    for (const auto& t : c.tracks) {
        const castlemist::granny::Curve* curves[] = {&t.pos, &t.ori, &t.sca};
        const int dim[] = {3, 4, 9};
        for (int i = 0; i < 3; ++i)
            for (float at : {0.0f, 0.37f, 1.0f}) {
                float v[16] = {};
                castlemist::granny::sample(*curves[i], at * c.duration, v, dim[i]);
                const bool stored = fin(curves[i]->controls.data(), curves[i]->controls.size());
                const std::string where = c.name + " " + t.name + " curve " + str(size_t(i)) + " at " + num(at * c.duration) + " knots " +
                                          str(curves[i]->knots.size()) + " degree " + str(size_t(curves[i]->degree)) + " value " + num(v[0]);
                if (!fin(v, size_t(dim[i]))) f.bad(stored ? "NAN_CLIP" : "NAN_CLIP_STORED", where);
                else if (std::any_of(v, v + dim[i], [](float x) { return std::fabs(x) > 1e6f; })) f.bad("HUGE_CLIP", where);
            }
    }
}
/// At rest a skinned mesh must stay where it is stored: every joint its vertices use has a
/// skin matrix (bind world * InverseWorld) of about one.
void check_bind(Findings& f, const ModelPreview& m) {
    std::vector<castlemist::granny::PoseBone> bones(m.joints.size());
    for (size_t i = 0; i < bones.size(); ++i) {
        const ModelJoint& j = m.joints[i];
        bones[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
        const float q = j.localQuat[0] * j.localQuat[0] + j.localQuat[1] * j.localQuat[1] + j.localQuat[2] * j.localQuat[2] + j.localQuat[3] * j.localQuat[3];
        if (std::fabs(q - 1) > 0.01f) f.bad("JOINT_ROTATION", j.name + " " + num(q));
    }
    std::vector<castlemist::granny::PoseXform> world;
    castlemist::granny::composePose(bones, nullptr, 0, world);
    std::vector<char> used(bones.size(), 0);
    for (const ModelMeshCPU& s : m.meshes)
        for (const GVertex& v : s.vertices)
            for (int k = 0; s.hasSkin && k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < used.size()) used[v.bidx[k]] = 1;
    for (size_t i = 0; i < bones.size(); ++i) {
        if (!used[i]) continue;
        float x[16], off = 0;
        castlemist::granny::skinMatrix(bones[i], world[i], x);
        if (x[0] == 0 && x[5] == 0 && x[10] == 0) f.bad("BIND_FLAT", m.joints[i].name);
        for (int k = 0; k < 12; ++k) off = std::max(off, std::fabs(x[k] - (k % 5 == 0 ? 1.0f : 0.0f)));
        const float moved = std::max({std::fabs(x[12]), std::fabs(x[13]), std::fabs(x[14])});
        if (off > 0.05f || moved > 0.02f * std::max(m.radius, 10.0f)) {
            f.bad("BIND_OFF", m.joints[i].name + " turn " + num(off) + " move " + num(moved));
            const ModelJoint& j = m.joints[i];
            std::string at = j.name + " of " + (j.parent < 0 ? "none" : m.joints[size_t(j.parent)].name) + " local";
            for (const auto& [v, n] : {std::pair<const float*, size_t>{j.localPos, 3}, {j.localQuat, 4}, {j.localScale, 9}, {j.invWorld, 16}, {x, 16}}) {
                at += " |";
                for (size_t k = 0; k < n; ++k) at += " " + num(std::round(v[k] * 1000) / 1000);
            }
            f.note(at);
        }
    }
}
void check_model(Findings& f, const ModelPreview& m) {
    size_t verts = 0, tris = 0, noGame = 0;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        verts += m.meshes[i].vertices.size(), tris += m.meshes[i].indices.size() / 3;
        check_mesh(f, m, m.meshes[i], "mesh " + str(i) + " " + m.meshes[i].meshName);
    }
    if (tris != m.totalTris || verts != m.totalVerts)
        f.bad("TOTALS", str(m.totalTris) + "/" + str(m.totalVerts) + " vs " + str(tris) + "/" + str(verts));
    if (!fin(m.center, 3) || !std::isfinite(m.radius) || m.radius <= 0 || m.radius > 1e6f) f.bad("RADIUS", num(m.radius));
    for (const ModelTextureCPU& t : m.textures)
        if (t.width <= 0 || t.height <= 0 || t.rgba.size() != size_t(t.width) * size_t(t.height) * 4) f.bad("TEXTURE", str(t.fileId) + " " + dims(t.width, t.height));
    for (const ModelMaterialCPU& t : m.materials) {
        for (int k : {t.diffuseTex, t.normalTex, t.emissiveTex, t.metalRoughTex})
            if (k >= int(m.textures.size())) f.bad("TEXTURE_RANGE");
        for (const auto& s : t.missingTextureSlots)
            if (s.reason == ex::MissingTextureReason::NoSource) f.note("a texture slot names no file");
            else
            f.bad(s.reason == ex::MissingTextureReason::DecodeFailed ? "TEXTURE_FAILED" : "TEXTURE_ABSENT", str(s.fileId));
    }
    for (size_t i = 0; i < m.joints.size(); ++i) {
        const ModelJoint& b = m.joints[i];
        if (b.parent >= int(i) || b.parent < -1) f.bad("JOINT_PARENT", b.name);
        if (!fin(b.pos, 3) || !fin(b.localPos, 3) || !fin(b.localQuat, 4) || !fin(b.localScale, 9) || !fin(b.invWorld, 16)) f.bad("NAN_JOINT", b.name);
    }
    check_bind(f, m);
    for (const auto& e : m.animClipErrors) f.bad("CLIP_ERROR", e.name + " " + e.message);
    for (const auto& c : m.animClips) check_clip(f, c);
    for (const ParticleCloudCPU& c : m.clouds) {
        for (uint32_t k : c.emitterIndices)
            if (k >= m.emitters.size()) f.bad("EMITTER_RANGE");
        if (c.materialIndex >= m.materials.size()) f.bad("CLOUD_MATERIAL");
        if (!fin(c.acceleration, 3) || !fin(c.velocity, 3) || !std::isfinite(c.drag)) f.bad("NAN_CLOUD");
    }
    for (const ParticleEmitterCPU& e : m.emitters) {
        if (e.boneJoint >= int(m.joints.size())) f.bad("EMITTER_JOINT");
        if (!fin(e.lifetime, 2) || !fin(&e.velocity[0][0], 8) || !fin(&e.acceleration[0][0], 8) || !fin(e.transform, 12) ||
            !fin(&e.colorBegin[0][0], 8) || !fin(&e.colorEnd[0][0], 8) || !std::isfinite(e.spawnPeriod) || !fin(&e.scaleInitial[0][0], 4))
            f.bad("NAN_EMITTER");
    }
    for (const EffectLightCPU& l : m.effectLights)
        if (!fin(l.color, 3) || !std::isfinite(l.intensity) || !fin(l.pos, 3)) f.bad("NAN_LIGHT");
    for (const ClothPieceCPU& c : m.clothPieces) {
        for (uint32_t k : c.indices)
            if (k >= c.vertices.size()) f.bad("CLOTH_INDEX");
        for (const GVertex& v : c.vertices)
            if (!fin(&v.px, 3)) f.bad("NAN_CLOTH");
    }
    for (const GameMaterial& g : m.gameMaterials) noGame += !g.ok;
    f.note("meshes " + str(m.meshes.size()) + " verts " + str(verts) + " tris " + str(tris) + " joints " + str(m.joints.size()) +
           " clips " + str(m.animClips.size()) + " r " + num(m.radius));
    if (noGame) f.note("no game shader " + str(noGame) + " of " + str(m.gameMaterials.size()));
}
/// The last column: file id, era, the file's own version, ordinary meshes, those with index sets
/// of their own, stand-ins by flag, then every mesh the file calls or marks a stand-in ("mark",
/// and "lies <share of its surface on the ordinary meshes>" when no flag marks it)
/// and every one that looks like a low-detail copy: "low <mesh> of <mesh, all or every state> places <different positions>/<of the full one> on <share of its
/// surface on the full one>/<and back>/<the first, fitting tightly>".
void say_lods(Findings& f, const ModelPreview& m, uint32_t fileId, const Bytes& d) {
    size_t plain = 0, sets = 0, f4 = 0, f1 = 0;
    for (const ModelMeshCPU& s : m.meshes) {
        if (s.indices.empty()) continue;
        if (s.meshFlags & ex::kMeshFlagLodProxy) ++f4;
        else if (s.meshFlags & ex::kMeshFlagLodProxy2) ++f1;
        else ++plain, sets += std::any_of(s.lodIndices.begin(), s.lodIndices.end(), [](const auto& l) { return !l.empty(); });
    }
    unsigned version = 0;
    for (const auto& c : castlemist::core::chunks(d))
        if (std::string(c.name) == "MODL") version = c.version;
    const int era = castlemist::db::era_of_min_file_id(fileId);
    f.lods = "file=" + str(fileId) + " era=" + (era < 0 ? "?" : castlemist::db::release_eras()[size_t(era)].key) + " v=" + std::to_string(version) +
             " plain=" + str(plain) + " sets=" + str(sets) + " f4=" + str(f4) + " f1=" + str(f1);
    auto bone = [](uint64_t token) { return token ? castlemist::model::labelName64(token) : std::string(); };
    auto mesh = [&](size_t i) {
        const ModelMeshCPU& s = m.meshes[i];
        std::string o = "[" + str(i) + " '" + shown_mesh_name(s) + "' v" + str(s.vertices.size()) + " t" + str(s.indices.size() / 3) + " l" +
                        str(s.lodIndices.size()) + " f" + str(s.meshFlags) + " b'" + bone(s.visBone) + "'";
        if (s.materialIndex < m.materials.size()) {
            const ModelMaterialCPU& t = m.materials[s.materialIndex];
            o += " m" + str(s.materialIndex) + " a" + str(t.materialFile) + (t.isEffect ? " fx" : "") + " d" +
                 str(t.diffuseTex >= 0 && size_t(t.diffuseTex) < m.textures.size() ? m.textures[size_t(t.diffuseTex)].fileId : 0);
        }
        return o + "]";
    };
    // The materials nearly all marked stand-ins have (measured 2026-12-29, all 201,165 models).
    static const std::set<uint32_t> standInMaterials = {27352, 47469, 57606, 72532, 72583, 75035, 79748, 81779, 415464, 512093, 512112, 2597500};
    // Every mesh that is marked, that has such a material, or whose name or bone says "lod".
    for (size_t i = 0; i < m.meshes.size(); ++i)
        if (!m.meshes[i].indices.empty() && (ex::mesh_is_lod_proxy(m.meshes[i]) || shown_mesh_name(m.meshes[i]).find("lod") != std::string::npos ||
                                            bone(m.meshes[i].visBone).find("lod") != std::string::npos ||
                                            (m.meshes[i].materialIndex < m.materials.size() && standInMaterials.count(m.materials[m.meshes[i].materialIndex].materialFile))))
{
            f.lods += "; mark " + mesh(i);
            if (ex::mesh_is_lod_proxy(m.meshes[i])) continue;
            // Not marked: how much of it lies on the ordinary meshes (a copy of a part of the model too).
            castlemist::sweep::LodSurface low, rest;
            low.add(m.meshes[i]);
            for (size_t k = 0; k < m.meshes.size(); ++k)
                if (k != i && !m.meshes[k].indices.empty() && !ex::mesh_is_lod_proxy(m.meshes[k])) rest.add(m.meshes[k]);
            if (rest.tris) f.lods += " lies " + num(std::round(100 * castlemist::sweep::lod_surface_on(low, rest, castlemist::sweep::kCopyTight * 2 * rest.diagonal(), 0)));
        }
    for (const auto& c : castlemist::sweep::find_lod_copies(m)) {
        if (f.lods.size() > 20000) {
            f.lods += "; more";
            break;
        }
        f.lods += "; low " + mesh(c.low) + " of " + (c.of < 0 ? c.anyState ? "every state" : "all" : mesh(size_t(c.of))) + " places " + str(c.lowPlaces) + "/" +
                  str(c.fullPlaces) + " on " + num(std::round(c.lowOn * 100)) +
                  "/" + num(std::round(c.fullOn * 100)) + "/" + num(std::round(c.lowTight * 100));
    }
}
/// Meshes without a material: is their slot empty in the file, and in every set of materials?
void explain_slots(Findings& f, const Env& env, const Bytes& d) {
    const castlemist::model::Model raw = castlemist::model::Extractor(d, *env.tpl).extract();
    std::set<uint32_t> first, any;
    for (const auto& t : raw.materials) first.insert(t.index);
    any = first;
    for (uint64_t token : raw.permutations)
        for (const auto& t : castlemist::model::Extractor(d, *env.tpl).extractMaterials(token).materials) any.insert(t.index);
    std::string empty, other;
    for (const auto& s : raw.meshes) {
        if (first.count(s.materialIndex)) continue;
        const std::string at = " " + s.meshName + ":" + std::to_string(s.materialIndex) + "(" + str(s.vertices.size()) + ")";
        (any.count(s.materialIndex) ? other : empty) += at;
    }
    f.note("slots filled " + str(first.size()) + " sets " + str(raw.permutations.size()) + " empty" + empty + (other.empty() ? "" : " only in another set" + other));
    if (!other.empty()) f.bad("MATERIAL_OTHER_SET", other);
}
void read_modl(Findings& f, Env& env, uint32_t base, const Bytes& d) {
    if (env.lodsOnly) {
        const std::vector<uint32_t> ids = get_by_file_id(env.dat, base);
        if (ids.empty() || !castlemist::core::has_chunk(d, "GEOM")) return;
        ModelLoadOptions o;
        o.wantGame = o.decodeTextures = o.resolveAnimImports = o.bakeSurfaces = false;
        if (const auto m = load_model_by_fileid(env.dat, ids[0], o)) say_lods(f, *m, *std::min_element(ids.begin(), ids.end()), d);
        return;
    }
    const bool geom = castlemist::core::has_chunk(d, "GEOM");
    ex::ModelParts parts;
    const ex::GuessRead gr = ex::read_model_parts(d, *env.tpl, parts, ex::index_clue_limits());
    if (gr != ex::GuessRead::Ok && gr != ex::GuessRead::NoMeshes) f.bad("CLUES", ex::guess_read_name(gr));
    const ex::AnimFileView av = ex::read_anim_file(d, *env.tpl);
    for (const auto& c : av.clips)
        if (c.malformed) f.bad("CLIP_ERROR", c.name + " " + c.error);
    const std::vector<uint32_t> ids = get_by_file_id(env.dat, base);
    ModelLoadOptions o;
    o.blendShapes = true;
    o.clothMeshes = true;
    // An animation file is opened without its imports, as the animation viewer does.
    o.resolveAnimImports = geom;
    std::shared_ptr<ModelPreview> m;
    if (!ids.empty()) m = load_model_by_fileid(env.dat, ids[0], o);
    else m = extract_entry_indexed(env.dat.file_info.file_path, env.dat.mft_data_list[base - 1], base - 1).model;
    if (m) {
        if (geom && !ids.empty()) say_lods(f, *m, *std::min_element(ids.begin(), ids.end()), d);
        check_model(f, *m);
        if (geom && f.codes.count("MATERIAL_RANGE")) explain_slots(f, env, d);
        return;
    }
    f.note("clips " + str(av.clips.size()) + " parts " + parts.kind());
    if (!geom) {
        if (av.clips.empty() && !av.hasSkeleton && !av.hasAnim && !av.hasBank) f.bad("NOTHING");
        return;
    }
    const castlemist::model::Model raw = castlemist::model::Extractor(d, *env.tpl).extract();  // says why, by throwing
    if (!raw.meshes.empty()) f.bad("NO_MODEL", str(raw.meshes.size()) + " meshes in the file");
    else f.note("GEOM without meshes");
}

// ---------------------------------------------------------------- sound
void check_sound(Findings& f, const uint8_t* d, size_t n, double said, const std::string& at) {
    castlemist::snd::Pcm pcm;
    if (!castlemist::snd::decode(d, n, pcm)) return f.bad("SOUND_DECODE", at);
    const double got = pcm.seconds();
    if (pcm.samples.empty()) return f.bad("SOUND_EMPTY", at);
    if (pcm.channels > 8 || pcm.sampleRate < 4000 || pcm.sampleRate > 192000) f.bad("SOUND_FORMAT", at);
    if (said > 0 && std::fabs(got - said) > 0.15 + said * 0.02) f.bad("SOUND_LENGTH", at + " said " + num(said) + " got " + num(got));
    if (std::all_of(pcm.samples.begin(), pcm.samples.end(), [](int16_t s) { return s == 0; })) f.note("silent " + at);
}
void read_asnd(Findings& f, const Bytes& d) {
    Bytes audio;
    const ex::SoundFileInfo s = ex::read_sound_file(d.data(), d.size(), &audio);
    f.note(s.codec + " " + num(s.length) + "s " + s.status);
    if (!s.found) return f.bad("NO_SOUND", s.status);
    if (s.playable) check_sound(f, audio.data(), audio.size(), s.length, "sound");
    else f.bad("NOT_PLAYABLE", s.status);
}
void read_abnk(Findings& f, const Bytes& d) {
    const ex::BankView b = ex::read_bank(d.data(), d.size());
    if (!b.ok) return f.bad("BANK", b.error);
    size_t unreadable = 0;
    for (const auto& s : b.sounds) {
        const std::string at = "slot " + str(s.slot);
        if (s.state == ex::BankSoundState::Unreadable || s.state == ex::BankSoundState::Unsupported) ++unreadable, f.bad("BANK_SLOT", at + " " + s.status);
        if (s.state != ex::BankSoundState::Playable) continue;
        if (s.offset > d.size() || s.size > d.size() - s.offset) f.bad("BANK_SPAN", at);
        else check_sound(f, d.data() + s.offset, s.size, s.length, at);
    }
    f.note("slots " + str(b.slots) + " playable " + str(b.playable) + " encrypted " + str(b.encrypted) + " unreadable " + str(unreadable));
}
void read_amsp(Findings& f, const Bytes& d, const Env& env) {
    const ex::SoundScriptView s = ex::read_sound_script(d, *env.tpl);
    if (!s.ok) return f.bad("SCRIPT", s.error);
    if (s.truncated) f.bad("TRUNCATED");
    for (const auto& x : s.sounds) {
        if (!std::isfinite(x.volume.value) || !std::isfinite(x.pitch.value) || !std::isfinite(x.fadeIn) || !std::isfinite(x.fadeOut) || !fin(x.positionOffset, 3))
            f.bad("NAN_SCRIPT", x.label);
        for (const auto& w : x.files)
            if (!std::isfinite(w.weight) || !std::isfinite(w.volume)) f.bad("NAN_SCRIPT", x.label);
    }
    for (const auto& t : s.triggers)
        for (const auto& m : t.markers) {
            if (!std::isfinite(m.time)) f.bad("NAN_SCRIPT", m.label);
            if (m.sound >= int(s.sounds.size()) || m.handler >= int(s.handlers.size())) f.bad("SCRIPT_RANGE", m.label);
        }
    f.note("v" + std::to_string(s.version) + " sounds " + str(s.sounds.size()) + " triggers " + str(s.triggers.size()) + " handlers " +
           str(s.handlers.size()) + " playlists " + str(s.playlists.size()) + " references " + str(s.references.size()));
}

// ---------------------------------------------------------------- text, maps and the rest
void read_strs(Findings& f, const Bytes& d) {
    size_t locked = 0, odd = 0, filled = 0;
    const auto rs = castlemist::strs::records(d.data(), d.size());
    for (const auto& r : rs) {
        locked += r.locked, filled += !r.text.empty();
        bool bad = false;
        for (size_t i = 0; i < r.text.size(); ++i) {
            const uint32_t c = r.text[i];
            if ((c < 32 && c != 9 && c != 10 && c != 13) || c == 0xFFFE || c == 0xFFFF || (c >= 0xDC00 && c < 0xE000)) bad = true;
            if (c >= 0xD800 && c < 0xDC00 && (++i >= r.text.size() || r.text[i] < 0xDC00 || r.text[i] >= 0xE000)) bad = true;
        }
        if (bad && !odd++) f.note("odd record " + str(r.index));
    }
    if (rs.empty()) f.bad("NO_RECORDS");
    if (odd) f.bad("ODD_TEXT", str(odd));
    f.note("records " + str(rs.size()) + " text " + str(filled) + " locked " + str(locked));
}
void read_map(Findings& f, Env& env, uint32_t base) {
    const std::vector<uint32_t> ids = get_by_file_id(env.dat, base);
    if (ids.empty()) return f.bad("NO_FILE_ID");
    const castlemist::world::WorldScene w = castlemist::world::load_world(env.dat, ids[0], *env.tpl);
    f.note("props " + str(w.props.size()) + " models " + str(w.models.size()) + " chunks " + str(w.terrain.chunks.size()) + " collision " +
           str(w.collision.meshes.size()));
    if (!fin(w.bounds, 4)) f.bad("NAN_BOUNDS");
    for (const auto& c : w.terrain.chunks)
        if (!fin(c.heights.data(), c.heights.size())) f.bad("NAN_TERRAIN");
    for (const auto& p : w.props) {
        if (p.model >= w.models.size()) f.bad("PROP_MODEL");
        if (!fin(p.world, 16) || !fin(p.pos, 3) || !std::isfinite(p.scale)) f.bad("NAN_PROP");
        else if (std::max({std::fabs(p.pos[0]), std::fabs(p.pos[1]), std::fabs(p.pos[2])}) > 1e7f || p.scale <= 0 || p.scale > 1e4f)
            f.bad("ODD_PROP", num(p.scale));
    }
    for (const auto& i : w.collision.instances) {
        if (i.mesh >= w.collision.meshes.size()) f.bad("COLLISION_RANGE");
        if (!fin(i.world, 16)) f.bad("NAN_COLLISION");
    }
    for (const auto& c : w.collision.meshes) {
        if (!fin(c.verts.data(), c.verts.size())) f.bad("NAN_COLLISION");
        for (uint32_t k : c.indices)
            if (k >= c.verts.size() / 3) f.bad("COLLISION_INDEX");
    }
    if (w.props.empty() && w.terrain.chunks.empty()) f.bad("MAP_EMPTY");
    for (const auto& s : w.warnings) f.note("warning: " + s);
}
void read_amat(Findings& f, const Bytes& d, const Env& env) {
    const ex::AmatView a = ex::read_material(d, *env.tpl);
    if (!a.ok()) return f.bad("MATERIAL", a.error);
    size_t half = 0, noListing = 0;
    for (const auto& s : a.shaders) {
        half += !s.decode_complete;
        ex::ShaderListingStatus st{};
        std::string why;
        if (s.index < 4 && ex::shader_disassembly(s, &st, &why).empty()) ++noListing, f.note(why);
    }
    if (half) f.bad("SHADER_DECODE", str(half) + " of " + str(a.shaders.size()));
    if (noListing) f.bad("SHADER_LISTING", str(noListing));
    if (a.unknown_shaders) f.bad("SHADER_STAGE", std::to_string(a.unknown_shaders));
    for (const auto& c : a.tool_constants)
        if (!fin(c.value, 4)) f.bad("NAN_CONSTANT", c.name);
    if (a.shaders.empty() && a.techniques.empty()) f.bad("MATERIAL_EMPTY");
    f.note("shaders " + str(a.shaders.size()) + " effects " + std::to_string(a.effects));
}
void read_cinp(Findings& f, const Bytes& d) {
    const ex::CinematicView v = ex::read_cinematic(d);
    if (!v.ok) return f.bad("CINEMATIC", v.error);
    for (const auto& e : v.resourceErrors) f.bad("CINEMATIC_PART", e);
    if (v.pointersListed != v.pointersRead) f.bad("CINEMATIC_POINTERS", str(v.pointersRead) + " of " + str(v.pointersListed));
    for (const auto& s : v.sequence) {
        if (!std::isfinite(s.length) || s.length < 0 || s.length > 36000) f.bad("CINEMATIC_LENGTH", num(s.length));
        for (const auto& g : s.trackGroup)
            for (const auto& t : g.track) {
                for (const auto& k : t.triggerKey)
                    if (!std::isfinite(k.time)) f.bad("NAN_CINEMATIC");
                for (const auto& k : t.curveKey)
                    if (!std::isfinite(k.time) || !std::isfinite(k.value)) f.bad("NAN_CINEMATIC");
            }
    }
    f.note("v" + std::to_string(v.version) + " sequences " + str(v.sequence.size()) + " tracks " + str(v.trackCount()) + " lines " +
           str(ex::cinematic_dialogue(v).size()) + " text " + str(v.text.size()));
}
void read_small(Findings& f, const std::string& c, const Bytes& d, const Env& env) {
    namespace fm = castlemist::format;
    auto need = [&](bool ok, const std::string& why, const std::string& note) {
        if (!ok) f.bad("READ", why);
        else f.note(note);
    };
    if (c == "ABIX") {
        const auto v = ex::read_bank_index(d.data(), d.size());
        need(v.ok, v.error, "languages " + str(v.languages.size()));
        for (const auto& l : v.languages)
            if (!l.error.empty()) f.bad("READ", l.error);
    } else if (c == "bone") {
        const auto v = ex::read_bone_scales(d);
        need(v.ok, v.error, "regions " + str(v.regions.size()));
    } else if (c == "emoc") {
        const auto v = ex::read_emotes(d, *env.tpl);
        need(v.ok, v.error, "emotes " + str(v.emotes.size()));
    } else if (c == "anic") {
        const auto v = ex::read_anim_sequences(d, *env.tpl);
        need(v.ok, v.error, "sequences " + str(v.sequences.size()));
        need(ex::read_anim_graph(d, *env.tpl).ok, "graph", "graph");
    } else if (c == "cmpc") {
        std::string why;
        const auto v = castlemist::composite::parse_composite(d, &why);
        need(v.has_value(), why, "composite");
    } else if (c == "AFNT") {
        const auto v = fm::font::read_afnt(d.data(), d.size());
        need(v.ok, v.error, "fonts " + str(v.fonts.size()));
    } else if (c == "prlt") {
        const auto v = fm::read_portal_manifest(d);
        need(v.ok, v.error, "maps " + str(v.maps.size()) + " models " + str(v.model_count));
    } else if (c == "mMet") {
        const auto v = fm::read_map_metadata(d);
        need(v.ok, v.error, "maps " + str(v.maps.size()));
    } else if (c == "cmaC") {
        std::vector<fm::CollisionManifestEntry> v;
        size_t lost = 0;
        const auto r = fm::read_collision_manifest(d, *env.tpl, v, &lost);
        need(r == fm::CollisionManifestRead::Ok, "manifest", "rows " + str(v.size()) + " dropped " + str(lost));
    } else if (c == "txtV") {
        std::vector<castlemist::txtvari::VariantRecord> v;
        need(castlemist::txtvari::read(d, v), "variants", "variants " + str(v.size()));
    } else if (c == "txtv") {
        std::vector<castlemist::txtv::TextVoice> v;
        need(castlemist::txtv::read(d, v), "voices", "voices " + str(v.size()));
    } else if (c == "txtm") {
        bool bad = false;
        const auto v = ex::read_text_manifest_files(d, 1u << 20, &bad);
        need(!bad, "manifest", "files " + str(v.size()));
    }
}
void read_web(Findings& f, const std::string& t, const Bytes& d) {
    namespace web = castlemist::format::web;
    if (t == "pak") {
        web::PakFile p = web::read_pak(d.data(), d.size());
        if (!p.ok) return f.bad("READ", p.error);
        web::classify_pak(p, d.data(), d.size());
        size_t odd = 0;
        for (const auto& e : p.entries)
            if (!e.classified && !odd++) f.note("resource " + std::to_string(e.id) + " " + e.note);
        if (odd) f.bad("PAK_RESOURCE", str(odd) + " of " + str(p.entries.size()));
        f.note("resources " + str(p.entries.size()));
    } else if (t == "swf") {
        const auto v = web::read_swf(d.data(), d.size());
        if (!v.ok || !v.tags_complete) f.bad("READ", v.error);
    } else if (t == "v8") {
        const auto v = web::read_v8_snapshot(d.data(), d.size());
        if (!v.ok || !v.checksum_ok) f.bad("READ", v.error);
    } else if (t == "icu") {
        const auto v = web::read_icu_common(d.data(), d.size());
        if (!v.ok) return f.bad("READ", v.error);
        size_t lost = 0;
        for (size_t i = 0; i < v.entries.size(); ++i)
            if (v.entries[i].name.ends_with(".res") && !web::icu_bundle_text(v, d.data(), d.size(), i).ok) ++lost;
        if (lost) f.bad("ICU_BUNDLE", str(lost) + " of " + str(v.entries.size()));
    } else if (t == "ttf") {
        const auto v = castlemist::format::font::read_sfnt(d.data(), d.size());
        if (!v.ok) f.bad("READ", v.error);
        else f.note(v.full_name);
    }
}
void read_glyphs(Findings& f, const Bytes& d) {
    namespace fo = castlemist::format::font;
    const fo::GlyphFile g = fo::read_glyph_file(d.data(), d.size());
    if (!g.ok) return f.note("not a glyph file: " + g.error);
    size_t lost = 0;
    for (const auto& x : g.glyphs) {
        Bytes px(size_t(x.width) * x.height);
        if (!x.blank && !fo::decode_glyph(d.data(), d.size(), x, px.data(), px.size())) ++lost;
    }
    if (lost) f.bad("GLYPH", str(lost) + " of " + str(g.glyphs.size()));
    f.note("glyphs " + str(g.glyphs.size()));
}

/// The app's own opening of an entry, and what must hold of it whatever the type.
void check_extracted(Findings& f, const ExtractedEntry& e, const std::string& c) {
    switch (e.kind) {
    case PreviewKind::None: f.bad("NO_PREVIEW"); break;
    case PreviewKind::Image:
        if (e.pimg_paged) {
            size_t lost = 0;
            for (const auto& p : e.pimg_paged->pages) lost += p.file_id && !p.size;
            f.note("paged " + str(e.pimg_paged->textured) + " pages");
            if (lost) f.bad("PAGE_ABSENT", str(lost));
        }
        if (c == "dds") {  // the preview keeps the file's own data (a cube's six faces, mips)
            Bytes px;
            uint32_t w = 0, h = 0;
            // Block formats (all of them reflection cubes) go to the screen as they are.
            const auto head = castlemist::dds::parse_dds(e.decompressed.data(), e.decompressed.size());
            if (head && e.preview_format_label.starts_with("DDS BC")) {
                if (e.preview_pixels.size() < size_t(head->sys_mem_pitch) * ((head->height + 3) / 4)) f.bad("PIXELS", "short");
            } else if (!castlemist::dds::decode_rgba8(e.decompressed.data(), e.decompressed.size(), w, h, px)) f.bad("DDS_DECODE", e.preview_format_label);
            else if (w != e.preview_width || h != e.preview_height) f.bad("SIZE", dims(w, h));
            else check_pixels(f, w, h, px, e.decompressed.size() / 6);
        } else if (e.pimg_pages_deferred) {  // too large for one picture: the viewer loads its pages
            f.note("pages on demand");
        } else if (e.preview_dxgi_format == 28)  // RGBA8
            check_pixels(f, e.preview_width, e.preview_height, e.preview_pixels, e.decompressed.size());
        else if (!e.preview_width || !e.preview_height || e.preview_pixels.empty())
            f.bad("SIZE", dims(e.preview_width, e.preview_height));
        f.note(e.preview_format_label + " " + dims(e.preview_width, e.preview_height));
        break;
    case PreviewKind::Model:
        if (e.model) check_model(f, *e.model);
        else f.bad("NO_MODEL");
        break;
    case PreviewKind::Text:
    case PreviewKind::Strs:
        if (e.text_preview.empty()) f.bad("NO_TEXT");
        break;
    case PreviewKind::Audio:
        if (e.audio_clips.empty()) f.bad("NO_SOUND");
        break;
    case PreviewKind::Content: f.note("objects " + str(e.content_objects.size()) + " assets " + str(e.content_asset_ids.size())); break;
    case PreviewKind::Video:
        f.note(e.video.codec + " " + dims(e.video.width, e.video.height) + " frames " + str(e.video.frames));
        if (!e.video.width || !e.video.height || !e.video.frames || !(e.video.seconds > 0)) f.bad("VIDEO");
        break;
    case PreviewKind::StarField:
        if (!e.star_field.field.ok()) f.bad("STAR", e.star_field.field.error);
        if (e.star_field.atlas_rgba.empty()) f.bad("STAR_ATLAS", e.star_field.atlas_status);
        break;
    default: break;
    }
    if (c != "hvkC") return;
    if (!e.collision) return f.bad("COLLISION", std::string(e.text_preview.begin(), e.text_preview.end()));
    if (e.collision->data.bad_references) f.bad("COLLISION_REFERENCE", str(e.collision->data.bad_references));
    size_t dropped = 0;
    for (const auto& p : e.collision->data.parts) dropped += p.dropped_triangles;
    if (dropped) f.bad("COLLISION_DROPPED", str(dropped));
}

bool one_of(const std::string& s, std::initializer_list<const char*> list) {
    return std::any_of(list.begin(), list.end(), [&](const char* k) { return s == k; });
}

void read_entry(Findings& f, Env& env, uint32_t base) {
    std::snprintf(g_type, sizeof g_type, "?");
    if (!base || base > env.dat.mft_data_list.size()) return f.bad("NO_ENTRY");
    const MftData e = env.dat.mft_data_list[base - 1];
    const castlemist::db::EntryInfo ie = castlemist::db::lookup(base);
    const std::string c = ie.type == "packfile" ? ie.container : ie.type;
    std::snprintf(g_type, sizeof g_type, "%s", c.c_str());
    const Bytes d = castlemist::cmp::decode_entry(read_entry_bytes(env.dat.file_info.file_path, e), e.compression_flag != 0);
    if (ie.found && ie.error.empty() && static_cast<size_t>(ie.size_final) != d.size()) f.bad("INDEX_SIZE", str(size_t(ie.size_final)) + " vs " + str(d.size()));
    const castlemist::db::Sniff s = castlemist::db::sniff_payload(d);
    if (s.type != ie.type || s.container != ie.container) f.bad("INDEX_TYPE", s.type + "/" + s.container);
    // The two big types: the reader itself for all, the app's whole path for a few of them.
    if (ie.type == "texture") {
        read_atex(f, d);
        if (base % 16) return;
    }
    if (c == "MODL") {
        read_modl(f, env, base, d);
        if (base % 32 || env.lodsOnly) return;
    }
    if (one_of(c, {"ASND", "asnd"})) read_asnd(f, d);
    if (c == "ABNK") read_abnk(f, d);
    if (c == "AMSP") read_amsp(f, d, env);
    if (c == "AMAT") return read_amat(f, d, env);   // these the app shows in viewers of their own
    if (c == "strs") return read_strs(f, d);
    if (c == "CINP") read_cinp(f, d);
    if (c == "mapc") read_map(f, env, base);
    if (one_of(c, {"mp3", "ogg"})) check_sound(f, d.data(), d.size(), 0, "file");
    if (c == "binary") return read_glyphs(f, d);
    if (one_of(c, {"pak", "swf", "v8", "icu", "ttf"})) return read_web(f, c, d);
    if (one_of(c, {"empty", "exe", "dll", "eot", "woff"})) return;
    read_small(f, c, d, env);
    if (one_of(c, {"prlt", "bone", "emoc", "mMet", "cmaC", "AFNT"})) return;
    check_extracted(f, extract_entry_indexed(env.dat.file_info.file_path, e, base - 1), c);
}

// ---------------------------------------------------------------- exports
void say_glb(Findings& f, const castlemist::sweep::GlbReport& r, const std::string& name) {
    for (const std::string& s : r.faults) f.bad("GLB_" + s.substr(0, s.find(':')), name + s.substr(s.find(':') + 1));
    f.note(name + " meshes " + str(r.meshes) + " tris " + str(r.triangles) + " images " + str(r.images) + " joints " + str(r.joints) +
           " clips " + str(r.animations) + " size " + dims(r.hi[0] - r.lo[0], r.hi[1] - r.lo[1]) + "x" + num(r.hi[2] - r.lo[2]));
}
void export_textures(Findings& f, const std::vector<castlemist::exportgltf::TextureIssue>& issues) {
    for (const auto& t : issues)
        if (t.reason == ex::MissingTextureReason::NoSource) f.note("no " + t.role + " texture named");
        else f.bad(t.reason == ex::MissingTextureReason::NotInDat ? "TEXTURE_ABSENT" : "EXPORT_TEXTURE", str(t.fileId) + " " + t.role);
}
Bytes file_bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}
void export_model(Findings& f, Env& env, uint32_t base) {
    std::snprintf(g_type, sizeof g_type, "glb");
    const std::vector<uint32_t> ids = get_by_file_id(env.dat, base);
    if (ids.empty()) return f.bad("NO_FILE_ID");
    ModelLoadOptions o;
    o.blendShapes = true;
    o.clothMeshes = true;
    const auto m = load_model_by_fileid(env.dat, ids[0], o);
    if (!m) return f.bad("NO_MODEL");
    castlemist::exportgltf::GltfExportOptions go;
    Bytes glb;
    go.glbBytes = &glb;
    go.unmirror = true;
    const auto res = castlemist::exportgltf::export_model_gltf(*m, (fs::path(env.tmp) / "sweep.glb").string(), go);
    if (!res.ok) {
        if (m->meshes.empty()) f.note("no meshes: " + res.error);
        else f.bad("EXPORT", res.error);
        return;
    }
    const castlemist::sweep::GlbReport r = castlemist::sweep::check_glb(glb);
    say_glb(f, r, "model");
    export_textures(f, res.missingTextures);
    // Against what the viewer draws: triangles, vertices, clips and the box.
    size_t tris = 0, verts = 0, clips = 0;
    float lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (const ModelMeshCPU& s : m->meshes) {
        if (s.materialIndex >= m->materials.size()) continue;   // an editor helper: left out on purpose (mesh_export.cpp)
        tris += s.indices.size() / 3, verts += s.vertices.size();
        for (const GVertex& v : s.vertices)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], (&v.px)[k]), hi[k] = std::max(hi[k], (&v.px)[k]);
    }
    for (size_t i = 0; i < m->animClips.size(); ++i) clips += castlemist::exportgltf::clip_emits_animation(*m, i);
    if (r.triangles != tris || r.vertices != verts)
        f.bad("EXPORT_COUNT", "viewer " + str(tris) + "/" + str(verts) + " file " + str(r.triangles) + "/" + str(r.vertices));
    if (r.animations != clips) f.bad("EXPORT_CLIPS", str(clips) + " vs " + str(r.animations));
    if (!verts) return;
    std::array<float, 3> a{hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}, b{r.hi[0] - r.lo[0], r.hi[1] - r.lo[1], r.hi[2] - r.lo[2]};
    std::sort(a.begin(), a.end()), std::sort(b.begin(), b.end());
    for (size_t k = 0; k < 3; ++k)
        if (std::fabs(a[k] - b[k]) > 1e-3f * std::max(1.0f, a[2])) f.bad("EXPORT_BOX", num(a[2]) + " vs " + num(b[2]));
}
/// The files of a VRChat folder, name -> bytes.
std::map<std::string, Bytes> vrchat_files(const ModelPreview& m, const fs::path& dir) {
    namespace eg = castlemist::exportgltf;   // names of pictures can go past MAX_PATH, where remove_all never ends
    std::error_code ec;
    eg::remove_tree(dir, ec);
    eg::VrchatFolderOptions vo;
    vo.gltf.unmirror = true;
    const auto r = castlemist::exportgltf::write_vrchat_folder(m, dir.string(), "model", 1, vo);
    std::map<std::string, Bytes> files;
    const size_t root = eg::long_path(dir, true).generic_u8string().size() + 1;
    if (r.ok)
        eg::walk_files(dir, ec, [&](const fs::path& p, uint64_t) {
            const std::u8string name = p.generic_u8string();
            files[std::string(name.begin() + root, name.end())] = file_bytes(p);
        });
    eg::remove_tree(dir, ec);
    return files;
}
/// Exports the model as it is and without its far copies. Without any to leave out the two are
/// the same bytes. Else the far copies are gone, each other mesh is the same (shape, material,
/// pictures), and no material or picture is left that only they used.
void compare_cut(Findings& f, Env& env, uint32_t base) {
    namespace eg = castlemist::exportgltf;
    std::snprintf(g_type, sizeof g_type, "cut");
    const std::vector<uint32_t> ids = get_by_file_id(env.dat, base);
    if (ids.empty()) return f.bad("NO_FILE_ID");
    ModelLoadOptions o;
    o.blendShapes = o.clothMeshes = true;
    o.wantGame = o.decodeTextures = o.resolveAnimImports = o.bakeSurfaces = false;
    auto whole = load_model_by_fileid(env.dat, ids[0], o);
    if (!whole) return f.bad("NO_MODEL");
    size_t plain = 0, copies = 0, cloth = 0;
    for (const ModelMeshCPU& m : whole->meshes) {
        if (m.indices.size() < 3) continue;
        ++(ex::is_cloth_mesh(m) ? cloth : ex::mesh_is_lod_proxy(m) ? copies : plain);
    }
    auto tried = std::make_shared<ModelPreview>(*whole);
    const bool cuts = eg::leave_out_far_copies(*tried).meshes > 0;
    if (cuts) {   // the few with something to leave out: with their shaders and pictures
        o.wantGame = o.decodeTextures = o.bakeSurfaces = true;
        whole = load_model_by_fileid(env.dat, ids[0], o);
        if (!whole) return f.bad("NO_MODEL");
        tried = std::make_shared<ModelPreview>(*whole);
    } else {   // one pixel stands for each picture: thousands of times faster
        for (ModelTextureCPU& t : whole->textures) {
            t.width = t.height = 1;
            t.rgba = {uint8_t(t.fileId), uint8_t(t.fileId >> 8), uint8_t(t.fileId >> 16), uint8_t(t.fileId >> 24)};
        }
        *tried = *whole;
    }
    const eg::FarCopiesOut out = eg::leave_out_far_copies(*tried);
    f.note("plain " + str(plain) + " far " + str(copies) + " cloth " + str(cloth) + " out " + str(out.meshes) + " materials " + str(out.materials) +
           " textures " + str(out.textures));
    auto glb = [&](const ModelPreview& m) {
        eg::GltfExportOptions go;
        Bytes bytes;
        go.glbBytes = &bytes;
        go.unmirror = true;
        const auto r = eg::export_model_gltf(m, (fs::path(env.tmp) / "sweep.glb").string(), go);
        if (!r.ok) bytes.clear();
        return bytes;
    };
    const Bytes a = glb(*whole), b = glb(*tried);
    if (a.empty() != b.empty()) return f.bad("CUT_FAILED");
    const fs::path dir = fs::path(env.tmp) / "folder";
    if (!cuts) {
        if (a != b) f.bad("CUT_BYTES");
        if (base % 50 == 0 && !a.empty() && vrchat_files(*whole, dir) != vrchat_files(*tried, dir)) f.bad("CUT_FOLDER");
        return;
    }
    castlemist::sweep::compare_glb_parts(a, b, out.meshes, [&](const std::string& code, const std::string& s) { f.bad("CUT_" + code, s); });
    if (castlemist::sweep::check_glb(b).faults.size() > castlemist::sweep::check_glb(a).faults.size()) f.bad("GLB_FAULT");
    // The folder: materials.json lists the .glb's materials, in its order, and its pictures are there.
    const auto files = vrchat_files(*tried, dir);
    const auto was = vrchat_files(*whole, dir);
    for (const std::string& s : castlemist::sweep::compare_folders(was, files)) f.bad("CUT_FOLDER", s);
}
void check_folder(Findings& f, const fs::path& dir) {
    size_t n = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (e.path().extension() == ".glb") ++n, say_glb(f, castlemist::sweep::check_glb(file_bytes(e.path())), e.path().filename().string());
    if (!n) f.bad("NO_GLB");
}
/// The content packs: what the content map and the NPC catalogue are built from.
void content_packs(Env& env, std::vector<MftData>& entries, std::vector<uint32_t>& ids) {
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        entries.push_back(env.dat.mft_data_list[b - 1]);
        const std::vector<uint32_t> i = get_by_file_id(env.dat, b);
        ids.push_back(i.empty() ? 0 : *std::min_element(i.begin(), i.end()));
    }
}
void ensure_content_map(Env& env) {
    namespace cm = castlemist::cmap;
    if (cm::built()) return;
    const std::string rev = castlemist::db::bound_archive();
    if (cm::load(fs::path(env.cmap).wstring(), rev)) return;
    std::vector<MftData> entries;
    std::vector<uint32_t> ids;
    content_packs(env, entries, ids);
    cm::build(env.dat.file_info.file_path, entries, ids, nullptr);
    cm::set_revision(rev);
    cm::save(fs::path(env.cmap).wstring());
}
const castlemist::npc::Catalogue& npcs(Env& env) {
    static std::optional<castlemist::npc::Catalogue> cat;
    if (cat) return *cat;
    ensure_content_map(env);
    const fs::path cache = env.cmap + ".npc.json";
    if ((cat = castlemist::npc::load(cache))) return *cat;
    std::vector<MftData> entries;
    std::vector<uint32_t> ids;
    content_packs(env, entries, ids);
    cat = castlemist::npc::build_catalogue(env.dat.file_info.file_path, entries, ids,
        castlemist::npc::catalogue_containers([&, by_base = castlemist::db::load_containers()](uint32_t id) -> std::optional<std::string> {
            const uint32_t b = get_by_base_id(env.dat, id);
            return b ? by_base.find(b) : std::string();
        }), nullptr);
    castlemist::npc::save(*cat, cache);
    return *cat;
}
const castlemist::armor::Catalogue& armor(Env& env) {
    static std::optional<castlemist::armor::Catalogue> cat;
    if (!cat) {
        ensure_content_map(env);
        cat = castlemist::armor::group(castlemist::armor::inputs_from_content_map());
    }
    return *cat;
}
void export_npc(Findings& f, Env& env, uint32_t id) {
    std::snprintf(g_type, sizeof g_type, "npc");
    const castlemist::npc::NpcRecord* n = npcs(env).find(id);
    if (!n) return f.bad("NO_NPC");
    const auto r = castlemist::npc::export_npc(env.dat, *n, env.tmp);
    for (const std::string& s : r.notes) f.note(s);
    export_textures(f, r.missingTextures);
    if (!r.ok) f.bad("EXPORT");
    else check_folder(f, env.tmp);
}
/// @p id: set * 100 + race (0-4) * 10 + gender (0-1). The look and body type follow from the
/// set, so the list also covers faces, hair, beards, patterns and body types: whole characters.
void export_armor(Findings& f, Env& env, uint32_t id) {
    namespace ar = castlemist::armor;
    std::snprintf(g_type, sizeof g_type, "armor");
    const auto& sets = armor(env).sets;
    if (id / 100 >= sets.size()) return f.bad("NO_SET");
    const ar::ArmorSet& s = sets[id / 100];
    static const auto comp = castlemist::ripper::load_composite(env.dat);
    if (!comp) return f.bad("NO_COMPOSITE");
    const char* const races[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    ar::SetRequest q;
    q.race = races[id / 10 % 5];
    q.gender = id % 2 ? "Female" : "Male";
    ar::SetAssembly as = ar::set_assembly(s, q, &*comp);
    f.note(s.key + " " + q.race + " " + q.gender);
    if (as.manifest.pieces.empty()) return f.note("not made for this body");
    const uint32_t k = id / 100;
    as.options.face = int(k % 7), as.options.hair = int(k % 11), as.options.pattern = int(k % 5) - 1;
    as.options.ears = int(k % 3), as.options.beard = q.gender == "Male" ? int(k % 4) - 1 : -1;
    as.options.physique = int(k % 6) - 1;
    const auto rep = ar::export_set_glb(as, env.dat.file_info.file_path, (fs::path(env.tmp) / "set.glb").string());
    for (const auto& w : rep.warnings) f.note(w);
    export_textures(f, rep.missingTextures);
    if (!rep.ok) return f.bad("EXPORT", rep.error);
    check_folder(f, env.tmp);
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> a;
    for (int i = 1; i + 1 < argc; i += 2) a[argv[i]] = argv[i + 1];
    for (const char* k : {"--mode", "--dat", "--index", "--template", "--out"})
        if (!a.count(k)) {
            std::fprintf(stderr, "gw2sweep: %s is missing (see the top of gw2sweep.cpp)\n", k);
            return 2;
        }
    const std::string mode = a["--mode"];
    std::string err;
    Env env;
    try {
        if (!castlemist::tpl::load_from_file(a["--template"], err)) throw std::runtime_error("template: " + err);
        env.tpl = castlemist::tpl::get();
        load_dat_file(env.dat, a["--dat"]);
        castlemist::db::bind_archive(castlemist::db::archive_identity_of(env.dat).to_string());
        if (!castlemist::db::open(fs::path(a["--index"]).wstring(), err)) throw std::runtime_error("index: " + err);
        if (!castlemist::db::usable_for_archive(&err)) throw std::runtime_error("index: " + err);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "gw2sweep: %s\n", e.what());
        return 2;
    }
    env.cmap = a["--cmap"], env.tmp = a["--tmp"], env.lodsOnly = a["--lods"] == "1";
    g_out = std::fopen(a["--out"].c_str(), "ab");
    if (!g_out) return 2;
    if (mode == "list-npc") {
        for (const auto& n : npcs(env).npcs) std::fprintf(g_out, "%u\t%u\t%s\n", n.id, n.model, str(n.looks.size()).c_str());
        std::fclose(g_out);
        return 0;
    }
    if (mode == "list-armor") {
        const auto& s = armor(env).sets;
        for (size_t i = 0; i < s.size(); ++i) std::fprintf(g_out, "%s\t%d\t%s\n", str(i).c_str(), s[i].land_pieces(), s[i].key.c_str());
        std::fclose(g_out);
        return 0;
    }

    const int64_t limit = std::atoll(a.count("--limit") ? a["--limit"].c_str() : "30") * 1000;
    const size_t limitMb = size_t(std::atoll(a.count("--limit-mb") ? a["--limit-mb"].c_str() : "6000"));
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(on_crash);
    std::set_terminate([] { die("CRASH", "std::terminate"); });
    // As the app does: a script's sounds are not all opened with it.
    ex::set_sound_script_viewer(true);
    const ex::LightSoundScripts lightScripts;
    ex::set_animation_entries_light(true);
    std::thread watch([&] {
        while (!g_done) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            const size_t mb = private_mb();
            if (mb > g_peak) g_peak = mb;
            const int64_t started = g_started;
            if (!started) continue;
            if (mb > limitMb) die("MEMORY", "over the limit");
            if (now_ms() - started > limit) die("HANG", "over the time limit");
        }
    });
    auto clean = [&] {
        std::error_code ec;
        if (!env.tmp.empty()) castlemist::exportgltf::remove_tree(env.tmp, ec);
    };
    std::ifstream ids(a["--ids"]);
    for (uint32_t id; ids >> id;) {
        Findings f;
        g_id = id;
        const size_t before = private_mb();
        g_peak = before;
        clean();
        if (!env.tmp.empty()) fs::create_directories(env.tmp);
        g_started = now_ms();
        try {
            if (mode == "glb") export_model(f, env, id);
            else if (mode == "cut") compare_cut(f, env, id);
            else if (mode == "npc") export_npc(f, env, id);
            else if (mode == "armor") export_armor(f, env, id);
            else read_entry(f, env, id);
        } catch (const std::bad_alloc&) {
            f.bad("BAD_ALLOC");
        } catch (const std::exception& e) {
            f.bad("THROW", e.what());
        }
        const long long ms = now_ms() - g_started;
        g_started = 0;
        std::string codes;
        for (const std::string& c : f.codes) codes += (codes.empty() ? "" : ",") + c;
        const size_t peak = g_peak.load();
        std::fprintf(g_out, "%u\t%s\t%s\t%lld\t%s\t%s%s\n", id, g_type, codes.empty() ? "ok" : codes.c_str(), ms,
                     str(peak > before ? peak - before : 0).c_str(), (f.faults + f.detail).c_str(), f.lods.empty() ? "" : ("\t" + f.lods).c_str());
        std::fflush(g_out);
    }
    g_done = true;
    watch.join();
    std::fclose(g_out);
    clean();
    return 0;
}
