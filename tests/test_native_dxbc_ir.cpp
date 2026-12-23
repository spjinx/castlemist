/// @file
/// @brief The native SM4/SM5 decoder (dxbc_ir.hpp) and slicer (dxbc_slice.hpp).
///
/// Fixtures under tests/data/amat/<AMAT>/ (or GW2_TEST_AMAT_DIR, amat_fixtures.h) are the colour PS / VS and the first discarding
/// normal prepass of real AMATs, written by castlemist's own tools (WP01, 2026-11-19); no
/// test here opens Gw2.dat. The decoder was additionally checked against D3DDisassemble
/// over 1865 distinct shaders (133,663 instructions, 0 mismatches) and against the legacy
/// byte scanners over the same set (0 disagreements) -- see
/// docs/superpowers/plans/wp01-recipe-vs-table.md.

#include "test_framework.h"
#include "amat_fixtures.h"

#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/dxbc_slice.hpp"
#include "castlemist/native/gw2model.hpp"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist;

namespace {

using castlemist::test_amat::amat_file;

std::vector<uint8_t> read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::vector<std::string> fixture_blobs() {
    std::vector<std::string> v;
    for (const auto& d : std::filesystem::directory_iterator(castlemist::test_amat::require_amat_dir()))
        if (d.is_directory())
            for (const auto& f : std::filesystem::directory_iterator(d.path()))
                if (f.path().extension() == ".bgfxsh") v.push_back(f.path().string());
    return v;
}

// A minimal DXBC container holding one SHEX chunk with the given tokens.
std::vector<uint8_t> make_dxbc(const std::vector<uint32_t>& shex) {
    std::vector<uint8_t> d(36, 0);
    std::memcpy(d.data(), "DXBC", 4);
    const uint32_t one = 1, count = 1, off = 36;
    std::memcpy(d.data() + 20, &one, 4);
    std::memcpy(d.data() + 28, &count, 4);
    std::memcpy(d.data() + 32, &off, 4);
    d.insert(d.end(), {'S', 'H', 'E', 'X'});
    const uint32_t sz = uint32_t(shex.size() * 4);
    d.insert(d.end(), reinterpret_cast<const uint8_t*>(&sz), reinterpret_cast<const uint8_t*>(&sz) + 4);
    d.insert(d.end(), reinterpret_cast<const uint8_t*>(shex.data()),
             reinterpret_cast<const uint8_t*>(shex.data()) + shex.size() * 4);
    const uint32_t total = uint32_t(d.size());
    std::memcpy(d.data() + 24, &total, 4);
    return d;
}

// ---- hand-made programs: one instruction whose destination is also a source ----

dxbc::Operand reg(uint32_t type, uint32_t n, const char* swizzle, uint8_t modifier = 0) {
    dxbc::Operand o;
    o.type = type;
    o.numComponents = 4;
    o.selMode = 1;
    o.dims = 1;
    o.idx[0] = n;
    o.modifier = modifier;
    for (size_t c = 0; c < 4; ++c) o.swz[c] = uint8_t(std::string("xyzw").find(swizzle[c]));
    return o;
}
dxbc::Operand to(uint32_t type, uint32_t n, uint8_t mask) {
    dxbc::Operand o = reg(type, n, "xyzw");
    o.selMode = 0;
    o.mask = mask;
    return o;
}
dxbc::Operand r(uint32_t n, const char* swizzle, uint8_t modifier = 0) { return reg(dxbc::kOpTemp, n, swizzle, modifier); }
dxbc::Operand rdst(uint32_t n, uint8_t mask) { return to(dxbc::kOpTemp, n, mask); }
dxbc::Instruction ins(uint32_t opcode, std::vector<dxbc::Operand> ops) {
    dxbc::Instruction i;
    i.opcode = opcode;
    i.ops = std::move(ops);
    return i;
}
enum : uint8_t { X = 1, Y = 2, Z = 4, W = 8, XYZW = 15 };

/// r0 = v0, r1 = v1, then `body`, then o0 = r0, o1 = r1. The values of "o0.x o0.y ..." as text.
struct Ran {
    dxbc::Program p;
    std::unique_ptr<dxbc::Slice> s;
    explicit Ran(std::vector<dxbc::Instruction> body) {
        p.ok = p.complete = true;
        for (uint32_t n = 0; n < 2; ++n) p.code.push_back(ins(dxbc::kMov, {rdst(n, XYZW), reg(dxbc::kOpInput, n, "xyzw")}));
        for (auto& i : body) p.code.push_back(std::move(i));
        for (uint32_t n = 0; n < 2; ++n) p.code.push_back(ins(dxbc::kMov, {to(dxbc::kOpOutput, n, XYZW), r(n, "xyzw")}));
        s = std::make_unique<dxbc::Slice>(p);
    }
    std::string o(uint32_t n, int c) const { return s->expr(s->output(n, c)); }
};

}  // namespace

