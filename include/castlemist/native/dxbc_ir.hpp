// dxbc_ir.hpp -- header-only SM4/SM5 (DXBC SHEX/SHDR) token decoder.
//
// Turns the DXBC inside a GW2 bgfx shader blob into an instruction list with full
// operands, the ISGN/OSGN signature elements and the dcl_* declarations, with no
// d3dcompiler dependency (exportgltf / extract / gw2dat_cli stay CPU-only and link
// nothing new). It generalises the three raw token walkers in gw2model.hpp
// (dxbcHasDiscard, dxbcHasTextureDiscard, dxbcAlphaIsConstant), which are kept
// unchanged as the reference the decoder is checked against (legacy* below).
//
// Token layout: d3d10tokenizedprogramformat.hpp / d3d11tokenizedprogramformat.hpp
// (Windows SDK). Rules this decoder keeps:
//   * every opcode it does not know STOPS decoding and is reported in `unhandled`
//     (never skipped), so a fact derived from a partial program is never mistaken
//     for a whole one: `complete` is false then;
//   * every instruction's operand tokens must add up to the instruction's own length
//     field, or decoding stops with an `unhandled` entry (catches an operand
//     layout this decoder gets wrong);
//   * custom-data blocks (opcode 53: immediate constant buffers, comments) carry
//     their length in the next DWORD and are decoded as such.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace castlemist::dxbc {

// ---- enums ------------------------------------------------------------------

/// D3D10_SB_OPERAND_TYPE / D3D11_SB_OPERAND_TYPE.
enum OperandType : uint32_t {
    kOpTemp = 0, kOpInput = 1, kOpOutput = 2, kOpIndexableTemp = 3, kOpImm32 = 4, kOpImm64 = 5,
    kOpSampler = 6, kOpResource = 7, kOpConstantBuffer = 8, kOpImmConstantBuffer = 9, kOpLabel = 10,
    kOpInputPrimitiveId = 11, kOpOutputDepth = 12, kOpNull = 13, kOpRasterizer = 14,
    kOpOutputCoverageMask = 15, kOpStream = 16, kOpFunctionBody = 17, kOpFunctionTable = 18,
    kOpInterface = 19, kOpFunctionInput = 20, kOpFunctionOutput = 21, kOpOutputControlPointId = 22,
    kOpInputForkInstanceId = 23, kOpInputJoinInstanceId = 24, kOpInputControlPoint = 25,
    kOpOutputControlPoint = 26, kOpInputPatchConstant = 27, kOpInputDomainPoint = 28,
    kOpThisPointer = 29, kOpUav = 30, kOpTgsm = 31, kOpThreadId = 32, kOpThreadGroupId = 33,
    kOpThreadIdInGroup = 34, kOpInputCoverageMask = 35, kOpThreadIdInGroupFlattened = 36,
    kOpGsInstanceId = 37, kOpOutputDepthGe = 38, kOpOutputDepthLe = 39, kOpCycleCounter = 40,
    kOpOutputStencilRef = 41, kOpInnerCoverage = 42,
};

/// Opcodes the slicer and the legacy predicates name directly.
enum Opcode : uint32_t {
    kAdd = 0, kAnd = 1, kBreak = 2, kBreakc = 3, kCall = 4, kCallc = 5, kCase = 6, kContinue = 7,
    kContinuec = 8, kDefault = 10, kDerivRtx = 11, kDerivRty = 12, kDiscard = 13, kDiv = 14, kDp2 = 15,
    kDp3 = 16, kDp4 = 17, kElse = 18, kEndif = 21, kEndloop = 22, kEndswitch = 23, kEq = 24, kExp = 25,
    kFrc = 26, kFtoi = 27, kFtou = 28, kGe = 29, kIadd = 30, kIf = 31, kIeq = 32, kIge = 33, kIlt = 34,
    kImad = 35, kImax = 36, kImin = 37, kImul = 38, kIne = 39, kIneg = 40, kIshl = 41, kIshr = 42,
    kItof = 43, kLabel = 44, kLd = 45, kLdMs = 46, kLog = 47, kLoop = 48, kLt = 49, kMad = 50, kMin = 51,
    kMax = 52, kCustomData = 53, kMov = 54, kMovc = 55, kMul = 56, kNe = 57, kNop = 58, kNot = 59, kOr = 60,
    kResinfo = 61, kRet = 62, kRetc = 63, kRoundNe = 64, kRoundNi = 65, kRoundPi = 66, kRoundZ = 67,
    kRsq = 68, kSample = 69, kSampleC = 70, kSampleCLz = 71, kSampleL = 72, kSampleD = 73, kSampleB = 74,
    kSqrt = 75, kSwitch = 76, kSincos = 77, kUdiv = 78, kUlt = 79, kUge = 80, kUmul = 81, kUmad = 82,
    kUmax = 83, kUmin = 84, kUshr = 85, kUtof = 86, kXor = 87,
    kDclResource = 88, kDclConstantBuffer = 89, kDclSampler = 90, kDclIndexRange = 91,
    kDclGsOutputTopology = 92, kDclGsInputPrimitive = 93, kDclMaxOutputVertexCount = 94, kDclInput = 95,
    kDclInputSgv = 96, kDclInputSiv = 97, kDclInputPs = 98, kDclInputPsSgv = 99, kDclInputPsSiv = 100,
    kDclOutput = 101, kDclOutputSgv = 102, kDclOutputSiv = 103, kDclTemps = 104,
    kDclIndexableTemp = 105, kDclGlobalFlags = 106,
    kLod = 108, kGather4 = 109, kSamplePos = 110, kSampleInfo = 111,
    kInterfaceCall = 120, kBufinfo = 121, kDerivRtxCoarse = 122, kDerivRtxFine = 123,
    kDerivRtyCoarse = 124, kDerivRtyFine = 125, kGather4C = 126, kGather4Po = 127, kGather4PoC = 128,
    kRcp = 129, kF32tof16 = 130, kF16tof32 = 131, kUaddc = 132, kUsubb = 133, kSwapc = 142,
    kDclStream = 143, kDclFunctionBody = 144, kDclFunctionTable = 145, kDclInterface = 146,
    kDclThreadGroup = 155, kDclUavTyped = 156, kDclUavRaw = 157, kDclUavStructured = 158,
    kDclTgsmRaw = 159, kDclTgsmStructured = 160, kDclResourceRaw = 161, kDclResourceStructured = 162,
    kSync = 190, kDclGsInstanceCount = 206,
};

