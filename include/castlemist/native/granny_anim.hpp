// granny_anim.hpp -- faithful reader/sampler for the Granny animation blob GW2
// stores in a model's ANIM chunk (PackGrannyAnimationType.animation).
//
// The blob is a serialized 32-bit Granny 2.9 `granny_animation` with self-relative
// 4-byte offsets (0 == null); the fixup table is not needed because every internal
// reference is already a blob-relative byte offset.
//
// This is a direct port of the Granny 2.9 runtime sampling path (RAD Game Tools),
// derived from the SDK source shipped under SDK/Granny/.../source:
//   granny_curve.cpp / granny_curve_fast.cpp  -> per-format CurveExtractKnotValues
//   granny_bspline.cpp / granny_bspline_inlines.h -> SampleBSpline + coefficients
//   granny_bspline_buffers.cpp                -> ConstructBSplineBuffers window logic
//   granny_find_knot.cpp                      -> CurveFindKnot (upper_bound + clamp)
//   granny_math.cpp                           -> EnsureQuaternionContinuity, Normalize4
//   granny_quaternion_scaleoffset.cpp         -> QuaternionCurveScaleOffsetTable
//
// Design: every curve is DEQUANTIZED at parse time into plain float knots+controls
// (== the DaK32fC32f representation). Sampling is then a single uniform B-spline
// evaluator of the curve's degree. This exactly matches Granny's own pipeline,
// which likewise treats every non-constant curve as (knots, controls, degree).
//
// Parser safety (architecture decision N7): the blob comes straight out of the
// archive, so nothing in it is trusted. Every offset, count, dimension and byte
// span is checked against the blob before anything is allocated or read, through
// castlemist::core::Bytes. A blob that breaks a rule decodes to
// Status::Malformed with the first fault in Anim::error and no tracks at all:
// a partial traversal is never reported as valid. Shared (overlapping) spans are
// accepted -- the serialized format may point two curves at one object -- because
// every read is bounds-checked on its own.
//
// Shared spans are also why a span check alone does not bound the work: a small
// blob can point one track-group table, track array or curve at itself thousands
// of times. So every clip also runs against cumulative budgets (granny::Limits:
// tracks, decoded values, copied name bytes, traversal visits). Each use is
// charged, with overflow-checked arithmetic, before the traversal or allocation
// it pays for, and running out is Malformed like any other fault. The defaults
// are set from the whole archive (see Limits) with wide headroom. An allocation
// that fails anyway is caught and is Malformed too; nothing escapes parse().
//
// Beyond the byte spans, a decoded curve must make sense in its slot: its
// dimension is the slot's (4 orientation, 3 position, 9 scale-shear, a vector
// track's Dimension), its knots are finite and nondecreasing (repeated knots are
// legal and common), and the clip's Duration is finite and within
// kMaxClipDuration. Control values are not required to be finite: the archive
// holds clips with NaN controls, which decode and sample as they always have.
//
// Zero-length spans follow one rule everywhere, the header included: a count of
// 0 takes a null pointer or any offset up to one past the end of the blob.
//
// Curve formats (CurveTypeTable order, granny_curve.cpp):
//   0 DaKeyframes32f  1 DaK32fC32f   2 DaIdentity   3 DaConstant32f
//   4 D3Constant32f   5 D4Constant32f
//   6 DaK16uC16u      7 DaK8uC8u     8 D4nK16uC15u  9 D4nK8uC7u
//  10 D3K16uC16u     11 D3K8uC8u
//  12 D9I1K16uC16u   13 D9I3K16uC16u 14 D9I1K8uC8u  15 D9I3K8uC8u
//  16 D3I1K32fC32f   17 D3I1K16uC16u 18 D3I1K8uC8u
#ifndef GRANNY_ANIM_HPP
#define GRANNY_ANIM_HPP

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <limits>
#include <new>
#include <stdexcept>

#include "castlemist/core/bytes.h"

