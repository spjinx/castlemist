// Castlemist/GW2 Stars: a sky's stars as GW2 draws them (docs/research/gw2-sky.md §8): one quad per star on
// a dome around the camera, additive. GW2Stars.cs builds the mesh from the export's 3D stars option; the baked
// sky then has no stars, so they never show twice. A port of VS 1623 / PS 1624, 2026-12-29:
//   att  = 1 - (1 - f^2 (3 - 2f)) hazeDensity, f = saturate((|d.z| - hazeBottom) / hazeFalloff)
//   B    = 2 T.rgb^2;  rgb = B + 2/3 (B.r + B.g + B.b) T.a tw;  out = att StarDensity rgb;  Blend One One
//   tw   = the twinkle of two phases from the star's own vertex colour and the time (§8.4)
// Day and night values both sit in the material; _DayWeight blends them as the client does (night -> day by t,
// the haze falloff by 1 - sqrt(1 - t)), and density 0 hides the stars.
// castlemist's own: the twinkle's speed and strength (the client's Time is UNPROVEN), and a star thinner than
// _MinPixels is widened to that and dimmed by as much, so it does not shimmer in VR.
// The stars are put on the far plane: whatever stands in front of the sky hides them, at any distance.
// In a linear project the light is added in linear space; GW2 adds in gamma. On a dark sky they look alike.
// The object is a child of the map root at identity: its matrix is the map frame.
Shader "Castlemist/GW2 Stars"
{
    Properties
    {
        _MainTex ("Star atlas (raw)", 2D) = "black" {}
        _DayWeight ("Day weight t (1 day, 0 night)", Range(0, 1)) = 1
        _Density ("StarDensity (day, night)", Vector) = (1, 1, 0, 0)
        _HazeDay ("Day haze: bottom, falloff, density", Vector) = (0, 1, 0, 0)
        _HazeNight ("Night haze: bottom, falloff, density", Vector) = (0, 1, 0, 0)
        _Brightness ("Brightness", Range(0, 4)) = 1
        _Twinkle ("Twinkle (0 off)", Range(0, 1)) = 0.5
        _TwinkleX ("Twinkle speed 1", Range(0, 2)) = 0.15
        _TwinkleY ("Twinkle speed 2", Range(0, 2)) = 0.21
        _MinPixels ("Smallest star, pixels", Range(0, 4)) = 1.5
    }
    SubShader
    {
        Tags { "Queue" = "Transparent-51" "RenderType" = "Transparent" "IgnoreProjector" = "True"
               "ForceNoShadowCasting" = "True" "DisableBatching" = "True" "PreviewType" = "Plane" }
        Pass
        {
            Blend One One
            ZWrite Off
            Cull Off
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.5
            #pragma multi_compile_instancing
            #include "GW2Sky.cginc"

            sampler2D _MainTex;
            float4 _Density, _HazeDay, _HazeNight;
            float _DayWeight, _Brightness, _Twinkle, _TwinkleX, _TwinkleY, _MinPixels;

            struct appdata
            {
                float4 vertex : POSITION;    // the quad's corner on the dome, map axes, GW2 units
                fixed4 color : COLOR;        // rgb the twinkle phase, a its rate (§8.4)
                float2 uv : TEXCOORD0;       // GW2 uv (v down)
                float4 corner : TEXCOORD1;   // xyz the star's centre -> this corner, w its smaller half-size
                UNITY_VERTEX_INPUT_INSTANCE_ID
            };
            struct v2f
            {
                float4 pos : SV_POSITION;
                float2 uv : TEXCOORD0;
                float3 light : TEXCOORD1;    // att x StarDensity, the twinkle, the light left after widening
                UNITY_VERTEX_OUTPUT_STEREO
            };

            float Smooth(float q) { q = abs(q); return q * q * (3 - 2 * q); }

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                float t = saturate(_DayWeight);
                float density = lerp(_Density.y, _Density.x, t) * _Brightness;
                if (density <= 0) { o.pos = float4(2, 2, 2, 1); return o; }   // all corners in one place: not drawn

                float3 centre = v.vertex.xyz - v.corner.xyz;
                float R = length(centre);
                float pixel = 2 * R / max(abs(UNITY_MATRIX_P._m11) * _ScreenParams.y, 1e-3);
                float wider = max(1, 0.5 * _MinPixels * pixel / max(v.corner.w, 1e-6));
                float3 d = centre + v.corner.xyz * wider;
                float3 world = _WorldSpaceCameraPos + mul((float3x3)unity_ObjectToWorld, MapToLocal(d));
                o.pos = UnityWorldToClipPos(world);
                #if defined(UNITY_REVERSED_Z)
                    o.pos.z = 0;
                #else
                    o.pos.z = o.pos.w * 0.999999;
                #endif
                o.uv = v.uv;

                float3 haze = float3(lerp(_HazeNight.x, _HazeDay.x, t), lerp(_HazeNight.y, _HazeDay.y, 1 - sqrt(1 - t)),
                                     lerp(_HazeNight.z, _HazeDay.z, t));
                float f = saturate((abs(centre.z) / R - haze.x) / max(haze.y, 1e-4));
                float att = 1 - (1 - f * f * (3 - 2 * f)) * haze.z;
                float2 q = frac(dot(v.color.rgb, 1) + _Time.y * float2(_TwinkleX, _TwinkleY) * v.color.a) * 2 - 1;
                q = frac(q * 2.223) * 2 - 1;
                o.light = float3(max(att, 0) * density, Smooth(q.x) * Smooth(q.y) * _Twinkle, 1 / (wider * wider));
                return o;
            }

            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                float4 T = tex2D(_MainTex, float2(i.uv.x, 1 - i.uv.y));   // GW2's v down on Unity's rows
                float3 B = 2 * T.rgb * T.rgb;
                float3 rgb = (B + (2.0 / 3.0) * dot(B, 1) * T.a * i.light.y) * i.light.x;
                return float4(GW2SkyOut(rgb) * i.light.z, 0);
            }
            ENDCG
        }
    }
}