/// The mnemonic of a known opcode, or nullptr for an opcode this decoder does not
/// know (decoding stops there). Index = opcode value.
inline const char* opcodeName(uint32_t op) {
    static const char* const k[] = {
        "add", "and", "break", "breakc", "call", "callc", "case", "continue", "continuec", "cut",       // 0
        "default", "deriv_rtx", "deriv_rty", "discard", "div", "dp2", "dp3", "dp4", "else", "emit",     // 10
        "emit_then_cut", "endif", "endloop", "endswitch", "eq", "exp", "frc", "ftoi", "ftou", "ge",     // 20
        "iadd", "if", "ieq", "ige", "ilt", "imad", "imax", "imin", "imul", "ine",                       // 30
        "ineg", "ishl", "ishr", "itof", "label", "ld", "ld_ms", "log", "loop", "lt",                    // 40
        "mad", "min", "max", "customdata", "mov", "movc", "mul", "ne", "nop", "not",                    // 50
        "or", "resinfo", "ret", "retc", "round_ne", "round_ni", "round_pi", "round_z", "rsq", "sample", // 60
        "sample_c", "sample_c_lz", "sample_l", "sample_d", "sample_b", "sqrt", "switch", "sincos",      // 70
        "udiv", "ult",
        "uge", "umul", "umad", "umax", "umin", "ushr", "utof", "xor", "dcl_resource",                   // 80
        "dcl_constantbuffer",
        "dcl_sampler", "dcl_index_range", "dcl_outputtopology", "dcl_inputprimitive",                   // 90
        "dcl_maxout", "dcl_input", "dcl_input_sgv", "dcl_input_siv", "dcl_input_ps",
        "dcl_input_ps_sgv",
        "dcl_input_ps_siv", "dcl_output", "dcl_output_sgv", "dcl_output_siv", "dcl_temps",              // 100
        "dcl_indexableTemp", "dcl_globalFlags", nullptr /*reserved0*/, "lod", "gather4",
        "sample_pos", "sample_info", nullptr /*reserved1*/, "hs_decls", "hs_control_point_phase",       // 110
        "hs_fork_phase", "hs_join_phase", "emit_stream", "cut_stream", "emit_then_cut_stream",
        "fcall", "bufinfo", "deriv_rtx_coarse", "deriv_rtx_fine", "deriv_rty_coarse",                   // 120
        "deriv_rty_fine", "gather4_c", "gather4_po", "gather4_po_c", "rcp",
        "f32tof16", "f16tof32", "uaddc", "usubb", "countbits", "firstbit_hi", "firstbit_lo",            // 130
        "firstbit_shi", "ubfe", "ibfe",
        "bfi", "bfrev", "swapc", "dcl_stream", "dcl_function_body", "dcl_function_table",               // 140
        "dcl_interface", "dcl_input_control_point_count", "dcl_output_control_point_count",
        "dcl_tessellator_domain",
        "dcl_tessellator_partitioning", "dcl_tessellator_output_primitive", "dcl_hs_max_tessfactor",    // 150
        "dcl_hs_fork_phase_instance_count", "dcl_hs_join_phase_instance_count", "dcl_thread_group",
        "dcl_uav_typed", "dcl_uav_raw", "dcl_uav_structured", "dcl_tgsm_raw",
        "dcl_tgsm_structured", "dcl_resource_raw", "dcl_resource_structured", "ld_uav_typed",           // 160
        "store_uav_typed", "ld_raw", "store_raw", "ld_structured", "store_structured", "atomic_and",
        "atomic_or", "atomic_xor", "atomic_cmp_store", "atomic_iadd", "atomic_imax", "atomic_imin",     // 170
        "atomic_umax", "atomic_umin", "imm_atomic_alloc", "imm_atomic_consume",
        "imm_atomic_iadd", "imm_atomic_and", "imm_atomic_or", "imm_atomic_xor", "imm_atomic_exch",      // 180
        "imm_atomic_cmp_exch", "imm_atomic_imax", "imm_atomic_imin", "imm_atomic_umax",
        "imm_atomic_umin",
        "sync", "dadd", "dmax", "dmin", "dmul", "deq", "dge", "dlt", "dne", "dmov",                     // 190
        "dmovc", "dtof", "ftod", "eval_snapped", "eval_sample_index", "eval_centroid",                  // 200
        "dcl_gs_instance_count", "abort", "debug_break", nullptr /*reserved*/,
        "ddiv", "dfma", "drcp", "msad", "dtoi", "dtou", "itod", "utod",                                 // 210
    };
    return op < sizeof(k) / sizeof(k[0]) ? k[op] : nullptr;
}

