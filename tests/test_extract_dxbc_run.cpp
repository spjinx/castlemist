/// @file
/// @brief The CPU shader runner (src/extract/dxbc_run.h) against programs only a damaged file has, and
///        the one for many pixels at a time (dxbc_run_wide.h) against it.

#include "test_framework.h"

#include "dxbc_run_wide.h"

#include <algorithm>
#include <cstring>
#include <random>

using namespace castlemist;
using extract::ShaderRun;

namespace {

dxbc::Operand reg(uint32_t type, uint64_t number) {
    dxbc::Operand o;
    o.type = type;
    o.numComponents = 4;
    o.mask = 15;
    o.dims = 1;
    o.idx[0] = number;
    return o;
}

/// x0[ @p by ]: what the index is read from.
dxbc::Operand array_at(const dxbc::Operand& by) {
    dxbc::Operand o = reg(dxbc::kOpIndexableTemp, 0);
    o.dims = 2;
    o.rel[1] = 0;
    o.relative.push_back(by);
    return o;
}

/// mov o0, @p from
dxbc::Program move(const dxbc::Operand& from) {
    dxbc::Program p;
    p.ok = p.complete = true;
    p.temps = 1;
    p.indexableTemps.push_back({0, 4, 4});
    dxbc::Instruction mov;
    mov.opcode = dxbc::kMov;
    mov.ops = {reg(dxbc::kOpOutput, 0), from};
    p.code.push_back(mov);
    return p;
}

bool runs(const dxbc::Program& p) {
    const ShaderRun r(p);
    if (!r.ok()) return false;
    ShaderRun::State s = r.make_state();
    return r.run(s, {}, [](uint32_t, const float*, float*) {});
}

}  // namespace

CM_TEST(dxbc_run, an_index_from_a_register_that_is_not_there_is_refused) {
    CHECK(runs(move(array_at(reg(dxbc::kOpInput, 31)))));
    CHECK_FALSE(runs(move(array_at(reg(dxbc::kOpInput, 32)))));
    CHECK_FALSE(runs(move(array_at(reg(dxbc::kOpInput, 0x7fffffff)))));
    CHECK_FALSE(runs(move(array_at(reg(dxbc::kOpOutput, 0x7fffffff)))));
    CHECK_FALSE(runs(move(array_at(array_at(reg(dxbc::kOpInput, 5000))))));   // one deeper
    dxbc::Operand lost = array_at(reg(dxbc::kOpInput, 0));
    lost.rel[1] = 3;   // names a register operand that is not there
    CHECK_FALSE(runs(move(lost)));
}

CM_TEST(dxbc_run, more_registers_than_a_shader_can_have_are_refused) {
    const dxbc::Program good = move(reg(dxbc::kOpInput, 0));
    dxbc::Program p = good;
    p.temps = 4096;
    CHECK(runs(p));
    p.temps = 4097;
    CHECK_FALSE(runs(p));
    p.temps = 0xffffffffu;
    CHECK_FALSE(runs(p));
    p = good;
    p.indexableTemps = {{0, 4096, 4}};
    CHECK(runs(p));
    p.indexableTemps = {{0, 4097, 4}};
    CHECK_FALSE(runs(p));
    p.indexableTemps = {{0xffffffffu, 4, 4}};
    CHECK_FALSE(runs(p));
    p.indexableTemps.assign(65, {0, 4, 4});
    CHECK_FALSE(runs(p));
}

