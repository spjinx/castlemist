/// @file
/// @brief Synthetic Granny animation blobs for the decoder tests (decision N7).
///
/// Every blob is built by the test, for either pointer width (4 = 32-bit
/// packfile, 8 = 64-bit). Nothing is copied from game data. The builder lays the
/// structures out in the order the parser walks them and records each block's
/// byte range under the same path the parser uses in Anim::error, so a blob cut
/// short at byte L must fail on exactly the block that holds byte L.
///
/// Shared by test_native_granny_anim.cpp and test_extract_model_load.cpp.

#pragma once

#include "castlemist/native/granny_anim.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace granny_test {

namespace gr = castlemist::granny;

// ---------------------------------------------------------------------------
// Blob builder
// ---------------------------------------------------------------------------
struct Block { size_t start, end; std::string path; };

struct Builder {
    size_t p;
    std::vector<uint8_t> buf;
    std::vector<Block> blocks;

    explicit Builder(size_t ptrSize) : p(ptrSize) {}

    size_t open(const std::string& path, size_t bytes) {
        size_t at = buf.size();
        buf.resize(at + bytes, 0);
        blocks.push_back({at, at + bytes, path});
        return at;
    }
    void u8(size_t at, uint8_t v) { buf[at] = v; }
    void u16(size_t at, uint16_t v) { std::memcpy(&buf[at], &v, 2); }
    void u32(size_t at, uint32_t v) { std::memcpy(&buf[at], &v, 4); }
    void f32(size_t at, float v) { std::memcpy(&buf[at], &v, 4); }
    void ptr(size_t at, uint64_t v) {
        if (p == 8) std::memcpy(&buf[at], &v, 8);
        else { uint32_t w = static_cast<uint32_t>(v); std::memcpy(&buf[at], &w, 4); }
    }
    uint64_t str(const std::string& path, const std::string& s) {
        size_t at = open(path, s.size() + 1);
        std::memcpy(&buf[at], s.data(), s.size());
        return at;
    }
    template <class T> size_t array(const std::string& path, const std::vector<T>& v) {
        size_t at = open(path, v.size() * sizeof(T));
        if (!v.empty()) std::memcpy(&buf[at], v.data(), v.size() * sizeof(T));
        return at;
    }
};

// One curve to emit: format, degree and the raw fields each format stores.
struct CurveSpec {
    int fmt = -1;                    // -1: no curve object (null pointer)
    int degree = 0;
    uint16_t trunc = 0x3F00;         // OneOverKnotScale top bits: 0.5 -> knotScale 2
    float oneOverKnotScale = 0.5f;   // D4n
    uint16_t tableEntries = 0;       // D4n
    int16_t dim = 0;                 // Keyframes32f; Identity (0: the slot's)
    std::vector<float> sc, of;       // D3/D9I3/D3I1 scales and offsets (3 each)
    float cscale = 0, coffset = 0;   // D9I1
    std::vector<float> scaleOffset;  // DaK: dim scales then dim offsets
    std::vector<float> f;            // Constant32f/D3/D4 constants, K32fC32f/Keyframes controls
    std::vector<float> knotsF;       // K32fC32f knots
    std::vector<uint8_t> kc8;        // 8-bit knot+control stream
    std::vector<uint16_t> kc16;      // 16-bit knot+control stream
    std::vector<float> kc32;         // D3I1K32fC32f knot+control stream
};