inline bool isDeclaration(uint32_t op) {
    return (op >= kDclResource && op <= kDclGlobalFlags) || (op >= 143 && op <= 162) || op == kDclGsInstanceCount ||
           (op >= 113 && op <= 116);  // hs phase markers carry no operands either
}
inline bool isSample(uint32_t op) {
    return (op >= kSample && op <= kSampleB) || op == kGather4 || op == kGather4C || op == kGather4Po ||
           op == kGather4PoC || op == kLod;
}

// ---- IR ----------------------------------------------------------------------

/// One operand, fully decoded (d3d10tokenizedprogramformat: operand token, extended
/// operand tokens, indices, immediate values -- in that order).
struct Operand {
    uint32_t type = 0;          ///< OperandType
    uint8_t numComponents = 0;  ///< 0, 1 or 4 (N-component operands are rejected)
    uint8_t selMode = 0;        ///< 0 mask, 1 swizzle, 2 select-1 (4-component only)
    uint8_t mask = 0;           ///< write mask (selMode 0), bit 0 = x
    std::array<uint8_t, 4> swz{{0, 1, 2, 3}};  ///< source component read for x/y/z/w (swizzle / select-1)
    uint8_t dims = 0;           ///< number of indices (0..3)
    uint8_t modifier = 0;       ///< 0 none, 1 neg, 2 abs, 3 -abs
    bool extended = false;      ///< the operand token was followed by extended operand token(s)
    uint8_t minPrecision = 0;   ///< extended operand min-precision field
    std::array<uint64_t, 3> idx{{0, 0, 0}};      ///< immediate part of each index
    std::array<int8_t, 3> rel{{-1, -1, -1}};    ///< index into `relative` when that index is register-relative
    std::array<uint8_t, 3> rep{{0, 0, 0}};      ///< raw index representation (0 imm32, 1 imm64, 2 rel, 3 imm32+rel, 4 imm64+rel)
    std::array<uint32_t, 4> imm{{0, 0, 0, 0}};  ///< immediate32 values (imm64: low/high pairs, first two components)
    std::vector<Operand> relative;              ///< the register operands of relative indices
    uint32_t tokenWords = 0;    ///< DWORDs this operand occupied (operand token .. last immediate)

    bool isRelative() const { return rel[0] >= 0 || rel[1] >= 0 || rel[2] >= 0; }
    float immf(int c) const { float f; std::memcpy(&f, &imm[size_t(c)], 4); return f; }
    /// Register number (first index) for temp/input/output/sampler/resource/cb operands.
    uint32_t reg() const { return uint32_t(idx[0]); }
};

/// One decoded instruction or declaration.
struct Instruction {
    uint32_t opcode = 0;
    uint32_t token = 0;       ///< raw opcode token (dcl fields: resource dimension, interpolation, flags)
    uint32_t wordOffset = 0;  ///< position of the opcode token in the SHEX body, in DWORDs
    uint32_t length = 0;      ///< DWORDs, opcode token included
    bool saturate = false;    ///< _sat
    bool testNonZero = false; ///< _nz (conditional ops); false = _z
    std::vector<uint32_t> extended;   ///< extended opcode tokens
    int resourceDim = -1;     ///< from an extended resource-dim token (sample_indexable), else -1
    std::array<int8_t, 3> texelOffset{{0, 0, 0}};  ///< from a sample-controls extended token
    std::vector<Operand> ops;
    std::vector<uint32_t> payload;    ///< non-operand DWORDs (dcl_temps count, sysvalue names, icb data, ...)
    bool decl = false;
    /// The four stream DWORDs from the opcode token on (they may run into the next
    /// instruction): what the legacy walkers read at fixed offsets.
    std::array<uint32_t, 4> head{{0, 0, 0, 0}};
};

/// ISGN/OSGN (and ISG1/OSG1) element.
struct SigElement {
    std::string semantic;
    uint32_t semanticIndex = 0;
    uint32_t systemValue = 0;
    uint32_t componentType = 0;
    uint32_t reg = 0;
    uint8_t mask = 0;
    uint8_t rwMask = 0;       ///< ISGN: components the shader reads; OSGN: components it never writes (D3D inverts)
    uint32_t stream = 0;
    uint32_t minPrecision = 0;
};

struct ResourceDecl { uint32_t reg = 0; uint32_t dim = 0; uint32_t returnType = 0; };
struct CbDecl { uint32_t reg = 0; uint32_t size = 0; bool dynamicIndexed = false; };
struct IoDecl { uint32_t reg = 0; uint8_t mask = 0; uint32_t interpolation = 0; uint32_t sysValue = 0; uint32_t type = 0; };
struct IndexableTempDecl { uint32_t reg = 0; uint32_t count = 0; uint32_t components = 0; };

/// The decoded program.
struct Program {
    bool ok = false;           ///< a SHEX/SHDR chunk was found and its header read
    bool complete = false;     ///< every token decoded, nothing stopped early
    uint32_t programType = 0;  ///< 0 pixel, 1 vertex, 2 geometry, 3 hull, 4 domain, 5 compute
    uint32_t major = 0, minor = 0;
    std::vector<SigElement> isgn, osgn;
    std::vector<Instruction> code;     ///< every instruction AND declaration, in stream order
    std::vector<ResourceDecl> resources;
    std::vector<uint32_t> samplers;
    std::vector<CbDecl> cbuffers;
    std::vector<IoDecl> inputs, outputs;
    std::vector<IndexableTempDecl> indexableTemps;
    std::vector<uint32_t> icb;         ///< immediate constant buffer DWORDs
    uint32_t temps = 0;
    uint32_t globalFlags = 0;
    std::vector<std::string> unhandled;
    /// The SHEX token stream holds a custom-data block (len field 0). The legacy
    /// scanners stop at it; parity checks report it.
    bool hasCustomData = false;

