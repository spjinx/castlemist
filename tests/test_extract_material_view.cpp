/// @file
/// @brief The material viewer's reading side (castlemist/extract/material_view.h) on a
///        hand-built AMAT (material_view_fixture.h): header facts, the technique tree,
///        the shaders' blobs, the labels and the disassembly.

#include "test_framework.h"

#include "material_view_fixture.h"

#include "castlemist/extract/material_view.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace mf = material_fixture;
using castlemist::model::AmatShaderStage;

namespace {

const ex::AmatView& doc() {
    static const ex::AmatView d = ex::read_material(mf::amat(), mf::material_template());
    return d;
}

} // namespace

CM_TEST(material_view, the_header_facts_read) {
    const ex::AmatView& d = doc();
    CHECK(d.ok());
    CHECK_EQ(d.error, std::string());
    CHECK_EQ(d.chunks.size(), size_t(3));
    CHECK_EQ(d.bgfx_version, 3);
    CHECK_EQ(d.grmt_version, 6);
    CHECK(d.has_grmt);
    CHECK_EQ(d.tex_array_range, 1);
    CHECK_EQ(d.tex_count, 2);
    CHECK_EQ(d.sort_order, 1);
    CHECK_EQ(d.flags, 0x4Cu);
    CHECK_EQ(d.texture_slots.size(), size_t(2));
    if (d.texture_slots.size() == 2) {
        CHECK_EQ(d.texture_slots[0].name, std::string("diffuse"));
        CHECK_EQ(d.texture_slots[1].name, std::string("normal"));
        CHECK_EQ(d.texture_slots[0].tool_name, std::string("Diffuse map"));
    }
    CHECK_EQ(d.tool_description, std::string("Hand-built test material"));
    CHECK_EQ(d.tool_constants.size(), size_t(1));
    if (!d.tool_constants.empty()) {
        CHECK_EQ(d.tool_constants[0].name, std::string("Tint colour"));
        CHECK_EQ(d.tool_constants[0].value[1], 0.5f);
    }
    CHECK_EQ(d.sampler_states.size(), size_t(2));
    CHECK_EQ(d.second_binary_field, std::string("pbrShader"));
}

CM_TEST(material_view, the_tree_reads_with_names_and_shaders) {
    const ex::AmatView& d = doc();
    CHECK_EQ(d.techniques.size(), size_t(2));
    CHECK_EQ(d.effects, 3);
    if (d.techniques.size() != 2) return;
    CHECK_EQ(d.techniques[0].quality_name, std::string("high"));
    CHECK_EQ(d.techniques[1].quality_name, std::string("low"));
    CHECK_EQ(d.techniques[0].passes.size(), size_t(1));
    const auto& effects = d.techniques[0].passes[0].effects;
    CHECK_EQ(effects.size(), size_t(2));
    if (effects.size() != 2) return;
    CHECK_EQ(effects[0].name, std::string("base"));
    CHECK_EQ(effects[0].token, 183330ull);
    CHECK_EQ(effects[0].pixel_shader, 2u);
    CHECK_EQ(effects[0].vertex_shaders.size(), size_t(2));
    CHECK_EQ(effects[1].name, std::string("blend"));
    CHECK_EQ(effects[1].render_state, mf::kBlendState);
    CHECK_EQ(effects[1].pass_flags, 0x40u);
}

CM_TEST(material_view, every_shader_knows_who_uses_it) {
    const ex::AmatView& d = doc();
    CHECK_EQ(d.shaders.size(), size_t(3));
    CHECK_EQ(d.vertex_shaders, 2);
    CHECK_EQ(d.pixel_shaders, 1);
    if (d.shaders.size() != 3) return;
    // vs 0: base variant 0 in both techniques.
    CHECK_EQ(d.shaders[0].users.size(), size_t(2));
    // vs 1: base variant 1 twice, blend variant 0 once.
    CHECK_EQ(d.shaders[1].users.size(), size_t(3));
    // ps 2: all three effects.
    CHECK_EQ(d.shaders[2].users.size(), size_t(3));
    for (const ex::AmatViewShaderUse& u : d.shaders[2].users) CHECK_EQ(u.variant, -1);
}

