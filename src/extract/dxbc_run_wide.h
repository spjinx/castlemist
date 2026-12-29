/// @file
/// @brief ShaderRun (dxbc_run.h) for many pixels at a time: each instruction is looked up once and
///        done for kLanes of them, about ten times as fast. The numbers are the same.
///
/// Every register, constant and literal is one row of a State's file, so an operand is an index
/// into it. Not for programs with a loop or an indexed register or constant: ok() is false then,
/// and the caller runs them one by one.
#pragma once

#include "dxbc_run.h"

#include <emmintrin.h>

#include <map>

namespace castlemist::extract {

class WideRun {
public:
    static constexpr int kLanes = 32;
    struct alignas(16) Lane {
        union { float f[kLanes]; uint32_t u[kLanes]; int32_t i[kLanes]; };
    };
    struct Row { Lane c[4]; };

    /// @p run: must be ok(). @p constants: how many floats its constant buffer has.
    WideRun(const ShaderRun& run, size_t constants) : p_(run.program()), jump_(run.jumps()), floats_(constants) { ok_ = run.ok() && link(); }
    bool ok() const { return ok_; }

    struct State {
        std::vector<Row> file;
        struct If { Lane before, on; };
        std::vector<If> ifs;
        Lane on, alive;           ///< all bits set: the lane runs this instruction; it is not done yet
        Lane discarded;           ///< not 0: the lane was
        bool all = true;          ///< every lane runs
        Row& in(uint32_t reg) { return file[in_ + reg]; }
        const Row& out(uint32_t reg) const { return file[out_ + reg]; }
        size_t in_ = 0, out_ = 0;
    };
    State make_state(const std::vector<float>& cb) const {
        State s;
        s.file.resize(rows_, Row{});
        s.in_ = in_, s.out_ = out_;
        s.ifs.resize(depth_);
        for (const auto& [at, row] : constants_)
            for (size_t k = 0; k < 4; ++k) std::fill_n(s.file[row].c[k].f, kLanes, cb[size_t(at) * 4 + k]);
        for (const auto& [v, row] : literals_)
            for (size_t k = 0; k < 4; ++k) std::fill_n(s.file[row].c[k].u, kLanes, v[k]);
        return s;
    }
    /// Float @p at of the constant buffer, of one lane only.
    void set_constant(State& s, size_t at, int lane, float v) const {
        if (const auto it = constants_.find(uint32_t(at / 4)); it != constants_.end()) s.file[it->second].c[at % 4].f[lane] = v;
    }