    const ResourceDecl* resource(uint32_t reg) const {
        for (const auto& r : resources) if (r.reg == reg) return &r;
        return nullptr;
    }
    const SigElement* inputSig(uint32_t reg, int comp) const {
        for (const auto& e : isgn) if (e.reg == reg && (comp < 0 || (e.mask >> comp) & 1)) return &e;
        return nullptr;
    }
    const SigElement* outputSig(uint32_t reg, int comp) const {
        for (const auto& e : osgn) if (e.reg == reg && (comp < 0 || (e.mask >> comp) & 1)) return &e;
        return nullptr;
    }
};

// ---- bgfx blob ---------------------------------------------------------------

/// One entry of a bgfx shader blob's uniform table (game_shader.cpp::parse_bgfx layout).
struct BgfxUniform {
    std::string name;
    int type = 0;    ///< bgfx UniformType low nibble (0 = sampler)
    int stage = 0;   ///< 0 vertex, 1/2 fragment
    int reg = 0;     ///< byte offset into the cbuffer
    int count = 0;   ///< vec4 count
};

/// A bgfx blob split into its uniform table and the inner DXBC (same layout as
/// castlemist::extract::parse_bgfx and gw2model.hpp::classifyShader).
struct BgfxBlob {
    bool ok = false;
    char kind = 0;  ///< 'V' / 'F' / 'C'
    int version = 0;
    std::vector<BgfxUniform> uniforms;
    size_t dxbcOffset = 0, dxbcSize = 0;
};

inline BgfxBlob parseBgfx(const uint8_t* d, size_t n) {
    BgfxBlob b;
    if (!d || n < 8 || (d[0] != 'V' && d[0] != 'F' && d[0] != 'C')) return b;
    b.kind = char(d[0]);
    size_t p = 3;
    int ver = d[p++];
    b.version = ver;
    p += 4;
    if (ver >= 6) p += 4;
    if (p + 2 > n) return b;
    const uint16_t cnt = uint16_t(d[p] | (d[p + 1] << 8));
    p += 2;
    for (int i = 0; i < cnt; ++i) {
        if (p >= n) return b;
        const int nl = d[p++];
        if (p + size_t(nl) > n) return b;
        BgfxUniform u;
        u.name.assign(reinterpret_cast<const char*>(d + p), size_t(nl));
        p += size_t(nl);
        if (p + 6 > n) return b;
        const int type = d[p++];
        p++;
        u.reg = d[p] | (d[p + 1] << 8);
        p += 2;
        u.count = d[p] | (d[p + 1] << 8);
        p += 2;
        if (ver >= 8) p += 2;
        if (ver >= 10) p += 2;
        u.type = type & 0x0F;
        u.stage = (type & 0x20) ? 2 : (type & 0x10) ? 1 : 0;
        b.uniforms.push_back(std::move(u));
    }
    if (p + 4 > n) return b;
    const uint32_t cs = uint32_t(d[p]) | (uint32_t(d[p + 1]) << 8) | (uint32_t(d[p + 2]) << 16) | (uint32_t(d[p + 3]) << 24);
    p += 4;
    if (p + cs > n) return b;
    b.dxbcOffset = p;
    b.dxbcSize = cs;
    b.ok = true;
    return b;
}
inline BgfxBlob parseBgfx(const std::vector<uint8_t>& v) { return parseBgfx(v.data(), v.size()); }

/// FNV-1a 64 over raw bytes: the hash `gw2dat_cli amat-census` names .bgfxsh files by.
inline uint64_t fnv1a64(const uint8_t* d, size_t n, uint64_t h = 1469598103934665603ull) {
    for (size_t i = 0; i < n; ++i) { h ^= d[i]; h *= 1099511628211ull; }
    return h;
}
inline uint64_t fnv1a64(const std::vector<uint8_t>& v) { return fnv1a64(v.data(), v.size()); }
inline uint64_t fnv1a64(const std::string& s, uint64_t h = 1469598103934665603ull) {
    return fnv1a64(reinterpret_cast<const uint8_t*>(s.data()), s.size(), h);
}

// ---- decoder -----------------------------------------------------------------

