// GW2Water (2026-10-25): the map's water as ONE plane on ONE Castlemist/GW2 Water material (its
// header has the formulas) when the export carries the preset's surface (manifest water.material).
// The cells' water bakes (rgb the colour by depth, a the depth) are stitched into one map-wide
// texture, Materials/water/WaterDepth.png, over the bounding rect of the cells that have one; the
// shader looks it up by world position (_MapRect), so there is no per-cell material and no seam.
// Past the rect the texture clamps to its edge; texels no cell covers are the deep colour (open sea).
// "GW2 Water Plane" spans the rect plus PlaneMargin map units at water.z; the cells' own Water
// renderers are switched off (kept). The bump is textures[BumpTextureIndex]; angles in
// degrees, tile unit and speed as the game's (gw2-proofs-maps.md §1), strength castlemist's look.
// 2026-11-04: the shader refracts the scene behind and colours by the scene depth; this also sets
// the preset's shallow / deep colours, depthAttenuation, distortAmount and pattern (textures[2]).
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static class GW2Water
    {
        public const int BumpTextureIndex = 1;      // AMAT 187551's ssBump0 (world_prep.h)
        public const float BumpStrengthScale = 0.007f;   // 2026-10-25: 0.02 (the Map Window's) read choppy
        /// 2026-11-04: strength = bumpAmount x bumpScale x this when the preset has a bumpScale (Lion's
        /// Arch 73.1 x 0.184, Clocktower 150 x 0.044: both calm, as in game); unit UNPROVEN, a look.
        public const float BumpScaledStrength = 0.011f;
        public const float MaxBumpStrength = 0.25f;
        /// depthAttenuation -> the seabed's e-fold length in metres (Lion's Arch 12 -> 3 m); UNPROVEN, a look.
        public const float DepthScale = 0.25f;
        /// distortAmount -> the screen offset per bump unit (Lion's Arch 0.01 -> 0.04); UNPROVEN, a look.
        public const float DistortScale = 4f;
        public const int PatternTextureIndex = 2;   // AMAT 187551's ssPattern0 (gw2-world-materials.md §6)
        /// 2026-11-20 (Janthir Syntri, the user: no surf washing over the sand near the shore): the shore wash. AMAT 187551
        /// samples ssChurnLow0 (textures[3]) and ssChurnHigh0 (textures[4]); the wash's foam lines read [4], else [3].
        public const int ChurnHighTextureIndex = 4, ChurnLowTextureIndex = 3;
        /// The band's water depth = foamDepthAttenuation x depthAttenuation map units x this (Syntri 0.9 x 15 -> 0.34 m).
        /// UNPROVEN, a look: what foamDepthAttenuation scales in the client was not read.
        public const float ShoreBandScale = 1f;
        public const float ShoreLineSpacing = 0.12f;   // metres of water depth between foam lines; UNPROVEN, a look
        public const float ShoreLineRate = 0.3f;       // lines per second; UNPROVEN, a look
        public const float SpeedScale = 0.02f;   // see GW2 Water's header
        public const int MaxSize = 4096;            // the stitched texture's longest side
        public const float PlaneMargin = 40000f;    // map units past the cells: the sea to the horizon
        public const string PlaneName = "GW2 Water Plane";

        /// Builds the plane, texture and material under @p mapRoot; returns 1, or 0 when not built.
        public static int Apply(GameObject mapRoot, WorldManifest m, string root, float unityScale, List<string> warnings)
        {
            int made = Build(mapRoot, m, root, unityScale, warnings);
            string other = MochieWater.Keep(mapRoot, m, root);
            if (other != null && !string.IsNullOrEmpty(mapRoot.scene.path)) warnings.Add(other);   // a new import reports it once its scene is saved
            return made;
        }

        static int Build(GameObject mapRoot, WorldManifest m, string root, float unityScale, List<string> warnings)
        {
            if (m.Water == null || !m.Water.HasMaterial) return 0;
            Shader shader = Shader.Find("Castlemist/GW2 Water");
            if (shader == null) { warnings.Add("water: Castlemist/GW2 Water is not compiled"); return 0; }

            // The cells with a bake, and their rect.
            var cells = new List<WorldManifest.CellEntry>();
            double x0 = double.MaxValue, y0 = double.MaxValue, x1 = double.MinValue, y1 = double.MinValue, density = 0;
            foreach (WorldManifest.CellEntry c in m.Cells)
            {
                if (c.WaterTexture == null || c.Rect == null) continue;
                var tex = Readable(root + "/" + c.WaterTexture);
                if (tex == null) continue;
                cells.Add(c);
                x0 = System.Math.Min(x0, c.Rect[0]); y0 = System.Math.Min(y0, c.Rect[1]);
                x1 = System.Math.Max(x1, c.Rect[2]); y1 = System.Math.Max(y1, c.Rect[3]);
                density = System.Math.Max(density, tex.width / System.Math.Max(c.Rect[2] - c.Rect[0], 1));
            }
            if (cells.Count == 0)
            {
                warnings.Add("water: no cell water bake: no water plane");
                warnings.Add(Surfaces(mapRoot, m, root));   // WP09: raised pools / rivers do not need the sea
                warnings.Add(GW2Rivers.Build(mapRoot, m, root));   // Issue 7: the rive rivers
                return 0;
            }
            double k = System.Math.Min(density, MaxSize / System.Math.Max(x1 - x0, y1 - y0));
            int W = Mathf.Clamp((int)System.Math.Ceiling((x1 - x0) * k), 16, MaxSize), H = Mathf.Clamp((int)System.Math.Ceiling((y1 - y0) * k), 16, MaxSize);

            // Stitch: row 0 south, as the shader's v = (y - y0) / (y1 - y0).
            var px = new Color[W * H];
            Color deep = m.Water.Deep != null ? new Color((float)m.Water.Deep[0], (float)m.Water.Deep[1], (float)m.Water.Deep[2], 1f) : new Color(0.05f, 0.2f, 0.25f, 1f);
            for (int i = 0; i < px.Length; ++i) px[i] = deep;
            foreach (WorldManifest.CellEntry c in cells)
            {
                var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(root + "/" + c.WaterTexture);
                int i0 = Mathf.Clamp((int)((c.Rect[0] - x0) / (x1 - x0) * W), 0, W), i1 = Mathf.Clamp((int)System.Math.Ceiling((c.Rect[2] - x0) / (x1 - x0) * W), 0, W);
                int j0 = Mathf.Clamp((int)((c.Rect[1] - y0) / (y1 - y0) * H), 0, H), j1 = Mathf.Clamp((int)System.Math.Ceiling((c.Rect[3] - y0) / (y1 - y0) * H), 0, H);
                for (int j = j0; j < j1; ++j)
                {
                    double y = y0 + (j + 0.5) / H * (y1 - y0);
                    float v = (float)((y - c.Rect[1]) / (c.Rect[3] - c.Rect[1]));
                    if (v < 0 || v > 1) continue;
                    for (int i = i0; i < i1; ++i)
                    {
                        double x = x0 + (i + 0.5) / W * (x1 - x0);
                        float u = (float)((x - c.Rect[0]) / (c.Rect[2] - c.Rect[0]));
                        if (u < 0 || u > 1) continue;
                        px[j * W + i] = tex.GetPixelBilinear(u, v);
                    }
                }
            }
            if (!AssetDatabase.IsValidFolder(root + "/Materials/water")) AssetDatabase.CreateFolder(root + "/Materials", "water");
            string texPath = root + "/Materials/water/WaterDepth.png";
            var atlas = new Texture2D(W, H, TextureFormat.RGBA32, false);
            atlas.SetPixels(px);
            File.WriteAllBytes(texPath, atlas.EncodeToPNG());
            Object.DestroyImmediate(atlas);
            AssetDatabase.ImportAsset(texPath);
            if (AssetImporter.GetAtPath(texPath) is TextureImporter ati)
            {
                ati.wrapMode = TextureWrapMode.Clamp;
                ati.textureCompression = TextureImporterCompression.CompressedHQ;
                ati.maxTextureSize = MaxSize;
                ati.SaveAndReimport();
            }

            // The material.
            string matPath = root + "/Materials/water/GW2_Water.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            if (mat == null) { mat = new Material(shader) { name = "GW2_Water" }; AssetDatabase.CreateAsset(mat, matPath); }
            mat.shader = shader;
            mat.SetTexture("_MainTex", AssetDatabase.LoadAssetAtPath<Texture2D>(texPath));
            mat.SetVector("_MapRect", new Vector4((float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0)));
            ApplyPreset(mat, m, root, unityScale, warnings);

            // The per-cell materials of the first version (<cell>_gw2.mat) go.
            foreach (string g in AssetDatabase.FindAssets("t:Material", new[] { root + "/Materials/water" }))
            {
                string p = AssetDatabase.GUIDToAssetPath(g);
                if (p.EndsWith("_gw2.mat")) AssetDatabase.DeleteAsset(p);
            }

            // The plane (map units, Unity axes, under the scaled root), and the cells' planes off.
            Transform old = mapRoot.transform.Find(PlaneName);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            float h = -(float)m.Water.Z;   // map z is down
            float ax = (float)x0 - PlaneMargin, bx = (float)x1 + PlaneMargin, ay = (float)y0 - PlaneMargin, by = (float)y1 + PlaneMargin;
            var mesh = new Mesh { name = "GW2 Water Plane" };
            mesh.vertices = new[] { new Vector3(ax, h, ay), new Vector3(ax, h, by), new Vector3(bx, h, ay), new Vector3(bx, h, by) };
            mesh.uv = new[] { Vector2.zero, Vector2.up, Vector2.right, Vector2.one };
            mesh.triangles = new[] { 0, 1, 2, 2, 1, 3 };
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            string meshPath = root + "/Materials/water/GW2_WaterPlane.asset";
            if (AssetDatabase.LoadAssetAtPath<Mesh>(meshPath) != null) AssetDatabase.DeleteAsset(meshPath);
            AssetDatabase.CreateAsset(mesh, meshPath);
            var go = new GameObject(PlaneName);
            go.transform.SetParent(mapRoot.transform, false);
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            var mr = go.AddComponent<MeshRenderer>();
            mr.sharedMaterial = mat;
            mr.shadowCastingMode = ShadowCastingMode.Off;
            mr.receiveShadows = false;
            mr.lightProbeUsage = LightProbeUsage.Off;
            GameObjectUtility.SetStaticEditorFlags(go, 0);   // no BatchingStatic: GPU instancing (2026-11-10)
            int off = 0;
            foreach (WorldManifest.CellEntry c in m.Cells)
            {
                Transform w = mapRoot.transform.Find("Cell_" + c.Id + "/Water");
                var wr = w != null ? w.GetComponent<MeshRenderer>() : null;
                if (wr != null && wr.enabled) { wr.enabled = false; ++off; }
            }
            warnings.Add("water: one GW2 Water plane over " + cells.Count + " cell bake(s) (" + W + "x" + H + "); " + off + " cell water renderer(s) switched off");
            warnings.Add(GW2Clouds.SeaFade());   // 2026-11-20: low cloud layers no longer sheet over the water
            warnings.Add(Surfaces(mapRoot, m, root));
            warnings.Add(GW2Rivers.Build(mapRoot, m, root));   // Issue 7: the rive rivers, after the plane (their material copies its look)
            return 1;
        }

        /// The water preset's look on @p mat (bump, pattern, colours, castlemist's looks, the haze, the queue): everything but the
        /// sea's depth bake (_MainTex / _MapRect). WP09: shared by the sea plane and the raised surfaces.
        static void ApplyPreset(Material mat, WorldManifest m, string root, float unityScale, List<string> warnings)
        {
            // The bump.
            string bumpPath = BumpTextureIndex < m.Water.Textures.Count ? m.Water.Textures[BumpTextureIndex] : null;
            Texture2D bump = bumpPath != null ? AssetDatabase.LoadAssetAtPath<Texture2D>(root + "/" + bumpPath) : null;
            if (bump != null && AssetImporter.GetAtPath(root + "/" + bumpPath) is TextureImporter bti &&
                (bti.sRGBTexture || bti.wrapMode != TextureWrapMode.Repeat))
            {
                bti.sRGBTexture = false;   // the xy are a normal, read raw
                bti.wrapMode = TextureWrapMode.Repeat;
                bti.SaveAndReimport();
            }
            if (bump == null) warnings.Add("water: no bump texture (textures[" + BumpTextureIndex + "]): flat water");
            string patPath = PatternTextureIndex < m.Water.Textures.Count ? m.Water.Textures[PatternTextureIndex] : null;
            Texture2D pattern = patPath != null ? AssetDatabase.LoadAssetAtPath<Texture2D>(root + "/" + patPath) : null;
            if (pattern != null && AssetImporter.GetAtPath(root + "/" + patPath) is TextureImporter pti && pti.wrapMode != TextureWrapMode.Repeat)
            {
                pti.wrapMode = TextureWrapMode.Repeat;
                pti.SaveAndReimport();
            }

            mat.SetTexture("_BumpTex", bump);
            mat.SetVector("_BumpTile", V2(m.Water.BumpTile, 5, 13.6));
            mat.SetVector("_BumpSpeed", V2(m.Water.BumpSpeed, 1.3, 0.64));
            mat.SetVector("_BumpAngle", V2(m.Water.BumpAngle, 0, 0));
            mat.SetFloat("_BumpAmount", bump != null ? BumpStrength(m.Water) : 0f);
            mat.SetColor("_Shallow", Rgb(m.Water.Shallow, new Color(0.38f, 0.64f, 0.73f)));
            mat.SetColor("_Deep", Rgb(m.Water.Deep, new Color(0.05f, 0.2f, 0.25f)));
            mat.SetFloat("_DepthAtten", m.Water.DepthAttenuation > 0 ? (float)m.Water.DepthAttenuation * DepthScale : 3f);
            mat.SetFloat("_Distort", (float)m.Water.DistortAmount * DistortScale);
            mat.SetTexture("_PatternTex", pattern);
            bool pat = pattern != null && m.Water.PatternColor != null && m.Water.PatternColor[3] > 0;
            mat.SetFloat("_UsePattern", pat ? 1f : 0f);
            if (pat) mat.SetColor("_PatternColor", new Color((float)m.Water.PatternColor[0], (float)m.Water.PatternColor[1], (float)m.Water.PatternColor[2], (float)m.Water.PatternColor[3]));
            mat.SetVector("_PatternParams", new Vector4((float)m.Water.PatternTile, (float)m.Water.PatternSpeed, (float)m.Water.PatternAngle, Mathf.Clamp01((float)m.Water.PatternEdge)));
            Shore(mat, m, root, unityScale, warnings);
            mat.SetFloat("_UnityScale", unityScale);
            mat.SetFloat("_TileUnit", (float)m.Water.TileUnit);
            mat.SetFloat("_SpeedScale", SpeedScale);
            mat.SetFloat("_Fresnel", (float)m.Water.Fresnel);
            // castlemist's looks (2026-11-04), set every run so a refresh replaces the first version's
            mat.SetFloat("_Reflection", 0.8f);
            mat.SetFloat("_SpecPower", 256f);
            mat.SetFloat("_SpecStrength", 1f);
            mat.SetFloat("_EdgeFade", 0.3f);
            mat.SetFloat("_UseSceneDepth", 1f);
            // The haze volume's values (see GW2 Water's header): the water fogs itself.
            var haze = HazeCopy.HazeOf(root, m.MapFileId);
            HazeCopy.CopyTo(mat, haze);
            // after the haze volume (Transparent-216): it fogs itself; before the distort surfaces (2900, CastlemistMaterials):
            // they share one grab taken at the first distort draw, and at the same queue a distort nearer the camera than the
            // water drew first and pasted a water-less scene over it (2026-11-10, the user: the ley lines' distortion
            // "over-rendering the water")
            mat.renderQueue = (int)RenderQueue.Transparent - 150;
            EditorUtility.SetDirty(mat);
        }

        /// 2026-11-20: the shore wash (GW2 Water's header, "shore"): on only when the preset has a churn texture and a foam
        /// colour with alpha, so presets without foam render as before.
        static void Shore(Material mat, WorldManifest m, string root, float unityScale, List<string> warnings)
        {
            Texture2D churn = null;
            foreach (int k in new[] { ChurnHighTextureIndex, ChurnLowTextureIndex })
            {
                string path = k < m.Water.Textures.Count ? m.Water.Textures[k] : null;
                churn = path != null ? AssetDatabase.LoadAssetAtPath<Texture2D>(root + "/" + path) : null;
                if (churn == null) continue;
                if (AssetImporter.GetAtPath(root + "/" + path) is TextureImporter cti && cti.wrapMode != TextureWrapMode.Repeat)
                {
                    cti.wrapMode = TextureWrapMode.Repeat;
                    cti.SaveAndReimport();
                }
                break;
            }
            double[] f0 = m.Water.FoamColor0, f1 = m.Water.FoamColor1;
            bool on = churn != null && ((f0 != null && f0[3] > 0) || (f1 != null && f1[3] > 0));
            mat.SetFloat("_UseShore", on ? 1f : 0f);
            mat.SetTexture("_ShoreTex", churn);
            mat.SetColor("_ShoreColor0", f0 != null ? new Color((float)f0[0], (float)f0[1], (float)f0[2], (float)f0[3]) : new Color(1, 1, 1, 0));
            mat.SetColor("_ShoreColor1", f1 != null ? new Color((float)f1[0], (float)f1[1], (float)f1[2], (float)f1[3]) : new Color(1, 1, 1, 0));
            float atten = m.Water.DepthAttenuation > 0 ? (float)m.Water.DepthAttenuation : 15f;   // map units
            float band = m.Water.FoamDepthAttenuation > 0 ? (float)m.Water.FoamDepthAttenuation * atten * unityScale * ShoreBandScale : 0.5f;
            mat.SetVector("_ShoreBand", new Vector4(band, ShoreLineSpacing, ShoreLineRate, atten * unityScale));
            if (!on) warnings.Add("water: no shore wash (the preset has no churn texture or no foam colour)");
        }

        [MenuItem("Castlemist/Water Look (in place)")]
        static void LookMenu()
        {
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            string root = System.IO.Path.GetDirectoryName(scene.path)?.Replace(System.IO.Path.DirectorySeparatorChar, '/');
            Debug.Log("CASTLEMIST " + LookInPlace(root));
        }

        /// 2026-11-20: the water preset re-applied to the open scene's sea material (GW2_Water.mat) and the raised surfaces'
        /// copy (GW2_WaterSurface.mat), without rebuilding the plane, its depth bake or the surfaces' meshes.
        public static string LookInPlace(string root)
        {
            if (string.IsNullOrEmpty(root) || !System.IO.File.Exists(root + "/manifest.json")) return "water look: the open scene is not in a castlemist export folder";
            var m = WorldManifest.Parse(System.IO.File.ReadAllText(root + "/manifest.json"));
            if (m.Water == null || !m.Water.HasMaterial) return "water look: the export has no water preset (water.material)";
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            GameObject mapRoot = scene.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "water look: no GW2_" + m.MapFileId + " root";
            var warnings = new List<string>();
            int n = 0;
            Transform plane = mapRoot.transform.Find(PlaneName);
            Material sea = plane != null ? plane.GetComponent<MeshRenderer>()?.sharedMaterial : null;
            if (sea != null && sea.shader != null && sea.shader.name == "Castlemist/GW2 Water") { ApplyPreset(sea, m, root, mapRoot.transform.lossyScale.x, warnings); ++n; }
            var surf = AssetDatabase.LoadAssetAtPath<Material>(root + "/Materials/water/GW2_WaterSurface.mat");
            if (surf != null)
            {
                if (sea != null) { surf.CopyPropertiesFromMaterial(sea); surf.renderQueue = sea.renderQueue; }
                else ApplyPreset(surf, m, root, mapRoot.transform.lossyScale.x, warnings);
                EditorUtility.SetDirty(surf);
                ++n;
            }
            AssetDatabase.SaveAssets();
            return "water look: " + n + " material(s) updated" + (warnings.Count > 0 ? "; " + string.Join("; ", warnings) : "");
        }

        public const string SurfacePrefix = "GW2 Water Surface ";

        [MenuItem("Castlemist/Water Surfaces (in place)")]
        static void SurfacesMenu()
        {
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            string root = System.IO.Path.GetDirectoryName(scene.path)?.Replace(System.IO.Path.DirectorySeparatorChar, '/');
            Debug.Log("CASTLEMIST " + SurfacesInPlace(root));
        }

        /// The open scene's export (manifest water.surfaces) applied in place.
        public static string SurfacesInPlace(string root)
        {
            if (string.IsNullOrEmpty(root) || !System.IO.File.Exists(root + "/manifest.json")) return "water surfaces: the open scene is not in a castlemist export folder";
            var m = WorldManifest.Parse(System.IO.File.ReadAllText(root + "/manifest.json"));
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            GameObject mapRoot = scene.GetRootGameObjects().FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "water surfaces: no GW2_" + m.MapFileId + " root";
            string r = Surfaces(mapRoot, m, root);
            MochieWater.Keep(mapRoot, m, root);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            return r;
        }

        /// 2026-11-11 (Comosus Isle's hillside pools, the user: "there's supposed to be water here"): each `watr` water
        /// surface (manifest water.surfaces) as flat water at its z over its outline, with the water plane's material,
        /// under the map root (map units: (x, -z, y) like the plane). UNPROVEN that the game draws them so.
        public static string Surfaces(GameObject mapRoot, WorldManifest m, string root)
        {
            foreach (Transform t in mapRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(SurfacePrefix)).ToList()) Object.DestroyImmediate(t.gameObject);
            if (m.Water == null || m.Water.Surfaces.Count == 0) return "water surfaces: none stored";
            Transform plane = mapRoot.transform.Find(PlaneName);
            Material mat = SurfaceMaterial(mapRoot, m, root, plane, out string matNote);
            if (mat == null) return "water surfaces: " + m.Water.Surfaces.Count + " stored, none drawn: " + matNote;
            int made = 0;
            var dropped = new List<string>();
            for (int i = 0; i < m.Water.Surfaces.Count; ++i)
            {
                WorldManifest.WaterSurface sf = m.Water.Surfaces[i];
                var poly = new List<Vector2>();
                for (int k = 0; k + 1 < sf.Points.Length; k += 2) poly.Add(new Vector2((float)sf.Points[k], (float)sf.Points[k + 1]));
                if (poly.Count < 3) { dropped.Add(i + " (outline of " + poly.Count + " point(s))"); continue; }
                float h = -(float)sf.Z;
                var verts = new List<Vector3>(); var tris = new List<int>();
                if (!WetGrid(mapRoot.transform, plane, poly, h, verts, tris))
                    foreach (List<Vector2> piece in SceneSetup.ConvexPieces(poly))
                    {
                        int b = verts.Count;
                        foreach (Vector2 p in piece) verts.Add(new Vector3(p.x, h, p.y));
                        for (int k = 1; k + 1 < piece.Count; ++k) { tris.Add(b); tris.Add(b + k); tris.Add(b + k + 1); }
                    }
                if (tris.Count == 0) { dropped.Add(i + " (no wet ground under z " + sf.Z.ToString("F0") + ")"); continue; }
                var mesh = new Mesh { name = "GW2 Water Surface " + i };
                mesh.SetVertices(verts);
                mesh.SetUVs(0, verts.Select(v => new Vector2(v.x, v.z)).ToList());
                mesh.SetTriangles(tris, 0);
                mesh.RecalculateNormals();
                if (mesh.normals.Length > 0 && mesh.normals[0].y < 0) { tris.Reverse(); mesh.SetTriangles(tris, 0); mesh.RecalculateNormals(); }
                mesh.RecalculateBounds();
                string meshPath = root + "/Materials/water/GW2_WaterSurface" + i + ".asset";
                if (AssetDatabase.LoadAssetAtPath<Mesh>(meshPath) != null) AssetDatabase.DeleteAsset(meshPath);
                AssetDatabase.CreateAsset(mesh, meshPath);
                var go = new GameObject(SurfacePrefix + i);
                go.transform.SetParent(mapRoot.transform, false);
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                var mr = go.AddComponent<MeshRenderer>();
                mr.sharedMaterial = mat;
                mr.shadowCastingMode = ShadowCastingMode.Off;
                mr.receiveShadows = false;
                mr.lightProbeUsage = LightProbeUsage.Off;
                GameObjectUtility.SetStaticEditorFlags(go, 0);
                ++made;
            }
            return "water surfaces: " + made + " of " + m.Water.Surfaces.Count + " drawn as flat water on " + mat.name + " (" + matNote + ")" +
                   (dropped.Count > 0 ? "; dropped: " + string.Join(", ", dropped) : "");
        }

        /// WP09: the raised surfaces' own material, Materials/water/GW2_WaterSurface.mat: the sea plane's material copied when
        /// there is one (the look the surfaces had before), else the water preset without a sea depth bake: GW2 Water then
        /// colours by the camera depth texture; where there is none (_UdonGW2NoDepth, no shadowed light) its fallback reads
        /// the default white _MainTex (a = 1), T = 0, so the surface draws in the opaque deep colour. Null, with @p note
        /// saying why, when neither is possible.
        internal static Material SurfaceMaterial(GameObject mapRoot, WorldManifest m, string root, Transform plane, out string note)
        {
            Material sea = plane != null ? plane.GetComponent<MeshRenderer>()?.sharedMaterial : null;
            Shader shader = Shader.Find("Castlemist/GW2 Water");
            if (sea == null && (shader == null || !m.Water.HasMaterial))
            {
                note = shader == null ? "Castlemist/GW2 Water is not compiled" : "the export has no water preset (water.material)";
                return null;
            }
            if (!AssetDatabase.IsValidFolder(root + "/Materials")) AssetDatabase.CreateFolder(root, "Materials");
            if (!AssetDatabase.IsValidFolder(root + "/Materials/water")) AssetDatabase.CreateFolder(root + "/Materials", "water");
            string path = root + "/Materials/water/GW2_WaterSurface.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(sea != null ? sea.shader : shader) { name = "GW2_WaterSurface", enableInstancing = true }; AssetDatabase.CreateAsset(mat, path); }
            if (sea != null)
            {
                mat.shader = sea.shader;
                mat.CopyPropertiesFromMaterial(sea);
                mat.renderQueue = sea.renderQueue;
                note = "the sea plane's look";
            }
            else
            {
                mat.shader = shader;
                ApplyPreset(mat, m, root, mapRoot.transform.lossyScale.x, new List<string>());
                mat.SetTexture("_MainTex", null);
                note = "the water preset, no sea bake";
            }
            mat.enableInstancing = true;
            EditorUtility.SetDirty(mat);
            return mat;
        }

        public const float WetCell = 2f;      // metres
        public const float SeaMargin = 1f;    // metres above the sea plane where a raised surface stops (GW2Rivers too)

        /// 2026-11-11 (Hearth's Glow's river, the user: "there is an entire river missing"): a surface's outline can be coarse
        /// (Hearth's Glow: 10 points over the whole map, out over the sea), so the surface is laid as a grid of WetCell m
        /// cells inside the outline, keeping a cell only where the terrain under it is below the water (a corner or its
        /// centre) and its centre's ground is more than SeaMargin above the sea plane (no sheet 13 m over the ocean).
        /// False when the scene has no terrain to test against (the caller lays the whole outline).
        static bool WetGrid(Transform mapRoot, Transform plane, List<Vector2> poly, float h, List<Vector3> verts, List<int> tris)
        {
            Terrain[] ts = Terrain.activeTerrains;
            if (ts.Length == 0) return false;
            float scale = mapRoot.lossyScale.x;
            if (!(scale > 0)) return false;
            float seaY = plane != null ? plane.position.y : float.NegativeInfinity;
            float waterY = mapRoot.TransformPoint(new Vector3(0, h, 0)).y;
            float step = WetCell / scale;
            float minX = poly.Min(p => p.x), maxX = poly.Max(p => p.x), minY = poly.Min(p => p.y), maxY = poly.Max(p => p.y);
            int nx = Mathf.CeilToInt((maxX - minX) / step), ny = Mathf.CeilToInt((maxY - minY) / step);
            float Ground(float x, float y)
            {
                Vector3 w = mapRoot.TransformPoint(new Vector3(x, h, y));
                foreach (Terrain t in ts)
                {
                    Vector3 o = t.transform.position, s = t.terrainData.size;
                    if (w.x >= o.x && w.x <= o.x + s.x && w.z >= o.z && w.z <= o.z + s.z) return t.SampleHeight(w) + o.y;
                }
                return float.PositiveInfinity;   // no terrain: dry
            }
            var corner = new float[nx + 1, ny + 1];
            for (int i = 0; i <= nx; ++i) for (int j = 0; j <= ny; ++j) corner[i, j] = Ground(minX + i * step, minY + j * step);
            var index = new Dictionary<int, int>();
            int V(int i, int j)
            {
                int key = i * (ny + 1) + j;
                if (!index.TryGetValue(key, out int v)) { v = verts.Count; index[key] = v; verts.Add(new Vector3(minX + i * step, h, minY + j * step)); }
                return v;
            }
            for (int i = 0; i < nx; ++i)
                for (int j = 0; j < ny; ++j)
                {
                    float cx = minX + (i + 0.5f) * step, cy = minY + (j + 0.5f) * step;
                    if (!Inside(poly, cx, cy)) continue;
                    float c = Ground(cx, cy);
                    if (c <= seaY + SeaMargin) continue;
                    float low = Mathf.Min(c, Mathf.Min(Mathf.Min(corner[i, j], corner[i + 1, j]), Mathf.Min(corner[i, j + 1], corner[i + 1, j + 1])));
                    if (low >= waterY) continue;
                    int a = V(i, j), b = V(i + 1, j), d = V(i + 1, j + 1), e = V(i, j + 1);
                    tris.Add(a); tris.Add(e); tris.Add(d); tris.Add(a); tris.Add(d); tris.Add(b);
                }
            return true;
        }

        static bool Inside(List<Vector2> poly, float x, float y)
        {
            bool inside = false;
            for (int i = 0, j = poly.Count - 1; i < poly.Count; j = i++)
                if ((poly[i].y > y) != (poly[j].y > y) && x < (poly[j].x - poly[i].x) * (y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) inside = !inside;
            return inside;
        }

        /// The texture at @p path, made CPU-readable (reimported when it was not).
        static Texture2D Readable(string path)
        {
            if (!(AssetImporter.GetAtPath(path) is TextureImporter ti)) return null;
            if (!ti.isReadable) { ti.isReadable = true; ti.SaveAndReimport(); }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        }

        /// The bump normal's xy gain (see BumpScaledStrength), capped: GW2's water reads calm.
        public static float BumpStrength(WorldManifest.WaterEntry w)
        {
            double s = w.BumpScale != null && w.BumpScale[0] > 0 ? w.BumpAmount * w.BumpScale[0] * BumpScaledStrength : w.BumpAmount * BumpStrengthScale;
            return Mathf.Min((float)s, MaxBumpStrength);
        }

        static Color Rgb(double[] v, Color fallback)
        {
            return v != null && v.Length >= 3 ? new Color((float)v[0], (float)v[1], (float)v[2], 1f) : fallback;
        }

        static Vector4 V2(double[] v, double a, double b)
        {
            return v != null && v.Length >= 2 ? new Vector4((float)v[0], (float)v[1], 0, 0) : new Vector4((float)a, (float)b, 0, 0);
        }
    }
}