    /// Runs it. @p sample(slot, u, v, on, out): one texture read for the lanes @p on has set (null: all
    /// of them), all four channels.
    template <class Sample>
    void run(State& s, const Sample& sample) const {
        namespace dx = castlemist::dxbc;
        std::fill(s.file.begin(), s.file.begin() + ptrdiff_t(temps_), Row{});
        std::fill(s.file.begin() + ptrdiff_t(out_), s.file.begin() + ptrdiff_t(out_ + kIo), Row{});
        fill(s.on, ~0u), fill(s.alive, ~0u), fill(s.discarded, 0);
        s.all = true;
        size_t depth = 0;
        Lane hold[3], r[4], r2[4];
        const auto only = [&](Lane& to, const Lane& by) { for (int i = 0; i < kLanes; ++i) to.u[i] &= by.u[i]; };
        for (size_t pc = 0; pc < ops_.size(); ++pc) {
            const Op& o = ops_[pc];
            switch (o.opcode) {
            case dx::kIf: {
                State::If& f = s.ifs[depth++];
                f.before = s.on;
                f.on = truth(s, o, hold[0]);
                only(s.on, f.on);
                s.all = every(s.on);
                if (!any(s.on)) pc = o.jump - 1;
                continue;
            }
            case dx::kElse: {
                const State::If& f = s.ifs[depth - 1];
                for (int i = 0; i < kLanes; ++i) s.on.u[i] = f.before.u[i] & ~f.on.u[i] & s.alive.u[i];
                s.all = every(s.on);
                if (!any(s.on)) pc = o.jump - 1;
                continue;
            }
            case dx::kEndif:
                s.on = s.ifs[--depth].before;
                only(s.on, s.alive);
                s.all = every(s.on);
                continue;
            case dx::kRet: case dx::kRetc: case dx::kDiscard: {
                Lane done = s.on;
                if (o.opcode != dx::kRet) only(done, truth(s, o, hold[0]));
                if (!any(done)) continue;
                for (int i = 0; i < kLanes; ++i) {
                    s.on.u[i] &= ~done.u[i];
                    s.alive.u[i] &= ~done.u[i];
                    if (o.opcode == dx::kDiscard) s.discarded.u[i] |= done.u[i];
                }
                s.all = false;
                if (!any(s.alive)) return;
                continue;
            }
            default: break;
            }
            if (o.read) {
                Row t;
                sample(o.slot, get(s, o.from[0], 0, hold[0]).f, get(s, o.from[0], 1, hold[1]).f, s.all ? nullptr : s.on.u, t);
                for (size_t k = 0; k < 4; ++k)
                    if (o.to.mask >> k & 1) put(s, o.to, k, t.c[o.channel[k]], o.saturate);
                continue;
            }
            const int dots = o.opcode == dx::kDp2 ? 2 : o.opcode == dx::kDp3 ? 3 : o.opcode == dx::kDp4 ? 4 : 0;
            if (dots) {
                Lane sum;
                fill(sum, 0);
                for (size_t k = 0; k < size_t(dots); ++k) {
                    const Lane &a = get(s, o.from[0], k, hold[0]), &b = get(s, o.from[1], k, hold[1]);
                    for (int i = 0; i < kLanes; ++i) sum.f[i] += a.f[i] * b.f[i];
                }
                for (size_t k = 0; k < 4; ++k)
                    if (o.to.mask >> k & 1) put(s, o.to, k, sum, o.saturate);
                continue;
            }
            // All of the result before any of it is written: an instruction can read what it writes.
            for (size_t k = 0; k < 4; ++k) {
                if (!((o.to.mask | o.to2.mask) >> k & 1)) continue;
                compute(o.opcode, get(s, o.from[0], k, hold[0]), get(s, o.from[1], k, hold[1]), get(s, o.from[2], k, hold[2]), r[k], r2[k]);
            }
            for (size_t k = 0; k < 4; ++k)
                if (o.to.mask >> k & 1) put(s, o.to, k, r[k], o.saturate);
            for (size_t k = 0; k < 4; ++k)
                if (o.to2.mask >> k & 1) put(s, o.to2, k, r2[k], o.saturate);
        }
    }

private:
    static constexpr uint32_t kIo = 32;
    struct From { uint32_t row = 0; std::array<uint8_t, 4> c{{0, 0, 0, 0}}; uint8_t modifier = 0; bool whole = false; };
    struct To { uint32_t row = 0; uint8_t mask = 0; };
    struct Op {
        uint32_t opcode = 0, slot = 0;
        bool read = false, saturate = false, nonzero = false;
        std::array<uint8_t, 4> channel{{0, 1, 2, 3}};
        From from[3];
        To to, to2;
        size_t jump = 0;
    };

    const castlemist::dxbc::Program& p_;
    const std::vector<size_t>& jump_;
    size_t floats_ = 0;
    bool ok_ = false;
    std::vector<Op> ops_;
    size_t temps_ = 0, in_ = 0, out_ = 0, rows_ = 0, depth_ = 0, nothing_ = 0;
    std::map<uint32_t, size_t> constants_;                    ///< the constant buffer's rows that are read
    std::map<std::array<uint32_t, 4>, size_t> literals_;

    static void fill(Lane& l, uint32_t v) { std::fill_n(l.u, kLanes, v); }
    static bool any(const Lane& l) { uint32_t x = 0; for (uint32_t v : l.u) x |= v; return x != 0; }
    static bool every(const Lane& l) { uint32_t x = ~0u; for (uint32_t v : l.u) x &= v; return x == ~0u; }