namespace detail {

struct Reader {
    const uint8_t* b = nullptr;
    size_t words = 0;
    uint32_t at(size_t w) const { uint32_t t = 0; if (w < words) std::memcpy(&t, b + w * 4, 4); return t; }
};

// Decodes one operand at `p` (advanced past it). False on anything it cannot decode.
inline bool readOperand(const Reader& r, size_t& p, size_t end, Operand& o, int depth = 0) {
    if (p >= end || depth > 3) return false;
    const size_t start = p;
    const uint32_t tok = r.at(p++);
    const uint32_t nc = tok & 3;
    if (nc == 3) return false;  // N-component: not used by VS/PS bytecode
    o.numComponents = nc == 0 ? 0 : nc == 1 ? 1 : 4;
    if (o.numComponents == 4) {
        o.selMode = uint8_t((tok >> 2) & 3);
        if (o.selMode == 0) {
            o.mask = uint8_t((tok >> 4) & 0xf);
        } else if (o.selMode == 1) {
            for (int c = 0; c < 4; ++c) o.swz[size_t(c)] = uint8_t((tok >> (4 + 2 * c)) & 3);
        } else if (o.selMode == 2) {
            const uint8_t s = uint8_t((tok >> 4) & 3);
            o.swz = {{s, s, s, s}};
        } else {
            return false;
        }
    }
    o.type = (tok >> 12) & 0xff;
    o.dims = uint8_t((tok >> 20) & 3);
    for (int k = 0; k < 3; ++k) o.rep[size_t(k)] = uint8_t((tok >> (22 + 3 * k)) & 7);
    if (tok >> 31) {
        o.extended = true;
        uint32_t e = 0;
        do {
            if (p >= end) return false;
            e = r.at(p++);
            const uint32_t etype = e & 0x3f;
            if (etype == 1) {
                o.modifier = uint8_t((e >> 6) & 0xff);
                o.minPrecision = uint8_t((e >> 14) & 7);
            } else if (etype != 0) {
                return false;
            }
        } while (e >> 31);
    }
    if (o.dims > 3) return false;
    for (uint32_t k = 0; k < o.dims; ++k) {
        const uint32_t rep = o.rep[k];
        if (rep == 0 || rep == 3) {
            if (p >= end) return false;
            o.idx[k] = r.at(p++);
        } else if (rep == 1 || rep == 4) {
            if (p + 1 >= end) return false;
            o.idx[k] = (uint64_t(r.at(p)) << 32) | r.at(p + 1);
            p += 2;
        } else if (rep != 2) {
            return false;
        }
        if (rep >= 2) {
            Operand sub;
            if (!readOperand(r, p, end, sub, depth + 1)) return false;
            o.rel[k] = int8_t(o.relative.size());
            o.relative.push_back(std::move(sub));
        }
    }
    if (o.type == kOpImm32) {
        const uint32_t n = o.numComponents == 4 ? 4 : o.numComponents == 1 ? 1 : 0;
        if (p + n > end) return false;
        for (uint32_t c = 0; c < n; ++c) o.imm[c] = r.at(p++);
    } else if (o.type == kOpImm64) {
        const uint32_t n = o.numComponents == 4 ? 8 : o.numComponents == 1 ? 2 : 0;
        if (p + n > end) return false;
        for (uint32_t c = 0; c < n; ++c) { const uint32_t v = r.at(p++); if (c < 4) o.imm[c] = v; }
    }
    o.tokenWords = uint32_t(p - start);
    return true;
}

inline void readSignature(const uint8_t* c, size_t n, bool v1, std::vector<SigElement>& out) {
    if (n < 8) return;
    uint32_t count, unk;
    std::memcpy(&count, c, 4);
    std::memcpy(&unk, c + 4, 4);
    const size_t es = v1 ? 32 : 24;
    if (count > 64 || 8 + size_t(count) * es > n) return;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = c + 8 + size_t(i) * es;
        uint32_t f[8] = {0};
        std::memcpy(f, e, es);
        SigElement s;
        size_t k = 0;
        if (v1) s.stream = f[k++];
        const uint32_t nameOff = f[k++];
        s.semanticIndex = f[k++];
        s.systemValue = f[k++];
        s.componentType = f[k++];
        s.reg = f[k++];
        const uint32_t m = f[k++];
        s.mask = uint8_t(m & 0xff);
        s.rwMask = uint8_t((m >> 8) & 0xff);
        if (v1) s.minPrecision = f[k];
        if (nameOff < n) {
            const char* nm = reinterpret_cast<const char*>(c + nameOff);
            size_t len = 0;
            while (nameOff + len < n && nm[len]) ++len;
            s.semantic.assign(nm, len);
        }
        out.push_back(std::move(s));
    }
}

}  // namespace detail

