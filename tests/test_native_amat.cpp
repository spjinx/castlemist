/// @file
/// @brief AMAT effect-selection primitives: token decoding and quality ranking.
///
/// These are the rules the engine itself uses to decide which shader in an AMAT
/// draws a material (`sub_140BFAD20` / `sub_140BFBFD0`, BgfxShader.cpp). They are
/// pure functions over values that are documented and reproducible, so unlike the
/// end-to-end model tests they need no Gw2.dat and never skip.

#include "test_framework.h"

#include "castlemist/native/gw2model_types.hpp"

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

// The decode alphabet lacks exactly j, q and z, so a name with one of them can
// never come back out of a token: whatever the encoder sends them to, the decode
// gives back another letter. Check that first, from the alphabet itself.
CM_TEST(amat, the_decode_alphabet_lacks_exactly_j_q_and_z) {
    // Every token32 decodes to at most 8 letters (23^7 < 2^32 < 23^8). Decoding
    // each single digit d, i.e. token 0x30000000 + d, spells the alphabet.
    std::string alphabet;
    for (uint32_t d = 1; d < 23; ++d) alphabet += decodeToken23(0x30000000u + d);
    CHECK(alphabet == "bcdefghiklmnopvrstuwxy");  // `a` is digit 0: it never decodes alone
    for (char ch = 'a'; ch <= 'z'; ++ch) {
        const bool missing = ch != 'a' && alphabet.find(ch) == std::string::npos;
        CHECK_EQ(missing, ch == 'j' || ch == 'q' || ch == 'z');
    }
}

// Which letter j and z land on is read off the AMATs: each shader's own
// `constants[]` tokens sit in the order of its DXBC uniforms. AMAT 69856 ps 64
// lists token 2350094666 where its uniform is `prjfall`, and AMAT 728777 ps 12
// token 833957328 where its uniform is `zotile`. The MODL constants that feed
// them carry the same tokens (MODL 196088 slot 0, MODL 3560854 slot 0). So j
// takes k's digit and z takes x's, as q takes v's; matching on the raw name left
// these unbound (5,012 constants on 2,818 models, census of 2026-12-15).
CM_TEST(amat, a_j_or_z_in_a_uniform_name_matches_the_k_or_x_its_token_decodes_to) {
    using castlemist::model::canonicalTokenName23;
    CHECK(decodeToken23(2350094666u) == "prkfall");
    CHECK(decodeToken23(833957328u) == "xotile");
    CHECK(canonicalTokenName23("prjfall") == decodeToken23(2350094666u));
    CHECK(canonicalTokenName23("zotile") == decodeToken23(833957328u));
    // Both letters at once, and with upper case.
    CHECK(canonicalTokenName23("ProJZ") == "prokx");
}

// One table of the fold, so a change to any letter shows up here: q/v, j/k, z/x
// meet; the trailing `a` run drops; every other letter is only lower-cased.
CM_TEST(amat, canonical_token_name_folds_only_j_q_z_and_trailing_a) {
    using castlemist::model::canonicalTokenName23;
    CHECK(canonicalTokenName23("q") == "v");
    CHECK(canonicalTokenName23("j") == "k");
    CHECK(canonicalTokenName23("z") == "x");
    CHECK(canonicalTokenName23("v") == "v");
    CHECK(canonicalTokenName23("k") == "k");
    CHECK(canonicalTokenName23("x") == "x");
    // No fold applies: the name comes back as it was.
    CHECK(canonicalTokenName23("gloover") == "gloover");
    CHECK(canonicalTokenName23("speccp") == "speccp");
    // An inner `a` stays, a trailing run goes, and a fold inside does not stop it.
    CHECK(canonicalTokenName23("zaa") == "x");
    CHECK(canonicalTokenName23("aja") == "ak");
    // Every other letter maps to itself.
    for (char ch = 'b'; ch <= 'z'; ++ch) {
        if (ch == 'j' || ch == 'q' || ch == 'z') continue;
        CHECK(canonicalTokenName23(std::string(1, ch)) == std::string(1, ch));
    }
}
