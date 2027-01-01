/// @file
/// @brief The AMAT fileId -> ShaderProfile table (docs/research/gw2-material-channels.md
///        sections 4 and 5) and the legacy-untagged trait.

#include "castlemist/exportgltf/shader_profiles.h"

#include "castlemist/extract/shader_recipe.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace castlemist::exportgltf {

namespace {

struct Entry {
    std::vector<uint32_t> amats;
    ShaderProfile profile;
    /// WP04 provenance (profile_table_rows): set by the helper the row goes through.
    ProfileSource source = ProfileSource::Read;
    uint32_t aliasOf = 0;
    /// Census r2 twins appended to this row: (id, the read AMAT it copies); Alias whatever the row is.
    std::vector<std::pair<uint32_t, uint32_t>> aliasIds;
};

ShaderProfile make(const char* name, AlphaUse alpha, bool clips) {
    ShaderProfile p;
    p.name = name;
    p.diffuseAlpha = alpha;
    p.clips = clips;
    return p;
}

ShaderProfile unsupported(ShaderProfile p) {
    p.supported = false;
    return p;
}

// AMAT census round r4 (batches 26-31, ps read 2026-11-07; amat_census/integrate_r4.md): lit variants of the read bodies, each added
// as a copy of the profile of the reference AMAT the spec names (their extra terms -- dyes, ripples, glows, dissolves -- are not
// mapped here; the Unity importer wires the dyes and ripples itself, CastlemistCensusR4.cs).
void census_r4(std::vector<Entry>& t) {
    auto like = [&t](uint32_t ref) -> ShaderProfile {
        for (const Entry& e : t)
            for (uint32_t id : e.amats)
                if (id == ref) return e.profile;
        return ShaderProfile{};
    };
    struct Row {
        uint32_t ref;
        std::vector<uint32_t> amats;
    };
    const std::vector<Row> rows = {
        // legacy-spec (13822 / 1749692; no clip)
        {13822, {1199914, 1201299,                                                          // batch 26
                 2069558, 2286355, 1944842, 2069375, 2127684, 1876826, 2351555, 2127968,   // batch 27 (1749692 FL)
                 2329403, 3672020, 58546, 1749546,
                 2015391,                                                                   // batch 28 (1749831 without the cutout)
                 498100, 625136, 2577289}},                                                 // batch 29
        // legacy-spec clip (1891783 / 13361)
        {1891783, {1820284, 1057575,                                                        // batch 26
                   3672021, 24298, 1891720, 2323882, 2343764, 2155482, 2197952, 2199510,   // batch 27
                   1750666, 1983561, 2603182, 1996518, 2213106, 1915264, 3796558, 2069373, // batch 28 (1749831 / 13361 bodies)
                   1767751, 2213102, 2602179, 2124189, 2247723,
                   2577288, 2015524, 2127817, 2015184, 3436852, 1999170}},                  // batch 29
        // legacy-spec clip, glow gate (14165)
        {14165, {3821266, 2161977, 1023870, 14197, 2127693, 2565529, 1964311,              // batch 26
                 2598291, 956697, 1862457, 1876608, 2083619, 1862458, 2163247, 2344197,    // batch 27
                 1875310, 2665504, 2075813, 3023821, 3188517, 2667026, 2191504, 2236934,
                 2075809, 1964182, 2109907, 2472307, 2213104, 2191507, 2179687,
                 3023060, 930250, 2449464, 2191508, 2213105, 2286370, 2344192, 2083605,    // batch 28
                 2247721, 1875166, 2069648, 2419037, 3442866, 1725278, 2418917, 2191503,
                 433185, 958309}},                                                          // batch 29
        // subsurface-decal (19093)
        {19093, {3107176, 3106854, 3188152, 1875572,                                        // batch 26 (DM)
                 24207, 221696, 2575539}},                                                  // batch 29 (WRAP + SSS, no decal)
        // weapon-glow (561567 / 510615 core)
        {561567, {1729381,                                                                  // batch 29
                  2384393, 2303331, 2087654, 2314107, 1891719, 2789362, 3584636, 3036606,  // batch 30
                  2752531, 3442623, 3442766, 2029156, 2063497, 2075806, 3676070, 3172175, 3172276,
                  1029815, 1710884, 2190887, 1411131, 1504136, 2256361, 2303330, 2700362,  // batch 31
                  2281995, 1727402, 1507944, 1322501, 1437850, 1729407, 1876178, 2051614,
                  2149943, 3796557, 3796556, 2433120, 2286315, 2593732, 2667027, 3630040,
                  3769081, 1861893, 1894819, 1203626, 1601411, 2220627, 2599314, 1894881,
                  1465601, 1459282, 757101, 2599312, 3378552}},
        // weapon-rim-ramp (1465623)
        {1465623, {24498, 2596394, 2478897}},
        // prop-lit (53237) / prop-lit-noclip (54592)
        {53237, {3708710, 78559, 2597490, 2199223, 3132212}},
        {54592, {69124, 2282098, 74480, 3581573}},
        // prop-decal (69713; no clip) / with holes (69623)
        {69713, {71719, 3711326}},
        {69623, {2261384, 2270848, 82002, 2599313}},
        // prop-projector (77238 no clip, 512093 clip)
        {77238, {512131}},
        {512093, {512132, 2202138}},
        // prop-burn (3122105), prop-cutout (53858), prop-metalmask (3121953)
        {3122105, {3630902, 1895855, 1999462}},
        {53858, {1676263, 2075810, 959277}},
        {3121953, {2983253, 3576651, 3132802, 3124506}},
    };
    for (const Row& r : rows) t.push_back({r.amats, like(r.ref), ProfileSource::Alias, r.ref});
}

std::vector<Entry> build_table() {
    std::vector<Entry> t;

    // weapon-glow: lit core, holes < 64, shine saturate(2a-1).
    // 625802 (AMAT census batch 03, 2026-11-07): 511755 with the env cube at its base mip
    t.push_back({{561567, 511755, 510615, 1203843, 2212806, 625802}, make("weapon-glow", AlphaUse::HolesAndShine, true)});
    // Same lit core, but the glow is an animated legendary effect (still supported;
    // the animated layers go out raw with a warning).
    {
        ShaderProfile p = make("weapon-glow-legendary", AlphaUse::HolesAndShine, true);
        p.animatedGlowLayers = true;
        t.push_back({{2083141, 2140066}, p});
    }

    // weapon-rim-ramp (1465623, Astral Ribbons): the 561567 lit core plus a view-angle
    // rim, ramp(N.V, mask.R + voffset) x mask.R (note 8.2); described, not mapped.
    {
        ShaderProfile p = make("weapon-rim-ramp", AlphaUse::HolesAndShine, true);
        p.rimRampRole = "ramp";
        p.rimMaskChannel = Channel::R;
        t.push_back({{1465623}, p});
    }

    {
        ShaderProfile p = make("weapon-spec", AlphaUse::HolesAndShine, true);
        p.specLayer = SpecLayer::GlossInAlpha;
        p.glowOnUv2MaskOnUv0 = true;
        t.push_back({{2348484, 3423592}, p});
    }

    // legacy-spec: shine is reflection only; the spec layer's alpha is the exponent.
    {
        ShaderProfile p = make("legacy-spec", AlphaUse::ReflectionOnly, false);
        p.specLayer = SpecLayer::ExponentInAlpha;
        // 2069557 / 2503591 (AMAT census batch 08): 1749692 transparent (fresnel fade, soft, opacity: not mapped) / 13831 + a dissolve edge
        // 2069376 (AMAT census batch 14): 2069557 + a ripple reveal (rim, triplanar ripple band: not mapped)
        t.push_back({{13822, 13831, 2069382, 2503591}, p});
        ShaderProfile power = p;
        power.specLayer = SpecLayer::ExponentConstant;
        t.push_back({{1749692, 2069557, 2069376}, power});

        ShaderProfile clip = p;
        clip.clips = true;
        t.push_back({{1891783, 13361}, clip});

        // On these the mask is R = glow gate (G = glow-perturb gate), not metal/gloss.
        clip.maskGlowGate = Channel::R;
        // 2199782 (AMAT census batch 08): 14165 + a dissolve (t7.r, diffade; not mapped)
        t.push_back({{14149, 14213, 14165, 498990, 2199782}, clip});   // 498990: Mad King Thorn (ps 96, 2026-11-02)
    }

    t.push_back({{13843, 13856, 13864, 14003, 31327, 32657, 34181, 44707, 44708, 72583, 27352,
                  19911, 47468, 47469,
                  // second survey (note section 8.3/8.4), hand-read or identical opcode stream
                  20041, 62080, 56795, 69668, 57606, 75035, 57714, 57752, 53237, 16104, 27303,
                  57685, 60319, 58654,
                  // 2026-10-25, ps 14 / ps 24 read (Lion's Arch signs 1400355, 1400386): lit,
                  // alpha saturate(2 diffuse.a) discarded below AlphaRef; were legacy-untagged,
                  // whose opacity texture 2 they do not have
                  58246, 196993,
                  // 2026-11-07 (AMAT census batch 05): 2491380 / 2577376 (27303 + a masked glow; envcr), 53920 (sat(2a) fadedif clip, modxcol)
                  2491380, 2577376, 53920,
                  // 2026-11-07 (AMAT census batch 06): 74121 / 75361 (+ 75778 glow)
                  74121, 75361,
                  // 2026-11-07 (AMAT census batch 08): 226473 (53237 + the prop-cutout test, cutout(uv1).r diffade: not mapped)
                  226473,
                  // 2026-11-07 (AMAT census batch 06): = 1009180's lit sprite ps (discard sat(2 D.a) vc.a < 0.5, 2 D vc), used by meshes
                  // (as 56795's row; UNPROVEN whether they reach the mesh or the particle path)
                  511545, 58224,
                  // 2026-11-08 (AMAT census batches 44 / 47, round r7; old shaders with literals): 415464 (= 72583), 188773 (72583, spec
                  // 0.427, alpha out: not mapped), 79748 (72583 + a night emission t1: not mapped), 195627 (47469; its spec as unlit
                  // self-illumination: not mapped), 1168857 (LB-LIT, no spec, cut x t1.r: not mapped), 104492 / 104558 (16104's env with
                  // literal weights), 1767753 (13856 + a triplanar background lerp: not mapped), 1001197 (13843 + a triplanar erode: not mapped)
                  415464, 188773, 79748, 195627, 1168857, 104492, 104558, 1767753, 1001197,
                  // 2026-11-10 (ps 44 read): 56168 (Comosus Isle; the diffuse and alpha at UV + normal.xy x difptrb / alpptrb, mod x 2,
                  // an env cube x envcol and a height fade: not mapped)
                  56168},
                 make("prop-lit", AlphaUse::HolesAndShine, true)});
    // 54592 moved to the decal-glow prop-decal row (census r3, batch 23: = 86258, a decal over the diffuse + its unlit glow)
    t.push_back({{15999, 57634, 57715, 27353,
                  14084, 23508, 73205, 73655, 84923, 27305, 76858, 23672, 54889, 231183, 57701,
                  75778,
                  // 2026-11-07 (AMAT census batch 06): code-identical to 14084 / 73205 (73205's mod on t1)
                  44117, 53221,
                  // 2026-11-07 (AMAT census batch 01): the same lit body with other literals (16026, 17558); 25625 adds a pulsing
                  // unlit glow where diffuse.a < 0.5 (not mapped: a GlowLowShineHigh alpha use would be needed); 52119 is 14084's
                  // simple core + the mod x 2 at uv1 + a constant spec mask (terrainnorma.R x 0.596, not mapped)
                  16026, 17558, 25625, 52119,
                  // 2026-11-07 (AMAT census batch 05): 60811 (57859's fademod / modxcol + env), 22905 (22906 without holes)
                  60811, 22905,
                  // 2026-11-07 (AMAT census batch 06): 60671 (= 75778, its flicker on Time.yz), 519378 / 1493600 (57715 + a glow x glowmask.r)
                  60671, 519378, 1493600,
                  // 2026-11-08 (AMAT census batch 11): 2600934, the light-buffer body with a stepped decal (stepmin, decfade, mask) and a
                  // flickering glow at the decal UV: the decal and glow not mapped
                  2600934,
                  // 2026-11-08 (AMAT census batch 44, round r7): 2599908 (= 73205, speccp folded to 1, the mod on t1 at uv0)
                  2599908},
                 make("prop-lit-noclip", AlphaUse::Shine, false)});
    // subsurface-decal: albedo = lerp(decal, diffuse, decal.a) (note section 4).
    {
        ShaderProfile p = make("subsurface-decal", AlphaUse::Shine, false);
        p.decalMode = DecalMode::DiffuseOverDecal;
        p.decalParallax = true;  // decal UV offset by pardist
        // 19093 (AMAT census batch 02, 2026-11-07): base = lerp(decal(uv0 - V.xy pardist + n.xy decptrb), diffuse, decal(uv0).a);
        // its wrap sun and backlight shadows are not mapped
        // 78756 / 55921 (AMAT census batch 05): the same subsurface body (55921 without the normal map / parallax decal)
        t.push_back({{54632, 19093, 78756, 55921}, p});
    }

    // prop-decal (note section 8.4): albedo = lerp(diffuse, decal, saturate(2*decal.a)
    // [x mask]), shine lerped toward saturate(2*decal.a-1); no texture discard. Hand-read
    // ids only (signature-only 62170 is left out; 69623 read, below). 2026-10-25 (Lion's Arch
    // 81433 / 1011499, whose walls drew only their tiling diffuse): 76643 (ps 38 read: the decal at
    // UV1 over the diffuse by saturate(2a), then "decalb" at UV2 the same way (not mapped), mod x2
    // at UV3); 60474 (ps 43: the decal, then two mods blended by a constant: the nearest, the first
    // mod); 81309 (ps 63: the decal x decalmask.R, plus an env cube: the nearest, decalmask).
    {
        ShaderProfile p = make("prop-decal", AlphaUse::Shine, false);
        p.decalMode = DecalMode::DecalOverDiffuse;
        // 62170 (ps 63 read 2026-11-10, Hearth's Glow / homestead props, 102 materials): diffuse (uv0) lerped
        // to the decal (uv1) by w = saturate(2 decal.a), the normals and the shine (saturate(2 a - 1) of each)
        // by the same w, x mod (uv2) x 2, + env cube x envcol x speccp x fresnel 0.75 + 0.25 (1 - N.V)^2.
        t.push_back({{56533, 60027, 62212, 44479, 60145, 69913, 79884, 69713, 2597095, 76643, 60474, 62170}, p});

        ShaderProfile m = p;
        m.decalMaskRole = "decalmask";
        m.decalMaskChannel = Channel::R;
        t.push_back({{19910, 525886, 81309}, m});
        m.decalMaskRole = "mask";
        m.maskSpecular = Channel::B;  // 69887 also multiplies the specular by mask.B
        // 78755 (AMAT census batch 08, 2026-11-07): 69887 with a bumpoff parallax and a stepped decal (not mapped)
        t.push_back({{69887, 78755}, m});
        m.maskSpecular = Channel::None;
        m.decalMaskRole = "blend";
        m.decalMaskChannel = Channel::G;
        t.push_back({{60530}, m});

        // 69623 (map 506592's chains 71804 / 71749; ps 43 read 2026-10-23): the same, plus holes:
        // discard where saturate(2 diffuse.a) - 0.5 < 0, the shine from saturate(2 diffuse.a - 1);
        // mod x2 at uv1 (t3); no normal map read.
        ShaderProfile h = p;
        h.diffuseAlpha = AlphaUse::HolesAndShine;
        h.clips = true;
        // 62552 (ps 43 read 2026-10-25, Lion's Arch 81433's railings): the same as 69623.
        // 69748 (ps 58 read 2026-10-25, Lion's Arch banner 80552): the same, its normal lerped
        // toward the decalnormal by saturate(2 decal.a); "decalb" (UV2) not mapped.
        t.push_back({{69623, 62552, 69748}, h});
        // 69747 (AMAT census batch 05, 2026-11-07): 69748 without the holes discard
        t.push_back({{69747}, p});

        // 57806 also adds decal.rgb * saturate(2*decal.a-1) unlit.
        ShaderProfile g = p;
        g.decalGlow = DecalGlow::AboveHalf;
        // 54759 (ps 38 read 2026-10-25, 1768614's AsuraTrimMat): the same with the decal's
        // coverage and glow x fadedec (not mapped).
        // 88412 (AMAT census batch 05, 2026-11-07): 27303 + 57806's decal glow + env, holes (the clip not mapped here)
        t.push_back({{57806, 54759, 88412}, g});
    }

    // decal-glow (note section 8, 57131): albedo = lerp(decal, diffuse, decal.a);
    // emission = decal.rgb * glowcol * 2 * (1 - decal.a).
    {
        ShaderProfile p = make("decal-glow", AlphaUse::Shine, false);
        p.decalMode = DecalMode::DiffuseOverDecal;
        p.decalGlow = DecalGlow::BelowHalf;
        p.decalParallax = true;  // decal rgb at a pardist/decptrb-offset UV
        t.push_back({{57131}, p});
    }

    // Second survey (docs/research/gw2-material-channels.md section 8.4): new profiles
    // that fit the existing fields.
    // prop-spec: the weapon-spec layout without the glow (spec.A = gloss).
    {
        ShaderProfile p = make("prop-spec", AlphaUse::HolesAndShine, true);
        p.specLayer = SpecLayer::GlossInAlpha;
        t.push_back({{1729747}, p});
    }
    // prop-metalmask (note section 8.3): the 561567 lit core, mod x2 on UV1; metalmask.G (t2)
    // only lerps the spec/reflection tint, lerp(envcr.x, 0.6*albedo+0.2, metalmask.G) (not
    // mapped, warned). The diffuse is always drawn, so it is no PBR metal (2026-10-21: as
    // metal it turned the Mists vault's stairs near black); metalmask ships as an extra.
    {
        ShaderProfile p = make("prop-metalmask", AlphaUse::HolesAndShine, true);
        p.maskRole = "metalmask";
        p.maskTintsReflection = Channel::G;
        t.push_back({{3121953}, p});
    }
    // 43774 (AMAT census batch 01, 2026-11-07): discard T.a < 0.5, out = T (no light, no vertex colour)
    // 217980 / 633187 (AMAT census batch 44, round r7): 43774 with the cut on sat(2 T.a) < 0.5 (Unity: CensusR7MeshTweaks cutoff 0.25)
    t.push_back({{77876, 43774, 217980, 633187}, make("prop-unlit-holes", AlphaUse::Unused, true)});
    t.push_back({{77598, 189570}, make("prop-diffuse-only", AlphaUse::Unused, false)});

    {
        ShaderProfile p = make("armor-mask", AlphaUse::HolesAndShine, true);
        p.maskMetal = Channel::R;
        p.maskGloss = Channel::G;
        p.maskSheen = Channel::B;
        p.maskGlow = Channel::A;
        t.push_back({{2449347, 2234037, 2777930}, p});
        p.name = "armor-mask-noglowA";
        p.maskGlow = Channel::None;
        t.push_back({{1171332, 1699091, 1674959}, p});
    }

    t.push_back({{2507831, 3252849},
                 unsupported(make("armor-silk", AlphaUse::HolesAndShine, true))});
    t.push_back({{2472137},
                 unsupported(make("jade-interior", AlphaUse::InteriorWeight, false))});

    // Legacy-untagged: tex0 diffuse, tex1 normal, tex2.R opacity. The AMATs here are
    // matched by id; any other material with the same traits is matched in profile_for.
    {
        ShaderProfile p = make("legacy-untagged", AlphaUse::Shine, true);
        p.opacityTexture = 2;
        t.push_back({{185120, 187842, 188779, 835943, 835971, 1255675, 2333606}, p});
    }

    // Effects: intensity in alpha, rgb premultiplied by it.
    {
        ShaderProfile p = make("fx-soft-additive", AlphaUse::Intensity, false);
        p.premultiplyRgbByAlpha = true;
        t.push_back({{19092, 23497, 57224, 23496, 21471, 46460, 25489, 43029, 45993, 49624, 55650,
                      55903, 882285, 217286, 87345, 1053007},
                     p});
        // 1478777 (Mists vault glow planes, 3132790; ps 22 read 2026-10-21): the same, One /
        // InvSrcColor, rgb = diffuse.rgb x a with a = diffuse.A x diffade x a view-angle ramp
        // (t1 at |N.V|, not mapped) x a soft depth fade (t12, not mapped).
        t.push_back({{1478777}, p});
        // 709501, 2434562 (Mists vault, 3124566; ps 31 read 2026-10-22): the same, One /
        // InvSrcColor, colour = diffuse x the vertex colour, a = its alpha x a soft depth
        // fade (depfade.x / dfadevl.x GW2 units), rgb x 2 x a.
        t.push_back({{709501, 2434562}, p});
    }
    // fx-flow (2591650 SrcA / One, 2759298 One / InvSrcA; ps 23 read 2026-10-22): the diffuse at
    // uv0 + (flow map at (uv0 + (time x flow.w, 0)) x flow.x) x 2 - 1) x |vc.r|^flow.z x flow.y,
    // vc = the vertex colour; a = smoothstep01((diffuse.a - vc.g) / (vc.b - vc.g)) x vc.a x a soft
    // depth fade (depfade.x); rgb = diffuse x lerp(startcl, endcl, smoothstep01 of (a -
    // stepcol.x) / (stepcol.y - stepcol.x)) x 2 (2759298: x diffuse.a x a, premultiplied).
    {
        ShaderProfile p = make("fx-flow", AlphaUse::Opacity, false);
        p.unlit = true;
        t.push_back({{2591650, 2759298}, p});
    }
    t.push_back({{20760, 23408, 54721, 14196, 19116, 53260, 217998, 48767, 1171330},
                 make("fx-premultiplied", AlphaUse::Intensity, false)});
    // fx-fire (read 2026-10-22; port_fire/SPEC.md). One / InvSrcA, premultiplied, unlit, procedural:
    //   740364 (ps 2): a fireshape silhouette (t0.G, UV0) and a firedetail noise (t1.G, UV1) displaced
    //     by two flow maps (t2, t3 at UV1) with a two-phase time blend, colour lerp(colorl, colorh,
    //     noise), alpha smoothstep(noise) x shape x ramp-scaled distortion (t4.R) x opacity, rgb x 3.24,
    //     a x 1.8, faded at silhouettes by the view-space normal and by depfade.
    //   965703 (ps 2): the same structure, one flow map tapped twice, ramp.G picks rampflw / rampstp,
    //     colour stepped by stepcol, o.a = K x premult (0 additive .. 1 premultiplied), x fadedif.
    //   977200 / 1171331 (ps 34, particles only): 4 x mask x noise x noise (scrolled by speed, per-
    //     particle uv1..3 offsets), perturbed by flow x perturb, coloured by colorl / colorh
    //     (1171331: x normalize(dye palette at dyedot)), x vertex colour x 2.
    // The diffuse is a data map, not colour: shipped raw as the extra "diffuse" (linear in Unity).
    {
        ShaderProfile p = make("fx-fire", AlphaUse::Opacity, false);
        p.unlit = true;
        p.baseColorRole = "none";      // no such layer: BaseColor left out, the diffuse goes out as an extra
        p.diffuseUse = "fire-shape";
        // 2037995 (ps 2 / vs 5 read 2026-10-22; the Wizard Vault's flame 2270154): 740364's flame
        // without the silhouette fade (its vertex shader passes no normal).
        t.push_back({{740364, 965703, 977200, 1171331, 2037995}, p});
    }
    // Screen distortion (read 2026-10-22): the grabbed scene at the pixel + (map.xy x 2 - 1) x
    // distort x the view-space reflection's xy, foreground taps rejected; the importer's
    // Castlemist/GW2 Distort. fx-distort-opaque (50159, ps 31): + distort as a bias, opaque.
    // fx-distort-opaque-mask (339341, ps 26): offset x mask(uv1).R, no view reflection, opaque.
    // fx-distort-mask (47396, ps 46): two normals blended, alpha = mask, AlphaRef discard.
    // fx-distort-soft (709206, ps 39, particles): alpha = mask.R x vertex alpha x soft fade
    // (depdist), colour x vertex colour x 2, no foreground test.
    // fx-distort-step (592660 ps 11, 27304 ps 31): alpha = step(mask.G; stepmin, stepcol)
    // [592660: x ramp x soft fade]; colour x modxcol x 2.
    // fx-distort-lit (630598, ps 11, character armour): diffuse x grab x 2 (offset = normal.xy x
    // 0.025 x reflection x distance fade), fresnel dim, sun transmission, env cube by gloss x
    // fresnel, spec^256 x gloss; alpha = saturate(2a), gloss = saturate(2a - 1).
    // 52624 (ps 31 read 2026-10-25, 1768614's AsuraForceFieldMat): the grab at the offset
    // ((distort.zw x 2 - 1) + 1) x distort, x modxcol x 2, opaque: the same.
    t.push_back({{50159, 52624}, make("fx-distort-opaque", AlphaUse::Unused, false)});
    // prop-glow-alpha (2026-10-25: 43833, ps 65, Lion's Arch 1011602's forge flow and 1768614's
    // beam; 69942, ps 43, its InquestReactorMat): lit, opaque; rgb x saturate(2a - 1) x 2 added
    // unlit (43833: x glofade, its diffuse at UV + (perturb x 2 - 1) x difptrb: the importer's).
    // 78676 (AMAT census batch 11): 43833 with the glow x 1 (no glofade) and a perturbed cutout (t2 at uv2 + cutptrb p, x diffade; not mapped)
    t.push_back({{43833, 69942, 78676}, make("prop-glow-alpha", AlphaUse::Glow, false)});
    t.push_back({{339341}, make("fx-distort-opaque-mask", AlphaUse::Unused, false)});
    t.push_back({{47396}, make("fx-distort-mask", AlphaUse::Unused, false)});
    t.push_back({{709206}, make("fx-distort-soft", AlphaUse::Unused, false)});
    t.push_back({{592660, 27304}, make("fx-distort-step", AlphaUse::Unused, false)});
    t.push_back({{630598}, make("fx-distort-lit", AlphaUse::Unused, false)});

    // fx-alpha: straight opacity in alpha (SrcA/InvSrcA), rgb not premultiplied.
    t.push_back({{23507, 19255}, make("fx-alpha", AlphaUse::Opacity, false)});
    // fx-alpha-glow (note section 8.2, 44709): alpha = opacity below half, self-illumination above.
    t.push_back({{44709}, make("fx-alpha-glow", AlphaUse::OpacityAndGlow, false)});
    // armor-prism: shine, animated flake/prism layers raw; mask G/R are layer weights.
    {
        ShaderProfile p = make("armor-prism", AlphaUse::Shine, false);
        p.animatedGlowLayers = true;
        t.push_back({{2329259}, p});
    }
    // Cutout layers (note sections 8.2, 8.3): the discard is on a `cutout` layer on its
    // own UV, shipped as the alphaMask. weapon-cutout-glow: cutout.R*A*cutfade < 0.5 (a
    // dissolve; never cuts at rest on 3123167/1823422); the diffuse alpha is shine only,
    // so `clips` (diffuse holes) stays false and alpha_tested() comes from the cutout.
    {
        ShaderProfile p = make("weapon-cutout-glow", AlphaUse::Shine, false);
        p.cutoutRole = "cutout";
        p.cutoutChannels = CutoutChannels::RxA;
        t.push_back({{511663}, p});
    }
    // prop-cutout (53858, "cutout + mod"): discard cutout.R * saturate(2*diffA) < 0.5
    // (cutout on UV2), shine, mod x2 (an extra).
    {
        ShaderProfile p = make("prop-cutout", AlphaUse::HolesAndShine, true);
        p.cutoutRole = "cutout";
        p.cutoutChannels = CutoutChannels::R;
        // 58821 / 58822 (AMAT census batch 06): 53858 without the mod (58821 tinted 2 modxcol, not mapped)
        t.push_back({{53858, 58821, 58822}, p});
    }
    // fx-parallax-layer (note section 8.2, 842652, Astralaria): colour = the `parallax`
    // layer (UV0) at a UV offset by the castlemist "diffuse" (UV3, x paraper) and
    // the view parallax (pardist); opacity = parallax.A x mask.R (UV1, offset by
    // mskptrb x cutptrb) x diffade; SrcA/InvSrcA, AlphaRef fade only; unlit.
    {
        ShaderProfile p = make("fx-parallax-layer", AlphaUse::Opacity, false);
        p.baseColorRole = "parallax";
        p.diffuseUse = "uv-offset";
        p.opacityRole = "mask";
        p.opacityChannel = Channel::R;
        p.unlit = true;
        t.push_back({{842652}, p});
        // fx-parallax-ramp (1507908, Mists vault walls; ps 32 read 2026-10-21): the same
        // layers -- colour = t3 "parallax" at UV0 + t0 offset x paraper - view x pardist,
        // opacity x mask.R (t1 at UV1 + t2 "mskptrb" offset) -- times a view-angle ramp
        // (t4 "ramp" at |N.V|, not mapped) and a soft depth fade (t12, not mapped).
        p.name = "fx-parallax-ramp";
        t.push_back({{1507908}, p});
        // fx-parallax-fade (1730340, Mists vault domes and stars; ps 32 read 2026-10-22): 1507908
        // without the step: opacity x ramp x mask x parfade, soft depth fade (depdist).
        p.name = "fx-parallax-fade";
        t.push_back({{1730340}, p});
    }
    // prop-interior (3036412, Mists vault orbs; ps 68 read 2026-10-22): lit (GW2's sun, light
    // buffer and VSM shadows); albedo = lerp(decal at UV1 - viewTS x pardist + normalTS.xy x
    // 0.01833, diffuse at UV0 + (perturb x 2 - 1) x difptrb, mask.G at UV1 + (perturb x 2 - 1) x
    // mskptrb) x mod x 2 x subsurface; shine = the same lerp of saturate(2a - 1); a fresnel
    // reflection lerp (shine x envcr.w x (0.75 + 0.25 (1 - N.V)^2)) toward cube x envcr.rgb;
    // rim = sun x rimcp.rgb x (1 - N.V)^rimcp.w.
    {
        ShaderProfile p = make("prop-interior", AlphaUse::Shine, false);
        p.interiorRole = "decal";
        t.push_back({{3036412}, p});
        // The same core (ps 71 read 2026-10-22) without the perturb, with three normals blended
        // (normal, decalnormal x mask.B, addnormal: not mapped), the glow x glofade x 2: 1601802;
        // 2314655 also steps the mask (stepmin, decfade) and discards cutout.G x opacity < 0.5.
        t.push_back({{1601802, 2314655}, p});
    }

    // AMAT census round r3 (batches 21-25, ps read 2026-11-07; amat_census/integrate_r3.md): read variants routed onto the nearest lit
    // profile. Their extra terms (window / sun-wrap / ModelColor tints, glows, dyes, ripples, projectors, angle cuts) are listed per id in the
    // ledger and are not mapped; the dye / ripple / projector parts wait on their owner rounds (shared bodies).
    {
        // prop-lit (72583's light-buffer body, holes): batch 21 window glows 80855 / 79813 / 2044710 / 3217936; batch 22 ModelColor-tinted
        // 75277 / 81779 / 399479 / 2597500; batch 23 591670 (= 19911), 3720251 (27303 env + glow), 87671 (= 58654 + glow), 72346 (fademod);
        // batch 24 1493748 (14003 + mod), angle-cut 74765 / 71883 / 72427 / 296909, 221638 (perturbed)
        t.push_back({{80855, 79813, 2044710, 3217936, 75277, 81779, 399479, 2597500, 591670, 3720251, 87671, 72346, 1493748, 74765, 71883,
                      72427, 296909, 221638},
                     make("prop-lit", AlphaUse::HolesAndShine, true)});
        // prop-lit-noclip: batch 23 233257 (14084 + 75778's glow), 84110 (fademod, two mods)
        t.push_back({{233257, 84110}, make("prop-lit-noclip", AlphaUse::Shine, false)});
        ShaderProfile dec = make("prop-decal", AlphaUse::Shine, false);
        dec.decalMode = DecalMode::DecalOverDiffuse;
        // = 60027 / 56533 / 76643 x ModelColor: batch 23 75863, 78246, 82112, 82195, 564954, 233517 (+ fademod); batch 24 605738
        t.push_back({{75863, 78246, 82112, 82195, 564954, 233517, 605738}, dec});
        ShaderProfile holes = dec;
        holes.diffuseAlpha = AlphaUse::HolesAndShine;
        holes.clips = true;
        t.push_back({{947812, 295021}, holes});   // batch 23: = 69623 (295021's extra clip mask t2.r not mapped)
        ShaderProfile glow = dec;
        glow.decalGlow = DecalGlow::AboveHalf;
        t.push_back({{86320, 86258, 54592, 88452}, glow});   // batch 23: = 57806 (88452 + mod + fademod)
        ShaderProfile ss = make("subsurface-decal", AlphaUse::Shine, false);
        ss.decalMode = DecalMode::DiffuseOverDecal;
        ss.decalParallax = true;
        t.push_back({{21422, 63889}, ss});   // batch 21 B21-SSDECAL base / normal-mapped (sun subsurface, env add not mapped)
        ShaderProfile ip = make("prop-interior", AlphaUse::Shine, false);
        ip.interiorRole = "decal";
        // batch 22 SL-A variants (normal blends, decal layer, alpha weight, glow at the interior uv not mapped; 2250021 / 69576's projector:
        // shared:projector-layer, owner r6)
        t.push_back({{2571102, 2999287, 2083844, 2083897, 2250067, 2433302, 3745779, 2250021, 69576}, ip});
        ShaderProfile par = make("fx-parallax-ramp", AlphaUse::Opacity, false);
        par.baseColorRole = "parallax";
        par.diffuseUse = "uv-offset";
        par.opacityRole = "mask";
        par.opacityChannel = Channel::R;
        par.unlit = true;
        t.push_back({{3720475}, par});   // batch 22: = 1507908 without the soft depth fade
        t.push_back({{905426}, make("weapon-glow", AlphaUse::HolesAndShine, true)});   // batch 23 (detail normal, mask clip, glow perturb not mapped)
        ShaderProfile ls = make("legacy-spec", AlphaUse::ReflectionOnly, false);
        ls.specLayer = SpecLayer::ExponentInAlpha;
        t.push_back({{2056405, 2056406, 2150051}, ls});   // batch 25 LS + ripple (shared:ripple-on-lit, owner r4)
        ShaderProfile lsc = ls;
        lsc.clips = true;
        t.push_back({{1996486, 2323964, 2485639, 3742564}, lsc});   // batch 25 (dyes: shared:dye-forms, owner r4; glows not mapped)
        lsc.maskGlowGate = Channel::R;
        t.push_back({{1451543, 2083604}, lsc});   // batch 25 glow gate (holo cut not mapped; 2083604's ripple: owner r4)
        ShaderProfile dg = make("decal-glow", AlphaUse::Shine, false);
        dg.decalMode = DecalMode::DiffuseOverDecal;
        dg.decalGlow = DecalGlow::BelowHalf;
        dg.decalParallax = true;
        t.push_back({{1108802}, dg});   // batch 25 (the second 0.78 parallax layer not mapped)
    }
    // prop-burn (3122105, Mists vault; ps 38 read 2026-10-22): lit; discard cutout.R x opacity
    // < 0.5; colour = lerp(diffuse, decal, step(mask.G x saturate(2 decal.a), stepmin, decfade)),
    // mod lerped in by modfade; emission = smoothstep01(saturate((cutout.rgb x opacity + burnoff -
    // 1) x -10)) x burncol x 2 (the burn edge) + glow x glofade x 2 x a Time pulse (not mapped).
    {
        ShaderProfile p = make("prop-burn", AlphaUse::Shine, false);
        t.push_back({{3122105}, p});
    }
    // fx-ramp-glow (1998356, Mists vault glows; ps 22 read 2026-10-22): One / InvSrcColor,
    // unlit; a = diffuse.a x ramp(|N.V|).r x diffade x soft depth fade (depdist); rgb = diffuse.rgb
    // x color.rgb x a (premultiplied in the shader).
    {
        ShaderProfile p = make("fx-ramp-glow", AlphaUse::Opacity, false);
        p.unlit = true;
        t.push_back({{1998356}, p});
    }
    // fx-perturb-mod-glow (574526, Mists vault glows; ps 11 read 2026-10-22): One / InvSrcColor,
    // unlit; p = perturb(UV1) x 2 - 1; rgb = diffuse(UV0).rgb x mod(UV2 + p x modptrb x mask.R) x 2;
    // a = diffuse(UV0 + p x difptrb).a x ramp(|N.V|).r x diffade x mask(UV3).G; rgb x a.
    {
        ShaderProfile p = make("fx-perturb-mod-glow", AlphaUse::Opacity, false);
        p.unlit = true;
        t.push_back({{574526}, p});
    }
    // fx-perturb-glow (1946706, Mists sparkles; ps 31 read 2026-10-21): colour =
    // diffuse at UV0 + (t1 "perturb" x 2 - 1) x perturb, x the colour constant, fogged;
    // alpha a constant; no lighting. The effect's state has no blend bits, but the diffuse
    // is a glow on black: assumeAdditive.
    {
        ShaderProfile p = make("fx-perturb-glow", AlphaUse::Unused, false);
        p.unlit = true;
        p.assumeAdditive = true;
        t.push_back({{1946706}, p});
    }
    // prop-projector (note section 8.3, hand-read: 77238 = 835499, 69856 = 69792 = 512093 =
    // 512112 by opcode stream): prop-lit with mod; albedo = lerp(diffuse*mod*2,
    // projector.rgb, w), w from the world normal. Only 512093/512112 clip on the diffuse alpha.
    {
        ShaderProfile p = make("prop-projector", AlphaUse::Shine, false);
        p.projectorRole = "projector";
        t.push_back({{77238, 835499, 69856, 69792}, p});
        p.diffuseAlpha = AlphaUse::HolesAndShine;
        p.clips = true;
        t.push_back({{512093, 512112}, p});
    }
    // Multiply decals (read 2026-10-22), unlit, fogged toward their neutral colour.
    // fx-multiply (15206, ps 12, DstColor / Zero): o = diffuse, fog to white.
    // fx-multiply-bump (157432 ps 16, 3718974 ps 16; DstColor / SrcColor = 2x multiply): the
    // sun in the tangent frame (shSunData), o = dot(L, normal map) - L.z + 0.5, i.e. the bump
    // shading against a flat surface (0.5 = no change), fog to 0.5; 3718974: rgb = 2 x that x
    // t1 (UV1) x opacity + 0.5.
    {
        ShaderProfile p = make("fx-multiply", AlphaUse::Unused, false);
        p.unlit = true;
        t.push_back({{15206}, p});
        // The diffuse slot is the normal map (RG): it ships raw as the "diffuse" extra, use
        // "normal-map"; 3718974's colour layer has no role token ("unnamed").
        p.name = "fx-multiply-bump";
        p.baseColorRole = "unnamed";
        p.diffuseUse = "normal-map";
        t.push_back({{157432, 3718974}, p});
    }
    // fx-cubemap (221571, ps 21, opaque; Twilight 543947): o = (cube.rgb / cube.a)^2 along
    // -V - 0.03 x t0.rgb (t0 = perturb, castlemist's diffuse), fog. The cube is a DDS
    // (materials.json maps.cubemaps).
    {
        ShaderProfile p = make("fx-cubemap", AlphaUse::Unused, false);
        p.unlit = true;
        t.push_back({{221571}, p});
    }
    // Refracting glass (ps 31 read 2026-10-22; Castlemist/GW2 Distort _Glass 1): the grabbed scene at
    // the pixel + (distort.xy + 1) x distort x the view-space reflection's xy (foreground taps
    // rejected) x modxcol x 2, dimmed by 1 - 0.3 fresnel^6 and lerped to saturate(scene x sun x 1.5)
    // where the sun shines through; a decal (UV1) lit by SH + sun x shadow covers it by
    // saturate(2 decal.a); fresnel^1.5 env-cube reflection and a pow 256 sun highlight, both x
    // min(1, 1 - saturate(2a) + saturate(2a - 1)). The distort map (UV0) is also the lighting normal.
    // glass-refract (49659): opaque. glass-refract-mask (63923): SrcA/InvSrcA, alpha = mask.G (UV1),
    // AlphaRef discard, the highlight also x the sun shadow.
    t.push_back({{49659}, make("glass-refract", AlphaUse::Unused, false)});
    t.push_back({{63923}, make("glass-refract-mask", AlphaUse::Unused, false)});
    // water-refract (57026, ps 36, e.g. hylek well 422751; _Glass 2): SrcA/InvSrcA, alpha = mask.R
    // (UV2), AlphaRef discard; normal (UV0) x mask.G and decalnormal (UV1) x mask.B each shift their
    // own scene tap by (n.xy + 1) x distort (no view reflection; the decalnormal's tap subtracted),
    // lerped by fresnel^1.5; 0.25 fresnel^1.5 env cube; speccp x 2 x sun x pow(N.H, speccp.w).
    // No SH, no shadow, no tint.
    // 71900 (ps 34 read 2026-11-10): the same with its second normal named decaldistort, the distort and the spec
    // literals (0.025; 0.498 at 128: the importer's) and a height fade (pfades / pfadeht, not mapped)
    // 500479 (ps 21 read 2026-10-25, Lion's Arch's tfx_waterfall 1010983 / 80319): the same block (WP08, 2026-11-20; was "default").
    t.push_back({{57026, 71900, 500479}, make("water-refract", AlphaUse::Unused, false)});
    // 595536 (Comosus Isle 3717876) and 2298448 (Janthir Syntri's streams, 3415345): 71900's body with no texture names. They
    // matched the legacy-untagged trait and Unity reads their slots by index (slot 0 the normal as baseColor, 1 the second normal
    // as extras[0], 2 the mask), so this row is legacy-untagged's own fields under a water name: the same slots, the profile
    // says what it is (WP08, 2026-11-20).
    {
        ShaderProfile p = make("water-refract-untagged", AlphaUse::Shine, true);
        p.opacityTexture = 2;
        t.push_back({{595536, 2298448}, p});
    }
    // River water 3135427 (ps 47 read 2026-11-18, Janthir Syntri's rivers 3193293 / 3415143; GW2 Distort _Glass 3, CM_River in
    // CastlemistMaterials.cs): normal (uv0) + addnormal (uv1) scrolled, grab offset, cube, watcol x depth fade, speccp highlight.
    // No rimcp: no default rim route is lost (WP08, 2026-11-20; was "default").
    t.push_back({{3135427}, make("river-water", AlphaUse::Unused, false)});
    census_r4(t);
    // AMAT census round r5 (batches 32-37, amat_census/read/batch_32..37.md, ps read 2026-11-07; integrated 2026-11-08): read variants
    // of the profiled bodies, each row a copy of the profile of the AMAT named first ("like"). Their extra terms (the batch-32 cutout, the
    // fademods, glows, dyes, ripples, sun wraps ...) are listed per group in amat_census/integrate_r5.md; the Unity side adds what it can
    // (CastlemistCensusR5.cs). The 53721 / 49609 / 57684 rim bodies stay "default" (the importer's rimcp route keys on it).
    {
        auto like = [&t](uint32_t rep, std::vector<uint32_t> ids) {
            for (size_t k = 0; k < t.size(); ++k)
                for (uint32_t id : t[k].amats)
                    if (id == rep) {
                        ShaderProfile p = t[k].profile;
                        t.push_back({std::move(ids), p, ProfileSource::Alias, rep});
                        return;
                    }
        };
        // prop-lit (27303: holes + shine)
        like(27303, {106915, 2270371, 78486, 60116, 291457, 189893, 3313686, 74891, 1999527, 82974, 527132, 1833682, 3187496,
                     1791398, 1676277, 2270110, 1762093, 2199381, 241779, 72621, 76731, 74209, 1677050});
        // prop-lit-noclip (27305)
        like(27305, {905425, 544675, 60631, 76857, 3769356, 2577375, 2600697, 1420824, 712582, 1201339, 54248, 3576626,
                     1261907, 1498505, 2281194, 2406931, 2199308, 2602182, 3729311, 62939, 591382, 62574, 56891, 76941, 1843209});
        // prop-decal (56533: decal over diffuse, no holes)
        like(56533, {1769168, 72113, 296769, 224639, 232535, 87282, 2600238, 1634311, 107076, 543348, 1377608, 1792621, 2406932,
                     2199307, 71921, 73707, 296818, 74921, 230219, 82375, 230575, 603637});
        // prop-decal + holes (69623)
        like(69623, {70414, 76225, 76732, 1634312, 231929, 71959, 62169, 509092, 977433, 88808, 79639, 85101});
        // 2026-11-18 (Janthir Syntri's dead firs 3398905 / 3413450 drew their branch cards as black planes): the rows below
        // put texture-cutout shaders on 19910, which never clips. The AMATs' own prepass says which discard by a texture
        // (`gw2dat_cli amat`: prepassTextureCutout); those go to the same row with holes (69623's rule: discard where
        // saturate(2 diffuse.a) - 0.5 < 0, shine from saturate(2 diffuse.a - 1)). UNPROVEN that the prepass texture is the
        // diffuse alpha for every id; it is for 3374291's branch cards.
        auto likeHoles = [&t](uint32_t rep, std::vector<uint32_t> ids) {
            for (size_t k = 0; k < t.size(); ++k)
                for (uint32_t id : t[k].amats)
                    if (id == rep) {
                        ShaderProfile p = t[k].profile;
                        p.diffuseAlpha = AlphaUse::HolesAndShine;
                        p.clips = true;
                        t.push_back({std::move(ids), p, ProfileSource::Alias, rep});
                        return;
                    }
        };
        // prop-decal, decal x decalmask.R (19910); 2577377 / 2602180: the hi-res body (B35-HR, CastlemistCensusR5.cs)
        like(19910, {2597284, 60713, 871023, 3584637, 930324, 2577377});
        likeHoles(19910, {930313, 931317, 2602180});   // prepassTextureCutout (read 2026-11-18)
        // census merge 2026-11-08: r8's shared:hi-res GGX deferrals on the same row (B35-HR stand-ins of batch 55, the HR + L-RISE
        // baked 2602183 / 3376102 of batch 54, B52-PBR 2577380 / 2602184 of batch 52); their deltas (detail / vertex normals, vertex
        // tint, transmit, rough curve, fademod) are not mapped
        like(19910, {3006040, 3006089, 3376887, 3378912, 60285, 2603183});
        // prepassTextureCutout (read 2026-11-18): 3374291 is the dead firs' branch cards; census phase 3: 2581993's HR body
        // (its B46 crystal layer not ported)
        likeHoles(19910, {2599733, 3374291, 2602183, 3376102, 2577380, 2602184, 2581993});
        // prop-decal, mask (69887)
        like(69887, {230370, 1792439});
        // prop-decal, the decal's glow above half (57806)
        like(57806, {106926, 2351554, 2162706});
        // decal-glow (57131)
        like(57131, {3630158, 2256362, 3821267, 3821143, 1676792});
        // subsurface-decal (19093)
        like(19093, {1947428, 1876410, 2140536, 57857, 68228, 70720, 3429089});
        // prop-projector (77238); + holes (512093)
        like(77238, {2414079, 3413451, 3720044, 3597277, 512153, 1790716, 3670007, 2141415, 969067, 1792622});
        like(512093, {512070});
        // legacy-spec clip (13361); the glow-gate clip (14165)
        like(13361, {456739, 454341, 3772372, 3734392, 1964184, 1876407, 1876405, 2069371, 1915263, 1999169, 1983557});
        like(14165, {2069369});
        // legacy-untagged (185120: forward, opacity t2)
        like(185120, {2643041, 3100969, 3100416, 189639, 288244, 288250});
        // armor-mask (2449347) / armor-mask-noglowA (1171332)
        like(2449347, {3645684, 2314033, 2779157, 2260301, 2578478, 2061917, 2211951, 2348194, 2261351, 2229201, 3699729, 1876850});
        like(1171332, {1999113, 1673255, 1373067, 2332296, 1507436, 1997145, 1171314, 1699136});
    }
    const size_t r6Begin = t.size();
#include "shader_profiles_census_r6.inc"   // AMAT census r6 (batches 38-43)
    for (size_t k = r6Begin; k < t.size(); ++k) t[k].source = ProfileSource::Alias;   // routed copies, no ref AMAT named
    const size_t r8Begin = t.size();
    // AMAT census r8 (batches 51-55, ps read 2026-11-07; amat_census/integrate_r8.md): lit models routed onto the profile their
    // spec names; the listed deltas are not mapped. prop-lit: 186796 (72583 + difade hole scale, 2 modxcol, 0.855 shine),
    // 2190886 (+ the sequential 2-channel dye and a dyed emission). prop-lit-noclip: 54904 (+ a masked perturb and a local fog),
    // 2038682 (23508 form + the flowed load-in clip and a glow). prop-glow-alpha (43833): 1493446 (scrolled base / perturb),
    // 1983466 (+ a perturbed emission). weapon-spec (3423592): 3146337, 2236646, 3436620 (uv slot / max-glow / detail options).
    // prop-projector (512112, clip): 512071 (+ a night glow).
    t.push_back({{186796, 2190886}, make("prop-lit", AlphaUse::HolesAndShine, true)});
    t.push_back({{54904, 2038682}, make("prop-lit-noclip", AlphaUse::Shine, false)});
    t.push_back({{1493446, 1983466}, make("prop-glow-alpha", AlphaUse::Glow, false)});
    {
        ShaderProfile p = make("weapon-spec", AlphaUse::HolesAndShine, true);
        p.specLayer = SpecLayer::GlossInAlpha;
        p.glowOnUv2MaskOnUv0 = true;
        t.push_back({{3146337, 2236646, 3436620}, p});
        ShaderProfile q = make("prop-projector", AlphaUse::HolesAndShine, false);
        q.projectorRole = "projector";
        q.clips = true;
        t.push_back({{512071}, q});
    }
    for (size_t k = r8Begin; k < t.size(); ++k) t[k].source = ProfileSource::Signature;

    // AMAT census round r2 (batches 16-20, ps read 2026-11-07; amat_census/integrate_r2.md): identical or settings-only twins take
    // the read AMAT's row (alias, read). Their extra terms (cutouts x diffade, glows, second layers) are listed in the ledger, not mapped.
    {
        static const uint32_t r2[][2] = {
            {3239888, 23497}, {75333, 77876}, {79172, 69623},                                       // batch 16
            {60383, 21471}, {90263, 21471}, {230429, 16104}, {106577, 74121}, {88795, 16104},       // batch 17
            {228712, 16104}, {1895856, 16104}, {2591623, 23408}, {2592233, 19116},
            {665426, 44709}, {3711720, 44709}, {2198765, 44709}, {86688, 49659}, {63795, 23496},   // batch 18
            {1915265, 19093}, {18917, 19093}, {1726793, 19093}, {2289696, 19093}, {2248096, 2314655}, // batch 19
            {2977355, 561567}, {56852, 57131}, {665508, 57131}, {3135701, 57131}, {2596393, 57131},
            {1261260, 835943},
            {1009058, 709206}, {1821458, 709206}, {3707490, 592660}, {2174880, 47396},             // batch 20
            {575930, 57131}, {3674494, 57131}, {2082796, 57131}, {515671, 54632}, {106525, 54632}, {60237, 54632},
        };
        for (const auto& a : r2)
            for (Entry& e : t)
                if (std::find(e.amats.begin(), e.amats.end(), a[1]) != e.amats.end()) {
                    e.amats.push_back(a[0]);
                    e.aliasIds.push_back({a[0], a[1]});
                    break;
                }
    }
    return t;
}

const std::vector<Entry>& table() {
    static const std::vector<Entry> t = build_table();
    return t;
}

/// The legacy-untagged trait: SrcAlpha/InvSrcAlpha RGB factors (bits 12 and 16).
bool is_src_alpha_blend(uint64_t renderState) {
    return ((renderState >> 12) & 0xF) == 5 && ((renderState >> 16) & 0xF) == 6;
}

}  // namespace

