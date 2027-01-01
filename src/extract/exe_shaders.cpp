/// @file
/// @brief The shaders inside the game's program (castlemist/extract/exe_shaders.h).

#include "castlemist/extract/exe_shaders.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <string_view>
#include <system_error>

#include <nlohmann/json.hpp>

#include "castlemist/core/sha256.h"
#include "castlemist/core/write_atomic.h"

namespace castlemist::extract {
namespace {

using Bytes = std::span<const uint8_t>;

constexpr uint64_t kMaxProgram = 1ull << 30;
constexpr uint32_t kSpirvMagic = 0x07230203;
constexpr size_t kMaxUniforms = 512, kMaxAttributes = 32;

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
uint32_t rd32be(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

bool printable(const uint8_t* p, size_t n, bool lines) {
    return std::all_of(p, p + n, [&](uint8_t c) { return (c >= 0x20 && c < 0x7f) || (lines && (c == '\n' || c == '\r' || c == '\t')); });
}

// Where the uniform table starts, after the magic and the hash or hashes.
size_t table_at(const uint8_t* blob) { return blob[3] >= 6 ? 12 : 8; }

struct Walk {
    size_t size = 0;
    bool dxbc = false;
};
// The blob at @p p, by the layout bgfx's own reader has (material_view.cpp, read_shader_blob).
std::optional<Walk> walk_blob(Bytes b, size_t p) {
    const uint8_t* d = b.data();
    const size_t n = b.size(), start = p;
    if (n - p < 16) return std::nullopt;
    const int version = d[p + 3];
    if (version < 3 || version > 31) return std::nullopt;
    p += table_at(d + p);
    const size_t count = rd16(d + p);
    p += 2;
    if (count > kMaxUniforms) return std::nullopt;
    const size_t fixed = 6 + (version >= 8 ? 2 : 0) + (version >= 10 ? 2 : 0);
    for (size_t i = 0; i < count; ++i) {
        if (p >= n) return std::nullopt;
        const size_t name = d[p++];
        if (!name || n - p < name + fixed || !printable(d + p, name, false)) return std::nullopt;
        p += name + fixed;
    }
    if (n - p < 4) return std::nullopt;
    const size_t code = rd32(d + p);
    p += 4;
    if (code < 16 || code > n - p) return std::nullopt;
    Walk w;
    w.dxbc = dxbc_container_valid(d + p, code);
    if (!w.dxbc && rd32(d + p) != kSpirvMagic && !printable(d + p, code, true)) return std::nullopt;
    p += code;
    // OpenGL's have nothing after the code but a zero byte: the next blob may start right there.
    if (!w.dxbc) {
        w.size = p - start;
        return w;
    }
    // One zero byte, the vertex attributes, the constant buffer's size.
    if (n - p < 4 || d[p] != 0 || d[p + 1] > kMaxAttributes) return std::nullopt;
    p += 2 + 2 * size_t(d[p + 1]) + 2;
    if (p > n) return std::nullopt;
    w.size = p - start;
    return w;
}

bool kind_of(uint8_t c, ExeShaderKind& kind) {
    if (c == 'V') kind = ExeShaderKind::Vertex;
    else if (c == 'F') kind = ExeShaderKind::Pixel;
    else if (c == 'C') kind = ExeShaderKind::Compute;
    else return false;
    return true;
}

// The parts same_shader() compares: the kind, and from the uniform table to the attributes.
// Not the blob's version: the program has one shader in three of them.
std::pair<Bytes, Bytes> identity(Bytes blob) {
    const size_t table = table_at(blob.data());
    return {blob.first(1), blob.subspan(table, blob.size() - table - 2)};
}

uint64_t hash_of(Bytes blob) {
    const auto [kind, rest] = identity(blob);
    uint64_t h = 1469598103934665603ull ^ kind[0] ^ rest.size();
    size_t i = 0;
    for (; i + 8 <= rest.size(); i += 8) {
        uint64_t v;
        std::memcpy(&v, rest.data() + i, 8);
        h = (h ^ v) * 1099511628211ull;
        h ^= h >> 29;
    }
    for (; i < rest.size(); ++i) h = (h ^ rest[i]) * 1099511628211ull;
    return h;
}

// An AMAT packfile inside the program: its chunks one after the other. 0 when it is none.
size_t material_size(Bytes b, size_t p) {
    const uint8_t* d = b.data();
    const size_t n = b.size(), start = p;
    if (n - p < 28 || d[p] != 'P' || d[p + 1] != 'F' || rd16(d + p + 6) != 12 || std::memcmp(d + p + 8, "AMAT", 4) != 0) return 0;
    p += 12;
    bool any = false;
    while (n - p >= 16) {
        if (!std::all_of(d + p, d + p + 4, [](uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); })) break;
        const size_t size = rd32(d + p + 4);
        if (size < 8 || size > n - p - 8 || rd16(d + p + 10) != 16) break;
        p += 8 + size;
        any = true;
    }
    return any ? p - start : 0;
}

constexpr uint8_t kPng[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

bool read_png(Bytes b, size_t p, ExePicture& out) {
    const uint8_t* d = b.data();
    const size_t n = b.size(), start = p;
    if (n - p < 8 + 25 || std::memcmp(d + p, kPng, 8) != 0) return false;
    p += 8;
    if (rd32be(d + p) != 13 || std::memcmp(d + p + 4, "IHDR", 4) != 0) return false;
    out.width = rd32be(d + p + 8);
    out.height = rd32be(d + p + 12);
    if (!out.width || !out.height || out.width > 16384 || out.height > 16384) return false;
    while (n - p >= 12) {
        const size_t size = rd32be(d + p);
        if (size > n - p - 12 || !printable(d + p + 4, 4, false)) return false;
        const bool end = std::memcmp(d + p + 4, "IEND", 4) == 0;
        p += 12 + size;
        if (!end) continue;
        out.at = start;
        out.png.assign(d + start, d + p);
        return true;
    }
    return false;
}

// What a name says. A '*' at the end: any name that begins so. Only names whose meaning is
// plain, or that docs/research has worked out (wtr, sky, cld, fldprt, sh, grbones).
struct Rule {
    const char* label;
    std::initializer_list<std::string_view> names;
};
const Rule kRules[] = {
    {"Tone mapping", {"TonemappingControl", "ssToneMapLUT", "FilmicParams*"}},
    {"Exposure", {"ExposureControl", "Exposures", "ssExposureBuffer", "HistParams*", "FusionExponents"}},
    {"Bloom", {"BloomAmount"}},
    {"Color grading", {"PostProcSaturation", "PostProcTint*"}},
    {"Outlines", {"OutlineColor*", "InteriorColor*"}},
    {"Motion blur", {"MotionBlur*"}},
    {"Depth of field", {"Dof*"}},
    {"Blur", {"BlurParams"}},
    {"Ambient occlusion", {"Ssao*", "ssOcclusion"}},
    {"Light rays", {"LightRay*"}},
    {"Edge smoothing", {"ssEdgesTex", "ssAreaTex", "ssSearchTex", "ssBlendTex"}},
    {"Edge finding", {"Sobel*", "ssSobel"}},
    {"Making a picture smaller", {"DownsampleLevel"}},
    {"Distortion", {"Distort"}},
    {"Gamma", {"gr_u_gamma"}},
    {"Video", {"ssCr", "ssCb"}},
    {"Clearing the screen", {"bgfx_clear_*"}},
    {"Water", {"wtrprm*", "wtrclr*", "BlurryWater"}},
    {"Clouds", {"cldPar*"}},
    {"Sky", {"skypar*"}},
    {"Particle fields", {"fldprt*"}},
    {"Light volumes", {"LightVol*"}},
    {"Spotlight", {"LightSpot*", "WorldToGobo*", "ssGobo"}},
    {"Point light", {"LightPointPos", "LightPointColor"}},
    {"Point and spot lights", {"LightPointAndSpotData", "LightCount"}},
    {"Light buffer", {"LightBuffer"}},
    {"Reflections", {"ssReflect", "ssEnvMap"}},
    {"Plants in the wind", {"VegPara", "Wind", "WindGust"}},
    {"Animated models", {"grbones"}},
    {"Shadows", {"ShadowMap*", "ContactShadows*", "WorldToShadow*", "WorldToSpotShadow*", "ClipSpaceToShadowMap*", "ShadowBias",
                 "ShadowRange", "ssShadow*", "ssBakedShadow", "ssDynShadow"}},
    {"Sunlight", {"shSun*", "sunDir", "sunClr", "PostLightShSun*"}},
    {"Ambient light", {"shRed", "shGreen", "shBlue", "PostLightShRed", "PostLightShGreen", "PostLightShBlue"}},
    {"See-through layers", {"DepthPeel*"}},
    {"Fog", {"Fog*"}},
};

bool says(std::string_view rule, std::string_view name) {
    return rule.ends_with('*') ? name.starts_with(rule.substr(0, rule.size() - 1)) : name == rule;
}

std::string joined(const std::vector<std::string>& v, const char* none = "") {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ", ") + x;
    return s.empty() ? none : s;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

// What the passes of a material are for, by their names (token64: at most 12 letters, lower case).
constexpr const char* kMain = "Main drawing";
constexpr const char* kNoLight = "Without the light picture";
const Rule kPassRules[] = {
    {kMain, {"base"}},
    {"Shadows", {"depthshadow", "lodshadow", "shadow", "fsshadow"}},
    {"Normals and shine", {"normalspec", "lodnormalspe"}},
    {"See-through layers", {"depthpeel"}},
    {"Depth", {"depthoutput", "depthid"}},
    {"Checking overlay", {"dbgover*"}},
    {"See-through", {"transparent"}},
    {"Glowing edge", {"rimlight"}},
    {"Fading in and out", {"lodfade"}},
    {"Mixing colors", {"blend", "add", "addalpha", "addsmooth", "subtract", "sub", "mod x", "modx", "modulate", "min", "max", "blndalpha",
                       "prealpha", "destalpha"}},
    {"Edge finding", {"coloredgedet"}},
    {"Edge smoothing", {"weight"}},
    {"Speed test of the graphics card", {"alu", "bandwidth"}},
    {kNoLight, {"nolghtbuffer"}},
};
// What the material's textures are for, by their names. They say more than "base" does.
const Rule kSlotRules[] = {
    {"Wipe over a picture", {"wipecontrol", "wipe"}},
    {"Picture with a mask", {"mask*", "upperleftmas", "lowerrightma", "hard edge ma"}},
    {"Whole-screen effect", {"framebuffer", "screen", "texscreen", "source"}},
    {"Reads the depth", {"depth", "depthtex", "depthtexture"}},
    {"Moving noise", {"perturb", "glow noise"}},
    {"Shape changing", {"morphfield", "morpher"}},
};

std::string code_id(Bytes code) {
    core::Sha256 sha;
    sha.update(code.data(), code.size());
    const auto h = sha.finish();
    char b[16];
    std::snprintf(b, sizeof b, "%02X%02X%02X%02X", h[0], h[1], h[2], h[3]);
    return b;
}

std::vector<std::string> inputs_of(const ExeShader& s) {
    std::vector<std::string> out;
    for (const AmatViewSignature& e : s.view.inputs) out.push_back(e.semantic);
    return out;
}

// The passes of the program's materials, for each shader in them. @p number: a blob's place in the list.
void read_passes(ExeShaders& all, Bytes b, const std::vector<std::pair<size_t, size_t>>& materials, const nlohmann::json& tpl,
                 const std::function<int(Bytes)>& number) {
    for (uint32_t m = 0; m < materials.size(); ++m) {
        const auto [from, to] = materials[m];
        const AmatView doc = read_material(std::vector<uint8_t>(b.begin() + static_cast<std::ptrdiff_t>(from), b.begin() + static_cast<std::ptrdiff_t>(to)), tpl);
        std::vector<int> place(doc.shaders.size(), -1);
        for (size_t i = 0; i < doc.shaders.size(); ++i) {
            if (doc.shaders[i].blob.size() < 16) continue;
            place[i] = number(doc.shaders[i].blob);
            if (place[i] < 0) continue;
            ExeShader& s = all.shaders[static_cast<size_t>(place[i])];
            if (!s.slots.empty()) continue;   // its first material names them
            for (const AmatViewSamplerBind& t : doc.shaders[i].samplers) {
                ExeShaderSlot slot{static_cast<int>(t.texture_slot), "", -1};
                if (t.texture_index < doc.texture_slots.size()) slot.name = doc.texture_slots[t.texture_index].name;
                else if (t.texture_index < 256) slot.engine = static_cast<int>(t.texture_index);
                s.slots.push_back(std::move(slot));
            }
        }
        const auto add = [&](int shader, ExeShaderPass pass) {
            if (shader < 0) return;
            auto& list = all.shaders[static_cast<size_t>(shader)].passes;
            const bool known = std::ranges::any_of(list, [&](const ExeShaderPass& p) {
                return p.name == pass.name && p.render_state == pass.render_state && p.flags == pass.flags && p.variant == pass.variant && p.partner == pass.partner;
            });
            if (!known) list.push_back(std::move(pass));
        };
        for (const AmatViewTechnique& t : doc.techniques)
            for (const AmatViewPass& p : t.passes)
                for (const AmatViewEffect& e : p.effects) {
                    const int pixel = e.pixel_shader < place.size() ? place[e.pixel_shader] : -1;
                    for (const AmatViewEffect::Vs& v : e.vertex_shaders) {
                        const int vertex = v.shader < place.size() ? place[v.shader] : -1;
                        ExeShaderPass pass{e.name, e.render_state, e.pass_flags, static_cast<int>(v.variant), vertex, m};
                        add(pixel, pass);
                        pass.partner = pixel;
                        add(vertex, std::move(pass));
                    }
                }
    }
}

std::vector<ShaderUse> uses_of(std::span<const Rule> rules, const std::vector<std::string>& names) {
    std::vector<ShaderUse> out;
    for (const Rule& r : rules) {
        ShaderUse u{r.label, {}};
        for (const std::string& x : names)
            if (std::ranges::any_of(r.names, [&](std::string_view n) { return says(n, x); }) && std::ranges::find(u.names, x) == u.names.end())
                u.names.push_back(x);
        if (!u.names.empty()) out.push_back(std::move(u));
    }
    return out;
}

} // namespace

const char* exe_shader_kind_name(ExeShaderKind kind) {
    return kind == ExeShaderKind::Vertex ? "vertex" : kind == ExeShaderKind::Pixel ? "pixel" : "compute";
}

ShaderBlobs find_shader_blobs(Bytes b) {
    ShaderBlobs out;
    const uint8_t* d = b.data();
    for (size_t i = 0; i + 16 <= b.size(); ++i) {
        ShaderBlob s;
        if (d[i + 1] != 'S' || d[i + 2] != 'H' || !kind_of(d[i], s.kind)) continue;
        const auto w = walk_blob(b, i);
        if (!w) continue;
        s.at = i;
        s.size = w->size;
        if (w->dxbc) out.shaders.push_back(s);
        else ++out.other;
        i += w->size - 1;
    }
    return out;
}

bool same_shader(Bytes a, Bytes b) {
    if (a.size() < 16 || b.size() < 16) return false;
    const auto x = identity(a), y = identity(b);
    return std::ranges::equal(x.first, y.first) && std::ranges::equal(x.second, y.second);
}

std::vector<ShaderUse> shader_uses(const std::vector<AmatViewUniform>& uniforms) {
    std::vector<std::string> names;
    for (const AmatViewUniform& u : uniforms) names.push_back(u.name);
    return uses_of(kRules, names);
}

std::vector<ShaderUse> pass_uses(const std::vector<ExeShaderPass>& passes, const std::vector<ExeShaderSlot>& slots) {
    std::vector<std::string> names, textures;
    for (const ExeShaderPass& p : passes) names.push_back(p.name);
    for (const ExeShaderSlot& s : slots) textures.push_back(s.name);
    std::vector<ShaderUse> out = passes.empty() ? std::vector<ShaderUse>() : uses_of(kSlotRules, textures);
    std::vector<ShaderUse> by_pass = uses_of(kPassRules, names);
    // One for the main drawing that also serves the other ways to draw is for the main drawing.
    constexpr size_t kMost = 3;
    if (!by_pass.empty() && by_pass[0].label == kMain) {
        if (by_pass.size() > kMost) by_pass.resize(1);
        std::erase_if(by_pass, [](const ShaderUse& u) { return u.label == kNoLight; });
        if (!out.empty()) by_pass.erase(by_pass.begin());   // the textures say more than "base"
    }
    if (by_pass.size() > kMost) by_pass.resize(kMost);
    out.insert(out.end(), std::make_move_iterator(by_pass.begin()), std::make_move_iterator(by_pass.end()));
    return out;
}

std::string exe_shader_use(const ExeShader& s) { return shader_uses_label(s.uses.empty() ? s.pass_uses : s.uses); }

std::string exe_pass_names(const ExeShader& s, size_t most) {
    std::vector<std::string> names;
    for (const ExeShaderPass& p : s.passes)
        if (!p.name.empty() && std::ranges::find(names, p.name) == names.end()) names.push_back(p.name);
    const size_t n = names.size();
    if (n > most) names.resize(most);
    return joined(names) + (n > most ? " and " + std::to_string(n - most) + " more" : "");
}

std::string shader_uses_label(const std::vector<ShaderUse>& uses) {
    std::vector<std::string> labels;
    for (const ShaderUse& u : uses) labels.push_back(u.label);
    return joined(labels);
}

ExeShaders read_exe_shaders(Bytes b, const nlohmann::json* tpl) {
    ExeShaders out;
    std::vector<std::pair<size_t, size_t>> materials;
    for (size_t i = 0; i + 16 <= b.size(); ++i) {
        const uint8_t c = b[i];
        if (c == 'P') {
            if (const size_t size = material_size(b, i)) materials.push_back({i, i + size});
        } else if (c == kPng[0]) {
            ExePicture p;
            if (read_png(b, i, p)) {
                i += p.png.size() - 1;
                out.pictures.push_back(std::move(p));
            }
        }
    }
    out.materials = materials.size();

    const ShaderBlobs blobs = find_shader_blobs(b);
    out.found = blobs.shaders.size();
    out.other = blobs.other;
    std::unordered_multimap<uint64_t, uint32_t> seen;
    std::unordered_map<std::string, int> ids;
    size_t m = 0;
    for (const ShaderBlob& s : blobs.shaders) {
        const Bytes blob = b.subspan(s.at, s.size);
        const uint64_t hash = hash_of(blob);
        ExeShader* shader = nullptr;
        for (auto [it, end] = seen.equal_range(hash); it != end && !shader; ++it)
            if (same_shader(out.shaders[it->second].view.blob, blob)) shader = &out.shaders[it->second];
        if (!shader) {
            seen.emplace(hash, static_cast<uint32_t>(out.shaders.size()));
            shader = &out.shaders.emplace_back();
            shader->kind = s.kind;
            shader->view.index = static_cast<int>(out.shaders.size()) - 1;
            shader->view.blob.assign(blob.begin(), blob.end());
            read_shader_blob(shader->view);
            if (s.kind == ExeShaderKind::Compute) shader->view.stage = model::AmatShaderStage::Unknown;
            shader->uses = shader_uses(shader->view.uniforms);
            shader->id = code_id(shader->code());
            if (const int copy = ++ids[shader->id]; copy > 1) shader->id += "-" + std::to_string(copy);
        }
        shader->places.push_back(s.at);
        while (m < materials.size() && materials[m].second <= s.at) ++m;
        if (m < materials.size() && s.at >= materials[m].first) ++shader->in_materials;
    }
    if (tpl) {
        read_passes(out, b, materials, *tpl, [&](Bytes blob) {
            for (auto [it, end] = seen.equal_range(hash_of(blob)); it != end; ++it)
                if (same_shader(out.shaders[it->second].view.blob, blob)) return static_cast<int>(it->second);
            return -1;
        });
        for (ExeShader& s : out.shaders) s.pass_uses = pass_uses(s.passes, s.slots);
    }
    if (out.shaders.empty()) out.error = "There are no shaders in this file.";
    return out;
}

ExeShaders read_exe_shaders(const std::filesystem::path& program, const nlohmann::json* tpl) {
    ExeShaders out;
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(program, ec);
    std::ifstream in;
    if (!ec) in.open(program, std::ios::binary);
    if (ec || !in) {
        out.error = "This file cannot be opened.";
        return out;
    }
    if (size > kMaxProgram) {
        out.error = "This file is too big to be the game's program.";
        return out;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        out.error = "This file could not be read to its end.";
        return out;
    }
    return read_exe_shaders(Bytes(bytes), tpl);
}

std::filesystem::path game_program_beside(const std::filesystem::path& dat) {
    if (dat.empty()) return {};
    std::filesystem::path p = dat.parent_path() / L"Gw2-64.exe";
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec) ? p : std::filesystem::path();
}

ExeShaderMatcher::ExeShaderMatcher(const ExeShaders& shaders) : shaders_(&shaders) {
    for (uint32_t i = 0; i < shaders.shaders.size(); ++i) by_hash_.emplace(hash_of(shaders.shaders[i].view.blob), i);
}

std::vector<ExeShaderMatcher::Hit> ExeShaderMatcher::find(Bytes file) const {
    std::vector<Hit> out;
    const ShaderBlobs blobs = find_shader_blobs(file);
    for (size_t k = 0; k < blobs.shaders.size(); ++k) {
        const Bytes blob = file.subspan(blobs.shaders[k].at, blobs.shaders[k].size);
        for (auto [it, end] = by_hash_.equal_range(hash_of(blob)); it != end; ++it)
            if (same_shader(shaders_->shaders[it->second].view.blob, blob)) out.push_back({it->second, static_cast<int>(k)});
    }
    return out;
}

std::vector<std::string> exe_shader_names(const ExeShader& s, bool textures) {
    std::vector<std::string> out;
    for (const AmatViewUniform& u : s.view.uniforms)
        if (u.sampler() == textures && std::ranges::find(out, u.name) == out.end()) out.push_back(u.name);
    return out;
}

std::vector<std::string> exe_shader_words(const std::string& typed) {
    std::vector<std::string> words;
    std::istringstream in(lower(typed));
    for (std::string w; in >> w;) words.push_back(std::move(w));
    return words;
}

bool exe_shader_has(const ExeShader& s, const std::vector<std::string>& words) {
    if (words.empty()) return true;
    const std::string text = lower(std::string(exe_shader_kind_name(s.kind)) + " " + s.id + " " + exe_shader_use(s) + " " + exe_pass_names(s, 100) + " " +
                                   joined(exe_shader_names(s, false)) + " " + joined(exe_shader_names(s, true)) + " " + joined(inputs_of(s)));
    return std::ranges::all_of(words, [&](const std::string& w) { return text.find(w) != std::string::npos; });
}

std::string exe_shader_text(const ExeShader& s) {
    const std::vector<std::string> values = exe_shader_names(s, false), textures = exe_shader_names(s, true);
    std::string t = std::string("// ") + exe_shader_kind_name(s.kind) + " shader " + s.id + ", from the game's program file\n";
    if (!s.uses.empty()) t += "// Likely use: " + shader_uses_label(s.uses) + " (a guess from the names)\n";
    else if (!s.pass_uses.empty()) t += "// Likely use: " + shader_uses_label(s.pass_uses) + " (a guess from the names of its passes)\n";
    if (!s.passes.empty()) t += "// Passes in the program's own shader files: " + exe_pass_names(s, 100) + "\n";
    t += "// Values: " + joined(values, "none") + "\n// Textures: " + joined(textures, "none") + "\n";
    std::string why;
    const std::string listing = shader_disassembly(s.view, nullptr, &why);
    return t + (listing.empty() ? "// " + why + "\n" : listing);
}

std::string exe_shader_file_name(const ExeShader& s) { return std::string(exe_shader_kind_name(s.kind)) + "_" + s.id; }

ExeShaderSave save_exe_shaders(const ExeShaders& all, const std::vector<uint32_t>& which, bool pictures,
                               const std::filesystem::path& folder, const std::function<bool(size_t)>& step) {
    ExeShaderSave r;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        r.error = "The folder could not be made.";
        return r;
    }
    const auto write = [&](const std::string& name, const void* data, size_t size) {
        std::string why;
        if (core::write_atomic(folder / name, data, size, why)) return ++r.files, true;
        r.error = name + " could not be saved: " + why;
        return false;
    };
    std::string table = "id\tkind\tlikely use\ttimes in the program\tbytes\tinstructions\tinputs\tvalues\ttextures\n";
    for (const uint32_t i : which) {
        if (i >= all.shaders.size()) continue;
        const ExeShader& s = all.shaders[i];
        const std::string name = exe_shader_file_name(s), text = exe_shader_text(s);
        if (!write(name + ".dxbc", s.code().data(), s.code().size()) || !write(name + ".txt", text.data(), text.size())) return r;
        table += s.id + "\t" + exe_shader_kind_name(s.kind) + "\t" + exe_shader_use(s) + "\t" + std::to_string(s.places.size()) +
                 "\t" + std::to_string(s.code().size()) + "\t" + (s.view.instructions < 0 ? "" : std::to_string(s.view.instructions)) +
                 "\t" + joined(inputs_of(s)) + "\t" + joined(exe_shader_names(s, false)) + "\t" + joined(exe_shader_names(s, true)) + "\n";
        ++r.shaders;
        if (step && !step(r.shaders)) {
            r.error = "Stopped.";
            return r;
        }
    }
    if (!which.empty() && !write("shaders.txt", table.data(), table.size())) return r;
    for (size_t i = 0; pictures && i < all.pictures.size(); ++i) {
        const ExePicture& p = all.pictures[i];
        const std::string name = "picture_" + std::to_string(i + 1) + "_" + std::to_string(p.width) + "x" + std::to_string(p.height) + ".png";
        if (!write(name, p.png.data(), p.png.size())) return r;
        ++r.pictures;
    }
    return r;
}

} // namespace castlemist::extract
