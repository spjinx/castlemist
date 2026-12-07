// castlemist: GW2's screen-distortion effects for VRChat (built-in pipeline). The one exception to
// "one shader": a GrabPass cannot be switched off per material, so it lives here, and only these
// materials pay for the grab (one named grab, _CastlemistGrab, shared by all of them per frame).
// Ported from the game's DXBC (named uniforms):
//   offset = (map(uv).xy x 2 - 1) x distort (+ distort with _DistortBias, 50159, 49659, 63923)
//            x reflect(view, N).xy (_ViewReflect; not 339341) x mask(uv).R (_MaskOffset, 339341)
//            x a distance fade (_UseLit, 630598) in screen UV; a second map's normal is blended
//            in with _UseMap2 (47396)
//   the offset is dropped where a depth tap at the offset is in front of the surface (the game's
//   four-tap test; _DepthReject; needs the camera depth texture, otherwise nothing is rejected)
//   colour = grab(screen uv + offset) x _Tint (592660, 27304, 49659, 63923: modxcol x 2)
//            x vertex colour x 2 (_UseVertexColor, 709206)
//            x _MainTex(uv).rgb x 2 (_TintTex: 752360, the Mad King portal's edge particles, ps 31 read
//            2026-10-23; alpha the step of mask.G with the vertex alpha inside it, _StepVertexAlpha:
//            smooth01(saturate(stepmin (mask.g + vc.a - 1) / (1 - stepmin))) x vc.r x the soft fade)
//   54331 (ps read 2026-11-05): the 339341 path: (distort(uv0).xy x 2 - 1) x distort.x x mask(uv1).R, no
//            view reflection, the four-tap foreground test, opaque
//   57424 (ps read 2026-11-05, "MeshDist"): a = normal(uv0), b = distort(uv1) (each xy x 2 - 1, z rebuilt);
//            s = a + b - a b (_Map2Mode 1); off = normalize(s).xy x distort.x x the view reflection x
//            (1 - ramp(N.V).R) (_RampOffset); no test; colour the grab; alpha mask(uv2).R, discard < AlphaRef
//   grab tint (_GrabTint, no offset; ps read 2026-11-05; opaque): G = the grab (gamma), k = LightBuffer.y
//            (UNPROVEN: 1, _LightBufferScale); 1 (52906): c = G k (e.rgb / e.a)^2 cubecol.rgb, e = the cube at
//            reflect(-V, N) in GW2 axes; 2 (60670): c = T.rgb (G k + sat(2 (T.a - 0.5))), T = the diffuse;
//            3 (54632, ps read 2026-11-05, Ashes of the Just's 296840; opaque): N from the normal map (_DistortTex);
//            D = lerp(S(uvS + 0.01833 n.xy).rgb, T.rgb, S(uvS).a) (S: subsurface, _MaskTex; GW2 also shifts uvS by
//            the tangent view x pardist: not ported); w = (0.75 + 0.25 (1 - N.V)^2) sat(2 (T.a - 0.5)) envptrb.x;
//            c = lerp(G k D, probe(reflect(-V, N)) envcol, w). GW2's sun subsurface and decal terms are not ported
//   particle refractions, _FlowRamp.x modes (2026-11-06 census, ports_census_A / B.md; ps read 2026-11-06):
//            1 665594 / 959396 (_FlowRamp.w 1: its own offset map, the sRGB baseColor as the ramp, alpha mask(uv0).r);
//            4 54247 / 50670 (50670: x the soft fade over depth.x); 6 1728689: the scene offset by a scrolled normalmap
//            (g (-0.5, 0.5) + frac(t (0.05, -0.05))) x distamt, colour grab vc.rgb^2, alpha baseColor.r opacity vc.a^2 soft(4);
//            7 2478051: a 7x7 motion-vector flipbook smoke (normal + alpha) by vc.r refracting a tinted scene, front / back
//            colours by the view angle to the emitter, a view-projected macro mask, backlit, a cube specular (_SmkFront /
//            _SmkRange / _SmkMacro / _SmkLit); 10 3331595: GW2's motion-vector flipbook (phase vc.r) of (normal rgb, alpha); a
//            view-space macro map picks front (x 2 radiation) / back / backlit; the scene at F.a n3.xy dstnrm x dsttint mixed in
//            by lerp(dstblnd, 1 - F.b, txdstrt); + a cube specular (g / a)^2 (borrows _Tint / _LitDiffuse / _GlassSpec /
//            _CubeCol / _StepCol / _UVAnim1..3 / _SunScale); 11 2478083: a normal-map (baseColor) refraction x mask.rg x
//            |vc.a|^dispow distort x the screen-edge and depth (distred) fades; colour lerp(1, vc.rgb, W.r x) grab + W edgetin y
//            (x, y: falloff steps of eyevect . n); alpha mask.r soft (no vc.a)
//            census D-F (ports_census_D / E / F.md; ps read 2026-11-06): 18 3331294: an opaque cutout motion-vector flipbook
//            (phase vc.r x loops, no caps) of the baseColor x tint x (grab x LightBuffer.y + emissiv) (_Tint, _CubeCol.xy,
//            _LightBufferScale; UNPROVEN: t14 may be GW2's light buffer); 22 740032: 729279's refraction (mask.r vc.a soft,
//            2 grab vc.rgb) with off x (-viewDir.xy) x sat(1 - NDC z) disdis, the NDC term ~ GW2's near plane / depth (_FlowRamp.z,
//            UNPROVEN 5 GW2 units); 26 2247968: (distort.rg x 2 - 1) x mask.rg x |vc.a|^dispow distort x the edge and soft fades;
//            colour 2 grab lerp(0.5, vc.rgb, mask.r vc.a); alpha smooth01(sat(4 mask.r)) smooth01(sat(vc.a / fdpwr)) soft (no vc.a)
//   particles: _ParticleRect maps UV0 by _MainTex_ST (the cloud's texCoordRect, as GW2's CPU-built
//            particle vertices carry it) for every map
//   alpha  = 1 (50159, 339341, 49659), or alphaMask(uv) with AlphaRef discard (47396, 63923 mask.G,
//            57026 mask.R, 709206: x vertex alpha), or the GW2 step of mask.G (stepmin, stepcol)
//            x ramp(|N.V|) x soft depth fade (592660, 27304)
// One lit path (the sun is Unity's main directional light, unshadowed: GW2's VSM is not ported;
// fres = 1 - N.V; the normal is the distortion map in the mesh tangent frame, the geometric
// normal where the mesh has no tangents):
//   lit glass (_UseLit, 630598): c = diffuse x grab x 2; alpha = saturate(2 x diffuse.a),
//            r = gloss = saturate(2 x diffuse.a - 1)
//   glass (_Glass 1, 49659 / 63923): c = grab x modxcol x 2; with a decal (_UseMainTex, the
//            same map slot) c = lerp(c', decal.rgb x (SH or Light Volumes + sun x N.L),
//            saturate(2 decal.a)) after the sun step below, r = min(1, 1 - saturate(2a) + saturate(2a - 1))
//   both:    c = lerp(c x (1 - 0.3 fres^6), saturate(c x sun x 1.5), saturate(0.25 (1 - N.L)(1 - V.L)))
//            c = lerp(c, probe(reflect(-V, N)), r x fres^1.5) + sun x _GlassSpec x pow(N.H, 256) x r
//   water (_Glass 2, 57026): nA = lerp(z, map2(uv1), mask.B), nB = lerp(z, map(uv0), mask.G);
//            A = grab(uv - (nA.xy + 1) distort), B = grab(uv + (nB.xy + 1) distort); n = 2 s
//            (s.z / s.s) - z, s = nA + nB; c = lerp(B, A, fres^1.5); c = lerp(c, probe, 0.25 fres^1.5)
//            + sun x speccp.rgb x 2 x pow(N.H, speccp.w); alpha = mask.R
//   river (_Glass 3, 3135427): CM_River (two scrolled normals, refraction, cube, watcol overlay, depth fade)
// Map convention: an x-<role> data map is GW2's RG as stored; the exporter's "Normal" is a Unity
// normal map (green flipped; _DistortIsNormal / _DistortTex2IsNormal). Screen offsets use GW2's
// raw xy, lighting uses Unity's tangent convention (raw green flipped).