CM_TEST(material_view, a_vertex_blob_reads_whole) {
    const ex::AmatViewShader& s = doc().shaders[0];
    CHECK(s.stage == AmatShaderStage::Vertex);
    CHECK(s.container_proven);
    CHECK_EQ(s.container, std::string("bgfx VSH v11 \xC2\xB7 DXBC"));
    CHECK_EQ(s.bgfx_version, 11);
    CHECK_EQ(s.profile, std::string("vs_5_0"));
    CHECK(s.instructions_from_stat);
    CHECK_EQ(s.instructions, 75);
    CHECK(s.decode_complete);
    CHECK_EQ(s.uniforms.size(), size_t(5));
    if (s.uniforms.size() == 5) {
        CHECK_EQ(s.uniforms[1].name, std::string("ViewProjection"));
        CHECK_EQ(ex::uniform_type_label(s.uniforms[1]), std::string("mat4"));
        CHECK_EQ(ex::uniform_register_label(s.uniforms[1]), std::string("cb0[1..4]"));
        CHECK_EQ(ex::uniform_register_label(s.uniforms[3]), std::string("cb0[9]"));
        CHECK_EQ(ex::uniform_type_label(s.uniforms[0]), std::string("vec4"));
    }
    CHECK_EQ(s.inputs.size(), size_t(5));
    if (s.inputs.size() == 5) {
        CHECK_EQ(s.inputs[0].semantic, std::string("POSITION"));
        CHECK_EQ(s.inputs[0].mask, std::string("xyz"));
        CHECK_EQ(s.inputs[4].mask, std::string("xy"));
        CHECK_EQ(s.inputs[4].type, std::string("float"));
    }
    CHECK_EQ(s.outputs.size(), size_t(2));
    const std::vector<std::string> attrs = {"Position", "Normal", "Tangent", "Bitangent", "TexCoord0"};
    CHECK(s.attributes == attrs);
    CHECK_EQ(s.cbuffer_size, uint16_t(176));
}

CM_TEST(material_view, a_pixel_blob_reads_with_its_samplers_and_constants) {
    const ex::AmatViewShader& s = doc().shaders[2];
    CHECK(s.stage == AmatShaderStage::Pixel);
    CHECK(s.container_proven);
    CHECK_EQ(s.profile, std::string("ps_5_0"));
    // No STAT chunk: the decoded instructions are counted (ret; dcl_temps is a declaration).
    CHECK_FALSE(s.instructions_from_stat);
    CHECK_EQ(s.instructions, 1);
    CHECK_EQ(s.uniforms.size(), size_t(2));
    if (s.uniforms.size() == 2) {
        CHECK(s.uniforms[0].sampler());
        CHECK_EQ(ex::uniform_register_label(s.uniforms[0]), std::string("s0"));
        CHECK_EQ(ex::uniform_type_label(s.uniforms[0]), std::string("sampler"));
    }
    CHECK_EQ(s.samplers.size(), size_t(1));
    if (!s.samplers.empty()) {
        CHECK_EQ(s.samplers[0].name, std::string("diffuse"));
        CHECK_EQ(s.samplers[0].state_index, 1u);
    }
    CHECK_EQ(s.constant_names.size(), size_t(1));
    if (!s.constant_names.empty()) CHECK_EQ(s.constant_names[0], std::string("high"));
    CHECK_EQ(s.second_binary_size, 5u);
}

CM_TEST(material_view, an_unknown_container_is_not_proven) {
    ex::AmatViewShader s;
    s.blob = {'X', 'Y', 'Z', 1, 2, 3, 4, 5, 6};
    ex::read_shader_blob(s);
    CHECK_FALSE(s.container_proven);
    CHECK(s.container.find("unknown") != std::string::npos);
    // A bgfx blob whose trailer does not end where the blob does.
    ex::AmatViewShader t;
    t.blob = mf::vertex_blob();
    t.blob.push_back(0);
    ex::read_shader_blob(t);
    CHECK_FALSE(t.container_proven);
    CHECK_EQ(t.profile, std::string("vs_5_0"));
    // A blob cut inside its uniform table.
    ex::AmatViewShader u;
    u.blob = mf::vertex_blob();
    u.blob.resize(20);
    ex::read_shader_blob(u);
    CHECK_FALSE(u.container_proven);
    CHECK(u.container.find("cut short") != std::string::npos);
}

CM_TEST(material_view, a_file_that_is_not_an_amat_says_so) {
    const ex::AmatView d = ex::read_material({1, 2, 3}, mf::material_template());
    CHECK_FALSE(d.ok());
    const ex::AmatView e = ex::read_material(anim_fixture::make_packfile("AMAT", {{"GRMT", 6, mf::grmt()}}), mf::material_template());
    CHECK_FALSE(e.ok());     // no BGFX chunk
    CHECK(e.has_grmt);       // the header still reads
    CHECK_EQ(e.texture_slots.size(), size_t(2));
}