std::vector<uint32_t> all_profile_amats() {
    std::vector<uint32_t> ids;
    for (const Entry& e : table()) ids.insert(ids.end(), e.amats.begin(), e.amats.end());
    return ids;
}

const ShaderProfile& default_profile() {
    static const ShaderProfile p = [] {
        ShaderProfile d;
        d.name = "default";
        return d;
    }();
    return p;
}

const ShaderProfile& default_cutout_profile() {
    static const ShaderProfile p = [] {
        ShaderProfile d = default_profile();
        d.clips = true;
        return d;
    }();
    return p;
}

namespace {

/// Per AMAT id, the provenance of its FIRST table row (the one profile_for returns).
struct IdProv {
    const Entry* entry = nullptr;
    ProfileSource source = ProfileSource::Read;
    uint32_t aliasOf = 0;
};

const std::unordered_map<uint32_t, IdProv>& id_index() {
    static const std::unordered_map<uint32_t, IdProv> m = [] {
        std::unordered_map<uint32_t, IdProv> r;
        for (const Entry& e : table())
            for (uint32_t id : e.amats) {
                if (id == 0 || r.count(id)) continue;
                IdProv p{&e, e.source, e.aliasOf};
                for (const auto& [a, ref] : e.aliasIds)
                    if (a == id) { p.source = ProfileSource::Alias; p.aliasOf = ref; break; }
                r.emplace(id, p);
            }
        return r;
    }();
    return m;
}

const ShaderProfile* legacy_untagged_row() {
    for (const Entry& e : table())
        if (e.profile.name == "legacy-untagged") return &e.profile;
    return nullptr;
}

}  // namespace

