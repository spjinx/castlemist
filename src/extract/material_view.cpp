/// @file
/// @brief The material viewer's reading side (castlemist/extract/material_view.h):
///        an AMAT read whole, its shaders' blobs taken apart, and the disassembly.

#include "castlemist/extract/material_view.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>

#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3dcommon.h>

#include "castlemist/core/packfile.h"
#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::extract {
namespace {

namespace cm = castlemist::model;
namespace dx = castlemist::dxbc;

uint32_t rd32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

} // namespace

bool dxbc_container_valid(const uint8_t* d, size_t n) {
    constexpr size_t header = 32;
    if (n < header || std::memcmp(d, "DXBC", 4) != 0 || rd32(d + 24) != n) return false;
    const size_t count = rd32(d + 28);
    std::array<std::pair<size_t, size_t>, 64> spans;
    if (!count || count > spans.size() || count > (n - header) / 4) return false;
    const size_t table_end = header + 4 * count;
    for (size_t i = 0; i < count; ++i) {
        const size_t off = rd32(d + header + 4 * i);
        if (off < table_end || off > n || n - off < 8) return false;
        const size_t bytes = rd32(d + off + 4);
        if (bytes > n - off - 8) return false;
        spans[i] = {off, off + 8 + bytes};
    }
    std::sort(spans.begin(), spans.begin() + count);
    for (size_t i = 1; i < count; ++i)
        if (spans[i].first < spans[i - 1].second) return false;
    return true;
}

namespace {

std::string hex(uint64_t v, int digits = 0) {
    char b[32];
    std::snprintf(b, sizeof b, "0x%0*llX", digits, static_cast<unsigned long long>(v));
    return b;
}

void join(std::string& out, const std::string& part) {
    if (part.empty()) return;
    if (!out.empty()) out += ", ";
    out += part;
}

// bgfx's s_attribToId (vertexlayout.cpp): the ids a shader blob lists its
// vertex attributes by.
const char* attrib_name(uint16_t id) {
    switch (id) {
        case 0x0001: return "Position";
        case 0x0002: return "Normal";
        case 0x0003: return "Tangent";
        case 0x0004: return "Bitangent";
        case 0x0005: return "Color0";
        case 0x0006: return "Color1";
        case 0x0018: return "Color2";
        case 0x0019: return "Color3";
        case 0x000e: return "Indices";
        case 0x000f: return "Weight";
        case 0x0010: return "TexCoord0";
        case 0x0011: return "TexCoord1";
        case 0x0012: return "TexCoord2";
        case 0x0013: return "TexCoord3";
        case 0x0014: return "TexCoord4";
        case 0x0015: return "TexCoord5";
        case 0x0016: return "TexCoord6";
        case 0x0017: return "TexCoord7";
        default: return nullptr;
    }
}

const char* component_type(uint32_t t) {
    switch (t) {
        case 1: return "uint";
        case 2: return "int";
        case 3: return "float";
        default: return "?";
    }
}

std::vector<AmatViewSignature> signature(const std::vector<dx::SigElement>& in) {
    std::vector<AmatViewSignature> out;
    for (const dx::SigElement& e : in) {
        AmatViewSignature s;
        s.semantic = e.semantic;
        if (e.semanticIndex) s.semantic += std::to_string(e.semanticIndex);
        s.reg = e.reg;
        s.mask = dx::componentMaskString(e.mask);
        s.type = component_type(e.componentType);
        out.push_back(std::move(s));
    }
    return out;
}

// The DXBC container's STAT chunk: its first DWORD is the instruction count
// D3D reports. 0 when the chunk is not there.
bool stat_instructions(const uint8_t* d, size_t n, int& count) {
    if (n < 32 || std::memcmp(d, "DXBC", 4) != 0) return false;
    const uint32_t chunks = rd32(d + 28);
    if (chunks > 64 || 32 + 4ull * chunks > n) return false;
    for (uint32_t i = 0; i < chunks; ++i) {
        const uint32_t off = rd32(d + 32 + 4 * i);
        if (off + 12ull > n) continue;
        if (std::memcmp(d + off, "STAT", 4) == 0 && rd32(d + off + 4) >= 4) {
            count = static_cast<int>(rd32(d + off + 8));
            return true;
        }
    }
    return false;
}

std::string profile_of(const dx::Program& p) {
    static const char* kStage[] = {"ps", "vs", "gs", "hs", "ds", "cs"};
    if (!p.ok || p.programType > 5) return {};
    return std::string(kStage[p.programType]) + "_" + std::to_string(p.major) + "_" + std::to_string(p.minor);
}

const char* blend_factor(uint32_t f) {
    static const char* k[] = {"0", "zero", "one", "src-colour", "inv-src-colour", "src-alpha", "inv-src-alpha",
                              "dst-alpha", "inv-dst-alpha", "dst-colour", "inv-dst-colour", "src-alpha-sat",
                              "factor", "inv-factor"};
    return f < sizeof(k) / sizeof(k[0]) ? k[f] : "?";
}

const char* blend_equation(uint32_t e) {
    static const char* k[] = {"add", "sub", "revsub", "min", "max"};
    return e < 5 ? k[e] : "?";
}

// ----------------------------------------------------------- d3dcompiler --

using DisassembleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, UINT, LPCSTR, ID3DBlob**);

