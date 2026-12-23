/// @file
/// @brief Whether the clock moves what a pair of the game's shaders draws.
///
/// Most of the game's vertex shaders declare `Time`, and most materials do nothing with it: the
/// file sets the scroll speed to 0, or the moving layer is multiplied by black. A view that
/// repaints by itself for every declared `Time` never rests. This follows `Time` through both
/// shaders' own bytecode (native/dxbc_slice.hpp) with the material's constants filled in, and
/// asks if it reaches the vertex position, the pixel colour or a discard.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include "castlemist/native/dxbc_slice.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::render {

/// What a draw feeds its shaders, as far as it is known to stay the same.
struct TimeInputs {
    /// Component @p c (counted in floats) of the uniform @p name; none when it can change.
    std::function<std::optional<float>(const std::string& name, int c)> uniform;
    /// The value every texel of the pixel slot has in channel @p c; none when they differ.
    std::function<std::optional<float>(int slot, int c)> texel;
    bool colour = true;   ///< the draw writes colour
    bool alpha = true;    ///< the pixel shader's alpha is seen (it feeds the blend)
};

/// Whether a draw's blend factors (bgfx: 4 bits each for colour source, colour target, alpha
/// source, alpha target) read its own alpha: SrcAlpha 5, InvSrcAlpha 6, SrcAlphaSat 11.
constexpr bool blend_reads_source_alpha(uint32_t factors) {
    const auto reads = [](uint32_t f) { return f == 5 || f == 6 || f == 11; };
    return reads(factors & 0xf) || reads(factors >> 4 & 0xf);
}
/// ... or the alpha already in the target: DstAlpha 7, InvDstAlpha 8, and SrcAlphaSat 11,
/// which is min(source alpha, 1 - target alpha).
constexpr bool blend_reads_target_alpha(uint32_t factors) {
    const auto reads = [](uint32_t f) { return f == 7 || f == 8 || f == 11; };
    return reads(factors & 0xf) || reads(factors >> 4 & 0xf);
}

/// The channels of an RGBA8 image that hold one value all over, as the 0..1 a shader reads.
/// A black channel with compression noise (under 1% of its texels, none over 4) counts as black.
inline std::array<std::optional<float>, 4> flat_channels(const std::vector<uint8_t>& rgba) {
    std::array<std::optional<float>, 4> out;
    const size_t texels = rgba.size() / 4;
    for (size_t c = 0; c < 4 && texels > 0; ++c) {
        bool same = true, black = true;
        size_t noise = 0;
        for (size_t i = c; i < texels * 4 && (same || black); i += 4) {
            same = same && rgba[i] == rgba[c];
            noise += rgba[i] != 0;
            black = black && rgba[i] <= 4 && noise * 100 < texels;
        }
        if (same) out[c] = float(rgba[c]) / 255.0f;
        else if (black) out[c] = 0.0f;
    }
    return out;
}

/// One vertex and pixel shader pair, decoded. Costly to make, cheap to ask.
class TimeUse {
public:
    TimeUse(const std::vector<uint8_t>& vsBlob, const std::vector<uint8_t>& psBlob) : vs_(vsBlob), ps_(psBlob) {}
    TimeUse(const TimeUse&) = delete;
    TimeUse& operator=(const TimeUse&) = delete;

    /// Neither shader has a uniform called `Time`: it can never move.
    static bool declares_time(const std::vector<uint8_t>& blob) {
        const auto b = dxbc::parseBgfx(blob);
        return std::any_of(b.uniforms.begin(), b.uniforms.end(), [](const auto& u) { return u.name == "Time"; });
    }

