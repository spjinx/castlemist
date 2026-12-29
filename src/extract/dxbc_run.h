/// @file
/// @brief Runs a decoded vertex or pixel shader (native/dxbc_ir.hpp) on the CPU, one vertex or
///        pixel at a time: what see_through.cpp asks a material's own shaders for its opacity with.
///
/// Only the instructions GW2's material shaders use. ShaderRun::ok() is false for any other, for a
/// program that did not decode completely and for one that asks for more registers than a shader can
/// have (a damaged file): the caller then leaves the material as it was.
/// Derivatives are 0 and a texture's lod is not used.
#pragma once

#include "castlemist/native/dxbc_ir.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace castlemist::extract {

union Reg4 {
    float f[4];
    uint32_t u[4];
    int32_t i[4];
};

/// bfi, which dxbc_ir.hpp decodes but does not name.
inline constexpr uint32_t kBfi = 140;

class ShaderRun {
public:
    explicit ShaderRun(castlemist::dxbc::Program p) : p_(std::move(p)) { ok_ = p_.ok && p_.complete && link(); }

    bool ok() const { return ok_; }
    const castlemist::dxbc::Program& program() const { return p_; }
    const std::vector<size_t>& jumps() const { return jump_; }   ///< by instruction: where an if or an else goes on

    /// The registers of one run. Reuse it: nothing is allocated after the first.
    struct State {
        std::vector<Reg4> temps, in, out;
        std::vector<std::vector<Reg4>> arrays;
        bool discarded = false;
    };
    State make_state() const {
        State s;
        s.temps.resize(std::max<uint32_t>(p_.temps, 1));
        s.in.resize(kIo);
        s.out.resize(kIo);
        for (const auto& d : p_.indexableTemps) {
            if (s.arrays.size() <= d.reg) s.arrays.resize(size_t(d.reg) + 1);
            s.arrays[d.reg].resize(d.count);
        }
        return s;
    }

    /// Runs it. @p cb: the constant buffer, as floats. @p sample(slot, coords, out): one texture
    /// read, all four channels. False: it ran too long (an endless loop).
    template <class Sample>
    bool run(State& s, const std::vector<float>& cb, const Sample& sample) const {
        namespace dx = castlemist::dxbc;
        std::fill(s.temps.begin(), s.temps.end(), Reg4{});
        std::fill(s.out.begin(), s.out.end(), Reg4{});
        s.discarded = false;
        const Ctx c{s, cb, p_};
        size_t steps = 0;
        for (size_t pc = 0; pc < p_.code.size(); ++pc) {
            const dx::Instruction& in = p_.code[pc];
            if (in.decl) continue;
            if (++steps > kMaxSteps) return false;
            switch (in.opcode) {
            case dx::kNop: continue;
            case dx::kRet: return true;
            case dx::kRetc: if (truth(c, in)) return true; continue;
            case dx::kIf: if (!truth(c, in)) pc = jump_[pc]; continue;   // to the else or the endif
            case dx::kElse: pc = jump_[pc]; continue;                    // the then part is done
            case dx::kEndif: case dx::kLoop: continue;
            case dx::kEndloop: pc = jump_[pc]; continue;
            case dx::kBreak: pc = jump_[pc]; continue;
            case dx::kBreakc: if (truth(c, in)) pc = jump_[pc]; continue;
            case dx::kContinue: pc = cont_[pc]; continue;
            case dx::kContinuec: if (truth(c, in)) pc = cont_[pc]; continue;
            case dx::kDiscard: if (truth(c, in)) { s.discarded = true; return true; } continue;
            default: break;
            }
            Reg4 r{}, r2{};
            if (is_read(in.opcode)) {
                const Reg4 at = read(c, in.ops[1]);
                Reg4 t{};
                sample(in.ops[2].reg(), at.f, t.f);
                for (int k = 0; k < 4; ++k) r.u[k] = t.u[in.ops[2].swz[size_t(k)]];
                write(c, in.ops[0], r, in.saturate);
                continue;
            }
            const bool two = in.opcode == dx::kSincos;   // two results: sine, cosine
            const size_t first = two ? 2 : 1;
            const bool whole = whole_numbers(in.opcode);
            Reg4 a{}, b{}, d{};
            if (in.ops.size() > first) a = read(c, in.ops[first], whole);
            if (in.ops.size() > first + 1) b = read(c, in.ops[first + 1], whole);
            if (in.ops.size() > first + 2) d = read(c, in.ops[first + 2], whole);
            if (in.opcode == kBfi) {   // a bits of c from bit b on, over the fourth
                const Reg4 e = read(c, in.ops[4], whole);
                for (int k = 0; k < 4; ++k) {
                    const uint32_t at = b.u[k] & 31, mask = ((1u << (a.u[k] & 31)) - 1u) << at;
                    r.u[k] = ((d.u[k] << at) & mask) | (e.u[k] & ~mask);
                }
            } else {
                compute(in.opcode, a, b, d, r, r2);
            }
            write(c, in.ops[0], r, in.saturate);
            if (two) write(c, in.ops[1], r2, in.saturate);
        }
        return true;
    }

private:
    friend class WideRun;   // dxbc_run_wide.h
    static constexpr size_t kMaxSteps = 20000;
    static constexpr uint32_t kIo = 32, kMaxTemps = 4096, kMaxArrays = 64;   // Direct3D: 4096 temps, arrays included
    struct Ctx { State& s; const std::vector<float>& cb; const castlemist::dxbc::Program& p; };