/// Decodes a DXBC container (the bytes a bgfx blob wraps).
inline Program decode(const uint8_t* d, size_t n) {
    Program prog;
    if (!d || n < 32 || std::memcmp(d, "DXBC", 4) != 0) return prog;
    uint32_t chunkCount;
    std::memcpy(&chunkCount, d + 28, 4);
    if (chunkCount > 32 || 32 + size_t(chunkCount) * 4 > n) return prog;
    const uint8_t* shex = nullptr;
    size_t shexSize = 0;
    for (uint32_t i = 0; i < chunkCount; ++i) {
        uint32_t off;
        std::memcpy(&off, d + 32 + i * 4, 4);
        if (size_t(off) + 8 > n) continue;
        uint32_t sz;
        std::memcpy(&sz, d + off + 4, 4);
        if (size_t(off) + 8 + sz > n) sz = uint32_t(n - off - 8);
        const uint8_t* c = d + off + 8;
        if (!std::memcmp(d + off, "ISGN", 4)) detail::readSignature(c, sz, false, prog.isgn);
        else if (!std::memcmp(d + off, "ISG1", 4)) detail::readSignature(c, sz, true, prog.isgn);
        else if (!std::memcmp(d + off, "OSGN", 4)) detail::readSignature(c, sz, false, prog.osgn);
        else if (!std::memcmp(d + off, "OSG1", 4)) detail::readSignature(c, sz, true, prog.osgn);
        else if ((!std::memcmp(d + off, "SHEX", 4) || !std::memcmp(d + off, "SHDR", 4)) && !shex) {
            shex = c;
            shexSize = sz;
        }
    }
    if (!shex || shexSize < 8) return prog;
    detail::Reader r{shex, shexSize / 4};
    const uint32_t ver = r.at(0);
    prog.minor = ver & 0xf;
    prog.major = (ver >> 4) & 0xf;
    prog.programType = (ver >> 16) & 0xffff;
    size_t words = r.at(1);
    if (words > r.words || words < 2) words = r.words;
    prog.ok = true;
    char buf[96];
    auto stop = [&](const char* what, size_t w, uint32_t op) {
        std::snprintf(buf, sizeof buf, "%s opcode %u (0x%x) at word %zu", what, op, op, w);
        prog.unhandled.emplace_back(buf);
    };
    for (size_t w = 2; w < words;) {
        const uint32_t tok = r.at(w);
        const uint32_t op = tok & 0x7ff;
        Instruction ins;
        ins.opcode = op;
        ins.token = tok;
        ins.wordOffset = uint32_t(w);
        for (size_t k = 0; k < 4; ++k) ins.head[k] = (w + k < words) ? r.at(w + k) : 0;
        if (op == kCustomData) {
            const uint32_t len = r.at(w + 1);
            if (len < 2 || w + len > words) { stop("bad custom-data length at", w, op); return prog; }
            ins.length = len;
            ins.decl = true;
            prog.hasCustomData = true;
            const uint32_t cls = tok >> 11;
            ins.payload.assign(len - 2, 0);
            for (uint32_t k = 2; k < len; ++k) ins.payload[k - 2] = r.at(w + k);
            if (cls == 3) prog.icb.insert(prog.icb.end(), ins.payload.begin(), ins.payload.end());  // immediate constant buffer
            prog.code.push_back(std::move(ins));
            w += len;
            continue;
        }
        const uint32_t len = (tok >> 24) & 0x7f;
        if (len == 0 || w + len > words) { stop("bad length for", w, op); return prog; }
        if (!opcodeName(op)) { stop("unknown", w, op); return prog; }
        ins.length = len;
        ins.decl = isDeclaration(op);
        const size_t end = w + len;
        size_t p = w + 1;
        if (!ins.decl) {
            ins.saturate = (tok >> 13) & 1;
            ins.testNonZero = (tok >> 18) & 1;
        }
        if (tok >> 31) {  // extended opcode tokens
            uint32_t e = 0;
            do {
                if (p >= end) { stop("truncated extended token in", w, op); return prog; }
                e = r.at(p++);
                ins.extended.push_back(e);
                const uint32_t et = e & 0x3f;
                if (et == 1) {  // sample controls: 4-bit signed texel offsets
                    for (int k = 0; k < 3; ++k) {
                        int v = int((e >> (9 + 4 * k)) & 0xf);
                        if (v & 8) v -= 16;
                        ins.texelOffset[size_t(k)] = int8_t(v);
                    }
                } else if (et == 2) {
                    ins.resourceDim = int((e >> 6) & 0x1f);
                }
            } while (e >> 31);
        }
        auto operand = [&](Operand& o) { return detail::readOperand(r, p, end, o); };
        bool okOps = true;
        if (ins.decl) {
            switch (op) {
            case kDclResource: {
                Operand o; okOps = operand(o);
                if (okOps && p < end) ins.payload.push_back(r.at(p++));
                if (okOps) {
                    prog.resources.push_back({o.reg(), (tok >> 11) & 0x1f, ins.payload.empty() ? 0 : ins.payload[0]});
                    ins.ops.push_back(std::move(o));
                }
                break;
            }
            case kDclConstantBuffer: {
                Operand o; okOps = operand(o);
                if (okOps) {
                    prog.cbuffers.push_back({uint32_t(o.idx[0]), uint32_t(o.idx[1]), ((tok >> 11) & 1) != 0});
                    ins.ops.push_back(std::move(o));
                }
                break;
            }
            case kDclSampler: {
                Operand o; okOps = operand(o);
                if (okOps) { prog.samplers.push_back(o.reg()); ins.ops.push_back(std::move(o)); }
                break;
            }
            case kDclInput: case kDclInputSgv: case kDclInputSiv:
            case kDclInputPs: case kDclInputPsSgv: case kDclInputPsSiv:
            case kDclOutput: case kDclOutputSgv: case kDclOutputSiv: {
                Operand o; okOps = operand(o);
                if (!okOps) break;
                IoDecl io;
                io.reg = o.reg();
                io.mask = o.mask;
                io.type = o.type;
                if (op == kDclInputPs || op == kDclInputPsSgv || op == kDclInputPsSiv) io.interpolation = (tok >> 11) & 0xf;
                if (op == kDclInputSgv || op == kDclInputSiv || op == kDclInputPsSgv || op == kDclInputPsSiv ||
                    op == kDclOutputSgv || op == kDclOutputSiv) {
                    if (p < end) { io.sysValue = r.at(p); ins.payload.push_back(r.at(p++)); }
                }
                ((op >= kDclOutput) ? prog.outputs : prog.inputs).push_back(io);
                ins.ops.push_back(std::move(o));
                break;
            }
            case kDclIndexRange: {
                Operand o; okOps = operand(o);
                if (okOps && p < end) ins.payload.push_back(r.at(p++));
                if (okOps) ins.ops.push_back(std::move(o));
                break;
            }
            case kDclTemps:
                if (p < end) { prog.temps = r.at(p); ins.payload.push_back(r.at(p++)); }
                break;
            case kDclIndexableTemp:
                if (p + 3 <= end) {
                    prog.indexableTemps.push_back({r.at(p), r.at(p + 1), r.at(p + 2)});
                    for (int k = 0; k < 3; ++k) ins.payload.push_back(r.at(p++));
                }
                break;
            case kDclGlobalFlags:
                prog.globalFlags = (tok >> 11) & 0x1fff;
                break;
            default:
                // Every other declaration (geometry/hull/compute/UAV/interface): its
                // DWORDs are kept raw; the length field already bounds them.
                while (p < end) ins.payload.push_back(r.at(p++));
                break;
            }
            if (okOps) while (p < end) ins.payload.push_back(r.at(p++));
        } else {
            if (op == kInterfaceCall && p < end) ins.payload.push_back(r.at(p++));  // function index
            while (okOps && p < end) {
                Operand o;
                okOps = operand(o);
                if (okOps) ins.ops.push_back(std::move(o));
            }
        }
        if (!okOps || p != end) { stop("operand layout of", w, op); return prog; }
        prog.code.push_back(std::move(ins));
        w = end;
    }
    prog.complete = true;
    return prog;
}
inline Program decode(const std::vector<uint8_t>& v) { return decode(v.data(), v.size()); }