    /// True when the picture changes with the clock. A shader that does not decode counts as
    /// moving: it does read `Time`, and a still picture of a moving thing is the worse mistake.
    bool moves(const TimeInputs& in) const {
        if (!vs_.whole() || !ps_.whole()) return true;
        Eval vs{vs_, in, nullptr, {}}, ps{ps_, in, &vs, {}};
        for (const dxbc::SigElement& e : vs_.prog.osgn)
            if (e.systemValue == 1 || e.semantic == "SV_Position" || e.semantic == "SV_POSITION")
                for (int c = 0; c < 4; ++c)
                    if (vs.at(vs_.slice.output(e.reg, c)).moves) return true;
        for (const dxbc::DiscardSink& d : ps_.slice.discards) {
            if (ps.at(d.cond).moves) return true;
            for (const int g : d.guards)
                if (ps.at(g).moves) return true;
        }
        for (int c = 0; c < 4; ++c)
            if ((c < 3 ? in.colour : in.colour && in.alpha) && ps.at(ps_.slice.output(0, c)).moves) return true;
        return false;
    }

private:
    struct Stage {
        dxbc::BgfxBlob blob;
        dxbc::Program prog;
        dxbc::Slice slice;
        explicit Stage(const std::vector<uint8_t>& b) : prog(dxbc::decodeBgfx(b.data(), b.size(), &blob)), slice(prog) {}
        bool whole() const { return prog.ok && prog.complete && slice.unhandled.empty(); }
    };

    /// What is known of a value: it moves with the clock, it is one known constant, or neither.
    struct Value {
        bool moves = false;
        std::optional<uint32_t> bits;
        static Value number(double v) {
            const float f = float(v);
            uint32_t b;
            std::memcpy(&b, &f, 4);
            return {false, b};
        }
        std::optional<double> num() const {
            if (!bits) return std::nullopt;
            float f;
            std::memcpy(&f, &*bits, 4);
            return double(f);
        }
    };

    struct Eval {
        const Stage& s;
        const TimeInputs& in;
        Eval* before;   // the vertex shader, for a pixel shader's inputs
        std::vector<std::optional<Value>> done;

        Value at(int n) {
            if (n < 0) return {};
            if (done.size() != s.slice.nodes.size()) done.resize(s.slice.nodes.size());
            if (!done[size_t(n)]) {
                const Value v = find(s.slice.nodes[size_t(n)]);
                done[size_t(n)] = v;
            }
            return *done[size_t(n)];
        }

        Value any(const std::vector<int>& kids) {
            Value v;
            for (const int k : kids) v.moves = at(k).moves || v.moves;
            return v;
        }

        Value uniform(uint32_t offset) {
            for (const dxbc::BgfxUniform& u : s.blob.uniforms) {
                if (u.type == 0 || offset < uint32_t(u.reg) || offset >= uint32_t(u.reg + u.count * 16)) continue;
                if (u.name == "Time") return {true, std::nullopt};
                if (const auto v = in.uniform(u.name, int(offset - uint32_t(u.reg)) / 4)) return Value::number(*v);
                return {};
            }
            return {};
        }

        Value input(uint32_t reg, uint32_t comp) {
            if (!before) return {};
            const dxbc::SigElement* e = s.prog.inputSig(reg, int(comp));
            if (!e || e->systemValue != 0) return {};
            for (const dxbc::SigElement& o : before->s.prog.osgn)
                if (o.semantic == e->semantic && o.semanticIndex == e->semanticIndex)
                    return before->at(before->s.slice.output(o.reg, int(comp)));
            return {};
        }

        // Anything times this little is still: files hold 1e-20 where they mean 0.
        static bool nothing(const Value& v) {
            const auto n = v.num();
            return n && std::fabs(*n) < 1e-6;
        }
        static Value product(const Value& a, const Value& b) {
            if (nothing(a) || nothing(b)) return Value::number(0);
            if (a.bits && b.bits) return Value::number(*a.num() * *b.num());
            return {a.moves || b.moves, std::nullopt};
        }
        static Value sum(const Value& a, const Value& b) {
            if (a.bits && b.bits) return Value::number(*a.num() + *b.num());
            return {a.moves || b.moves, std::nullopt};
        }