namespace castlemist::granny {

enum Format {
    F_Keyframes32f = 0,
    F_K32fC32f     = 1,
    F_Identity     = 2,
    F_Constant32f  = 3,
    F_D3Constant32f= 4,
    F_D4Constant32f= 5,
    F_DaK16uC16u   = 6,
    F_DaK8uC8u     = 7,
    F_D4nK16uC15u  = 8,
    F_D4nK8uC7u    = 9,
    F_D3K16uC16u   = 10,
    F_D3K8uC8u     = 11,
    F_D9I1K16uC16u = 12,
    F_D9I3K16uC16u = 13,
    F_D9I1K8uC8u   = 14,
    F_D9I3K8uC8u   = 15,
    F_D3I1K32fC32f = 16,
    F_D3I1K16uC16u = 17,
    F_D3I1K8uC8u   = 18,
};

// Largest curve dimension the decoder accepts and the sampler can hold (vector
// tracks go up to 16 floats; transform curves are 3, 4 or 9).
constexpr int kMaxCurveDim = 16;
// Highest B-spline degree the sampler evaluates (Granny's own coefficients stop at 3).
constexpr int kMaxCurveDegree = 3;
// Longest clip parse() accepts, in seconds. The archive's longest is 463.3 s
// (2026-12-05, all 168,437 clips); exporters size frame counts against this.
constexpr float kMaxClipDuration = 3600.0f;

// Per-clip budgets (H1). One clip may not decode more than this, however its
// shared spans are arranged. Real maxima over the whole archive (2026-12-05,
// 168,437 clips in 108,053 MODLs; the largest blob is 14.1 MB at 32-bit and
// 2.5 MB at 64-bit), with the headroom each default leaves:
//   tracks       transform + vector tracks        3,265 ->     65,536 (20x)
//   samples      decoded floats, knots + controls 4,130,855 -> 33,554,432 (8x, 128 MiB)
//   stringBytes  clip, track and vector-track names copied   38,777 -> 1,048,576 (27x)
//   work         track-group visits + curve slots visited      6,156 -> 1,048,576 (170x)
struct Limits {
    uint64_t tracks      = 65536;
    uint64_t samples     = uint64_t{1} << 25;
    uint64_t stringBytes = uint64_t{1} << 20;
    uint64_t work        = uint64_t{1} << 20;
};
// What one parse() charged against its Limits (as far as it got, when Malformed).
struct Usage {
    uint64_t tracks = 0, samples = 0, stringBytes = 0, work = 0;
};

// One transform component's curve, fully dequantized to float knots+controls.
//   identity   : knots.empty() && controls.empty()
//   constant   : knots.size()==1  (controls = dim values)
//   spline     : knots.size()>1   (degree>=0; controls = dim*knots)
// DaKeyframes32f decodes with keyframed==true (no knots), then parse() converts it
// into a degree-0 spline with uniform knots at i*TimeStep, so by sample() time every
// non-identity/non-constant curve is a plain (knots, controls, degree) spline.
struct Curve {
    int   fmt      = F_Identity;
    int   degree   = 0;
    int   dim      = 0;          // output components (3 pos / 4 ori / 9 scaleshear)
    bool  keyframed= false;      // transient: set by decodeCurve, cleared in parse()
    bool  vector   = false;      // a vector track's values: 4 floats are not a quaternion
    std::vector<float> knots;    // key times
    std::vector<float> controls; // dim per key
};

struct Track {
    std::string name;
    Curve ori;  // orientation quaternion (x,y,z,w)
    Curve pos;  // position (x,y,z)
    Curve sca;  // scaleshear (row-major 3x3)
};

// A granny_vector_track: a named curve of `dim` floats (GW2 animates material
// constants with them: ModelMatConstAnim names one by track group and index).
struct VectorTrack {
    std::string name;
    uint32_t group = 0, index = 0;  // its track group and its index in that group's VectorTracks
    uint32_t key = 0;               // TrackKey, as stored
    Curve curve;                    // curve.dim = Dimension
};

// A vector track that is the weight of a blend shape (ModelAnimationData.morphTrackGroups).
struct ShapeTrack {
    uint64_t token = 0;   // the track's name as a token64: the shape's name
    uint32_t track = 0;   // its place in Anim::vectorTracks
};

// What a clip does to one number of a spring bone (ModelAnimationData.bcAnim, native/spring_bone.hpp).
struct SpringTrack {
    uint64_t bone = 0;     // token64
    uint8_t value = 0;     // model::SpringValue
    int track = -1;        // its place in Anim::vectorTracks; -1: `initial` all along
    float initial = 0;
};

// What parse() made of a blob. Only Ok sets Anim::valid.
//   Absent    : no bytes at all (the default; callers that skip empty blobs never see it)
//   Ok        : decoded completely; every track and vector track is present
//   Empty     : a well-formed animation with no track groups -- nothing to play,
//               and not an error
//   Malformed : a rule was broken; Anim::error names the first fault and the
//               tracks are empty, so no partial clip can be mistaken for a whole one
enum class Status : uint8_t { Absent, Ok, Empty, Malformed };

inline const char* statusName(Status s) {
    switch (s) {
    case Status::Absent:    return "absent";
    case Status::Ok:        return "ok";
    case Status::Empty:     return "empty";
    case Status::Malformed: return "malformed";
    }
    return "?";
}

struct Anim {
    bool valid = false;              // == (status == Status::Ok)
    Status status = Status::Absent;
    std::string error;               // Malformed: "<path>: <fault>", e.g. "tg0.tt3.ori.data: ..."
    std::string name;
    float duration = 0, timeStep = 0, oversampling = 1;
    std::vector<Track> tracks;
    std::vector<VectorTrack> vectorTracks;   // every group's, group by group
    std::vector<ShapeTrack> shapeTracks;     // which of them move a blend shape (decodeClip)
    std::vector<SpringTrack> springTracks;   // what it does to spring bones (decodeClip)
    struct Mark {
        uint64_t token = 0;
        float at = 0;                        // part of the clip, 0..1
    };
    std::vector<Mark> marks;                 // where a foot goes down or up, or a hand splashes (decodeClip)
    float moveSpeed = 0;                     // of the ground under it, 0: the clip does not say (decodeClip)
    Usage usage;                             // budget charged while decoding (see Limits)
    // Track group 0's InitialPlacement (granny_transform: Flags, Position, Orientation) and AccumulationFlags
    // (2026-11-02, read to explain the COG tracks; Granny 2.9 layout, not yet applied).
    uint32_t placementFlags = 0, accumulationFlags = 0;
    float placementPos[3] = {0, 0, 0}, placementQuat[4] = {0, 0, 0, 1}, loopTranslation[3] = {0, 0, 0};
    const VectorTrack* vectorTrack(uint32_t group, uint32_t index) const {
        for (const auto& v : vectorTracks) if (v.group == group && v.index == index) return &v;
        return nullptr;
    }
};

// QuaternionCurveScaleOffsetTable (granny_quaternion_scaleoffset.cpp): 16 entries
// of {scale, offset}, applied to the D4n dimension-reduced quaternion formats.
namespace detail {
inline const float* quatScaleOffsetTable() {
    static const float k = 0.70710678118654752440f; // 1/sqrt(2)
    static const float T[16 * 2] = {
        k*2.0f,   -k,        k*1.0f,  -k*0.5f,   k*0.5f, -k*0.75f,  k*0.5f, -k*0.25f,
        k*0.5f,    k*0.25f,  k*0.25f, -k*0.25f,  k*0.25f,-k*0.125f, k*0.25f, k*0.0f,
       -k*2.0f,    k,       -k*1.0f,   k*0.5f,  -k*0.5f,  k*0.75f, -k*0.5f,  k*0.25f,
       -k*0.5f,   -k*0.25f, -k*0.25f,  k*0.25f, -k*0.25f, k*0.125f,-k*0.25f,-k*0.0f,
    };
    return T;
}

// OneOverKnotScale reconstructed from the truncated top-16-bits-of-IEEE store.
inline float knotScaleFromTrunc(uint16_t trunc) {
    uint32_t bits = (uint32_t)trunc << 16; float f; std::memcpy(&f, &bits, 4);
    return (f != 0.0f) ? 1.0f / f : 0.0f;
}

// Thrown inside parse() only, caught there: carries the first fault.
struct Fault { std::string what; };

// Checked view of one blob. Every read goes through core::Bytes, and every span is
// validated (overflow-safe) before a loop or an allocation is sized from it.
//
// `p` is the blob's pointer size (4 for 32-bit packfiles, 8 for 64-bit). The
// serialized structs are 4-byte packed with p-byte pointers, so a field that
// follows an embedded pointer shifts by (p-4) between the two widths. A pointer
// is a blob-relative byte offset, 0 == null; a 64-bit one is read whole, so a
// non-zero high dword is an offset past the blob, not something to ignore.
//
// `lim`/`use` are the clip's budgets: charge() spends from one before the work
// it pays for is done.
struct Blob {
    core::Bytes b;
    size_t p = 4;
    const Limits* lim = nullptr;
    Usage* use = nullptr;

    size_t size() const { return b.size(); }
    uint8_t  u8 (size_t o) const { return b.u8(o); }
    uint16_t u16(size_t o) const { return b.u16(o); }
    uint32_t u32(size_t o) const { return b.u32(o); }
    float    f32(size_t o) const { return b.f32(o); }
    uint64_t ptr(size_t o) const { return p == 8 ? b.u64(o) : b.u32(o); }

    [[noreturn]] static void fail(const std::string& path, const std::string& what) {
        throw Fault{path + ": " + what};
    }
    static std::string hex(uint64_t v) {
        char s[24]; std::snprintf(s, sizeof s, "0x%llx", (unsigned long long)v); return s;
    }
    // Spend `n` of one budget (`used` against `limit`); overflow-checked, and a
    // fault before anything is done when the clip would pass the limit.
    static void spend(uint64_t& used, uint64_t limit, uint64_t n, const std::string& path, const char* what) {
        if (used > limit || n > limit - used)
            fail(path, std::string(what) + " budget: " + std::to_string(n) + " more would pass the per-clip limit of " +
                       std::to_string(limit) + " (" + std::to_string(used) + " used)");
        used += n;
    }
    void chargeTracks (const std::string& path, uint64_t n) const { spend(use->tracks,  lim->tracks,  n, path, "track"); }
    void chargeSamples(const std::string& path, uint64_t n) const { spend(use->samples, lim->samples, n, path, "decoded-value"); }
    void chargeWork   (const std::string& path, uint64_t n) const { spend(use->work,    lim->work,    n, path, "traversal"); }
    // a * b for budget charges; a product past 64 bits is a fault, not a wrap.
    static uint64_t mul(const std::string& path, uint64_t a, uint64_t bb) {
        if (a && bb > std::numeric_limits<uint64_t>::max() / a) fail(path, "count product overflows");
        return a * bb;
    }

