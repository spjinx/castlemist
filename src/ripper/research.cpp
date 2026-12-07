/// @file
/// @brief The research export (G2-T10, sidecar version 2): see
///        castlemist/ripper/research.h.

#include "castlemist/ripper/research.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

#include "castlemist/character/manifest_json.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/face_morphs.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace castlemist::ripper {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_utf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block[64] = {};
    size_t used = 0;
    uint64_t total = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void compress(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t{p[4 * i]} << 24) | (uint32_t{p[4 * i + 1]} << 16) | (uint32_t{p[4 * i + 2]} << 8) |
                   uint32_t{p[4 * i + 3]};
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void update(const uint8_t* p, size_t n) {
        total += n;
        while (n) {
            const size_t take = std::min(n, sizeof block - used);
            std::memcpy(block + used, p, take);
            used += take;
            p += take;
            n -= take;
            if (used == sizeof block) {
                compress(block);
                used = 0;
            }
        }
    }

    std::string hex() {
        const uint64_t bits = total * 8;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (used != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(len, 8);
        std::string out;
        char b[9];
        for (uint32_t v : h) {
            std::snprintf(b, sizeof b, "%08x", v);
            out += b;
        }
        return out;
    }
};

// ---------------------------------------------------------------- helpers

std::string hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%016llx", static_cast<unsigned long long>(v));
    return b;
}

template <size_t N>
json floats(const float (&a)[N]) {
    json j = json::array();
    for (float f : a) j.push_back(f);
    return j;
}

// The JSON chunk of a .glb (the writer's own output: well-formed by construction).
json glb_document(const std::vector<uint8_t>& glb) {
    auto u32 = [&](size_t at) {
        return at + 4 <= glb.size() ? uint32_t{glb[at]} | (uint32_t{glb[at + 1]} << 8) |
                                          (uint32_t{glb[at + 2]} << 16) | (uint32_t{glb[at + 3]} << 24)
                                    : 0u;
    };
    if (glb.size() < 20 || u32(0) != 0x46546C67u || u32(16) != 0x4E4F534Au) return json::object();  // "glTF", "JSON"
    const size_t len = u32(12);
    if (20 + len > glb.size()) return json::object();
    json doc = json::parse(glb.begin() + 20, glb.begin() + 20 + static_cast<std::ptrdiff_t>(len), nullptr, false);
    return doc.is_discarded() ? json::object() : doc;
}

std::string gltf_name_of(const json& doc, const char* array, int index) {
    if (index < 0 || !doc.contains(array) || static_cast<size_t>(index) >= doc[array].size()) return {};
    const json& e = doc[array][static_cast<size_t>(index)];
    return e.contains("name") && e["name"].is_string() ? e["name"].get<std::string>() : std::string();
}

bool parse_int(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtoll(s.c_str(), &end, 10);
    return end && *end == '\0';
}

bool parse_float(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == '\0';
}

std::string trim(std::string s) {
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

// Free text the sidecar may hold: only the canonical face slider names (a key the
// user typed, e.g. a path, is counted instead).
json known_sliders(const std::map<std::string, float>& in, size_t& withheld) {
    const std::vector<std::string>& names = face_slider_names();
    json out = json::object();
    for (const auto& [k, v] : in) {
        if (std::find(names.begin(), names.end(), k) != names.end()) out[k] = v;
        else ++withheld;
    }
    return out;
}

bool write_checked(const fs::path& p, const void* data, size_t n, std::string& why) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) {
        why = "cannot create";
        return false;
    }
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(n));
    f.close();  // flush now: a failed write shows in the stream state
    if (!f) {
        why = "write failed";
        return false;
    }
    std::error_code ec;
    if (fs::file_size(p, ec) != n || ec) {
        why = "short write";
        return false;
    }
    return true;
}

// Moves `from` over `to` (replacing it).
bool replace_file(const fs::path& from, const fs::path& to, std::string& why) {
#ifdef _WIN32
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    why = "rename failed (Windows error " + std::to_string(GetLastError()) + ")";
    return false;
#else
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    why = "rename failed: " + ec.message();
    return false;
#endif
}

}  // namespace

