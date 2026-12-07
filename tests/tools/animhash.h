/// @file
/// @brief The pure half of cm_granny_animhash (tests/tools/granny_animhash.cpp):
///        argument and ID-list checking, row-range iteration and the per-clip
///        hashes. Kept apart from the archive walk so a data-free test covers it.
///
/// This is development tooling (decision N5: no product logic in gw2dat_cli).
/// It compares two decoder builds on real data: equal hashes, equal output.

#pragma once

#include "castlemist/native/granny_anim.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <istream>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::animhash {

/// A strict unsigned decimal: digits only (no sign, space, prefix or suffix) and
/// no overflow. std::stoull accepts "-1", " 7" and "7x"; this does not.
inline bool parseU64(std::string_view s, uint64_t& out) {
    if (s.empty()) return false;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        const uint64_t d = static_cast<uint64_t>(c - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    out = v;
    return true;
}

/// An ID list: MFT indices separated by whitespace, each a strict decimal. A
/// token that is not one, or a list with no IDs at all, is an error naming the
/// line -- never a shorter or empty scan that looks like a successful one.
inline bool readIds(std::istream& in, std::vector<uint64_t>& ids, std::string& err) {
    std::string line;
    size_t lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            if (i >= line.size()) break;
            size_t j = i;
            while (j < line.size() && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') ++j;
            uint64_t v = 0;
            if (!parseU64(std::string_view(line).substr(i, j - i), v)) {
                err = "line " + std::to_string(lineNo) + ": \"" + line.substr(i, std::min<size_t>(j - i, 40)) +
                      "\" is not an MFT index";
                return false;
            }
            ids.push_back(v);
            i = j;
        }
    }
    if (in.bad()) { err = "read error"; return false; }
    if (ids.empty()) { err = "the list holds no MFT index"; return false; }
    return true;
}

/// --offset/--count/--step over the archive's rows.
struct Range {
    uint64_t offset = 0, count = 20000, step = 1;
};

inline bool checkRange(const Range& r, std::string& err) {
    if (r.step == 0) { err = "--step must be at least 1"; return false; }
    return true;
}

/// Calls f(row) for offset, offset + step, ... below min(rows, offset + count).
/// The end is found by subtraction and the stride never steps past it, so no
/// sum can wrap; rows are produced one at a time, not listed.
template <class F>
void forEachRow(const Range& r, uint64_t rows, F&& f) {
    if (r.step == 0 || r.offset >= rows || r.count == 0) return;
    const uint64_t span = std::min<uint64_t>(r.count, rows - r.offset);
    for (uint64_t k = 0;;) {
        f(r.offset + k);
        if (span - k <= r.step) break;
        k += r.step;
    }
}

/// FNV-1a 64 over the fields' bytes.
struct Fnv {
    uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    }
    void u(uint64_t v) { bytes(&v, 8); }
    void f(float v) { uint32_t x; std::memcpy(&x, &v, 4); bytes(&x, 4); }
    void s(const std::string& v) { u(v.size()); bytes(v.data(), v.size()); }
};

/// The hashes of one decoded clip.
///   legacy   the original `gw2dat_cli animhash` value (header, placement, every
///            curve's fields bit for bit, sample() at -0.1, 0, .13d, .5d, .77d, d,
///            d+0.1; vector curves above 9 wide hashed but not sampled), so runs
///            compare with JSONL written before the harness moved;
///   decoded  the same fields without any sample;
///   inRange  the samples at 0..d only;
///   edge     the samples at -0.1 and d+0.1 only (pre-roll and past the end);
///   wide     vector curves 10..16 wide, sampled at all seven times (the path
///            the legacy hash skips), 0 curves -> the FNV basis.
/// Splitting them shows where two builds differ: a change confined to `edge`
/// cannot move any sample a clip is played at.
struct ClipHashes {
    uint64_t legacy = 0, decoded = 0, inRange = 0, edge = 0, wide = 0;
    uint64_t nonFiniteInRange = 0, nonFiniteEdge = 0, wideCurves = 0;
};

inline ClipHashes hashClip(const castlemist::granny::Anim& an) {
    namespace gr = castlemist::granny;
    ClipHashes r;
    Fnv L, D, I, E, W;
    L.u(an.valid); D.u(an.valid);
    if (an.valid) {
        auto header = [&](Fnv& h) {
            h.s(an.name); h.f(an.duration); h.f(an.timeStep); h.f(an.oversampling);
            h.u(an.placementFlags); h.u(an.accumulationFlags);
            for (float v : an.placementPos) h.f(v);
            for (float v : an.placementQuat) h.f(v);
            for (float v : an.loopTranslation) h.f(v);
        };
        header(L); header(D);
        const float dur = an.duration;
        const float ts[7] = {-0.1f, 0.0f, dur * 0.13f, dur * 0.5f, dur * 0.77f, dur, dur + 0.1f};
        auto fields = [](Fnv& h, const gr::Curve& c) {
            h.u((uint64_t)(int64_t)c.fmt); h.u((uint64_t)(int64_t)c.degree); h.u((uint64_t)(int64_t)c.dim);
            h.u(c.keyframed); h.u(c.vector);
            h.u(c.knots.size()); for (float v : c.knots) h.f(v);
            h.u(c.controls.size()); for (float v : c.controls) h.f(v);
        };
        auto one = [&](const gr::Curve& c, int expectDim, float t, Fnv* a, Fnv* b, uint64_t* nonFinite) {
            float out[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            if (expectDim == 4) out[3] = 1.0f;
            if (expectDim == 9) out[0] = out[4] = out[8] = 1.0f;
            gr::sample(c, t, out, expectDim);
            for (int k = 0; k < expectDim; ++k) {
                if (a) a->f(out[k]);
                if (b) b->f(out[k]);
                if (nonFinite && !std::isfinite(out[k])) ++*nonFinite;
            }
        };
        auto curve = [&](const gr::Curve& c, int expectDim, bool sampleIt) {
            fields(L, c); fields(D, c);
            if (!sampleIt) return;
            for (int i = 0; i < 7; ++i) {
                const bool edge = (i == 0 || i == 6);
                one(c, expectDim, ts[i], &L, edge ? &E : &I, edge ? &r.nonFiniteEdge : &r.nonFiniteInRange);
            }
        };
        L.u(an.tracks.size()); D.u(an.tracks.size());
        for (const auto& tr : an.tracks) {
            L.s(tr.name); D.s(tr.name);
            curve(tr.ori, 4, true);
            curve(tr.pos, 3, true);
            curve(tr.sca, 9, true);
        }
        L.u(an.vectorTracks.size()); D.u(an.vectorTracks.size());
        for (const auto& v : an.vectorTracks) {
            L.s(v.name); L.u(v.group); L.u(v.index); L.u(v.key);
            D.s(v.name); D.u(v.group); D.u(v.index); D.u(v.key);
            // Up to 9 wide: sampled into the legacy hash, as it always was. 10..16:
            // the legacy hash only hashes the fields; `wide` samples them.
            const bool narrow = v.curve.dim >= 1 && v.curve.dim <= 9;
            curve(v.curve, narrow ? v.curve.dim : 0, narrow);
            if (v.curve.dim >= 10 && v.curve.dim <= gr::kMaxCurveDim) {
                ++r.wideCurves;
                for (float t : ts) one(v.curve, v.curve.dim, t, &W, nullptr, nullptr);
            }
        }
    }
    r.legacy = L.h; r.decoded = D.h; r.inRange = I.h; r.edge = E.h; r.wide = W.h;
    return r;
}

} // namespace castlemist::animhash