// Every fixture decodes completely, and the legacy-equivalent predicates computed from the
// decoded program equal the raw-token scanners (gw2model.hpp) shader by shader.
CM_TEST(dxbc_ir, fixtures_decode_and_match_the_legacy_scanners) {
    const auto blobs = fixture_blobs();
    CHECK(blobs.size() >= 30u);
    for (const auto& path : blobs) {
        const auto b = read_file(path);
        dxbc::BgfxBlob bb;
        const dxbc::Program p = dxbc::decodeBgfx(b.data(), b.size(), &bb);
        CHECK(bb.ok);
        CHECK(p.complete);
        CHECK(p.unhandled.empty());
        const uint8_t* d = b.data() + bb.dxbcOffset;
        const bool rawDiscard = model::dxbcHasDiscard(d, bb.dxbcSize);
        CHECK_EQ(dxbc::legacyHasDiscard(p), rawDiscard);
        CHECK_EQ(rawDiscard && dxbc::legacyHasTextureDiscard(p), rawDiscard && model::dxbcHasTextureDiscard(d, bb.dxbcSize));
        CHECK_EQ(dxbc::legacyAlphaIsConstant(p), model::dxbcAlphaIsConstant(d, bb.dxbcSize));
        CHECK_EQ(dxbc::legacyWritesNormalEncode(p), model::dxbcWritesNormalEncode(d, bb.dxbcSize));
    }
}

// classifyShaderIR (decoder-backed) gives classifyShader's flags on every fixture.
CM_TEST(dxbc_ir, classify_shader_ir_matches_classify_shader) {
    for (const auto& path : fixture_blobs()) {
        model::AmatShader a, b;
        a.dxbc = b.dxbc = read_file(path);
        model::classifyShader(a);
        CHECK(model::classifyShaderIR(b));
        CHECK_EQ(a.writesNormalEncode, b.writesNormalEncode);
        CHECK_EQ(a.hasDiscard, b.hasDiscard);
        CHECK_EQ(a.hasTextureDiscard, b.hasTextureDiscard);
        CHECK_EQ(a.alphaIsConstant, b.alphaIsConstant);
        CHECK_EQ(a.hasShLighting, b.hasShLighting);
    }
}

CM_TEST(dxbc_ir, shipped_prepass_discards_after_custom_data) {
    model::AmatShader sh;
    sh.dxbc = read_file(amat_file("13842/prepass_78.bgfxsh"));
    const auto p = dxbc::decodeBgfx(sh.dxbc.data(), sh.dxbc.size());
    CHECK(p.complete);
    CHECK(p.hasCustomData);
    CHECK(dxbc::legacyHasDiscard(p));
    CHECK(dxbc::textureDiscard(p) == dxbc::TextureDiscard::MaterialTexture);

    model::classifyShader(sh);
    CHECK(sh.writesNormalEncode);
    CHECK(!sh.hasShLighting);
    CHECK(sh.hasDiscard);
    CHECK(sh.hasTextureDiscard);
}

