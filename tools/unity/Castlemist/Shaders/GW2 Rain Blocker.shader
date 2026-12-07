// castlemist: an invisible roof for RED_SIM GPU Rain's surface capture (2026-12-01, the user: "fix the rain
// falling inside the tents"). The capture is an orthographic depth render of the collision layers, and GW2's
// tents are roofed with alpha-tested thatch, so drops fell through the cutout gaps. A disc with this material
// under the roof closes them: it writes depth in orthographic cameras only (the rain capture) and collapses to
// nothing in every perspective camera (players, mirrors, photo cameras), so it costs them no pixels and cannot
// occlude anything. No ShadowCaster pass: it never enters a depth texture or a shadow map.
Shader "Castlemist/GW2 Rain Blocker"
{
    SubShader
    {
        Tags { "Queue" = "Geometry" "RenderType" = "Opaque" "IgnoreProjector" = "True" }
        Pass
        {
            Tags { "LightMode" = "ForwardBase" }
            ZWrite On
            ColorMask 0
            Cull Off
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"

            struct appdata { float4 vertex : POSITION; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f { float4 pos : SV_POSITION; UNITY_VERTEX_OUTPUT_STEREO };

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                // unity_OrthoParams.w: 1 in an orthographic camera, 0 in a perspective one
                o.pos = unity_OrthoParams.w > 0.5 ? UnityObjectToClipPos(v.vertex) : float4(0, 0, 0, 0);
                return o;
            }

            fixed4 frag(v2f i) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i); return 0; }
            ENDCG
        }
    }
}