std::string sha256_hex(const uint8_t* data, size_t n) {
    Sha256 s;
    s.update(data, n);
    return s.hex();
}

// ---------------------------------------------------------------- privacy

bool is_gw2_profession(const std::string& name) {
    static const std::set<std::string> kProfessions = {"Guardian", "Revenant",     "Warrior", "Engineer",   "Ranger",
                                                       "Thief",    "Elementalist", "Mesmer",  "Necromancer"};
    return kProfessions.count(name) != 0;
}

json research_manifest(const character::CharacterManifest& manifest, bool identity) {
    json m = character::manifest_to_json(manifest);
    // R6 BR5: profession is free text in a manifest file; only a known GW2 profession name is copied
    // (an edited manifest could carry a path or a note there). Anything else is null, with the reason.
    if (!manifest.profession.empty() && !is_gw2_profession(manifest.profession)) {
        m["profession"] = nullptr;
        m["professionReason"] = "not a known GW2 profession name; not recorded";
    }
    if (identity) {
        m["identity"] = true;
        return m;
    }
    m.erase("name");
    m.erase("level");
    m.erase("tab");
    if (manifest.profession.empty()) m.erase("profession");
    for (json& p : m["pieces"]) p.erase("item_name");
    m["identity"] = false;
    return m;
}

json research_cli_record(const std::map<std::string, std::string>& args, bool identity) {
    static const std::set<std::string> kBools = {"combined", "metres",   "aquatic",        "no-morphs",
                                                 "no-look",  "animations", "research",     "record-identity"};
    static const std::set<std::string> kInts = {"face",       "hair",          "ears",        "pattern",
                                                "physique",   "skin-color",    "hair-color",  "hair-color2",
                                                "eye-color",  "pattern-color", "glow-color"};
    static const std::set<std::string> kFiles = {"manifest", "dat", "out", "index", "cmap"};
    json out = json::object();
    for (const auto& [key, value] : args) {
        if (kBools.count(key)) {
            out[key] = true;
        } else if (kInts.count(key)) {
            long long v = 0;
            if (parse_int(value, v)) out[key] = v;
        } else if (key == "glow-intensity") {
            double v = 0;
            if (parse_float(value, v)) out[key] = v;
        } else if (key == "weapons") {
            if (value == "stowed" || value == "hands" || value == "none") out[key] = value;
        } else if (key == "sliders") {
            std::map<std::string, float> sliders;
            size_t unparsed = 0;
            std::stringstream ss(value);
            for (std::string item; std::getline(ss, item, ',');) {
                const size_t eq = item.find('=');
                double v = 0;
                if (eq != std::string::npos && parse_float(trim(item.substr(eq + 1)), v))
                    sliders[trim(item.substr(0, eq))] = static_cast<float>(v);
                else
                    ++unparsed;
            }
            size_t withheld = unparsed;
            out[key] = known_sliders(sliders, withheld);
            if (withheld) out["slidersWithheld"] = withheld;
        } else if (key == "clips") {
            if (value == "all" || value == "locomotion") {
                out[key] = value;
            } else {  // prefixes are free text: their count only
                size_t n = 0;
                std::stringstream ss(value);
                for (std::string t; std::getline(ss, t, ',');) n += !t.empty();
                out[key] = {{"prefixes", n}};
            }
        } else if (key == "stance") {
            std::string letters;
            for (char c : value)
                if (c >= 'a' && c <= 'z') letters += c;
            out[key] = letters;
        } else if (kFiles.count(key) && identity) {
            out[key] = to_utf8(from_utf8(value).filename());  // the base name only, never the path
        }
        // anything else (an unknown flag, or a file without --record-identity) is not recorded
    }
    return {{"command", "character-assemble"}, {"args", out}, {"identity", identity}};
}

json research_look_record(const character::CharacterLook& look, bool saved) {
    size_t withheld = 0;
    json j{{"saved", saved},
           {"face", look.face},
           {"hair", look.hair},
           {"skin_color", look.skin_color},
           {"hair_color", look.hair_color},
           {"hair_color2", look.hair_color2},
           {"ears", look.ears},
           {"eye_color", look.eye_color},
           {"pattern", look.pattern},
           {"pattern_color", look.pattern_color},
           {"glow_color", look.glow_color},
           {"glow_intensity", look.glow_intensity},
           {"physique", look.physique}};
    j["sliders"] = known_sliders(look.sliders, withheld);
    if (withheld) j["slidersWithheld"] = withheld;
    return j;
}

