// castlemist: the passes of "Castlemist/GW2 Particle", the one shader for every GW2 particle
// (README.md). Built on GW2Core.cginc's declarations and blocks (the pass defines CM_PASS_PARTICLE).
//
// Each _PtcShader value is one family of GW2's particle pixel shaders, transcribed from the AMATs'
// DXBC (gw2dat_cli amat --dump-all + D3DDisassemble, 2026-10-22; the AMATs read are named per
// family; CastlemistMaterials.BuildParticleMaterial picks the family). What every family shares,
// as GW2's particle shaders have it:
//   vertex     GW2's particle vertex is POSITION, NORMAL, COLOR, TEXCOORD0..3. Unity's particle
//              renderer feeds (CastlemistMaterials.ParticleStreams): TEXCOORD0 = (UV, UV2: the
//              flipbook's next frame), TEXCOORD1 = (AnimBlend, StableRandom.xyz). GW2 uv1..uv3:
//              the flipbook shaders read uv1 as the next frame and uv2.x as the frame blend; the
//              fire and flow shaders read uv1 / uv2.x / uv3 as per-particle phases, given here the
//              stable per-particle randoms (rand.xy, rand.z, rand.yz; UNPROVEN: GrCloud's vertex
//              fill not read). _MainTex_ST (the cloud's texCoordRect) maps every UV, as GW2's
//              CPU-built vertices carry the rect
//   soft       smoothstep01(saturate((scene depth - depth) / D)), D = depfade / depdist, else the
//              shaders' literal 17 GW2 units (_DepDist, Unity units; _SoftFade 0 when D is 0)
//   colour     GW2 works in gamma space on an 8-bit target. Here colours multiply in the project's
//              space (a product converts exactly), GW2's x 2 is unity_ColorSpaceDouble, a coverage
//              folded into a colour is a^2.2 in linear projects (CM_PtcCov), and the vertex colour
//              read as a PARAMETER (flow thresholds, step fades) is taken back to gamma (vcG)
//   fog        Unity's fog: to black for additive blends (_AdditiveFog), as GW2's x (1 - fog)
// Families (r = the result written; T = _MainTex, frame-blended with _FrameBlend; vc = vertex colour):
//   0 basic        (no GW2 shader read: a stand-in) r = T x vc, rgb x coverage when the blend's
//                  source factor is One (_AlphaPremultiply)
//   1 soft         fx-soft-additive 19092, 54360, 25489, 43029 (One / InvSrcColor): a = T.a vc.a
//                  soft; rgb = 2 T vc a. _PtcTexAlphaRgb 0 (43029): rgb x vc.a soft only, a = T.a
//   2 premult      fx-premultiplied 20760, 53260 (One / InvSrcAlpha): r = soft (2 T vc.rgb vc.a,
//                  T.a vc.a)
//   3 step         fx-premultiplied 19116, 14196, 48767 (One / InvSrcAlpha): the vertex alpha
//                  dissolves the sprite: s = step, x = smooth(sat((s lum(T) + s vc.a - s)/(1-s))),
//                  y = the same with T.a, A = lerp(x, y, T.a) x diffade (_AlphaScale) or x vc.r
//                  (_PtcFadeVcR, 48767); r = A soft T, rgb x 2 vc.rgb with _PtcVcColour
//   4 fade         1601524 pass 0, fx-alpha 19255 (SrcAlpha / InvSrcAlpha): a = T.a vc.a soft,
//                  discard below AlphaRef (_Cutoff); rgb = T (1601524: no vertex colour), x 2 vc.rgb
//                  with _PtcVcColour (19255). 1601524's pass 1 is the add layer (fragAddLayer)
//   5 flow         882183, 1710790 (SrcAlpha / InvSrcAlpha): the vertex colour is the parameters:
//                  T at uv0 + (_FlowTex at (uv0 + rand.x + (t flow.w, 0)) flow.x, x 2 - 1) x
//                  |vc.r|^flow.z flow.y; a = smooth(sat((T.a - vc.g) / (vc.b - vc.g))) vc.a soft,
//                  discard below AlphaRef; rgb = 2 T lerp(endcl, startcl, smooth(sat((a - stepcol.x)
//                  / (stepcol.y - stepcol.x))))
//   6 fire         fx-fire 977200, 1171331 (One / InvSrcAlpha): GW2Core's fire block (CM_FireCore
//                  modes 2 / 3) x soft
//   7 flow layer   1764372 (One / InvSrcColor): L = _LayerTex at uv0 uvscrol.xy + frac(t uvscrol.zw)
//                  + 0.3 (_FlowTex at flowuv.xy (ndc x distance + 1) / 2 + frac(t flowuv.zw), x 2 - 1),
//                  distance from the camera in GW2 units; a = L.a T.a vc.a soft; rgb = 2 L T vc a
//   8 nebula       728777 (SrcAlpha / InvSrcAlpha; the comets' star clouds): a = mask.r (_MaskTex at
//                  uv0, the puff flipbook) vc.a soft, discard below AlphaRef; rgb = 2 vc.rgb x the
//                  "background" (_LayerTex) in SCREEN space: at screen uv x zotile (_ScreenTile) +
//                  (_PerturbTex at uv0 uvss.z + frac(t uvss.xy), x 2 - 1) x perturb (_BasePtrb)
//   9 flow scroll  2577355, 2672182 (One / InvSrcAlpha; ps 12 / 31 read 2026-11-03: the Void Corrupted
//                  Axe's tendrils and smoke streaks): the vertex colour is the parameters, as flow: T at
//                  uv0 + (_FlowTex at (uv0 + (t flow.w, 0)) flow.x, x 2 - 1) x |vc.r|^flow.z flow.y; the
//                  scroll layer S = _LayerTex at ((_FlowTex at uv0, x 2 - 1) x perturb (_BasePtrb) + uv1)
//                  x pertscl (_PtcPertScale), uv1 = rand.xy; a = smooth(sat((T.a S.a - vc.g) / (vc.b -
//                  vc.g))) vc.a soft; rgb = T S a (premultiplied)
//  10 step alpha 27302, 45993 (One / InvSrcColor; ps 12 read 2026-11-05): the vertex alpha dissolves
//                  the sprite by its alpha alone: s = stepmin, A = smooth(sat((s T.a + s vc.a - s)/(1-s)))
//                  x vc.r x fadedif (_AlphaScale) x soft (27302; 45993 has no depth fade); r = (T.rgb A, A),
//                  no x 2, no vertex colour
//                  _PtcFadeVcR 0 (56023): x diffade instead of vc.r, rgb x 2 vc.rgb (_PtcVcColour);
//                  _PtcStepLum 1 (23538): the step on lum(T) instead of T.a, r = T A (alpha x T.a), no fade
//  11 rot mask     1764348 (One / InvSrcColor; ps read 2026-11-05): in GW2 UVs, q = (g.y uvoffst.w + uvoffst.y,
//                  g.x uvoffst.z + uvoffst.x) - 0.5, (s, c) = sincos(rota.y), m = T(q.y c - q.x s + 0.5,
//                  q.x c + q.y s + 0.5).g x L(g).b x color.a; r = (mltblnd.x color.rgb vc.rgb m', m'), m' = m vc.a
//  12 swirl        1764349 (One / InvSrcColor; ps read 2026-11-05): q as 11; four turns of q by rot.xyzw sample
//                  T at each, summed one channel each (r, g, b, a); two turns by rotb.xy sample L: s = sum x
//                  L(b0).b + L(b0).g + L(b1).r; a = s lerp(M(g).r, M(g).g, mltblnd.y) color.a; r = (mltblnd.x
//                  color.rgb a, a); no vertex colour, no depth fade
//  14 glyph        55967 (One / InvSrcAlpha; ps read 2026-11-05: the signets' glyph): g in GW2 UVs; C = T(g) + I(2g)
//                  K(2g).r (I: icon, _LayerTex; K: cutout, _MaskTex); e = sat(K(2g - (1, 0)).g + K(2g).g + cugfade);
//                  A = lerp(e C.a, C.a, K(g).r), W = lerp(sat(K(2g).g), C.a, K(g).r); the step (s = step) of
//                  lum(C) A (x), A (y) and W (w) with the vertex alpha: r = (lerp(x, y, A) C.rgb 2 vc.rgb,
//                  lerp(x, w, A) C.a) diffade; no depth fade
//  15 perturb glow 1654238 (SrcAlpha / InvSrcAlpha; ps read 2026-11-05): p = g ptscale + t (xspeed, yspeed) + (xadd,
//                  yadd); g' = g + perturbmask(g).rg (perturb(p).rg x 2 - 1) vc.b ptamnt; T = T(g'), G = glow(g')
//                  (_LayerTex); a = smooth(sat((s T.a + s vc.a - s) / (1 - s))) vc.r soft (s = stepmin), discard
//                  below AlphaRef; rgb = T + (2 G lerp(glowcfb, glowcf, vc.g).rgb + 0.001) lerp(.w, .w, vc.g)
//  16 lit step     339180, 48318 (One / InvSrcAlpha; ps read 2026-11-05): the step family's A = lerp(x, y, T.a)
//                  diffade, lit: 339180 (_PtcLitMode 0): L = sun max(L.y, 0) + SH(up); r = (L T.rgb A 2 vc.rgb, 0)
//                  x smooth01(min(10 f, 1)) max(1 - f^deppow, 0), f = the soft fade over depdis (1 without a depth
//                  texture). 48318 (1): L = sun (1 - (1 - (N.L / 2 + 1 / 2))^2) + sat(SH(N)) ambint, N the
//                  particle's facing, raised to the lightness minlum (lerp(L minlum / l, L, sat(l / minlum)),
//                  l = (max + min) / 2); r = A (T.rgb L 2 vc.rgb, T.a) soft. The sun is unshadowed (GW2's VSM
//                  is not ported); GW2's vertex point lights are left out
//  13 flow distort 1764347 (SrcAlpha / One; ps read 2026-11-05): f = F(0.6 g + 0.5 + frac(t (-0.01, 0.01))).ba;
//                  T = T(g + (f - 0.6) lerp(distamt.x, distamt.y, vc.a)) vc; L = L(0.6 g + 0.5 + frac(-0.1 t) + f);
//                  r = lerp(1, L, distamt.z) x (T.rgb, T.a soft), discard below AlphaRef
// 2026-11-06, the skill census (ports_census_A / B / C.md; ps read 2026-11-06). New families:
//  31 step ramp    1692678 (One / InvSrcAlpha): T at uv0 + (t scrlspd, 0) (_PtcPertSpeed.x), M = ramp(uv0) (_MaskTex);
//                  s = step: x = smooth(sat((s lum(T) + s vc.a - s)/(1-s))), y_c the same on T.a M_c; A_c = lerp(x, y_c,
//                  T.a M.r) diffade; r = (2 T.rgb M A vc.rgb soft, 0)
//  32 radial glow  2467787 (no AMAT pass; template ps 31, One / InvSrcAlpha forced): g = max(1 - |2 uv - 1|^2, 0)^gradpwr
//                  (_PtcPert.x); A = g vc.a soft; r = (min(4 g, 1) g vc.rgb A, A^2)
//  40 range fade   1760986 (SrcAlpha / InvSrcAlpha): lo = sat(0.99 - T.a - rnge), hi = sat(1 - T.a + rnge) (_PtcPert.x);
//                  a = smooth01(sat((vc.a - lo) / (hi - lo))) sat(1000 T.a) soft (D = the constant x); rgb = T vc.rgb
//  41 noise mask   919274 (SrcAlpha / InvSrcAlpha): n = sat(2 nA nB nC), three octaves of _MaskTex .r at scale/2, scale, 2 scale
//                  scrolled by t speed + uv1.y / uv1.x / uv2.x; C = lerp(colorl, colorh, step(n T.a; steprm)) (_PtcGlowA / B,
//                  _FlowStep); r = (4 T C vc.rgb, 4 n T.a vc.a soft)
//  42 mv ramp      2592288 (SrcAlpha / InvSrcAlpha): GW2's motion-vector flipbook (CM_PtcMvTiles; vc.r the phase, _Flow =
//                  uvmvspd, _FlowTex the vectors) of T's (r, a); a = F.a vc.a soft; rgb = lerp(frontb, frnta, F.r)
//  43 mv macro     2434561 (SrcAlpha / One): the same flipbook of T = the "normal" extra (normal rg, mask b, alpha a; census G's
//                  slot correction); M = baseColor (_LayerTex) at (F.rg x 2 - 1)
//                  normstr + D.xy macrouv + macrouv.zw, D = the emitter's origin - the pixel in GW2 view space; rgb = lerp(lerp(frontb,
//                  frnta, M.r), lerp(backb, backa, M.g), wb) + F.b wl M.b backlit (_PtcGlowA / B, _PtcRot / B, _PtcRotUV, _PtcColor)
//  44 smoke hue    3331524 (SrcAlpha / InvSrcAlpha, no depth): a step reveal on sum(T) D.b + D.r + D.g (_PtcMlt); sparkles
//                  (_AddTex) over flowing smoke (_FlowTex, _MaskTex); alpha x gradient^gradpwr; the vertex colour hue-turned in
//                  YIQ by the smoke, mixed with the reflection probe
//  50 nebula flow  797686 (SrcAlpha / InvSrcAlpha): 728777's screen background as the colour (no vc); a = step of the flow-warped
//                  mask from vc.g stepmin to vc.b stepfad, x vc.a soft
//  51 polar scroll 1009882 (One / InvSrcAlpha): three scroller taps (r, g, b) on a polar tunnel (atan2 / pi, |p|^-uvscpow),
//                  m = their product; r = (2 m T.rgb C.rgb C.a vc.rgb, m T.a C.a) vc.a soft, C = lerp(colorl, colorh, m)
//  52 flow scan    1692677 (One / InvSrcColor; vs 6): view-projected flow and detail, ramp weights, scanlines, an intersection
//                  band of the soft fade (dpthsst, CM_PtcBand); premultiplied
//  53 flow world tile 1763456 (SrcAlpha / InvSrcAlpha): family 5's flow x two maps tiled in view space about the model origin,
//                  one an 8 x 8 crossfaded flipbook (crssm); a x C.a mask(uv0).r W.a
//  54 motion flip  2478033 (SrcAlpha / InvSrcAlpha): a motion-vector flipbook by vc.r; front / back colours by the view angle to
//                  cntrpos (bckrnge) and a macro map; + a projected motion-vector flipbook x mask x projcol
//  55 grad sat     2343765 (no pass selected; ps all_12): textureless gr = max(1 - |2 uv - 1|^2, 0)^gradpwr; min(4 gr, 1) gr
//                  vc.rgb with its YIQ chroma x saturtn; premultiplied by soft gr vc.a
// and in existing families:
//   1 soft         75834 (= 43029, alpha 0 under One / InvSrcAlpha: drawn One / One); 2075373 (x diffade via _PtcBright,
//                  One / One reverse-subtract, depth over `depth`)
//   2 premult      1765674 (= 2477812 x opacity); 1765502 (= 20760)
//   3 step         54722 (= 48767, frame-blended); 919283 (step + diffade; GW2's |world z| fade not ported)
//   4 fade         x _MaskTex.r (white unbound): 57144's cutout; 2477938 (= 43145); 45720 (x 2 vc, frame-blended)
//   5 flow         958020 (+ the deptest band); 2478027 (fogamt not ported); 2384285 (premultiplied); 1938714
//                  (_AlphaPremultiply 2: the colour step on a0 without soft, alpha a)
//   6 fire         3671626 (= 977200 + the deptest / depthe band)
//  10 step alpha   53647 (= 23538 + depth fade); 56632 (= 27302); _PtcVcColour 2 (58202, One / One reverse-subtract):
//                  rgb x vc.rgb without the x 2, no vc.r, no depth fade
//  15 perturb glow 1654239 (additive fog)
//  16 lit step     _PtcLitMode 6 (665567): 48318's L on T(uv0 + ageramp(vc.r, vc.g).rg flowpow (flow(uv0 flowuvs) x 2 - 1));
//                  r = (2 ageramp(vc.r, vc.b) T L, T.a vc.a soft). 8 (543111, opaque): a normal-mapped sprite lit from above,
//                  L = smooth01(1 - sat(N.down)) + ambcol. 10 (58114): the vertex alpha eroded by vc.r x a noise, stepped with
//                  T.a; sun sat(N.L) + SH; + a panned emissive. 11 (191522): mode 1's lighting on family 10's T.a step, straight
//                  alpha x diffade
//  19 lit normal   _PtcLitMode 7 (643098): perturb 4 rg - 3 at g + t panim, spec |N.L|^specpow speccol, rim max(1 - |N.V|^rimpow, 0)
// 2026-11-06, census D-G (ports_census_D / E / F / G.md: Ranger, Revenant, Thief, Warrior, Elementalist, Engineer; ps read
// 2026-11-06). New families:
//  60 flash fade   3331264 (SrcAlpha / One): family 4's fade x 2 vc x one texel per frame of a flash atlas (_MaskTex .r at a frame
//                  clock; flshtil = cols, rows, start, fps in _PtcRot); a = T.a vc.a soft m
//  61 mv time opa  2502997 (SrcAlpha / InvSrcAlpha): family 42's motion-vector flipbook of T's (r, a) by time (t fps / N); a x
//                  lerp(1, opa(1.2 uS + 0.8 flow(uS + t flowspd) + t opatile.zw).r, step(vc.g; flowout)) x a facing fade (efallof)
//  62 prism crystal 1377175 (opaque, cut 0.5): 2 T vc + 2 parallax(screen dir - tangent view pardist + n parptrb) parcol +
//                  sat(N'.H)^speccp.w speccp + a turning matcap prism((turned n + nview.xy + 1) / 2) prsmfad x facing
//  70 mv cloud     2393352 (SrcAlpha / InvSrcAlpha): family 42's flipbook of T = (cloud index r, emissive g, rim b, alpha a);
//                  a = F.a step(lum(F)^steppow; vc.g, vc.b) vc.a soft; C = lerp(lerp(lerp(clouda, cloudb, F.r), rimcol rimbrt, rim),
//                  emis emibrt, emi)
//  71 tile edge    1765593 (SrcAlpha / One): r = vc (E T.r + T.g) W, E = the soft fade's band (0.025 / 0.975, literal 50), W = mask at
//                  (view(model origin) - view(pixel)).xy wstilea.xy + wstilea.zw
//  72 bounce env   3670570 (opaque, cut 0.5; GW2 mesh particles, here on the billboard): flow-warped uv0 squashed by height (bouncuv /
//                  bouncrg); T a normal map; r = lerp(cube(V - 2 (V.N') N') (_EnvCube; the probe when unbound), probe(N'), envamt.x)
//                  x smooth01(sat((Lg.N + 1.5) / 2)), N' = N + nrmoff noise(t pixlspd)
//  73 mv opacity   2502998 (SrcAlpha / InvSrcAlpha): family 42 (phase vc.r x uvmvspd.w) x lerp(1, opa(1.2 g opatile + 0.8 flow +
//                  frac(t opatile.zw)).r, step(vc.g; flowout)) x C.a
//  74 step env     24497 (opaque, cut 0.5): A = smooth01(sat(((s T.a + s vc.a) e - s) / (1 - s))), e = sat(2 vc.r - 1 + mask.r);
//                  r = T + min((0.75 + 0.25 f^2)^fresnl, 1) enmulti probe(reflect) (GW2's (e / e.a)^2 engine cube)
//  80 elec step    49625 (One / InvSrcColor): x = sat(2 vc.a + T.a), p = x^elecpow; A = smooth01(sat((sat(1 - T.a) - 2 sat(vc.a +
//                  negpfiv)) p / (1 - stepmin))) soft; r = (T.rgb A, A), no vertex colour
//  81 sheen fade   3121240 (SrcAlpha / InvSrcAlpha): ia = sat(1 - vc.a), f = smooth01(sat((ia + nfallof - T.a) / 2 nfallof));
//                  s = |N.V|^speccp.w, N = the normal map x f + (-0.326, -0.326, 1); a = (s speccp.x + opacity) smooth01(sat(100
//                  (T.a - ia))) soft; rgb = 2 T vc.rgb + s speccp.rgb
//  82 noise remap  643096 (SrcAlpha / InvSrcAlpha, no depth): n = sat(2 nA nB nC) of _LayerTex .a at scale / scaleb / scalec,
//                  m = lerp(1, n, remapal); C = colorh m T + colorl sat(1 - m T); r = (4 T C vc.rgb, 2 n T.a vc.a)
//  83 flow warp    560789 (One / InvSrcColor): rgb = 2 T(sat(g + 2 k (flow - 0.5))) vc.rgb, k = smooth01(sat(|vc.b|^fpower /
//                  fadedis)) flow; a = T(g).a vc.a soft; premultiplied
//  90 flow tint    618745 (SrcAlpha / InvSrcAlpha): T at g + (flow(g pscale + uv1 + t speedp).rg x 2 - 1) |vc.r perturb|^pertpow;
//                  a = T.a mask(g).g vc.a soft; rgb = 2 T lerp(vcolori, vcoloro, step(vc.g; min, max))
//  91 view proj tile 2491204 (SrcAlpha / One): d = the model origin - the pixel in view space; F = flow(macrouv d + frac(t
//                  scrlspd.xy)), P = projtile(0.1 macrouv d + 0.9 F + frac(t scrlspd.zw)).g; T at g + 0.5 vc.r (2F - 1);
//                  a = soft lerp(P, 1, step(vc.a; smtopa.xy)) step(T.a vc.a; smtopa.zw); rgb = T
//  92 mv time band 2503163 (SrcAlpha / InvSrcAlpha): a motion-vector flipbook of T.r by time; a = F vc.a x the soft fade's band
//                  (dpthrng) x lerp(1, opa(flowed tile).r, step(vc.g; flowout)); rgb = frontb
//  93 paint fire   2491254 (One / InvSrcAlpha): a motion-vector flipbook (phase smoothstep(vc.r)) of normal + alpha and albedo +
//                  heat; painterly and heat-ramp lookups; SH + sun lit; r = ((K L + R) O, O.x) soft
//  94 add tint     55835 (opaque, cut at 0.5): rgb = T + vc.rgb (gamma), no depth fade
// and in existing families (an option's value means one thing per family):
//   1 soft         1821105 (x addopct: _PtcBright); 664750 (= 54360); 2434562 (= 19092, depth over dfadevl); _PtcSoftPert 2
//                  (991037, + the deptest band): T once at uv0 + perturb(uv0 + t ptscrll) perturb (CM_PtcPertTex);
//                  _PtcSoftPert 3 (1763157): 680919's two-tap perturb, alpha x mask(uv0).r
//   2 premult      2592231 (= 20760; fogamt 0 not ported)
//   3 step         543153 (= 14196); _PtcSoftPert 1 (1938409, 2490884): CM_PtcPertTex; _PtcVcColour 2 (1676190): x vc on all
//                  four, no x 2
//   4 fade         _PtcSoftPert 1 (991036, + the band): CM_PtcPertTex; 339022: _PtcEdge.x 2, alpha x (1 - soft)^deppow
//                  (CM_PtcNearFade; GW2's scene-alpha bit mask not ported)
//   5 flow         _PtcSoftPert 1 (2591650, 1998428, 2759298): no uv1 phase on the flow tap; a0 x _AlphaScale (1998236: optmult,
//                  colours inverted by the importer, reverse-subtract); _AlphaPremultiply 3 (2759298): alpha a, rgb x T.a;
//                  _PtcLitMode 19 (1761997): 48318's light (wrap sun + sat(SH) ambint, minlum)
//  10 step alpha   3672407, 56002 (_PtcStraight 1); _PtcStraight 2 (2247287): a = lerp(step, hard step x 33.3, edgecol.w)
//                  diffade soft, rgb = lerp(edgecol, 2 T vc, step); _PtcSoftPert 1 (1009235): T at uv0 + pertam multiply(uv0 +
//                  (upan, vpan)).rg
//  15 perturb glow _PtcPert.z 1 (1765353): the perturb is triplanar in GW2 world units
//  16 lit step     mode 3 + _AlphaPremultiply 1 (46939: rgb x a3), + _PtcFadeVcR 1 (1763922: family 10's step of T.a vc.a with
//                  vc.a, x vc.r); mode 8 (560796 too): frame-blended normal, a = T.a vc.a soft cut at _Cutoff; 12 (2490926):
//                  normal-mapped SH + sun + ambient, T.a speccol specular; 13 (56216): family 10's straight step x vc.r + a
//                  normal-mapped sun specular; 16 (1009180, opaque): GW2's light-buffer sprite, stood in by sun sat(N.L) + SH(N),
//                  a speccp shine in T.a > 0.5; 17 (2075349): normal-mapped SH + sun x 2 vc + a back-lit subsurface, a = 2 T.a vc.a
//  17 scroll mask  2292464, 2412742 (= 2313770)
//  19 lit normal   991035 (= 643098)
//  20 flow noise   2490954: ovrb 0.5, its uv1 / uv2 TexTransform scrolls (_PtcPertSpeed.zw)
//  43 mv macro     2491255 / 2313833 (= 2434561, fogged to the fog colour); + cntrpos (_PtcDistAmt); _PtcLitMode 18 (3331263):
//                  D.z + vwoffst, a flash track (flashflipboo) crossfades back -> lerp(bflash, blash) and backlight bckoff -> backlit
//  55 grad sat     _PtcMlt.z overdrv (2343765: the literal 4); _PtcMlt.w 1 (2502883): sat(1 - vc.rgb), alpha 0, reverse-subtract
// The add layer (second pass, _UseAddLayer; 1601524 pass 1, SrcAlpha / One): w = smooth(sat((s add.r
// + s vc.r - s) / (1 - s))), s = stepmin; a = add.a vc.a w soft addcolr.a, discard below AlphaRef;
// rgb = addcolr (the burning edge of a page).
// UV maths is in GW2's convention (v down, CM_FireG / CM_FIRE_TEX), so offsets keep GW2's signs.

