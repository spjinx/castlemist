// A map's stars as a live dome (environment.stars; docs/research/gw2-sky.md §8), drawn by Castlemist/GW2 Stars.
// Only for an export made with 3D stars on (Castlemist: File > 3D Stars in Map Exports; gw2dat_cli world-export
// --stars-3d): its baked sky has no stars. Without environment.stars nothing is built and an older dome goes,
// because the stars are then in the baked sky: never both.
// One mesh holds a quad per star, as the client builds it (0x140c6ee10, §8.3): the star's centre
//   c = (cos e1 cos e0, -cos e1 sin e0, -sin e1), eL = (sin e0, cos e0, 0), eD = (sin e1 cos e0, -sin e1 sin e0, cos e1)
// and corners normalize(R c +- hu eL +- hv eD) R, hu = 2500 S (u1 - u0), hv = 2500 S (v1 - v0), R = 0.5 F0. The star
// file has no distances: every star is on this one dome, which the shader keeps around the camera.
// The object sits under the map root at identity, so its matrix is the map frame; not static, never culled.
//
// 2026-12-29.

using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using static Castlemist.GW2Clouds;

namespace Castlemist
{
    public static class GW2Stars
    {
        public const string GroupName = "GW2 Stars";
        public const string ShaderName = "Castlemist/GW2 Stars";

        /// Builds the dome of @p manifest (the whole manifest.json) under @p mapRoot, replacing an earlier one.
        /// @p path maps an export path to its asset path; mesh and material go to @p assetFolder (updated in
        /// place). Returns the stars built.
        public static int Build(GameObject mapRoot, Dictionary<string, object> manifest, Func<string, string> path,
                                string assetFolder, float unityScale, List<string> warnings)
        {
            Transform old = mapRoot.transform.Find(GroupName);
            if (old != null) UnityEngine.Object.DestroyImmediate(old.gameObject);
            var env = Dict(manifest, "environment");
            var S = Dict(env, "stars");
            if (S == null) return 0;
            Shader shader = Shader.Find(ShaderName);
            if (shader == null) { warnings.Add("stars: no " + ShaderName + " shader: not built, and the baked sky has none"); return 0; }
            string file = Str(S, "file"), tex = Str(S, "texture");
            Texture2D atlas = tex != null ? Atlas(path(tex)) : null;
            if (file == null || !File.Exists(path(file)) || atlas == null)
            {
                warnings.Add("stars: " + (atlas == null ? tex : file) + " not found: not built, and the baked sky has none");
                return 0;
            }
            var doc = MiniJson.Parse(File.ReadAllText(path(file))) as Dictionary<string, object>;
            float R = (float)Num(S, "radius", 12288);
            int count;
            Mesh mesh = BuildMesh(doc, R, out count);
            if (count == 0) { warnings.Add("stars: " + file + " has no stars to draw"); return 0; }

            EnsureFolder(assetFolder);
            mesh = SaveMesh(mesh, assetFolder + "/Stars.asset");
            string matPath = assetFolder + "/Stars.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            if (mat == null) { mat = new Material(shader); AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = shader;
            mat.SetTexture("_MainTex", atlas);
            var density = Arr(S, "density");
            mat.SetVector("_Density", new Vector4(At(density, 0, 0), At(density, 1, 0), 0, 0));
            var haze = Dict(env, "skyHaze") ?? new Dictionary<string, object>();
            double[] hb = Arr(haze, "bottom"), hf = Arr(haze, "falloff"), hd = Arr(haze, "density");
            mat.SetVector("_HazeDay", new Vector4(At(hb, 0, 0), At(hf, 0, 1), At(hd, 0, 0), 0));
            mat.SetVector("_HazeNight", new Vector4(At(hb, 1, 0), At(hf, 1, 1), At(hd, 1, 0), 0));
            // The sky picture the scene shows: "night" and "mode3" use the night values (§3).
            string mode = Dict(manifest, "sky") is Dictionary<string, object> sky ? Str(sky, "default") : null;
            mat.SetFloat("_DayWeight", mode == "night" || mode == "mode3" ? 0 : 1);
            mat.renderQueue = (int)RenderQueue.Transparent - 51;   // after the sky and the haze, before the sky cards
            EditorUtility.SetDirty(mat);

            var go = new GameObject(GroupName);
            go.transform.SetParent(mapRoot.transform, false);
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            var mr = go.AddComponent<MeshRenderer>();
            mr.sharedMaterial = mat;
            mr.shadowCastingMode = ShadowCastingMode.Off;
            mr.receiveShadows = false;
            mr.lightProbeUsage = LightProbeUsage.Off;
            mr.reflectionProbeUsage = ReflectionProbeUsage.Off;
            mr.allowOcclusionWhenDynamic = false;
            GameObjectUtility.SetStaticEditorFlags(go, 0);
            return count;
        }