// ---------------------------------------------------------------- stance and loop

json research_clip_playback(uint64_t token, const std::vector<AnimatorClipUse>& uses, const std::string& stances,
                            const std::string& unavailable) {
    json list = json::array();
    std::set<char> exact, fallback;
    std::vector<std::string> loops, once, reasons;
    std::set<std::string> sources;
    std::set<std::pair<std::string, std::string>> distinct;
    for (const AnimatorClipUse& u : uses) {
        if (u.token != token) continue;
        list.push_back({{"stance", u.stance ? json(std::string(1, u.stance)) : json(nullptr)},
                        {"exactStance", u.exactStance},
                        {"role", u.role},
                        {"name", u.name},
                        {"loop", u.loop < 0 ? json(nullptr) : json(u.loop == 1)},
                        {"loopSource", u.loopSource.empty() ? json(nullptr) : json(u.loopSource)},
                        {"loopReason", u.loopReason.empty() ? json(nullptr) : json(u.loopReason)}});
        if (u.stance) (u.exactStance ? exact : fallback).insert(u.stance);
        const std::string what = u.role + " " + u.name + (u.stance ? std::string(" [") + u.stance + "]" : "");
        if (u.loop == 1) loops.push_back(what);
        if (u.loop == 0) once.push_back(what);
        if (u.loop >= 0) sources.insert(u.loopSource);
        if (u.loop < 0 && !u.loopReason.empty()) reasons.push_back(u.role + " " + u.name + ": " + u.loopReason);
        distinct.insert({u.role, u.name});
    }
    json out{{"uses", list}, {"ambiguous", distinct.size() > 1}};
    if (distinct.size() > 1) {
        std::string names;
        for (const auto& [role, name] : distinct) names += (names.empty() ? "" : "; ") + role + " " + name;
        out["ambiguity"] = "plays in " + std::to_string(distinct.size()) + " places: " + names;
    }

    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (const std::string& x : v) s += (s.empty() ? "" : "; ") + x;
        return s;
    };
    if (stances.empty()) {
        out["stance"] = nullptr;
        out["stanceReason"] = unavailable;
    } else if (!exact.empty()) {
        std::string letters;
        for (char c : stances)
            if (exact.count(c) && letters.find(c) == std::string::npos) letters += c;
        out["stance"] = letters;
    } else if (!fallback.empty()) {
        out["stance"] = nullptr;
        out["stanceReason"] = "the plans for stance(s) " + std::string(fallback.begin(), fallback.end()) +
                              " use it only as a fallback (no clip of that stance matched)";
    } else {
        out["stance"] = nullptr;
        out["stanceReason"] = "no state, transition, draw or stow of the planned stance(s) " + stances + " plays it";
    }

    if (stances.empty() && list.empty()) {
        out["loop"] = nullptr;
        out["loopReason"] = unavailable;
    } else if (!loops.empty() && !once.empty()) {
        out["loop"] = nullptr;
        out["loopReason"] = "ambiguous: loops in " + join(loops) + "; plays once in " + join(once);
    } else if (!loops.empty() || !once.empty()) {
        out["loop"] = !loops.empty();
        std::string src;
        for (const std::string& s : sources) src += (src.empty() ? "" : "; ") + s;
        out["loopSource"] = src;
    } else {
        out["loop"] = nullptr;
        out["loopReason"] = list.empty()      ? "no animator state, transition or emote of the plans plays it"
                            : !reasons.empty() ? join(reasons)
                                               : "its uses carry no loop data (draw and stow have no PlayAnimation flags)";
    }
    return out;
}

// ---------------------------------------------------------------- the sidecar