namespace {
/// WP08: amat_twins.json (psHash -> the one tabled AMAT with that pixel shader; the ids tabled anywhere), read once.
/// $CASTLEMIST_AMAT_TWINS overrides; otherwise amat_twins.json beside the exe (the release package puts it
/// there), then the source tree's copy when the build names one; no file = no twins.
struct TwinTable {
    std::unordered_map<uint64_t, uint32_t> byHash;
    std::unordered_map<uint32_t, bool> tabled;
};
std::filesystem::path exe_side_twins() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::filesystem::path(buf).parent_path() / L"amat_twins.json";
#else
    return {};
#endif
}
const TwinTable& twin_table() {
    static const TwinTable t = [] {
        TwinTable r;
        std::vector<std::filesystem::path> paths;
        const char* env = std::getenv("CASTLEMIST_AMAT_TWINS");
        if (env && *env) {
            paths.emplace_back(env);
        } else {
            if (auto p = exe_side_twins(); !p.empty()) paths.push_back(std::move(p));
#ifdef CASTLEMIST_AMAT_TWINS_JSON
            paths.emplace_back(CASTLEMIST_AMAT_TWINS_JSON);
#endif
        }
        std::ifstream in;
        for (const auto& p : paths) {
            in.open(p, std::ios::binary);
            if (in.is_open()) break;
            in.clear();
        }
        if (!in.is_open()) return r;
        const nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
        if (j.is_discarded() || !j.is_object()) return r;
        if (j.contains("tabled") && j["tabled"].is_array())
            for (const auto& v : j["tabled"]) if (v.is_number_unsigned()) r.tabled[v.get<uint32_t>()] = true;
        if (j.contains("twins") && j["twins"].is_object())
            for (const auto& [h, v] : j["twins"].items())
                if (v.is_object() && v.contains("amat") && v["amat"].is_number_unsigned())
                    r.byHash[std::strtoull(h.c_str(), nullptr, 16)] = v["amat"].get<uint32_t>();
        return r;
    }();
    return t;
}
}  // namespace