CM_TEST(dxbc_ir, custom_data_payload_is_never_an_instruction) {
    const uint32_t discard = (3u << 24) | dxbc::kDiscard | (1u << 18);
    const uint32_t literal = (dxbc::kOpImm32 << 12) | 1u;
    const auto dataOnly = make_dxbc({0x50u, 7u, dxbc::kCustomData, 5u, discard, literal, 1u});
    CHECK(!model::dxbcHasDiscard(dataOnly.data(), dataOnly.size()));
    CHECK(!dxbc::legacyHasDiscard(dxbc::decode(dataOnly)));

    const auto truncated = make_dxbc({0x50u, 7u, dxbc::kCustomData, 6u, discard, literal, 1u});
    CHECK(!model::dxbcHasDiscard(truncated.data(), truncated.size()));
    CHECK(dxbc::textureDiscard(dxbc::decode(truncated)) == dxbc::TextureDiscard::Unknown);
}

// decode() does not check how many operands an opcode needs, so these short instructions
// arrive "complete". The slice must read the missing operand as unresolved and answer
// Unknown; before it indexed past the operand list (R32 finding 1: an abort in a debug
// build, undefined behaviour in a release one), now reachable from every material load.
CM_TEST(dxbc_slice, short_instructions_are_unknown_not_out_of_range) {
    // discard_nz with no condition operand
    const auto bare = make_dxbc({0x50u, 3u, (1u << 24) | dxbc::kDiscard | (1u << 18)});
    CHECK(model::dxbcHasDiscard(bare.data(), bare.size()));
    CHECK(dxbc::textureDiscard(dxbc::decode(bare)) == dxbc::TextureDiscard::Unknown);
    CHECK(!model::dxbcHasTextureDiscard(bare.data(), bare.size()));

    // dp3 r0.x, r1.x (the second source is missing) ; discard_nz r0.x
    const uint32_t dst = (2u << 0) | (0u << 2) | (1u << 4) | (0u << 12) | (1u << 20);   // r0.x
    const uint32_t sel = (2u << 0) | (2u << 2) | (0u << 4) | (0u << 12) | (1u << 20);   // rN.x
    const auto dp = make_dxbc({0x50u, 10u, (5u << 24) | dxbc::kDp3, dst, 0u, sel, 1u,
                               (3u << 24) | dxbc::kDiscard | (1u << 18), sel, 0u});
    CHECK(dxbc::textureDiscard(dxbc::decode(dp)) == dxbc::TextureDiscard::Unknown);
    CHECK(!model::dxbcHasTextureDiscard(dp.data(), dp.size()));
}

// Operand decoding against D3DDisassemble's listing of the same shader (E:/cm_stage/amat/54122/ps_26.asm).
CM_TEST(dxbc_ir, prints_operands_like_d3d_disassemble) {
    const auto b = read_file(amat_file("54122/ps_26.bgfxsh"));
    const dxbc::Program p = dxbc::decodeBgfx(b.data(), b.size());
    std::vector<std::string> code;
    for (const auto& i : p.code) if (!i.decl) code.push_back(dxbc::instructionString(i));
    CHECK(code.size() > 20u);
    CHECK_EQ(code[0], std::string("sample_l r0.xy, v3.xyxx, t15.xyzw, s15, l(0.000000)"));
    CHECK_EQ(code[1], std::string("mad r0.y, -r0.x, r0.x, r0.y"));
    CHECK_EQ(code[14], std::string("mad_sat r0.z, v3.w, cb0[0].x, cb0[0].y"));
    CHECK_EQ(code[22], std::string("movc r0.x, r0.z, r0.x, r0.y"));
    CHECK_EQ(code[23], std::string("sample r0.yz, v0.xyxx, t1.zxyw, s1"));
    CHECK_EQ(p.programType, 0u);
    CHECK_EQ(p.isgn.size(), 9u);
    CHECK_EQ(p.isgn[1].semantic, std::string("TEXCOORD"));
    CHECK_EQ(p.isgn[1].mask, uint8_t(3));
    CHECK(p.resource(13) && p.resource(13)->dim == 6u);  // texturecube
}