json research_sidecar(const ModelPreview& model, const AssemblyOptions& opt, const CharacterGlb& glb,
                      const std::string& glb_path, const json& source) {
    const json doc = glb_document(glb.bytes);
    const std::string stem = from_utf8(glb_path).stem().string();  // as export_model_gltf names nodes
    json j;
    j["format"] = "castlemist-research";
    j["version"] = kResearchSidecarVersion;
    j["glb"] = {{"sha256", sha256_hex(glb.bytes.data(), glb.bytes.size())}, {"bytes", glb.bytes.size()}};
    if (opt.research_identity) j["glb"]["file"] = to_utf8(from_utf8(glb_path).filename());
    j["privacy"] = {{"identity", opt.research_identity},
                    {"note", opt.research_identity
                                 ? "identity recorded on request (--record-identity): names and file base names"
                                 : "research projection: no character or tab name, no file names or paths"},
                    {"freeText", "face sliders by their canonical names only, clip prefixes as a count (either way)"}};
    j["units"] = opt.metres ? "metres" : "gw2";
    j["unitScale"] = opt.metres ? 0.0254 : 1.0;
    // What the writer does to GW2 space (the values below are GW2's, before it).
    j["conversion"] = {{"mirror", "x"},
                       {"rootRotation", {0.0, -0.70710678, 0.70710678, 0.0}},
                       {"rootScale", opt.metres ? 0.0254 : 1.0},
                       {"animFps", 30},
                       {"matrixConvention", "row-major, row vectors (p' = p * M); world = local * parentWorld"}};
    size_t sliders_withheld = 0;
    const json sliders = known_sliders(opt.face_sliders, sliders_withheld);
    j["options"] = {{"research", opt.research},     {"weapons", to_string(opt.weapons)},
                    {"face", opt.face},             {"hair", opt.hair},
                    {"skinStyle", opt.skin_style},  {"ears", opt.ears},
                    {"pattern", opt.pattern},       {"physique", opt.physique},
                    {"metres", opt.metres},         {"aquatic", opt.aquatic},
                    {"faceMorphs", opt.face_morphs}, {"faceSliders", sliders},
                    {"animations", opt.animations}, {"clipSelect", opt.clip_select.size()},
                    {"clipPrefixes", opt.clip_prefixes.size()}};  // free text: the count only
    if (sliders_withheld) j["options"]["faceSlidersWithheld"] = sliders_withheld;

    // Joints, each by the glTF node the writer gave it (castlemist_research.py maps by that index).
    json joints = json::array(), actionpoints = json::array();
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const ModelJoint& jt = model.joints[i];
        const bool ap = jt.name.rfind("actionpoint:", 0) == 0;
        const int node = i < glb.jointNodes.size() ? glb.jointNodes[i] : -1;
        // An unnamed joint's glTF name is the writer's "<file stem>_joint<i>": without identity
        // the sidecar (and the .blend) name it "joint_<i>" instead, so the file name stays out.
        const bool withheld = node >= 0 && jt.name.empty() && !opt.research_identity;
        const json gname = node < 0 ? json(nullptr)
                           : withheld ? json("joint_" + std::to_string(i))
                                      : json(gltf_name_of(doc, "nodes", node));
        joints.push_back({{"index", i},
                          {"name", jt.name},
                          {"gltfNode", node >= 0 ? json(node) : json(nullptr)},
                          {"gltfName", gname},
                          {"gltfNameWithheld", withheld},
                          {"parent", jt.parent},
                          {"token", hex64(model::tokenizeBoneName(jt.name))},
                          {"actionpoint", ap},
                          {"bindPos", floats(jt.pos)},
                          {"localPos", floats(jt.localPos)},
                          {"localQuat", floats(jt.localQuat)},
                          {"localScaleShear", floats(jt.localScale)},
                          {"invWorld", floats(jt.invWorld)}});
        if (ap) actionpoints.push_back({{"joint", i}, {"name", jt.name}});
    }
    j["joints"] = joints;
    j["actionpoints"] = actionpoints;

    // Clips, each with the glTF animation the writer made of it (exportgltf::clip_emits_animation).
    std::vector<int> animation_of(model.animClips.size(), -1);
    json animations = json::array();
    for (size_t k = 0; k < glb.animationClips.size(); ++k) {
        const size_t c = glb.animationClips[k];
        if (c < animation_of.size()) animation_of[c] = static_cast<int>(k);
        animations.push_back({{"index", k}, {"clip", c}, {"name", gltf_name_of(doc, "animations", static_cast<int>(k))}});
    }
    json clips = json::array();
    for (size_t i = 0; i < model.animClips.size(); ++i) {
        const castlemist::granny::Anim& c = model.animClips[i];
        const int a = animation_of[i];
        json cj{{"index", i},
                {"name", c.name},
                {"gltfAnimation", a >= 0 ? json(a) : json(nullptr)},
                {"gltfName", a >= 0 ? json(gltf_name_of(doc, "animations", a)) : json(nullptr)},
                {"duration", c.duration},
                {"tracks", c.tracks.size()}};
        if (i < model.animClipTokens.size()) {
            const uint64_t tok = model.animClipTokens[i];
            cj["token"] = hex64(tok);
            cj["playback"] = research_clip_playback(tok, opt.clip_uses, opt.clip_uses_stances, opt.clip_uses_unavailable);
        } else {
            cj["token"] = nullptr;
            cj["playback"] = research_clip_playback(0, {}, "", "the clip has no token");
        }
        cj["bank"] = i < model.animClipBank.size() ? json(model.animClipBank[i]) : json(nullptr);
        cj["moveSpeed"] = i < model.animClipMoveSpeed.size() ? json(model.animClipMoveSpeed[i]) : json(nullptr);
        clips.push_back(cj);
    }
    j["clips"] = clips;
    j["animations"] = animations;

    json meshes = json::array();
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& m = model.meshes[i];
        json morphs = json::array();
        for (const MorphTargetCPU& mt : m.morphs) morphs.push_back({{"name", mt.name}, {"weight", mt.weight}});
        // An unnamed mesh's node is "<file stem>_mesh<i>": without identity the sidecar (and the
        // .blend, castlemist_research.py renames it on import) say "mesh_<i>".
        const std::string written = exportgltf::mesh_node_name(model, i, stem);
        const bool withheld = m.meshName.empty() && !opt.research_identity;
        int node = -1;
        if (doc.contains("nodes"))
            for (size_t n = 0; n < doc["nodes"].size() && node < 0; ++n)
                if (doc["nodes"][n].contains("mesh") && gltf_name_of(doc, "nodes", static_cast<int>(n)) == written)
                    node = static_cast<int>(n);
        meshes.push_back({{"index", i},
                          {"node", withheld ? "mesh_" + std::to_string(i) : written},
                          {"nodeWithheld", withheld},
                          {"gltfNode", node >= 0 ? json(node) : json(nullptr)},
                          {"group", m.meshName},
                          {"material", m.materialIndex},
                          {"skinned", m.hasSkin},
                          {"vertices", m.vertices.size()},
                          {"shapeKeys", morphs}});
    }
    j["meshes"] = meshes;

    // Every map of every material by its glTF image (several textures may share one), with the
    // glTF slots the writer filled from that very map (CharacterGlb::materialSlotMaps: the
    // model map, so a shared image on another map or UV set is not claimed); a map no slot
    // takes is still embedded and listed.
    const size_t doc_materials = doc.contains("materials") ? doc["materials"].size() : 0;
    json materials = json::array();
    for (size_t mi = 0; mi < model.materials.size(); ++mi) {
        const ModelMaterialCPU& mt = model.materials[mi];
        static const std::map<std::string, std::string> kNone;
        const std::map<std::string, std::string>& filled = mi < glb.materialSlotMaps.size() ? glb.materialSlotMaps[mi] : kNone;
        json maps = json::array();
        auto add = [&](const std::string& slot, const std::string& role, int tex, int uv) {
            if (tex < 0) return;
            json mj{{"slot", slot}, {"role", role}, {"uv", uv}, {"texture", tex}};
            const int image = static_cast<size_t>(tex) < glb.textureImages.size() ? glb.textureImages[static_cast<size_t>(tex)] : -1;
            mj["image"] = image >= 0 ? json(image) : json(nullptr);
            if (static_cast<size_t>(tex) < model.textures.size()) {
                const ModelTextureCPU& t = model.textures[static_cast<size_t>(tex)];
                mj["width"] = t.width;
                mj["height"] = t.height;
                mj["fileId"] = t.fileId ? json(t.fileId) : json(nullptr);  // null = generated (atlas, bake)
            }
            json wired = json::array();
            for (const char* name : {"baseColor", "metallicRoughness", "normal", "occlusion", "emissive"}) {
                const auto it = filled.find(name);
                if (it != filled.end() && it->second == slot) wired.push_back(name);
            }
            mj["gltfSlots"] = wired;
            maps.push_back(mj);
        };
        add("diffuse", "baseColor", mt.diffuseTex, mt.diffuseUv);
        add("normal", "normal", mt.normalTex, mt.normalUv);
        add("emissive", "emissive", mt.emissiveTex, 0);
        add("metalRough", "metallicRoughness", mt.metalRoughTex, 0);
        for (size_t e = 0; e < mt.extraTextures.size(); ++e) {
            const auto& ex = mt.extraTextures[e];
            add("extra" + std::to_string(e), ex.role.empty() ? std::string("unknown") : ex.role, ex.texIndex, ex.uvIndex);
        }
        materials.push_back({{"index", mi},
                             {"gltfMaterial", mi < doc_materials ? json(mi) : json(nullptr)},
                             {"name", mt.materialName},
                             {"gltfName", mi < doc_materials ? json(gltf_name_of(doc, "materials", static_cast<int>(mi))) : json(nullptr)},
                             {"materialFile", mt.materialFile},
                             {"maps", maps}});
    }
    j["materials"] = materials;
    j["images"] = doc.contains("images") ? doc["images"].size() : 0;

    json src = source.is_object() ? source : json::object();
    if (opt.research_source.is_object())
        for (auto it = opt.research_source.begin(); it != opt.research_source.end(); ++it) src[it.key()] = it.value();
    j["source"] = src;
    return j;
}