DisassembleFn d3d_disassemble() {
    static std::once_flag once;
    static DisassembleFn fn = nullptr;
    std::call_once(once, [] {
        // The system's copy only (System32), never one from the working folder.
        HMODULE h = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!h) return;
        fn = reinterpret_cast<DisassembleFn>(reinterpret_cast<void*>(GetProcAddress(h, "D3DDisassemble")));
        if (!fn) FreeLibrary(h);
    });
    return fn;
}

std::string own_listing(const dx::Program& p) {
    std::string s = profile_of(p) + "\n";
    for (const dx::Instruction& ins : p.code) {
        if (ins.opcode == dx::kCustomData) {
            s += "// (custom data block, " + std::to_string(ins.length) + " dwords)\n";
            continue;
        }
        s += dx::instructionString(ins);
        if (ins.decl && !ins.payload.empty() && ins.ops.empty()) s += " " + std::to_string(ins.payload[0]);
        s += "\n";
    }
    for (const std::string& u : p.unhandled) s += "// stopped: " + u + "\n";
    return s;
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string render_state_label(uint64_t st) {
    if (st == 0) return "default";
    std::string out;
    const uint32_t blend = static_cast<uint32_t>((st >> 12) & 0xffff);
    if (blend) {
        const uint32_t sr = blend & 0xf, dr = (blend >> 4) & 0xf, sa = (blend >> 8) & 0xf, da = (blend >> 12) & 0xf;
        std::string b = std::string("blend ") + blend_factor(sr) + ", " + blend_factor(dr);
        if (sa != sr || da != dr) b += std::string(" / alpha ") + blend_factor(sa) + ", " + blend_factor(da);
        join(out, b);
    }
    const uint32_t eq = static_cast<uint32_t>((st >> 28) & 0x3f);
    if (eq) {
        const uint32_t rgb = eq & 7, a = (eq >> 3) & 7;
        std::string e = std::string("equation ") + blend_equation(rgb);
        if (a != rgb) e += std::string(" / ") + blend_equation(a);
        join(out, e);
    }
    const uint32_t wr = static_cast<uint32_t>(st & 0xf);
    if (wr) {
        std::string w = "write ";
        if (wr & 1) w += 'r';
        if (wr & 2) w += 'g';
        if (wr & 4) w += 'b';
        if (wr & 8) w += 'a';
        join(out, w);
    }
    if (st & (1ull << 38)) join(out, "write depth");
    if (const uint32_t dt = static_cast<uint32_t>((st >> 4) & 0xf)) {
        static const char* k[] = {"", "less", "lequal", "equal", "gequal", "greater", "notequal", "never", "always"};
        join(out, std::string("depth ") + (dt < 9 ? k[dt] : "?"));
    }
    if (const uint32_t c = static_cast<uint32_t>((st >> 36) & 3)) join(out, c == 1 ? "cull cw" : c == 2 ? "cull ccw" : "cull ?");
    if (st & (1ull << 39)) join(out, "front ccw");
    if (st & (1ull << 34)) join(out, "blend independent");
    if (st & (1ull << 35)) join(out, "alpha to coverage");
    if (const uint32_t ar = static_cast<uint32_t>((st >> 40) & 0xff)) join(out, "alpha ref " + std::to_string(ar));
    if (const uint32_t pt = static_cast<uint32_t>((st >> 48) & 7)) {
        static const char* k[] = {"", "tristrip", "lines", "linestrip", "points"};
        join(out, pt < 5 ? k[pt] : "primitive ?");
    }
    const uint64_t known = 0xf | (0xffffull << 12) | (0x3full << 28) | (1ull << 38) | (0xfull << 4) | (3ull << 36) |
                           (1ull << 39) | (1ull << 34) | (1ull << 35) | (0xffull << 40) | (7ull << 48);
    if (const uint64_t rest = st & ~known) join(out, "other " + hex(rest));
    return out;
}

std::string pass_flags_label(uint32_t f) {
    std::string out;
    // docs/research/gw2-amat-draw-state.md, "shaderPassFlags, consolidated".
    if (f & 0x0001) join(out, "cull ccw");
    if (f & 0x0002) join(out, "cull cw");
    if (f & 0x0004) join(out, "no colour");
    if (f & 0x0008) join(out, "no rgb");
    if (f & 0x0010) join(out, "force lequal");
    if (f & 0x0020) join(out, "no depth test");
    if (f & 0x0040) join(out, "no depth write");
    if (f & 0x2000) join(out, "revsub");
    if (f & 0x4000) join(out, "no alpha");
    if (f & 0x8000) join(out, "depth bias");
    if (f & 0x40000) join(out, "instanced");
    if (const uint32_t rest = f & ~0x4E07Fu) join(out, "other " + hex(rest));
    return out;
}

std::string uniform_type_label(const AmatViewUniform& u) {
    std::string t;
    switch (u.type) {
        case 0: t = "sampler"; break;
        case 2: t = "vec4"; break;
        case 3: t = "mat3"; break;
        case 4: t = "mat4"; break;
        default: t = "type " + std::to_string(u.type); break;
    }
    if (u.num > 1) t += "[" + std::to_string(u.num) + "]";
    return t;
}

std::string uniform_register_label(const AmatViewUniform& u) {
    if (u.sampler()) return "s" + std::to_string(u.reg_index);
    const int first = u.reg_index / 16;
    if (u.reg_count <= 1) return "cb0[" + std::to_string(first) + "]";
    return "cb0[" + std::to_string(first) + ".." + std::to_string(first + u.reg_count - 1) + "]";
}

// ----------------------------------------------------------- shader blob --

void read_shader_blob(AmatViewShader& s) {
    const uint8_t* d = s.blob.data();
    const size_t n = s.blob.size();
    s.uniforms.clear();
    s.attributes.clear();
    s.inputs.clear();
    s.outputs.clear();
    s.profile.clear();
    s.bgfx_version = -1;
    s.instructions = -1;
    s.instructions_from_stat = false;
    s.decode_complete = false;
    s.dxbc_offset = s.dxbc_size = 0;
    s.cbuffer_size = 0;
    s.container_proven = false;
    s.stage = cm::amatShaderStage(s.blob, s.pixel_field);
    if (n < 8 || (d[0] != 'V' && d[0] != 'F' && d[0] != 'C') || d[1] != 'S' || d[2] != 'H') {
        char b[64];
        std::snprintf(b, sizeof b, "unknown (starts %02X %02X %02X %02X)", n > 0 ? d[0] : 0, n > 1 ? d[1] : 0,
                      n > 2 ? d[2] : 0, n > 3 ? d[3] : 0);
        s.container = n ? b : "empty";
        return;
    }
    // bgfx's reader (renderer_d3d11.cpp ShaderD3D11::create): magic, hashIn,
    // hashOut (v6+), the uniform table, the code size, the code, one zero byte,
    // the attribute ids and the constant buffer size.
    s.bgfx_version = d[3];
    size_t p = 4 + 4;
    if (s.bgfx_version >= 6) p += 4;
    bool ok = p + 2 <= n;
    const uint16_t count = ok ? rd16(d + p) : 0;
    p += 2;
    for (uint16_t i = 0; ok && i < count; ++i) {
        if (p >= n) { ok = false; break; }
        const size_t nl = d[p++];
        if (p + nl + 6 > n) { ok = false; break; }
        AmatViewUniform u;
        u.name.assign(reinterpret_cast<const char*>(d + p), nl);
        p += nl;
        const uint8_t type = d[p++];
        u.type = type & 0x0f;
        u.flags = type & 0xf0;
        u.num = d[p++];
        u.reg_index = rd16(d + p);
        u.reg_count = rd16(d + p + 2);
        p += 4;
        if (s.bgfx_version >= 8) p += 2;   // texInfo
        if (s.bgfx_version >= 10) p += 2;  // texFormat
        if (p > n) { ok = false; break; }
        s.uniforms.push_back(std::move(u));
    }
    const std::string kind = d[0] == 'V' ? "VSH" : d[0] == 'F' ? "FSH" : "CSH";
    s.container = "bgfx " + kind + " v" + std::to_string(s.bgfx_version);
    if (!ok || p + 4 > n) { s.container += " (uniform table cut short)"; return; }
    const uint32_t code = rd32(d + p);
    p += 4;
    if (code > n - p) { s.container += " (code runs past the blob)"; return; }
    s.dxbc_offset = p;
    s.dxbc_size = code;
    p += code;
    // The trailer. bgfx skips one byte after the code, then reads the attributes.
    bool trailer = p + 1 + 1 <= n;
    if (trailer) {
        p += 1;
        const uint8_t attrs = d[p++];
        if (p + 2ull * attrs + 2 > n) {
            trailer = false;
        } else {
            for (uint8_t i = 0; i < attrs; ++i) {
                const uint16_t id = rd16(d + p + 2 * i);
                const char* nm = attrib_name(id);
                s.attributes.push_back(nm ? nm : "attribute " + hex(id, 4));
            }
            p += 2ull * attrs;
            s.cbuffer_size = rd16(d + p);
            p += 2;
        }
    }
    const bool magic = code >= 4 && std::memcmp(d + s.dxbc_offset, "DXBC", 4) == 0;
    s.container += magic ? " \xC2\xB7 DXBC" : " \xC2\xB7 unknown code";
    if (!magic) return;
    if (!dxbc_container_valid(d + s.dxbc_offset, code)) {
        s.container += " (invalid container)";
        return;
    }
    s.container_proven = trailer && p == n;

    const dx::Program prog = dx::decode(d + s.dxbc_offset, s.dxbc_size);
    s.profile = profile_of(prog);
    s.decode_complete = prog.complete;
    s.inputs = signature(prog.isgn);
    s.outputs = signature(prog.osgn);
    int stat = 0;
    if (stat_instructions(d + s.dxbc_offset, s.dxbc_size, stat)) {
        s.instructions = stat;
        s.instructions_from_stat = true;
    } else if (prog.ok) {
        int k = 0;
        for (const dx::Instruction& ins : prog.code)
            if (!ins.decl && ins.opcode != dx::kCustomData) ++k;
        s.instructions = k;
    }
}

// ------------------------------------------------------------ whole file --

AmatView read_material(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl) {
    AmatView doc;
    if (!castlemist::core::is_packfile(bytes, "AMAT")) {
        doc.error = "not a shader file (AMAT)";
        return doc;
    }
    cm::AmatHeader h;
    cm::AmatTree t;
    try {
        cm::Extractor x(bytes, tpl);
        h = x.extractAmatHeader();
        t = x.extractAmatTree();
    } catch (const std::exception& e) {
        doc.error = e.what();
        return doc;
    }
    for (const auto& c : h.chunks) {
        doc.chunks.push_back({c.fourcc, c.version, c.size});
        if (c.fourcc == "BGFX" && doc.bgfx_version < 0) doc.bgfx_version = c.version;
        if (c.fourcc == "GRMT" && doc.grmt_version < 0) doc.grmt_version = c.version;
    }
    doc.has_grmt = h.hasGrmt;
    doc.tex_array_range = h.texArrayRange;
    doc.tex_count = h.texCount;
    doc.sort_order = h.sortOrder;
    doc.sort_tri = h.sortTri;
    doc.proc_anim = h.procAnim;
    doc.flags = h.flags;
    doc.debug_flags = h.debugFlags;
    for (size_t i = 0; i < h.texTokens.size(); ++i) {
        AmatViewTextureSlot slot;
        slot.token = h.texTokens[i];
        slot.name = cm::labelName64(slot.token);
        if (i < h.toolTextures.size()) slot.tool_name = h.toolTextures[i].name;
        doc.texture_slots.push_back(std::move(slot));
    }
    doc.tool_description = h.toolDescription;
    for (const auto& c : h.toolConstants) {
        AmatViewToolConstant k;
        k.token = c.token;
        k.name = c.displayName.empty() ? cm::decodeToken23(c.token) : c.displayName;
        std::copy(std::begin(c.defaultValue), std::end(c.defaultValue), std::begin(k.value));
        doc.tool_constants.push_back(std::move(k));
    }
    doc.second_binary_field = h.secondBinaryField;
    doc.sampler_states = std::move(t.samplerStates);

    for (size_t i = 0; i < t.shaders.size(); ++i) {
        cm::AmatShaderRaw& raw = t.shaders[i];
        AmatViewShader s;
        s.index = static_cast<int>(i);
        s.pixel_field = raw.isPixelShaderRaw;
        s.blob = std::move(raw.dx11Shader.data);
        for (uint32_t tok : raw.dx11Shader.constants) s.constant_names.push_back(cm::decodeToken23(tok));
        for (const cm::AmatSamplerBind& b : raw.dx11Shader.samplers) {
            AmatViewSamplerBind m;
            m.token = b.token;
            m.name = cm::labelName64(b.token);
            m.state_index = b.stateIndex;
            m.texture_index = b.textureIndex;
            m.texture_slot = b.textureSlot;
            s.samplers.push_back(std::move(m));
        }
        if (i < h.secondBinarySizes.size()) s.second_binary_size = h.secondBinarySizes[i];
        read_shader_blob(s);
        switch (s.stage) {
            case cm::AmatShaderStage::Vertex: ++doc.vertex_shaders; break;
            case cm::AmatShaderStage::Pixel: ++doc.pixel_shaders; break;
            case cm::AmatShaderStage::Unknown: ++doc.unknown_shaders; break;
        }
        doc.shaders.push_back(std::move(s));
    }

    for (size_t ti = 0; ti < t.techniques.size(); ++ti) {
        const cm::AmatTechniqueRaw& rt = t.techniques[ti];
        AmatViewTechnique tech;
        tech.quality = rt.quality;
        tech.quality_name = cm::decodeToken23(rt.quality);
        for (size_t pi = 0; pi < rt.passes.size(); ++pi) {
            AmatViewPass pass;
            for (size_t ei = 0; ei < rt.passes[pi].effects.size(); ++ei) {
                const cm::AmatEffectRaw& re = rt.passes[pi].effects[ei];
                AmatViewEffect e;
                e.token = re.token;
                e.name = cm::labelName64(re.token);
                e.render_state = re.renderState;
                e.pass_flags = re.shaderPassFlags;
                e.pixel_shader = re.pixelShaderIndex;
                const AmatViewShaderUse at{static_cast<int>(ti), static_cast<int>(pi), static_cast<int>(ei), -1};
                if (re.pixelShaderIndex < doc.shaders.size()) doc.shaders[re.pixelShaderIndex].users.push_back(at);
                for (const cm::AmatVsVariantRaw& v : re.vertexShaderVariants) {
                    e.vertex_shaders.push_back({v.variant, v.vertexShaderIndex});
                    AmatViewShaderUse u = at;
                    u.variant = static_cast<int>(v.variant);
                    if (v.vertexShaderIndex < doc.shaders.size()) doc.shaders[v.vertexShaderIndex].users.push_back(u);
                }
                pass.effects.push_back(std::move(e));
                ++doc.effects;
            }
            tech.passes.push_back(std::move(pass));
        }
        doc.techniques.push_back(std::move(tech));
    }
    if (!t.error.empty()) doc.error = t.error;
    return doc;
}

// ----------------------------------------------------------- disassembly --

std::string annotate_disassembly(const std::string& listing, const std::vector<AmatViewUniform>& uniforms) {
    auto name_at = [&](int reg) -> const std::string* {
        for (const AmatViewUniform& u : uniforms) {
            if (u.sampler()) continue;
            const int first = u.reg_index / 16;
            if (reg >= first && reg < first + std::max(1, u.reg_count)) return &u.name;
        }
        return nullptr;
    };
    std::string out;
    out.reserve(listing.size() + listing.size() / 8);
    size_t pos = 0;
    while (pos < listing.size()) {
        size_t end = listing.find('\n', pos);
        if (end == std::string::npos) end = listing.size();
        std::string line = listing.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string names;
        const bool decl = line.find("dcl_") != std::string::npos;
        const bool comment = line.find("//") != std::string::npos;
        if (!decl && !comment) {
            for (size_t k = line.find("cb0["); k != std::string::npos; k = line.find("cb0[", k + 4)) {
                if (k > 0 && (std::isalnum(static_cast<unsigned char>(line[k - 1])) || line[k - 1] == '_')) continue;
                size_t q = k + 4;
                int reg = 0, digits = 0;
                while (q < line.size() && std::isdigit(static_cast<unsigned char>(line[q]))) { reg = reg * 10 + (line[q] - '0'); ++q; ++digits; }
                if (!digits || q >= line.size() || line[q] != ']') continue;
                if (const std::string* nm = name_at(reg)) {
                    if (names.find(*nm) == std::string::npos) join(names, *nm);
                }
            }
        }
        out += line;
        if (!names.empty()) out += "  // " + names;
        out += '\n';
        pos = end + 1;
    }
    return out;
}

const char* shader_listing_note(ShaderListingStatus status) {
    switch (status) {
        case ShaderListingStatus::D3D: return "D3DDisassemble (the system's d3dcompiler_47.dll)";
        case ShaderListingStatus::CompilerUnavailable:
            return "Castlemist's own listing (d3dcompiler_47.dll unavailable)";
        case ShaderListingStatus::CompilerRejected:
            return "Castlemist's own listing (D3DDisassemble rejected the bytecode)";
        case ShaderListingStatus::Unreadable: return "Unreadable DXBC bytecode";
    }
    return "";
}

std::string shader_disassembly(const AmatViewShader& s, ShaderListingStatus* status, std::string* why) {
    if (status) *status = ShaderListingStatus::Unreadable;
    if (why) why->clear();
    if (s.dxbc_size < 4 || s.dxbc_offset > s.blob.size() ||
        s.dxbc_size > s.blob.size() - s.dxbc_offset ||
        std::memcmp(s.blob.data() + s.dxbc_offset, "DXBC", 4) != 0) {
        if (why) *why = "This shader holds no DXBC bytecode to list.";
        return {};
    }
    const uint8_t* code = s.blob.data() + s.dxbc_offset;
    if (!dxbc_container_valid(code, s.dxbc_size)) {
        if (why) *why = "The DXBC container is truncated or has invalid chunk bounds.";
        return {};
    }
    ShaderListingStatus fallback = ShaderListingStatus::CompilerUnavailable;
    if (DisassembleFn fn = d3d_disassemble()) {
        ID3DBlob* blob = nullptr;
        const HRESULT hr = fn(code, s.dxbc_size, 0, nullptr, &blob);
        if (SUCCEEDED(hr) && blob) {
            std::string text(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize());
            blob->Release();
            while (!text.empty() && text.back() == '\0') text.pop_back();
            if (status) *status = ShaderListingStatus::D3D;
            return annotate_disassembly(text, s.uniforms);
        }
        if (blob) blob->Release();
        fallback = ShaderListingStatus::CompilerRejected;
    }
    const dx::Program prog = dx::decode(code, s.dxbc_size);
    if (!prog.ok) {
        if (why) *why = "The DXBC bytecode did not read.";
        return {};
    }
    if (status) *status = fallback;
    std::string head = std::string("// ") + shader_listing_note(fallback) + ". Literals are approximate.\n";
    return head + annotate_disassembly(own_listing(prog), s.uniforms);
}

} // namespace castlemist::extract