// Emit `c` in parser order (object, then each data span) and return its offset.
// `slotDim` is the owning slot's dimension, which an Identity object stores
// (CurveSpec::dim overrides it, to build a mismatch).
inline uint64_t emitCurve(Builder& B, const std::string& path, const CurveSpec& c, int slotDim) {
    using namespace gr;
    if (c.fmt < 0) return 0;
    const size_t p = B.p;
    auto hdr = [&](size_t at) { B.u8(at, (uint8_t)c.fmt); B.u8(at + 1, (uint8_t)c.degree); };
    auto kcStream = [&](const std::string& dpath) -> uint64_t {
        if (!c.kc8.empty())  return B.array(dpath, c.kc8);
        if (!c.kc16.empty()) return B.array(dpath, c.kc16);
        if (!c.kc32.empty()) return B.array(dpath, c.kc32);
        return 0;
    };
    auto kcCount = [&]() -> uint32_t {
        return (uint32_t)(c.kc8.size() + c.kc16.size() + c.kc32.size());
    };
    size_t o;
    switch (c.fmt) {
    case F_Identity:
        o = B.open(path, 4); hdr(o); B.u16(o + 2, (uint16_t)(c.dim ? c.dim : slotDim)); return o;
    case F_Constant32f: {
        o = B.open(path, 8 + p); hdr(o);
        B.u32(o + 4, (uint32_t)c.f.size());
        if (!c.f.empty()) B.ptr(o + 8, B.array(path + ".data", c.f));
        return o;
    }
    case F_D3Constant32f:
        o = B.open(path, 16); hdr(o); for (int i = 0; i < 3; ++i) B.f32(o + 4 + 4*i, c.f[i]); return o;
    case F_D4Constant32f:
        o = B.open(path, 20); hdr(o); for (int i = 0; i < 4; ++i) B.f32(o + 4 + 4*i, c.f[i]); return o;
    case F_K32fC32f: {
        o = B.open(path, 12 + 2*p); hdr(o);
        B.u32(o + 4, (uint32_t)c.knotsF.size());
        B.u32(o + 8 + p, (uint32_t)c.f.size());
        if (!c.knotsF.empty()) B.ptr(o + 8, B.array(path + ".knots", c.knotsF));
        if (!c.f.empty()) B.ptr(o + 12 + p, B.array(path + ".controls", c.f));
        return o;
    }
    case F_Keyframes32f: {
        o = B.open(path, 8 + p); hdr(o);
        B.u16(o + 2, (uint16_t)c.dim);
        B.u32(o + 4, (uint32_t)c.f.size());
        if (!c.f.empty()) B.ptr(o + 8, B.array(path + ".data", c.f));
        return o;
    }
    case F_DaK16uC16u: case F_DaK8uC8u: {
        o = B.open(path, 12 + 2*p); hdr(o);
        B.u16(o + 2, c.trunc);
        B.u32(o + 4, (uint32_t)c.scaleOffset.size());
        B.u32(o + 8 + p, kcCount());
        if (!c.scaleOffset.empty()) B.ptr(o + 8, B.array(path + ".scaleOffset", c.scaleOffset));
        B.ptr(o + 12 + p, kcStream(path + ".data"));
        return o;
    }
    case F_D3K16uC16u: case F_D3K8uC8u:
    case F_D9I3K16uC16u: case F_D9I3K8uC8u:
    case F_D3I1K32fC32f: case F_D3I1K16uC16u: case F_D3I1K8uC8u: {
        o = B.open(path, 32 + p); hdr(o);
        B.u16(o + 2, c.trunc);
        for (int i = 0; i < 3; ++i) { B.f32(o + 4 + 4*i, c.sc[i]); B.f32(o + 16 + 4*i, c.of[i]); }
        B.u32(o + 28, kcCount());
        B.ptr(o + 32, kcStream(path + ".data"));
        return o;
    }
    case F_D4nK16uC15u: case F_D4nK8uC7u: {
        o = B.open(path, 12 + p); hdr(o);
        B.u16(o + 2, c.tableEntries);
        B.f32(o + 4, c.oneOverKnotScale);
        B.u32(o + 8, kcCount());
        B.ptr(o + 12, kcStream(path + ".data"));
        return o;
    }
    case F_D9I1K16uC16u: case F_D9I1K8uC8u: {
        o = B.open(path, 16 + p); hdr(o);
        B.u16(o + 2, c.trunc);
        B.f32(o + 4, c.cscale); B.f32(o + 8, c.coffset);
        B.u32(o + 12, kcCount());
        B.ptr(o + 16, kcStream(path + ".data"));
        return o;
    }
    default: {   // an unknown format: emit a bare header of the largest object size
        o = B.open(path, 32 + p); hdr(o); return o;
    }
    }
}

struct VecSpec { std::string name; uint32_t key = 0; uint32_t dim = 1; CurveSpec curve; };
struct TrackSpec { std::string name; CurveSpec ori, pos, sca; };
struct GroupSpec {
    std::vector<VecSpec> vecs;
    std::vector<TrackSpec> tracks;
    bool nullGroup = false;          // TrackGroups[g] == 0
};
struct AnimSpec {
    std::string name = "clip";
    float duration = 2.0f, timeStep = 0.5f, oversampling = 1.0f;
    std::vector<GroupSpec> groups;
};

