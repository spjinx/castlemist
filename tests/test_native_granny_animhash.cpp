/// @file
/// @brief cm_granny_animhash's pure half (tests/tools/animhash.h), data-free (R19 M5):
///        strict numbers, ID lists that fail loudly, row ranges that cannot wrap,
///        and the hash split (the wide-vector path is hashed apart from the
///        baseline-compatible value).

#include "test_framework.h"

#include "tools/animhash.h"

#include "granny_blob_builder.h"

#include <sstream>

namespace ah = castlemist::animhash;
using namespace granny_test;

CM_TEST(granny_animhash, numbers_are_plain_decimals) {
    uint64_t v = 7;
    CHECK(ah::parseU64("0", v) && v == 0);
    CHECK(ah::parseU64("20000", v) && v == 20000);
    CHECK(ah::parseU64("18446744073709551615", v) && v == UINT64_MAX);
    for (const char* bad : {"", "-1", "+1", " 1", "1 ", "1x", "0x10", "18446744073709551616", "99999999999999999999"}) {
        v = 7;
        CHECK_FALSE(ah::parseU64(bad, v));
        CHECK_EQ(v, uint64_t{7});
    }
}

CM_TEST(granny_animhash, id_lists_fail_loudly) {
    std::vector<uint64_t> ids;
    std::string err;
    std::istringstream good("65 3559\r\n4500\n\n  7\t8\n");
    CHECK(ah::readIds(good, ids, err));
    CHECK(ids == (std::vector<uint64_t>{65, 3559, 4500, 7, 8}));
    // A malformed token stops the read and names its line (`in >> v` used to stop
    // there silently and scan the IDs before it).
    ids.clear();
    std::istringstream bad("65\n3559\n-4500\n12\n");
    CHECK_FALSE(ah::readIds(bad, ids, err));
    CHECK(err.find("line 3") != std::string::npos);
    ids.clear();
    std::istringstream junk("65 66x\n");
    CHECK_FALSE(ah::readIds(junk, ids, err));
    // An empty list is not an empty scan.
    ids.clear();
    std::istringstream empty("\n \n");
    CHECK_FALSE(ah::readIds(empty, ids, err));
    CHECK(err.find("no MFT index") != std::string::npos);
}

CM_TEST(granny_animhash, row_ranges_cannot_wrap) {
    auto rows = [](const ah::Range& r, uint64_t n) {
        std::vector<uint64_t> v;
        ah::forEachRow(r, n, [&](uint64_t i) { v.push_back(i); });
        return v;
    };
    std::string err;
    CHECK_FALSE(ah::checkRange(ah::Range{0, 10, 0}, err));          // --step 0 used to loop forever
    CHECK(err.find("--step") != std::string::npos);
    CHECK(rows(ah::Range{0, 10, 0}, 100).empty());                   // and is inert even if called
    CHECK(rows(ah::Range{2, 5, 2}, 100) == (std::vector<uint64_t>{2, 4, 6}));
    CHECK(rows(ah::Range{98, 5, 1}, 100) == (std::vector<uint64_t>{98, 99}));
    CHECK(rows(ah::Range{100, 5, 1}, 100).empty());
    // offset + count and the stride would wrap in 64 bits; the range stays in the table.
    CHECK(rows(ah::Range{97, UINT64_MAX, 1}, 100) == (std::vector<uint64_t>{97, 98, 99}));
    CHECK(rows(ah::Range{UINT64_MAX - 1, UINT64_MAX, 1}, UINT64_MAX) == (std::vector<uint64_t>{UINT64_MAX - 1}));
    CHECK(rows(ah::Range{5, UINT64_MAX, UINT64_MAX}, 100) == (std::vector<uint64_t>{5}));
    CHECK(rows(ah::Range{0, 100, 99}, 100) == (std::vector<uint64_t>{0, 99}));
}

CM_TEST(granny_animhash, wide_vectors_hash_apart_from_the_legacy_value) {
    namespace gr = castlemist::granny;
    AnimSpec s; s.groups.resize(1);
    VecSpec v; v.name = "w"; v.dim = 12;
    v.curve.fmt = gr::F_K32fC32f; v.curve.degree = 1; v.curve.knotsF = {0, 1};
    for (int i = 0; i < 24; ++i) v.curve.f.push_back((float)i);
    s.groups[0].vecs = {v};
    const std::vector<uint8_t> b = build(4, s);
    gr::Anim a = gr::parse(b.data(), b.size(), 4);
    CHECK(a.valid);
    const ah::ClipHashes h = ah::hashClip(a);
    CHECK_EQ(h.wideCurves, uint64_t{1});
    CHECK(h.wide != ah::Fnv{}.h);
    // The wide curve's samples land in `wide` and nowhere else: changing its last
    // lane moves `wide`, while `inRange` (transform tracks and narrow vectors only,
    // none here) stays the empty hash.
    a.vectorTracks[0].curve.controls[23] = 99.0f;
    const ah::ClipHashes h2 = ah::hashClip(a);
    CHECK(h2.wide != h.wide);
    CHECK(h2.inRange == h.inRange);     // no transform tracks or narrow vectors: nothing sampled there
    // A 9-wide curve is sampled into the legacy and in-range hashes, not `wide`.
    s.groups[0].vecs[0].dim = 9;
    s.groups[0].vecs[0].curve.f.resize(18);
    const std::vector<uint8_t> b9 = build(4, s);
    const ah::ClipHashes h9 = ah::hashClip(gr::parse(b9.data(), b9.size(), 4));
    CHECK_EQ(h9.wideCurves, uint64_t{0});
    CHECK_EQ(h9.wide, ah::Fnv{}.h);
    CHECK(h9.inRange != ah::Fnv{}.h);
}