CM_TEST(material_view, invalid_chunk_extents_and_roots_are_rejected) {
    constexpr size_t first = 12;
    const auto tpl = mf::material_template();
    mf::Payload p{mf::amat()};
    p.u32(first + 4, 0xffffffffu);
    auto d = ex::read_material(p.b, tpl);
    CHECK_FALSE(d.ok());
    CHECK(d.chunks.empty());

    p.b = mf::amat();
    p.u16(first + 10, 8);
    d = ex::read_material(p.b, tpl);
    CHECK_FALSE(d.ok());
    CHECK(d.chunks.empty());

    p.b = mf::make_packfile("AMAT", {{"GRMT", 6, {0}}, {"BGFX", 3, mf::bgfx()}});
    d = ex::read_material(p.b, tpl);
    CHECK(d.error.find("GRMT root") != std::string::npos);
}

CM_TEST(material_view, arrays_and_strings_stay_inside_their_chunks) {
    auto grmt = mf::grmt();
    grmt.resize(21); // token span now lands in the BGFX header
    mf::Payload bgfx{mf::bgfx()};
    bgfx.u32(8, 0xffffffffu); // in-chunk start, impossible sampler-state span
    mf::Payload tool{mf::tool()};
    // Put an unterminated wide string at the end of TOOL, next to TOP!. Wrap
    // the second chunk with ASCII code units that would otherwise be consumed.
    const size_t last = tool.alloc(2);
    tool.u16(last, 'A');
    tool.ptr(0, last);
    const auto bytes = mf::make_packfile("AMAT", {{"GRMT", 6, grmt}, {"BGFX", 3, bgfx.b},
                                                  {"TOOL", 3, tool.b}, {"TOP!", 0, {}}});
    const auto d = ex::read_material(bytes, mf::material_template());
    CHECK(d.ok());
    CHECK(d.texture_slots.empty());
    CHECK(d.sampler_states.empty());
    CHECK_EQ(d.tool_description, std::string("A"));

    bgfx.b.resize(24); // shader span starts in the following chunk
    const auto shortBgfx = mf::make_packfile("AMAT", {{"BGFX", 3, bgfx.b}, {"TOOL", 3, tool.b}});
    const auto truncated = ex::read_material(shortBgfx, mf::material_template());
    CHECK_FALSE(truncated.ok());
    CHECK(truncated.shaders.empty());
}

CM_TEST(material_view, repeated_pass_and_effect_arrays_share_a_work_budget) {
    constexpr uint32_t count = 64;
    mf::Payload p{mf::bgfx()};
    const size_t techniques = p.alloc(count * 12);
    const size_t passes = p.alloc(count * 8);
    const size_t effects = p.alloc(count * 32);
    p.arr(16, count, techniques);
    for (uint32_t i = 0; i < count; ++i) {
        p.arr(techniques + i * 12 + 4, count, passes);
        p.arr(passes + i * 8, count, effects);
    }
    const auto bytes = mf::make_packfile("AMAT", {{"BGFX", 3, p.b}});
    const auto d = ex::read_material(bytes, mf::material_template());
    CHECK(d.error.find("work budget") != std::string::npos);
}

CM_TEST(material_view, the_stage_code_falls_back_when_the_blob_has_no_magic) {
    constexpr size_t shader = 24;
    mf::Payload p{mf::bgfx()};
    p.u32(shader, 0x10); // VSH magic wins over a conflicting pixel code
    p.u32(shader + 68 + 4, 0); // no blob, known vertex code
    p.u32(shader + 136, 0x40);
    p.u32(shader + 136 + 4, 0); // no blob, unknown code
    const auto bytes = mf::make_packfile("AMAT", {{"BGFX", 3, p.b}});
    const auto tpl = mf::material_template();
    const auto d = ex::read_material(bytes, tpl);
    CHECK_EQ(d.vertex_shaders, 2);
    CHECK_EQ(d.pixel_shaders, 0);
    CHECK_EQ(d.unknown_shaders, 1);
    const auto legacy = castlemist::model::Extractor(bytes, tpl).extractAmat();
    CHECK_EQ(legacy.shaders.size(), d.shaders.size());
    for (size_t i = 0; i < std::min(legacy.shaders.size(), d.shaders.size()); ++i)
        CHECK(legacy.shaders[i].stage == d.shaders[i].stage);
    // Each texture has its own sampler state: the renderer's reader once gave them all the first.
    CHECK_EQ(legacy.shaders[2].samplers.size(), size_t(1));
    if (!legacy.shaders[2].samplers.empty()) CHECK_EQ(legacy.shaders[2].samplers[0].stateIndex, 1u);
    CHECK(castlemist::model::amatShaderStage({}, 0x10) == AmatShaderStage::Pixel);
}