inline std::vector<uint8_t> emitAnim(Builder& B, const AnimSpec& s) {
    const size_t p = B.p;
    const size_t h = B.open("header", 2*p + 16);
    B.f32(h + p, s.duration); B.f32(h + p + 4, s.timeStep); B.f32(h + p + 8, s.oversampling);
    B.u32(h + p + 12, (uint32_t)s.groups.size());
    if (!s.name.empty()) B.ptr(h, B.str("name", s.name));
    if (s.groups.empty()) return B.buf;
    const size_t tgs = B.open("trackGroups", p * s.groups.size());
    B.ptr(h + p + 16, tgs);
    for (size_t g = 0; g < s.groups.size(); ++g) {
        const GroupSpec& G = s.groups[g];
        if (G.nullGroup) continue;
        const std::string gp = "tg" + std::to_string(g);
        const size_t tg = B.open(gp, g == 0 ? 4*p + 104 : 3*p + 8);
        B.ptr(tgs + p*g, tg);
        if (g == 0) {   // InitialPlacement {Flags, Position, Orientation}, AccumulationFlags, LoopTranslation
            const size_t ip = tg + 4*p + 20;
            B.u32(ip, 7);
            B.f32(ip + 4, 1); B.f32(ip + 8, 2); B.f32(ip + 12, 3);
            B.f32(ip + 16, 0); B.f32(ip + 20, 0); B.f32(ip + 24, 0); B.f32(ip + 28, 1);
            B.u32(ip + 68, 2);
            B.f32(ip + 72, 4); B.f32(ip + 76, 5); B.f32(ip + 80, 6);
        }
        B.u32(tg + p, (uint32_t)G.vecs.size());
        if (!G.vecs.empty()) {
            const size_t vstride = 3*p + 8;
            const size_t vt = B.open(gp + ".vectorTracks", vstride * G.vecs.size());
            B.ptr(tg + p + 4, vt);
            for (size_t i = 0; i < G.vecs.size(); ++i) {
                const VecSpec& V = G.vecs[i];
                const std::string vp = gp + ".vt" + std::to_string(i);
                const size_t t = vt + i * vstride;
                B.u32(t + p, V.key);
                B.u32(t + p + 4, V.dim);
                if (!V.name.empty()) B.ptr(t, B.str(vp + ".name", V.name));
                B.ptr(t + 2*p + 8, emitCurve(B, vp + ".curve", V.curve, (int)V.dim));
            }
        }
        B.u32(tg + 2*p + 4, (uint32_t)G.tracks.size());
        if (!G.tracks.empty()) {
            const size_t stride = 7*p + 4;
            const size_t tt = B.open(gp + ".transformTracks", stride * G.tracks.size());
            B.ptr(tg + 2*p + 8, tt);
            for (size_t i = 0; i < G.tracks.size(); ++i) {
                const TrackSpec& T = G.tracks[i];
                const std::string tp = gp + ".tt" + std::to_string(i);
                const size_t t = tt + i * stride;
                if (!T.name.empty()) B.ptr(t, B.str(tp + ".name", T.name));
                B.ptr(t + 2*p + 4, emitCurve(B, tp + ".ori", T.ori, 4));
                B.ptr(t + 4*p + 4, emitCurve(B, tp + ".pos", T.pos, 3));
                B.ptr(t + 6*p + 4, emitCurve(B, tp + ".sca", T.sca, 9));
            }
        }
    }
    return B.buf;
}

// ---------------------------------------------------------------------------
// The full clip: every one of the 19 curve formats, two track groups.
// ---------------------------------------------------------------------------
inline CurveSpec q8(int fmt, int degree) {   // 3-wide quantized 8-bit: knots 0,1,2 (x2) + 3 controls per knot
    CurveSpec c; c.fmt = fmt; c.degree = degree;
    c.sc = {0.5f, 0.25f, 2.0f}; c.of = {-1.0f, 1.0f, 0.0f};
    c.kc8 = {0, 1, 2,   10, 20, 30,  11, 21, 31,  12, 22, 32};
    return c;
}
inline CurveSpec q16(int fmt, int degree) {
    CurveSpec c; c.fmt = fmt; c.degree = degree;
    c.sc = {0.5f, 0.25f, 2.0f}; c.of = {-1.0f, 1.0f, 0.0f};
    c.kc16 = {0, 1, 2,   1000, 2000, 3000,  1001, 2001, 3001,  1002, 2002, 3002};
    return c;
}