    // `count` elements of `elem` bytes at `off` lie inside the blob. A zero-length
    // span is fine anywhere up to one past the end.
    bool fits(uint64_t off, uint64_t count, uint64_t elem) const {
        if (off > size()) return false;
        const uint64_t room = size() - off;
        return elem == 0 || count <= room / elem;
    }
    void need(const std::string& path, uint64_t off, uint64_t count, uint64_t elem) const {
        if (fits(off, count, elem)) return;
        fail(path, "span " + hex(off) + " + " + std::to_string(count) + " x " + std::to_string(elem) +
                   " bytes runs past the end of the " + std::to_string(size()) + "-byte blob");
    }
    // An array pointer with its element count. The one zero-length rule, used for
    // every array including the header's track groups: a count of 0 takes a null
    // pointer or any offset up to one past the end; a non-zero count needs a
    // non-null pointer and the whole span inside the blob.
    void needArray(const std::string& path, uint64_t off, uint64_t count, uint64_t elem) const {
        if (count == 0) { if (off) need(path, off, 0, elem); return; }
        if (!off) fail(path, "null pointer for " + std::to_string(count) + " element(s)");
        need(path, off, count, elem);
    }
    // NUL-terminated string at `off` (0 == none). Unterminated or out of range is a
    // fault. The copy is charged to the string budget, and the terminator search
    // never looks further than the budget left, so repeated references to one long
    // name cannot rescan the blob without paying for it.
    std::string cstr(const std::string& path, uint64_t off) const {
        if (!off) return {};
        if (off >= size()) fail(path, "string offset " + hex(off) + " is outside the blob");
        const uint8_t* s = b.data() + off;
        const size_t room = size() - (size_t)off;
        const uint64_t left = use->stringBytes <= lim->stringBytes ? lim->stringBytes - use->stringBytes : 0;
        const size_t scan = left < room ? (size_t)left + 1 : room;
        const void* end = std::memchr(s, 0, scan);
        if (!end) {
            if (scan < room)
                fail(path, "string at " + hex(off) + " is longer than the " + std::to_string(left) +
                           " byte(s) left of the per-clip name budget of " + std::to_string(lim->stringBytes));
            fail(path, "string at " + hex(off) + " has no terminator");
        }
        const size_t len = static_cast<const uint8_t*>(end) - s;
        use->stringBytes += len;   // len <= left: the scan stopped within budget
        return std::string(reinterpret_cast<const char*>(s), len);
    }
};

// Fill a Curve by dequantizing the curve object at byte offset `obj` (0 == no
// curve: identity). `expectDim` is the component count of the owning slot (4/3/9,
// or a vector track's Dimension). Whatever dimension the format implies or stores
// -- fixed (D3*, D4*, D9*), counted (Constant32f, K32fC32f, DaK*) or explicit
// (Keyframes32f, Identity) -- must equal it: a curve that does not fit its slot is
// a fault, not something to truncate or reinterpret. Keyframes32f alone keeps 0 as
// "the slot's dimension". Each format's object is checked whole, then each data
// span it points at, then the values it will produce are charged to the clip's
// budget, before a single value is decoded.
inline void decodeCurve(const Blob& B, uint64_t obj, int expectDim, Curve& c, const std::string& path) {
    const size_t p = B.p;
    if (obj == 0) { c.fmt = F_Identity; c.dim = expectDim; return; }
    B.need(path, obj, 2, 1);                         // {u8 Format, u8 Degree}
    c.fmt    = B.u8(obj);
    c.degree = B.u8(obj + 1);
    c.dim    = expectDim;
    const std::string data = path + ".data";

    // Object size per format (Granny 2.9 curve_data_* structs, 4-byte packed, p-byte pointers).
    size_t objSize = 0;
    switch (c.fmt) {
    case F_Identity:                       objSize = 4;          break; // hdr, i16 Dimension
    case F_Constant32f:                    objSize = 8 + p;      break; // hdr, pad, i32 CC, ptr
    case F_D3Constant32f:                  objSize = 16;         break; // hdr, pad, f32[3]
    case F_D4Constant32f:                  objSize = 20;         break; // hdr, pad, f32[4]
    case F_K32fC32f:                       objSize = 12 + 2*p;   break; // hdr, pad, KC, ptr, CC, ptr
    case F_Keyframes32f:                   objSize = 8 + p;      break; // hdr, i16 Dim, CC, ptr
    case F_DaK16uC16u: case F_DaK8uC8u:    objSize = 12 + 2*p;   break; // hdr, trunc, SOC, ptr, KCC, ptr
    case F_D3K16uC16u: case F_D3K8uC8u:    objSize = 32 + p;     break; // hdr, trunc, sc[3], of[3], KCC, ptr
    case F_D4nK16uC15u: case F_D4nK8uC7u:  objSize = 12 + p;     break; // hdr, te, f32, KCC, ptr
    case F_D9I1K16uC16u: case F_D9I1K8uC8u:objSize = 16 + p;     break; // hdr, trunc, f32, f32, KCC, ptr
    case F_D9I3K16uC16u: case F_D9I3K8uC8u:objSize = 32 + p;     break;
    case F_D3I1K32fC32f: case F_D3I1K16uC16u: case F_D3I1K8uC8u:
                                           objSize = 32 + p;     break;
    default:
        Blob::fail(path, "unknown curve format " + std::to_string(c.fmt));
    }
    B.need(path, obj, objSize, 1);

    // A format with knots is sampled as a B-spline of its degree.
    auto needDegree = [&]() {
        if (c.degree > kMaxCurveDegree)
            Blob::fail(path, "degree " + std::to_string(c.degree) + " is above " +
                             std::to_string(kMaxCurveDegree));
    };
    auto needDim = [&](int64_t dim, const char* what) {
        if (dim < 1 || dim > kMaxCurveDim)
            Blob::fail(path, std::string(what) + " " + std::to_string(dim) + " is outside 1.." +
                             std::to_string(kMaxCurveDim));
    };
    // The decoded dimension, however the format arrives at it, is the slot's.
    auto needSlot = [&](int64_t dim) {
        if (dim != expectDim)
            Blob::fail(path, "dimension " + std::to_string(dim) + " does not match the slot's " +
                             std::to_string(expectDim));
    };
    // `knots` knots of `perKnot` decoded floats each (knot + controls), charged
    // before the vectors that hold them are sized.
    auto charge = [&](uint64_t knots, uint64_t perKnot) { B.chargeSamples(path, Blob::mul(path, knots, perKnot)); };
    // KnotControl count `kcc` must split exactly into knots + per-knot controls.
    auto knotsOf = [&](uint32_t kcc, uint32_t perKnot) -> uint32_t {
        if (kcc % perKnot)
            Blob::fail(path, "knot/control count " + std::to_string(kcc) + " is not a multiple of " +
                             std::to_string(perKnot));
        return kcc / perKnot;
    };
    auto readKnotsU = [&](uint64_t knotPtr, uint32_t knotCount, int bytes, float knotScale) {
        c.knots.reserve(knotCount);
        for (uint32_t i = 0; i < knotCount; ++i) {
            uint32_t raw = (bytes == 2) ? B.u16(knotPtr + 2*(uint64_t)i) : B.u8(knotPtr + i);
            c.knots.push_back(knotScale * (float)raw);
        }
    };

    switch (c.fmt) {
    case F_Identity:   // {hdr, i16 Dimension}: knots/controls stay empty
        needSlot((int16_t)B.u16(obj + 2));
        break;

    case F_Constant32f: {
        uint32_t cnt = B.u32(obj + 4);
        uint64_t ctrls = B.ptr(obj + 8);
        if (cnt) { needDim(cnt, "control count"); needSlot(cnt); }
        B.needArray(data, ctrls, cnt, 4);
        c.dim = cnt ? (int)cnt : expectDim;
        charge(1, 1 + (uint64_t)cnt);
        c.knots.push_back(0.0f);
        for (uint32_t i = 0; i < cnt; ++i) c.controls.push_back(B.f32(ctrls + 4*(uint64_t)i));
        break;
    }
    case F_D3Constant32f:
        needSlot(3); charge(1, 1 + 3);
        c.dim = 3; c.knots.push_back(0.0f);
        for (int i = 0; i < 3; ++i) c.controls.push_back(B.f32(obj + 4 + 4*i));
        break;
    case F_D4Constant32f:
        needSlot(4); charge(1, 1 + 4);
        c.dim = 4; c.knots.push_back(0.0f);
        for (int i = 0; i < 4; ++i) c.controls.push_back(B.f32(obj + 4 + 4*i));
        break;

    case F_K32fC32f: { // DaK32fC32f: float knots + float controls
        // {i16 Pad@2, i32 KC@4, real32* Knots@8, i32 CC@(8+p), real32* Ctrls@(12+p)}
        uint32_t kc = B.u32(obj + 4);
        uint64_t kp = B.ptr(obj + 8);
        uint32_t cc = B.u32(obj + 8 + p);
        uint64_t cp = B.ptr(obj + 12 + p);
        if (kc == 0 && cc != 0) Blob::fail(path, std::to_string(cc) + " control(s) with no knots");
        if (kc && cc % kc) Blob::fail(path, "control count " + std::to_string(cc) +
                                            " is not a multiple of knot count " + std::to_string(kc));
        if (kc) { needDim(cc / kc, "dimension"); needSlot(cc / kc); needDegree(); }
        B.needArray(path + ".knots", kp, kc, 4);
        B.needArray(path + ".controls", cp, cc, 4);
        c.dim = kc ? (int)(cc / kc) : expectDim;
        B.chargeSamples(path, (uint64_t)kc + cc);
        c.knots.reserve(kc); c.controls.reserve(cc);
        for (uint32_t i = 0; i < kc; ++i) c.knots.push_back(B.f32(kp + 4*(uint64_t)i));
        for (uint32_t i = 0; i < cc; ++i) c.controls.push_back(B.f32(cp + 4*(uint64_t)i));
        break;
    }
    case F_Keyframes32f: { // DaKeyframes32f: {int16 Dimension@2, int32 CC@4, ptr@8}
        int dim = (int16_t)B.u16(obj + 2);
        uint32_t cc = B.u32(obj + 4);
        uint64_t cp = B.ptr(obj + 8);
        if (dim == 0) dim = expectDim;
        needDim(dim, "dimension");
        needSlot(dim);
        if (cc % (uint32_t)dim) Blob::fail(path, "control count " + std::to_string(cc) +
                                                 " is not a multiple of dimension " + std::to_string(dim));
        B.needArray(data, cp, cc, 4);
        c.dim = dim;
        c.keyframed = true;
        charge(cc / (uint32_t)dim, 1 + (uint64_t)dim);   // controls + the knots parse() materializes
        c.controls.reserve(cc);
        for (uint32_t i = 0; i < cc; ++i) c.controls.push_back(B.f32(cp + 4*(uint64_t)i));
        break;
    }

    // ---- generic quantized
    case F_DaK16uC16u:
    case F_DaK8uC8u: {
        // {u16 trunc@2, i32 SOC@4, real32* SO@8, i32 KCC@(8+p), K/C* KC@(12+p)}
        int bytes = (c.fmt == F_DaK16uC16u) ? 2 : 1;
        float knotScale = knotScaleFromTrunc(B.u16(obj + 2));
        uint32_t soc = B.u32(obj + 4);
        uint64_t soPtr = B.ptr(obj + 8);
        uint32_t kcc = B.u32(obj + 8 + p);
        uint64_t kcPtr = B.ptr(obj + 12 + p);
        if (soc % 2) Blob::fail(path, "scale/offset count " + std::to_string(soc) + " is odd");
        int dim = (int)(soc / 2);
        if (soc == 0) {
            if (kcc) Blob::fail(path, std::to_string(kcc) + " knot/control value(s) with no scale/offset table");
            dim = expectDim;
        } else {
            needDim(soc / 2, "dimension");
            needSlot(soc / 2);
        }
        uint32_t knotCount = kcc ? knotsOf(kcc, 1 + (uint32_t)dim) : 0;
        if (knotCount) needDegree();
        B.needArray(path + ".scaleOffset", soPtr, soc, 4);
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = dim;
        charge(knotCount, 1 + (uint64_t)dim);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.reserve((size_t)knotCount * dim);
        for (uint32_t i = 0; i < knotCount; ++i)
            for (int d = 0; d < dim; ++d) {
                float scale  = B.f32(soPtr + 4*(uint64_t)d);
                float offset = B.f32(soPtr + 4*(uint64_t)(dim + d));
                uint64_t k = (uint64_t)i*dim + d;
                uint32_t raw = (bytes == 2) ? B.u16(ctrlBase + 2*k) : B.u8(ctrlBase + k);
                c.controls.push_back(offset + scale * (float)raw);
            }
        break;
    }

    // ---- D3 position quantized: {u16 trunc@2, f32 scales[3]@4, f32 offs[3]@16, i32 KCC@28, ptr@32}
    case F_D3K16uC16u:
    case F_D3K8uC8u: {
        int bytes = (c.fmt == F_D3K16uC16u) ? 2 : 1;
        float knotScale = knotScaleFromTrunc(B.u16(obj + 2));
        float sc[3] = { B.f32(obj+4),  B.f32(obj+8),  B.f32(obj+12) };
        float of[3] = { B.f32(obj+16), B.f32(obj+20), B.f32(obj+24) };
        uint32_t kcc = B.u32(obj + 28);
        uint64_t kcPtr = B.ptr(obj + 32);
        needSlot(3);
        uint32_t knotCount = knotsOf(kcc, 4); // KC + KC*3
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = 3;
        charge(knotCount, 1 + 3);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.reserve((size_t)knotCount * 3);
        for (uint32_t i = 0; i < knotCount; ++i)
            for (int d = 0; d < 3; ++d) {
                uint64_t k = (uint64_t)i*3 + d;
                uint32_t raw = (bytes == 2) ? B.u16(ctrlBase + 2*k) : B.u8(ctrlBase + k);
                c.controls.push_back(of[d] + sc[d] * (float)raw);
            }
        break;
    }

    // ---- D4n reduced quaternion: {u16 tableEntries@2, f32 OneOverKnotScale@4, i32 KCC@8, ptr@12}
    case F_D4nK16uC15u:
    case F_D4nK8uC7u: {
        bool k16 = (c.fmt == F_D4nK16uC15u);
        int bytes = k16 ? 2 : 1;
        uint16_t tableEntries = B.u16(obj + 2);
        float oneOverKnotScale = B.f32(obj + 4);
        float knotScale = (oneOverKnotScale != 0.0f) ? 1.0f / oneOverKnotScale : 0.0f;
        uint32_t kcc = B.u32(obj + 8);
        uint64_t kcPtr = B.ptr(obj + 12);
        needSlot(4);
        uint32_t knotCount = knotsOf(kcc, 4); // KC + KC*3
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = 4;
        charge(knotCount, 1 + 4);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);

        const float* Q = quatScaleOffsetTable();
        float cs[4], co[4];
        uint16_t te = tableEntries;
        float unit = k16 ? (1.0f / (float)((1 << 15) - 1)) : (1.0f / (float)((1 << 7) - 1));
        for (int d = 0; d < 4; ++d) {
            int ti = te & 0xf; te >>= 4;
            cs[d] = Q[ti * 2 + 0] * unit;
            co[d] = Q[ti * 2 + 1];
        }
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.assign((size_t)knotCount * 4, 0.0f);
        for (uint32_t i = 0; i < knotCount; ++i) {
            uint32_t c0, c1, c2;
            const uint64_t k = (uint64_t)i*3;
            if (k16) {
                c0 = B.u16(ctrlBase + 2*(k + 0));
                c1 = B.u16(ctrlBase + 2*(k + 1));
                c2 = B.u16(ctrlBase + 2*(k + 2));
            } else {
                c0 = B.u8(ctrlBase + k + 0);
                c1 = B.u8(ctrlBase + k + 1);
                c2 = B.u8(ctrlBase + k + 2);
            }
            uint32_t signBit = k16 ? 0x8000u : 0x80u;
            int highShift1   = k16 ? 14 : 6;   // for c1 -> bit1 of missing index
            int highShift2   = k16 ? 15 : 7;   // for c2 -> bit0 of missing index
            uint32_t valMask = k16 ? 0x7fffu : 0x7fu;
            bool missingNeg  = (c0 & signBit) != 0;
            int  missingIdx  = (int)(((c1 >> highShift1) & 0x2) | (c2 >> highShift2));
            uint32_t raw[3]  = { c0 & valMask, c1 & valMask, c2 & valMask };

            int dst = missingIdx;
            float summedSq = 0.0f;
            float* out = &c.controls[(size_t)i * 4];
            for (int s = 0; s < 3; ++s) {
                dst = (dst + 1) & 0x3;
                // UnsignedShortToFloat / ByteToFloatTable == identity value cast.
                float v = co[dst] + cs[dst] * (float)raw[s];
                summedSq += v * v;
                out[dst] = v;
            }
            float missing = std::sqrt(std::max(0.0f, 1.0f - summedSq));
            if (missingNeg) missing = -missing;
            out[missingIdx] = missing;
        }
        break;
    }

    // ---- D9I1: 9-dim scaleshear as uniform scale (1 control/knot)
    //      {u16 trunc@2, f32 ControlScale@4, f32 ControlOffset@8, i32 KCC@12, ptr@16}
    case F_D9I1K16uC16u:
    case F_D9I1K8uC8u: {
        int bytes = (c.fmt == F_D9I1K16uC16u) ? 2 : 1;
        float knotScale = knotScaleFromTrunc(B.u16(obj + 2));
        float cscale  = B.f32(obj + 4);
        float coffset = B.f32(obj + 8);
        uint32_t kcc = B.u32(obj + 12);
        uint64_t kcPtr = B.ptr(obj + 16);
        needSlot(9);
        uint32_t knotCount = knotsOf(kcc, 2); // KC + KC
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = 9;
        charge(knotCount, 1 + 9);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.reserve((size_t)knotCount * 9);
        for (uint32_t i = 0; i < knotCount; ++i) {
            uint32_t raw = (bytes == 2) ? B.u16(ctrlBase + 2*(uint64_t)i) : B.u8(ctrlBase + i);
            float s = coffset + cscale * (float)raw;
            float m[9] = { s,0,0, 0,s,0, 0,0,s };
            for (int d = 0; d < 9; ++d) c.controls.push_back(m[d]);
        }
        break;
    }

    // ---- D9I3: 9-dim scaleshear as non-uniform diagonal scale (3 controls/knot)
    //      {u16 trunc@2, f32 scales[3]@4, f32 offs[3]@16, i32 KCC@28, ptr@32}
    case F_D9I3K16uC16u:
    case F_D9I3K8uC8u: {
        int bytes = (c.fmt == F_D9I3K16uC16u) ? 2 : 1;
        float knotScale = knotScaleFromTrunc(B.u16(obj + 2));
        float sc[3] = { B.f32(obj+4),  B.f32(obj+8),  B.f32(obj+12) };
        float of[3] = { B.f32(obj+16), B.f32(obj+20), B.f32(obj+24) };
        uint32_t kcc = B.u32(obj + 28);
        uint64_t kcPtr = B.ptr(obj + 32);
        needSlot(9);
        uint32_t knotCount = knotsOf(kcc, 4); // KC + KC*3
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = 9;
        charge(knotCount, 1 + 9);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.reserve((size_t)knotCount * 9);
        for (uint32_t i = 0; i < knotCount; ++i) {
            const uint64_t k = (uint64_t)i*3;
            float d0, d1, d2;
            if (bytes == 2) {
                d0 = of[0] + sc[0] * (float)B.u16(ctrlBase + 2*(k+0));
                d1 = of[1] + sc[1] * (float)B.u16(ctrlBase + 2*(k+1));
                d2 = of[2] + sc[2] * (float)B.u16(ctrlBase + 2*(k+2));
            } else {
                d0 = of[0] + sc[0] * (float)B.u8(ctrlBase + k+0);
                d1 = of[1] + sc[1] * (float)B.u8(ctrlBase + k+1);
                d2 = of[2] + sc[2] * (float)B.u8(ctrlBase + k+2);
            }
            float m[9] = { d0,0,0, 0,d1,0, 0,0,d2 };
            for (int d = 0; d < 9; ++d) c.controls.push_back(m[d]);
        }
        break;
    }

    // ---- D3I1: 3-dim position on a line (1 control/knot)
    case F_D3I1K32fC32f: {
        // {int16 pad@2, f32 scales[3]@4, f32 offs[3]@16, i32 KCC@28, f32* KC@32}
        float sc[3] = { B.f32(obj+4),  B.f32(obj+8),  B.f32(obj+12) };
        float of[3] = { B.f32(obj+16), B.f32(obj+20), B.f32(obj+24) };
        uint32_t kcc = B.u32(obj + 28);
        uint64_t kcPtr = B.ptr(obj + 32);
        needSlot(3);
        uint32_t knotCount = knotsOf(kcc, 2);
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, 4);
        c.dim = 3;
        charge(knotCount, 1 + 3);
        c.knots.reserve(knotCount);
        for (uint32_t i = 0; i < knotCount; ++i) c.knots.push_back(B.f32(kcPtr + 4*(uint64_t)i));
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * 4;
        c.controls.reserve((size_t)knotCount * 3);
        for (uint32_t i = 0; i < knotCount; ++i) {
            float v = B.f32(ctrlBase + 4*(uint64_t)i);
            for (int d = 0; d < 3; ++d) c.controls.push_back(of[d] + sc[d] * v);
        }
        break;
    }
    case F_D3I1K16uC16u:
    case F_D3I1K8uC8u: {
        int bytes = (c.fmt == F_D3I1K16uC16u) ? 2 : 1;
        float knotScale = knotScaleFromTrunc(B.u16(obj + 2));
        float sc[3] = { B.f32(obj+4),  B.f32(obj+8),  B.f32(obj+12) };
        float of[3] = { B.f32(obj+16), B.f32(obj+20), B.f32(obj+24) };
        uint32_t kcc = B.u32(obj + 28);
        uint64_t kcPtr = B.ptr(obj + 32);
        needSlot(3);
        uint32_t knotCount = knotsOf(kcc, 2); // KC + KC
        if (knotCount) needDegree();
        B.needArray(data, kcPtr, kcc, (uint64_t)bytes);
        c.dim = 3;
        charge(knotCount, 1 + 3);
        readKnotsU(kcPtr, knotCount, bytes, knotScale);
        uint64_t ctrlBase = kcPtr + (uint64_t)knotCount * bytes;
        c.controls.reserve((size_t)knotCount * 3);
        for (uint32_t i = 0; i < knotCount; ++i) {
            uint32_t raw = (bytes == 2) ? B.u16(ctrlBase + 2*(uint64_t)i) : B.u8(ctrlBase + i);
            for (int d = 0; d < 3; ++d) c.controls.push_back(of[d] + sc[d] * (float)raw);
        }
        break;
    }
    }
}

