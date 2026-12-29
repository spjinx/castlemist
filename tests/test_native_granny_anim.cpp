/// @file
/// @brief The Granny animation decoder against synthetic blobs (decision N7).
///
/// Every blob here is built by the test, for both pointer widths (4 = 32-bit
/// packfile, 8 = 64-bit). Nothing is copied from game data. The builder lays the
/// structures out in the order the parser walks them and records each block's
/// byte range under the same path the parser uses in Anim::error, so a blob cut
/// short at byte L must fail on exactly the block that holds byte L.
///
/// What is pinned:
///   - a clip using all 19 curve formats decodes to the expected values, and the
///     32-bit and 64-bit layouts of the same clip decode identically;
///   - every truncation is Malformed and names the field it cut;
///   - oversized counts, out-of-range offsets, bad dimensions/degrees/formats and
///     null pointers with non-zero counts are Malformed, with no tracks kept;
///   - shared (overlapping) spans and zero-length spans decode deterministically,
///     and one zero-length rule holds everywhere, the header included;
///   - an animation with no track groups is Empty and one whose curves are all
///     identity is Ok -- neither is an error;
///   - the per-clip budgets (Limits) stop a blob that references one group, track
///     array, curve or name over and over, at the exact limit, while legitimate
///     sharing decodes;
///   - a curve must fit its slot (dimension), its knots must be finite and
///     nondecreasing, and the duration finite and bounded; repeated knots,
///     pre-roll and a repeated last knot sample to finite values;
///   - unsupported pointer widths and null buffers are Malformed, not guessed at;
///   - sample() never reads past a curve that parse() would not have produced;
///   - decodeClips() keeps playable clips in source order and names the
///     malformed one by token and bank.
///
/// Real-data equivalence (every clip that decoded before decodes bit-identically)
/// is measured with cm_granny_animhash (tests/tools/granny_animhash.cpp), not here.

#include "test_framework.h"

#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/granny_clips.hpp"

#include "granny_blob_builder.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using castlemist::granny::Anim;
using castlemist::granny::Curve;
using castlemist::granny::Status;
namespace gr = castlemist::granny;
using namespace granny_test;

namespace {

Anim parseBlob(const std::vector<uint8_t>& v, size_t p, size_t n = SIZE_MAX) {
    return gr::parse(v.data(), std::min(n, v.size()), (int)p);
}

bool sameCurve(const Curve& a, const Curve& b) {
    return a.fmt == b.fmt && a.degree == b.degree && a.dim == b.dim && a.vector == b.vector &&
           a.keyframed == b.keyframed && a.knots == b.knots && a.controls == b.controls;
}
bool sameAnim(const Anim& a, const Anim& b) {
    if (a.status != b.status || a.valid != b.valid || a.error != b.error || a.name != b.name) return false;
    if (a.duration != b.duration || a.timeStep != b.timeStep) return false;
    if (a.tracks.size() != b.tracks.size() || a.vectorTracks.size() != b.vectorTracks.size()) return false;
    for (size_t i = 0; i < a.tracks.size(); ++i) {
        if (a.tracks[i].name != b.tracks[i].name) return false;
        if (!sameCurve(a.tracks[i].ori, b.tracks[i].ori) || !sameCurve(a.tracks[i].pos, b.tracks[i].pos) ||
            !sameCurve(a.tracks[i].sca, b.tracks[i].sca)) return false;
    }
    for (size_t i = 0; i < a.vectorTracks.size(); ++i) {
        const auto& x = a.vectorTracks[i]; const auto& y = b.vectorTracks[i];
        if (x.name != y.name || x.group != y.group || x.index != y.index || x.key != y.key ||
            !sameCurve(x.curve, y.curve)) return false;
    }
    return true;
}

bool contains(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

// Malformed and nothing partial left behind.
void checkMalformed(const Anim& a, const std::string& pathPrefix) {
    CHECK(a.status == Status::Malformed);
    CHECK(!a.valid);
    CHECK(a.tracks.empty());
    CHECK(a.vectorTracks.empty());
    CHECK(!a.error.empty());
    if (a.error.rfind(pathPrefix + ":", 0) != 0) {
        std::fprintf(stderr, "    expected fault on \"%s\", got \"%s\"\n", pathPrefix.c_str(), a.error.c_str());
        CHECK(false);
    }
}

const size_t kWidths[2] = {4, 8};

// Rewrite one pointer/count field of a built blob.
void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) { std::memcpy(&v[at], &x, 4); }
void putPtr(std::vector<uint8_t>& v, size_t p, size_t at, uint64_t x) {
    if (p == 8) std::memcpy(&v[at], &x, 8); else put32(v, at, (uint32_t)x);
}
size_t blockStart(const std::vector<Block>& bl, const std::string& path) {
    for (const Block& b : bl) if (b.path == path) return b.start;
    std::fprintf(stderr, "    no block \"%s\"\n", path.c_str());
    return SIZE_MAX;
}

} // namespace

