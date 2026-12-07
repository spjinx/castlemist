// The warclaw command reticle (GW2Mount, 2026-11-08): a flat disc laid on the ground under the aim's hit (GW2Mount
// drops the hit onto the floor with a second raycast), drawn over everything (ZTest Always, the Overlay queue: the
// wearer must see where the warclaw will go even through its own body, a railing or a slope). A soft pulse says
// "armed". The wearer alone sees it (the FX layer keeps it off for everyone else). Stereo-instanced for VR.
Shader "Castlemist/GW2 Reticle"
{
    Properties
    {
        _MainTex ("Reticle", 2D) = "white" {}
        _Color ("Tint", Color) = (1, 0.85, 0.4, 1)
        _Pulse ("Pulse", Range(0, 1)) = 0.1
        _Spin ("Spin (turns/s)", Float) = 0.15
    }
    SubShader
    {
        Tags { "Queue" = "Overlay" "RenderType" = "Transparent" "IgnoreProjector" = "True" }
        Cull Off ZWrite Off ZTest Always
        Blend SrcAlpha OneMinusSrcAlpha
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            sampler2D _MainTex; fixed4 _Color; float _Pulse, _Spin;
            struct v2f { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; UNITY_VERTEX_OUTPUT_STEREO };
            v2f vert(appdata_full v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                // the quad breathes a little and turns slowly about its centre
                float s = 1 + _Pulse * sin(_Time.y * 4);
                float a = _Time.y * _Spin * 6.2831853;
                float2 xy = v.vertex.xy * s;
                xy = float2(xy.x * cos(a) - xy.y * sin(a), xy.x * sin(a) + xy.y * cos(a));
                o.pos = UnityObjectToClipPos(float4(xy, 0, 1));
                o.uv = v.texcoord;
                return o;
            }
            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                return tex2D(_MainTex, i.uv) * _Color;
            }
            ENDCG
        }
    }
}