// EnsureQuaternionContinuity over a contiguous window of `count` quats (granny_math.cpp).
inline void ensureQuatContinuity(float* q, int count) {
    float last[4] = {0,0,0,0};
    for (int i = 0; i < count; ++i) {
        float* v = q + i*4;
        if (last[0]*v[0] + last[1]*v[1] + last[2]*v[2] + last[3]*v[3] < 0.0f)
            for (int k = 0; k < 4; ++k) v[k] = -v[k];
        for (int k = 0; k < 4; ++k) last[k] = v[k];
    }
}

// (t - a) / (b - a) as Granny computes it, except across a zero-width span
// (b == a), which only repeated knots at the end of a curve produce once sample()
// has held pre-roll at the first knot: there t is at or past every window knot,
// so the ratio is 1 ("the span is done") instead of 0/0. Every non-zero
// denominator divides exactly as before, so valid curves sample bit-identically.
inline float ratio(float num, float den) { return den != 0.0f ? num / den : 1.0f; }

// B-spline basis coefficients (granny_bspline_inlines.h). `ci` receives d+1 values
// ci[0..d], where ci[e] weights control point at knot offset (e-d). `ti` points at
// the "current" knot so ti[-d .. d-1] are valid.
inline void coefficients(int d, const float* ti, float t, float* ci) {
    switch (d) {
    case 0: ci[0] = 1.0f; break;
    case 1: {
        float c = ratio(t - ti[-1], ti[0] - ti[-1]);
        ci[0] = 1.0f - c; ci[1] = c;
        break;
    }
    case 2: {
        float ti_2=ti[-2], ti_1=ti[-1], ti0=ti[0], ti1=ti[1];
        float L0   = ratio(t - ti_1, ti0  - ti_1);
        float L1_1 = ratio(t - ti_2, ti0  - ti_2);
        float L1_2 = ratio(t - ti_1, ti1  - ti_1);
        float c2 = (L1_1 + L0) - L0*L1_1;
        float c0 = L0*L1_2;
        float c1 = c2 - c0;
        c2 = 1.0f - c2;
        ci[0] = c2; ci[1] = c1; ci[2] = c0;
        break;
    }
    case 3: {
        float ti_3=ti[-3], ti_2=ti[-2], ti_1=ti[-1], ti0=ti[0], ti1=ti[1], ti2=ti[2];
        float L0  =ratio(t-ti_1, ti0 -ti_1);
        float L1_1=ratio(t-ti_2, ti0 -ti_2);
        float L1_2=ratio(t-ti_1, ti1 -ti_1);
        float L2_1=ratio(t-ti_3, ti0 -ti_3);
        float L2_2=ratio(t-ti_2, ti1 -ti_2);
        float L2_3=ratio(t-ti_1, ti2 -ti_1);
        float mL0=1-L0, mL1_1=1-L1_1, mL1_2=1-L1_2, mL2_1=1-L2_1, mL2_2=1-L2_2, mL2_3=1-L2_3;
        float mL0mL1_1=mL0*mL1_1, mL0L1_1=mL0*L1_1, L0mL1_2=L0*mL1_2, L0L1_2=L0*L1_2;
        ci[0]=mL0mL1_1*mL2_1;
        ci[1]=mL0mL1_1*L2_1 + mL0L1_1*mL2_2 + L0mL1_2*mL2_2;
        ci[2]=mL0L1_1*L2_2 + L0mL1_2*L2_2 + L0L1_2*mL2_3;
        ci[3]=L0L1_2*L2_3;
        break;
    }
    default: {
        // Higher order not used by GW2; fall back to holding the current control.
        for (int e = 0; e <= d; ++e) ci[e] = 0.0f;
        ci[d] = 1.0f;
        break;
    }
    }
}
} // namespace detail