    static const Lane& get(const State& s, const From& o, size_t k, Lane& hold) {
        const Lane& v = s.file[o.row].c[o.c[k]];
        if (!o.modifier) return v;
        const uint32_t keep = o.modifier & 2 ? 0x7fffffffu : ~0u;
        if (!(o.modifier & 1)) for (int i = 0; i < kLanes; ++i) hold.u[i] = v.u[i] & keep;
        else if (o.whole) for (int i = 0; i < kLanes; ++i) hold.u[i] = 0u - (v.u[i] & keep);
        else for (int i = 0; i < kLanes; ++i) hold.u[i] = (v.u[i] & keep) ^ 0x80000000u;
        return hold;
    }
    static void put(State& s, const To& to, size_t k, const Lane& v, bool sat) {
        Lane& at = s.file[to.row].c[k];
        Lane clean;
        const Lane* from = &v;
        if (sat) {
            for (int i = 0; i < kLanes; ++i) clean.f[i] = v.f[i] > 0.0f ? (v.f[i] < 1.0f ? v.f[i] : 1.0f) : 0.0f;   // NaN: 0, as Direct3D has it
            from = &clean;
        }
        if (s.all) at = *from;
        else for (int i = 0; i < kLanes; ++i) at.u[i] = (from->u[i] & s.on.u[i]) | (at.u[i] & ~s.on.u[i]);
    }
    static Lane truth(const State& s, const Op& o, Lane& hold) {
        const Lane& v = get(s, o.from[0], 0, hold);
        Lane t;
        for (int i = 0; i < kLanes; ++i) t.u[i] = (v.u[i] != 0) == o.nonzero ? ~0u : 0u;
        return t;
    }

    size_t row_of(const castlemist::dxbc::Operand& o) {
        namespace dx = castlemist::dxbc;
        const auto literal = [&](const std::array<uint32_t, 4>& v) { return literals_.try_emplace(v, literals_.size()).first->second; };
        switch (o.type) {
        case dx::kOpTemp: return o.reg() < temps_ ? o.reg() : nothing_;
        case dx::kOpInput: return in_ + o.reg();
        case dx::kOpOutput: return out_ + o.reg();
        case dx::kOpImm32: return kLiteral + literal(o.numComponents == 4 ? o.imm : std::array<uint32_t, 4>{{o.imm[0], o.imm[0], o.imm[0], o.imm[0]}});
        case dx::kOpConstantBuffer:
            if (o.idx[1] > 1 << 20 || size_t(o.idx[1]) * 4 + 4 > floats_) return nothing_;
            return kConstant + constants_.try_emplace(uint32_t(o.idx[1]), constants_.size()).first->second;
        case dx::kOpImmConstantBuffer: {
            std::array<uint32_t, 4> v{};
            if (o.idx[0] <= 1 << 20 && size_t(o.idx[0]) * 4 + 4 <= p_.icb.size()) std::memcpy(v.data(), &p_.icb[size_t(o.idx[0]) * 4], 16);
            return kLiteral + literal(v);
        }
        default: return nothing_;
        }
    }
    static constexpr size_t kLiteral = size_t(1) << 30, kConstant = size_t(1) << 31;   // until all of them are known

    From from_of(const castlemist::dxbc::Operand& o, bool whole) {
        namespace dx = castlemist::dxbc;
        From f;
        f.row = uint32_t(row_of(o));
        for (uint8_t k = 0; k < 4; ++k)
            f.c[k] = o.type == dx::kOpImm32 ? k : o.numComponents == 1 ? 0 : o.numComponents != 4 || o.selMode == 0 ? k : o.swz[k];
        f.modifier = o.modifier & 3;
        f.whole = whole;
        return f;
    }
    To to_of(const castlemist::dxbc::Operand& o) {
        namespace dx = castlemist::dxbc;
        To t;
        if ((o.type == dx::kOpTemp && o.reg() < temps_) || o.type == dx::kOpOutput) {
            t.row = uint32_t(row_of(o));
            t.mask = o.numComponents == 4 ? o.mask & 15 : 1;
        }
        return t;
    }