// ---------------------------------------------------------------------------
// Valid data
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, full_clip_decodes_every_format_in_both_widths) {
    for (size_t p : kWidths) {
        const std::vector<uint8_t> blob = build(p, fullSpec());
        const Anim a = parseBlob(blob, p);
        CHECK(a.status == Status::Ok);
        CHECK(a.valid);
        CHECK(a.error.empty());
        CHECK_EQ(a.name, std::string("clip"));
        CHECK_EQ(a.duration, 2.0f);
        CHECK_EQ(a.timeStep, 0.5f);
        CHECK_EQ(a.placementFlags, 7u);
        CHECK_EQ(a.accumulationFlags, 2u);
        CHECK_EQ(a.placementPos[2], 3.0f);
        CHECK_EQ(a.loopTranslation[0], 4.0f);
        CHECK_EQ(a.tracks.size(), size_t{7});
        CHECK_EQ(a.vectorTracks.size(), size_t{3});
        if (a.tracks.size() != 7 || a.vectorTracks.size() != 3) continue;

        // Every format, every curve: knots x dim controls (or a constant / identity).
        int seen[19] = {};
        auto tally = [&](const Curve& c) {
            if (c.fmt >= 0 && c.fmt < 19) ++seen[c.fmt];
            if (c.knots.size() > 1) CHECK_EQ(c.controls.size(), c.knots.size() * (size_t)c.dim);
        };
        for (const auto& t : a.tracks) { tally(t.ori); tally(t.pos); tally(t.sca); }
        for (const auto& v : a.vectorTracks) tally(v.curve);
        for (int f = 0; f < 19; ++f) {
            if (!seen[f]) std::fprintf(stderr, "    format %d not exercised\n", f);
            CHECK(seen[f] > 0);
        }

        // DaK8uC8u vector track (p-shifted fields): knots x2, controls offset + scale*raw.
        const Curve& glow = a.vectorTracks[0].curve;
        CHECK_EQ(a.vectorTracks[0].name, std::string("glow"));
        CHECK_EQ(a.vectorTracks[0].key, 0x11u);
        CHECK_EQ(glow.dim, 2);
        CHECK(glow.vector);
        CHECK(glow.knots == (std::vector<float>{0.0f, 2.0f}));
        CHECK(glow.controls == (std::vector<float>{-1.0f + 0.5f*4, 1.0f + 0.25f*8,
                                                   -1.0f + 0.5f*6, 1.0f + 0.25f*12}));
        // Keyframes32f: uniform knots at i * TimeStep, degree 0.
        const Curve& fade = a.vectorTracks[1].curve;
        CHECK(fade.knots == (std::vector<float>{0.0f, 0.5f}));
        CHECK_EQ(fade.degree, 0);
        CHECK(!fade.keyframed);
        // Group 1's vector track keeps its group and index.
        CHECK_EQ(a.vectorTracks[2].group, 1u);
        CHECK_EQ(a.vectorTracks[2].index, 0u);
        CHECK(a.vectorTracks[2].curve.controls == (std::vector<float>{0.75f}));
        CHECK(a.vectorTrack(1, 0) == &a.vectorTracks[2]);

        // D3K16uC16u position.
        const Curve& rp = a.tracks[0].pos;
        CHECK(rp.knots == (std::vector<float>{0.0f, 2.0f, 4.0f}));
        CHECK_EQ(rp.controls[0], -1.0f + 0.5f * 1000);
        CHECK_EQ(rp.controls[4], 1.0f + 0.25f * 2001);
        CHECK_EQ(rp.controls[8], 0.0f + 2.0f * 3002);
        // D4n: unit quaternions.
        for (const Curve* q : {&a.tracks[0].ori, &a.tracks[1].ori}) {
            CHECK_EQ(q->controls.size(), size_t{8});
            for (size_t k = 0; k + 3 < q->controls.size(); k += 4) {
                float n2 = 0; for (int d = 0; d < 4; ++d) n2 += q->controls[k + d] * q->controls[k + d];
                CHECK(std::fabs(n2 - 1.0f) < 1e-4f);
            }
        }
        // K32fC32f (p-shifted fields) keeps its float knots and 4-wide controls.
        CHECK(a.tracks[2].ori.knots == (std::vector<float>{0.0f, 0.5f, 1.0f}));
        CHECK_EQ(a.tracks[2].ori.dim, 4);
        CHECK_EQ(a.tracks[2].ori.degree, 2);
        // Constants.
        CHECK(a.tracks[2].pos.controls == (std::vector<float>{7, 8, 9}));
        CHECK(a.tracks[3].pos.controls == (std::vector<float>{1.5f, 2.5f, 3.5f}));
        // D9I1K16uC16u: uniform scale on the diagonal.
        CHECK_EQ(a.tracks[3].sca.controls[0], 1.0f);
        CHECK_EQ(a.tracks[3].sca.controls[4], 1.0f);
        CHECK_EQ(a.tracks[3].sca.controls[9 + 8], 2.0f);
        // Identity object and null curve pointer both leave identity.
        CHECK_EQ(a.tracks[4].ori.fmt, (int)gr::F_Identity);
        CHECK_EQ(a.tracks[4].sca.fmt, (int)gr::F_Identity);
        CHECK(a.tracks[4].sca.knots.empty() && a.tracks[4].sca.controls.empty());
        // D3I1K8uC8u: a point on a line.
        CHECK(a.tracks[6].pos.controls == (std::vector<float>{9, 0, 0, 10, 0, 0}));

        // Sampling: degree-1 D3K16 at its middle knot returns that key exactly.
        float out[3] = {0, 0, 0};
        gr::sample(rp, 2.0f, out, 3);
        CHECK_EQ(out[0], -1.0f + 0.5f * 1001);
    }
}

CM_TEST(granny_anim, pointer_widths_decode_identically) {
    const Anim a4 = parseBlob(build(4, fullSpec()), 4);
    const Anim a8 = parseBlob(build(8, fullSpec()), 8);
    CHECK(a4.valid && a8.valid);
    CHECK(sameAnim(a4, a8));
    // Read with the wrong width, neither layout decodes. A 64-bit blob read as 32-bit
    // takes Oversampling's bits (1.0f = 0x3F800000) for the track-group count, which
    // no 4-byte table in the blob can hold; a 32-bit blob read as 64-bit takes the
    // Name pointer's high half from Duration (2.0f), an offset far past the end.
    checkMalformed(parseBlob(build(8, fullSpec()), 4), "trackGroups");
    checkMalformed(parseBlob(build(4, fullSpec()), 8), "name");
}

CM_TEST(granny_anim, empty_animation_is_empty_not_malformed) {
    for (size_t p : kWidths) {
        AnimSpec s; s.groups.clear();
        const std::vector<uint8_t> blob = build(p, s);
        const Anim a = parseBlob(blob, p);
        CHECK(a.status == Status::Empty);
        CHECK(!a.valid);
        CHECK(a.error.empty());
        CHECK_EQ(a.name, std::string("clip"));
        CHECK(a.tracks.empty());
        // The header's track-group pointer follows the one zero-length rule: with a
        // count of 0 it may be null or point anywhere up to one past the end ...
        std::vector<uint8_t> z = blob;
        putPtr(z, p, p + 16, z.size());
        CHECK(parseBlob(z, p).status == Status::Empty);
        putPtr(z, p, p + 16, 4);
        CHECK(parseBlob(z, p).status == Status::Empty);
        // ... but not past it (R19 M3: this used to be Empty).
        putPtr(z, p, p + 16, 0xFFFFFFF0u);
        checkMalformed(parseBlob(z, p), "trackGroups");
        putPtr(z, p, p + 16, z.size() + 1);
        checkMalformed(parseBlob(z, p), "trackGroups");
        if (p == 8) {   // a non-zero high half is past the end, even with a small low half
            putPtr(z, p, p + 16, (uint64_t{1} << 32) | 4u);
            checkMalformed(parseBlob(z, p), "trackGroups");
        }
        // No blob at all is Absent, not Empty or Malformed.
        CHECK(gr::parse(nullptr, 0, (int)p).status == Status::Absent);
        CHECK(gr::parse(blob.data(), 0, (int)p).status == Status::Absent);
    }
}

CM_TEST(granny_anim, group_without_tracks_and_identity_clip_are_ok) {
    for (size_t p : kWidths) {
        AnimSpec s; s.groups.resize(1);           // one group, nothing in it
        Anim a = parseBlob(build(p, s), p);
        CHECK(a.status == Status::Ok);
        CHECK(a.tracks.empty() && a.vectorTracks.empty());

        // Every curve identity: null objects and DaIdentity objects.
        TrackSpec t1; t1.name = "a";                                     // all null
        TrackSpec t2; t2.name = "b";
        t2.ori.fmt = t2.pos.fmt = t2.sca.fmt = gr::F_Identity;
        s.groups[0].tracks = {t1, t2};
        a = parseBlob(build(p, s), p);
        CHECK(a.status == Status::Ok);
        CHECK_EQ(a.tracks.size(), size_t{2});
        for (const auto& t : a.tracks) {
            float q[4] = {0, 0, 0, 1}, x[3] = {0, 0, 0}, m[9] = {1,0,0, 0,1,0, 0,0,1};
            gr::sample(t.ori, 0.3f, q, 4); gr::sample(t.pos, 0.3f, x, 3); gr::sample(t.sca, 0.3f, m, 9);
            CHECK(q[3] == 1.0f && q[0] == 0.0f && x[0] == 0.0f && m[0] == 1.0f && m[1] == 0.0f);
        }
        // Unnamed clip and unnamed tracks.
        s.name.clear();
        s.groups[0].tracks[0].name.clear();
        a = parseBlob(build(p, s), p);
        CHECK(a.status == Status::Ok);
        CHECK(a.name.empty() && a.tracks[0].name.empty());
    }
}

