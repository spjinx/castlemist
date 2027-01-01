// castlemist: Guild Wars 2's ground on MicroSplat, as a MicroSplat module of its own. MicroSplat writes a shader from the
// features that are switched on; this feature ("GW2 ground") adds what its own ones do not have:
//
//   the map's brightness and colour picture (modx): colour = 2R x (grey + (colour - grey) x 2G), in linear light as the baked ground
//   the wet reflection: toward the reflection probe by saturate(1 - N.V) x saturate((G - 0.5) x 2)
//   the shine from the ground's normal maps (x 0.596), Blinn-Phong as Castlemist/GW2 Terrain
//   the ambient light from VRC Light Volumes, as Castlemist/GW2 Terrain has it
//
// Being a module, it is written again whenever MicroSplat rebuilds the shader. None of MicroSplat's own code is in here.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using JBooth.MicroSplat;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public sealed class GW2GroundModule : FeatureDescriptor
    {
        public const string Keyword = "_GW2GROUND";
        const int Revision = 1;   // raise it when the shader text below changes: maps already on it get the new shader (UpToDate)
        const float ShineScale = 0.596f;   // the game's, on its normal maps' alpha

        bool on;

        public override string GetVersion() { return MicroSplatShaderGUI.MicroSplatVersion; }
        public override string ModuleName() { return "GW2 ground (Castlemist)"; }
        public override int CompileSortOrder() { return 900; }   // after MicroSplat's own
        public override int DisplaySortOrder() { return 900; }
        public override void InitCompiler(string[] paths) { }
        public override void Unpack(string[] keywords) { on = keywords.Contains(Keyword); }
        public override string[] Pack() { return on ? new[] { Keyword } : new string[0]; }

        public override void DrawFeatureGUI(MicroSplatKeywords keywords)
        {
            on = EditorGUILayout.Toggle(new GUIContent("GW2 ground", "The Guild Wars 2 map's own brightness, colour, wet spots and light, as Castlemist imported it."), on);
        }

        static readonly string[][] Sliders =
        {
            new[] { "_GW2ModxStrength", "Map colour", "How much of the map's own light and dark spots shows. 1 is the game's look." },
            new[] { "_GW2WetStrength", "Wet shine", "How much the wet spots reflect the sky. 1 is the game's look." },
            new[] { "_GW2Shine", "Shine", "How strongly the sun glints on stones. 1 is the game's look." },
            new[] { "_GW2Shininess", "Shine size", "Lower is a wider glint." },
            new[] { "_GW2AmbientFloor", "Darkest shade", "With Light Volumes: how much of the map's own soft light always stays." },
        };

        public override void DrawShaderGUI(MicroSplatShaderGUI shaderGUI, MicroSplatKeywords keywords, Material mat, MaterialEditor materialEditor, MaterialProperty[] props)
        {
            if (!keywords.IsKeywordEnabled(Keyword) || !mat.HasProperty("_GW2Modx") || !MicroSplatUtilities.DrawRollup("GW2 ground (Castlemist)")) return;
            foreach (string[] s in Sliders) materialEditor.ShaderProperty(shaderGUI.FindProp(s[0], props), new GUIContent(s[1], s[2]));
        }

        public override void WriteProperties(string[] features, StringBuilder sb)
        {
            if (!features.Contains(Keyword)) return;
            sb.AppendLine(@"
      // Castlemist: GW2 ground
      [NoScaleOffset] _GW2Modx (""Map brightness and colour"", 2D) = ""grey"" {}
      [HideInInspector] _GW2ModxRect (""Map picture in the world (x0, z0, 1/width, 1/depth)"", Vector) = (0, 0, 0, 0)
      [HideInInspector] _GW2ModxChunks (""Map picture in chunks (x, y, across, down)"", Vector) = (0, 0, 0, 0)
      [HideInInspector] _GW2TileChunks (""Chunks per tile"", Float) = 4
      _GW2ModxStrength (""Map colour"", Range(0, 1)) = 1
      _GW2WetStrength (""Wet shine"", Range(0, 2)) = 1
      _GW2Shine (""Shine"", Range(0, 2)) = 1
      _GW2Shininess (""Shine size"", Range(0.03, 1)) = 0.25
      _GW2AmbientFloor (""Darkest shade"", Range(0, 1)) = 0.6
      _SpecColor (""Shine colour"", Color) = (1, 1, 1, 1)");
        }

        public override void WritePerMaterialCBuffer(string[] features, StringBuilder sb)
        {
            if (!features.Contains(Keyword)) return;
            sb.AppendLine("      float4 _GW2ModxRect; half _GW2ModxStrength, _GW2WetStrength, _GW2Shine, _GW2Shininess, _GW2AmbientFloor;");
        }

        public override void WriteFunctions(string[] features, StringBuilder sb)
        {
            if (!features.Contains(Keyword)) return;
            sb.AppendLine("      " + Mark());
            sb.AppendLine("      Texture2D _GW2Modx;");
            string lv = LightVolumesInclude();
            if (lv == null) return;
            sb.AppendLine("      #if _PASSFORWARD");
            sb.AppendLine("      #include \"" + lv + "\"");
            sb.AppendLine(@"      // The ambient light of Castlemist/GW2 Terrain: the baked volumes, never below the floor, the point lights on top.
      void GW2GroundAmbient(float3 n, UnityGIInput data, inout UnityGI gi)
      {
         if (LightVolumesEnabled() < 0.5) return;
         float3 tri = n.y > 0 ? lerp(unity_AmbientEquator.rgb, unity_AmbientSky.rgb, n.y) : lerp(unity_AmbientEquator.rgb, unity_AmbientGround.rgb, -n.y);
         #ifndef CASTLEMIST_NO_LIGHT_VOLUMES
            float3 L0 = 0, L1r = 0, L1g = 0, L1b = 0;
            LV_LightVolumeRegularSH(data.worldPos, L0, L1r, L1g, L1b);
            LV_LightVolumeAdditiveSH(data.worldPos, L0, L1r, L1g, L1b);
            float3 P0 = 0, P1r = 0, P1g = 0, P1b = 0, lvSpec = 0;
            LV_PointLightVolumeSHSpecular(data.worldPos, n, data.worldViewDir, 0, 0.04, 3, P0, P1r, P1g, P1b, lvSpec);
            gi.indirect.diffuse = max(max(0, LightVolumeEvaluate(n, L0, L1r, L1g, L1b)), _GW2AmbientFloor * tri) + max(0, LightVolumeEvaluate(n, P0, P1r, P1g, P1b));
         #endif
      }
      #endif");
        }

        const string AfterLayers = @"
        // Castlemist: GW2 ground
        {
           half3 gwx = _GW2Modx.Sample(shared_linear_clamp_sampler, (d.worldSpacePosition.xz - _GW2ModxRect.xy) * _GW2ModxRect.zw).rgb;
           gwx = lerp(half3(0.5, 0.5, 0.5), gwx, _GW2ModxStrength);
           half gwl = dot(l.Albedo, half3(0.30, 0.59, 0.11));   // in linear light, as the baked ground
           l.Albedo = saturate(2 * gwx.r * (gwl + (l.Albedo - gwl) * (2 * gwx.g)));
           l.Smoothness = saturate(l.Smoothness * %SHINE% * _GW2Shine);
           o.Specular = _GW2Shininess.xxx;
           #if _PASSFORWARD
              float3 gwV = normalize(d.worldSpaceViewDir), gwN = normalize(TangentToWorldSpace(d, normalize(l.Normal)));
              half gww = saturate(saturate((gwx.g - 0.5) * 2) * saturate(1 - dot(gwN, gwV)) * _GW2WetStrength);
              half4 gwp = UNITY_SAMPLE_TEXCUBE_LOD(unity_SpecCube0, reflect(-gwV, gwN), 1);
              l.Albedo *= 1 - gww;
              l.Emission += DecodeHDR(gwp, unity_SpecCube0_HDR) * gww;
           #endif
        }";

        public override void OnPostGeneration(ref StringBuilder sb, string[] features, string name, string baseName = null, MicroSplatShaderGUI.MicroSplatCompiler.AuxShader auxShader = null)
        {
            if (!features.Contains(Keyword)) return;
            sb.Replace("DoDebugOutput(l);", "DoDebugOutput(l);" + AfterLayers.Replace("%SHINE%", ShineScale.ToString(System.Globalization.CultureInfo.InvariantCulture)));
            if (LightVolumesInclude() == null) return;
            foreach (string lit in new[] { "LightingStandardSpecular", "LightingLambert", "LightingBlinnPhong", "LightingStandard" })
                sb.Replace(lit + "_GI(o, giInput, gi);", lit + "_GI(o, giInput, gi);\n                #if _PASSFORWARD\n                GW2GroundAmbient(o.Normal, giInput, gi);\n                #endif");
        }

        static string Mark() { return "// Castlemist ground " + Revision + ", light: " + (LightVolumesInclude() ?? "Unity's"); }

        /// The shader at @p path was written by this version of the module, with the Light Volumes file where it is now.
        public static bool UpToDate(string path) { return System.IO.File.Exists(path) && System.IO.File.ReadAllText(path).Contains(Mark()); }

        /// Castlemist's Light Volumes include, wherever the package sits; null when it is not found.
        public static string LightVolumesInclude()
        {
            foreach (string g in AssetDatabase.FindAssets("CastlemistLightVolumes"))
            {
                string p = AssetDatabase.GUIDToAssetPath(g);
                if (p.EndsWith("/CastlemistLightVolumes.cginc", StringComparison.Ordinal)) return p;
            }
            return null;
        }

        public override void ComputeSampleCounts(string[] features, ref int arraySampleCount, ref int textureSampleCount, ref int maxSamples, ref int tessellationSamples, ref int depTexReadLevel)
        {
            if (features.Contains(Keyword)) textureSampleCount += 2;
        }
    }
}
