/// @file
/// @brief Skybox export: dat stage (load_sky_inputs) and pure writing stage
///        (write_skybox, sky.json). Sky maths: docs/research/gw2-sky.md.

#include "castlemist/exportgltf/sky_export.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/dds.h"
#include "castlemist/exportgltf/vrchat_export.h"   // safe_file_name
#include "castlemist/core/write_atomic.h"
#include "internal.h"     // encode_png_pixels
#include "long_path.h"
#include "owned_dir.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <unordered_set>
#include <cwctype>
#include <functional>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // CompareStringOrdinal
#endif

namespace castlemist::exportgltf::sky {

using castlemist::model::Extractor;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

/// gw2-sky.md §6: stored cube order E, W, N, S, B, T -> Unity face, written
/// as stored (no rotation, no flip).
constexpr Face kCubeFace[6] = {Face::PX, Face::NX, Face::PZ, Face::NZ, Face::NY, Face::PY};
constexpr const char* kCubeName[6] = {"E", "W", "N", "S", "B", "T"};
constexpr Face kFaces[6] = {Face::PX, Face::NX, Face::PY, Face::NY, Face::PZ, Face::NZ};

bool has_content(const Extractor::MapSkyMode& m) { return m.hasPanorama() || m.hasCube(); }

bool any_cube(const Extractor::MapSkyMode& m) {
    return std::any_of(std::begin(m.cube), std::end(m.cube), [](uint32_t f) { return f != 0; });
}

bool same_card_attr(const Extractor::MapSkyCardAttr& a, const Extractor::MapSkyCardAttr& b) {
    return a.texture == b.texture && a.azimuth == b.azimuth && a.latitude == b.latitude &&
           a.density == b.density && a.hazeDensity == b.hazeDensity && a.minHaze == b.minHaze &&
           a.lightIntensity == b.lightIntensity && a.brightness == b.brightness &&
           std::equal(std::begin(a.scale), std::end(a.scale), std::begin(b.scale)) &&
           std::equal(std::begin(a.textureUV), std::end(a.textureUV), std::begin(b.textureUV));
}

/// gw2-sky.md §3: modes 0/2 use the day attribute set (sky params, stars,
/// cards), 1/3 the night set. Two modes from different sets bake alike only
/// when the day and night values the bake reads agree.
bool same_attribute_set(const Extractor::MapSky& s, size_t i, size_t j) {
    if (i % 2 == j % 2) return true;
    const Extractor::MapSkyParams& p = s.params;
    if (p.dayBrightness != p.nightBrightness || p.dayStarDensity != p.nightStarDensity ||
        p.dayHazeBottom != p.nightHazeBottom || p.dayHazeFalloff != p.nightHazeFalloff ||
        p.dayHazeDensity != p.nightHazeDensity || p.dayLightIntensity != p.nightLightIntensity)
        return false;
    return std::all_of(s.cards.begin(), s.cards.end(),
                       [](const Extractor::MapSkyCard& c) { return same_card_attr(c.day, c.night); });
}

/// Mode @p j repeats mode @p i: same textures and the same attribute set.
bool same_mode(const Extractor::MapSky& s, size_t i, size_t j) {
    const Extractor::MapSkyMode &a = s.modes[i], &b = s.modes[j];
    return a.ne == b.ne && a.sw == b.sw && a.top == b.top &&
           std::equal(std::begin(a.cube), std::end(a.cube), std::begin(b.cube)) && same_attribute_set(s, i, j);
}

} // namespace

bool same_sky_mode(const Extractor::MapSky& s, size_t i, size_t j) {
    return i < s.modes.size() && j < s.modes.size() && same_mode(s, i, j);
}

namespace {

json id_or_null(uint32_t id) { return id ? json(id) : json(nullptr); }

json mode_sources(const Extractor::MapSky& s, const Extractor::MapSkyMode& m) {
    json cube = nullptr;
    if (any_cube(m)) {
        cube = json::object();
        for (int k = 0; k < 6; ++k) cube[kCubeName[k]] = id_or_null(m.cube[k]);
    }
    json clouds = json::array();
    for (const auto& l : s.clouds)
        if (l.texture) clouds.push_back(l.texture);
    // Stars and cards are listed as the bake used them (baked_sources).
    return json{{"ne", id_or_null(m.ne)},   {"sw", id_or_null(m.sw)}, {"top", id_or_null(m.top)},
                {"cube", cube},             {"stars", nullptr},       {"clouds", clouds},
                {"cards", json::array()}};
}

/// The star file / atlas and card textures a bake actually used.
void baked_sources(const BakeResult& b, json& sources) {
    if (b.starFile) sources["stars"] = json{{"file", b.starFile}, {"atlas", b.starAtlas}};
    sources["cards"] = b.cardTextures;
}

/// Decompressed bytes of the entry @p fileId names; empty if it has none.
std::vector<uint8_t> file_bytes(Gw2Dat& dat, uint32_t fileId) {
    const uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base > dat.mft_data_list.size()) return {};
    const MftData& e = dat.mft_data_list[base - 1];
    return read_entry(dat.file_info.file_path, e);
}

json sun_json(const Extractor::MapEnvLight& l) {
    float u[3];
    gw2_to_unity(l.sunDir, u);
    return json{{"direction", {u[0], u[1], u[2]}},
                {"color", {l.sunColor[0], l.sunColor[1], l.sunColor[2]}},
                {"intensity", l.sunIntensity}};
}

json unity_slots() {
    json j = json::object();
    for (Face f : kFaces) j[face_file(f)] = face_unity_slot(f);
    return j;
}

void push_unique(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

bool image_ok(const Image& img) {
    return img.width > 0 && img.height > 0 &&
           img.rgba.size() >= static_cast<size_t>(img.width) * img.height * 4;
}

} // namespace

std::string mode_name(const Extractor::MapSky& s, size_t index) {
    // gw2-sky.md §3: the sky's flag says which two of the four picture sets the map shows.
    if (index == s.setFor(false)) return "day";
    if (index == s.setFor(true)) return "night";
    return "mode" + std::to_string(index);
}

namespace {

std::string fmt3(const float* v, int n) {
    std::string s = "(";
    char b[32];
    for (int i = 0; i < n; ++i) {
        std::snprintf(b, sizeof b, "%s%.4g", i ? ", " : "", v[i]);
        s += b;
    }
    return s + ")";
}

std::string pct(double x) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f%%", x * 100);
    return b;
}

std::string block_name(int zone) { return zone < 0 ? "dataGlobal" : "dataLocalArray[" + std::to_string(zone) + "]"; }

} // namespace