ProfileMatch profile_match(const ModelMaterialCPU& mat, uint64_t renderState) {
    ProfileMatch m;
    if (mat.materialFile != 0) {
        const auto& idx = id_index();
        const auto it = idx.find(mat.materialFile);
        if (it != idx.end()) {
            m.p = &it->second.entry->profile;
            m.how = ProfileMatch::How::ById;
            m.source = it->second.source;
            m.aliasOf = it->second.aliasOf;
            return m;
        }
    }
    if (mat.materialId == 0 && mat.materialFlags == 0 && is_src_alpha_blend(renderState)) {
        bool allEmpty = true;
        for (const auto& x : mat.extraTextures)
            if (!x.role.empty()) { allEmpty = false; break; }
        if (allEmpty)
            if (const ShaderProfile* lu = legacy_untagged_row()) {
                m.p = lu;
                m.how = ProfileMatch::How::ByTrait;
                m.source = ProfileSource::Signature;
                return m;
            }
    }
    // WP08: a twin of an AMAT with a row, after the id rows and the legacy-untagged trait (id > trait > twin > default).
    // An AMAT the Unity side tables by id keeps its own handling.
    if (mat.materialFile != 0 && mat.recipe && mat.recipe->psHash) {
        const TwinTable& tw = twin_table();
        const auto th = tw.byHash.find(mat.recipe->psHash);
        if (th != tw.byHash.end() && !tw.tabled.count(mat.materialFile)) {
            const auto& idx = id_index();
            const auto ti = idx.find(th->second);
            if (ti != idx.end()) {
                m.p = &ti->second.entry->profile;
                m.how = ProfileMatch::How::ByTwin;
                m.source = ti->second.source;
                m.aliasOf = th->second;
                return m;
            }
        }
    }
    m.p = mat.shaderDiscards ? &default_cutout_profile() : &default_profile();
    m.how = mat.shaderDiscards ? ProfileMatch::How::DefaultCutout : ProfileMatch::How::Default;
    // Opt-in only (set_use_derived_profiles): the gated derived fields on the default row, still named "default".
    if (use_derived_profiles() && mat.recipe) {
        const DerivedProfile d = derive_profile(*mat.recipe);
        if (d.derivable) m.p = &gated_profile(*m.p, d);
    }
    return m;
}

