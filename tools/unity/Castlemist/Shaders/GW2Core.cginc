// castlemist: the passes of "Castlemist/GW2", the one shader for GW2 world materials (README.md).
//
// Every GW2 feature is a block switched by a material float (uniform branching), never by a
// keyword: one variant per Unity pass setup, no keyword budget (project choice 2026-10-22; a
// per-family bake can constant-fold them later). The including pass defines one of
// CM_PASS_FORWARDBASE, CM_PASS_FORWARDADD, CM_PASS_SHADOWCASTER or CM_PASS_META first, or
// CM_PASS_PARTICLE (Castlemist/GW2 Particle: GW2Particle.cginc builds on these blocks).
//
// UV sets. uv0..uv3 are GW2's TEXCOORD0-3 (uv1 from TEXCOORD4 with _UV1FromUV4: the export's
// copy, so a baked lightmap may own UV1), each animated by _UVAnim<n> = the MODL texTransform
// of that set: scroll xy (UV per second) and rotate z (radians per second, about the UV centre;
// units UNPROVEN). Every map names its set with a _<Map>UV float (0-3).
//
// Blocks (materials.json -> properties: CastlemistMaterials):
//   perturb    _PerturbTex.xy at _PerturbUV (x 2 - 1 with _PerturbSigned): offsets the base colour's
//              UV (x _BasePtrb, GW2 difptrb) and the mask's (x _MskPtrb)
//   colour     _MainTex x _Color at its UV + perturb x _BasePtrb (only its alpha with
//              _PerturbAlphaOnly, GW2 574526); or, with _UseParallax, the
//              parallax layer _ParallaxTex sampled at uv + offset(_OffsetTex).xy x _ParaPer -
//              viewTS.xy x _ParDist (GW2 fx-parallax-*)
//   interior   _UseInterior: lerp(_InteriorTex at its UV - viewTS x _ParDist + normalTS.xy x
//              _InteriorNormalShift, colour, w) (GW2 prop-interior 3036412, 1601802, 2314655), w
//              the mask channel _MaskChannel, stepped with _InteriorStep (smoothstep01(saturate(
//              _StepMin (w + _InteriorStepOffset - 1) / (1 - _StepMin))), GW2 stepmin / decfade);
//              _InteriorMode 1 mixes the other way, lerp(colour, layer, w x saturate(2 layer.a))
//              (GW2 prop-burn 3122105's decal); _InteriorMode 2 is the export's decal map (A =
//              coverage): lerp(colour, layer, layer.a x w) (prop-decal, subsurface-decal); _InteriorMode 3
//              is GW2 69887's own (prop-decal, ps 52 read 2026-10-23: map 506592's island rocks): w =
//              saturate(2 layer.a) x mask.R, colour lerp(colour, layer, w), specular mask lerp(
//              saturate(2 colour.a - 1), saturate(2 layer.a - 1), w) x mask.B
//   cutout     _UseCutout: discard where _CutoutTex channel _CutoutChannel x _CutoutScale < 0.5
//              (GW2 opacity); + emission smoothstep01(saturate((rgb x _CutoutScale + _BurnOffset
//              - 1) x -10)) x _BurnColor x 2 along the edge (GW2 burnoff / burncol)
//   mod        _UseDetailMod: albedo x 2 x _DetailMod ("detail-multiply2x"), its UV + perturb x
//              _ModPtrb x mask.R (GW2 modptrb, 574526)
//   normal     _UseNormalMap: _BumpMap (_BumpMapRawRGB: GW2's RGB normal read raw, 189632)
//   packed     _UsePacked: _PackedMap R metal, G smoothness, B reflection mask, A specular mask
//   emission   _UseEmission: _EmissionMap (its UV + perturb x _EmissionPtrb, GW2 gloptrb) x mask
//              channel x _EmissionColor x _EmissionStrength (GW2 glow x glofade x 2)
//   alpha      colour.a, x ramp(|N.V|) (_UseRamp), x mask(uv + perturb.xy x _MskPtrb).r (_UseMask),
//              then the GW2 step (_UseStep: smoothstep01(saturate(stepmin (a + stepcol.w - 1) /
//              (1 - stepmin))) x stepcol.x) or x _AlphaScale, x the soft depth fade (_SoftFade);
//              _AlphaTest discards below _Cutoff
//   lighting   lit (Unity's standard BRDF, VRC Light Volumes or light probes, reflection probes)
//              or _Unlit (the colour as it is, fogged: GW2's effect shaders)
//   rim        _UseRim: + main light x _RimColor x (1 - N.V)^_RimPower (GW2 rimcp: rgb, w); with
//              _RimShineFade colour and power x (1 - shine), shine = the packed smoothness, and
//              with _RimUseMask x (1 - the mask channel) (the prop-metalmask lit core 3576633:
//              x (1 - metalmask.G))
//   screen     _UseScreenLayer: colour = c + s - c s with _ScreenTex (GW2 80417's "add" layer)
//   ramp rgba  _RampRGBA: the ramp (at |N.V|) multiplies the whole colour, not only the alpha (80417)
//   normal     _PerturbNormal: the normal map's UV moves with the colour's perturb (3100353)
//   water      _UseWater (GW2 3121604, ps 24 read 2026-10-22; unlit): the "projection" cube along
//              refract(view, N, 0.8), two time-drifted samples blended (in GW2 space: + (0, f, -0.5 f));
//              lerp toward _WaterEdge x edge by smoothstep01(saturate((1 - N.V) x 0.769)), edge =
//              smoothstep01 of (N.V - falloff.x) / (falloff.y - falloff.x); + the "reflect" cube along
//              reflect x (0.2, 0.3, 1); + triplanar caustics (_MainTex at position x causscl + t x
//              scrspd.xy + flow x flowstr, flow = _FlowTex at position x flowscl + t x scrspd.zw)
//              x smoothstep01 of (N.V - falloff.z) / (falloff.w - falloff.z) x _WaveColor; position
//              in GW2 units (world / _UnityScale). The cubes are GW2's own (castlemist writes them
//              as .dds, faces as stored: GW2 +x, -x, +y north, -y, +z down, -z), looked up with the
//              GW2-space direction; without them (_UseWaterCubes 0) the reflection probe stands in
//   vcolour    _UseVertexColor: the colour x the mesh's vertex colour (GW2 709501, 2434562)
//   flow       _UseFlow (GW2 fx-flow, 2591650 / 2759298): the colour's UV + (_FlowTex at (uv0 +
//              (t x flow.w, 0)) x flow.x) x 2 - 1) x |vc.r|^flow.z x flow.y; alpha = smoothstep01
//              of (colour.a - vc.g) / (vc.b - vc.g) x vc.a; the colour x lerp(startcl, endcl,
//              smoothstep01 of (alpha - stepcol.x) / (stepcol.y - stepcol.x)) x 2 (_FlowPremul: x
//              colour.a too). vc = the vertex colour: GW2 stores the effect's parameters there
//   envcube    _UseEnvCube (GW2 fx-cubemap 221571; unlit): (cube.rgb / cube.a)^2 along -V - 0.03 x
//              perturb.rgb (_PerturbTex), in GW2 space (the cube is GW2's own .dds)
//   bumpshade  _UseBumpShade (GW2 fx-multiply-bump 157432, 3718974; a 2x multiply decal): o =
//              dot(L, N mapped) - dot(L, N) + 0.5 with L the main light, N mapped from _BumpMap's
//              RG read raw (x 2 - 1, z rebuilt; a linear texture), i.e. the bump shading
//              against a flat surface; _UseBumpShadeTex: rgb = 2 x that x _BumpShadeTex x
//              _BumpShadeOpacity + 0.5. Worked in gamma space, as GW2 (the 2x factor is
//              converted for a linear project)
//   fogneutral _UseFogNeutral: fog toward grey _FogNeutral (a multiply's no-change colour: 1 for
//              DstColor / Zero, 0.5 for 2x), not the scene's fog colour
//   fire       _UseFire (GW2 fx-fire; port_fire/SPEC.md; unlit, output premultiplied, One / InvSrcAlpha).
//              GW2 UV space (v down: g = (u, 1 - v)); P(g, p) = (g.x s, g.y s + frac(t p.x)),
//              s = |frac(t p.y) 2 - 1| (p.w - p.z) + p.z. edge = max(0, 1 - 1.5 (1 - nzView)^2).
//              _FireMode 0 (740364): flow = _FlowTex(P(uv1, flowuv)) + _FireFlowB(P(uv1, flowbuv)) (x 2 - 1);
//              two phases p0 = frac(t flowspd), p1 = frac(t flowspd - 0.5), w = |2 p0 - 1|; fire =
//              lerp of _FireDetail.g at P(uv1, fireduv) + flow firedfl p; shape = lerp of _MainTex.g at
//              uv0 + flow lerp(ramprmp, _RampTex.r) firesfl p; K = smoothstep01(saturate((fire + 0.05)
//              2.036)) shape edge opacity; rgb = lerp(colorl, colorh, fire) 3.24 K, a = 1.8 K.
//              _FireMode 1 (965703): flow = _FlowTex at P(uv1, flowuv) + at P(uv1, 0.4 flowuv); r =
//              _RampTex.g; k = lerp(rampflw.xy, r), step = lerp(rampstp.xy, rampstp.zw, r); shape =
//              _MainTex.g(uv0 + flow k); fire = _FireDetail.g(P(uv1, fireduv) + flow k detailf); col =
//              lerp(colorl, colorh, smoothstep01 of fire over stepcol.xy); K = smoothstep01 of fire over
//              step x col.a shape edge fadedif; rgb = col K, a = K premult.
//              _FireMode 2 / 3 (977200 / 1171331, particles): p = 4 _MaskTex(up) _MainTex(uk scale +
//              (0, uv1.x + t speed)) _MainTex(uk scaleb + (0, uv1.y + t speed)), up = uv0 + perturb
//              (_FlowTex at 2 (q + (0, 2 t speedp)) + at q + (0, t speedp), x 2 - 1 each), q = (uv0 + uv3)
//              scalep, uk = up (uv2.x + 0.5); col = saturate(1 - p) colorl + colorh p (3: lerp(colorl,
//              colorh, p.r) normalize(_FireDye)); rgb = p col vc.rgb 2 vc.a, a = p.a vc.a.
//              All x the soft depth fade; colour (not coverage) to linear with pow 2.2 in linear
//              projects; alpha saturated (GW2's UNORM target clamps it)
//   wave       _UseWave (castlemist's own, not a GW2 shader: GW2 runs cloth physics on these, castlemist
//              animates them in the vertex shader instead): a travelling flap across the wind (the
//              world axis cross(_WaveDir, up), the same for every vertex, so split vertices at seams
//              move together: along each vertex's own normal tore 3135444's ribbons apart,
//              2026-10-22) plus a sway along _WaveDir, x w^2 (w the wave weight: _WaveMask 0 = 1 - vertex
//              colour R, the export's distance from the GW2 cloth pins (white = still); 1 = UV0 v;
//              2 = 1 - UV0 v; 3 = everywhere), x _WaveAmplitude (Unity units) x a slow gust. Every
//              pass but Meta moves the same way, so shadows follow
//   vegetation _VegMode (GW2's vegetation VS, transcribed 2026-10-23; every pass but Meta): 1 grass
//              (77876, 189570): per plant phase frac(sum(origin) 0.01) 100 + 0.6 time, waves smoothtri
//              at (1, 1.36, 2.57); gust g = 0.9 + 0.1 w.x; horizontal offset = W^T (WindGust g + Wind)
//              x k, k = (g A)^2 + (g A)^4 (A = vertex colour alpha), + noise x 3 x w.yz x A x 60 (the
//              engine's noise texture is not in the export: CM_VegNoise x _VegNoiseAmount stands in).
//              2 tree (56795 family): the edge (normal.xy x VegPara.x x B) and branch (z x VegPara.y x
//              R) waves at VegPara.zw x (1.975, 0.793 | 0.375, 0.193), x f = 1 - (1 - min((Wind.w +
//              WindGust.w) 0.0005, 1))^2; the main bend W^T (WindGust g + Wind) x (A^2 + A^4)(1 + R/2),
//              g = 0.5 + 0.5 smoothtri(0.25 time); the length about the origin kept. _VegPara is the
//              material's grvegp. _VegWind / _VegWindGust (world, Unity axes, GW2 units; w = speed)
//              come from the map's wind bytes by castlemist's mapping (UNPROVEN: the client's is not
//              traced). A foliage patch names each plant's origin and scale in UV7
//   premult    _PremultipliedBase: the base colour is already x its alpha (the export's
//              fx-soft-additive); an unlit effect then scales it by the alpha shaping only
//   twirl      _UseTwirl (GW2 55051, ps 12 read 2026-10-23; unlit, SrcAlpha / InvSrcAlpha, no fog):
//              a = texmult x _TwirlRamp(its UV).rgb - _MainTex(its UV).rgb, worked in gamma; discard
//              a.r < _Cutoff (GW2 AlphaRef; its runtime value is not in the export); rgb = collow x
//              saturate(1 - a) + a x colhi, alpha a.r. texmult is animated by the model's clip
//              (matConstAnim): 0 at rest, map 506592's vortex is invisible until its "on" clip runs.
//              _TwirlRemap (GW2 45571 "ColorRemap", ps 12 read 2026-10-25; additive): the same a and
//              colour, no discard, rgb = colour x a.r, alpha a.r; collow / colhi animated by the clip
//   flowedge   _UseFlowEdge (GW2 1601525, ps 35 / vs 1 read 2026-11-05: the Tome of Justice's book;
//              unlit, alpha-blended, alpha-tested). In GW2 units and gamma, as the game:
//              q = (V(model origin).xy - V(pos).xy) x wscoord.xy + lclflw.xy (V: view space);
//              f = flow(q + frac(t lclflw.zw)).xy; f += flwamt.x (q - f);
//              p = projtile(q + frac(t wscoord.zw) + f); c = diffuse(uv0);
//              fade = smoothstep01((sceneDepth - depth) / dpthfd.x);
//              m = smoothstep01((c.a - smclrop.z) / (smclrop.w - smclrop.z));
//              a = fade m opacity.x; discard p.a a < AlphaRef;
//              n.xy = normalmap(uv0).rg x 2 - 1 (the RG8S sample, then the shader's own x 2 - 1),
//              n.z = sqrt(max(1 - n.xy.n.xy, 0)); e = smoothstep01((|n.Vt| - smclrop.x) /
//              (smclrop.y - smclrop.x)), Vt the tangent-space direction to the camera;
//              out = p x (c.rgb + e edgclr.rgb, a)
//   voldecal   mode 3 (53350, ps read 2026-11-05; SrcAlpha / InvSrcAlpha): c = rune(uv) volcolo; a = c.a inside;
//              discard a < AlphaRef; out = (2 c.rgb, a), fogged. 48841 is mode 2 (48765's 2x multiply)
//   litsheen   _UseLitSheen (GW2 56081, ps / vs read 2026-11-05; SrcAlpha / InvSrcAlpha): d = sat(N.H) (H to the
//              main light); A = sat(|d + specadd|^spechig sun) specmul + sat(|d + specscn|^spechin sun) specmut;
//              R = ramp(|N.V|); T = base(uv0); rgb = A + T.rgb; a = (specmod sat(A.r) + sat(T.a R.r + T.r))
//              diffade.x, discard < AlphaRef; e = probe(reflect(-V, N)) (gamma; GW2: its env cube + envcp);
//              rgb = sat(rgb + R.a e + sat((e - 0.85) 3)), fogged
//   projflow   _UseProjFlow (GW2 1764470, ps / vs read 2026-11-05; SrcAlpha / InvSrcAlpha; Firebrand 1764474). Its maps
//              share other blocks' slots (the shader is at Unity's 64-texture limit): cube _EnvCube, normalmap
//              _PerturbTex, projtile _SfTile, flow _SfFlow.
//              s = n(uv0 0.5 + frac(t (0.05, -0.01))) + n(uv0 (-0.4, 0.6) + frac(0.05 t)) (normalmap, xy x 2 - 1,
//              z rebuilt; GW2 v); Vg = V in GW2 axes; e = cube(20 s - 2 (20 s . Vg) Vg); k = (e.x / e.w)^2;
//              p = (view(origin) - view(pixel)).xy macro.xy + 0.5 (GW2 units); f = flow(p + frac(0.15 t)).rg;
//              P = tile(p + frac(t macro.zw) + lerp(f, p, 0.3)).a; T = base(uv0);
//              rim = smooth01(sat((1 - normalize(s + z).Vt) / 2)) (Vt: V in the tangent frame, GW2 v);
//              C = k (0.6, 0.722, 1, 1) + rim (0.6, 0.7, 1.25, 1); m = (smooth01(sat(1.25 P)) + 0.722 k) T.a x
//              the soft fade over 12 x opacity.x; discard m C.a < AlphaRef; out = (C.rgb (0.5 + 0.5 T.rgb), m C.a)
//   voldecal   mode 4 (1764438, ps read 2026-11-05; SrcAlpha / One; Stalwart Stand's rune 1764441): q = uvd - 0.5;
//              s0 = the four turned samples of _MainTex (rot, as mode 1); L = _SwB (diffuseb): v = s0 L(uvd).a +
//              L(q uvscale.x + 0.5).r uvscale.y + L(q uvscale.z + 0.5).g uvscale.w; a = L(uvd).b v, discard below
//              AlphaRef; rgb = admult.x color.rgb (no box test: the uv is clamped)
//   shielddome _UseShieldDome (GW2 1633567, ps read 2026-11-05; SrcAlpha / One; Valiant Bulwark's dome 1764345), in GW2
//              UVs: n = normal(g nscrtil.zw + frac(t nscrtil.xy)) (z rebuilt); n' = lerp(n, z, 0.2); g' = g + 0.05 n.xy;
//              d = smooth01(sat(depth gap / depth.x)); s1 = smooth01 of d over deptfal.z..w, s2 over deptfal.x..y;
//              f = |n'.Vt|; g1 = smooth01 of f over dotfal.x..y, g2 over dotfal.z..w; a = mask(uv).r g2 s2 (g1 + s1);
//              discard tint.w a < AlphaRef; rgb = (B(uvtile g' + frac(t fscrll.xy)) B(uvtile g' + frac(t fscrll.zw))
//              + (g1 + s1) edgeclr.rgb) tint.rgb; out = (rgb, a tint.w). The clips animate tint (w 0 at rest)
//   blendscrl  _UseBlendScroll (GW2 1761021, ps read 2026-11-05; One / InvSrcColor; Igniting Burst's torus 1764407):
//              c = scroll.x (the clips animate it: the layers' clock); in GW2 UVs m = M(g blnduva.xy + c blnduva.zw)
//              x M(g blnduvb.xy + c blnduvb.zw) (M: base, x and w); A = S(g uva.xy + c uva.zw) + S(g uvb.xy + c uvb.zw)
//              (S: _SlScroll); C = lerp(A colora, colorb, m.x); a = m.w smooth01(sat((|N.V| - falloff.x) /
//              (falloff.y - falloff.x))) x the soft fade (17) x C.a; out = (a C.rgb, a)
//   stepmask   _UseStepMask (GW2 43744, ps read 2026-11-05; SrcAlpha / InvSrcAlpha): T = base(uv0); m = mask(_MaskTex at _MaskUV).R
//              x T.a; a = smooth01(sat(stepmin.x (m + stepcol.w - 1) / (1 - stepmin.x))) x stepcol.x; discard
//              a < AlphaRef; out = (T.rgb, a), fogged. The clips animate stepmin (a dissolve)
//   rimglow    19939 (ps read 2026-11-05, a "ghost" outline) is 57320 with ModelColor = ghotint and the soft
//              fade over depfade.x (_RimDepth) instead of 17
//   fresnel    mode 2 (1764413, ps read 2026-11-05; One / InvSrcColor): f = |N.V|; T = base(uv0 uvscr.xy +
//              frac(t uvscr.zw)) (GW2 v); M = mask(uv0); a = ramp(f, f).r T.a M.r diffade.x x the soft
//              fade over depdist (17); out = (a T.rgb M.rgb, a)
//   sfire      _UseScreenFire (GW2 1764334, ps / vs read 2026-11-05: Blazing Edge; SrcAlpha / One). N from the
//              normal map (Unity's tangent frame), V to the camera, f = V.N; c = ramp(f, f) x base(uv0) x fadeadd.x;
//              s = the pixel's screen uv (GW2: v down), r = (s x 2 - 1) dist + 1 (dist: camera distance, GW2 units);
//              d = flow(r 0.002 + frac(t (-0.02, 0.02))).rg x 2 - 1; O = opacitytile(r 0.003 + frac(t (-0.14, 0.14))
//              + (r 0.002 - d) 0.7 + d); discard O.a c.a < AlphaRef; out = (c.rgb O.rgb fade, c.a O.a), fade the
//              soft depth fade over depthfa.x
//   scroll     _UseScrollLayer (GW2 1728691 / 1728692, ps read 2026-11-05: Jurisdiction). m = base(uv0 uvc.xy
//              + frac(t uvc.zw)) (R the colour mix, A the alpha); L = scroll(uv0 uva.xy + frac(t uva.zw)) +
//              scroll(uv0 uvb.xy + frac(t uvb.zw)); c = lerp(L colora, colorb, m.r); a = c.a m.a fresnel(|N.V|).r
//              x the depth fade over depth.x. Mode 0 (One / InvSrcColor): (c.rgb a, a). Mode 1 (SrcAlpha /
//              InvSrcAlpha): (c.rgb, a), discard a < AlphaRef
//   swirlmesh  _UseSwirlMesh (GW2 3199404, ps read 2026-11-05): the particle swirl (family 12) on a mesh, its
//              angles turning: frac(t rota) 2 pi, frac(t rotb) 2 pi; the sum x color x mult.x, premultiplied
//   fresnel    _UseFresnel (ps read 2026-11-05; unlit), r = ramp(|N.V|) (geometric normal):
//              mode 0 (53745, One / InvSrcColor): p = perturb(uvP).br x 2 - 1; T = base(uvB + p perturb.x
//              v), v = the base UV's GW2 1 - v; a = r.r T.a diffade.x; out = (a T.rgb, a), premultiplied.
//              Mode 1 (1601741, One / One): p = perturb(uvP).rg x 2 - 1; T = base(uvB + p difptrb.x);
//              M = mask(uvM + p masptrb.y).rgb; rgb = r.rgb T.a M diffade.x T.rgb x the soft depth fade over
//              depdist (GW2 units); alpha 0
//   tunnel     _UseTunnel (GW2 2476898, ps read 2026-11-05: the symbols' swirling ground pattern). In GW2
//              units and gamma: P = the scene point behind the pixel (camera depth texture; else the surface),
//              relative to the model's origin; c = (scaleuv.x P.x, -scaleuv.y P.y) x 2 (GW2's horizontal plane:
//              Unity x, z); u = atan2 / pi / 2 + t nscroll / 2, v = (1 / |c| + ntunnel t) x 3; T = pattern(u, v).rgb;
//              thr = lerp(xstplow, ystplow, (cos(t pulspee) + 1) / 2); s = smooth01(sat((T - thr) / (stepmax - thr)));
//              nf = smooth01(sat((dist - 100 neardis) / (100 fardist - 100 neardis))), dist = camera distance;
//              f = smooth01(sat((sceneDepth - depth) / (depdist (1 + thickne nf)))); w = max(1 - f^8, 0)
//              smooth01(sat(f / edgehar)); col = w s diffade, discarded where a channel is ~0; rgb = col x
//              ramp(s.r, uv0.y) glowint, alpha col.r. GW2's stencil test is not ported
//   voldecal   modes (2026-11-05): 1 (1764285, SrcAlpha / One): the same box projection; at q.xy + 0.5 the turning
//              swirl (swirlmesh: _SwRot / _SwRotB on _MainTex / _SwB), alpha = the sum, discard below AlphaRef,
//              rgb = admult.x color.rgb. 2 (48765, 2x multiply, DstColor / SrcColor): c = rune(uv).rgb volcolo.rgb;
//              k = inside volcolo.w; rgb = 0.5 + k (2c - 0.5) ... as GW2: o = 0.5 + k (2c - 0.5, -0.5), lerped to
//              0.5 by the fog
//   rimglow    _UseRimGlow (GW2 57320, ps read 2026-11-05; One / InvSrcColor): rim = max(1 - |N.V|^0.6, 0); T = base(uv0);
//              rgb = rim ModelColor.rgb + 2 T.rgb ModelColor.a; a = sat(2 T.a) x the soft fade (17) x sat(1 - 0.3
//              Time.z Time.w) (CM_GW2Time) x smooth01(sat((|v1.z| - 1) / 23)) (v1.z
//              the map height: 1 off sea level, not ported); out = (rgb a, a)
//   voldecal   _UseVolDecal (GW2 53435, ps read 2026-11-05: the symbols' ground runes; One / InvSrcAlpha).
//              The scene point behind the pixel (camera depth texture; else the box surface itself) in the
//              box's object space, q = p / volcove.x / 2 (the box spans -1..1); inside = |q| < 0.5 on every
//              axis; uv = q.xy + 0.5 (GW2 v down). c = rune(uv) (gamma), m = tex(uv).rga; pulse = sat(1 - 0.6
//              ((Time.z + 1) / 2)((Time.w + 1) / 2)) (CM_GW2Time); rgb = 2 c.rgb
//              volcolo.rgb pulse inside, a = c.a inside; s = smooth01(sat((stepmin.x (m volcolo.w + stepcol.w)
//              - 0.9) x 10)) stepcol.x; out = (s.rgb x rgb, s.r a). GW2's stencil test is not ported
//   isect      _UseIsect (GW2 53672 / 2476899 / 2476900, ps read 2026-11-05: the Guardian symbols' rings
//              and glows; unlit). In GW2 units and gamma: p = perturb(uv1).rg x 2 - 1;
//              f = smooth01(sat((sceneDepth - depth) / (depdist.x + depptrb.x p.x p.y)));
//              edge = max(1 - f^8, 0); T = diffuse(uv0 + p difptrb.x); a = T.a edge smooth01(f) diffade.x.
//              Mode 0 (53672, SrcAlpha / One): rgb = 2 T.rgb modxcol.rgb, discard a < AlphaRef.
//              Mode 1 (2476899, One / InvSrcAlpha): x = smooth01(sat((T.r - stepmin) / (stepmax - stepmin)));
//              rgb = ramp(x, uv0.y).rgb glowint.x a, premultiplied. Mode 2 (2476900, SrcAlpha / One): rgb =
//              ramp(x, uv0.y).rgb, discard a < AlphaRef. GW2's stencil test (t14: skip pixels on characters)
//              is not ported. Without a camera depth texture f = 1 (no intersection glow)
//   tar        _UseTar (GW2 435467, ps 79 read 2026-10-23; lit): n = whiteout(_BumpMap, _TarAddNormal),
//              lerped toward _TarRampNormal by mask = _TarMask.g (UV4); the diffuse at UV0 + n.xy x mask
//              x difptrb, x mod x 2 (the detail mod block's map); specular colour lerp(speccp.rgb x
//              saturate(2 diffuse.a - 1), 0.3, mask) x 2, power speccp.w; + unlit _TarRamp(N.V, mask +
//              voffset).rgb x mask x albedo x 2. GW2 lights it from its light buffer: Unity's lighting
//              stands in
//   void       _UseVoid (GW2 2577357, ps 26 read 2026-11-03: the Void Corrupted Axe 3375857; emissive,
//              added to the lit colour): in GW2 UV space (v down), V the tangent-space view vector,
//              N the normal map, uvN = uv + N.xy x nrmlstr, fresnel = frsbias + (1 - frsbias)
//              (1 - saturate(V.N))^frspowr. A layer L(scale, pspd, dist, pstr, scru, scrv, flow) samples
//              at uv scale + t (scru, scrv) - V.xy dist + (flow(uvN scale + (0, t pspd) - V.xy dist)
//              x 2 - 1) pstr. bottom = lerp(voidrainbow, noise.g x 0.172549, 0.888325) x botmult at
//              L(bot.., flowb); colour = max(bottom, voidtendrils x midmult at L(mid.., flow));
//              k = 2 noise.g topmult at L(top.., flow); colour x k x 0.470588, + that x fresnel x k
//              x frsmult. GW2's glow (glofade) is the emission block; its fog lerp is Unity's fog.
//              Worked in gamma, as GW2: converted to linear in a linear project
//   holo       _UseHolo (GW2 1709900, ps 18 read 2026-11-03: Holographic Dragon Helm / Gloves; unlit,
//              premultiplied, One / OneMinusSrcAlpha). In GW2 space (inches, z down; _HoloD.z converts),
//              triplanar weights w = max((|n| - 0.2) x 7, 0) normalised, s = slscale x 0.001:
//              cloud = triplanar cloud.r at object position x s + (0.6 t, 0), c = cloud^cldpowr,
//              cv = c < 0.5 ? 2 c cldpowr : 1 - 2 (1 - c)(1 - cldpowr); scan = triplanar scanlines.rgb
//              at world position x s + (0, t slscrll). f = 1 - saturate(N.V) (vertex normal),
//              k = 1 - (0.2 + 0.8 f^4); colour = (scan k (0.027897 + 0.972103 f^0.892704) + cv) x dye x 4,
//              dye = normalize(dye colour). Screen offset d = (model origin - pixel) in view space:
//              flow = flow(d flwscal + (0, t flowspd)).xy x 2 - 1, detail = mask.r(d dtlscal +
//              (0, t dtlspd) + 0.1 flow) x dtlopct, hex = maskb.r(uv0 + 0.1 flow) x hexopct,
//              pattern = lerp(detail, hex, hex) x ramp(|N.V|).r x c x diffade; rim = clamp((1 - (1 -
//              saturate(V.Nmapped))^outfrpw) f^infrpwr frnlstr, 0, 0.9); a = lerp(pattern, rim, rim);
//              out = lerp((dye^2 k 0.55, 0), (colour, a), a) x (dye, 1) x addopct, rgb x alpha. Gamma
//   dye        _UseDye, GW2's shader dyes (AMAT 3023820 ps 11, 3023822 ps 68, the mounts): _DyeMask
//              (its UV set _DyeMaskUV) RGBA weigh channels 1-4, each three affine rows _Dye<n>R/G/B on the
//              gamma colour (hsmnt*); d = sum(k_i rows_i . (c, 1)) / sum k, c = lerp(d, c, 1 - min(sum, 1))
//   dissolve   _UseDissolve (castlemist's own, not GW2's): clip where _DissolveTex.r (its UV, tiling
//              and offset) < _DissolveAmount x 1.01, in every pass (shadows too); the edge glows
//              _DissolveEdgeColor x (1 - (noise - amount) / _DissolveEdge)^2, added to the emission
// Shading formulas of the GW2 shaders these blocks come from are in the README's port table.
// The block switches are plain ifs on uniforms: the compiler branches or flattens them (no
// UNITY_BRANCH: fxc rejects gradient samples under forced branches it cannot prove uniform).

#ifndef CASTLEMIST_GW2_CORE_INCLUDED
#define CASTLEMIST_GW2_CORE_INCLUDED

#include "UnityCG.cginc"
#include "UnityStandardUtils.cginc"
#if defined(CM_PASS_FORWARDBASE) || defined(CM_PASS_FORWARDADD)
    #include "AutoLight.cginc"
    #include "UnityPBSLighting.cginc"
#endif
#if defined(CM_PASS_FORWARDBASE)
    #include "CastlemistLightVolumes.cginc"
#endif
#if defined(CM_PASS_META)
    #include "UnityMetaPass.cginc"
#endif

// blend factors (the gamma-space additive compensation reads them): GW2.shader / GW2 Particle.shader properties
float _SrcBlend, _DstBlend, _GammaComp, _BlendOp;

UNITY_DECLARE_TEX2D(_MainTex);     float4 _MainTex_ST;     float _MainTexUV;
half4 _Color;
half _AlphaTest, _Cutoff;
half _NoShadowCast;   // 2026-11-11: 1 = the shadow pass draws nothing (terrain grass: Unity's detail renderer ignores a disabled ShadowCaster pass)
half _AlphaPremultiply, _GammaBlend, _GammaBoost;

half _UseDetailMod;
UNITY_DECLARE_TEX2D_NOSAMPLER(_DetailMod);   float4 _DetailMod_ST;   float _DetailModUV;
half _DetailModStrength;

half _UseNormalMap, _BumpMapRawRGB, _IgnoreBaseAlpha;
UNITY_DECLARE_TEX2D_NOSAMPLER(_BumpMap);     float _BumpMapUV;       half _BumpScale;   float4 _BumpMapOffset;

half _UsePacked;
UNITY_DECLARE_TEX2D_NOSAMPLER(_PackedMap);   float _PackedMapUV;
half _Metallic, _Glossiness;
half4 _ReflectionTint, _SpecularTint;
half _ReflectionStrength, _SpecularStrength;

half _UseEmission;
UNITY_DECLARE_TEX2D_NOSAMPLER(_EmissionMap); float _EmissionMapUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_EmissionMask); float _EmissionMaskUV; float _EmissionMaskChannel;
half4 _EmissionColor;
half _EmissionStrength;
float _EmissionPtrb;

half _UseParallax;
UNITY_DECLARE_TEX2D_NOSAMPLER(_ParallaxTex); float4 _ParallaxTex_ST; float _ParallaxUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_OffsetTex);   float _OffsetUV;
float _ParaPer, _ParDist;
half _UseMask;
UNITY_DECLARE_TEX2D_NOSAMPLER(_MaskTex);     float _MaskUV;     float _MaskChannel;
half _UseMaskConstant;   // the mask is a GW2 placeholder layer: one colour, _MaskConstant
half4 _MaskConstant;
UNITY_DECLARE_TEX2D_NOSAMPLER(_PerturbTex);  float _PerturbUV;  float4 _PerturbScroll;
float _MskPtrb, _BasePtrb, _ModPtrb;
half _PerturbSigned, _PerturbAlphaOnly, _PerturbNormalMap;
half _UseInterior, _InteriorStep, _InteriorMode;
UNITY_DECLARE_TEX2D_NOSAMPLER(_InteriorTex); float _InteriorUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_InteriorAddTex); float _InteriorAddUV, _InteriorAddShift, _InteriorAddRefl;   // _InteriorMode 6 (GW2 74575)
float _InteriorNormalShift, _InteriorStepOffset;
half _UseCutout;
half _UseDissolve;
UNITY_DECLARE_TEX2D_NOSAMPLER(_DissolveTex); float4 _DissolveTex_ST; float _DissolveUV;
half _DissolveAmount, _DissolveEdge;
half4 _DissolveEdgeColor;
UNITY_DECLARE_TEX2D_NOSAMPLER(_CutoutTex); float _CutoutUV; float _CutoutChannel;
float _CutoutScale, _BurnOffset;
half4 _BurnColor;
half _UseRim, _RimShineFade, _RimUseMask, _PremultipliedBase;
half _UseScreenLayer, _ScreenLayerMode, _RampRGBA, _PerturbNormal;
half _UseWater, _UseWaterCubes;
half _UseVertexColor, _UseFlow, _FlowPremul;
half _UseWave;
float _WaveMask, _WaveAmplitude, _WaveSpeed, _WaveFrequency, _WaveSway;
float4 _WaveDir;
half _UseEnvCube, _UseBumpShade, _UseBumpShadeTex, _BumpShadeOpacity, _UseFogNeutral, _FogNeutral;
UNITY_DECLARE_TEXCUBE_NOSAMPLER(_EnvCube);
UNITY_DECLARE_TEX2D_NOSAMPLER(_BumpShadeTex); float _BumpShadeUV;
float4 _Flow, _FlowStep;
half4 _FlowStart, _FlowEnd;
// The flow block's UV offset for CM_Colour, set by CM_Surface (0 in the other passes).
static float2 cm_FlowOffset = 0;
half _UseFire;
float _FireMode;
half _FireNoEdge;                     // 1: no silhouette fade (2037995's vertex shader has no normal)                      // 0 = 740364, 1 = 965703, 2 = 977200, 3 = 1171331
float4 _FireUV0, _FireUV1, _FireUV2;  // GW2 fireduv, flowuv, flowbuv: (v scroll /s, scale osc /s, scale min, scale max)
float4 _FireParams, _FireParams2, _FireParams3;  // per mode, see CastlemistMaterials.Fire
float4 _FireColorL, _FireColorH;      // GW2 colorl / colorh, raw (gamma) values
float4 _FireDye;                      // 1171331: the dye palette colour at dyedot (runtime; white by default)
UNITY_DECLARE_TEX2D_NOSAMPLER(_FireDetail);
UNITY_DECLARE_TEX2D_NOSAMPLER(_FireFlowB);
UNITY_DECLARE_TEX2D_NOSAMPLER(_FlowTex);
UNITY_DECLARE_TEXCUBE_NOSAMPLER(_ProjCube);
UNITY_DECLARE_TEXCUBE_NOSAMPLER(_ReflCube);
half4 _WaterEdge, _WaveColor;
float4 _WaterFalloff, _ScrollSpeed;
float _CausScale, _FlowScale, _FlowStrength, _UnityScale;
UNITY_DECLARE_TEX2D_NOSAMPLER(_ScreenTex); float _ScreenUV;
half4 _RimColor;
float _RimPower;
half _UseRamp;
UNITY_DECLARE_TEX2D_NOSAMPLER(_RampTex);
half _UseStep;
float _StepMin;
float4 _StepCol;
float _AlphaScale;
half _SoftFade;
float _DepDist;
float _DepPow;   // 841306: the soft fade ^ deppow (census step-mask source 5)
float _SmLift;   // castlemist: lifts 841306's vertex-alpha step (see source 5)
float _LeyLine, _LeyBody, _LeyFringe, _LeyCycle;   // castlemist: the ley-line look (source 5 with _SmLift)
float4 _SmDif, _SmDep;   // 841306 / 3707542 (step-mask source 5): the diffuse uv transform, the depth perturb's
UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);

// D3D11 allows 16 samplers per pixel shader and Unity takes several (shadows, lightmaps, probes,
// depth, Light Volumes): every GW2 map is a texture without a sampler, read with one of two
// inline sampler states (Unity builds them from their names): trilinear repeat for the maps,
// linear clamp for the ramp. Independent of what any texture slot holds.
SamplerState sampler_trilinear_repeat;
SamplerState sampler_linear_clamp;
#define CM_TEX(tex, uv) UNITY_SAMPLE_TEX2D_SAMPLER(tex, _trilinear_repeat, uv)
#define CM_TEX_CLAMP(tex, uv) UNITY_SAMPLE_TEX2D_SAMPLER(tex, _linear_clamp, uv)

float4 _UVAnim0, _UVAnim1, _UVAnim2, _UVAnim3;
float _UV1FromUV4;
// Mesh particles (skill FX, SkillMeshParticles.cs, 2026-11-07): an effect mesh drawn by a one-particle ParticleSystem
// (render mode Mesh, local space) on its bone. Unity hands the vertices over in world space (unity_ObjectToWorld is
// identity), the normal and the tangent through the inverse transpose and normalised, the vertex colour x the
// particle's (white). The custom streams put the mesh's UV0-3 in TEXCOORD0-3.xy (fillers in .zw) and the particle's
// centre (the object origin) in TEXCOORD5.xyz; GW2's UV1 is baked into UV1 (TEXCOORD4 is a filler).
// Object space: _MeshParticleObj 1 / 2 bake the object position / normal into UV2.xy + UV3.x; 3 (a volume decal,
// whose box reads neither UVs nor normals) bakes the position there, the normal as object +Z and the tangent as
// object +X, so the world normal and tangent are rows of the inverse matrix and the position gives their scale.
half _MeshParticle, _MeshParticleObj;

half _Unlit;
half _AdditiveFog;

half _UseTwirl;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TwirlRamp);   float _TwirlRampUV;
float _TwirlTexMult, _TwirlRemap;
half4 _TwirlColLow, _TwirlColHi;

half _UseFlowEdge;
// its maps share other blocks' slots (64 textures at most, engine ones included; check_shader_textures.py):
// normalmap _SfFlow, projtile _SfTile, flow _SlScroll
float4 _FeLclflw, _FeWscoord, _FeFlwamt, _FeSmclrop, _FeEdgclr, _FeDpthfd, _FeOpacity;

half _UseLitSheen, _UseProjFlow;
float4 _LsLobeA, _LsLobeB, _LsDiffade, _PfMacro, _PfOpacity;
float _LsSpecmod;

half _UseShieldDome;
float4 _SdTint, _SdUvtile, _SdNscr, _SdFscr, _SdDotfal, _SdDepth, _SdDeptfal, _SdEdge;

half _UseBlendScroll;
float4 _BsBlnA, _BsBlnB, _BsScroll, _BsFalloff;

half _UseStepMask, _StepMaskSrc, _StepMaskOut;   // census batch 06
float _RimDepth, _RimOpacity;
float _RimStrobeOn; float4 _RimStrobe;   // 543769 (ps 58 read 2026-11-06)
half _UseFlowStep, _FsMode; float4 _FsA, _FsB, _FsC, _FsStep, _FsD, _FsE, _FsCol0, _FsCol1, _FsCol2, _FsCol3;   // 2418820 / 2433047
half _UseRipple; float4 _RpFlow, _RpA, _RpStep, _RpSclN, _RpSclF, _RpScl, _RpStart, _RpEnd;   // 3670906
half _UseModxCut; float4 _MxCol, _MxDif;   // 451041
float4 _PxScroll, _PxPar, _PxAdd;   // 1195170 (voldecal mode 6)
float _FrModUV;   // 574526 (fresnel mode 3): _DetailMod at uv2
float4 _FrUvscr;

half _UseScreenFire;
UNITY_DECLARE_TEX2D_NOSAMPLER(_SfRamp);
UNITY_DECLARE_TEX2D_NOSAMPLER(_SfFlow);
UNITY_DECLARE_TEX2D_NOSAMPLER(_SfTile);
float4 _SfFadeadd;
float _SfDepth;

half _UseScrollLayer, _SlMode;
UNITY_DECLARE_TEX2D_NOSAMPLER(_SlScroll);
// its fresnel map shares _SfRamp (the screen fire block is exclusive with this one)
float4 _SlUvA, _SlUvB, _SlUvC, _SlColorA, _SlColorB, _SlDepth;
half _UseSwirlMesh;
UNITY_DECLARE_TEX2D_NOSAMPLER(_SwB);
float4 _SwRot, _SwRotB, _SwColor, _SwMult;

half _UseFresnel, _FrMode;
UNITY_DECLARE_TEX2D_NOSAMPLER(_FrRamp);
UNITY_DECLARE_TEX2D_NOSAMPLER(_FrPerturb);
UNITY_DECLARE_TEX2D_NOSAMPLER(_FrMask);
float _FrBaseUV, _FrPerturbUV, _FrMaskUV, _FrDepdist;
float4 _FrPerturbAmt, _FrDiffade;
float4 _FrOpts, _FrTint;   // census batches 03 / 04 (2026-11-07): x soft, y v-scaled perturb, z straight + clip, w mode-1 alpha; the colour tint

half _UseTunnel;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TnRamp);
float4 _TnScale, _TnStep, _TnFade, _TnEdge, _TnDiffade;

half _UseVolDecal, _VdMode, _UseRimGlow;
float4 _VdAdmult, _RimModelColor, _VdUvscale;
UNITY_DECLARE_TEX2D_NOSAMPLER(_VdTex);
float4 _VdVolcolo, _VdVolcove, _VdStepcol, _VdStepmin;
half _UseCensusFx, _CxMode, _CxLoadIn;   // census 2026-11-07: the census mesh effects (CastlemistCensus.cs)
float _VdSub;   // census 2026-11-07: a mode's sub-variant (batch_NN.md)
float4 _CxA, _CxB, _CxC, _CxD, _CxE, _CxF, _CxG, _CxH;   // census 2026-11-07: the new modes' / blocks' constants (per mode)

half _UseIsect, _IsectMode, _IsMaskMode;   // _IsMaskMode: census batch 03 (57535 1, 57918 2)
// its perturb map shares _SfFlow
UNITY_DECLARE_TEX2D_NOSAMPLER(_IsRamp);
float4 _IsDepth, _IsDifptrb, _IsStep, _IsGlowint, _IsModxcol, _IsDiffade;

half _UseTar;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TarAddNormal);   float _TarAddNormalUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TarRampNormal);  float _TarRampNormalUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TarMask);        float _TarMaskUV;
UNITY_DECLARE_TEX2D_NOSAMPLER(_TarRamp);
float _TarDifPtrb, _TarVOffset;
float4 _TarSpec;
float4 _UVAnim4;

half _UseVoid;
UNITY_DECLARE_TEX2D_NOSAMPLER(_VoidFlow);
UNITY_DECLARE_TEX2D_NOSAMPLER(_VoidFlowB);
UNITY_DECLARE_TEX2D_NOSAMPLER(_VoidNoise);
UNITY_DECLARE_TEX2D_NOSAMPLER(_VoidTendrils);
UNITY_DECLARE_TEX2D_NOSAMPLER(_VoidRainbow);
float4 _VoidBot, _VoidBotScroll, _VoidMid, _VoidMidScroll, _VoidTop, _VoidTopScroll, _VoidFresnel;
half _UseDye;
UNITY_DECLARE_TEX2D_NOSAMPLER(_DyeMask);
half _DyeMaskUV;
float4 _Dye1R, _Dye1G, _Dye1B, _Dye2R, _Dye2G, _Dye2B, _Dye3R, _Dye3G, _Dye3B, _Dye4R, _Dye4G, _Dye4B;
half _UseHolo;
half4 _HoloColor;
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloCloud);
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloScan);
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloDetail);
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloHex);
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloRamp);
UNITY_DECLARE_TEX2D_NOSAMPLER(_HoloFlow);
float4 _HoloA, _HoloB, _HoloC, _HoloD;

// _InteriorMode 3's specular mask (CM_Colour sets it, CM_Surface uses it); -1 when not set.
static half cm_DecalSpec = -1;
static half cm_DecalReflW = -1;   // _InteriorMode 6: the decal's coverage, for its share of the reflection
half _LightVolumes, _LightVolumesBias, _PointLightVolumesShading, _LightVolumeSpecular, _AmbientFloor;

struct appdata
{
    float4 vertex : POSITION;
    float3 normal : NORMAL;
    float4 tangent : TANGENT;
    float2 uv0 : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float2 uv2 : TEXCOORD2;
    float2 uv3 : TEXCOORD3;
    float2 uv4 : TEXCOORD4;
    float4 ptcCenter : TEXCOORD5;   // a mesh particle's centre (_MeshParticle), world space
    float4 uv7 : TEXCOORD7;   // a foliage patch's plant origin (xyz, object space) and scale (w > 0); else 0
    float4 uv6 : TEXCOORD6;   // castlemist's merged outfit: x = the piece's number (1..8), 0 = not a piece.
                              // A foliage patch: x = -4096, y = 1 + red, z = green, w = blue of its plant's colour; else none
    half4 color : COLOR;
    UNITY_VERTEX_INPUT_INSTANCE_ID
};

// A plant's own colour (its zone layer's hslRanges; GW2's ModelColor): the base texture x 2 x the colour. The plants
// placed as objects have it in _Color (PropColors), those of a patch in the mesh.
static half3 cm_PlantTint = half3(1, 1, 1);
// The mark in x: a mesh without a UV6 does not read zero here, Unity feeds it another of its UV sets (map 1957526's
// girders and floors came out blue: 2026-12-23).
half3 CM_PlantTint(float4 uv6)
{
    if (uv6.x > -4000.0) return half3(1, 1, 1);
    float3 c = 2.0 * saturate(float3(uv6.y - 1.0, uv6.zw));
    #if defined(UNITY_COLORSPACE_GAMMA)
        return c;
    #else
        return pow(c, 2.2);
    #endif
}

// The merged outfit's piece toggles (GW2Outfits): a hidden piece's vertices go to NaN, so its triangles
// are dropped (one mesh, one draw, the pieces still switch on and off; animated as material._OutfitHide<n>).
float _OutfitHide1, _OutfitHide2, _OutfitHide3, _OutfitHide4, _OutfitHide5, _OutfitHide6, _OutfitHide7, _OutfitHide8;
bool CM_OutfitHidden(float piece)
{
    int k = (int)(piece + 0.5);
    float h = k == 1 ? _OutfitHide1 : k == 2 ? _OutfitHide2 : k == 3 ? _OutfitHide3 : k == 4 ? _OutfitHide4 :
              k == 5 ? _OutfitHide5 : k == 6 ? _OutfitHide6 : k == 7 ? _OutfitHide7 : k == 8 ? _OutfitHide8 : 0;
    return h > 0.5;
}

// ---- GW2 vegetation wind (see the header's vegetation block).
float _VegMode, _VegUnityScale, _VegNoiseAmount, _VegSway;
float4 _VegPara, _VegWind, _VegWindGust;

// GW2's smoothed triangle wave: t = |frac(x) 2 - 1|, t^2 (3 - 2t).
float4 CM_VegTri(float4 x)
{
    float4 t = abs(frac(x) * 2.0 - 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Smooth value noise 0.25..0.75 (mean 0.5), castlemist's stand-in for the engine noise texture the
// grass VS reads. Never 0: a grass material has no grvegp, so GW2 looks it up at (0, 0) every time, and
// plain value noise is 0 there, which held 193286's grass still (2026-10-23).
float CM_VegNoise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    const float2 k = float2(127.1, 311.7);
    float4 h = frac(sin(float4(dot(i, k), dot(i + float2(1, 0), k), dot(i + float2(0, 1), k), dot(i + float2(1, 1), k))) * 43758.5453);
    return lerp(0.25, 0.75, lerp(lerp(h.x, h.y, f.x), lerp(h.z, h.w, f.x), f.y));
}

// Moves v.vertex in place (object space, GW2 units). The plant is the object, or, in a foliage
// patch, the one UV7 names. GW2 works in map axes (x east, y north, z down): m = (u.x, u.z, -u.y).
void CM_Vegetation(inout appdata v)
{
    if (_VegMode < 0.5) return;
    float us = max(_VegUnityScale, 1e-6);
    bool patch = v.uv7.w > 0.0;
    float3 origin = patch ? v.uv7.xyz : float3(0, 0, 0);
    float3 ow = mul(unity_ObjectToWorld, float4(origin, 1.0)).xyz / us;   // the plant, world, GW2 units
    float s = patch ? v.uv7.w : length(float3(unity_ObjectToWorld._m00, unity_ObjectToWorld._m10, unity_ObjectToWorld._m20)) / us;
    float ph = frac((ow.x + ow.z - ow.y) * 0.01) * 100.0;                  // frac(sum(World.w) 0.01) 100
    float t = _Time.y;
    float3 u = v.vertex.xyz - origin;
    float3 m = float3(u.x, u.z, -u.y);
    // GW2's W^T wind (object: s R^T wind) = s^2 us WorldToObject wind.
    float3x3 w2o = (float3x3)unity_WorldToObject;
    if (_VegMode < 1.5)
    {
        // Grass (77876, 189570; vs 0 read 2026-10-23): xy only, weighted by vertex colour A.
        float4 s3 = CM_VegTri(float4((t * 0.6 + ph) * float3(1.0, 1.36, 2.57) + float3(0.0, 1.712, 2.666), 0));
        float g = s3.x * 0.1 + 0.9;
        float wv = v.color.a;
        float3 wo = mul(w2o, _VegWindGust.xyz * g + _VegWind.xyz) * (s * s * us);
        float k = g * wv;
        k = k * k;
        k = k * k + k;
        m.xy += float2(wo.x, wo.z) * k;
        // Jitter: the engine noise texture at (m.xy / 2 + World.w.xy) VegPara.x, x 3 x waves y, z x A x 60.
        float n = CM_VegNoise((m.xy * 0.5 + float2(ow.x, ow.z)) * _VegPara.x) * 3.0 * _VegNoiseAmount;
        // 2026-11-08 (the user: the grass waving is "really intense"): x _VegSway, 0.25 by default.
        m.xy += n * s3.yz * wv * 60.0 * _VegSway;
    }
    else
    {
        // Tree (56795 / 69668 / 47468 / 57606 / 78966; vs 0 read 2026-10-23): vertex colour R branch
        // stiffness, G branch phase, B edge flutter, A main bend; VegPara = grvegp (edge amplitude,
        // branch amplitude, edge frequency, branch frequency); the length about the origin kept.
        half4 c = v.color;
        float bp = ph + c.g;
        float mt = abs(frac(t * 0.25 + ph + 0.5) * 2.0 - 1.0);
        float g = mt * mt * (3.0 - 2.0 * mt) * 0.5 + 0.5;
        float e = dot(m, (bp + c.b).xxx) + t;
        float b = bp + t;
        float4 w4 = CM_VegTri(float4(e, e, b, b) * _VegPara.zzww * float4(1.975, 0.793, 0.375, 0.193));
        float3 waves = float3(w4.x + w4.y, w4.x + w4.y, w4.z + w4.w);
        float f = min((_VegWind.w + _VegWindGust.w) * 0.0005, 1.0);
        f = 1.0 - (1.0 - f) * (1.0 - f);
        float2 nm = float2(v.normal.x, v.normal.z);
        // 2026-11-10 (the user: some plants' wind "going too crazy"): 56795's grvegp.y 100 on ~1 m plants (71288, 194687,
        // 80086) swung them ~0.6 m at castlemist's UNPROVEN wind speeds (f 0.115 on Comosus Isle): x _VegSway as the grass
        float3 att = float3(nm * _VegPara.x * c.b, c.r * _VegPara.y) * f * _VegSway;
        float3 p1 = m + att * waves;
        float3 wo = mul(w2o, _VegWindGust.xyz * g + _VegWind.xyz) * (s * s * us);
        float bf = c.a * c.a;
        bf = bf * bf + bf;
        bf = bf * c.r * 0.5 + bf;
        float3 p2 = p1 + bf * float3(wo.x, wo.z, -wo.y);
        float l2 = dot(p2, p2);
        m = l2 > 1e-8 ? p2 * (length(p1) * rsqrt(l2)) : p1;
    }
    v.vertex.xyz = origin + float3(m.x, -m.z, m.y);
}

// The wave weight of a vertex (see the header's wave block).
float CM_WaveWeight(appdata v)
{
    if (_WaveMask < 0.5) return saturate(1.0 - v.color.r);
    if (_WaveMask < 1.5) return saturate(v.uv0.y);
    if (_WaveMask < 2.5) return saturate(1.0 - v.uv0.y);
    return 1.0;
}

// The cloth wave: moves v.vertex in place (object space in, object space out).
void CM_Wave(inout appdata v)
{
    if (_UseWave < 0.5) return;
    float w = CM_WaveWeight(v);
    if (w <= 0.0) return;
    float3 wp = mul(unity_ObjectToWorld, v.vertex).xyz;
    float3 dir = normalize(_WaveDir.xyz + float3(1e-5, 0, 0));
    float3 side = cross(dir, float3(0, 1, 0));
    side = dot(side, side) > 1e-6 ? normalize(side) : float3(1, 0, 0);   // wind straight up: any side
    float t = _Time.y * _WaveSpeed;
    float phase = w * _WaveFrequency * 6.2831853 + dot(wp, dir) * 0.35 - t;
    float flap = sin(phase) + 0.35 * sin(phase * 2.3 + 1.7 + t * 0.6);
    float gust = 0.75 + 0.25 * sin(t * 0.37 + dot(wp.xz, float2(0.05, 0.03)));
    float3 offset = (side * flap + dir * _WaveSway * (0.6 + 0.4 * sin(phase * 0.5))) * (_WaveAmplitude * w * w * gust);
    v.vertex.xyz = mul(unity_WorldToObject, float4(wp + offset, 1.0)).xyz;
}

// TexTransform: scroll (xy, UV per second) and rotation (z, radians per second) about the UV centre.
float2 CM_Animate(float2 uv, float4 a)
{
    float s, c;
    sincos(a.z * _Time.y, s, c);
    float2 d = uv - 0.5;
    return float2(c * d.x - s * d.y, s * d.x + c * d.y) + 0.5 + a.xy * _Time.y;
}

void CM_AnimatedUVs(appdata v, out float4 uv01, out float4 uv23)
{
    uv01 = float4(CM_Animate(v.uv0, _UVAnim0), CM_Animate(_UV1FromUV4 > 0.5 && _MeshParticle < 0.5 ? v.uv4 : v.uv1, _UVAnim1));
    uv23 = float4(CM_Animate(v.uv2, _UVAnim2), CM_Animate(v.uv3, _UVAnim3));
}

// UV set `ch` (0-3) of the four.
float2 CM_PickUV(float4 uv01, float4 uv23, float ch)
{
    if (ch < 0.5) return uv01.xy;
    if (ch < 1.5) return uv01.zw;
    if (ch < 2.5) return uv23.xy;
    return uv23.zw;
}

float CM_Smooth01(float x) { return x * x * (3.0 - 2.0 * x); }
float2 CM_Smooth01(float2 x) { return x * x * (3.0 - 2.0 * x); }
float3 CM_Smooth01(float3 x) { return x * x * (3.0 - 2.0 * x); }
float4 CM_Smooth01(float4 x) { return x * x * (3.0 - 2.0 * x); }
// The client's clock, its constant Time (read in the client: gw2-engine-uniform-values.md): x = seconds, y, z, w = sine waves
// of 1, 3 and 10 seconds.
float4 CM_GW2Time()
{
    float s = _Time.y;
    return float4(s, sin(6.2831853 * frac(s)), sin(6.2831853 * frac(s / 3)), sin(6.2831853 * frac(s / 10)));
}
// the small flicker of its hologram and rim glows
half CM_GW2Flicker()
{
    float4 c = CM_GW2Time();
    return saturate(1 - 0.3 * c.z * c.w);
}
// the slow breathing most of its glows share: 1 - depth x (0..1 of the 3 second wave) x (0..1 of the 10 second wave)
half CM_GW2Breath(half depth)
{
    float4 c = CM_GW2Time();
    return saturate(1 - depth * ((c.z + 1) * 0.5) * ((c.w + 1) * 0.5));
}
// census 2026-11-07: an sRGB colour map's sample back to GW2's gamma (CM_VdG), a gamma colour out to the project's space (CM_VdL)
half4 CM_VdG(half4 c)
{
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c.rgb = LinearToGammaSpace(max(c.rgb, 0));
    #endif
    return c;
}
half3 CM_VdL(half3 c)
{
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = GammaToLinearSpace(max(c, 0));
    #endif
    return c;
}
// GW2's linear ramp sat((x - lo) / (hi - lo)); D3D's x / 0 when hi = lo saturates to the step x > lo (census batch 02)
half CM_LinStep(half x, float lo, float hi)
{
    float d = hi - lo;
    return abs(d) > 1e-6 ? saturate((x - lo) / d) : (x > lo ? 1 : 0);
}

// census batches 11-15 (ps read 2026-11-07): GW2's hsmnt* / hsgldr* / hsarmr* dyes on a GW2 gamma colour c with the weights k given.
// seq: the sequential form (c1 = lerp(c, R1(c), k.r), c2 = lerp(c1, R2(c), k.g), c3 = lerp(c2, R3(c2), k.b), out = lerp(c3, R4(c2), k.a));
// the two-channel hsgldr dye is seq with k.ba = 0. Else the weighted sum (CM_Dye without its saturate). w = the rows' affine input
// (1; 1862155 feeds T.a, 1862147's 3x3 rows 0). Rows _Dye1R.._Dye4B; identity rows make every form a no-op.
half3 CM_DyeRowsW(half3 c, float4 r, float4 g, float4 b, half w) { float4 v = float4(c, w); return half3(dot(r, v), dot(g, v), dot(b, v)); }
half3 CM_DyeG(half3 c, half4 k, bool seq, half w)
{
    half3 R1 = CM_DyeRowsW(c, _Dye1R, _Dye1G, _Dye1B, w), R2 = CM_DyeRowsW(c, _Dye2R, _Dye2G, _Dye2B, w);
    if (seq)
    {
        half3 c2 = lerp(lerp(c, R1, k.r), R2, k.g);
        half3 c3 = lerp(c2, CM_DyeRowsW(c2, _Dye3R, _Dye3G, _Dye3B, w), k.b);
        return lerp(c3, CM_DyeRowsW(c2, _Dye4R, _Dye4G, _Dye4B, w), k.a);
    }
    half sum = k.r + k.g + k.b + k.a;
    if (sum <= 0) return c;
    half3 d = (R1 * k.r + R2 * k.g + CM_DyeRowsW(c, _Dye3R, _Dye3G, _Dye3B, w) * k.b + CM_DyeRowsW(c, _Dye4R, _Dye4G, _Dye4B, w) * k.a) / sum;
    return lerp(d, c, 1.0 - min(sum, 1.0));
}
// The same on a colour in the project's space (converted to GW2's gamma and back; the weights GW2 folds into the input convert with it)
half3 CM_DyeK(half3 lin, half4 k, bool seq)
{
    #if !defined(UNITY_COLORSPACE_GAMMA)
        return GammaToLinearSpace(max(CM_DyeG(LinearToGammaSpace(max(lin, 0)), k, seq, 1), 0));
    #else
        return CM_DyeG(lin, k, seq, 1);
    #endif
}

// The perturb map's offset (x 2 - 1 when _PerturbSigned); 0 when neither the colour nor the mask uses it.
float2 CM_Perturb(float4 uv01, float4 uv23)
{
    float2 p = 0;
    if (_BasePtrb != 0 || _MskPtrb != 0 || _ModPtrb != 0 || _EmissionPtrb != 0)
    {
        // _PerturbScroll: GW2's looping uvAnim on the perturb (48834's fire: V by a texture every 2 s)
        half4 t = CM_TEX(_PerturbTex, CM_PickUV(uv01, uv23, _PerturbUV) + frac(_PerturbScroll.xy * _Time.y));
        if (_PerturbNormalMap > 0.5) p = UnpackNormal(t).xy;   // a normal-map import (87345's bump)
        else
        {
            p = t.xy;
            if (_PerturbSigned > 0.5) p = p * 2.0 - 1.0;
        }
    }
    return p;
}

// Mask channel `ch` (0 R, 1 G, 2 B, 3 A) at the mask's UV + perturb x _MskPtrb.
half CM_Mask(float4 uv01, float4 uv23, float2 perturb, float ch)
{
    half4 m = _UseMaskConstant > 0.5 ? _MaskConstant : CM_TEX(_MaskTex, CM_PickUV(uv01, uv23, _MaskUV) + perturb * _MskPtrb);
    return dot(m, half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, ch > 2.5));
}

#include "GW2ColorLayers.cginc"   // a map object's other colour textures (_UseColorLayers)

// Colour and alpha before the alpha shaping: the base colour or the parallax layer, the interior
// lerp, the mod. viewTS: the view direction in the tangent frame; tnXY: the normal map's xy.
half4 CM_Colour(float4 uv01, float4 uv23, float2 viewTS, float2 tnXY)
{
    half4 c;
    float2 perturb = CM_Perturb(uv01, uv23);
    if (_UseParallax > 0.5)
    {
        float2 offset = CM_TEX(_OffsetTex, CM_PickUV(uv01, uv23, _OffsetUV)).xy;
        float2 cuv = CM_PickUV(uv01, uv23, _ParallaxUV) + offset * _ParaPer - viewTS * _ParDist;
        c = CM_TEX(_ParallaxTex, TRANSFORM_TEX(cuv, _ParallaxTex));
    }
    else
    {
        float2 buv = CM_PickUV(uv01, uv23, _MainTexUV) + cm_FlowOffset;
        if (_PerturbAlphaOnly > 0.5)
        {
            // 574526: the colour unperturbed, the alpha at the perturbed UV.
            c = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(buv, _MainTex)) * _Color;
            c.a = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX((buv + perturb * _BasePtrb), _MainTex)).a * _Color.a;
        }
        else
        {
            half4 t0 = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX((buv + perturb * _BasePtrb), _MainTex));
            c = t0 * _Color;
            // the whole sum of the colour textures: the interior, screen, mod and projector blocks are off with it
            if (_UseColorLayers > 0.5) return half4(CM_ColorLayers(t0, uv01, uv23, _Color.rgb * cm_PlantTint), c.a);
        }
        c.rgb *= cm_PlantTint;
    }
    if (_UseInterior > 0.5)
    {
        float2 iuv = CM_PickUV(uv01, uv23, _InteriorUV) - viewTS * _ParDist + tnXY * _InteriorNormalShift;
        half4 interior = CM_TEX(_InteriorTex, iuv);
        float w = CM_Mask(uv01, uv23, perturb, _MaskChannel);
        if (_InteriorMode > 5.5)
        {
            // 6 (GW2 74575, ps 45 read 2026-11-22: Janthir Syntri's trickling waterfalls 79088): colour = lerp(base,
            // decal + add, mask.r), the add layer (t4) on its own scrolling UV (TexTransform2) + n.xy x 0.005; the gloss
            // lerp(sat(2 base.a - 1), add.r + mask.r, mask.r), which also scales the env reflection (x envcp.w)
            half3 addL = CM_TEX(_InteriorAddTex, CM_PickUV(uv01, uv23, _InteriorAddUV) + tnXY * _InteriorAddShift).rgb;
            interior.rgb += addL;
            cm_DecalSpec = lerp(saturate(2.0 * c.a - 1.0), saturate(addL.r + w), w);
            cm_DecalReflW = w;
        }
        else if (_InteriorMode > 4.5) { }   // 5 (GW2 106586 / 519245, ps 55 read 2026-11-18): lerp(colour, layer, mask) alone
        else if (_InteriorMode > 2.5)
        {
            // GW2 69887: coverage saturate(2a) x mask.R; the gloss masks lerped the same way, x mask.B.
            w *= saturate(2.0 * interior.a);
            // _InteriorMode 4 (3398800, ps 46 read 2026-11-18): the same, the shine not x mask.B
            half maskB = _InteriorMode > 3.5 ? 1.0 : CM_Mask(uv01, uv23, perturb, 2);
            cm_DecalSpec = lerp(saturate(2.0 * c.a - 1.0), saturate(2.0 * interior.a - 1.0), w) * maskB;
        }
        else if (_InteriorMode > 1.5) w *= interior.a;
        else if (_InteriorMode > 0.5) w *= saturate(2.0 * interior.a);
        if (_InteriorStep > 0.5)
            w = CM_Smooth01(saturate(_StepMin * (w + _InteriorStepOffset - 1.0) / max(1.0 - _StepMin, 1e-4)));
        c = _InteriorMode > 0.5 ? lerp(c, interior, w) : lerp(interior, c, w);
    }
    if (_UseScreenLayer > 0.5 && _ScreenLayerMode > 0.5)
    {
        // _ScreenLayerMode 1, a second decal (GW2 3398800's decalb, ps 46 read 2026-11-18: Janthir Syntri's moss): lerped over
        // by saturate(2 b.a) x mask.G, its shine saturate(2 b.a - 1) lerped in the same way
        half4 b = CM_TEX(_ScreenTex, CM_PickUV(uv01, uv23, _ScreenUV));
        float wb = saturate(2.0 * b.a) * CM_Mask(uv01, uv23, perturb, 1);
        c.rgb = lerp(c.rgb, b.rgb, wb);
        if (cm_DecalSpec >= 0) cm_DecalSpec = lerp(cm_DecalSpec, saturate(2.0 * b.a - 1.0), wb);
    }
    else if (_UseScreenLayer > 0.5)
    {
        half3 sc = CM_TEX(_ScreenTex, CM_PickUV(uv01, uv23, _ScreenUV)).rgb;
        c.rgb = c.rgb + sc - c.rgb * sc;
    }
    if (_UseDetailMod > 0.5)
    {
        // detail-multiply2x: unity_ColorSpaceDouble makes 2 x mod right in gamma and linear space.
        float2 duv = CM_PickUV(uv01, uv23, _DetailModUV);
        if (_ModPtrb != 0) duv += perturb * _ModPtrb * CM_Mask(uv01, uv23, perturb, 0);
        half3 d = CM_TEX(_DetailMod, TRANSFORM_TEX(duv, _DetailMod)).rgb * unity_ColorSpaceDouble.rgb;
        c.rgb *= lerp(half3(1, 1, 1), d, _DetailModStrength);
    }
    return c;
}

// The GW2 alpha shaping of `a` (ramp, mask, step or scale), then the alpha test. ndv: |N.V|.
half CM_Alpha(half a, float4 uv01, float4 uv23, float ndv)
{
    // 2026-11-06: GW2 reads its ramp at (f, f) with v down = Unity (f, 1 - f) (23497's ramp 23493 read a constant 1 before)
    if (_UseRamp > 0.5 && _RampRGBA < 0.5) { float r_ = saturate(ndv); a *= CM_TEX_CLAMP(_RampTex, float2(r_, 1 - r_)).r; }
    if (_UseMask > 0.5) a *= CM_Mask(uv01, uv23, CM_Perturb(uv01, uv23), _MaskChannel);
    if (_UseStep > 0.5)
        a = CM_Smooth01(saturate(_StepMin * (a + _StepCol.w - 1.0) / max(1.0 - _StepMin, 1e-4))) * _StepCol.x;
    else
        a *= _AlphaScale;
    return a;
}

// Soft depth fade: 0 where the surface meets scene geometry, 1 from _DepDist (Unity units) on.
// Only with a camera depth texture bound (its size known): without one the default texture
// reads as geometry at the near plane and would fade everything out (a VRChat avatar cannot
// count on one).
float4 _CameraDepthTexture_TexelSize;
half CM_SoftFade(float4 screenPos)
{
    half f = 1;
    if (_SoftFade > 0.5 && _CameraDepthTexture_TexelSize.z > 16)
    {
        float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(screenPos)));
        f = CM_Smooth01(saturate((scene - screenPos.z) / max(_DepDist, 1e-4)));
    }
    return f;
}

#include "GW2CensusR5.cginc"   // census round r5 (batches 32-37): cutout options, B35-HR

// The cutout texture's value (rgb, and the chosen channel in a) times _CutoutScale.
half4 CM_CutoutValue(float4 uv01, float4 uv23)
{
    half4 t = CM_TEX(_CutoutTex, CM_PickUV(uv01, uv23, _CutoutUV) + CensusR5CutUV(uv01, uv23));   // census r5: + cutptrb perturb
    float ch = _CutoutChannel;
    half v = dot(t, half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, ch > 2.5));
    v = CensusR5CutChannel(t, v, ch);   // census r5: 500 r x a, 501 g x a
    return half4(t.rgb, v) * _CutoutScale;
}

// The dissolve: how far the noise is above the amount (negative: dissolved).
half CM_DissolveValue(float4 uv01, float4 uv23)
{
    float2 duv = CM_PickUV(uv01, uv23, _DissolveUV) * _DissolveTex_ST.xy + _DissolveTex_ST.zw;
    return CM_TEX(_DissolveTex, duv).r - _DissolveAmount * 1.01;
}

void CM_Cutout(float4 uv01, float4 uv23)
{
    if (_UseCutout > 0.5) clip(CM_CutoutValue(uv01, uv23).a - 0.5);
    if (_UseDissolve > 0.5) clip(CM_DissolveValue(uv01, uv23));
}

// The dissolve's glowing edge: full at the cut, none _DissolveEdge above it (none while whole).
half3 CM_DissolveEdge(float4 uv01, float4 uv23)
{
    if (_UseDissolve < 0.5 || _DissolveAmount <= 0) return 0;
    half e = 1.0 - saturate(CM_DissolveValue(uv01, uv23) / max(_DissolveEdge, 1e-4));
    return e * e * _DissolveEdgeColor.rgb;
}

// The burn edge's glow (GW2 burnoff / burncol).
half3 CM_Burn(float4 uv01, float4 uv23)
{
    half3 r = 0;
    if (_UseCutout > 0.5 && any(_BurnColor.rgb > 0))
    {
        half3 e = saturate((CM_CutoutValue(uv01, uv23).rgb + _BurnOffset - 1.0) * -10.0);
        r = e * e * (3.0 - 2.0 * e) * _BurnColor.rgb * 2.0;
    }
    return r;
}

half3 CM_Emission(float4 uv01, float4 uv23)
{
    half3 r = CM_DissolveEdge(uv01, uv23);
    if (_UseEmission > 0.5)
    {
        float2 euv = CM_PickUV(uv01, uv23, _EmissionMapUV);
        if (_EmissionPtrb != 0) euv += CM_Perturb(uv01, uv23) * _EmissionPtrb;
        half3 e = CM_TEX(_EmissionMap, euv).rgb;
        half4 m = CM_TEX(_EmissionMask, CM_PickUV(uv01, uv23, _EmissionMaskUV));
        float ch = _EmissionMaskChannel;
        half4 sel = half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, ch > 2.5);
        r += e * dot(m, sel) * _EmissionColor.rgb * _EmissionStrength;
    }
    return r + CM_Burn(uv01, uv23);
}

// A Unity UV in GW2's convention (v down; the glTF import flipped it) and back for the sample.
float2 CM_FireG(float2 uv) { return float2(uv.x, 1.0 - uv.y); }
#define CM_FIRE_TEX(tex, g) CM_TEX(tex, float2((g).x, 1.0 - (g).y))
// The game reads its ramps at (n, n), v down the texture: (n, 1 - n) in Unity's UV.
float2 CM_NN(float n) { return float2(n, 1 - n); }
// census batch 02 (ps read 2026-11-07): the "triple mask" body shared by particles 2491268 / 2491269 / 2491360 / 2491361 (family
// 110) and meshes 2592544 / 3331714 (_CxMode 3). t0 diffuse (_MainTex), t1 mask A (scrolla, _MaskTex), t2 mask B (scrollb, _VdTex),
// t3 key (keymask, _SwB), t4 cut (staticmask, _RampTex, at the raw uv), t5 perturb (maps.normal, _BumpMap: raw rg back from the
// NormalMap import). Linear ramps (no smoothstep). _CxA (ptbsclu, ptbsclv, ptbspdu, ptbspdv), _CxB (pertamt, difspdu, difspdv,
// rgbaovr), _CxC (asclu, asclv, aspdu, aspdv), _CxD (assmin, assmax, bssmin, bssmax), _CxE (bsclu, bsclv, bspdu, bspdv), _CxF
// (keysclu, keysclv, keyspdu, keyspdv), _CxG (kyofstu, kyofstv, keyssmn, keyssmx), _CxH (0, optssmn, optssmx, 0). Returns the
// gamma colour 2 D C.rgb (C = rgbaclr rgbaovr unless noOvrRgb) and al = k b a D.a C.a
void CM_TripleMask(float2 g, float t, half4 rgbaclr, bool noOvrRgb, out half3 rgb, out half al)
{
    float2 p = UnpackNormal(CM_FIRE_TEX(_BumpMap, float2((g.x + t * _CxA.z) * _CxA.x, (g.y + t * _CxA.w) * _CxA.y))).xy * float2(1, -1);
    float2 q = g + p * _CxB.x;
    half k = CM_LinStep(CM_FIRE_TEX(_SwB, float2((q.x + t * _CxF.z + _CxG.x - 0.5) * _CxF.x + 0.5, (q.y + t * _CxF.w + _CxG.y - 0.5) * _CxF.y + 0.5)).r, _CxG.z, _CxG.w);
    half b = CM_LinStep(CM_FIRE_TEX(_VdTex, float2((q.x + t * _CxE.z) * _CxE.x, (q.y + t * _CxE.w) * _CxE.y)).r, _CxD.z, _CxD.w);
    half a = CM_LinStep(CM_FIRE_TEX(_MaskTex, float2((q.x + t * _CxC.z) * _CxC.x, (q.y + t * _CxC.w) * _CxC.y)).r, _CxD.x, _CxD.y)
           * CM_FIRE_TEX(_RampTex, g).r;
    float2 ud = q + t * _CxB.yz;
    half4 D = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y)));
    half4 C = rgbaclr * _CxB.w;
    al = k * b * a * D.a * C.a;
    rgb = 2 * D.rgb * (noOvrRgb ? rgbaclr.rgb : C.rgb);
}

// GW2's animated UV of the fire shaders: scaled by a triangle wave between p.z and p.w (p.y
// cycles per second), scrolled in v by frac(t p.x).
float2 CM_FireUV(float2 g, float4 p, float t)
{
    float s = abs(frac(t * p.y) * 2.0 - 1.0) * (p.w - p.z) + p.z;
    return float2(g.x * s, g.y * s + frac(t * p.x));
}

// smoothstep01(saturate((x - lo) / (hi - lo))), a zero range kept finite.
half CM_FireStep(half x, float lo, float hi)
{
    float d = hi - lo;
    d = abs(d) < 1e-5 ? 1e-5 : d;
    return CM_Smooth01(saturate((x - lo) / d));
}

// GW2 does the fire in gamma space: its colour to the project's space (coverage stays linear).
half3 CM_FireColour(half3 c) { return IsGammaSpace() ? c : pow(max(c, 0), 2.2); }

// RenderSettings' Trilight ambient (SceneSetup: the GW2 env's fills; GW2DayNight lerps it) by normal:
// sky up, equator sideways, ground down, as Unity spreads it.
half3 CM_Trilight(float3 n)
{
    return n.y > 0 ? lerp(unity_AmbientEquator.rgb, unity_AmbientSky.rgb, n.y)
                   : lerp(unity_AmbientEquator.rgb, unity_AmbientGround.rgb, -n.y);
}

// The fire (see the header): premultiplied rgb and the blend alpha (not yet saturated), from the
// four UV sets, the vertex colour as GW2 has it (gamma) and the unflipped world normal n (GW2's
// view-space normal fades back faces out). Every pass that draws fire calls this.
static half cm_FireNV = 1;   // |N.V| of a mesh pixel (CM_Fire sets it; particles keep 1)
half4 CM_FireCore(float4 uv01, float4 uv23, half4 vc, float3 n)
{
    float t = _Time.y;
    float2 g0 = CM_FireG(uv01.xy), g1 = CM_FireG(uv01.zw);
    half4 o;
    if (_FireMode > 4.5)
    {
        // GW2 2477493 (ps 1 / vs 7 read 2026-11-06: Quick Retribution 2477500). _FireUV0 = (noisscl, noisspd, noisflw, highpow),
        // _FireUV1 = (flowscl, flowspd, maskflw, 0), _FireUV2 = (shpescl, shpespd, shpanu, shpanv), _FireParams = (shpeflw, bright,
        // opacity, 0). Depth fade: CM_SoftFade outside (depfade).
        float2 g2 = CM_FireG(uv23.xy), g3 = CM_FireG(uv23.zw);
        float x = abs(1.0 - dot(UNITY_MATRIX_V[2].xyz, n));                  // |nz_gw2 + 1|, nz_gw2 = -Unity view z
        half edge = 1.5 * max(0.0, 1.0 - x * x);
        float2 P = CM_FIRE_TEX(_FlowTex, float2(g2.x * _FireUV1.x, g2.y * _FireUV1.x + frac(t * _FireUV1.y))).xy * 2.0 - 1.0;
        half S = CM_FIRE_TEX(_MainTex, float2(g1.x * _FireUV2.x + _FireUV2.z, g1.y * _FireUV2.x + frac(t * _FireUV2.y) + _FireUV2.w)
                                       + P * _FireParams.x).g;
        half2 N = CM_FIRE_TEX(_FireDetail, float2(g3.x * _FireUV0.x, g3.y * _FireUV0.x + frac(t * _FireUV0.y)) + P * _FireUV0.z).rg;
        half3 M = CM_FIRE_TEX(_MaskTex, g0 + P * _FireUV1.z).rgb;
        half k = CM_Smooth01(saturate((N.g + 0.05) * 2.03593));
        half h = min(CM_Smooth01(saturate((N.r - _FireUV0.w) / max(1.0 - _FireUV0.w, 1e-4))), 1.0);
        half3 c = M * (S * k * edge * _FireParams.z);
        // colour converted, weights (2 bright k, c) linear
        return half4(CM_FireColour(lerp(_FireColorL.rgb, _FireColorH.rgb, h)) * (2.0 * _FireParams.y * k) * c, c.r);
    }
    if (_FireMode > 3.5)
    {
        // GW2 2351649 (ps 0 read 2026-11-06: Resolute / Piercing Stance's flame). _FireParams = (flowspd, firedfl, firesfl,
        // firefad), _FireParams2 = (ramprmp.x, ramprmp.y, ovbrt, 0), _FireParams3 = (fresnou, froutpo, 0, 0);
        // the ramp at uv3, the bgmask (_MaskTex) at uv2
        float2 g2 = CM_FireG(uv23.xy), g3 = CM_FireG(uv23.zw);
        float2 flow = (CM_FIRE_TEX(_FlowTex, CM_FireUV(g1, _FireUV1, t)).xy * 2.0 - 1.0)
                    + (CM_FIRE_TEX(_FireFlowB, CM_FireUV(g1, _FireUV2, t)).xy * 2.0 - 1.0);
        float2 base = CM_FireUV(g1, _FireUV0, t);
        float p = frac(_FireParams.x * t), q = frac(_FireParams.x * t - 0.5);
        half w = abs(p * 2.0 - 1.0);
        float2 d = flow * _FireParams.y;
        half fire = lerp(CM_FIRE_TEX(_FireDetail, base + d * p).g, CM_FIRE_TEX(_FireDetail, base + d * q).g, w);
        half k = CM_Smooth01(saturate((fire + 0.05) * 2.03593));
        float2 ds = flow * lerp(_FireParams2.x, _FireParams2.y, CM_FIRE_TEX(_RampTex, g3).r) * _FireParams.z;
        half shape = saturate(lerp(CM_FIRE_TEX(_MainTex, g0 + ds * p).g, CM_FIRE_TEX(_MainTex, g0 + ds * q).g, w));
        half e = max(1 - pow(max(1 - cm_FireNV, 1e-5), _FireParams3.x), 0);
        half edge = e > 0 ? pow(e, _FireParams3.y) : 0;
        half cover = k * _FireParams2.z * shape * shape * edge * _FireParams.w * CM_FIRE_TEX(_MaskTex, g2).r;
        return half4(CM_FireColour(lerp(_FireColorL.rgb, _FireColorH.rgb, fire) * 1.8) * cover, cover);
    }
    if (_FireMode < 1.5)
    {
        // GW2 view space is left-handed (+z forward): its normal z = -(Unity view-space z).
        float nz = dot(UNITY_MATRIX_V[2].xyz, n);
        half edge = _FireNoEdge > 0.5 ? 1.0 : max(0.0, 1.0 - 1.5 * (1.0 - nz) * (1.0 - nz));
        float2 flow = CM_FIRE_TEX(_FlowTex, CM_FireUV(g1, _FireUV1, t)).xy * 2.0 - 1.0;
        float2 base = CM_FireUV(g1, _FireUV0, t);
        if (_FireMode < 0.5)
        {
            // 740364. _FireParams = (flowspd, firedfl, firesfl, opacity), _FireParams2.xy = ramprmp.
            flow += CM_FIRE_TEX(_FireFlowB, CM_FireUV(g1, _FireUV2, t)).xy * 2.0 - 1.0;
            float p0 = frac(_FireParams.x * t), p1 = frac(_FireParams.x * t - 0.5);
            half w = abs(p0 * 2.0 - 1.0);
            float2 d = flow * _FireParams.y;
            half fire = lerp(CM_FIRE_TEX(_FireDetail, base + d * p0).g, CM_FIRE_TEX(_FireDetail, base + d * p1).g, w);
            half k = CM_Smooth01(saturate((fire + 0.05) * 2.03593));
            float2 ds = flow * lerp(_FireParams2.x, _FireParams2.y, CM_FIRE_TEX(_RampTex, g0).r) * _FireParams.z;
            half shape = lerp(CM_FIRE_TEX(_MainTex, g0 + ds * p0).g, CM_FIRE_TEX(_MainTex, g0 + ds * p1).g, w);
            half cover = k * shape * edge * _FireParams.w;
            o = half4(CM_FireColour(lerp(_FireColorL.rgb, _FireColorH.rgb, fire) * 3.24) * cover, 1.8 * cover);
        }
        else
        {
            // 965703. _FireParams = (rampflw.x, rampflw.y, detailf, fadedif), _FireParams2 = rampstp,
            // _FireParams3 = (stepcol.x, stepcol.y, premult, 0).
            flow += CM_FIRE_TEX(_FlowTex, CM_FireUV(g1, _FireUV1 * 0.4, t)).xy * 2.0 - 1.0;
            half r = CM_FIRE_TEX(_RampTex, g0).g;
            float k = lerp(_FireParams.x, _FireParams.y, r);
            float2 stp = lerp(_FireParams2.xy, _FireParams2.zw, r);
            half shape = CM_FIRE_TEX(_MainTex, g0 + flow * k).g;
            half fire = CM_FIRE_TEX(_FireDetail, base + flow * k * _FireParams.z).g;
            half4 col = lerp(_FireColorL, _FireColorH, CM_FireStep(fire, _FireParams3.x, _FireParams3.y));
            half cover = CM_FireStep(fire, stp.x, stp.y) * col.a * shape * edge * _FireParams.w;
            o = half4(CM_FireColour(col.rgb) * cover, cover * _FireParams3.z);
        }
    }
    else
    {
        // 977200 / 1171331 (GW2 vs 0: v0 = (uv0, uv3), v1 = (uv2, uv1), v3 = the vertex colour).
        // _FireParams = (perturb, scalep, speedp, speed), _FireParams2.xy = (scale, scaleb).
        float2 g2 = CM_FireG(uv23.xy), g3 = CM_FireG(uv23.zw);
        float pt = _FireParams.z * t;
        float2 q = (g0 + g3) * _FireParams.y;
        float2 a = CM_FIRE_TEX(_FlowTex, float2(q.x, q.y + 2.0 * pt) * 2.0).xy * 2.0 - 1.0;
        float2 b = CM_FIRE_TEX(_FlowTex, float2(q.x, q.y + pt)).xy * 2.0 - 1.0;
        float2 up = g0 + (a + b) * _FireParams.x;
        float2 uk = up * (g2.x + 0.5);
        float sv = t * _FireParams.w;
        half4 p = CM_FIRE_TEX(_MaskTex, up)
                * CM_FIRE_TEX(_MainTex, float2(uk.x * _FireParams2.x, uk.y * _FireParams2.x + g1.x + sv))
                * CM_FIRE_TEX(_MainTex, float2(uk.x * _FireParams2.y, uk.y * _FireParams2.y + g1.y + sv)) * 4.0;
        half3 col;
        if (_FireMode < 2.5) col = saturate(1.0 - p.rgb) * _FireColorL.rgb + _FireColorH.rgb * p.rgb;
        else col = lerp(_FireColorL.rgb, _FireColorH.rgb, p.r) * normalize(max(_FireDye.rgb, 0.001));
        o = half4(CM_FireColour(p.rgb * col * vc.rgb * 2.0) * vc.a, p.a * vc.a);
    }
    return o;
}

#if defined(CM_PASS_FORWARDBASE) || defined(CM_PASS_FORWARDADD)

struct v2f
{
    float4 pos : SV_POSITION;
    float4 uv01 : TEXCOORD0;
    float4 uv23 : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
    float3 worldNormal : TEXCOORD3;
    float4 worldTangent : TEXCOORD4;
    UNITY_LIGHTING_COORDS(5, 6)
    UNITY_FOG_COORDS(7)
    float4 screenPos : TEXCOORD8;
    half4 color : TEXCOORD11;
    float4 uv4 : TEXCOORD12;   // xy: GW2's UV4 (the tar's mask); zw: a mesh particle's object data xy
    float4 ptcA : TEXCOORD13;  // a mesh particle's object origin (xyz, world) and object data z
    half3 plantTint : TEXCOORD14;   // CM_PlantTint
    #if defined(CM_PASS_FORWARDBASE)
        float4 lmap : TEXCOORD9;
        half3 vlight : TEXCOORD10;
    #endif
    UNITY_VERTEX_OUTPUT_STEREO
};

struct CMSurface
{
    half3 albedo;
    half alpha;
    half baseAlpha;   // the colour's own alpha, before the shaping
    float3 normal;
    half metallic, smoothness, reflMask, specMask;
};

v2f vert(appdata v)
{
    v2f o;
    UNITY_INITIALIZE_OUTPUT(v2f, o);
    UNITY_SETUP_INSTANCE_ID(v);
    if (CM_OutfitHidden(v.uv6.x)) { o.pos = asfloat(0x7fc00000).xxxx; return o; }
    CM_Vegetation(v);
    CM_Wave(v);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    o.pos = UnityObjectToClipPos(v.vertex);
    o.worldPos = mul(unity_ObjectToWorld, v.vertex).xyz;
    o.worldNormal = UnityObjectToWorldNormal(v.normal);
    o.worldTangent = float4(UnityObjectToWorldDir(v.tangent.xyz), v.tangent.w * unity_WorldTransformParams.w);
    CM_AnimatedUVs(v, o.uv01, o.uv23);
    o.uv4 = float4(CM_Animate(v.uv4, _UVAnim4), 0, 0);
    o.plantTint = CM_PlantTint(v.uv6);
    o.ptcA = 0;
    if (_MeshParticle > 0.5)
    {
        o.uv4.xy = CM_Animate(v.uv1, _UVAnim4);
        float3 d = float3(v.uv2, v.uv3.x);
        if (_MeshParticleObj > 2.5)
        {
            // volume decal: k_i = p_i / (u_i . (P - C)), u0 the tangent, u2 the normal, u1 = u2 x u0; the object
            // point of any world point p is then k (u . (p - C)), whatever the scale or sign of each axis
            float3 u0 = normalize(v.tangent.xyz), u2 = normalize(v.normal), u1 = cross(u2, u0);
            float3 r = v.vertex.xyz - v.ptcCenter.xyz;
            float3 q = float3(dot(u0, r), dot(u1, r), dot(u2, r));
            d = d / (abs(q) > 1e-7 ? q : 1e-7);
        }
        o.uv4.zw = d.xy;
        o.ptcA = float4(v.ptcCenter.xyz, d.z);
    }
    o.color = v.color;
    o.screenPos = ComputeScreenPos(o.pos);
    COMPUTE_EYEDEPTH(o.screenPos.z);
    #if defined(CM_PASS_FORWARDBASE)
        o.lmap = 0;
        #if defined(LIGHTMAP_ON)
            o.lmap.xy = v.uv1 * unity_LightmapST.xy + unity_LightmapST.zw;
        #endif
        o.vlight = 0;
        #if defined(VERTEXLIGHT_ON)
            o.vlight = Shade4PointLights(unity_4LightPosX0, unity_4LightPosY0, unity_4LightPosZ0,
                                         unity_LightColor[0].rgb, unity_LightColor[1].rgb, unity_LightColor[2].rgb, unity_LightColor[3].rgb,
                                         unity_4LightAtten0, o.worldPos, o.worldNormal);
        #endif
    #endif
    UNITY_TRANSFER_LIGHTING(o, v.uv1);
    UNITY_TRANSFER_FOG(o, o.pos);
    return o;
}

// UV set `ch` (0-4): the four of CM_PickUV, or GW2's UV4.
float2 CM_PickUV5(v2f i, float ch) { return ch > 3.5 ? i.uv4.xy : CM_PickUV(i.uv01, i.uv23, ch); }

// Object space, for a mesh renderer or a mesh particle (_MeshParticle; see _MeshParticleObj above).
float3 CM_ObjOrigin(v2f i) { return _MeshParticle > 0.5 ? i.ptcA.xyz : mul(unity_ObjectToWorld, float4(0, 0, 0, 1)).xyz; }
// The fragment's object-space position (_MeshParticleObj 1).
float3 CM_ObjPos(v2f i) { return _MeshParticle > 0.5 ? float3(i.uv4.zw, i.ptcA.w) : mul(unity_WorldToObject, float4(i.worldPos, 1)).xyz; }
// The object-space normal for world normal ng (_MeshParticleObj 2: the mesh's own).
float3 CM_ObjNormal(v2f i, float3 ng) { return normalize(_MeshParticle > 0.5 ? float3(i.uv4.zw, i.ptcA.w) : mul(ng, (float3x3)unity_ObjectToWorld)); }
// World point p in object space (_MeshParticleObj 3: the volume decal's box).
float3 CM_WorldToObj(v2f i, float3 p)
{
    if (_MeshParticle < 0.5) return mul(unity_WorldToObject, float4(p, 1)).xyz;
    float3 u0 = normalize(i.worldTangent.xyz), u2 = normalize(i.worldNormal), u1 = cross(u2, u0);
    float3 r = p - i.ptcA.xyz;
    return float3(dot(u0, r), dot(u1, r), dot(u2, r)) * float3(i.uv4.zw, i.ptcA.w);
}
// The object's +Z in world space, normalised (the decal's plane).
float3 CM_ObjZ(v2f i) { return _MeshParticle > 0.5 ? normalize(i.worldNormal) : normalize(mul((float3x3)unity_ObjectToWorld, float3(0, 0, 1))); }

// A GW2 two-channel normal map read raw (x 2 - 1, z rebuilt), as its shaders do.
float3 CM_RawNormal(half2 xy)
{
    float2 n = xy * 2.0 - 1.0;
    return float3(n, sqrt(max(1.0 - dot(n, n), 0.0)));
}

// The tar's extra terms (CM_Surface fills them): its specular colour and the unlit view ramp.
static half3 cm_TarSpecColor = 0;
static half3 cm_TarRamp = 0;

// The void's emissive colour (CM_Surface fills it; see the header): uv0 and the tangent-space view
// vector and normal map in Unity's UV space, worked in GW2's (v down, so their y flips).
static half3 cm_Void = 0;

#define CM_VOID_TEX(tex, g) CM_TEX(tex, float2((g).x, 1.0 - (g).y))

// A void layer's flow lookup and its own UV before the flow (p = scale, flow speed, view depth, flow strength).
float2 CM_VoidFlowUV(float2 uvN, float2 V, float4 p) { return uvN * p.x + float2(0, _Time.y * p.y) - V * p.z; }
float2 CM_VoidUV(float2 uv, float2 V, float4 p, float2 scroll) { return uv * p.x + _Time.y * scroll - V * p.z; }

half _R7VoidNoiseR;   // census r7: the bottom layer's noise channel (GW2CensusR7.cginc)
half3 CM_Void(float2 uv0, float3 viewTS, half3 tn)
{
    float2 uv = float2(uv0.x, 1.0 - uv0.y);
    float3 V = normalize(float3(viewTS.x, -viewTS.y, viewTS.z));
    float3 N = float3(tn.x, -tn.y, tn.z);
    float2 uvN = uv + N.xy * _VoidFresnel.w;
    float f = 1.0 - saturate(dot(V, N));
    float fres = (f > 0 ? pow(f, _VoidFresnel.y) : 0) * (1.0 - _VoidFresnel.x) + _VoidFresnel.x;

    float2 b = CM_VoidUV(uv, V.xy, _VoidBot, _VoidBotScroll.xy)
             + (CM_VOID_TEX(_VoidFlowB, CM_VoidFlowUV(uvN, V.xy, _VoidBot)).xy * 2.0 - 1.0) * _VoidBot.w;
    half3 rainbow = CM_VOID_TEX(_VoidRainbow, b).rgb;
    half4 nb = CM_VOID_TEX(_VoidNoise, b);
    half3 bottom = lerp(rainbow, (_R7VoidNoiseR > 0.5 ? nb.r : nb.g) * 0.172549, 0.888325) * _VoidBotScroll.z;   // census r7: 2602785 reads .r
    float2 m = CM_VoidUV(uv, V.xy, _VoidMid, _VoidMidScroll.xy)
             + (CM_VOID_TEX(_VoidFlow, CM_VoidFlowUV(uvN, V.xy, _VoidMid)).xy * 2.0 - 1.0) * _VoidMid.w;
    half3 col = max(bottom, CM_VOID_TEX(_VoidTendrils, m).rgb * _VoidMidScroll.z);
    float2 tp = CM_VoidUV(uv, V.xy, _VoidTop, _VoidTopScroll.xy)
              + (CM_VOID_TEX(_VoidFlow, CM_VoidFlowUV(uvN, V.xy, _VoidTop)).xy * 2.0 - 1.0) * _VoidTop.w;
    half k = 2.0 * CM_VOID_TEX(_VoidNoise, tp).g * _VoidTopScroll.z;
    col *= k * 0.470588;
    col += col * fres * k * _VoidFresnel.z;
    col = max(col, 0);
    #if !defined(UNITY_COLORSPACE_GAMMA)
        col = GammaToLinearSpace(col);
    #endif
    return col;
}

// Unity world direction -> GW2's (x, y north, z down).
float3 CM_ToGW2(float3 d) { return float3(d.x, d.z, -d.y); }
// The fragment's object-space position as GW2's shaders get it: the mesh's own axes (z down) and GW2 units. A model's import
// holds metres, a map's pieces hold GW2 units under a scaled root: the matrix tells which.
float3 CM_ObjG(v2f i)
{
    float us = max(_UnityScale, 1e-6);
    float3 p = CM_ToGW2(CM_ObjPos(i)), x = float3(unity_ObjectToWorld._m00, unity_ObjectToWorld._m10, unity_ObjectToWorld._m20);
    return dot(x, x) > us ? p / us : p;
}
// GW2's triplanar weights for a normal in GW2 axes.
float3 CM_TriW(float3 n) { float3 w = max((abs(n) - 0.2) * 7, 0); return w / max(w.x + w.y + w.z, 1e-4); }

// The holograph (see the header): its whole colour and alpha, premultiplied, before fog.
half4 CM_Holo(v2f i, float3 viewDir, float3 nMapped)
{
    float unit = _HoloD.z, t = _Time.y, sc = _HoloA.x * 0.001;
    float3 ng = normalize(i.worldNormal);
    float3 n = CM_ToGW2(ng);
    float3 w = max((abs(n) - 0.2) * 7.0, 0);
    w /= max(w.x + w.y + w.z, 1e-5);
    float3 o = CM_ObjG(i);
    float3 p = CM_ToGW2(i.worldPos) * unit;
    float2 cs = float2(t * 0.6, 0);
    float cloud = CM_VOID_TEX(_HoloCloud, o.yz * sc + cs).r * w.x + CM_VOID_TEX(_HoloCloud, o.xz * sc + cs).r * w.y
                + CM_VOID_TEX(_HoloCloud, float2(o.x, -o.y) * sc + cs).r * w.z;
    float c = abs(cloud) > 0 ? pow(abs(cloud), _HoloA.z) : 0;
    float cv = c < 0.5 ? 2.0 * c * _HoloA.z : 1.0 - 2.0 * (1.0 - c) * (1.0 - _HoloA.z);
    float2 ss = float2(0, t * _HoloA.y);
    float3 scan = CM_VOID_TEX(_HoloScan, p.yz * sc + ss).rgb * w.x + CM_VOID_TEX(_HoloScan, p.xz * sc + ss).rgb * w.y
                + CM_VOID_TEX(_HoloScan, float2(p.x, -p.y) * sc + ss).rgb * w.z;
    float ndv = dot(viewDir, ng);
    float ramp = CM_VOID_TEX(_HoloRamp, abs(ndv).xx).r;
    float f = 1.0 - saturate(ndv);
    float f2 = f * f;
    float k = 1.0 - (f2 * f2 * 0.8 + 0.2);
    float3 dye = normalize(max(_HoloColor.rgb, 0.001));
    float3 col = (scan * k * ((f > 0 ? pow(f, 0.892704) : 0) * 0.972103 + 0.027897) + cv) * dye * 4.0;
    float r = 1.0 - saturate(dot(viewDir, nMapped));
    r = r > 0 ? pow(r, _HoloD.y) : 0;
    float rim = clamp(max(1.0 - r, 0) * (f > 0 ? pow(f, _HoloD.x) : 0) * _HoloC.w, 0, 0.9);
    float3 org = CM_ObjOrigin(i);
    float2 d = (mul(UNITY_MATRIX_V, float4(org, 1)).xy - mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xy) * unit;
    float2 fl = CM_VOID_TEX(_HoloFlow, d * _HoloC.x + float2(0, t * _HoloC.y)).xy * 2.0 - 1.0;
    float det = CM_VOID_TEX(_HoloDetail, d * _HoloB.x + float2(0, t * _HoloB.y) + fl * 0.1).r * _HoloB.z;
    float2 uvG = float2(i.uv01.x, 1.0 - i.uv01.y);
    float hex = CM_VOID_TEX(_HoloHex, uvG + fl * 0.1).r * _HoloB.w;
    float pd = lerp(det, hex, hex) * ramp * c * _HoloC.z;
    float a = lerp(pd, rim, rim);
    float4 h = lerp(float4(dye * dye * k * 0.55, 0), float4(col, a), a);
    h.rgb *= dye;
    h *= _HoloA.w;
    h.a = saturate(h.a);
    // GW2 draws it into a gamma-space target that clips each channel at 1, so its hot orange core
    // reads yellow; clipped before going linear, or the red runs away from the green
    h.rgb = saturate(max(h.rgb, 0) * h.a);
    #if !defined(UNITY_COLORSPACE_GAMMA)
        h.rgb = GammaToLinearSpace(h.rgb);
    #endif
    return h;
}

// GW2's shader dyes (a cape, a mount: AMAT 3023820 ps 11, 3023822 ps 68): the dyemask's RGBA weigh
// dye channels 1-4, each three affine rows (hsmnt*) on the 0..1 gamma colour; where the mask's sum is
// under 1 the undyed colour shows through
half3 CM_DyeRows(half3 c, float4 r, float4 g, float4 b) { float4 v = float4(c, 1); return half3(dot(r, v), dot(g, v), dot(b, v)); }
half3 CM_Dye(half3 lin, float4 uv01, float4 uv23)
{
    half4 k = CM_TEX(_DyeMask, CM_PickUV(uv01, uv23, _DyeMaskUV));
    half3 c = lin;
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = LinearToGammaSpace(lin);
    #endif
    half sum = k.r + k.g + k.b + k.a;
    if (sum <= 0) return lin;
    half3 d = (CM_DyeRows(c, _Dye1R, _Dye1G, _Dye1B) * k.r + CM_DyeRows(c, _Dye2R, _Dye2G, _Dye2B) * k.g
             + CM_DyeRows(c, _Dye3R, _Dye3G, _Dye3B) * k.b + CM_DyeRows(c, _Dye4R, _Dye4G, _Dye4B) * k.a) / sum;
    c = saturate(lerp(d, c, 1.0 - min(sum, 1.0)));
    #if !defined(UNITY_COLORSPACE_GAMMA)
        c = GammaToLinearSpace(c);
    #endif
    return c;
}
#include "GW2CensusR4.cginc"   // census r4 (batches 26-31): dye forms, ripple-on-lit


#include "GW2CensusR7.cginc"   // census round r7 (batches 44-49)

// The fire of a mesh (CM_FireCore with its UV sets and vertex colour).
half4 CM_Fire(v2f i, float3 n)
{
    cm_FireNV = min(abs(dot(normalize(n), normalize(_WorldSpaceCameraPos - i.worldPos))), 1);
    return CM_FireCore(i.uv01, i.uv23, i.color, n);
}

#include "GW2CensusR6.cginc"   // census r6 (batches 38-43): projector, sun wrap, hair, ice, scan holo

CMSurface CM_Surface(v2f i, float facing, float3 viewDir)
{
    CMSurface s;
    float3 n = normalize(i.worldNormal);
    float3 t = i.worldTangent.xyz;
    t = dot(t, t) > 1e-8 ? normalize(t) : float3(0, 0, 0);  // a mesh without tangents keeps its normal
    float3 b = cross(n, t) * i.worldTangent.w;
    float2 viewTS = float2(dot(t, viewDir), dot(b, viewDir));

    half3 tn = half3(0, 0, 1);
    if (_UseNormalMap > 0.5)
    {
        float2 nuv = CM_PickUV(i.uv01, i.uv23, _BumpMapUV) + _BumpMapOffset.xy;   // GW2's uvAnims (499261's vines)
        if (_PerturbNormal > 0.5) nuv += CM_Perturb(i.uv01, i.uv23) * _BasePtrb;
        // GW2 189632 reads an RGB normal map raw (x 2 - 1, normalised); the export ships it as data.
        tn = _BumpMapRawRGB > 0.5 ? normalize(CM_TEX(_BumpMap, nuv).rgb * 2.0 - 1.0) : UnpackScaleNormal(CM_TEX(_BumpMap, nuv), _BumpScale);
    }
    if (_UseVoid > 0.5) cm_Void = CM_Void(i.uv01.xy, float3(viewTS, dot(n, viewDir)), tn);
    if (_UseFlow > 0.5)
    {
        float2 fuv = (i.uv01.xy + float2(_Time.y * _Flow.w, 0)) * _Flow.x;
        float k = pow(abs(i.color.r), _Flow.z) * _Flow.y;
        cm_FlowOffset = (CM_TEX(_FlowTex, fuv).xy * 2.0 - 1.0) * k;
    }
    half4 base;
    if (_UseTar > 0.5)
    {
        // GW2 435467 (see the header): whiteout blend of the normal and the add-normal, toward the
        // ramp-normal by the mask; the diffuse perturbed by that normal.
        float3 n1 = UnpackNormal(CM_TEX(_BumpMap, CM_PickUV(i.uv01, i.uv23, _BumpMapUV)));
        float3 n2 = CM_RawNormal(CM_TEX(_TarAddNormal, CM_PickUV5(i, _TarAddNormalUV)).xy);
        float3 nb = n1 + n2;
        nb = nb * (nb.z / max(dot(nb, nb), 1e-5)) * 2.0 - float3(0, 0, 1);
        float3 n3 = CM_RawNormal(CM_TEX(_TarRampNormal, CM_PickUV5(i, _TarRampNormalUV)).xy);
        half mask = CM_TEX(_TarMask, CM_PickUV5(i, _TarMaskUV)).g;
        float3 nl = nb + mask * (n3 - nb);
        tn = normalize(nl);
        float2 duv = CM_PickUV(i.uv01, i.uv23, _MainTexUV) + nl.xy * mask * _TarDifPtrb;
        base = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(duv, _MainTex)) * _Color;
        half3 mod = CM_TEX(_DetailMod, CM_PickUV(i.uv01, i.uv23, _DetailModUV)).rgb * unity_ColorSpaceDouble.rgb;
        half specMask = saturate((base.a - 0.5) * 2.0);
        base.rgb *= mod;
        float3 nw = normalize(tn.x * t + tn.y * b + tn.z * n);
        half3 ramp = CM_TEX(_TarRamp, float2(dot(viewDir, nw), mask + _TarVOffset)).rgb * mask;
        cm_TarRamp = ramp * base.rgb * unity_ColorSpaceDouble.rgb;
        cm_TarSpecColor = lerp(_TarSpec.rgb * specMask, 0.3, mask) * unity_ColorSpaceDouble.rgb;
        base.a = 1;
    }
    else if (_UseFire > 0.5)
    {
        base = CM_Fire(i, n) * CM_SoftFade(i.screenPos);
        base.a = saturate(base.a);   // GW2's UNORM target clamps 1.8 K / premult > 1
    }
    else
    {
        if (_UseColorLayers > 0.5) cm_LayerUp = normalize(tn.x * t + tn.y * b + tn.z * n).y * facing;   // s.normal below
        base = CM_Colour(i.uv01, i.uv23, viewTS, tn.xy);
    }
    if (_UseDye > 0.5 && _R4DyeForm < 899.5) base.rgb = _R4DyeForm >= 400 && _R4DyeForm < 500 ? CM_R4Dye(base.rgb, i.uv01, i.uv23) : CM_Dye(base.rgb, i.uv01, i.uv23);   // census phase 3: 900+ dye after the light
    if (_UseVertexColor > 0.5) base *= i.color;
    if (_IgnoreBaseAlpha > 0.5) base.a = 1;   // GW2 189632: the alpha is its mask's R alone
    half flowAlpha = 1;
    if (_UseFlow > 0.5)
    {
        flowAlpha = CM_Smooth01(saturate((base.a - i.color.g) / max(i.color.b - i.color.g, 1e-4))) * i.color.a;
        flowAlpha *= CM_SoftFade(i.screenPos);
        half t = CM_Smooth01(saturate((flowAlpha - _FlowStep.x) / max(_FlowStep.y - _FlowStep.x, 1e-4)));
        base.rgb *= lerp(_FlowStart.rgb, _FlowEnd.rgb, t) * unity_ColorSpaceDouble.rgb;
        if (_FlowPremul > 0.5) base.rgb *= base.a;
        base.a = flowAlpha;
    }
    if (_UseRamp > 0.5 && _RampRGBA > 0.5) { float r_ = saturate(abs(dot(n, viewDir))); base *= CM_TEX_CLAMP(_RampTex, float2(r_, 1 - r_)); }   // GW2 v down
    CM_Cutout(i.uv01, i.uv23);
    s.albedo = base.rgb;
    if (_R7Void > 0.5) CensusR7VoidSurface(i, viewDir, s.albedo);   // census r7 (GW2CensusR7.cginc)
    s.baseAlpha = base.a;
    s.alpha = (_UseFlow > 0.5 || _UseFire > 0.5) ? base.a : CM_Alpha(base.a, i.uv01, i.uv23, abs(dot(n, viewDir))) * CM_SoftFade(i.screenPos);
    if (_R4Rip >= 400 && _R4Rip < 500) CM_R4RippleSurface(i, viewDir, base.a);   // census r4: ripple-on-lit clip + emission
    if (_AlphaTest > 0.5) clip(s.alpha - _Cutoff);

    if (_UseNormalMap > 0.5 || _UseTar > 0.5) n = normalize(tn.x * t + tn.y * b + tn.z * n);
    s.normal = n * facing;  // two-sided (Cull Off) back faces

    half4 p = half4(1, 1, 1, 1);
    if (_UsePacked > 0.5) p = CM_TEX(_PackedMap, CM_PickUV(i.uv01, i.uv23, _PackedMapUV));
    s.metallic = saturate(p.r * _Metallic);
    s.smoothness = saturate(p.g * _Glossiness);
    if (_R5HiRes > 0.5) s.smoothness = CensusR5HiResSmoothness(p.g);   // census r5: B35-HR (GW2CensusR5.cginc)
    s.reflMask = p.b;
    s.specMask = p.a;
    if (cm_DecalSpec >= 0) s.specMask = cm_DecalSpec;   // GW2 69887's decal-blended gloss
    if (_UseColorLayers > 0.5) s.specMask = s.specMask * cm_LayerShineMul + cm_LayerShineAdd;   // a decal's, a projector's own shine
    if (cm_DecalReflW >= 0) s.reflMask = lerp(s.reflMask, cm_DecalSpec * _InteriorAddRefl, cm_DecalReflW);   // GW2 74575: gloss x envcp.w
    s.specMask *= CensusR5HiResSpec(p.g);   // census phase 3: B52-PBR's gloss gate (1 unless _R5HiRes 2)
    if (_UseTar > 0.5)
    {
        // GW2's specular power speccp.w as a smoothness (Unity's rule: power n = 2 / roughness^4 - 2).
        s.metallic = 0;
        s.smoothness = 1.0 - sqrt(sqrt(2.0 / (max(_TarSpec.w, 0) + 2.0)));
        s.reflMask = 0;
        s.specMask = 1;
    }
    CensusR6Surface(i, s);   // census r6
    return s;
}

// The diffuse and specular colours, and the alpha written (premultiplied when asked).
half3 CM_Colours(CMSurface s, out half3 specColor, out half oneMinusReflectivity, out half outAlpha)
{
    half3 diffColor = DiffuseAndSpecularFromMetallic(s.albedo, s.metallic, specColor, oneMinusReflectivity);
    specColor *= s.specMask * _SpecularTint.rgb * _SpecularStrength;
    if (_UseTar > 0.5)
    {
        diffColor = s.albedo;
        specColor = cm_TarSpecColor;
        oneMinusReflectivity = 1;
    }
    outAlpha = s.alpha;
    if (_AlphaPremultiply > 0.5)
    {
        // As Standard's _ALPHAPREMULTIPLY_ON: diffuse fades with alpha, reflections stay.
        diffColor *= s.alpha;
        outAlpha = 1 - oneMinusReflectivity + s.alpha * oneMinusReflectivity;
    }
    return diffColor;
}

#endif

#if defined(CM_PASS_FORWARDBASE)

half3 CM_Probe(float3 dir)
{
    half4 p = UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, dir, 0);
    return DecodeHDR(p, unity_SpecCube0_HDR);
}

// One of the water's cubes at a GW2-space direction (the probe without them).
half3 CM_WaterCube(bool reflectCube, float3 g)
{
    half3 c = CM_Probe(float3(g.x, -g.z, g.y));
    if (_UseWaterCubes > 0.5)
        c = reflectCube ? UNITY_SAMPLE_TEXCUBE_SAMPLER(_ReflCube, _trilinear_repeat, g).rgb
                        : UNITY_SAMPLE_TEXCUBE_SAMPLER(_ProjCube, _trilinear_repeat, g).rgb;
    return c;
}

// GW2 3121604's stylised water (see the header).
half3 CM_Water(v2f i, float3 n, float3 v)
{
    float t = _Time.y;
    float3 inc = -v;
    float3 rdir = CM_ToGW2(refract(inc, n, 0.8));
    float f0 = frac(t * 0.5 + 0.5), f1 = frac(t * 0.5);
    half3 a = CM_WaterCube(false, rdir + float3(0, f0, -0.5 * f0));
    half3 b = CM_WaterCube(false, rdir + float3(0, f1, -0.5 * f1));
    half3 col = lerp(b, a, abs(f1 * 2.0 - 1.0));
    float ndv = saturate(dot(n, v));
    float e1 = CM_Smooth01(saturate((ndv - _WaterFalloff.x) / max(_WaterFalloff.y - _WaterFalloff.x, 1e-4)));
    float e2 = CM_Smooth01(saturate((ndv - _WaterFalloff.z) / max(_WaterFalloff.w - _WaterFalloff.z, 1e-4)));
    col = lerp(col, _WaterEdge.rgb * e1, CM_Smooth01(saturate((1.0 - ndv) * 0.769231)));
    col += CM_WaterCube(true, CM_ToGW2(reflect(inc, n))) * half3(0.2, 0.3, 1.0);
    // Triplanar caustics in GW2 units.
    float3 p = i.worldPos / max(_UnityScale, 1e-6);
    float3 w = max((abs(n) - 0.2) * 7.0, 0);
    w /= max(w.x + w.y + w.z, 1e-4);
    float2 sxy = t * _ScrollSpeed.xy, szw = t * _ScrollSpeed.zw;
    float2 flow = CM_TEX(_FlowTex, p.zy * _FlowScale + szw).xy * w.x + CM_TEX(_FlowTex, p.xz * _FlowScale + szw).xy * w.y +
                  CM_TEX(_FlowTex, p.xy * _FlowScale + szw).xy * w.z;
    float2 o = sxy + flow * _FlowStrength;
    half3 caus = UNITY_SAMPLE_TEX2D(_MainTex, p.zy * _CausScale + o).rgb * w.x + UNITY_SAMPLE_TEX2D(_MainTex, p.xz * _CausScale + o).rgb * w.y +
                 UNITY_SAMPLE_TEX2D(_MainTex, p.xy * _CausScale + o).rgb * w.z;
    return col + caus * e2 * _WaveColor.rgb;
}

#include "GW2CensusR3.cginc"   // census r3 (batches 21-25): _CxMode / _VdMode 300-399
#include "GW2CensusR5Mesh.cginc"   // census round r5: mesh modes 500-599
#include "GW2CensusR8.cginc"   // census r8 (batches 50-55): _CxMode 800-899
#include "GW2CensusR2.cginc"   // census round r2 (batches 16-20): _CxMode 200-299

// Nesting groups (2026-11-08). fxc inlines every function, so a run of `if (...) { ...; return x; }` blocks inside one (fragBaseInner
// is inlined into fragBase, the census functions into it) nests one flow-control level per block. With all census rounds merged the
// worst forward path reached d3d11's limit of 64 nested levels, and wiring r2's mesh dye made the compiler process overflow its
// stack (fxc 0xC00000FD; Unity "Internal error communicating with the shader compiler process"). The "nesting group" ifs here
// and in the census cgincs each wrap a run of such blocks in the exact union of their conditions (an OR of the _Use flags, the last
// `_CxMode < N` of a sorted chain, the hull of closed ranges), so nothing runs that did not run before and the maths is unchanged;
// the worst forward variant went from 64 levels (capped) / 52 temps to 21 / 36. A new mode goes inside its chain's last group
// (raise that group's bound) or in a new group after it, never as a long run of top-level blocks.
half4 fragBaseInner(v2f i, fixed facing)
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    cm_PlantTint = i.plantTint;
    if (_CxLoadIn > 0.5)
    {
        // 1764156 (census batch 06, ps read 2026-11-07): GW2's world-triplanar "load-in" dissolve on a lit prop: discard where
        // loadopt.x N < 0.5, N = the clouds map (t5, _DissolveTex .r) triplanar at 0.2 GW2 world units + 0.6 t on u. loadopt rests at
        // 0 (the whole prop hidden) and the clips raise it (_CxH.x; UNPROVEN direction, as the spec)
        float3 Pl = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / max(_UnityScale, 1e-6) * 0.2;
        float3 Nl = normalize(i.worldNormal);
        float3 wl = max((abs(float3(Nl.x, Nl.z, -Nl.y)) - 0.2) * 7, 0);
        wl /= max(wl.x + wl.y + wl.z, 1e-4);
        float sl = 0.6 * _Time.y;
        half Nn = CM_TEX(_DissolveTex, float2(Pl.y + sl, 1 - Pl.z)).r * wl.x + CM_TEX(_DissolveTex, float2(Pl.x + sl, 1 - Pl.z)).r * wl.y
                + CM_TEX(_DissolveTex, float2(Pl.x + sl, 1 + Pl.y)).r * wl.z;
        clip(_CxH.x * Nn - 0.5);
    }
    float3 viewDir = normalize(UnityWorldSpaceViewDir(i.worldPos));
    CMSurface s = CM_Surface(i, facing > 0 ? 1.0 : -1.0, viewDir);
    fixed4 fogColor = _AdditiveFog > 0.5 ? fixed4(0, 0, 0, 0) : unity_FogColor;
    if (_UseFogNeutral > 0.5) fogColor = fixed4(_FogNeutral.xxx, 1);

    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
    if (_UseEnvCube > 0.5 || _UseBumpShade > 0.5 || _UseHolo > 0.5 || _UseTwirl > 0.5 || _UseLitSheen > 0.5 || _UseProjFlow > 0.5)
    {
        if (_UseEnvCube > 0.5)
        {
            float3 g = CM_ToGW2(-viewDir) - 0.03 * CM_TEX(_PerturbTex, CM_PickUV(i.uv01, i.uv23, _PerturbUV)).rgb;
            half4 e = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, g);
            half3 ec = e.rgb / max(e.a, 1e-4);
            half4 ecol = half4(ec * ec, 1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, ecol, fogColor);
            return ecol;
        }
        if (_UseBumpShade > 0.5)
        {
            float3 L = _WorldSpaceLightPos0.xyz;   // the main directional light (0 without one: no change)
            float3 ng = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
            float3 tg = i.worldTangent.xyz;
            tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(0, 0, 0);
            float3 bt = cross(ng, tg) * i.worldTangent.w;
            float2 nxy = CM_TEX(_BumpMap, CM_PickUV(i.uv01, i.uv23, _BumpMapUV)).rg * 2.0 - 1.0;
            float3 nm = normalize(nxy.x * tg + nxy.y * bt + sqrt(saturate(1.0 - dot(nxy, nxy))) * ng);
            half d = dot(L, nm) - dot(L, ng);
            half3 rgb = d.xxx;
            if (_UseBumpShadeTex > 0.5)
            {
                half3 t = CM_TEX(_BumpShadeTex, CM_PickUV(i.uv01, i.uv23, _BumpShadeUV)).rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    t = LinearToGammaSpace(t);
                #endif
                rgb *= 2.0 * t * _BumpShadeOpacity;
            }
            half4 b = half4(saturate(rgb + 0.5), saturate(d + 0.5));
            UNITY_APPLY_FOG_COLOR(i.fogCoord, b, fogColor);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                // 2x multiply: GW2 scales the gamma-space target by 2b; linear needs (2b)^2.2.
                b.rgb = 0.5 * GammaToLinearSpace(2.0 * b.rgb);
            #endif
            return b;
        }
        if (_UseHolo > 0.5)
        {
            half4 h = _R6HoloMode > 599.5 ? CensusR6Holo(i, viewDir, s) : CM_Holo(i, viewDir, s.normal);   // census r6: 1709900 variants
            h.rgb += CM_DissolveEdge(i.uv01, i.uv23);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, h, fixed4(0, 0, 0, 0));
            return h;
        }
        if (_UseTwirl > 0.5)
        {
            // GW2 55051 (see the header), in gamma space as GW2 works.
            half3 r = CM_TEX(_TwirlRamp, CM_PickUV(i.uv01, i.uv23, _TwirlRampUV)).rgb;
            half3 c = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _MainTexUV), _MainTex)).rgb;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                r = LinearToGammaSpace(r);
                c = LinearToGammaSpace(c);
            #endif
            half3 a = _TwirlTexMult * r - c;
            if (_TwirlRemap < 0.5) clip(a.r - _Cutoff);
            half3 col = _TwirlColLow.rgb * saturate(1.0 - a) + a * _TwirlColHi.rgb;
            // 1009488 (census batch 03, ps read 2026-11-07): the remap's weight x soft(depfade) (_SoftFade, _DepDist)
            half twk = saturate(a.r) * (_TwirlRemap > 0.5 ? CM_SoftFade(i.screenPos) : 1);
            if (_TwirlRemap > 0.5) col = saturate(col) * twk;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                col = GammaToLinearSpace(max(col, 0));
            #endif
            return half4(col, twk);
        }
        if (_UseLitSheen > 0.5)
        {
            // GW2 56081 (see the header), in gamma
            float3 n = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
            float3 L = _WorldSpaceLightPos0.xyz;
            L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
            half d = saturate(dot(n, normalize(viewDir + L)));
            half3 sun = _LightColor0.rgb;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                sun = LinearToGammaSpace(sun);
            #endif
            half3 A = saturate(pow(max(abs(d + _LsLobeA.x), 1e-5), _LsLobeA.y) * sun) * _LsLobeA.z
                    + saturate(pow(max(abs(d + _LsLobeB.x), 1e-5), _LsLobeB.y) * sun) * _LsLobeB.z;
            half4 R = CM_TEX_CLAMP(_RampTex, CM_NN(abs(dot(n, viewDir))));
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T.rgb = LinearToGammaSpace(T.rgb);
            #endif
            half a = (_LsSpecmod * saturate(A.r) + saturate(T.a * R.r + T.r)) * _LsDiffade.x;
            clip(a - _Cutoff);
            half3 e = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, reflect(-viewDir, n), 0), unity_SpecCube0_HDR);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                e = LinearToGammaSpace(max(e, 0));
            #endif
            half4 o = half4(saturate(A + T.rgb + R.a * e + saturate((e - 0.85) * 3)), a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(o.rgb);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_UseProjFlow > 0.5)
        {
            // GW2 1764470 (see the header), in gamma and GW2 units
            float t = _Time.y, us = max(_UnityScale, 1e-6);
            float2 ug = float2(i.uv01.x, 1 - i.uv01.y);
            float2 ua = ug * 0.5 + frac(t * float2(0.05, -0.01));
            float2 ub = ug * float2(-0.4, 0.6) + frac(0.05 * t);
            float2 na = CM_TEX(_PerturbTex, float2(ua.x, 1 - ua.y)).rg * 2 - 1;
            float2 nb = CM_TEX(_PerturbTex, float2(ub.x, 1 - ub.y)).rg * 2 - 1;
            float3 s = float3(na, sqrt(saturate(1 - dot(na, na)))) + float3(nb, sqrt(saturate(1 - dot(nb, nb))));
            float3 vg = CM_ToGW2(viewDir);
            float3 cd = 20 * s - 2 * dot(20 * s, vg) * vg;
            half4 ce = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, cd);
            half kx = ce.x / max(ce.w, 1e-4);
            half k = kx * kx;
            float3 vp = UnityWorldToViewPos(i.worldPos);
            float3 vo = UnityWorldToViewPos(CM_ObjOrigin(i));
            float2 p = (vo.xy - vp.xy) / us * _PfMacro.xy + 0.5;
            float2 fu = p + frac(0.15 * t);
            float2 f = CM_TEX(_SfFlow, float2(fu.x, 1 - fu.y)).rg;
            float2 pu = p + frac(t * _PfMacro.zw) + lerp(f, p, 0.3);
            half P = saturate(1.25 * CM_TEX(_SfTile, float2(pu.x, 1 - pu.y)).a);
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T.rgb = LinearToGammaSpace(T.rgb);
            #endif
            float3 ng = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
            float3 tg = i.worldTangent.xyz;
            tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
            float3 bt = cross(ng, tg) * i.worldTangent.w;
            float3 vt = float3(dot(viewDir, tg), -dot(viewDir, bt), dot(viewDir, ng));   // GW2's v runs down
            float rx = saturate((1 - dot(normalize(s + float3(0, 0, 1)), vt)) * 0.5);
            half rim = rx * rx * (3 - 2 * rx);
            half4 C = k * half4(0.6, 0.721569, 1, 1) + rim * half4(0.6, 0.7, 1.25, 1);
            half fade = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                fade = saturate((scene - i.screenPos.z) / us * 0.083333);
                fade = fade * fade * (3 - 2 * fade);
            }
            half m = (P * P * (3 - 2 * P) + 0.721569 * k) * T.a * fade * _PfOpacity.x;
            clip(m * C.a - _Cutoff);
            half4 o = half4(C.rgb * (0.5 + 0.5 * T.rgb), m * C.a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
    if (_UseShieldDome > 0.5 || _UseBlendScroll > 0.5 || _UseStepMask > 0.5 || _UseScreenFire > 0.5 || _UseFlowStep > 0.5 || _UseRipple > 0.5)
    {
        if (_UseShieldDome > 0.5)
        {
            // GW2 1633567 (see the header), in gamma; Unity's tangent frame for N.V (both y flips cancel)
            float t = _Time.y;
            float2 g = float2(i.uv01.x, 1 - i.uv01.y);
            float2 nu = g * _SdNscr.zw + frac(t * _SdNscr.xy);
            float3 nt = UnpackNormal(CM_TEX(_BumpMap, float2(nu.x, 1 - nu.y)));
            float3 n2 = lerp(nt, float3(0, 0, 1), 0.2);
            float2 gd = g + float2(nt.x, -nt.y) * 0.05;   // GW2's raw y is Unity's flipped
            float3 ng = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
            float3 tg = i.worldTangent.xyz;
            tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
            float3 bt = cross(ng, tg) * i.worldTangent.w;
            float f = abs(dot(n2, float3(dot(viewDir, tg), dot(viewDir, bt), dot(viewDir, ng))));
            half g1 = CM_Smooth01(saturate((f - _SdDotfal.x) / (_SdDotfal.y - _SdDotfal.x)));
            half g2 = CM_Smooth01(saturate((f - _SdDotfal.z) / (_SdDotfal.w - _SdDotfal.z)));
            half d = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                d = CM_Smooth01(saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_SdDepth.x, 1e-4)));
            }
            half s1 = CM_Smooth01(saturate((d - _SdDeptfal.z) / (_SdDeptfal.w - _SdDeptfal.z)));
            half s2 = CM_Smooth01(saturate((d - _SdDeptfal.x) / (_SdDeptfal.y - _SdDeptfal.x)));
            half a = CM_TEX(_MaskTex, i.uv01.xy).r * g2 * s2 * (g1 + s1);
            clip(_SdTint.w * a - _Cutoff);
            float2 u1 = _SdUvtile.xy * gd + frac(t * _SdFscr.xy), u2 = _SdUvtile.xy * gd + frac(t * _SdFscr.zw);
            half3 A = UNITY_SAMPLE_TEX2D(_MainTex, float2(u1.x, 1 - u1.y)).rgb, B = UNITY_SAMPLE_TEX2D(_MainTex, float2(u2.x, 1 - u2.y)).rgb;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                A = LinearToGammaSpace(A); B = LinearToGammaSpace(B);
            #endif
            half4 o = half4((A * B + (g1 + s1) * _SdEdge.rgb) * _SdTint.rgb, a * _SdTint.w);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseBlendScroll > 0.5)
        {
            // GW2 1761021 (see the header), in gamma
            float c = _BsScroll.x;
            float2 g = float2(i.uv01.x, 1 - i.uv01.y);
            float2 u1 = g * _BsBlnA.xy + c * _BsBlnA.zw, u2 = g * _BsBlnB.xy + c * _BsBlnB.zw;
            half4 M1 = UNITY_SAMPLE_TEX2D(_MainTex, float2(u1.x, 1 - u1.y)), M2 = UNITY_SAMPLE_TEX2D(_MainTex, float2(u2.x, 1 - u2.y));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                M1.x = LinearToGammaSpace(M1.xxx).x; M2.x = LinearToGammaSpace(M2.xxx).x;
            #endif
            half mx = M1.x * M2.x, mw = M1.w * M2.w;
            float2 s1 = g * _SlUvA.xy + c * _SlUvA.zw, s2 = g * _SlUvB.xy + c * _SlUvB.zw;
            half4 A = CM_TEX(_SlScroll, float2(s1.x, 1 - s1.y)) + CM_TEX(_SlScroll, float2(s2.x, 1 - s2.y));
            half4 C = lerp(A * _SlColorA, _SlColorB, mx);
            float f = abs(dot(normalize(i.worldNormal), viewDir));
            half s = saturate((f - _BsFalloff.x) / max(_BsFalloff.y - _BsFalloff.x, 1e-4));
            half fade = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                fade = CM_Smooth01(saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) * 0.058824));
            }
            half a = mw * CM_Smooth01(s) * fade * C.a;
            half4 o = half4(a * C.rgb, a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseStepMask > 0.5)
        {
            // GW2 43744 (see the header), in gamma
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T.rgb = LinearToGammaSpace(T.rgb);
            #endif
            // census batch 06 (ps read 2026-11-07): _StepMaskSrc 0 mask.r T.a (43744 / 53318 / 43013 / 58370), 1 T.a + mask.r w - 1 offset
            // (55156 / 711483), 2 T.a lerp(M2.r, 1, mask.r) with w = vc.a, k = vc.r fadedif (57059; M2 _LayerTex... the _VdTex slot), 3 lum(T)
            // (1010435), 4 lum(T mask.rgb) (23482); _StepMaskOut 0 straight + clip, 1 premultiplied (no clip), 2 opaque cut 0.5
            half4 mk = CM_TEX(_MaskTex, CM_PickUV(i.uv01, i.uv23, _MaskUV));
            half m = mk.r * T.a;
            half w = _StepCol.w, kk = _StepCol.x;
            if (_StepMaskSrc > 0.5 && _StepMaskSrc < 1.5) m = T.a + mk.r * w - 1 + (1 - w);   // s (src + w - 1): src + w - 1 = T.a + mask.r w - 1
            else if (_StepMaskSrc > 1.5 && _StepMaskSrc < 2.5)
            {
                half4 vcs = i.color;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    vcs.rgb = LinearToGammaSpace(vcs.rgb);
                #endif
                m = T.a * lerp(CM_TEX(_VdTex, i.uv01.xy).r, 1, mk.r);
                w = vcs.a;
                kk = vcs.r * _AlphaScale;
            }
            else if (_StepMaskSrc > 2.5 && _StepMaskSrc < 3.5) m = dot(T.rgb, half3(0.3, 0.59, 0.11));
            else if (_StepMaskSrc > 4.5)
            {
                // GW2 841306 (ps 23, read 2026-11-10; One / InvSrcAlpha): T at duv + (perturb((uv1 + difptrb.yz t) difptrb.x) x 2 - 1)
                // x difptrb.w; w = vc.a; a = lerp(step(lum T), step(T.a), T.a) x diffade; rgb x vc x 2, premultiplied; x soft(depth
                // over P.x P.y x depptrb.w x depdist, P = perturb((uvD + depptrb.yz t) depptrb.x)) ^ deppow. 3707542: duv = uv0
                // difscrl.xy + difscrl.zw t (841306: uv0). GW2's v runs down: every v scroll and the v offset flip sign here.
                // _PerturbScroll = (scroll u, scroll v, scale, -), _SmDif = (scale u, scale v, scroll u, scroll v), _SmDep = (scale,
                // scroll u, scroll v, uv set); all already flipped by the importer.
                float tt = _Time.y;
                float2 puv = (CM_PickUV(i.uv01, i.uv23, _PerturbUV) + frac(_PerturbScroll.xy * tt)) * _PerturbScroll.z;
                half4 pt = CM_TEX(_PerturbTex, puv);
                float2 duv = i.uv01.xy * _SmDif.xy + frac(_SmDif.zw * tt);
                T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX((duv + (pt.xy * 2 - 1) * float2(1, -1) * _BasePtrb), _MainTex));
                half4 pd = CM_TEX(_PerturbTex, (CM_PickUV(i.uv01, i.uv23, _SmDep.w) + frac(_SmDep.yz * tt)) * _SmDep.x);
                half4 vcs = i.color;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    T.rgb = LinearToGammaSpace(T.rgb);
                    vcs.rgb = LinearToGammaSpace(vcs.rgb);
                #endif
                half sm = max(1.0 - _StepMin, 1e-4);
                // _SmLift (castlemist's, 2026-11-10): + the stored vertex alpha (0.25 / 0 on Comosus Isle's ley lines, which GW2
                // shows bright: the engine's runtime input is not in the export); 0 = GW2's formula as read
                half wv = saturate(vcs.a + _SmLift * (vcs.a > 0.01 ? 1.0 : 0.33));   // the alpha-0 (orange / magenta) strips: faint fringes
                half sL = CM_Smooth01(saturate(_StepMin * (dot(T.rgb, half3(0.3, 0.59, 0.11)) + wv - 1.0) / sm));
                half sA = CM_Smooth01(saturate(_StepMin * (T.a + wv - 1.0) / sm));
                half a5 = lerp(sL, sA, T.a) * _AlphaScale;
                half f5 = 1;
                if (_CameraDepthTexture_TexelSize.z > 16)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                    f5 = pow(CM_Smooth01(saturate((scene - i.screenPos.z) / max(pd.x * pd.y * _DepDist, 1e-4))), max(_DepPow, 1e-3));
                }
                half4 o5 = half4(CM_VdL(saturate(T.rgb * vcs.rgb * 2)) * a5 * f5, T.a * a5 * f5);
                if (_SmLift > 0.001)
                {
                    // castlemist's ley lines (2026-11-10, matched to the user's in-game video of Comosus Isle): thin jagged cyan
                    // lightning (the cyan strips' atlas rows) in a soft wide blue haze (the deep-blue strips' streak row), faint green /
                    // pink fringes (the orange / magenta strips), and the bolts flicker: GW2's step dissolve (the vertex-alpha input,
                    // driven by the on clip in game) rises and falls per line on its own phase, the reveal travelling along the line.
                    // A line is a chain of 2.5-7.6 m segments each mapping the same atlas slice; LeyStrips chains them and bakes uv3 =
                    // (u run along the whole line, 2 + the line's run), read here instead of uv0's u (GW2's stretch, no repeats).
                    float run = i.uv01.x, len = 0;
                    bool baked = i.uv23.w > 1.5;
                    if (baked) { run = i.uv23.z; len = i.uv23.w - 2.0; }
                    float2 fuv = float2(run, i.uv01.y) + (pt.xy * 2 - 1) * float2(1, -1) * max(_BasePtrb, 0.03);
                    half4 F = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(fuv, _MainTex));
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        F.rgb = LinearToGammaSpace(F.rgb);
                    #endif
                    half lum = dot(F.rgb, half3(0.3, 0.59, 0.11));
                    // the vertex colours as stored (GW2's raw values; vcs is gamma-converted for the as-read formula, which over-brightens
                    // them here: cyan went white, the deep-blue body was not recognised)
                    half4 vr = i.color;
                    bool body = vr.b > 0.05 && vr.r + vr.g < 0.12;
                    // the line's dissolve input w: a ~3.5 s cycle per line (phase from the prop's origin and the line's length),
                    // rising fast, holding, then falling; the front travels along the line
                    float3 org = float3(unity_ObjectToWorld._m03, unity_ObjectToWorld._m13, unity_ObjectToWorld._m23);
                    float ph = frac(sin(dot(org, float3(12.9898, 78.233, 37.719)) + len * 91.7) * 43758.5453);
                    float cyc = frac(tt / max(_LeyCycle, 0.1) + ph - run * 0.6);
                    half w = smoothstep(0.0, 0.12, cyc) * (1.0 - smoothstep(0.45, 0.8, cyc));
                    // GW2's step at that w (StepMin = sharpness), on the texture's alpha (lightning) or luminance (alpha-0 rows)
                    half sm = max(1.0 - _StepMin, 1e-4);
                    half src = F.a > 0.01 ? F.a : lum;
                    half aF = CM_Smooth01(saturate(_StepMin * (src + w - 1.0) / sm));
                    if (body) aF = smoothstep(0.02, 0.6, lum) * (0.35 + 0.65 * w) * _LeyBody;   // the haze stays faintly, swelling with the bolt
                    half on = vr.a > 0.01 ? 1.0 : (vr.g > vr.r ? 0.9 : _LeyFringe);    // 3124258's teal on; orange / magenta fringes
                    on *= _SmLift / 0.75;
                    half tp = baked ? smoothstep(0.0, 0.04, run) * smoothstep(len, len - 0.04, run) : 1;
                    half3 tint = body ? half3(0.12, 0.35, 1.0) : vr.rgb * _LeyLine;
                    half k = aF * on * tp * f5 * _AlphaScale;
                    o5 = half4(CM_VdL(saturate(F.rgb * tint)) * k, saturate(F.a * k * 0.5));
                }
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o5, fixed4(0, 0, 0, 0));
                return o5;
            }
            else if (_StepMaskSrc > 3.5) m = dot(T.rgb * mk.rgb, half3(0.3, 0.59, 0.11));
            half a =CM_Smooth01(saturate(_StepMin * (m + w - 1.0) / max(1.0 - _StepMin, 1e-4))) * kk;
            if (_StepMaskOut > 0.5 && _StepMaskOut < 1.5)
            {
                half4 op = half4(CM_VdL(T.rgb) * a, _StepMaskSrc > 2.5 ? a * T.a : a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, op, fixed4(0, 0, 0, 0));
                return op;
            }
            clip(a - (_StepMaskOut > 1.5 ? 0.5 : _Cutoff));
            if (_StepMaskOut > 1.5) a = 1;
            half4 o = half4(T.rgb, a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
            return o;
        }
        if (_UseScreenFire > 0.5)
        {
            // GW2 1764334 (see the header), in GW2 units and gamma
            float t = _Time.y, us = max(_UnityScale, 1e-6);
            float3 ng = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
            float3 tg = i.worldTangent.xyz;
            tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
            float3 bt = cross(ng, tg) * i.worldTangent.w;
            float3 nt = UnpackNormal(CM_TEX(_BumpMap, i.uv01.xy));
            float3 n = normalize(nt.x * tg + nt.y * bt + nt.z * ng);
            half f = dot(viewDir, n);
            half4 ramp = CM_TEX(_SfRamp, CM_NN(f));
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T.rgb = LinearToGammaSpace(T.rgb);
            #endif
            half4 c = ramp * T * _SfFadeadd.x;
            float2 s = i.screenPos.xy / max(i.screenPos.w, 1e-6);
            s.y = 1 - s.y;   // GW2's screen v runs down
            float dist = length(_WorldSpaceCameraPos - i.worldPos) / us;
            float2 r = (s * 2 - 1) * dist + 1;
            float2 fu = r * 0.002 + frac(t * float2(-0.02, 0.02));
            float2 d = CM_TEX(_SfFlow, float2(fu.x, 1 - fu.y)).rg * 2 - 1;
            float2 ou = r * 0.003 + frac(t * float2(-0.14, 0.14)) + (r * 0.002 - d) * 0.7 + d;
            half4 O = CM_TEX(_SfTile, float2(ou.x, 1 - ou.y));
            clip(O.a * c.a - _Cutoff);
            half fade = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                fade = saturate((scene - i.screenPos.z) / us / max(_SfDepth, 1e-4));
                fade = fade * fade * (3 - 2 * fade);
            }
            half4 o = half4(c.rgb * O.rgb * fade, c.a * O.a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseFlowStep > 0.5)
        {
            // GW2 2418820 (mode 0) / 2433047 (mode 1), ps read 2026-11-06 (scratchpad/ports_meshC.md). GW2 UV space, gamma.
            #define CM_GCLAMP(tex, g) CM_TEX_CLAMP(tex, float2((g).x, 1.0 - (g).y))
            float t = _Time.y;
            float2 g0 = float2(i.uv01.x, 1 - i.uv01.y), g1 = float2(i.uv01.z, 1 - i.uv01.w);
            float2 g2 = float2(i.uv23.x, 1 - i.uv23.y), g3 = float2(i.uv23.z, 1 - i.uv23.w);
            float3 ng = normalize(i.worldNormal);
            // GW2 dots the sun with the object-space normal (the VS passes v1 untransformed): M^T n_world
            float3 nObj = CM_ObjNormal(i, ng);
            float3 sunDir = _WorldSpaceLightPos0.w < 0.5 ? normalize(_WorldSpaceLightPos0.xyz + 1e-6) : float3(0, 0, 0);
            float f = abs(dot(ng, viewDir));
            half4 o;
            if (_FsMode < 0.5)
            {
                float2 F = (CM_VOID_TEX(_FlowTex, (g1 + t * _FsA.xy) * _FsB.x).rg * 2 - 1) * _FsB.y;
                half fr = lerp(_FsB.z, _FsB.w, CM_VOID_TEX(_TwirlRamp, g0).r);
                half k = CM_Smooth01(saturate((fr - _FsC.x) / max(_FsC.y - _FsC.x, 1e-4)));
                float2 gd = g0 + t * _FsA.zw + k * F;
                half4 D = UNITY_SAMPLE_TEX2D(_MainTex, float2(gd.x, 1 - gd.y));
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    D.rgb = LinearToGammaSpace(D.rgb);
                #endif
                half s1 = CM_Smooth01(saturate((D.a - _FsStep.x) / max(_FsStep.y - _FsStep.x, 1e-4)));
                half s2 = CM_Smooth01(saturate((D.a - _FsStep.z) / max(_FsStep.w - _FsStep.z, 1e-4)));
                half S = lerp(s1, s2, k);
                half fd = 1;
                if (_CameraDepthTexture_TexelSize.z > 16)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                    fd = CM_Smooth01(saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_FsD.x, 1e-4)));
                }
                float2 G = k * F * _FsC.z;                                   // flomamt
                half A = CM_VOID_TEX(_MaskTex, g2 + G).r * CM_VOID_TEX(_FrMask, g0).r * S * fd;
                float2 lo = G * _FsC.w;                                      // lgtptrb
                A *= CM_GCLAMP(_RampTex, float2(f, f)).r * CM_GCLAMP(_RampTex, f + lo).r;
                float l = dot(sunDir, nObj);
                half Sh = CM_GCLAMP(_IsRamp, float2(l, l)).r * CM_GCLAMP(_IsRamp, l + lo).r;
                A *= 1 + 2 * _FsD.w * Sh;                                    // shadlig
                half a = A * _FsE.x;                                         // diffade
                clip(a - _Cutoff);
                half c = CM_Smooth01(saturate((S * fd - _FsD.y) / max(_FsD.z - _FsD.y, 1e-4)));
                half3 col = lerp(_FsCol0.rgb, _FsCol1.rgb, c);               // endcl -> startcl
                half3 rmp = lerp(_FsCol2.rgb, _FsCol3.rgb, CM_VOID_TEX(_TnRamp, g3).r);   // botcol -> topcol
                o = half4(2 * D.rgb * col * rmp, saturate(a));
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    o.rgb = GammaToLinearSpace(max(o.rgb, 0));
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            else
            {
                float2 F = CM_VOID_TEX(_FlowTex, g2).rg * 2 - 1;
                half NA = CM_VOID_TEX(_FireDetail, g2 + float2(0, t * _FsA.x) + F * _FsA.z).r;
                half NB = CM_VOID_TEX(_FireDetail, 2 * (g2 + float2(0, t * _FsA.y)) + F * _FsA.w).a;
                half s1 = CM_Smooth01(saturate((NA - _FsStep.x) / (max(_FsStep.y, 0.001) - _FsStep.x)));
                half s2 = CM_Smooth01(saturate((NA * NB - _FsStep.z) / (max(_FsStep.w, 0.001) - _FsStep.z)));
                half4 C = lerp(_FsCol0, _FsCol1, s1) + 2 * _FsC.y * saturate(dot(nObj, sunDir));   // diffush -> diffusl, + light
                float2 G = CM_VOID_TEX(_FireFlowB, g0 * _FsB.x + float2(0, t * _FsB.y)).rg * 2 - 1;
                half m = CM_VOID_TEX(_MaskTex, g1 + G * _FsB.z).r;
                half w = min(m > 0 ? pow(m, _FsC.z) : 0, 1) * _FsC.w;                              // gardpwr, gradmlt
                float2 gd = g0 + float2(t * _FsC.x, 0) + G * _FsB.w;                               // difscrl, preflow
                half D = UNITY_SAMPLE_TEX2D(_MainTex, float2(gd.x, 1 - gd.y)).r;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    D = LinearToGammaSpace(D.xxx).x;                                               // a weight: the raw byte
                #endif
                half R = CM_GCLAMP(_RampTex, float2(f, f)).r;
                half k = s2 * w * _FsE.x * D * R;                                                  // smkmult
                o = C * k;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    o.rgb = GammaToLinearSpace(max(C.rgb, 0)) * k;                                 // colour converted, weight linear
                #endif
                o.a = saturate(o.a);                                                               // GW2's UNORM target clamps it
                return o;                                                                          // no fog (VS 3 has none)
            }
        }
        if (_UseRipple > 0.5)
        {
            // GW2 3670906 (ps 21 / vs 0 read 2026-11-06: Resolute / Piercing Stance's rippling sheath; One / InvSrcColor), gamma.
            // P = the object-space position in GW2 model axes (z down): (x, z, -y) of Unity's
            float t = _Time.y, us = max(_UnityScale, 1e-6);
            float3 N = normalize(i.worldNormal);
            half rim = 1 - pow(1 - saturate(dot(N, viewDir)), 4);
            float3 P = CM_ObjG(i);
            float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw);
            float2 pr = (CM_FIRE_TEX(_PerturbTex, g0 + t * _RpSclF.yz).rg * 2 - 1) * _RpSclF.w;
            float h = saturate((512 * _RpScl.x - P.z) / (512 * (_RpScl.x + _RpScl.y)) + _RpScl.z * pr.y);
            float x = h * h * (3 - 2 * h) - _RpA.w;
            half up = CM_Smooth01(saturate(x * 13.333333)), dn = CM_Smooth01(saturate((0.15 - x) * 13.333333));
            half lo = CM_Smooth01(saturate((x + 0.25) * 3.333333));
            half K = up * dn * rim;
            float2 off = t * _RpSclN.yz + pr;
            float sc = _RpSclN.x;
            float3 w3 = max((abs(float3(N.x, N.z, N.y)) - 0.2) * 7, 0);
            w3 /= max(w3.x + w3.y + w3.z, 1e-5);
            half3 T = CM_FIRE_TEX(_SfTile, float2(P.y, P.z) * sc + off).rgb * w3.x
                    + CM_FIRE_TEX(_SfTile, float2(P.x, P.z) * sc + off).rgb * w3.y
                    + CM_FIRE_TEX(_SfTile, float2(P.x, -P.y) * sc + off).rgb * w3.z;
            float2 fd = (CM_FIRE_TEX(_FlowTex, (g1 + t * _RpFlow.w) * _RpFlow.x).rg * 2 - 1) * (_RpFlow.z * _RpFlow.y);
            half4 C1 = CM_FIRE_TEX(_MainTex, g0 + _RpA.x * fd);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T = LinearToGammaSpace(T);
                C1.rgb = LinearToGammaSpace(C1.rgb);
            #endif
            half q = max(1 - CM_Smooth01(saturate(K / max(2 * T.r, 1e-4))), 0);
            half sm = CM_Smooth01(saturate(lo * dn / max(4 * T.r, 1e-4)));
            half3 tint = T.r * half3(0.062745, 0.086274, 0.078432) + half3(0.725490, 0.894118, 0.623529);
            half tw = 0.956863 - 0.023530 * T.r;
            // census phase 3 (batch 17 1c55 2282019, `_RpMode` 1 = _RpScl.w 1): the rip term alone, its own tints; selects only (no new
            // flow control: see the nesting note above fragBaseInner). The C# zeroes flowamt / depfade, so C1 = t0(uv0) and f = 1.
            bool rp1 = _RpScl.w > 0.5;
            half3 tA = rp1 ? half3(0.701961 * T.r, 0.466667 * T.r + 0.423529, 1) : half3(tint.x, tint.y, 1);
            half3 tB = rp1 ? T.r * half3(0.701961, -0.066667, 0.533333) + half3(0, 1, 0.466667) : half3(tint.z, tw, 1);
            half3 rip = 1.5 * saturate(2 * K * T) * tA + 2 * tB * sm * q * sm;
            half a = CM_Smooth01(saturate((C1.a - _RpStep.x) / max(_RpStep.y - _RpStep.x, 1e-4))) * _RpA.y;
            half f = 1;
            if (_CameraDepthTexture_TexelSize.z > 16 && _RpA.z > 0)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                f = CM_Smooth01(saturate((scene - i.screenPos.z) / us / _RpA.z));
            }
            half cs = CM_Smooth01(saturate((a * f - _RpStep.z) / max(_RpStep.w - _RpStep.z, 1e-4)));
            half3 rgb = rp1 ? rip + C1.rgb : 2 * lerp(_RpEnd.rgb, _RpStart.rgb, cs) * C1.rgb + rip;
            // mode 1: a = ramp t2(|N.V|).r x T.a x mask t1(uv1).r x diffade x dn (the ramp's v UNPROVEN: (f, f) as the other ramps)
            half nva = abs(dot(N, viewDir));
            half a1 = CM_GCLAMP(_RampTex, float2(nva, nva)).r * C1.a * CM_FIRE_TEX(_MaskTex, g1).r * _RpA.y;
            half A = (rp1 ? a1 : a * f) * dn;
            half4 o;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o = half4(GammaToLinearSpace(max(rgb, 0)) * A, A);
            #else
                o = half4(rgb * A, A);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
    }
    // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
    if (_UseModxCut > 0.5 || _UseRimGlow > 0.5 || _UseScrollLayer > 0.5 || _UseSwirlMesh > 0.5 || _UseFresnel > 0.5 || _UseTunnel > 0.5)
    {
        if (_UseModxCut > 0.5)
        {
            // GW2 451041 (read 2026-11-06: Hunter's Ward): perturbed, cut at 0.5 by base.a x mask.r x diffade, 2 base x modxcol, unlit
            float2 p = CM_TEX(_PerturbTex, CM_PickUV(i.uv01, i.uv23, _PerturbUV)).rg * 2 - 1;
            float2 d = float2(p.x, -p.y) * _MxDif.x;
            half4 C = UNITY_SAMPLE_TEX2D(_MainTex, CM_PickUV(i.uv01, i.uv23, _MainTexUV) + d);
            half m = CM_TEX(_MaskTex, CM_PickUV(i.uv01, i.uv23, _MaskUV) + d).r;
            clip(C.a * m * _MxDif.y - 0.5);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                C.rgb = LinearToGammaSpace(C.rgb);
            #endif
            half3 rgb = 2 * C.rgb * _MxCol.rgb;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                rgb = GammaToLinearSpace(max(rgb, 0));
            #endif
            half4 o = half4(rgb, 1);
            UNITY_APPLY_FOG(i.fogCoord, o);
            return o;
        }
        if (_UseRimGlow > 0.5)
        {
            // GW2 57320 (see the header), in gamma
            half nv = abs(dot(normalize(i.worldNormal), viewDir));
            half rim = max(1 - pow(max(nv, 1e-4), 0.6), 0);
            half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
            #if !defined(UNITY_COLORSPACE_GAMMA)
                T.rgb = LinearToGammaSpace(T.rgb);
            #endif
            half3 rgb = rim * _RimModelColor.rgb + 2 * T.rgb * _RimModelColor.a;
            half fade = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                fade = saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_RimDepth, 1e-4));
                fade = fade * fade * (3 - 2 * fade);
            }
            float t = _Time.y;
            half pulse = CM_GW2Flicker();
            if (_RimStrobeOn > 0.5)
            {
                // 543769 (ps 58 read 2026-11-06): two smoothed triangle waves
                float xa = abs(frac(t * _RimStrobe.x) * 2 - 1), xb = abs(frac(t * _RimStrobe.z) * 2 - 1);
                half A = xa * xa * (3 - 2 * xa), B = xb * xb * (3 - 2 * xb);
                pulse = saturate(1 - lerp(A, ceil(2 * A - 1), _RimStrobe.y) * B * _RimStrobe.w);
            }
            // GW2 also fades the glow within 24 units of the map's zero height (sea level), where nothing it draws stands: 1 here
            half a = saturate(2 * T.a) * fade * pulse * _RimOpacity;   // 3331521 (census batch 04): x opacpwr
            half4 o = half4(rgb * a, a);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseScrollLayer > 0.5)
        {
            // GW2 1728691 / 1728692 (see the header): textures in GW2's UV convention (v down), gamma
            float t = _Time.y;
            float2 g = float2(i.uv01.x, 1 - i.uv01.y);
            #define CM_SL_TEX(tex, gg) CM_TEX(tex, float2((gg).x, 1 - (gg).y))
            half4 m = UNITY_SAMPLE_TEX2D(_MainTex, float2(g.x * _SlUvC.x + frac(t * _SlUvC.z), 1 - (g.y * _SlUvC.y + frac(t * _SlUvC.w))));
            half4 L = CM_SL_TEX(_SlScroll, g * _SlUvA.xy + frac(t * _SlUvA.zw)) + CM_SL_TEX(_SlScroll, g * _SlUvB.xy + frac(t * _SlUvB.zw));
            half4 c = lerp(L * _SlColorA, _SlColorB, m.r);
            half nv_ = abs(dot(normalize(i.worldNormal), viewDir));
            half fr = CM_TEX(_SfRamp, float2(nv_, 1 - nv_)).r;   // 2026-11-06 audit: 1728691 samples t2 at r0.zzzz
            half fade = 1;
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                fade = saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_SlDepth.x, 1e-4));
                fade = fade * fade * (3 - 2 * fade);
            }
            half a = c.a * m.a * fr * fade;
            half4 o;
            if (_SlMode < 0.5) o = half4(c.rgb * a, a);
            else { clip(a - _Cutoff); o = half4(c.rgb, a); }
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, _SlMode < 0.5 ? fixed4(0, 0, 0, 0) : fogColor);
            return o;
        }
        if (_UseSwirlMesh > 0.5)
        {
            // GW2 3199404 (see the header), in GW2's UV convention
            float t = _Time.y;
            float2 g = float2(i.uv01.x, 1 - i.uv01.y);
            float qx = g.x - 0.5, qy = g.y - 0.5;
            float4 sn, cs;
            sincos(frac(t * _SwRot) * 6.28318, sn, cs);
            float4 u = qx * cs - qy * sn + 0.5, v = qx * sn + qy * cs + 0.5;
            half s0 = UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - v.x)).r + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.y, 1 - v.y)).g
                    + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.z, 1 - v.z)).b + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.w, 1 - v.w)).a;
            float2 sb, cb;
            sincos(frac(t * _SwRotB.xy) * 6.28318, sb, cb);
            float2 bu = qx * cb - qy * sb + 0.5, bv = qy * cb + qx * sb + 0.5;
            half4 B0 = CM_TEX(_SwB, float2(bu.x, 1 - bv.x));
            half s = s0 * B0.b + B0.g + CM_TEX(_SwB, float2(bu.y, 1 - bv.y)).r;
            half4 o = s * _SwColor * _SwMult.x;
            o.rgb *= o.a;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseFresnel > 0.5)
        {
            // ps read 2026-11-05 (see the header), in gamma
            float3 ng = normalize(i.worldNormal);
            half r_ = abs(dot(ng, viewDir));
            half4 ramp = CM_TEX(_FrRamp, float2(r_, 1 - r_));   // 2026-11-06 audit: 1601741 samples t3 at r0.yyyy
            float2 uvB = CM_PickUV(i.uv01, i.uv23, _FrBaseUV);
            float2 uvP = CM_PickUV(i.uv01, i.uv23, _FrPerturbUV);
            half4 pt = CM_TEX(_FrPerturb, uvP);
            half4 o;
            half frFade = 1;   // soft over _FrDepdist (GW2 units)
            if (_CameraDepthTexture_TexelSize.z > 16)
            {
                float frScene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                frFade = CM_Smooth01(saturate((frScene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_FrDepdist, 1e-4)));
            }
            if (_FrMode > 4.5)
            {
                // 5 (census batch 04, ps read 2026-11-07: 534593 / 977961, 1691905, 1010352, 3672032 / 1070404, 1677209 / 500478): the perturbed
                // base gives colour and alpha; a = ramp.r T.a diffade mask.r (x soft: _FrOpts.x); the perturb x sat(v) (_FrOpts.y); rgb x _FrTint;
                // _FrOpts.z straight + AlphaRef + fog to colour, else premultiplied, fog to black. _FrOpts.w 1: the perturb is maps.normal
                float2 p5 = _FrOpts.w > 0.5 ? UnpackNormal(pt).xy * float2(1, -1) : pt.rg * 2 - 1;
                float s5 = _FrPerturbAmt.x * (_FrOpts.y > 0.5 ? saturate(uvB.y) : 1);
                half4 T5 = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uvB + float2(p5.x, -p5.y) * s5));
                half a5 = ramp.r * T5.a * _FrDiffade.x * CM_TEX(_FrMask, CM_PickUV(i.uv01, i.uv23, _FrMaskUV)).r * (_FrOpts.x > 0.5 ? frFade : 1);
                half3 c5 = CM_VdL(T5.rgb * _FrTint.rgb);
                // census batch 13 (ps read 2026-11-07): 2485533 / 2270370 / 2306724 dye the colour (the weighted hsmnt form, mask _DyeMask at the base
                // UV); 2270370 dyes T before its (1 + intens) and 2306724 adds a fresnel power: applied here on T x tint (UNPROVEN order for 2270370)
                if (_UseDye > 0.5) c5 = CM_DyeK(c5, CM_TEX(_DyeMask, CM_PickUV(i.uv01, i.uv23, _DyeMaskUV)), false);
                half4 o5;
                if (_FrOpts.z > 0.5)
                {
                    clip(a5 - _Cutoff);
                    o5 = half4(c5, a5);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o5, fogColor);
                    return o5;
                }
                o5 = half4(c5 * a5, a5);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o5, fixed4(0, 0, 0, 0));
                return o5;
            }
            if (_FrMode > 3.5)
            {
                // 2261284 (ps 11 read 2026-11-06: Resolute Stance's oily mesh; One / InvSrcAlpha): w = ramp(|N.V|).rgb x T.a x
                // diffade x soft(depdist); rgb = w x T.rgb, alpha = w.r; the base offset by the perturb map (unscaled by v)
                float2 p = pt.rg * 2 - 1;
                half4 T = UNITY_SAMPLE_TEX2D(_MainTex, uvB + float2(p.x, -p.y) * _FrPerturbAmt.x);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    T.rgb = LinearToGammaSpace(T.rgb);
                #endif
                half fade = 1;
                if (_CameraDepthTexture_TexelSize.z > 16)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                    fade = CM_Smooth01(saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_FrDepdist, 1e-4)));
                }
                half3 w = ramp.rgb * T.a * _FrDiffade.x * fade;
                half3 rgb = T.rgb * _FrTint.rgb;   // 2199082 (census batch 03): x 2 color
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    rgb = GammaToLinearSpace(max(rgb, 0));
                #endif
                half4 o4 = half4(rgb * w, w.r);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o4, fixed4(0, 0, 0, 0));
                return o4;
            }
            if (_FrMode > 2.5)
            {
                // 574526 (read 2026-11-06: Jurisdiction, tfx_shockwave): the perturbed base gives alpha, the plain one colour;
                // mask.g scales alpha, mask.r the mod's perturb; x 2, no depth fade
                float2 p = pt.rg * 2 - 1;
                float2 ub = uvB;
                half Ta = UNITY_SAMPLE_TEX2D(_MainTex, ub + float2(p.x, -p.y) * _FrPerturbAmt.x).a;
                half2 K = CM_TEX(_FrMask, CM_PickUV(i.uv01, i.uv23, _FrMaskUV)).rg;
                half3 M = CM_TEX(_DetailMod, CM_PickUV(i.uv01, i.uv23, _FrModUV) + float2(p.x, -p.y) * K.r * _FrPerturbAmt.y).rgb;
                half3 T = UNITY_SAMPLE_TEX2D(_MainTex, ub).rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    M = LinearToGammaSpace(M); T = LinearToGammaSpace(T);
                #endif
                half a = Ta * ramp.r * _FrDiffade.x * K.g * (_FrOpts.x > 0.5 ? frFade : 1);   // 2038683 / 2592192 (census batch 04): x soft
                half3 rgb = 2 * M * T * _FrTint.rgb;                                          // 2038683: x difcol modxcol
                if (_FrOpts.z > 0.5)
                {
                    // 2592192: straight, AlphaRef, fog to colour (fogamt not ported)
                    clip(a - _Cutoff);
                    half4 o3s = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o3s, fogColor);
                    return o3s;
                }
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    rgb = GammaToLinearSpace(max(rgb, 0));
                #endif
                half4 o3 = half4(rgb * a, a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o3, fixed4(0, 0, 0, 0));
                return o3;
            }
            if (_FrMode > 1.5)
            {
                // 1764413: no perturb; the base scrolls in GW2's uv (v down)
                float f2 = abs(dot(ng, viewDir));
                half rr = CM_TEX(_FrRamp, float2(f2, 1 - f2)).r;
                float2 ug = float2(uvB.x, 1 - uvB.y) * _FrUvscr.xy + frac(_Time.y * _FrUvscr.zw);
                half4 T = UNITY_SAMPLE_TEX2D(_MainTex, float2(ug.x, 1 - ug.y));
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    T.rgb = LinearToGammaSpace(T.rgb);
                #endif
                half3 M = CM_TEX(_FrMask, CM_PickUV(i.uv01, i.uv23, _FrMaskUV)).rgb;
                half fade = 1;
                if (_CameraDepthTexture_TexelSize.z > 16)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                    fade = saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_FrDepdist, 1e-4));
                    fade = fade * fade * (3 - 2 * fade);
                }
                half a = rr * T.a * M.r * _FrDiffade.x * fade;
                o = half4(a * T.rgb * M, a);
            }
            else if (_FrMode < 0.5)
            {
                float2 p = pt.rg * 2 - 1;   // 2026-11-06 audit: r0.yz <- t1.zxyw is .rg
                // GW2 adds to its v (down): Unity's v runs up; the strength is GW2's 1 - v = Unity's v
                float2 uv = uvB + float2(p.x, -p.y) * _FrPerturbAmt.x * saturate(uvB.y);
                half4 T = UNITY_SAMPLE_TEX2D(_MainTex, uv);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    T.rgb = LinearToGammaSpace(T.rgb);
                #endif
                half a = ramp.r * T.a * _FrDiffade.x;
                o = half4(a * T.rgb, a);
            }
            else
            {
                float2 p = pt.rg * 2 - 1;
                half4 T = UNITY_SAMPLE_TEX2D(_MainTex, uvB + float2(p.x, -p.y) * _FrPerturbAmt.x);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    T.rgb = LinearToGammaSpace(T.rgb);
                #endif
                half3 M = CM_TEX(_FrMask, CM_PickUV(i.uv01, i.uv23, _FrMaskUV) + float2(p.x, -p.y) * _FrPerturbAmt.y).rgb;
                half fade = 1;
                if (_CameraDepthTexture_TexelSize.z > 16)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                    fade = saturate((scene - i.screenPos.z) / max(_UnityScale, 1e-6) / max(_FrDepdist, 1e-4));
                    fade = fade * fade * (3 - 2 * fade);
                }
                o = half4(ramp.rgb * T.a * M * _FrDiffade.x * fade * T.rgb, 0);
                // census batch 04: _FrOpts.w 1 (1761524) alpha = the red weight; 2 (1009949) x the second mask (_DetailMod at _FrModUV) x _FrTint,
                // alpha _FrTint.w (unfogged; Unity fogs it with the colour)
                if (_FrOpts.w > 0.5 && _FrOpts.w < 1.5) o.a = ramp.r * T.a * M.r * _FrDiffade.x * fade;
                if (_FrOpts.w > 1.5)
                {
                    o.rgb *= CM_TEX(_DetailMod, CM_PickUV(i.uv01, i.uv23, _FrModUV)).rgb * _FrTint.rgb;
                    o.a = _FrTint.w;
                }
            }
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o.rgb = GammaToLinearSpace(max(o.rgb, 0));
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
        if (_UseTunnel > 0.5)
        {
            // GW2 2476898 (see the header), in GW2 units and gamma.
            float us = max(_UnityScale, 1e-6), t = _Time.y;
            float3 scenePos = i.worldPos;
            float dd = 0;
            bool depth = _CameraDepthTexture_TexelSize.z > 16;
            if (depth)
            {
                float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
                float3 ray = i.worldPos - _WorldSpaceCameraPos;
                scenePos = _WorldSpaceCameraPos + ray * (scene / max(i.screenPos.z, 1e-4));
                dd = (scene - i.screenPos.z) / us;
            }
            float3 rel = (scenePos - CM_ObjOrigin(i)) / us;
            float2 c = float2(_TnScale.x * rel.x, -_TnScale.y * rel.z) * 2;
            float r = length(c);
            float2 tuv = float2(atan2(c.y, c.x) * 0.318310 * 0.5 + t * _TnScale.z * 0.5,   // 2026-11-06 audit: GW2's argument order
                                (1 / max(r, 1e-4) + _TnScale.w * t) * 3);
            // 2026-11-06: rgb (r0.xyw <- t0.xywz: the dest's w takes the 4th letter, z)
            half3 T = CM_TEX(_MainTex, float2(tuv.x, 1 - tuv.y)).rgb;
            float thr = lerp(_TnStep.x, _TnStep.y, (sin(t * _TnStep.z) + 1) * 0.5);   // 2026-11-06 audit: sincos's first dest, the sine
            half3 s = saturate((T - thr) / max(_TnStep.w - thr, 1e-4));
            s = min(s * s * (3 - 2 * s), 1);
            float dist = length(_WorldSpaceCameraPos - i.worldPos) / us;
            half nf = saturate((dist - 100 * _TnFade.z) / max(100 * (_TnFade.w - _TnFade.z), 1e-4));
            nf = nf * nf * (3 - 2 * nf);
            half f = depth ? saturate(dd / max(_TnFade.x * (1 + _TnFade.y * nf), 1e-4)) : 1;
            f = f * f * (3 - 2 * f);
            float f2 = f * f, f4 = f2 * f2;
            half g = saturate(f / max(_TnEdge.x, 1e-4));
            g = g * g * (3 - 2 * g);
            half3 col = max(1 - f4 * f4, 0) * g * s * _TnDiffade.x;
            clip(min(col.r, min(col.g, col.b)) - 1e-5);
            half3 ramp = CM_TEX(_TnRamp, float2(s.r, i.uv01.y)).rgb * _TnEdge.y;
            // 2026-11-06: in a linear project the colour is converted, the weight col (premultiplied: alpha col.r)
            // stays linear. Converting col x ramp as one made the weight 2.2-powered against an unpowered alpha:
            // the fire field darkened the ground in blotches (Scorched Aftermath) where GW2 draws orange flames.
            half4 o;
            #if !defined(UNITY_COLORSPACE_GAMMA)
                o = half4(GammaToLinearSpace(max(ramp, 0)) * col, col.r);
            #else
                o = half4(col * ramp, col.r);
            #endif
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
            return o;
        }
    }
    if (_UseCensusFx > 0.5)
    {
        // The census mesh effects (amat_census/read/batch_NN.md, ps read 2026-11-07), one _CxMode each, unlit, in GW2's gamma with
        // the colour converted at the end; constants in _CxA.._CxH (named per mode), textures in the existing slots.
        float t = _Time.y;
        float us = max(_UnityScale, 1e-6);
        float2 g0 = CM_FireG(i.uv01.xy), g1 = CM_FireG(i.uv01.zw), g2 = CM_FireG(i.uv23.xy);
        float sceneD = -1;   // the scene's eye depth behind the pixel (Unity units), -1 without a depth texture
        if (_CameraDepthTexture_TexelSize.z > 16)
            sceneD = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
        float dGap = sceneD >= 0 ? (sceneD - i.screenPos.z) / us : 1e6;   // GW2 units between the pixel and the scene behind
        float3 Pw = float3(i.worldPos.x, i.worldPos.z, -i.worldPos.y) / us;                         // GW2 world (x, y, z down), GW2 units
        float3 Nw = normalize(i.worldNormal);
        float3 Vw = normalize(_WorldSpaceCameraPos - i.worldPos);
        float3 tw = max((abs(float3(Nw.x, Nw.z, -Nw.y)) - 0.2) * 7, 0);                            // GW2's triplanar weights
        tw /= max(tw.x + tw.y + tw.z, 1e-4);
        // tangent-space view vector as GW2's VS makes it (x along the tangent, y along its bitangent, which runs down the texture,
        // z the normal): y is minus Unity's
        float3 Tt = normalize(i.worldTangent.xyz), Bt = cross(Nw, Tt) * (i.worldTangent.w < 0 ? -1 : 1);
        float3 Vts = float3(dot(Vw, Tt), -dot(Vw, Bt), dot(Vw, Nw));
        half4 o = 0;
        // the rounds' closed ranges, all above 199.5 (r1's inline modes below are all < 48.5), in one group for fxc's nesting
        if (_CxMode > 199.5)
        {
            if (_CxMode > 199.5 && _CxMode < 299.5) return CM_CensusR2(i, facing, fogColor, sceneD);   // census round r2 (GW2CensusR2.cginc)
            if (_CxMode >= 400 && _CxMode < 500) { o = CM_R4Mesh(i); UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor); return o; }   // census r4
            if (_CxMode > 799.5 && _CxMode < 899.5) return CensusR8Mesh(i, fogColor);   // census r8
            if (_CxMode > 699.5 && _CxMode < 799.5) return CensusR7Mesh(i, t, us, sceneD, dGap, Pw, Nw, Vw, tw);   // census r7
            if (_CxMode > 299.5 && _CxMode < 399.5) return CensusR3Mesh(i, fogColor);   // census r3 (GW2CensusR3.cginc)
            if (_CxMode > 499.5 && _CxMode < 599.5) return CensusR5Mesh(i, t, g0, sceneD, dGap, Nw, Vw, fogColor);   // census round r5
            if (_CxMode > 599.5 && _CxMode < 699.5) return CensusR6Mesh(i, viewDir, s);   // census r6
        }
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_CxMode < 10.5)
        {
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 2.5)
            {
                if (_CxMode < 1.5)
                {
                    // 1: 1764157 (batch 01; SrcAlpha / One, AlphaRef, no fog): a triplanar cloud (t1, _MaskTex) in object space (CM_ObjG, the
                    // world normal's weights) x addcolr addstr, lerped by a view-space step (t0 over ssmin..ssmax) toward addfill.
                    // _CxA = addcolr, _CxB = (ssmin, ssmax, addfill, addstr)
                    float3 op = CM_ObjG(i), w = tw;
                    float2 sh = float2(0.6 * t, 0);
                    half4 K = w.x * CM_FIRE_TEX(_MaskTex, 0.2 * op.yz + sh) + w.y * CM_FIRE_TEX(_MaskTex, 0.2 * op.xz + sh)
                            + w.z * CM_FIRE_TEX(_MaskTex, 0.2 * float2(op.x, -op.y) + sh);
                    float2 Wv = mul((float3x3)UNITY_MATRIX_V, CM_ObjOrigin(i) - i.worldPos).xy / us;          // modlpos - the pixel, view space
                    float2 us2 = 0.04 * Wv + float2(0, 0.05 * t);
                    half4 S = CM_Smooth01(saturate((CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(us2.x, 1 - us2.y))) - _CxB.x) / max(_CxB.y - _CxB.x, 1e-4)));
                    half4 r = K * lerp(_CxB.z, 1, S) * _CxA * _CxB.w;
                    clip(r.a - _Cutoff);
                    return half4(CM_VdL(r.rgb), r.a);
                }
                if (_CxMode < 2.5)
                {
                    // 2: 55603 (batch 01; One / InvSrcColor, fog to black): a depth-edge glow. t0 base (.r, uv0), t1 addtwo (.r, uv1), t2
                    // elecolor (uv2). f = 1 - smooth01(sat(gap / depthdi)); no depth texture: f from
                    // the view angle (Castlemist's stand-in; GW2's maths would give 0, invisible). _CxA = (depthdi, depthpo, adddept, depthad),
                    // _CxB = depthco, _CxC = (edgepow, fadeadd, diffade)
                    half f;
                    if (sceneD >= 0) f = max(1 - CM_Smooth01(saturate(dGap / max(_CxA.x, 1e-4))), 0);
                    else f = 1 - abs(dot(normalize(i.worldNormal), normalize(_WorldSpaceCameraPos - i.worldPos)));   // UNPROVEN stand-in
                    half A = pow(max(f, 1e-5), _CxA.y), B = pow(max(f, 1e-5), _CxA.z) * _CxA.w;
                    half e = pow(abs(A * (CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)).r + CM_TEX(_MaskTex, i.uv01.zw).r) + B), _CxC.x);
                    half4 r = (CM_TEX(_VdTex, i.uv23.xy) * e + A * _CxB) * _CxC.y * _CxC.z;
                    o = half4(CM_VdL(max(r.rgb, 0)), r.a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
            }
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 6.5)
            {
                if (_CxMode < 3.5)
                {
                    // 3: the triple mask on a mesh (batch 02; CM_TripleMask): _VdSub 0 = 2491268 / 2491269 (no ramp), 1 = 2592544 (x ramp(|N.V|).r,
                    // _FrRamp), 2 = 3331714 (+ rgbaovr on alpha only). al' = linstep(al soft(depfade), optssmn..optssmx), AlphaRef; fogamt not ported
                    half3 rgb; half al;
                    CM_TripleMask(g0, t, _SwColor, _VdSub > 1.5, rgb, al);
                    if (_VdSub > 0.5) al *= CM_TEX(_FrRamp, CM_NN(abs(dot(Nw, Vw)))).r;
                    half sf = sceneD >= 0 && _CxH.x > 0 ? CM_Smooth01(saturate(dGap / _CxH.x)) : 1;           // depfade
                    half a = CM_LinStep(al * sf, _CxH.y, _CxH.z);
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 5.5)
                {
                    // 4 / 5: the opaque pass of the spectral hologram (batch 02): a triplanar noise (t0, .r) at the object position 0.02 (4) or world 0.001
                    // slscale (5) + 0.6 t. 4 = 1764041: discard sat(2 mask.a) < 0.5, rgb = lerp((m.r + m.g) m.b, bkgrclr, clamp(6 dfslrp nz, 0,
                    // 0.9)), mask t7 (_MaskTex); 5 = 1764087: discard nz loadopc < 0.5, rgb = bkgrclr. Their One / InvSrcColor overlay pass is not
                    // drawn (a second material). _CxA = (dfslrp | slscale, loadopc), _SwColor = bkgrclr
                    // _CxA.w 0 (CastlemistCensus.CensusDrawSpectralOpaque false): draw nothing. Without its One / InvSrcColor overlay pass
                    // this opaque pass alone is a flat bkgrclr silhouette (lavender / teal panels over the 1764172 cuff, 2026-11-07)
                    if (_CxA.w < 0.5) discard;
                    float sc = _CxMode < 4.5 ? 0.02 : 0.001 * _CxA.x;
                    float3 pp = (_CxMode < 4.5 ? CM_ObjG(i) : Pw) * sc;
                    float sh = 0.6 * t;
                    half nz = tw.x * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(pp.y + sh, 1 - pp.z))).r
                            + tw.y * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(pp.x + sh, 1 - pp.z))).r
                            + tw.z * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(pp.x + sh, 1 + pp.y))).r;
                    half3 rgb;
                    if (_CxMode < 4.5)
                    {
                        half4 m = CM_TEX(_MaskTex, i.uv01.xy);
                        clip(saturate(2 * m.a) - 0.5);
                        rgb = lerp((m.r + m.g) * m.b, _SwColor.rgb, clamp(6 * _CxA.x * nz, 0, 0.9));
                    }
                    else
                    {
                        clip(nz * _CxA.y - 0.5);
                        rgb = _SwColor.rgb;
                    }
                    o = half4(CM_VdL(rgb), 1);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 6.5)
                {
                    // 6: 1763210 (batch 02; SrcAlpha / InvSrcAlpha, AlphaRef): f = |N.V|^angler; a0 = f T.a opacity.w; s = smooth step of a0 over
                    // smstpmn..smstpmx; out (T a0, s), fog to colour. _CxA = (angler, opacity.w, smstpmn, smstpmx)
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
                    half f = pow(abs(dot(Nw, Vw)), _CxA.x);
                    half a0 = f * T.a * _CxA.y;
                    half s = CM_Smooth01(saturate((a0 - _CxA.z) / max(_CxA.w - _CxA.z, 1e-4)));
                    clip(s - _Cutoff);
                    o = half4(CM_VdL(T.rgb * a0), s);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
            }
            if (_CxMode < 7.5)
            {
                // 7: 977534 (batch 02; opaque): a flow portal. t0 back (_MainTex), t1 mask (_MaskTex .r, stepped, cut 0.5), t2 foreground
                // (_VdTex), t3 perturb (_FlowTex). _CxA parall, _CxB perturb, _CxC animfor, _CxD step, _CxE frntcol, _CxF backcol
                float ph = frac(t * _CxB.w), ph2 = frac(t * _CxB.w + 0.5);
                float2 q = (0.5 - (g0 - _CxA.w * Vts.xy)) * _CxB.x;
                float2 fa = CM_FIRE_TEX(_FlowTex, (1 + ph) * q).rg * 2 - 1, fb = CM_FIRE_TEX(_FlowTex, (1 + ph2) * q).rg * 2 - 1;
                float2 F = lerp(fb, fa, abs(2 * ph2 - 1));
                clip(CM_Smooth01(saturate((CM_FIRE_TEX(_MaskTex, g0 + F * _CxB.y).r - _CxD.x) / max(_CxD.y - _CxD.x, 1e-4))) - 0.5);
                float2 ub = g0 * _CxA.x - Vts.xy * _CxA.y + F * _CxB.y;
                half3 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y))).rgb * _CxF.rgb;
                float2 an = (CM_FIRE_TEX(_FlowTex, g0 * _CxC.x + t * _CxC.z).rg * 2 - 1) * _CxC.y;
                half4 Fr = CM_FIRE_TEX(_VdTex, (g0 - 0.5) * _CxA.z - Vts.xy * _CxA.w + 0.5 + F * _CxB.z + an);
                o = half4(CM_VdL(lerp(B, Fr.rgb * _CxE.rgb * _CxE.w, Fr.a)), 1);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            if (_CxMode < 8.5)
            {
                // 8: 3331581 (batch 02; opaque): a colour LUT (t0, _MainTex) read at a flowed coordinate. t1 scrolla (_SwB), t2 scrollb (_VdTex),
                // t3 perturb (_FlowTex), t4 lerpmask (_FrMask), t5 mask (_MaskTex), t6 normal (_BumpMap), t7 fresnel (_FrRamp), t8 maskperturb
                // (_PerturbTex, uv3), t9 maskperturba (_RampTex). _CxA (sscale, pertscl, pertamt, lerpscl), _CxB (aspdu, aspdv, bspdu, bspdv),
                // _CxC (maskprt, mprtscl), _CxD ecolor
                float3 n = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0));
                half f = CM_TEX(_FrRamp, CM_NN(abs(dot(normalize(n), float3(Vts.x, -Vts.y, Vts.z))))).r;
                float2 g3 = CM_FireG(i.uv23.zw);
                float2 mp = (CM_FIRE_TEX(_PerturbTex, g3 * _CxC.y).rg * 2 - 1) * _CxC.x;
                half m = CM_FIRE_TEX(_MaskTex, g0 + CM_FIRE_TEX(_RampTex, g0).r * mp).r;
                float2 P = CM_FIRE_TEX(_FlowTex, g0 * _CxA.y).rg * 2 - 1;
                float2 A = CM_FIRE_TEX(_SwB, g0 * _CxA.x + P * _CxA.z + t * _CxB.xy).rg;
                float2 B = CM_FIRE_TEX(_VdTex, g1 * _CxA.x + P * _CxA.z + t * _CxB.zw).rg;
                float2 q = lerp(A, B, CM_FIRE_TEX(_FrMask, g2 * _CxA.w).r);
                half3 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(q.x, 1 - q.y))).rgb;
                o = half4(CM_VdL(lerp(_CxD.rgb, C, f * m)), 1);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            if (_CxMode < 9.5)
            {
                // 9: 53574 (batch 02; SrcAlpha / One, AlphaRef, fog to black): a height band. h = P.x P.y banptrb - z, z the world
                // height (GW2's, down). _CxA (banstar, bandist, banheig, banptrb), _CxB (difptrb, diffade), _SwColor modxcol
                half e = CM_Smooth01(saturate((0.95 - pow(1 - min(abs(dot(Nw, Vw)), 1), 4)) * 4));
                float2 P = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
                float2 ut = g0 + P * _CxB.x;
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                float h = P.x * P.y * _CxA.w - Pw.z;
                float H1 = _CxA.x + _CxA.y + _CxA.z;
                half band = CM_Smooth01(saturate((H1 + _CxA.y - h) / max(_CxA.y, 1e-4))) * CM_Smooth01(saturate((h - _CxA.x) / max(_CxA.y, 1e-4)));
                half sf = sceneD >= 0 ? CM_Smooth01(saturate(dGap / 17)) : 1;
                half a = e * band * T.a * _CxB.y * sf;
                clip(min(a - _Cutoff, T.a - 1e-5));
                o = half4(CM_VdL(2 * T.rgb * _SwColor.rgb), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            if (_CxMode < 10.5)
            {
                // 10: 991148 (batch 02; SrcAlpha / InvSrcAlpha, AlphaRef): T perturbed by a triplanar flow in object space (t1, _FlowTex) masked by T.a;
                // a = T.a stepped; rgb = S + (T - S) 2 blendsm a, S a triplanar smoke (t2, _MaskTex). _CxA (pscale, pscroll, pmask,
                // perturb), _CxB (sscale, sscroll, stepmin, stepmax), _CxC.x blendsm
                float3 Po = CM_ObjG(i), wo = CM_TriW(CM_ToGW2(CM_ObjNormal(i, Nw)));
                float k = _CxA.x * 0.01, os = t * _CxA.y;
                float2 P = (CM_FIRE_TEX(_FlowTex, float2(Po.y * k, Po.z * k + os)).rg * 2 - 1) * wo.x
                         + (CM_FIRE_TEX(_FlowTex, float2(Po.x * k, Po.z * k + os)).rg * 2 - 1) * wo.y
                         + (CM_FIRE_TEX(_FlowTex, float2(Po.x * k, -Po.y * k + os)).rg * 2 - 1) * wo.z;
                half pm = saturate(1 - UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy).a * _CxA.z) * _CxA.w;
                float2 ut = g0 + P * pm;
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                half a = CM_Smooth01(saturate((T.a - _CxB.z) / max(_CxB.w - _CxB.z, 1e-4)));
                clip(a - _Cutoff);
                float k2 = _CxB.x * 0.01, o2 = t * _CxB.y;
                half3 S = CM_FIRE_TEX(_MaskTex, float2(Po.y * k2 + o2, Po.z * k2)).rgb * wo.x + CM_FIRE_TEX(_MaskTex, float2(Po.x * k2 + o2, Po.z * k2)).rgb * wo.y
                        + CM_FIRE_TEX(_MaskTex, float2(Po.x * k2 + o2, -Po.y * k2)).rgb * wo.z;
                o = half4(CM_VdL(S + (T.rgb - S) * (2 * _CxC.x * a)), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
        }
        // ---- census batch 03 (amat_census/read/batch_03.md, ps read 2026-11-07): modes 11-23
        half ndv = abs(dot(Nw, Vw));
        half sDep = sceneD >= 0 && _CxH.x > 0 ? CM_Smooth01(saturate(dGap / _CxH.x)) : 1;   // soft(D), D = _CxH.x (GW2 units)
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_CxMode < 30.5)
        {
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 17.5)
            {
                if (_CxMode < 11.5)
                {
                    // 11: 1728690 (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): the scroll block's "cloud". s = two scrolled taps of the
                    // scroll map (.a, _MainTex); C0 = s cloudcl; E = the intersection band; C1 = lerp(colora, colorb, ramp(|N.V|).r) + E colora,
                    // C1.a x soft; out = C0 soft + C1. _CxA uva, _CxB uvb, _CxC colora, _CxD colorb, _CxE cloudcl, _FrRamp the fresnel ramp
                    half s = UNITY_SAMPLE_TEX2D(_MainTex, CM_FireG(g0 * _CxA.xy + frac(t * _CxA.zw))).a
                           + UNITY_SAMPLE_TEX2D(_MainTex, CM_FireG(g0 * _CxB.xy + frac(t * _CxB.zw))).a;
                    half4 C0 = s * _CxE;
                    half f = sDep;
                    half E = CM_Smooth01(saturate((1 - f) / 0.7)) * CM_Smooth01(min(f / 0.3, 1));
                    half4 C1 = lerp(_CxC, _CxD, CM_TEX(_FrRamp, CM_NN(ndv)).r) + E * _CxC;
                    C1.a *= f;
                    half4 r = C0 * f + C1;
                    clip(r.a - _Cutoff);
                    o = half4(CM_VdL(r.rgb), r.a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 12.5)
                {
                    // 12: 2075356 (blend from the AMAT; fog to black): fresnel "step mod". x = step(smoothstep map (uv3).g; stepmin, stepfad); T at
                    // uv0 + p perturb (p at uv1), the mod M (mask, _FrMask) at uv2 + p prtrubm; w = ramp(|N.V|) M diffade soft x; out (8 x soft diffade R M^2
                    // T T.a color, w.r). t0 T, t1 perturb (_FrPerturb), t2 ramp (_FrRamp), t3 mod (_FrMask), t4 smoothstep (_MaskTex).
                    // _CxA (stepmin, stepfad, perturb, prtrubm), _CxB.x diffade, _SwColor color
                    float s3 = _CxA.x;
                    half x = CM_Smooth01(saturate((s3 * CM_FIRE_TEX(_MaskTex, CM_FireG(i.uv23.zw)).g + s3 * _CxA.y - s3) / max(1 - s3, 1e-4)));
                    float2 p = CM_FIRE_TEX(_FrPerturb, g1).rg * 2 - 1;
                    float2 ut = g0 + p * _CxA.z;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                    half3 M = CM_FIRE_TEX(_FrMask, g2 + p * _CxA.w).rgb;
                    half3 w = CM_TEX(_FrRamp, CM_NN(ndv)).rgb * M * _CxB.x * sDep * x;
                    o = half4(CM_VdL(2 * M * 4 * T.rgb * T.a * _SwColor.rgb) * w, w.r);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 13.5)
                {
                    // 13: 2245550 (2x multiply, fog to grey): c = lerp(0.502 grey, color, ramp(V.N signed).r soft(depfade)), N from the normal map
                    float3 nt = UnpackNormal(CM_TEX(_BumpMap, i.uv01.xy));
                    float3 Bn = cross(Nw, normalize(i.worldTangent.xyz)) * (i.worldTangent.w < 0 ? -1 : 1);
                    float3 N = normalize(nt.x * normalize(i.worldTangent.xyz) + nt.y * Bn + nt.z * Nw);
                    half k = CM_TEX_CLAMP(_FrRamp, CM_NN(dot(Vw, N))).r * sDep;
                    half4 c = lerp(half4(0.502, 0.502, 0.502, 1), _SwColor, k);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        c.rgb = 0.5 * pow(max(2 * c.rgb, 0), 2.2);                                           // as voldecal mode 2: the factor converts
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0.5, 0.5, 0.5, 0.5));
                    return c;
                }
                if (_CxMode < 14.5)
                {
                    // 14: 2082766 (blend from the AMAT): a = mask(uv2).r color.a soft(depfade), AlphaRef; out = T(uv0 + perturb(uv1) perturb) color
                    // (no x 2, the base alpha unused). _FrPerturb, _FrMask; _CxA.x perturb; _SwColor color
                    half a = CM_FIRE_TEX(_FrMask, g2).r * _SwColor.a * sDep;
                    clip(a - _Cutoff);
                    float2 ut = g0 + (CM_FIRE_TEX(_FrPerturb, g1).rg * 2 - 1) * _CxA.x;
                    half3 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y))).rgb;
                    o = half4(CM_VdL(T * _SwColor.rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 15.5)
                {
                    // 15: 3671404 / 3658843 "TriFresnel" (stored blend One / InvSrcColor): a world triplanar map (t2, _FlowTex; GW2 units, the
                    // perturb (t1, _FrPerturb raw rg) and time offset) x frescol fresmul + base + color + 2 B.a color; a = B.a fresnel(transp)
                    // (mask t4 normpow lerp) + mask t3 maskop. _CxA (distamo, distspe, prtscal, trscale), _CxB (fresmul, transp, normpow, maskop),
                    // _CxC frescol, _SwColor color; t3 _MaskTex, t4 _VdTex
                    float2 off = _CxA.x * CM_FIRE_TEX(_FrPerturb, g0 * _CxA.z).rg + float2(t * _CxA.y, 0);
                    float sc = _CxA.w * 0.01;
                    half3 Tri = tw.x * CM_FIRE_TEX(_FlowTex, Pw.yz * sc + off).rgb + tw.y * CM_FIRE_TEX(_FlowTex, Pw.xz * sc + off).rgb
                              + tw.z * CM_FIRE_TEX(_FlowTex, float2(Pw.x, -Pw.y) * sc + off).rgb;
                    half4 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
                    half3 C = 2 * _CxC.rgb * Tri * _CxB.x + B.rgb + _SwColor.rgb + 2 * B.a * _SwColor.rgb;
                    half f = max(1 - pow(ndv, _CxB.y), 0) * (CM_TEX(_VdTex, i.uv01.xy).r * (_CxB.z - 0.5) + 0.5);
                    half a = B.a * f + CM_TEX(_MaskTex, i.uv01.xy).r * _CxB.w;
                    o = half4(CM_VdL(C) * a, a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 16.5)
                {
                    // 16: 2490754 "FlashScroll" (stored blend One / InvSrcAlpha; fog to black): T at uv0 + perturb(uv1 pscale) perturb;
                    // K = flash strip (_FrRamp) at (t flashs, v) x mask(uv2) x color.a; out (2 T color K, T.a K.r color.a). _CxA (pscale, perturb, flashs)
                    float2 ug = g0 + (CM_FIRE_TEX(_FrPerturb, g1 * _CxA.x).rg * 2 - 1) * _CxA.y;
                    half3 K = CM_FIRE_TEX(_FrRamp, float2(t * _CxA.z, ug.y)).rgb * CM_FIRE_TEX(_FrMask, g2).rgb * _SwColor.a;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ug.x, 1 - ug.y)));
                    o = half4(CM_VdL(2 * T.rgb * _SwColor.rgb) * K, T.a * K.r * _SwColor.a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 17.5)
                {
                    // 17: 1763022 "QuadScroll" (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): four .ba taps (ramp(|N.V|), B, N1, N2) at literal
                    // scrolls; C = lerp(colorb, colora, x); a = C.a y diffade soft. t0 B (_MainTex), t1 ramp (_FrRamp), t2 / t3 scrolla / b (_SwB / _VdTex)
                    half2 R = CM_TEX(_FrRamp, CM_NN(ndv)).ba;
                    half2 B = UNITY_SAMPLE_TEX2D(_MainTex, CM_FireG(float2(g0.x + frac(0.5 * t), g0.y))).ba;
                    half2 N1 = CM_FIRE_TEX(_SwB, float2(4 * g0.x + frac(2 * t), 2 * g0.y + frac(0.5 * t))).ba;
                    half2 N2 = CM_FIRE_TEX(_VdTex, float2(4 * g0.x + frac(t), 1.5 * g0.y + frac(0.8 * t))).ba;
                    half x = R.x * B.x * N1.x * N2.x, y = R.y * B.y * N1.y * N2.y * _CxA.x * sDep;
                    half4 C = lerp(_CxD, _CxC, x);
                    clip(C.a * y - _Cutoff);
                    o = half4(CM_VdL(C.rgb), C.a * y);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
            }
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 26.5)
            {
                if (_CxMode < 19.5)
                {
                    // 18 / 19: the near fade, nf = 1 - soft(D) (no depth texture: nf 0, GW2's maths). 18 = 54332: ramp (_FrRamp) at N.V signed, p =
                    // nf^depthpo, C = lerp(coredif, fadedif, nf), R = ramp fadeadd diffade; out (p C R, C.a R.a). 19 = 54723: p = nf^deppow,
                    // C = lerp(B (_VdTex), A (_MainTex), p), a = C.a mask(uv1).r (_MaskTex) diffade; out (C a, a). Fog to black.
                    // _CxA (depthpo | deppow, fadeadd, diffade), _CxC coredif, _CxD fadedif
                    half nf = sceneD >= 0 ? max(1 - CM_Smooth01(saturate(dGap / max(_CxH.x, 1e-4))), 0) : 0;
                    half p = pow(max(nf, 1e-5), _CxA.x) * (nf > 0 ? 1 : 0);
                    if (_CxMode < 18.5)
                    {
                        half4 C = lerp(_CxC, _CxD, nf);
                        half4 R = CM_TEX_CLAMP(_FrRamp, CM_NN(dot(Nw, Vw))) * _CxA.y * _CxA.z;
                        o = half4(CM_VdL(p * C.rgb * R.rgb), C.a * R.a);
                    }
                    else
                    {
                        half4 C = lerp(CM_VdG(CM_TEX(_VdTex, i.uv01.xy)), CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)), p);
                        half a = C.a * CM_TEX(_MaskTex, i.uv01.zw).r * _CxA.z;
                        o = half4(CM_VdL(C.rgb) * a, a);
                    }
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 22.5)
                {
                    // 20-22 "ErodeLit" (soft additive, fog to black): U fades up-facing surfaces, l the view facing; c = 2 T colorg; a0 = sat(2 T.a)
                    // soft(depfade). 20 = 959700 (+ rim, a height fade over fadeh / fadew above the model origin, the mask at (c.r, c.g + t maskspd)
                    // maskscl: transcribed literally, UNPROVEN intent), 21 = 959294 (20 x the eat-away step), 22 = 2477573 (mask at uv1, a gradient,
                    // no rim / lift / height fade). _CxA colorg, _CxB rim (xy), _CxC rimcol, _CxD (eataway, fadeh, fadew, maskspd), _CxE (maskscl,
                    // maskpow, gradadd, gradpow), _CxF.x speed; mask _MaskTex, normal _BumpMap. Lit by nothing but the view (GW2's maths)
                    float3 nt = UnpackNormal(CM_TEX(_BumpMap, i.uv01.xy));
                    float3 Bn = cross(Nw, normalize(i.worldTangent.xyz)) * (i.worldTangent.w < 0 ? -1 : 1);
                    float3 N = normalize(nt.x * normalize(i.worldTangent.xyz) + nt.y * Bn + nt.z * Nw);
                    half U = 1 - CM_Smooth01(saturate(N.y));                                                 // GW2 -z = Unity +y
                    half vn = dot(Vw, N);
                    half l = CM_Smooth01(saturate((vn - 0.25) * 1.455238));
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
                    half3 c = 2 * T.rgb * _CxA.rgb;
                    half a0 = saturate(2 * T.a) * sDep;
                    half3 rgb; half a;
                    if (_CxMode < 21.5)
                    {
                        half3 rim = CM_Smooth01(saturate((vn - _CxB.x) / max(_CxB.y - _CxB.x, 1e-4))) * _CxC.rgb;
                        rgb = c * (0.25 + 0.75 * U * l) + rim;
                        float z = -(i.worldPos.y - CM_ObjOrigin(i).y) / us;                                  // GW2 z (down) above the model origin
                        half h = CM_Smooth01(saturate((z - _CxD.y) / max(_CxD.z, 1e-4)));
                        half M = CM_FIRE_TEX(_MaskTex, float2(c.r, c.g + t * _CxD.w) * _CxE.x).r;
                        a = a0 * _CxA.w * h * M;
                        if (_CxMode > 20.5) a *= CM_Smooth01(saturate((M - _CxD.x + 0.5) / 0.5));
                    }
                    else
                    {
                        rgb = c * U * l;
                        half M = CM_FIRE_TEX(_MaskTex, float2(g1.x * _CxE.x, g1.y * _CxE.x + t * _CxF.x)).r;
                        half m = pow(abs(M), _CxE.y), gr = pow(saturate(g1.y + _CxE.z), _CxE.w), k = m + gr;
                        a = a0 * CM_Smooth01(saturate((k * gr - _CxD.x + 0.5) / 0.5)) * _CxA.w * k * gr;
                    }
                    o = half4(CM_VdL(rgb) * a, a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 23.5)
                {
                    // 23: 1765259 "Portal" (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): tint.w opens it; the hole (cutout t2 _MaskTex .r) at q +
                    // a height (t1 _VdTex) parallax; the background (t0 _MainTex) parallax-scrolled. Flow t4 (_FlowTex), mask t5 (_SwB .a).
                    // _CxA open, _CxB (ismaya, depa, scrollr, 0), _CxC uva, _CxD tint, _CxE modlpos (GW2 units x 0.01, UNPROVEN)
                    half k1 = CM_Smooth01(saturate((_CxD.w - 0.35) * 1.538462)), k2 = CM_Smooth01(saturate(_CxD.w * 2.857143));
                    float2 p = CM_FIRE_TEX(_FlowTex, g0 + frac(t * float2(-0.15, 0.2)) + 0.01 * _CxE.xy).rg * 2 - 1;
                    float2 q0 = lerp(p, g0, 0.2);
                    half Mk = CM_FIRE_TEX(_SwB, g0 + frac(t * float2(0.5, -0.3)) + q0).a;
                    half E = lerp(Mk, 1, k1) * k2;
                    float2 q = (g0 - 0.5) * _CxA.xy + 0.1 * q0 + 0.5;
                    float h = (CM_FIRE_TEX(_VdTex, q).r - 0.5) * 0.1 * _CxB.x;
                    float2 vt = Vts.xy;
                    half a = E * CM_FIRE_TEX(_MaskTex, q + h * vt).r;
                    clip(a - _Cutoff);
                    float z = _CxB.x * _CxB.y;
                    float2 ub = g0 * _CxC.xy + _CxC.zw + float2(0, abs(z) * frac(_CxB.z)) - z * vt * float2(1, 0.75);
                    o = half4(CM_VdL(CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y))).rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                // ---- census batch 04 (amat_census/read/batch_04.md, ps read 2026-11-07): modes 24-29
                if (_CxMode < 25.5)
                {
                    // 24 / 25 "REP" (1009476 / 543090; stored blend One / InvSrcColor; fog to black): w = (smooth01(sat(V.N')) + 1 - smooth01(sat(up))) repfade, N' the
                    // normal map (_BumpMap); T = base diffade; rgb = 2 T repcolr w; a = F T.a. 24 = 1009476: F = soft(depfade); 25 = 543090: a
                    // height reveal F = sat((z - modlpos.z - m) / (-120 repcolr.w - m)), m = min(120 - 120 repcolr.w, 1), z the object height
                    // (UNPROVEN). _CxA repcolr, _CxB (repfade, diffade, modlpos.z)
                    float3 nt = UnpackNormal(CM_TEX(_BumpMap, i.uv01.xy));
                    float3 Bn = cross(Nw, normalize(i.worldTangent.xyz)) * (i.worldTangent.w < 0 ? -1 : 1);
                    float3 N = normalize(nt.x * normalize(i.worldTangent.xyz) + nt.y * Bn + nt.z * Nw);
                    half w = (CM_Smooth01(saturate(dot(Vw, N))) + 1 - CM_Smooth01(saturate(N.y))) * _CxB.x;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy)) * _CxB.y;
                    half F;
                    if (_CxMode < 24.5) F = sDep;
                    else
                    {
                        float m = min(120 - 120 * _CxA.w, 1);
                        F = saturate((Pw.z - CM_ToGW2(CM_ObjOrigin(i)).z / us - _CxB.z - m) / (-120 * _CxA.w - m));
                    }
                    half a = F * T.a;
                    o = half4(CM_VdL(2 * T.rgb * _CxA.rgb * w) * a, a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 26.5)
                {
                    // 26: 959278 two-step dissolve (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): gp = g + perturb((g + t perturb.zw) perturb.y)
                    // perturb.x; x1 = step of B (t2 _MaskTex .r) by stpbmin with stpbcol.w, x stpbcol.x; x2 = step of T.a by stepmin with stepcol.w,
                    // x stepcol.x; a = x1 x2 soft. _CxA perturb, _CxB (stepmin, stepcol.x, stepcol.w), _CxC (stpbmin, stpbcol.x, stpbcol.w)
                    float2 P = CM_FIRE_TEX(_PerturbTex, (g0 + t * _CxA.zw) * _CxA.y).rg * 2 - 1;
                    float2 gp = g0 + P * _CxA.x;
                    half B = CM_FIRE_TEX(_MaskTex, gp).r;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(gp.x, 1 - gp.y)));
                    float sb = _CxC.x, s = _CxB.x;
                    half x1 = CM_Smooth01(saturate((sb * B + sb * _CxC.z - sb) / max(1 - sb, 1e-4))) * _CxC.y;
                    half x2 = CM_Smooth01(saturate((s * T.a + s * _CxB.z - s) / max(1 - s, 1e-4))) * _CxB.y;
                    half a = x1 * x2 * sDep;
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(T.rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
            }
            if (_CxMode < 27.5)
            {
                // 27: 2999483 "ICE" (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): two scrolled normal-map taps (_BumpMap) bent toward the
                // geometric normal by mask.r (_MaskTex at uvc), a reflection (the probe stands in for GW2's cube; reflect sign UNPROVEN);
                // _CxA uva, _CxB uvb, _CxC uvc
                float3 n1 = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0 * _CxA.xy + frac(t * _CxA.zw)));
                float3 n2 = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0 * _CxB.xy + frac(t * _CxB.zw)));
                float3 nt = normalize(n1 + n2);
                float3 Bn = cross(Nw, normalize(i.worldTangent.xyz)) * (i.worldTangent.w < 0 ? -1 : 1);
                float3 N1 = normalize(nt.x * normalize(i.worldTangent.xyz) + nt.y * Bn + nt.z * Nw);
                half4 M = CM_FIRE_TEX(_MaskTex, g0 * _CxC.xy + frac(t * _CxC.zw));
                float3 N2 = lerp(N1, Nw, 0.4 * M.r);
                half f = abs(dot(N1, Vw));
                half kx = CM_Smooth01(saturate((1 - f) / 0.9)), ky = CM_Smooth01(saturate((2 - f) / 1.3)), kz = CM_Smooth01(saturate((f - 0.1) / 0.4));
                half4 Ep = UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, reflect(-Vw, N2), 0);
                half3 E = DecodeHDR(Ep, unity_SpecCube0_HDR);
                E = IsGammaSpace() ? E : LinearToGammaSpace(max(E, 0));
                half3 rgb = E * half3(0.95, 1.1, 1.2) + kx * half3(0.2, 0.4, 0.6);
                half a = ky * kz * sDep * M.a * 0.5 * (rgb.r + 1);                              // GW2's E.a: 1 for the probe stand-in
                clip(a - _Cutoff);
                o = half4(CM_VdL(rgb), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            if (_CxMode < 28.5)
            {
                // 28: 54545 flicker core (stored blend One / InvSrcColor; fog to black): k = 1 + 0.05 |...| of GW2's Time.yzw
                // (CM_GW2Time); c = lerp(k T L, k T, T.a) G (1 - (1 - sat(N.V))^2); out (c fadeadd diffade, 0). L t1 (_FrMask, uv1), G t2 (_DetailMod, uv2)
                float4 clock = CM_GW2Time();
                half k = 1 + 0.05 * abs(2 * clock.w * clock.z + clock.z * clock.y + 3 * clock.w * clock.y);
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, i.uv01.xy));
                half3 L = CM_TEX(_FrMask, i.uv01.zw).rgb, Gm = CM_TEX(_DetailMod, i.uv23.xy).rgb;
                half e = 1 - saturate(dot(Nw, Vw));
                half3 c = lerp(k * T.rgb * L, k * T.rgb, T.a) * Gm * (1 - e * e);
                o = half4(CM_VdL(c * _CxA.x * _CxA.y), 0);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            if (_CxMode < 29.5)
            {
                // 29: 54330 triple ramp (stored blend One / InvSrcColor): every map at (v, 1 - v), v = N.V signed; k = sat(1 - t2.r)^inpow;
                // o = soft(17) k t1 fadeadd diffade t0. t0 _MainTex, t1 _FrRamp, t2 _FrMask. _CxA (fadeadd, diffade, inpow)
                float v = dot(Nw, Vw);
                float2 q = float2(v, 1 - v);
                half k = pow(max(saturate(1 - CM_TEX_CLAMP(_FrMask, q).r), 1e-5), _CxA.z);
                half4 r = sDep * k * CM_TEX_CLAMP(_FrRamp, q) * _CxA.x * _CxA.y * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, q));
                o = half4(CM_VdL(r.rgb), r.a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            if (_CxMode < 30.5)
            {
                // 30: 53312 (batch 06; 2x multiply, fog to grey): c = 0.5 + ramp(|N.V|).r (modxcol - 0.5), alpha 0.5
                half r = CM_TEX(_FrRamp, CM_NN(abs(dot(Nw, Vw)))).r;
                half4 c = half4(0.5 + r * (_SwColor.rgb - 0.5), 0.5);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    c.rgb = 0.5 * pow(max(2 * c.rgb, 0), 2.2);
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0.5, 0.5, 0.5, 0.5));
                return c;
            }
        }
        // ---- census batches 11-15 (ps read 2026-11-07; integrate_phase2.md). None of these AMATs is in an export yet: the slot roles follow
        //      the specs (UNPROVEN until a materials.json shows them). GW2 uvs: g0..g2, g3; colour maps through CM_VdG, masks raw.
        float2 g3 = CM_FireG(i.uv23.zw);
        half4 vcx = i.color;   // the mesh's vertex colour (GW2's raw value)
        half nvS = dot(Nw, Vw), nvA = abs(nvS);
        half flick = CM_GW2Flicker();   // 57320's flicker (GW2's Time.z Time.w, as the rim glow)
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_CxMode < 48.5)
        {
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 37.5)
            {
                if (_CxMode < 31.5)
                {
                    // 31: 959534 screenstep (batch 11; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour). off = pert(flow(g0 flowscl)) flow; A = t0(g1 + off).r
                    // (texbias dropped); U = g0 difscal + off; n = screen(noise(0.5 U + t scroll), noise(U + t scroll)); s = smooth01(sat((n - step.xz) /
                    // (step.yw - step.xz))); col = lerp(colorh, colorl, s.x); a = A s.y mask(g0).r col.a. _MainTex A, _FlowTex, _VdTex noise, _MaskTex.
                    // _CxA step, _CxB (flow, flowscl, difscal), _CxC scroll, _CxD colorh, _CxE colorl
                    float2 off = (CM_FIRE_TEX(_FlowTex, g0 * _CxB.y).rg * 2 - 1) * _CxB.x;
                    float2 ua = g1 + off, U = g0 * _CxB.z + off;
                    half A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y))).r;
                    half na = CM_FIRE_TEX(_VdTex, 0.5 * U + t * _CxC.xy).r, nb = CM_FIRE_TEX(_VdTex, U + t * _CxC.xy).r;
                    half n = na + nb - na * nb;
                    half sx = CM_Smooth01(CM_LinStep(n, _CxA.x, _CxA.y)), sy = CM_Smooth01(CM_LinStep(n, _CxA.z, _CxA.w));
                    half4 col = lerp(_CxD, _CxE, sx);
                    half a = A * sy * CM_FIRE_TEX(_MaskTex, g0).r * col.a;
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(col.rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 32.5)
                {
                    // 32: 3790450 maskstep (batch 11; One / InvSrcAlpha, fog to black): C = colour(g1 colscl + pert(distort(g0 distscl)) distamt); Mv = mask(g0)
                    // vc.a (v2.w = the vertex alpha); out = (C Mv + smooth01(sat((Mv - minstep) / (maxstep - minstep)))) soft, per channel.
                    // _MainTex C, _MaskTex M, _PerturbTex distort. _CxA (distscl, distamt, colscl), _CxB (minstep, maxstep), _CxH.x depfade
                    float2 uc = g1 * _CxA.z + (CM_FIRE_TEX(_PerturbTex, g0 * _CxA.x).rg * 2 - 1) * _CxA.y;
                    half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)));
                    half4 Mv = CM_FIRE_TEX(_MaskTex, g0) * vcx.a;
                    float d = _CxB.y - _CxB.x;
                    half4 st = CM_Smooth01(saturate((Mv - _CxB.x) / (abs(d) > 1e-6 ? d : 1e-6)));
                    half4 r = (C * Mv + st) * sDep;
                    o = half4(CM_VdL(max(r.rgb, 0)), r.a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 33.5)
                {
                    // 33: dualflow (batch 11; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): _VdSub 0 = 3769745, 1 = 3769759. Two two-phase flows about the
                    // centre: A = FL(_MainTex, _FlowTex, difscl, flowspd, flow), B = FL(_VdTex, _FireFlowB, decscl, dflowsp, decflow); C = lerp(A, B, B.a) volcolo,
                    // C.a x mask(g0).g (_MaskTex); a = smooth01(sat((C.a step.y + step.x step.y - step.y) / (step.z - step.y))) step.w soft. 1: soft remapped
                    // by dtss, a x _SwB(g1 uvs.xy + uvs.zw).r, rgb 4 ovrb. _CxA (difscl, flowspd, flow), _CxB (decscl, dflowsp, decflow), _CxC volcolo, _CxD step,
                    // _CxE (dtss.x, dtss.y, the rgb scale), _CxF uvs
                    float2 FA = (CM_FIRE_TEX(_FlowTex, g0).rg * 2 - 1) * _CxA.z, FB = (CM_FIRE_TEX(_FireFlowB, g0).rg * 2 - 1) * _CxB.z;
                    float2 sA = (g0 - 0.5) * _CxA.x + 0.5, sB = (g0 - 0.5) * _CxB.x + 0.5;
                    float pa0 = frac(t * _CxA.y), pa1 = frac(t * _CxA.y - 0.5), pb0 = frac(t * _CxB.y), pb1 = frac(t * _CxB.y - 0.5);
                    float2 a0 = sA + FA * pa0, a1 = sA + FA * pa1;
                    half4 A = lerp(CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(a0.x, 1 - a0.y))), CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(a1.x, 1 - a1.y))), abs(2 * pa0 - 1));
                    half4 B = lerp(CM_VdG(CM_FIRE_TEX(_VdTex, sB + FB * pb0)), CM_VdG(CM_FIRE_TEX(_VdTex, sB + FB * pb1)), abs(2 * pb0 - 1));
                    half4 C = lerp(A, B, B.a) * _CxC;
                    C.a *= CM_FIRE_TEX(_MaskTex, g0).g;
                    half sf = sDep;
                    if (_VdSub > 0.5) sf = CM_Smooth01(CM_LinStep(sf, _CxE.x, _CxE.y));
                    half a = CM_Smooth01(saturate((C.a * _CxD.y + _CxD.x * _CxD.y - _CxD.y) / max(_CxD.z - _CxD.y, 1e-4))) * _CxD.w * sf;
                    if (_VdSub > 0.5) a *= CM_FIRE_TEX(_SwB, g1 * _CxF.xy + _CxF.zw).r;
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(_CxE.z * C.rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 34.5)
                {
                    // 34: 2127967 flowcutdye (batch 11; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): f = pert(flow((g3.x + frac(t flow.w), g3.y) flow.x))
                    // |vc.r|^flow.z flow.y (v3.x / v3.w = the vertex colour r / a); col = T(g0 + f inflow); C = cut(g1 + f cutflow + cutptrb
                    // pert(cutp(g2))).r; a = smooth01(sat((C step + vc.a step - step) / (1 - step))) fadedif soft; c = seq dye(2 col lerp(startcl, endcl,
                    // |vc.r|^powclr), dyemask(g0)); out (c soft, a). _FlowTex, _MainTex, _MaskTex cut, _PerturbTex, _DyeMask. _CxA flow, _CxB (inflow, cutflow,
                    // cutptrb, step), _CxC startcl, _CxD endcl, _CxE (powclr, fadedif)
                    float vr = abs(vcx.r);
                    float2 f = (CM_FIRE_TEX(_FlowTex, float2(g3.x + frac(t * _CxA.w), g3.y) * _CxA.x).rg * 2 - 1) * pow(max(vr, 1e-5), _CxA.z) * _CxA.y;
                    float2 uc = g0 + f * _CxB.x;
                    half3 col = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))).rgb;
                    half Cc = CM_FIRE_TEX(_MaskTex, g1 + f * _CxB.y + _CxB.z * (CM_FIRE_TEX(_PerturbTex, g2).rg * 2 - 1)).r;
                    float s = _CxB.w;
                    half a = CM_Smooth01(saturate((Cc * s + vcx.a * s - s) / max(1 - s, 1e-4))) * _CxE.y * sDep;
                    clip(a - _Cutoff);
                    half3 c = 2 * col * lerp(_CxC.rgb, _CxD.rgb, pow(max(vr, 1e-5), _CxE.x));
                    c = CM_DyeG(c, CM_FIRE_TEX(_DyeMask, g0), true, 1);
                    o = half4(CM_VdL(c * sDep), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 35.5)
                {
                    // 35: 2191510 screentile (batch 11; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): P = pert(perturb(uvss.z g0 + frac(t uvss.xy)));
                    // cu = g1 + cutptrb P (v saturated); s = smooth01(sat((cut(cu).r step + vc.a step - step) / (1 - step))) vc.r; e = smooth01(sat(2 cut(g0).r));
                    // a = s e soft; C = T(screen zotile + P perturb) (GW2's screen uv, v down); rgb = dye(C, dyemask(g0)) +
                    // sat(glow(g0).r glodif). _MainTex C, _PerturbTex, _MaskTex cut, _DyeMask, _VdTex glow. _CxA uvss, _CxB (cutptrb, step, zotile, perturb),
                    // _CxC.x glodif
                    float2 P = CM_FIRE_TEX(_PerturbTex, _CxA.z * g0 + frac(t * _CxA.xy)).rg * 2 - 1;
                    float2 cu = g1 + _CxB.x * P;
                    cu.y = saturate(cu.y);
                    float s0 = _CxB.y;
                    half sv = CM_Smooth01(saturate((CM_FIRE_TEX(_MaskTex, cu).r * s0 + vcx.a * s0 - s0) / max(1 - s0, 1e-4))) * vcx.r;
                    half e = CM_Smooth01(saturate(2 * CM_FIRE_TEX(_MaskTex, g0).r));
                    half a = sv * e * sDep;
                    clip(a - _Cutoff);
                    float2 sp = i.screenPos.xy / max(i.screenPos.w, 1e-6);
                    float2 us = float2(sp.x, 1 - sp.y) * _CxB.z + P * _CxB.w;
                    half3 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(us.x, 1 - us.y))).rgb;
                    half3 rgb = CM_DyeG(C, CM_FIRE_TEX(_DyeMask, g0), false, 1) + saturate(CM_FIRE_TEX(_VdTex, g0).r * _CxC.x);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 36.5)
                {
                    // 36: 2109677 (batch 11; One / InvSrcAlpha, fog to black): P = pert(perturb(g1)); M = mask(g2 + P masptrb); T = T(g0 + P difptrb);
                    // c = Dye2(T rgbover, dyemask(g0).rg) (hsgldr rows in _Dye1 / _Dye2); R = ramp(|N.V|).rgb T.a; w = (R M.rgb, M.a) diffade soft;
                    // out (w.rgb c, w.a R.r M.r diffade) (the alpha's second R.r M.r diffade as compiled). _CxA (masptrb, difptrb, diffade), _CxB rgbover
                    float2 P = CM_FIRE_TEX(_PerturbTex, g1).rg * 2 - 1;
                    half4 M = CM_FIRE_TEX(_MaskTex, g2 + P * _CxA.x);
                    float2 ut = g0 + P * _CxA.y;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                    half3 c = CM_DyeG(T.rgb * _CxB.rgb, half4(CM_FIRE_TEX(_DyeMask, g0).rg, 0, 0), true, 1);
                    half3 R = CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).rgb * T.a;
                    half4 w = half4(R * M.rgb, M.a) * _CxA.z * sDep;
                    o = half4(CM_VdL(max(c, 0)) * w.rgb, w.a * R.r * M.r * _CxA.z);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 37.5)
                {
                    // 37: dyescroll (batch 11): _VdSub 0 = 2485852 (SrcAlpha / One, AlphaRef on T.a), 1 = 2672317 (One / InvSrcAlpha, scalar mask). P =
                    // pert(perturb(g1 + t ptrscro)); U = g0 + strength(g0).rg P perturb + t difscro; T = T(U); 0: a fake sun shade lt = sat(1 - n.L) ltamt from
                    // the normal map at U (the main light's direction in the tangent frame; no light is added); w = mask(g0 + t mskscr +
                    // P pmask).rgb ramp(|N.V|).rgb T.a diffade soft lt; out (w dye(T, dyemask(g2 + t dyescr)), T.a). 1: a = sat(soft mask.r ramp.r T.a diffade),
                    // out (dye a, T.a a). _PerturbTex, _FrMask strength, _MaskTex, _FrRamp, _DyeMask, _BumpMap.
                    // _CxA (ptrscro, difscro), _CxB (mskscr, dyescr), _CxC (perturb, pmask, ltamt, diffade)
                    float2 P = CM_FIRE_TEX(_PerturbTex, g1 + t * _CxA.xy).rg * 2 - 1;
                    float2 U = g0 + CM_FIRE_TEX(_FrMask, g0).rg * P * _CxC.x + t * _CxA.zw;
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(U.x, 1 - U.y)));
                    half3 dy = CM_DyeG(T.rgb, CM_FIRE_TEX(_DyeMask, g2 + t * _CxB.zw), false, 1);
                    half3 Mk = CM_FIRE_TEX(_MaskTex, g0 + t * _CxB.xy + P * _CxC.y).rgb;
                    half3 R = CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).rgb;
                    if (_VdSub < 0.5)
                    {
                        clip(T.a - _Cutoff);
                        float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, U));
                        float3 Ld = _WorldSpaceLightPos0.xyz;
                        Ld = dot(Ld, Ld) > 1e-8 ? normalize(Ld) : float3(0, 1, 0);
                        float3 Tn = normalize(i.worldTangent.xyz), Bn = cross(Nw, Tn) * (i.worldTangent.w < 0 ? -1 : 1);
                        half lt = saturate(1 - dot(nt, float3(dot(Ld, Tn), dot(Ld, Bn), dot(Ld, Nw)))) * _CxC.z;
                        half3 w = Mk * R * T.a * _CxC.w * sDep * lt;
                        o = half4(CM_VdL(max(dy, 0)) * w, T.a);
                    }
                    else
                    {
                        half a = saturate(sDep * Mk.r * R.r * T.a * _CxC.w);
                        o = half4(CM_VdL(max(dy, 0)) * a, T.a * a);
                    }
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
            }
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_CxMode < 43.5)
            {
                if (_CxMode < 38.5)
                {
                    // 38: 2293356 shlayer (batch 11; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour; SH-lit): P = pert(pa(g2)) perta + pert(pb(g3)) pertb;
                    // a = soft alpha(g4 + P).r alpha(g4).r smooth01(sat((dist - distfad.x) / (distfad.y - distfad.x))) deffade (g4 the fifth UV set,
                    // dist the camera distance in GW2 units); G = layer(g1 + P); col = 2 modcol lerp(T(g0 + P), G.rgb,
                    // sat(2 G.a - 1)); L = SH(N) + the main light sat(N.L) (Unity's; no light added). _MainTex, _PerturbTex a, _FrPerturb b, _MaskTex alpha,
                    // _VdTex layer. _CxA (perta, pertb, deffade), _CxB distfad, _CxC modcol
                    float2 P = (CM_FIRE_TEX(_PerturbTex, g2).rg * 2 - 1) * _CxA.x + (CM_FIRE_TEX(_FrPerturb, g3).rg * 2 - 1) * _CxA.y;
                    float dist = length(_WorldSpaceCameraPos - i.worldPos) / us;
                    float2 g4 = float2(i.uv4.x, 1 - i.uv4.y);
                    half a = sDep * CM_FIRE_TEX(_MaskTex, g4 + P).r * CM_FIRE_TEX(_MaskTex, g4).r * CM_Smooth01(CM_LinStep(dist, _CxB.x, _CxB.y)) * _CxA.z;
                    clip(a - _Cutoff);
                    half4 G = CM_VdG(CM_FIRE_TEX(_VdTex, g1 + P));
                    float2 uc = g0 + P;
                    half3 col = 2 * _CxC.rgb * lerp(CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))).rgb, G.rgb, saturate(2 * G.a - 1));
                    float3 Ld = _WorldSpaceLightPos0.xyz;
                    Ld = dot(Ld, Ld) > 1e-8 ? normalize(Ld) : float3(0, 1, 0);
                    half3 L = max(ShadeSH9(float4(Nw, 1)), 0) + _LightColor0.rgb * saturate(dot(Nw, Ld));
                    o = half4(CM_VdL(col) * L, a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_CxMode < 39.5)
                {
                    // 39: PMG perturbed-mask glow (batch 12; stored blend One / InvSrcAlpha, no fog): _VdSub 0 = 2412338, 1 = 2485593, 2 = 2384301.
                    // PA / PB = pert(_PerturbTex / _FrPerturb (g2 ptrbsc + frac(-t scrptrb))), P.xy = PA perturb.x + PB perturb.y, P.zw = PA perturb.z + PB
                    // perturb.w; fr = min(sstep(N.V signed; fresmin, fresmax), 1). 0 / 1: m = mask(g1 ..).r, uvG = g0 + frac(t scrms) + P.xy m, a0 = noise(uvG).r
                    // sstep(m; msmin, msmax) diffade, k = sstep(a0; stepmin, stepmax) soft fr, C = palette (_FireDye) | dye(base) sat(4 lum base) + glow(uvG)
                    // glofade, out k (C a0, a0). 2: the flicker step on two noises (spec). _MaskTex mask, _VdTex noise A, _FrMask noise B, _SwB glow, _DyeMask.
                    // _CxA scrptrb, _CxB (ptrbsca, ptrbscb, scrmsbu, scrmsbv), _CxC perturb, _CxD (msmin, msmax, stepmin, stepmax), _CxE (fresmin, fresmax,
                    // glofade, diffade), _CxF (tmstpa, tmstpb)
                    float2 PA = CM_FIRE_TEX(_PerturbTex, g2 * _CxB.x + frac(-t * _CxA.xy)).rg * 2 - 1;
                    float2 PB = CM_FIRE_TEX(_FrPerturb, g2 * _CxB.y + frac(-t * _CxA.zw)).rg * 2 - 1;
                    float4 P = float4(PA * _CxC.x + PB * _CxC.y, PA * _CxC.z + PB * _CxC.w);
                    half fr = min(CM_Smooth01(CM_LinStep(nvS, _CxE.x, _CxE.y)), 1);
                    half K = sDep * fr;
                    if (_VdSub < 1.5)
                    {
                        float2 um = g1 + P.zw - 0.5 * (_CxC.z + _CxC.w);
                        half m = CM_FIRE_TEX(_MaskTex, um).r;
                        float2 uG = g0 + frac(t * _CxB.zw) + P.xy * m;
                        half a0 = CM_FIRE_TEX(_VdTex, uG).r * CM_Smooth01(CM_LinStep(m, _CxD.x, _CxD.y)) * _CxE.w;
                        half k = CM_Smooth01(CM_LinStep(a0, _CxD.z, _CxD.w)) * K;
                        half3 C = _FireDye.rgb;
                        if (_VdSub > 0.5)
                        {
                            half3 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g0.x, 1 - g0.y))).rgb;
                            C = CM_DyeG(B, CM_FIRE_TEX(_DyeMask, g0), false, 1) * saturate(4 * dot(B, half3(0.3, 0.59, 0.11)));
                        }
                        C += CM_VdG(CM_FIRE_TEX(_SwB, uG)).rgb * _CxE.z;
                        o = half4(CM_VdL(max(C, 0)) * a0 * k, a0 * k);
                    }
                    else
                    {
                        half m = CM_FIRE_TEX(_MaskTex, g1 + P.zw).r;
                        float2 uG = g0 + frac(t * _CxB.zw) + P.xy;
                        half fl = max(sin(t * _CxF.x), 0) + max(sin(t * _CxF.y), 0);
                        half nB = CM_FIRE_TEX(_FrMask, uG).r, nA = CM_FIRE_TEX(_VdTex, uG).r;
                        half s = saturate((fl + nB) * _CxD.z);
                        half s1 = CM_Smooth01(saturate(m * s * nB * nA / max(1 - s * m, 1e-4)));
                        half q = m * s1 * nA;
                        half4 k7 = CM_FIRE_TEX(_DyeMask, g3);
                        half3 Pl = _FireDye.rgb;   // dyedot .. dyedotd: the runtime palette, one white stand-in
                        half3 dye = min(saturate((k7.r + k7.g) * Pl) + saturate((k7.b + k7.a) * Pl), 1);
                        half3 C = dye + dot(dye, half3(0.3, 0.59, 0.11)) * CM_VdG(CM_FIRE_TEX(_SwB, uG)).rgb * _CxE.z;
                        half Kd = _CxE.w * K;
                        o = half4(CM_VdL(C) * q * saturate(4 * q) * Kd, q * saturate(4 * s1 * nA) * Kd);
                    }
                    return o;
                }
                if (_CxMode < 40.5)
                {
                    // 40: palette noise (batches 12 / 15; One / InvSrcAlpha, fog to black): _VdSub 0 = 2179323 (palnoise mode 0), 1 = 2179209 (TriNoiseDye, its
                    // 98 % twin). Nm = the mapped normal (_BumpMap, Unity's tangent frame); F = triplanar_w(Nm)(P, 0.1 flow.x, (0, t flow.z flow.x)) of flow .rg
                    // (raw); n = triplanar_w(N)(P, 0.1 noisscl, F flow.y + (0, t nscroll)) of noise .rgb; col = lerp(A, lerp(max(A, 0.001), Bc, sstep(n.r;
                    // stepmin, stepmax)), sat(n.r)), Bc = min(max(max(B, 0.001), highcol), 1) (A = _FireDye, B = _CxG: the palette with testdye folded in by
                    // the importer, white stand-ins); d = N.V; R = ramp(d + t rampspd); rs = sstep(R n; rstpmin, rstpmax); glow = nglowin 2 n col + rs (2 fr Bc +
                    // 2 col n); rgb = sat(col sat(d)) + 10 glowove glow; a = sat(d); M = mask(g0); 0: x = max(M.b, sat(1 - lerp((1 - min(|d|, 1))^frespow,
                    // 1, fresbia)) soft(M.g deptdis) M.r); 1: x = max(M.b, soft(M.g depdist) M.r); out (rgb, a) x^2 diffade. P = the object
                    // position. _FlowTex, _VdTex noise, _BumpMap, _FrRamp, _MaskTex. _CxA flow, _CxB (noisscl, nscroll, stepmin, stepmax), _CxC
                    // (rampspd, rstpmin, rstpmax, glowove), _CxD (fresnel, frespow, fresbia, nglowin), _CxE (deptdis, diffade), _CxF highcol, _CxG palette B
                    float3 Tn = normalize(i.worldTangent.xyz), Bn = cross(Nw, Tn) * (i.worldTangent.w < 0 ? -1 : 1);
                    float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0));
                    float3 Nm = normalize(nt.x * Tn + nt.y * Bn + nt.z * Nw);
                    float3 wm = max((abs(float3(Nm.x, Nm.z, -Nm.y)) - 0.2) * 7, 0);
                    wm /= max(wm.x + wm.y + wm.z, 1e-4);
                    float3 Po = CM_ObjG(i);
                    float sF = 0.1 * _CxA.x;
                    float2 fo = float2(0, t * _CxA.z) * _CxA.x;
                    float2 F = wm.x * CM_FIRE_TEX(_FlowTex, Po.yz * sF + fo).rg + wm.y * CM_FIRE_TEX(_FlowTex, Po.xz * sF + fo).rg
                             + wm.z * CM_FIRE_TEX(_FlowTex, float2(Po.x, -Po.y) * sF + fo).rg;
                    float2 n0 = F * _CxA.y + float2(0, t * _CxB.y);
                    float q = 0.1 * _CxB.x;
                    half3 n = tw.x * CM_FIRE_TEX(_VdTex, Po.yz * q + n0).rgb + tw.y * CM_FIRE_TEX(_VdTex, Po.xz * q + n0).rgb
                            + tw.z * CM_FIRE_TEX(_VdTex, float2(Po.x, -Po.y) * q + n0).rgb;
                    half3 Ac = _FireDye.rgb, Bc = min(max(max(_CxG.rgb, 0.001), _CxF.rgb), 1);
                    half3 col = lerp(Ac, lerp(max(Ac, 0.001), Bc, CM_Smooth01(CM_LinStep(n.r, _CxB.z, _CxB.w))), saturate(n.r));
                    half3 R = CM_TEX(_FrRamp, CM_NN(nvS + t * _CxC.x)).rgb;
                    half3 rs = CM_Smooth01(saturate((R * n - _CxC.y) / max(_CxC.z - _CxC.y, 1e-4)));
                    half om = 1 - min(nvA, 1);
                    half fr = pow(max(om, 1e-5), 20 * _CxD.x);
                    half3 glow = _CxD.w * 2 * n * col + rs * (2 * fr * Bc + 2 * col * n);
                    half3 rgb = saturate(col * saturate(nvS)) + 10 * _CxC.w * glow;
                    half a = saturate(nvS);
                    half3 M = CM_FIRE_TEX(_MaskTex, g0).rgb;
                    half sm = sceneD >= 0 && M.g * _CxE.x > 0 ? CM_Smooth01(saturate(dGap / (M.g * _CxE.x))) : 1;
                    half e = sm * M.r;
                    if (_VdSub < 0.5) e *= saturate(1 - lerp(pow(max(om, 1e-5), _CxD.y), 1, _CxD.z));
                    half x = max(M.b, e);
                    half wgt = x * x * _CxE.y;
                    o = half4(CM_VdL(rgb) * wgt, a * wgt);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 41.5)
                {
                    // 41: Dye2Ch (batch 12; fog to black): _VdSub 0 = 1862155, 1 = 3708480 (both One / InvSrcColor as stored), 2 = 1862147 (One / InvSrcAlpha as stored). 0 / 1:
                    // T = T(g0 + (t scrlspd, 0)); c = soft 2 T S(g0) vc.rgb vc.a diffade; rgb = Dye2(c, dyemask(g0).rg) (0: the rows' affine input T.a; 1: 1, x
                    // sat(4 lum(T S))) x sstep(N.V signed; 0, frsnstr). 2: c = Dye2(T, dyemask.rg) on 3x3 rows; out (c, ramp(|N.V|).r T.a) soft diffade, fog on
                    // all four. _MainTex, _DyeMask, _VdTex tint, _FrRamp. _CxA (scrlspd, frsnstr, diffade)
                    float2 ut = g0 + (_VdSub < 1.5 ? float2(t * _CxA.x, 0) : 0);
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                    half4 k = half4(CM_FIRE_TEX(_DyeMask, g0).rg, 0, 0);
                    if (_VdSub < 1.5)
                    {
                        half3 S = CM_VdG(CM_FIRE_TEX(_VdTex, g0)).rgb;
                        half3 c = sDep * 2 * T.rgb * S * vcx.rgb * vcx.a * _CxA.z;
                        half3 rgb = CM_DyeG(c, k, true, _VdSub < 0.5 ? T.a : 1);
                        if (_VdSub > 0.5) rgb *= saturate(4 * dot(T.rgb * S, half3(0.3, 0.59, 0.11)));
                        rgb *= CM_Smooth01(CM_LinStep(nvS, 0, _CxA.y));
                        o = half4(CM_VdL(max(rgb, 0)), 0);
                        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                        return o;
                    }
                    half w = sDep * _CxA.z;
                    o = half4(CM_VdL(max(CM_DyeG(T.rgb, k, true, 0), 0)), CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).r * T.a) * w;
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 42.5)
                {
                    // 42: 1423504 TriEdgeRim (batch 12; premultiplied, fog to black): Tri = triplanar_w(N)(P, 0.01 trscale, (0, t trscrol)) of _VdTex .rgb;
                    // edge = 3 Tri edgcol sstep(N.V; stepmin, stepmax); lit = sstep(V.Nmap; 0.25, 0.937183) smooth01(1 - sat(-Nmap.z)) (GW2 z down: -z = up);
                    // rgb = 0.88 lit 2 T repcolr + edge + 0.12; a = sat(2 T.a) soft flicker opacity mask(g1).r. _BumpMap, _MaskTex. _CxA (trscale, trscrol,
                    // stepmin, stepmax), _CxB edgcol, _CxC repcolr, _CxD.x opacity
                    float q = 0.01 * _CxA.x;
                    float2 so = float2(0, t * _CxA.y);
                    half3 Tri = tw.x * CM_FIRE_TEX(_VdTex, Pw.yz * q + so).rgb + tw.y * CM_FIRE_TEX(_VdTex, Pw.xz * q + so).rgb
                              + tw.z * CM_FIRE_TEX(_VdTex, float2(Pw.x, -Pw.y) * q + so).rgb;
                    half3 edge = 3 * Tri * _CxB.rgb * CM_Smooth01(CM_LinStep(nvS, _CxA.z, _CxA.w));
                    float3 Tn = normalize(i.worldTangent.xyz), Bn = cross(Nw, Tn) * (i.worldTangent.w < 0 ? -1 : 1);
                    float3 nt = UnpackNormal(CM_FIRE_TEX(_BumpMap, g0));
                    float3 Nm = normalize(nt.x * Tn + nt.y * Bn + nt.z * Nw);
                    half lit = CM_Smooth01(CM_LinStep(dot(Vw, Nm), 0.25, 0.937183)) * CM_Smooth01(1 - saturate(-Nm.y));
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g0.x, 1 - g0.y)));
                    half3 rgb = 0.88 * lit * 2 * T.rgb * _CxC.rgb + edge + 0.12;
                    half a = saturate(2 * T.a) * sDep * flick * _CxD.x * CM_FIRE_TEX(_MaskTex, g1).r;
                    o = half4(CM_VdL(rgb) * a, a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_CxMode < 43.5)
                {
                    // 43: 1485014 ScanStep (batch 12; premultiplied, no fog): p = pert(perturb(2 g1 perturb.z - t perturb.xy)) + pert(perturb(g1 perturb.z + t
                    // perturb.xy)); B = T(g0 + p perturb.w); S = scan(g2 + p perturb.w slpertr) scanlb; rgb = (2 B S slcol + 2 sstep(B; step) difcol) os;
                    // a = min(sstep(dist; near, far) soft, 1) (dist = the camera distance, GW2 units). _PerturbTex, _VdTex scan. _CxA perturb, _CxB (step.x,
                    // step.y, slpertr, scanlb), _CxC difcol, _CxD slcol, _CxE (os, near, far)
                    float2 p = CM_FIRE_TEX(_PerturbTex, 2 * g1 * _CxA.z - t * _CxA.xy).rg * 2 - 1 + CM_FIRE_TEX(_PerturbTex, g1 * _CxA.z + t * _CxA.xy).rg * 2 - 1;
                    float2 ub = g0 + p * _CxA.w;
                    half3 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y))).rgb;
                    half3 S = CM_VdG(CM_FIRE_TEX(_VdTex, g2 + p * _CxA.w * _CxB.z)).rgb * _CxB.w;
                    half3 st = CM_Smooth01(saturate((B - _CxB.x) / max(_CxB.y - _CxB.x, 1e-4)));
                    half3 rgb = (2 * B * S * _CxD.rgb + 2 * st * _CxC.rgb) * _CxE.x;
                    float dist = length(_WorldSpaceCameraPos - i.worldPos) / us;
                    half a = min(CM_Smooth01(CM_LinStep(dist, _CxE.y, _CxE.z)) * sDep, 1);
                    return half4(CM_VdL(rgb) * a, a);
                }
            }
            if (_CxMode < 44.5)
            {
                // 44: NoiseFlowStep (batches 12 / 13; SrcAlpha / InvSrcAlpha, AlphaRef): _VdSub 0 = 2037941, 1 = 2044242, 2 = 2037972 (batch 13's "B13-NS",
                // the same body without the distance fade). f = pert(flow(g0)) flow.z flow.y; C = noiseA(g1 noiscal + f) noiseB(g3 noiscab + f; 1: g1) base(g2)
                // (1: x 2 base2(g3)); s = sstep(2 C.r; stepmin, stepmax) soft; a = s diffade; col = 4 C lerp(endcl, startcl, sstep(s; stepcol)) (1: 2 C);
                // 0: rgb = lerp(fog colour, col, 1 - sstep(dist; 100 neardis, 100 fardist)) (no other fog); 1 / 2: fog to colour (fogmod not ported).
                // _FlowTex, _MainTex, _VdTex noise A, _FrMask noise B, _MaskTex base 2. _CxA flow, _CxB (noiscal, noiscab, stepmin, stepmax), _CxC
                // (stepcol.x, stepcol.y, diffade), _CxD endcl, _CxE startcl, _CxF (100 neardis, 100 fardist)
                bool m1 = _VdSub > 0.5 && _VdSub < 1.5;
                float2 uf = g0;
                float2 f = (CM_FIRE_TEX(_FlowTex, float2(uf.x + t * _CxA.w, uf.y) * _CxA.x).rg * 2 - 1) * _CxA.z * _CxA.y;
                float2 unb = m1 ? g1 : g3;
                half3 C = CM_VdG(CM_FIRE_TEX(_VdTex, g1 * _CxB.x + f)).rgb * CM_VdG(CM_FIRE_TEX(_FrMask, unb * _CxB.y + f)).rgb
                        * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g2.x, 1 - g2.y))).rgb;
                if (m1) C *= 2 * CM_VdG(CM_FIRE_TEX(_MaskTex, g3)).rgb;
                half s = CM_Smooth01(CM_LinStep(2 * C.r, _CxB.z, _CxB.w)) * sDep;
                half a = s * _CxC.z;
                clip(a - _Cutoff);
                half3 col = (m1 ? 2 : 4) * C * lerp(_CxD.rgb, _CxE.rgb, CM_Smooth01(CM_LinStep(s, _CxC.x, _CxC.y)));
                o = half4(CM_VdL(col), a);
                if (_VdSub < 0.5)
                {
                    float dist = length(_WorldSpaceCameraPos - i.worldPos) / us;
                    o.rgb = lerp(unity_FogColor.rgb, o.rgb, max(1 - CM_Smooth01(CM_LinStep(dist, _CxF.x, _CxF.y)), 0));
                    return o;
                }
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            if (_CxMode < 45.5)
            {
                // 45: BEAM (batch 13; premultiplied, fog to black): _VdSub 0 = 2149780, 1 = 2063389. n = noise(g0 pscale + t (fscollu, fscollv) [x speedp]);
                // v = g0.y + n.g perturb - perturb / 2. 0: e = 2 min(v, 1 - v)(1 + 0.01 thick); s = min(sstep(|e|^20; stepmin, stepmax), 1); w = min(s, 1 -
                // floor(s)); K = soft ramp(|N.V|).rgb vc.a diffade mask(g0).rgb; out (s vc.rgb K, w K.r). 1: the lightning band of the spec (seq dye of
                // the constant red, rows hsarmr; masks t4 at g1, t5 at g2). _PerturbTex noise, _VdTex noise B, _FrRamp, _MaskTex, _FrMask,
                // _DyeMask. _CxA (pscale, perturb, thick | npertur, nexpo), _CxB (fscollu, fscollv, speedp, diffade), _CxC (stepmin, stepmax)
                bool b1 = _VdSub > 0.5;
                half2 n = CM_FIRE_TEX(_PerturbTex, g0 * _CxA.x + t * _CxB.xy * (b1 ? _CxB.z : 1)).rg;
                half v = g0.y + n.g * _CxA.y - 0.5 * _CxA.y;
                half3 R = CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).rgb;
                if (!b1)
                {
                    half e = 2 * min(v, 1 - v) * (1 + 0.01 * _CxA.z);
                    half s = min(CM_Smooth01(CM_LinStep(pow(abs(e), 20), _CxC.x, _CxC.y)), 1);
                    half w = min(s, 1 - floor(s));
                    half3 K = sDep * R * vcx.a * _CxB.w * CM_FIRE_TEX(_MaskTex, g0).rgb;
                    o = half4(CM_VdL(s * vcx.rgb * K), w * K.r);
                }
                else
                {
                    half3 c = 0.4 + 0.6 * CM_DyeG(half3(1, 0, 0), CM_FIRE_TEX(_DyeMask, g0), true, 1);
                    half e = min(v, saturate(1 - v));
                    half k = v >= 0.243 && v < 0.757 ? 1 : 0;
                    half go = min(150 * pow(max(e * (1 - k), 0), 3.6), 1);
                    half q = k * (1 - e); q *= q;
                    half m = min(4 * q * q, 1);
                    half G0 = pow(saturate(2 * q - 0.13), 30) + go;
                    half N2 = pow(abs(CM_FIRE_TEX(_VdTex, float2(g0.x, g0.y - 0.1 * t) + n * _CxA.z - 0.5 * _CxA.z).r), _CxA.w);
                    half G = q * N2 + G0;
                    half3 M4 = CM_FIRE_TEX(_MaskTex, g1).rgb, M5 = CM_FIRE_TEX(_FrMask, g2).rgb;
                    half W = _CxB.w * sDep;
                    half3 rgb = c * (c * m + G0) * (k + go) * (k + G) * R * M4 * M5 * W;
                    half dd = k * (1 - m) - G, xx = max(dd, 0);
                    o = half4(CM_VdL(max(rgb, 0)), (dd + 2 * xx * xx * (1 - dd)) * R.r * M4.r * M5.r * W);
                }
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            if (_CxMode < 46.5)
            {
                // 46: 2245549 TRI triplanar scroll (batch 13; SrcAlpha / InvSrcAlpha, AlphaRef, fog to black): a = soft ramp(N.V signed).r; p = triplanar
                // (P, 0.1 pscale, 0.1 pscale n.xy + t pscrol) of the perturb .rg (raw); C = triplanar(P, 0.1 difscal, p perturb + 0.1 difscal n.xy + t dscrol)
                // of T; out (2 C modxcol, a). P, n = the object position and normal. _PerturbTex, _FrRamp. _CxA (pscale, difscal, perturb), _CxB
                // (pscrolh, pscrolv, dscrolh, dscrolv), _CxC modxcol
                half a = sDep * CM_TEX_CLAMP(_FrRamp, CM_NN(nvS)).r;
                clip(a - _Cutoff);
                float3 Po = CM_ObjG(i);
                float2 no = CM_ToGW2(CM_ObjNormal(i, Nw)).xy;
                float ps = 0.1 * _CxA.x, ds = 0.1 * _CxA.y;
                float2 o1 = ps * no + t * _CxB.xy;
                float2 p = tw.x * CM_FIRE_TEX(_PerturbTex, Po.yz * ps + o1).rg + tw.y * CM_FIRE_TEX(_PerturbTex, Po.xz * ps + o1).rg
                         + tw.z * CM_FIRE_TEX(_PerturbTex, float2(Po.x, -Po.y) * ps + o1).rg;
                float2 o2 = p * _CxA.z + ds * no + t * _CxB.zw;
                float2 ux = Po.yz * ds + o2, uy = Po.xz * ds + o2, uz = float2(Po.x, -Po.y) * ds + o2;
                half3 C = tw.x * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ux.x, 1 - ux.y))).rgb + tw.y * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uy.x, 1 - uy.y))).rgb
                        + tw.z * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uz.x, 1 - uz.y))).rgb;
                o = half4(CM_VdL(2 * C * _CxC.rgb), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
            if (_CxMode < 47.5)
            {
                // 47: 3367772 DUO palette two-tone (batch 13; SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): e = sstep(|N.V|; falloff.xy) sstep(|N.V|;
                // falloff.zw) soft; p = pert(perturb(g0 prtbtil.xy + frac(t prtbtil.zw))); T = T(g0 diftil.xy + frac(t diftil.zw) + p prtbamt); M =
                // mask(g0).rg; a = e lerp(M.r, 1, M.g T.a); out (lerp(A, B, T.r), a) with A / B the palette (testdye folded in by the importer; white
                // stand-ins): _FireDye, _CxG. _PerturbTex, _MaskTex. _CxA falloff, _CxB prtbtil, _CxC diftil, _CxD.x prtbamt
                half e = CM_Smooth01(CM_LinStep(nvA, _CxA.x, _CxA.y)) * CM_Smooth01(CM_LinStep(nvA, _CxA.z, _CxA.w)) * sDep;
                float2 p = CM_FIRE_TEX(_PerturbTex, g0 * _CxB.xy + frac(t * _CxB.zw)).rg * 2 - 1;
                float2 ut = g0 * _CxC.xy + frac(t * _CxC.zw) + p * _CxD.x;
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                half2 M = CM_FIRE_TEX(_MaskTex, g0).rg;
                half a = e * lerp(M.r, 1, M.g * T.a);
                clip(a - _Cutoff);
                o = half4(CM_VdL(lerp(_FireDye.rgb, _CxG.rgb, T.r)), a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                return o;
            }
            if (_CxMode < 48.5)
            {
                // 48: palglow (batches 14 / 12; SrcAlpha / One, fog to black): _VdSub 0 = 2117074, 1 = 2013041, 2 = 2013064 (f2d03212). Ph = normalize(max(
                // palette, 0.001)) (_FireDye; the white stand-in gives 0.577). 0: p = pert(perturb(g1 + t ptrbu / v)); T = T(g0 + perturb p); a = soft T.a
                // vc.a; N = lerp(nintens, 1, noise(g2).r); Mk = mask(g3 mskscal + t msk u / v spd); rgb = 2 modx T Ph N Mk vc. 1: a = ramp(|N.V|).r T(g3).a
                // soft; N at g2 + perturb raw(perturb(g0 + t ..)); Mk at g1, unscrolled; no vc. 2: p raw at g0; n = lerp(nintens, 1, noise(g2 + p perturb).r);
                // B = T(g3); rgb = Ph B n mod(g1) modx diffade; a = 4 maskamt n ramp.r B.a soft (stored blend One / InvSrcAlpha). The UV sets
                // are the vertex shader's. _PerturbTex, _VdTex noise, _MaskTex mask / mod, _FrRamp. _CxA (modx, nintens, perturb, diffade), _CxB (ptrbu, ptrbv, mskuspd,
                // mskvspd), _CxC (mskscal, maskamt)
                half3 Ph = normalize(max(_FireDye.rgb, 0.001));
                float2 pr = CM_FIRE_TEX(_PerturbTex, (_VdSub < 0.5 ? g1 : g0) + t * _CxB.xy).rg;
                if (_VdSub < 0.5)
                {
                    float2 ut = g0 + _CxA.z * (pr * 2 - 1);
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ut.x, 1 - ut.y)));
                    half a = sDep * T.a * vcx.a;
                    clip(a - _Cutoff);
                    half N = lerp(_CxA.y, 1, CM_FIRE_TEX(_VdTex, g2).r);
                    half3 Mk = CM_FIRE_TEX(_MaskTex, g3 * _CxC.x + t * _CxB.zw).rgb;
                    o = half4(CM_VdL(2 * _CxA.x * T.rgb * Ph * N * Mk * vcx.rgb), a);
                }
                else if (_VdSub < 1.5)
                {
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g3.x, 1 - g3.y)));
                    half a = CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).r * T.a * sDep;
                    clip(a - _Cutoff);
                    half N = lerp(_CxA.y, 1, CM_FIRE_TEX(_VdTex, g2 + _CxA.z * pr).r);
                    o = half4(CM_VdL(2 * _CxA.x * T.rgb * Ph * N * CM_FIRE_TEX(_MaskTex, g1).rgb), a);
                }
                else
                {
                    half n = lerp(_CxA.y, 1, CM_FIRE_TEX(_VdTex, g2 + pr * _CxA.z).r);
                    half4 B = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(g3.x, 1 - g3.y)));
                    half a = 4 * _CxC.y * n * CM_TEX_CLAMP(_FrRamp, CM_NN(nvA)).r * B.a * sDep;
                    o = half4(CM_VdL(Ph * B.rgb * n * CM_VdG(CM_FIRE_TEX(_MaskTex, g1)).rgb * _CxA.x * _CxA.w), a);
                }
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                return o;
            }
        }
        // CENSUS-CFX-NEXT (the next batch's modes go above this line)
        return o;
    }
    if (_UseVolDecal > 0.5)
    {
        // GW2 53435 (see the header), in gamma.
        float3 scenePos = i.worldPos;
        if (_CameraDepthTexture_TexelSize.z > 16)
        {
            float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
            float3 ray = i.worldPos - _WorldSpaceCameraPos;
            scenePos = _WorldSpaceCameraPos + ray * (scene / max(i.screenPos.z, 1e-4));
        }
        else
        {
            // 2026-11-06: no depth texture (a VRChat world without a shadowed directional light): the scene point is
            // unknown, and the box's own faces drew the rune standing upright (Shield of Absorption's "big circle in
            // front"). The decal lies in the box's object XY plane through its origin (q.xy is the uv, z the depth
            // axis): project the view ray onto that plane, a flat floor at the box's centre.
            float3 o = CM_ObjOrigin(i);
            float3 n = CM_ObjZ(i);
            float3 ray = i.worldPos - _WorldSpaceCameraPos;
            float dn = dot(ray, n);
            float tp = abs(dn) > 1e-5 ? dot(o - _WorldSpaceCameraPos, n) / dn : -1;
            clip(tp);   // looking away from the plane: nothing to draw
            scenePos = _WorldSpaceCameraPos + ray * tp;
        }
        float3 q = CM_WorldToObj(i, scenePos) / max(_VdVolcove.x, 1e-4) * 0.5;
        half inside = max(1 - floor(2 * max(abs(q.z), max(abs(q.x), abs(q.y)))), 0);
        float2 uvd = saturate(q.xy + 0.5);
        float2 uv = float2(uvd.x, 1 - uvd.y);
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_VdMode > 199.5)
        {
            if (_VdMode > 299.5 && _VdMode < 399.5) return CensusR3VolDecal(i, q, inside, uv, fogColor);   // census r3 (GW2CensusR3.cginc)
            if (_VdMode > 699.5 && _VdMode < 799.5) return CensusR7Decal(i, scenePos, inside, uvd, uv);   // census r7
            if (_VdMode > 199.5 && _VdMode < 299.5) return CM_CensusR2Decal(i, uvd, inside, fogColor);   // census round r2 (GW2CensusR2.cginc)
        }
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_VdMode > 7.5 && _VdMode < 29.5)
        {
            // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
            if (_VdMode < 14.5)
            {
                if (_VdMode > 7.5 && _VdMode < 8.5)
                {
                    // 54170 / 54693 (read 2026-11-06): the diffuse x volcolo; its alpha stepped over [stepmin.x, 1] (+ stepcol.w)
                    half4 c8 = UNITY_SAMPLE_TEX2D(_MainTex, uv);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        c8.rgb = LinearToGammaSpace(c8.rgb);
                    #endif
                    c8 *= _VdVolcolo;
                    // 53817 (_VdSub 1; census batch 01, ps read 2026-11-07): a x sat(mask.r mask.a + alphoff) before the step
                    if (_VdSub > 0.5) { half4 mk8 = CM_TEX(_MaskTex, uv); c8.a *= saturate(mk8.r * mk8.a + _VdAdmult.z); }
                    float sm = _VdStepmin.x;
                    half s8 = CM_Smooth01(saturate((c8.a * sm + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x;
                    half a8 = inside * s8;
                    clip(a8 - _Cutoff);
                    // 2026-11-07 (census batch 01): GW2's ps doubles the colour (add r1.xyz, r1, r1 after x volcolo), no x inside
                    half4 o8 = half4(2 * c8.rgb, a8);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        o8.rgb = GammaToLinearSpace(max(o8.rgb, 0));
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o8, fogColor);
                    return o8;
                }
                if (_VdMode > 8.5 && _VdMode < 9.5)
                {
                    // 1009591 (read 2026-11-06: Dragonhunter 30250): the diffuse tiled in world XY (scaleuv) x volcolo; alpha =
                    // the box mask (.r) x inside x diffuse.a, stepped over step.xy (_VdStepmin.xy), AlphaRef-cut
                    float2 wp = float2(scenePos.x, scenePos.z) / max(_UnityScale, 1e-6);
                    float2 tu = float2(wp.x * _VdUvscale.x, -wp.y * _VdUvscale.y);          // GW2 (D3D) uv
                    half4 c9 = UNITY_SAMPLE_TEX2D(_MainTex, float2(tu.x, 1 - tu.y));
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        c9.rgb = LinearToGammaSpace(c9.rgb);
                    #endif
                    c9 *= _VdVolcolo;
                    half m9 = CM_TEX(_MaskTex, uv).r;
                    half s9 = CM_Smooth01(saturate((m9 * inside * c9.a - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4)));
                    clip(s9 - _Cutoff);
                    half3 rgb9 = 2 * c9.rgb;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        rgb9 = GammaToLinearSpace(max(rgb9, 0));
                    #endif
                    half4 o9 = half4(rgb9, s9);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o9, fixed4(0, 0, 0, 0));
                    return o9;
                }
                if (_VdMode > 9.5 && _VdMode < 10.5)
                {
                    // 544825 (read 2026-11-06): diffuse at the box uv pushed by a scrolling perturb (_VdTex .rg); x volcolo; alpha
                    // = c.a inside (AlphaRef cut); rgb = 4 pulse c.rgb; pulse = smooth01((Time.y Time.z + 3) / 6)
                    float t = _Time.y;
                    float2 gu = uvd;
                    float2 ps = gu + t * _PxScroll.xy;                                       // panimu, panimv
                    float2 p10 = CM_TEX(_VdTex, float2(ps.x, 1 - ps.y)).rg * 2 - 1;
                    float2 uc = gu + 2 * _PxScroll.z * p10.yx;                               // decptrb; u takes p.y, v takes p.x
                    half4 c10 = UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y));
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        c10.rgb = LinearToGammaSpace(c10.rgb);
                    #endif
                    c10 *= _VdVolcolo;
                    half a10 = c10.a * inside;
                    clip(a10 - _Cutoff);
                    float4 clock = CM_GW2Time();
                    half pulse = CM_Smooth01(saturate((clock.y * clock.z + 3) / 6));
                    half3 rgb10 = 4 * pulse * c10.rgb;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        rgb10 = GammaToLinearSpace(max(rgb10, 0));
                    #endif
                    half4 o10 = half4(rgb10, a10);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o10, fixed4(0, 0, 0, 0));
                    return o10;
                }
                if (_VdMode > 10.5 && _VdMode < 11.5)
                {
                    // 958125 (read 2026-11-06): 48765's 2x multiply around grey; the diffuse scaled by decscl and pushed by a
                    // scrolled perturb (_VdTex .rg) x its own alpha; weight = inside x the stepped mask (_MaskTex .r) x volcolo.w
                    float t = _Time.y;
                    half mk = CM_TEX(_MaskTex, uv).r;
                    half k = inside * CM_Smooth01(saturate((mk - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * _VdVolcolo.w;
                    float2 ud = uvd * _PxScroll.w;                                            // decscl
                    float2 sp = ud + t * _PxScroll.xy;                                        // ptscrll
                    float2 p11 = CM_TEX(_VdTex, float2(sp.x, 1 - sp.y)).rg * 2 - 1;
                    p11 *= UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y)).a;
                    float2 uc = ud + _PxScroll.z * p11;                                       // perturb.x
                    half3 C = UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)).rgb;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        C = LinearToGammaSpace(C);
                    #endif
                    half4 om = 0.5 + k * half4(2 * C * _VdVolcolo.rgb - 0.5, -0.5);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);                          // as mode 2: the factor converts
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
                    return om;
                }
                if (_VdMode > 11.5 && _VdMode < 12.5)
                {
                    // 1998302 (read 2026-11-06): a world-tiled diffuse (scaleuv) pushed by two counter-scrolled perturb lookups
                    // (_VdTex); alpha = the perturbed box mask (_MaskTex .a) x inside x c.a stepped over glow.xy, x 2 opacity
                    float t = _Time.y;
                    float2 W = float2(scenePos.x, scenePos.z) / max(_UnityScale, 1e-6);
                    float2 w = float2(W.x, -W.y);                                              // GW2 (W.x, -W.y)
                    float2 uA = w * _PxScroll.xy + t * _PxScroll.zw;                          // pertuvs
                    float2 uB = w * _PxScroll.xy - 1.7 * t * _PxScroll.zw;
                    float2 p12 = CM_TEX(_VdTex, float2(uA.x, 1 - uA.y)).rg + CM_TEX(_VdTex, float2(uB.x, 1 - uB.y)).rg;
                    p12 = p12 * 2 - 2;
                    float2 ud = w * _VdUvscale.xy + t * _VdUvscale.zw + _PxPar.x * p12;      // scaleuv; perturb.x
                    float2 um = uvd + _PxPar.y * _PxPar.x * p12;                              // pertrbm.x
                    half m12 = CM_TEX(_MaskTex, float2(um.x, 1 - um.y)).a;
                    half4 c12 = UNITY_SAMPLE_TEX2D(_MainTex, float2(ud.x, 1 - ud.y));
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        c12.rgb = LinearToGammaSpace(c12.rgb);
                    #endif
                    half s12 = CM_Smooth01(saturate((m12 * inside * c12.a - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4)));
                    half a12 = 2 * s12 * _VdAdmult.y;                                         // opacity.x
                    clip(a12 - _Cutoff);
                    half3 rgb12 = 2 * c12.rgb * _VdAdmult.x * _SwColor.rgb;                   // glow.z, glowcol
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        rgb12 = GammaToLinearSpace(max(rgb12, 0));
                    #endif
                    half4 o12 = half4(rgb12, a12);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o12, fixed4(0, 0, 0, 0));
                    return o12;
                }
                if (_VdMode > 12.5 && _VdMode < 13.5)
                {
                    // 957604 (read 2026-11-06): a glow (_MainTex) zoomed about goffset in two cross-faded phases, tinted by the
                    // mask (_MaskTex rgb) plus glocol x mask.a; revealed per channel by the smoothstep map (_SwB) over 1 - glocol.w
                    float t = _Time.y;
                    float2 gu = uvd;
                    half3 S = saturate((CM_TEX(_SwB, uv).rgb - saturate(1 - _SwColor.w)) * 5);
                    S = S * S * (3 - 2 * S) * inside * _VdVolcolo.w * _VdAdmult.y;   // 2759351 (census batch 07): x diffade (1 for 957604)
                    half4 M = CM_TEX(_MaskTex, uv);
                    float2 gs = gu * _PxScroll.xy;                                             // gloscl
                    float2 ps = gs * _PxPar.y;                                                 // pscale
                    float2 pp = CM_TEX(_VdTex, float2(ps.x, 1 - ps.y)).rg * 2 - 1;
                    float2 c = _PxScroll.zw * _PxScroll.xy;                                    // goffset x gloscl
                    float2 d = c - gs - _PxPar.x * pp;                                         // perturb.x
                    float f0 = frac(t * _PxPar.z), f1 = frac(t * _PxPar.z + 0.5);             // gloscrl.x
                    float2 ua = d * (f0 + 0.75) + c, ub = d * (f1 + 0.75) + c;
                    half3 A = UNITY_SAMPLE_TEX2D(_MainTex, float2(ua.x, 1 - ua.y)).rgb;
                    half3 B = UNITY_SAMPLE_TEX2D(_MainTex, float2(ub.x, 1 - ub.y)).rgb;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        A = LinearToGammaSpace(A); B = LinearToGammaSpace(B);
                    #endif
                    half3 G = lerp(B, A, abs(2 * f1 - 1));
                    half3 col = (2 * _VdAdmult.x * M.rgb * G + M.a * _SwColor.rgb * (0.3 * abs(CM_GW2Time().z) + 0.3)) * _VdAdmult.y;   // 957604: (2, 1); 2759351: (glowbri, diffade)
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        col = GammaToLinearSpace(max(col, 0));   // the colour converts; S (a weight) stays linear
                    #endif
                    col *= S;
                    half4 o13 = half4(col, 0);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o13, fixed4(0, 0, 0, 0));
                    return o13;
                }
                if (_VdMode > 13.5 && _VdMode < 14.5)
                {
                    // 779685 (read 2026-11-06): 48765's 2x multiply around grey; the diffuse pushed by a zooming, cross-faded
                    // perturb (_VdTex .rg) x perturb.x, masked per axis by perturbmask (_MaskTex .rg)
                    float t = _Time.y;
                    float2 gu = uvd;
                    half k = inside * _VdVolcolo.w;
                    float2 qc = (gu - 0.5) * _PxPar.y;                                         // scalep
                    float fA = frac(t * _PxPar.z + 0.5), fB = frac(t * _PxPar.z);              // speedp
                    float2 ua = qc * (1 - 0.5 * fA) + 0.5, ub = qc * (1 - 0.5 * fB) + 0.5;
                    float2 pA = CM_TEX(_VdTex, float2(ua.x, 1 - ua.y)).rg * 2 - 1;
                    float2 pB = CM_TEX(_VdTex, float2(ub.x, 1 - ub.y)).rg * 2 - 1;
                    float2 p14 = lerp(pB, pA, abs(2 * fB - 1)) * _PxPar.x;                    // perturb.x
                    float2 uc = gu + p14 * CM_TEX(_MaskTex, uv).rg;
                    if (_VdSub > 0.5)
                    {
                        // 2502999 (_VdSub 1; census batch 01, ps read 2026-11-07): the same front end, alpha-blended (SrcAlpha / InvSrcAlpha):
                        // a = C.a inside volcolo.w (AlphaRef), rgb = C volcolo, fog to colour
                        half4 C1 = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)));
                        half a1 = C1.a * k;
                        clip(a1 - _Cutoff);
                        half4 o1 = half4(CM_VdL(C1.rgb * _VdVolcolo.rgb), a1);
                        UNITY_APPLY_FOG_COLOR(i.fogCoord, o1, fogColor);
                        return o1;
                    }
                    half3 C = UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)).rgb;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        C = LinearToGammaSpace(C);
                    #endif
                    half4 om = 0.5 + k * half4(2 * C * _VdVolcolo.rgb - 0.5, -0.5);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);                           // as mode 2
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
                    return om;
                }
            }
            // ---- census batch 01 volume decals (amat_census/read/batch_01.md, ps read 2026-11-07): modes 15-27, GW2 uvs (v down),
            // g = the box uv (uvd), W = GW2 world XY of the scene point; colours in gamma, converted at the end (weights stay linear)
            if (_VdMode > 14.5 && _VdMode < 27.5)
            {
                float t = _Time.y;
                float2 g = uvd;
                float2 W = float2(scenePos.x, scenePos.z) / max(_UnityScale, 1e-6);
                half4 o;
                if (_VdMode < 15.5)
                {
                    // 15: 1764051 (_VdSub 1, the hex layer) / 1764098: a hologram (One / InvSrcColor, fog to black). t0 scan colour,
                    // t1 detail mask (_VdTex .r), t2 hex (_SwB .g), t3 ramp (_MaskTex: r scanline gate, g alpha, b detail mix),
                    // t4 scanlines (_RampTex), t5 flow (_FlowTex)
                    float2 F = CM_FIRE_TEX(_FlowTex, float2(g.x * _PxScroll.x, g.y * _PxScroll.x + t * _PxScroll.y)).rg * 2 - 1;   // flowscl, flowspd
                    float2 p = 0.4 * F;
                    half3 M = CM_FIRE_TEX(_MaskTex, g + p).rgb;
                    half m = CM_FIRE_TEX(_MaskTex, g).g;
                    half x = CM_FIRE_TEX(_VdTex, g * _PxScroll.z + float2(0.2, t * _PxScroll.w) + p).r * m * _PxPar.z;   // dtlscl, dtlspd, dtlopct
                    half b = 0.95 * M.b;
                    half k = x + b * (b - x);
                    float2 uS = g * _PxPar.x;                                                              // slscale
                    half3 A = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uS.x + 0.6 * t, 1 - uS.y))).rgb;
                    half4 S = CM_FIRE_TEX(_RampTex, uS + float2(0, t * _PxPar.y)) * 1.5 * saturate(1 - M.r);   // slscrll
                    half4 E = half4(4 * _SwColor.rgb * (A * M.g + S.rgb), k);                              // color
                    half4 L = S * _SwColor * 0.55 * _SwColor;
                    half4 R = lerp(L, E, k) * m;
                    R.a *= inside;
                    if (_VdSub > 0.5)
                    {
                        R *= _PxPar.w;                                                                     // addopct
                        half H = CM_FIRE_TEX(_SwB, _VdAdmult.x * W + p + float2(0, _VdAdmult.y * t)).g;   // hexscll, hexscrl (Wg: no y flip)
                        half4 Hc = H * H * _PxAdd * m;                                                     // bkgrclr
                        Hc.a *= inside;
                        R = lerp(R, _VdAdmult.z * Hc, 0.38);                                               // hexopct
                    }
                    o = half4(CM_VdL(R.rgb) * R.a, R.a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_VdMode < 16.5)
                {
                    // 16: family 15's perturbed glow in a box (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour); c = _VdVolcolo (flwcntr / vcolor)
                    // stands for the vertex colour. _VdSub 1 = 1998234 (world uv, x mask.r opacity volcolr), 0 = 1765371 (box uv).
                    // t0 base, t1 perturb (_VdTex), t2 glow (_EmissionMap), t3 mask / perturbmask (_MaskTex .rg)
                    float2 w = 0.005 * float2(W.x, -W.y);
                    float2 gd = (_VdSub > 0.5 ? w : g) * _PxScroll.x + _PxScroll.yz;                      // dcscale, uoffset, voffset
                    float2 pp = w * _PxPar.x + t * _PxPar.yz + _PxAdd.xy;                                 // ptscale, xspeed / yspeed, xadd / yadd
                    half2 Mk = CM_FIRE_TEX(_MaskTex, _VdSub > 0.5 ? g : gd).rg;
                    float2 P = (CM_FIRE_TEX(_VdTex, pp).rg * 2 - 1) * _VdVolcolo.z * _PxPar.w;           // ptamnt
                    gd += Mk * P;
                    half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(gd.x, 1 - gd.y)));
                    half3 G = CM_VdG(UNITY_SAMPLE_TEX2D_SAMPLER(_EmissionMap, _MainTex, float2(gd.x, 1 - gd.y))).rgb;
                    float sm = _VdStepmin.x;
                    half st = CM_Smooth01(saturate((sm * C.a + sm * _VdVolcolo.w - sm) / max(1 - sm, 1e-4))) * _VdVolcolo.x * inside;
                    half3 gl = (2 * G * lerp(_VdStepcol.rgb, _SwColor.rgb, _VdVolcolo.y) + 0.001) * lerp(_VdStepcol.w, _SwColor.w, _VdVolcolo.y);   // glowcfb, glowcf
                    half a; half3 rgb;
                    if (_VdSub > 0.5) { a = Mk.r * st * _PxAdd.z; rgb = (C.rgb + gl) * _VdUvscale.rgb * _PxAdd.z * inside; }   // opacity, volcolr
                    else { a = st; rgb = C.rgb + gl; }
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_VdMode < 17.5)
                {
                    // 17: 1072599 (SrcAlpha / One, AlphaRef, fog to black): world-tiled base pushed by two counter-scrolled perturbs (_VdTex),
                    // x the perturbed box mask (_MaskTex .r); rgb = smooth(sat((C - glow.x) / (1 - glow.x))) glow.y
                    float2 w = float2(W.x * _VdUvscale.x, -W.y * _VdUvscale.y);                             // scaleuv
                    float2 P = ((CM_FIRE_TEX(_VdTex, w * _PxScroll.z + t * _PxScroll.xy).rg * 2 - 1)
                              + (CM_FIRE_TEX(_VdTex, w * _PxScroll.z - t * _PxScroll.xy).rg * 2 - 1)) * _PxScroll.w;   // perturb
                    float2 uc = w + 0.5 * P;
                    half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)));
                    half mk = CM_FIRE_TEX(_MaskTex, g + P).r;
                    half a = inside * C.a * mk * _VdAdmult.z;                                              // opacity
                    clip(a - _Cutoff);
                    half3 rgb = CM_Smooth01(saturate((C.rgb - _VdAdmult.x) / max(1 - _VdAdmult.x, 1e-4))) * _VdAdmult.y;   // glow
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_VdMode < 18.5)
                {
                    // 18: 3331271 (SrcAlpha / One, AlphaRef, fog to black, no inside test): mode 1's turning taps, four per map at the
                    // speeds outter (_SwRot) / inner (_SwRotB); t0 diffuse, t1 diffuseb (_VdTex), t2 topmask (_SwB), t3 bottonmask
                    // (_MaskTex), t4 midmask (_RampTex); colours _CxA-_CxH (.w the multiplier)
                    float qx = g.x - 0.5, qy = g.y - 0.5;
                    float4 sn, cs, sb, cb;
                    sincos(frac(t * _SwRot) * 6.28318, sn, cs);
                    sincos(frac(t * _SwRotB) * 6.28318, sb, cb);
                    float4 au = qx * cs - qy * sn + 0.5, av = qx * sn + qy * cs + 0.5;
                    float4 bu = qx * cb - qy * sb + 0.5, bv = qx * sb + qy * cb + 0.5;
                    half R = UNITY_SAMPLE_TEX2D(_MainTex, float2(au.x, 1 - av.x)).r, G = UNITY_SAMPLE_TEX2D(_MainTex, float2(au.y, 1 - av.y)).g;
                    half Bl = UNITY_SAMPLE_TEX2D(_MainTex, float2(au.z, 1 - av.z)).b, Al = UNITY_SAMPLE_TEX2D(_MainTex, float2(au.w, 1 - av.w)).a;
                    half3 colA = _CxA.w * Al * _CxA.rgb + _CxB.w * R * _CxB.rgb + _CxC.w * G * _CxC.rgb + _CxD.w * Bl * _CxD.rgb;   // alfa, reda, gren, blu
                    half r1 = CM_TEX(_VdTex, float2(bu.x, 1 - bv.x)).r, g1 = CM_TEX(_VdTex, float2(bu.y, 1 - bv.y)).g;
                    half b1 = CM_TEX(_VdTex, float2(bu.z, 1 - bv.z)).b, a1 = CM_TEX(_VdTex, float2(bu.w, 1 - bv.w)).a;
                    half al = ((R + G + Bl + Al) * CM_TEX(_MaskTex, float2(bu.y, 1 - bv.y)).r + r1) * CM_TEX(_RampTex, float2(bu.x, 1 - bv.x)).r + g1;
                    al = al * CM_TEX(_SwB, float2(bu.z, 1 - bv.z)).r + b1 + a1;
                    half3 colB = _CxE.w * r1 * _CxE.rgb + _CxF.w * g1 * _CxF.rgb + _CxG.w * b1 * _CxG.rgb + _CxH.w * a1 * _CxH.rgb;   // redb, greb, blub, alfb
                    clip(al - _Cutoff);
                    o = half4(CM_VdL((colA + colB) * _VdAdmult.x), al);                                  // admult
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_VdMode < 19.5)
                {
                    // 19: a sun-lit specular decal (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour). Lb = the main light in box space
                    // (GW2's VS: World^T shSunData; UNPROVEN axes). _VdSub 0 = 648022: t0 sparkle, t1 mask (_MaskTex .r), t2 normal
                    // (_BumpMap), t3 diffuseb (_VdTex); 1 = 643099: t0 base, t1 perturb (_VdTex), t2 mask (_MaskTex .r), t3 normal (_BumpMap)
                    float3 Lw = _WorldSpaceLightPos0.xyz;
                    Lw = dot(Lw, Lw) > 1e-8 ? normalize(Lw) : float3(0, 1, 0);
                    float3 Lb = normalize(CM_WorldToObj(i, CM_ObjOrigin(i) + Lw) - CM_WorldToObj(i, CM_ObjOrigin(i)));
                    half a; half3 rgb;
                    if (_VdSub < 0.5)
                    {
                        float2 u = g * _PxScroll.x;                                                        // difscal
                        float ta = t * _PxScroll.y;                                                        // animdif
                        half3 S = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x + ta, 1 - (u.y + ta)))).rgb
                                * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(0.3 * u.x + ta, 1 - (0.3 * u.y + ta)))).rgb
                                * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(ta - 0.7 * u.x, 1 - (ta - 0.7 * u.y)))).rgb;
                        float3 n = UnpackNormal(CM_FIRE_TEX(_BumpMap, g));
                        half s = pow(abs(dot(n, Lb)), _PxScroll.z);                                        // specpow
                        half wsum = inside + S.r * _PxScroll.w + s * _SwColor.x;                           // sparkb, speccol.x
                        rgb = S * _PxScroll.w + s * _SwColor.rgb + _VdVolcolo.rgb * CM_FIRE_TEX(_VdTex, g).rgb;
                        a = CM_Smooth01(saturate((CM_FIRE_TEX(_MaskTex, g).r - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * _VdVolcolo.w * wsum;
                    }
                    else
                    {
                        a = CM_Smooth01(saturate((CM_FIRE_TEX(_MaskTex, g).r - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * _VdVolcolo.w * inside;
                        float2 uP = g * _PxPar.x;                                                          // pertscl
                        float2 P = (CM_FIRE_TEX(_VdTex, uP + t * _PxPar.y).rg * 2 - 1) * (CM_FIRE_TEX(_VdTex, 2 * (uP - t * _PxPar.y)).rg * 2 - 1) * _PxPar.z;   // panim, perturb
                        float2 uc = g * _PxScroll.x + P;
                        float3 n = UnpackNormal(CM_FIRE_TEX(_BumpMap, g + 0.1 * P));
                        rgb = 2 * CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))).rgb * _VdVolcolo.rgb + pow(abs(dot(n, Lb)), _PxScroll.z) * _SwColor.rgb;
                    }
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_VdMode < 21.5)
                {
                    // 21: an eroding decal (20, 2491124's portal, is not ported). smoopac's two lanes step the phase (_VdSub 1: frac(smosped
                    // timec), 0: frac(drawin)); the erosion map (t0 .rg) is stepped against them over esoft / edgsoft. _VdSub 0 = 3331571
                    // (SrcAlpha / One, fog to black, no inside): tint; 1 = 3331537 (SrcAlpha / InvSrcAlpha, fog to colour): lerp(colorb, colora,
                    // mask) x noise x 2 ovrbri, t1 mask (_MaskTex .r) and t2 noise (_VdTex .rg) at the box mesh's uv0 (UNPROVEN slot roles:
                    // materials.json lists baseColor and noise only)
                    half2 E = UNITY_SAMPLE_TEX2D(_MainTex, uv).rg;
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        E = LinearToGammaSpace(half3(E, 0)).xy;                                            // data on the baseColor role: raw
                    #endif
                    float ph = frac(_VdSub > 0.5 ? _PxScroll.x * _PxScroll.y : _PxScroll.z);              // smosped, timec / drawin
                    half2 s = CM_Smooth01(saturate((ph - _PxPar.xz) / max(_PxPar.yw - _PxPar.xz, 1e-4)));   // smoopac
                    half2 e = CM_Smooth01(saturate((E - s) / max(_PxScroll.w, 1e-4)));                    // esoft / edgsoft
                    half x = e.x * e.y;
                    half a; half3 rgb;
                    if (_VdSub < 0.5) { a = x * _SwColor.w; rgb = _SwColor.rgb; }                          // tint
                    else
                    {
                        a = x * _VdAdmult.x * inside;                                                       // fade
                        float2 u0 = CM_FireG(i.uv01.xy);
                        half2 N = CM_FIRE_TEX(_VdTex, u0 + t * _VdUvscale.xy).rg;                           // nscrl
                        half mk = CM_FIRE_TEX(_MaskTex, u0).r;
                        rgb = lerp(_PxAdd.rgb, _SwColor.rgb, mk) * lerp(N.r, N.g, mk) * 2 * _VdAdmult.y;    // colorb, colora; ovrbri
                    }
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, _VdSub > 0.5 ? fogColor : fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_VdMode < 22.5)
                {
                    // 22: 56215 (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): a lit decal + env cube. t0 base, t1 cutout (_MaskTex .g),
                    // t2 normal (_BumpMap); light = the main light x sat(its elevation) + SH L0 (no Unity light added); the env cube is the
                    // reflection probe; V the box-space view vector (UNPROVEN, VS not read)
                    half k = saturate(CM_FIRE_TEX(_MaskTex, g).g + _VdAdmult.x);                            // cutfade
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
                    half a0 = T.a * saturate(2 * _VdVolcolo.w) * k;
                    float sm = _VdStepmin.x;
                    half a = CM_Smooth01(saturate((a0 * sm + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x * inside;
                    clip(a - _Cutoff);
                    float3 n = UnpackNormal(CM_FIRE_TEX(_BumpMap, g));
                    float3 V = normalize(CM_WorldToObj(i, i.worldPos) - CM_WorldToObj(i, _WorldSpaceCameraPos));
                    float3 Lw = _WorldSpaceLightPos0.xyz;
                    half el = dot(Lw, Lw) > 1e-8 ? saturate(normalize(Lw).y) : 0;
                    half3 sun = IsGammaSpace() ? _LightColor0.rgb : LinearToGammaSpace(max(_LightColor0.rgb, 0));
                    half3 sh0 = max(half3(unity_SHAr.w, unity_SHAg.w, unity_SHAb.w), 0);
                    sh0 = IsGammaSpace() ? sh0 : LinearToGammaSpace(sh0);
                    half3 lit = 2 * T.rgb * _VdVolcolo.rgb * (sun * el + sh0);
                    float3 rb = 0.54545 * n - float3(V.x, V.y, -V.z);
                    float3 rw = normalize(mul((float3x3)unity_ObjectToWorld, rb));
                    half3 E = DecodeHDR(UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, rw, 0), unity_SpecCube0_HDR);
                    E = IsGammaSpace() ? E : LinearToGammaSpace(max(E, 0));
                    half ndv = 1 - saturate(-V.z);
                    half f = (ndv * ndv * 0.25 + 0.75) * _SwColor.w * saturate(2 * _VdVolcolo.w - 1);          // envcr.w
                    o = half4(CM_VdL(lerp(lit, E * _SwColor.rgb, f)), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_VdMode < 23.5)
                {
                    // 23: the flow decal (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour, no inside test), tiers by _VdSub: 0 919273, 1 1821913
                    // (x lerp(1, sun, liteinf)), 2 1633468 (+ normal, SH + sun, env cube, spec), 3 3670585 (2 + the mask normals; GW2's
                    // engine-cube term not ported). t0 diffuse, t1 flow (_FlowTex), t2 decal (_VdTex), t3 decal flow (_PerturbTex), t4 mask
                    // (_MaskTex .g); t5 normal (_BumpMap), t6 cube (_EnvCube); t7 / t8 masknormal / masknormalen (_RampTex / _SwB)
                    float ph0 = frac(t * _PxScroll.x), ph1 = frac(t * _PxScroll.x - 0.5);                    // flowspd
                    half w = abs(2 * ph0 - 1);
                    float2 Fd = (CM_FIRE_TEX(_FlowTex, g).rg * 2 - 1) * _PxScroll.y;                        // flow
                    float2 ud = (g - 0.5) * _PxPar.x + 0.5;                                                 // difscl
                    float2 uA = ud + Fd * ph0, uB = ud + Fd * ph1;
                    half4 C = lerp(CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uA.x, 1 - uA.y))), CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uB.x, 1 - uB.y))), w);
                    float qh0 = frac(t * _PxScroll.z), qh1 = frac(t * _PxScroll.z - 0.5);                    // dflowsp
                    half w2 = abs(2 * qh0 - 1);
                    float2 Fe = (CM_FIRE_TEX(_PerturbTex, g).rg * 2 - 1) * _PxScroll.w;                     // decflow
                    float2 ue = (g - 0.5) * _PxPar.y + 0.5;                                                 // decscl
                    half4 D = lerp(CM_FIRE_TEX(_VdTex, ue + Fe * qh0), CM_FIRE_TEX(_VdTex, ue + Fe * qh1), w2);
                    C = lerp(C, D, D.a) * _VdVolcolo;
                    half x = CM_FIRE_TEX(_MaskTex, g).g * C.a;
                    half a = CM_Smooth01(saturate((x * _VdStepcol.y + _VdStepcol.x * _VdStepcol.y - _VdStepcol.y) / max(_VdStepcol.z - _VdStepcol.y, 1e-4))) * _VdStepcol.w;   // step
                    clip(a - _Cutoff);
                    half3 rgb = 2 * C.rgb;
                    half3 sun = IsGammaSpace() ? _LightColor0.rgb : LinearToGammaSpace(max(_LightColor0.rgb, 0));
                    if (_VdSub > 0.5 && _VdSub < 1.5) rgb *= lerp(1, sun, _PxPar.z);                         // liteinf
                    if (_VdSub > 1.5)
                    {
                        float3 Nf = normalize(lerp(UnpackNormal(CM_FIRE_TEX(_BumpMap, uA)), UnpackNormal(CM_FIRE_TEX(_BumpMap, uB)), w));
                        if (_VdSub > 2.5)
                            Nf = normalize(lerp(Nf, lerp(UnpackNormal(CM_FIRE_TEX(_SwB, g)), UnpackNormal(CM_FIRE_TEX(_RampTex, g)), _VdStepcol.x), _PxPar.w));   // msknrm
                        float3 Lw = _WorldSpaceLightPos0.xyz;
                        float3 Lwn = dot(Lw, Lw) > 1e-8 ? normalize(Lw) : float3(0, 1, 0);
                        half3 sh0 = max(half3(unity_SHAr.w, unity_SHAg.w, unity_SHAb.w), 0);
                        sh0 = IsGammaSpace() ? sh0 : LinearToGammaSpace(sh0);
                        rgb *= sh0 + saturate(Lwn.y) * sun;
                        float3 V = normalize(CM_WorldToObj(i, i.worldPos) - CM_WorldToObj(i, _WorldSpaceCameraPos));
                        float3 R = -0.54545 * Nf - V;
                        half4 Ec = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, _trilinear_repeat, R);
                        half3 E = Ec.rgb / max(Ec.a, 1e-3);
                        E *= E;
                        rgb = lerp(rgb, _SwColor.rgb * E, _SwColor.w);                                       // envcr
                        float3 Ls = normalize(CM_WorldToObj(i, CM_ObjOrigin(i) + Lwn) - CM_WorldToObj(i, CM_ObjOrigin(i)));   // UNPROVEN, as mode 19
                        float2 hv = Nf.xy * 0.54545 + Ls.xy;
                        rgb += _PxAdd.rgb * pow(max(1 - dot(hv, hv), 0), _PxAdd.w);                         // speccp
                    }
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
                if (_VdMode < 24.5)
                {
                    // 24: 602877 (2x multiply, fog to grey): t0 base, t1 normal (_BumpMap raw rg, a perturb), t2 mask (_MaskTex .r, a transposed lookup)
                    float2 up = (g + t * _PxScroll.x) * _PxScroll.y;                                         // panim, difscal
                    float2 P = UnpackNormal(CM_FIRE_TEX(_BumpMap, up)).xy * float2(1, -1);                    // maps.normal (green flipped by the exporter): GW2's raw rg x 2 - 1
                    half mk = CM_FIRE_TEX(_MaskTex, float2(g.y + 2 * _PxScroll.w * P.x, g.x + 2 * _PxScroll.w * P.y)).r;    // decpe
                    half k = inside * _VdVolcolo.w * mk;
                    float2 uc = (g + 2 * _PxScroll.z * P.yx) * _PxScroll.y;                                  // decptrb
                    half3 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))).rgb * _VdVolcolo.rgb;
                    half4 om = 0.5 + k * half4(2 * C - 0.5, -0.5);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);                                         // as mode 2
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
                    return om;
                }
                if (_VdMode < 25.5)
                {
                    // 25: 1764483 (SrcAlpha / One, AlphaRef, fog to black): d = the model origin - the pixel in view space (GW2 units, as
                    // flowedge; UNPROVEN, VS not read); t1 flow (_FlowTex), t2 opacitytile (_VdTex)
                    half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
                    half k = inside * _VdAdmult.x;                                                          // fadeadd
                    float2 d = mul((float3x3)UNITY_MATRIX_V, unity_ObjectToWorld._m03_m13_m23 - i.worldPos).xy / max(_UnityScale, 1e-6);
                    float2 u1 = d * 0.000833 + frac(t * float2(-0.01, 0.01)), u2 = d * 0.000025 + frac(t * float2(-0.07, 0.07));
                    float2 Fl = CM_FIRE_TEX(_FlowTex, u1).rg * 2 - 1;
                    half4 O = CM_FIRE_TEX(_VdTex, u2 + lerp(Fl, d * 0.000833, 0.7));
                    half a = T.a * k * O.a;
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(T.rgb * O.rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                if (_VdMode < 26.5)
                {
                    // 26: 2082779 (SrcAlpha / One, AlphaRef, fog to black): the perturbed (t1 _VdTex) base stepped per channel over glowmin..glowmax
                    float2 P = CM_FIRE_TEX(_VdTex, g * _PxScroll.x + t * _PxScroll.yz).rg * 2 - 1;          // ptbscal, prtscru / prtscrv
                    float2 uc = g + 0.1 * _PxScroll.w * P;                                                  // perturb
                    half4 S = CM_Smooth01(saturate((CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y))) - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * _SwColor;   // glowmin / max, glowcol
                    half a = inside * S.a * _VdAdmult.y;                                                    // opacity
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(2 * S.rgb * _VdAdmult.x), a);                                          // glowint
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
                    return o;
                }
                {
                    // 27: a perturbed glow-stepped decal (SrcAlpha / InvSrcAlpha, AlphaRef, fog to colour): t0 base, t1 perturb (_VdTex), t2 glow
                    // (_EmissionMap); _VdSub 0 = 958107, 1 = 1010218 (+ t3 pulse, _MaskTex; volcolo / glowpul / step clip-animated)
                    float2 P = (CM_FIRE_TEX(_VdTex, g + t * _PxScroll.xy).rg * 2 - 1) * _PxScroll.z;      // scrollp, perturb
                    half Gr = CM_VdG(UNITY_SAMPLE_TEX2D_SAMPLER(_EmissionMap, _MainTex, uv)).r;
                    float2 gp = g + Gr * P;
                    half4 C = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, float2(gp.x, 1 - gp.y)));
                    half3 G = CM_VdG(UNITY_SAMPLE_TEX2D_SAMPLER(_EmissionMap, _MainTex, float2(gp.x, 1 - gp.y))).rgb;
                    half a; half3 rgb;
                    if (_VdSub < 0.5)
                    {
                        C *= _VdVolcolo;
                        rgb = 2 * C.rgb + 8 * G * _SwColor.rgb;                                              // glowcol
                        float sm = _VdStepmin.x;
                        a = CM_Smooth01(saturate((C.a * sm + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x * inside;
                    }
                    else
                    {
                        a = CM_Smooth01(saturate((_VdVolcolo.w * C.a - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * inside;   // step
                        half3 q = CM_Smooth01(saturate((CM_FIRE_TEX(_MaskTex, g).rgb - _PxPar.z) / max(_PxPar.w - _PxPar.z, 1e-4)));          // glowpul.zw
                        rgb = 2 * C.rgb * _VdVolcolo.rgb + 2 * G * _SwColor.rgb * (_PxPar.x + _PxPar.y * max(1 - q, 0));                      // glowpul.xy
                    }
                    clip(a - _Cutoff);
                    o = half4(CM_VdL(rgb), a);
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
                    return o;
                }
            }
            if (_VdMode > 27.5 && _VdMode < 29.5)
            {
                // census batch 07 (ps read 2026-11-07). 28: 433189, mode 2's 2x multiply weighted by mode 8's step of T.a (stepmin, stepcol);
                // 29: 2075386, mode 7 x 4 with alpha = inside step(T.a; stepmin..stepmax) volcolo.w, fog to black (T is t3, the diffuse)
                half4 T = CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv));
                float tt = _Time.y;
                if (_VdMode < 28.5)
                {
                    float sm = _VdStepmin.x;
                    half k = inside * CM_Smooth01(saturate((T.a * sm + _VdStepcol.w * sm - sm) / max(1 - sm, 1e-4))) * _VdStepcol.x;
                    half4 om = 0.5 + k * half4(2 * T.rgb * _VdVolcolo.rgb - 0.5, -0.5);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
                    return om;
                }
                half pulse = CM_GW2Breath(0.6);
                half a29 = inside * CM_Smooth01(saturate((T.a - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4))) * _VdVolcolo.w;
                half4 o29 = half4(CM_VdL(4 * T.rgb * _VdVolcolo.rgb * pulse * inside), a29);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o29, fixed4(0, 0, 0, 0));
                return o29;
            }
        }
        // nesting group: the exact union of the branches inside (keeps fxc under its flow-control depth; see the note above fragBaseInner)
        if (_VdMode > 0.5 && _VdMode < 6.5)
        {
            if (_VdMode > 5.5 && _VdMode < 6.5)
            {
                // 1195170 (read 2026-11-06: Heaven's Palm): parallax scroll decal, no inside test; a lookup driven by the
                // perturb map (_VdTex) and the view, cut by a stepped, perturbed mask (_MaskTex .g)
                float t = _Time.y;
                float2 gu = uvd;
                float2 s1 = gu + t * _PxScroll.xy;
                float2 p1 = CM_TEX(_VdTex, float2(s1.x, 1 - s1.y)).rg * 2 - 1;
                float2 um = gu + p1 * _PxScroll.z;
                float2 p2 = CM_TEX(_VdTex, float2(gu.x, 1 - gu.y)).rg * 2 - 1;
                half mk = CM_TEX(_MaskTex, float2(um.x, 1 - um.y)).g;
                float sm = _VdStepmin.x, k = 1.0 / max(1 - sm, 1e-4);
                half A = CM_Smooth01(saturate((mk * sm + sm * _VdStepmin.y - sm) * k));
                clip(A - _Cutoff);
                float3 V = normalize(_WorldSpaceCameraPos - i.worldPos);
                float2 uc = p2 * _PxPar.x + float2(V.x, V.z) * _PxPar.y;
                half3 C = UNITY_SAMPLE_TEX2D(_MainTex, float2(uc.x, 1 - uc.y)).rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    C = LinearToGammaSpace(C);
                #endif
                half4 o6 = half4(C + _PxAdd.rgb, A);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    o6.rgb = GammaToLinearSpace(max(o6.rgb, 0));
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o6, fogColor);
                return o6;
            }
            if (_VdMode > 4.5 && _VdMode < 5.5)
            {
                // 849542 (read 2026-11-06: Heaven's Palm): a glow stepped by the diffuse's alpha; rgb = 4 t1 glowcol (_SwColor)
                half sa = UNITY_SAMPLE_TEX2D(_MainTex, uv).a;
                half3 gc = CM_TEX(_VdTex, uv).rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    gc = LinearToGammaSpace(gc);
                #endif
                half s5 = CM_Smooth01(saturate((sa - _VdStepmin.x) / max(_VdStepmin.y - _VdStepmin.x, 1e-4)));
                half w5 = inside * s5 * _VdVolcolo.w;
                half3 c5 = 4 * gc * _SwColor.rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    c5 = GammaToLinearSpace(max(c5, 0));
                #endif
                half4 o5 = half4(c5 * w5, _SwColor.a);
                UNITY_APPLY_FOG_COLOR(i.fogCoord, o5, fixed4(0, 0, 0, 0));
                return o5;
            }
            if (_VdMode > 2.5 && _VdMode < 3.5)   // 2026-11-06: mode 4 (> 3.5) fell in here and drew as a raw alpha decal
            {
                // 53350: an alpha decal
                half4 ca = UNITY_SAMPLE_TEX2D(_MainTex, uv);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    ca.rgb = LinearToGammaSpace(ca.rgb);
                #endif
                ca *= _VdVolcolo;
                half aa = ca.a * inside;
                clip(aa - _Cutoff);
                half4 oa = half4(2 * ca.rgb, aa);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    oa.rgb = GammaToLinearSpace(max(oa.rgb, 0));
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, oa, fogColor);
                return oa;
            }
            if (_VdMode > 1.5 && _VdMode < 2.5)   // 2026-11-06: mode 4 fell in here too (a 2x multiply of the raw runes)
            {
                // 48765: 2x multiply around grey
                if (_VdSub > 0.5)
                {
                    // 217124 (_VdSub 1; census batch 01, ps read 2026-11-07): no inside test; om = 0.5 + s (T - 0.5) on all four (no x 2, no
                    // volcolo), s = the mask's red (_VdTex) stepped by stepmin with stepmas (_VdStepcol.w) as mode 0's offset
                    float sm2 = _VdStepmin.x;
                    half s2 = CM_Smooth01(saturate((CM_TEX(_VdTex, uv).r * sm2 + _VdStepcol.w * sm2 - sm2) / max(1 - sm2, 1e-4)));
                    half4 om2 = 0.5 + s2 * (CM_VdG(UNITY_SAMPLE_TEX2D(_MainTex, uv)) - 0.5);
                    #if !defined(UNITY_COLORSPACE_GAMMA)
                        om2.rgb = 0.5 * pow(max(2 * om2.rgb, 0), 2.2);
                    #endif
                    UNITY_APPLY_FOG_COLOR(i.fogCoord, om2, fixed4(0.5, 0.5, 0.5, 0.5));
                    return om2;
                }
                half3 cm = UNITY_SAMPLE_TEX2D(_MainTex, uv).rgb;
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    cm = LinearToGammaSpace(cm);
                #endif
                half k = inside * _VdVolcolo.w;
                half4 om = 0.5 + k * half4(2 * cm * _VdVolcolo.rgb - 0.5, -0.5);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    // GW2 multiplies the gamma colour by 2 om; in linear the factor converts, not the colour:
                    // 2 om' = (2 om)^2.2, so grey (0.5) stays neutral (2026-11-05: the slabs outside the box)
                    om.rgb = 0.5 * pow(max(2 * om.rgb, 0), 2.2);
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, om, fixed4(0.5, 0.5, 0.5, 0.5));
                return om;
            }
            if (_VdMode > 0.5 && _VdMode < 4.5)
            {
                // 1764285: the turning swirl in the box; 1764438 (mode 4): the same turns, a scaled second map
                float t = _Time.y;
                float qx = uvd.x - 0.5, qy = uvd.y - 0.5;
                float4 sn, cs;
                sincos(frac(t * _SwRot) * 6.28318, sn, cs);
                float4 u = qx * cs - qy * sn + 0.5, v = qx * sn + qy * cs + 0.5;
                half s0 = UNITY_SAMPLE_TEX2D(_MainTex, float2(u.x, 1 - v.x)).r + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.y, 1 - v.y)).g
                        + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.z, 1 - v.z)).b + UNITY_SAMPLE_TEX2D(_MainTex, float2(u.w, 1 - v.w)).a;
                float2 sb, cb;
                sincos(frac(t * _SwRotB.xy) * 6.28318, sb, cb);
                float2 bu = qx * cb - qy * sb + 0.5, bv = qy * cb + qx * sb + 0.5;
                half4 B0 = CM_TEX(_SwB, float2(bu.x, 1 - bv.x));
                half s = (s0 * B0.b + B0.g + CM_TEX(_SwB, float2(bu.y, 1 - bv.y)).r) * inside;
                if (_VdMode > 3.5)
                {
                    half4 L0 = CM_TEX(_SwB, uv);
                    float2 ua = float2(qx, qy) * _VdUvscale.x + 0.5, ub = float2(qx, qy) * _VdUvscale.z + 0.5;
                    half w = s0 * L0.a + CM_TEX(_SwB, float2(ua.x, 1 - ua.y)).r * _VdUvscale.y + CM_TEX(_SwB, float2(ub.x, 1 - ub.y)).g * _VdUvscale.w;
                    s = L0.b * w * inside;   // 2026-11-06: outside the box too (clamped uvs smeared the rune into slabs)
                }
                clip(s - _Cutoff);
                half4 os = half4(_VdAdmult.x * _SwColor.rgb, s);
                #if !defined(UNITY_COLORSPACE_GAMMA)
                    os.rgb = GammaToLinearSpace(max(os.rgb, 0));
                #endif
                UNITY_APPLY_FOG_COLOR(i.fogCoord, os, fixed4(0, 0, 0, 0));
                return os;
            }
        }
        half4 c = UNITY_SAMPLE_TEX2D(_MainTex, uv);
        #if !defined(UNITY_COLORSPACE_GAMMA)
            c.rgb = LinearToGammaSpace(c.rgb);
        #endif
        half3 m = CM_TEX(_VdTex, uv).rgb * _VdVolcolo.w;   // 2026-11-06 audit: r0.xyw <- t1.xywz is .rgb
        float t = _Time.y;
        if (_VdMode < 0.5 && _VdSub > 0.5)
        {
            // 1821810 (_VdSub 1; census batch 01, ps read 2026-11-07): a scalar step on tex.r, the pulse constant 0.022472 (_VdAdmult.w),
            // a = inside c.a s at AlphaRef; rgb = 2 c volcolo pulse inside, not x s (SrcAlpha / One: the alpha carries s)
            half m1 = CM_TEX(_VdTex, uv).r * _VdVolcolo.w;
            half s1 = CM_Smooth01(saturate((_VdStepmin.x * m1 + _VdStepcol.w * _VdStepmin.x - 0.9) * 10)) * _VdStepcol.x;
            half pulse1 = CM_GW2Breath(_VdAdmult.w);
            half a1 = inside * c.a * s1;
            clip(a1 - _Cutoff);
            half4 o1 = half4(CM_VdL(2 * c.rgb * _VdVolcolo.rgb * pulse1 * inside), a1);
            UNITY_APPLY_FOG_COLOR(i.fogCoord, o1, fixed4(0, 0, 0, 0));
            return o1;
        }
        half pulse = CM_GW2Breath(0.6);
        half3 rgb = 2 * c.rgb * _VdVolcolo.rgb * pulse * inside;
        half a = c.a * inside;
        half3 s = saturate((_VdStepmin.x * m + _VdStepcol.w * _VdStepmin.x - 0.9) * 10);
        s = s * s * (3 - 2 * s) * _VdStepcol.x;
        if (_VdMode > 6.5 && _VdMode < 7.5) { s = 1; a *= _VdVolcolo.w; }   // 54720 / 54721 (read 2026-11-06): no step mask, alpha x volcolo.a
        half4 o = half4(s * rgb, s.r * a);
        clip(o.a - 1.0 / 255);
        #if !defined(UNITY_COLORSPACE_GAMMA)
            o.rgb = GammaToLinearSpace(max(o.rgb, 0));
        #endif
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fixed4(0, 0, 0, 0));
        return o;
    }
    if (_UseIsect > 0.5)
    {
        // GW2 53672 / 2476899 / 2476900 (see the header), in GW2 units and gamma.
        float us = max(_UnityScale, 1e-6);
        // 2026-11-06: rg. The ps reads r0.zw <- t1.zwxy: the dest's z, w take the swizzle's 3rd and 4th letters
        // (x, y). Read as .ba, the perturb map's constant (0.88, 1) pushed the depth fade 7x out (2476900's
        // edge fire: faint sand-coloured patches) and slid the texture.
        float2 p = CM_TEX(_SfFlow, i.uv01.zw).rg * 2 - 1;
        float f = 1;
        if (_CameraDepthTexture_TexelSize.z > 16)
        {
            float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
            float d = (scene - i.screenPos.z) / us;
            f = saturate(d / (_IsDepth.x + _IsDepth.y * p.x * p.y));
            f = f * f * (3 - 2 * f);
        }
        float f2 = f * f, f4 = f2 * f2;
        half edge = max(1 - f4 * f4, 0);
        // the perturbation adds to GW2's v (down): Unity's v runs up
        float2 uv = i.uv01.xy + float2(p.x, -p.y) * _IsDifptrb.x;
        half4 T = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(uv, _MainTex));
        #if !defined(UNITY_COLORSPACE_GAMMA)
            T.rgb = LinearToGammaSpace(T.rgb);
        #endif
        // 57918 (_IsMaskMode 2; census batch 03, ps read 2026-11-07): f smoothed once, x the stepped mask(uv1).g (stepmin _IsStep.x,
        // stepcol.x / .w _IsStep.zw); 57535 (1): x mask(uv1).g. The mask is _FrMask (the fresnel block is exclusive with isect)
        half a = T.a * edge * (_IsMaskMode > 1.5 ? f : f * f * (3 - 2 * f)) * _IsDiffade.x;
        if (_IsMaskMode > 0.5)
        {
            half mk = CM_TEX(_FrMask, i.uv01.zw).g;
            float sI = _IsStep.x;
            a *= _IsMaskMode < 1.5 ? mk : CM_Smooth01(saturate((sI * mk + sI * _IsStep.w - sI) / max(1 - sI, 1e-4))) * _IsStep.z;
        }
        half3 rgb;
        if (_IsectMode < 0.5)
        {
            clip(a - _Cutoff);
            rgb = 2 * T.rgb * _IsModxcol.rgb;
        }
        else
        {
            half x = saturate((T.r - _IsStep.x) / max(_IsStep.y - _IsStep.x, 1e-4));
            x = x * x * (3 - 2 * x);
            half3 ramp = CM_TEX(_IsRamp, float2(x, i.uv01.y)).rgb;
            if (_IsectMode < 1.5) rgb = ramp * _IsGlowint.x * a;
            else { clip(a - _Cutoff); rgb = ramp; }
        }
        half4 o = half4(rgb, a);
        // 2026-11-06: the colour converted, the weight a kept linear (see the tunnel): mode 1 folds a into rgb
        #if !defined(UNITY_COLORSPACE_GAMMA)
            if (_IsectMode > 0.5 && _IsectMode < 1.5) o.rgb = GammaToLinearSpace(max(rgb / max(a, 1e-4), 0)) * a;
            else o.rgb = GammaToLinearSpace(max(o.rgb, 0));
        #endif
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);   // census batch 03: 1423518 fogs to the fog colour (_AdditiveFog 0, set per AMAT)
        return o;
    }
    if (_UseFlowEdge > 0.5)
    {
        // GW2 1601525 (see the header), instruction for instruction, in GW2 units and gamma.
        float t = _Time.y;
        float us = max(_UnityScale, 1e-6);
        float3 vOrigin = mul(UNITY_MATRIX_V, float4(CM_ObjOrigin(i), 1)).xyz;
        float3 vPos = mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz;
        float2 q = (vOrigin.xy - vPos.xy) / us * _FeWscoord.xy + _FeLclflw.xy;
        // q, f and the lookups are in D3D UV space (v down), as the game; Unity reads v as 1 - v
        float2 fuv = q + frac(t * _FeLclflw.zw);
        float2 f = CM_TEX(_SlScroll, float2(fuv.x, 1 - fuv.y)).xy;
        f += _FeFlwamt.x * (q - f);
        float2 puv = q + frac(t * _FeWscoord.zw) + f;
        half4 p = CM_TEX(_SfTile, float2(puv.x, 1 - puv.y));
        half4 c = UNITY_SAMPLE_TEX2D(_MainTex, TRANSFORM_TEX(i.uv01.xy, _MainTex));
        #if !defined(UNITY_COLORSPACE_GAMMA)
            c.rgb = LinearToGammaSpace(c.rgb);
        #endif
        // soft depth fade over dpthfd.x GW2 units (1 without a depth texture)
        half fade = 1;
        if (_CameraDepthTexture_TexelSize.z > 16)
        {
            float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.screenPos)));
            half x = saturate((scene - i.screenPos.z) / us / max(_FeDpthfd.x, 1e-4));
            fade = x * x * (3 - 2 * x);
        }
        half m = saturate((c.a - _FeSmclrop.z) / (_FeSmclrop.w - _FeSmclrop.z));
        m = m * m * (3 - 2 * m);
        half a = fade * m * _FeOpacity.x;
        clip(p.a * a - _Cutoff);
        float2 nxy = (CM_TEX(_SfFlow, i.uv01.xy).rg * 2 - 1) * 2 - 1;
        // tangent space in D3D's texture convention (v down): y flips into Unity's bitangent
        float3 n = float3(nxy.x, -nxy.y, sqrt(max(1 - dot(nxy, nxy), 0)));
        float3 ng = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
        float3 tg = i.worldTangent.xyz;
        tg = dot(tg, tg) > 1e-8 ? normalize(tg) : float3(1, 0, 0);
        float3 bt = cross(ng, tg) * i.worldTangent.w;
        float3 vt = normalize(float3(dot(tg, viewDir), dot(bt, viewDir), dot(ng, viewDir)));
        half e = saturate((abs(dot(n, vt)) - _FeSmclrop.x) / (_FeSmclrop.y - _FeSmclrop.x));
        e = e * e * (3 - 2 * e);
        half4 o = p * half4(c.rgb + e * _FeEdgclr.rgb, a);
        #if !defined(UNITY_COLORSPACE_GAMMA)
            o.rgb = GammaToLinearSpace(max(o.rgb, 0));
        #endif
        UNITY_APPLY_FOG_COLOR(i.fogCoord, o, fogColor);
        return o;
    }
    if (_UseWater > 0.5)
    {
        half4 wcol = half4(CM_Water(i, s.normal, viewDir), 1);
        UNITY_APPLY_FOG_COLOR(i.fogCoord, wcol, fogColor);
        return wcol;
    }
    if (_Unlit > 0.5)
    {
        // GW2's effect shaders: the colour as it is, fogged.
        half4 u = half4(s.albedo + CM_Emission(i.uv01, i.uv23) + cm_Void, s.alpha);
        if (_PremultipliedBase > 0.5) u.rgb *= s.alpha / max(s.baseAlpha, 1e-4);
        else if (_AlphaPremultiply > 0.5)
        {
            // the target clamps alpha at 1 (diffade 1.5). GW2 blends in gamma space: a glow card's faint edge
            // (alpha 0.1) adds 0.1 there but ~0.35 of white here, so its soft falloff read as a wide flat slab
            // with a hard rim; faded in gamma, then made linear
            half k = saturate(s.alpha);
            #if !defined(UNITY_COLORSPACE_GAMMA)
                if (_GammaBlend > 0.5) u.rgb = GammaToLinearSpace(saturate(LinearToGammaSpace(max(u.rgb, 0)) * k)) * _GammaBoost;
                else u.rgb *= k;
            #else
                u.rgb *= k;
            #endif
        }
        UNITY_APPLY_FOG_COLOR(i.fogCoord, u, fogColor);
        return u;
    }

    half3 specColor;
    half oneMinusReflectivity, outAlpha;
    half3 diffColor = CM_Colours(s, specColor, oneMinusReflectivity, outAlpha);

    UNITY_LIGHT_ATTENUATION(atten, i, i.worldPos);
    UnityLight light;
    light.color = _LightColor0.rgb * atten;
    light.dir = normalize(UnityWorldSpaceLightDir(i.worldPos));
    light.ndotl = saturate(dot(s.normal, light.dir));

    UnityIndirect ind;
    ind.diffuse = 0;
    ind.specular = 0;
    float3 L0 = 0, L1r = 0, L1g = 0, L1b = 0, lvSpec = 0;
    float3 lvOffset = s.normal * _LightVolumesBias;
    #if defined(LIGHTMAP_ON)
        half3 lm = DecodeLightmap(UNITY_SAMPLE_TEX2D(unity_Lightmap, i.lmap.xy));
        #if defined(DIRLIGHTMAP_COMBINED)
            fixed4 lmDir = UNITY_SAMPLE_TEX2D_SAMPLER(unity_LightmapInd, unity_Lightmap, i.lmap.xy);
            lm = DecodeDirectionalLightmap(lm, lmDir, s.normal);
        #endif
        ind.diffuse = lm;
        if (_LightVolumes > 0.5)
        {
            LightVolumeAdditiveSHSpecular(i.worldPos, L0, L1r, L1g, L1b, lvSpec, s.albedo, s.smoothness, s.metallic,
                                          s.normal, viewDir, lvOffset, _PointLightVolumesShading);
            ind.diffuse += max(0, LightVolumeEvaluate(s.normal, L0, L1r, L1g, L1b));
        }
    #else
        if (_LightVolumes > 0.5 && LightVolumesEnabled() > 0.5)
        {
        #ifndef CASTLEMIST_NO_LIGHT_VOLUMES
            // The baked volumes and the point lights apart (LightVolumeSHSpecular's own steps): GW2's
            // ambient is the env's flat Trilight, never shadowed (its only darkening is screen-space AO),
            // so the baked part darkens it in corners and interiors but never below _AmbientFloor of it;
            // the realtime point lights add on top (under one max they vanished in dim corners).
            float3 f0 = lerp(0.04, s.albedo, s.metallic);
            float3 lvPos = i.worldPos + lvOffset;
            LV_LightVolumeRegularSH(lvPos, L0, L1r, L1g, L1b);
            LV_LightVolumeAdditiveSH(lvPos, L0, L1r, L1g, L1b);
            ind.diffuse = max(max(0, LightVolumeEvaluate(s.normal, L0, L1r, L1g, L1b)), _AmbientFloor * CM_Trilight(s.normal));
            lvSpec = LV_Specular(f0, s.smoothness, s.normal, viewDir, L0, L1r + L1g + L1b);
            float3 P0 = 0, P1r = 0, P1g = 0, P1b = 0;
            LV_PointLightVolumeSHSpecular(i.worldPos, s.normal, viewDir, s.smoothness, f0, _PointLightVolumesShading, P0, P1r, P1g, P1b, lvSpec);
            ind.diffuse += max(0, LightVolumeEvaluate(s.normal, P0, P1r, P1g, P1b));
        #else
            LightVolumeSHSpecular(i.worldPos, L0, L1r, L1g, L1b, lvSpec, s.albedo, s.smoothness, s.metallic,
                                  s.normal, viewDir, lvOffset, _PointLightVolumesShading);
            ind.diffuse = max(max(0, LightVolumeEvaluate(s.normal, L0, L1r, L1g, L1b)), _AmbientFloor * CM_Trilight(s.normal));
        #endif
        }
        else
            ind.diffuse = max(0, ShadeSH9(float4(s.normal, 1)));
    #endif

    UnityGIInput d;
    UNITY_INITIALIZE_OUTPUT(UnityGIInput, d);
    d.worldPos = i.worldPos;
    d.worldViewDir = viewDir;
    d.probeHDR[0] = unity_SpecCube0_HDR;
    d.probeHDR[1] = unity_SpecCube1_HDR;
    #if defined(UNITY_SPECCUBE_BLENDING) || defined(UNITY_SPECCUBE_BOX_PROJECTION)
        d.boxMin[0] = unity_SpecCube0_BoxMin;  // .w: the blend factor
    #endif
    #if defined(UNITY_SPECCUBE_BOX_PROJECTION)
        d.boxMax[0] = unity_SpecCube0_BoxMax;
        d.probePosition[0] = unity_SpecCube0_ProbePosition;
        d.boxMax[1] = unity_SpecCube1_BoxMax;
        d.boxMin[1] = unity_SpecCube1_BoxMin;
        d.probePosition[1] = unity_SpecCube1_ProbePosition;
    #endif
    Unity_GlossyEnvironmentData g = UnityGlossyEnvironmentSetup(s.smoothness, viewDir, s.normal, specColor);
    ind.specular = UnityGI_IndirectSpecular(d, 1.0, g) * s.reflMask * _ReflectionTint.rgb * _ReflectionStrength;

    if (_R6Lit > 599.5) CensusR6LitPre(i, s, viewDir, specColor);   // census r6
    half4 c = UNITY_BRDF_PBS(diffColor, specColor, oneMinusReflectivity, s.smoothness, s.normal, viewDir, light, ind);
    c.rgb += diffColor * i.vlight;
    if (_LightVolumeSpecular > 0.5) c.rgb += lvSpec * s.specMask * _SpecularTint.rgb * _SpecularStrength;
    c.rgb += CM_Emission(i.uv01, i.uv23);
    if (_UseTar > 0.5) c.rgb += cm_TarRamp;
    c.rgb += cm_Void;
    c.rgb += cm_R4Emit;   // census r4 ripple-on-lit (0 unless _R4Rip)
    if (_UseRim > 0.5)
    {
        half k = _RimShineFade > 0.5 ? 1.0 - s.smoothness : 1.0;
        if (_RimUseMask > 0.5) k *= saturate(1.0 - CM_Mask(i.uv01, i.uv23, float2(0, 0), _MaskChannel));
        c.rgb += _LightColor0.rgb * _RimColor.rgb * k * pow(1.0 - saturate(dot(s.normal, viewDir)), max(_RimPower * (_RimShineFade > 0.5 ? 1.0 - s.smoothness : 1.0), 1e-3));
    }
    if (_R6Lit > 599.5) CensusR6LitPost(i, s, viewDir, diffColor, atten, c);   // census r6
    c.rgb = _UseDye > 0.5 && _R4DyeForm > 899.5 ? CM_R9PostDye(c.rgb, i.uv01, i.uv23) : c.rgb;   // census phase 3: the post-light dyes
    c.a = outAlpha;
    UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fogColor);
    return c;
}

// 2026-11-06: GW2's additive effects blend in gamma space (see GW2Particle.cginc's CM_GammaComp): the unlit additive
// blocks (Radiant Recovery's torus: One / OneMinusSrcColor) get the same mid-tone compensation. _GammaComp 0: off.
half4 CM_MeshGammaComp(half4 c)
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

half4 fragBase(v2f i, fixed facing : VFACE) : SV_Target
{
    return CM_MeshGammaComp(fragBaseInner(i, facing));
}

#endif

#if defined(CM_PASS_FORWARDADD)

half4 fragAdd(v2f i, fixed facing : VFACE) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    cm_PlantTint = i.plantTint;
    if (_Unlit > 0.5 || _UseHolo > 0.5) return 0;  // an unlit effect takes no added lights
    float3 viewDir = normalize(UnityWorldSpaceViewDir(i.worldPos));
    CMSurface s = CM_Surface(i, facing > 0 ? 1.0 : -1.0, viewDir);
    half3 specColor;
    half oneMinusReflectivity, outAlpha;
    half3 diffColor = CM_Colours(s, specColor, oneMinusReflectivity, outAlpha);

    UNITY_LIGHT_ATTENUATION(atten, i, i.worldPos);
    UnityLight light;
    light.color = _LightColor0.rgb * atten;
    light.dir = normalize(UnityWorldSpaceLightDir(i.worldPos));
    light.ndotl = saturate(dot(s.normal, light.dir));
    UnityIndirect ind;
    ind.diffuse = 0;
    ind.specular = 0;

    half4 c = UNITY_BRDF_PBS(diffColor, specColor, oneMinusReflectivity, s.smoothness, s.normal, viewDir, light, ind);
    c.a = outAlpha;
    UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0, 0, 0, 0));  // added light fogs to black
    return c;
}

#endif

#if defined(CM_PASS_SHADOWCASTER)

struct v2fShadow
{
    V2F_SHADOW_CASTER;
    float4 uv01 : TEXCOORD1;
    float4 uv23 : TEXCOORD2;
    UNITY_VERTEX_OUTPUT_STEREO
};

v2fShadow vertShadow(appdata v)
{
    v2fShadow o;
    UNITY_INITIALIZE_OUTPUT(v2fShadow, o);
    UNITY_SETUP_INSTANCE_ID(v);
    if (CM_OutfitHidden(v.uv6.x) || _NoShadowCast > 0.5) { o.pos = asfloat(0x7fc00000).xxxx; return o; }
    CM_Vegetation(v);
    CM_Wave(v);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
    CM_AnimatedUVs(v, o.uv01, o.uv23);
    return o;
}

float4 fragShadow(v2fShadow i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    CM_Cutout(i.uv01, i.uv23);
    if (_AlphaTest > 0.5) clip(CM_Colour(i.uv01, i.uv23, float2(0, 0), float2(0, 0)).a - _Cutoff);
    SHADOW_CASTER_FRAGMENT(i)
}

#endif

#if defined(CM_PASS_META)

struct v2fMeta
{
    float4 pos : SV_POSITION;
    float4 uv01 : TEXCOORD0;
    float4 uv23 : TEXCOORD1;
    float3 wn : TEXCOORD2;   // world normal (2026-11-11: the projector layer, for the textured proxies' bake)
    UNITY_VERTEX_OUTPUT_STEREO
};

float _CmProxyBake;   // global, 1 while CellProxies bakes a proxy atlas: albedo with the projector, alpha = the cut-out
float _R6Proj; float4 _R6ProjFall;   // GW2CensusR6.cginc declares them for the forward passes only

v2fMeta vertMeta(appdata v)
{
    v2fMeta o;
    UNITY_INITIALIZE_OUTPUT(v2fMeta, o);
    UNITY_SETUP_INSTANCE_ID(v);
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
    o.pos = UnityMetaVertexPosition(v.vertex, v.uv1, v.uv2, unity_LightmapST, unity_DynamicLightmapST);
    o.wn = UnityObjectToWorldNormal(v.normal);
    CM_AnimatedUVs(v, o.uv01, o.uv23);
    return o;
}

half4 fragMeta(v2fMeta i) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
    UnityMetaInput m;
    UNITY_INITIALIZE_OUTPUT(UnityMetaInput, m);
    cm_LayerUp = normalize(i.wn).y;   // the layers that lie on upward faces, with the vertex normal
    half4 c = CM_Colour(i.uv01, i.uv23, float2(0, 0), float2(0, 0));
    m.Albedo = c.rgb;
    if (_R6Proj > 0.5)
    {
        // CensusR6Projector with the vertex normal: the layer GW2 lays on upward faces (rock tops).
        half4 P = CM_TEX(_ParallaxTex, TRANSFORM_TEX(CM_PickUV(i.uv01, i.uv23, _ParallaxUV), _ParallaxTex));
        float f = 0.5 + 0.5 * normalize(i.wn).y;
        f *= f;
        m.Albedo = lerp(m.Albedo, P.rgb, CM_Smooth01(saturate((f - _R6ProjFall.x) / max(_R6ProjFall.y - _R6ProjFall.x, 1e-4))) * saturate(2.0 * P.a));
    }
    if (_CmProxyBake > 0.5)
    {
        // alpha: 1 kept, 0.2 cut away (0 stays "no texel here", which the bake's dilation fills)
        // as CM_Surface cuts: CM_Alpha (mask, step, alpha scale) against _Cutoff, and the cut-out texture
        half a = CM_Alpha(c.a, i.uv01, i.uv23, 1.0);
        bool cut = (_AlphaTest > 0.5 && a < _Cutoff) || (_UseCutout > 0.5 && CM_CutoutValue(i.uv01, i.uv23).a < 0.5);
        return half4(m.Albedo, cut ? 0.2 : 1.0);
    }
    m.Emission = CM_Emission(i.uv01, i.uv23);
    return UnityMetaFragment(m);
}

#endif

#endif // CASTLEMIST_GW2_CORE_INCLUDED
