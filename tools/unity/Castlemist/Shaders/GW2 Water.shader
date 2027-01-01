// Castlemist/GW2 Water (2026-10-25; 2026-11-04 refraction and depth): the map's water plane. Not the
// game's shader (AMAT 187551, gw2-world-materials.md §6) but a reconstruction of what it reads: the
// scene colour behind the water (ssScreen0, here a GrabPass), scene depth (ssDepth0, the camera depth
// texture), the bump (ssBump0), the pattern (ssPattern0) and a reflection (ssReflect0 / ssEnvMap0,
// here the reflection probe), with the env water preset's values:
//   bump     two samples of _BumpTex at uv_k = (mapXY + 32 speed_k t (cos, sin)(angle_k)) x tile_k /
//            _TileUnit (mapXY = world xz / _UnityScale, angles degrees; the game's own numbers,
//            gw2-proofs-maps.md §1), xy x 2 - 1;
//            nb = (n0 + n1) x _BumpAmount, N = normalize(nb.x, 1, nb.y)
//   depth    t = the view ray's length through the water (scene eye depth - the water's, along the
//            ray), from the scene depth at the refracted pixel; T = exp(-t / _DepthAtten), the
//            seabed's transmittance (_DepthAtten = depthAttenuation x GW2Water.DepthScale metres).
//            Without the depth texture (no shadowed light; GW2Performance sets _UdonGW2NoDepth, and a depth that
//            can't be this view's is caught per pixel, 2026-11-14) T = 1 - the bake's depth mix (_MainTex.a
//            = 0.45 + 0.55 mix, terrain_bake.cpp; mix = (terrain depth below the plane) /
//            depthAttenuation, saturated)
//   refract  the grab at the screen uv + nb x _Distort (distortAmount x GW2Water.DistortScale);
//            the offset is dropped where the scene there is in front of the water
//   body     water = lerp(_Deep, _Shallow, T) x (ambient SH + sun x L.y);
//            body = lerp(water, refracted x lerp(1, _Shallow, 1 - T), T)
//   pattern  _PatternTex.a at the same UV from patternTile, patternSpeed and patternAngle, offset by nb; m = saturate((a - patternEdge) / (1 - patternEdge));
//            body = lerp(body, _PatternColor.rgb x light, m x _PatternColor.a)
//   surface  F = 0.02 + 0.98 (1 - N.V)^_Fresnel; c = lerp(body, probe(reflect(-V, N)), F x _Reflection)
//            (probe: _ReflCube when _UseReflCube, 2026-11-18, so a scene without baked reflections can
//            give its water the sky without changing every other material's reflection)
//            + sun x _SpecStrength x (N.H)^_SpecPower
//   edge     c = lerp(the unrefracted scene, c, saturate(t0 / _EdgeFade)): no hard line where the
//            water meets the ground (t0 the thickness at the pixel itself)
//   shore    (2026-11-20, _UseShore, default off; GW2Water sets it from the preset's foam fields) a wash
//            where the water is shallow, after the edge so it reaches the waterline: d = the water's
//            vertical depth (t0 |V.y| with scene depth, else the bake's mix x _ShoreBand.w), w = 1 - d /
//            band (_ShoreBand.x; without scene depth at most 0.9 _ShoreBand.w, where the bake
//            saturates); c = lerp(c, _ShoreColor0.rgb x light, w x _ShoreColor0.a) (churned, sandy
//            water) then lines that travel toward the shore, crest = (1 - frac(d / _ShoreBand.y + t x
//            _ShoreBand.z))^3 broken by _ShoreTex.a (the pattern's UV), c = lerp(c, _ShoreColor1.rgb x
//            light, saturate(crest x churn x 2) x w x _ShoreColor1.a). UNPROVEN, castlemist's look: the
//            game's ShoreColor / ShoreChurnLow / ShoreChurnHigh uniforms and ssChurnLow0 / ssChurnHigh0
//            (textures[3] / [4]) were not read from AMAT 187551; foamColor0 / 1 as the low / high churn
//            colours and foamDepthAttenuation as the band are a reading of the names. A flat plane cannot
//            draw above the waterline: the wash stops where the plane meets the ground.
//   haze     the GW2 Haze volume's formula (GW2HazeFog.cginc) at the water's pixel, on the share of
//            c that is not the seabed seen through (the grab is already hazed to the seabed's distance;
//            the shore wash counts as water, not seabed)
//   flow     (Issue 7, 2026-11-20; off by default, so every existing material is unchanged) _FlowUV = 1 takes
//            mapXY for the bump and the pattern from the mesh's uv1 = (distance along the flow, offset across)
//            in map units instead of world xz, mirrored along (-u) so ScrollUV's +speed carries the bump
//            downstream: GW2Rivers' river ribbons. Mapping UNPROVEN (castlemist's look, not the river AMAT).
// Output opaque (the grab is the background); no depth write, so the haze volume and the transparents
// behind still see the seabed.
Shader "Castlemist/GW2 Water"
{
    Properties
    {
        _MainTex ("Water bake (rgb colour, a depth; the fallback without scene depth)", 2D) = "white" {}
        _MapRect ("Bake rect (map x0, y0, width, height; 0: the mesh UV)", Vector) = (0, 0, 0, 0)
        _Shallow ("surfaceShallowColor", Color) = (0.38, 0.64, 0.73, 1)
        _Deep ("surfaceDeepColor", Color) = (0.05, 0.24, 0.27, 1)
        _DepthAtten ("Depth attenuation, metres (depthAttenuation x scale)", Float) = 3
        [ToggleUI] _VerticalDepth ("Tint by the water's vertical depth (same look from every camera angle)", Float) = 0
        [ToggleUI] _UseSceneDepth ("Use the camera depth texture (when there is one)", Float) = 1
        _EdgeFade ("Shore edge fade, metres", Float) = 0.3
        _Distort ("Refraction (distortAmount x scale)", Float) = 0.04
        [ToggleUI] _UseCoastMask ("Constrain sea water to the terrain shoreline", Float) = 0
        [NoScaleOffset] _CoastMask ("Shoreline (linear R: water coverage)", 2D) = "white" {}
        _CoastMaskRect ("Shoreline world XZ rect", Vector) = (0, 0, 0, 0)
        _CoastMaskLevel ("Shoreline water level", Float) = 0
        [ToggleUI] _UseTerrainHeightMask ("Constrain water against the terrain heightfield", Float) = 0
        [NoScaleOffset] _TerrainHeightTex ("Terrain heights (linear R16)", 2D) = "black" {}
        _TerrainHeightRect ("Terrain heightfield world XZ rect", Vector) = (0, 0, 0, 0)
        _TerrainHeightRange ("Terrain heightfield (minimum, range, bank clearance)", Vector) = (0, 1, 0.02, 0)
        _BumpTex ("Bump (preset textureFilenames[1])", 2D) = "bump" {}
        _BumpTile ("Bump tiles (x, y: bumpTile0 / 1)", Vector) = (5, 13.6, 0, 0)
        _BumpSpeed ("Bump speeds (x, y: bumpSpeed0 / 1)", Vector) = (1.3, 0.64, 0, 0)
        _BumpAngle ("Bump angles, degrees (x, y)", Vector) = (0, 0, 0, 0)
        _BumpAmount ("Bump strength", Float) = 0.15
        _TileUnit ("Map units per tile", Float) = 3072
        _SpeedScale ("River speed scale (tiles per second per bumpSpeed)", Float) = 0.02
        _UnityScale ("Unity metres per map unit", Float) = 0.0254
        [ToggleUI] _UsePattern ("Draw the pattern", Float) = 0
        _PatternTex ("Pattern (preset textureFilenames[2], alpha)", 2D) = "black" {}
        _PatternColor ("patternColor (a: strength)", Color) = (1, 1, 1, 0)
        _PatternParams ("Pattern (tile, speed, angle degrees, edge)", Vector) = (2, 0.4, 0, 0.4)
        [Header(Shore wash. castlemist look. UNPROVEN. see the header)]
        [ToggleUI] _UseShore ("Draw the shore wash", Float) = 0
        _ShoreTex ("Shore churn (preset textureFilenames[4], alpha; the pattern's UV)", 2D) = "black" {}
        _ShoreColor0 ("foamColor0: churned water over the band (a: strength)", Color) = (1, 1, 1, 0)
        _ShoreColor1 ("foamColor1: the moving foam lines (a: strength)", Color) = (1, 1, 1, 0)
        _ShoreBand ("Shore (band depth m, line spacing m, lines per second, bake mix to m)", Vector) = (0.34, 0.12, 0.3, 0.38)
        _Fresnel ("Fresnel power (surfaceFresnel)", Float) = 3.3
        _Reflection ("Reflection probe strength", Range(0, 1)) = 0.8
        [ToggleUI] _UseReflCube ("Reflect this cubemap instead of the scene's probe", Float) = 0
        [NoScaleOffset] _ReflCube ("Reflection cubemap (LDR, e.g. the sky rendered once)", Cube) = "black" {}
        _SpecPower ("Sun specular power", Float) = 256
        _SpecStrength ("Sun specular strength", Range(0, 4)) = 1
        [ToggleUI] _FlowUV ("Bump along the mesh flow (uv1: along, across; rivers)", Float) = 0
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
    }
    SubShader
    {
        Tags { "Queue" = "Transparent-150" "RenderType" = "Transparent" "IgnoreProjector" = "True" }

        // Its own grab (not GW2 Distort's _CastlemistGrab): taken here, before the later
        // transparents, which then draw over the water as usual. One grab per frame for all water.
        GrabPass { "_GW2WaterGrab" }

        Pass
        {
            Tags { "LightMode" = "ForwardBase" }
            Blend Off
            ZWrite Off
            Cull Off
            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_fog
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            #include "Lighting.cginc"
            #include "GW2HazeFog.cginc"

            UNITY_DECLARE_SCREENSPACE_TEXTURE(_GW2WaterGrab);
            UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);
            float4 _CameraDepthTexture_TexelSize;
            sampler2D _MainTex; float4 _MainTex_ST;
            sampler2D _BumpTex, _PatternTex, _ShoreTex;
            samplerCUBE _ReflCube; float _UseReflCube;
            float4 _BumpTile, _BumpSpeed, _BumpAngle, _PatternParams;
            float4 _MapRect;
            half4 _Shallow, _Deep, _PatternColor, _ShoreColor0, _ShoreColor1;
            float4 _ShoreBand;
            float _UseShore;
            float _BumpAmount, _TileUnit, _SpeedScale, _UnityScale, _Fresnel, _SpecPower, _SpecStrength, _Reflection;
            float _VerticalDepth; float _DepthAtten, _UseSceneDepth, _EdgeFade, _Distort, _UsePattern, _FlowUV;
            sampler2D _CoastMask;
            float4 _CoastMaskRect;
            float _UseCoastMask, _CoastMaskLevel;
            sampler2D _TerrainHeightTex;
            float4 _TerrainHeightRect, _TerrainHeightRange;
            float _UseTerrainHeightMask;
            float _UdonGW2NoDepth;   // GW2Performance: 1 when the screen camera renders no depth texture this frame

            struct appdata { float4 vertex : POSITION; float2 uv : TEXCOORD0; float2 uv1 : TEXCOORD1; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f
            {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                float3 wp : TEXCOORD1;
                float4 grabPos : TEXCOORD2;   // z: the water's eye depth
                UNITY_FOG_COORDS(3)
                float2 flow : TEXCOORD4;      // uv1, the flow frame (_FlowUV)
                float4 depthPos : TEXCOORD5; // Depth and GrabPass can have different vertical orientations.
                UNITY_VERTEX_OUTPUT_STEREO
            };

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = TRANSFORM_TEX(v.uv, _MainTex);
                o.flow = v.uv1;
                o.wp = mul(unity_ObjectToWorld, v.vertex).xyz;
                o.grabPos = ComputeGrabScreenPos(o.pos);
                o.depthPos = ComputeScreenPos(o.pos);
                COMPUTE_EYEDEPTH(o.grabPos.z);
                UNITY_TRANSFER_FOG(o, o.pos);
                return o;
            }

            float2 ScrollUV(float2 xy, float tile, float speed, float angleDeg)
            {
                float a = radians(angleDeg), c = cos(a), s = sin(a);
                float k = _TileUnit > 0 ? tile / _TileUnit : 0;
                if (_FlowUV > 0.5)   // a river ribbon: turned to run along the mesh
                    return float2((c * xy.x - s * xy.y) * k + frac(speed * _SpeedScale * _Time.y), (s * xy.x + c * xy.y) * k);
                return xy * k + frac(32 * speed * k * _Time.y * float2(c, s));
            }

            float SceneEye(float2 suv) { return LinearEyeDepth(SAMPLE_DEPTH_TEXTURE(_CameraDepthTexture, suv)); }

            float2 ClampWaterScreenUV(float2 uv)
            {
                #if defined(UNITY_SINGLE_PASS_STEREO)
                    return UnityStereoClamp(saturate(uv), unity_StereoScaleOffset[unity_StereoEyeIndex]);
                #else
                    return saturate(uv);
                #endif
            }

            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                if (_UseTerrainHeightMask > 0.5 && _TerrainHeightRect.z > 0 && _TerrainHeightRect.w > 0)
                {
                    float2 terrainUV = (i.wp.xz - _TerrainHeightRect.xy) / _TerrainHeightRect.zw;
                    if (all(terrainUV >= 0) && all(terrainUV <= 1))
                    {
                        float ground = _TerrainHeightRange.x + tex2D(_TerrainHeightTex, terrainUV).r * _TerrainHeightRange.y;
                        clip(i.wp.y - ground - _TerrainHeightRange.z);
                    }
                }
                // Terrain LODs can cross the sea plane at shallow beaches. Keep water coverage
                // tied to the authored heightfield, independent of view angle and terrain LOD.
                // A shared ocean material can also serve raised pools: only mask this water level.
                if (_UseCoastMask > 0.5 && _CoastMaskRect.z > 0 && _CoastMaskRect.w > 0
                    && abs(i.wp.y - _CoastMaskLevel) < 0.02)
                {
                    float2 coastUV = (i.wp.xz - _CoastMaskRect.xy) / _CoastMaskRect.zw;
                    if (all(coastUV >= 0) && all(coastUV <= 1)) clip(tex2D(_CoastMask, coastUV).r - 0.5);
                }
                float2 xy = i.wp.xz / max(_UnityScale, 1e-6);
                float2 bxy = _FlowUV > 0.5 ? float2(-i.flow.x, i.flow.y) : xy;   // the bump / pattern frame
                float2 n0 = tex2D(_BumpTex, ScrollUV(bxy, _BumpTile.x, _BumpSpeed.x, _BumpAngle.x)).xy * 2 - 1;
                float2 n1 = tex2D(_BumpTex, ScrollUV(bxy, _BumpTile.y, _BumpSpeed.y, _BumpAngle.y)).xy * 2 - 1;
                float2 nb = (n0 + n1) * _BumpAmount;
                float3 N = normalize(float3(nb.x, 1, nb.y));   // GW2 (x, y, -1), up -Z -> Unity (x, 1, y)
                float3 toCam = _WorldSpaceCameraPos - i.wp;
                float camDist = length(toCam);
                float3 V = toCam / max(camDist, 1e-6);
                float3 L = normalize(_WorldSpaceLightPos0.xyz);
                if (i.wp.y > _WorldSpaceCameraPos.y) N.y = -N.y;   // from below: the underside

                // Depth: the ray's length through the water, at the pixel (t0) and refracted (t).
                float2 suv = i.grabPos.xy / i.grabPos.w;
                float2 depthUV = i.depthPos.xy / i.depthPos.w;
                float eye = i.grabPos.z, rayPerEye = camDist / max(eye, 1e-4);
                float2 off = nb * _Distort;
                #if defined(UNITY_SINGLE_PASS_STEREO)
                    off *= unity_StereoScaleOffset[unity_StereoEyeIndex].xy;
                #endif
                float t0 = 1e4, t = 0;
                bool depth = _UseSceneDepth > 0.5 && _UdonGW2NoDepth < 0.5 && _CameraDepthTexture_TexelSize.z > 16;
                // 2026-11-14: a depth texture that is not this view's (stale, cleared, a mirror's camera without one) is
                // caught per pixel: the scene at this pixel can't be in front of the water (it would hide it), and a
                // cleared texture reads the far plane. Either way: the bake's depth instead.
                float sEye = depth ? SceneEye(depthUV) : 0;
                if (depth && (sEye < eye * 0.98 - 0.05 || sEye > _ProjectionParams.z * 0.95)) depth = false;
                if (depth)
                {
                    t0 = max(sEye - eye, 0) * rayPerEye;
                    off *= saturate(t0 / max(_EdgeFade * 4, 1e-3));   // calm at the shore
                    // Match the refraction tap in the depth texture's coordinate system. Reusing
                    // GrabPass UVs samples a vertically mirrored depth buffer on some camera targets.
                    float2 depthOff = off;
                    #if UNITY_UV_STARTS_AT_TOP
                        depthOff.y *= -_ProjectionParams.x;
                    #else
                        depthOff.y *= _ProjectionParams.x;
                    #endif
                    float e1 = SceneEye(ClampWaterScreenUV(depthUV + depthOff));
                    if (e1 < eye) { off = 0; e1 = eye + t0 / rayPerEye; }   // the offset would pull in the foreground
                    t = max(e1 - eye, 0) * rayPerEye;
                }
                // 2026-11-20 (the user, in VR: the avatar showed doubled in the water, "reflections or mirroring"): without
                // a usable depth texture nothing tells the offset tap that it lands on something in front of the water
                // (an avatar standing in it), so the grab copied it at a per-eye offset. No depth, no refraction offset.
                else off = 0;
                half T;
                float dv = 0, band = _ShoreBand.x;   // the water's vertical depth at the pixel and the wash's band, metres
                if (depth) { dv = t0 * abs(V.y); T = exp(-(_VerticalDepth > 0.5 ? dv : t) / max(_DepthAtten, 1e-3)); }   // 2026-11-25 _VerticalDepth: the user, the sea changed too much with the camera angle
                else
                {
                    fixed4 bake = tex2D(_MainTex, _MapRect.z > 0 ? (xy - _MapRect.xy) / _MapRect.zw : i.uv);
                    T = 1 - saturate((bake.a - 0.45) / 0.55);
                    // the bake's mix (128 texels per cell: a coarse band); it saturates at depthAttenuation, so the band ends before
                    dv = (1 - T) * _ShoreBand.w;
                    band = min(band, _ShoreBand.w * 0.9);
                }
                half3 scene = UNITY_SAMPLE_SCREENSPACE_TEXTURE(_GW2WaterGrab, suv).rgb;
                half3 refr = UNITY_SAMPLE_SCREENSPACE_TEXTURE(_GW2WaterGrab, ClampWaterScreenUV(suv + off)).rgb;

                // The haze at this pixel (premultiplied: rgb = colour x a), used by the body, the wash and the surface below.
                half4 fog = 0;
                if (_UseHaze > 0.5)
                {
                    float us = max(_HazeUnityScale, 1e-6);
                    fog = saturate(CM_GW2Fog(camDist / us, -(i.wp.y - _HazeMapOriginY) / us) * _HazeAmount);
                }

                // The body: the water's own colour by depth, the seabed through it.
                // 2026-11-22 (the user: the shallows "overrender in the haze"): the grab is already hazed, and the haze lies in
                // front of the water, so the water's tint takes only the share of it the haze has not replaced. Tinting all of it
                // darkened the haze along every sandbar: light / dark / light lines through the fog.
                half3 light = ShadeSH9(float4(0, 1, 0, 1)) + _LightColor0.rgb * saturate(L.y);
                half3 water = lerp(_Deep.rgb, _Shallow.rgb, T) * light;
                half3 body = lerp(water, refr * lerp(1, _Shallow.rgb, (1 - T) * (1 - fog.a)), T);
                if (_UsePattern > 0.5)
                {
                    float pa = tex2D(_PatternTex, ScrollUV(bxy, _PatternParams.x, _PatternParams.y, _PatternParams.z) + nb * 0.1).a;
                    float m = saturate((pa - _PatternParams.w) / max(1 - _PatternParams.w, 1e-3));
                    body = lerp(body, _PatternColor.rgb * light, m * _PatternColor.a);
                }

                // The surface: reflection and the sun.
                float F = 0.02 + 0.98 * pow(max(1 - saturate(dot(N, V)), 1e-6), max(_Fresnel, 0));
                float3 rdir = reflect(-V, N);
                half3 probe = _UseReflCube > 0.5 ? texCUBE(_ReflCube, rdir).rgb
                                                 : DecodeHDR(UNITY_SAMPLE_TEXCUBE(unity_SpecCube0, rdir), unity_SpecCube0_HDR);
                float r = saturate(F * _Reflection);
                half3 c = lerp(body, probe, r);
                c += _LightColor0.rgb * _SpecStrength * pow(saturate(dot(N, normalize(L + V))), max(_SpecPower, 1)) * saturate(L.y * 4);
                float edge = depth ? saturate(t0 / max(_EdgeFade, 1e-3)) : 1;
                c = lerp(scene, c, edge);

                // The shore wash (off unless the preset has foam): after the edge, so it reaches the waterline.
                // 2026-11-22 (the user: the shore "overrenders in the haze"): its colours are hazed themselves before
                // they are laid on. The surface haze below scales all of c by one share, which left part of a bright
                // wash unhazed far out.
                half wash = 0;   // its share of c
                if (_UseShore > 0.5)
                {
                    half w = saturate(1 - dv / max(band, 1e-3)) * saturate(dv * 50);   // the band; no line at d = 0
                    half a0 = w * _ShoreColor0.a;
                    half3 col0 = _ShoreColor0.rgb * light * (1 - fog.a) + fog.rgb;
                    c = lerp(c, col0, a0);
                    float s = frac(dv / max(_ShoreBand.y, 1e-3) + _ShoreBand.z * _Time.y);   // decreasing d over time: toward the shore
                    half crest = (1 - s) * (1 - s) * (1 - s);
                    half churn = tex2D(_ShoreTex, ScrollUV(xy, _PatternParams.x, _PatternParams.y, _PatternParams.z) + nb * 0.1).a;
                    half a1 = saturate(crest * churn * 2) * w * _ShoreColor1.a;
                    half3 col1 = _ShoreColor1.rgb * light * (1 - fog.a) + fog.rgb;
                    c = lerp(c, col1, a1);
                    wash = 1 - (1 - a0) * (1 - a1);
                }

                // The haze, on what is neither the (already hazed) seabed seen through nor the (already hazed) wash.
                half4 o = half4(c, 1);
                if (_UseHaze > 0.5)
                {
                    half k = (1 - saturate(edge * T * (1 - r) + (1 - edge))) * (1 - wash);   // the share of c still to haze
                    o.rgb = c * (1 - fog.a * k) + fog.rgb * k;
                }
                else { UNITY_APPLY_FOG(i.fogCoord, o); }   // braces: under FOG_LINEAR the macro is several statements
                return o;
            }
            ENDCG
        }
    }
    Fallback Off
}