#ifndef CASTLEMIST_GW2_PARTICLE_INCLUDED
#define CASTLEMIST_GW2_PARTICLE_INCLUDED

#include "GW2Core.cginc"
#include "UnityLightingCommon.cginc"   // _LightColor0 for the lit step family (ForwardBase)

float _PtcShader;
// _PtcDye4: the mounts' particles (2109997 ps 31, 1913772 ps 12, 2069688 ps 31; docs/research/gw2-mount-shaders.md):
// the colour is red data dyed through dye channel 4's rows (r, g, b, offset) on the gamma colour.
half _PtcDye4; float4 _PtcDye4R, _PtcDye4G, _PtcDye4B;
float _PtcSub;   // census 2026-11-07: a family's sub-variant (batch_NN.md)
float _PtcSoftPert, _PtcStepLum, _PtcBright, _PtcStraight, _PtcCugfade, _PtcLitMode;
float4 _PtcGlowA, _PtcGlowB, _PtcPert, _PtcPertSpeed, _PtcLitK;
float4 _PtcEdge;   // (on, depthe, 0, 0): GW2's deptest / depthe intersection band (959526, 2261285, 959288)
float4 _PtcRotUV, _PtcRot, _PtcRotB, _PtcColor, _PtcMlt, _PtcDistAmt;
half _PtcTexAlphaRgb, _PtcVcColour, _PtcFadeVcR, _FrameBlend;
half _UseAddLayer;
UNITY_DECLARE_TEX2D_NOSAMPLER(_AddTex);
half4 _AddColor;
float _AddStepMin;
UNITY_DECLARE_TEX2D_NOSAMPLER(_LayerTex);
float4 _LayerScroll, _LayerFlowUV;
float4 _PtcUVSS;
float _ScreenTile;
float _PtcPertScale;
// census batches 11-15 (ps read 2026-11-07; integrate_phase2.md): the particle dye and the family options
float _PtcDye, _PtcDyeLum, _PtcDyeLumSrc, _PtcDyeMask, _PtcDyeTarget, _PtcDyeOver, _PtcNoFog;
float4 _PtcDyeK;
float4 _R9PtcDye;   // census phase 3: x 1 = the dp3 rows (row .w ignored, batch 38 93e9 `_PtcDyeRowsLinear`); y 1 = batch 51 d471's dye gate
                    // `_PtcDyeGate`, g = smooth01(sat((max(vcG.rgb) - z) / (w - z))) (dfdssmn, dfdssmx), out = lerp(x, Dye(x), g)
float _PtcFlowOut, _PtcOpacityPost, _PtcFlowDiffade, _PtcFlowRamp, _PtcScreenTile;
float4 _PtcFarFade;

struct appdataP
{
    float4 vertex : POSITION;
    half4 color : COLOR;
    float4 tc0 : TEXCOORD0;   // UV, UV2 (the next flipbook frame)
    float4 tc1 : TEXCOORD1;   // AnimBlend, StableRandom.xyz
    UNITY_VERTEX_INPUT_INSTANCE_ID
};

struct v2fP
{
    float4 pos : SV_POSITION;
    float4 uv01 : TEXCOORD0;      // GW2 uv0 (frame A), uv1 (rand.xy)
    float4 uv23 : TEXCOORD1;      // GW2 uv2 (rand.z, 0), uv3 (rand.yz)
    float4 frameB : TEXCOORD2;    // the next frame's UV, its blend, the camera distance (GW2 units)
    float4 screenPos : TEXCOORD3;
    half4 color : TEXCOORD4;
    UNITY_FOG_COORDS(5)
    float3 worldPos : TEXCOORD6;  // 2026-11-06 (census B / C: families 43, 44, 52-54): the pixel's world position
    UNITY_VERTEX_OUTPUT_STEREO
};

v2fP vertParticle(appdataP v)
{
    v2fP o;
    UNITY_INITIALIZE_OUTPUT(v2fP, o);
    UNITY_SETUP_INSTANCE_ID(v);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    o.pos = UnityObjectToClipPos(v.vertex);
    float3 wp = mul(unity_ObjectToWorld, v.vertex).xyz;
    float2 a = CM_Animate(v.tc0.xy * _MainTex_ST.xy + _MainTex_ST.zw, _UVAnim0);
    float2 b = CM_Animate(v.tc0.zw * _MainTex_ST.xy + _MainTex_ST.zw, _UVAnim0);
    float3 rnd = v.tc1.yzw;
    o.uv01 = float4(a, rnd.xy);
    o.uv23 = float4(rnd.z, 0, rnd.yz);
    o.frameB = float4(b, v.tc1.x, distance(_WorldSpaceCameraPos, wp) / max(_UnityScale, 1e-6));
    o.color = v.color;
    o.worldPos = wp;
    o.screenPos = ComputeScreenPos(o.pos);
    COMPUTE_EYEDEPTH(o.screenPos.z);
    UNITY_TRANSFER_FOG(o, o.pos);
    return o;
}

// A coverage that GW2 folds into a gamma-space colour. 2026-11-06: kept linear in a linear project too (the
// colour alone is converted). a^2.2 made every fading glow far dimmer than GW2's gamma-space blend gives:
// half coverage drew at 22 %, and Scorched Aftermath's flash was a faint blob where the game floods white.
half CM_PtcCov(half a) { return max(a, 0); }

// The vertex colour as GW2 has it (gamma), for the families that read it as parameters.
half4 CM_PtcGamma(half4 c) { return IsGammaSpace() ? c : half4(LinearToGammaSpace(c.rgb), c.a); }

// _MainTex at frame A, blended toward frame B by the particle's AnimBlend (_FrameBlend).
half4 CM_PtcTex(v2fP i)
{
    half4 t = CM_TEX(_MainTex, i.uv01.xy);
    if (_FrameBlend > 0.5 && i.frameB.z > 0) t = lerp(t, CM_TEX(_MainTex, i.frameB.xy), i.frameB.z);
    return t;
}

// 1938409 / 2490884 (family 3), 991036 (4), 991037 (1) (census D / E / G, ps read 2026-11-06): _MainTex once at uv0 +
// (perturb(uv0 + t _PtcPertSpeed.xy).rg x 2 - 1) x _PtcPert.x, GW2 UVs; the perturb map is Data (raw RG); the scroll is not frac'd
half4 CM_PtcPertTex(v2fP i, float t)
{
    float2 g0 = CM_FireG(i.uv01.xy);
    float2 p = CM_FIRE_TEX(_PerturbTex, g0 + t * _PtcPertSpeed.xy).rg * 2 - 1;
    return CM_FIRE_TEX(_MainTex, g0 + p * _PtcPert.x);
}

// 2026-11-06: GW2 blends its additive effects in gamma space; a linear project adds the linear values, which over a
// bright scene reads far weaker (sand 0.6 + 0.4 is white in GW2, 0.70 here): flashes drew blue where the game floods
// white (Scorched Aftermath, Radiant Recovery, video 2026-11-05). Not knowing the pixel behind, the source is set to
// what reproduces GW2's gamma-space result over a mid-tone background (0.5): exact there, somewhat strong over a
// dark one, softer over white. One / One, SrcAlpha / One and soft additive (One / OneMinusSrcColor). _GammaComp 0: off.
// _SrcBlend, _DstBlend, _GammaComp: declared in GW2Core.cginc
half4 CM_GammaComp(half4 c)
{
    if (IsGammaSpace() || _GammaComp < 0.5) return c;
    if (_BlendOp > 0.5) return c;   // 2026-11-06: additive only (a reverse-subtract shade, 54401, turned into a dark blob)
    const half dg = 0.5, dl = 0.21764;   // the assumed background, gamma and linear
    half3 s = LinearToGammaSpace(saturate(c.rgb));
    half3 plain = c.rgb;
    if (_DstBlend > 0.5 && _DstBlend < 1.5)
    {
        if (_SrcBlend > 4.5 && _SrcBlend < 5.5) { s *= saturate(c.a); plain *= saturate(c.a); c.a = 1; }
        else if (!(_SrcBlend > 0.5 && _SrcBlend < 1.5)) return c;
        c.rgb = pow(min(dg + s, 1), 2.2) - dl;
    }
    else if (_DstBlend > 5.5 && _DstBlend < 6.5 && _SrcBlend > 0.5 && _SrcBlend < 1.5)
        c.rgb = (pow(1 - (1 - dg) * (1 - s), 2.2) - dl) / (1 - dl);
    else return c;
    // a knee: a texture's faint fringe (s near 0) stays near its linear value, or quads show as squares
    c.rgb = lerp(plain, c.rgb, smoothstep(0.02, 0.3, s));
    return c;
}

half4 CM_PtcFog(v2fP i, half4 c)
{
    c = CM_GammaComp(c);
    // 2026-11-06: GW2 draws particles into an 8-bit target: the output never passes 1. Unclamped, a x2 colour
    // in a linear project (4.59 here) under soft additive (One / OneMinusSrcColor) made 1 - src negative and
    // wiped the channels behind it: Scorched Aftermath's blue flash turned the sand lime green.
    c = saturate(c);
    fixed4 fogColor = _AdditiveFog > 0.5 ? fixed4(0, 0, 0, 0) : unity_FogColor;
    if (_PtcNoFog < 0.5) { UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fogColor); }   // census batches 12 / 14: _PtcNoFog 1, GW2 draws it unfogged
    return c;
}

// census batches 12-15 (ps read 2026-11-07): GW2's shader dye on a particle colour x (the project's space). _PtcDye 1 sequential (hsmnt /
// hsarmr / hsgldr rows, by name), 2 weighted (CM_Dye without its saturate), 3 sequential with the constant weights _PtcDyeK (dyechan.xy,
// the hsgldr rows), 4 x the palette (_FireDye: GW2's runtime dye texel at dyedot, a white stand-in). The mask: _SwB at uv0, unperturbed
// (_PtcDyeMask 0), or the sprite texel itself (1). _PtcDyeLum k: x sat(k lum(L)), L = T, the unmultiplied texel (_PtcDyeLumSrc 1: the
// dye's input x), in GW2's gamma; lum false skips it (the dye-over's Dc)
half3 CM_PtcDyeL(v2fP i, half3 x, half3 T, bool lum)
{
    if (_PtcDye < 0.5) return x;
    half3 r;
    if (_PtcDye > 3.5) r = x * (IsGammaSpace() ? _FireDye.rgb : GammaToLinearSpace(max(_FireDye.rgb, 0)));
    else
    {
        half4 k = _PtcDye > 2.5 ? (half4)_PtcDyeK : (_PtcDyeMask > 0.5 ? CM_VdG(CM_TEX(_MainTex, i.uv01.xy)) : CM_TEX(_SwB, i.uv01.xy));
        // = CM_DyeK with the rows' affine input w (census phase 3: 0 under _R9PtcDye.x)
        half3 xg = IsGammaSpace() ? x : LinearToGammaSpace(max(x, 0));
        half3 dg = CM_DyeG(xg, k, _PtcDye < 1.5 || _PtcDye > 2.5, _R9PtcDye.x > 0.5 ? 0 : 1);
        r = IsGammaSpace() ? dg : GammaToLinearSpace(max(dg, 0));
        half3 vg = CM_PtcGamma(i.color).rgb;
        half gt = CM_Smooth01(saturate((max(vg.r, max(vg.g, vg.b)) - _R9PtcDye.z) / max(_R9PtcDye.w - _R9PtcDye.z, 1e-4)));
        r = _R9PtcDye.y > 0.5 ? lerp(x, r, gt) : r;
    }
    if (lum && _PtcDyeLum > 0)
    {
        half3 L = _PtcDyeLumSrc > 0.5 ? x : T;
        L = IsGammaSpace() ? L : LinearToGammaSpace(max(L, 0));
        r *= saturate(_PtcDyeLum * dot(L, half3(0.3, 0.59, 0.11)));
    }
    return r;
}
half3 CM_PtcDye(v2fP i, half3 x, half3 T) { return CM_PtcDyeL(i, x, T, true); }

// 959526 / 2261285 / 959288 (ps 12 read 2026-11-06): GW2's deptest / depthe intersection band replaces the soft fade.
// f = sat((scene - depth) / deptest) (_DepDist), s = smooth01(f), e = smooth01(sat(2 s max(1 - s, 0) / depthe));
// depthe 0 is a hard step (D3D's 1/0). No depth texture: 1 (Castlemist's choice; GW2's maths would give 0).
half CM_PtcDepthEdge(float4 screenPos)
{
    if (_CameraDepthTexture_TexelSize.z <= 16) return 1;
    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(screenPos)));
    half s = CM_Smooth01(saturate((scene - screenPos.z) / max(_DepDist, 1e-4)));
    half x = 2 * s * max(1 - s, 0);
    return _PtcEdge.y > 0 ? CM_Smooth01(saturate(x / _PtcEdge.y)) : (x > 0 ? 1 : 0);
}

// 339022 (_PtcEdge.x 2; ps 12 read 2026-11-06): GW2's inverted depth fade (1 - smooth01(sat((scene - depth) / depdis)))^deppow
// (_PtcEdge.z): the sprite shows only within ~depdis of the surface behind it. No depth texture: 1 (as CM_PtcDepthEdge)
half CM_PtcNearFade(float4 screenPos)
{
    if (_CameraDepthTexture_TexelSize.z <= 16) return 1;
    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(screenPos)));
    half n = max(1 - CM_Smooth01(saturate((scene - screenPos.z) / max(_DepDist, 1e-4))), 0);
    return n > 0 ? pow(n, _PtcEdge.z) : 0;
}

// GW2's smooth01(sat((s - lo) / (hi - lo))); D3D's x / 0 makes it the step s > lo when hi = lo (1692677's dpthsst)
half CM_PtcBand(half s, float2 r)
{
    float d = r.y - r.x;
    return abs(d) > 1e-6 ? CM_Smooth01(saturate((s - r.x) / d)) : (s > r.x ? 1 : 0);
}

// The pixel's view-space position (Unity: -z forward), from the world-position interpolator (census B's screenPos
// rebuild, 2434561 / 3331524, reconciled with census C's worldPos; ps read 2026-11-06).
float3 CM_PtcViewPos(v2fP i) { return mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz; }

// GW2's motion-vector flipbook (2592288, 2434561; Distort's 3331595 inlines it) (ps read 2026-11-06): the frame phase p is GW2's
// vertex red; grid = uvmvspd.xy (columns, rows). Frames fa = min(frac(min(p, 0.999)), 1 - 1/N) and fb = the next, both capped;
// tile(f) = (g + (floor(f N), floor(f rows))) / grid in GW2 UVs (u wraps). Returns (tile A, tile B); w = frac(fa N), the blend.
// The caller pushes A back along its motion vector by w uvmvspd.z and B forward by (1 - w) uvmvspd.z, then lerps by w.
float4 CM_PtcMvTiles(float2 g, half p, float2 grid, out half w)
{
    float n = max(grid.x * grid.y, 1);
    float pc = min(p, 0.999), cap = saturate(1 - 1 / n);
    float fa = min(cap, frac(pc)), fb = min(cap, frac(pc + 1 / n));
    w = frac(fa * n);
    grid = max(grid, 1e-4);
    return float4((g + float2(floor(fa * n), floor(fa * grid.y))) / grid, (g + float2(floor(fb * n), floor(fb * grid.y))) / grid);
}

// The same flipbook as 2478033 has it (ps 12 read 2026-11-06): cfg = (cols, rows, mv strength); p in [0, 1) picks frames
// a0, a1 = min(1 - 1/N, frac(p), frac(p + 1/N)) of the cols x rows atlas (N = cols rows), b = frac(a0 N)
void CM_PtcFlipUV(float2 g, float p, float3 cfg, out float2 uA, out float2 uB, out float b)
{
    float2 cr = max(cfg.xy, 1e-4);
    float N = cr.x * cr.y, iN = 1 / N, lim = saturate(1 - iN);
    float a0 = min(lim, frac(p)), a1 = min(lim, frac(p + iN));
    uA = (g + float2(floor(a0 * N), floor(a0 * cr.y))) / cr;
    uB = (g + float2(floor(a1 * N), floor(a1 * cr.y))) / cr;
    b = frac(a0 * N);
}
#define CM_PTC_MVFLIP(tex, mvtex, uA, uB, b, str) \
    lerp(CM_FIRE_TEX(tex, (uA) - (b) * (str) * (CM_FIRE_TEX(mvtex, uA).rg * 2 - 1)), \
         CM_FIRE_TEX(tex, (uB) + (1 - (b)) * (str) * (CM_FIRE_TEX(mvtex, uB).rg * 2 - 1)), b)

#include "GW2CensusR3Particle.cginc"   // census r3 (batches 21-25): families 300-399
#include "GW2CensusR5Particle.cginc"   // census round r5: families 500-599
#include "GW2CensusR6Particle.cginc"   // census r6 (batches 38-43): families 600-699
#include "GW2CensusR7Particle.cginc"   // census round r7 (batches 44-49)
#include "GW2CensusR8Particle.cginc"   // census r8 (batches 50-55): families 800-899
#include "GW2CensusR2Particle.cginc"   // census round r2 (batches 16-20): families 200-299