std::string research_sidecar_path(const std::string& glb_path) {
    fs::path p = from_utf8(glb_path);
    p.replace_extension();
    p += ".research.json";
    return to_utf8(p);
}

namespace {

ResearchPublishTestHooks g_publish_hooks;

#ifdef _WIN32
std::string os_error(unsigned long code) { return "Windows error " + std::to_string(code); }
#else
std::string os_error(int code) { return std::error_code(code, std::generic_category()).message(); }
#endif

// An exclusive lock file for one publication (R6 BR1), created by this writer and by no one else:
// CREATE_NEW (O_EXCL), so an existing file of that name -- another writer's lock, a stale one, or any
// file that is not ours -- is never opened, taken over or deleted. On Windows the handle carries
// FILE_FLAG_DELETE_ON_CLOSE, so the file goes with the handle, a crash included; elsewhere the
// destructor unlinks the file it created. While the name exists the writer waits up to `wait_ms`
// (a concurrent writer lets go when it finishes), then reports "busy or stale lock: <path>" and stops.
class PublishLock {
public:
    PublishLock(const fs::path& path, int wait_ms) : path_(path) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, wait_ms));
        const std::string busy = "busy or stale lock: " + to_utf8(path) +
                                 " (another research export may be writing this pair; if none is, remove that file)";
        for (;;) {
#ifdef _WIN32
            h_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (h_ != INVALID_HANDLE_VALUE) return;
            const unsigned long e = GetLastError();
            // Something is at the name. A directory or reparse point never goes away by itself: stop now.
            // ERROR_ACCESS_DENIED with a file there is the last holder's pending delete (transient).
            const DWORD attrs = GetFileAttributesW(path.c_str());
            const bool present = attrs != INVALID_FILE_ATTRIBUTES;
            if (present && (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
                why_ = busy;
                return;
            }
            if (e != ERROR_FILE_EXISTS && e != ERROR_ALREADY_EXISTS && !(e == ERROR_ACCESS_DENIED && present)) {
                why_ = "cannot create the lock " + to_utf8(path) + " (" + os_error(e) + ")";
                return;
            }
#else
            fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
            if (fd_ >= 0) return;
            if (errno != EEXIST) {
                why_ = "cannot create the lock " + to_utf8(path) + " (" + os_error(errno) + ")";
                return;
            }
            std::error_code sec;
            const fs::file_type t = fs::symlink_status(path, sec).type();
            if (!sec && (t == fs::file_type::directory || t == fs::file_type::symlink)) {
                why_ = busy;  // never goes away by itself: stop now, as on Windows
                return;
            }
#endif
            if (std::chrono::steady_clock::now() >= deadline) {
                why_ = busy;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
    }
    ~PublishLock() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);  // deletes the file: ours, created above
#else
        if (fd_ >= 0) {
            ::unlink(path_.c_str());  // ours: created above with O_EXCL
            ::close(fd_);
        }
#endif
    }
    PublishLock(const PublishLock&) = delete;
    PublishLock& operator=(const PublishLock&) = delete;
    bool held() const { return why_.empty(); }
    const std::string& why() const { return why_; }