// ---------------------------------------------------------------------------
// Truncation: every prefix of every fixture, and the fault names the block cut
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, truncation_at_every_byte_names_the_field) {
    std::vector<AnimSpec> specs = {fullSpec()};
    {   // and a minimal one: header + name + one group + one track
        AnimSpec s; s.groups.resize(1);
        TrackSpec t; t.name = "solo"; t.pos = q8(gr::F_D3K8uC8u, 1);
        s.groups[0].tracks = {t};
        specs.push_back(s);
    }
    for (size_t p : kWidths) {
        for (const AnimSpec& s : specs) {
            std::vector<Block> blocks;
            const std::vector<uint8_t> blob = build(p, s, &blocks);
            CHECK(parseBlob(blob, p).status == Status::Ok);
            // The builder leaves no unread byte: blocks tile the blob.
            size_t cover = 0;
            for (const Block& b : blocks) { CHECK_EQ(b.start, cover); cover = b.end; }
            CHECK_EQ(cover, blob.size());
            size_t bi = 0;
            for (size_t L = 1; L < blob.size(); ++L) {
                while (blocks[bi].end <= L) ++bi;
                const Anim a = parseBlob(blob, p, L);
                checkMalformed(a, blocks[bi].path);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Oversized counts
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, oversized_counts_are_malformed_without_allocating) {
    for (size_t p : kWidths) {
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, fullSpec(), &bl);
        auto with32 = [&](size_t at, uint32_t v) { std::vector<uint8_t> b = good; put32(b, at, v); return b; };
        const size_t tg0 = blockStart(bl, "tg0");
        const size_t kcc = [&]{ return blockStart(bl, "tg0.tt0.pos") + 28; }();   // D3K16 KCC

        checkMalformed(parseBlob(with32(p + 12, 0xFFFFFFFFu), p), "trackGroups");
        checkMalformed(parseBlob(with32(p + 12, 0x7FFFFFFFu), p), "trackGroups");
        checkMalformed(parseBlob(with32(tg0 + p, 0x7FFFFFFFu), p), "tg0.vectorTracks");
        checkMalformed(parseBlob(with32(tg0 + 2*p + 4, 0x7FFFFFFFu), p), "tg0.transformTracks");
        checkMalformed(parseBlob(with32(tg0 + 2*p + 4, 0xFFFFFFFFu), p), "tg0.transformTracks");
        checkMalformed(parseBlob(with32(kcc, 0xFFFFFFFCu), p), "tg0.tt0.pos.data");
        // One more track than the array holds runs into whatever follows it: the array
        // span check catches it before a single track is read.
        {
            const size_t ttArr = blockStart(bl, "tg0.transformTracks");
            std::vector<uint8_t> b = good;
            put32(b, tg0 + 2*p + 4, (uint32_t)((b.size() - ttArr) / (7*p + 4) + 1));
            checkMalformed(parseBlob(b, p), "tg0.transformTracks");
        }
        // Constant32f with a huge control count.
        checkMalformed(parseBlob(with32(blockStart(bl, "tg0.tt3.pos") + 4, 0x40000000u), p), "tg0.tt3.pos");
        // K32fC32f: knot and control counts.
        const size_t k32 = blockStart(bl, "tg0.tt2.ori");
        checkMalformed(parseBlob(with32(k32 + 4, 0x7FFFFFFFu), p), "tg0.tt2.ori");          // CC % KC
        checkMalformed(parseBlob(with32(k32 + 8 + p, 3 * 0x10000000u), p), "tg0.tt2.ori"); // dim huge
        // Keyframes32f with a huge control count (a multiple of its dimension).
        checkMalformed(parseBlob(with32(blockStart(bl, "tg0.vt1.curve") + 4, 3u * 0x20000000u), p),
                       "tg0.vt1.curve.data");
        // DaK scale/offset count implying 17 dimensions.
        checkMalformed(parseBlob(with32(blockStart(bl, "tg0.vt0.curve") + 4, 34), p), "tg0.vt0.curve");
        // Vector track dimension 0, 17 and -1.
        const size_t vt0 = blockStart(bl, "tg0.vectorTracks");
        checkMalformed(parseBlob(with32(vt0 + p + 4, 0), p), "tg0.vt0");
        checkMalformed(parseBlob(with32(vt0 + p + 4, 17), p), "tg0.vt0");
        checkMalformed(parseBlob(with32(vt0 + p + 4, 0xFFFFFFFFu), p), "tg0.vt0");
        // A knot/control count that does not split into knots + controls.
        checkMalformed(parseBlob(with32(kcc, 11), p), "tg0.tt0.pos");
    }
}

CM_TEST(granny_anim, bad_format_degree_and_dimension_are_malformed) {
    for (size_t p : kWidths) {
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, fullSpec(), &bl);
        auto with8 = [&](size_t at, uint8_t v) { std::vector<uint8_t> b = good; b[at] = v; return b; };
        const size_t pos = blockStart(bl, "tg0.tt0.pos");
        checkMalformed(parseBlob(with8(pos, 19), p), "tg0.tt0.pos");        // unknown format
        checkMalformed(parseBlob(with8(pos, 0xFF), p), "tg0.tt0.pos");
        checkMalformed(parseBlob(with8(pos + 1, 4), p), "tg0.tt0.pos");     // degree 4
        checkMalformed(parseBlob(with8(pos + 1, 0xFF), p), "tg0.tt0.pos");
        // Keyframes32f with a negative or too-large dimension.
        const size_t kf = blockStart(bl, "tg0.vt1.curve");
        std::vector<uint8_t> b = good; b[kf + 2] = 0xFF; b[kf + 3] = 0xFF;   // -1
        checkMalformed(parseBlob(b, p), "tg0.vt1.curve");
        b = good; b[kf + 2] = 17; b[kf + 3] = 0;
        checkMalformed(parseBlob(b, p), "tg0.vt1.curve");
        // Keyframes32f whose control count is not a multiple of its dimension.
        b = good; put32(b, kf + 4, 5);
        checkMalformed(parseBlob(b, p), "tg0.vt1.curve");
        // DaK with an odd scale/offset count, and with knots but no table.
        const size_t dak = blockStart(bl, "tg0.vt0.curve");
        b = good; put32(b, dak + 4, 3);
        checkMalformed(parseBlob(b, p), "tg0.vt0.curve");
        b = good; put32(b, dak + 4, 0);
        checkMalformed(parseBlob(b, p), "tg0.vt0.curve");
        // K32fC32f: controls with no knots.
        const size_t k32 = blockStart(bl, "tg0.tt2.ori");
        b = good; put32(b, k32 + 4, 0);
        checkMalformed(parseBlob(b, p), "tg0.tt2.ori");
    }
}

// ---------------------------------------------------------------------------
// Offsets out of range
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, offsets_out_of_range_are_malformed) {
    for (size_t p : kWidths) {
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, fullSpec(), &bl);
        const uint64_t n = good.size();
        auto withPtr = [&](size_t at, uint64_t v) { std::vector<uint8_t> b = good; putPtr(b, p, at, v); return b; };
        const size_t tg0 = blockStart(bl, "tg0");
        const size_t tgs = blockStart(bl, "trackGroups");
        const size_t vt  = blockStart(bl, "tg0.vectorTracks");
        const size_t tt  = blockStart(bl, "tg0.transformTracks");
        const size_t pos = blockStart(bl, "tg0.tt0.pos");

        for (uint64_t bad : {n, n + 1, uint64_t{0xFFFFFFFFu}}) {
            checkMalformed(parseBlob(withPtr(0, bad), p), "name");
            checkMalformed(parseBlob(withPtr(p + 16, bad), p), "trackGroups");
            checkMalformed(parseBlob(withPtr(tgs, bad), p), "tg0");
            checkMalformed(parseBlob(withPtr(tgs + p, bad), p), "tg1");
            checkMalformed(parseBlob(withPtr(tg0 + p + 4, bad), p), "tg0.vectorTracks");
            checkMalformed(parseBlob(withPtr(tg0 + 2*p + 8, bad), p), "tg0.transformTracks");
            checkMalformed(parseBlob(withPtr(vt, bad), p), "tg0.vt0.name");
            checkMalformed(parseBlob(withPtr(vt + 2*p + 8, bad), p), "tg0.vt0.curve");
            checkMalformed(parseBlob(withPtr(tt, bad), p), "tg0.tt0.name");
            checkMalformed(parseBlob(withPtr(tt + 2*p + 4, bad), p), "tg0.tt0.ori");
            checkMalformed(parseBlob(withPtr(pos + 32, bad), p), "tg0.tt0.pos.data");
        }
        // A curve object that starts inside the blob but ends past it.
        checkMalformed(parseBlob(withPtr(tt + 4*p + 4, n - 1), p), "tg0.tt0.pos");
        checkMalformed(parseBlob(withPtr(tt + 4*p + 4, n - 3), p), "tg0.tt0.pos");
        // Null pointers where a count says there is data.
        checkMalformed(parseBlob(withPtr(p + 16, 0), p), "trackGroups");
        checkMalformed(parseBlob(withPtr(tgs, 0), p), "tg0");
        checkMalformed(parseBlob(withPtr(tg0 + p + 4, 0), p), "tg0.vectorTracks");
        checkMalformed(parseBlob(withPtr(tg0 + 2*p + 8, 0), p), "tg0.transformTracks");
        checkMalformed(parseBlob(withPtr(pos + 32, 0), p), "tg0.tt0.pos.data");
        // A string with no terminator before the end of the blob.
        {
            std::vector<uint8_t> c = good;
            c.push_back('z');                     // the name now points at an unterminated tail
            putPtr(c, p, 0, c.size() - 1);
            checkMalformed(parseBlob(c, p), "name");
        }
    }
    // 64-bit pointers are read whole: a non-zero high dword is far outside the blob,
    // not an offset to take the low half of.
    {
        const size_t p = 8;
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, fullSpec(), &bl);
        std::vector<uint8_t> b = good;
        uint64_t name; std::memcpy(&name, &b[0], 8);
        putPtr(b, p, 0, name | (uint64_t{1} << 32));
        checkMalformed(parseBlob(b, p), "name");
        b = good;
        const size_t pos = blockStart(bl, "tg0.tt0.pos");
        uint64_t data; std::memcpy(&data, &b[pos + 32], 8);
        putPtr(b, p, pos + 32, data | (uint64_t{0x80000000u} << 32));
        checkMalformed(parseBlob(b, p), "tg0.tt0.pos.data");
    }
}