const ShaderProfile& profile_for(const ModelMaterialCPU& mat, uint64_t renderState) {
    return *profile_match(mat, renderState).p;
}

std::vector<ProfileRow> profile_table_rows() {
    std::vector<ProfileRow> rows;
    for (const Entry& e : table()) {
        // The row's own ids first, then each r2 twin appended to it as its own Alias row.
        ProfileRow r{{}, e.profile, e.source, e.aliasOf};
        std::vector<ProfileRow> twins;
        for (uint32_t id : e.amats) {
            const auto it = std::find_if(e.aliasIds.begin(), e.aliasIds.end(),
                                         [id](const auto& a) { return a.first == id; });
            if (it == e.aliasIds.end()) r.amats.push_back(id);
            else twins.push_back({{id}, e.profile, ProfileSource::Alias, it->second});
        }
        if (!r.amats.empty()) rows.push_back(std::move(r));
        for (ProfileRow& t : twins) rows.push_back(std::move(t));
    }
    return rows;
}

bool profile_source_of(uint32_t amat, ProfileSource& source, uint32_t& aliasOf) {
    const auto& idx = id_index();
    const auto it = idx.find(amat);
    if (it == idx.end()) return false;
    source = it->second.source;
    aliasOf = it->second.aliasOf;
    return true;
}

