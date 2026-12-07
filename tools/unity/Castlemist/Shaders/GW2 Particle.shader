// castlemist: the one shader for GW2 particles in VRChat (built-in pipeline). Every GW2 particle
// pixel-shader family the importer knows is a value of _PtcShader, transcribed from the game's
// DXBC; the fire block and the maps are GW2Core.cginc's (GW2Particle.cginc has the formulas,
// README.md the property list). Unlit; the blend is the AMAT's. Needs the particle renderer's
// custom vertex streams (CastlemistMaterials.ParticleStreams): UV, UV2, AnimBlend, StableRandomXYZ.

Shader "Castlemist/GW2 Particle"
{
    Properties
    {
        _PtcStepLum ("Step on luminance (23538)", Float) = 0
        _PtcBright ("Soft colour scale (45569: 3)", Float) = 1
        [ToggleUI] _PtcDye4 ("Dye channel 4 on the colour (mount particles)", Float) = 0
        _PtcDye4R ("Dye 4 R row", Vector) = (1, 0, 0, 0)
        _PtcDye4G ("Dye 4 G row", Vector) = (0, 1, 0, 0)
        _PtcDye4B ("Dye 4 B row", Vector) = (0, 0, 1, 0)
        _PtcStraight ("Step-alpha (10): 1 straight alpha (52696), 2 edge colour + hard step (2247287)", Float) = 0
        _PtcSoftPert ("Perturb, per family: 1: 1 680919 (two taps), 2 991037 (one tap), 3 1763157 (two taps x mask); 3 / 4: 1 one tap (1938409, 2490884 / 991036); 5: 1 no uv1 phase (2591650, 1998428, 2759298); 10: 1 offset tap (1009235)", Float) = 0
        _PtcCugfade ("Glyph cugfade (55967)", Float) = 1
        _PtcGlowA ("Perturbed glow glowcfb (1654238; vc.g 0)", Vector) = (0, 0, 0, 1)
        _PtcGlowB ("Perturbed glow glowcf (1654238; vc.g 1)", Vector) = (1, 1, 1, 1)
        _PtcPert ("Perturbed glow ptscale, ptamnt", Vector) = (1, 0, 0, 0)
        _PtcPertSpeed ("Perturbed glow xspeed, yspeed, xadd, yadd", Vector) = (0, 0, 0, 0)
        // 2026-11-06: a plain Float (Unity's [Enum] drawer takes at most 7 pairs)
        _PtcLitMode ("Lit mode (16: 0 Step 339180, 1 Wrap 48318, 2 Opaque 50686, 3 Lit fade 43955 (+ _AlphaPremultiply 46939, + _PtcFadeVcR 1763922), 4 Step soft 53182, 5 Lit sprite 53187, 6 Flow ramp 665567, 8 Top lit 543111 / 560796, 10 Erode emissive 58114, 11 Wrap step alpha 191522, 12 Normal SH spec 2490926, 13 Step spec 56216, 16 Light buffer 1009180, 17 Subsurface 2075349; 19: 7 N.L spec 643098; 43: 18 Flash 3331263; 5: 19 Lit flow 1761997)", Float) = 0
        _PtcEdge ("Depth: x 1 the deptest band (959526, 2261285, 959288), y depthe; x 2 near fade (339022), z deppow", Vector) = (0, 0, 0, 0)
        _PtcLitK ("Lit step: deppow (339180), ambint, minlum (48318)", Vector) = (8, 1, 0.1, 0)
        _PtcRotUV ("Rot mask uvoffst", Vector) = (0, 0, 1, 1)
        _PtcRot ("Rot mask rota", Vector) = (0, 0, 0, 0)
        _PtcRotB ("Swirl rotb", Vector) = (0, 0, 0, 0)
        _PtcColor ("Rot mask color", Vector) = (1, 1, 1, 1)
        _PtcMlt ("Rot mask mltblnd", Vector) = (1, 0, 0, 0)
        _PtcDistAmt ("Flow distort distamt", Vector) = (0, 0, 0, 0)
        _PtcShader ("GW2 particle shader (family: GW2Particle.cginc; census D-G: 60-62, 70-74, 80-83, 90-94; census batches 01-10: 100+)", Float) = 0
        _PtcSub ("Census sub-variant (per family; batch_NN.md)", Float) = 0
        _CxA ("Census A (per family; GW2Particle.cginc names each)", Vector) = (0, 0, 0, 0)
        _CxB ("Census B", Vector) = (0, 0, 0, 0)
        _CxC ("Census C", Vector) = (0, 0, 0, 0)
        _CxD ("Census D", Vector) = (0, 0, 0, 0)
        _CxE ("Census E", Vector) = (0, 0, 0, 0)
        _CxF ("Census F", Vector) = (0, 0, 0, 0)
        _CxG ("Census G", Vector) = (0, 0, 0, 0)
        _CxH ("Census H", Vector) = (0, 0, 0, 0)
        // census batches 11-15 (2026-11-07; integrate_phase2.md): the particle dye and family options
        _PtcDye ("Dye (families 1-5, 32, 90, 123): 0 off, 1 sequential, 2 weighted, 3 constant weights (_PtcDyeK), 4 x palette (_FireDye)", Float) = 0
        _PtcDyeLum ("Dye: x sat(k lum), k (0 off)", Float) = 0
        _PtcDyeLumSrc ("Dye lum of: 0 the texel, 1 the dye input", Float) = 0
        _PtcDyeMask ("Dye mask: 0 Census map C (_SwB) at uv0, 1 the sprite texel", Float) = 0
        _PtcDyeK ("Dye constant weights (dyechan)", Vector) = (0, 0, 0, 0)
        _R9PtcDye ("Dye (census phase 3): x dp3 rows, y gate on, zw gate min / max (dfdssmn, dfdssmx)", Vector) = (0, 0, 0, 0)
        _PtcDyeTarget ("Flow: dye the step colour (2 T dye(C))", Float) = 0
        _PtcDyeOver ("Flow: dye-over (_CxB ostarcl, _CxC oendcl, _CxD.x dyeove)", Float) = 0
        _PtcNoFog ("No fog (GW2 draws it unfogged)", Float) = 0
        _PtcFlowOut ("Flow output: 1 (rgb a soft, a^2 soft), 2 (rgb a soft, a soft)", Float) = 0
        _PtcOpacityPost ("Flow: x opacity after the colour step (0 off)", Float) = 0
        _PtcFlowDiffade ("Flow: the rgb x that opacity too", Float) = 0
        _PtcFlowRamp ("Flow: colour from the ramp (_RampTex) at the step", Float) = 0
        _PtcScreenTile ("Flow: x the screen tile (_MaskTex) at zotile (0 off)", Float) = 0
        _PtcFarFade ("Flow: far fade (mode 1 rgb / 2 alpha, 100 neardis, 100 fardist; GW2 units)", Vector) = (0, 0, 0, 0)
        _Dye1R ("Dye channel 1 R row", Vector) = (1,0,0,0)
        _Dye1G ("Dye channel 1 G row", Vector) = (0,1,0,0)
        _Dye1B ("Dye channel 1 B row", Vector) = (0,0,1,0)
        _Dye2R ("Dye channel 2 R row", Vector) = (1,0,0,0)
        _Dye2G ("Dye channel 2 G row", Vector) = (0,1,0,0)
        _Dye2B ("Dye channel 2 B row", Vector) = (0,0,1,0)
        _Dye3R ("Dye channel 3 R row", Vector) = (1,0,0,0)
        _Dye3G ("Dye channel 3 G row", Vector) = (0,1,0,0)
        _Dye3B ("Dye channel 3 B row", Vector) = (0,0,1,0)
        _Dye4R ("Dye channel 4 R row", Vector) = (1,0,0,0)
        _Dye4G ("Dye channel 4 G row", Vector) = (0,1,0,0)
        _Dye4B ("Dye channel 4 B row", Vector) = (0,0,1,0)
        _R8Sub ("Census r8 sub-variant (families 800+; GW2CensusR8Particle.cginc)", Float) = 0
        _R8A ("Census r8 A", Vector) = (0, 0, 0, 0)
        _R8B ("Census r8 B", Vector) = (0, 0, 0, 0)
        _R8C ("Census r8 C", Vector) = (0, 0, 0, 0)
        [NoScaleOffset] _BumpMap ("Census: perturb / normal (maps.normal)", 2D) = "bump" {}
        [NoScaleOffset] _VdTex ("Census: map B", 2D) = "white" {}
        [NoScaleOffset] _SwB ("Census: map C", 2D) = "white" {}
        _MainTex ("Colour (RGB), alpha (A)", 2D) = "white" {}
        [HideInInspector] _Color ("Colour", Color) = (1, 1, 1, 1)
        [ToggleUI] _FrameBlend ("Blend flipbook frames (UV2, AnimBlend)", Float) = 1
        [ToggleUI] _PtcTexAlphaRgb ("Soft: colour x the texture's alpha", Float) = 1
        [ToggleUI] _PtcVcColour ("Colour x 2 x vertex colour (2: x vertex colour without the x 2, 58202; on all four, 1676190; set by the importer)", Float) = 1
        [ToggleUI] _PtcFadeVcR ("Step: fade by the vertex red (else Alpha scale)", Float) = 0
        [ToggleUI] _AlphaPremultiply ("Basic: colour x alpha (One-source blends) (flow: 2 1938714, 3 2759298; lit mode 3: 1 46939; set by the importer)", Float) = 0
        _Cutoff ("AlphaRef (discard below)", Range(0, 1)) = 0.0039216

        [Header(Alpha shaping)]
        _StepMin ("step / stepmin", Range(0, 0.999)) = 0.75
        _AlphaScale ("diffade (alpha scale)", Float) = 1
        [ToggleUI] _SoftFade ("Soft depth fade (needs a depth texture)", Float) = 1
        _DepDist ("depfade / depdist (Unity units)", Float) = 0.4318

        [Header(Flow vertex colour holds the parameters)]
        [NoScaleOffset] _FlowTex ("Flow (RG, linear)", 2D) = "grey" {}
        _Flow ("flow (uv scale, strength, power, scroll)", Vector) = (1, 1, 1, 0)
        _FlowStart ("startcl", Color) = (1, 1, 1, 1)
        _FlowEnd ("endcl", Color) = (1, 1, 1, 1)
        _FlowStep ("stepcol (min, max)", Vector) = (0, 1, 0, 0)

        [Header(Flow layer 1764372)]
        [NoScaleOffset] _LayerTex ("Layer (opacitytile; nebula background)", 2D) = "white" {}
        _LayerScroll ("uvscrol (uv scale xy, scroll per second zw)", Vector) = (1, 1, 0, 0)
        _LayerFlowUV ("flowuv (scale xy, scroll per second zw)", Vector) = (0, 0, 0, 0)

        [Header(Nebula 728777)]
        [NoScaleOffset] _PerturbTex ("perturb (RG, linear)", 2D) = "grey" {}
        _BasePtrb ("perturb (offset strength)", Float) = 0.1
        _PtcUVSS ("uvss (perturb scroll xy per second, uv scale z)", Vector) = (0, 0, 1, 0)
        _ScreenTile ("zotile (background tiles across the screen)", Float) = 5

        [Header(Flow scroll 2577355 2672182)]
        _PtcPertScale ("pertscl (scroll layer UV scale; the layer is _LayerTex, its offset _BasePtrb)", Float) = 1

        [Header(Add layer second pass 1601524)]
        [ToggleUI] _UseAddLayer ("Add layer", Float) = 0
        [NoScaleOffset] _AddTex ("add (R step, A coverage)", 2D) = "black" {}
        _AddColor ("addcolr", Color) = (1, 1, 1, 1)
        _AddStepMin ("stepmin", Range(0, 0.999)) = 0.75

        [Header(Fire GW2 fx fire 977200 1171331)]
        [HideInInspector] _UseFire ("Fire", Float) = 0
        [Enum(Flow flame 740364, 0, Stepped flame 965703, 1, Noise particle 977200, 2, Dyed noise particle 1171331, 3)] _FireMode ("Fire shader", Float) = 2
        [HideInInspector] _FireNoEdge ("No silhouette fade", Float) = 1
        [NoScaleOffset] _MaskTex ("mask", 2D) = "white" {}
        [NoScaleOffset] _FireDetail ("firedetail (G, linear)", 2D) = "black" {}
        [NoScaleOffset] _FireFlowB ("flowb (RG, linear)", 2D) = "grey" {}
        [NoScaleOffset] _RampTex ("ramp", 2D) = "white" {}
        _FireUV0 ("fireduv", Vector) = (0, 0, 1, 1)
        _FireUV1 ("flowuv", Vector) = (0, 0, 1, 1)
        _FireUV2 ("flowbuv", Vector) = (0, 0, 1, 1)
        _FireParams ("Fire params (perturb, scalep, speedp, speed)", Vector) = (0, 1, 0, 0)
        _FireParams2 ("Fire params 2 (scale, scaleb)", Vector) = (1, 1, 0, 0)
        _FireParams3 ("Fire params 3", Vector) = (0, 1, 1, 0)
        _FireColorL ("colorl (raw GW2 value)", Vector) = (1, 1, 1, 1)
        _FireColorH ("colorh (raw GW2 value)", Vector) = (1, 1, 1, 1)
        _FireDye ("Dye palette colour (1171331)", Vector) = (1, 1, 1, 1)
        [NoScaleOffset] _EnvCube ("Cubemap (3670570, family 72; GW2 axes, raw)", Cube) = "grey" {}

        [Header(UV)]
        _UVAnim0 ("UV0 animation (scroll xy, rotate z)", Vector) = (0, 0, 0, 0)
        _UnityScale ("Unity units per GW2 unit", Float) = 0.0254

        [Header(Render state)]
        [HideInInspector] _Mode ("castlemist preset (_Mode, as Poiyomi's)", Float) = 5
        [MaterialToggle] _GammaComp ("GW2 gamma-space additive look (assumes a mid-tone scene)", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlend ("Src blend", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Dst blend", Float) = 6
        [Enum(UnityEngine.Rendering.BlendOp)] _BlendOp ("Blend op", Float) = 0
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlendAlpha ("Src blend alpha", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlendAlpha ("Dst blend alpha", Float) = 6
        [Enum(UnityEngine.Rendering.BlendOp)] _BlendOpAlpha ("Blend op alpha", Float) = 0
        [Enum(Off, 0, On, 1)] _ZWrite ("ZWrite", Float) = 0
        [Enum(UnityEngine.Rendering.CompareFunction)] _ZTest ("ZTest", Float) = 4
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 0
        [ToggleUI] _AdditiveFog ("Fog to black (additive blends)", Float) = 1
    }

    SubShader
    {
        Tags { "Queue" = "Transparent" "RenderType" = "Transparent" "IgnoreProjector" = "True" "PreviewType" = "Plane" }

        Pass
        {
            Name "FORWARD"
            Tags { "LightMode" = "ForwardBase" }
            Blend [_SrcBlend] [_DstBlend], [_SrcBlendAlpha] [_DstBlendAlpha]
            BlendOp [_BlendOp], [_BlendOpAlpha]
            ZWrite [_ZWrite]
            ZTest [_ZTest]
            Cull [_Cull]
            ColorMask RGB

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vertParticle
            #pragma fragment fragParticle
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #define CM_PASS_PARTICLE
            #include "GW2Particle.cginc"
            ENDCG
        }

        // GW2 1601524's pass 1 (SrcAlpha / One, from its AMAT): off unless _UseAddLayer (the importer
        // also disables the "Always" pass of a material without one).
        Pass
        {
            Name "ADDLAYER"
            Tags { "LightMode" = "Always" }
            Blend SrcAlpha One
            ZWrite Off
            ZTest [_ZTest]
            Cull [_Cull]
            ColorMask RGB

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vertParticle
            #pragma fragment fragAddLayer
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #define CM_PASS_PARTICLE
            #include "GW2Particle.cginc"
            ENDCG
        }
    }
    FallBack Off
    CustomEditor "Castlemist.GW2ParticleGUI"
}