// ---------------------------------------------------------------------------
// Overlapping and zero-length spans
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, overlapping_spans_decode_deterministically) {
    for (size_t p : kWidths) {
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, fullSpec(), &bl);
        const Anim ref = parseBlob(good, p);
        const size_t tt = blockStart(bl, "tg0.transformTracks");
        const size_t stride = 7*p + 4;

        // Two tracks share one curve object (Granny may dedupe identical curves).
        std::vector<uint8_t> b = good;
        uint64_t rootPos = 0; std::memcpy(&rootPos, &b[tt + 4*p + 4], p);
        putPtr(b, p, tt + 6*stride + 4*p + 4, rootPos);      // "last".pos -> "root".pos
        Anim a = parseBlob(b, p);
        CHECK(a.status == Status::Ok);
        if (a.valid) {
            CHECK(sameCurve(a.tracks[6].pos, a.tracks[0].pos));
            CHECK(sameCurve(a.tracks[0].pos, ref.tracks[0].pos));
        }
        CHECK(sameAnim(a, parseBlob(b, p)));

        // Two tracks share one name string.
        b = good;
        uint64_t nm = 0; std::memcpy(&nm, &b[tt], p);
        putPtr(b, p, tt + stride, nm);
        a = parseBlob(b, p);
        CHECK(a.status == Status::Ok);
        if (a.valid) CHECK_EQ(a.tracks[1].name, std::string("root"));

        // A curve's knot/control stream overlaps its own object header. The reads are
        // bounded and deterministic; the header bytes read as 16-bit knots are
        // {format|degree, trunc, low half of scale 0.5f} = {0x010A, 0x3F00, 0} x 2,
        // which goes back in time, so the curve is refused on its knots.
        b = good;
        const size_t pos = blockStart(bl, "tg0.tt0.pos");
        putPtr(b, p, pos + 32, pos);
        a = parseBlob(b, p);
        checkMalformed(a, "tg0.tt0.pos");
        CHECK_EQ(a.error, std::string("tg0.tt0.pos: knot 2 (0.000000) is below knot 1 (32256.000000)"));
        CHECK(sameAnim(a, parseBlob(b, p)));

        // The transform-track array overlaps the vector-track array (one track read
        // over vt0/vt1), and the result is pinned per width. 32-bit: the position
        // object pointer is vt1's Name, so the "curve" is the string "fade" and its
        // format byte 'f' (102) is unknown. 64-bit: the orientation pointer straddles
        // vt0's ValueCurve Type (high half, 0) and Object (low half), an offset
        // 2^32 times too large.
        b = good;
        putPtr(b, p, blockStart(bl, "tg0") + 2*p + 8, blockStart(bl, "tg0.vectorTracks"));
        put32(b, blockStart(bl, "tg0") + 2*p + 4, 1);
        a = parseBlob(b, p);
        if (p == 4) {
            checkMalformed(a, "tg0.tt0.pos");
            CHECK(contains(a.error, "unknown curve format 102"));
        } else {
            checkMalformed(a, "tg0.tt0.ori");
            CHECK(contains(a.error, "runs past the end"));
        }
        CHECK(sameAnim(a, parseBlob(b, p)));
    }
}