// `ptrSize` is the serialized blob's pointer width: 4 for 32-bit packfiles,
// 8 for 64-bit ones (GW2's `pfv & 4` flag; gw2model exposes it as `ptr_`). The
// embedded granny_animation is 4-byte packed with ptrSize-byte pointers, so
// every struct offset past a pointer scales with it. Passing the wrong width
// makes Duration read the Name pointer's high dword (== 0 -> "0.0s") and the
// TransformTracks stride wrong (== no tracks bound) -- the exact 64-bit failure.
// Any other width is Malformed ("input"), as is a null buffer with a non-zero
// length; no bytes at all (n == 0) is Absent.
//
// Fault paths in Anim::error name the structure that broke the rules, in the
// order the parser walks them: input, header, name, trackGroups, tg<g>,
// tg<g>.vectorTracks, tg<g>.vt<i>.name, tg<g>.vt<i>.curve[.data|.scaleOffset|
// .knots|.controls], tg<g>.transformTracks, tg<g>.tt<i>.name,
// tg<g>.tt<i>.{ori,pos,sca}[...]; "decode" for an allocation that failed.
//
// `lim` bounds the work one clip may cause (see Limits); Anim::usage reports
// what it charged.
namespace detail {
// A decoded curve's knots are finite and nondecreasing. Repeated knots are legal
// (half the archive's clips have them) and the sampler handles them; a knot that
// goes back in time, or is not a number, is not a curve.
inline void checkKnots(const Curve& c, const std::string& path) {
    for (size_t i = 0; i < c.knots.size(); ++i) {
        const float k = c.knots[i];
        if (!std::isfinite(k))
            Blob::fail(path, "knot " + std::to_string(i) + " is not finite");
        if (i && k < c.knots[i - 1])
            Blob::fail(path, "knot " + std::to_string(i) + " (" + std::to_string(k) + ") is below knot " +
                             std::to_string(i - 1) + " (" + std::to_string(c.knots[i - 1]) + ")");
    }
}
} // namespace detail