private:
    fs::path path_;
#ifdef _WIN32
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
    std::string why_;
};

// R6 BR2: what makes `p` unusable as a publication target ("" when it is absent or a plain file).
// A directory or a reparse point (symlink, junction) at the .glb or sidecar name is refused before
// anything is moved: it is not an old export, so it is never moved aside, replaced or removed.
std::string not_a_plain_target(const fs::path& p) {
#ifdef _WIN32
    const DWORD attrs = GetFileAttributesW(p.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return {};
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) return "is a reparse point (a link or junction)";
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) return "is a directory";
    return {};
#else
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || st.type() == fs::file_type::not_found) return {};
    if (st.type() == fs::file_type::symlink) return "is a symbolic link";
    if (st.type() != fs::file_type::regular) return "is not a regular file";
    return {};
#endif
}

// R6 BR3: a research export writes a .glb (the sidecar is named from its stem, the importer looks
// for that pair): any other extension is refused, so "x.glb" and "x.bin" cannot share x.research.json.
bool has_glb_extension(const fs::path& p) {
    std::string ext = to_utf8(p.extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".glb";
}

// `from` to `to`, which must not exist yet (no replace); false + why.
bool move_new(const fs::path& from, const fs::path& to, std::string& why) {
#ifdef _WIN32
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    why = os_error(GetLastError());
    return false;
#else
    std::error_code ec;
    if (fs::exists(to, ec)) {
        why = "target exists";
        return false;
    }
    fs::rename(from, to, ec);
    if (!ec) return true;
    why = ec.message();
    return false;
#endif
}

}  // namespace