    castlemist::dxbc::Program p_;
    std::vector<size_t> jump_, cont_;
    bool ok_ = false;

    static bool is_read(uint32_t op) {
        namespace dx = castlemist::dxbc;
        return op == dx::kSample || op == dx::kSampleL || op == dx::kSampleB || op == dx::kSampleD || op == dx::kSampleC ||
               op == dx::kSampleCLz || op == dx::kLd;
    }

    static bool whole_numbers(uint32_t op) {
        namespace dx = castlemist::dxbc;
        return op == dx::kIadd || op == dx::kImad || op == dx::kIneg || op == dx::kImax || op == dx::kImin || op == dx::kIlt || op == dx::kIge ||
               op == dx::kIeq || op == dx::kIne || op == dx::kItof;   // itof(-x), x a test: 1 or 0
    }

    /// Where each branch goes, and whether every instruction is one run() knows.
    bool link() {
        namespace dx = castlemist::dxbc;
        if (p_.temps > kMaxTemps || p_.indexableTemps.size() > kMaxArrays) return false;
        for (const auto& d : p_.indexableTemps) if (d.reg >= kMaxArrays || d.count > kMaxTemps) return false;
        const size_t n = p_.code.size();
        jump_.assign(n, 0);
        cont_.assign(n, 0);
        std::vector<size_t> ifs, loops;
        std::vector<std::vector<size_t>> breaks;
        for (size_t i = 0; i < n; ++i) {
            const dx::Instruction& in = p_.code[i];
            if (in.decl) continue;
            for (const dx::Operand& o : in.ops) if (!readable(o)) return false;
            switch (in.opcode) {
            case dx::kIf: ifs.push_back(i); break;
            case dx::kElse:
                if (ifs.empty()) return false;
                jump_[ifs.back()] = i;
                ifs.back() = i;
                break;
            case dx::kEndif:
                if (ifs.empty()) return false;
                jump_[ifs.back()] = i;
                ifs.pop_back();
                break;
            case dx::kLoop: loops.push_back(i); breaks.emplace_back(); break;
            case dx::kEndloop:
                if (loops.empty()) return false;
                jump_[i] = loops.back();
                for (size_t b : breaks.back()) jump_[b] = i;
                loops.pop_back();
                breaks.pop_back();
                break;
            case dx::kBreak: case dx::kBreakc:
                if (loops.empty()) return false;
                breaks.back().push_back(i);
                break;
            case dx::kContinue: case dx::kContinuec:
                if (loops.empty()) return false;
                cont_[i] = loops.back();
                break;
            case dx::kNop: case dx::kRet: case dx::kRetc: case dx::kDiscard: break;
            default:
                if (is_read(in.opcode)) {
                    if (in.ops.size() < 3 || in.ops[2].type != dx::kOpResource || in.ops[2].isRelative()) return false;
                } else {
                    Reg4 a{}, r{}, r2{};
                    if (in.opcode == kBfi ? in.ops.size() < 5 : in.ops.size() < 2 || !compute(in.opcode, a, a, a, r, r2)) return false;
                    if (in.opcode == dx::kSincos && in.ops.size() < 3) return false;
                }
            }
            if (in.ops.empty() && (in.opcode == dx::kIf || in.opcode == dx::kDiscard || in.opcode == dx::kRetc ||
                                   in.opcode == dx::kBreakc || in.opcode == dx::kContinuec))
                return false;
        }
        return ifs.empty() && loops.empty();
    }