// Random programs: ifs, elses, returns and discards in each other, masks, swizzles, signs, _sat. Every lane has
// what the pixel run alone has.
CM_TEST(dxbc_run, many_pixels_at_a_time_give_what_one_gives) {
    using extract::WideRun;
    using extract::Reg4;
    std::mt19937 rnd(5);
    const auto pick = [&](size_t n) { return size_t(rnd()) % n; };
    const uint32_t numbers[] = {dxbc::kMov, dxbc::kAdd, dxbc::kMul, dxbc::kMad, dxbc::kDiv, dxbc::kRcp, dxbc::kMin, dxbc::kMax, dxbc::kDp2, dxbc::kDp3,
                                dxbc::kDp4, dxbc::kRsq, dxbc::kSqrt, dxbc::kExp, dxbc::kLog, dxbc::kFrc, dxbc::kRoundNe, dxbc::kRoundNi, dxbc::kRoundPi,
                                dxbc::kRoundZ, dxbc::kSincos, dxbc::kDerivRtx, dxbc::kMovc, dxbc::kLt, dxbc::kGe, dxbc::kEq, dxbc::kNe, dxbc::kIlt,
                                dxbc::kIge, dxbc::kIeq, dxbc::kIne, dxbc::kUlt, dxbc::kUge, dxbc::kAnd, dxbc::kOr, dxbc::kXor, dxbc::kNot, dxbc::kIadd,
                                dxbc::kImad, dxbc::kIneg, dxbc::kImax, dxbc::kImin, dxbc::kIshl, dxbc::kIshr, dxbc::kUshr, dxbc::kItof, dxbc::kUtof,
                                dxbc::kFtoi, dxbc::kFtou, dxbc::kSample};
    const uint32_t whole[] = {dxbc::kLt, dxbc::kGe, dxbc::kEq, dxbc::kNe, dxbc::kIlt, dxbc::kIge, dxbc::kIeq, dxbc::kIne, dxbc::kUlt, dxbc::kUge,
                              dxbc::kAnd, dxbc::kOr, dxbc::kXor, dxbc::kNot, dxbc::kIadd, dxbc::kImad, dxbc::kIneg, dxbc::kImax, dxbc::kImin,
                              dxbc::kIshl, dxbc::kIshr, dxbc::kUshr, dxbc::kMovc, dxbc::kMov, dxbc::kFtoi, dxbc::kFtou};
    std::vector<float> cb(16);
    for (float& f : cb) f = float(int(rnd() % 200) - 100) / 16.0f;
    const auto texture = [](uint32_t slot, float u, float v, int k) { return u * 0.5f + v * float(k) + float(slot); };
    size_t wrong = 0, discarded = 0;
    for (int round = 0; round < 400; ++round) {
        dxbc::Program p;
        p.ok = p.complete = true;
        p.temps = 4;
        for (int i = 0; i < 8; ++i) p.icb.push_back(uint32_t(rnd()) & 0x3fffffffu);
        const auto from = [&] {
            const uint32_t types[] = {dxbc::kOpTemp, dxbc::kOpTemp, dxbc::kOpInput, dxbc::kOpConstantBuffer, dxbc::kOpImm32, dxbc::kOpImmConstantBuffer, dxbc::kOpOutput};
            dxbc::Operand o = reg(types[pick(7)], pick(4));
            if (o.type == dxbc::kOpConstantBuffer) o.dims = 2, o.idx = {{0, pick(5), 0}};   // the last is not there
            if (o.type == dxbc::kOpImm32) for (uint32_t& v : o.imm) { const float f = float(int(rnd() % 64) - 32) / 8; std::memcpy(&v, &f, 4); }
            if (o.type == dxbc::kOpOutput) o.idx[0] = pick(2);
            o.selMode = 1;
            for (uint8_t& c : o.swz) c = uint8_t(pick(4));
            o.modifier = uint8_t(pick(4));
            return o;
        };
        const auto to = [&] {
            dxbc::Operand o = pick(4) ? reg(dxbc::kOpTemp, pick(4)) : reg(dxbc::kOpOutput, pick(2));
            o.mask = uint8_t(1 + pick(15));
            return o;
        };
        std::vector<bool> open;   // the ifs: whether the else was there
        const auto add = [&](uint32_t op, std::vector<dxbc::Operand> ops) {
            dxbc::Instruction in;
            in.opcode = op, in.ops = std::move(ops), in.saturate = pick(5) == 0, in.testNonZero = pick(2) != 0;
            p.code.push_back(in);
        };
        for (int i = 0; i < 40; ++i) {
            const size_t kind = pick(16);
            if (kind == 0) add(dxbc::kIf, {from()}), open.push_back(false);
            else if (kind == 1 && !open.empty() && !open.back()) add(dxbc::kElse, {}), open.back() = true;
            else if (kind == 2 && !open.empty()) add(dxbc::kEndif, {}), open.pop_back();
            else if (kind == 3 && pick(4) == 0) add(pick(2) ? dxbc::kRetc : dxbc::kDiscard, {from()});
            else if (kind == 4 && !open.empty() && pick(4) == 0) add(dxbc::kRet, {});
            else {
                const uint32_t op = numbers[pick(std::size(numbers))];
                if (op == dxbc::kSample) {
                    dxbc::Operand t = reg(dxbc::kOpResource, pick(3));
                    for (uint8_t& c : t.swz) c = uint8_t(pick(4));
                    add(op, {to(), from(), t});
                    continue;
                }
                std::vector<dxbc::Operand> ops = {to(), from(), from(), from()};
                if (op == dxbc::kSincos) ops[1] = to(), ops.pop_back();
                add(op, ops);
                // "No number" goes at once: which one of them it is, is up to the compiler, and a whole-number
                // instruction would see it. max(it, x) is x.
                if (std::find(std::begin(whole), std::end(whole), op) != std::end(whole)) continue;
                for (size_t k = 0; k < (op == dxbc::kSincos ? 2u : 1u); ++k) {
                    dxbc::Operand same = ops[k], least = reg(dxbc::kOpImm32, 0);
                    const float f = -1e30f;
                    for (uint32_t& v : least.imm) std::memcpy(&v, &f, 4);
                    add(dxbc::kMax, {ops[k], same, least});
                }
            }
        }
        for (; !open.empty(); open.pop_back()) add(dxbc::kEndif, {});
        const ShaderRun one(p);
        const WideRun many(one, cb.size());
        CHECK(one.ok() && many.ok());
        ShaderRun::State a = one.make_state();
        WideRun::State b = many.make_state(cb);
        for (int again = 0; again < 2; ++again) {
            std::vector<std::vector<Reg4>> in(WideRun::kLanes, std::vector<Reg4>(4));
            std::vector<float> own(WideRun::kLanes);
            for (int i = 0; i < WideRun::kLanes; ++i) {
                for (int r = 0; r < 4; ++r)
                    for (int k = 0; k < 4; ++k) b.in(uint32_t(r)).c[k].f[i] = in[size_t(i)][size_t(r)].f[k] = float(int(rnd() % 400) - 200) / 32.0f;
                many.set_constant(b, 6, i, own[size_t(i)] = float(rnd() % 9));
            }
            many.run(b, [&](uint32_t slot, const float* u, const float* v, const uint32_t*, WideRun::Row& o) {
                for (int k = 0; k < 4; ++k) for (int i = 0; i < WideRun::kLanes; ++i) o.c[k].f[i] = texture(slot, u[i], v[i], k);
            });
            for (int i = 0; i < WideRun::kLanes; ++i) {
                std::copy(in[size_t(i)].begin(), in[size_t(i)].end(), a.in.begin());
                std::vector<float> mine = cb;
                mine[6] = own[size_t(i)];
                one.run(a, mine, [&](uint32_t slot, const float* at, float* o) { for (int k = 0; k < 4; ++k) o[k] = texture(slot, at[0], at[1], k); });
                discarded += a.discarded;
                wrong += a.discarded != (b.discarded.u[i] != 0);
                if (a.discarded) continue;
                for (uint32_t r = 0; r < 2; ++r)
                    for (int k = 0; k < 4; ++k) {
                        const float x = a.out[r].f[k], y = b.out(r).c[k].f[i];
                        wrong += a.out[r].u[k] != b.out(r).c[k].u[i] && !(x != x && y != y);
                    }
            }
        }
    }
    CHECK_EQ(wrong, size_t(0));
    CHECK(discarded > 100);
}

CM_TEST(dxbc_run, a_program_with_a_loop_or_an_index_goes_one_by_one) {
    const ShaderRun indexed(move(array_at(reg(dxbc::kOpInput, 0))));
    CHECK(indexed.ok());
    CHECK_FALSE(extract::WideRun(indexed, 0).ok());
    dxbc::Program p = move(reg(dxbc::kOpInput, 0));
    for (uint32_t op : {dxbc::kLoop, dxbc::kBreak, dxbc::kEndloop}) {
        dxbc::Instruction in;
        in.opcode = op;
        p.code.push_back(in);
    }
    const ShaderRun looped(p);
    CHECK(looped.ok());
    CHECK_FALSE(extract::WideRun(looped, 0).ok());
}