    bool link() {
        namespace dx = castlemist::dxbc;
        if (!p_.indexableTemps.empty() || p_.code.size() > 20000) return false;
        temps_ = std::max<uint32_t>(p_.temps, 1);
        in_ = temps_, out_ = in_ + kIo, nothing_ = out_ + kIo;
        std::vector<size_t> place(p_.code.size() + 1, 0);   // of each instruction, among ops_
        size_t depth = 0;
        for (size_t i = 0; i < p_.code.size(); ++i) {
            const dx::Instruction& in = p_.code[i];
            place[i] = ops_.size();
            if (in.decl || in.opcode == dx::kNop) continue;
            for (const dx::Operand& o : in.ops) if (o.isRelative()) return false;
            Op o;
            o.opcode = in.opcode, o.saturate = in.saturate, o.nonzero = in.testNonZero, o.jump = i;
            for (From& f : o.from) f.row = uint32_t(nothing_);
            switch (in.opcode) {
            case dx::kLoop: case dx::kEndloop: case dx::kBreak: case dx::kBreakc: case dx::kContinue: case dx::kContinuec: case kBfi: return false;
            case dx::kIf: depth_ = std::max(depth_, ++depth); break;
            case dx::kEndif: --depth; break;
            case dx::kElse: case dx::kRet: break;
            case dx::kRetc: case dx::kDiscard: break;
            default: {
                o.to = to_of(in.ops[0]);
                if (ShaderRun::is_read(in.opcode)) {
                    o.read = true;
                    o.slot = in.ops[2].reg();
                    o.channel = in.ops[2].swz;
                    o.from[0] = from_of(in.ops[1], false);
                    ops_.push_back(o);
                    continue;
                }
                const bool two = in.opcode == dx::kSincos;
                if (two) o.to2 = to_of(in.ops[1]);
                const size_t first = two ? 2 : 1;
                for (size_t k = 0; k < 3 && first + k < in.ops.size(); ++k) o.from[k] = from_of(in.ops[first + k], ShaderRun::whole_numbers(in.opcode));
                ops_.push_back(o);
                continue;
            }
            }
            if (!in.ops.empty()) o.from[0] = from_of(in.ops[0], false);
            ops_.push_back(o);
        }
        for (Op& o : ops_)
            if (o.opcode == dx::kIf || o.opcode == dx::kElse) o.jump = place[jump_[o.jump]];
        // The rows of the constants and the literals come last.
        const size_t constants = nothing_ + 1, literals = constants + constants_.size();
        rows_ = literals + literals_.size();
        const auto settle = [&](uint32_t& row) {
            if (row >= kConstant) row = uint32_t(row - kConstant + constants);
            else if (row >= kLiteral) row = uint32_t(row - kLiteral + literals);
        };
        for (Op& o : ops_) for (From& f : o.from) settle(f.row);
        for (auto& c : constants_) c.second += constants;
        for (auto& l : literals_) l.second += literals;
        return true;
    }