CM_TEST(granny_anim, zero_length_spans_are_empty_curves) {
    for (size_t p : kWidths) {
        AnimSpec s; s.groups.resize(1);
        TrackSpec t; t.name = "z";
        t.pos.fmt = gr::F_D3K8uC8u; t.pos.degree = 1;
        t.pos.sc = {1, 1, 1}; t.pos.of = {0, 0, 0};           // no kc8: KCC 0, null pointer
        t.ori.fmt = gr::F_Constant32f;                         // CC 0, null pointer
        t.sca.fmt = gr::F_K32fC32f;                            // KC 0, CC 0
        s.groups[0].tracks = {t};
        std::vector<Block> bl;
        const std::vector<uint8_t> good = build(p, s, &bl);
        Anim a = parseBlob(good, p);
        CHECK(a.status == Status::Ok);
        if (!a.valid) continue;
        const auto& tr = a.tracks[0];
        CHECK(tr.pos.knots.empty() && tr.pos.controls.empty());
        CHECK(tr.sca.knots.empty() && tr.sca.controls.empty());
        CHECK_EQ(tr.ori.knots.size(), size_t{1});
        CHECK(tr.ori.controls.empty());
        float x[3] = {5, 6, 7};
        gr::sample(tr.pos, 0.0f, x, 3);
        float q[4] = {0, 0, 0, 1};
        gr::sample(tr.ori, 0.0f, q, 4);
        CHECK(x[0] == 5 && x[1] == 6 && x[2] == 7 && q[3] == 1);

        // A zero-length span may point anywhere up to one past the end ...
        const size_t pos = blockStart(bl, "tg0.tt0.pos");
        std::vector<uint8_t> b = good;
        putPtr(b, p, pos + 32, b.size());
        CHECK(parseBlob(b, p).status == Status::Ok);
        putPtr(b, p, pos + 32, 4);
        CHECK(parseBlob(b, p).status == Status::Ok);
        // ... but not past it.
        putPtr(b, p, pos + 32, b.size() + 1);
        checkMalformed(parseBlob(b, p), "tg0.tt0.pos.data");
        // Zero-count arrays with null pointers are fine; out-of-range ones are not.
        b = good;
        putPtr(b, p, blockStart(bl, "tg0") + p + 4, b.size() + 8);
        checkMalformed(parseBlob(b, p), "tg0.vectorTracks");
    }
}

// ---------------------------------------------------------------------------
// The sampler holds its ground on curves parse() would refuse
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, sample_rejects_curves_it_cannot_hold) {
    Curve c; c.fmt = gr::F_K32fC32f; c.dim = 3;
    c.knots = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    c.controls.assign(30, 1.0f);
    float out[16]; for (float& v : out) v = -7;

    c.degree = 5;                                   // above 3: would overflow the window
    gr::sample(c, 4.5f, out, 3);
    CHECK_EQ(out[0], -7.0f);
    c.degree = 1; c.controls.resize(12);            // fewer controls than knots x dim
    gr::sample(c, 8.5f, out, 3);
    CHECK_EQ(out[0], -7.0f);
    c.dim = 17; c.controls.assign(170, 1.0f);       // dimension above 16
    gr::sample(c, 4.5f, out, 3);
    CHECK_EQ(out[0], -7.0f);
    c.dim = 3; c.degree = 1; c.controls.assign(30, 1.0f);   // a time that is not a number
    gr::sample(c, std::nanf(""), out, 3);
    CHECK_EQ(out[0], -7.0f);
    gr::sample(c, INFINITY, out, 3);
    CHECK_EQ(out[0], -7.0f);
}

// ---------------------------------------------------------------------------
// 16-wide vector curves, serialized, with a distinct value in every lane (L1)
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, sixteen_lane_vector_curves_keep_every_lane) {
    for (size_t p : kWidths) {
        AnimSpec s; s.groups.resize(1);
        // K32fC32f, degree 1, knots 0 1 2: lane k at knot i is 100*i + k.
        VecSpec lin; lin.name = "lin"; lin.dim = 16;
        lin.curve.fmt = gr::F_K32fC32f; lin.curve.degree = 1;
        lin.curve.knotsF = {0.0f, 1.0f, 2.0f};
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 16; ++k) lin.curve.f.push_back(100.0f * i + k);
        // DaK8uC8u, degree 3, 4 knots: lane k is offset k + scale (k+1) * raw, with
        // raw == 2 for every key, so the B-spline of lane k is the constant 3k + 2.
        VecSpec q; q.name = "q"; q.dim = 16;
        q.curve.fmt = gr::F_DaK8uC8u; q.curve.degree = 3;
        for (int k = 0; k < 16; ++k) q.curve.scaleOffset.push_back((float)(k + 1));
        for (int k = 0; k < 16; ++k) q.curve.scaleOffset.push_back((float)k);
        q.curve.kc8 = {0, 1, 2, 3};
        for (int i = 0; i < 4 * 16; ++i) q.curve.kc8.push_back(2);
        s.groups[0].vecs = {lin, q};
        const Anim a = parseBlob(build(p, s), p);
        CHECK(a.status == Status::Ok);
        if (!a.valid || a.vectorTracks.size() != 2) continue;
        const Curve& L = a.vectorTracks[0].curve;
        CHECK_EQ(L.dim, 16);
        CHECK_EQ(L.controls.size(), size_t{48});
        float out[16];
        for (int k = 0; k < 16; ++k) out[k] = -1.0f;
        gr::sample(L, 1.0f, out, 16);                 // at knot 1 exactly: that key
        for (int k = 0; k < 16; ++k) CHECK_EQ(out[k], 100.0f + k);
        gr::sample(L, 1.5f, out, 16);                 // halfway to knot 2
        for (int k = 0; k < 16; ++k) CHECK_EQ(out[k], 150.0f + k);
        const Curve& Q = a.vectorTracks[1].curve;
        CHECK_EQ(Q.dim, 16);
        CHECK_EQ(Q.degree, 3);
        CHECK_EQ(Q.controls.size(), size_t{64});
        for (int k = 0; k < 16; ++k) CHECK_EQ(Q.controls[16 + k], (float)k + (float)(k + 1) * 2.0f);
        for (int k = 0; k < 16; ++k) out[k] = -1.0f;
        gr::sample(Q, 2.5f, out, 16);
        for (int k = 0; k < 16; ++k) CHECK(std::fabs(out[k] - (3.0f * k + 2.0f)) < 1e-4f);
        // A narrower request still reads the 16-float stride.
        float four[4] = {-1, -1, -1, -1};
        gr::sample(L, 1.0f, four, 4);
        CHECK(four[0] == 100.0f && four[3] == 103.0f);
    }
}

