// AMAT census round r6 (batches 38-43; amat_census/read/batch_NN.md, ps read 2026-11-07; ledger integrate_r6.md): lit-model
// AMATs routed onto the read profile their pixel shader varies. Included by build_table() in shader_profiles.cpp (after the
// hand-read rows, so every id here is new to the table). Each row names the read body; the variant's own extras (glows, second
// decals and mods, perturbs, dyes, ripples, night glows) are listed per group in the ledger and are not mapped.
{
    // prop-lit (HolesAndShine, clips): the light-buffer prop body with the sat(2 D.a) < 0.5 discard (forward ones: a = sat(2 D.a)
    // discarded below AlphaRef, as 58246 / 196993)
    t.push_back({{575994, 792482, 2508621,                                   // batch 38: 958b (+ perturbed glow), 04c8 (1009180 body), c71a
                  69943, 865441, 1018779, 1761636, 3711640,                 // batch 39: 20f6, 5eef, 5d34 (cutout G: not mapped), 1fe2, 7e1b (SSS)
                  47100, 13842,                                             // batch 40: a1cc, 1cb7 (31327 BK body)
                  58739, 195091, 194695, 191528, 189993, 579378, 197644, 1255474, 1262251, 506618,   // batch 41: FWD (196993 / 58246)
                  3376886, 69851, 82246, 72160, 88458,                      // batch 41: 309b (19911), f8e9 (20041 + glow)
                  70022, 71904, 77441, 242226, 75727, 564875, 71357, 85295, 230233,   // batch 42 (identical / variants; 230233 FOL + cut)
                  968720, 1341184, 594478, 735915, 605739, 638149, 184994, 190650, 1766917, 3378615,   // batch 43
                  16059, 216949,                                            // batch 43: B43-ICE mode 2 (Unity _R6Lit 610)
                  15205, 3074830,                                           // census merge: r8's batch 55 ccb8 / 1b04 (mode 2 + rimcol)
                  15973},                                                   // census phase 3: batch 55 43b0 (B43-ICE mode 4, Unity _R6Lit 611)
                 make("prop-lit", AlphaUse::HolesAndShine, true)});
    // prop-lit-noclip (Shine)
    t.push_back({{1999473, 60662, 233217, 90875, 2281827, 2597755, 2577379, 2602181, 2453942,   // batch 38
                  228713, 88794, 88719, 56725, 76889, 106486, 519119,      // batch 39 (88794 / 88719: + the rimcp rim)
                  13863, 16082, 32210, 44688,                               // batch 40: 31327 BK body without the clip
                  56918, 70762, 70935, 74714, 74987, 79204, 58653, 515635, 1213418, 87932,   // batch 42
                  544830, 870840, 83225, 835820},                           // batch 43
                 make("prop-lit-noclip", AlphaUse::Shine, false)});
    {
        // prop-decal (DecalOverDiffuse)
        ShaderProfile p = make("prop-decal", AlphaUse::Shine, false);
        p.decalMode = DecalMode::DecalOverDiffuse;
        t.push_back({{740089, 86707, 968814, 74309, 71630, 74890, 740432, 1999514, 60350, 88051,   // batch 39 (60350: SSS + decal)
                      3576621, 3187546, 3189062, 60349, 75080, 339282,                         // batch 40 (B40-PTRBDECAL perturb: not mapped)
                      70595, 75405, 74182, 76279, 87971, 73227, 835853, 80916, 79783,          // batch 42
                      233496, 1792821, 529834},                                                // batch 43
                     p});
        // 57806's decal glow (AboveHalf)
        ShaderProfile g = p;
        g.decalGlow = DecalGlow::AboveHalf;
        t.push_back({{60733, 225528, 62275, 88147}, g});                     // batch 38 49d2, batch 42 edf6, batch 40 af46 / 2708
        // 69887's masked form (mask.R, spec x mask.B)
        ShaderProfile m = p;
        m.decalMaskRole = "mask";
        m.decalMaskChannel = Channel::R;
        m.maskSpecular = Channel::B;
        t.push_back({{456412}, m});                                          // batch 43 e8cd (identical)
        // 60530's blend.G
        m.maskSpecular = Channel::None;
        m.decalMaskRole = "blend";
        m.decalMaskChannel = Channel::G;
        t.push_back({{62511}, m});                                           // batch 39 957c
        // 69623's holes form
        ShaderProfile h = p;
        h.diffuseAlpha = AlphaUse::HolesAndShine;
        h.clips = true;
        t.push_back({{72093, 72092, 72816, 54871, 78312, 79391, 1634355}, h});   // batches 42 / 43
    }
    t.push_back({{87781}, make("prop-glow-alpha", AlphaUse::Glow, false)});   // batch 38 f0b8 (69942 x glofade)
    {
        ShaderProfile p = make("prop-cutout", AlphaUse::HolesAndShine, true);
        p.cutoutRole = "cutout";
        p.cutoutChannels = CutoutChannels::R;
        t.push_back({{2440686}, p});                                         // batch 43 1155 (53858, slots moved)
    }
    {
        // legacy-spec, clipping (13361's row): batch 38 80fb / 5564 (+ the B14 ripple and a sequential dye: not mapped)
        ShaderProfile p = make("legacy-spec", AlphaUse::ReflectionOnly, true);
        p.specLayer = SpecLayer::ExponentInAlpha;
        t.push_back({{1895088, 1915262}, p});
    }
    {
        // armor-mask: batch 38 b5ba (+ the B14 ripple on the normal map, a sequential dye and a dyed glow: not mapped)
        ShaderProfile p = make("armor-mask", AlphaUse::HolesAndShine, true);
        p.maskMetal = Channel::R;
        p.maskGloss = Channel::G;
        p.maskSheen = Channel::B;
        p.maskGlow = Channel::A;
        t.push_back({{1876408}, p});
    }
    {
        // prop-projector (77238 family; Unity draws the layer with _R6Proj)
        ShaderProfile p = make("prop-projector", AlphaUse::Shine, false);
        p.projectorRole = "projector";
        t.push_back({{1895281, 2598281,                                      // batch 38 ff3d, 7107
                      1791419, 87326,                                        // batch 39 1a94, b508
                      544085, 2202308, 2250088, 1645242},                    // batch 40 cba8, 8cab, 5d1d, cf3a (triplanar base: not mapped)
                     p});
        ShaderProfile pc = p;
        pc.diffuseAlpha = AlphaUse::HolesAndShine;
        pc.clips = true;
        t.push_back({{512177, 512120, 665434, 1019545, 1019546}, pc});      // batches 39 / 40 (512093 / 69792 + the holes clip)
        // the decal-carrying forms (69634 / 69856 / 512105: decal over the diffuse, then the projector)
        ShaderProfile d = p;
        d.decalMode = DecalMode::DecalOverDiffuse;
        t.push_back({{1836002, 905545, 987174, 2112870,                      // batch 39
                      512105, 526596, 567926, 512092, 512130, 509088, 1011060},   // batch 40
                     d});
        ShaderProfile dc = d;
        dc.diffuseAlpha = AlphaUse::HolesAndShine;
        dc.clips = true;
        t.push_back({{512135, 509089, 512110, 512114}, dc});                // batch 40
    }
}
