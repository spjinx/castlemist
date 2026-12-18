/// @file
/// @brief AMAT effect-selection primitives: token decoding and quality ranking.
///
/// These are the rules the engine itself uses to decide which shader in an AMAT
/// draws a material (`sub_140BFAD20` / `sub_140BFBFD0`, BgfxShader.cpp). They are
/// pure functions over values that are documented and reproducible, so unlike the
/// end-to-end model tests they need no Gw2.dat and never skip.

#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"

using castlemist::model::amatQualityRank;
using castlemist::model::amatRemapEffectToken;
using castlemist::model::decodeToken23;
using castlemist::model::kAmatDefaultEffectToken;

// GW2 packs short lowercase names into a token32 base-23 (no j/q/z) with a
// 0x30000000 bias -- `Token::Decode`, sub_140E3B360. These three are read
// straight out of AMAT 19896's techniques[].quality, so they pin the decoder to
// real archive data rather than to a re-derivation of the same arithmetic.
CM_TEST(amat, decodes_real_quality_tokens_to_their_names) {
    CHECK(decodeToken23(805394902u) == "high");
    CHECK(decodeToken23(881522146u) == "medium");
    CHECK(decodeToken23(805317257u) == "low");
}

// The top tier is the one case where the decoded name is NOT the word. `a` is
// base-23 digit 0, and the decode loop runs while `v != 0`, so a trailing `a`
// contributes nothing to the token and cannot come back out: the ultra
// technique's token decodes to "ultr". This is a property of the engine's own
// Token::Decode, not of our port -- which is exactly why
// `BgfxShader_BuildPasses` switches on the first character alone. Pinning it
// here so nobody "fixes the typo" back to a full-word compare.
CM_TEST(amat, ultra_quality_token_decodes_without_its_trailing_a) {
    CHECK(decodeToken23(805510811u) == "ultr");
    CHECK(decodeToken23(805510811u) != "ultra");
}

// techniques[] are quality LEVELS, not passes. A viewer has no graphics-settings
// slider, so selection takes the best tier the AMAT offers -- which only works if
// the ranking is strictly ordered.
CM_TEST(amat, ranks_quality_tiers_in_order) {
    const int low = amatQualityRank(805317257u);
    const int medium = amatQualityRank(881522146u);
    const int high = amatQualityRank(805394902u);
    const int ultra = amatQualityRank(805510811u);

    CHECK(low < medium);
    CHECK(medium < high);
    CHECK(high < ultra);

    // The regression this pins: ranking by full-word compare left `ultra` at 0,
    // below `low`. The tier filter keeps only best-rank candidates, so every
    // 4-technique AMAT silently drew its `high` shader and the quality cap of 4
    // was unreachable -- 18 of 63 materials measured, 0 of them selecting 4.
    CHECK_EQ(ultra, 4);

    // An unrecognised token must stay usable but never outrank a real tier,
    // otherwise one odd AMAT would drag selection down to its worst shader.
    CHECK(amatQualityRank(0u) < low);
}

// A token the pass does not carry walks a hardcoded remap chain and then lands on
// the default. Every chain has to terminate: `extractAmat` bounds the walk, but a
// remap that returned its own input would still burn the whole budget.
CM_TEST(amat, effect_token_remap_chain_terminates_at_the_default) {
    CHECK_EQ(kAmatDefaultEffectToken, 183330ull);

    // An arbitrary token is not in the chain -> straight to the default.
    CHECK_EQ(amatRemapEffectToken(0x0B58860Full), kAmatDefaultEffectToken);

    // The three known chain entries each hop somewhere else first, and that hop
    // must itself resolve to the default rather than loop.
    for (uint64_t start : {0x1481311ECull, 0x1779028991ECull, 0x2C26C0B64F711ECull}) {
        const uint64_t next = amatRemapEffectToken(start);
        CHECK(next != start);
        CHECK(next != kAmatDefaultEffectToken);          // it really is a hop
        CHECK_EQ(amatRemapEffectToken(next), kAmatDefaultEffectToken);
    }

    // The default maps to itself, which is what stops the walk.
    CHECK_EQ(amatRemapEffectToken(kAmatDefaultEffectToken), kAmatDefaultEffectToken);
}

// The engine's alphabet has `v` where `q` would sit ("...p v r s t u w x y"), so
// encoding sends both letters to the same digit and a decode can only ever give
// `v` back. A shader uniform spelled with `q` and the MODL constant that feeds it
// are therefore the SAME token even though their names differ. Real pair, from
// AMAT 543769 ps 58 (Holographic Dawn's glow): the uniform is `stafreq`, the
// MODL constant token 0xB628D31D decodes to `stafrev`. Matching on raw names left
// that constant unbound.
CM_TEST(amat, a_q_in_a_uniform_name_matches_the_v_its_token_decodes_to) {
    using castlemist::model::canonicalTokenName23;
    CHECK(decodeToken23(0xB628D31Du) == "stafrev");
    CHECK(canonicalTokenName23("stafreq") == decodeToken23(0xB628D31Du));
    CHECK(canonicalTokenName23("stbfreq") == decodeToken23(0xB628D52Eu));
    // Names already in the alphabet come through unchanged, case folded.
    CHECK(canonicalTokenName23("envcp") == "envcp");
    CHECK(canonicalTokenName23("GloOver") == "gloover");
}

// `a` is digit 0, and the last letter is the most significant digit, so a
// trailing `a` adds nothing to the token: `hsmnta` and `hsmnt` pack to the same
// number, and a decode can only give back `hsmnt`. Real tokens, from MODL 3376226
// (Aurene's Prismatic Warclaw, material 8): `hsmnta` (dye channel 1, red row) is
// 0x304F2EEF, exactly 23^5 below `hsmntb` (0x30B164E6), and `layera` is
// 0x30453DAC. Matching on raw names left both unbound, so the shader read zero
// for the first dye row and for the prism layer's colour.
CM_TEST(amat, a_trailing_a_in_a_uniform_name_matches_its_token) {
    using castlemist::model::canonicalTokenName23;
    CHECK(decodeToken23(0x304F2EEFu) == "hsmnt");
    CHECK(0x30B164E6u - 0x304F2EEFu == 6436343u);   // 23^5: one letter, a -> b
    CHECK(canonicalTokenName23("hsmnta") == decodeToken23(0x304F2EEFu));
    CHECK(canonicalTokenName23("layera") == decodeToken23(0x30453DACu));
    // Only the TRAILING run drops: an inner `a` is a real digit.
    CHECK(canonicalTokenName23("ascale") == "ascale");
    CHECK(canonicalTokenName23("hsmntb") == decodeToken23(0x30B164E6u));
}