const char* profile_source_name(ProfileSource s) {
    switch (s) {
        case ProfileSource::Read: return "read";
        case ProfileSource::Alias: return "alias";
        case ProfileSource::Signature: return "signature";
    }
    return "?";
}

const char* profile_how_name(ProfileMatch::How h) {
    switch (h) {
        case ProfileMatch::How::ById: return "id";
        case ProfileMatch::How::ByTrait: return "trait";
        case ProfileMatch::How::DefaultCutout: return "defaultCutout";
        case ProfileMatch::How::Default: return "default";
        case ProfileMatch::How::ByTwin: return "twin";
    }
    return "?";
}

const char* field_diff_kind_name(FieldDiff::Kind k) {
    switch (k) {
        case FieldDiff::Kind::Agree: return "agree";
        case FieldDiff::Kind::DerivedSuperset: return "derivedSuperset";
        case FieldDiff::Kind::Conflict: return "conflict";
        case FieldDiff::Kind::NotDerivable: return "notDerivable";
    }
    return "?";
}

// ---- printing ---------------------------------------------------------------------------------

namespace {

const char* alpha_name(AlphaUse a) {
    switch (a) {
        case AlphaUse::HolesAndShine: return "HolesAndShine";
        case AlphaUse::Shine: return "Shine";
        case AlphaUse::ReflectionOnly: return "ReflectionOnly";
        case AlphaUse::Intensity: return "Intensity";
        case AlphaUse::Opacity: return "Opacity";
        case AlphaUse::OpacityAndGlow: return "OpacityAndGlow";
        case AlphaUse::InteriorWeight: return "InteriorWeight";
        case AlphaUse::Glow: return "Glow";
        case AlphaUse::Unused: return "Unused";
    }
    return "?";
}
const char* channel_name(Channel c) {
    switch (c) {
        case Channel::None: return "None";
        case Channel::R: return "R";
        case Channel::G: return "G";
        case Channel::B: return "B";
        case Channel::A: return "A";
    }
    return "?";
}
const char* spec_name(SpecLayer s) {
    switch (s) {
        case SpecLayer::None: return "None";
        case SpecLayer::GlossInAlpha: return "GlossInAlpha";
        case SpecLayer::ExponentInAlpha: return "ExponentInAlpha";
        case SpecLayer::ExponentConstant: return "ExponentConstant";
    }
    return "?";
}
const char* decal_mode_name(DecalMode d) {
    switch (d) {
        case DecalMode::None: return "None";
        case DecalMode::DecalOverDiffuse: return "DecalOverDiffuse";
        case DecalMode::DiffuseOverDecal: return "DiffuseOverDecal";
    }
    return "?";
}
const char* decal_glow_name(DecalGlow d) {
    switch (d) {
        case DecalGlow::None: return "None";
        case DecalGlow::BelowHalf: return "BelowHalf";
        case DecalGlow::AboveHalf: return "AboveHalf";
    }
    return "?";
}
const char* cutout_channels_name(CutoutChannels c) { return c == CutoutChannels::R ? "R" : "RxA"; }
std::string b(bool v) { return v ? "true" : "false"; }
char rgba(int c) { return "rgba"[c & 3]; }

}  // namespace