// ---------------------------------------------------------------------------
// Per-clip budgets (R19 H1)
// ---------------------------------------------------------------------------
namespace {

// A blob whose `G`-entry track-group table points every entry at one group, whose
// `T` transform tracks all point their scale-shear at one D9I1K16uC16u curve of `N`
// knots (10 decoded floats per knot) and, when `name` is set, at one shared name.
// Every span is in bounds; only the repetition is large.
std::vector<uint8_t> repeatedRefBlob(size_t p, uint32_t G, uint32_t T, uint32_t N, const std::string& name = "",
                                     bool curve = true) {
    Builder B(p);
    const size_t h = B.open("header", 2*p + 16);
    B.f32(h + p, 1.0f); B.f32(h + p + 4, 1.0f / 30); B.f32(h + p + 8, 1.0f);
    B.u32(h + p + 12, G);
    const size_t tgs = B.open("trackGroups", p * G);
    B.ptr(h + p + 16, tgs);
    const size_t tg = B.open("tg0", 4*p + 104);
    for (uint32_t g = 0; g < G; ++g) B.ptr(tgs + p*g, tg);
    B.u32(tg + 2*p + 4, T);
    const size_t stride = 7*p + 4;
    const size_t tt = B.open("tg0.transformTracks", stride * T);
    B.ptr(tg + 2*p + 8, tt);
    uint64_t nm = name.empty() ? 0 : B.str("name", name);
    uint64_t obj = 0;
    if (curve) {
        CurveSpec c; c.fmt = gr::F_D9I1K16uC16u; c.degree = 1; c.cscale = 1.0f; c.coffset = 0.0f;
        for (uint32_t i = 0; i < N; ++i) c.kc16.push_back((uint16_t)i);         // knots 0..N-1 (x2)
        for (uint32_t i = 0; i < N; ++i) c.kc16.push_back((uint16_t)(i % 7));   // scales
        obj = emitCurve(B, "curve", c, 9);
    }
    for (uint32_t i = 0; i < T; ++i) {
        if (nm) B.ptr(tt + i*stride, nm);
        B.ptr(tt + i*stride + 6*p + 4, obj);
    }
    return B.buf;
}

} // namespace

CM_TEST(granny_anim, repeated_references_hit_the_default_budgets) {
    for (size_t p : kWidths) {
        const gr::Limits L;
        // One 1000-knot curve (10,000 floats) behind 4096 x 64 references: 2.6e9
        // floats from a ~40 KB blob. The decoded-value budget stops it first.
        std::vector<uint8_t> b = repeatedRefBlob(p, 4096, 64, 1000);
        CHECK(b.size() < 64 * 1024);
        Anim a = parseBlob(b, p);
        CHECK(a.status == Status::Malformed);
        CHECK(a.tracks.empty() && a.vectorTracks.empty());
        CHECK(contains(a.error, "decoded-value budget"));
        CHECK(a.usage.samples <= L.samples);
        CHECK(a.usage.samples + 10000 > L.samples);   // stopped at the curve that would pass it
        // The same shape with null curves: nothing to decode, but 4096 x 64 tracks.
        b = repeatedRefBlob(p, 4096, 64, 0, "", false);
        a = parseBlob(b, p);
        CHECK(a.status == Status::Malformed);
        CHECK(contains(a.error, "track budget"));
        CHECK_EQ(a.usage.tracks, L.tracks);
        // One 60,000-byte name behind 20 x 64 tracks: the name budget, which also
        // bounds the terminator scans.
        b = repeatedRefBlob(p, 20, 64, 0, std::string(60000, 'n'), false);
        a = parseBlob(b, p);
        CHECK(a.status == Status::Malformed);
        CHECK(contains(a.error, "name budget"));
        CHECK(a.usage.stringBytes <= L.stringBytes);
    }
}

CM_TEST(granny_anim, legitimate_sharing_decodes_within_budget) {
    for (size_t p : kWidths) {
        // 200 tracks share one 100-knot curve and one name; the group table lists
        // its one group twice. All of it is legal and well inside the budgets.
        const std::vector<uint8_t> b = repeatedRefBlob(p, 2, 200, 100, "bone");
        const Anim a = parseBlob(b, p);
        CHECK(a.status == Status::Ok);
        CHECK_EQ(a.tracks.size(), size_t{400});
        if (a.tracks.size() != 400) continue;
        for (const auto& t : a.tracks) {
            CHECK(sameCurve(t.sca, a.tracks[0].sca));
            CHECK_EQ(t.name, std::string("bone"));
        }
        CHECK_EQ(a.tracks[0].sca.controls.size(), size_t{900});
        CHECK_EQ(a.usage.samples, uint64_t{400 * 100 * 10});
        CHECK_EQ(a.usage.tracks, uint64_t{400});
        CHECK_EQ(a.usage.stringBytes, uint64_t{400 * 4});
        CHECK_EQ(a.usage.work, uint64_t{2 + 400 * 3});
    }
}

CM_TEST(granny_anim, budgets_hold_at_the_exact_limit) {
    for (size_t p : kWidths) {
        const std::vector<uint8_t> blob = build(p, fullSpec());
        const Anim ref = parseBlob(blob, p);
        CHECK(ref.status == Status::Ok);
        const gr::Usage U = ref.usage;
        CHECK(U.tracks == 10 && U.work == 2 + 3 + 7 * 3);
        // clip, glow, fade, root, spine, arm, hand, tip, extra, last, tint
        CHECK(U.samples > 0 && U.stringBytes == 4 + 4 + 4 + 4 + 5 + 3 + 4 + 3 + 5 + 4 + 4);
        const gr::Limits exact{U.tracks, U.samples, U.stringBytes, U.work};
        Anim a = gr::parse(blob.data(), blob.size(), (int)p, exact);
        CHECK(a.status == Status::Ok);
        CHECK(sameAnim(a, ref));
        struct { uint64_t gr::Limits::*field; const char* what; } cases[] = {
            {&gr::Limits::tracks, "track budget"}, {&gr::Limits::samples, "decoded-value budget"},
            {&gr::Limits::stringBytes, "name budget"}, {&gr::Limits::work, "traversal budget"}};
        for (const auto& c : cases) {
            gr::Limits one = exact;
            one.*c.field -= 1;
            a = gr::parse(blob.data(), blob.size(), (int)p, one);
            CHECK(a.status == Status::Malformed);
            CHECK(a.tracks.empty() && a.vectorTracks.empty());
            if (!contains(a.error, c.what)) {
                std::fprintf(stderr, "    expected \"%s\", got \"%s\"\n", c.what, a.error.c_str());
                CHECK(false);
            }
        }
        // A zero budget everywhere still reads an empty clip.
        AnimSpec e; e.groups.clear(); e.name.clear();
        const std::vector<uint8_t> empty = build(p, e);
        CHECK(gr::parse(empty.data(), empty.size(), (int)p, gr::Limits{0, 0, 0, 0}).status == Status::Empty);
    }
}