        /// The dome's material, or null when the map has none (DayNight blends it with the sky).
        public static Material MaterialOf(GameObject mapRoot)
        {
            Transform t = mapRoot.transform.Find(GroupName);
            var r = t != null ? t.GetComponent<MeshRenderer>() : null;
            return r != null ? r.sharedMaterial : null;
        }

        static Dictionary<string, object> Dict(Dictionary<string, object> d, string k)
        {
            return d != null && d.TryGetValue(k, out object v) ? v as Dictionary<string, object> : null;
        }
        static float At(double[] a, int i, float def) { return a.Length > i ? (float)a[i] : def; }

        /// The atlas as stored: no sRGB, no mips (each star is a small rectangle beside others), no compression.
        static Texture2D Atlas(string path)
        {
            var ti = AssetImporter.GetAtPath(path) as TextureImporter;
            if (ti == null) return null;
            if (ti.sRGBTexture || ti.mipmapEnabled || ti.alphaIsTransparency || ti.wrapMode != TextureWrapMode.Clamp ||
                ti.textureCompression != TextureImporterCompression.Uncompressed)
            {
                ti.sRGBTexture = false;
                ti.mipmapEnabled = false;
                ti.alphaIsTransparency = false;
                ti.wrapMode = TextureWrapMode.Clamp;
                ti.textureCompression = TextureImporterCompression.Uncompressed;
                ti.SaveAndReimport();
            }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        }

        static Mesh BuildMesh(Dictionary<string, object> doc, float R, out int count)
        {
            count = 0;
            var verts = new List<Vector3>();
            var uvs = new List<Vector2>();
            var corners = new List<Vector4>();
            var cols = new List<Color32>();
            var tris = new List<int>();
            float S = doc != null ? (float)Num(doc, "scale", 0) : 0;
            var rows = doc != null && doc.TryGetValue("stars", out object so) ? so as List<object> : null;
            uint seed = 1337;   // the client's seed; its generator is not known, so the phases are castlemist's
            for (int i = 0; rows != null && i < rows.Count; ++i)
            {
                if (!(rows[i] is List<object> s) || s.Count < 6) continue;
                var v = new float[6];
                for (int k = 0; k < 6; ++k) v[k] = s[k] is double x ? (float)x : 0;
                float hu = 2500 * S * (v[3] - v[2]), hv = 2500 * S * (v[5] - v[4]);
                if (!(hu > 0) || !(hv > 0) || !(R > 0)) continue;
                float c0 = Mathf.Cos(v[0]), s0 = Mathf.Sin(v[0]), c1 = Mathf.Cos(v[1]), s1 = Mathf.Sin(v[1]);
                var c = new Vector3(c1 * c0, -c1 * s0, -s1);
                var eL = new Vector3(s0, c0, 0);
                var eD = new Vector3(s1 * c0, -s1 * s0, c1);
                // §8.4: rgb random; a = 128 rand (1 - min(500 S^2 du dv, 1)): big stars twinkle slower
                float slow = 1 - Mathf.Min(500 * S * S * (v[3] - v[2]) * (v[5] - v[4]), 1);
                var col = new Color32(Next(ref seed, 255), Next(ref seed, 255), Next(ref seed, 255), Next(ref seed, 128 * slow));
                int b = verts.Count;
                for (int k = 0; k < 4; ++k)
                {
                    float a = k < 2 ? 1 : -1, d = k % 2 == 1 ? 1 : -1;   // +a the u0 side, +d the v1 side
                    Vector3 p = (R * c + a * hu * eL + d * hv * eD).normalized * R;
                    Vector3 o = p - R * c;
                    verts.Add(p);
                    uvs.Add(new Vector2(a > 0 ? v[2] : v[3], d > 0 ? v[5] : v[4]));
                    corners.Add(new Vector4(o.x, o.y, o.z, Mathf.Min(hu, hv)));
                    cols.Add(col);
                }
                tris.AddRange(new[] { b, b + 1, b + 2, b + 2, b + 1, b + 3 });
                ++count;
            }
            var mesh = new Mesh { name = "GW2 Stars" };
            if (verts.Count > 65535) mesh.indexFormat = IndexFormat.UInt32;
            mesh.SetVertices(verts);
            mesh.SetUVs(0, uvs);
            mesh.SetUVs(1, corners);
            mesh.SetColors(cols);
            mesh.SetTriangles(tris, 0);
            mesh.bounds = new Bounds(Vector3.zero, Vector3.one * 1e8f);   // around the camera, wherever it is
            return mesh;
        }

        static byte Next(ref uint seed, float max)
        {
            seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
            return (byte)(seed / 4294967296.0 * max);
        }
    }
}
