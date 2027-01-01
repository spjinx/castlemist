/// @file
/// @brief Small edits to a game shader's bytecode. For the Shader view's debug tools: a movable
///        alpha-cutout value, and the normal map as the shader itself reads it. For the Map
///        Window: a vertex shader that draws many copies in one call (with_instances).
///
/// The game's shader stays the one that draws: its own vertex shader, UV sets, scrolling and
/// textures. Each edit repeats one of the shader's own texture samples (same coordinates, same
/// sampler, same options) into a register nothing else uses, and only then compares it or writes
/// it out. So nothing about the material is guessed. A shader this cannot edit safely is left
/// alone: the functions return an empty vector.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

#include "castlemist/native/dxbc_ir.hpp"
#include "castlemist/native/dxbc_slice.hpp"

namespace castlemist::render::dxbc_patch {

/// The pixel constant buffer the edited cutout reads its value from (register b13; the game's
/// shaders use b0 only, and with_cutoff refuses one that declares b13).
inline constexpr uint32_t kCutoffRegister = 13;

/// The hash a DXBC container carries at byte 4: MD5 with its own final block, over byte 20 on.
/// Direct3D refuses a shader whose hash does not match its bytes.
inline void container_hash(const uint8_t* file, size_t size, uint32_t out[4]) {
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int R[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    uint32_t s[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const auto block = [&](const uint8_t* p) {
        uint32_t w[16];
        std::memcpy(w, p, 64);
        uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f;
            int g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
            else { f = c ^ (b | ~d); g = (7 * i) & 15; }
            const uint32_t t = a + f + K[i] + w[g];
            const int r = R[i / 16][i & 3];
            a = d; d = c; c = b;
            b += (t << r) | (t >> (32 - r));
        }
        s[0] += a; s[1] += b; s[2] += c; s[3] += d;
    };
    const uint8_t* data = file + 20;
    const size_t n = size - 20, whole = n & ~size_t(63), rest = n - whole;
    for (size_t i = 0; i < whole; i += 64) block(data + i);
    const uint32_t bits = static_cast<uint32_t>(n * 8), tail = (bits >> 2) | 1;
    uint8_t last[64] = {0};
    if (rest >= 56) {
        std::memcpy(last, data + whole, rest);
        last[rest] = 0x80;
        block(last);
        std::memset(last, 0, sizeof last);
        std::memcpy(last, &bits, 4);
    } else {
        std::memcpy(last, &bits, 4);
        std::memcpy(last + 4, data + whole, rest);
        last[4 + rest] = 0x80;
    }
    std::memcpy(last + 60, &tail, 4);
    block(last);
    std::memcpy(out, s, 16);
}

namespace detail {

using Words = std::vector<uint32_t>;

inline uint32_t u32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
inline void put(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }

/// The byte offset of the SHEX / SHDR chunk header, or 0.
inline size_t code_chunk(const std::vector<uint8_t>& b, uint32_t* index = nullptr) {
    if (b.size() < 32 || std::memcmp(b.data(), "DXBC", 4) != 0) return 0;
    const uint32_t n = u32(b, 28);
    if (n > 64 || 32 + size_t(n) * 4 > b.size()) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t at = u32(b, 32 + size_t(i) * 4);
        if (at + 8 > b.size()) return 0;
        if (std::memcmp(b.data() + at, "SHEX", 4) != 0 && std::memcmp(b.data() + at, "SHDR", 4) != 0) continue;
        if (at + 8 + size_t(u32(b, at + 4)) > b.size()) return 0;
        if (index) *index = i;
        return at;
    }
    return 0;
}

/// @p dxbc with each instruction replaced by what @p edit makes of it: called with the
/// instruction's index in Program::code and its words, it may change or empty them and may add
/// words before them. Sizes, chunk offsets and the hash are put right after.
inline std::vector<uint8_t> rebuild(const std::vector<uint8_t>& dxbc, const dxbc::Program& p,
                                    const std::function<void(size_t, Words& before, Words& own)>& edit) {
    uint32_t chunk = 0;
    const size_t at = code_chunk(dxbc, &chunk);
    if (!at) return {};
    const uint32_t old_bytes = u32(dxbc, at + 4);
    const size_t body = at + 8;
    Words out = {u32(dxbc, body), 0};
    size_t next = 2;
    for (size_t i = 0; i < p.code.size(); ++i) {
        const dxbc::Instruction& in = p.code[i];
        if (in.wordOffset != next || (size_t(in.wordOffset) + in.length) * 4 > old_bytes) return {};   // not the layout expected
        next += in.length;
        Words before, own(in.length);
        std::memcpy(own.data(), dxbc.data() + body + size_t(in.wordOffset) * 4, size_t(in.length) * 4);
        edit(i, before, own);
        out.insert(out.end(), before.begin(), before.end());
        out.insert(out.end(), own.begin(), own.end());
    }
    out[1] = static_cast<uint32_t>(out.size());
    std::vector<uint8_t> r(dxbc.begin(), dxbc.begin() + static_cast<std::ptrdiff_t>(body));
    r.resize(body + out.size() * 4);
    std::memcpy(r.data() + body, out.data(), out.size() * 4);
    r.insert(r.end(), dxbc.begin() + static_cast<std::ptrdiff_t>(body + old_bytes), dxbc.end());
    const uint32_t delta = static_cast<uint32_t>(out.size() * 4) - old_bytes;
    put(r, at + 4, old_bytes + delta);
    put(r, 24, static_cast<uint32_t>(r.size()));
    for (uint32_t i = 0; i < u32(r, 28); ++i)
        if (const uint32_t off = u32(r, 32 + size_t(i) * 4); off > at) put(r, 32 + size_t(i) * 4, off + delta);
    uint32_t h[4];
    container_hash(r.data(), r.size(), h);
    std::memcpy(r.data() + 4, h, 16);
    return r;
}

/// Sample instruction @p in (its words @p own) again, all four channels in the texture's own
/// order, into temp @p temp. Empty when its operands are not a plain sample's.
inline Words sample_again(const dxbc::Instruction& in, const Words& own, uint32_t temp) {
    if (in.ops.size() < 4 || in.ops[2].type != dxbc::kOpResource || in.ops[2].numComponents != 4) return {};
    if (in.opcode != dxbc::kSample && in.opcode != dxbc::kSampleB && in.opcode != dxbc::kSampleL && in.opcode != dxbc::kSampleD)
        return {};
    const size_t head = 1 + in.extended.size(), dst = in.ops[0].tokenWords, coord = in.ops[1].tokenWords;
    if (head + dst + coord >= own.size()) return {};
    Words w(own.begin(), own.begin() + static_cast<std::ptrdiff_t>(head));
    w.push_back(0x001000F2u);   // rN.xyzw
    w.push_back(temp);
    w.insert(w.end(), own.begin() + static_cast<std::ptrdiff_t>(head + dst), own.end());
    uint32_t& res = w[head + 2 + coord];
    res = (res & ~0xFFCu) | (1u << 2) | (0xE4u << 4);   // .xyzw
    w[0] = (w[0] & ~(0x7Fu << 24)) | (static_cast<uint32_t>(w.size()) << 24);
    return w;
}

inline bool plain_ps(const dxbc::Program& p) {
    // The instruction layout below is Shader Model 4 / 5.0's; 5.1 indexes buffers differently.
    return p.ok && p.complete && p.programType == 0 && p.temps > 0 && p.indexableTemps.size() < 64 &&
           !(p.major == 5 && p.minor > 0);
}

/// dcl_temps, or the words of one with @p extra more.
inline void more_temps(const dxbc::Instruction& in, Words& own, uint32_t extra) {
    if (in.opcode == dxbc::kDclTemps && own.size() == 2) own[1] += extra;
}

}  // namespace detail

/// One alpha test of a pixel shader: its n-th discard compares channel @p channel of the texture
/// at @p slot (ShaderRecipe::discard's colour entries, in that order).
struct Cutout {
    int discard = -1;
    int slot = -1;
    int channel = 3;
};

/// @p dxbc with its alpha test @p cut asking "is that channel below b13[0].x" in place of the
/// shader's own number. Empty when the shader cannot be edited: not decoded whole, it loops, the
/// test or its sample sits inside a branch, or the sample is not found.
inline std::vector<uint8_t> with_cutoff(const std::vector<uint8_t>& dxbc, const Cutout& cut) {
    using namespace detail;
    const dxbc::Program p = dxbc::decode(dxbc);
    if (!plain_ps(p) || cut.discard < 0 || cut.channel < 0 || cut.channel > 3) return {};
    for (const dxbc::CbDecl& c : p.cbuffers) if (c.reg == kCutoffRegister) return {};
    const dxbc::Slice slice(p);
    if (static_cast<size_t>(cut.discard) >= slice.discards.size()) return {};
    const dxbc::DiscardSink& sink = slice.discards[static_cast<size_t>(cut.discard)];
    if (!sink.guards.empty() || sink.instr < 0 || slice.hasLoop) return {};
    int sample = -1;
    for (int lf : slice.leaves(sink.cond)) {
        const dxbc::Node& n = slice.nodes[static_cast<size_t>(lf)];
        if (n.kind == dxbc::NodeKind::Tex && static_cast<int>(n.a) == cut.slot && static_cast<int>(n.b) == cut.channel) sample = n.instr;
    }
    if (sample < 0 || sample > sink.instr) return {};
    int depth = 0;   // the test goes where the sample is, so that must always run
    for (int i = 0; i < sample; ++i) {
        const uint32_t op = p.code[static_cast<size_t>(i)].opcode;
        depth += (op == dxbc::kIf || op == dxbc::kSwitch) - (op == dxbc::kEndif || op == dxbc::kEndswitch);
    }
    if (depth != 0) return {};
    const uint32_t r = p.temps, ch = static_cast<uint32_t>(cut.channel);
    bool declared = false, sampled = false;
    std::vector<uint8_t> out = rebuild(dxbc, p, [&](size_t i, Words& before, Words& own) {
        const dxbc::Instruction& in = p.code[i];
        if (!declared && in.opcode != dxbc::kDclGlobalFlags) {
            before = {0x04000000u | dxbc::kDclConstantBuffer, 0x00208E46u, kCutoffRegister, 1};
            declared = true;
        }
        more_temps(in, own, 1);
        if (static_cast<int>(i) == sample) {
            const Words again = sample_again(in, own, r);
            sampled = !again.empty();
            before.insert(before.end(), again.begin(), again.end());
            const Words test = {0x08000000u | dxbc::kLt, 0x00100012u, r, 0x0010000Au | (ch << 4), r,
                                0x0020800Au, kCutoffRegister, 0,           // lt rN.x, rN.<channel>, cb13[0].x
                                0x03040000u | dxbc::kDiscard, 0x0010000Au, r};   // discard_nz rN.x
            before.insert(before.end(), test.begin(), test.end());
        }
        if (static_cast<int>(i) == sink.instr) own.clear();
    });
    return sampled ? out : std::vector<uint8_t>();
}

/// The first instruction of @p p that samples the texture at @p slot and can be repeated, or -1.
inline int first_sample(const dxbc::Program& p, int slot) {
    for (size_t i = 0; slot >= 0 && i < p.code.size(); ++i) {
        const dxbc::Instruction& in = p.code[i];
        if (!in.decl && dxbc::isSample(in.opcode) && in.ops.size() >= 4 && in.ops[2].type == dxbc::kOpResource &&
            static_cast<int>(in.ops[2].reg()) == slot && !detail::sample_again(in, detail::Words(in.length), 0).empty())
            return static_cast<int>(i);
    }
    return -1;
}

/// @p dxbc writing, in place of its shading, the texel its first sample of texture @p slot
/// read (alpha 1). With @p slot -1, or a shader that never samples it, the grey of a surface
/// without a normal map (alpha 0.5). Its discards stay. Empty when it cannot be edited or
/// writes no alpha, which is what tells the two apart.
inline std::vector<uint8_t> with_sample_output(const std::vector<uint8_t>& dxbc, int slot) {
    using namespace detail;
    const dxbc::Program p = dxbc::decode(dxbc);
    if (!plain_ps(p)) return {};
    uint32_t target = ~0u, mask = 0;
    for (const dxbc::SigElement& e : p.osgn)
        if (_stricmp(e.semantic.c_str(), "SV_Target") == 0 && e.semanticIndex == 0) { target = e.reg; mask = e.mask; }
    if (target == ~0u || mask != 15) return {};
    const int sample = first_sample(p, slot);
    const uint32_t r = p.temps;
    const auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    bool started = false, wrote = false;
    std::vector<uint8_t> out = rebuild(dxbc, p, [&](size_t i, Words& before, Words& own) {
        const dxbc::Instruction& in = p.code[i];
        more_temps(in, own, 1);
        if (!in.decl && in.opcode != dxbc::kCustomData && !started) {
            started = true;
            before = {0x08000000u | dxbc::kMov, 0x001000F2u, r, 0x00004002u, bits(0.35f), bits(0.35f), bits(0.35f), bits(0.5f)};
        }
        if (static_cast<int>(i) == sample) {
            const Words again = sample_again(in, own, r);
            before.insert(before.end(), again.begin(), again.end());
            const Words one = {0x05000000u | dxbc::kMov, 0x00100082u, r, 0x00004001u, bits(1.0f)};   // rN.w = 1
            before.insert(before.end(), one.begin(), one.end());
        }
        if (in.opcode == dxbc::kRet || in.opcode == dxbc::kRetc) {
            const Words mov = {0x05000000u | dxbc::kMov, 0x00102002u | (mask << 4), target, 0x00100E46u, r};
            before.insert(before.end(), mov.begin(), mov.end());
            wrote = true;
        }
    });
    return wrote ? out : std::vector<uint8_t>();
}

// ---- a skinned vertex shader fed with floats ----

/// @p dxbc (a vertex shader) reading its normal, tangent and bitangent as plain floats. The game's skinned shaders
/// unpack four bytes, 2 * v.zyx - 1; the edited one takes v.xyz as it is. Empty when it does not unpack them, or reads
/// one of them in any other way.
inline std::vector<uint8_t> with_float_frame(const std::vector<uint8_t>& dxbc) {
    using detail::Words;
    const dxbc::Program p = dxbc::decode(dxbc);
    if (!p.ok || !p.complete || p.programType != 1 || (p.major == 5 && p.minor > 0)) return {};
    uint32_t frame = 0;   // the input registers of the three
    for (const dxbc::SigElement& e : p.isgn)
        if (e.reg < 32 && (e.semantic == "NORMAL" || e.semantic == "TANGENT" || e.semantic == "BITANGENT" || e.semantic == "BINORMAL"))
            frame |= 1u << e.reg;
    const auto reads = [&](const dxbc::Operand& o) { return o.type == dxbc::kOpInput && o.dims == 1 && o.reg() < 32 && (frame >> o.reg() & 1); };
    bool found = false, bad = false;
    std::vector<uint8_t> out = detail::rebuild(dxbc, p, [&](size_t i, Words&, Words& own) {
        const dxbc::Instruction& c = p.code[i];
        if (c.decl || std::none_of(c.ops.begin(), c.ops.end(), reads)) return;
        // mad rN.xyz, vN.zyxz, l(2, 2, 2, 0), l(-1, -1, -1, 0), into any three of the four
        const auto four = [](const dxbc::Operand& o) { return o.type == dxbc::kOpImm32 && o.numComponents == 4; };
        bool plain = c.opcode == dxbc::kMad && c.ops.size() == 4 && reads(c.ops[1]) && !c.ops[1].modifier && !c.ops[1].extended &&
                     c.ops[1].numComponents == 4 && c.ops[1].selMode == 1 && four(c.ops[2]) && four(c.ops[3]);
        for (int k = 0; plain && k < 4; ++k)
            if (c.ops[0].mask >> k & 1) plain = c.ops[1].swz[static_cast<size_t>(k)] < 3 && c.ops[2].immf(k) == 2 && c.ops[3].immf(k) == -1;
        const size_t v = 1 + c.extended.size() + (c.ops.empty() ? 0 : c.ops[0].tokenWords);
        if (!plain || v + c.ops[1].tokenWords + 10 != own.size()) {
            bad = true;
            return;
        }
        const size_t two = v + c.ops[1].tokenWords + 1, less = two + 5;
        for (size_t k = 0; k < 4; ++k) {
            if (!(c.ops[0].mask >> k & 1)) continue;
            const size_t at = 4 + 2 * k;   // the swizzle's bits: x for z, z for x
            own[v] = (own[v] & ~(3u << at)) | static_cast<uint32_t>(2 - c.ops[1].swz[k]) << at;
            own[two + k] = 0x3F800000u, own[less + k] = 0;   // times 1, plus 0
        }
        found = true;
    });
    return found && !bad ? out : std::vector<uint8_t>();
}

// ---- many copies in one draw ----

/// How many instances a shader edited by with_instances can hold at most when its constants fill
/// @p vec4s registers: a constant buffer has 4096.
inline uint32_t instances_per_draw(size_t vec4s) { return vec4s ? static_cast<uint32_t>(4096 / vec4s) : 0; }

/// The constant buffer an edited shader reads each copy's own values from (the game's shaders use b0 only).
inline constexpr uint32_t kCopiesRegister = 1;

/// @p dxbc (a vertex shader) drawing many copies in one call: the registers of its b0 that are in @p own
/// (first the register, then its place among a copy's own values) come from b1 at SV_InstanceID x @p vec4s
/// + place, all others stay in b0 for all copies. So a single instanced draw does what one draw per
/// instance did, with the same arithmetic. Empty when it cannot be edited: not decoded whole, no temps or
/// b0, a b0 already indexed by a register, a b1, an instance id of its own, or no free input.
inline std::vector<uint8_t> with_instances(const std::vector<uint8_t>& dxbc, const std::vector<std::pair<uint32_t, uint32_t>>& own_values,
                                           uint32_t vec4s) {
    using detail::put, detail::u32, detail::Words;
    const dxbc::Program p = dxbc::decode(dxbc);
    const uint32_t copies = instances_per_draw(vec4s);
    if (!p.ok || !p.complete || p.programType != 1 || !p.temps || (p.major == 5 && p.minor > 0) || copies < 2) return {};
    bool b0 = false;
    for (const dxbc::CbDecl& c : p.cbuffers) {
        if (c.reg == kCopiesRegister) return {};
        if (c.reg != 0) continue;
        b0 = true;
        if (c.dynamicIndexed) return {};
    }
    if (!b0) return {};
    for (const auto& [reg, place] : own_values)
        if (place >= vec4s) return {};
    uint32_t input = 0;
    for (const dxbc::SigElement& e : p.isgn) {
        input = std::max(input, e.reg + 1);
        if (e.systemValue) return {};
    }
    for (const dxbc::IoDecl& d : p.inputs) input = std::max(input, d.reg + 1);
    if (input >= 32) return {};

    // The input signature: one more element, its name after the others.
    std::vector<uint8_t> in = dxbc;
    {
        size_t at = 0;
        for (uint32_t i = 0; i < u32(in, 28) && !at; ++i)
            if (const uint32_t o = u32(in, 32 + size_t(i) * 4); size_t(o) + 16 <= in.size() && std::memcmp(in.data() + o, "ISGN", 4) == 0) at = o;
        if (!at) return {};
        const uint32_t bytes = u32(in, at + 4), n = u32(in, at + 8);
        const size_t body = at + 8, names = body + 8 + size_t(n) * 24;
        if (body + bytes > in.size() || names > body + bytes) return {};
        for (uint32_t i = 0; i < n; ++i) put(in, body + 8 + size_t(i) * 24, u32(in, body + 8 + size_t(i) * 24) + 24);
        const uint32_t element[6] = {bytes + 24, 0, 8 /* D3D_NAME_INSTANCE_ID */, 1 /* uint */, input, 0x0101u};
        const char name[16] = "SV_InstanceID";
        in.insert(in.begin() + static_cast<std::ptrdiff_t>(body + bytes), name, name + sizeof name);
        const auto* e = reinterpret_cast<const uint8_t*>(element);
        in.insert(in.begin() + static_cast<std::ptrdiff_t>(names), e, e + sizeof element);
        constexpr uint32_t kMore = sizeof element + sizeof name;
        put(in, body, n + 1);
        put(in, at + 4, bytes + kMore);
        put(in, 24, static_cast<uint32_t>(in.size()));
        for (uint32_t i = 0; i < u32(in, 28); ++i)
            if (const uint32_t o = u32(in, 32 + size_t(i) * 4); o > at) put(in, 32 + size_t(i) * 4, o + kMore);
    }

    size_t first = p.code.size();   // the first instruction after the declarations
    for (size_t i = 0; i < p.code.size() && first == p.code.size(); ++i)
        if (!dxbc::isDeclaration(p.code[i].opcode)) first = i;
    bool declared = false, bad = first == p.code.size();
    const uint32_t temp = p.temps;
    std::vector<uint8_t> out = detail::rebuild(in, p, [&](size_t i, Words& before, Words& own) {
        const dxbc::Instruction& c = p.code[i];
        if (c.opcode == dxbc::kDclConstantBuffer) {
            if (own.size() != 4) bad = true;
            else if (own[2] == 0) before = {own[0] | 1u << 11 /* dynamicIndexed */, own[1], kCopiesRegister, vec4s * copies};
            return;
        }
        if (c.opcode == dxbc::kDclTemps) {
            before = {dxbc::kDclInputSgv | 4u << 24, 0x00101012u, input, 8};   // dcl_input_sgv vN.x, instance_id
            detail::more_temps(c, own, 1);
            declared = true;
        }
        if (i < first) return;
        if (i == first)   // imul null, rT.x, vN.x, l(vec4s)
            before = {38u | 8u << 24, 0x0000D000u, 0x00100012u, temp, 0x0010100Au, input, 0x00004001u, vec4s};
        size_t at = 1 + c.extended.size();
        for (const dxbc::Operand& o : c.ops) {
            const size_t end = at + o.tokenWords;
            if (end > own.size()) { bad = true; return; }
            for (const dxbc::Operand& r : o.relative) bad = bad || r.type == dxbc::kOpConstantBuffer;
            at = end;
            if (o.type != dxbc::kOpConstantBuffer || o.reg() != 0) continue;
            if (o.dims != 2 || o.rep[0] != 0 || o.rep[1] != 0) { bad = true; return; }
            const auto it = std::find_if(own_values.begin(), own_values.end(), [&](const auto& v) { return v.first == o.idx[1]; });
            if (it == own_values.end()) continue;
            own[end - 2] = kCopiesRegister;
            own[end - 1] = it->second;
            own[end - o.tokenWords] |= 3u << 25;   // the register: an immediate plus rT.x
            own.insert(own.begin() + static_cast<std::ptrdiff_t>(end), {0x0010000Au, temp});
            at += 2;
        }
        if (own.size() > 127) bad = true;
        else if (c.opcode != dxbc::kCustomData) own[0] = (own[0] & ~(0x7Fu << 24)) | static_cast<uint32_t>(own.size()) << 24;
    });
    if (bad || !declared) return {};
    return out;
}

}  // namespace castlemist::render::dxbc_patch