void set_research_publish_test_hooks(ResearchPublishTestHooks hooks) { g_publish_hooks = std::move(hooks); }

bool write_research_export(const ModelPreview& model, const std::string& glb_path, const AssemblyOptions& opt,
                           const json& source, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (!has_glb_extension(from_utf8(glb_path)))
        return fail("a research export writes a .glb: " + glb_path + " has another extension; nothing was written");
    CharacterGlb glb;
    if (!render_character_glb(model, glb_path, opt, glb, error)) return false;
    const std::string text = research_sidecar(model, opt, glb, glb_path, source).dump(2) + "\n";  // once

    const fs::path glb_file = from_utf8(glb_path);
    const fs::path side_file = from_utf8(research_sidecar_path(glb_path));
    const std::string glb_name = to_utf8(glb_file), side_name = to_utf8(side_file);
    std::error_code ec;
    if (glb_file.has_parent_path()) fs::create_directories(glb_file.parent_path(), ec);

    std::random_device rd;
    char tag[32];
    std::snprintf(tag, sizeof tag, ".tmp-%08x%08x", rd(), rd());
    fs::path glb_tmp = glb_file, side_tmp = side_file, glb_old = glb_file, side_old = side_file;
    glb_tmp += tag;
    side_tmp += tag;
    glb_old += std::string(tag) + ".old";
    side_old += std::string(tag) + ".old";
    auto drop = [&](const fs::path& p) { fs::remove(p, ec); };
    std::string why;
    if (!write_checked(glb_tmp, glb.bytes.data(), glb.bytes.size(), why)) {
        drop(glb_tmp);
        return fail("cannot stage " + glb_name + ": " + why + "; nothing was changed");
    }
    if (!write_checked(side_tmp, text.data(), text.size(), why)) {
        drop(glb_tmp);
        drop(side_tmp);
        return fail("cannot stage " + side_name + ": " + why + "; nothing was changed");
    }
    auto staged_gone = [&] {
        drop(glb_tmp);
        drop(side_tmp);
    };

    // One publication at a time per pair (staged first, so a folder that refuses files fails with
    // its own cause): two writers can no longer interleave their renames. Keyed on the sidecar's stem
    // ("<stem>.research.lock", R6 BR3), the name both files of the pair derive from.
    fs::path lock_file = side_file;
    lock_file.replace_extension(".lock");
    PublishLock lock(lock_file, g_publish_hooks.lock_wait_ms);
    if (!lock.held()) {
        staged_gone();
        return fail("cannot write " + glb_name + ": " + lock.why() + "; nothing was changed");
    }
    std::string bad = not_a_plain_target(glb_file);
    std::string bad_name = glb_name;
    if (bad.empty()) {
        bad = not_a_plain_target(side_file);
        bad_name = side_name;
    }
    if (!bad.empty()) {
        staged_gone();
        return fail("refusing to publish: " + bad_name + " " + bad + "; nothing was changed");
    }

    // 1. The old sidecar aside first: a reader holding it open fails this step, before the .glb is touched.
    const bool had_side = fs::exists(side_file, ec);
    if (had_side && !move_new(side_file, side_old, why)) {
        staged_gone();
        return fail("cannot replace " + side_name + " (it is in use? moving it aside failed: " + why +
                    "); nothing was changed, the old pair is intact");
    }
    auto side_back = [&]() -> bool {
        std::string w;
        return !had_side || replace_file(side_old, side_file, w);
    };
    // 2. The old .glb kept restorable: a hard link, else a copy.
    const bool had_glb = fs::exists(glb_file, ec);
    if (had_glb) {
        fs::create_hard_link(glb_file, glb_old, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(glb_file, glb_old, fs::copy_options::overwrite_existing, ec);
        }
        if (ec) {
            const std::string e = ec.message();
            staged_gone();
            const bool back = side_back();
            return fail("cannot keep a copy of " + glb_name + " to restore (" + e + "); " +
                        (back ? "nothing was changed, the old pair is intact"
                              : "the old sidecar is left at " + to_utf8(side_old)));
        }
    }
    // 3. The new .glb.
    if (!replace_file(glb_tmp, glb_file, why)) {
        staged_gone();
        drop(glb_old);
        const bool back = side_back();
        return fail("cannot write " + glb_name + ": " + why + "; " +
                    (back ? "nothing was changed, the old pair is intact"
                          : "the old sidecar is left at " + to_utf8(side_old)));
    }
    if (const auto hook = g_publish_hooks.between_renames) hook(glb_path);  // a copy: the hook may reset the hooks
    // 4. The new sidecar; on failure the old .glb (or none) goes back with the old sidecar.
    if (!move_new(side_tmp, side_file, why)) {
        const std::string sidecar_why = why;
        staged_gone();
        bool glb_back = true;
        std::string w;
        if (had_glb) {
            glb_back = replace_file(glb_old, glb_file, w);
        } else {
            fs::remove(glb_file, ec);
            glb_back = !ec;
            if (ec) w = ec.message();
        }
        const bool back = glb_back && side_back();
        std::string state;
        if (back)
            state = had_glb ? "the old pair was restored" : "the new .glb was removed (there was no old pair)";
        else
            state = "restoring failed (" + w + "): " + glb_name + " is the new .glb without its sidecar" +
                    (had_glb ? "; the old .glb is at " + to_utf8(glb_old) : std::string()) +
                    (had_side ? "; the old sidecar is at " + to_utf8(side_old) : std::string()) +
                    " (castlemist_research.py rejects this .glb until it is exported again)";
        return fail("cannot write " + side_name + ": " + sidecar_why + "; " + state);
    }
    drop(glb_old);
    drop(side_old);
    return true;
}

}  // namespace castlemist::ripper
