// castlemist: the zone travel screen (2026-11-09, the user: "make the transition zone look cool like a portal effect
// that players enter as soon as they go through the lunatic boatmaster's door"). Drawn on the inverted sphere
// GW2ZoneTravel keeps at the player's head: a vortex tunnel seen from inside, swirling arms of value noise
// that twist toward the centre of view and stream past, Mad King green at the eye fading through violet to near
// black at the rim. _Color.a is the travel fade (the script animates it); everything is procedural (no textures).
Shader "Castlemist/GW2 Zone Portal"
{
    Properties
    {
        _Color ("Tint (alpha = fade)", Color) = (1, 1, 1, 0)
        _Eye ("Eye colour", Color) = (0.55, 1.0, 0.45, 1)
        _Mid ("Swirl colour", Color) = (0.45, 0.12, 0.75, 1)
        _Rim ("Rim colour", Color) = (0.03, 0.01, 0.06, 1)
        _Twist ("Twist", Float) = 5.0
        _Spin ("Spin speed", Float) = 0.35
        _Pull ("Pull speed", Float) = 0.9
        _Arms ("Arms", Float) = 5.0
        _Glow ("Glow", Float) = 1.6
    }
    SubShader
    {
        Tags { "Queue" = "Overlay+10" "RenderType" = "Transparent" "IgnoreProjector" = "True" }
        ZTest Always
        ZWrite Off
        Cull Off
        Blend SrcAlpha OneMinusSrcAlpha
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"

            fixed4 _Color, _Eye, _Mid, _Rim;
            float _Twist, _Spin, _Pull, _Arms, _Glow;

            struct appdata { float4 vertex : POSITION; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f { float4 pos : SV_POSITION; float3 dir : TEXCOORD0; UNITY_VERTEX_OUTPUT_STEREO };

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                o.dir = v.vertex.xyz;   // object space: +z is where the head looks (the script keeps the sphere on it)
                return o;
            }

            float hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
            // value noise that repeats every `period` cells in x: the angle wraps without a seam
            float noiseP(float2 p, float period)
            {
                float2 i = floor(p), f = frac(p);
                f = f * f * (3.0 - 2.0 * f);
                float x0 = fmod(fmod(i.x, period) + period, period), x1 = fmod(x0 + 1.0, period);
                return lerp(lerp(hash(float2(x0, i.y)), hash(float2(x1, i.y)), f.x),
                            lerp(hash(float2(x0, i.y + 1.0)), hash(float2(x1, i.y + 1.0)), f.x), f.y);
            }
            float fbm(float2 p, float period)
            {
                float s = 0.0, a = 0.5;
                for (int k = 0; k < 4; ++k) { s += a * noiseP(p, period); p *= 2.0; period *= 2.0; a *= 0.5; }
                return s;
            }

            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                float3 d = normalize(i.dir);
                float r = acos(clamp(d.z, -1.0, 1.0)) / UNITY_PI;          // 0 at the centre of view, 1 behind
                float ang = atan2(d.y, d.x) / (2.0 * UNITY_PI);             // -0.5 .. 0.5
                float t = _Time.y;
                float depth = 1.0 / max(r, 0.02);                           // tunnel depth: rings rush outward
                // x runs once round the circle in _Arms whole cells (the spin and twist shift it, the period keeps it whole)
                float arms = max(1.0, floor(_Arms));
                float2 uv = float2((ang + 0.5) * arms + t * _Spin * arms + r * _Twist, depth * 0.35 - t * _Pull);
                float n = fbm(uv, arms);
                float swirl = smoothstep(0.3, 0.75, n);
                float streak = smoothstep(0.6, 0.95, fbm(uv * float2(2.0, 3.0) + float2(0.0, 7.3), arms * 2.0));
                float eye = exp(-r * 16.0);
                fixed3 col = lerp(_Rim.rgb, _Mid.rgb, swirl * (1.0 - r * 0.5));
                col += lerp(_Mid.rgb, _Eye.rgb, 0.35) * streak * 0.45 * (1.0 - r);
                col += _Eye.rgb * eye * _Glow;
                col *= _Color.rgb;
                return fixed4(col, saturate(_Color.a));
            }
            ENDCG
        }
    }
}
