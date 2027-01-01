/// @file
/// @brief An AMAT material file, read whole for the material viewer: the header
///        facts, the technique / pass / effect tree, and every shader with its
///        uniforms, signatures and bytecode facts.
/// @ingroup extract
///
/// Everything here is read from the file through the packfile template
/// (::castlemist::model::Extractor::extractAmatTree / extractAmatHeader), the
/// bgfx shader blob layout (bgfx's own renderer_d3d11.cpp reader, BSD-2) and the
/// DXBC container (castlemist/native/dxbc_ir.hpp). Nothing is guessed: a value
/// whose meaning is not proven says so (AmatViewShader::container_proven, the
/// "UNPROVEN" labels the viewer prints).
///
/// read_material() is pure and runs on any thread. shader_disassembly() loads
/// the system's d3dcompiler_47.dll at run time the first time it is called.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/native/amat_shader_stage.h"

namespace castlemist::extract {

/// One entry of a shader's bgfx uniform table.
struct AmatViewUniform {
    std::string name;
    int type = 0;          ///< bgfx UniformType: 0 sampler, 2 vec4, 3 mat3, 4 mat4
    int flags = 0;         ///< the type byte's high bits (0x10 fragment, 0x20 sampler, ...)
    int num = 0;           ///< array elements
    int reg_index = 0;     ///< byte offset in the constant buffer; for a sampler, its slot
    int reg_count = 0;     ///< vec4 registers
    bool sampler() const { return type == 0; }
};

/// One element of a DXBC input or output signature.
struct AmatViewSignature {
    std::string semantic;      ///< "TEXCOORD1", "SV_POSITION"
    uint32_t reg = 0;
    std::string mask;          ///< "xyz"
    std::string type;          ///< "float", "int", "uint"
};

/// A place in the tree that uses a shader.
struct AmatViewShaderUse {
    int technique = 0, pass = 0, effect = 0;
    int variant = -1;          ///< the vertex variant; -1 for the pixel shader
};

/// A texture the shader samples (AmatSamplerConstant).
struct AmatViewSamplerBind {
    uint64_t token = 0;
    std::string name;          ///< the token as the engine prints it
    uint32_t state_index = 0;
    uint32_t texture_index = 0;    ///< 0xFFFFFFFF: an engine texture, not a material slot
    uint32_t texture_slot = 0;
};

struct AmatViewShader {
    int index = 0;
    /// The stage from the bgfx magic, with the stored stage code as a fallback.
    model::AmatShaderStage stage = model::AmatShaderStage::Unknown;
    uint32_t pixel_field = 0;           ///< isPixelShader as stored
    std::vector<uint8_t> blob;          ///< the bgfx blob as stored (dx11Shader.data)
    /// "bgfx VSH v11 · DXBC" when both layers read; else what was found.
    std::string container;
    /// The blob is a bgfx shader whose uniform table, DXBC and trailer add up to
    /// its size exactly. False: the viewer labels the container UNPROVEN.
    bool container_proven = false;
    int bgfx_version = 0;
    size_t dxbc_offset = 0, dxbc_size = 0;
    std::string profile;                ///< "vs_5_0"; "" when no SHEX/SHDR read
    /// STAT's instruction count, else the decoded instructions (no declarations);
    /// -1 when neither is there.
    int instructions = -1;
    bool instructions_from_stat = false;
    bool decode_complete = false;       ///< dxbc::decode read every token
    std::vector<AmatViewUniform> uniforms;
    std::vector<AmatViewSignature> inputs, outputs;
    std::vector<std::string> attributes;    ///< the blob's vertex attributes: "Position", "TexCoord0"
    uint16_t cbuffer_size = 0;          ///< the blob's constant buffer size in bytes
    std::vector<std::string> constant_names;    ///< AmatShaderConstant tokens, decoded
    std::vector<AmatViewSamplerBind> samplers;
    std::vector<AmatViewShaderUse> users;
    uint32_t second_binary_size = 0;    ///< osxShader / pbrShader bytes
};

struct AmatViewEffect {
    uint64_t token = 0;
    std::string name;                   ///< the token as the engine prints it ("base")
    uint64_t render_state = 0;
    uint32_t pass_flags = 0;
    uint32_t pixel_shader = 0;
    struct Vs { uint32_t variant = 0, shader = 0; };
    std::vector<Vs> vertex_shaders;
};

struct AmatViewPass { std::vector<AmatViewEffect> effects; };

struct AmatViewTechnique {
    uint32_t quality = 0;               ///< token32
    std::string quality_name;           ///< "high"; "ultr" for ultra (trailing a is not stored)
    std::vector<AmatViewPass> passes;
};

struct AmatViewTextureSlot {
    uint64_t token = 0;
    std::string name;                   ///< the GRMT token ("diffuse")
    std::string tool_name;              ///< the TOOL chunk's texName when it has one
};

struct AmatViewToolConstant {
    std::string name;                   ///< displayName, else the token decoded
    uint32_t token = 0;
    float value[4] = {0, 0, 0, 0};
};

/// The whole file.
struct AmatView {
    std::string error;                  ///< why it did not read; "" when it did
    struct Chunk { std::string fourcc; uint16_t version = 0; uint32_t size = 0; };
    std::vector<Chunk> chunks;
    int bgfx_version = -1;              ///< the BGFX chunk's version; -1 without one
    bool has_grmt = false;
    int grmt_version = -1;
    int tex_array_range = 0, tex_count = 0, sort_order = 0, sort_tri = 0, proc_anim = 0;
    uint32_t flags = 0, debug_flags = 0;
    std::vector<AmatViewTextureSlot> texture_slots;
    std::vector<uint32_t> sampler_states;
    std::vector<AmatViewTechnique> techniques;
    std::vector<AmatViewShader> shaders;
    std::string tool_description;
    std::vector<AmatViewToolConstant> tool_constants;
    std::string second_binary_field;    ///< "osxShader" / "pbrShader" / ""
    int vertex_shaders = 0, pixel_shaders = 0, unknown_shaders = 0, effects = 0;
    bool ok() const { return error.empty(); }
};

/// Reads @p bytes (a decompressed AMAT) with @p tpl (the packfile template).
AmatView read_material(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl);

/// The facts of one bgfx shader blob (container, uniforms, signatures, DXBC
/// facts); read_material() calls it for every shader. Public for the tests.
void read_shader_blob(AmatViewShader& shader);

/// A whole DXBC container of exactly @p size bytes: its chunks are inside and do not overlap.
bool dxbc_container_valid(const uint8_t* data, size_t size);

/// "default" for 0, else the bgfx state's parts: "blend src-alpha, inv-src-alpha",
/// "alpha ref 128", "cull cw", "write rgb", ... joined by ", ".
std::string render_state_label(uint64_t state);
/// The effect's shaderPassFlags spelled out (docs/research/gw2-amat-effect-selection.md):
/// "no colour", "no depth write", ...; "" for none.
std::string pass_flags_label(uint32_t flags);
/// bgfx UniformType as written in a shader: "sampler", "vec4", "mat3", "mat4".
std::string uniform_type_label(const AmatViewUniform& u);
/// Where a uniform lives: "cb0[9]", "cb0[1..4]", "s2".
std::string uniform_register_label(const AmatViewUniform& u);

enum class ShaderListingStatus { D3D, CompilerUnavailable, CompilerRejected, Unreadable };

/// The whole disassembly of @p shader. Castlemist's own listing is used when the
/// compiler is unavailable or rejects the shader. Empty, with @p why set, when
/// the bytecode is unreadable. Constant-buffer reads are annotated with names.
std::string shader_disassembly(const AmatViewShader& shader, ShaderListingStatus* status = nullptr,
                               std::string* why = nullptr);
const char* shader_listing_note(ShaderListingStatus status);

/// Adds "// <name>" to each line of @p listing that reads cb0[n], naming the
/// uniform that covers register n. Public for the tests.
std::string annotate_disassembly(const std::string& listing, const std::vector<AmatViewUniform>& uniforms);

} // namespace castlemist::extract