const std::vector<std::string>& profile_field_names() {
    static const std::vector<std::string> n = {
        "name", "supported", "clips", "diffuseAlpha", "maskMetal", "maskGloss", "maskSheen", "maskGlow",
        "maskGlowGate", "maskRole", "maskTintsReflection", "specLayer", "opacityTexture", "premultiplyRgbByAlpha",
        "glowOnUv2MaskOnUv0", "animatedGlowLayers", "decalMode", "decalMaskRole", "decalMaskChannel", "decalGlow",
        "decalParallax", "maskSpecular", "cutoutRole", "cutoutChannels", "baseColorRole", "diffuseUse",
        "opacityRole", "opacityChannel", "rimRampRole", "rimMaskChannel", "unlit", "assumeAdditive",
        "interiorRole", "projectorRole",
        "envScalar"};
    return n;
}

std::string profile_field_value(const ShaderProfile& p, const std::string& f) {
    if (f == "name") return p.name;
    if (f == "supported") return b(p.supported);
    if (f == "clips") return b(p.clips);
    if (f == "diffuseAlpha") return alpha_name(p.diffuseAlpha);
    if (f == "maskMetal") return channel_name(p.maskMetal);
    if (f == "maskGloss") return channel_name(p.maskGloss);
    if (f == "maskSheen") return channel_name(p.maskSheen);
    if (f == "maskGlow") return channel_name(p.maskGlow);
    if (f == "maskGlowGate") return channel_name(p.maskGlowGate);
    if (f == "maskRole") return p.maskRole;
    if (f == "maskTintsReflection") return channel_name(p.maskTintsReflection);
    if (f == "specLayer") return spec_name(p.specLayer);
    if (f == "opacityTexture") return std::to_string(p.opacityTexture);
    if (f == "premultiplyRgbByAlpha") return b(p.premultiplyRgbByAlpha);
    if (f == "glowOnUv2MaskOnUv0") return b(p.glowOnUv2MaskOnUv0);
    if (f == "animatedGlowLayers") return b(p.animatedGlowLayers);
    if (f == "decalMode") return decal_mode_name(p.decalMode);
    if (f == "decalMaskRole") return p.decalMaskRole;
    if (f == "decalMaskChannel") return channel_name(p.decalMaskChannel);
    if (f == "decalGlow") return decal_glow_name(p.decalGlow);
    if (f == "decalParallax") return b(p.decalParallax);
    if (f == "maskSpecular") return channel_name(p.maskSpecular);
    if (f == "cutoutRole") return p.cutoutRole;
    if (f == "cutoutChannels") return cutout_channels_name(p.cutoutChannels);
    if (f == "baseColorRole") return p.baseColorRole;
    if (f == "diffuseUse") return p.diffuseUse;
    if (f == "opacityRole") return p.opacityRole;
    if (f == "opacityChannel") return channel_name(p.opacityChannel);
    if (f == "rimRampRole") return p.rimRampRole;
    if (f == "rimMaskChannel") return channel_name(p.rimMaskChannel);
    if (f == "unlit") return b(p.unlit);
    if (f == "assumeAdditive") return b(p.assumeAdditive);
    if (f == "interiorRole") return p.interiorRole;
    if (f == "projectorRole") return p.projectorRole;
    return "?";
}

bool table_env_scalar(const ShaderProfile& p, uint32_t amat) {
    return p.maskTintsReflection != Channel::None || amat == 3576632 || amat == 3576633 || amat == 3121869;
}

// ---- derivation -------------------------------------------------------------------------------

bool DerivedProfile::is_known(const std::string& field) const {
    return std::find(known.begin(), known.end(), field) != known.end();
}

namespace {

using castlemist::extract::RecipeSampler;
using castlemist::extract::ShaderRecipe;

bool has_use(const RecipeSampler& s, int ch, const char* use) {
    const auto& u = s.channels[size_t(ch)].uses;
    return std::find(u.begin(), u.end(), use) != u.end();
}
bool channel_read(const RecipeSampler& s, int ch) { return !s.channels[size_t(ch)].uses.empty(); }
bool is_material(const RecipeSampler& s) { return s.global.empty() && s.textureIndex >= 0 && s.textureIndex < 33; }

void know(DerivedProfile& d, const char* field, std::string evidence) {
    if (!d.is_known(field)) d.known.push_back(field);
    d.evidence.emplace_back(field, std::move(evidence));
}

}  // namespace

DerivedProfile derive_profile(const ModelMaterialCPU& mat) {
    if (!mat.recipe) {
        DerivedProfile d;
        d.profile = default_profile();
        return d;
    }
    return derive_profile(*mat.recipe);
}