// ---------------------------------------------------------------------------
// A curve must fit its slot (R19 M1)
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, curve_dimension_must_match_its_slot) {
    for (size_t p : kWidths) {
        auto one = [&](const TrackSpec& t) { AnimSpec s; s.groups.resize(1); s.groups[0].tracks = {t}; return parseBlob(build(p, s), p); };
        auto vec = [&](const VecSpec& v) { AnimSpec s; s.groups.resize(1); s.groups[0].vecs = {v}; return parseBlob(build(p, s), p); };
        TrackSpec t;
        t.pos.fmt = gr::F_D4Constant32f; t.pos.f = {1, 2, 3, 4};         // 4 values in a position
        Anim a = one(t);
        checkMalformed(a, "tg0.tt0.pos");
        CHECK(contains(a.error, "dimension 4 does not match the slot's 3"));
        t = TrackSpec{}; t.ori.fmt = gr::F_D3Constant32f; t.ori.f = {1, 2, 3};
        checkMalformed(one(t), "tg0.tt0.ori");
        t = TrackSpec{}; t.pos.fmt = gr::F_Constant32f; t.pos.f = {1, 2, 3, 4};
        checkMalformed(one(t), "tg0.tt0.pos");
        t = TrackSpec{}; t.sca.fmt = gr::F_K32fC32f; t.sca.knotsF = {0, 1}; t.sca.f = {0,0,0,1, 0,0,0,1};
        checkMalformed(one(t), "tg0.tt0.sca");
        t = TrackSpec{}; t.ori = q8(gr::F_D9I3K8uC8u, 1);                // scale-shear in the orientation
        checkMalformed(one(t), "tg0.tt0.ori");
        t = TrackSpec{}; t.pos.fmt = gr::F_Keyframes32f; t.pos.dim = 4; t.pos.f = {1, 2, 3, 4};
        checkMalformed(one(t), "tg0.tt0.pos");
        // Identity objects store a dimension too: it is the slot's, with no sentinel.
        t = TrackSpec{}; t.ori.fmt = gr::F_Identity; t.ori.dim = 3;
        a = one(t);
        checkMalformed(a, "tg0.tt0.ori");
        CHECK(contains(a.error, "dimension 3 does not match the slot's 4"));
        t = TrackSpec{}; t.sca.fmt = gr::F_Identity; t.sca.dim = -1;
        checkMalformed(one(t), "tg0.tt0.sca");
        t = TrackSpec{}; t.ori.fmt = t.pos.fmt = t.sca.fmt = gr::F_Identity;   // 4, 3, 9 (the builder's default)
        CHECK(one(t).status == Status::Ok);
        CHECK(one(TrackSpec{}).status == Status::Ok);                          // null objects: identity
        // Keyframes32f keeps 0 as "the slot's dimension".
        t = TrackSpec{}; t.pos.fmt = gr::F_Keyframes32f; t.pos.dim = 0; t.pos.f = {1, 2, 3};
        a = one(t);
        CHECK(a.status == Status::Ok);
        if (a.valid) CHECK_EQ(a.tracks[0].pos.dim, 3);

        // Vector tracks: the curve's dimension is the track's declared Dimension.
        VecSpec v; v.dim = 2;
        v.curve.fmt = gr::F_K32fC32f; v.curve.knotsF = {0, 1}; v.curve.f = {1,2,3, 4,5,6};   // 3 wide
        a = vec(v);
        checkMalformed(a, "tg0.vt0.curve");
        CHECK(contains(a.error, "dimension 3 does not match the slot's 2"));
        v.curve = CurveSpec{}; v.curve.fmt = gr::F_Constant32f; v.curve.f = {1, 2, 3};
        checkMalformed(vec(v), "tg0.vt0.curve");
        v.curve = CurveSpec{}; v.curve.fmt = gr::F_DaK8uC8u; v.curve.degree = 1;
        v.curve.scaleOffset = {1, 1, 1, 0, 0, 0}; v.curve.kc8 = {0, 1, 5, 5, 5, 6, 6, 6};  // 3 wide
        checkMalformed(vec(v), "tg0.vt0.curve");
        v.curve = CurveSpec{}; v.curve.fmt = gr::F_Identity; v.curve.dim = 4;
        checkMalformed(vec(v), "tg0.vt0.curve");
        v.curve.dim = 0;                                                       // the builder writes 2
        CHECK(vec(v).status == Status::Ok);
        v.curve = CurveSpec{}; v.curve.fmt = gr::F_K32fC32f; v.curve.knotsF = {0, 1}; v.curve.f = {1, 2, 3, 4};
        CHECK(vec(v).status == Status::Ok);
    }
}