/// Decodes the DXBC wrapped by a bgfx blob.
inline Program decodeBgfx(const uint8_t* d, size_t n, BgfxBlob* blobOut = nullptr) {
    BgfxBlob b = parseBgfx(d, n);
    Program p;
    if (b.ok) p = decode(d + b.dxbcOffset, b.dxbcSize);
    if (blobOut) *blobOut = std::move(b);
    return p;
}

// ---- printing (diagnostics and the D3DDisassemble cross-check) ---------------

inline std::string componentMaskString(uint8_t mask) {
    std::string s;
    for (int c = 0; c < 4; ++c) if ((mask >> c) & 1) s.push_back("xyzw"[c]);
    return s;
}

/// Prints an operand in D3DDisassemble's spelling (registers, indices, masks and
/// swizzles exactly; literal formatting approximated).
inline std::string operandString(const Operand& o, uint32_t opcode = 0) {
    (void)opcode;
    std::string s;
    char b[64];
    auto idxStr = [&](int k) {
        std::string r;
        if (o.rel[size_t(k)] >= 0) {
            r = operandString(o.relative[size_t(o.rel[size_t(k)])]);
            if (o.idx[size_t(k)]) { std::snprintf(b, sizeof b, " + %llu", (unsigned long long)o.idx[size_t(k)]); r += b; }
        } else {
            std::snprintf(b, sizeof b, "%llu", (unsigned long long)o.idx[size_t(k)]);
            r = b;
        }
        return r;
    };
    const char* prefix = nullptr;
    switch (o.type) {
    case kOpTemp: prefix = "r"; break;
    case kOpInput: prefix = "v"; break;
    case kOpOutput: prefix = "o"; break;
    case kOpIndexableTemp: prefix = "x"; break;
    case kOpSampler: prefix = "s"; break;
    case kOpResource: prefix = "t"; break;
    case kOpConstantBuffer: prefix = "cb"; break;
    case kOpImmConstantBuffer: prefix = "icb"; break;
    case kOpLabel: prefix = "l"; break;
    case kOpUav: prefix = "u"; break;
    case kOpTgsm: prefix = "g"; break;
    default: break;
    }
    if (o.type == kOpImm32) {
        s = "l(";
        const int n = o.numComponents == 4 ? 4 : 1;
        for (int c = 0; c < n; ++c) {
            if (c) s += ", ";
            const uint32_t bits = o.imm[size_t(c)];
            // small integers (denormal bit patterns) print as integers, like D3DDisassemble's integer ops
            if (bits != 0 && (bits < 0x10000u || bits > 0xffff0000u)) std::snprintf(b, sizeof b, "%d", int32_t(bits));
            else std::snprintf(b, sizeof b, "%f", double(o.immf(c)));
            s += b;
        }
        s += ")";
        return s;
    }
    if (o.type == kOpNull) return "null";
    if (o.type == kOpOutputDepth) s = "oDepth";
    else if (o.type == kOpOutputCoverageMask) s = "oMask";
    else if (o.type == kOpInputPrimitiveId) s = "vPrim";
    else if (o.type == kOpInputCoverageMask) s = "vCoverage";
    else if (prefix) {
        s = prefix;
        // single-index register files print the index inline unless relative (r0, v3, t15, x0[r1.x])
        const bool bracketFirst = o.rel[0] >= 0 || o.type == kOpImmConstantBuffer;
        if (o.dims >= 1) s += bracketFirst ? "[" + idxStr(0) + "]" : idxStr(0);
        for (int k = 1; k < o.dims; ++k) s += "[" + idxStr(k) + "]";
    } else {
        std::snprintf(b, sizeof b, "op%u", o.type);
        s = b;
    }
    if (o.numComponents == 4) {
        if (o.selMode == 0) {
            if (o.mask && o.mask != 0xf) s += "." + componentMaskString(o.mask);
            else if (o.mask == 0xf) s += ".xyzw";
        } else if (o.selMode == 1) {
            s += '.';
            for (int c = 0; c < 4; ++c) s.push_back("xyzw"[o.swz[size_t(c)]]);
        } else {
            s += '.';
            s.push_back("xyzw"[o.swz[0]]);
        }
    }
    if (o.modifier == 1) s = "-" + s;
    else if (o.modifier == 2) s = "|" + s + "|";
    else if (o.modifier == 3) s = "-|" + s + "|";
    return s;
}

/// Mnemonic with _sat / _z / _nz suffixes (not the _indexable(...) decoration).
inline std::string mnemonic(const Instruction& ins) {
    const char* nm = opcodeName(ins.opcode);
    std::string m = nm ? nm : "?";
    if (ins.opcode == kDiscard || ins.opcode == kIf || ins.opcode == kBreakc || ins.opcode == kContinuec ||
        ins.opcode == kRetc || ins.opcode == kCallc)
        m += ins.testNonZero ? "_nz" : "_z";
    if (ins.saturate) m += "_sat";
    return m;
}