    static bool readable(const castlemist::dxbc::Operand& o) {
        namespace dx = castlemist::dxbc;
        for (const dx::Operand& r : o.relative) if (!readable(r)) return false;
        for (int8_t r : o.rel) if (r >= 0 && size_t(r) >= o.relative.size()) return false;
        switch (o.type) {
        case dx::kOpTemp: case dx::kOpInput: case dx::kOpOutput: return !o.isRelative() && (o.type == dx::kOpTemp || o.reg() < kIo);
        case dx::kOpImm32: case dx::kOpConstantBuffer: case dx::kOpImmConstantBuffer: case dx::kOpIndexableTemp:
        case dx::kOpNull: case dx::kOpSampler: case dx::kOpResource: return true;
        default: return false;
        }
    }

    static int32_t index(const Ctx& c, const castlemist::dxbc::Operand& o, size_t k) {
        int64_t i = int64_t(o.idx[k]);
        if (o.rel[k] >= 0) i += read(c, o.relative[size_t(o.rel[k])]).i[0];
        return i < 0 || i > 1 << 20 ? -1 : int32_t(i);
    }

    static Reg4 read(const Ctx& c, const castlemist::dxbc::Operand& o, bool whole = false) {
        namespace dx = castlemist::dxbc;
        Reg4 v{};
        switch (o.type) {
        case dx::kOpTemp: if (o.reg() < c.s.temps.size()) v = c.s.temps[o.reg()]; break;
        case dx::kOpInput: if (o.reg() < c.s.in.size()) v = c.s.in[o.reg()]; break;
        case dx::kOpOutput: if (o.reg() < c.s.out.size()) v = c.s.out[o.reg()]; break;
        case dx::kOpImm32:
            for (int k = 0; k < 4; ++k) v.u[k] = o.numComponents == 4 ? o.imm[size_t(k)] : o.imm[0];
            break;
        case dx::kOpConstantBuffer: {
            const int32_t at = index(c, o, 1);
            if (at >= 0 && size_t(at) * 4 + 4 <= c.cb.size()) std::memcpy(v.f, &c.cb[size_t(at) * 4], 16);
            break;
        }
        case dx::kOpImmConstantBuffer: {
            const int32_t at = index(c, o, 0);
            if (at >= 0 && size_t(at) * 4 + 4 <= c.p.icb.size()) std::memcpy(v.u, &c.p.icb[size_t(at) * 4], 16);
            break;
        }
        case dx::kOpIndexableTemp: {
            const int32_t at = index(c, o, 1);
            if (o.reg() < c.s.arrays.size() && at >= 0 && size_t(at) < c.s.arrays[o.reg()].size()) v = c.s.arrays[o.reg()][size_t(at)];
            break;
        }
        default: break;
        }
        Reg4 r;
        for (int k = 0; k < 4; ++k) {
            const uint32_t from = o.type == dx::kOpImm32 || o.numComponents != 4 || o.selMode == 0 ? uint32_t(k) : o.swz[size_t(k)];
            r.u[k] = v.u[o.numComponents == 1 && o.type != dx::kOpImm32 ? 0 : from];
        }
        if (o.modifier & 2) for (float& x : r.f) x = std::fabs(x);
        if (o.modifier & 1) for (uint32_t& x : r.u) x = whole ? 0u - x : x ^ 0x80000000u;
        return r;
    }

