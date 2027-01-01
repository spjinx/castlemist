/// @file
/// @brief Castlemist's own HLSL (detail/shaders.h) on the bgfx surface of "Game 1:1".

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

#include <bgfx/bgfx.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace castlemist::gw2bgfxview {

/// A constant of an own shader: its name for bgfx and its bytes in b0.
struct OwnConstant {
    const char* name;
    bgfx::UniformType::Enum type;   ///< Vec4 or Mat4
    uint16_t offset;
    uint8_t count = 1;
};

/// @p entry of @p hlsl in the container bgfx::createShader reads (version 6: ShaderD3D11::create
/// in bgfx's renderer_d3d11.cpp). Invalid when it does not compile; the reason goes to stderr.
/// @param attributes the vertex inputs, as bgfx numbers them; none for a pixel shader.
inline bgfx::ShaderHandle own_shader(const char* hlsl, const char* entry, bool vertex, std::initializer_list<OwnConstant> constants,
                                     std::initializer_list<uint16_t> attributes = {}) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, err;
    if (FAILED(D3DCompile(hlsl, std::strlen(hlsl), nullptr, nullptr, nullptr, entry, vertex ? "vs_5_0" : "ps_5_0", 0, 0, &code, &err))) {
        std::fprintf(stderr, "[gw2bgfx] %s: %s\n", entry, err ? static_cast<const char*>(err->GetBufferPointer()) : "no compiler output");
        return BGFX_INVALID_HANDLE;
    }
    std::string out;
    const auto put = [&](auto v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); };
    out += vertex ? "VSH" : "FSH";
    out += '\x06';
    put(uint32_t(0x4650544c));   // the varyings' hash, in and out: only has to match its partner's
    put(uint32_t(0x4650544c));
    put(uint16_t(constants.size()));
    uint16_t bytes = 0;
    for (const OwnConstant& c : constants) {
        const uint16_t vec4s = uint16_t((c.type == bgfx::UniformType::Mat4 ? 4 : 1) * c.count);
        put(uint8_t(std::strlen(c.name)));
        out += c.name;
        put(uint8_t(c.type));
        put(c.count);
        put(c.offset);
        put(vec4s);
        if (const uint16_t end = uint16_t(c.offset + vec4s * 16); end > bytes) bytes = end;
    }
    put(uint32_t(code->GetBufferSize()));
    out.append(static_cast<const char*>(code->GetBufferPointer()), code->GetBufferSize());
    put(uint8_t(0));
    put(uint8_t(attributes.size()));
    for (const uint16_t a : attributes) put(a);
    put(bytes);   // the constant buffer's
    return bgfx::createShader(bgfx::copy(out.data(), uint32_t(out.size())));
}

/// The program of @p vs and @p ps, which it lets go of; invalid when either is.
inline bgfx::ProgramHandle own_program(bgfx::ShaderHandle vs, bgfx::ShaderHandle ps) {
    bgfx::ProgramHandle p = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(vs) && bgfx::isValid(ps)) p = bgfx::createProgram(vs, ps, false);
    if (bgfx::isValid(vs)) bgfx::destroy(vs);
    if (bgfx::isValid(ps)) bgfx::destroy(ps);
    return p;
}

}  // namespace castlemist::gw2bgfxview