// An opcode the decoder does not know stops decoding and is reported, never skipped.
CM_TEST(dxbc_ir, unknown_opcode_is_unhandled_not_skipped) {
    // ps_5_0, length 5: dcl_temps 1 ; opcode 107 (reserved) ; ret
    const std::vector<uint32_t> shex = {0x00000050u, 5u, (2u << 24) | 104u, 1u, (1u << 24) | 107u};
    const auto d = make_dxbc(shex);
    const dxbc::Program p = dxbc::decode(d.data(), d.size());
    CHECK(p.ok);
    CHECK(!p.complete);
    CHECK_EQ(p.unhandled.size(), size_t(1));
    CHECK(p.unhandled[0].find("unknown opcode 107") != std::string::npos);
}

// Operands that do not add up to the instruction length stop decoding too.
CM_TEST(dxbc_ir, operand_length_mismatch_is_unhandled) {
    // mov r0.x, r1.x with a length field of 6: the operands take 4 DWORDs after the token and the
    // sixth DWORD (3 = an N-component operand token) is not an operand the decoder accepts
    const uint32_t dst = (2u << 0) | (0u << 2) | (1u << 4) | (0u << 12) | (1u << 20);  // 4-comp mask .x, temp, 1D
    const uint32_t src = (2u << 0) | (2u << 2) | (0u << 4) | (0u << 12) | (1u << 20);  // 4-comp select-1 .x, temp
    const std::vector<uint32_t> shex = {0x00000050u, 9u, (6u << 24) | 54u, dst, 0u, src, 1u, 3u, 0u};
    const auto d = make_dxbc(shex);
    const dxbc::Program p = dxbc::decode(d.data(), d.size());
    CHECK(!p.complete);
    CHECK(!p.unhandled.empty());
}

// An instruction reads all its sources before it writes: a register that is both source and
// destination gives every component its OLD value. One test per shape of instruction.
CM_TEST(dxbc_slice_same_register, mov_swaps_and_copies) {
    const Ran swap({ins(dxbc::kMov, {rdst(0, X | Y), r(0, "yxxx")})});   // mov r0.xy, r0.yxxx
    CHECK_EQ(swap.o(0, 0), std::string("v0.y"));
    CHECK_EQ(swap.o(0, 1), std::string("v0.x"));
    CHECK_EQ(swap.o(0, 2), std::string("v0.z"));

    const Ran turn({ins(dxbc::kMov, {rdst(0, XYZW), r(0, "wxyz", 1)})});   // mov r0, -r0.wxyz
    CHECK_EQ(turn.o(0, 0), std::string("-(v0.w)"));
    CHECK_EQ(turn.o(0, 1), std::string("-(v0.x)"));
    CHECK_EQ(turn.o(0, 3), std::string("-(v0.z)"));
}

CM_TEST(dxbc_slice_same_register, mad_and_mul_with_the_destination_as_source) {
    // mad r0.xyz, r0.xxxx, r1.xyzx, r0.yyyy
    const Ran mad({ins(dxbc::kMad, {rdst(0, X | Y | Z), r(0, "xxxx"), r(1, "xyzx"), r(0, "yyyy")})});
    CHECK_EQ(mad.o(0, 0), std::string("mad(v0.x,v1.x,v0.y)"));
    CHECK_EQ(mad.o(0, 1), std::string("mad(v0.x,v1.y,v0.y)"));
    CHECK_EQ(mad.o(0, 2), std::string("mad(v0.x,v1.z,v0.y)"));
    CHECK_EQ(mad.o(0, 3), std::string("v0.w"));

    const Ran mul({ins(dxbc::kMul, {rdst(0, XYZW), r(0, "xxxx"), r(0, "xyzw")})});   // mul r0, r0.x, r0
    CHECK_EQ(mul.o(0, 3), std::string("mul(v0.x,v0.w)"));
}