    static void write(const Ctx& c, const castlemist::dxbc::Operand& o, const Reg4& v, bool sat) {
        namespace dx = castlemist::dxbc;
        Reg4* to = nullptr;
        if (o.type == dx::kOpTemp) { if (o.reg() < c.s.temps.size()) to = &c.s.temps[o.reg()]; }
        else if (o.type == dx::kOpOutput) { if (o.reg() < c.s.out.size()) to = &c.s.out[o.reg()]; }
        else if (o.type == dx::kOpIndexableTemp) {
            const int32_t at = index(c, o, 1);
            if (o.reg() < c.s.arrays.size() && at >= 0 && size_t(at) < c.s.arrays[o.reg()].size()) to = &c.s.arrays[o.reg()][size_t(at)];
        }
        if (!to) return;
        const uint8_t mask = o.numComponents == 4 ? o.mask : 1;
        for (int k = 0; k < 4; ++k) {
            if (!((mask >> k) & 1)) continue;
            if (sat) to->f[k] = v.f[k] > 0.0f ? std::min(v.f[k], 1.0f) : 0.0f;   // NaN: 0, as Direct3D has it
            else to->u[k] = v.u[k];
        }
    }

    static bool truth(const Ctx& c, const castlemist::dxbc::Instruction& in) {
        return (read(c, in.ops[0]).u[0] != 0) == in.testNonZero;
    }