// The four blend words of the mount and effect materials (docs/research/gw2-mount-shader-families.md,
// "Render state words"): bgfx factor codes in bits 12..27, the alpha reference value in bits 40..47.
// Over every material file of the archive only nine words occur (2026-12-22), these four among them.
CM_TEST(material_view, mount_render_states) {
    CHECK_EQ(ex::render_state_label(103161856ull), std::string("blend one, inv-src-alpha"));
    CHECK_EQ(ex::render_state_label(69476352ull), std::string("blend one, inv-src-colour"));
    CHECK_EQ(ex::render_state_label(1099617947648ull), std::string("blend src-alpha, inv-src-alpha, alpha ref 1"));
    CHECK_EQ(ex::render_state_label(1099550576640ull), std::string("blend src-alpha, one, alpha ref 1"));
}

CM_TEST(material_view, render_states_and_pass_flags_are_spelled_out) {
    CHECK_EQ(ex::render_state_label(0), std::string("default"));
    CHECK_EQ(ex::render_state_label(mf::kBlendState), std::string("blend src-alpha, inv-src-alpha, alpha ref 128"));
    CHECK_EQ(ex::render_state_label(0x0000000000002000ull | 0x0000000000020000ull | 0x0000000000200000ull | 0x0000000002000000ull),
             std::string("blend one, one"));
    CHECK_EQ(ex::render_state_label(0x1000000000ull), std::string("cull cw"));
    CHECK(ex::render_state_label(1ull << 59).find("other") != std::string::npos);
    CHECK_EQ(ex::pass_flags_label(0), std::string());
    CHECK_EQ(ex::pass_flags_label(0xC051), std::string("cull ccw, force lequal, no depth write, no alpha, depth bias"));
    CHECK_EQ(ex::pass_flags_label(0x5), std::string("cull ccw, no colour"));
}

CM_TEST(material_view, the_disassembly_names_constant_buffer_reads) {
    const std::vector<ex::AmatViewUniform>& u = doc().shaders[0].uniforms;
    const std::string in =
        "vs_5_0\n"
        "dcl_constantbuffer cb0[11], immediateIndexed\n"
        "dp4 o0.x, r0.xyww, cb0[9].xyzw\n"
        "dp4 o1.x, v0.xyzw, cb0[2].xyzw\n"
        "mad r0.xyz, cb0[0].xyzx, cb0[10].xyzx, r1.xyzx\n"
        "mov r0.xy, v4.xyxx\n";
    const std::string out = ex::annotate_disassembly(in, u);
    CHECK(out.find("dcl_constantbuffer cb0[11], immediateIndexed\n") != std::string::npos);
    CHECK(out.find("cb0[9].xyzw  // TexTransform0A\n") != std::string::npos);
    CHECK(out.find("cb0[2].xyzw  // ViewProjection\n") != std::string::npos);
    CHECK(out.find("r1.xyzx  // CameraPosition, TexTransform0B\n") != std::string::npos);
    CHECK(out.find("mov r0.xy, v4.xyxx\n") != std::string::npos);
}

CM_TEST(material_view, a_shader_disassembles_whole) {
    ex::ShaderListingStatus status = ex::ShaderListingStatus::Unreadable;
    std::string why;
    const std::string text = ex::shader_disassembly(doc().shaders[0], &status, &why);
    CHECK_FALSE(text.empty());
    CHECK(status != ex::ShaderListingStatus::Unreadable);
    CHECK(why.empty());
    CHECK(text.find("ret") != std::string::npos);
    CHECK(text.find("vs_5_0") != std::string::npos);
    // No DXBC: nothing to list, and why.
    ex::AmatViewShader none;
    none.blob = {'X', 'Y', 'Z'};
    ex::read_shader_blob(none);
    CHECK(ex::shader_disassembly(none, &status, &why).empty());
    CHECK(status == ex::ShaderListingStatus::Unreadable);
    CHECK_FALSE(why.empty());
}

