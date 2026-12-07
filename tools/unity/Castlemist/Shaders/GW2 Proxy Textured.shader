// Castlemist/GW2 Proxy Textured (2026-11-11): as GW2 Proxy below, with a baked atlas (CellProxies textured mode:
// each prop's real base colour, rock tops and cut-out alpha baked from its GW2 material) in place of vertex colour.
// Castlemist/GW2 Proxy (2026-10-26): a far cell's stand-in (CellProxies): its props merged into one
// mesh, each submesh coloured by its material's mean texture colour (vertex colour). Lit as the GW2
// shader lights at a distance: the sun's N.L (no shadow: proxies sit past the shadow distance) plus
// the Trilight ambient (unity_AmbientSky / Equator / Ground, which GW2DayNight drives). The
// ShadowCaster pass puts it in the camera depth texture, so the GW2 Haze volume fogs it.
Shader "Castlemist/GW2 Proxy Textured"
{
    Properties
    {
        _Tint ("Tint", Color) = (1, 1, 1, 1)
        _MainTex ("Baked atlas (rgb, a = cut-out)", 2D) = "white" {}
        _Cutoff ("Cutoff", Range(0, 1)) = 0.5
    }
    SubShader
    {
        Tags { "Queue" = "Geometry" "RenderType" = "Opaque" }
        Pass
        {
            Tags { "LightMode" = "ForwardBase" }
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            #include "Lighting.cginc"

            half4 _Tint; sampler2D _MainTex; half _Cutoff;

            struct appdata { float4 vertex : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f { float4 pos : SV_POSITION; float2 uv : TEXCOORD1; float3 n : TEXCOORD0; UNITY_VERTEX_OUTPUT_STEREO };

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                o.n = UnityObjectToWorldNormal(v.normal);
                o.uv = v.uv;
                return o;
            }

            half3 Trilight(float3 n)
            {
                return n.y > 0 ? lerp(unity_AmbientEquator.rgb, unity_AmbientSky.rgb, n.y)
                               : lerp(unity_AmbientEquator.rgb, unity_AmbientGround.rgb, -n.y);
            }

            half4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                float3 n = normalize(i.n);
                half3 light = _LightColor0.rgb * saturate(dot(n, normalize(_WorldSpaceLightPos0.xyz))) + Trilight(n);
                half4 c = tex2D(_MainTex, i.uv);
                clip(c.a - _Cutoff);
                return half4(c.rgb * _Tint.rgb * light, 1);
            }
            ENDCG
        }
        Pass
        {
            Tags { "LightMode" = "ShadowCaster" }
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_shadowcaster
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            sampler2D _MainTex; half _Cutoff;
            struct v2f { V2F_SHADOW_CASTER; float2 uv : TEXCOORD1; UNITY_VERTEX_OUTPUT_STEREO };
            v2f vert(appdata_base v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                TRANSFER_SHADOW_CASTER_NORMALOFFSET(o)
                o.uv = v.texcoord.xy;
                return o;
            }
            float4 frag(v2f i) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i); clip(tex2D(_MainTex, i.uv).a - _Cutoff); SHADOW_CASTER_FRAGMENT(i) }
            ENDCG
        }
    }
    Fallback Off
}