    /// One component of one instruction, as ShaderRun::compute() has it.
    static void compute(uint32_t op, const Lane& a, const Lane& b, const Lane& c, Lane& r, Lane& r2) {
        namespace dx = castlemist::dxbc;
        const auto each = [&](auto f) { for (int i = 0; i < kLanes; ++i) r.f[i] = f(i); };
        const auto bits = [&](auto f) { for (int i = 0; i < kLanes; ++i) r.u[i] = uint32_t(f(i)); };
        const auto test = [&](auto f) { for (int i = 0; i < kLanes; ++i) r.u[i] = f(i) ? ~0u : 0u; };
        const auto four = [&](auto f) { for (int i = 0; i < kLanes; i += 4) _mm_store_ps(r.f + i, f(_mm_load_ps(a.f + i))); };
        // Whole already from 2^23 on, and what is no number stays none. A 0 keeps the sign.
        const __m128 minus = _mm_set1_ps(-0.0f);
        const auto rounded = [&](__m128 x, __m128 whole) {
            const __m128 small = _mm_cmplt_ps(_mm_andnot_ps(minus, x), _mm_set1_ps(8388608.0f));
            return _mm_or_ps(_mm_and_ps(small, _mm_or_ps(whole, _mm_and_ps(minus, x))), _mm_andnot_ps(small, x));
        };
        const auto trunc = [&](__m128 x) { return rounded(x, _mm_cvtepi32_ps(_mm_cvttps_epi32(x))); };
        const auto floor = [&](__m128 x) {
            const __m128 t = _mm_cvtepi32_ps(_mm_cvttps_epi32(x));
            return rounded(x, _mm_sub_ps(t, _mm_and_ps(_mm_cmpgt_ps(t, x), _mm_set1_ps(1.0f))));
        };
        switch (op) {
        case dx::kMov: r = a; return;
        case dx::kAdd: return each([&](int i) { return a.f[i] + b.f[i]; });
        case dx::kMul: return each([&](int i) { return a.f[i] * b.f[i]; });
        case dx::kMad: return each([&](int i) { return a.f[i] * b.f[i] + c.f[i]; });
        case dx::kDiv: return each([&](int i) { return a.f[i] / b.f[i]; });
        case dx::kRcp: return each([&](int i) { return 1.0f / a.f[i]; });
        // The number of the two when one is none; of -0 and 0 the smaller is -0.
        case dx::kMin: return bits([&](int i) { return (a.f[i] < b.f[i]) | (b.f[i] != b.f[i]) ? a.u[i] : a.f[i] == b.f[i] ? a.u[i] | b.u[i] : b.u[i]; });
        case dx::kMax: return bits([&](int i) { return (a.f[i] > b.f[i]) | (b.f[i] != b.f[i]) ? a.u[i] : a.f[i] == b.f[i] ? a.u[i] & b.u[i] : b.u[i]; });
        case dx::kRsq: return four([](__m128 x) { return _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(x)); });
        case dx::kSqrt: return four([](__m128 x) { return _mm_sqrt_ps(x); });
        case dx::kExp: return each([&](int i) { return std::exp2(a.f[i]); });
        case dx::kLog: return each([&](int i) { return std::log2(a.f[i]); });
        case dx::kFrc: return four([&](__m128 x) { return _mm_sub_ps(x, floor(x)); });
        case dx::kRoundNe: return four([&](__m128 x) { return rounded(x, _mm_cvtepi32_ps(_mm_cvtps_epi32(x))); });
        case dx::kRoundNi: return four(floor);
        case dx::kRoundPi: return four([&](__m128 x) { return _mm_xor_ps(minus, floor(_mm_xor_ps(minus, x))); });
        case dx::kRoundZ: return four(trunc);
        case dx::kSincos:
            for (int i = 0; i < kLanes; ++i) r.f[i] = std::sin(a.f[i]), r2.f[i] = std::cos(a.f[i]);
            return;
        case dx::kMovc: return bits([&](int i) { return a.u[i] ? b.u[i] : c.u[i]; });
        case dx::kLt: return test([&](int i) { return a.f[i] < b.f[i]; });
        case dx::kGe: return test([&](int i) { return a.f[i] >= b.f[i]; });
        case dx::kEq: return test([&](int i) { return a.f[i] == b.f[i]; });
        case dx::kNe: return test([&](int i) { return a.f[i] != b.f[i]; });
        case dx::kIlt: return test([&](int i) { return a.i[i] < b.i[i]; });
        case dx::kIge: return test([&](int i) { return a.i[i] >= b.i[i]; });
        case dx::kIeq: return test([&](int i) { return a.u[i] == b.u[i]; });
        case dx::kIne: return test([&](int i) { return a.u[i] != b.u[i]; });
        case dx::kUlt: return test([&](int i) { return a.u[i] < b.u[i]; });
        case dx::kUge: return test([&](int i) { return a.u[i] >= b.u[i]; });
        case dx::kAnd: return bits([&](int i) { return a.u[i] & b.u[i]; });
        case dx::kOr: return bits([&](int i) { return a.u[i] | b.u[i]; });
        case dx::kXor: return bits([&](int i) { return a.u[i] ^ b.u[i]; });
        case dx::kNot: return bits([&](int i) { return ~a.u[i]; });
        case dx::kIadd: return bits([&](int i) { return a.u[i] + b.u[i]; });
        default: {   // the rare ones, one by one
            for (int i = 0; i < kLanes; ++i) {
                Reg4 x{}, y{}, z{}, o{}, o2{};
                x.u[0] = a.u[i], y.u[0] = b.u[i], z.u[0] = c.u[i];
                ShaderRun::compute(op, x, y, z, o, o2);
                r.u[i] = o.u[0];
            }
        }
        }
    }
};

}  // namespace castlemist::extract
