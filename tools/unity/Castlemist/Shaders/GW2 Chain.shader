// A chain between two bones (GW2Mount's Chain Pull, 2026-11-08): the strip mesh is skinned from its root bone
// (the attach point) to a far bone position-constrained onto the chain's end, so in root-bone space its
// vertices run from z = 0 to z = the real distance. Links tile along that z (one every _Link metres), so they
// never stretch however far the chain is flung. Unlit cutout, two-sided.
Shader "Castlemist/GW2 Chain"
{
    Properties
    {
        _MainTex ("Link (tiles along the chain)", 2D) = "white" {}
        _Link ("Link length (m)", Float) = 0.22
        _Color ("Tint", Color) = (1, 1, 1, 1)
        _Emission ("Glow", Color) = (0, 0, 0, 0)
        _Cutoff ("Cutoff", Range(0, 1)) = 0.5
    }
    SubShader
    {
        Tags { "Queue" = "AlphaTest" "RenderType" = "TransparentCutout" "IgnoreProjector" = "True" }
        Cull Off
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            sampler2D _MainTex; float _Link; fixed4 _Color; fixed4 _Emission; float _Cutoff;
            struct v2f { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; UNITY_VERTEX_OUTPUT_STEREO };   // single-pass instanced stereo (VR)
            v2f vert(appdata_full v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                // skinned positions arrive in root-bone space: z is metres along the chain; texcoord.x offsets
                // the cross strip by half a link so the links alternate like a real chain's
                o.uv = float2(v.vertex.z / max(_Link, 0.01) + v.texcoord.x, v.texcoord.y);
                return o;
            }
            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                fixed4 c = tex2D(_MainTex, i.uv) * _Color;
                clip(c.a - _Cutoff);
                return fixed4(c.rgb + _Emission.rgb, 1);
            }
            ENDCG
        }
    }
}
