// castlemist: the one shader for GW2 world materials in VRChat (built-in pipeline). Lit props and
// unlit GW2 effects (parallax layers, masks, steps, fades) are blocks of this shader, switched by
// material floats, not keywords (GW2Core.cginc; README.md maps materials.json to properties).
// Particles use Castlemist/GW2 Particle.

Shader "Castlemist/GW2"
{
    Properties
    {
        [Header(Colour)]
        _Color ("Colour", Color) = (1, 1, 1, 1)
        _MainTex ("Base colour (RGB), alpha (A)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _MainTexUV ("Base colour UV", Float) = 0
        [ToggleUI] _AlphaTest ("Alpha test", Float) = 0
        [ToggleUI] _NoShadowCast ("No shadow casting", Float) = 0
        _Cutoff ("Alpha cutoff", Range(0, 1)) = 0.5
        [ToggleUI] _AlphaPremultiply ("Premultiply alpha", Float) = 0
        [ToggleUI] _GammaBlend ("Fade in gamma space, as GW2 blends (unlit, premultiplied)", Float) = 0
        _GammaBoost ("Brightness after the gamma fade (keeps its soft falloff)", Float) = 1
        [ToggleUI] _IgnoreBaseAlpha ("Alpha from the mask alone (the base colour's alpha ignored)", Float) = 0

        [Header(Detail mod)]
        [ToggleUI] _UseDetailMod ("Detail mod", Float) = 0
        _DetailMod ("Mod map (RGB, 0.5 = no change)", 2D) = "grey" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _DetailModUV ("Mod UV", Float) = 1
        _DetailModStrength ("Mod strength", Range(0, 1)) = 1

        [Header(Normal)]
        [ToggleUI] _UseNormalMap ("Normal map", Float) = 0
        [Normal][NoScaleOffset] _BumpMap ("Normal map", 2D) = "bump" {}
        _BumpMapOffset ("Normal map UV offset (GW2 uvAnim)", Vector) = (0, 0, 0, 0)
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _BumpMapUV ("Normal UV", Float) = 0
        _BumpScale ("Normal strength", Float) = 1
        [ToggleUI] _BumpMapRawRGB ("Normal map is GW2's raw RGB (x 2 - 1), not a Unity normal map", Float) = 0

        [Header(Packed map)]
        [ToggleUI] _UsePacked ("Packed map", Float) = 0
        [NoScaleOffset] _PackedMap ("Packed map (linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _PackedMapUV ("Packed UV", Float) = 0
        _Metallic ("Metallic (x map R)", Range(0, 1)) = 0
        _Glossiness ("Smoothness (x map G)", Range(0, 1)) = 0.5
        _ReflectionTint ("Reflection tint", Color) = (1, 1, 1, 1)
        _ReflectionStrength ("Reflection strength", Range(0, 1)) = 1
        _SpecularTint ("Specular tint", Color) = (1, 1, 1, 1)
        _SpecularStrength ("Specular strength", Range(0, 5)) = 1

        [Header(Dissolve)]
        [Header(GW2 shader dyes)]
        [ToggleUI] _UseDye ("Dye (GW2 dyemask: RGBA weigh dye channels 1-4, three affine rows each on the gamma colour)", Float) = 0
        [NoScaleOffset] _DyeMask ("Dyemask", 2D) = "black" {}
        _DyeMaskUV ("Dyemask UV set (0-3)", Float) = 0
        _Dye1R ("Channel 1 R row", Vector) = (1,0,0,0)
        _Dye1G ("Channel 1 G row", Vector) = (0,1,0,0)
        _Dye1B ("Channel 1 B row", Vector) = (0,0,1,0)
        _Dye2R ("Channel 2 R row", Vector) = (1,0,0,0)
        _Dye2G ("Channel 2 G row", Vector) = (0,1,0,0)
        _Dye2B ("Channel 2 B row", Vector) = (0,0,1,0)
        _Dye3R ("Channel 3 R row", Vector) = (1,0,0,0)
        _Dye3G ("Channel 3 G row", Vector) = (0,1,0,0)
        _Dye3B ("Channel 3 B row", Vector) = (0,0,1,0)
        _Dye4R ("Channel 4 R row", Vector) = (1,0,0,0)
        _Dye4G ("Channel 4 G row", Vector) = (0,1,0,0)
        _Dye4B ("Channel 4 B row", Vector) = (0,0,1,0)

        [ToggleUI] _UseDissolve ("Dissolve (clips where the noise is under the amount, in every pass; a glowing edge)", Float) = 0
        _DissolveTex ("Dissolve noise (R, linear)", 2D) = "gray" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _DissolveUV ("Dissolve UV", Float) = 0
        _DissolveAmount ("Dissolve amount (0 whole, 1 gone)", Range(0, 1)) = 0
        _DissolveEdge ("Dissolve edge width", Range(0, 0.3)) = 0.05
        [HDR] _DissolveEdgeColor ("Dissolve edge colour", Color) = (2, 0.8, 0.2, 1)

        [Header(Emission)]
        [ToggleUI] _UseEmission ("Emission", Float) = 0
        [NoScaleOffset] _EmissionMap ("Emission map (RGB)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _EmissionMapUV ("Emission map UV", Float) = 0
        [NoScaleOffset] _EmissionMask ("Emission mask (linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _EmissionMaskUV ("Emission mask UV", Float) = 0
        [Enum(R, 0, G, 1, B, 2, A, 3)] _EmissionMaskChannel ("Emission mask channel", Float) = 0
        [HDR] _EmissionColor ("Emission colour", Color) = (1, 1, 1, 1)
        _EmissionStrength ("Emission strength", Float) = 1
        _EmissionPtrb ("gloptrb (emission perturb strength)", Float) = 0
        // 2026-11-10: a "windowglow" window's glowday / glonite (CastlemistMaterials.WindowGlow); GW2DayNight
        // lerps _EmissionColor between them (DayNight.AddWindowGlows). Records only: no shader code reads them.
        _GlowDay ("glowday (window glow by day)", Float) = 0
        _GlowNight ("glonite (window glow by night)", Float) = 0

        [Header(Parallax layer GW2 fx parallax)]
        [ToggleUI] _UseParallax ("Parallax layer", Float) = 0
        _ParallaxTex ("Parallax colour (RGB), alpha (A)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _ParallaxUV ("Parallax UV", Float) = 0
        [NoScaleOffset] _OffsetTex ("UV offset map (RG, linear)", 2D) = "black" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _OffsetUV ("Offset UV", Float) = 3
        _ParaPer ("paraper (offset map strength)", Float) = 0.125
        _ParDist ("pardist (view parallax depth)", Float) = 0.5

        [Header(Mask and perturb)]
        [NoScaleOffset] _MaskTex ("Mask (linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _MaskUV ("Mask UV", Float) = 1
        [Enum(R, 0, G, 1, B, 2, A, 3)] _MaskChannel ("Mask channel", Float) = 0
        [ToggleUI] _UseMaskConstant ("Constant mask (a GW2 placeholder layer)", Float) = 0
        _MaskConstant ("Constant mask colour", Vector) = (1, 1, 1, 1)
        [NoScaleOffset] _PerturbTex ("Perturb (RG, linear)", 2D) = "black" {}
        _PerturbScroll ("Perturb UV scroll per second (GW2 uvAnim)", Vector) = (0, 0, 0, 0)
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _PerturbUV ("Perturb UV", Float) = 2
        [ToggleUI] _PerturbSigned ("Perturb is signed (x 2 - 1)", Float) = 0
        [ToggleUI] _PerturbNormalMap ("Perturb is a normal-map import (UnpackNormal xy)", Float) = 0
        _MskPtrb ("mskptrb (mask perturb strength)", Float) = 0
        _BasePtrb ("difptrb (colour perturb strength)", Float) = 0
        [ToggleUI] _PerturbAlphaOnly ("Perturb the colour's alpha only", Float) = 0
        _ModPtrb ("modptrb (mod perturb strength, x mask R)", Float) = 0

        [Header(Interior layer GW2 prop interior)]
        [ToggleUI] _UseInterior ("Interior layer", Float) = 0
        [NoScaleOffset] _InteriorTex ("Interior colour (RGB), shine (A)", 2D) = "black" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _InteriorUV ("Interior UV", Float) = 1
        _InteriorNormalShift ("Normal shift", Float) = 0.01833
        [Enum(Interior behind colour, 0, Layer over colour, 1, Decal (A is coverage), 2)] _InteriorMode ("Mix", Float) = 0
        [ToggleUI] _InteriorStep ("Step the mix (stepmin, decfade)", Float) = 0
        _InteriorStepOffset ("decfade (step offset)", Float) = 1
        [NoScaleOffset] _InteriorAddTex ("Mix 6 (GW2 74575 trickle): add layer (RGB) over the decal", 2D) = "black" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _InteriorAddUV ("Add layer UV (animated by its UV anim)", Float) = 2
        _InteriorAddShift ("Add layer normal shift", Float) = 0.005
        _InteriorAddRefl ("Add layer reflection (envcp.w)", Float) = 0.545

        [Header(Screen layer GW2 add)]
        [ToggleUI] _UseScreenLayer ("Screen layer", Float) = 0
        [NoScaleOffset] _ScreenTex ("Screen layer (RGB)", 2D) = "black" {}
        [Enum(Screen, 0, Decal B 3398800, 1)] _ScreenLayerMode ("Screen layer mode (1: a second decal by saturate(2a) x mask.G)", Float) = 0
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _ScreenUV ("Screen layer UV", Float) = 1
        [ToggleUI] _RampRGBA ("Ramp tints the colour too (RGBA)", Float) = 0
        [ToggleUI] _PerturbNormal ("Perturb the normal map too", Float) = 0

        [Header(Water GW2 3121604)]
        [ToggleUI] _UseWater ("Water", Float) = 0
        [NoScaleOffset] _FlowTex ("Flow (RG, linear)", 2D) = "black" {}
        [ToggleUI] _UseWaterCubes ("GW2 cubemaps (else the reflection probe)", Float) = 0
        [NoScaleOffset] _ProjCube ("Projection cube (GW2 space)", Cube) = "black" {}
        [NoScaleOffset] _ReflCube ("Reflection cube (GW2 space)", Cube) = "black" {}
        _WaterEdge ("Edge colour (edgcolr)", Color) = (0, 1, 1, 0)
        _WaterFalloff ("falloff (x..y edge, z..w caustics)", Vector) = (1, 0.2, 0, 1)
        _CausScale ("causscl (caustics per GW2 unit)", Float) = 0.0025
        _FlowScale ("flowscl", Float) = 0.0075
        _FlowStrength ("flowstr", Float) = 0.15
        _ScrollSpeed ("scrspd (caustics xy, flow zw)", Vector) = (-0.04, 0.05, 0.04, -0.1)
        _WaveColor ("waveclr (caustics colour)", Color) = (0.6, 1, 2, 0)
        _UnityScale ("Unity units per GW2 unit", Float) = 0.0254

        [Header(Vertex colour and flow GW2 fx flow)]
        [ToggleUI] _UseVertexColor ("Colour x vertex colour", Float) = 0
        [ToggleUI] _UseFlow ("Flow (vertex colour = parameters)", Float) = 0
        _Flow ("flow (uv scale, strength, power, scroll)", Vector) = (1, 1, 1, 0)
        _FlowStart ("startcl", Color) = (1, 1, 1, 1)
        _FlowEnd ("endcl", Color) = (1, 1, 1, 1)
        _FlowStep ("stepcol (min, max)", Vector) = (0, 1, 0, 0)
        [ToggleUI] _FlowPremul ("Flow colour x its alpha (premultiplied)", Float) = 0

        [Header(Multiply decals and cubemap GW2 fx multiply fx cubemap)]
        [ToggleUI] _UseEnvCube ("Cubemap by view (perturb = _PerturbTex)", Float) = 0
        [NoScaleOffset] _EnvCube ("Cubemap (GW2 space)", Cube) = "black" {}
        [ToggleUI] _UseBumpShade ("Bump shading (2x multiply)", Float) = 0
        [ToggleUI] _UseBumpShadeTex ("Bump shading x colour map", Float) = 0
        [NoScaleOffset] _BumpShadeTex ("Bump shading colour", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _BumpShadeUV ("Bump shading colour UV", Float) = 1
        _BumpShadeOpacity ("opacity", Float) = 1
        [ToggleUI] _UseFogNeutral ("Fog to grey (multiply)", Float) = 0
        _FogNeutral ("Fog grey", Float) = 1

        [Header(Fire GW2 fx fire 740364 965703 977200 1171331)]
        [ToggleUI] _UseFire ("Fire (procedural flame; unlit, premultiplied)", Float) = 0
        [Enum(Flow flame 740364, 0, Stepped flame 965703, 1, Noise particle 977200, 2, Dyed noise particle 1171331, 3)] _FireMode ("Fire shader", Float) = 0
        [ToggleUI] _FireNoEdge ("No silhouette fade (2037995)", Float) = 0
        [NoScaleOffset] _FireDetail ("firedetail (G, linear)", 2D) = "black" {}
        [NoScaleOffset] _FireFlowB ("flowb (RG, linear)", 2D) = "grey" {}
        _FireUV0 ("fireduv (v scroll, scale cycles, scale min, max)", Vector) = (0, 0, 1, 1)
        _FireUV1 ("flowuv (v scroll, scale cycles, scale min, max)", Vector) = (0, 0, 1, 1)
        _FireUV2 ("flowbuv (v scroll, scale cycles, scale min, max)", Vector) = (0, 0, 1, 1)
        _FireParams ("Fire params (by mode; see CastlemistMaterials.Fire)", Vector) = (0, 0, 0, 1)
        _FireParams2 ("Fire params 2", Vector) = (0, 0, 0, 0)
        _FireParams3 ("Fire params 3", Vector) = (0, 1, 1, 0)
        _FireColorL ("colorl (raw GW2 value)", Vector) = (1, 1, 1, 1)
        _FireColorH ("colorh (raw GW2 value)", Vector) = (1, 1, 1, 1)
        _FireDye ("Dye palette colour, raw GW2 value (1171331 dyedot)", Vector) = (1, 1, 1, 1)

        [Header(Twirl GW2 55051)]
        [ToggleUI] _UseTwirl ("Twirl (two-texture colour and alpha; unlit)", Float) = 0
        [NoScaleOffset] _TwirlRamp ("ramp (RGB)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _TwirlRampUV ("Ramp UV", Float) = 0
        _TwirlTexMult ("texmult (x the ramp; animated by the clip)", Float) = 1
        _TwirlColLow ("collow", Color) = (1, 1, 1, 1)
        _TwirlColHi ("colhi", Color) = (0, 0, 0, 1)
        [Toggle] _TwirlRemap ("Colour remap (45571: no discard, rgb x a)", Float) = 0

        [Header(Tar GW2 435467)]
        [ToggleUI] _UseFlowEdge ("Flow edge (GW2 1601525: projected flow pattern x colour + view edge; unlit)", Float) = 0
        [NoScaleOffset] _FeNormal ("normalmap (V8U8 as s + 128, linear)", 2D) = "grey" {}
        [NoScaleOffset] _FeProj ("projtile (RGBA, linear)", 2D) = "white" {}
        [NoScaleOffset] _FeFlow ("flow (RG, linear)", 2D) = "black" {}
        _FeLclflw ("lclflw (flow uv offset xy, scroll zw)", Vector) = (0, 0, 0, 0)
        _FeWscoord ("wscoord (pattern scale xy per GW2 unit, scroll zw)", Vector) = (0, 0, 0, 0)
        _FeFlwamt ("flwamt (x: lerp of the flow toward the base coordinate)", Vector) = (0, 0, 0, 0)
        _FeSmclrop ("smclrop (edge from x to y over |N.V|; mask from z to w over colour alpha)", Vector) = (0, 1, 0, 1)
        _FeEdgclr ("edgclr (edge colour, GW2 gamma)", Vector) = (0, 0, 0, 0)
        _FeDpthfd ("dpthfd (x: depth fade distance, GW2 units)", Vector) = (1, 0, 0, 0)
        _FeOpacity ("opacity (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseLitSheen ("Lit sheen (GW2 56081: two sun lobes on N.H + base, ramp(|N.V|), env glint; alpha-tested)", Float) = 0
        _LsLobeA ("specadd, spechig, specmul (lobe A)", Vector) = (0.1, 26, 0.5, 0)
        _LsLobeB ("specscn, spechin, specmut (lobe B)", Vector) = (0.1, 26, 0.5, 0)
        _LsSpecmod ("specmod (x)", Float) = 1
        _LsDiffade ("diffade (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseProjFlow ("Projected flow (GW2 1764470: cube by 2 scrolled normals, a view-projected flowing tile; alpha-tested)", Float) = 0
        _PfMacro ("macro (xy scale per GW2 unit, zw scroll per second)", Vector) = (0.002, 0.005, 0.05, -0.02)
        _PfOpacity ("opacity (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseStepMask ("Step mask (GW2 43744: base x the stepped mask(uv1).R x base.a; alpha-tested, unlit)", Float) = 0
        _RimDepth ("Rim glow: soft depth fade (GW2 units; 57320: 17, 19939: depfade.x)", Float) = 17
        [ToggleUI] _UseScreenFire ("Screen fire (GW2 1764334: Blazing Edge; normal-mapped ramp x screen-space fire; unlit)", Float) = 0
        [NoScaleOffset] _SfRamp ("ramp (by N.V, linear)", 2D) = "white" {}
        [NoScaleOffset] _SfFlow ("flow (RG, linear)", 2D) = "grey" {}
        [NoScaleOffset] _SfTile ("opacitytile (RGBA, linear)", 2D) = "white" {}
        _SfFadeadd ("fadeadd (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        _SfDepth ("depthfa (x, GW2 units)", Float) = 4
        [ToggleUI] _UseShieldDome ("Shield dome (GW2 1633567: Valiant Bulwark; two scrolled layers x a scrolled normal, edge glow by view and depth; additive; uses _MainTex, _BumpMap, _MaskTex)", Float) = 0
        _SdTint ("tint (the clips animate it; w the opacity)", Vector) = (1, 1, 1, 0)
        _SdUvtile ("uvtile (xy)", Vector) = (3, 3, 0, 0)
        _SdNscr ("nscrtil (xy scroll per second, zw tiling)", Vector) = (0, 0, 1, 1)
        _SdFscr ("fscrll (two layers' scroll per second)", Vector) = (0, 0, 0, 0)
        _SdDotfal ("dotfal (|N.V| x..y and z..w)", Vector) = (0.7, 0.2, 0.2, 0.8)
        _SdDepth ("depth (x: the soft fade, GW2 units)", Vector) = (75, 0, 0, 0)
        _SdDeptfal ("deptfal (fade x..y and z..w)", Vector) = (0, 0.7, 1, 0.1)
        _SdEdge ("edgeclr", Vector) = (0.5, 0.5, 0.5, 1)
        [ToggleUI] _UseBlendScroll ("Blend scroll (GW2 1761021: two scroll layers blended colora / colorb by a mask; the clip's scroll.x is the clock; uses _SlScroll, _SlUvA/B, _SlColorA/B)", Float) = 0
        _BsBlnA ("blnduva (mask uv scale xy, scroll zw)", Vector) = (1, 1, 0, 0)
        _BsBlnB ("blnduvb", Vector) = (1, 1, 0, 0)
        _BsScroll ("scroll (x: the clock, animated by the clips)", Vector) = (0, 0, 0, 0)
        _BsFalloff ("falloff (|N.V| from x to y)", Vector) = (0, 0.5, 0, 0)
        [ToggleUI] _UseScrollLayer ("Scroll layers (GW2 1728691 / 1728692: Jurisdiction; unlit)", Float) = 0
        [Enum(Premultiplied 1728691, 0, Straight alpha tested 1728692, 1)] _SlMode ("Mode", Float) = 0
        [NoScaleOffset] _SlScroll ("scroll (RGBA, linear)", 2D) = "black" {}
        [NoScaleOffset] _SlFresnel ("fresnel (by |N.V|, linear)", 2D) = "white" {}
        _SlUvA ("uva (scale xy, scroll zw)", Vector) = (1, 1, 0, 0)
        _SlUvB ("uvb (scale xy, scroll zw)", Vector) = (1, 1, 0, 0)
        _SlUvC ("uvc (scale xy, scroll zw)", Vector) = (1, 1, 0, 0)
        _SlColorA ("colora (GW2 gamma)", Vector) = (1, 1, 1, 1)
        _SlColorB ("colorb (GW2 gamma)", Vector) = (1, 1, 1, 1)
        _SlDepth ("depth (x: fade distance, GW2 units)", Vector) = (17, 0, 0, 0)
        [ToggleUI] _UseSwirlMesh ("Swirl (GW2 3199404: four turning samples; unlit, premultiplied)", Float) = 0
        [NoScaleOffset] _SwB ("diffuseb (linear)", 2D) = "black" {}
        _SwRot ("rota (turns a second, four)", Vector) = (0, 0, 0, 0)
        _SwRotB ("rotb (turns a second, two)", Vector) = (0, 0, 0, 0)
        _SwColor ("color (GW2 gamma)", Vector) = (1, 1, 1, 1)
        _SwMult ("mult (x)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseFresnel ("Fresnel ramp (GW2 53745 / 1601741: ramp by |N.V| x perturbed texture; unlit)", Float) = 0
        [Enum(Soft additive 53745, 0, Additive masked 1601741, 1, Scrolled masked 1764413, 2)] _FrMode ("Mode", Float) = 0
        _FrUvscr ("uvscr (1764413: base uv scale xy, scroll zw per second)", Vector) = (1, 1, 0, 0)
        [NoScaleOffset] _FrRamp ("ramp (by |N.V|, linear)", 2D) = "white" {}
        [NoScaleOffset] _FrPerturb ("perturb (linear)", 2D) = "grey" {}
        [NoScaleOffset] _FrMask ("mask (RGB, linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _FrBaseUV ("Base UV", Float) = 0
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _FrPerturbUV ("Perturb UV", Float) = 1
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _FrMaskUV ("Mask UV", Float) = 2
        _FrPerturbAmt ("perturb / difptrb x, masptrb y", Vector) = (0, 0, 0, 0)
        _FrDiffade ("diffade (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        _FrDepdist ("depdist (x, GW2 units)", Float) = 17
        [ToggleUI] _UseTunnel ("Tunnel (GW2 2476898: the symbols' swirling ground pattern; unlit)", Float) = 0
        [NoScaleOffset] _TnRamp ("ramp (linear)", 2D) = "white" {}
        _TnScale ("scaleuv xy, nscroll z, ntunnel w", Vector) = (0.0022, 0.0022, 0, 0)
        _TnStep ("xstplow x, ystplow y, pulspee z, stepmax w", Vector) = (0, 0, 0, 1)
        _TnFade ("depdist x, thickne y, neardis z, fardist w", Vector) = (20, 0, 10, 50)
        _TnEdge ("edgehar x, glowint y", Vector) = (1, 1, 0, 0)
        _TnDiffade ("diffade (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseVolDecal ("Volume decal (GW2 53435: the symbols' ground runes; unlit, premultiplied)", Float) = 0
        [NoScaleOffset] _VdTex ("tex (step masks in RGA, linear)", 2D) = "white" {}
        _VdVolcolo ("volcolo (rgb colour, w mask scale)", Vector) = (1, 1, 1, 1)
        _VdVolcove ("volcove (x: the box's extent)", Vector) = (1, 0, 0, 0)
        _VdStepcol ("stepcol (x strength, w bias)", Vector) = (1, 0, 0, 0)
        _VdStepmin ("stepmin (x)", Vector) = (1, 0, 0, 0)
        _VdMode ("Volume decal mode (0 53435, 1 1764285, 2 48765, 3 53350, 4 1764438, 5 849542, 6 1195170, 7 54720, 8 54170, 9 1009591, 10 544825, 11 958125, 12 1998302, 13 957604, 14 779685; census 2026-11-07: 15 holo 1764051, 16 perturbed glow 1998234, 17 world step glow 1072599, 18 colour swirl 3331271, 19 spec 648022, 21 erode 3331537, 22 lit env 56215, 23 flow 919273, 24 mul perturb 602877, 25 view tile 1764483, 26 glow step 2082779, 27 perturbed glow step 958107; batch_NN.md)", Float) = 0
        _VdSub ("Volume decal sub-variant (per mode; census batch_NN.md)", Float) = 0
        _VdAdmult ("admult (x)", Vector) = (1, 0, 0, 0)
        _VdUvscale ("uvscale (1764438: second map scale x / z, weight y / w)", Vector) = (1, 1, 1, 1)
        [Header(Census 2026 11 07 constants)]
        [ToggleUI] _UseCensusFx ("Census mesh effect (GW2Core.cginc _CxMode; amat_census batch_NN.md; unlit)", Float) = 0
        _CxLoadIn ("Census load-in dissolve (1764156: loadopt in _CxH.x, the clouds map in _DissolveTex)", Float) = 0
        _CxMode ("Census mesh effect mode (1-2 batch 01, 3-10 batch 02, 11-23 batch 03, 24-30 batches 04-06, 31-48 batches 11-15; GW2Core.cginc)", Float) = 0
        _IsMaskMode ("Intersection fade mask (census: 1 57535 mask.g, 2 57918 stepped)", Float) = 0
        _FrOpts ("Fresnel census options (x soft, y v-scaled perturb, z straight + clip, w mode-1 alpha / mode-5 normal perturb)", Vector) = (0, 0, 0, 0)
        _FrTint ("Fresnel census tint (rgb; w mode-1 alpha)", Vector) = (1, 1, 1, 1)
        _RimOpacity ("Rim glow opacpwr (3331521) / repfade (1822663)", Float) = 1
        _StepMaskSrc ("Step mask source (census batch 06: 0 mask.r T.a, 1 offset, 2 two masks + vc, 3 lum T, 4 lum T mask, 5 841306 lum/alpha step + perturb)", Float) = 0
        _StepMaskOut ("Step mask output (0 straight, 1 premultiplied, 2 opaque cut 0.5)", Float) = 0
        _CxA ("Census A (per mode / block; GW2Core.cginc names each)", Vector) = (0, 0, 0, 0)
        _CxB ("Census B", Vector) = (0, 0, 0, 0)
        _CxC ("Census C", Vector) = (0, 0, 0, 0)
        _CxD ("Census D", Vector) = (0, 0, 0, 0)
        _CxE ("Census E", Vector) = (0, 0, 0, 0)
        _CxF ("Census F", Vector) = (0, 0, 0, 0)
        _CxG ("Census G", Vector) = (0, 0, 0, 0)
        _CxH ("Census H", Vector) = (0, 0, 0, 0)
        _R5Cut ("Census r5 cutout perturb (cutptrb, signed, uv set)", Vector) = (0, 0, 0, 0)
        [ToggleUI] _R5HiRes ("Census r5 hi-res body (B35-HR: GW2 shine to roughness)", Float) = 0
        _R5A ("Census r5 A (per mode; GW2CensusR5Mesh.cginc)", Vector) = (0, 0, 0, 0)
        _R5B ("Census r5 B", Vector) = (0, 0, 0, 0)
        _R5C ("Census r5 C", Vector) = (0, 0, 0, 0)
        _R5D ("Census r5 D", Vector) = (0, 0, 0, 0)
        _R8Sub ("Census r8 sub-variant (_CxMode 800+; GW2CensusR8.cginc)", Float) = 0
        _R8A ("Census r8 A", Vector) = (0, 0, 0, 0)
        _R8B ("Census r8 B", Vector) = (0, 0, 0, 0)
        _R8C ("Census r8 C", Vector) = (0, 0, 0, 0)
        _R2A ("Census r2 A (GW2CensusR2.cginc, _CxMode 200-299)", Vector) = (0, 0, 0, 0)
        _R2B ("Census r2 B", Vector) = (0, 0, 0, 0)
        _R2C ("Census r2 C", Vector) = (0, 0, 0, 0)
        _R2D ("Census r2 D (200: the palette stand-in)", Vector) = (1, 1, 1, 1)
        [ToggleUI] _UseFlowStep ("Flow step (2418820 / 2433047)", Float) = 0
        _FsMode ("Flow step mode", Float) = 0
        _FsA ("Flow step A", Vector) = (0, 0, 0, 0)
        _FsB ("Flow step B", Vector) = (0, 0, 0, 0)
        _FsC ("Flow step C", Vector) = (0, 0, 0, 0)
        _FsStep ("Flow step Step", Vector) = (0, 0, 0, 0)
        _FsD ("Flow step D", Vector) = (0, 0, 0, 0)
        _FsE ("Flow step E", Vector) = (0, 0, 0, 0)
        _FsCol0 ("Flow step Col0", Vector) = (0, 0, 0, 0)
        _FsCol1 ("Flow step Col1", Vector) = (0, 0, 0, 0)
        _FsCol2 ("Flow step Col2", Vector) = (0, 0, 0, 0)
        _FsCol3 ("Flow step Col3", Vector) = (0, 0, 0, 0)
        [ToggleUI] _UseRipple ("Ripple sheath (3670906)", Float) = 0
        _RpFlow ("Ripple flow", Vector) = (1, 0, 0, 0)
        _RpA ("Ripple flowamt, diffade, depfade, ripanim", Vector) = (1, 1, 0, 0)
        _RpStep ("Ripple stepmin, stepmax, stepcol", Vector) = (0, 1, 0, 1)
        _RpSclN ("Ripple sclspdn", Vector) = (0, 0, 0, 0)
        _RpSclF ("Ripple sclspdf", Vector) = (0, 0, 0, 0)
        _RpScl ("Ripple minscl, maxscl, prtbrip", Vector) = (1, 1, 0, 0)
        _RpStart ("Ripple startcl", Vector) = (1, 1, 1, 1)
        _RpEnd ("Ripple endcl", Vector) = (1, 1, 1, 1)
        [Header(Census r4 batches 26 to 31)]
        _R4DyeForm ("Census r4 dye form (0 CM_Dye, 400 sequential, 401 weighted unsaturated)", Float) = 0
        _R4DyeK ("Census r4 dye mask channel select (glider Dye2: 1,1,0,0)", Vector) = (1, 1, 1, 1)
        _R4DyeOpt ("Census r4 dye options (x 3x3 rows, no offset)", Vector) = (0, 0, 0, 0)
        _R4Rip ("Census r4 ripple-on-lit (400 ripple, 401 rise simple)", Float) = 0
        _R4RipA ("Census r4 ripple minscl, maxscl, prtbrip", Vector) = (1, 1, 0, 0)
        _R4RipAnim ("Census r4 ripple ripanim", Float) = 0
        _R4RipF ("Census r4 ripple sclspdf (noise scroll yz, scale w)", Vector) = (0, 0, 0, 0)
        _R4RipN ("Census r4 ripple sclspdn (triplanar scale x, scroll yz)", Vector) = (0, 0, 0, 0)
        _R4RipO ("Census r4 ripple rim scale, noise raw, height sign, edge", Vector) = (1, 0, 1, 0)
        _R4RipC ("Census r4 ripple colour mode, GW2 units per object unit, triplanar scale factor", Vector) = (0, 1, 1, 0)
        _R4RipLo ("Census r4 ripple sweep colour lo", Vector) = (1, 0.701961, 0, 1)
        _R4RipHi ("Census r4 ripple sweep colour hi", Vector) = (1, 0.956863, 0.701961, 1)
        _R4TrLo ("Census r4 ripple band colour lo (a: band lerp)", Vector) = (0, 1, 0.466667, 1)
        _R4TrHi ("Census r4 ripple band colour hi (a: band lerp)", Vector) = (0.701961, 0.933333, 1, 1)
        [ToggleUI] _UseModxCut ("Modxcol cutout (451041)", Float) = 0
        _MxCol ("Modxcol", Vector) = (0.5, 0.5, 0.5, 1)
        _MxDif ("Modxcol difptrb, diffade", Vector) = (0, 1, 0, 0)
        _RimStrobeOn ("Rim strobe (543769)", Float) = 0
        _RimStrobe ("Rim strobe stafreq, stnthr, stbfreq, stint", Vector) = (0, 0, 0, 0)
        _PxScroll ("Parallax decal uscroll, vscroll, maskper", Vector) = (0, 0, 0, 0)
        _PxPar ("Parallax decal paraper, pardist", Vector) = (0, 0, 0, 0)
        _PxAdd ("Parallax decal addcol", Vector) = (0, 0, 0, 0)
        _FrModUV ("Fresnel mod UV (574526)", Float) = 2
        [ToggleUI] _UseRimGlow ("Rim glow (GW2 57320: 1 - |N.V|^0.6 x ModelColor; unlit, premultiplied)", Float) = 0
        _RimModelColor ("ModelColor (the prop colour; white)", Vector) = (1, 1, 1, 1)
        [ToggleUI] _UseIsect ("Intersection fade (GW2 53672 / 2476899 / 2476900: the symbols' rings; unlit)", Float) = 0
        [Enum(Modulated colour 53672, 0, Ramp glow premultiplied 2476899, 1, Ramp additive 2476900, 2)] _IsectMode ("Mode", Float) = 0
        [NoScaleOffset] _IsPerturb ("perturb (UV1, BA, linear)", 2D) = "grey" {}
        [NoScaleOffset] _IsRamp ("ramp (linear)", 2D) = "white" {}
        _IsDepth ("depdist x, depptrb y (GW2 units)", Vector) = (25, 0, 0, 0)
        _IsDifptrb ("difptrb (x)", Vector) = (0, 0, 0, 0)
        _IsStep ("stepmin x, stepmax y", Vector) = (0, 1, 0, 0)
        _IsGlowint ("glowint (x)", Vector) = (1, 0, 0, 0)
        _IsModxcol ("modxcol (GW2 gamma)", Vector) = (1, 1, 1, 1)
        _IsDiffade ("diffade (x; the clips animate it)", Vector) = (1, 0, 0, 0)
        [ToggleUI] _UseTar ("Tar (layered normals, perturbed diffuse, view ramp; lit)", Float) = 0
        [NoScaleOffset] _TarAddNormal ("addnormal (RG, linear)", 2D) = "grey" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3, UV4, 4)] _TarAddNormalUV ("Add-normal UV", Float) = 1
        [NoScaleOffset] _TarRampNormal ("rampnormal (RG, linear)", 2D) = "grey" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3, UV4, 4)] _TarRampNormalUV ("Ramp-normal UV", Float) = 3
        [NoScaleOffset] _TarMask ("mask (G, linear)", 2D) = "black" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3, UV4, 4)] _TarMaskUV ("Mask UV", Float) = 4
        [NoScaleOffset] _TarRamp ("ramp (RGB; u = N.V, v = mask + voffset)", 2D) = "black" {}
        _TarDifPtrb ("difptrb (diffuse perturb by the normal)", Float) = 0
        _TarVOffset ("voffset (ramp v offset)", Float) = 0
        _TarSpec ("speccp (rgb colour, w power)", Vector) = (0.5, 0.5, 0.5, 32)

        [Header(Void GW2 2577357)]
        [ToggleUI] _UseVoid ("Void (flowed tendril and rainbow layers, fresnel; emissive over the lit colour)", Float) = 0
        [NoScaleOffset] _VoidFlow ("flow (xy, linear)", 2D) = "grey" {}
        [NoScaleOffset] _VoidFlowB ("flowb (xy, linear)", 2D) = "grey" {}
        [NoScaleOffset] _VoidNoise ("noise (G, linear)", 2D) = "black" {}
        [NoScaleOffset] _VoidTendrils ("voidtendrils (RGB)", 2D) = "black" {}
        [NoScaleOffset] _VoidRainbow ("voidrainbow (RGB)", 2D) = "black" {}
        _VoidBot ("Bottom: botscal, btptspd, botdist, btptstr", Vector) = (4, 0.1, 0.4, 0.38)
        _VoidBotScroll ("Bottom: botscru, botscrv, botmult", Vector) = (0, 0, 1, 0)
        _VoidMid ("Middle: midscal, midptsp, middist, mdptstr", Vector) = (0.5, -0.1, 0.2, 0.6)
        _VoidMidScroll ("Middle: midscru, midscrv, midmult", Vector) = (0, 0.05, 1, 0)
        _VoidTop ("Top: topscal, tpptspd, topdist, tpptstr", Vector) = (1, 0.1, -0.06, 0)
        _VoidTopScroll ("Top: topscru, topscrv, topmult", Vector) = (0.2, 0, 2, 0)
        _VoidFresnel ("Fresnel: frsbias, frspowr, frsmult; w nrmlstr", Vector) = (-0.35, 0.2, 1, 0.01)
        _R7Void ("Census r7 void option (1 reveal 2602785, 2 lit + dissolve 3375858)", Float) = 0
        _R7VoidNoiseR ("Census r7: bottom noise from .r (2602785)", Float) = 0
        _R7VoidA ("Census r7 void A", Vector) = (0, 0, 0, 0)
        _R7VoidB ("Census r7 void B", Vector) = (0, 0, 0, 0)
        _R7VoidC ("Census r7 void C", Vector) = (0, 0, 0, 0)
        _R7VoidD ("Census r7 void D", Vector) = (0, 0, 0, 0)
        _R7VoidE ("Census r7 void E", Vector) = (0, 0, 0, 0)
        _R7VoidF ("Census r7 void F", Vector) = (0, 0, 0, 0)

        [Header(Holograph GW2 1709900)]
        [ToggleUI] _UseHolo ("Holograph (triplanar scanlines and cloud, flowed hex and detail, fresnel; premultiplied, One / OneMinusSrcAlpha)", Float) = 0
        _HoloColor ("Dye colour (GW2's solid texture, dyed)", Color) = (1, 0.8, 0.2, 1)
        [NoScaleOffset] _HoloCloud ("cloud (R, linear; the material's diffuse)", 2D) = "grey" {}
        [NoScaleOffset] _HoloScan ("scanlines (RGB)", 2D) = "grey" {}
        [NoScaleOffset] _HoloDetail ("mask: detail (R, linear)", 2D) = "grey" {}
        [NoScaleOffset] _HoloHex ("maskb: hex (R, linear)", 2D) = "black" {}
        [NoScaleOffset] _HoloRamp ("ramp (R, linear; u = v = |N.V|)", 2D) = "grey" {}
        [NoScaleOffset] _HoloFlow ("flow (xy, linear)", 2D) = "grey" {}
        _HoloA ("slscale, slscrll, cldpowr, addopct", Vector) = (60, 0.3, 0.2, 1.9)
        _HoloB ("dtlscal, dtlspd, dtlopct, hexopct", Vector) = (0.5, 0.4, 2.2, 2.5)
        _HoloC ("flwscal, flowspd, diffade, frnlstr", Vector) = (0.1, 0.3, 1, 0.1)
        _HoloD ("infrpwr, outfrpw, GW2 units per Unity unit", Vector) = (0.01, 0.01, 39.37, 0)

        [Header(Census r6 batches 38 to 43 GW2CensusR6.cginc)]
        _R6Proj ("r6: projector layer (_ParallaxTex = the projector)", Float) = 0
        _R6ProjFall ("r6: projector prjfall x, y; shine lerp z", Vector) = (0, 1, 1, 0)
        _R6Lit ("r6: lit add-on (600 / 601 sun wrap, 602 hair, 610 / 611 ice)", Float) = 0
        _R6HoloMode ("r6: holograph variant (0 = 1709900, 600 scan holo 757308)", Float) = 0
        _R6A ("r6: A (per mode)", Vector) = (0, 0, 0, 0)
        _R6B ("r6: B (per mode)", Vector) = (0, 0, 0, 0)
        _R6C ("r6: C (per mode)", Vector) = (0, 0, 0, 0)
        _R6D ("r6: D (per mode)", Vector) = (0, 0, 0, 0)

        [Header(Colour layers of a map object GW2ColorLayers.cginc)]
        _UseColorLayers ("Colour layers (0 = off)", Float) = 0
        _UseLayerTex ("Layer textures bound (Interior, Mod, Parallax, Screen, Interior add, Void noise, Tar mask, Tar ramp)", Float) = 0
        _LayerUVA ("UV set of textures 1-4", Vector) = (0, 0, 0, 0)
        _LayerUVB ("UV set of textures 5-8", Vector) = (0, 0, 0, 0)
        _LayerScaleA ("UV scale of textures 1-4", Vector) = (1, 1, 1, 1)
        _LayerScaleB ("UV scale of textures 5-8", Vector) = (1, 1, 1, 1)
        _LayerSrgbA ("Imported as sRGB, textures 1-4", Vector) = (0, 0, 0, 0)
        _LayerSrgbB ("Imported as sRGB, textures 5-8", Vector) = (0, 0, 0, 0)
        _Layer0A ("Layer 0: texture, strength, faces up, placement colour", Vector) = (0, 1, 0, 0)
        _Layer0B ("Layer 0: up fall from, to, weights, mods", Vector) = (0, 1, 0, 0)
        _Layer0W ("Layer 0: weights (texture + 16 channel + 64 curve)", Vector) = (0, 0, 0, 0)
        _Layer0M ("Layer 0: mod texture, fade, mod texture, fade", Vector) = (0, 1, 0, 1)
        _Layer0C ("Layer 0: colour; w shine", Vector) = (1, 1, 1, 0)
        _Layer1A ("Layer 1: texture, strength, faces up, placement colour", Vector) = (0, 1, 0, 0)
        _Layer1B ("Layer 1: up fall from, to, weights, mods", Vector) = (0, 1, 0, 0)
        _Layer1W ("Layer 1: weights (texture + 16 channel + 64 curve)", Vector) = (0, 0, 0, 0)
        _Layer1M ("Layer 1: mod texture, fade, mod texture, fade", Vector) = (0, 1, 0, 1)
        _Layer1C ("Layer 1: colour; w shine", Vector) = (1, 1, 1, 0)
        _Layer2A ("Layer 2: texture, strength, faces up, placement colour", Vector) = (0, 1, 0, 0)
        _Layer2B ("Layer 2: up fall from, to, weights, mods", Vector) = (0, 1, 0, 0)
        _Layer2W ("Layer 2: weights (texture + 16 channel + 64 curve)", Vector) = (0, 0, 0, 0)
        _Layer2M ("Layer 2: mod texture, fade, mod texture, fade", Vector) = (0, 1, 0, 1)
        _Layer2C ("Layer 2: colour; w shine", Vector) = (1, 1, 1, 0)
        _Layer3A ("Layer 3: texture, strength, faces up, placement colour", Vector) = (0, 1, 0, 0)
        _Layer3B ("Layer 3: up fall from, to, weights, mods", Vector) = (0, 1, 0, 0)
        _Layer3W ("Layer 3: weights (texture + 16 channel + 64 curve)", Vector) = (0, 0, 0, 0)
        _Layer3M ("Layer 3: mod texture, fade, mod texture, fade", Vector) = (0, 1, 0, 1)
        _Layer3C ("Layer 3: colour; w shine", Vector) = (1, 1, 1, 0)
        _LayerShine ("Shine mask (1 + texture, blue)", Vector) = (0, 0, 0, 0)

        [Header(GW2 vegetation wind VegPara Wind WindGust)]
        [Enum(Off, 0, Grass 77876, 1, Tree 56795, 2)] _VegMode ("Vegetation wind", Float) = 0
        _VegPara ("VegPara (grvegp: edge amp, branch amp, edge freq, branch freq)", Vector) = (0, 0, 0, 0)
        _VegWind ("Wind (world xyz GW2 units, w speed; from the map wind bytes, UNPROVEN)", Vector) = (0, 0, 0, 0)
        _VegWindGust ("WindGust (world xyz, w speed)", Vector) = (0, 0, 0, 0)
        _VegUnityScale ("Unity units per GW2 unit", Float) = 0.0254
        _VegNoiseAmount ("Grass jitter scale (1 = GW2's; the noise stands in for the engine texture)", Float) = 0.08
        _VegSway ("Grass sway (x the jitter; 1 = GW2's full sway, 2026-11-08 default 0.25)", Range(0, 1)) = 0.25

        [Header(Wave castlemist cloth wave)]
        [ToggleUI] _UseWave ("Wave", Float) = 0
        [Enum(GW2 cloth pins (vertex colour), 0, UV0 V, 1, UV0 V inverted, 2, Everywhere, 3)] _WaveMask ("Wave weight", Float) = 0
        _WaveAmplitude ("Amplitude (Unity units)", Float) = 0.6
        _WaveSpeed ("Speed", Float) = 2.2
        _WaveFrequency ("Ripples along the cloth", Float) = 1.4
        _WaveSway ("Sway with the wind", Float) = 0.35
        _WaveDir ("Wind direction (world)", Vector) = (1, 0, 0.3, 0)

        [Header(Cutout and burn edge GW2 opacity burnoff burncol)]
        [ToggleUI] _UseCutout ("Cutout", Float) = 0
        [NoScaleOffset] _CutoutTex ("Cutout (linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _CutoutUV ("Cutout UV", Float) = 1
        [Enum(R, 0, G, 1, B, 2, A, 3)] _CutoutChannel ("Cutout channel", Float) = 0
        _CutoutScale ("opacity (x the cutout; discard below 0.5)", Float) = 1
        _BurnOffset ("burnoff", Float) = 0
        _BurnColor ("burncol (edge glow; black = none)", Color) = (0, 0, 0, 0)

        [Header(Alpha shaping)]
        [ToggleUI] _UseMask ("Opacity mask (the mask channel x alpha)", Float) = 0
        [ToggleUI] _UseRamp ("View-angle ramp", Float) = 0
        [NoScaleOffset] _RampTex ("Ramp (R at |N.V|, linear)", 2D) = "white" {}
        [ToggleUI] _UseStep ("Step (stepmin / stepcol)", Float) = 0
        _StepMin ("stepmin", Range(0, 0.999)) = 0.75
        _StepCol ("stepcol (x scale, w offset)", Vector) = (1, 1, 1, 1)
        _AlphaScale ("Alpha scale (fade)", Float) = 1
        [ToggleUI] _SoftFade ("Soft depth fade (needs a depth texture)", Float) = 0
        _DepDist ("depdist (Unity units)", Float) = 0.4
        _DepPow ("deppow (841306: the soft fade raised to it)", Float) = 1
        _SmDif ("841306 / 3707542: diffuse uv (scale u, scale v, scroll u, scroll v)", Vector) = (1, 1, 0, 0)
        _SmDep ("841306 / 3707542: depth perturb (scale, scroll u, scroll v, uv set)", Vector) = (1, 0, 0, 1)
        _SmLift ("841306: castlemist lift of the vertex-alpha step (0 = GW2 as read)", Range(0, 1)) = 0
        _LeyLine ("841306 ley: line gain (x the raw vertex colour)", Float) = 2.6
        _LeyBody ("841306 ley: blue haze strength", Float) = 1.0
        _LeyFringe ("841306 ley: orange / magenta fringe", Float) = 0.04
        _LeyCycle ("841306 ley: flicker cycle (seconds)", Float) = 3.5

        [Header(UV sets and animation scroll u v per second rotate radians per second)]
        [ToggleUI] _UV1FromUV4 ("GW2 UV1 from UV4 (UV1 left to lightmaps)", Float) = 0
        [HideInInspector] _OutfitHide1 ("Outfit piece 1 hidden", Float) = 0
        [HideInInspector] _OutfitHide2 ("Outfit piece 2 hidden", Float) = 0
        [HideInInspector] _OutfitHide3 ("Outfit piece 3 hidden", Float) = 0
        [HideInInspector] _OutfitHide4 ("Outfit piece 4 hidden", Float) = 0
        [HideInInspector] _OutfitHide5 ("Outfit piece 5 hidden", Float) = 0
        [HideInInspector] _OutfitHide6 ("Outfit piece 6 hidden", Float) = 0
        [HideInInspector] _OutfitHide7 ("Outfit piece 7 hidden", Float) = 0
        [HideInInspector] _OutfitHide8 ("Outfit piece 8 hidden", Float) = 0
        [ToggleUI] _MeshParticle ("Drawn as a mesh particle (skill FX: world-space vertices, SkillMeshParticles' streams)", Float) = 0
        _MeshParticleObj ("Mesh particle object data in UV2.xy + UV3.x: 0 none, 1 position, 2 normal, 3 volume decal", Float) = 0
        _UVAnim0 ("UV0", Vector) = (0, 0, 0, 0)
        _UVAnim1 ("UV1", Vector) = (0, 0, 0, 0)
        _UVAnim2 ("UV2", Vector) = (0, 0, 0, 0)
        _UVAnim3 ("UV3", Vector) = (0, 0, 0, 0)
        _UVAnim4 ("UV4", Vector) = (0, 0, 0, 0)

        [Header(Lighting)]
        [ToggleUI] _Unlit ("Unlit (GW2 effect shaders)", Float) = 0
        [ToggleUI] _UseRim ("Rim light", Float) = 0
        _RimColor ("Rim colour (rimcp rgb)", Color) = (1, 1, 1, 1)
        _RimPower ("Rim power (rimcp w)", Float) = 3
        [ToggleUI] _RimShineFade ("Rim fades with shine", Float) = 0
        [ToggleUI] _RimUseMask ("Rim x (1 - mask channel)", Float) = 0
        [ToggleUI] _PremultipliedBase ("Base colour is premultiplied", Float) = 0
        [ToggleUI] _LightVolumes ("Use Light Volumes", Float) = 1
        [ToggleUI] _LightVolumeSpecular ("Light Volume speculars", Float) = 1
        _LightVolumesBias ("Light Volumes bias (along the normal)", Float) = 0
        _AmbientFloor ("Ambient floor (x the GW2 Trilight ambient, under Light Volumes)", Range(0, 1)) = 0.6
        _PointLightVolumesShading ("Point Light Volumes shading", Float) = 2

        [Header(Render state)]
        [HideInInspector] _Mode ("castlemist preset (_Mode, as Poiyomi's)", Float) = 0
        [MaterialToggle] _GammaComp ("GW2 gamma-space additive look (assumes a mid-tone scene)", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlend ("Src blend", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Dst blend", Float) = 0
        [Enum(UnityEngine.Rendering.BlendOp)] _BlendOp ("Blend op", Float) = 0
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlendAlpha ("Src blend alpha", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlendAlpha ("Dst blend alpha", Float) = 0
        [Enum(UnityEngine.Rendering.BlendOp)] _BlendOpAlpha ("Blend op alpha", Float) = 0
        [Enum(Off, 0, On, 1)] _ZWrite ("ZWrite", Float) = 1
        [Enum(UnityEngine.Rendering.CompareFunction)] _ZTest ("ZTest", Float) = 4
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 2
        [ToggleUI] _AdditiveFog ("Fog to black (additive blends)", Float) = 0
    }

    SubShader
    {
        Tags { "RenderType" = "Opaque" "Queue" = "Geometry" }

        Pass
        {
            Name "FORWARD"
            Tags { "LightMode" = "ForwardBase" }
            Blend [_SrcBlend] [_DstBlend], [_SrcBlendAlpha] [_DstBlendAlpha]
            BlendOp [_BlendOp], [_BlendOpAlpha]
            ZWrite [_ZWrite]
            ZTest [_ZTest]
            Cull [_Cull]

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vert
            #pragma fragment fragBase
            #pragma multi_compile_fwdbase
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #pragma skip_variants DYNAMICLIGHTMAP_ON
            #define CM_PASS_FORWARDBASE
            #include "GW2Core.cginc"
            ENDCG
        }

        Pass
        {
            Name "FORWARD_DELTA"
            Tags { "LightMode" = "ForwardAdd" }
            Blend [_SrcBlend] One
            BlendOp [_BlendOp]
            ZWrite Off
            ZTest LEqual
            Cull [_Cull]

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vert
            #pragma fragment fragAdd
            #pragma multi_compile_fwdadd_fullshadows
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #define CM_PASS_FORWARDADD
            #include "GW2Core.cginc"
            ENDCG
        }

        Pass
        {
            Name "ShadowCaster"
            Tags { "LightMode" = "ShadowCaster" }
            ZWrite On
            ZTest LEqual
            Cull [_Cull]

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vertShadow
            #pragma fragment fragShadow
            #pragma multi_compile_shadowcaster
            #pragma multi_compile_instancing
            #define CM_PASS_SHADOWCASTER
            #include "GW2Core.cginc"
            ENDCG
        }

        Pass
        {
            Name "META"
            Tags { "LightMode" = "Meta" }
            Cull Off

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vertMeta
            #pragma fragment fragMeta
            #define CM_PASS_META
            #include "GW2Core.cginc"
            ENDCG
        }
    }
    FallBack Off
    CustomEditor "Castlemist.GW2GUI"
}