half4 fragParticle(v2fP i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    half4 vc = i.color;
    half4 vcG = CM_PtcGamma(vc);
    half soft = _PtcEdge.x > 1.5 ? CM_PtcNearFade(i.screenPos) : _PtcEdge.x > 0.5 ? CM_PtcDepthEdge(i.screenPos) : CM_SoftFade(i.screenPos);
    half3 x2 = unity_ColorSpaceDouble.rgb;
    float t = _Time.y;
    if (_PtcShader > 199.5 && _PtcShader < 299.5) return CM_CensusR2Particle(i, vc, vcG, soft, t);   // census round r2 (GW2CensusR2Particle.cginc)
    half4 o;
    if (_PtcShader > 799.5 && _PtcShader < 899.5) return CensusR8Particle(i, vc, vcG, soft, t);   // census r8
    if (_PtcShader < 0.5)
    {
        o = CM_PtcTex(i) * vc;
        o.a *= soft;
        if (_AlphaPremultiply > 0.5) o.rgb *= CM_PtcCov(o.a);
    }
    else if (_PtcShader < 1.5)
    {
        half4 c = CM_PtcTex(i);
        if (_PtcSoftPert > 1.5 && _PtcSoftPert < 2.5)
        {
            // 991037 (_PtcSoftPert 2; ps 20 / vs 0 read 2026-11-06): one raw tap of the perturb map scrolled by ptscrll offsets the
            // sprite by perturb (_PtcPert.x, _PtcPertSpeed.xy); with the deptest / depthe band (_PtcEdge)
            c = CM_PtcPertTex(i, t);
        }
        else if (_PtcSoftPert > 0.5)
        {
            // 680919 (1; ps 31 read 2026-11-06), 1763157 (3; ps 31 / vs 3 read 2026-11-06): two scrolling taps of the perturb map,
            // multiplied, offset the sprite
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 pa = UnpackNormalmapRGorAG(CM_FIRE_TEX(_PerturbTex, float2(g0.x, g0.y + t * _PtcPert.z) * _PtcPert.y)).xy;   // a NormalMap import: unpacked to the raw rg * 2 - 1
            float2 pb = UnpackNormalmapRGorAG(CM_FIRE_TEX(_PerturbTex, float2(g0.x + 0.5, t * _PtcPert.z - g0.y) * _PtcPert.y)).xy;
            c = CM_FIRE_TEX(_MainTex, g0 + _PtcPert.x * 2 * pa * pb);
        }
        half3 rgb = CM_PtcDye(i, c.rgb * vc.rgb * x2, c.rgb) * _PtcBright;   // census batches 13 / 15: _PtcDye on 2 T vc
        half a = c.a * vc.a * soft * _AlphaScale;   // 59070 (census batch 02): x ahlphaf; 1 (dfsover's default) elsewhere
        if (_PtcSoftPert > 2.5) a *= CM_TEX(_MaskTex, i.uv01.xy).r;   // 1763157 (3): x mask(uv0).r (t2, unperturbed)
        o = _PtcTexAlphaRgb > 0.5 ? half4(rgb * CM_PtcCov(a), a) : half4(rgb * CM_PtcCov(vc.a * soft), c.a);
        if (_PtcSoftPert > 3.5)
        {
            // census batch 04 (ps read 2026-11-07): 1009506 (4) / 1111966 (5): one tap at g + (perturb((g + t pscroll) pscale).rg x 2 - 1)
            // perturb, x vc; the mask (_MaskTex) at uv1 maskscl (read at uv0 here: uv1 is rand.xy on a billboard, UNPROVEN). 4: a = soft
            // mask.r T.a, out (2 T a, a); 5: out (soft mask.rgb T.a 2 T, 0)
            float2 g4 = CM_FireG(i.uv01.xy);
            float2 p4 = CM_FIRE_TEX(_PerturbTex, (g4 + t * _PtcPertSpeed.xy) * _PtcPertSpeed.zw).rg * 2 - 1;
            half4 T4 = CM_FIRE_TEX(_MainTex, g4 + p4 * _PtcPert.x) * vc;
            half3 M4 = CM_FIRE_TEX(_MaskTex, g4 * _PtcPert.zw).rgb;
            if (_PtcSoftPert < 4.5) { half a4 = soft * M4.r * T4.a; o = half4(T4.rgb * x2 * CM_PtcCov(a4), a4); }
            else o = half4(soft * M4 * T4.a * T4.rgb * x2, 0);
        }
    }
    else if (_PtcShader < 2.5)
    {
        half4 c = CM_PtcTex(i);
        if (_PtcSoftPert > 0.5)
        {
            // 1765582 (census batch 13, ps read 2026-11-07): one tap at g + pert(perturb((g + t difptrb.yz) difptrb.x)) difptrb.w
            // (_PtcPertSpeed.xy, _PtcPert.y the scale, _PtcPert.x the strength)
            float2 g2p = CM_FireG(i.uv01.xy);
            float2 p2 = CM_FIRE_TEX(_PerturbTex, (g2p + t * _PtcPertSpeed.xy) * _PtcPert.y).rg * 2 - 1;
            c = CM_FIRE_TEX(_MainTex, g2p + p2 * _PtcPert.x);
        }
        half a = c.a * vc.a * soft * _AlphaScale;   // 2477812: x dfsover (_AlphaScale), 1 elsewhere
        // census batches 12-15 (ps read 2026-11-07): _PtcVcColour 2 (2432931) x vc without the x 2; the dye on 2 T vc; _PtcSub 1 (2161906) rgb
        // x soft only (not x vc.a); 2 (2247616) the same with vc.a inside the dye's input
        half3 xc = c.rgb * vc.rgb * (_PtcVcColour > 1.5 ? 1 : x2);
        if (_PtcSub > 1.5) xc *= vc.a;
        o = half4(CM_PtcDye(i, xc, c.rgb) * CM_PtcCov(_PtcSub > 0.5 ? soft : vc.a * soft * _AlphaScale), a);
    }
    else if (_PtcShader < 3.5)
    {
        // 1938409 / 2490884 (_PtcSoftPert 1; ps 31 / vs 3 read 2026-11-06): one perturbed tap
        half4 c;
        if (_PtcSoftPert > 0.5) c = CM_PtcPertTex(i, t);
        else c = CM_PtcTex(i);
        float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4);
        float base = vcG.a * s - s;
        half lum = dot(IsGammaSpace() ? c.rgb : LinearToGammaSpace(c.rgb), half3(0.3, 0.59, 0.11));
        half xs = CM_Smooth01(saturate(k * (s * lum + base)));
        half ys = CM_Smooth01(saturate(k * (s * c.a + base)));
        half Ar = lerp(xs, ys, c.a);
        half A0 = Ar * (_PtcFadeVcR > 0.5 ? vcG.r : _AlphaScale);
        half A = A0 * soft;
        half3 xc = c.rgb;
        if (_PtcVcColour > 0.5 && _PtcVcColour < 1.5) xc *= vc.rgb * x2;
        o = half4(CM_PtcDye(i, xc, c.rgb) * CM_PtcCov(A), c.a * A);   // census batch 13: _PtcDye on 2 T vc
        if (_PtcVcColour > 1.5) o *= vc;                         // 1676190 (2; ps 34 / vs 0 read 2026-11-06): x vc on all four, no x 2
        // census batch 13 (ps read 2026-11-07)
        if (_PtcStraight > 0.5)
        {
            // 2261256: a = A T.r soft, AlphaRef; out (2 T vc, a) straight, fog to colour
            half aS = A * (IsGammaSpace() ? c.r : LinearToGammaSpace(max(c.rgb, 0)).r);
            clip(aS - _Cutoff);
            o = half4(c.rgb * vc.rgb * x2, aS);
        }
        else if (_PtcSub > 0.5 && _PtcSub < 2.5)
        {
            // 1861654 / 2212563 (1), 2056070 (2): h = smooth01(sat((|z| - 1) / 23)), 57320's height fade (the particle's height above the effect's
            // origin here, UNPROVEN). 1: out (A0 dye(2 A0 T vc), A0 T.a) soft h; 2: out (dye(h soft 2 A0 T vc), h soft A0 T.a); the lum gate on T
            float hh = abs(i.worldPos.y - mul(unity_ObjectToWorld, float4(0, 0, 0, 1)).y) / max(_UnityScale, 1e-6);
            half h = CM_Smooth01(saturate((hh - 1) / 23));
            half3 x0 = c.rgb * vc.rgb * x2;
            if (_PtcSub < 1.5) o = half4(CM_PtcDye(i, A0 * x0, c.rgb) * A0, A0 * c.a) * soft * h;
            else o = half4(CM_PtcDye(i, h * soft * A0 * x0, c.rgb), h * soft * A0 * c.a);
        }
        else if (_PtcSub > 2.5 && _PtcSub < 3.5)
        {
            // 2671673: out (4 A0 lum(T) Ps vc.r, A0 Ps.a) soft; Ps = lerp(lum P, P, dyesat) (P = _FireDye, white stand-in; dyesat _PtcPert.y)
            half4 P = _FireDye;
            half4 Ps = lerp(dot(P.rgb, half3(0.3, 0.59, 0.11)).xxxx, P, _PtcPert.y);
            half lt = dot(IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0)), half3(0.3, 0.59, 0.11));
            o = half4(CM_VdL(4 * lt * Ps.rgb * vcG.r) * A, A * Ps.a);
        }
        else if (_PtcSub > 3.5)
        {
            // 2109997: out (A dye(2 T vc), A Ar T.a) (the alpha's A^2: Ar the raw step)
            o = half4(CM_PtcDye(i, c.rgb * vc.rgb * x2, c.rgb) * A, A * Ar * c.a);
        }
    }
    else if (_PtcShader < 4.5)
    {
        // 991036 (_PtcSoftPert 1; ps 20 / vs 0 read 2026-11-06): one perturbed tap (+ the band, _PtcEdge); 339022 (_PtcEdge.x 2): soft
        // is CM_PtcNearFade
        half4 c;
        if (_PtcSoftPert > 0.5) c = CM_PtcPertTex(i, t);
        else c = CM_PtcTex(i);
        // 57144 (ps 31 read 2026-11-06): x the cutout's red (_MaskTex); white (unbound) for every other fade
        half a = c.a * vc.a * soft * CM_TEX(_MaskTex, i.uv01.xy).r;
        clip(a - _Cutoff);
        o = half4(CM_PtcDye(i, _PtcVcColour > 1.5 ? c.rgb * vc.rgb : _PtcVcColour > 0.5 ? c.rgb * vc.rgb * x2 : c.rgb, c.rgb), a);   // 2: 2490994, no x 2; census batch 15: _PtcDye
        // 2490994 (_PtcSub 1; census batch 01, ps read 2026-11-07): x lerp(cutout.rgb (t1, _LayerTex), 1, ramp.r (t2, _AddTex)), both at
        // uv0 (GW2 reads t1 at the other uv set; UNPROVEN which particle stream it is)
        if (_PtcSub > 0.5) o.rgb *= lerp(CM_TEX(_LayerTex, i.uv01.xy).rgb, 1, CM_TEX(_AddTex, i.uv01.xy).r);
    }
    else if (_PtcShader < 5.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
        // 2591650 / 1998428 / 2759298 (_PtcSoftPert 1; ps 23 / vs 0 read 2026-11-06): GW2's flow tap has no uv1 phase
        float ph = _PtcSoftPert > 0.5 ? 0 : i.uv01.z;
        float2 f = CM_FIRE_TEX(_FlowTex, (g0 + ph + float2(t * _Flow.w, 0)) * _Flow.x).xy * 2.0 - 1.0;
        half4 c = CM_FIRE_TEX(_MainTex, g0 + f * k);
        // 1998236 (ps 12 / vs 0 read 2026-11-06): x optmult.x (_AlphaScale; 1 for every other flow material)
        half a0 = CM_Smooth01(saturate((c.a - vcG.g) / max(vcG.b - vcG.g, 1e-4))) * vc.a * _AlphaScale;
        half a = a0 * soft;
        // census batch 03 (ps read 2026-11-07): _PtcSub 1 (1764926 / 2502842 / 849209 / 2478139) the colour step on |a|^colorp
        // (_FlowStep.z); 2 (1762755) also a on T.a^2 without vc.a; 3 (1761757) x a noise glow; 4 (2198974) an age-ramp tint, premultiplied
        if (_PtcSub > 1.5 && _PtcSub < 2.5) { a0 = CM_Smooth01(saturate((c.a * c.a - vcG.g) / max(vcG.b - vcG.g, 1e-4))) * _AlphaScale; a = a0 * soft; }
        half aw = _PtcSub > 0.5 && _PtcSub < 2.5 ? pow(abs(a), _FlowStep.z) : a;
        // 1938714 (_AlphaPremultiply 2; ps 34 read 2026-11-06): the colour step on a0, without the soft fade (the bound keeps 3 on a)
        half w = CM_Smooth01(saturate((((_AlphaPremultiply > 1.5 && _AlphaPremultiply < 2.5) ? a0 : aw) - _FlowStep.x) / max(_FlowStep.y - _FlowStep.x, 1e-4)));
        if (_PtcOpacityPost > 0) a *= _PtcOpacityPost;   // census batches 13 / 14 (1765661, 2124603, 2351651): x opacity after the colour step
        half4 C = lerp(_FlowEnd, _FlowStart, w);
        if (_PtcFlowRamp > 0.5) C = half4(CM_TEX_CLAMP(_RampTex, float2(w, 1 - w)).rgb, 1);   // census batch 15 (1763125): the ramp at (w, w)
        // census batch 04 (ps read 2026-11-07): _PtcSub 5 (2476500 / 904569) C = lerp(startcl, endcl, |vc.r|^powclr); 6 (1009892)
        // C = lerp(endcl, startcl, |vc.a|^powclr), premultiplied, alpha 0 (powclr in _FlowStep.z)
        if (_PtcSub > 4.5 && _PtcSub < 5.5) C = lerp(_FlowStart, _FlowEnd, pow(abs(vcG.r), _FlowStep.z));
        if (_PtcSub > 5.5 && _PtcSub < 7.5) C = lerp(_FlowEnd, _FlowStart, pow(abs(vc.a), _FlowStep.z));   // census batch 14: 7 = 6's colour, straight (1894864)
        // census batches 13-15 (ps read 2026-11-07): the colour fc before the output forms. _PtcDye on 2 T C (_PtcDyeTarget 1: 2 T dye(C));
        // _PtcDyeOver (2162656 / 2247310 / 2406930): lerp(dye(x) L, 4 lum(dye(x)) T lerp(oendcl, ostarcl, w), dyeove) (_CxC oendcl, _CxB ostarcl,
        // _CxD.x dyeove; gamma); _PtcSub 8 (2161976): desat(2 T P, dyesat) (P = _FireDye; dyesat _FlowStep.z); x _PtcBright (3698986: 2 ovrb)
        half3 x5 = c.rgb * C.rgb * x2;
        half3 fc = _PtcDyeTarget > 0.5 ? c.rgb * x2 * CM_PtcDye(i, C.rgb, c.rgb) : CM_PtcDye(i, x5, c.rgb);
        if (_PtcDyeOver > 0.5)
        {
            half3 Dc = IsGammaSpace() ? CM_PtcDyeL(i, x5, c.rgb, false) : LinearToGammaSpace(max(CM_PtcDyeL(i, x5, c.rgb, false), 0));
            half3 Og = (IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0))) * lerp(_CxC.rgb, _CxB.rgb, w);
            fc = lerp(fc, CM_VdL(4 * dot(Dc, half3(0.3, 0.59, 0.11)) * Og), _CxD.x);
        }
        if (_PtcSub > 7.5)
        {
            half3 x8 = 2 * (IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0))) * _FireDye.rgb;
            fc = CM_VdL(lerp(dot(x8, half3(0.3, 0.59, 0.11)).xxx, x8, _FlowStep.z));
        }
        fc *= _PtcBright;
        if (_PtcFlowDiffade > 0.5) fc *= _PtcOpacityPost;   // 2351651: the rgb x diffade too
        half nf = 1;
        if (_PtcFarFade.x > 0.5)
        {
            // 2037943 (1: rgb x nf) / 2037980 (2: a x nf before the clip): nf = 1 - smooth01(sat((dist - 100 neardis) / (100 fardist - 100 neardis))),
            // the camera distance in GW2 units
            nf = max(1 - CM_Smooth01(saturate((i.frameB.w - _PtcFarFade.y) / max(_PtcFarFade.z - _PtcFarFade.y, 1e-4))), 0);
            if (_PtcFarFade.x < 1.5) fc *= nf;
        }
        if (_PtcFlowOut > 0.5)
        {
            // census batch 14: 2245377 / 2127752 / 2270280 (1): (rgb cov(a0 soft), a0^2 soft); 2237203 (2): (rgb cov(a0 soft), a0 soft); no clip
            half aa = a0 * soft;
            o = half4(fc * CM_PtcCov(aa), _PtcFlowOut < 1.5 ? a0 * aa : aa);
        }
        else if (_AlphaPremultiply > 0.5)
            // 959389 (1; ps 12 read 2026-11-06): premultiplied, no discard, alpha = the colour lerp's; 1938714 (2): alpha = a;
            // 2759298 (3; ps 23 / vs 0 read 2026-11-06): alpha a, rgb x T.a too
            // 2384285 (4; census batch 14, 2026-11-07): alpha a, the step on a (with the soft fade), no T.a
            o = half4(fc * CM_PtcCov(a * (_AlphaPremultiply > 2.5 && _AlphaPremultiply < 3.5 ? c.a : 1)), _AlphaPremultiply > 1.5 ? a : C.a);
        else
        {
            if (_PtcFarFade.x > 1.5) a *= nf;
            if (_PtcScreenTile > 0)
            {
                // census batch 14 (3699260): x Z = the screen tile (_MaskTex) at screen zotile + g (GW2's screen v runs down); a x Z.a
                float2 sp = i.screenPos.xy / max(i.screenPos.w, 1e-6);
                half4 Z = CM_FIRE_TEX(_MaskTex, float2(sp.x, 1 - sp.y) * _PtcScreenTile + g0);
                fc *= Z.rgb;
                a *= Z.a;
            }
            clip(a - _Cutoff);
            half3 Lf = 1;
            if (abs(_PtcLitMode - 19) < 0.5)
            {
                // 1761997 (_PtcLitMode 19, read here only; ps 37 / vs 0 read 2026-11-06): lit by family 16 mode 1's light (48318): wrap
                // sun + sat(SH(n)) ambint, lifted to the lightness minlum; GW2's VSM shadow and vertex point lights not ported
                float3 Ld = _WorldSpaceLightPos0.xyz;
                Ld = dot(Ld, Ld) > 1e-8 ? normalize(Ld) : float3(0, 1, 0);
                float3 n = -UNITY_MATRIX_V[2].xyz;                                                    // as mode 1
                half3 sun = IsGammaSpace() ? _LightColor0.rgb : LinearToGammaSpace(max(_LightColor0.rgb, 0));
                half wv = 1 - (0.5 - 0.5 * dot(n, Ld));
                half3 amb = saturate(max(ShadeSH9(float4(n, 1)), 0));
                amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
                half3 L1 = sun * (1 - (1 - wv) * (1 - wv)) + amb * _PtcLitK.y;                        // ambint
                half mx = max(L1.r, max(L1.g, L1.b)), mn = min(L1.r, min(L1.g, L1.b));
                half l = max(0.5 * (mx + mn), 1e-5);
                L1 = lerp(L1 * (_PtcLitK.z / l), L1, saturate(l / max(_PtcLitK.z, 1e-5)));          // minlum
                Lf = IsGammaSpace() ? L1 : GammaToLinearSpace(max(L1, 0));
            }
            o = half4(fc * Lf, a);
            if (_PtcSub > 2.5 && _PtcSub < 3.5)
            {
                // 1761757: rgb x 2 |n|^glowpow glow, n = noise (_MaskTex .r) at uv1 scalen + the flow offset flown (_CxA: flown, scalen,
                // glowpow, glow); uv1 = rand.xy here (UNPROVEN stream). GW2 draws it unfogged
                half n = CM_FIRE_TEX(_MaskTex, i.uv01.zw * _CxA.y + f * k * _CxA.x).r;
                half gk = 2 * pow(abs(n), _CxA.z) * _CxA.w;
                o.rgb *= IsGammaSpace() ? gk : pow(max(gk, 0), 2.2);
            }
        }
        if (_PtcSub > 5.5 && _PtcSub < 6.5) o.a = 0;
        if (_PtcSub > 3.5 && _PtcSub < 4.5)
        {
            // 2198974: tint = ramp (_LayerTex) at (vc.a, v) + 2 coltint (_FlowStart) - 1; out (2 T tint a, a premult (_FlowStep.w)), no discard
            half3 R = CM_VdG(CM_TEX_CLAMP(_LayerTex, float2(vcG.a, i.uv01.y))).rgb;
            half3 tint = R + 2 * _FlowStart.rgb - 1;
            half3 Tg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            o = half4(CM_VdL(2 * Tg * tint) * CM_PtcCov(a), a * _FlowStep.w);
        }
        if (_PtcSub > 8.5)
        {
            // census batch 13 (ps read 2026-11-07): 2348214 (9) / 3567192 (10): C4 = desat4((2 T P, P.a), dyesat); ws = the step on T.a (vc.g, vc.b);
            // 9: C4 += ws dyeadd; 10: C4 = C4 sat(1 - ws dyeadd) + ws dyeadd; out C4 ws vc.a soft (all four, premultiplied). dyesat / dyeadd _FlowStep.zw
            half3 Tg9 = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half4 x9 = half4(2 * Tg9 * _FireDye.rgb, _FireDye.a);
            half4 C4 = lerp(dot(x9.rgb, half3(0.3, 0.59, 0.11)).xxxx, x9, _FlowStep.z);
            half ws = CM_Smooth01(saturate((c.a - vcG.g) / max(vcG.b - vcG.g, 1e-4)));
            C4 = _PtcSub < 9.5 ? C4 + ws * _FlowStep.w : C4 * saturate(1 - ws * _FlowStep.w) + ws * _FlowStep.w;
            half aa = ws * vc.a * soft;
            o = half4(CM_VdL(max(C4.rgb, 0)) * aa, C4.a * aa);
        }
    }
    else if (_PtcShader < 6.5)
    {
        // a particle faces the camera: its normal is the view direction
        o = CM_FireCore(i.uv01, i.uv23, vcG, -UNITY_MATRIX_V[2].xyz) * soft;
        // 2026-10-27: the flame modes (740364, 965703) take the particle colour too: the prop's ModelColor
        // (PropColors: the start colour; GW2: rgb x ModelColor x 2), which left the Labyrinth's green and
        // purple torches orange. White on an untinted prop: unchanged. The noise modes already have it.
        if (_FireMode < 1.5) o.rgb *= vc.rgb;
        o.a = saturate(o.a);
    }
    // 2026-11-06 census families (ports_census_A / B / C): bounded tests, before every "greater than" test below
    else if (abs(_PtcShader - 31) < 0.5)
    {
        // 1692678 (One / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): family 3's step on a u-scrolled sprite, masked per
        // channel by the ramp M (_MaskTex, uv0): x = step(lum T), y_c = step(T.a M_c), A_c = lerp(x, y_c, T.a M.r) diffade;
        // r = (2 T.rgb M A vc.rgb soft, 0): additive under One / InvSrcAlpha
        half4 c = CM_TEX(_MainTex, i.uv01.xy + float2(t * _PtcPertSpeed.x, 0));        // scrlspd (u: the same in both UV conventions)
        half3 M = CM_TEX(_MaskTex, i.uv01.xy).rgb;                                         // ramp (raw)
        float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4);
        float base = vcG.a * s - s;
        half lum = dot(IsGammaSpace() ? c.rgb : LinearToGammaSpace(c.rgb), half3(0.3, 0.59, 0.11));
        half xs = CM_Smooth01(saturate(k * (s * lum + base)));
        half3 yv = saturate(k * (s * c.a * M + base));
        half3 ys = yv * yv * (3.0 - 2.0 * yv);
        half3 A = lerp(xs.xxx, ys, c.a * M.r) * _AlphaScale;
        o = half4(c.rgb * M * A * vc.rgb * x2 * soft, 0);
        if (_PtcSub > 0.5) o.rgb *= CM_VdL(normalize(max(_FireDye.rgb, 0.001)));   // census batch 12 (1709899): x the normalised palette (white stand-in)
    }
    else if (abs(_PtcShader - 32) < 0.5)
    {
        // 2467787 (no transparent effect; the template's ps 31 / vs 3 read 2026-11-06, UNPROVEN pass): a procedural radial glow, no
        // texture: g = max(1 - |uv0 x 2 - 1|^2, 0)^gradpwr (_PtcPert.x); A = g vc.a soft; r = (min(4 g, 1) g vc.rgb A, A^2)
        float2 q = i.uv01.xy * 2 - 1;
        half rr = max(1 - dot(q, q), 0);
        half gr = rr > 0 ? pow(rr, _PtcPert.x) : 0;
        half A = gr * vc.a * soft;
        half3 G = gr * vc.rgb;
        if (_PtcSub > 0.5 && _PtcSub < 3.5)
        {
            // census batches 13 / 14 (ps read 2026-11-07), alpha A (not A^2), in GW2's gamma: 1 (2074597) G P; 2 (2289818, 2179208) P G + ovbrt (P + G - P G);
            // 3 (2384299) P = lerp(Pb, Pa, sstep(g0; dyemin, dyemax)), P' = desat(P, dyesat), P' G + ovbrt (G + P - P' G). Pa = _FireDye, Pb = _PtcGlowA
            // (the palette at dyedot / dyedotb: white stand-ins); _PtcPert (gradpwr, ovbrt, dyemin, dyemax), _PtcMlt.y dyesat
            half3 Gg = IsGammaSpace() ? G : LinearToGammaSpace(max(G, 0));
            half3 P = _FireDye.rgb, Pd = P;
            if (_PtcSub > 2.5)
            {
                P = lerp(_PtcGlowA.rgb, _FireDye.rgb, CM_Smooth01(CM_LinStep(rr, _PtcPert.z, _PtcPert.w)));
                Pd = lerp(dot(P, half3(0.3, 0.59, 0.11)).xxx, P, _PtcMlt.y);
            }
            half3 Cg = _PtcSub < 1.5 ? Gg * P : Pd * Gg + _PtcPert.y * (Gg + P - Pd * Gg);
            o = half4(min(4 * gr, 1) * CM_VdL(Cg) * A, A);
        }
        else
            // census batch 15: 2069688 / 2332253 dye g vc (the mask is the sprite texel, _PtcDyeMask 1); _PtcSub 4 (2069688): alpha A
            o = half4(min(4 * gr, 1) * CM_PtcDye(i, G, G) * A, _PtcSub > 3.5 ? A : A * A);
    }
    else if (_PtcShader > 39.5 && _PtcShader < 44.5)
    {
        // families 40-44 (ports_census_B.md; ps read 2026-11-06)
        if (_PtcShader < 40.5)
        {
            // 1760986 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): the vertex alpha sweeps a +-rnge window across
            // 1 - T.a: w = smooth01(sat((vc.a - lo) / (hi - lo))), lo = sat(0.99 - T.a - rnge), hi = sat(1 - T.a + rnge);
            // a = w soft sat(1000 T.a), discard below AlphaRef; rgb = T vc.rgb (no x 2)
            half4 c = CM_TEX(_MainTex, i.uv01.xy);
            half lo = saturate(0.99 - c.a - _PtcPert.x), hi = saturate(1 - c.a + _PtcPert.x);   // rnge
            half w = CM_Smooth01(saturate((vc.a - lo) / max(hi - lo, 1e-4)));
            half a = w * soft * saturate(1000 * c.a);
            clip(a - _Cutoff);
            o = half4(c.rgb * vc.rgb, a);
        }
        else if (_PtcShader < 41.5)
        {
            // 919274 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): three octaves of t1 (_MaskTex .r: the slot named "diffuse", a noise tile; T = t0, the slot named "mask") at scale
            // k / 2, k, 2k, each scrolled in v by t speed plus the particle's phase (uv1.y, uv1.x, uv2.x); n = sat(2 nA nB nC);
            // C = lerp(colorl, colorh, smooth01(sat((n T.a - steprm.x) / (steprm.y - steprm.x)))); rgb = 4 T C vc.rgb,
            // a = 4 n T.a vc.a soft, discard below AlphaRef
            float2 g0 = CM_FireG(i.uv01.xy);
            float k = _PtcPert.x, v = t * _PtcPert.y;                                         // scale, speed
            half nA = CM_FIRE_TEX(_MaskTex, float2(g0.x * 0.5 * k, g0.y * 0.5 * k + i.uv01.w + v)).r;
            half nB = CM_FIRE_TEX(_MaskTex, float2(g0.x * k, g0.y * k + i.uv01.z + v)).r;
            half nC = CM_FIRE_TEX(_MaskTex, float2(g0.x * 2 * k, g0.y * 2 * k + i.uv23.x + v)).r;
            half n = saturate(2 * nA * nB * nC);
            half4 c = CM_TEX(_MainTex, i.uv01.xy);
            half3 C = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, CM_FireStep(n * c.a, _FlowStep.x, _FlowStep.y));   // colorl, colorh (gamma); steprm
            if (!IsGammaSpace()) C = GammaToLinearSpace(max(C, 0));
            half a = 4 * n * c.a * vc.a * soft;
            clip(a - _Cutoff);
            o = half4(c.rgb * C * vc.rgb * x2 * x2, a);
        }
        else if (_PtcShader < 42.5)
        {
            // 2592288 (SrcAlpha / InvSrcAlpha; ps 20 / vs 0 read 2026-11-06): a motion-vector flipbook (CM_PtcMvTiles: phase
            // vc.r, grid / push _Flow.xyz = uvmvspd; the vectors _FlowTex = "- Normal.png", green flipped back) of T's (r, a);
            // a = F.a vc.a soft, discard below AlphaRef; rgb = lerp(frontb, frnta, F.r) (_PtcGlowA / B, gamma)
            float2 g0 = CM_FireG(i.uv01.xy);
            half w;
            float4 tl = CM_PtcMvTiles(g0, vcG.r, _Flow.xy, w);
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.xy)).xy * float2(1, -1);
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.zw)).xy * float2(1, -1);
            half4 A = CM_FIRE_TEX(_MainTex, tl.xy - mA * w * _Flow.z);
            half4 B = CM_FIRE_TEX(_MainTex, tl.zw + mB * (1 - w) * _Flow.z);
            half2 F = lerp(half2(A.r, A.a), half2(B.r, B.a), w);
            if (!IsGammaSpace()) F.x = LinearToGammaSpaceExact(max(F.x, 0));   // the ramp index: a data map imported sRGB, raw back
            half a = F.y * vc.a * soft;
            clip(a - _Cutoff);
            half3 rgb = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, F.x);
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else if (_PtcShader < 43.5)
        {
            // 2434561 (SrcAlpha / One), 2491255 / 2313833 (SrcAlpha / InvSrcAlpha) (ps 20 / vs 0 read 2026-11-06); 3331263 (_PtcLitMode 18,
            // read here only; ps 12 / vs 0 read 2026-11-06). The motion-vector flipbook (CM_PtcMvTiles; vectors _FlowTex) of T = (normal rg,
            // backlight mask b, alpha a), T the "normal" extra (Data, raw; census G: GW2's t0, not baseColor); a = F.a vc.a soft, discard
            // below AlphaRef; the macro map M (_LayerTex = baseColor, sRGB weights) at (F.rg x 2 - 1) normstr + D.xy macrouv.xy macrmul +
            // macrouv.zw, D = the emitter's origin + cntrpos - the pixel in GW2 view space; rgb = lerp(lerp(frontb, frnta, M.r),
            // lerp(backb, backa, M.g), wb) + F.b wl M.b backlit. Mode 18 (3331263): D.z + vwoffst; a time flash Fl (flashflipboo,
            // _MaskTex) crossfades the back colour to lerp(bflash, blash, M.g) and the backlight from bckoff to backlit
            float2 g0 = CM_FireG(i.uv01.xy);
            half w;
            float4 tl = CM_PtcMvTiles(g0, vcG.r, _Flow.xy, w);
            float2 mA = CM_FIRE_TEX(_FlowTex, tl.xy).rg * 2 - 1;                             // motionvector (Data: raw)
            float2 mB = CM_FIRE_TEX(_FlowTex, tl.zw).rg * 2 - 1;
            half4 A = CM_FIRE_TEX(_MainTex, tl.xy - mA * w * _Flow.z);                       // the "normal" extra (Data: raw)
            half4 B = CM_FIRE_TEX(_MainTex, tl.zw + mB * (1 - w) * _Flow.z);
            half4 F = lerp(A, B, w);
            half a = F.a * vc.a * soft;
            clip(a - _Cutoff);
            bool flash = abs(_PtcLitMode - 18) < 0.5;
            // the emitter's origin + cntrpos (GW2 (x, y, z down) -> Unity (x, -z, y), as family 54) - the pixel, in view space; GW2's view: z forward
            float3 cp = float3(_PtcDistAmt.x, -_PtcDistAmt.z, _PtcDistAmt.y) * _UnityScale;
            float3 Du = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 + cp - i.worldPos);
            float3 D = float3(Du.x, Du.y, -Du.z);
            if (flash) D.z += _PtcPert.y * _UnityScale;                                      // vwoffst (GW2 units; UNPROVEN sign)
            half nd2 = -D.z / max(length(D), 1e-5);                                          // -d
            half wb = CM_FireStep(nd2, _PtcRotUV.z, _PtcRotUV.w);                           // bckrnge.zw
            half wl = CM_FireStep(nd2, _PtcRotUV.x, _PtcRotUV.y);                           // bckrnge.xy
            half3 M = CM_FIRE_TEX(_LayerTex, (F.rg * 2 - 1) * _PtcPert.x + D.xy * _PtcUVSS.xy + _PtcUVSS.zw).rgb;   // normstr; macrouv (C# scale)
            if (!IsGammaSpace()) M = LinearToGammaSpace(max(M, 0));                          // baseColor (sRGB) carries the weights
            half3 front = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, M.r);                          // frontb, frnta (gamma)
            half3 back = lerp(_PtcRot.rgb, _PtcRotB.rgb, M.g);                               // backb, backa (gamma)
            half3 lit = _PtcColor.rgb;                                                       // backlit
            if (flash)
            {
                // flshtil = (cols, rows, start frame, fps) (_PtcPertSpeed): one texel per frame, GW2's indexing verbatim (the tap sits on
                // the frame texel's far corner); the flash is the same for every pixel
                float2 cr = max(abs(_PtcPertSpeed.xy), 1e-4);
                float N = cr.x * cr.y;
                float f = frac(floor(_PtcPertSpeed.z) / N + t * _PtcPertSpeed.w / N);
                half Fl = CM_FIRE_TEX(_MaskTex, float2(floor(f * N), floor(f * cr.y)) / cr + 1 / cr).r;   // flashflipboo (Data)
                back = lerp(back, lerp(_FireColorL.rgb, _FireColorH.rgb, M.g), Fl);         // bflash, blash
                lit = lerp(_PtcMlt.rgb, _PtcColor.rgb, Fl);                                  // bckoff -> backlit
            }
            half3 rgb = lerp(front, back, wb) + F.b * wl * M.b * lit;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else
        {
            // 3331524 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): a sprite revealed by a step on (sum T) D.b + D.r + D.g
            // (ssmin, ssmax, fde, opacity: _PtcMlt), sparkles (_AddTex = speccolor) over flowing smoke (_FlowTex, _MaskTex .b;
            // smkmult, smkscle, smkscrl: _PtcPert.xyz), alpha x the gradient's (1 - |G|^2)^gradpwr (_PerturbTex, _PtcDistAmt.x);
            // colour = the vertex colour hue-turned in YIQ by the smoke (huesatr _PtcPert.w, clrinfl _PtcPertSpeed.x), mixed with
            // the probe towards the eye (refamt, roughns: _PtcPertSpeed.yz); x (sparkles spklmlt _PtcPertSpeed.w + smoke light)
            float2 g0 = CM_FireG(i.uv01.xy);
            half4 T0 = CM_FIRE_TEX(_MainTex, g0);
            if (!IsGammaSpace()) T0.rgb = LinearToGammaSpace(max(T0.rgb, 0));            // a data map on the baseColor role
            half3 Db = CM_FIRE_TEX(_LayerTex, g0).rgb;                                   // diffuseb (Data)
            half m = (T0.r + T0.g + T0.b + T0.a) * Db.b + Db.r + Db.g;
            half x = CM_FireStep(m, _PtcMlt.x - 0.1, _PtcMlt.y + 0.2);                  // ssmin, ssmax
            half f = saturate(1 - _PtcMlt.z);                                           // fde
            half A = saturate((x - f) / max(1 - f, 1e-5)) * vc.a * _PtcMlt.w;            // opacity
            half4 C1 = CM_FIRE_TEX(_AddTex, float2(g0.x + 0.01, g0.y + 0.005 * t) * 0.5); // speccolor (Data)
            half4 C2 = CM_FIRE_TEX(_AddTex, float2(g0.x, g0.y - 0.005 * t) * 0.5);
            half C3 = CM_FIRE_TEX(_AddTex, float2(g0.x, g0.y - 0.08 * t) * 0.5).b;
            half3 sp = (64 * C1.rgb * C1.a * C2.rgb * C2.a + 0.007843) * pow(abs(C3), 7);
            float sv = _PtcPert.z * t;                                                    // smkscrl
            float2 fl = CM_FIRE_TEX(_FlowTex, float2(2 * g0.x, 2 * (g0.y - 0.05 * sv)) * _PtcPert.y).rg * 2 - 1;   // flow at smkscle
            half Sm = saturate(CM_FIRE_TEX(_MaskTex, (fl * 0.8 + float2(2 * g0.x, 2 * (g0.y - 0.01 * sv))) * _PtcPert.y).b);   // smoke
            half3 L = sp * Sm * _PtcPertSpeed.w + CM_Smooth01(saturate((_PtcPert.x * Sm + 1) / 3));   // spklmlt; smkmult
            half2 G = CM_FIRE_TEX(_PerturbTex, g0).rg * 2 - 1;                           // gradient (Data)
            half gb = max(1 - dot(G, G), 0);
            half a = A * (gb > 0 ? pow(gb, _PtcDistAmt.x) : 0);                           // gradpwr
            clip(a - _Cutoff);
            // the vertex colour's hue turned in YIQ by the smoke
            half3 vg = vcG.rgb;
            float h = cos(1.117833 * abs(Sm * _PtcPert.x));
            float I = dot(float3(0.596, -0.275, -0.321), vg), Q = dot(float3(0.212, -0.523, 0.311), vg);
            float th = 6.2831 * (h + 1.732051 * (1 - h) + 0.898089) + atan2(Q, I);
            float cc = sqrt(I * I + Q * Q) * _PtcPert.w;                                  // huesatr
            float3 yiq = float3(dot(float3(0.299, 0.587, 0.114), vg), cc * cos(th), cc * sin(th));
            half3 hue = half3(dot(float3(1, 0.956, 0.621), yiq), dot(float3(1, -0.272, -0.647), yiq), dot(float3(1, -1.105, 1.7), yiq));
            half3 tint = lerp(vg, hue, _PtcPertSpeed.x);                                 // clrinfl
            // GW2's engine cube towards the eye at lod roughns: the reflection probe, in gamma; its RGBM alpha taken as 1
            float3 Vw = normalize(_WorldSpaceCameraPos - i.worldPos);
            half3 e = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, Vw, _PtcPertSpeed.z), unity_SpecCube0_HDR);
            if (!IsGammaSpace()) e = LinearToGammaSpace(max(e, 0));
            half3 cl = lerp(saturate(tint), saturate(tint * e * _PtcPertSpeed.y), saturate(_PtcPertSpeed.y));   // refamt
            half3 rgb = L * A * cl;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
    }
    else if (_PtcShader > 49.5 && _PtcShader < 55.5)
    {
        // families 50-55 (ports_census_C.md; ps read 2026-11-06)
        if (_PtcShader < 50.5)
        {
            // 797686 (SrcAlpha / InvSrcAlpha; ps 23 / vs 0 read 2026-11-06): 728777's screen-space background; the mask flow-warped
            // (family 5's warp at uv0 + uv1, no scroll) and stepped from vc.g stepmin to vc.b stepfad; no colour term
            float2 g0 = CM_FireG(i.uv01.xy);
            float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
            // census batch 15 (797687; _PtcSoftPert 1): the flow tap without the uv1 phase, (g.x + frac(t flow.w), g.y) flow.x
            float2 f50 = _PtcSoftPert > 0.5 ? float2(g0.x + frac(t * _Flow.w), g0.y) : g0 + i.uv01.zw;
            float2 f = CM_FIRE_TEX(_FlowTex, f50 * _Flow.x).rg * 2 - 1;          // t3 flow
            half m = CM_FIRE_TEX(_MaskTex, g0 + f * k).r;                                      // t1 mask
            float lo = vcG.g * _StepMin, hi = vcG.b * _AlphaScale;                              // stepmin.x, stepfad.x
            half a = CM_Smooth01(saturate((m - lo) / max(hi - lo, 1e-4))) * vc.a * soft;
            clip(a - _Cutoff);
            float2 p = CM_FIRE_TEX(_PerturbTex, g0 * _PtcUVSS.z + frac(t * _PtcUVSS.xy)).rg * 2 - 1;   // t0 perturb
            float2 s = i.screenPos.xy / max(i.screenPos.w, 1e-6);
            s.y = 1.0 - s.y;   // GW2's screen v runs down (as family 8)
            o = half4(CM_FIRE_TEX(_LayerTex, s * _ScreenTile + p * _BasePtrb).rgb, a);           // t2 background
        }
        else if (_PtcShader < 51.5)
        {
            // 1009882 (One / InvSrcAlpha; ps 23 / vs 0 read 2026-11-06): a polar tunnel. p = 2 g - 1, angle atan2(p.y, p.x) / pi,
            // radius |p|^-uvscpow; three scroller taps (r, g, b) at (angle + t uvss.x + uv1|uv2, radius + t uvss.y + uv1|uv2) x
            // uvss.zw x (0.5, 1, 2), m = their product; r = (2 m T.rgb C.rgb C.a vc.rgb, m T.a C.a) vc.a soft, C = lerp(colorl, colorh, m)
            float2 p = CM_FireG(i.uv01.xy) * 2 - 1;
            float ang = atan2(p.y, p.x) * 0.318310;
            float q = pow(max(length(p), 1e-6), -_PtcMlt.x);                                    // uvscpow.x
            float2 S = t * _PtcUVSS.xy;                                                          // uvss.xy
            float2 u1 = i.uv01.zw, u2 = i.uv23.xy;                                               // GW2 uv1, uv2 (per-particle phases)
            half s1 = CM_FIRE_TEX(_LayerTex, float2(ang + S.x + u1.x, q + S.y + u1.y) * _PtcUVSS.zw * 0.5).r;
            half s2 = CM_FIRE_TEX(_LayerTex, float2(ang + S.x + u2.x, q + S.y + u2.y) * _PtcUVSS.zw).g;
            half s3 = CM_FIRE_TEX(_LayerTex, float2(ang + S.x + u2.y, q + S.y + u2.x) * _PtcUVSS.zw * 2).b;
            half m = s1 * s2 * s3;
            half4 T = CM_TEX(_MainTex, i.uv01.xy);                                              // no frame blend in GW2's shader
            half4 C = lerp(_PtcGlowA, _PtcGlowB, m);                                            // colorl, colorh (gamma)
            half3 Cl = IsGammaSpace() ? C.rgb : GammaToLinearSpace(max(C.rgb, 0));
            half w = m * C.a * vc.a * soft;
            o = half4(T.rgb * Cl * vc.rgb * x2 * w, T.a * w);
        }
        else if (_PtcShader < 52.5)
        {
            // 1692677 (One / InvSrcColor; ps 60 / vs 6 read 2026-11-06): P = -viewPos.xy / 100 (GW2's view dir x camera distance);
            // f = flow(P flowscl + (0, t flowspd)); R = ramp(g + 0.4 f), Mg = ramp(frac g).g; detail D = mask(P dtlscl + 0.4 f +
            // (0.2, t dtlspd)).r Mg dtlopct; a2 = lerp(D, .95 R.b, .95 R.b) s + band(s, dpthsst.xy) band(s, dpthsst.zw) dpthpwr
            // (s: the soft fade over dpthamt); S = scanlines sat(1 - R.r) 1.5; K = base.rgb R.g + S.rgb;
            // r = lerp(.55 color^2 S e1, (4 color K, a2), a2) Mg vc, rgb x r.a
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 P = -CM_PtcViewPos(i).xy / max(_UnityScale, 1e-6) * 0.01;
            float2 f = CM_FIRE_TEX(_FlowTex, P * _PtcPert.x + float2(0, t * _PtcPert.y)).rg * 2 - 1;   // flowscl, flowspd
            half3 R = CM_FIRE_TEX(_LayerTex, g0 + 0.4 * f).rgb;                                  // t2 "ramp": three weights (raw)
            half Mg = CM_FIRE_TEX(_LayerTex, frac(g0)).g;
            half D = CM_FIRE_TEX(_MaskTex, P * _PtcPert.z + 0.4 * f + float2(0.2, t * _PtcPert.w)).r * Mg * _PtcPertSpeed.z;   // dtlscl, dtlspd, dtlopct
            half Bv = lerp(D, 0.95 * R.b, 0.95 * R.b);
            half e1 = CM_PtcBand(soft, _PtcGlowA.xy), e2 = CM_PtcBand(soft, _PtcGlowA.zw);     // dpthsst
            half a2 = Bv * soft + e1 * e2 * _PtcPertSpeed.w;                                     // dpthpwr
            float2 su = g0 * _PtcPertSpeed.x;                                                    // slscale
            half4 S = CM_FIRE_TEX(_AddTex, su + float2(0, t * _PtcPertSpeed.y)) * (saturate(1 - R.r) * 1.5);   // t3 scanlines, slscrll
            half3 B = CM_FIRE_TEX(_MainTex, su + float2(0.6 * t, 0)).rgb;
            if (!IsGammaSpace()) B = LinearToGammaSpace(max(B, 0));
            half3 K = B * R.g + S.rgb;
            half4 Y = 0.55 * _PtcColor * _PtcColor * S * e1;                                     // color (gamma)
            half4 r = lerp(Y, half4(4 * _PtcColor.rgb * K, a2), a2) * Mg * half4(vcG.rgb, vc.a);
            o = half4((IsGammaSpace() ? r.rgb : GammaToLinearSpace(max(r.rgb, 0))) * CM_PtcCov(r.a), r.a);
        }
        else if (_PtcShader < 53.5)
        {
            // 1763456 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): family 5's flow (T at g, a from vc.g / vc.b, C from stepcol)
            // x W: two maps tiled in view space about the model origin (wstilea / wstileb + n dstblnd.xy, n = 2 g - 1), t2 an 8 x 8
            // crossfaded flipbook (crssm, GW2's indexing verbatim), t3 lerped to 1 by dstblnd.w; a = a0 C.a mask(uv0).r W.a; rgb = 2 T C W
            float2 g0 = CM_FireG(i.uv01.xy);
            float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
            float2 f = CM_FIRE_TEX(_FlowTex, (g0 + i.uv01.z + float2(t * _Flow.w, 0)) * _Flow.x).rg * 2 - 1;
            float2 g = g0 + f * k;
            half4 c = CM_FIRE_TEX(_MainTex, g);
            float2 n = g * 2 - 1;
            float2 dv = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / max(_UnityScale, 1e-6);   // modlpos: the effect's origin (UNPROVEN), GW2 units
            float2 uA = dv * _PtcPert.xy + _PtcPert.zw + n * _PtcRot.x;                        // wstilea, dstblnd.x
            float2 uB = dv * _PtcPertSpeed.xy + _PtcPertSpeed.zw + n * _PtcRot.y;              // wstileb, dstblnd.y
            half4 B = lerp(CM_FIRE_TEX(_MaskTex, uB), 1, _PtcRot.w);                           // t3, dstblnd.w
            float2 cr = max(abs(_PtcRotB.xy), 1e-4), iv = 1 / cr;                              // crssm cols, rows
            float T0 = t * _PtcRotB.z, fa = T0 - 0.5 * iv.x;
            float2 o1 = float2(iv.x + 2 * iv.x * floor(frac(fa) * cr.x), iv.y * floor(frac(2 * fa * iv.y) * cr.y));
            float2 o0 = float2(2 * iv.x * floor(frac(T0) * cr.x), iv.y * floor(frac(2 * T0 * iv.y) * cr.y));
            half3 F0 = CM_FIRE_TEX(_LayerTex, uA * iv + o0).rgb, F1 = CM_FIRE_TEX(_LayerTex, uA * iv + o1).rgb;
            half xf = CM_Smooth01(saturate((abs(frac(T0 * cr.x) * 2 - 1) - (0.5 - 0.5 * _PtcRotB.w)) / max(_PtcRotB.w, 1e-4)));
            half3 W = lerp(F0, F1, xf) * B.rgb;                                                // raw (gamma) numbers
            half a0 = CM_Smooth01(saturate((c.a - vcG.g) / max(vcG.b - vcG.g, 1e-4))) * vc.a * soft;
            half w = CM_Smooth01(saturate((a0 - _FlowStep.x) / max(_FlowStep.y - _FlowStep.x, 1e-4)));
            half4 C = lerp(_FlowEnd, _FlowStart, w);                                           // Colors: already linear (as family 5)
            half a = a0 * C.a * CM_FIRE_TEX(_AddTex, g0).r * B.a;                              // t4 mask at the plain uv0
            clip(a - _Cutoff);
            half3 Wl = IsGammaSpace() ? W : GammaToLinearSpace(max(W, 0));
            o = half4(c.rgb * C.rgb * Wl * x2, a);
        }
        else if (_PtcShader < 54.5)
        {
            // 2478033 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): the sprite is a motion-vector flipbook (t0 + mv t2,
            // uvmvspd) by vc.r: RG normal, B backlight, A alpha (x vc.a soft frnta.w); d = view(centre) - view(pixel) in kilo-units:
            // bz / bx = view-angle ranges (bckrnge), M = macro(d.xy macrouv + n normstr); col = lerp(lerp(frontb, frnta, M.r),
            // lerp(backb, backa, M.g), bz) + T.b bx M.b backlit + a projected motion-vector flipbook (t3 + mv t4 at d.xy projmuv
            // + n prjnstr, pruvmvs, by time) x mask(P0) x projcol
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 uA, uB; float b;
            CM_PtcFlipUV(g0, min(vcG.r, 0.999), _PtcRot.xyz, uA, uB, b);                     // uvmvspd
            half4 T = CM_PTC_MVFLIP(_MainTex, _FlowTex, uA, uB, b, _PtcRot.z);                // t0 ("normal" extra, raw), t2 motionvector
            half a = T.a * vc.a * soft * _FireColorH.w;                                         // frnta.w
            clip(a - _Cutoff);
            float3 cp = float3(_PtcDistAmt.x, -_PtcDistAmt.z, _PtcDistAmt.y) * _UnityScale;    // cntrpos, GW2 (x, y, z down) -> Unity (UNPROVEN axes)
            float3 dU = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 + cp - i.worldPos) / max(_UnityScale, 1e-6) * 0.001;
            float3 d = float3(dU.xy, -dU.z);                                                    // GW2 view: z forward
            float dz = d.z / max(length(d), 1e-6);
            half bz = CM_Smooth01(saturate((-dz - _PtcPert.z) / max(_PtcPert.w - _PtcPert.z, 1e-4)));   // bckrnge.zw
            half bx = CM_Smooth01(saturate((-dz - _PtcPert.x) / max(_PtcPert.y - _PtcPert.x, 1e-4)));   // bckrnge.xy
            float2 n = T.rg * 2 - 1;
            half3 M = CM_FIRE_TEX(_LayerTex, d.xy * _LayerFlowUV.xy + n * _PtcMlt.y + _LayerFlowUV.zw).rgb;   // t1 (baseColor), macrouv, normstr
            if (!IsGammaSpace()) M = LinearToGammaSpace(max(M, 0));
            half3 col = lerp(lerp(_FireColorL.rgb, _FireColorH.rgb, M.r), lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, M.g), bz)   // frontb / frnta, backb / backa
                      + T.b * bx * M.b * _PtcPertSpeed.rgb;                                      // backlit
            float2 P0 = d.xy * _LayerScroll.xy + n * _PtcMlt.x + _LayerScroll.zw;              // projmuv, prjnstr
            float2 pA, pB; float pb;
            CM_PtcFlipUV(P0, t * _PtcRotB.w / max(abs(_PtcRotB.x * _PtcRotB.y), 1e-4), _PtcRotB.xyz, pA, pB, pb);   // pruvmvs (fps)
            half3 Pc = CM_PTC_MVFLIP(_AddTex, _PerturbTex, pA, pB, pb, _PtcRotB.z).rgb;        // t3 projectionma, t4 projection (mv)
            half3 rgb = Pc * CM_FIRE_TEX(_MaskTex, P0).rgb * _PtcColor.rgb + col;              // t5 mask, projcol
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else
        {
            // 2343765 / 2502883 (no pass selected; ps all_12 read 2026-11-06): textureless. gr = max(1 - |2 uv - 1|^2, 0)^gradpwr;
            // c = min(overdrv gr, 1) gr C, C = vc.rgb (2343765, overdrv the literal 4) or sat(1 - vc.rgb) (2502883, _PtcMlt.w 1); its
            // YIQ chroma (I, Q) x saturtn; r = (c' a, a), a = soft gr vc.a (premultiplied), alpha 0 for 2502883 (drawn reverse-subtract)
            float2 p = i.uv01.xy * 2 - 1;                                                       // radial: GW2's v direction does not matter
            float q = max(1 - dot(p, p), 0);
            half gr = q > 0 ? pow(q, _PtcMlt.x) : 0;                                            // gradpwr
            half K = _PtcMlt.z > 0 ? _PtcMlt.z : 4;                                             // overdrv (2343765: 4)
            bool inv = _PtcMlt.w > 0.5;
            half3 c = min(K * gr, 1) * gr * (inv ? saturate(1 - vcG.rgb) : vcG.rgb);
            half Y = dot(c, half3(0.299, 0.587, 0.114));
            half I = dot(c, half3(0.596, -0.275, -0.321)) * _PtcMlt.y;                          // saturtn
            half Q = dot(c, half3(0.212, -0.523, 0.311)) * _PtcMlt.y;
            half3 rgb = half3(Y + 0.956 * I + 0.621 * Q, Y - 0.272 * I - 0.647 * Q, Y - 1.105 * I + 1.7 * Q);
            half a = soft * gr * vc.a;
            o = half4((IsGammaSpace() ? max(rgb, 0) : GammaToLinearSpace(max(rgb, 0))) * a, inv ? 0 : a);
        }
    }
    // 2026-11-06 census D-G families (ports_census_D / E / F / G.md): bounded tests, before every "greater than" test below
    else if (_PtcShader > 59.5 && _PtcShader < 62.5)
    {
        // families 60-62 (ports_census_D.md; ps read 2026-11-06)
        if (_PtcShader < 60.5)
        {
            // 3331264 (SrcAlpha / One; ps 31 / vs 3 read 2026-11-06): family 4's fade x 2 vc, x one texel per frame of the flash atlas
            // (_MaskTex .r): flshtil = (cols, rows, start frame, fps) (_PtcRot); f = frac(floor(start) / N + t fps / N), N = cols rows;
            // u = (floor(f N), floor(f rows)) / (cols, rows) + 1 / (cols, rows) in GW2 UVs; a = T.a vc.a soft m, discard below AlphaRef
            float2 cr = float2(abs(_PtcRot.x) > 1e-6 ? _PtcRot.x : 1, abs(_PtcRot.y) > 1e-6 ? _PtcRot.y : 1);
            float n = cr.x * cr.y;
            float f = frac(floor(_PtcRot.z) / n + t * _PtcRot.w / n);
            half m = CM_FIRE_TEX(_MaskTex, (float2(floor(f * n), floor(f * cr.y)) + 1) / cr).r;   // flashflipboo (Data: raw)
            half4 c = CM_TEX(_MainTex, i.uv01.xy) * vc;                                             // GW2 samples t0 once
            half a = c.a * soft * m;
            clip(a - _Cutoff);
            o = half4(c.rgb * x2, a);
        }
        else if (_PtcShader < 61.5)
        {
            // 2502997 (SrcAlpha / InvSrcAlpha; ps 35 / vs 3 read 2026-11-06): family 42's motion-vector flipbook of T's (r, a), phase = time
            // (t fps / N, _Flow = uvmvspd); a = F.a vc.a lerp(1, opa(1.2 uS + 0.8 flow(uS + t flowspd) + t opatile.zw).r, step(vc.g;
            // flowout)) soft x the facing fade (efallof); rgb = lerp(frontb, frnta, F.r)
            float2 g0 = CM_FireG(i.uv01.xy);
            float nf = max(abs(_Flow.x * _Flow.y), 1e-4);
            half w;
            float4 tl = CM_PtcMvTiles(g0, frac(t * _Flow.w / nf), _Flow.xy, w);
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.xy)).xy * float2(1, -1);   // maps.normal: green flipped back to GW2's raw
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.zw)).xy * float2(1, -1);
            half4 A = CM_FIRE_TEX(_MainTex, tl.xy - mA * w * _Flow.z);
            half4 B = CM_FIRE_TEX(_MainTex, tl.zw + mB * (1 - w) * _Flow.z);
            half2 F = lerp(half2(A.r, A.a), half2(B.r, B.a), w);
            if (!IsGammaSpace()) F.x = LinearToGammaSpaceExact(max(F.x, 0));                     // the ramp index: data on the sRGB baseColor role
            float2 uS = g0 * _PtcPert.xy;                                                           // opatile.xy
            float2 fl = CM_FIRE_TEX(_LayerTex, uS + frac(t * _PtcPertSpeed.xy)).rg;                 // flow (Data, raw), flowspd
            half O = CM_FIRE_TEX(_MaskTex, 1.2 * uS + 0.8 * fl + frac(t * _PtcPert.zw)).r;          // opa (Data), opatile.zw
            half m = CM_PtcBand(vcG.g, _PtcPertSpeed.zw);                                           // flowout
            half a = F.y * vc.a * lerp(1, O, m) * soft;
            float nv = abs(dot(normalize(_WorldSpaceCameraPos - i.worldPos), UNITY_MATRIX_V[2].xyz));
            a *= CM_PtcBand(nv, _PtcRotUV.xy);                                                      // efallof (UNPROVEN for planes)
            clip(a - _Cutoff);
            half3 rgb = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, F.x);                                    // frontb, frnta (gamma)
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else
        {
            // 1377175 (opaque, cut at 0.5; ps 76 / vs 0 read 2026-11-06): rgb = 2 T vc + 2 parallax(screen dir - tangent view pardist +
            // n parptrb) parcol + sat(N'.H)^speccp.w speccp + prism((turned n + nview.xy + 1) / 2) prsmfad x facing; all in gamma
            half4 c = CM_TEX(_MainTex, i.uv01.xy);
            clip(c.a * vc.a - _Cutoff);                                                              // the literal 0.5 (_Cutoff)
            half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half3 C = 2 * cg * vcG.rgb;
            float2 nt2 = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy)).xy;                     // maps.normal (NormalMap import)
            float2 n = float2(nt2.x, -nt2.y);                                                        // GW2's raw rg x 2 - 1
            float3 nt = normalize(float3(nt2, sqrt(max(1 - dot(nt2, nt2), 0))));
            float3 N = nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz;   // billboard frame
            float3 L = _WorldSpaceLightPos0.xyz;
            L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
            float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
            float3 H = normalize(V + L);
            float3 Ng = float3(N.x, N.z, -N.y), Hg = float3(H.x, H.z, -H.y);                          // GW2 world axes
            half sp = pow(saturate(dot(Ng.xzy, Hg)), _PtcLitK.w);                                    // GW2's y / z swap (UNPROVEN)
            half3 spec = sp * _PtcLitK.rgb;                                                          // speccp (gamma, raw)
            float sn, cs;
            sincos(t * _PtcPert.x, sn, cs);                                                          // prsmspd
            float2 q = float2(sn * n.y - cs * n.x, -(cs * n.y + sn * n.x));
            float3 nv = float3(0, 0, -1);                                                            // a camera-facing quad's view normal (GW2 z forward)
            half fr = max(1 - pow(abs(nv.z + 1), 0.711497), 0);
            half3 P = CM_FIRE_TEX(_AddTex, (q + nv.xy + 1) * 0.5).rgb * _PtcPert.y;                  // prism (Data), prsmfad
            float3 pv = mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz / max(_UnityScale, 1e-6);
            float2 sdir = -pv.xy / sqrt(dot(pv, pv) + 1);                                            // o2.xy
            float2 vt = float2(dot(V, UNITY_MATRIX_V[0].xyz), -dot(V, UNITY_MATRIX_V[1].xyz));       // o1.xy, tangent-space view
            half3 Par = CM_FIRE_TEX(_MaskTex, (sdir * 2 - 1) - (vt * 2 - 1) * _PtcPert.w + n * _PtcPert.z).rgb * _PtcColor.rgb;   // parallax; pardist, parptrb, parcol
            half3 rgb = C + 2 * Par + spec + P * fr;
            // census phase 3 (batch 38 5512 / 93e9, batch 51 6a6a): _PtcDye on the final pre-fog colour (identity at _PtcDye 0)
            o = half4(CM_PtcDyeL(i, IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 0, false), 1);
        }
    }
    else if (_PtcShader > 69.5 && _PtcShader < 74.5)
    {
        // families 70-74 (ports_census_E.md; ps read 2026-11-06)
        if (_PtcShader < 70.5)
        {
            // 2393352 (SrcAlpha / InvSrcAlpha; ps 20 / vs 0 read 2026-11-06): family 42's motion-vector flipbook (CM_PtcMvTiles: phase vc.r,
            // _Flow = uvmvspd, _FlowTex = "- Normal.png" green flipped back) of T = (cloud index r, emissive g, rim b, alpha a);
            // a = F.a smooth01(sat((lum(F)^steppow - vc.g) / (vc.b - vc.g))) vc.a soft, discard below AlphaRef;
            // C = lerp(lerp(lerp(clouda, cloudb, F.r), rimcol rimbrt, min((F.b rimamt)^rimpow, 1)), emis emibrt, min((F.g emisam)^emipow, 1))
            float2 g0 = CM_FireG(i.uv01.xy);
            half w;
            float4 tl = CM_PtcMvTiles(g0, vcG.r, _Flow.xy, w);
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.xy)).xy * float2(1, -1);
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.zw)).xy * float2(1, -1);
            half4 F = lerp(CM_FIRE_TEX(_MainTex, tl.xy - mA * w * _Flow.z), CM_FIRE_TEX(_MainTex, tl.zw + mB * (1 - w) * _Flow.z), w);
            if (!IsGammaSpace()) F.rgb = LinearToGammaSpace(max(F.rgb, 0));                   // data on the baseColor role: raw back
            half x = pow(max(abs(dot(F.rgb, half3(0.3, 0.59, 0.11))), 1e-6), _PtcPert.w);       // steppow
            half a = F.a * CM_Smooth01(saturate((x - vcG.g) / max(vcG.b - vcG.g, 1e-4))) * vc.a * soft;
            clip(a - _Cutoff);
            half rim = min(pow(max(abs(F.b * _PtcPert.y), 1e-6), _PtcPert.z), 1);              // rimamt, rimpow
            half emi = min(pow(max(abs(F.g * _PtcPertSpeed.y), 1e-6), _PtcPertSpeed.z), 1);    // emisam, emipow
            half3 C = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, F.r);                                  // clouda, cloudb (gamma)
            C = lerp(C, _PtcColor.rgb * _PtcPert.x, rim);                                       // rimcol rimbrt
            C = lerp(C, _PtcMlt.rgb * _PtcPertSpeed.x, emi);                                    // emis emibrt
            o = half4(IsGammaSpace() ? C : GammaToLinearSpace(max(C, 0)), a);
        }
        else if (_PtcShader < 71.5)
        {
            // 1765593 (SrcAlpha / One; ps 12 / vs 0 read 2026-11-06): r = vc (E T.r + T.g) W, discard below AlphaRef; E = the soft fade's
            // intersection band (0.025 -> 0.5 -> 0.975, depth literal 50); W = mask at (view(model origin) - view(pixel)).xy wstilea.xy + wstilea.zw
            half2 T = CM_TEX(_MainTex, i.uv01.xy).rg;                                            // t0 at uv0
            if (!IsGammaSpace()) T = LinearToGammaSpace(max(half3(T, 0), 0)).xy;               // weights on the baseColor role: raw back
            half E = CM_PtcBand(soft, float2(0.025, 0.5)) * CM_PtcBand(soft, float2(0.975, 0.5));
            float2 dv = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / max(_UnityScale, 1e-6);   // modlpos (UNPROVEN, as family 53), GW2 units
            half4 W = CM_FIRE_TEX(_MaskTex, dv * _PtcPert.xy + _PtcPert.zw);                     // t1, wstilea
            o = vc * (E * T.x + T.y) * W;
            clip(o.a - _Cutoff);
        }
        else if (_PtcShader < 72.5)
        {
            // 3670570 (opaque, cut at 0.5; ps 16 / vs 0 read 2026-11-06; GW2 mesh particles, drawn here on the billboard): uv0 flow-warped
            // (family 5's tap) and squashed by height (bouncuv by bouncrg); T a normal map; l = smooth01(sat((Lg.N + 1.5) / 2)); N' = N +
            // nrmoff noise(t pixlspd); r = lerp(cube(V - 2 (V.N') N'), engine cube(N'), envamt.x) l. The material's cube is _EnvCube (GW2
            // axes, raw; _PtcMlt.y 1 when bound, else the reflection probe stands in); GW2's engine cube: the probe (UNPROVEN)
            float2 g0 = CM_FireG(i.uv01.xy);
            if (_PtcSub > 0.5 && _PtcSub < 1.5)
            {
                // 3670559 / 3670593 (_PtcSub 1; census batch 05, ps read 2026-11-07): n = normalize((t2(g uvscrol.xy + t uvscrol.zw).rgb x 2 -
                // (1, 1, 2)) nrmamt + (0, 0, 1)) (t2 the "normal" extra, _BumpMap raw); E = the cube (_EnvCube, else the probe) at reflect(-V, N);
                // P = the probe at N + nrmoff noise (height t1, _LayerTex); out = lerp(E, modx E P, envamt) + 0.01 base (t3, _MainTex). Opaque.
                // _CxA uvscrol, _CxB (nrmamt, modx, envamt)
                float3 nb = (CM_FIRE_TEX(_BumpMap, g0 * _CxA.xy + t * _CxA.zw).rgb * 2 - float3(1, 1, 2)) * _CxB.x + float3(0, 0, 1);
                nb = normalize(nb);
                float3 N1 = normalize(nb.x * UNITY_MATRIX_V[0].xyz - nb.y * UNITY_MATRIX_V[1].xyz + nb.z * UNITY_MATRIX_V[2].xyz);   // family 19's frame (UNPROVEN)
                float3 V1 = normalize(_WorldSpaceCameraPos - i.worldPos);
                float3 R1 = reflect(-V1, N1);
                half3 E1;
                if (_PtcMlt.y > 0.5) E1 = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, float3(R1.x, R1.z, -R1.y)).rgb;
                else { E1 = DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, R1), unity_SpecCube0_HDR); if (!IsGammaSpace()) E1 = LinearToGammaSpace(max(E1, 0)); }
                float3 dw1 = (i.worldPos - unity_ObjectToWorld._m03_m13_m23) / max(_UnityScale, 1e-6);
                float3 nz1 = CM_FIRE_TEX(_LayerTex, dw1.xz * _PtcPert.xy + t * _PtcPert.zw).rgb;
                half3 P1 = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, N1 + _PtcColor.xyz * nz1, 0), unity_SpecCube0_HDR);
                if (!IsGammaSpace()) P1 = LinearToGammaSpace(max(P1, 0));
                half3 r1 = lerp(E1, _CxB.y * E1 * P1, _CxB.z) + 0.01 * CM_VdG(CM_FIRE_TEX(_MainTex, g0)).rgb;
                o = half4(CM_VdL(r1), 1);
                return CM_PtcFog(i, o);
            }
            float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
            float2 f = CM_FIRE_TEX(_FlowTex, (g0 + i.uv01.z + float2(t * _Flow.w, 0)) * _Flow.x).rg * 2 - 1;
            float2 q = g0 + f * k - 0.5 * _Flow.xy - 0.5;
            float3 dw = (i.worldPos - unity_ObjectToWorld._m03_m13_m23) / max(_UnityScale, 1e-6);   // GW2 units about the effect's origin
            half b = CM_FireStep(-dw.y, _PtcRot.x, _PtcRot.y);                                 // GW2 world z (down) in bouncrg (UNPROVEN origin)
            float2 S = lerp(_PtcRotUV.xz, _PtcRotUV.yw, b);                                    // bouncuv
            float2 uT = S * q + 0.5;
            if (_PtcSub > 1.5)
            {
                // 3670553 (_PtcSub 2; census batch 02, ps read 2026-11-07): uv0 + flow(uv0 flowtil.xy + t flowtil.zw) flowamt, u scrolled by
                // uscroll, v squashed by lerp(bouncrg.z, bouncrg.w, v5.w) (v5.w UNPROVEN: the height step stands in). _CxA flowtil, _CxB
                // (flowamt.xy, uscroll, modx)
                float2 f2 = CM_FIRE_TEX(_FlowTex, g0 * _CxA.xy + t * _CxA.zw).rg * 2 - 1;
                float2 u2 = g0 + f2 * _CxB.xy;
                uT = float2(u2.x + t * _CxB.z, (u2.y - 0.5) * lerp(_PtcRot.z, _PtcRot.w, b) + 0.5);
            }
            half4 T = CM_FIRE_TEX(_MainTex, uT);
            clip(T.a - _Cutoff);                                                               // 0.5
            half3 tn = IsGammaSpace() ? T.rgb : LinearToGammaSpace(max(T.rgb, 0));             // a normal map on the baseColor role: raw back
            float3 n = tn * 2 - 1;
            n = n / max(length(n), 1e-5);
            float3 N = normalize(n.x * UNITY_MATRIX_V[0].xyz - n.y * UNITY_MATRIX_V[1].xyz + n.z * UNITY_MATRIX_V[2].xyz);   // family 19's frame (UNPROVEN signs)
            half l = CM_Smooth01(saturate((dot(float3(0.2357, 0.9428, 0.2357), N) + 1.5) * 0.5));        // GW2 (0.2357, 0.2357, -0.9428), z down
            float3 nz = CM_FIRE_TEX(_LayerTex, dw.xz * _PtcPert.xy + t * _PtcPert.zw).rgb;     // height noise (Data): objPos pixeluv + t pixlspd
            float3 N2 = N + _PtcColor.xyz * nz;                                                // nrmoff
            float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
            float3 R = V - 2 * dot(V, N2) * N2;
            half3 e1;
            if (_PtcMlt.y > 0.5) e1 = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, float3(R.x, R.z, -R.y)).rgb;   // t1: cubemaps[0] (GW2 axes, raw)
            else
            {
                e1 = DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, R), unity_SpecCube0_HDR);   // no cube bound: the probe stands in
                if (!IsGammaSpace()) e1 = LinearToGammaSpace(max(e1, 0));
            }
            half3 e2 = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, N2, 0), unity_SpecCube0_HDR);   // t13 (GW2's engine cube)
            if (!IsGammaSpace()) e2 = LinearToGammaSpace(max(e2, 0));
            half3 rgb = lerp(e1, _PtcSub > 1.5 ? _CxB.w * e1 * e2 : e2, _PtcMlt.x) * l;            // envamt.x (3670553: lerp(X, modx X Y))
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
        }
        else if (_PtcShader < 73.5)
        {
            // 2502998 (SrcAlpha / InvSrcAlpha; ps 20 / vs 0 read 2026-11-06): family 42's motion-vector flipbook (phase vc.r x uvmvspd.w) of
            // T's (r, a); C = lerp(frontb, frnta, F.r); a = F.a vc.a lerp(1, O, step(vc.g; flowout)) soft C.a, O = opa(1.2 g opatile.xy +
            // 0.8 flow(g opatile.xy + frac(t flowspd)).rg + frac(t opatile.zw)).r; discard below AlphaRef
            float2 g0 = CM_FireG(i.uv01.xy);
            half w;
            float4 tl = CM_PtcMvTiles(g0, min(vcG.r, 0.999) * _Flow.w, _Flow.xy, w);              // uvmvspd.w scales the phase
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.xy)).xy * float2(1, -1);
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.zw)).xy * float2(1, -1);
            half4 A = CM_FIRE_TEX(_MainTex, tl.xy - mA * w * _Flow.z);
            half4 B = CM_FIRE_TEX(_MainTex, tl.zw + mB * (1 - w) * _Flow.z);
            half2 F = lerp(half2(A.r, A.a), half2(B.r, B.a), w);
            if (!IsGammaSpace()) F.x = LinearToGammaSpaceExact(max(F.x, 0));                      // the ramp index: raw back
            float2 ot = g0 * _PtcPert.xy;                                                          // opatile.xy
            float2 f2 = CM_FIRE_TEX(_PerturbTex, ot + frac(t * _PtcPertSpeed.xy)).rg;             // t3 flow (Data, raw), flowspd
            half O = CM_FIRE_TEX(_MaskTex, 1.2 * ot + 0.8 * f2 + frac(t * _PtcPert.zw)).r;        // t2 opa, opatile.zw
            half4 C = lerp(_PtcGlowA, _PtcGlowB, F.x);                                             // frontb, frnta (gamma)
            half a = F.y * vc.a * lerp(1, O, CM_FireStep(vcG.g, _FlowStep.x, _FlowStep.y)) * soft * C.a;   // flowout
            clip(a - _Cutoff);
            o = half4(IsGammaSpace() ? C.rgb : GammaToLinearSpace(max(C.rgb, 0)), a);
        }
        else
        {
            // 24497 (opaque, cut at 0.5; ps 21 / vs 0 read 2026-11-06): A = smooth01(sat(((s T.a + s vc.a) e - s) / (1 - s))), e = sat(2 (vc.r -
            // 0.5) + mask.r), s = stepmin; r = T + min((0.75 + 0.25 f^2)^fresnl, 1) enmulti cube(reflect(-V, N2)) (GW2's (e / e.a)^2: the
            // probe, UNPROVEN); f = 1 - sat(viewDir_view . N1_world) and N2 = frame(normalize((n x 2 - 1) * V)) evaluated in GW2's axes
            half4 T = CM_TEX(_MainTex, i.uv01.xy);
            half e = saturate((vcG.r - 0.5) * 2 + CM_TEX(_MaskTex, i.uv01.xy).r);              // t2 mask (Data)
            float s = _StepMin;                                                                  // stepmin
            half A = CM_Smooth01(saturate(((s * T.a + s * vc.a) * e - s) / max(1 - s, 1e-4)));
            clip(A - _Cutoff);                                                                   // 0.5
            half3 nr = CM_TEX(_LayerTex, i.uv01.xy).rgb;                                         // t1, the "normal" extra (Data, raw)
            float3 Xw = UNITY_MATRIX_V[0].xyz, Yw = -UNITY_MATRIX_V[1].xyz, Zw = UNITY_MATRIX_V[2].xyz;   // the billboard frame (family 19's, UNPROVEN)
            float3 a1 = nr / max(length(nr), 1e-5);                                              // GW2 normalizes the raw rgb here (no x 2 - 1)
            float3 N1 = normalize(a1.x * Xw + a1.y * Yw + a1.z * Zw);
            float3 vu = mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz;
            float3 Ev = -normalize(float3(vu.xy, -vu.z));                                        // o4: toward the camera, GW2 (D3D) view space
            half f = 1 - saturate(dot(Ev, float3(N1.x, N1.z, -N1.y)));                           // . the world normal in GW2 axes (GW2's mix, kept)
            half F = min(pow(0.75 + 0.25 * f * f, _PtcPert.x), 1);                               // fresnl
            float3 Vu = normalize(_WorldSpaceCameraPos - i.worldPos);
            float3 n2 = (nr * 2 - 1) * float3(Vu.x, Vu.z, -Vu.y);                                // x V componentwise, GW2 world axes (kept)
            n2 = n2 / max(length(n2), 1e-5);
            float3 N2 = normalize(n2.x * Xw + n2.y * Yw + n2.z * Zw);
            half3 E = DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, reflect(-Vu, N2)), unity_SpecCube0_HDR);   // GW2's (e.rgb / e.a)^2
            half3 Tg = IsGammaSpace() ? T.rgb : LinearToGammaSpace(max(T.rgb, 0));
            half3 rgb = Tg + F * E * _PtcPert.y;                                                 // enmulti.x
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
        }
    }
    else if (_PtcShader > 79.5 && _PtcShader < 83.5)
    {
        // families 80-83 (ports_census_F.md; ps read 2026-11-06)
        if (_PtcShader < 80.5)
        {
            // 49625 (One / InvSrcColor; ps 31 / vs 3 read 2026-11-06): x = sat(2 vc.a + T.a), p = x^elecpow (0 at 0);
            // A = smooth01(sat((sat(1 - T.a) - 2 sat(vc.a + negpfiv)) p / (1 - stepmin))) soft; r = (T.rgb A, A); no vertex colour
            half4 c = CM_TEX(_MainTex, i.uv01.xy);                                              // one tap
            half x = saturate(2 * vc.a + c.a);
            half p = x > 0 ? pow(x, _PtcPert.x) : 0;                                            // elecpow
            half y = saturate(1 - c.a) - 2 * saturate(vc.a + _PtcPert.y);                       // negpfiv
            half A = CM_Smooth01(saturate(y * p / max(1 - _StepMin, 1e-4))) * soft;             // stepmin
            o = half4(c.rgb * CM_PtcCov(A), A);
        }
        else if (_PtcShader < 81.5)
        {
            // 3121240 (SrcAlpha / InvSrcAlpha; ps 33 / vs 0 read 2026-11-06): ia = sat(1 - vc.a); f = smooth01(sat((ia + nfallof - T.a) / 2 nfallof));
            // n = (nm.xy f - 0.326078, nz f + 1), s = |N.V|^speccp.w; a = (s speccp.x + opacity) smooth01(sat(100 (T.a - ia))) soft, discard
            // below AlphaRef; rgb = 2 T vc.rgb + s speccp.rgb (GW2's fogamt not ported)
            half4 c = CM_TEX(_MainTex, i.uv01.xy);                                              // one tap
            half ia = saturate(1 - vc.a);
            half f = CM_Smooth01(saturate((ia + _PtcPert.x - c.a) / max(2 * _PtcPert.x, 1e-4)));   // nfallof
            float3 nu = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy));                   // maps.normal (Unity convention)
            float3 nt = float3(nu.x * f - 0.326078, nu.y * f + 0.326078, nu.z * f + 1);       // GW2's raw y is -nu.y, its binormal -U
            float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);
            half d = abs(dot(N, normalize(_WorldSpaceCameraPos - i.worldPos)));
            half sp = d > 0 ? pow(d, _PtcColor.w) : 0;                                          // speccp.w
            half a = (sp * _PtcColor.x + _PtcPert.y) * CM_Smooth01(saturate(100 * (c.a - ia))) * soft;   // speccp.x, opacity
            clip(a - _Cutoff);
            half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half3 rgb = 2 * cg * vcG.rgb + sp * _PtcColor.rgb;                                  // speccp.rgb (gamma)
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else if (_PtcShader < 82.5)
        {
            // 643096 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): three .a taps of tex at scale / scaleb / scalec, scrolled in v by
            // t speed + uv1.x / uv1.y / uv2.x; n = sat(2 nA nB nC), m = lerp(1, n, remapal); C = colorh m T + colorl sat(1 - m T);
            // rgb = 4 T C vc.rgb, a = 2 n T.a vc.a, discard below AlphaRef; no depth fade
            float2 g0 = CM_FireG(i.uv01.xy);
            float v = t * _PtcPertSpeed.x;                                                        // speed
            half nA = CM_FIRE_TEX(_LayerTex, float2(g0.x * _PtcPert.x, g0.y * _PtcPert.x + i.uv01.z + v)).a;   // scale, uv1.x
            half nB = CM_FIRE_TEX(_LayerTex, float2(g0.x * _PtcPert.y, g0.y * _PtcPert.y + i.uv01.w + v)).a;   // scaleb, uv1.y
            half nC = CM_FIRE_TEX(_LayerTex, float2(g0.x * _PtcPert.z, g0.y * _PtcPert.z + i.uv23.x + v)).a;   // scalec, uv2.x
            half n = saturate(2 * nA * nB * nC);
            half m = 1 + _PtcPert.w * (n - 1);                                                    // remapal
            half4 c = CM_TEX(_MainTex, i.uv01.xy);                                                // one tap
            half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half3 mt = m * cg;
            half3 C = _PtcGlowB.rgb * mt + _PtcGlowA.rgb * saturate(1 - mt);                      // colorh, colorl (gamma)
            half3 rgb = 4 * cg * C * vcG.rgb;
            half a = 2 * n * c.a * vc.a;
            clip(a - _Cutoff);
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else
        {
            // 560789 (One / InvSrcColor; ps 12 / vs 0 read 2026-11-06): k = smooth01(sat(|vc.b|^fpower / fadedis)) flow; F = flow((g.x, g.y +
            // frac(t fscrlv)) fscale).rg - 0.5; rgb = 2 T(sat(g + 2 k F)).rgb vc.rgb, a = T(g).a vc.a soft; premultiplied
            float2 g0 = CM_FireG(i.uv01.xy);
            half vb = abs(vcG.b);
            half k = CM_Smooth01(saturate((vb > 0 ? pow(vb, _Flow.y) : 0) / max(_Flow.z, 1e-4))) * _Flow.x;   // fpower, fadedis, flow
            float2 F = CM_FIRE_TEX(_FlowTex, float2(g0.x, g0.y + frac(t * _Flow.w)) * _PtcPert.x).rg - 0.5;  // fscrlv, fscale
            half3 T = CM_FIRE_TEX(_MainTex, saturate(g0 + 2 * k * F)).rgb;
            half a = CM_TEX(_MainTex, i.uv01.xy).a * vc.a * soft;
            o = half4(T * vc.rgb * x2 * CM_PtcCov(a), a);
        }
    }
    else if (_PtcShader > 89.5 && _PtcShader < 94.5)
    {
        // families 90-94 (ports_census_G.md; ps read 2026-11-06)
        if (_PtcShader < 90.5)
        {
            // 618745 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): uv0 perturbed by (flow(g pscale + uv1 + t speedp).rg x 2 - 1) x
            // |vc.r perturb|^pertpow; a = T.a mask(g).g vc.a soft, discard below AlphaRef; rgb = 2 T lerp(vcolori, vcoloro, smooth(sat((vc.g -
            // min) / (max - min))))
            float2 g0 = CM_FireG(i.uv01.xy);
            float k = pow(abs(vcG.r * _PtcPert.x), _PtcPert.y);                                     // perturb, pertpow
            float2 f = CM_FIRE_TEX(_FlowTex, g0 * _PtcPert.z + i.uv01.zw + t * _PtcPert.w).rg * 2 - 1;   // t1 flow at pscale, uv1, speedp
            half4 c = CM_FIRE_TEX(_MainTex, g0 + f * k);
            half a = c.a * CM_FIRE_TEX(_MaskTex, g0).g * vc.a * soft;                               // t2 mask .g
            clip(a - _Cutoff);
            half3 C = lerp(_PtcGlowA.rgb, _PtcGlowB.rgb, CM_FireStep(vcG.g, _FlowStep.x, _FlowStep.y));   // vcolori, vcoloro (gamma); min, max
            if (!IsGammaSpace()) C = GammaToLinearSpace(max(C, 0));
            o = half4(CM_PtcDye(i, c.rgb * C * x2, c.rgb), a);   // census batch 15 (1876122): _PtcDye 1 on 2 T C
        }
        else if (_PtcShader < 91.5)
        {
            // 2491204 (SrcAlpha / One; ps 12 / vs 0 read 2026-11-06): d = the model origin - the pixel in view space (GW2 units); F = flow(macrouv d
            // + frac(t scrlspd.xy)).rg, P = projtile(0.1 macrouv d + 0.9 F + frac(t scrlspd.zw)).g; T at g + 0.5 vc.r (F x 2 - 1);
            // a = soft lerp(P, 1, step(vc.a; smtopa.xy)) step(T.a vc.a; smtopa.zw), discard below AlphaRef; rgb = T
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 d = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / max(_UnityScale, 1e-6);   // modlpos: the object origin (UNPROVEN)
            float4 S = frac(t * _PtcPertSpeed);                                                    // scrlspd
            float2 F = CM_FIRE_TEX(_FlowTex, _PtcUVSS.xy * d + S.xy).rg;                           // t2 flow (raw), macrouv
            half P = CM_FIRE_TEX(_LayerTex, 0.1 * _PtcUVSS.xy * d + 0.9 * F + S.zw).g;             // t1 projtile .g
            half h = CM_FireStep(vc.a, _PtcMlt.x, _PtcMlt.y);                                      // smtopa.xy
            half4 c = CM_FIRE_TEX(_MainTex, g0 + 0.5 * vcG.r * (F * 2 - 1));
            half s2 = CM_FireStep(c.a * vc.a, _PtcMlt.z, _PtcMlt.w);                               // smtopa.zw
            half a = soft * lerp(P, 1, h) * s2;
            clip(a - _Cutoff);
            o = half4(c.rgb, a);
        }
        else if (_PtcShader < 92.5)
        {
            // 2503163 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): a motion-vector flipbook of T.r by time (uvmvspd = cols, rows, push,
            // fps; vectors maps.normal); a = F vc.a x the intersection band of the soft fade (dpthrng) x lerp(1, opa(1.2 q + 0.8 flow(q + frac(t
            // flowspd)) + frac(t opatile.zw)).r, step(vc.g; flowout)), q = g opatile.xy; discard below AlphaRef; rgb = frontb
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 cr = max(abs(_PtcRot.xy), 1e-4);
            float2 uA, uB; float b;
            CM_PtcFlipUV(g0, t * _PtcRot.w / (cr.x * cr.y), _PtcRot.xyz, uA, uB, b);               // uvmvspd
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, uA)).xy * float2(1, -1);       // "- Normal.png": green flipped back (as family 42)
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, uB)).xy * float2(1, -1);
            half F = lerp(CM_FIRE_TEX(_MainTex, uA - b * _PtcRot.z * mA).r, CM_FIRE_TEX(_MainTex, uB + (1 - b) * _PtcRot.z * mB).r, b);
            if (!IsGammaSpace()) F = LinearToGammaSpaceExact(max(F, 0));                           // a density on the baseColor role: raw
            half e = _CameraDepthTexture_TexelSize.z > 16 ? CM_PtcBand(soft, _PtcGlowA.xy) * CM_PtcBand(soft, _PtcGlowA.zw) : 1;   // dpthrng
            float2 q = g0 * _PtcPert.xy;                                                           // opatile.xy
            float2 F2 = CM_FIRE_TEX(_PerturbTex, q + frac(t * _PtcPertSpeed.xy)).rg;               // t2 flow (raw), flowspd
            half O = CM_FIRE_TEX(_MaskTex, 0.2 * q + 0.8 * F2 + q + frac(t * _PtcPert.zw)).r;      // t3 opa, opatile.zw
            half fo = CM_FireStep(vcG.g, _PtcPertSpeed.z, _PtcPertSpeed.w);                         // flowout
            half a = F * vc.a * e * lerp(1, O, fo);
            clip(a - _Cutoff);
            o = half4(IsGammaSpace() ? _PtcColor.rgb : GammaToLinearSpace(max(_PtcColor.rgb, 0)), a);   // frontb
        }
        else if (_PtcShader < 93.5)
        {
            // 2491254 (One / InvSrcAlpha; ps 14 / vs 0 read 2026-11-06): a motion-vector flipbook (vectors maps.normal) phased by smoothstep(vc.r)
            // of T = (normal rg, alpha a) and the albedo P = (colour, heat); painterly H, heat ramp R(P.a, H.rg); K = clamp(P (0.2 + 0.8 H)
            // (2.92, 2.24, 1.11), 0.3, 2) (0.5 + 0.5 R); O = lerp(lum R, T.a vc.a (H + 1), opblend); lit by SH(N) + sun sat(N.L) (point lights
            // not ported); r = ((K L + R) O, O.x) soft, premultiplied
            float2 g0 = CM_FireG(i.uv01.xy);
            half r = vcG.r;
            half p = r * r * (3 - 2 * r);                                                          // the phase: smoothstep(vc.r)
            half w;
            float4 tl = CM_PtcMvTiles(g0, p, _Flow.xy, w);                                         // uvmvspd (min(p, 0.999) inside)
            float2 mA = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.xy)).xy * float2(1, -1);   // "- Normal.png": green flipped back (as family 42)
            float2 mB = UnpackNormalmapRGorAG(CM_FIRE_TEX(_FlowTex, tl.zw)).xy * float2(1, -1);
            half e = CM_Smooth01(saturate((p - 0.38) * 1.612903));
            float2 fl = (CM_FIRE_TEX(_PerturbTex, (g0 + 0.2 * t) * 0.8).rg * 2 - 1) * e;          // t4 flow
            float2 uA = tl.xy - mA * w * _Flow.z + 0.035 * fl;                                     // GW2 also subtracts 1: a whole tile, the same tap
            float2 uB = tl.zw + mB * (1 - w) * _Flow.z + 0.035 * fl;
            half4 T = lerp(CM_FIRE_TEX(_MainTex, uA), CM_FIRE_TEX(_MainTex, uB), w);              // t0: normal rg, alpha a
            half4 P = lerp(CM_FIRE_TEX(_LayerTex, uA), CM_FIRE_TEX(_LayerTex, uB), w);            // t2 albedo (Data)
            if (!IsGammaSpace()) T.rg = LinearToGammaSpace(half3(max(T.rg, 0), 0)).xy;            // data on the baseColor role: raw
            half A = T.a * vc.a;
            float2 n2 = T.rg * 2 - 1;
            float3 nt = normalize(float3(n2, 1));
            half sc = 0.4 * (1 + saturate(1 - p));
            half3 H = CM_FIRE_TEX(_MaskTex, 0.8 * clamp(n2, -0.12, 0.12) + (g0 * 2 - 1) * sc + 1 + 0.2 * fl).rgb;   // t5 painterly
            half3 K = clamp(P.rgb * (0.2 + 0.8 * H) * half3(2.917650, 2.235294, 1.105884), 0.3, 2);
            half3 R = CM_FIRE_TEX(_AddTex, max(saturate(P.a + 0.384615 * P.a * (H.rg - 1)), 0.01)).rgb;   // t3 heat ramp
            K *= 0.5 + 0.5 * R;
            half3 O = lerp(dot(R, half3(0.3, 0.59, 0.11)).xxx, A * (H + 1), _PtcMlt.x);             // opblend
            // GW2's frame: x along the tangent, y along the bitangent, z the particle normal; mapped as family 19 (UNPROVEN signs)
            float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz - nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);
            float3 Ld = _WorldSpaceLightPos0.xyz;
            Ld = dot(Ld, Ld) > 1e-8 ? normalize(Ld) : float3(0, 1, 0);
            half3 sun = IsGammaSpace() ? _LightColor0.rgb : LinearToGammaSpace(max(_LightColor0.rgb, 0));
            half3 amb = max(ShadeSH9(float4(N, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 L = amb + sun * saturate(dot(N, Ld));                                             // shSun.w taken as 0 (UNPROVEN, as mode 10)
            half3 Cf = K * L + R;
            o = half4((IsGammaSpace() ? Cf : GammaToLinearSpace(max(Cf, 0))) * O * soft, O.x * soft);
        }
        else
        {
            // 55835 (opaque, cut at 0.5; ps 18 / vs 0 read 2026-11-06): rgb = T + vc.rgb (in gamma); no depth fade
            half4 c = CM_TEX(_MainTex, i.uv01.xy);                                              // one tap (the flipbook is fps 0)
            clip(c.a * vc.a - 0.5);
            half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half3 rgb = cg + vcG.rgb;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
        }
    }
    else if (_PtcShader > 99.5 && _PtcShader < 199.5)
    {
        // census batches 01-10 (amat_census/read/batch_NN.md; ps read 2026-11-07): families 100+, ten per batch (100-109 batch 01, ...)
        float2 g0 = CM_FireG(i.uv01.xy);
        if (_PtcShader < 100.5)
        {
            // 100 (batch 01): 3331531 (_PtcSub 1: |d|, two-sided) / 1765604 (sat d); SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour.
            // d = n . v1, n the normal map (t1, _LayerTex; NormalMap import), v1 the VS's tangent-space view vector (UNPROVEN): a
            // particle quad has no tangents, so v1 = (0, 0, 1) and d = n.z; e = smooth01(f) vc.a; T x e; rgb = 2 T lerp(1, vc.rgb, mask.g)
            float3 n = UnpackNormalmapRGorAG(CM_FIRE_TEX(_LayerTex, g0));
            n.z = sqrt(max(1 - dot(n.xy, n.xy), 0));
            half d = n.z;
            half f = _PtcSub > 0.5 ? min(abs(d) * 4.0 / 3.0, 1) : saturate(d * 4.0 / 3.0);
            half e = CM_Smooth01(f) * vc.a;
            half4 T = CM_FIRE_TEX(_MainTex, g0);
            clip(T.a * e - _Cutoff);
            T *= e;
            half m = CM_FIRE_TEX(_MaskTex, g0).g;                                                    // t2 mask .g
            o = half4(T.rgb * lerp(1, vc.rgb, m) * x2, T.a);
        }
        else if (_PtcShader < 101.5)
        {
            // 101 (batch 01): 1676453 (One / InvSrcColor, fog to black): two counter-scrolled taps of the scroll layer (t1, _LayerTex) summed,
            // x the literal tint (0.443137, 0, 1, 1), lerped to (0.988235, 0.8, 1, 1) by T.r; A = soft vc.a T.a C.a; rgb = vc C A
            half4 T = CM_VdG(CM_FIRE_TEX(_MainTex, g0));                                            // .r a mask, .a the coverage
            half4 S = CM_FIRE_TEX(_LayerTex, g0 * float2(-2, -0.7) + frac(t * float2(2, -0.6)))
                    + CM_FIRE_TEX(_LayerTex, g0 * float2(3, 1) + frac(t * float2(-4, -0.75)));
            half4 C = lerp(S * half4(0.443137, 0, 1, 1), half4(0.988235, 0.8, 1, 1), T.r);
            half A = soft * vc.a * T.a * C.a;
            o = half4(vc.rgb * CM_VdL(C.rgb) * CM_PtcCov(A), A);
        }
        else if (_PtcShader < 110.5)
        {
            // 110 (batch 02): the triple mask (CM_TripleMask) on a particle. _PtcSub 0 = 2491268 / 2491269 (no vertex colour), 2 = 2491361
            // (rgb x vc.rgb, al x vc.a before the opt ramp), 3 = 2491360 ((rgb, al') x vc after it). rgbaclr _PtcColor; depfade the soft fade
            half3 rgb; half al;
            CM_TripleMask(g0, t, _PtcColor, false, rgb, al);
            if (_PtcSub > 1.5 && _PtcSub < 2.5) { rgb *= vcG.rgb; al *= vc.a; }
            half a = CM_LinStep(al * soft, _CxH.y, _CxH.z);
            half3 cl = CM_VdL(rgb);
            if (_PtcSub > 2.5) { cl *= vc.rgb; a *= vc.a; }
            clip(a - _Cutoff);
            o = half4(cl, a);
        }
        else if (_PtcShader < 112.5)
        {
            // 112 (batch 02): 2477544 (One / InvSrcAlpha): a noise (t0 .r, uv scrolled by dspeed, v pushed by the pmask perturb t1 .r) x
            // bright, stepped against s = sat(1 - vc.a)^sspow (son mixes the step in), x soft; C = lerp(colorl, colorh, |a|^powc);
            // a' = a C.a; out (2 C vc a', min(|a'|^premult, 1)). _CxA (dspeed, pscaleu, pspeed, perturb), _CxB (bright, sspow, son, powc),
            // _CxC.x premult; colorl / colorh _PtcGlowA / B (gamma)
            half s = pow(saturate(1 - vcG.a), _CxB.y);
            half p = CM_FIRE_TEX(_LayerTex, float2(g0.x * _CxA.y + t * _CxA.z, g0.y)).r * 2 - 1;
            float2 un = float2(g0.x + t * _CxA.x, g0.y + p * _CxA.w);
            half n = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(un.x, 1 - un.y))).r * _CxB.x;
            half nv = n * vc.a;
            half a0 = lerp(nv, CM_Smooth01(saturate((nv - s) / max(1 - s, 1e-4))), _CxB.z);
            half a = a0 * soft;
            half4 C = lerp(_PtcGlowA, _PtcGlowB, pow(abs(a), _CxB.w));
            half a2 = a * C.a;
            o = half4(CM_VdL(C.rgb) * vc.rgb * x2 * CM_PtcCov(a2), min(pow(abs(a2), _CxC.x), 1));
        }
        else if (_PtcShader < 113.5)
        {
            // 113 (batch 02): 55602 (One / InvSrcColor): a depth ramp. soft over dpdis (_DepDist); L = sat(2 soft^deppow sprite vc.rgb), the
            // sprite t1 (maindiffuse, _MainTex); R = the ramp t0 (baseColor, _LayerTex) at (soft, v); out ((R vc.rgb + L) brtmult vc.a, vc.a).
            // _CxA (deppow, brtmult)
            half3 sp = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)).rgb;
            half3 L = saturate(2 * pow(max(soft, 1e-5), _CxA.x) * sp * vcG.rgb);
            half3 R = CM_VdG(CM_TEX_CLAMP(_LayerTex, float2(soft, i.uv01.y))).rgb;
            o = half4(CM_VdL((R * vcG.rgb + L) * _CxA.y) * CM_PtcCov(vc.a), vc.a);
        }
        else if (_PtcShader < 120.5)
        {
            // 120 (batch 03): 1997178 / 1998390 "GlowStep": T (flow-warped, t1 _FlowTex) stepped per channel twice (s = 0.999 with vc.a; s =
            // step with |vc.a|^fadepow step); E = T sat(1 - T) vc; rgb = (2 E B color + |2 E A - 2 E B|^glowpow glowclr glwmult B.r) soft,
            // a = B.r soft. GW2's VSM sun shadow (shdwclr) is not ported (lit = 1). _CxA (flwscal, flwspd, flwfade, flwmid), _CxB (step,
            // fadepow, diffade, glowpow), _CxC glowclr (w glwmult), _PtcColor color
            float2 F = CM_FIRE_TEX(_FlowTex, float2(g0.x * _CxA.x + t * _CxA.y, g0.y * _CxA.x)).rg * 2 - 1;
            float2 ut = g0 + F * (_CxA.z * saturate(1 - vc.a) + vc.a * _CxA.w);
            half3 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y))).rgb;
            half l = dot(T, half3(0.3, 0.59, 0.11));
            const float s1 = 0.999;
            half3 A = lerp(CM_Smooth01(saturate((s1 * l + s1 * vc.a - s1) / (1 - s1))).xxx,
                           CM_Smooth01(saturate((s1 * T + s1 * vc.a - s1) / (1 - s1))), T.r) * _CxB.z;
            float s2 = _CxB.x;
            half q = pow(abs(vc.a), _CxB.y) * s2;
            half3 B = lerp(CM_Smooth01(saturate((s2 * l + q - s2) / max(1 - s2, 1e-4))).xxx,
                           CM_Smooth01(saturate((s2 * T + q - s2) / max(1 - s2, 1e-4))), T.r) * _CxB.z;
            half3 E = T * saturate(1 - T) * vcG.rgb;
            half3 G2 = 2 * E * B;
            half3 glow = pow(abs(2 * E * A - G2), _CxB.w) * _CxC.rgb * _CxC.w * B.r;
            o = half4(CM_VdL(G2 * _PtcColor.rgb + glow) * soft, B.r * soft);
        }
        else if (_PtcShader < 121.5)
        {
            // 121 (batch 03): 958315 "MirrorRibbon": a mirrored, perturbed double scroll of the colour map X (_MainTex) blended by B
            // (scrollmask, _LayerTex), masked by M (_MaskTex) x soft vc.a x the edge fade; stepped colour lerp(colorh, colorl). GW2 reads
            // B and M at uv1 and the perturb (_PerturbTex) at uv2: here all at uv0 (UNPROVEN streams). _CxA (offsetp, scrollp, offsetd,
            // scrolld), _CxB (pmin, pmax, pmask, premult), _CxC (stepcol.x, stepcol.y, fadedif), _PtcGlowA colorl, _PtcGlowB colorh
            float2 n1 = (CM_FIRE_TEX(_PerturbTex, float2(g0.x, t * _CxA.y - g0.y)).rg * 2 - 1) * float2(1, -1);
            float2 n2 = CM_FIRE_TEX(_PerturbTex, float2(g0.x + _CxA.x, g0.y + t * _CxA.y)).rg * 2 - 1;
            half b = CM_FIRE_TEX(_LayerTex, g0).r;
            float2 p = lerp(n2, n1, b);
            float y = 2 * g0.y - 1;
            float k = _CxB.y * abs(y) + _CxB.x;
            half E = CM_Smooth01(saturate((abs(y) - 0.9) * -10));
            #define CM_RIB(uv) CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2((uv).x, 1 - (uv).y)))
            half4 X12 = lerp(CM_RIB(float2(2 * g0.x + _CxA.z, 2 * g0.y + t * _CxA.w) + p * k), CM_RIB(float2(2 * g0.x, t * _CxA.w - 2 * g0.y) + p * k), b);
            half4 X34 = lerp(CM_RIB(float2(g0.x + _CxA.z, g0.y + t * _CxA.w) + p * k), CM_RIB(float2(g0.x, t * _CxA.w - g0.y) + p * k), b);
            #undef CM_RIB
            half4 Xc = 2 * X34 * X12 + 0.75;
            half3 Mf = CM_FIRE_TEX(_MaskTex, g0 + p * k * _CxB.z).rgb * soft * vc.a * E;
            half s = CM_Smooth01(saturate((Mf.r * Xc.r - _CxC.x) / max(_CxC.y - _CxC.x, 1e-4)));
            half4 C = lerp(_PtcGlowB, _PtcGlowA, s);
            o = half4(CM_VdL(2 * Xc.rgb * C.rgb * vcG.rgb) * Mf * _CxC.z, Xc.r * Mf.r * C.a * _CxB.w * _CxC.z);
        }
        else if (_PtcShader < 122.5)
        {
            // 122 (batch 04): 1764984: family 10 straight with the step source mask(g.yx).r (_MaskTex, transposed) and the deptest band
            // (_PtcEdge: soft is the band); rgb = T(uv1 uvscale) vc (uv1 read as uv0 here, UNPROVEN); a = step x vc.r fadedif band
            float s = _StepMin;
            half M = CM_FIRE_TEX(_MaskTex, g0.yx).r;
            half a = CM_Smooth01(saturate((s * M + s * vc.a - s) / max(1 - s, 1e-4))) * vcG.r * _AlphaScale * soft;
            clip(a - _Cutoff);
            o = half4(CM_FIRE_TEX(_MainTex, g0 * _PtcPert.y).rgb * vc.rgb, a);
        }
        else if (_PtcShader < 123.5)
        {
            // 123 (batch 04): 831279 motion blur: T scrolled + perturbed, stepped by vc.a; B = a 4-tap motion-blurred scroll of t2 (_LayerTex .r);
            // C = lerp(texblow, texbhi, B); rgb = 2 vc (2 X remaphi + sat(1 - 2 X) remaplo), X = T C; a = A C.a remaphi.w soft. The
            // perturb's uv1 read as uv0 (UNPROVEN). _PtcRot (texausc, texavsc, texau, texav), _PtcRotB (texbusc, texbvsc, texbu, texbv),
            // _PtcPertSpeed.xy (ptrbu, ptrbv), _PtcPert (difptrb, mblur), _CxA texblow, _CxB texbhi, _PtcGlowA remaphi, _PtcGlowB remaplo
            float2 p = CM_FIRE_TEX(_PerturbTex, g0 + t * _PtcPertSpeed.xy).rg * 2 - 1;
            float2 ua = g0 * _PtcRot.xy + t * _PtcRot.zw + p * _PtcPert.x;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y)));
            float s = _StepMin;
            half A = CM_Smooth01(saturate((s * T.a + s * vc.a - s) / max(1 - s, 1e-4))) * _AlphaScale;
            float2 uB = g0 * _PtcRotB.xy + t * _PtcRotB.zw, d = _PtcPert.y * _PtcRotB.zw;
            half B = (CM_FIRE_TEX(_LayerTex, uB + d).r + CM_FIRE_TEX(_LayerTex, uB).r + CM_FIRE_TEX(_LayerTex, uB + 0.05 * d).r + CM_FIRE_TEX(_LayerTex, uB + 0.025 * d).r) * 0.25;
            half4 C = lerp(_CxA, _CxB, B);
            half3 X = T.rgb * C.rgb;
            half3 rgb = 2 * vcG.rgb * (2 * X * _PtcGlowA.rgb + saturate(1 - 2 * X) * _PtcGlowB.rgb);
            half a = A * C.a * _PtcGlowA.w * soft;
            clip(a - _Cutoff);
            o = half4(CM_PtcDye(i, CM_VdL(rgb), 0), a);   // census batch 12 (2472088): _PtcDye 2 on the colour
        }
        else if (_PtcShader < 124.5)
        {
            // 124 (batch 04): 2490763 flash: T at g + perturb(uv1 pscale) perturb (uv1 read as uv0, UNPROVEN); F = the flash strip (_MaskTex)
            // at (t flashs, v); out (F vc.a 2 T vc, F.r T.a vc.a diffade). _PtcPert (perturb, pscale), _PtcRot.x flashs
            float2 gp = g0 + (CM_FIRE_TEX(_PerturbTex, g0 * _PtcPert.y).rg * 2 - 1) * _PtcPert.x;
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, float2(gp.x, 1 - gp.y));
            half3 F = CM_FIRE_TEX(_MaskTex, float2(t * _PtcRot.x, gp.y)).rgb;
            o = half4(F * vc.a * T.rgb * vc.rgb * x2, F.r * T.a * vc.a * _AlphaScale);
        }
        else if (_PtcShader < 125.5)
        {
            // 125 (batch 07): the palette-dye sprite 2350194 (_PtcSub 0), 2179257 / 2467490 (1), 2384300 (2). P = the dye palette colour (GW2
            // reads a texel at dyedot: a runtime composite, _FireDye stands in, white until exported); Ps = lerp(lum P, P, dyesat vc.r).
            // 0: D = Ps + lum(P) addmore vc.g; 1: D = normalize(max(Ps, 0.001)) + addmore vc.g; rgb = D T, a = T.a vc.a soft, premultiplied.
            // 2: D4 = sat(1 - Ps4) + lum addmore vc.g; rgb = lum(T) D4 T.a vc.a soft, alpha D4.a. _PtcPert (dyesat, addmore)
            half4 P = _FireDye;
            half l = dot(P.rgb, half3(0.3, 0.59, 0.11));
            half4 Ps = lerp(l.xxxx, P, _PtcPert.x * vcG.r);
            half4 T = CM_PtcTex(i);
            half3 Tg = CM_VdG(T).rgb;
            half a = T.a * vc.a * soft;
            if (_PtcSub < 1.5)
            {
                half3 D = _PtcSub < 0.5 ? Ps.rgb + l * _PtcPert.y * vcG.g : normalize(max(Ps.rgb, 0.001)) + _PtcPert.y * vcG.g;
                o = half4(CM_VdL(D * Tg) * CM_PtcCov(a), a);
            }
            else if (_PtcSub > 2.5)
            {
                // 3 (census batch 13: 2306243 / 2179206): straight, AlphaRef; rgb = T Ps vc.g + 2 ovrbrt vc.b T (ovrbrt _PtcPert.z)
                clip(a - _Cutoff);
                o = half4(CM_VdL(Tg * Ps.rgb * vcG.g + 2 * _PtcPert.z * vcG.b * Tg), a);
            }
            else
            {
                half4 D4 = saturate(1 - Ps) + l * _PtcPert.y * vcG.g;
                o = half4(CM_VdL(dot(Tg, half3(0.3, 0.59, 0.11)) * D4.rgb) * CM_PtcCov(a), D4.a);
            }
        }
        else if (_PtcShader < 126.5)
        {
            // 126 (batch 11): 1766541 FlowRampEdge (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): F = pert(flow(g)); C = the two-phase flow of T at
            // g (GW2 reads uv1: a billboard has none, UNPROVEN) by flowspd / flow; a = edge(g + pert(C.rg) pedge).r soft; rgb = 2 C ramp(t colorsp, C.r).
            // _FlowTex, _MaskTex edge, _RampTex; _CxA (flowspd, flow, pedge, colorsp)
            float2 F = (CM_FIRE_TEX(_FlowTex, g0).rg * 2 - 1) * _CxA.y;
            float p0 = frac(t * _CxA.x), p1 = frac(t * _CxA.x + 0.5);
            float2 ua = g0 + F * p0, ub = g0 + F * p1;
            half3 C = lerp(CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y))).rgb, CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y))).rgb, abs(2 * p0 - 1));
            half a = CM_FIRE_TEX(_MaskTex, g0 + (C.rg * 2 - 1) * _CxA.z).r * soft;
            clip(a - _Cutoff);
            half3 R = CM_VdG(CM_FIRE_TEX(_RampTex, float2(t * _CxA.w, C.r))).rgb;
            o = half4(CM_VdL(2 * C * R), a);
        }
        else if (_PtcShader < 127.5)
        {
            // 127 (batch 11): PaletteGlow (One / InvSrcAlpha, no fog): _PtcSub 0 = 2127072 (glow), 1 = 2179217 (dye). q = uvsstg.z g + frac(t uvsstg.xy),
            // P = pert(perturb(q)); dUV = g + P difptrb (uv1 read as uv0, UNPROVEN). 0: m = sstep(mask(q + g + P masptrb).r; msmin, msmax); a0 = m
            // alpha(dUV).r diffade; C = palette + glow(dUV) glofade. 1: M = mask(..).r, E = colour(dUV); d = sstep(M; dyemin, dyemax), e = sstep(E;
            // dyemine, dyemaxe); col = lerp(Ca, Cb, d) + 4 d e Cb nglowin, Cb = min(max(max(Pb, 0.001), highcol), 1); a0 = E.r sstep(M; msmin, msmax)
            // diffade. s = sstep(a0; stepmin, stepmax) soft; out s (C a0, a0). Pa = _FireDye, Pb = _CxG (testdye folded in by the importer).
            // _PerturbTex, _MaskTex, _VdTex alpha / E, _SwB glow; _CxA uvsstg, _CxB (masptrb, difptrb, glofade, diffade), _CxC (msmin, msmax,
            // stepmin, stepmax), _CxD (dyemin, dyemax, dyemine, dyemaxe), _CxE highcol, _CxF.x nglowin
            float2 q = _CxA.z * g0 + frac(t * _CxA.xy);
            float2 P = CM_FIRE_TEX(_PerturbTex, q).rg * 2 - 1;
            half M = CM_FIRE_TEX(_MaskTex, q + g0 + P * _CxB.x).r;
            float2 dUV = g0 + P * _CxB.y;
            half3 C;
            half a0;
            if (_PtcSub < 0.5)
            {
                a0 = CM_Smooth01(CM_LinStep(M, _CxC.x, _CxC.y)) * CM_FIRE_TEX(_VdTex, dUV).r * _CxB.w;
                C = _FireDye.rgb + CM_VdG(CM_FIRE_TEX(_SwB, dUV)).rgb * _CxB.z;
            }
            else
            {
                half3 E = CM_VdG(CM_FIRE_TEX(_VdTex, dUV)).rgb;
                half d = CM_Smooth01(CM_LinStep(M, _CxD.x, _CxD.y));
                half3 e = CM_Smooth01(saturate((E - _CxD.z) / max(_CxD.w - _CxD.z, 1e-4)));
                half3 Cb = min(max(max(_CxG.rgb, 0.001), _CxE.rgb), 1), Ca = max(_FireDye.rgb, 0.001);
                C = lerp(Ca, Cb, d) + 4 * d * e * Cb * _CxF.x;
                a0 = E.r * CM_Smooth01(CM_LinStep(M, _CxC.x, _CxC.y)) * _CxB.w;
            }
            half sP = CM_Smooth01(CM_LinStep(a0, _CxC.z, _CxC.w)) * soft;
            return saturate(half4(CM_VdL(max(C, 0)) * a0 * sP, a0 * sP));
        }
        else if (_PtcShader < 128.5)
        {
            // 128 (batch 13): 1764872 FD flow + facing step (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): m = mask(g).r soft; F = pert(flow(g
            // flow.xy + rand + t flow.zw)); T = T(g difuv.xy + t difuv.zw + flowamt F); a0 = m T.a endcl.w; d = sstep(|N.V|; dotfal.xy) (GW2's VS N.V:
            // 1 on a billboard, UNPROVEN); a = sstep(d a0; dotfal.zw); rgb = 2 T endcl. _FlowTex, _MaskTex; _CxA flow, _CxB difuv, _CxC endcl, _CxD dotfal,
            // _CxE.x flowamt
            half m = CM_FIRE_TEX(_MaskTex, g0).r * soft;
            float2 F = CM_FIRE_TEX(_FlowTex, g0 * _CxA.xy + i.uv01.z + t * _CxA.zw).rg * 2 - 1;
            float2 ut = g0 * _CxB.xy + t * _CxB.zw + _CxE.x * F;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
            half d = CM_Smooth01(CM_LinStep(1, _CxD.x, _CxD.y));
            half a = CM_Smooth01(CM_LinStep(d * m * T.a * _CxC.w, _CxD.z, _CxD.w));
            clip(a - _Cutoff);
            o = half4(CM_VdL(2 * T.rgb * _CxC.rgb), a);
        }
        else if (_PtcShader < 129.5)
        {
            // 129 (batch 14): 2127069 palette glow sprite (One / InvSrcAlpha, fog to black): p = pert(perturb(g + t (ptrbu, ptrbv))); T = T(g + perturb p)
            // vc.a; Cc = vc (2 P + 1) (P = _FireDye, white stand-in); R = (2 Cc T, T.a) soft; Mk = mask(g mskscal + t (mskuspd, mskvspd) + perturb p).r;
            // N = lerp(nintens, 1, noise(g).r); out R 2 Mk N soft (soft twice, literal). Every UV read as uv0 (UNPROVEN). _PerturbTex, _MaskTex, _VdTex
            // noise; _CxA (perturb, ptrbu, ptrbv, nintens), _CxB (mskscal, mskuspd, mskvspd)
            float2 p = CM_FIRE_TEX(_PerturbTex, g0 + t * _CxA.yz).rg * 2 - 1;
            float2 ut = g0 + _CxA.x * p;
            half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y))) * vc.a;
            half3 Cc = vcG.rgb * (2 * _FireDye.rgb + 1);
            half Mk = CM_FIRE_TEX(_MaskTex, g0 * _CxB.x + t * _CxB.yz + _CxA.x * p).r;
            half N = lerp(_CxA.w, 1, CM_FIRE_TEX(_VdTex, g0).r);
            half k = 2 * Mk * N * soft * soft;
            o = half4(CM_VdL(2 * Cc * T.rgb) * k, T.a * k);
        }
        else if (_PtcShader < 130.5)
        {
            // 130 (batch 15): 2332252 DyeInvStep (One / One, fog to black): D = the weighted dye of T (mask _SwB); inv = sat(1 - D) T.r; S = t1(g).rgb
            // T.a (_MaskTex); k_c = smooth01(sat((s S_c + s vc.a - s) / (1 - s))) vc.r soft (s = stepmin, _StepMin); out (inv k, 1)
            half4 T = CM_VdG(CM_TEX(_MainTex, i.uv01.xy));
            half3 D = CM_DyeG(T.rgb, CM_TEX(_SwB, i.uv01.xy), false, 1);
            half3 inv = saturate(1 - D) * T.r;
            half3 S = CM_TEX(_MaskTex, i.uv01.xy).rgb * T.a;
            float s = _StepMin;
            half3 k = CM_Smooth01(saturate((s * S + s * vc.a - s) / max(1 - s, 1e-4))) * vcG.r * soft;
            o = half4(CM_VdL(inv) * k, 1);
        }
        else if (_PtcShader < 131.5)
        {
            // 131 (batch 15): 2570984 DyeNoiseMask (SrcAlpha / One, AlphaRef, fog to black): P = pert(perturb(g + t (ptrbu, ptrbv))); T1 = T(g + P perturb);
            // a = soft T1.a vc.a^2; T0 = colour(g) (_LayerTex); D = weighted dye(2 T0 vc, _SwB) sat(4 lum T0); n = lerp(nintens, 1, noise(g).r) (_VdTex);
            // K = mask(g mskscal + t (mskuspd, mskvspd)).rgb (_MaskTex); rgb = 2 modx T1 D n K vc. Every UV read as uv0 (UNPROVEN). _CxA (ptrbu, ptrbv,
            // perturb, nintens), _CxB (mskscal, mskuspd, mskvspd, modx)
            float2 P = CM_FIRE_TEX(_PerturbTex, g0 + t * _CxA.xy).rg * 2 - 1;
            float2 u1 = g0 + P * _CxA.z;
            half4 T1 = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u1.x, 1 - u1.y)));
            half a = soft * T1.a * vc.a * vc.a;
            clip(a - _Cutoff);
            half3 T0 = CM_VdG(CM_FIRE_TEX(_LayerTex, g0)).rgb;
            half3 D = CM_DyeG(2 * T0 * vcG.rgb, CM_FIRE_TEX(_SwB, g0), false, 1) * saturate(4 * dot(T0, half3(0.3, 0.59, 0.11)));
            half n = lerp(_CxA.w, 1, CM_FIRE_TEX(_VdTex, g0).r);
            half3 K = CM_FIRE_TEX(_MaskTex, g0 * _CxB.x + t * _CxB.yz).rgb;
            o = half4(CM_VdL(max(2 * _CxB.w * T1.rgb * D * n * K * vcG.rgb, 0)), a);
        }
        else if (_PtcShader < 132.5)
        {
            // 132 (batch 15): 3780649 FlipFlowDye (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): a cols x rows atlas (uvmvspd.xy) crossfaded at the
            // phase vc.r + vc.g (UNPROVEN source), each tile offset by the raw flow(g flowspe.xy + t flowspe.zw).rg x uv.xy; a = Fb.a Fb.r soft vc.a;
            // rgb = weighted dye(2 Fb lerp(endcl, startcl, Fb.r), _SwB). _FlowTex; _CxA uvmvspd, _CxB flowspe, _CxC.xy uv; _FlowStart / _FlowEnd
            float2 uA, uB; float b;
            CM_PtcFlipUV(g0, vcG.r + vcG.g, float3(_CxA.xy, 0), uA, uB, b);
            float2 F = CM_FIRE_TEX(_FlowTex, g0 * _CxB.xy + t * _CxB.zw).rg * _CxC.xy;
            half4 Fb = lerp(CM_FIRE_TEX(_MainTex, uA + F), CM_FIRE_TEX(_MainTex, uB + F), b);
            half Fr = IsGammaSpace() ? Fb.r : LinearToGammaSpace(max(Fb.rgb, 0)).r;
            half a = Fb.a * Fr * soft * vc.a;
            clip(a - _Cutoff);
            half3 x = Fb.rgb * x2 * lerp(_FlowEnd.rgb, _FlowStart.rgb, Fr);
            o = half4(CM_DyeK(x, CM_FIRE_TEX(_SwB, g0), false), a);
        }
        // CENSUS-PTC-NEXT (the next batch's families go above this line)
        else
            o = CM_PtcTex(i) * vc;
    }
    else if (_PtcShader > 299.5 && _PtcShader < 399.5) return CensusR3Particle(i, vc, vcG, soft, t);   // census r3 (GW2CensusR3Particle.cginc)
    else if (_PtcShader > 499.5 && _PtcShader < 599.5) o = CensusR5Particle(i, vc, vcG, soft, t);   // census round r5
    else if (_PtcShader > 599.5 && _PtcShader < 699.5) o = CensusR6Particle(i, vc, soft, t);   // census r6
    else if (_PtcShader > 699.5 && _PtcShader < 799.5) { bool r7raw; o = CensusR7Particle(i, vc, vcG, soft, t, r7raw); if (r7raw) return o; }   // census r7
    else if (_PtcShader > 29.5)
    {
        // 1764443 (SrcAlpha / One; ps 12 / vs 0 read 2026-11-06; Tome of Justice 1764444): voldecal mode 4's turning
        // swirl on a particle. In GW2 UVs, q = g - 0.5, angles frac(t rota) 2 pi; s0 = the four turned taps of T (r, g, b, a);
        // m = L(g).b (s0 L(g).a + L(q uvscale.x + 0.5).r uvscale.y + L(q uvscale.z + 0.5).g uvscale.w); a = m soft vc.a,
        // discard below AlphaRef; rgb = admult.x color.rgb vc.rgb (the blend applies a)
        float2 g0 = CM_FireG(i.uv01.xy);
        float qx = g0.x - 0.5, qy = g0.y - 0.5;
        float4 sn, cs;
        sincos(frac(t * _PtcRot) * 6.28318, sn, cs);                                      // rota (turns per second)
        float4 u = qx * cs - qy * sn + 0.5, v = qx * sn + qy * cs + 0.5;
        half s0 = CM_FIRE_TEX(_MainTex, float2(u.x, v.x)).r + CM_FIRE_TEX(_MainTex, float2(u.y, v.y)).g
                + CM_FIRE_TEX(_MainTex, float2(u.z, v.z)).b + CM_FIRE_TEX(_MainTex, float2(u.w, v.w)).a;
        half4 L0 = CM_FIRE_TEX(_LayerTex, g0);                                             // diffuseb
        float2 ua = float2(qx, qy) * _PtcRotUV.x + 0.5, ub = float2(qx, qy) * _PtcRotUV.z + 0.5;   // uvscale
        half m = L0.b * (s0 * L0.a + CM_FIRE_TEX(_LayerTex, ua).r * _PtcRotUV.y + CM_FIRE_TEX(_LayerTex, ub).g * _PtcRotUV.w);
        half a = m * soft * vc.a;
        clip(a - _Cutoff);
        half3 C = _PtcMlt.x * _PtcColor.rgb;                                               // admult.x color (gamma)
        if (!IsGammaSpace()) C = GammaToLinearSpace(max(C, 0));
        o = half4(C * vc.rgb, a);
    }
    else if (_PtcShader > 21.5)
    {
        // 50353 (DstColor / SrcColor, GW2's 2x multiply; ps 12 read 2026-11-06): a grey-centred sprite,
        // 127/255 + 2 T vc.rgb vc.a, fogged toward 0.5 (no change); no depth fade, no discard, no frame blend
        half3 cg = CM_TEX(_MainTex, i.uv01.xy).rgb;
        if (!IsGammaSpace()) cg = LinearToGammaSpace(max(cg, 0));
        half4 m = half4(0.498039 + 2 * cg * vcG.rgb * vc.a, 1);
        // census batch 12 (1998167, ps read 2026-11-07; _PtcSub 1): a = sat(soft T.r vc.a), c = 0.501961 + a (vc.rgb - 0.501961)
        if (_PtcSub > 0.5) { half aM = saturate(soft * cg.r * vc.a); m = half4(0.501961 + aM * (vcG.rgb - 0.501961), 1); }
        if (!IsGammaSpace()) m.rgb = 0.5 * pow(max(2 * m.rgb, 0), 2.2);   // the 2x factor converts exactly
        UNITY_APPLY_FOG_COLOR(i.fogCoord, m, fixed4(0.5, 0.5, 0.5, 0.5));
        return m;
    }
    else if (_PtcShader > 20.5)
    {
        // 959376 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): a flow-warped, two-octave screen-blended cloud;
        // its red is the density the vertex colour thresholds (as family 5), colour and fade from colorl -> colorh
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 u1 = i.uv01.zw;                                                            // GW2 uv1 (rand.xy)
        float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
        float2 f = CM_FIRE_TEX(_FlowTex, (g0 + u1.x) * _Flow.x + t * _Flow.w).rg * 2 - 1; // t2 flow, scrolled on u and v
        float2 g = g0 + f * k;
        half m = CM_FIRE_TEX(_MaskTex, g).r;                                              // t1 mask
        float2 d = g * _PtcPert.x;                                                        // dscale.x
        float sc = t * _PtcPertSpeed.x;                                                   // dscroll.x
        half3 A = CM_FIRE_TEX(_MainTex, float2(d.x + sc, d.y) + u1.y).rgb;
        half3 B = CM_FIRE_TEX(_MainTex, float2(2 * d.x + sc, 2 * d.y) + u1.x).rgb;
        if (!IsGammaSpace()) { A = LinearToGammaSpace(max(A, 0)); B = LinearToGammaSpace(max(B, 0)); }
        half3 D = A + B - A * B;
        half a0 = CM_Smooth01(saturate((vc.a * m * D.r - vcG.g) / max(vcG.b - vcG.g, 1e-4)));
        half w = CM_Smooth01(saturate((a0 - _FlowStep.x) / max(_FlowStep.y - _FlowStep.x, 1e-4)));
        half4 C = lerp(_PtcGlowA, _PtcGlowB, w);                                          // colorl, colorh (gamma Vectors)
        half a = a0 * C.a * soft;
        clip(a - _Cutoff);
        half3 rgb = 2 * D * C.rgb;
        o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
    }
    else if (_PtcShader > 19.5)
    {
        // 3670935 (SrcAlpha / One; ps 12 read 2026-11-06): a flow-distorted noise masks the sprite
        // 2490954 (ps 12 / vs 0 read 2026-11-06): uv1 / uv2 carry TexTransform scrolls (u per second: _PtcPertSpeed.z / .w; 0 on
        // 3670935), applied before the scale as GW2's VS does (UNPROVEN sign)
        float2 f = CM_FIRE_TEX(_FlowTex, (CM_FireG(i.uv23.xy) + float2(t * _PtcPertSpeed.w, 0)) * _PtcPert.xy).rg * 2 - 1;   // t2 flow at uv2 (fscalex, fscaley)
        half n = CM_FIRE_TEX(_LayerTex, (CM_FireG(i.uv01.zw) + float2(t * _PtcPertSpeed.z, 0)) * _PtcPert.zw + f * _PtcPertSpeed.x).r;   // t1 noise at uv1 + f flow
        half4 c = CM_PtcTex(i);
        half a = 2 * _PtcPertSpeed.y * n * c.a * vc.a * soft;                                       // dp2(a, ovrb) = 2 ovrb a
        clip(a - _Cutoff);
        o = half4(c.rgb * vc.rgb * x2, a);
    }
    else if (_PtcShader > 18.5)
    {
        // 698549 (SrcAlpha / InvSrcAlpha; ps 37 / vs 0 read 2026-11-06): perturbed, normal-mapped sprite with sun specular and rim.
        // _PtcLitMode 7, 643098 (ps 11 / vs 0 read 2026-11-06): the perturb expanded twice (4 rg - 3), specular |N.L|^specpow,
        // rim max(1 - |N.V|^rimpow, 0) (_PtcColor.w)
        bool m7 = abs(_PtcLitMode - 7) < 0.5;
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 p = CM_FIRE_TEX(_PerturbTex, g0 + frac(t * _PtcPertSpeed.xy)).rg * 2 - 1;   // ptscrll; 643098: (panim, panim)
        if (m7) p = p * 2 - 1;
        float2 g = g0 + p * _PtcPert.x;                                                      // perturb.x
        half4 c = CM_FIRE_TEX(_MainTex, g) * vc;
        half a = c.a * soft;
        clip(a - _Cutoff);
        float2 nn = UnpackNormalmapRGorAG(CM_FIRE_TEX(_LayerTex, g)).xy;   // the "normal" role: a NormalMap import
        float3 nt = float3(nn, sqrt(max(1 - dot(nn, nn), 0)));
        float3 V = UNITY_MATRIX_V[2].xyz;          // toward the camera (view +Z in world)
        // GW2 frame: x along the sprite's u (right), y along its v (GW2 v runs down); UNPROVEN signs: flip y if the light reads upside down
        float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz - nt.y * UNITY_MATRIX_V[1].xyz + nt.z * V);
        float3 L = _WorldSpaceLightPos0.xyz;
        L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
        float3 H = normalize(V + L);
        half spec = pow(max(abs(dot(N, m7 ? L : H)), 1e-4), _PtcLitK.w);
        half rim = m7 ? max(1 - pow(max(abs(dot(N, V)), 1e-4), _PtcColor.w), 0) : CM_Smooth01(saturate(1 - dot(N, V)));
        half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
        half3 rgb = 2 * cg + spec * _PtcLitK.rgb + rim * _PtcColor.rgb;
        o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
    }
    else if (_PtcShader > 17.5)
    {
        // 1764445 (One / InvSrcAlpha; ps 12 read 2026-11-06; the epilogues' orb): a flow-warped projected tile tints the sprite
        float2 g0 = CM_FireG(i.uv01.xy);
        half k = CM_Smooth01(saturate(2 * vc.a - 1));
        float4 to = frac(t * float4(-0.1, 0.2, -0.2, 0.3));
        float2 q = g0 + 0.5;
        float2 f = CM_FIRE_TEX(_FlowTex, q + to.xy).rg * 2 - 1;                       // t2 flow
        half4 P = CM_FIRE_TEX(_LayerTex, 0.1 * q + 0.9 * f + to.zw);                  // t1 projtile
        float2 m = lerp(float2(3, 3), CM_FIRE_TEX(_MaskTex, g0).rg, vc.a);            // t3 fademask
        half4 c = CM_FIRE_TEX(_MainTex, g0 + _PtcPert.x * m * f * _PtcPert.y);         // perturb, pscale
        half3 Pg = IsGammaSpace() ? P.rgb : LinearToGammaSpace(max(P.rgb, 0));
        Pg = lerp(Pg, 1.25, k);
        half Pa = lerp(P.a, 1.25, k);
        half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
        half w = vc.a * c.a * soft;                                                     // the weight, kept linear
        half3 rgb = Pg * cg * vcG.rgb;
        o = half4((IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0))) * vc.a, Pa * w);
    }
    else if (_PtcShader > 16.5)
    {
        // 2313770 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06; Whirling Light): three scrolling masks over a scrolling sprite
        float2 u0 = CM_FireG(i.uv01.xy);
        float2 gs = u0 * _PtcMlt.x;                                                   // allscl
        float2 p = UnpackNormalmapRGorAG(CM_FIRE_TEX(_PerturbTex, gs * _PtcMlt.y)).xy;   // t5 ("normal", a NormalMap import) at pertscl
        float2 b = gs + i.uv01.z * _PtcMlt.x + p * _PtcMlt.z;                          // + uv1.x allscl, + pertamt
        half ma = CM_FIRE_TEX(_LayerTex, b + t * _PtcRot.xy).r;                       // t1 scrolla (aspdu, aspdv)
        half mb = CM_FIRE_TEX(_MaskTex, b + t * _PtcRot.zw).r;                        // t2 scrollb (bspdu, bspdv)
        half mc = CM_FIRE_TEX(_FlowTex, b + t * _PtcRotB.xy).r;                       // t3 scrollc (cspdu, cspdv)
        half mk = CM_FIRE_TEX(_AddTex, u0).r;                                         // t4 mask
        half4 c = CM_FIRE_TEX(_MainTex, b + t * _PtcPertSpeed.xy);                    // t0 (difspdu, difspdv)
        half a = ma * mb * mc * mk * c.a * vc.a * soft;
        clip(a - _Cutoff);
        o = half4(c.rgb * vc.rgb * x2, a);
    }
    else if (_PtcShader > 15.5)
    {
        // 339180 / 48318 (see the header), in gamma
        half4 c;
        if (abs(_PtcLitMode - 6) < 0.5)
        {
            // 665567 (ps 35 / vs 3 read 2026-11-06): uv0 warped by the flow (uv0 flowuvs) x the age ramp at (vc.r, vc.g) .rg x flowpow
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 F = CM_FIRE_TEX(_FlowTex, g0 * _Flow.x).rg * 2 - 1;                    // flowuvs
            half2 R1 = CM_TEX_CLAMP(_LayerTex, vcG.rg).rg;                                 // ageramp at GW2 (vc.r, 1 - vc.g)
            c = CM_FIRE_TEX(_MainTex, g0 + R1 * _Flow.y * F);                             // flowpow
        }
        else c = CM_PtcTex(i);
        c.rgb = IsGammaSpace() ? c.rgb : LinearToGammaSpace(c.rgb);
        // census phase 3 (batch 24 08b8 2343638): the base tap dyed, CM_Dye(T0, mask t1 = _SwB) (_PtcDye 1 / 2; a select, 0 = off)
        c.rgb = _PtcDye > 0.5 && _PtcDye < 2.5 ? CM_DyeG(c.rgb, CM_TEX(_SwB, i.uv01.xy), _PtcDye < 1.5, 1) : c.rgb;
        float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4);
        float base = vcG.a * s - s;
        half xs = CM_Smooth01(saturate(k * (s * dot(c.rgb, half3(0.3, 0.59, 0.11)) + base)));
        half ys = CM_Smooth01(saturate(k * (s * c.a + base)));
        half A = lerp(xs, ys, c.a) * _AlphaScale;
        float3 Ld = _WorldSpaceLightPos0.xyz;
        Ld = dot(Ld, Ld) > 1e-8 ? normalize(Ld) : float3(0, 1, 0);
        half3 sun = IsGammaSpace() ? _LightColor0.rgb : LinearToGammaSpace(max(_LightColor0.rgb, 0));
        half3 L;
        if (_PtcLitMode > 7.5 && _PtcLitMode < 8.5)
        {
            // 543111 (mode 8: opaque, cut at 0.5 by _Cutoff, no depth fade; ps 26 / vs 0 read 2026-11-06) / 560796 (SrcAlpha /
            // InvSrcAlpha, frame-blended, soft 17, cut at AlphaRef; ps 16 / vs 0 read 2026-11-06): a normal-mapped sprite lit from
            // above: L = smooth01(1 - sat(N.down)) + ambcol (_PtcColor, gamma); rgb = 2 T vc.rgb L; a = T.a vc.a soft. No sun, no SH
            half a8 = c.a * vc.a * soft;
            clip(a8 - _Cutoff);
            half4 nr = CM_TEX(_LayerTex, i.uv01.xy);
            if (_FrameBlend > 0.5 && i.frameB.z > 0) nr = lerp(nr, CM_TEX(_LayerTex, i.frameB.xy), i.frameB.z);   // GW2 blends the raw rg
            float2 nn = UnpackNormalmapRGorAG(nr).xy;                                       // the "normal" role (a NormalMap import)
            float3 nt = normalize(float3(nn, sqrt(max(1 - dot(nn, nn), 0))));
            // GW2 frame: x along the sprite's u, y along its v (down); the export flips green, so nt.y = -raw y and raw_y (-up) = nt.y up (UNPROVEN)
            float3 N = nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz;
            half r = saturate(-N.y / max(length(N), 1e-5));                               // GW2's N.z: z points down
            half3 L0 = CM_Smooth01(1 - r) + _PtcColor.rgb;                                // ambcol
            half3 rgb = 2 * c.rgb * vcG.rgb * L0;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a8);
        }
        else if (_PtcLitMode > 9.5 && _PtcLitMode < 10.5)
        {
            // 58114 (SrcAlpha / InvSrcAlpha; ps 37 / vs 3 read 2026-11-06): the vertex alpha eroded by vc.r x (1 + addmask(5 g).a), stepped
            // with T.a (stepmin); lit by sun sat(N.L) + SH(N) (GW2's point lights not ported); + E = addmask(g + (upan, vpan)).rgb x emissive,
            // faded out above vc.a 0.9: rgb = (T + gE E) L + a gE E
            float2 g0 = CM_FireG(i.uv01.xy);
            half nz = CM_FIRE_TEX(_MaskTex, 5 * g0).a;
            half er = vc.a - saturate(1 - vcG.r * (nz + 1));
            half a = CM_Smooth01(saturate((s * c.a + s * er - s) / max(1 - s, 1e-4))) * soft;
            clip(a - _Cutoff);
            float3 n = UNITY_MATRIX_V[2].xyz;                                                    // toward the camera (UNPROVEN sign, as mode 2)
            half3 amb = max(ShadeSH9(float4(n, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 Lt = sun * saturate(dot(n, Ld)) + amb;                                         // shSun.w taken as 0 (UNPROVEN)
            half3 em = CM_FIRE_TEX(_LayerTex, g0).rgb;
            if (!IsGammaSpace()) em = LinearToGammaSpace(max(em, 0));
            half3 E = CM_FIRE_TEX(_MaskTex, g0 + _PtcPert.xy).rgb * em;                          // upan, vpan
            half gE = saturate(1 - 10 * (vc.a - 0.9));
            half3 rgb = (c.rgb + gE * E) * Lt + a * gE * E;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else if (_PtcLitMode > 10.5 && _PtcLitMode < 11.5)
        {
            // 191522 (SrcAlpha / InvSrcAlpha; ps 37 / vs 0 read 2026-11-06): mode 1's lighting (wrap sun + sat(SH) ambint, lifted to
            // minlum) on family 10's step of T.a; straight alpha A soft diffade, discard below AlphaRef; rgb = 2 T L vc.rgb
            float3 n = -UNITY_MATRIX_V[2].xyz;                                                    // as mode 1
            half w = 1 - (0.5 - 0.5 * dot(n, Ld));
            half3 amb = saturate(max(ShadeSH9(float4(n, 1)), 0));
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 L1 = sun * (1 - (1 - w) * (1 - w)) + amb * _PtcLitK.y;                         // ambint
            half mx = max(L1.r, max(L1.g, L1.b)), mn = min(L1.r, min(L1.g, L1.b));
            half l = max(0.5 * (mx + mn), 1e-5);
            L1 = lerp(L1 * (_PtcLitK.z / l), L1, saturate(l / max(_PtcLitK.z, 1e-5)));          // minlum (s: the family's _StepMin)
            half a = CM_Smooth01(saturate((s * c.a + s * vc.a - s) / max(1 - s, 1e-4))) * soft * _AlphaScale;   // diffade
            clip(a - _Cutoff);
            half3 rgb = 2 * c.rgb * L1 * vcG.rgb;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else if (_PtcLitMode > 11.5 && _PtcLitMode < 12.5)
        {
            // 2490926 (SrcAlpha / InvSrcAlpha; ps 33 / vs 3 read 2026-11-06): a normal-mapped sprite; L = SH(N) + sun sat(N.L) (+ GW2's
            // vertex point lights, not ported); rgb = 2 T vc.rgb (L + ambient) + T.a speccol sun max(N.H, 1e-4)^(speccol.w T.a);
            // a = T.a vc.a soft, discard below AlphaRef
            half a12 = c.a * vc.a * soft;
            clip(a12 - _Cutoff);
            float2 nn = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy)).xy;             // the "normal" role (a NormalMap import)
            float3 nt = normalize(float3(nn, sqrt(max(1 - dot(nn, nn), 0))));
            float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);   // as mode 8
            half3 amb = max(ShadeSH9(float4(N, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 Lt = amb + sun * saturate(dot(N, Ld));                                     // shSun.w taken as 0 (UNPROVEN, as mode 10)
            float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
            float3 H = normalize(V + Ld);
            half3 C = 2 * c.rgb * vcG.rgb;
            half3 spec = c.a * _PtcColor.rgb * sun * pow(max(dot(N, H), 1e-4), _PtcColor.w * c.a);   // speccol (gamma, raw)
            half3 rgb = C * (Lt + _PtcPert.x) + spec;                                        // ambient
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a12);
        }
        else if (_PtcLitMode > 12.5 && _PtcLitMode < 13.5)
        {
            // 56216 (SrcAlpha / InvSrcAlpha; ps 31 / vs 0 read 2026-11-06): family 10's straight step of T.a x vc.r (no depth fade);
            // rgb = T + 2 sun (128/255) sat(N.H)^(128 sat(N.V)^3 + 6), N the normal map on the billboard frame; no vertex colour
            half A = CM_Smooth01(saturate((s * c.a + s * vc.a - s) / max(1 - s, 1e-4))) * vcG.r;
            clip(A - _Cutoff);
            float2 nn = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy)).xy;
            float3 nt = float3(nn, sqrt(max(1 - dot(nn, nn), 0)));
            float3 N = nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz;
            float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
            float3 H = normalize(V + Ld);
            float x = saturate(dot(N, V));
            half sp = pow(saturate(dot(N, H)), 128 * x * x * x + 6) * 0.501961;
            half3 rgb = c.rgb + 2 * sp * sun;
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), A);
        }
        else if (_PtcLitMode > 15.5 && _PtcLitMode < 16.5)
        {
            // 1009180 (opaque Cutout, One / Zero; ps 28 / vs 0 read 2026-11-06): GW2's light pre-pass sprite. Discard sat(2 T.a) vc.a < 0.5;
            // rgb = 2 T vc.rgb LB.rgb + 2 sat(2 T.a - 1) speccp.rgb sun LB.a, LB = GW2's light buffer (t14, textureIndex 34), stood in by
            // sun sat(N.L) + SH(N) and the sun's highlight pow(sat(N.H), speccp.w), N the normal map (_LayerTex) in the camera-facing frame
            clip(saturate(2 * c.a) * vc.a - 0.5);
            float3 nt = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy));                    // maps.normal (a NormalMap import)
            float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * UNITY_MATRIX_V[2].xyz);   // UNPROVEN sign, as mode 8
            float3 Vv = normalize(_WorldSpaceCameraPos - i.worldPos);
            half nl = dot(N, Ld);
            half3 amb = max(ShadeSH9(float4(N, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 LB = sun * saturate(nl) + amb;                                                   // LightBuffer.rgb (x LightBuffer.y = 1)
            half sp = nl > 0 ? pow(saturate(dot(N, normalize(Ld + Vv))), _PtcColor.w) : 0;        // LightBuffer.a; speccp.w
            half m = saturate(2 * c.a - 1);
            half3 rgb = 2 * c.rgb * vcG.rgb * LB + 2 * m * _PtcColor.rgb * sun * sp;               // speccp.rgb (gamma)
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 1);
        }
        else if (_PtcLitMode > 16.5 && _PtcLitMode < 17.5)
        {
            // 2075349 (SrcAlpha / InvSrcAlpha; ps 16 / vs 0 read 2026-11-06): a = 2 T.a vc.a, discard below AlphaRef; N = the normal map;
            // rgb = 2 T vc.rgb (SH(N) + sun sat(N.L)) + S sssmult w sun, S = T.rgb sub.rgb ssscolr, w = sat((1 - V.L)(1 - Ng.L) / 4)
            // (back-lit). GW2's VSM, its point lights and `normals` (1) are not ported
            half a = 2 * c.a * vc.a;
            clip(a - _Cutoff);
            float3 nt = UnpackNormalmapRGorAG(CM_TEX(_LayerTex, i.uv01.xy));                    // maps.normal (a NormalMap import)
            float3 Ng = UNITY_MATRIX_V[2].xyz;
            float3 N = normalize(nt.x * UNITY_MATRIX_V[0].xyz + nt.y * UNITY_MATRIX_V[1].xyz + nt.z * Ng);   // UNPROVEN sign, as mode 8
            float3 Vv = normalize(_WorldSpaceCameraPos - i.worldPos);
            half w = saturate(0.25 * (1 - dot(Vv, Ld)) * (1 - dot(Ng, Ld)));                       // UNPROVEN: shSunData.xyz = toward the sun
            half3 sub = CM_TEX(_MaskTex, i.uv01.xy).rgb;                                          // subsurface (Data: GW2's raw, gamma)
            half3 S = c.rgb * sub * _PtcColor.rgb;                                                 // ssscolr (gamma)
            half3 amb = max(ShadeSH9(float4(N, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            half3 rgb = 2 * c.rgb * vcG.rgb * (amb + sun * saturate(dot(N, Ld))) + S * _PtcPert.x * w * sun;   // sssmult
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else if (_PtcLitMode > 1.5 && _PtcLitMode < 3.5)
        {
            // 50686 (mode 2: opaque, alpha test 0.5) / 43955 (mode 3: SrcAlpha / InvSrcAlpha; ps 37 / vs 0 read 2026-11-06):
            // wrap-lit sun x 2 vc + SH (x ambint in mode 3), lifted to lightness minlum. GW2's VSM shadow and vertex point lights are not ported.
            half a3 = c.a * vc.a * soft;
            // 1763922 (mode 3 + _PtcFadeVcR 1; ps 16 / vs 0 read 2026-11-06): family 10's step of T.a vc.a with vc.a, x vc.r
            if (_PtcLitMode > 2.5 && _PtcFadeVcR > 0.5) a3 = CM_Smooth01(saturate((s * c.a * vc.a + s * vc.a - s) / max(1 - s, 1e-4))) * vcG.r * soft;
            if (_PtcLitMode > 2.5) clip(a3 - _Cutoff); else clip(c.a * vc.a - 0.5);
            float3 n = UNITY_MATRIX_V[2].xyz;                         // toward the camera (UNPROVEN sign)
            half w = 0.5 + 0.5 * dot(n, Ld);
            half3 amb = saturate(max(ShadeSH9(float4(n, 1)), 0));
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            if (_PtcLitMode > 2.5) amb *= _PtcLitK.y;                 // ambint (43955)
            half3 L0 = 2 * vcG.rgb * sun * (1 - (1 - w) * (1 - w)) + amb;
            half mx = max(L0.r, max(L0.g, L0.b)), mn = min(L0.r, min(L0.g, L0.b));
            half l = max(0.5 * (mx + mn), 1e-5);
            L0 = lerp(L0 * (_PtcLitK.z / l), L0, saturate(l / max(_PtcLitK.z, 1e-5)));
            half3 rgb = c.rgb * L0;
            half3 rgbL = IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0));
            // 46939 (mode 3 + _AlphaPremultiply 1; ps 35 / vs 3 read 2026-11-06): One / InvSrcColor, premultiplied by its own coverage
            if (_PtcLitMode > 2.5 && _AlphaPremultiply > 0.5) rgbL *= CM_PtcCov(a3);
            o = half4(rgbL, _PtcLitMode > 2.5 ? a3 : 1);
        }
        else if (_PtcLitMode < 0.5 || (_PtcLitMode > 3.5 && _PtcLitMode < 5.5))
        {
            // 339180's lighting (modes 0, 4, 5): sun x the sun's height + SH(up)
            half3 amb = max(ShadeSH9(float4(0, 1, 0, 1)), 0);
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            L = sun * max(Ld.y, 0) + amb;
            half3 rgb;
            if (_PtcLitMode > 4.5)
            {
                // 53187 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): a fade sprite, lit: T x vc, a = T.a vc.a soft
                half a = c.a * vc.a * soft;
                clip(a - _Cutoff);
                rgb = 2 * c.rgb * vcG.rgb * L;
                o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
            }
            else if (_PtcLitMode > 3.5)
            {
                // 53182 (One / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): 339180 with the plain soft fade and alpha A T.a soft
                rgb = L * c.rgb * A * 2 * vcG.rgb * soft;
                o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), A * c.a * soft);
            }
            else
            {
                // 339180 (unchanged)
                half f = soft;
                half fd = _CameraDepthTexture_TexelSize.z > 16 ? CM_Smooth01(min(f * 10, 1)) * max(1 - pow(max(f, 1e-5), _PtcLitK.x), 0) : 1;
                rgb = L * c.rgb * A * 2 * vcG.rgb * fd;
                o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), 0);
            }
        }
        else
        {
            float3 n = -UNITY_MATRIX_V[2].xyz;   // the particle faces the camera
            half w = 1 - (0.5 - 0.5 * dot(n, Ld));
            half3 amb = saturate(max(ShadeSH9(float4(n, 1)), 0));
            amb = IsGammaSpace() ? amb : LinearToGammaSpace(amb);
            L = sun * (1 - (1 - w) * (1 - w)) + amb * _PtcLitK.y;
            half mx = max(L.r, max(L.g, L.b)), mn = min(L.r, min(L.g, L.b));
            half l = max(0.5 * (mx + mn), 1e-5);
            L = lerp(L * (_PtcLitK.z / l), L, saturate(l / max(_PtcLitK.z, 1e-5)));
            if (_PtcLitMode > 5.5)
            {
                // 665567 (mode 6): 2 x the age ramp at (vc.r, vc.b) x T x L; a = T.a vc.a soft, discard below AlphaRef
                half3 R2 = CM_TEX_CLAMP(_LayerTex, vcG.rb).rgb;                               // ageramp at GW2 (vc.r, 1 - vc.b), a gamma colour (raw)
                half a6 = c.a * vc.a * soft;
                clip(a6 - _Cutoff);
                half3 rgb6 = 2 * R2 * c.rgb * L;
                o = half4(IsGammaSpace() ? rgb6 : GammaToLinearSpace(max(rgb6, 0)), a6);
            }
            else
            {
                half3 rgb = A * c.rgb * L * 2 * vcG.rgb * soft;
                o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), A * c.a * soft);
            }
        }
    }
    else if (_PtcShader > 14.5)
    {
        // 1654238 (see the header), in gamma
        float2 g = CM_FireG(i.uv01.xy);
        float2 gRaw = g;
        // 2503038 (_PtcSub 1; census batch 02, ps read 2026-11-07): every uv is (g + tileoff.zw) tileoff.xy (_PtcRotUV); the alpha x an
        // alpha tile (_AddTex .r) at (g + alptile.zw) alptile.xy (_PtcRotB) on the raw uv
        if (_PtcSub > 0.5) g = (g + _PtcRotUV.zw) * _PtcRotUV.xy;
        float2 off = t * _PtcPertSpeed.xy + _PtcPertSpeed.zw;                                    // (xspeed, yspeed), (xadd, yadd)
        float2 pr;
        if (_PtcPert.z > 0.5)
        {
            // 1765353 (_PtcPert.z 1; ps 35 / vs 3 read 2026-11-06): the perturb is triplanar in GW2 world units, weighted by the
            // particle's normal (the billboard's; UNPROVEN axes for planes): GW2 (x, y, z down) = Unity (x, z, -y)
            float3 P = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / max(_UnityScale, 1e-6);
            float3 Nu = UNITY_MATRIX_V[2].xyz;
            float3 wt = max((abs(float3(Nu.x, Nu.z, -Nu.y)) - 0.2) * 7, 0);
            wt /= max(wt.x + wt.y + wt.z, 1e-5);
            float2 pa = CM_FIRE_TEX(_PerturbTex, P.yz * _PtcPert.x + off).xy * 2 - 1;
            float2 pb = CM_FIRE_TEX(_PerturbTex, P.xz * _PtcPert.x + off).xy * 2 - 1;
            float2 pc = CM_FIRE_TEX(_PerturbTex, float2(P.x, -P.y) * _PtcPert.x + off).xy * 2 - 1;
            pr = pa * wt.x + pb * wt.y + pc * wt.z;
        }
        else pr = CM_FIRE_TEX(_PerturbTex, g * _PtcPert.x + off).xy * 2 - 1;
        float2 d = pr * vcG.b * _PtcPert.y;
        float2 g2 = g + CM_FIRE_TEX(_MaskTex, g).xy * d;
        half4 c = CM_FIRE_TEX(_MainTex, g2);
        half3 G = CM_FIRE_TEX(_LayerTex, g2).rgb;
        if (!IsGammaSpace()) { c.rgb = LinearToGammaSpace(c.rgb); G = LinearToGammaSpace(G); }
        float s = _StepMin;
        half a = CM_Smooth01(saturate((s * c.a + s * vcG.a - s) / max(1 - s, 1e-4))) * vcG.r * soft;
        if (_PtcSub > 0.5) a *= CM_FIRE_TEX(_AddTex, (gRaw + _PtcRotB.zw) * _PtcRotB.xy).r;
        clip(a - _Cutoff);
        half4 gc = lerp(_PtcGlowA, _PtcGlowB, vcG.g);
        half3 rgb = c.rgb + (2 * G * gc.rgb + 0.001) * gc.a;
        o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
    }
    else if (_PtcShader > 13.5)
    {
        // 55967 (see the header), in gamma
        float2 g = CM_FireG(i.uv01.xy);
        half4 K2 = CM_FIRE_TEX(_MaskTex, 2 * g);
        half cA = CM_FIRE_TEX(_MaskTex, 2 * g - float2(1, 0)).g;
        half cC = CM_FIRE_TEX(_MaskTex, g).b;   // 2026-11-06 audit: r1.z <- t2.xyzw is the blue channel
        half4 I = CM_FIRE_TEX(_LayerTex, 2 * g);
        half4 T = CM_FIRE_TEX(_MainTex, g);
        if (!IsGammaSpace()) { I.rgb = LinearToGammaSpace(I.rgb); T.rgb = LinearToGammaSpace(T.rgb); }
        half4 C = I * K2.r + T;
        half e = saturate(cA + K2.g + _PtcCugfade);
        half A = lerp(e * C.a, C.a, cC);
        half W = lerp(saturate(K2.g), C.a, cC);
        float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4);
        float base = vcG.a * s - s;
        half x = CM_Smooth01(saturate(k * (s * A * dot(C.rgb, half3(0.3, 0.59, 0.11)) + base)));
        half y = CM_Smooth01(saturate(k * (s * A + base)));
        half w = CM_Smooth01(saturate(k * (s * W + base)));
        half3 rgb = lerp(x, y, A) * C.rgb * 2 * vcG.rgb * _AlphaScale;
        o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), lerp(x, w, A) * C.a * _AlphaScale);
    }
    else if (_PtcShader > 12.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 base = 0.6 * g0 + 0.5;
        float2 f = CM_FIRE_TEX(_FlowTex, base + frac(t * float2(-0.01, 0.01))).ba;
        half4 c = CM_FIRE_TEX(_MainTex, g0 + (f - 0.6) * lerp(_PtcDistAmt.x, _PtcDistAmt.y, vcG.a)) * vc;
        half4 L = CM_FIRE_TEX(_LayerTex, base + frac(-0.1 * t) + f);
        half4 m = lerp(half4(1, 1, 1, 1), L, _PtcDistAmt.z);
        c.a *= soft;
        o = m * c;
        clip(o.a - _Cutoff);
    }
    else if (_PtcShader > 11.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float qx = g0.x * _PtcRotUV.z + _PtcRotUV.x - 0.5, qy = g0.y * _PtcRotUV.w + _PtcRotUV.y - 0.5;
        float4 sn, cs;
        sincos(_PtcRot, sn, cs);
        float4 u = qx * cs - qy * sn + 0.5, v = qx * sn + qy * cs + 0.5;
        half s0 = CM_FIRE_TEX(_MainTex, float2(u.x, v.x)).r + CM_FIRE_TEX(_MainTex, float2(u.y, v.y)).g
                + CM_FIRE_TEX(_MainTex, float2(u.z, v.z)).b + CM_FIRE_TEX(_MainTex, float2(u.w, v.w)).a;
        float2 sb, cb;
        sincos(_PtcRotB.xy, sb, cb);
        float2 bu = qx * cb - qy * sb + 0.5, bv = qy * cb + qx * sb + 0.5;
        half4 L0 = CM_FIRE_TEX(_LayerTex, float2(bu.x, bv.x));
        half s = s0 * L0.b + L0.g + CM_FIRE_TEX(_LayerTex, float2(bu.y, bv.y)).r;
        half4 M = CM_FIRE_TEX(_MaskTex, g0);
        half a = s * lerp(M.r, M.g, _PtcMlt.y) * _PtcColor.a;
        o = half4(_PtcMlt.x * _PtcColor.rgb * CM_PtcCov(a), a);
    }
    else if (_PtcShader > 10.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 q = float2(g0.y * _PtcRotUV.w + _PtcRotUV.y, g0.x * _PtcRotUV.z + _PtcRotUV.x) - 0.5;
        float sn, cs;
        sincos(_PtcRot.y, sn, cs);
        half m = CM_FIRE_TEX(_MainTex, float2(q.y * cs - q.x * sn, q.x * cs + q.y * sn) + 0.5).g * CM_FIRE_TEX(_LayerTex, g0).b * _PtcColor.a;
        m *= vc.a;
        o = half4(_PtcMlt.x * _PtcColor.rgb * vc.rgb * CM_PtcCov(m), m);
    }
    else if (_PtcShader > 9.5)
    {
        half4 c = CM_PtcTex(i);
        if (_PtcSoftPert > 0.5)
        {
            // 1009235 (_PtcSoftPert 1; ps 12 / vs 0 read 2026-11-06): one tap at uv0 + pertam x multiply(uv0 + (upan, vpan)).rg, raw
            // (no x 2 - 1); upan / pertam are animated offsets (_PtcRotUV.x, _PtcPert.x), vpan _PtcPertSpeed.y; GW2 UVs
            float2 g0 = CM_FireG(i.uv01.xy);
            float2 pr = CM_FIRE_TEX(_PerturbTex, g0 + float2(_PtcRotUV.x, _PtcPertSpeed.y)).rg;
            c = CM_FIRE_TEX(_MainTex, g0 + _PtcPert.x * pr);
        }
        float s = _StepMin, k = 1.0 / max(1.0 - s, 1e-4);
        if (_PtcStraight > 1.5)
        {
            // 2247287 (_PtcStraight 2; ps 12 / vs 0 read 2026-11-06): r = s T.a + s vc.a - s; A1 = smooth(sat(r / (1 - s))), A2 =
            // smooth(sat(33.3 r)); a = lerp(A1, A2, edgecol.w) diffade soft, discard below AlphaRef; rgb = lerp(edgecol, 2 T vc, A1) (gamma)
            float r = s * c.a + vcG.a * s - s;
            half A1 = CM_Smooth01(saturate(k * r)), A2 = CM_Smooth01(saturate(33.333336 * r));
            half a = lerp(A1, A2, _PtcColor.w) * _AlphaScale * soft;
            clip(a - _Cutoff);
            half3 cg = IsGammaSpace() ? c.rgb : LinearToGammaSpace(max(c.rgb, 0));
            half3 rgb = lerp(_PtcColor.rgb, 2 * cg * vcG.rgb, A1);                    // edgecol (gamma)
            o = half4(IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0)), a);
        }
        else
        {
            half src = _PtcStepLum > 0.5 ? dot(IsGammaSpace() ? c.rgb : LinearToGammaSpace(c.rgb), half3(0.3, 0.59, 0.11)) : c.a;
            half A = CM_Smooth01(saturate(k * (s * src + vcG.a * s - s))) * (_PtcFadeVcR > 0.5 ? vcG.r : 1) * _AlphaScale * soft;
            if (_PtcStepLum > 0.5) o = half4(c.rgb * CM_PtcCov(A), c.a * A);
            else if (_PtcStraight > 0.5) { o = half4(c.rgb, A); clip(A - _Cutoff); }   // 52696 (also 24297, 53315, 3672407, 56002)
            else o = half4(c.rgb * CM_PtcCov(A), A);
            if (_PtcVcColour > 0.5) o.rgb *= vc.rgb * (_PtcVcColour > 1.5 ? 1 : x2);   // 2: x vc.rgb without the x 2 (58202)
        }
    }
    else if (_PtcShader > 8.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float k = pow(abs(vcG.r), _Flow.z) * _Flow.y;
        float2 f = CM_FIRE_TEX(_FlowTex, (g0 + float2(t * _Flow.w, 0)) * _Flow.x).xy * 2.0 - 1.0;
        half4 c = CM_FIRE_TEX(_MainTex, g0 + f * k);
        float2 p = CM_FIRE_TEX(_FlowTex, g0).xy * 2.0 - 1.0;
        half4 sc = CM_FIRE_TEX(_LayerTex, (p * _BasePtrb + i.uv01.zw) * _PtcPertScale);
        half a = CM_Smooth01(saturate((c.a * sc.a - vcG.g) / max(vcG.b - vcG.g, 1e-4))) * vc.a * soft;
        o = half4(c.rgb * sc.rgb * CM_PtcCov(a), a);
    }
    else if (_PtcShader > 7.5)
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        half a = CM_FIRE_TEX(_MaskTex, g0).r * vc.a * soft;
        clip(a - _Cutoff);
        float2 f = CM_FIRE_TEX(_PerturbTex, g0 * _PtcUVSS.z + frac(t * _PtcUVSS.xy)).xy * 2.0 - 1.0;
        float2 s = i.screenPos.xy / max(i.screenPos.w, 1e-6);
        s.y = 1.0 - s.y;   // GW2's screen v runs down
        half3 bg = CM_FIRE_TEX(_LayerTex, s * _ScreenTile + f * _BasePtrb).rgb;
        o = half4(bg * vc.rgb * x2, a);
    }
    else
    {
        float2 g0 = CM_FireG(i.uv01.xy);
        float2 ndc = i.screenPos.xy / max(i.screenPos.w, 1e-6) * 2.0 - 1.0;
        float2 fuv = _LayerFlowUV.xy * (ndc * i.frameB.w + 1.0) * 0.5 + frac(t * _LayerFlowUV.zw);
        float2 f = CM_FIRE_TEX(_FlowTex, fuv).xy * 2.0 - 1.0;
        half4 L = CM_FIRE_TEX(_LayerTex, g0 * _LayerScroll.xy + frac(t * _LayerScroll.zw) + 0.3 * f);
        half4 c = CM_PtcTex(i) * vc;
        half a = L.a * c.a * soft;
        o = half4(L.rgb * c.rgb * x2 * CM_PtcCov(a), a);
    }
    if (_PtcDye4 > 0.5)
    {
        // dye channel 4 on the (premultiplied) gamma colour; the row offset weighted by the alpha so clear texels stay clear
        half3 g = IsGammaSpace() ? o.rgb : LinearToGammaSpace(max(o.rgb, 0));
        half3 d = half3(dot(_PtcDye4R.xyz, g), dot(_PtcDye4G.xyz, g), dot(_PtcDye4B.xyz, g))
                + half3(_PtcDye4R.w, _PtcDye4G.w, _PtcDye4B.w) * saturate(o.a) * max(g.r, max(g.g, g.b));
        // negatives only: the dye rows push past 1 (Sunfire Lava on red: 1.9, 0.72, -0.7) and GW2's HDR target keeps
        // that ratio (orange); saturate clipped it to yellow, which read as olive halos over the dark fur (2026-11-07)
        d = max(d, 0);
        o.rgb = IsGammaSpace() ? d : GammaToLinearSpace(d);
    }
    return CM_PtcFog(i, o);
}

// The add layer (second pass): see the header.
half4 fragAddLayer(v2fP i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    if (_UseAddLayer < 0.5) discard;
    half4 vcG = CM_PtcGamma(i.color);
    half2 add = CM_FIRE_TEX(_AddTex, CM_FireG(i.uv01.xy)).ra;
    float s = _AddStepMin;
    half w = CM_Smooth01(saturate((s * add.x + s * vcG.r - s) / max(1.0 - s, 1e-4)));
    half a = add.y * i.color.a * w * CM_SoftFade(i.screenPos) * _AddColor.a;
    clip(a - _Cutoff);
    half4 o = half4(_AddColor.rgb, a);
    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
    return o;
}

#endif // CASTLEMIST_GW2_PARTICLE_INCLUDED