DerivedProfile derive_profile(const ShaderRecipe& r) {
    DerivedProfile d;
    d.profile = default_profile();
    d.profile.name = "derived";
    if (r.psIndex < 0 || !r.decoded) return d;
    d.derivable = true;

    // Roles: every material sampler must have one for the role-named fields.
    const RecipeSampler* diffuse = nullptr;
    bool rolesKnown = true;
    for (const RecipeSampler& s : r.samplers) {
        if (!is_material(s)) continue;
        if (s.role.empty()) rolesKnown = false;
        if (s.role == "diffuse" && !diffuse) diffuse = &s;
    }

    // supported: the PS decoded (name and supported are scored apart by the audit).
    know(d, "supported", "colour ps " + std::to_string(r.psIndex) + " decoded");

    // clips / cutoutRole: texture discards (colour pass or a normal prepass), by the role of their texture leaf.
    {
        bool diffuseHole = false, unknownRole = false;
        std::string cutRole, clipEv, cutEv;
        int cutChannel = -1;
        for (const auto& x : r.discard) {
            if (x.kind != "texture") continue;
            const std::string ev = x.pass + " discard t" + std::to_string(x.slot) + "." + rgba(x.channel) +
                                   (x.curve.empty() ? "" : " " + x.curve) + (x.role.empty() ? "" : " (" + x.role + ")");
            // The recipe names one texture leaf per discard; 53858's `cutout.r x sat(2 diffuse.a) - 0.5 < 0` names
            // the cutout, so the diffuse alpha is also looked for in the condition itself.
            const bool diffuseInExpr =
                diffuse && x.expr.find("t" + std::to_string(diffuse->slot) + ".w") != std::string::npos;
            if ((x.role == "diffuse" && x.channel == 3) || diffuseInExpr) {
                if (!diffuseHole) clipEv = ev + (x.role == "diffuse" ? "" : ", diffuse.a in the condition");
                diffuseHole = true;
            }
            if (x.role.empty()) {
                unknownRole = true;
            } else if (x.role != "diffuse" && cutRole.empty()) {
                // the colour pass's discards are listed first by the recipe
                cutRole = x.role;
                cutChannel = x.channel;
                cutEv = ev;
            }
        }
        if (diffuseHole) {
            d.profile.clips = true;
            know(d, "clips", clipEv);
        } else if (diffuse && !unknownRole) {
            d.profile.clips = false;
            know(d, "clips", "no texture discard on diffuse.a");
        }
        if (!cutRole.empty()) {
            d.profile.cutoutRole = cutRole;
            know(d, "cutoutRole", cutEv);
            if (cutChannel == 0) {
                d.profile.cutoutChannels = CutoutChannels::R;
                know(d, "cutoutChannels", std::string("single leaf .") + rgba(cutChannel));
            }
        } else if (rolesKnown && !unknownRole) {
            know(d, "cutoutRole", "no texture discard on another layer");
        }
    }

    // diffuseAlpha: the recipe's classification of the diffuse role's alpha.
    {
        const std::string& a = r.alpha.diffuseAlpha;
        const bool premul = r.alpha.output == "premultiplied";
        bool ok = true;
        if (premul && (a == "opacity" || a == "opacityAndGlow" || a == "glow")) d.profile.diffuseAlpha = AlphaUse::Intensity;
        else if (a == "holesAndShine") d.profile.diffuseAlpha = AlphaUse::HolesAndShine;
        else if (a == "holes") d.profile.diffuseAlpha = AlphaUse::Unused;   // the alpha only cuts (clips carries it)
        else if (a == "shine") d.profile.diffuseAlpha = AlphaUse::Shine;
        else if (a == "opacity") d.profile.diffuseAlpha = AlphaUse::Opacity;
        else if (a == "opacityAndGlow") d.profile.diffuseAlpha = AlphaUse::OpacityAndGlow;
        else if (a == "glow") d.profile.diffuseAlpha = AlphaUse::Glow;
        else if (a == "unused") d.profile.diffuseAlpha = AlphaUse::Unused;
        else ok = false;   // lit (no idiom), mixed, unknown
        if (ok) {
            std::string curves;
            for (const auto& c : r.alpha.curves) curves += (curves.empty() ? " " : ",") + c;
            know(d, "diffuseAlpha", "diffuse.a " + a + curves + (premul ? ", output premultiplied" : ""));
        }
    }

    // unlit: no lit addend in o0.rgb, every addend classified.
    if (r.lighting.unclassifiedAddends == 0 && !r.lighting.expansionCapped) {
        d.profile.unlit = !r.lighting.lit;
        know(d, "unlit", std::to_string(r.lighting.litAddends) + " lit / " + std::to_string(r.lighting.unlitAddends) +
                             " unlit addends");
    }

    // premultiplyRgbByAlpha: the output alpha also scales the rgb.
    if (r.alpha.output != "unknown") {
        d.profile.premultiplyRgbByAlpha = r.alpha.output == "premultiplied";
        know(d, "premultiplyRgbByAlpha", "alpha output " + r.alpha.output);
    }

    // opacityTexture: material texture index 2, channel R, reaching the output alpha (legacy-untagged).
    {
        bool found = false;
        for (const RecipeSampler& s : r.samplers)
            if (is_material(s) && s.textureIndex == 2 && s.role != "diffuse" && has_use(s, 0, "opacity")) found = true;
        d.profile.opacityTexture = found ? 2 : -1;
        know(d, "opacityTexture", found ? "texture index 2 .r reaches the output alpha" : "no texture index 2 .r opacity");
    }

    // opacityRole / opacityChannel: another layer's channel reaching the output alpha.
    if (rolesKnown) {
        for (const RecipeSampler& s : r.samplers) {
            if (!is_material(s) || s.role == "diffuse" || s.textureIndex == 2) continue;
            for (int c = 0; c < 4 && d.profile.opacityRole.empty(); ++c)
                if (has_use(s, c, "opacity")) {
                    d.profile.opacityRole = s.role;
                    d.profile.opacityChannel = static_cast<Channel>(c);
                }
        }
        const std::string ev = d.profile.opacityRole.empty()
                                   ? std::string("no other layer reaches the output alpha")
                                   : d.profile.opacityRole + "." + rgba(int(d.profile.opacityChannel)) +
                                         " reaches the output alpha";
        know(d, "opacityRole", ev);
        know(d, "opacityChannel", ev);
    }

    // decalMode: a `decal` layer whose alpha weighs it in.
    if (rolesKnown) {
        const RecipeSampler* decal = nullptr;
        for (const RecipeSampler& s : r.samplers)
            if (is_material(s) && s.role == "decal" && channel_read(s, 3)) { decal = &s; break; }
        if (!decal) {
            d.profile.decalMode = DecalMode::None;
            know(d, "decalMode", "no decal layer alpha read");
        } else {
            bool sat2 = false;
            for (const auto& c : decal->channels[3].curves)
                if (c.find("sat(2a)") != std::string::npos) sat2 = true;
            d.profile.decalMode = sat2 ? DecalMode::DecalOverDiffuse : DecalMode::DiffuseOverDecal;
            know(d, "decalMode", std::string("decal.a ") + (sat2 ? "sat(2a) coverage" : "raw coverage"));
        }
    }

    // projectorRole: a `projector` layer is read.
    if (rolesKnown) {
        bool proj = false;
        for (const RecipeSampler& s : r.samplers)
            if (is_material(s) && s.role == "projector")
                for (int c = 0; c < 4; ++c) proj = proj || channel_read(s, c);
        d.profile.projectorRole = proj ? "projector" : "";
        know(d, "projectorRole", proj ? "projector layer read" : "no projector layer read");
    }

    // envScalar (pseudo-field): the PS reads envcr's x only.
    for (const auto& u : r.uniforms)
        if (u.name == "envcr" && u.stage == 1) {
            d.envScalar = u.components == "x";
            know(d, "envScalar", "envcr reads ." + u.components);
            break;
        }
    return d;
}

std::vector<FieldDiff> diff_profiles(const ShaderProfile& table, const DerivedProfile& derived, bool tableEnvScalar) {
    std::vector<FieldDiff> out;
    for (const std::string& f : profile_field_names()) {
        FieldDiff fd;
        fd.field = f;
        fd.table = f == "envScalar" ? b(tableEnvScalar) : profile_field_value(table, f);
        if (f == "name" || !derived.derivable || !derived.is_known(f)) {
            fd.kind = FieldDiff::Kind::NotDerivable;
            out.push_back(std::move(fd));
            continue;
        }
        fd.derived = f == "envScalar" ? b(derived.envScalar) : profile_field_value(derived.profile, f);
        if (fd.table == fd.derived) {
            fd.kind = FieldDiff::Kind::Agree;
        } else if (f == "diffuseAlpha" &&
                   ((fd.derived == "HolesAndShine" && fd.table == "Shine" && table.clips) ||
                    (fd.derived == "OpacityAndGlow" && (fd.table == "Opacity" || fd.table == "Glow")))) {
            fd.kind = FieldDiff::Kind::DerivedSuperset;   // the row's use plus more (1261260: holes + opacity + shine)
        } else {
            fd.kind = FieldDiff::Kind::Conflict;
        }
        out.push_back(std::move(fd));
    }
    return out;
}

// ---- gated use --------------------------------------------------------------------------------

const std::vector<std::string>& derived_gate_fields() {
    // Decided by the WP04 audit (docs/superpowers/plans/wp04-audit.md, 2026-11-19): zero Read-tier conflicts on
    // Lowland Shore 3414888 and Janthir Syntri 3415804 (real tokens and roles) and in the tabled audit, and at
    // least 20 Read-tier AMATs settling the field. envScalar: 0 conflicts over 6 + 38 Read AMATs (it replaces the
    // three hardcoded ids, which all derive it); projectorRole: 0 conflicts over 134 Read AMATs.
    static const std::vector<std::string> g = {"envScalar", "projectorRole"};
    return g;
}

namespace {
std::atomic<bool> g_useDerived{false};
std::mutex g_internMutex;
std::map<std::string, std::unique_ptr<ShaderProfile>> g_interned;

bool gated(const std::string& f) {
    const auto& g = derived_gate_fields();
    return std::find(g.begin(), g.end(), f) != g.end();
}
}  // namespace

void set_use_derived_profiles(bool on) { g_useDerived = on; }
bool use_derived_profiles() { return g_useDerived; }

const ShaderProfile& gated_profile(const ShaderProfile& base, const DerivedProfile& d) {
    ShaderProfile p = base;
    std::string key = base.name + (base.clips ? "+clips" : "");
    for (const std::string& f : profile_field_names()) {
        if (f == "name" || f == "supported" || f == "envScalar" || !gated(f) || !d.is_known(f)) continue;
        key += "|" + f + "=" + profile_field_value(d.profile, f);
        if (f == "clips") p.clips = d.profile.clips;
        else if (f == "diffuseAlpha") p.diffuseAlpha = d.profile.diffuseAlpha;
        else if (f == "cutoutRole") p.cutoutRole = d.profile.cutoutRole;
        else if (f == "cutoutChannels") p.cutoutChannels = d.profile.cutoutChannels;
        else if (f == "unlit") p.unlit = d.profile.unlit;
        else if (f == "premultiplyRgbByAlpha") p.premultiplyRgbByAlpha = d.profile.premultiplyRgbByAlpha;
        else if (f == "opacityTexture") p.opacityTexture = d.profile.opacityTexture;
        else if (f == "opacityRole") p.opacityRole = d.profile.opacityRole;
        else if (f == "opacityChannel") p.opacityChannel = d.profile.opacityChannel;
        else if (f == "decalMode") p.decalMode = d.profile.decalMode;
        else if (f == "projectorRole") p.projectorRole = d.profile.projectorRole;
    }
    std::lock_guard<std::mutex> lk(g_internMutex);
    auto& slot = g_interned[key];
    if (!slot) slot = std::make_unique<ShaderProfile>(std::move(p));
    return *slot;
}

nlohmann::json derived_profile_json(const DerivedProfile& d, const ShaderProfile& used, bool usedEnvScalar) {
    nlohmann::json fields = nlohmann::json::object(), evidence = nlohmann::json::object(),
                   gatedList = nlohmann::json::array(), differs = nlohmann::json::object();
    for (const std::string& f : profile_field_names()) {
        if (!d.derivable || !d.is_known(f)) continue;
        const std::string v = f == "envScalar" ? b(d.envScalar) : profile_field_value(d.profile, f);
        fields[f] = v;
        const bool g = gated(f);
        if (g) gatedList.push_back(f);
        const std::string u = f == "envScalar" ? b(usedEnvScalar) : profile_field_value(used, f);
        if (u != v && f != "supported") differs[f] = {{"used", u}, {"derived", v}, {"gated", g}};
    }
    for (const auto& [f, e] : d.evidence) evidence[f] = e;
    return {{"derivable", d.derivable}, {"fields", std::move(fields)}, {"evidence", std::move(evidence)},
            {"gated", std::move(gatedList)}, {"differs", std::move(differs)}};
}

}  // namespace castlemist::exportgltf