CM_TEST(dxbc_slice_same_register, masks_with_gaps_and_the_compare_and_select_forms) {
    // The mask is y,w: component y takes swizzle place 1, w takes place 3.
    const Ran gap({ins(dxbc::kAdd, {rdst(0, Y | W), r(0, "xwxy"), r(1, "xyzw")})});
    CHECK_EQ(gap.o(0, 0), std::string("v0.x"));
    CHECK_EQ(gap.o(0, 1), std::string("add(v0.w,v1.y)"));
    CHECK_EQ(gap.o(0, 3), std::string("add(v0.y,v1.w)"));

    // movc r0.xy, r0.xxxx, r1.xyxx, r0.yxxx
    const Ran sel({ins(dxbc::kMovc, {rdst(0, X | Y), r(0, "xxxx"), r(1, "xyxx"), r(0, "yxxx")})});
    CHECK_EQ(sel.o(0, 0), std::string("movc(v0.x,v1.x,v0.y)"));
    CHECK_EQ(sel.o(0, 1), std::string("movc(v0.x,v1.y,v0.x)"));
}

// These never went wrong (all sources were read first already); they must stay so.
CM_TEST(dxbc_slice_same_register, dot_products_and_samples) {
    const Ran dp({ins(dxbc::kDp3, {rdst(0, X | Y | Z), r(0, "xyzx"), r(0, "xyzx")})});
    for (int c = 0; c < 3; ++c) CHECK_EQ(dp.o(0, c), std::string("dp3(v0.x,v0.y,v0.z,v0.x,v0.y,v0.z)"));

    const Ran tex({ins(dxbc::kSample, {rdst(0, X | Y), r(0, "yxxx"), reg(dxbc::kOpResource, 3, "xyzw"),
                                       reg(dxbc::kOpSampler, 3, "xyzw")})});
    for (int c = 0; c < 2; ++c) {
        const dxbc::Node& t = tex.s->nodes[size_t(tex.s->output(0, c))];
        CHECK(t.kind == dxbc::NodeKind::Tex && t.coords.size() >= 2);
        CHECK_EQ(tex.s->expr(t.coords[0]), std::string("v0.y"));
        CHECK_EQ(tex.s->expr(t.coords[1]), std::string("v0.x"));
    }
}

// Two destinations: neither the other components nor the second destination see the first's result.
CM_TEST(dxbc_slice_same_register, two_destinations) {
    const auto sources = [](const Ran& x, uint32_t n, int c) {
        std::string s;
        for (const int k : x.s->nodes[size_t(x.s->output(n, c))].kids) s += (s.empty() ? "" : " ") + x.s->expr(k);
        return s;
    };
    const Ran sc({ins(dxbc::kSincos, {rdst(0, X | Y), rdst(1, X | Y), r(0, "yxxx")})});   // sincos r0.xy, r1.xy, r0.yxxx
    CHECK_EQ(sources(sc, 0, 0), std::string("v0.y"));
    CHECK_EQ(sources(sc, 0, 1), std::string("v0.x"));
    CHECK_EQ(sources(sc, 1, 0), std::string("v0.y"));
    CHECK_EQ(sources(sc, 1, 1), std::string("v0.x"));

    const Ran div({ins(dxbc::kUdiv, {rdst(0, X), rdst(1, X), r(0, "xxxx"), r(1, "xxxx")})});   // udiv r0.x, r1.x, r0.x, r1.x
    CHECK_EQ(sources(div, 0, 0), std::string("v0.x v1.x"));
    CHECK_EQ(sources(div, 1, 0), std::string("v0.x v1.x"));

    // swapc r0.xy, r1.xy, r0.zzzz, r0.xyxx, r1.xyxx
    const Ran sw({ins(dxbc::kSwapc, {rdst(0, X | Y), rdst(1, X | Y), r(0, "zzzz"), r(0, "xyxx"), r(1, "xyxx")})});
    CHECK_EQ(sources(sw, 0, 1), std::string("v0.z v0.y v1.y"));
    CHECK_EQ(sources(sw, 1, 0), std::string("v0.z v0.x v1.x"));
    CHECK_EQ(sources(sw, 1, 1), std::string("v0.z v0.y v1.y"));
}