/// The approximate sky of modes @p i and @p j reads the same haze, light and
/// cloud attribute values (day/night slots differ only by mode parity).
bool same_approx_slots(const SkyInputs& in, size_t i, size_t j) {
    if (i % 2 == j % 2) return true;
    const ApproxInputs a = approx_inputs(in, i), b = approx_inputs(in, j);
    auto eq = [](const float* x, const float* y, int n) { return std::equal(x, x + n, y); };
    if (a.haveFog != b.haveFog || a.haveSun != b.haveSun || !eq(a.fogFar, b.fogFar, 4) ||
        !eq(a.sunColor, b.sunColor, 3) || !eq(a.sunDir, b.sunDir, 3) || !eq(&a.sh[0][0], &b.sh[0][0], 12))
        return false;
    for (const auto& L : in.sky.clouds) {
        if (L.attributes.size() < 2) continue;
        const auto &x = L.attributes[0], &y = L.attributes[1];
        if (x.brightness != y.brightness || x.density != y.density || x.haze != y.haze ||
            x.lightIntensity != y.lightIntensity)
            return false;
    }
    return true;
}

EnvBlockChoice choose_env_block(const Extractor::MapSky& s) {
    EnvBlockChoice c;
    const double w = static_cast<double>(s.mapRect[2]) - s.mapRect[0], h = static_cast<double>(s.mapRect[3]) - s.mapRect[1];
    const double area = w > 0 && h > 0 ? w * h : 0;
    if (s.zones.empty() || area <= 0) {
        c.note = s.zones.empty() ? "dataGlobal: the map has no per-zone env blocks"
                                 : "dataGlobal: no parm.rect to weigh the zones against";
        return c;
    }
    double zonesArea = 0;
    int best = -1;
    for (size_t i = 0; i < s.zones.size(); ++i) {
        zonesArea += s.zones[i].area;
        if (best < 0 || s.zones[i].area > s.zones[static_cast<size_t>(best)].area) best = static_cast<int>(i);
    }
    const double globalCover = std::max(0.0, area - zonesArea);
    const double bestCover = s.zones[static_cast<size_t>(best)].area;
    if (bestCover > globalCover) c.zone = best;
    c.note = block_name(c.zone) + ": the block covering most of parm.rect by shape area (dataGlobal " +
             pct(globalCover / area) + ", largest zone " + block_name(best) + " " + pct(bestCover / area) +
             "); the game blends the blocks by camera position, so this is one static stand-in "
             "(UNPROVEN as what a given camera sees)";
    return c;
}

void approx_haze(ApproxInputs& a, const Extractor::MapHaze& haze) {
    a.haveFog = true;
    for (int k = 0; k < 4; ++k) a.fogFar[k] = haze.farColor[k];
    a.haveFogDist = true;
    a.fogNearW = haze.nearColor[3];
    a.fogDist[0] = haze.distRange[0];
    a.fogDist[1] = haze.distRange[1];
}

void approx_light(ApproxInputs& a, const Extractor::MapEnvLight& light) {
    a.haveSun = true;
    // The sky's sun colour is the first light's colour times its intensity (docs/research/gw2-day-night.md).
    // parseMapEnv already gives R, G, B (the file's B, G, R reordered at the source).
    const float strength = std::max(0.0f, light.sunIntensity);
    float len = std::sqrt(light.sunDir[0] * light.sunDir[0] + light.sunDir[1] * light.sunDir[1] +
                          light.sunDir[2] * light.sunDir[2]);
    if (!(len > 0)) len = 1;
    const float amb = std::clamp(light.fillIntensity * 0.30f, 0.12f, 0.55f);
    for (int k = 0; k < 3; ++k) {
        a.sunColor[k] = light.sunColor[k] * strength;
        a.sunDir[k] = light.sunDir[k] / len;
        a.sh[k][3] = light.fillColor[k] * amb;
    }
}

ApproxInputs approx_inputs(const SkyInputs& in, size_t mode) {
    const Extractor::MapSky& s = in.sky;
    ApproxInputs a;
    const size_t slot = mode % 2;   // gw2-sky.md §3: modes 0/2 day (t = 1), 1/3 night (t = 0)
    const char* slotName = slot ? "night" : "day";

    // FogColorFar: haze[slot].farColor of the chosen block (dataGlobal's when
    // the zone has none of its own, as 0x140c60340 falls back to the parent).
    const EnvBlockChoice block = choose_env_block(s);
    a.labels.push_back({"env block", InputSource::Guess, block_name(block.zone), block.note});
    const Extractor::MapHaze* haze = nullptr;
    int hazeBlock = -1;
    if (block.zone >= 0 && s.zones[static_cast<size_t>(block.zone)].haze.size() > slot) {
        haze = &s.zones[static_cast<size_t>(block.zone)].haze[slot];
        hazeBlock = block.zone;
    } else if (s.haze.size() > slot) {
        haze = &s.haze[slot];
    }
    if (haze) {
        approx_haze(a, *haze);
        a.labels.push_back({"FogColorFar", InputSource::Derived, fmt3(a.fogFar, 4),
                            block_name(hazeBlock) + " haze[" + std::to_string(slot) + "] (" + slotName +
                                ").farColor, bytes B,G,R,A: haze import 0x140c889e0 -> env slot 0x140c619f0 -> "
                                "per-frame pick 0x140c60340 (slot 0 at t = 1, 1 at t = 0) -> fog set 0x140c64960 "
                                "-> GrSetFog 0x140ab2c20, whose stores follow VSCalculateFog's uniform order "
                                "(the upload to the FogColorFar register not traced; addresses in the 2026-09-18 "
                                "research build, gw2-sky.md; in Gw2-64.exe 2026-10-14 the haze import is "
                                "0x140c8f038)"});
    } else {
        a.labels.push_back({"FogColorFar", InputSource::Guess, "none",
                            "no haze in slot " + std::to_string(slot) + "; haze not baked"});
    }

    // Sun colour / direction and SH: dataGlobal lighting[slot] (the same
    // day/night/alternate slots, 0x140c60690). Their path into EnvContext
    // +0x4e4..0x4f8 and the SH globals is not traced.
    const Extractor::MapEnvLight* light =
        s.lighting.size() > slot && s.lighting[slot].present ? &s.lighting[slot] : nullptr;
    if (light) {
        approx_light(a, *light);
        a.labels.push_back({"sunClr.rgb", InputSource::Guess, fmt3(a.sunColor, 3),
                            std::string("dataGlobal lighting[") + std::to_string(slot) +
                                "] first light's colour as parseMapEnv reads it, times its intensity (bytes B, G, R: the lighting import "
                                "puts byte 2 in red, Gw2-64.exe 2026-10-14 0x140c8f60e). The client's "
                                "EnvContext+0x4e4 is this light's colour times its intensity (gw2-day-night.md)"});
        a.labels.push_back({"sunDir", InputSource::Guess, fmt3(a.sunDir, 3),
                            "the same light's direction (the way it travels), as stored"});
        const float shw[3] = {a.sh[0][3], a.sh[1][3], a.sh[2][3]};
        a.labels.push_back({"shRed/shGreen/shBlue", InputSource::Guess, fmt3(shw, 3) + " constant",
                            "fill lights' colour x clamp(0.3 x fill intensity, 0.12, 0.55), castlemist's world-view "
                            "stand-in; the engine's SH globals are not traced"});
    } else {
        a.labels.push_back({"sunClr / sunDir / SH", InputSource::Guess, "none",
                            std::string("no dataGlobal lighting[") + std::to_string(slot) + "]; sun glow not baked"});
    }

    // Camera height for the cloud planes.
    if (in.hasCameraZ) {
        a.cameraZ = in.cameraZ;
        a.labels.push_back({"camera z", InputSource::Guess, fmt3(&a.cameraZ, 1),
                            in.cameraNote.empty() ? "given by the caller" : in.cameraNote});
    } else if (s.hasGroundZ) {
        a.cameraZ = s.groundZ;
        a.labels.push_back({"camera z", InputSource::Guess, fmt3(&a.cameraZ, 1),
                            "the terrain's median height (trn.heightMapArray), a ground-level stand-in camera"});
    } else {
        a.cameraZ = 0;
        a.labels.push_back({"camera z", InputSource::Guess, "0", "no terrain; the map origin"});
    }
    a.labels.push_back({"cardFade, cloudFade", InputSource::Guess, "1",
                        "EnvEnvironment+0xa40 / +0x970 steady values, expected 1 (gw2-sky.md §9.4, §10.3)"});
    a.labels.push_back({"Time", InputSource::Guess, "0", "material cards' Time uniform; 0 = their first frame"});
    a.labels.push_back({"AlphaRef", InputSource::Guess, "0", "material cards' alpha-test reference"});
    if (a.haveFogDist)
        a.labels.push_back({"FogParam0.xy, FogColorNearMinusFar.w", InputSource::Derived,
                            fmt3(a.fogDist, 2) + ", near.w " + fmt3(&a.fogNearW, 1),
                            "the same haze's distRange and nearColor.w: GrSetFog 0x140ab2c20 stores "
                            "(1/(d1-d0), -d0/(d1-d0)) and near - far, which the clouds' VS 1645 reads as "
                            "fz = saturate(viewZ FogParam0.x + FogParam0.y) (store-to-register link not traced; "
                            "address in the 2026-09-18 research build, gw2-sky.md)"});
    return a;
}