// ---------------------------------------------------------------------------
// Knots, durations and the sampler's edges (R19 M2)
// ---------------------------------------------------------------------------
namespace {
Curve linear(std::vector<float> knots, int degree, int dim = 1) {
    Curve c; c.fmt = gr::F_K32fC32f; c.degree = degree; c.dim = dim; c.vector = true;
    c.knots = std::move(knots);
    for (size_t i = 0; i < c.knots.size() * (size_t)dim; ++i) c.controls.push_back(10.0f + (float)i);
    return c;
}
float at(const Curve& c, float t) { float v = -999.0f; gr::sample(c, t, &v, 1); return v; }
bool same(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
} // namespace

CM_TEST(granny_anim, knots_must_be_finite_and_nondecreasing) {
    for (size_t p : kWidths) {
        auto one = [&](const VecSpec& v, float timeStep = 0.5f) {
            AnimSpec s; s.timeStep = timeStep; s.groups.resize(1); s.groups[0].vecs = {v}; return parseBlob(build(p, s), p);
        };
        VecSpec v; v.dim = 1;
        v.curve.fmt = gr::F_K32fC32f; v.curve.degree = 1;
        v.curve.knotsF = {0, 2, 1}; v.curve.f = {1, 2, 3};
        Anim a = one(v);
        checkMalformed(a, "tg0.vt0.curve");
        CHECK(contains(a.error, "knot 2 (1.000000) is below knot 1 (2.000000)"));
        v.curve.knotsF = {0, std::nanf(""), 1};
        a = one(v);
        checkMalformed(a, "tg0.vt0.curve");
        CHECK(contains(a.error, "knot 1 is not finite"));
        v.curve.knotsF = {0, 1, INFINITY};
        checkMalformed(one(v), "tg0.vt0.curve");
        // Repeated knots are legal, including all of them.
        for (std::vector<float> k : {std::vector<float>{0, 1, 1}, std::vector<float>{0, 0, 0}, std::vector<float>{1, 1, 2}}) {
            v.curve.knotsF = k;
            CHECK(one(v).status == Status::Ok);
        }
        // A quantized knot scale of infinity: knot 0 is inf * 0 = NaN.
        TrackSpec t; t.pos = q8(gr::F_D3K8uC8u, 1); t.pos.trunc = 0x0001;   // 1 / (a denormal)
        AnimSpec s; s.groups.resize(1); s.groups[0].tracks = {t};
        a = parseBlob(build(p, s), p);
        checkMalformed(a, "tg0.tt0.pos");
        CHECK(contains(a.error, "not finite"));
        // Keyframes32f materialize their knots from TimeStep: an infinite one is caught
        // after materialization (0 x inf = NaN).
        VecSpec k; k.dim = 1; k.curve.fmt = gr::F_Keyframes32f; k.curve.dim = 1; k.curve.f = {1, 2, 3};
        CHECK(one(k).status == Status::Ok);
        a = one(k, INFINITY);
        checkMalformed(a, "tg0.vt0.curve");
        CHECK(contains(a.error, "knot 0 is not finite"));
        // A huge finite TimeStep overflows the third knot (2 x 3e38) to infinity.
        a = one(k, 3e38f);
        checkMalformed(a, "tg0.vt0.curve");
        CHECK(contains(a.error, "knot 2 is not finite"));
    }
}

CM_TEST(granny_anim, duration_must_be_finite_and_bounded) {
    for (size_t p : kWidths) {
        for (float d : {std::nanf(""), INFINITY, -INFINITY, -1.0f, gr::kMaxClipDuration * 1.001f, 1e30f}) {
            AnimSpec s = fullSpec(); s.duration = d;
            Anim a = parseBlob(build(p, s), p);
            checkMalformed(a, "header");
            CHECK(contains(a.error, "duration"));
            AnimSpec e; e.groups.clear(); e.duration = d;   // an empty clip's header is checked too
            checkMalformed(parseBlob(build(p, e), p), "header");
        }
        for (float d : {0.0f, 2.0f, gr::kMaxClipDuration}) {
            AnimSpec s = fullSpec(); s.duration = d;
            CHECK(parseBlob(build(p, s), p).status == Status::Ok);
        }
    }
}

CM_TEST(granny_anim, sampler_edges_are_finite) {
    for (int d = 1; d <= 3; ++d) {
        // Pre-roll holds the value at the first knot -- bit for bit what t == knots[0]
        // gives -- instead of the old 0/0.
        const Curve c = linear({0, 1, 2, 3, 4}, d);
        CHECK(std::isfinite(at(c, -0.1f)));
        CHECK(same(at(c, -0.1f), at(c, 0.0f)));
        CHECK(same(at(c, -100.0f), at(c, 0.0f)));
        // A curve whose knots start late: everything before them is that start.
        const Curve late = linear({5, 6, 7, 8}, d);
        CHECK(same(at(late, 0.0f), at(late, 5.0f)));
        // Repeated knots anywhere, and a repeated last knot at and past the end.
        for (std::vector<float> k : {std::vector<float>{0, 1, 1, 2, 3}, std::vector<float>{0, 0, 1, 2, 3},
                                     std::vector<float>{0, 1, 2, 3, 3}, std::vector<float>{0, 1, 2, 2, 2},
                                     std::vector<float>{2, 2, 2, 2, 2}, std::vector<float>{0, 0}}) {
            const Curve r = linear(k, d);
            for (float t = -1.0f; t <= 4.0f; t += 0.125f) {
                const float v = at(r, t);
                if (!std::isfinite(v)) {
                    std::fprintf(stderr, "    degree %d, t %.3f: %f\n", d, t, v);
                    CHECK(false);
                }
            }
            // At and past a repeated last knot: the last control.
            if (k.size() > 1 && k[k.size() - 1] == k[k.size() - 2]) {
                CHECK_EQ(at(r, k.back()), r.controls.back());
                CHECK_EQ(at(r, k.back() + 1.0f), r.controls.back());
            }
        }
    }
    // Degree 0 before the first knot holds the first control, as it always did.
    const Curve z = linear({0, 0, 1}, 0);
    CHECK_EQ(at(z, -1.0f), z.controls[0]);
    CHECK_EQ(at(z, 0.0f), z.controls[1]);       // upper_bound: past the repeated knot
    // Inside the knots nothing changed: degree 1 between distinct knots is exact.
    const Curve l = linear({0, 2}, 1);
    CHECK_EQ(at(l, 0.5f), 10.0f + 0.25f);
    CHECK_EQ(at(l, 2.0f), 11.0f);
}

// ---------------------------------------------------------------------------
// Inputs the entry point refuses (R19 M3)
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, unsupported_width_and_null_buffer_are_malformed) {
    const std::vector<uint8_t> blob = build(4, fullSpec());
    for (int w : {0, 1, 2, 3, 5, 16, -4, 64}) {
        Anim a = gr::parse(blob.data(), blob.size(), w);
        checkMalformed(a, "input");
        CHECK(contains(a.error, "unsupported pointer width"));
    }
    for (size_t n : {size_t{1}, blob.size()}) {
        Anim a = gr::parse(nullptr, n, 4);
        checkMalformed(a, "input");
        CHECK(contains(a.error, "null buffer"));
    }
    // n == 0 is Absent whatever the pointer or the width.
    CHECK(gr::parse(nullptr, 0, 4).status == Status::Absent);
    CHECK(gr::parse(blob.data(), 0, 3).status == Status::Absent);
}

// ---------------------------------------------------------------------------
// decodeClips: the production decode the model preview and Game 1:1 share (M4)
// ---------------------------------------------------------------------------
CM_TEST(granny_anim, decode_clips_keeps_order_and_names_the_bad_clip) {
    using castlemist::model::AnimClip;
    std::vector<AnimClip> clips(5);
    clips[0].token = 0x1111; clips[0].bankFileId = 0;  clips[0].ptrSize = 8; clips[0].rawGranny = build(8, fullSpec());
    clips[1].token = 0x2222; clips[1].bankFileId = 77; clips[1].ptrSize = 4; clips[1].rawGranny = build(4, fullSpec());
    clips[1].rawGranny.resize(clips[1].rawGranny.size() - 3);                     // cut short: malformed
    AnimSpec e; e.groups.clear();
    clips[2].token = 0x3333; clips[2].ptrSize = 4; clips[2].rawGranny = build(4, e);   // empty
    AnimSpec named = fullSpec(); named.name = "second";
    clips[3].token = 0x4444; clips[3].bankFileId = 5; clips[3].ptrSize = 4; clips[3].rawGranny = build(4, named);
    clips[4].token = 0x5555;                                                       // absent (no blob)
    const gr::DecodedClips d = gr::decodeClips(clips);
    CHECK_EQ(d.playable.size(), size_t{2});
    CHECK(d.source == (std::vector<size_t>{0, 3}));
    if (d.playable.size() == 2) {
        // The 64-bit clip decoded at its own width (read as 32-bit it is Malformed).
        CHECK_EQ(d.playable[0].name, std::string("clip"));
        CHECK_EQ(d.playable[0].duration, 2.0f);
        CHECK_EQ(d.playable[0].tracks.size(), size_t{7});
        CHECK_EQ(d.playable[1].name, std::string("second"));
    }
    CHECK_EQ(d.faults.size(), size_t{1});
    if (d.faults.size() == 1) {
        const gr::ClipFault& f = d.faults[0];
        CHECK_EQ(f.source, size_t{1});
        CHECK_EQ(f.token, uint64_t{0x2222});
        CHECK_EQ(f.bankFileId, 77u);
        CHECK_EQ(f.name, std::string("clip"));
        CHECK(!f.message.empty());
        CHECK_EQ(gr::describe(f), "clip 0x0000000000002222 (bank 77): " + f.message);
    }
    // Decoded on several threads (here: out of order): the same lists.
    const gr::DecodedClips p = gr::decodeClips(clips, [](size_t n, const std::function<void(size_t)>& fn) {
        for (size_t i = n; i-- > 0;) fn(i);
    });
    CHECK(p.source == d.source);
    CHECK_EQ(p.playable.size(), d.playable.size());
    for (size_t i = 0; i < p.playable.size() && i < d.playable.size(); ++i) {
        CHECK_EQ(p.playable[i].name, d.playable[i].name);
        CHECK_EQ(p.playable[i].tracks.size(), d.playable[i].tracks.size());
    }
    CHECK_EQ(p.faults.size(), size_t{1});
    if (p.faults.size() == 1 && d.faults.size() == 1) CHECK_EQ(gr::describe(p.faults[0]), gr::describe(d.faults[0]));
    // decodeClip is the width-forwarding adapter itself.
    CHECK(gr::decodeClip(clips[0]).valid);
    AnimClip narrowed = clips[0]; narrowed.ptrSize = 4;
    CHECK(gr::decodeClip(narrowed).status == Status::Malformed);
}