namespace {

void poke32(std::vector<uint8_t>& d, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) d[at + size_t(k)] = uint8_t(v >> (8 * k));
}

ex::AmatViewShader shader_around(const std::vector<uint8_t>& code) {
    ex::AmatViewShader s;
    s.blob = mf::bgfx_blob(false, {}, code, {}, 0);
    ex::read_shader_blob(s);
    return s;
}

} // namespace

CM_TEST(material_view, a_short_code_section_at_the_blob_end_is_not_read_past) {
    for (size_t len = 1; len <= 3; ++len) {
        const std::vector<uint8_t> magic = {'D', 'X', 'B'};
        ex::AmatViewShader s;
        s.blob = mf::bgfx_blob(false, {}, std::vector<uint8_t>(magic.begin(), magic.begin() + long(len)), {}, 0);
        // Drop the trailer (zero byte, attribute count, cb size): the code section ends
        // exactly where the blob does.
        s.blob.resize(s.blob.size() - 4);
        const uint32_t code = uint32_t(len);
        ex::read_shader_blob(s);
        CHECK_FALSE(s.container_proven);
        CHECK_EQ(s.dxbc_size, code);
        CHECK(s.container.find("unknown code") != std::string::npos);
        ex::ShaderListingStatus status = ex::ShaderListingStatus::D3D;
        std::string why;
        CHECK(ex::shader_disassembly(s, &status, &why).empty());
        CHECK(status == ex::ShaderListingStatus::Unreadable);
        CHECK_FALSE(why.empty());
    }
}

CM_TEST(material_view, damaged_dxbc_containers_never_reach_the_disassembler) {
    const std::vector<uint8_t> good = mf::dxbc(false, 3, {{"POSITION", 0, 0, 7}}, {{"SV_POSITION", 0, 0, 15}});
    CHECK(shader_around(good).container.find("invalid") == std::string::npos);
    const uint32_t count = good[28] | good[29] << 8;
    const uint32_t first = good[32] | good[33] << 8;
    std::vector<std::vector<uint8_t>> bad;
    { auto d = good; poke32(d, 24, uint32_t(d.size() + 4)); bad.push_back(d); }        // total past the end
    { auto d = good; poke32(d, 24, uint32_t(d.size() - 1)); bad.push_back(d); }        // total short
    { auto d = good; poke32(d, 28, 0); bad.push_back(d); }                             // no chunks
    { auto d = good; poke32(d, 28, 0x40000000u); bad.push_back(d); }                   // table past the end
    { auto d = good; poke32(d, 32, uint32_t(d.size() - 4)); bad.push_back(d); }        // header cut by the end
    { auto d = good; poke32(d, 32, 8); bad.push_back(d); }                             // chunk inside the header
    { auto d = good; poke32(d, first + 4, 0xFFFFFFF0u); bad.push_back(d); }            // size wraps
    { auto d = good; poke32(d, first + 4, uint32_t(d.size())); bad.push_back(d); }     // size past the end
    { auto d = good; poke32(d, 36, first); bad.push_back(d); }                         // two chunks overlap
    { auto d = good; d.resize(16); bad.push_back(d); }                                 // shorter than a header
    CHECK(count >= 2);
    for (size_t i = 0; i < bad.size(); ++i) {
        const ex::AmatViewShader s = shader_around(bad[i]);
        CHECK_FALSE(s.container_proven);
        CHECK_EQ(s.instructions, -1);
        CHECK(s.profile.empty());
        ex::ShaderListingStatus status = ex::ShaderListingStatus::D3D;
        std::string why;
        CHECK(ex::shader_disassembly(s, &status, &why).empty());
        CHECK(status == ex::ShaderListingStatus::Unreadable);
        CHECK_FALSE(why.empty());
    }
}

CM_TEST(material_view, each_listing_status_has_its_own_note) {
    const std::string d3d = ex::shader_listing_note(ex::ShaderListingStatus::D3D);
    const std::string missing = ex::shader_listing_note(ex::ShaderListingStatus::CompilerUnavailable);
    const std::string rejected = ex::shader_listing_note(ex::ShaderListingStatus::CompilerRejected);
    const std::string unreadable = ex::shader_listing_note(ex::ShaderListingStatus::Unreadable);
    CHECK(missing.find("unavailable") != std::string::npos);
    CHECK(rejected.find("rejected") != std::string::npos);
    CHECK(d3d != missing && missing != rejected && rejected != unreadable && d3d != unreadable);
}