SkyInputs load_sky_inputs(Gw2Dat& dat, const std::vector<uint8_t>& mapBytes, const json& tpl,
                          uint32_t mapFileId, bool approx) {
    SkyInputs in;
    in.mapFileId = mapFileId;
    try {
        Extractor ex(mapBytes, tpl);
        in.sky = ex.parseMapSky();
        in.daySun = ex.parseMapEnv();   // auto: the brightest preset
    } catch (const std::exception& e) {
        in.sky = {};
        in.decodeWarnings.push_back(std::string("map ") + std::to_string(mapFileId) +
                                    ": env chunk unreadable (" + e.what() + ")");
        return in;
    }
    load_sky_textures(dat, tpl, in, approx);
    return in;
}

void load_sky_textures(Gw2Dat& dat, const json& tpl, SkyInputs& in, bool approx, bool live) {
    if (!in.sky.present) return;

    // Every distinct fileId the sky names, in a stable order.
    std::vector<uint32_t> ids;
    std::unordered_set<uint32_t> seen;
    auto add = [&](uint32_t id) {
        if (id && seen.insert(id).second) ids.push_back(id);
    };
    for (const auto& m : in.sky.modes) {
        add(m.ne);
        add(m.sw);
        add(m.top);
        for (uint32_t f : m.cube) add(f);
    }
    const auto take = [&](const std::vector<Extractor::MapSkyCloudLayer>& clouds, const std::vector<Extractor::MapSkyCard>& cards) {
        for (const auto& l : clouds) add(l.texture);
        for (const auto& c : cards) {
            add(c.day.texture);
            add(c.night.texture);
            // The approximate sky's flow-fire material card samples these.
            if ((approx && c.materialFile == kFlowFireMaterial) || (live && c.materialFile))
                for (const auto& t : c.materialTextures) add(t.fileId);
            if (live)
                for (const auto* half : {&c.day, &c.night})
                    if (!half->flare.textures.empty()) add(half->flare.textures[0]);
        }
    };
    take(in.sky.clouds, in.sky.cards);
    if (live)   // a view goes from zone to zone; an export shows the map's own
        for (const auto* z : in.sky.shownZones()) take(z->clouds, z->cards);

    for (uint32_t id : ids) {
        ModelTextureCPU t;
        bool ok = false;
        try {
            ok = decode_texture_rgba(dat, id, t);
        } catch (const std::exception&) {
            ok = false;
        }
        Image img{t.width, t.height, std::move(t.rgba)};
        if (!ok) {
            // Some flow-fire card textures are plain DDS files, not ATEX (e.g. 1733853).
            try {
                std::vector<uint8_t> bytes = file_bytes(dat, id);
                uint32_t w = 0, h = 0;
                img = {};
                if (!bytes.empty() && castlemist::dds::decode_rgba8(bytes.data(), bytes.size(), w, h, img.rgba)) {
                    img.width = static_cast<int>(w);
                    img.height = static_cast<int>(h);
                    ok = true;
                }
            } catch (const std::exception&) {
                ok = false;
            }
        }
        if (ok && image_ok(img))
            in.textures.emplace(id, std::move(img));
        else
            in.decodeWarnings.push_back("fileId " + std::to_string(id) + ": not a decodable texture");
    }

    // gw2-sky.md §8.2: starFile is a PF packfile (chunk STAR), not a texture.
    // Its atlas is the chunk's own filename -- the reference the game loads
    // (0x140a763f0) -- and a plain DDS the ATEX decoder does not read.
    if (const uint32_t sf = in.sky.starFile) {
        try {
            std::vector<uint8_t> bytes = file_bytes(dat, sf);
            if (!bytes.empty()) in.stars = Extractor(bytes, tpl).parseStars();
        } catch (const std::exception&) {
            in.stars = {};
        }
        if (!in.stars.present) {
            in.decodeWarnings.push_back("fileId " + std::to_string(sf) + ": not a STAR packfile");
        } else if (!in.stars.error.empty()) {
            in.decodeWarnings.push_back("fileId " + std::to_string(sf) + ": " + in.stars.error);
        } else if (const uint32_t at = in.stars.atlas) {
            Image img;
            try {
                std::vector<uint8_t> bytes = file_bytes(dat, at);
                uint32_t w = 0, h = 0;
                if (castlemist::dds::decode_rgba8(bytes.data(), bytes.size(), w, h, img.rgba)) {
                    img.width = static_cast<int>(w);
                    img.height = static_cast<int>(h);
                } else {
                    ModelTextureCPU t;   // not a plain DDS: try the texture decoder
                    if (decode_texture_rgba(dat, at, t)) img = Image{t.width, t.height, std::move(t.rgba)};
                }
            } catch (const std::exception&) {
                img = {};
            }
            if (image_ok(img))
                in.textures.emplace(at, std::move(img));
            else
                in.decodeWarnings.push_back("fileId " + std::to_string(at) + ": star atlas not decodable");
        }
    }
}