inline Anim parse(const uint8_t* b, size_t n, int ptrSize = 4, const Limits& lim = Limits{}) {
    using namespace detail;
    Anim a;
    if (n == 0) return a;                        // Status::Absent
    auto reject = [&](const std::string& what) {
        a.status = Status::Malformed;
        a.error = "input: " + what;
        return a;
    };
    if (!b) return reject("null buffer with " + std::to_string(n) + " byte(s)");
    if (ptrSize != 4 && ptrSize != 8) return reject("unsupported pointer width " + std::to_string(ptrSize));
    Blob B{core::Bytes(b, n), (size_t)ptrSize, &lim, &a.usage};
    const size_t p = B.p;

    try {
        // granny_animation: Name@0, Duration@p, TimeStep@p+4, Oversampling@p+8,
        // TrackGroupCount@p+12, TrackGroups@p+16.
        B.need("header", 0, 2*p + 16, 1);
        a.name        = B.cstr("name", B.ptr(0));
        a.duration    = B.f32(p);
        a.timeStep    = B.f32(p + 4);
        a.oversampling= B.f32(p + 8);
        uint32_t tgc  = B.u32(p + 12);
        uint64_t tgs  = B.ptr(p + 16);
        if (!std::isfinite(a.duration) || a.duration < 0.0f || a.duration > kMaxClipDuration)
            Blob::fail("header", "duration " + std::to_string(a.duration) + " is not within 0.." +
                                 std::to_string(kMaxClipDuration) + " seconds");
        B.needArray("trackGroups", tgs, tgc, p);
        if (tgc == 0) { a.status = Status::Empty; return a; }
        B.chargeWork("trackGroups", tgc);        // one visit per group, paid up front

        // Collect transform tracks from every track group (GW2 puts the merged
        // skeletal tracks in group 0 "(merged)"; other groups hold vector tracks).
        // track_group: Name@0, VectorTrackCount@p, VectorTracks@p+4,
        //              TransformTrackCount@2p+4, TransformTracks@2p+8.
        // transform_track (stride 7p+4): Name@0, Flags@p, then 3 curve2{Type,Object},
        //   so Ori.Object@2p+4, Pos.Object@4p+4, Sca.Object@6p+4.
        const size_t STRIDE = 7*p + 4;
        // vector_track (stride 3p+8): Name@0, TrackKey@p, Dimension@p+4,
        //   ValueCurve curve2{Type, Object}, so Object@2p+8.
        const size_t VSTRIDE = 3*p + 8;

        // DaKeyframes32f stores dense per-frame samples with NO knots (granny_curve.cpp:
        // FIND_KNOT_COUNT = ControlCount/Dimension). Granny plays it back as a degree-0
        // curve whose knots are implicit and uniform at i*TimeStep. Materialize those
        // knots so the unified sampler maps sample-time (seconds) -> frame correctly.
        // Without this the keyframe path treated `t` (seconds) as a frame index, so any
        // clip using this format sampled the wrong frame ("aneh"). All the quantized
        // formats GW2 normally uses already carry real knots and are unaffected.
        // (decodeCurve charged these knots with the controls.)
        const float ts = (a.timeStep > 0.0f) ? a.timeStep : 1.0f;
        auto materializeKeyframed = [&](Curve& c) {
            if (!c.keyframed) return;
            size_t frames = c.dim > 0 ? c.controls.size() / (size_t)c.dim : 0;
            c.knots.clear();
            c.knots.reserve(frames);
            for (size_t i = 0; i < frames; ++i) c.knots.push_back((float)i * ts);
            c.degree    = 0;      // Granny keyframes are degree 0 (piecewise-constant).
            c.keyframed = false;  // now a normal degree-0 spline; sampled by time.
        };
        // One curve slot: decode, materialize, then check the knots it ended up with.
        auto slot = [&](uint64_t obj, int expectDim, Curve& c, const std::string& path) {
            decodeCurve(B, obj, expectDim, c, path);
            materializeKeyframed(c);
            checkKnots(c, path);
        };

        for (uint32_t g = 0; g < tgc; ++g) {
            const std::string gp = "tg" + std::to_string(g);
            uint64_t tg = B.ptr(tgs + p*(uint64_t)g);  // TrackGroups[g] (p-byte pointer)
            if (!tg) Blob::fail(gp, "null track group pointer");
            // Group 0 is read through InitialPlacement/AccumulationFlags/LoopTranslation
            // (..., TransformLODErrorCount@2p+12, TransformLODErrors@2p+16, TextTrackCount@3p+16,
            // TextTracks@3p+20, InitialPlacement@4p+20 {Flags, Position[3], Orientation[4],
            // ScaleShear[9]}, AccumulationFlags@4p+88, LoopTranslation[3]@4p+92); the others
            // only through TransformTracks.
            B.need(gp, tg, g == 0 ? 4*p + 104 : 3*p + 8, 1);

            uint32_t vtc = B.u32(tg + p);
            uint64_t vt  = B.ptr(tg + p + 4);
            B.needArray(gp + ".vectorTracks", vt, vtc, VSTRIDE);
            B.chargeTracks(gp + ".vectorTracks", vtc);
            B.chargeWork(gp + ".vectorTracks", vtc);       // one curve slot each
            a.vectorTracks.reserve(a.vectorTracks.size() + vtc);
            for (uint32_t i = 0; i < vtc; ++i) {
                const std::string vp = gp + ".vt" + std::to_string(i);
                uint64_t t = vt + (uint64_t)i * VSTRIDE;
                VectorTrack v;
                v.name = B.cstr(vp + ".name", B.ptr(t));
                v.group = g; v.index = i;
                v.key = B.u32(t + p);
                uint32_t dim = B.u32(t + p + 4);
                if (dim < 1 || dim > (uint32_t)kMaxCurveDim)
                    Blob::fail(vp, "dimension " + std::to_string((int32_t)dim) + " is outside 1.." +
                                   std::to_string(kMaxCurveDim));
                slot(B.ptr(t + 2*p + 8), (int)dim, v.curve, vp + ".curve");
                v.curve.vector = true;
                a.vectorTracks.push_back(std::move(v));
            }
            if (g == 0) {
                const uint64_t ip = tg + 4*p + 20;
                a.placementFlags = B.u32(ip);
                for (int k = 0; k < 3; ++k) a.placementPos[k] = B.f32(ip + 4 + 4*k);
                for (int k = 0; k < 4; ++k) a.placementQuat[k] = B.f32(ip + 16 + 4*k);
                a.accumulationFlags = B.u32(ip + 68);
                for (int k = 0; k < 3; ++k) a.loopTranslation[k] = B.f32(ip + 72 + 4*k);
            }
            uint32_t ttc = B.u32(tg + 2*p + 4);
            uint64_t tt  = B.ptr(tg + 2*p + 8);
            B.needArray(gp + ".transformTracks", tt, ttc, STRIDE);
            B.chargeTracks(gp + ".transformTracks", ttc);
            B.chargeWork(gp + ".transformTracks", Blob::mul(gp, ttc, 3));   // three curve slots each
            a.tracks.reserve(a.tracks.size() + ttc);
            for (uint32_t i = 0; i < ttc; ++i) {
                const std::string tp = gp + ".tt" + std::to_string(i);
                uint64_t t = tt + (uint64_t)i * STRIDE;
                Track tr;
                tr.name = B.cstr(tp + ".name", B.ptr(t));
                slot(B.ptr(t + 2*p + 4), 4, tr.ori, tp + ".ori"); // OrientationCurve.Object
                slot(B.ptr(t + 4*p + 4), 3, tr.pos, tp + ".pos"); // PositionCurve.Object
                slot(B.ptr(t + 6*p + 4), 9, tr.sca, tp + ".sca"); // ScaleShearCurve.Object
                a.tracks.push_back(std::move(tr));
            }
        }
    } catch (const Fault& f) {
        a.status = Status::Malformed;
        a.error = f.what;
    } catch (const std::bad_alloc&) {
        a.status = Status::Malformed;
        a.error = "decode: memory allocation failed";
    } catch (const std::length_error&) {
        a.status = Status::Malformed;
        a.error = "decode: allocation size out of range";
    }
    if (a.status == Status::Malformed) {
        std::vector<Track>().swap(a.tracks);        // release, not just clear
        std::vector<VectorTrack>().swap(a.vectorTracks);
        return a;
    }
    a.status = Status::Ok;
    a.valid = true;
    return a;
}