Shader "Castlemist/GW2 Distort"
{
    Properties
    {
        [NoScaleOffset] _DistortTex ("Distortion / normal map (RG, linear)", 2D) = "bump" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _DistortUV ("Distortion UV", Float) = 0
        [ToggleUI] _DistortIsNormal ("Distortion map is a Unity normal map", Float) = 0
        [ToggleUI] _UseMap2 ("Blend a second normal map", Float) = 0
        [NoScaleOffset] _DistortTex2 ("Second normal map (RG, linear)", 2D) = "bump" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _DistortUV2 ("Second map UV", Float) = 1
        [ToggleUI] _DistortTex2IsNormal ("Second map is a Unity normal map", Float) = 0
        _Distort ("distort (strength)", Float) = 0.05
        [ToggleUI] _DistortBias ("Add distort as a bias (50159)", Float) = 0
        [ToggleUI] _ViewReflect ("Offset x view reflection", Float) = 1
        [ToggleUI] _AdditiveFog ("Fog to black (an additive blend: 729391)", Float) = 0
        _FlowRamp ("Particle refraction: mode (1 665594 / 959396, 2 797646, 3 797215 / 1946875, 4 54247 / 50670, 5 770842, 6 1728689, 7 2478051, 10 3331595, 11 2478083, 18 3331294, 22 740032, 26 2247968), params", Vector) = (0, 0, 0, 0)
        [ToggleUI] _MaskOffset ("Offset x mask R (339341)", Float) = 0
        [ToggleUI] _DepthReject ("Keep foreground out (depth test)", Float) = 1
        [HDR] _Tint ("Tint (modxcol x 2)", Color) = (1, 1, 1, 1)
        [ToggleUI] _UseVertexColor ("Colour x vertex colour x 2, alpha x vertex alpha", Float) = 0
        [ToggleUI] _TintTex ("Colour x the diffuse (_MainTex) x 2 (752360)", Float) = 0
        [ToggleUI] _StepVertexAlpha ("Step the mask with the vertex alpha, x vertex red (752360)", Float) = 0
        [HideInInspector] _OutfitHide1 ("Merged piece 1 hidden", Float) = 0
        [HideInInspector] _OutfitHide2 ("Merged piece 2 hidden", Float) = 0
        [HideInInspector] _OutfitHide3 ("Merged piece 3 hidden", Float) = 0
        [HideInInspector] _OutfitHide4 ("Merged piece 4 hidden", Float) = 0
        [HideInInspector] _OutfitHide5 ("Merged piece 5 hidden", Float) = 0
        [HideInInspector] _OutfitHide6 ("Merged piece 6 hidden", Float) = 0
        [HideInInspector] _OutfitHide7 ("Merged piece 7 hidden", Float) = 0
        [HideInInspector] _OutfitHide8 ("Merged piece 8 hidden", Float) = 0
        [Enum(Sum 47396, 0, Screen 57424, 1)] _Map2Mode ("Second map blend", Float) = 0
        [ToggleUI] _RampOffset ("Offset x (1 - ramp(N.V).R) (57424)", Float) = 0
        [Enum(Off, 0, Cube 52906, 1, Diffuse 60670, 2, Obsidian 54632, 3)] _GrabTint ("Grab tint (no offset)", Float) = 0
        [NoScaleOffset] _EnvCube ("Cubemap (52906; GW2 axes, raw)", Cube) = "grey" {}
        _CubeCol ("cubecol", Vector) = (1, 1, 1, 1)
        _LightBufferScale ("LightBuffer.y (UNPROVEN: 1)", Float) = 1
        [ToggleUI] _ParticleRect ("UV0 through _MainTex's tiling and offset (a particle's atlas rect)", Float) = 0
        [ToggleUI] _MeshParticle ("Drawn as a mesh particle (skill FX: world-space vertices, the centre in TEXCOORD5)", Float) = 0

        [Header(Alpha)]
        [Enum(Opaque, 0, Alpha mask, 1, Stepped mask, 2)] _AlphaSource ("Alpha", Float) = 0
        [NoScaleOffset] _MaskTex ("Mask (linear)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _MaskUV ("Mask UV", Float) = 1
        [Enum(R, 0, G, 1, B, 2, A, 3)] _MaskChannel ("Mask channel", Float) = 0
        _Cutoff ("AlphaRef", Range(0, 1)) = 0.004
        _StepMin ("stepmin", Range(0, 0.999)) = 0.75
        _StepCol ("stepcol (x scale, w offset)", Vector) = (1, 1, 1, 1)
        [ToggleUI] _UseRamp ("View-angle ramp", Float) = 0
        [NoScaleOffset] _RampTex ("Ramp (R at |N.V|, linear)", 2D) = "white" {}
        [ToggleUI] _SoftFade ("Soft depth fade", Float) = 0
        _DepDist ("depdist (Unity units)", Float) = 0.4

        [Header(Lit glass 630598)]
        [ToggleUI] _UseLit ("Lit glass (diffuse, sun, reflection probe)", Float) = 0
        [NoScaleOffset] _MainTex ("Diffuse or decal (RGB colour, A coverage and gloss)", 2D) = "white" {}
        [Enum(UV0, 0, UV1, 1, UV2, 2, UV3, 3)] _MainUV ("Diffuse UV", Float) = 0
        [ToggleUI] _UseMainTex ("Diffuse from the map (else the colour below)", Float) = 0
        _LitDiffuse ("Diffuse when no map (A 0.5: opaque, no gloss)", Color) = (0.5, 0.5, 0.5, 0.5)
        _LitFadeDist ("Distortion fade distance (Unity units)", Float) = 77.9
        _SunScale ("Sun colour scale", Float) = 1

        [Header(Glass and water 49659 63923 57026)]
        [Enum(Off, 0, Glass, 1, Water, 2, River 3135427, 3)] _Glass ("Refracting glass or water", Float) = 0
        _RiverCol ("River watcol (gamma rgb, a opacity)", Vector) = (0.5, 0.5, 0.5, 0.78)
        _RiverParams ("River (dispow x 0.05, refpow, shadpow, 0)", Vector) = (0.025, 0.1, 0.5, 0)
        _RiverUV ("River UV scales (scalea, scaleb)", Vector) = (3, 1.5, 0, 0)
        _RiverMove ("River scroll per second (moveuvs x 0.04)", Vector) = (0.04, 0.01, 0.02, 0.03)
        _GlassSpec ("Specular colour (water: speccp)", Color) = (1, 1, 1, 1)
        _GlassSpecPower ("Specular power (256; water: speccp.w)", Float) = 256
        [ToggleUI] _GlassSpecDouble ("Specular x2 (water)", Float) = 0
        _ReflectionStrength ("Reflection probe strength", Float) = 1
        [ToggleUI] _LightVolumes ("Use Light Volumes (glass decal)", Float) = 1
        _LightVolumesBias ("Light Volumes bias (along the normal)", Float) = 0
        _PointLightVolumesShading ("Point Light Volumes shading", Float) = 2
        [Header(GW2 haze copied from the haze material by HazeCopy)]
        [ToggleUI] _UseHaze ("Apply the GW2 haze", Float) = 0
        _HazeNear ("nearColor", Color) = (0.6, 0.65, 0.7, 1)
        _HazeFar ("farColor", Color) = (0.6, 0.65, 0.7, 1)
        _HazeHeight ("heightColor", Color) = (0.6, 0.65, 0.7, 0)
        _HazeDistRange ("distRange (d0, d1) GW2 units", Vector) = (2000, 40000, 0, 0)
        _HazeHeightRange ("heightRange (h0, h1)", Vector) = (0, -2000, 0, 0)
        _HazeDepthCue ("depthCue", Float) = 0.001
        [ToggleUI] _HazeNearFade ("Height haze also starts at d0 (castlemist, UNPROVEN)", Float) = 0
        _HazeMapOriginY ("Map root world Y", Float) = 0
        _HazeUnityScale ("Unity units per GW2 unit", Float) = 0.0254
        _HazeAmount ("Haze amount", Range(0, 2)) = 1

        [Header(Particle smoke 2478051 _FlowRamp 7)]
        _SmkFront ("2478051 frontb", Vector) = (0, 0, 0, 0)
        _SmkRange ("2478051 bckrnge", Vector) = (-0.9, -1, -1, 1)
        _SmkMacro ("2478051 macrouv xy x macrmul / unity scale, macrouv zw", Vector) = (0.04, 0.04, 0.5, 0.5)
        _R2A ("Census r2 A (GW2CensusR2Distort.cginc, _FlowRamp.x 200-299)", Vector) = (0, 0, 0, 0)
        _R2B ("Census r2 B", Vector) = (0, 0, 0, 0)
        _R2C ("Census r2 C", Vector) = (0, 0, 0, 0)
        _R2D ("Census r2 D", Vector) = (1, 1, 1, 0)
        _SmkLit ("2478051 backlit", Vector) = (1, 1, 1, 0)

        [Header(UV animation scroll u v per second rotate radians per second)]
        _UVAnim0 ("UV0", Vector) = (0, 0, 0, 0)
        _UVAnim1 ("UV1", Vector) = (0, 0, 0, 0)
        _UVAnim2 ("UV2", Vector) = (0, 0, 0, 0)
        _UVAnim3 ("UV3", Vector) = (0, 0, 0, 0)

        [Header(Census r3 batch 21 GW2CensusR3Distort.cginc)]
        _R3DMode ("Census r3 mode (300-310; 0 off)", Float) = 0
        _R3DA ("Census r3 A (per mode)", Vector) = (0, 0, 0, 0)
        _R3DB ("Census r3 B", Vector) = (0, 0, 0, 0)
        _R3DC ("Census r3 C", Vector) = (0, 0, 0, 0)

        [Header(Render state)]
        [Enum(UnityEngine.Rendering.BlendMode)] _SrcBlend ("Src blend", Float) = 1
        [Enum(UnityEngine.Rendering.BlendMode)] _DstBlend ("Dst blend", Float) = 0
        [Enum(Off, 0, On, 1)] _ZWrite ("ZWrite", Float) = 0
        [Enum(UnityEngine.Rendering.CullMode)] _Cull ("Cull", Float) = 2
    }

    SubShader
    {
        // After the opaque scene and the other transparents' queue start: the grab sees them.
        Tags { "Queue" = "Transparent" "RenderType" = "Transparent" "IgnoreProjector" = "True" }

        GrabPass { "_CastlemistGrab" }

        Pass
        {
            // ForwardBase (was Always): Unity fills _WorldSpaceLightPos0 / _LightColor0 with the
            // main directional light and the SH only for forward passes; the lit blocks read them.
            // Still one draw per object; no fwdbase multi_compile (no shadows, no vertex lights:
            // GW2's VS point lights are left to Light Volumes).
            Tags { "LightMode" = "ForwardBase" }
            Blend [_SrcBlend] [_DstBlend]
            ZWrite [_ZWrite]
            Cull [_Cull]

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            #include "UnityLightingCommon.cginc"
            #include "CastlemistLightVolumes.cginc"
            #include "GW2HazeFog.cginc"

            // Samplers: _CastlemistGrab, _CameraDepthTexture, _DistortTex (shared by every 2D map),
            // linear_clamp, unity_SpecCube0, plus Light Volumes' own (well under 16).
            UNITY_DECLARE_SCREENSPACE_TEXTURE(_CastlemistGrab);
            UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);
            float4 _CameraDepthTexture_TexelSize;   // 2026-11-12: z <= 16 when Unity rendered no depth texture (no shadowed light): the depth reads are skipped
            #define CM_HAS_DEPTH (_CameraDepthTexture_TexelSize.z > 16)
            UNITY_DECLARE_TEX2D(_DistortTex);
            UNITY_DECLARE_TEX2D_NOSAMPLER(_DistortTex2);
            UNITY_DECLARE_TEX2D_NOSAMPLER(_MaskTex);
            UNITY_DECLARE_TEX2D_NOSAMPLER(_RampTex);
            UNITY_DECLARE_TEX2D_NOSAMPLER(_MainTex);
            SamplerState sampler_linear_clamp;
            UNITY_DECLARE_TEXCUBE_NOSAMPLER(_EnvCube);
            float _Map2Mode, _RampOffset, _GrabTint, _LightBufferScale;
            float4 _CubeCol;
            float4 _FlowRamp;   // 665594: (on, flowuvs, flowpow, 0)
            float _DistortUV, _DistortUV2, _UseMap2, _Distort, _DistortBias, _DepthReject, _ViewReflect, _MaskOffset;
            float _DistortIsNormal, _DistortTex2IsNormal;
            half4 _Tint;
            float _AdditiveFog;   // 729391 (census batch 20, 2026-11-07): SrcAlpha / One, GW2 fogs it to black
            float _UseVertexColor, _TintTex, _StepVertexAlpha, _ParticleRect, _MeshParticle;
            float4 _MainTex_ST;
            float _AlphaSource, _MaskUV, _MaskChannel, _Cutoff, _StepMin, _UseRamp, _SoftFade, _DepDist;
            float _UseLit, _MainUV, _UseMainTex, _LitFadeDist, _SunScale;
            half4 _LitDiffuse;
            float _Glass, _GlassSpecPower, _GlassSpecDouble, _ReflectionStrength;
            half4 _GlassSpec;
            half _LightVolumes, _LightVolumesBias, _PointLightVolumesShading;
            float4 _StepCol, _UVAnim0, _UVAnim1, _UVAnim2, _UVAnim3;
            float4 _SmkFront, _SmkRange, _SmkMacro, _SmkLit;   // 2478051 (_FlowRamp 7)

            struct appdata
            {
                float4 vertex : POSITION;
                float3 normal : NORMAL;
                float4 tangent : TANGENT;
                float4 color : COLOR;
                float2 uv0 : TEXCOORD0;
                float2 uv1 : TEXCOORD1;
                float2 uv2 : TEXCOORD2;
                float2 uv3 : TEXCOORD3;
                float2 uv6 : TEXCOORD6;   // a merged mesh's piece number (castlemist GW2Outfits / GW2Weapons)
                float4 ptcCenter : TEXCOORD5;   // a mesh particle's centre (_MeshParticle; GW2Core.cginc), world space
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };

            struct v2f
            {
                float4 pos : SV_POSITION;
                float4 uv01 : TEXCOORD0;
                float4 uv23 : TEXCOORD1;
                float4 grabPos : TEXCOORD2;   // z: view depth
                float3 worldNormal : TEXCOORD3;
                float3 worldPos : TEXCOORD4;
                float2 viewReflect : TEXCOORD5;
                UNITY_FOG_COORDS(6)
                float4 worldTangent : TEXCOORD7;   // unnormalised (0 without mesh tangents); w: bitangent sign
                float3 origin : TEXCOORD8;         // the object origin, world space
                half4 color : COLOR;
                UNITY_VERTEX_OUTPUT_STEREO
            };

            float2 Animate(float2 uv, float4 a)
            {
                float s, c;
                sincos(a.z * _Time.y, s, c);
                float2 d = uv - 0.5;
                return float2(c * d.x - s * d.y, s * d.x + c * d.y) + 0.5 + a.xy * _Time.y;
            }

            float2 UVSet(v2f i, float k)
            {
                return k < 0.5 ? i.uv01.xy : k < 1.5 ? i.uv01.zw : k < 2.5 ? i.uv23.xy : i.uv23.zw;
            }

            float Smooth01(float x) { return x * x * (3.0 - 2.0 * x); }

            // a merged mesh's piece toggles (as Castlemist/GW2): a hidden piece's vertices go to NaN
            float _OutfitHide1, _OutfitHide2, _OutfitHide3, _OutfitHide4, _OutfitHide5, _OutfitHide6, _OutfitHide7, _OutfitHide8;
            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                {
                    int k = (int)(v.uv6.x + 0.5);
                    float h = k == 1 ? _OutfitHide1 : k == 2 ? _OutfitHide2 : k == 3 ? _OutfitHide3 : k == 4 ? _OutfitHide4 :
                              k == 5 ? _OutfitHide5 : k == 6 ? _OutfitHide6 : k == 7 ? _OutfitHide7 : k == 8 ? _OutfitHide8 : 0;
                    if (h > 0.5) { o.pos = asfloat(0x7fc00000).xxxx; return o; }
                }
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                float2 uv0 = _ParticleRect > 0.5 ? v.uv0 * _MainTex_ST.xy + _MainTex_ST.zw : v.uv0;
                o.uv01 = float4(Animate(uv0, _UVAnim0), Animate(v.uv1, _UVAnim1));
                o.uv23 = float4(Animate(v.uv2, _UVAnim2), Animate(v.uv3, _UVAnim3));
                o.grabPos = ComputeGrabScreenPos(o.pos);
                COMPUTE_EYEDEPTH(o.grabPos.z);
                o.worldPos = mul(unity_ObjectToWorld, v.vertex).xyz;
                o.worldNormal = UnityObjectToWorldNormal(v.normal);
                // Not UnityObjectToWorldDir: it normalises, and a mesh without tangents gives 0 (NaN).
                o.worldTangent = float4(mul((float3x3)unity_ObjectToWorld, v.tangent.xyz), v.tangent.w * unity_WorldTransformParams.w);
                o.color = v.color;
                o.origin = _MeshParticle > 0.5 ? v.ptcCenter.xyz : unity_ObjectToWorld._m03_m13_m23;
                // The game's VS: the view-space reflection of the view direction about the normal.
                float3 viewPos = UnityObjectToViewPos(v.vertex);
                float3 nView = normalize(mul((float3x3)UNITY_MATRIX_IT_MV, v.normal));
                o.viewReflect = reflect(normalize(viewPos), nView).xy;
                UNITY_TRANSFER_FOG(o, o.pos);
                return o;
            }

            float3 Normal(float2 rg) { float2 n = rg * 2.0 - 1.0; return float3(n, sqrt(saturate(1.0 - dot(n, n)))); }

            // A tangent-space normal in Unity's convention, from a Unity normal map or a raw GW2 map.
            float3 TangentNormal(half4 t, float isUnityNormal)
            {
                if (isUnityNormal > 0.5) return UnpackNormal(t);
                float3 n = Normal(t.xy);
                return float3(n.x, -n.y, n.z);
            }

            // GW2's raw (x, y, z), which the screen offsets are made of.
            float3 Raw(float3 nUnity) { return float3(nUnity.x, -nUnity.y, nUnity.z); }

            // Tangent space -> world; the geometric normal where the mesh has no tangents.
            float3 ToWorld(v2f i, float3 wn, float3 t)
            {
                float3 wt = i.worldTangent.xyz;
                if (dot(wt, wt) < 1e-8 || abs(i.worldTangent.w) < 0.5) return wn;
                wt = normalize(wt);
                float3 wb = cross(wn, wt) * i.worldTangent.w;
                return normalize(t.x * wt + t.y * wb + t.z * wn);
            }

            // The grabbed scene at the pixel + off, with the game's foreground test (_DepthReject).
            half3 Grab(float2 suv, float2 off, float depth)
            {
                if (_DepthReject > 0.5 && CM_HAS_DEPTH)
                {
                    float sceneAtOffset = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv + off));
                    if (sceneAtOffset < depth) off = 0;   // the offset would pull in something in front
                }
                return UNITY_SAMPLE_SCREENSPACE_TEXTURE(_CastlemistGrab, saturate(suv + off)).rgb;
            }

            half3 Probe(float3 dir)
            {
                return DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, dir), unity_SpecCube0_HDR) * _ReflectionStrength;
            }

            // GW2's shRed/shGreen/shBlue . (N, 1): VRC Light Volumes when the scene has them (as
            // Castlemist/GW2 does), else the light probes. GW2's VS point lights come with the volumes.
            half3 Ambient(float3 worldPos, float3 n, float3 v)
            {
                half3 a = ShadeSH9(float4(n, 1));
                if (_LightVolumes > 0.5 && LightVolumesEnabled() > 0.5)
                {
                    float3 L0 = 0, L1r = 0, L1g = 0, L1b = 0, spec = 0;
                    LightVolumeSHSpecular(worldPos, L0, L1r, L1g, L1b, spec, 0, 0, 0, n, v,
                                          n * _LightVolumesBias, _PointLightVolumesShading);
                    a = LightVolumeEvaluate(n, L0, L1r, L1g, L1b);
                }
                return max(0, a);
            }

            #include "GW2CensusR3Distort.cginc"   // census r3 (batch 21): _R3DMode 300-399
            #include "GW2CensusR2Distort.cginc"   // census round r2 (batches 18-20): _FlowRamp.x 200-299

            // River water (_Glass 3; AMAT 3135427, ps 47 read 2026-11-18; Janthir Syntri's rivers 3193293 / 3415143). In GW2's gamma:
            //   n0 = normal(uv0 x scalea + t x moveuvs.xy x 0.04), n1 = addnormal(uv1 x scaleb + t x moveuvs.zw x 0.04) (raw RG),
            //   s = n0 + n1, n = 2 s (s.z / s.s) - z; d = smoothstep(saturate((scene depth - depth) / depdist))
            //   c = lerp(grab(uv + n.xy x dispow x 0.05), cube(reflect(-V, N)), refpow); w = watcol.rgb x d
            //   c = c < 0.5 ? 2 c w : 1 - 2 (1 - c)(1 - w)              (overlay)
            //   s = speccp.rgb x sun x pow(N.H, speccp.w); c = c + 2 s - 2 s c (screen)
            //   c x= shadpow + (1 - shadpow) shadow (no sun shadow here: 1); alpha = watcol.a x d, discard below AlphaRef
            float4 _RiverCol, _RiverParams, _RiverUV, _RiverMove;
            fixed4 CM_River(v2f i, float2 suv, float3 v, float3 wn)
            {
                float t = _Time.y;
                float3 n0 = Raw(TangentNormal(UNITY_SAMPLE_TEX2D(_DistortTex, i.uv01.xy * _RiverUV.x + t * _RiverMove.xy), _DistortIsNormal));
                float3 n1 = Raw(TangentNormal(UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, i.uv01.zw * _RiverUV.y + t * _RiverMove.zw),
                                              _DistortTex2IsNormal));
                float3 z = float3(0, 0, 1);
                float3 s = n0 + n1;
                float3 n = 2.0 * s * (s.z / max(dot(s, s), 1e-5)) - z;   // GW2 raw
                float3 N = ToWorld(i, wn, normalize(float3(n.x, -n.y, n.z)));
                half d = 1;
                if (CM_HAS_DEPTH)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
                    d = Smooth01(saturate((scene - i.grabPos.z) / max(_DepDist, 1e-4)));
                }
                half a = _RiverCol.a * d;
                clip(a - _Cutoff);
                half3 g = Grab(suv, n.xy * _RiverParams.x, i.grabPos.z);
                half3 r = Probe(reflect(-v, N));
                float3 L = _WorldSpaceLightPos0.xyz - i.worldPos * _WorldSpaceLightPos0.w;
                L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
                half3 sun = _LightColor0.rgb * _SunScale;
                if (!IsGammaSpace()) { g = LinearToGammaSpace(max(g, 0)); r = LinearToGammaSpace(max(r, 0)); sun = LinearToGammaSpace(max(sun, 0)); }
                half3 c = lerp(g, r, _RiverParams.y);
                half3 w = _RiverCol.rgb * d;
                c = c < 0.5 ? 2.0 * c * w : 1.0 - 2.0 * (1.0 - c) * (1.0 - w);
                half3 spc = IsGammaSpace() ? _GlassSpec.rgb : LinearToGammaSpace(max(_GlassSpec.rgb, 0));   // speccp: a Color, linearised by Unity
                half3 sp = spc * sun * pow(saturate(dot(N, normalize(v + L))), _GlassSpecPower);
                c = saturate(c + 2.0 * sp - 2.0 * sp * c);
                fixed4 o = fixed4(IsGammaSpace() ? c : GammaToLinearSpace(c), a);
                if (!CM_ApplyGW2Haze(o, i.worldPos)) { UNITY_APPLY_FOG(i.fogCoord, o); }
                return o;
            }

            fixed4 frag(v2f i, fixed facing : VFACE) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                if (_FlowRamp.x > 199.5 && _FlowRamp.x < 299.5) return CM_CensusR2Distort(i, facing);   // census round r2
                if (_Glass > 2.5)
                    return CM_River(i, i.grabPos.xy / i.grabPos.w, normalize(_WorldSpaceCameraPos - i.worldPos),
                                    normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0));
                float2 suv = i.grabPos.xy / i.grabPos.w;
                float3 v = normalize(_WorldSpaceCameraPos - i.worldPos);
                float3 wn = normalize(i.worldNormal) * (facing > 0 ? 1.0 : -1.0);
                bool water = _Glass > 1.5;
                bool glass = _Glass > 0.5 && !water;
                bool lit = _UseLit > 0.5 || glass;   // the one lit path (630598, 49659, 63923)

                // The distortion map: Unity tangent convention (nt) and GW2's raw (n).
                float3 nt = TangentNormal(UNITY_SAMPLE_TEX2D(_DistortTex, UVSet(i, _DistortUV)), _DistortIsNormal);
                float3 n = Raw(nt);
                float3 N = wn;
                half3 col;
                half flowA = 1;

                if (water)
                {
                    // 57026: two normals weighted by the mask (G: map at UV0, B: map2 at UV1), each
                    // its own tap; no view reflection; the second tap is subtracted.
                    half4 m = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, UVSet(i, _MaskUV));
                    float3 z = float3(0, 0, 1);
                    float3 nB = lerp(z, nt, m.g);
                    float3 nA = lerp(z, TangentNormal(UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, UVSet(i, _DistortUV2)),
                                                      _DistortTex2IsNormal), m.b);
                    half3 sa = Grab(suv, -(Raw(nA).xy * _Distort + _Distort), i.grabPos.z);
                    half3 sb = Grab(suv, Raw(nB).xy * _Distort + _Distort, i.grabPos.z);
                    float3 s = nA + nB;
                    N = ToWorld(i, wn, 2.0 * s * (s.z / dot(s, s)) - z);
                    col = lerp(sb, sa, pow(max(1.0 - saturate(dot(N, v)), 1e-5), 1.5)) * _Tint.rgb;
                }
                else if (_FlowRamp.x > 0.5 && _FlowRamp.x < 1.5)
                {
                    // 665594 (ps 16 / vs 0 read 2026-11-06): the distort map (RG offset, A alpha) is flow-warped by an amount
                    // from the age ramp at (vc.r, vc.g); the grab x 2 x the ramp at (vc.r, vc.b).
                    // 959396 (_FlowRamp.w 1; ps 16 / vs 0 read 2026-11-06): the offset map is its own (raw) texture, the ramp is the
                    // sRGB baseColor, the alpha mask(uv0).r
                    bool m2 = _FlowRamp.w > 0.5;
                    float2 u0 = UVSet(i, 0);
                    float2 g = float2(u0.x, 1 - u0.y);
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    float2 F = UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, float2(g.x * _FlowRamp.y, 1 - g.y * _FlowRamp.y)).rg * 2 - 1;
                    half2 R1 = UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _linear_clamp, vg.rg).rg;
                    half3 R2 = UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _linear_clamp, vg.rb).rgb;
                    if (m2 && !IsGammaSpace()) R1 = LinearToGammaSpace(half3(R1, 0)).xy;          // 959396: an sRGB ramp read as weights
                    float2 g2 = g + R1 * _FlowRamp.z * F;
                    half4 T = UNITY_SAMPLE_TEX2D(_DistortTex, float2(g2.x, 1 - g2.y));
                    if (!m2 && !IsGammaSpace()) T.rgb = LinearToGammaSpace(T.rgb);   // 665594: a data map on the baseColor role (imported sRGB): raw RG back
                    float2 off = (T.rg * 2 - 1) * _Distort * i.viewReflect;
                    if (!m2 && !IsGammaSpace()) R2 = GammaToLinearSpace(R2);          // 665594's raw ramp; 959396's sRGB ramp is already linear
                    col = Grab(suv, off, i.grabPos.z) * R2 * unity_ColorSpaceDouble.rgb;
                    flowA = m2 ? UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).r : T.a;
                }
                else if (abs(_FlowRamp.x - 6) < 0.5)
                {
                    // 1728689 (ps 12 / vs 0 read 2026-11-06): the scene offset by the normalmap extra (raw RG) at g (-0.5, 0.5) +
                    // frac(t (0.05, -0.05)) (literals, GW2 UV) x distamt; colour = grab vc.rgb^2; alpha baseColor.r x opacity x vc.a (x vc.a
                    // again in the alpha line) x the soft fade over a literal 4
                    float2 u0 = UVSet(i, 0);
                    float2 g = float2(u0.x, 1 - u0.y);
                    float2 q = g * float2(-0.5, 0.5) + frac(_Time.y * float2(0.05, -0.05));
                    float2 nq = UNITY_SAMPLE_TEX2D(_DistortTex, float2(q.x, 1 - q.y)).rg * 2 - 1;       // a data map (x-normalmap: sRGB off)
                    col = Grab(suv, nq * _Distort, i.grabPos.z) * i.color.rgb * i.color.rgb;
                    half m = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, u0).r;
                    if (!IsGammaSpace()) m = LinearToGammaSpace(m.xxx).x;                                // baseColor (sRGB import) read as a weight
                    flowA = m * _FlowRamp.y * i.color.a;                                                 // opacity
                }
                else if (abs(_FlowRamp.x - 7) < 0.5)
                {
                    // 2478051 (ps 12 / vs 0 read 2026-11-06): a 7x7 normal + alpha flipbook (_DistortTex), frame by the vertex red, blended
                    // along motion vectors (_DistortTex2); the scene offset by dstnrm Nt.a n.xy and tinted (dsttint, _Tint); a front / back
                    // colour (frontb / frnta: _SmkFront / _StepCol; backb / backa: _LitDiffuse / _GlassSpec) by the view angle to the emitter
                    // (_SmkRange), picked by a view-projected macro mask (baseColor: _MainTex, _SmkMacro) + backlit (_SmkLit);
                    // r = lerp(S dsttint, C, lerp(dstblnd, sat(1 - Nt.b), txdstrt)) + spccolr (cube(R).g / .a)^2, in gamma
                    float2 u0 = UVSet(i, 0);
                    float2 g = float2(u0.x, 1 - u0.y);                                                 // GW2 uv0 (v down)
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    float2 cr = max(float2(_LitDiffuse.w, _GlassSpec.w), 1);                            // uvmvspd.xy: columns, rows
                    float nf = cr.x * cr.y, lim = saturate(1 - 1 / nf), age = min(vg.r, 0.999);
                    float f0 = min(frac(age), lim), f1 = min(frac(age + 1 / nf), lim);
                    float fb = frac(f0 * nf);
                    float2 uA = g / cr + float2(floor(f0 * nf), floor(f0 * cr.y)) / cr;
                    float2 uB = g / cr + float2(floor(f1 * nf), floor(f1 * cr.y)) / cr;
                    float2 mA = UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, float2(uA.x, 1 - uA.y)).rg * 2 - 1;
                    float2 mB = UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, float2(uB.x, 1 - uB.y)).rg * 2 - 1;
                    uA -= mA * fb * _FlowRamp.y;                                                        // mvstr (uvmvspd.z)
                    uB += mB * (1 - fb) * _FlowRamp.y;
                    half4 Nt = lerp(UNITY_SAMPLE_TEX2D(_DistortTex, float2(uA.x, 1 - uA.y)), UNITY_SAMPLE_TEX2D(_DistortTex, float2(uB.x, 1 - uB.y)), fb);
                    float3 nn = Nt.rgb * 2 - 1;
                    float3 cw = i.origin;                                       // GW2's cntrpos + modlpos (UNPROVEN: the emitter)
                    float3 dv = mul((float3x3)UNITY_MATRIX_V, cw - i.worldPos);                        // Unity view space: z backward
                    float cz = -dv.z / max(length(dv), 1e-6);                                           // GW2 view z (forward)
                    half b1 = Smooth01(saturate((-cz - _SmkRange.z) / (_SmkRange.w - _SmkRange.z)));
                    half b2 = Smooth01(saturate((-cz - _SmkRange.x) / (_SmkRange.y - _SmkRange.x)));
                    float2 mu = nn.xy * _FlowRamp.z + dv.xy * _SmkMacro.xy + _SmkMacro.zw;              // normstr; macrouv x macrmul per Unity unit
                    half3 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(mu.x, 1 - mu.y)).rgb;
                    if (!IsGammaSpace()) M = LinearToGammaSpace(M);                                     // baseColor (sRGB import) read as weights
                    // Colors (_Tint, _LitDiffuse, _GlassSpec) reach the shader linearised: back to GW2's gamma values
                    half3 dsttint = IsGammaSpace() ? _Tint.rgb : LinearToGammaSpace(max(_Tint.rgb, 0));
                    half3 backb = IsGammaSpace() ? _LitDiffuse.rgb : LinearToGammaSpace(max(_LitDiffuse.rgb, 0));
                    half3 backa = IsGammaSpace() ? _GlassSpec.rgb : LinearToGammaSpace(max(_GlassSpec.rgb, 0));
                    half3 C = lerp(lerp(_SmkFront.rgb, _StepCol.rgb, M.r), lerp(backb, backa, M.g), b1) + b2 * Nt.b * M.b * _SmkLit.rgb;
                    half k = lerp(_CubeCol.w, saturate(1 - Nt.b), _StepCol.w);                          // dstblnd, txdstrt
                    half3 S = Grab(suv, _Distort * Nt.a * nn.xy, i.grabPos.z);                          // dstnrm
                    if (!IsGammaSpace()) S = LinearToGammaSpace(max(S, 0));
                    float3 Vg = float3(v.x, v.z, -v.y);                                                 // toward the camera, GW2 axes (52906's mapping)
                    float3 np = nn * _FlowRamp.w;                                                       // spcnrm
                    float3 R = Vg - 2 * dot(Vg, np) * np;                                               // GW2: the world V about the tangent-space n'
                    half4 ce = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, unity_SpecCube0, R);
                    half e = ce.g / max(ce.a, 1e-4);
                    half3 r = lerp(S * dsttint, C, k) + _CubeCol.rgb * e * e;                           // spccolr
                    col = IsGammaSpace() ? r : GammaToLinearSpace(max(r, 0));
                    flowA = Nt.a;
                }
                else if (_FlowRamp.x > 9.5 && _FlowRamp.x < 10.5)
                {
                    // 3331595 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): GW2's motion-vector flipbook (phase vc.r; grid /
                    // push _FlowRamp.yzw; vectors _DistortTex) of T = (normal rgb, alpha a); the macro map (_MaskTex) at n3.xy normstr +
                    // D.xy macrouv + macrouv.zw, D = the emitter's origin - the pixel in GW2 view space; c = lerp(lerp(2 radiation frontb,
                    // frnta, M.r), lerp(backb, backa, M.g), wb) + wl F.b M.b backlit; the scene at F.a n3.xy dstnrm x dsttint, mixed in
                    // by lerp(dstblnd, sat(1 - F.b), txdstrt); + spccolr (cube(reflect(V, n3 spcnrm)).g / .a)^2.
                    // Slots: see ports_census_B.md (_Tint / _LitDiffuse / _GlassSpec / _CubeCol / _StepCol / _UVAnim1..3 / _SunScale)
                    float2 u0 = UVSet(i, 0);
                    float2 g = float2(u0.x, 1 - u0.y);                                                 // GW2 UV (v down)
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    float2 grid = max(_FlowRamp.yz, 1e-4);
                    float nf = max(grid.x * grid.y, 1);
                    float pc = min(vg.r, 0.999), cap = saturate(1 - 1 / nf);
                    float fa = min(cap, frac(pc)), fb = min(cap, frac(pc + 1 / nf));
                    half w = frac(fa * nf);
                    float2 tA = (g + float2(floor(fa * nf), floor(fa * grid.y))) / grid;
                    float2 tB = (g + float2(floor(fb * nf), floor(fb * grid.y))) / grid;
                    float2 mA = UNITY_SAMPLE_TEX2D(_DistortTex, float2(tA.x, 1 - tA.y)).rg * 2 - 1;      // motionvector (Data: raw)
                    float2 mB = UNITY_SAMPLE_TEX2D(_DistortTex, float2(tB.x, 1 - tB.y)).rg * 2 - 1;
                    float2 uA = tA - mA * w * _FlowRamp.w, uB = tB + mB * (1 - w) * _FlowRamp.w;
                    half4 A = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(uA.x, 1 - uA.y));
                    half4 B = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(uB.x, 1 - uB.y));
                    if (!IsGammaSpace()) { A.rgb = LinearToGammaSpace(max(A.rgb, 0)); B.rgb = LinearToGammaSpace(max(B.rgb, 0)); }   // data on the baseColor role
                    half4 F = lerp(A, B, w);
                    flowA = F.a;                                                                       // x vc.a (the alpha line) x the soft fade
                    float3 n3 = F.rgb * 2 - 1;
                    // the emitter's origin (GW2: cntrpos + modlpos, 0 in the export) - the pixel, in GW2 view space (z forward)
                    float3 Du = mul((float3x3)UNITY_MATRIX_V, i.origin - i.worldPos);
                    float3 D = float3(Du.x, Du.y, -Du.z);
                    float nd = -D.z / max(length(D), 1e-5);                                            // -d
                    float4 br = _UVAnim2;                                                              // bckrnge
                    float rz = br.w - br.z, rx = br.y - br.x;
                    half wb = Smooth01(saturate((nd - br.z) / (abs(rz) < 1e-5 ? 1e-5 : rz)));
                    half wl = Smooth01(saturate((nd - br.x) / (abs(rx) < 1e-5 ? 1e-5 : rx))) * F.b;
                    half3 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, float2(0, 1) + float2(1, -1) * (n3.xy * _Tint.a + D.xy * _UVAnim3.xy + _UVAnim3.zw)).rgb;
                    half3 R = UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _DistortTex, u0).rgb;               // radiation (Data: raw)
                    half3 frontb = IsGammaSpace() ? _Tint.rgb : LinearToGammaSpace(max(_Tint.rgb, 0));         // Colors: Unity's sRGB conversion undone
                    half3 frnta = IsGammaSpace() ? _LitDiffuse.rgb : LinearToGammaSpace(max(_LitDiffuse.rgb, 0));
                    half3 spccolr = IsGammaSpace() ? _GlassSpec.rgb : LinearToGammaSpace(max(_GlassSpec.rgb, 0));
                    half3 dsttint = half3(_CubeCol.w, _StepCol.w, _UVAnim1.w);
                    half3 c = lerp(lerp(2 * R * frontb, frnta, M.r), lerp(_CubeCol.rgb, _StepCol.rgb, M.g), wb) + wl * M.b * _UVAnim1.rgb;
                    half3 S = Grab(suv, F.a * n3.xy * _Distort, i.grabPos.z);                          // dstnrm; GW2's raw screen offset
                    if (!IsGammaSpace()) S = LinearToGammaSpace(max(S, 0));
                    c = lerp(S * dsttint, c, lerp(_GlassSpec.a, saturate(1 - F.b), _LitDiffuse.a));     // dstblnd, txdstrt
                    float3 Vg = float3(v.x, v.z, -v.y);                                                // towards the eye, in GW2's axes (as _GrabTint 1's cube)
                    float3 ns = n3 * _SunScale;                                                        // spcnrm
                    half2 e2 = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, unity_SpecCube0, Vg - 2 * dot(Vg, ns) * ns).ga;
                    half sp = e2.x / max(e2.y, 1e-4);
                    c += spccolr * sp * sp;
                    col = IsGammaSpace() ? c : GammaToLinearSpace(max(c, 0));
                }
                else if (_FlowRamp.x > 10.5 && _FlowRamp.x < 11.5)
                {
                    // 2478083 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): the scene offset by the baseColor normal x mask.rg x
                    // the soft fade x |vc.a|^dispow distort x the screen-edge fade x a depth fade (distred); colour lerp(1, vc.rgb, W.r x)
                    // grab + W edgetin y, W = mask^2 vc.a soft, x / y = smooth steps of normalize(eyevect).normalize(n) over falloff.zw /
                    // .xy; alpha mask.r x the soft fade (no vc.a)
                    float2 u0 = UVSet(i, 0);
                    half sf = 1;
                    if (_SoftFade > 0.5 && CM_HAS_DEPTH)
                    {
                        float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
                        sf = Smooth01(saturate((scene - i.grabPos.z) / max(_DepDist, 1e-4)));
                    }
                    half3 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).rgb;           // mask (Data)
                    flowA = M.r;                                                                   // x the soft fade below; no vc.a (the alpha line)
                    half3 T = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rgb;                             // baseColor: a normal, imported sRGB
                    if (!IsGammaSpace()) T = LinearToGammaSpace(max(T, 0));
                    float3 nb = T * 2 - 1;
                    float k = pow(abs(i.color.a), _FlowRamp.y) * _Distort;                         // dispow, distort
                    float2 e = max(1 - abs(suv * 2 - 1), 0);
                    float fd = saturate(1 - i.grabPos.z * _FlowRamp.z);                            // distred (per Unity unit)
                    half3 S = Grab(suv, k * sf * M.rg * e * nb.xy * fd, i.grabPos.z);
                    if (!IsGammaSpace()) S = LinearToGammaSpace(max(S, 0));
                    float q = dot(normalize(_UVAnim1.xyz), nb / max(length(nb), 1e-5));            // eyevect
                    float4 fo = _CubeCol;                                                          // falloff
                    float dz = fo.w - fo.z, dx = fo.y - fo.x;
                    half x = Smooth01(saturate((q - fo.z) / (abs(dz) < 1e-5 ? 1e-5 : dz)));
                    half y = Smooth01(saturate((q - fo.x) / (abs(dx) < 1e-5 ? 1e-5 : dx)));
                    half3 W = M * M * i.color.a * sf;
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    half3 rgb = lerp(1, vg, W.r * x) * S + W * _StepCol.rgb * y;                     // edgetin (gamma)
                    col = IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0));
                }
                else if (_FlowRamp.x > 17.5 && _FlowRamp.x < 18.5)
                {
                    // 3331294 (opaque cutout, prepass; ps 28 / vs 0 read 2026-11-06): GW2's motion-vector flipbook (phase min(vc.r, 0.999) x
                    // loops, no caps; grid / push _FlowRamp.yzw; vectors _DistortTex = maps.normal, a NormalMap import) of the sRGB baseColor
                    // (_MainTex); c = F.rgb tint (G LightBuffer.y + emissiv) (_Tint; _CubeCol.xy = loops, emissiv; _LightBufferScale);
                    // alpha F.a (x vc.a in the alpha line), cut at _Cutoff 0.5
                    float2 u0 = UVSet(i, 0);
                    float2 g = float2(u0.x, 1 - u0.y);                                                  // GW2 UV (v down)
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    float2 grid = max(abs(_FlowRamp.yz), 1e-4);
                    float nf = grid.x * grid.y;
                    float p = min(vg.r, 0.999) * _CubeCol.x;                                            // loops
                    float fa = frac(p), fb = frac(p + 1 / nf);
                    half w = frac(fa * nf);
                    float2 tA = (g + float2(floor(fa * nf), floor(fa * grid.y))) / grid;
                    float2 tB = (g + float2(floor(fb * nf), floor(fb * grid.y))) / grid;
                    float2 mA = UnpackNormalmapRGorAG(UNITY_SAMPLE_TEX2D(_DistortTex, float2(tA.x, 1 - tA.y))).xy * float2(1, -1);   // green flipped back
                    float2 mB = UnpackNormalmapRGorAG(UNITY_SAMPLE_TEX2D(_DistortTex, float2(tB.x, 1 - tB.y))).xy * float2(1, -1);
                    float2 uA = tA - mA * w * _FlowRamp.w, uB = tB + mB * (1 - w) * _FlowRamp.w;
                    half4 A = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(uA.x, 1 - uA.y));
                    half4 B = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, float2(uB.x, 1 - uB.y));
                    half4 F = lerp(A, B, w);
                    half3 Fg = IsGammaSpace() ? F.rgb : LinearToGammaSpace(max(F.rgb, 0));            // baseColor (sRGB) back to GW2's numbers
                    half3 tint = IsGammaSpace() ? _Tint.rgb : LinearToGammaSpace(max(_Tint.rgb, 0));   // Colors: Unity's sRGB conversion undone
                    half3 G = UNITY_SAMPLE_SCREENSPACE_TEXTURE(_CastlemistGrab, suv).rgb;              // t14 at the pixel (no offset)
                    if (!IsGammaSpace()) G = LinearToGammaSpace(max(G, 0));
                    half3 c = Fg * tint * (G * _LightBufferScale + _CubeCol.y);                         // emissiv
                    col = IsGammaSpace() ? c : GammaToLinearSpace(max(c, 0));
                    flowA = F.a;
                }
                else if (_FlowRamp.x > 21.5 && _FlowRamp.x < 22.5)
                {
                    // 740032 (SrcAlpha / InvSrcAlpha; ps 31 / vs 3 read 2026-11-06): off = (distort(uv0).rg x 2 - 1) distort x (-viewDir.xy) x
                    // sat(1 - GW2's NDC z) disdis (~ near / depth: _FlowRamp.z = GW2's near plane, UNPROVEN); colour 2 grab vc.rgb; alpha
                    // mask(uv0).r (x vc.a in the alpha line) x the soft fade over depdist. No foreground test; GW2 does not fog it
                    float2 u0 = UVSet(i, 0);
                    float2 d = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;                                   // GW2's raw RG (Data)
                    float3 vp = mul(UNITY_MATRIX_V, float4(i.worldPos, 1)).xyz;
                    float2 vd = -vp.xy / max(length(vp), 1e-5);                                                  // GW2's o2.xy: toward the camera, view space
                    float zf = saturate(_FlowRamp.z / max(i.grabPos.z, 1e-4));                                   // 1 - z / w ~ near / depth
                    col = Grab(suv, d * _Distort * vd * zf * _FlowRamp.y, i.grabPos.z) * i.color.rgb * unity_ColorSpaceDouble.rgb;   // disdis
                    flowA = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).r;                             // mask.r (Data)
                }
                else if (_FlowRamp.x > 25.5 && _FlowRamp.x < 26.5)
                {
                    // 2247968 (SrcAlpha / InvSrcAlpha; ps 12 / vs 0 read 2026-11-06): the scene offset by (distort.rg x 2 - 1) x mask.rg x
                    // |vc.a|^dispow distort x the soft fade x the screen-edge fade; colour 2 grab lerp(0.5, vc.rgb, mask.r vc.a); alpha
                    // smooth01(sat(4 mask.r)) x smooth01(sat(vc.a / fdpwr)) (x the soft fade below; no further vc.a)
                    float2 u0 = UVSet(i, 0);
                    half sf = 1;
                    if (_SoftFade > 0.5 && CM_HAS_DEPTH)
                    {
                        float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
                        sf = Smooth01(saturate((scene - i.grabPos.z) / max(_DepDist, 1e-4)));
                    }
                    half2 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).rg;                   // mask (Data)
                    float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1;                             // distort: GW2's raw RG (Data)
                    float va = abs(i.color.a);
                    float k = (va > 0 ? pow(va, _FlowRamp.y) : 0) * _Distort;                              // dispow, distort
                    float2 e = max(1 - abs(suv * 2 - 1), 0);
                    half3 S = Grab(suv, D * M * k * sf * e, i.grabPos.z);
                    if (!IsGammaSpace()) S = LinearToGammaSpace(max(S, 0));
                    half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                    half3 rgb = 2 * S * lerp(0.5, vg, M.r * i.color.a);
                    col = IsGammaSpace() ? rgb : GammaToLinearSpace(max(rgb, 0));
                    flowA = Smooth01(saturate(4 * M.r)) * Smooth01(saturate(i.color.a / max(_FlowRamp.z, 1e-4)));   // fdpwr
                }
                else if (_FlowRamp.x > 4.5 && _FlowRamp.x < 5.5)
                {
                    // 770842 (ps 39 / vs 3 read 2026-11-06): the distort map (uv1) offsets both the grab (x distort x the view
                    // reflection) and the diffuse (x mask.R x modptrb); colour = 4 grab diffuse vc.rgb; alpha mask.G mask.B vc.a
                    float2 u0 = UVSet(i, 0);
                    float2 u1 = u0 + i.uv01.zw;                                                       // uv0 + uv1's scroll (UNPROVEN, see the spec)
                    half3 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).rgb;              // linear
                    float2 D = UNITY_SAMPLE_TEX2D(_DistortTex, u1).rg * 2 - 1;                        // GW2's raw RG (linear, not a normal map)
                    float2 gd = D * M.r * _FlowRamp.y;                                                // modptrb.x, in GW2 UV (v down)
                    half3 T = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, u0 + float2(gd.x, -gd.y)).rgb;
                    float2 off = D * _Distort * i.viewReflect;                                         // GW2's raw xy, as every Distort offset
                    col = Grab(suv, off, i.grabPos.z) * T * i.color.rgb * unity_ColorSpaceDouble.rgb * unity_ColorSpaceDouble.rgb;   // x 4 in gamma
                    flowA = M.g * M.b;
                }
                else if (_FlowRamp.x > 1.5 && _FlowRamp.x < 4.5)
                {
                    // particle refractions read 2026-11-06 (ports_particles4.md): 2 797646, 3 797215 / 1946875, 4 54247 / 50670
                    float2 u0 = UVSet(i, 0);
                    if (_FlowRamp.x > 2.5 && _FlowRamp.x < 3.5)
                    {
                        // 797215 / 1946875 (ps 39 / vs 3 read 2026-11-06): a chromatic refraction, each channel its own scene tap at
                        // n vR + (cu, cv), n = (distort(uv0).rg x 2 - 1) distort; 1946875 (_FlowRamp.y) scales n and the six constants
                        // by vc.a; alpha mask.r x vc.a x the soft fade x a camera-distance fade over 10000 GW2 units (_FlowRamp.z, Unity units)
                        half k = _FlowRamp.y > 0.5 ? i.color.a : 1;
                        float2 n = (UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1) * _Distort * k * i.viewReflect;
                        col = half3(Grab(suv, n + k * _CubeCol.xy, i.grabPos.z).r,     // ru, rv
                                    Grab(suv, n + k * _CubeCol.zw, i.grabPos.z).g,     // gu, gv
                                    Grab(suv, n + k * _StepCol.xy, i.grabPos.z).b);    // bu, bv
                        if (_FlowRamp.w > 1.5)
                        {
                            // 2491270 (_FlowRamp.w 2; census batch 02, ps read 2026-11-07): x 2 modxcol (_Tint, gamma) in place of the vertex
                            // colour; alpha stepcol.x x smooth01 step of mask(uv1).g (stepmin _FlowRamp.z, stepcol.w _StepCol.w); no camera fade
                            col *= unity_ColorSpaceDouble.rgb * (IsGammaSpace() ? _Tint.rgb : GammaToLinearSpace(max(_Tint.rgb, 0)));
                            half m3 = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, i.uv01.zw).g;
                            float s3 = _FlowRamp.z;
                            flowA = _StepCol.z * Smooth01(saturate((s3 * m3 + s3 * _StepCol.w - s3) / max(1 - s3, 1e-4)));
                        }
                        else
                        {
                            col *= i.color.rgb * unity_ColorSpaceDouble.rgb;
                            half fd = max(1 - Smooth01(saturate(distance(_WorldSpaceCameraPos, i.worldPos) / max(_FlowRamp.z, 1e-4))), 0);
                            // 2082689 / 2082837 (_FlowRamp.w 1; census batch 02): the mask at TEXCOORD0.zw (UNPROVEN what GW2 packs there)
                            flowA = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, _FlowRamp.w > 0.5 ? i.uv01.zw : u0).r * fd;
                        }
                    }
                    else if (_FlowRamp.x < 2.5)
                    {
                        // 797646 (ps 12 / vs 0 read 2026-11-06): off = (distort(uv0).rg x 2 - 1) x mask.rg x distort |vc.r|^dispow x the
                        // screen-edge fade max(1 - |2 s - 1|, 0); colour = 2 grab lerp(colorl, colorh, smooth01((vc.g - colmin) / (colmax - colmin)));
                        // alpha mask.r x vc.a x the soft fade. No view reflection, no foreground test
                        half3 vg = IsGammaSpace() ? i.color.rgb : LinearToGammaSpace(i.color.rgb);
                        half2 M = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, u0).rg;
                        float2 d = (UNITY_SAMPLE_TEX2D(_DistortTex, u0).rg * 2 - 1) * M;
                        float k = _Distort * pow(abs(vg.r), _FlowRamp.w);                                 // dispow
                        float2 e = max(1 - abs(suv * 2 - 1), 0);
                        half w = Smooth01(saturate((vg.g - _FlowRamp.y) / max(_FlowRamp.z - _FlowRamp.y, 1e-4)));   // colmin, colmax
                        half3 C = lerp(_CubeCol.rgb, _StepCol.rgb, w);                                    // colorl, colorh (gamma Vectors)
                        if (!IsGammaSpace()) C = GammaToLinearSpace(max(C, 0));
                        col = Grab(suv, d * k * e, i.grabPos.z) * C * unity_ColorSpaceDouble.rgb;
                        flowA = M.r;
                    }
                    else
                    {
                        // 54247 (ps 12 / vs 0 read 2026-11-06): the scene blurred along a cross: eight taps at +-d, +-d/2, +-p, +-p/2,
                        // d = (baseColor(uv0).rg x 2 - 1) distort vc.a, p = (d.y, -d.x); alpha baseColor.a (no vertex alpha, no depth fade)
                        half4 T = UNITY_SAMPLE_TEX2D(_DistortTex, u0);
                        if (!IsGammaSpace()) T.rgb = LinearToGammaSpace(T.rgb);   // a data map on the baseColor role (imported sRGB): raw RG back
                        float2 d = (T.rg * 2 - 1) * _Distort * i.color.a;
                        float2 p = float2(d.y, -d.x);
                        float z = i.grabPos.z;
                        col = (Grab(suv, d, z) + Grab(suv, -d, z) + Grab(suv, 0.5 * d, z) + Grab(suv, -0.5 * d, z)
                             + Grab(suv, p, z) + Grab(suv, -p, z) + Grab(suv, 0.5 * p, z) + Grab(suv, -0.5 * p, z)) * 0.125;
                        flowA = T.a;
                    }
                }
                else
                {
                    float2 off;
                    if (_UseMap2 > 0.5 && _Map2Mode > 0.5)
                    {
                        // 57424: a + b - a b, normalised.
                        float3 b = Raw(TangentNormal(UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, UVSet(i, _DistortUV2)),
                                                    _DistortTex2IsNormal));
                        float3 s = n + b - n * b;
                        off = s.xy / max(length(s), 1e-6);
                    }
                    else if (_UseMap2 > 0.5)
                    {
                        // 47396: the two normals blended, normalised by z, x 2.
                        float3 n2 = Normal(UNITY_SAMPLE_TEX2D_SAMPLER(_DistortTex2, _DistortTex, UVSet(i, _DistortUV2)).xy);
                        float3 s = n + n2;
                        off = s.xy * (s.z / dot(s, s)) * 2.0;
                    }
                    else off = n.xy;
                    off = off * _Distort + (_DistortBias > 0.5 ? _Distort : 0);
                    if (_ViewReflect > 0.5) off *= i.viewReflect;
                    if (_RampOffset > 0.5)
                    {
                        float ndv = dot(normalize(i.worldNormal), v);
                        off *= 1.0 - UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _linear_clamp, ndv.xx).r;
                    }
                    // 339341: mask.R scales the offset (the mask is not an alpha there).
                    if (_MaskOffset > 0.5) off *= UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, UVSet(i, _MaskUV)).r;
                    // 630598: the offset fades out with view depth (the game's 1 - z x 0.000326).
                    if (_UseLit > 0.5) off *= saturate(1.0 - i.grabPos.z / max(_LitFadeDist, 1e-4));
                    col = Grab(suv, off, i.grabPos.z) * _Tint.rgb;
                    // 709206: x vertex colour x 2 (gamma 2x; unity_ColorSpaceDouble keeps it right in linear).
                    if (_UseVertexColor > 0.5) col *= i.color.rgb * unity_ColorSpaceDouble.rgb;
                    // 752360: x the diffuse x 2.
                    if (_TintTex > 0.5) col *= UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, UVSet(i, _MainUV)).rgb * unity_ColorSpaceDouble.rgb;
                    if (lit) N = ToWorld(i, wn, nt);
                }

                if (_R3DMode > 299.5) CensusR3DistortColour(i, suv, v, wn, nt, col);   // census r3
                if (_GrabTint > 0.5)
                {
                    half3 G = UNITY_SAMPLE_SCREENSPACE_TEXTURE(_CastlemistGrab, suv).rgb;
                    if (!IsGammaSpace()) G = LinearToGammaSpace(G);
                    half3 c;
                    if (_GrabTint < 1.5)
                    {
                        float3 r = reflect(-v, wn);
                        half4 e = UNITY_SAMPLE_TEXCUBE_SAMPLER(_EnvCube, unity_SpecCube0, float3(r.x, r.z, -r.y));
                        half3 ec = e.rgb / max(e.a, 1e-4);
                        c = G * _LightBufferScale * ec * ec * _CubeCol.rgb;
                    }
                    else if (_GrabTint > 2.5)
                    {
                        // 54632 (see the header)
                        float3 ntu = TangentNormal(UNITY_SAMPLE_TEX2D(_DistortTex, UVSet(i, _DistortUV)), _DistortIsNormal);
                        float3 N3 = ToWorld(i, wn, ntu);
                        half4 T = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, UVSet(i, _MainUV));
                        float2 su = UVSet(i, _MaskUV);
                        half4 Ss = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, su + float2(ntu.x, -ntu.y) * 0.01833);
                        half Sa = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, su).a;
                        half3 env = Probe(reflect(-v, N3));
                        if (!IsGammaSpace()) { T.rgb = LinearToGammaSpace(T.rgb); Ss.rgb = LinearToGammaSpace(Ss.rgb); env = LinearToGammaSpace(max(env, 0)); }
                        half3 D = lerp(Ss.rgb, T.rgb, Sa);
                        half f1 = 1.0 - saturate(dot(v, N3));
                        half w = (0.75 + 0.25 * f1 * f1) * saturate(2.0 * (T.a - 0.5)) * _CubeCol.w;
                        c = lerp(G * _LightBufferScale * D, env * _CubeCol.rgb, w);
                    }
                    else
                    {
                        half4 T = UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, UVSet(i, _MainUV));
                        if (!IsGammaSpace()) T.rgb = LinearToGammaSpace(T.rgb);
                        c = T.rgb * (G * _LightBufferScale + saturate(2.0 * (T.a - 0.5)));
                    }
                    col = IsGammaSpace() ? c : GammaToLinearSpace(max(c, 0));
                }

                half a = 1;
                if (_AlphaSource > 0.5)
                {
                    half4 m = UNITY_SAMPLE_TEX2D_SAMPLER(_MaskTex, _DistortTex, UVSet(i, _MaskUV));
                    float ch = _MaskChannel;
                    a = dot(m, half4(ch < 0.5, abs(ch - 1) < 0.5, abs(ch - 2) < 0.5, ch > 2.5));
                    if (_AlphaSource > 1.5 && _StepVertexAlpha > 0.5)
                    {
                        // 752360: the vertex alpha inside the step, x vertex red (GW2's gamma value).
                        half vr = IsGammaSpace() ? i.color.r : LinearToGammaSpace(i.color.rgb).r;
                        a = Smooth01(saturate(_StepMin * (a + i.color.a - 1.0) / max(1.0 - _StepMin, 1e-4))) * vr;
                    }
                    else if (_AlphaSource > 1.5)
                        a = Smooth01(saturate(_StepMin * (a + _StepCol.w - 1.0) / max(1.0 - _StepMin, 1e-4))) * _StepCol.x;
                }
                if (_UseVertexColor > 0.5 && _StepVertexAlpha < 0.5) a *= i.color.a;
                // 665594: T.a x vc.a (x the soft fade below); modes 4 (54247 / 50670), 11 (2478083) and 26 (2247968) take no vertex alpha
                if (_FlowRamp.x > 0.5) a = flowA * ((_FlowRamp.x > 3.5 && _FlowRamp.x < 4.5) || (_FlowRamp.x > 10.5 && _FlowRamp.x < 11.5)
                                                    || (_FlowRamp.x > 25.5 && _FlowRamp.x < 26.5) ? 1 : i.color.a);
                if (_UseRamp > 0.5)
                {
                    float ndv = saturate(abs(dot(normalize(i.worldNormal), v)));
                    a *= UNITY_SAMPLE_TEX2D_SAMPLER(_RampTex, _linear_clamp, ndv.xx).r;
                }
                if (_SoftFade > 0.5 && CM_HAS_DEPTH)
                {
                    float scene = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv));
                    a *= Smooth01(saturate((scene - i.grabPos.z) / max(_DepDist, 1e-4)));
                }

                if (lit || water)
                {
                    // The sun: shSunData (towards it) / shSunColor; unshadowed (GW2: VSM x shSunData.w).
                    float3 L = _WorldSpaceLightPos0.xyz - i.worldPos * _WorldSpaceLightPos0.w;
                    L = dot(L, L) > 1e-8 ? normalize(L) : float3(0, 1, 0);
                    half3 sun = _LightColor0.rgb * _SunScale;
                    float fres = 1.0 - saturate(dot(N, v));
                    float f15 = pow(max(fres, 1e-5), 1.5);
                    float3 h = normalize(v + L);
                    half3 spec = _GlassSpec.rgb * (_GlassSpecDouble > 0.5 ? unity_ColorSpaceDouble.rgb : 1.0);
                    half r = 0.25;   // water: 0.25 x fres^1.5 reflection, no reflection mask on the highlight
                    half sr = 1;
                    if (lit)
                    {
                        // 630598 (ps 11) and 49659 / 63923 (ps 31). The game works in tangent space; the
                        // dot products are the same in world.
                        half4 dif = _UseMainTex > 0.5 ? UNITY_SAMPLE_TEX2D_SAMPLER(_MainTex, _DistortTex, UVSet(i, _MainUV)) : _LitDiffuse;
                        half cover = saturate(2.0 * dif.a);
                        half gloss = saturate(2.0 * dif.a - 1.0);
                        // 630598: the diffuse (its slot fileId 0 on every model seen: a runtime composite,
                        // _LitDiffuse stands in) multiplies the grab; glass: the grab alone.
                        if (_UseLit > 0.5) { a = cover; col = dif.rgb * col * unity_ColorSpaceDouble.rgb; }
                        float f2 = fres * fres;
                        float dim = 1.0 - 0.3 * f2 * f2 * f2;                        // 1 - 0.3 x fres^6
                        float trans = saturate(0.25 * (1.0 + dot(N, -L)) * (1.0 + dot(v, -L)));
                        col = lerp(col * dim, saturate(col * sun * 1.5), trans);
                        if (_UseLit > 0.5) r = gloss;
                        else if (_UseMainTex > 0.5)
                        {
                            // 49659 / 63923: the decal (UV1) lit by SH + sun covers the refraction by
                            // saturate(2a); above a half it adds reflection back.
                            half3 light = Ambient(i.worldPos, N, v) + sun * saturate(dot(N, L));
                            col = lerp(col, dif.rgb * light + CensusR3GlassDecalAdd(i, N, v, L, sun), cover);   // census r3: + glow / rim
                            r = min(1.0, 1.0 - cover + gloss);
                        }
                        else r = 1;   // glass without a decal: clear
                        sr = r;
                    }
                    col = lerp(col, Probe(reflect(-v, N)), r * f15);
                    col += pow(saturate(dot(N, h)), _GlassSpecPower) * sun * spec * sr;
                }
                if (_R3DMode > 299.5) CensusR3DistortPost(i, suv, v, wn, nt, col, a);   // census r3
                if (_AlphaSource > 0.5 || _UseLit > 0.5 || _FlowRamp.x > 0.5) clip(a - _Cutoff);
                fixed4 c = fixed4(col, a);
                // 2026-10-25: drawn after the GW2 Haze volume, which does not fog it: it fogs itself
                // at its own distance (the grab behind it was taken with the haze already in it)
                if (!CM_ApplyGW2Haze(c, i.worldPos))
                {
                    // braces: under FOG_LINEAR the macro is several statements
                    if (_AdditiveFog > 0.5) { UNITY_APPLY_FOG_COLOR(i.fogCoord, c, fixed4(0, 0, 0, 0)); }
                    else { UNITY_APPLY_FOG(i.fogCoord, c); }
                }
                return c;
            }
            ENDCG
        }
    }
    FallBack Off
    CustomEditor "Castlemist.GW2DistortGUI"
}