namespace {

/// The ownership marker's "format" and layout version (sky_export.h kSkyOwnerMarker).
constexpr const char* kSkyOwnerFormat = "castlemist-sky-export";
constexpr int kSkyOwnerVersion = 2;
const std::wstring kMarkerW = fs::path(kSkyOwnerMarker).wstring();
/// The per-folder export lock (review R8-2), held from inspection to the last
/// marker write; it lives inside the export folder, so every name or alias of
/// that folder takes the same lock, and it is gone when the export ends.
const std::wstring kLockW = L".castlemist-sky.lock";

/// @p name is one plain folder name: not empty, `.` or `..`, no separator,
/// drive, device name, reserved character or edge dot/space (exactly what
/// safe_file_name leaves unchanged), so `<parentDir>/<name>` stays inside
/// @p parentDir (T09b-F02, T10A-N01).
bool valid_folder_name(const std::string& name, std::string& why) {
    if (name.empty()) why = "is empty";
    else if (name == "." || name == "..") why = "is \".\" or \"..\"";
    else if (safe_file_name(name) != name)
        why = "is not one plain folder name (a path, drive, device name, reserved character, or a leading or "
              "trailing dot or space)";
    else if (const fs::path p(name); p.has_root_path() || std::distance(p.begin(), p.end()) != 1)
        why = "is not one plain folder name";
    else return true;
    return false;
}

/// Case-insensitive name equality, as NTFS compares names (ordinal, upper-cased).
bool same_name(const std::wstring& a, const std::wstring& b) {
#ifdef _WIN32
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
#else
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return true;
#endif
}

/// FNV-1a 64 of @p bytes, 16 hex digits: tells a file the export wrote from
/// one changed since (not a defence against a deliberate forgery).
std::string fnv1a64(const void* data, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

/// One file an export generation wrote, as its marker records it. Every
/// record carries the size and hash of the bytes it stands for, a pending one
/// too (review R8-1): those are known before the file is written, so a later
/// cleanup removes only a file with exactly those bytes, never whatever else
/// may sit at the name when the export stopped before writing it.
struct Artifact {
    std::string path;      ///< relative, '/'-separated
    bool pending = true;   ///< recorded before the write; the file may not exist
    uint64_t size = 0;
    std::string hash;      ///< fnv1a64
};

/// What an export generation created in its folder (the marker's content).
struct Ownership {
    std::vector<Artifact> files;
    /// Relative, '/'-separated: folders this generation created. Recorded for
    /// information only; cleanup never removes a folder (review R8-3).
    std::vector<std::string> dirs;
    bool complete = false;           ///< the export finished
};

/// @p rel as its components; false unless every component is one plain name
/// that safe_file_name keeps (no drive, `..`, separator, device name or
/// reserved character) and none is the marker's name, in any case.
bool split_rel(const std::string& rel, std::vector<std::wstring>& parts) {
    parts.clear();
    if (rel.empty() || rel.size() > 1024) return false;
    for (size_t start = 0;;) {
        const size_t slash = rel.find('/', start);
        const std::string c = rel.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (c.empty() || c == "." || c == ".." || safe_file_name(c) != c || c.find_first_of(":\\") != std::string::npos)
            return false;
        const std::wstring w = fs::path(c).wstring();
        if (!plain_name(w) || same_name(w, kMarkerW) || same_name(w, kLockW)) return false;
        parts.push_back(w);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return parts.size() <= 8;
}

/// The marker's JSON, @p own, checked field by field (S4): any missing field,
/// wrong type, unknown version or unsafe path refuses ownership.
bool parse_marker(const std::string& bytes, Ownership& own, std::string& why) {
    own = Ownership();
    const json j = json::parse(bytes, nullptr, false);
    if (j.is_discarded() || !j.is_object()) { why = "is not a JSON object"; return false; }
    const auto f = j.find("format");
    if (f == j.end() || !f->is_string() || f->get<std::string>() != kSkyOwnerFormat) {
        why = "does not name format \"" + std::string(kSkyOwnerFormat) + "\"";
        return false;
    }
    const auto v = j.find("version");
    if (v == j.end() || !v->is_number_integer()) { why = "has no integer version"; return false; }
    if (v->get<int64_t>() == 1) {
        why = "is version 1 (an older castlemist), which does not list the files it wrote, so none of them can be "
              "told from files added since";
        return false;
    }
    if (v->get<int64_t>() != kSkyOwnerVersion) {
        why = "is version " + v->dump() + ", which this castlemist does not read";
        return false;
    }
    const auto files = j.find("files"), dirs = j.find("dirs");
    if (files == j.end() || !files->is_array() || dirs == j.end() || !dirs->is_array()) {
        why = "has no \"files\" and \"dirs\" lists";
        return false;
    }
    std::vector<std::wstring> parts;
    for (const json& a : *files) {
        Artifact art;
        const auto p = a.is_object() ? a.find("path") : a.end();
        if (p == a.end() || !p->is_string() || !split_rel(p->get<std::string>(), parts)) {
            why = "lists a file that is not a plain relative path inside the folder";
            return false;
        }
        art.path = p->get<std::string>();
        const auto pend = a.find("pending");
        if (pend != a.end() && !pend->is_boolean()) { why = "has a non-boolean \"pending\""; return false; }
        art.pending = pend != a.end() && pend->get<bool>();
        // R8-1: a pending record needs its expected size and hash as much as a written one.
        const auto s = a.find("size"), h = a.find("fnv1a64");
        if (s == a.end() || !s->is_number_unsigned() || h == a.end() || !h->is_string() ||
            h->get<std::string>().size() != 16 ||
            h->get<std::string>().find_first_not_of("0123456789abcdef") != std::string::npos) {
            why = "lists " + art.path + " without its size and hash";
            return false;
        }
        art.size = s->get<uint64_t>();
        art.hash = h->get<std::string>();
        own.files.push_back(std::move(art));
    }
    for (const json& d : *dirs) {
        if (!d.is_string() || !split_rel(d.get<std::string>(), parts)) {
            why = "lists a folder that is not a plain relative path inside the folder";
            return false;
        }
        own.dirs.push_back(d.get<std::string>());
    }
    const auto c = j.find("complete");
    if (c != j.end() && !c->is_boolean()) { why = "has a non-boolean \"complete\""; return false; }
    own.complete = c != j.end() && c->get<bool>();
    if (own.complete)   // a finished export has no write in flight
        for (const Artifact& a : own.files)
            if (a.pending) {
                why = "is marked complete but lists " + a.path + " as still being written";
                return false;
            }
    return true;
}

std::string marker_json(const Ownership& own) {
    json files = json::array();
    for (const Artifact& a : own.files) {
        if (a.pending) files.push_back({{"path", a.path}, {"pending", true}, {"size", a.size}, {"fnv1a64", a.hash}});
        else files.push_back({{"path", a.path}, {"size", a.size}, {"fnv1a64", a.hash}});
    }
    return json{{"format", kSkyOwnerFormat}, {"version", kSkyOwnerVersion}, {"complete", own.complete},
                {"files", files}, {"dirs", own.dirs}}
               .dump(1) +
           "\n";
}

/// The export folder, held open for the whole export (contract K8b, review
/// R4 S1-S3). Ownership is per file: the marker lists every file an export
/// generation wrote, with each file's size and hash (also for a file recorded
/// just before it is written). Replacing a previous export deletes exactly
/// those files, and only while they still hold those bytes; folders are left
/// in place (R8-3), anything else in the folder is left alone, and a name the
/// new export would write that is already taken is not overwritten.
///
/// One export at a time per folder (R8-2): an exclusive lock file inside the
/// folder is taken before it is inspected and held until the last marker
/// write. The first marker is created without replacing anything, and each
/// later write replaces the marker only while it is still the very file (same
/// file id, same bytes) this export validated or last wrote.
///
/// Every operation goes through DirHandle (owned_dir.h): relative to the
/// held folder, never following a link. Parent aliases are supported:
/// parentDir and the folders above it may be links or junctions; they are
/// resolved once when parentDir is opened, and from then on nothing is
/// resolved through them. The output folder itself must not be a link.
class SkyFolder {
public:
    std::string shown;

    /// @p cancel: SkyExportOptions::cancel (R24 M1), or null.
    explicit SkyFolder(const std::atomic<bool>* cancel) : cancel_(cancel) {}

    /// SkyExportOptions::cancel is set.
    bool cancelled() const { return cancel_ && cancel_->load(); }

    /// Open or create `<parentDir>/<name>` and clear a previous export from it.
    bool prepare(const std::string& parentDir, const std::string& name, std::string& error) {
        path_ = fs::path(parentDir) / name;
        shown = path_.string();
        std::error_code ec;
        make_dirs(fs::path(parentDir), ec);   // a missing parentDir is created, as before
        if (ec) { error = "cannot create " + parentDir + ": " + ec.message(); return false; }
        std::string why;
        if (!DirHandle::open(fs::path(parentDir), parent_, why)) { error = why; return false; }
        const std::wstring wname = fs::path(name).wstring();
        ChildInfo ci;
        if (!parent_.stat(wname, ci, why)) { error = why; return false; }
        if (!ci.exists) {
            if (!parent_.child_dir(wname, DirHandle::Make::New, root_, why)) { error = why; return false; }
            if (!root_.lock(kLockW, lock_, why)) { error = why; return false; }
            return save(error);
        }
        if (ci.kind == EntryKind::Link) { error = shown + " is a link or junction, so it is not replaced"; return false; }
        if (ci.kind != EntryKind::Directory) { error = shown + " exists and is not a folder, so it is not replaced"; return false; }
        if (!parent_.child_dir(wname, DirHandle::Make::No, root_, why)) { error = why; return false; }
        // R8-2: nothing is read before this export holds the folder's lock.
        if (!root_.lock(kLockW, lock_, why)) { error = why; return false; }

        std::vector<std::pair<std::wstring, EntryKind>> entries;
        if (!root_.list(entries, why)) { error = why; return false; }
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [](const auto& e) { return same_name(e.first, kLockW); }),
                      entries.end());   // our own lock
        if (entries.empty()) return save(error);

        // S3: the marker entry is found case-insensitively and that exact entry is used from then on.
        std::vector<std::pair<std::wstring, EntryKind>> markers;
        for (const auto& e : entries)
            if (same_name(e.first, kMarkerW)) markers.push_back(e);
        const std::string fresh = " (choose another name, or delete the folder yourself)";
        if (markers.empty()) {
            error = shown + " is not empty and has no " + kSkyOwnerMarker +
                    " marker, so it is not a previous skybox export and is not replaced" + fresh;
            return false;
        }
        if (markers.size() > 1) {
            error = shown + " holds more than one " + kSkyOwnerMarker + " (names differing in case), so it is not replaced" + fresh;
            return false;
        }
        marker_ = markers[0].first;
        const std::string mshown = shown + "/" + fs::path(marker_).string();
        if (markers[0].second != EntryKind::File) {
            error = mshown + " is a folder or a link, not a marker file, so it proves nothing and " + shown +
                    " is not replaced" + fresh;
            return false;
        }
        std::string bytes;
        {
            // R24 M3: a reader that denies read sharing for a moment is waited out.
            WaitBudget budget = op_budget();
            if (!root_.read_file(marker_, bytes, ci, why, &budget)) {
                error = why + "; " + shown + " is not replaced";
                return false;
            }
        }
        if (ci.links != 1) {
            error = mshown + " has other hard links, so it may belong to another folder; " + shown + " is not replaced" + fresh;
            return false;
        }
        Ownership prev;
        if (!parse_marker(bytes, prev, why)) {
            error = mshown + " " + why + "; " + shown + " is not replaced" + fresh;
            return false;
        }
        // From here the marker may be replaced only while it is this file with these bytes.
        have_marker_ = true;
        marker_id_ = ci.id;
        marker_bytes_ = bytes;
        if (!clear(prev, error)) return false;
        // The validated marker entry is kept (never deleted) and rewritten in
        // place; a read-only one (a Perforce-style checkout) is made writable.
        if (!root_.make_writable(marker_, why)) { error = why; return false; }
        return save(error);
    }

    /// Write our file @p rel (never replacing anything): recorded as pending,
    /// with the size and hash of @p data, in the marker first, then published,
    /// then recorded as written (saved by the next save()/commit()). A file
    /// that was published but whose final close failed stays recorded as ours
    /// (R8-5), so a retry replaces it; the call still returns false. @p taken,
    /// when given, is set when the name was already taken by a file that is
    /// not ours (the documented refusal); any other false is a failed write.
    bool write(const std::string& rel, const void* data, size_t size, std::string& why, bool* taken = nullptr) {
        if (taken) *taken = false;
        std::vector<std::wstring> parts;
        if (!split_rel(rel, parts)) { why = rel + " is not a plain relative path"; return false; }
        if (cancelled()) { why = "the export was cancelled"; return false; }   // R24 M1
        const std::wstring last = parts.back();
        parts.pop_back();
        return with_dir(parts, true, [&](const DirHandle& d) {
            ChildInfo ci;
            // R21 M1: a name of the previous export deleted while a scanner
            // still has it open (classic delete) is waited out, not failed.
            WaitBudget pending = op_budget();
            if (!d.stat(last, ci, why, &pending)) return false;
            if (ci.exists) {
                why = shown + "/" + rel + " already exists and is not from a previous export, so it is not replaced";
                if (taken) *taken = true;
                return false;
            }
            own_.files.push_back({rel, true, size, fnv1a64(data, size)});
            if (!save(why)) {
                own_.files.pop_back();
                return false;
            }
            WaitBudget budget = op_budget();
            AtomicWrite w;
            w.budget = &budget;
            const bool ok = d.write_atomic(last, data, size, w, why);
            // R21 M2: a file of the user's that took the name after the check
            // above is the same refusal as one found by it (published stays
            // apart: a close failure after the rename is still ours).
            if (w.taken && taken) *taken = true;
            if (!w.published) {
                own_.files.pop_back();
                std::string ignored;
                save(ignored);
                return false;
            }
            own_.files.back().pending = false;
            return ok;
        }, why);
    }

    /// Save the marker; @p complete marks the export finished, unless the
    /// export was cancelled (R24 M1: then it stays incomplete).
    bool commit(bool complete, std::string& error) {
        own_.complete = complete && !cancelled();
        return save(error);
    }

private:
    fs::path path_;
    DirHandle parent_, root_;
    DirLock lock_;   ///< R8-2: held from inspection until the export ends
    std::wstring marker_ = kMarkerW;
    Ownership own_;
    bool have_marker_ = false;      ///< a marker this export validated or wrote is in place
    std::string marker_id_;         ///< its file id
    std::string marker_bytes_;      ///< and its bytes
    /// R21 L1: what the whole export may spend waiting out files other
    /// programs hold (owned_dir.h kExportWait, 30 s; the owner, 2026-12-06).
    /// Each operation waits up to kTransientBudget (also 30 s) and draws on
    /// this, so one file held for a while can use it all, but files held for
    /// good, or a scanner stuck on the folder, cost 30 s in all, not 30 s per
    /// image (52 images in four full modes). A failed file fails the export.
    const std::atomic<bool>* cancel_;   ///< SkyExportOptions::cancel
    WaitLimits limits_ = wait_limits();
    WaitBudget wait_{limits_.total, nullptr, cancel_};

    WaitBudget op_budget() { return WaitBudget(limits_.op, &wait_); }
    /// Why the marker could not be saved: once set, every later save() fails
    /// at once with it, so no further file is written that the marker cannot
    /// record, and a marker another program holds for good costs one wait
    /// (R21 L1), not one per image. (A close failure after the marker was
    /// published and bound does not set it.)
    std::string marker_error_;

    /// Write the marker (R8-2): the first one only where no file has the name;
    /// a later one only over the very marker validated or last written here.
    ///
    /// R21 H1: that check -- the same file id, the same bytes, one link, read
    /// through a fresh open -- runs right before every rename attempt, the
    /// first one and each retry after a refusal another program caused, and
    /// anything but a match stops the save without a rename. So waiting out a
    /// scanner never ends in a rename over a marker that changed meanwhile;
    /// what is left is the moment between the last check and the rename, as
    /// before retries existed. Closing that too needs a publication that holds
    /// the checked file until it is replaced (not done here).
    bool save(std::string& error) {
        if (!marker_error_.empty()) {   // R21 L1: no second wait, and nothing is written unrecorded
            error = marker_error_;
            return false;
        }
        const std::string mshown = shown + "/" + fs::path(marker_).string();
        const std::string m = marker_json(own_);
        std::string why;
        WaitBudget budget = op_budget();
        AtomicWrite w;
        w.replace = have_marker_;
        w.budget = &budget;
        bool refused = false;   // stopped by the check: worded as before retries (no "cannot " prefix)
        if (have_marker_)
            w.precheck = [&](std::string& stop) {
                std::string bytes, rwhy;
                ChildInfo ci;
                ReadError re = ReadError::None;
                if (root_.read_file(marker_, bytes, ci, rwhy, nullptr, &re) && !ci.id.empty() && ci.id == marker_id_ &&
                    bytes == marker_bytes_ && ci.links == 1)
                    return Precheck::Go;
                // R24 M3: unreadable for now is not a change: waited out within
                // the save's budget, and checked again before the next attempt.
                if (re == ReadError::Busy) {
                    stop = rwhy;
                    return Precheck::Busy;
                }
                stop = mshown + " was replaced or changed by something other than this export, so it is not "
                                "overwritten" + (rwhy.empty() ? std::string() : " (" + rwhy + ")");
                refused = true;
                return Precheck::Stop;
            };
        const bool ok = root_.write_atomic(marker_, m.data(), m.size(), w, why);
        const bool published = w.published;
        if (!published && !ok) {   // the marker on disk is not this state: no file is written past it
            error = refused ? why : "cannot record the export's files in " + mshown + ": " + why;
            marker_error_ = error;
            return false;
        }
        if (published) {   // bind the marker now on disk: its id, checked to hold what was written
            std::string bytes, rwhy;
            ChildInfo ci;
            ReadError re = ReadError::None;
            // R24 M3: a reader that denies read sharing is waited out (the same
            // budget); only bytes that differ say the marker is not ours.
            const bool read = root_.read_file(marker_, bytes, ci, rwhy, &budget, &re);
            if (!read && re == ReadError::Busy) {
                error = "cannot record the export's files in " + mshown + ": it was written but " + rwhy;
                marker_error_ = error;
                return false;
            }
            if (!read || bytes != m) {
                have_marker_ = false;   // not ours to replace any more
                error = mshown + " is not the marker this export just wrote" + (rwhy.empty() ? "" : " (" + rwhy + ")");
                marker_error_ = error;
                return false;
            }
            have_marker_ = true;
            marker_id_ = ci.id;
            marker_bytes_ = m;
        }
        if (ok) return true;
        error = "cannot record the export's files in " + mshown + ": " + why;
        return false;
    }

    /// Run @p fn on the folder @p dirs (components) below the export folder,
    /// each level opened relative to the one above and never through a link.
    /// @p make: create missing levels (recorded in the marker). Without it, a
    /// missing level is not an error: @p fn is not called and true returned.
    bool with_dir(const std::vector<std::wstring>& dirs, bool make, const std::function<bool(const DirHandle&)>& fn,
                  std::string& why) {
        DirHandle cur;
        const DirHandle* at = &root_;
        std::string rel;
        for (const std::wstring& d : dirs) {
            rel += (rel.empty() ? "" : "/") + fs::path(d).string();
            ChildInfo ci;
            if (!at->stat(d, ci, why)) return false;
            if (!ci.exists && !make) return true;
            DirHandle next;
            bool created = false;
            if (!at->child_dir(d, make ? DirHandle::Make::IfAbsent : DirHandle::Make::No, next, why, &created)) return false;
            if (created && std::find(own_.dirs.begin(), own_.dirs.end(), rel) == own_.dirs.end()) own_.dirs.push_back(rel);
            cur = std::move(next);
            at = &cur;
        }
        return fn(*at);
    }

    /// Delete the files generation @p prev recorded, after checking every
    /// listed file first: a listed file that is now a folder or a link, or
    /// whose size or hash differs from the record -- a pending record too
    /// (R8-1) -- refuses the whole replacement before anything is deleted, and
    /// that file is kept. Folders are never removed (R8-3): an empty one the
    /// previous export made stays.
    bool clear(const Ownership& prev, std::string& error) {
        const std::string fresh = " (choose another name, or delete the folder yourself)";
        const auto check = [&](const Artifact& a, const std::string& bytes, const ChildInfo& ci, std::string& why) {
            if (ci.kind != EntryKind::File) {
                why = shown + "/" + a.path + " is no longer a plain file";
                return false;
            }
            if (ci.size != a.size || bytes.size() != a.size || fnv1a64(bytes.data(), bytes.size()) != a.hash) {
                why = a.pending ? shown + "/" + a.path +
                                      " is not the file the previous export was writing when it stopped (its size or "
                                      "contents differ), so it is kept"
                                : shown + "/" + a.path + " was changed since the previous export wrote it";
                return false;
            }
            return true;
        };
        // R24 M1: cancelled between files, or while one waited. Before any
        // delete the previous export is untouched; after one, the journal is
        // the previous generation's list marked incomplete (some of its files
        // gone), so the next export clears what is left of it.
        const auto stop = [&](bool removing) {
            error = "the export was cancelled";
            if (removing) {
                own_.files = prev.files;
                own_.dirs = prev.dirs;
                own_.complete = false;
                std::string ignored;
                root_.make_writable(marker_, ignored);   // a read-only one, as after a full clear
                save(ignored);
            }
            return false;
        };
        std::string why;
        for (const bool remove : {false, true}) {
            for (const Artifact& a : prev.files) {
                if (cancelled()) return stop(remove);
                std::vector<std::wstring> parts;
                split_rel(a.path, parts);   // parse_marker checked it
                const std::wstring last = parts.back();
                parts.pop_back();
                const bool ok = with_dir(parts, false, [&](const DirHandle& d) {
                    if (!remove) {
                        ChildInfo ci;
                        std::string bytes;
                        WaitBudget pending = op_budget();   // R21 M1
                        if (!d.stat(last, ci, why, &pending)) return false;
                        if (!ci.exists) return true;
                        if (ci.kind != EntryKind::File || ci.size != a.size) return check(a, bytes, ci, why);
                        if (!d.read_file(last, bytes, ci, why, &pending)) return false;   // R24 M3
                        return check(a, bytes, ci, why);
                    }
                    // S2: before each delete, the path still leads to the held folder.
                    if (!root_.is_at(path_)) {
                        why = shown + " was moved or replaced during the export";
                        return false;
                    }
                    bool removed = false;
                    WaitBudget budget = op_budget();
                    return d.remove_file_if(last, [&](const std::string& bytes, const ChildInfo& ci, std::string& w) {
                        return check(a, bytes, ci, w);
                    }, removed, why, &budget);
                }, why);
                if (!ok && cancelled()) return stop(remove);
                if (!ok) {
                    error = remove ? "cannot clear " + shown + ": " + why
                                   : why + ", so " + shown + " is not replaced" + fresh;
                    return false;
                }
            }
        }
        // R8-3: no folder is removed. A recorded folder is known by name only,
        // so an empty one now may be a folder the user made since.
        for (const std::string& rel : prev.dirs)
            if (std::find(own_.dirs.begin(), own_.dirs.end(), rel) == own_.dirs.end()) own_.dirs.push_back(rel);
        return true;
    }
};

} // namespace