// Sample a curve at time t into out[expectDim]. Caller pre-fills identity defaults
// (pos 0,0,0 / quat 0,0,0,1 / scaleshear identity); F_Identity leaves them untouched.
// Faithful Granny 2.9 evaluation: degree-d B-spline over the dequantized knots, with
// boundary-knot replication (no cross-clip looping) and quaternion continuity+normalize.
// A curve parse() would not produce (degree above 3, dimension outside 1..16, fewer
// controls than knots x dimension), or a non-finite t, also leaves `out` untouched
// instead of reading past its storage.
//
// Edges (R19 M2): before the first knot, a degree-0 curve holds its first control
// and a degree>=1 curve holds its value at the first knot (the replicated window
// there is all one knot, which used to divide 0 by 0). Repeated knots are legal;
// with nondecreasing knots the only zero-width spans left are repeated last knots
// at or past the end, which ratio() resolves to the last span's end.
inline void sample(const Curve& c, float t, float* out, int expectDim) {
    using namespace detail;
    if (c.fmt == F_Identity || (c.knots.empty() && c.controls.empty())) return;
    if (!std::isfinite(t)) return;
    int dim = c.dim ? c.dim : expectDim;
    if (dim < 1 || dim > kMaxCurveDim) return;
    const size_t wdim = (size_t)dim; // stride of stored controls
    int odim = std::min(dim, expectDim);

    // Note: DaKeyframes32f is converted to a degree-0 spline (uniform knots at
    // i*TimeStep) in parse(), so it flows through the paths below like any curve.
    if (c.knots.size() <= 1) { // constant
        for (int i = 0; i < odim && (size_t)i < c.controls.size(); ++i) out[i] = c.controls[i];
        return;
    }

    // spline
    const int d = c.degree;
    const size_t KC = c.knots.size();
    if (d > kMaxCurveDegree || c.controls.size() / wdim < KC) return;
    // CurveFindKnot: first knot strictly greater than t (unclamped == 0..KC). This is
    // the segment end; t lies in [knots[ub-1], knots[ub]).
    size_t ub = (size_t)(std::upper_bound(c.knots.begin(), c.knots.end(), t) - c.knots.begin());

    if (d <= 0) { // degree 0: piecewise-constant, hold the control at the SEGMENT START
        // (controls[ub-1]); this matches the t->knots[ub-1] endpoint of the degree>=1
        // path. Using ki here held controls[ub] instead -> the whole curve read one
        // keyframe ahead (frame 0 already showed frame 1's value).
        size_t idx = ub ? ub - 1 : 0; if (idx >= KC) idx = KC - 1;
        for (int i = 0; i < odim; ++i) out[i] = c.controls[idx*wdim + i];
        return;
    }

    if (ub == 0) { // pre-roll: hold the value at the first knot
        t = c.knots[0];
        ub = (size_t)(std::upper_bound(c.knots.begin(), c.knots.end(), t) - c.knots.begin());
    }
    const size_t ki = ub < KC ? ub : KC - 1;   // clamped copy used by the window

    // Build the local knot/control window with boundary replication (Prev/Next NULL).
    // Window knot j is knots[ki - d + j], clamped into 0..KC-1 before it is formed.
    const int W = 2 * d;                 // window knot count
    float ti[2 * kMaxCurveDegree];
    float pi[2 * kMaxCurveDegree * kMaxCurveDim];
    for (int j = 0; j < W; ++j) {
        size_t idx;
        if ((size_t)d > ki + (size_t)j) idx = 0;                 // before the first knot
        else { idx = ki + (size_t)j - (size_t)d; if (idx >= KC) idx = KC - 1; }
        ti[j] = c.knots[idx];
        for (size_t k = 0; k < wdim; ++k) pi[j*wdim + k] = c.controls[idx*wdim + k];
    }
    const bool quat = wdim == 4 && !c.vector;
    if (quat) ensureQuatContinuity(pi, W); // quaternion continuity over window

    const float* tip = ti + d;
    const float* pip = pi + d*wdim;
    float ci[kMaxCurveDegree + 1];
    coefficients(d, tip, t, ci);         // ci[0..d], ci[e] weights knot offset (e-d)
    float res[kMaxCurveDim];
    for (size_t k = 0; k < wdim; ++k) {
        float acc = 0.0f;
        for (int e = 0; e <= d; ++e) acc += ci[e] * pip[(ptrdiff_t)(e - d)*(ptrdiff_t)wdim + (ptrdiff_t)k];
        res[k] = acc;
    }
    if (quat) { // normalize quaternion
        float len = std::sqrt(res[0]*res[0]+res[1]*res[1]+res[2]*res[2]+res[3]*res[3]);
        if (len > 1e-12f) { float inv = 1.0f/len; for (int k=0;k<4;++k) res[k]*=inv; }
    }
    for (int i = 0; i < odim; ++i) out[i] = res[i];
}

} // namespace castlemist::granny
#endif // GRANNY_ANIM_HPP