inline AnimSpec fullSpec() {
    using namespace gr;
    AnimSpec s;
    GroupSpec g0, g1;

    VecSpec v0; v0.name = "glow"; v0.key = 0x11; v0.dim = 2;
    v0.curve.fmt = F_DaK8uC8u; v0.curve.degree = 1;
    v0.curve.scaleOffset = {0.5f, 0.25f,  -1.0f, 1.0f};     // dim 2: scales, offsets
    v0.curve.kc8 = {0, 1,  4, 8,  6, 12};                   // 2 knots x (1 + 2)
    VecSpec v1; v1.name = "fade"; v1.key = 0x22; v1.dim = 3;
    v1.curve.fmt = F_Keyframes32f; v1.curve.dim = 3;
    v1.curve.f = {1, 2, 3,  4, 5, 6};
    g0.vecs = {v0, v1};

    TrackSpec root; root.name = "root";
    root.ori.fmt = F_D4nK8uC7u; root.ori.degree = 1; root.ori.tableEntries = 0x5555;
    root.ori.kc8 = {0, 1,  10, 20, 30,  12, 22, 32};        // 2 knots, 3 controls each
    root.pos = q16(F_D3K16uC16u, 1);
    root.sca.fmt = F_D9I1K8uC8u; root.sca.cscale = 0.5f; root.sca.coffset = 1.0f;
    root.sca.kc8 = {0, 1,  2, 4};

    TrackSpec spine; spine.name = "spine";
    spine.ori.fmt = F_D4nK16uC15u; spine.ori.degree = 1; spine.ori.tableEntries = 0x1234;
    spine.ori.kc16 = {0, 1,  100, 200, 300,  120, 220, 320};
    spine.pos.fmt = F_D3I1K32fC32f; spine.pos.degree = 1;
    spine.pos.sc = {1, 2, 3}; spine.pos.of = {0, 0, 1};
    spine.pos.kc32 = {0.0f, 1.0f,  0.5f, 0.25f};
    spine.sca = q16(F_D9I3K16uC16u, 1);

    TrackSpec arm; arm.name = "arm";
    arm.ori.fmt = F_K32fC32f; arm.ori.degree = 2;
    arm.ori.knotsF = {0.0f, 0.5f, 1.0f};
    arm.ori.f = {0,0,0,1,  0,0,1,0,  0,1,0,0};
    arm.pos.fmt = F_D3Constant32f; arm.pos.f = {7, 8, 9};
    arm.sca = q8(F_D9I3K8uC8u, 0);

    TrackSpec hand; hand.name = "hand";
    hand.ori.fmt = F_D4Constant32f; hand.ori.f = {0, 0, 0, 1};
    hand.pos.fmt = F_Constant32f; hand.pos.f = {1.5f, 2.5f, 3.5f};
    hand.sca.fmt = F_D9I1K16uC16u; hand.sca.cscale = 0.25f; hand.sca.coffset = 0.0f;
    hand.sca.kc16 = {0, 3,  4, 8};

    TrackSpec tip; tip.name = "tip";
    tip.ori.fmt = F_Identity;
    tip.pos = q8(F_D3K8uC8u, 1);
    // tip.sca: no curve object (null pointer) -> identity

    TrackSpec extra; extra.name = "extra";
    extra.ori.fmt = F_DaK16uC16u; extra.ori.degree = 3;
    extra.ori.scaleOffset = {1, 1, 1, 1,  0, 0, 0, 0};       // dim 4
    extra.ori.kc16 = {0, 1, 2, 3,   1,0,0,0,  0,1,0,0,  0,0,1,0,  0,0,0,1};
    extra.pos.fmt = F_D3I1K16uC16u; extra.pos.degree = 1;
    extra.pos.sc = {1, 1, 1}; extra.pos.of = {0, 0, 0};
    extra.pos.kc16 = {0, 2,  5, 6};
    extra.sca.fmt = F_Keyframes32f; extra.sca.dim = 9;
    extra.sca.f = {1,0,0, 0,1,0, 0,0,1,   2,0,0, 0,2,0, 0,0,2};

    TrackSpec last; last.name = "last";
    last.pos.fmt = F_D3I1K8uC8u; last.pos.degree = 0;
    last.pos.sc = {1, 0, 0}; last.pos.of = {0, 0, 0};
    last.pos.kc8 = {0, 1,  9, 10};

    g0.tracks = {root, spine, arm, hand, tip, extra, last};

    VecSpec w; w.name = "tint"; w.key = 0x33; w.dim = 1;
    w.curve.fmt = F_Constant32f; w.curve.f = {0.75f};
    g1.vecs = {w};

    s.groups = {g0, g1};
    return s;
}

inline std::vector<uint8_t> build(size_t p, const AnimSpec& s, std::vector<Block>* blocks = nullptr) {
    Builder B(p);
    std::vector<uint8_t> v = emitAnim(B, s);
    if (blocks) *blocks = B.blocks;
    return v;
}

} // namespace granny_test
