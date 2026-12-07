// The aim beam (GW2Mount, 2026-11-08): the warclaw command's "laser" from the pointing finger to the aim's hit, as
// NeoRalsei's raycast pointer draws its ray (realNeo scene: a SineVFX beam particle). The strip is the chain mesh
// (two crossed ribbons from the root bone to a far bone position-constrained onto the hit), so in root-bone space
// z runs 0 .. the real distance: dashes scroll along it and fade toward both ends. Additive, unlit, two-sided, over
// everything (the wearer must see where they point), stereo-instanced for VR.
Shader "Castlemist/GW2 Beam"
{
    Properties
    {
        _Color ("Colour", Color) = (1, 0.8, 0.45, 1)
        _Core ("Core brightness", Float) = 1.5
        _Dash ("Dash length (m)", Float) = 0.6
        _Scroll ("Scroll (m/s)", Float) = 6
        _Fade ("Fade-in length (m)", Float) = 0.4
    }
    SubShader
    {
        Tags { "Queue" = "Overlay" "RenderType" = "Transparent" "IgnoreProjector" = "True" }
        Cull Off ZWrite Off ZTest Always
        Blend SrcAlpha One
        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            fixed4 _Color; float _Core, _Dash, _Scroll, _Fade;
            struct v2f { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float z : TEXCOORD1; UNITY_VERTEX_OUTPUT_STEREO };
            v2f vert(appdata_full v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.pos = UnityObjectToClipPos(v.vertex);
                o.uv = v.texcoord;          // y: across the ribbon (0..1)
                o.z = v.vertex.z;           // skinned: metres along the beam
                return o;
            }
            fixed4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                float across = 1 - abs(i.uv.y * 2 - 1);                 // 1 at the ribbon's centre line
                float core = pow(across, 3) * _Core + pow(across, 1.5) * 0.5;
                float dash = 0.55 + 0.45 * sin((i.z - _Time.y * _Scroll) / max(_Dash, 0.01) * 6.2831853);
                float fade = saturate(i.z / max(_Fade, 0.01));           // soft at the finger
                return fixed4(_Color.rgb * core * dash, _Color.a * across * fade);
            }
            ENDCG
        }
    }
}