inline std::string instructionString(const Instruction& ins) {
    std::string s = mnemonic(ins);
    for (size_t i = 0; i < ins.ops.size(); ++i) s += (i ? ", " : " ") + operandString(ins.ops[i], ins.opcode);
    return s;
}

// ---- legacy-equivalent predicates (parity with gw2model.hpp's raw scanners) ---
//
// These reproduce the OLD scanners' answers from the decoded program, quirks
// included, so the decoder can be proven against them shader by shader. The old
// walkers stop at the first token whose length bits are 0 -- a custom-data block --
// so `legacyTruncated` reports when that cut-off applied and the predicates honour it.

/// Index of the first instruction the legacy walkers never reached (custom data), or code.size().
inline size_t legacyEnd(const Program& p) {
    for (size_t i = 0; i < p.code.size(); ++i)
        if (p.code[i].opcode == kCustomData) return i;
    return p.code.size();
}
inline bool legacyTruncated(const Program& p) { return legacyEnd(p) < p.code.size(); }

/// dxbcHasDiscard: any `discard`.
inline bool legacyHasDiscard(const Program& p) {
    const size_t e = legacyEnd(p);
    for (size_t i = 0; i < e; ++i) if (p.code[i].opcode == kDiscard) return true;
    return false;
}

/// dxbcHasTextureDiscard: a discard after any sample (opcodes 69..74) of a t<12
/// resource; a register-relative index in the first three operands of a sample
/// returns false outright.
inline bool legacyHasTextureDiscard(const Program& p) {
    const size_t e = legacyEnd(p);
    bool sampled = false;
    for (size_t i = 0; i < e; ++i) {
        const Instruction& ins = p.code[i];
        if (ins.opcode == kDiscard && sampled) return true;
        if (ins.opcode >= kSample && ins.opcode <= kSampleB) {
            for (size_t k = 0; k < 3 && k < ins.ops.size(); ++k) {
                const Operand& o = ins.ops[k];
                for (int j = 0; j < o.dims; ++j)
                    if (o.rep[size_t(j)] >= 2) return false;
                if (k == 2 && o.type == kOpResource && o.dims >= 1 && o.idx[0] < 12) sampled = true;
            }
        }
    }
    return false;
}

/// dxbcAlphaIsConstant: every write to an o#.w is `mov` from cb/immediate. Decided
/// on the decoded destination and source operands; where the old walker read a
/// DWORD that is not an operand token (the DWORD after the opcode token is an
/// extended opcode token, a declaration payload or, for a one-DWORD instruction,
/// the next opcode token) its reading of that raw DWORD is reproduced.
inline bool legacyAlphaIsConstant(const Program& p) {
    const size_t e = legacyEnd(p);
    for (size_t i = 0; i < e; ++i) {
        const Instruction& ins = p.code[i];
        if (ins.opcode == kDclOutput || ins.opcode == kDclOutputSgv || ins.opcode == kDclOutputSiv) continue;
        if (ins.length == 1 && i + 1 == p.code.size()) continue;  // `w + 1 < words` ends the old loop
        const bool operandFirst = ins.extended.empty() && !ins.ops.empty();
        if (operandFirst) {
            const Operand& d0 = ins.ops[0];
            if (d0.type != kOpOutput || d0.numComponents != 4 || d0.selMode != 0 || !(d0.mask & 0x8)) continue;
            if (ins.opcode != kMov) return false;
            if (d0.extended || d0.dims != 1 || d0.rep[0] != 0 || ins.ops.size() < 2) return false;
            const uint32_t srcType = ins.ops[1].type;
            if (srcType != kOpConstantBuffer && srcType != kOpImm32) return false;
            continue;
        }
        const uint32_t dst = ins.head[1];
        if (((dst >> 12) & 0xff) != kOpOutput || ((dst >> 2) & 3) != 0 || !((dst >> 4) & 0x8)) continue;
        if (ins.opcode != kMov) return false;
        if (dst & 0x80000000u) return false;
        if (((dst >> 20) & 3) != 1 || ((dst >> 22) & 7) != 0) return false;
        const uint32_t srcType = (ins.head[3] >> 12) & 0xff;
        if (srcType != kOpConstantBuffer && srcType != kOpImm32) return false;
    }
    return true;
}

/// dxbcWritesNormalEncode: two {0.5,0.5,0.5,0} literal groups 20 bytes apart, i.e.
/// two consecutive 4-component immediate operands with that value (the second
/// without extended operand tokens), anywhere in the token stream. Custom data is
/// scanned as raw words for the same pattern.
inline bool legacyWritesNormalEncode(const Program& p) {
    static const uint32_t kHalf = 0x3f000000u;
    auto isHalf3 = [](const Operand& o) {
        return o.type == kOpImm32 && o.numComponents == 4 && o.imm[0] == kHalf && o.imm[1] == kHalf &&
               o.imm[2] == kHalf && o.imm[3] == 0;
    };
    for (const Instruction& ins : p.code) {
        if (ins.opcode == kCustomData) {
            const auto& v = ins.payload;
            for (size_t k = 0; k + 9 <= v.size(); ++k)
                if (v[k] == kHalf && v[k + 1] == kHalf && v[k + 2] == kHalf && v[k + 3] == 0 && v[k + 5] == kHalf &&
                    v[k + 6] == kHalf && v[k + 7] == kHalf && v[k + 8] == 0)
                    return true;
            continue;
        }
        for (size_t k = 0; k + 1 < ins.ops.size(); ++k)
            if (isHalf3(ins.ops[k]) && isHalf3(ins.ops[k + 1]) && ins.ops[k + 1].tokenWords == 5) return true;
    }
    return false;
}

}  // namespace castlemist::dxbc