        Value find(const dxbc::Node& x) {
            using dxbc::NodeKind;
            switch (x.kind) {
            case NodeKind::Lit: return {false, x.a};
            case NodeKind::CB: return x.relative || x.a != 0 ? any(x.kids) : uniform(x.b);
            case NodeKind::In: return input(x.a, x.b);
            case NodeKind::Tex:
                if (const auto v = in.texel(int(x.a), int(x.b))) return Value::number(*v);
                return any(x.coords);
            case NodeKind::Icb: case NodeKind::IdxTemp: return any(x.kids);
            case NodeKind::Phi: return any(x.kids);
            case NodeKind::Op: break;
            default: return {};
            }
            Value v = op(x);
            if (x.sat)
                if (const auto n = v.num()) v = Value::number(std::clamp(*n, 0.0, 1.0));
            return v;
        }

        Value op(const dxbc::Node& x) {
            const auto kid = [&](size_t i) { return at(x.kids[i]); };
            const auto unary = [&](auto f) {
                const Value a = kid(0);
                if (const auto n = a.num())
                    if (const double r = f(*n); std::isfinite(r)) return Value::number(r);
                return Value{a.moves, std::nullopt};
            };
            const auto compare = [&](auto f) {
                const Value a = kid(0), b = kid(1);
                if (a.bits && b.bits) return Value{false, f(*a.num(), *b.num()) ? 0xffffffffu : 0u};
                return Value{a.moves || b.moves, std::nullopt};
            };
            switch (x.op) {
            case dxbc::kPseudoNeg: return unary([](double a) { return -a; });
            case dxbc::kPseudoAbs: return unary([](double a) { return std::fabs(a); });
            case dxbc::kMov: return kid(0);
            case dxbc::kFrc: return unary([](double a) { return a - std::floor(a); });
            case dxbc::kSqrt: return unary([](double a) { return std::sqrt(a); });
            case dxbc::kExp: return unary([](double a) { return std::exp2(a); });
            case dxbc::kLog: return unary([](double a) { return std::log2(a); });
            case dxbc::kAdd: return sum(kid(0), kid(1));
            case dxbc::kMul: return product(kid(0), kid(1));
            case dxbc::kMad: return sum(product(kid(0), kid(1)), kid(2));
            case dxbc::kDiv: {
                const Value a = kid(0), b = kid(1);
                if (nothing(a)) return Value::number(0);
                if (a.bits && b.bits && *b.num() != 0) return Value::number(*a.num() / *b.num());
                return {a.moves || b.moves, std::nullopt};
            }
            case dxbc::kDp2: case dxbc::kDp3: case dxbc::kDp4: {
                Value r = Value::number(0);
                const size_t n = x.kids.size() / 2;
                for (size_t i = 0; i < n; ++i) r = sum(r, product(kid(i), kid(n + i)));
                return r;
            }
            case dxbc::kMin: case dxbc::kMax: {
                const Value a = kid(0), b = kid(1);
                if (a.bits && b.bits)
                    return Value::number(x.op == dxbc::kMin ? std::min(*a.num(), *b.num()) : std::max(*a.num(), *b.num()));
                return {a.moves || b.moves, std::nullopt};
            }
            case dxbc::kLt: return compare([](double a, double b) { return a < b; });
            case dxbc::kGe: return compare([](double a, double b) { return a >= b; });
            case dxbc::kEq: return compare([](double a, double b) { return a == b; });
            case dxbc::kNe: return compare([](double a, double b) { return a != b; });
            case dxbc::kAnd: {
                const Value a = kid(0), b = kid(1);
                if ((a.bits && *a.bits == 0) || (b.bits && *b.bits == 0)) return {false, 0u};
                if (a.bits && b.bits) return {false, *a.bits & *b.bits};
                return {a.moves || b.moves, std::nullopt};
            }
            case dxbc::kMovc: {
                const Value c = kid(0);
                if (c.bits) return kid(*c.bits ? 1 : 2);
                const Value a = kid(1), b = kid(2);
                if (a.bits && b.bits && *a.bits == *b.bits) return a;
                return {c.moves || a.moves || b.moves, std::nullopt};
            }
            default: return any(x.kids);
            }
        }
    };

    Stage vs_, ps_;
};

} // namespace castlemist::render
