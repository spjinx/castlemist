/// @file
/// @brief The shaders and pictures inside the game's own program file (Gw2-64.exe).
/// @ingroup extract
///
/// The program carries its shaders as plain bgfx blobs: nearly all inside whole AMAT files (the
/// materials' own and the engine's: sky, water, shadows, the picture effects), the compute ones
/// inside COMP files, a few loose. They are found by their form alone: the "VSH" / "FSH" / "CSH" magic, a uniform table that
/// reads, a DXBC container that adds up and the blob's trailer. No address, section name or
/// program version is used, so the next game update still reads
/// (docs/research/gw2-exe-shaders.md).
///
/// The file is only read. Everything here is pure and runs on any thread.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/material_view.h"

namespace castlemist::extract {

enum class ExeShaderKind : uint8_t { Vertex = 0, Pixel = 1, Compute = 2 };
/// "vertex", "pixel", "compute".
const char* exe_shader_kind_name(ExeShaderKind kind);

/// One bgfx blob in a run of bytes.
struct ShaderBlob {
    size_t at = 0, size = 0;
    ExeShaderKind kind = ExeShaderKind::Vertex;
};
struct ShaderBlobs {
    std::vector<ShaderBlob> shaders;   ///< those for Direct3D, in file order
    size_t other = 0;                  ///< the same shaders for OpenGL and Vulkan: counted, not read
};
/// Every bgfx blob in @p bytes: a program, or a decompressed AMAT.
ShaderBlobs find_shader_blobs(std::span<const uint8_t> bytes);
/// The same shader: kind, names, registers, code and vertex attributes. The blob's
/// version, its two hashes and its constant buffer size may differ.
bool same_shader(std::span<const uint8_t> a, std::span<const uint8_t> b);

/// What a shader is for, as far as its names say so.
struct ShaderUse {
    std::string label;                  ///< "Water"
    std::vector<std::string> names;     ///< the names that say it: "wtrprmp", "wtrclrs"
};
/// Empty when no name proves anything. The most telling first.
std::vector<ShaderUse> shader_uses(const std::vector<AmatViewUniform>& uniforms);
/// "Water, Fog"; "" for none.
std::string shader_uses_label(const std::vector<ShaderUse>& uses);

/// A pass of one of the program's own material files that uses a shader. The material says which
/// vertex and pixel shader go together and how the result is put on the screen.
struct ExeShaderPass {
    std::string name;                   ///< "base", "blend", "depthshadow", as the material has it
    uint64_t render_state = 0;          ///< its bgfx word: the blending
    uint32_t flags = 0;                 ///< shaderPassFlags: what is written, culling, depth
    int variant = 0;                    ///< the vertex variant: 0 plain, 1 with bones, 3 many at once...
    int partner = -1;                   ///< the other shader of the pair, a place in ExeShaders::shaders
    uint32_t material = 0;              ///< which of the program's materials, in file order
};

/// What the program's material calls a texture the shader reads.
struct ExeShaderSlot {
    int slot = 0;                       ///< its register
    std::string name;                   ///< "diffuse", "wipecontrol"; "" for one the engine fills
    int engine = -1;                    ///< the engine's own number (34 light buffer, 35 depth...); -1 for the material's
};

struct ExeShader {
    /// The start of the code's SHA-256, "3F2A91BC": the same after a game update as long as
    /// the code is. A second shader with this code and other names has "-2" after it.
    std::string id;
    ExeShaderKind kind = ExeShaderKind::Vertex;
    AmatViewShader view;                ///< its blob, names, inputs, outputs and facts
    std::vector<ShaderUse> uses;
    std::vector<uint64_t> places;       ///< where it is in the file: one for each copy
    size_t in_materials = 0;            ///< the copies that are inside a built-in AMAT
    std::vector<ExeShaderPass> passes;  ///< each different one once; empty without the packfile template
    std::vector<ExeShaderSlot> slots;
    std::vector<ShaderUse> pass_uses;   ///< what the names of its passes and textures say
    std::span<const uint8_t> code() const { return {view.blob.data() + view.dxbc_offset, view.dxbc_size}; }
};

struct ExePicture {
    uint64_t at = 0;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> png;           ///< the whole PNG file
};

struct ExeShaders {
    std::string error;                  ///< why there is nothing, in one sentence; "" when there is
    std::vector<ExeShader> shaders;     ///< each once, in the order the file has them
    std::vector<ExePicture> pictures;
    size_t found = 0;                   ///< every copy counted
    size_t other = 0;                   ///< ShaderBlobs::other
    size_t materials = 0;               ///< the AMAT files built into the program
    bool ok() const { return error.empty(); }
};
/// @p tpl: the packfile template, for the passes of the program's own materials; null leaves them out.
ExeShaders read_exe_shaders(std::span<const uint8_t> bytes, const nlohmann::json* tpl = nullptr);
ExeShaders read_exe_shaders(const std::filesystem::path& program, const nlohmann::json* tpl = nullptr);

/// The likely use on show: from the shader's own names, else from its passes'. "" for none.
std::string exe_shader_use(const ExeShader& shader);
/// What the pass names ("base", "depthshadow") and the material's texture names ("wipecontrol") say.
std::vector<ShaderUse> pass_uses(const std::vector<ExeShaderPass>& passes, const std::vector<ExeShaderSlot>& slots);
/// "base, blend and 3 more": the different pass names, "" for none.
std::string exe_pass_names(const ExeShader& shader, size_t most = 4);
/// Gw2-64.exe in the folder of @p dat; empty when it is not there.
std::filesystem::path game_program_beside(const std::filesystem::path& dat);

/// Finds the program's shaders in other files.
class ExeShaderMatcher {
public:
    /// Keeps a pointer to @p shaders.
    explicit ExeShaderMatcher(const ExeShaders& shaders);
    struct Hit {
        uint32_t shader = 0;            ///< a place in ExeShaders::shaders
        int number = 0;                 ///< the shader's number in the file, as the material viewer counts
    };
    /// @p file: a decompressed AMAT.
    std::vector<Hit> find(std::span<const uint8_t> file) const;

private:
    const ExeShaders* shaders_;
    std::unordered_multimap<uint64_t, uint32_t> by_hash_;
};

/// The names of the values it takes, or of its textures, each once.
std::vector<std::string> exe_shader_names(const ExeShader& shader, bool textures);
/// The words of a search, in lower case.
std::vector<std::string> exe_shader_words(const std::string& typed);
/// Every word is in the shader's kind, id, uses, names or inputs.
bool exe_shader_has(const ExeShader& shader, const std::vector<std::string>& words);

/// The shader as text: a few lines of facts, then its disassembly.
std::string exe_shader_text(const ExeShader& shader);
/// "pixel_3F2A91BC", for a file name.
std::string exe_shader_file_name(const ExeShader& shader);

struct ExeShaderSave {
    size_t shaders = 0, pictures = 0;   ///< written
    size_t files = 0;                   ///< in all: two for a shader, the table, the pictures
    std::string error;                  ///< "" when all of them were
};
/// Writes each of @p which (places in @p all.shaders) into @p folder, made when missing, as
/// .dxbc and .txt, with shaders.txt, a table of them; @p pictures: the PNGs too.
/// @p step is told how many are done, and stops the work when it returns false.
ExeShaderSave save_exe_shaders(const ExeShaders& all, const std::vector<uint32_t>& which, bool pictures,
                               const std::filesystem::path& folder, const std::function<bool(size_t done)>& step = {});

} // namespace castlemist::extract