SkyExportReport write_skybox(const SkyInputs& in, const std::string& parentDir, const std::string& name,
                             const SkyExportOptions& opt) {
    SkyExportReport rep;
    const Extractor::MapSky& s = in.sky;
    if (!s.present || std::none_of(s.modes.begin(), s.modes.end(), has_content)) {
        rep.error = "no sky";
        return rep;
    }

    if (std::string why; !valid_folder_name(name, why)) {
        rep.error = "invalid skybox folder name \"" + name + "\": " + why;
        return rep;
    }
    if (parentDir.empty()) {
        rep.error = "no output folder for the skybox";
        return rep;
    }
    rep.folder = (fs::path(parentDir) / name).string();
    // Replace only what our own previous export wrote; nothing else is touched.
    SkyFolder folder(opt.cancel);
    // R24 M1: a cancelled export stops between files (and any wait for a held
    // one); what it wrote stays recorded, the marker says incomplete, and no
    // sky.json is written.
    const auto cancelled = [&] {
        std::string ignored;
        folder.commit(false, ignored);
        rep.ok = false;
        rep.cancelled = true;
        rep.error = "export cancelled";
        return rep;
    };
    if (!folder.prepare(parentDir, name, rep.error)) {
        if (folder.cancelled()) {
            rep.cancelled = true;
            rep.error = "export cancelled";
        }
        return rep;
    }

    std::vector<std::string> top;   // sky.json top-level warnings
    for (const std::string& w : in.decodeWarnings) push_unique(top, w);

    const int eqW = std::max(2, opt.equirectWidth), eqH = std::max(1, eqW / 2);
    const int faceSize = std::max(1, opt.faceSize);

    json modes = json::array();
    std::vector<std::string> modeWarnings;   // every mode's warnings, for the report
    // Files a mode needed that could not be written (an I/O failure, not a
    // missing input and not a name taken by the user's own file): each fails
    // the export (fs-transient, 2026-12-06), so a mode is never dropped silently.
    std::vector<std::string> failedFiles;
    // The two sets the map shows first, so that a set with the same pictures is an alias of "day" or "night".
    const size_t daySet = s.setFor(false), nightSet = s.setFor(true);
    std::vector<size_t> order;
    for (size_t j : {daySet, nightSet})
        if (j < s.modes.size()) order.push_back(j);
    for (size_t j = 0; j < s.modes.size(); ++j)
        if (j != daySet && j != nightSet) order.push_back(j);
    for (size_t at = 0; at < order.size(); ++at) {
        const size_t j = order[at];
        if (folder.cancelled()) return cancelled();
        const Extractor::MapSkyMode& m = s.modes[j];
        const std::string mname = mode_name(s, j);
        json mj = {{"name", mname}, {"set", j}, {"aliasOf", nullptr}, {"sources", mode_sources(s, m)},
                   {"skyDistance", s.skyDistance}};
        // "sun" is the env lighting rig's sun light (parseMapEnv), not the sun sky card:
        // the game places cards by their own azimuth/latitude (gw2-sky.md §9.2), so the two need not coincide.
        mj["sun"] = (j == daySet && in.daySun.present) ? sun_json(in.daySun) : json(nullptr);

        if (has_content(m)) {
            size_t alias = j;
            for (size_t b = 0; b < at && alias == j; ++b) {
                const size_t i = order[b];
                if (has_content(s.modes[i]) && same_mode(s, i, j) &&
                    (!opt.approximate || same_approx_slots(in, i, j)))
                    alias = i;
            }
            if (alias != j) {
                mj["aliasOf"] = mode_name(s, alias);
                modes.push_back(std::move(mj));
                continue;
            }
        }

        std::vector<std::string> warns;
        bool skybox = false, baked = false;
        std::vector<std::string> layers;
        json notWritten = json::array();   // this mode's files that failed to write
        // Every file goes through the held folder (SkyFolder::write), never by
        // path. @p make renders the image, only once the export is known not
        // to be cancelled (R24 M1: a bake can take a while).
        auto write = [&](auto&& make, const std::string& rel) {
            if (folder.cancelled()) return false;
            std::string err;
            bool taken = false;
            const Image& img = make();
            const std::vector<uint8_t> png = encode_png_pixels(img.width, img.height, 4, img.rgba);
            if (png.empty()) err = "failed to encode PNG";
            else if (folder.write(mname + "/" + rel, png.data(), png.size(), err, &taken)) return true;
            if (folder.cancelled()) return false;   // stopped, not failed: reported as cancelled
            push_unique(warns, mname + ": " + rel + " not written: " + err);
            if (!taken) {
                notWritten.push_back(rel);
                failedFiles.push_back(mname + "/" + rel + ": " + err);
            }
            return false;
        };

        // Raw cube, as stored (gw2-sky.md §6).
        if (m.hasCube()) {
            const Image* faces[6] = {};
            bool all = true;
            for (int k = 0; k < 6; ++k) {
                auto it = in.textures.find(m.cube[k]);
                if (it == in.textures.end() || !image_ok(it->second)) {
                    push_unique(warns, mname + ": cube face " + kCubeName[k] + " (fileId " +
                                           std::to_string(m.cube[k]) +
                                           ") missing or not decoded; skybox not written");
                    all = false;
                } else {
                    faces[k] = &it->second;
                }
            }
            if (all) {
                skybox = true;
                for (int k = 0; k < 6; ++k)
                    skybox = write([&]() -> const Image& { return *faces[k]; },
                                   "skybox/" + std::string(face_file(kCubeFace[k])) + ".png") && skybox;
            }
        } else if (any_cube(m)) {
            push_unique(warns, mname + ": cube sky incomplete (a face is null); skybox not written");
        }

        // Bake: hemicube or cube (gw2-sky.md §2, §5, §6), stars (§8), texture cards (§9).
        if (has_content(m)) {
            ApproxInputs ai;
            if (opt.approximate) ai = approx_inputs(in, j);
            if (opt.noHaze && ai.haveFog) {
                ai.haveFog = false;
                ai.labels.push_back({"haze", InputSource::Guess, "off", "--no-haze: the horizon haze left out by request"});
            }
            if (opt.cardOpacity != 1) {
                ai.materialCardOpacity = opt.cardOpacity;
                ai.labels.push_back({"materialCardOpacity", InputSource::Guess, std::to_string(opt.cardOpacity),
                                     "--card-opacity: the flow-fire cards' opacity scaled by request"});
            }
            BakeResult b = make_sky_sampler(s, j, in.textures, &in.stars, opt.approximate ? &ai : nullptr);
            if (opt.approximate) {
                json labels = json::array();
                for (const InputLabel& l : ai.labels)
                    labels.push_back({{"input", l.input}, {"source", input_source_name(l.source)},
                                      {"value", l.value}, {"note", l.note}});
                mj["approxInputs"] = labels;
            }
            for (const std::string& w : b.warnings) push_unique(warns, w);
            if (b.ok) {
                baked_sources(b, mj["sources"]);
                const Radiance r = with_ground(b.radiance, opt.ground);
                baked = write([&] { return render_equirect(r, eqW, eqH); }, "baked/equirect.png");
                for (Face f : kFaces)
                    baked = write([&] { return render_face(r, f, faceSize); },
                                  "baked/" + std::string(face_file(f)) + ".png") && baked;
                if (baked) layers = b.layers;
            }
        } else if (m.ne || m.sw || m.top) {
            push_unique(warns, mname + ": hemicube incomplete (NE/SW/T has a null); nothing baked");
        }

        if (skybox || baked) {
            ++rep.modesWritten;
            if (skybox) ++rep.rawSkyboxes;
        }
        mj["baked"] = baked;
        if (baked) {
            mj["ground"] = {{"fill", ground_fill_name(opt.ground.fill)}, {"fadeDegrees", opt.ground.fadeDegrees}};
            if (opt.ground.fill != GroundFill::Skirt)
                push_unique(warns, mname + (m.hasPanorama() ? ": below the horizon the game repeats the horizon row (gw2-sky.md §2); "
                                                           : ": below the horizon the game shows the cube's lower half (gw2-sky.md §6); ") +
                                           (opt.ground.fill == GroundFill::Mirror ? std::string("baked mirrored instead")
                                            : "baked fading to " + std::string(ground_fill_name(opt.ground.fill)) + " instead"));
        }
        mj["layers"] = layers;
        mj["notWritten"] = notWritten;
        mj["skybox"] = skybox;
        mj["unitySlots"] = unity_slots();
        mj["warnings"] = warns;
        for (const std::string& w : warns) push_unique(modeWarnings, w);
        modes.push_back(std::move(mj));
        if (folder.cancelled()) return cancelled();
        // The mode's files, with their sizes and hashes, are recorded as ours.
        if (std::string why; !folder.commit(false, why)) {
            rep.error = why;
            return rep;
        }
    }

    if (!failedFiles.empty())
        push_unique(top, std::to_string(failedFiles.size()) +
                             " file(s) could not be written; each mode's notWritten lists them, and the export failed");
    if (opt.approximate)
        push_unique(top, "approximate sky: haze, sun glow, haze-dominated and material cards and clouds are baked "
                         "with the labelled inputs in each mode's approxInputs (gw2-sky.md amendment 2026-10-17)");
    json sky = {{"map", in.mapFileId}, {"envVersion", s.envVersion}, {"approximate", opt.approximate},
                {"modes", modes}, {"warnings", top}};
    if (folder.cancelled()) return cancelled();
    // S6: sky.json is required. Without it the export failed, even when images were written.
    std::string jsonError, markError;
    const std::string skyText = sky.dump(2) + "\n";
    const bool wroteJson = folder.write("sky.json", skyText.data(), skyText.size(), jsonError);
    // The marker says complete only for the export that was asked for: one
    // with a failed file is recorded as incomplete, like a missing sky.json.
    const bool marked = folder.commit(wroteJson && failedFiles.empty(), markError);   // never complete once cancelled
    if (folder.cancelled()) return cancelled();

    rep.warnings = top;
    for (const std::string& w : modeWarnings) push_unique(rep.warnings, w);
    // A requested file that failed to write fails the export (ok=false), like
    // sky.json: the inputs allowed the mode, so a folder without it is not the
    // export that was asked for, and a caller that only checks ok must not
    // take it for one. A mode the inputs cannot make (a missing face or layer)
    // and a name taken by the user's own file stay warnings, as documented.
    rep.ok = rep.modesWritten > 0 && wroteJson && marked && failedFiles.empty();
    if (rep.modesWritten == 0)
        rep.error = "no sky mode could be written" + (failedFiles.empty() ? std::string() : " (" + failedFiles.front() + ")");
    else if (!wroteJson)
        rep.error = "sky.json not written: " + jsonError + " (" + std::to_string(rep.modesWritten) +
                    " mode(s) of images were written; the export is incomplete)";
    else if (!marked) rep.error = markError;
    else if (!failedFiles.empty())
        rep.error = std::to_string(failedFiles.size()) + " sky file(s) could not be written, first " +
                    failedFiles.front() + " (" + std::to_string(rep.modesWritten) +
                    " mode(s) written; the export is incomplete)";
    return rep;
}

json report_json(const SkyExportReport& r) {
    return json{{"ok", r.ok},
                {"error", r.error.empty() ? json(nullptr) : json(r.error)},
                {"folder", r.folder},
                {"modesWritten", r.modesWritten},
                {"rawSkyboxes", r.rawSkyboxes},
                {"warnings", r.warnings}};
}

} // namespace castlemist::exportgltf::sky