    /// One arithmetic instruction, all four components. False: not one of them.
    static bool compute(uint32_t op, const Reg4& a, const Reg4& b, const Reg4& c, Reg4& r, Reg4& r2) {
        namespace dx = castlemist::dxbc;
        const auto each = [&](auto f) { for (int k = 0; k < 4; ++k) r.f[k] = f(k); return true; };
        const auto bits = [&](auto f) { for (int k = 0; k < 4; ++k) r.u[k] = uint32_t(f(k)); return true; };
        const auto test = [&](auto f) { for (int k = 0; k < 4; ++k) r.u[k] = f(k) ? 0xffffffffu : 0u; return true; };
        const auto dot = [&](int n) {
            float s = 0;
            for (int k = 0; k < n; ++k) s += a.f[k] * b.f[k];
            return each([&](int) { return s; });
        };
        switch (op) {
        case dx::kMov: r = a; return true;
        case dx::kAdd: return each([&](int k) { return a.f[k] + b.f[k]; });
        case dx::kMul: return each([&](int k) { return a.f[k] * b.f[k]; });
        case dx::kMad: return each([&](int k) { return a.f[k] * b.f[k] + c.f[k]; });
        case dx::kDiv: return each([&](int k) { return a.f[k] / b.f[k]; });
        case dx::kRcp: return each([&](int k) { return 1.0f / a.f[k]; });
        case dx::kMin: return each([&](int k) { return std::fmin(a.f[k], b.f[k]); });
        case dx::kMax: return each([&](int k) { return std::fmax(a.f[k], b.f[k]); });
        case dx::kDp2: return dot(2);
        case dx::kDp3: return dot(3);
        case dx::kDp4: return dot(4);
        case dx::kRsq: return each([&](int k) { return 1.0f / std::sqrt(a.f[k]); });
        case dx::kSqrt: return each([&](int k) { return std::sqrt(a.f[k]); });
        case dx::kExp: return each([&](int k) { return std::exp2(a.f[k]); });
        case dx::kLog: return each([&](int k) { return std::log2(a.f[k]); });
        case dx::kFrc: return each([&](int k) { return a.f[k] - std::floor(a.f[k]); });
        case dx::kRoundNe: return each([&](int k) { return std::nearbyint(a.f[k]); });
        case dx::kRoundNi: return each([&](int k) { return std::floor(a.f[k]); });
        case dx::kRoundPi: return each([&](int k) { return std::ceil(a.f[k]); });
        case dx::kRoundZ: return each([&](int k) { return std::trunc(a.f[k]); });
        case dx::kSincos:
            for (int k = 0; k < 4; ++k) { r.f[k] = std::sin(a.f[k]); r2.f[k] = std::cos(a.f[k]); }
            return true;
        case dx::kDerivRtx: case dx::kDerivRty: case dx::kDerivRtxCoarse: case dx::kDerivRtxFine: case dx::kDerivRtyCoarse:
        case dx::kDerivRtyFine: return each([](int) { return 0.0f; });
        case dx::kMovc: return bits([&](int k) { return a.u[k] ? b.u[k] : c.u[k]; });
        case dx::kLt: return test([&](int k) { return a.f[k] < b.f[k]; });
        case dx::kGe: return test([&](int k) { return a.f[k] >= b.f[k]; });
        case dx::kEq: return test([&](int k) { return a.f[k] == b.f[k]; });
        case dx::kNe: return test([&](int k) { return a.f[k] != b.f[k]; });
        case dx::kIlt: return test([&](int k) { return a.i[k] < b.i[k]; });
        case dx::kIge: return test([&](int k) { return a.i[k] >= b.i[k]; });
        case dx::kIeq: return test([&](int k) { return a.u[k] == b.u[k]; });
        case dx::kIne: return test([&](int k) { return a.u[k] != b.u[k]; });
        case dx::kUlt: return test([&](int k) { return a.u[k] < b.u[k]; });
        case dx::kUge: return test([&](int k) { return a.u[k] >= b.u[k]; });
        case dx::kAnd: return bits([&](int k) { return a.u[k] & b.u[k]; });
        case dx::kOr: return bits([&](int k) { return a.u[k] | b.u[k]; });
        case dx::kXor: return bits([&](int k) { return a.u[k] ^ b.u[k]; });
        case dx::kNot: return bits([&](int k) { return ~a.u[k]; });
        case dx::kIadd: return bits([&](int k) { return a.u[k] + b.u[k]; });
        case dx::kImad: case dx::kUmad: return bits([&](int k) { return a.u[k] * b.u[k] + c.u[k]; });
        case dx::kIneg: return bits([&](int k) { return 0u - a.u[k]; });
        case dx::kImax: return bits([&](int k) { return std::max(a.i[k], b.i[k]); });
        case dx::kImin: return bits([&](int k) { return std::min(a.i[k], b.i[k]); });
        case dx::kIshl: return bits([&](int k) { return a.u[k] << (b.u[k] & 31); });
        case dx::kIshr: return bits([&](int k) { return a.i[k] >> (b.u[k] & 31); });
        case dx::kUshr: return bits([&](int k) { return a.u[k] >> (b.u[k] & 31); });
        case dx::kItof: return each([&](int k) { return float(a.i[k]); });
        case dx::kUtof: return each([&](int k) { return float(a.u[k]); });
        case dx::kFtoi: return bits([&](int k) { return a.f[k] == a.f[k] ? int32_t(std::clamp(a.f[k], -2147483520.0f, 2147483520.0f)) : 0; });
        case dx::kFtou: return bits([&](int k) { return a.f[k] > 0.0f ? uint32_t(std::min(a.f[k], 4294967040.0f)) : 0u; });
        default: return false;
        }
    }
};

}  // namespace castlemist::extract