// The dead firs' branch cards (AMAT 3374291): the colour PS discards on t0.a with the
// add_sat(a, a) - 0.5 clip, i.e. below a = 0.25; the prepass has that discard plus a
// stipple scaled by the same alpha (mixed).
CM_TEST(dxbc_slice, texture_discard_curve_and_threshold) {
    const auto b = read_file(amat_file("3374291/ps_112.bgfxsh"));
    const dxbc::Program p = dxbc::decodeBgfx(b.data(), b.size());
    dxbc::Slice s(p);
    CHECK_EQ(s.discards.size(), size_t(1));
    const int cond = s.discards[0].cond;
    const dxbc::Node& lt = s.nodes[size_t(cond)];
    CHECK(lt.kind == dxbc::NodeKind::Op && lt.op == dxbc::kLt);
    const auto& cv = s.curve(lt.kids[0]);
    CHECK(cv.has_value());
    CHECK_EQ(dxbc::Slice::curveString(*cv), std::string("sat(2a)-0.5"));
    const dxbc::Node& leaf = s.nodes[size_t(cv->leaf)];
    CHECK(leaf.kind == dxbc::NodeKind::Tex);
    CHECK_EQ(leaf.a, 0u);
    CHECK_EQ(leaf.b, 3u);
    CHECK(s.constant(lt.kids[1]).has_value() && *s.constant(lt.kids[1]) == 0.0);

    const auto pb = read_file(amat_file("3374291/prepass_81.bgfxsh"));
    const dxbc::Program pp = dxbc::decodeBgfx(pb.data(), pb.size());
    dxbc::Slice ps(pp);
    CHECK_EQ(ps.discards.size(), size_t(2));
    bool tex12 = false, tex0 = false;
    for (int lf : ps.leaves(ps.discards[1].cond)) {
        const auto& n = ps.nodes[size_t(lf)];
        if (n.kind == dxbc::NodeKind::Tex && n.a == 12) tex12 = true;
        if (n.kind == dxbc::NodeKind::Tex && n.a == 0) tex0 = true;
    }
    CHECK(tex12);
    CHECK(tex0);
}

// A `mov` without modifiers passes its source through, so identity tests work: 57224's
// glass writes o0.rgb = albedo.rgb * o0.w (premultiplied).
CM_TEST(dxbc_slice, premultiplied_output_is_a_factor_of_rgb) {
    const auto b = read_file(amat_file("57224/ps_30.bgfxsh"));
    const dxbc::Program p = dxbc::decodeBgfx(b.data(), b.size());
    dxbc::Slice s(p);
    const int a = s.output(0, 3);
    CHECK(a >= 0);
    for (int c = 0; c < 3; ++c) CHECK(s.isFactor(s.output(0, c), a));
}

// Twin hash: renumbering temps and naming cbuffer slots by uniform makes the listing
// independent of register allocation; a different opcode changes it.
CM_TEST(dxbc_slice, normalized_listing_is_stable_and_discriminating) {
    const auto b = read_file(amat_file("13822/ps_83.bgfxsh"));
    dxbc::BgfxBlob bb;
    const dxbc::Program p = dxbc::decodeBgfx(b.data(), b.size(), &bb);
    auto role = [](uint32_t slot) { return "m" + std::to_string(slot); };
    const std::string a = dxbc::normalizedListing(p, bb.uniforms, role);
    CHECK_EQ(a, dxbc::normalizedListing(p, bb.uniforms, role));
    // move every uniform 4 registers up and remap the cb operands: the listing must not change
    dxbc::Program q = p;
    auto shifted = bb.uniforms;
    for (auto& u : shifted) if (u.type != 0) u.reg += 64;
    for (auto& ins : q.code)
        for (auto& o : ins.ops)
            if (o.type == dxbc::kOpConstantBuffer) o.idx[1] += 4;
    CHECK_EQ(a, dxbc::normalizedListing(q, shifted, role));
    // swap one add for a mul: it must change
    for (auto& ins : q.code)
        if (ins.opcode == dxbc::kAdd) { ins.opcode = dxbc::kMul; break; }
    CHECK(a != dxbc::normalizedListing(q, shifted, role));
}
