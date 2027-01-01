// Castlemist/GW2 Water Haze: only the map's haze, on a sheet over water that another tool draws (MochieWater). The haze
// volume fogs what is in the camera depth texture, and water is not in it, so without this the far sea would stay clear
// in front of a hazy sky. Same formula and values as GW2 Water's own (GW2HazeFog.cginc). Seen from above only: under the
// water the underwater haze takes over.
// The other water writes depth, so the sheet lies above its highest wave (_Lift), at most half way up to the eye, and
// works out the haze for the still surface below it. Ground that stands out of the water there has the volume's haze.
Shader "Castlemist/GW2 Water Haze"
{
    Properties
    {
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
        _Lift ("How high the waves can go (metres)", Range(0, 20)) = 0.02
    }
    SubShader
    {
        // Right after the water (MochieWater.Queue), before the refracting glass that grabs the screen.
        Tags { "Queue" = "Transparent-149" "RenderType" = "Transparent" "IgnoreProjector" = "True" "DisableBatching" = "True" }
        Pass
        {
            Cull Back
            ZWrite Off
            Blend One OneMinusSrcAlpha

            CGPROGRAM
            #pragma target 3.5
            #pragma vertex vert
            #pragma fragment frag
            #pragma multi_compile_instancing
            #include "UnityCG.cginc"
            #include "GW2HazeFog.cginc"

            struct appdata { float4 vertex : POSITION; UNITY_VERTEX_INPUT_INSTANCE_ID };
            struct v2f { float4 pos : SV_POSITION; float3 wp : TEXCOORD0; float still : TEXCOORD1; float4 scr : TEXCOORD2; UNITY_VERTEX_OUTPUT_STEREO };

            float _Lift;
            UNITY_DECLARE_DEPTH_TEXTURE(_CameraDepthTexture);
            float4 _CameraDepthTexture_TexelSize;   // z <= 16: no depth texture in this camera

            v2f vert(appdata v)
            {
                v2f o;
                UNITY_SETUP_INSTANCE_ID(v);
                UNITY_INITIALIZE_OUTPUT(v2f, o);
                UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);
                o.wp = mul(unity_ObjectToWorld, float4(v.vertex.xyz, 1.0)).xyz;
                o.still = o.wp.y;
                o.wp.y += min(_Lift, 0.5 * max(_WorldSpaceCameraPos.y - o.still, 0.0));
                o.pos = UnityWorldToClipPos(o.wp);
                o.scr = ComputeScreenPos(o.pos);
                return o;
            }

            half4 frag(v2f i) : SV_Target
            {
                UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);
                half4 c = 0;
                float3 eye = _WorldSpaceCameraPos;
                float on = (eye.y - i.still) / max(eye.y - i.wp.y, 1e-4);   // further along the ray, to the still surface
                float3 wp = eye + (i.wp - eye) * on;
                float ground = LinearEyeDepth(SAMPLE_DEPTH_TEXTURE_PROJ(_CameraDepthTexture, UNITY_PROJ_COORD(i.scr)));
                if (_CameraDepthTexture_TexelSize.z > 16 && ground < i.scr.w * on * 0.999 - 0.05) discard;
                if (!CM_ApplyGW2Haze(c, wp)) discard;
                return c;   // premultiplied: the haze's colour and how much of the water it hides
            }
            ENDCG
        }
    }
}
