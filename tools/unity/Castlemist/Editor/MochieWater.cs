// castlemist: the map's water on Mochie's water shader (Mochie/Water Pro, or the free Mochie/Water), when the project has
// it. Nothing here needs Mochie's code to compile: the shader is looked up by name, and its editor parts are called only
// when they are there. Castlemist's own water stays the default (GW2Water, GW2Rivers) and is always built first; this
// dresses it:
//   sea        its own object, "GW2 Water Sea (Mochie)", at the height of "GW2 Water Plane", whose picture is switched
//              off. The plane itself stays: the underwater switch reads its height. With Mochie Pro the sea gets Mochie's
//              ocean mesh, which moves with the camera and has real waves; the free shader's sea is flat.
//   surfaces   the raised pools and the rivers keep their meshes and only change material. The rivers share one flow
//              picture, drawn from the river meshes' own flow frame (GW2Rivers, uv1).
//   haze       Mochie's water does not know the map's haze, so a sheet that draws only the haze lies on each water
//              (Castlemist/GW2 Water Haze).
// The materials, Materials/water/Mochie_Sea.mat, _Pool.mat and _River.mat, are made once, from the map's water colours and
// the settings of a finished Janthir Syntri scene. After that they are the user's: no import or refresh changes them.
// Delete one to have it made again. The choice is kept in the scene ("GW2 Import Settings/water=Mochie"), so a refresh
// keeps it.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class MochieWater
    {
        public const string SeaName = "GW2 Water Sea (Mochie)", HazeName = "Water Haze";
        const string StampPrefix = "water=", Stamped = StampPrefix + "Mochie";
        /// As Castlemist's own water: after the haze volume, before the refracting glass that grabs the screen (GW2Water).
        public const int Queue = (int)RenderQueue.Transparent - 150;
        /// Metres of water that hide half of what is behind, per depthAttenuation: Syntri's 15 gives the 3 m its scene uses.
        public const float FogPerAttenuation = 0.2f, RiverFog = 4f;
        const int FlowSize = 1024;
        /// Metres the haze sheet lies above the sea (over its waves) and above still water.
        const float SeaLift = 1.5f, FlatLift = 0.02f;
        /// Mochie's ocean goes on this far around the camera (_OceanRadius).
        const float OceanRadius = 5000f;

        public static Shader Find()
        {
            Shader pro = Shader.Find("Mochie/Water Pro");
            return pro != null ? pro : Shader.Find("Mochie/Water");
        }

        /// The map is on Mochie's water.
        public static bool Uses(GameObject mapRoot)
        {
            Transform st = mapRoot != null ? mapRoot.transform.Find(WorldImporter.ImportSettingsName) : null;
            return st != null && st.Cast<Transform>().Any(c => c.name == Stamped);
        }

        public static void Stamp(GameObject mapRoot, bool on)
        {
            Transform st = WorldImporter.ImportSettings(mapRoot);
            foreach (Transform c in st.Cast<Transform>().Where(c => c.name.StartsWith(StampPrefix, StringComparison.Ordinal)).ToList()) Object.DestroyImmediate(c.gameObject);
            if (!on) return;
            var s = new GameObject(Stamped) { tag = "EditorOnly" };
            s.transform.SetParent(st, false);
        }

        [MenuItem("Castlemist/Water: Mochie (in place)", true)]
        static bool CanUse() { return Find() != null; }
        [MenuItem("Castlemist/Water: Mochie (in place)")]
        static void UseMenu() { Debug.Log("CASTLEMIST " + InPlace(true)); }

        [MenuItem("Castlemist/Water: Castlemist's Own (in place)", true)]
        static bool CanLeave() { return Find() != null; }
        [MenuItem("Castlemist/Water: Castlemist's Own (in place)")]
        static void LeaveMenu() { Debug.Log("CASTLEMIST " + InPlace(false)); }

        /// The open scene's water on Mochie's shader, or back on Castlemist's; one line of what was done.
        public static string InPlace(bool mochie)
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = string.IsNullOrEmpty(scene.path) ? null : Path.GetDirectoryName(scene.path).Replace('\\', '/');
            if (root == null || !File.Exists(root + "/manifest.json")) return "water: open the map's own scene first (the one in its export folder)";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "water: no GW2_" + m.MapFileId + " root in the open scene";
            string done;
            if (mochie)
            {
                if (Find() == null) return "water: Mochie's water shader is not in this project";
                Stamp(mapRoot, true);
                done = Keep(mapRoot, m, root) ?? "water: this map has no water";
            }
            else done = Remove(mapRoot, root);
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(scene);
            return done;
        }

        /// Puts Mochie's water on every water of a map that is on it (Uses); null when it is not, or has no water. Safe to run
        /// again: what is there stays, only new or rebuilt water is dressed.
        public static string Keep(GameObject mapRoot, WorldManifest m, string root)
        {
            if (m.Water == null || !Uses(mapRoot)) return null;
            Shader shader = Find();
            if (shader == null) { Remove(mapRoot, root); return "water: Mochie's water shader is not in this project: Castlemist's own water is used"; }
            Transform plane = mapRoot.transform.Find(GW2Water.PlaneName);
            List<MeshRenderer> pools = Water(mapRoot, GW2Water.SurfacePrefix), rivers = Water(mapRoot, GW2Rivers.Prefix);
            if (plane == null && pools.Count == 0 && rivers.Count == 0) return null;
            Folder(root + "/Materials/water");
            float unityScale = mapRoot.transform.lossyScale.x;
            string sea = plane != null ? Sea(mapRoot, plane, m, root, shader) : "no sea";
            if (plane != null) Sheet(mapRoot.transform.Find(SeaName).gameObject, Haze(root, m, "Sea", SeaLift), SeaSheet(mapRoot, plane, root));
            Material haze = pools.Count + rivers.Count > 0 ? Haze(root, m, "", FlatLift) : null;
            if (pools.Count > 0)
            {
                Material mat = Make(root, "Pool", m, shader, unityScale);
                foreach (MeshRenderer r in pools) { r.sharedMaterial = mat; Sheet(r.gameObject, haze, r.GetComponent<MeshFilter>().sharedMesh); }
            }
            if (rivers.Count > 0)
            {
                Material mat = Make(root, "River", m, shader, unityScale);
                Flow(mat, rivers, root);
                foreach (MeshRenderer r in rivers) { r.sharedMaterial = mat; Sheet(r.gameObject, haze, r.GetComponent<MeshFilter>().sharedMesh); }
            }
            return "water: on " + shader.name + ": " + sea + ", " + pools.Count + " pool(s), " + rivers.Count + " river(s)";
        }

        /// Back on Castlemist's own water. Mochie's materials stay in the folder, so coming back finds the user's settings.
        public static string Remove(GameObject mapRoot, string root)
        {
            Stamp(mapRoot, false);
            int n = 0;
            Transform sea = mapRoot.transform.Find(SeaName);
            if (sea != null) Object.DestroyImmediate(sea.gameObject);
            Transform plane = mapRoot.transform.Find(GW2Water.PlaneName);
            if (plane != null) { plane.GetComponent<MeshRenderer>().enabled = true; ++n; }
            foreach ((string prefix, string file) in new[] { (GW2Water.SurfacePrefix, "GW2_WaterSurface"), (GW2Rivers.Prefix, "GW2_River") })
            {
                var mat = AssetDatabase.LoadAssetAtPath<Material>(root + "/Materials/water/" + file + ".mat");
                foreach (MeshRenderer r in Water(mapRoot, prefix)) { if (mat != null) r.sharedMaterial = mat; Unsheet(r.transform); ++n; }
            }
            return "water: " + n + " water(s) back on Castlemist's own look";
        }

        static List<MeshRenderer> Water(GameObject mapRoot, string prefix)
        {
            return mapRoot.transform.Cast<Transform>().Where(t => t.name.StartsWith(prefix, StringComparison.Ordinal))
                          .Select(t => t.GetComponent<MeshRenderer>()).Where(r => r != null && r.GetComponent<MeshFilter>()?.sharedMesh != null).ToList();
        }

        static void Folder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            int slash = path.LastIndexOf('/');
            Folder(path.Substring(0, slash));
            AssetDatabase.CreateFolder(path.Substring(0, slash), path.Substring(slash + 1));
        }

        // ---- the sea ----

        static string Sea(GameObject mapRoot, Transform plane, WorldManifest m, string root, Shader shader)
        {
            plane.GetComponent<MeshRenderer>().enabled = false;
            Transform t = mapRoot.transform.Find(SeaName);
            if (t == null)
            {
                Bounds b = plane.GetComponent<MeshFilter>().sharedMesh.bounds;   // map units, Unity axes
                Vector3 scale = mapRoot.transform.lossyScale;
                t = new GameObject(SeaName).transform;
                t.SetParent(mapRoot.transform, false);
                t.localPosition = b.center;
                t.localScale = new Vector3(1f / scale.x, 1f / scale.y, 1f / scale.z);   // in metres, as Mochie's ocean mesh
                t.gameObject.AddComponent<MeshFilter>().sharedMesh = Quad(root, "Mochie_Sea", b.extents.x * scale.x, b.extents.z * scale.z);
                var r = t.gameObject.AddComponent<MeshRenderer>();
                r.shadowCastingMode = ShadowCastingMode.Off;
                r.receiveShadows = false;
                r.lightProbeUsage = LightProbeUsage.Off;
                GameObjectUtility.SetStaticEditorFlags(t.gameObject, 0);
            }
            var mr = t.GetComponent<MeshRenderer>();
            if (mr.sharedMaterial == null) mr.sharedMaterial = Make(root, "Sea", m, shader, mapRoot.transform.lossyScale.x);
            return "sea " + Ocean(mr);
        }

        /// Mochie Pro's ocean mesh on the sea, when its material asks for one. Mochie makes it next to the saved scene.
        static string Ocean(MeshRenderer sea)
        {
            Material mat = sea.sharedMaterial;
            if (!mat.HasProperty("_OceanToggle")) return "flat (the free shader has no ocean mesh)";
            if (mat.GetInt("_OceanToggle") != 1) return "flat (Ocean is off in its material)";
            var filter = sea.GetComponent<MeshFilter>();
            if (filter.sharedMesh != null && filter.sharedMesh.HasVertexAttribute(VertexAttribute.TexCoord3)) return "with waves";
            if (string.IsNullOrEmpty(sea.gameObject.scene.path)) return "waiting for the scene to be saved";
            MethodInfo make = SceneSetup.FindType("Mochie.WaterOceanMesh")?.GetMethod("Make", BindingFlags.Public | BindingFlags.Static, null, new[] { typeof(MeshRenderer) }, null);
            Object mesh = null;
            try { mesh = make?.Invoke(null, new object[] { sea }) as Object; }
            catch (TargetInvocationException e) { Debug.LogWarning("CASTLEMIST water: Mochie's ocean mesh: " + e.InnerException?.Message); }
            if (mesh != null) return "with waves";
            // waves on a mesh of four corners would tilt the whole sea
            foreach (string p in new[] { "_OceanToggle", "_FFTToggle", "_VertOffsetToggle" }) mat.SetInt(p, 0);
            Setup(mat, mat.shader);
            return "flat (Mochie could not make its ocean mesh)";
        }

        /// The haze sheet's mesh: the map's sea and as far beyond as Mochie's ocean can reach.
        static Mesh SeaSheet(GameObject mapRoot, Transform plane, string root)
        {
            Bounds b = plane.GetComponent<MeshFilter>().sharedMesh.bounds;
            Vector3 scale = mapRoot.transform.lossyScale;
            return Quad(root, "Mochie_SeaHaze", b.extents.x * scale.x + OceanRadius, b.extents.z * scale.z + OceanRadius);
        }

        static Mesh Quad(string root, string name, float x, float z)
        {
            string path = root + "/Materials/water/" + name + ".asset";
            var mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
            bool fresh = mesh == null;
            if (fresh) mesh = new Mesh { name = name };
            mesh.Clear();
            mesh.vertices = new[] { new Vector3(-x, 0, -z), new Vector3(-x, 0, z), new Vector3(x, 0, -z), new Vector3(x, 0, z) };
            mesh.uv = new[] { Vector2.zero, Vector2.up, Vector2.right, Vector2.one };
            mesh.triangles = new[] { 0, 1, 2, 2, 1, 3 };
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            mesh.RecalculateBounds();
            if (fresh) AssetDatabase.CreateAsset(mesh, path); else EditorUtility.SetDirty(mesh);
            return mesh;
        }

        // ---- the materials ----

        /// Materials/water/Mochie_<kind>.mat: the one there, untouched, or a new one.
        static Material Make(string root, string kind, WorldManifest m, Shader shader, float unityScale)
        {
            string path = root + "/Materials/water/Mochie_" + kind + ".mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat != null) return mat;
            mat = new Material(shader) { name = "Mochie_" + kind, enableInstancing = true };
            AssetDatabase.CreateAsset(mat, path);
            EditorMaterialUtility.ResetDefaultTextures(mat, false);   // Mochie's own waves and foam; a new material has none
            Look(mat, kind, m.Water, unityScale);
            Setup(mat, shader);
            EditorUtility.SetDirty(mat);
            return mat;
        }

        /// The first look of a material: the map's colours and depth, the rest as in the finished Syntri scene.
        static void Look(Material mat, string kind, WorldManifest.WaterEntry w, float unityScale)
        {
            bool sea = kind == "Sea", river = kind == "River";
            Set(mat, "_TexCoordSpace", 1); Set(mat, "_GlobalTexCoordScaleWorld", 0.1f);
            Set(mat, "_TransparencyMode", 2); Set(mat, "_QueueOffset", Queue - (int)RenderQueue.Transparent);
            Set(mat, "_NormalStr0", 0.2f); Set(mat, "_NormalStr1", 0.2f);
            Set(mat, "_SubsurfaceToggle", 1); Set(mat, "_CrestFoamToggle", 1); Set(mat, "_HorizonAdjustmentDistance", 0.5f);
            Set(mat, "_Reflections", 0);   // the scene's own reflection
            Set(mat, "_SSR", 0); Set(mat, "_TessellationToggle", 0);
            // Castlemist's underwater switch makes the look below the surface; with Mochie's on as well it would come twice
            Set(mat, "_UnderwaterToggle", 0); Set(mat, "_MeniscusToggle", 0); Set(mat, "_ParticlesToggle", 0);
            Set(mat, "_LightVolumesToggle", SceneSetup.FindType("VRCLightVolumes.LightVolumeManager") != null ? 1 : 0);
            Set(mat, "_FlowToggle", 1); Set(mat, "_FlowSpeed", river ? 0.6f : 0.25f); Set(mat, "_FlowStrength", river ? 6f : 0.3f);
            Set(mat, "_EdgeFoamToggle", river ? 0 : 1);
            if (river)
            {
                // the textures lie on the river's own place (uv0, map units), as large as on the other waters, so the flow
                // picture still fits when the map is moved
                Set(mat, "_TexCoordSpace", 0); Set(mat, "_GlobalTexCoordScaleUV", 0.1f * unityScale);
                Set(mat, "_ReflStrength", 0.6f);
                foreach (string p in new[] { "_NormalMapScroll0", "_NormalMapScroll1" }) if (mat.HasProperty(p)) mat.SetVector(p, Vector4.zero);   // only the flow moves it
            }

            // The body colour lies between the map's two water colours, and what lies in the water takes on the shallow one.
            Set(mat, "_DepthTint", Tint(w));
            Set(mat, "_AbsorptionColor", Absorption(w)); Set(mat, "_AbsorptionDistance", 8);
            Set(mat, "_FogDistance", FogDistance(w) * (river ? RiverFog : 1f));

            // Waves: the open sea only. On a still pool or a river they would leave the banks.
            foreach (string p in new[] { "_VertOffsetToggle", "_FFTToggle", "_OceanToggle", "_ShorelineToggle" }) Set(mat, p, sea ? 1 : 0);
            if (!sea) return;
            if (!mat.HasProperty("_OceanToggle")) Set(mat, "_VertOffsetToggle", 0);   // the free shader: no mesh for waves
            Set(mat, "_VertOffsetMode", 1); Set(mat, "_WaveStrengthGlobal", 0.5f); Set(mat, "_WaveScaleGlobal", 1);
            Set(mat, "_FFTCascades", 2); Set(mat, "_FFTResolution", 256); Set(mat, "_FFTWindSpeed", 6);
            Set(mat, "_FFTPatchSize", 64); Set(mat, "_FFTPatchSize1", 17); Set(mat, "_OceanRadius", OceanRadius);
            Set(mat, "_FoamRoughness", 0.519f); Set(mat, "_FoamThreshold", 0.125f);
            Set(mat, "_Roughness", 0.858f);
            if (mat.HasProperty("_FoamTexScale")) mat.SetVector("_FoamTexScale", new Vector4(5, 5, 0, 0));
            Set(mat, "_CrestFoamStrength", 8); Set(mat, "_CrestFoamThreshold", 0.067f);
            Set(mat, "_ShoreDistance", 50); Set(mat, "_ShoreFoamRadius", 7.77f);
            Set(mat, "_FalloffDepth", 75);
        }

        /// Half way between the map's shallow and deep colours (Syntri: 0.26, 0.33, 0.37).
        public static Color Tint(WorldManifest.WaterEntry w)
        {
            if (w == null || w.Shallow == null || w.Deep == null || w.Shallow.Length < 3 || w.Deep.Length < 3) return new Color(0.24f, 0.33f, 0.38f, 1f);
            return new Color((float)(w.Shallow[0] + w.Deep[0]) / 2, (float)(w.Shallow[1] + w.Deep[1]) / 2, (float)(w.Shallow[2] + w.Deep[2]) / 2, 1f);
        }

        /// The colour light keeps after a few metres of water: the shallow colour, its strongest part at 0.8.
        public static Color Absorption(WorldManifest.WaterEntry w)
        {
            double top = w != null && w.Shallow != null && w.Shallow.Length >= 3 ? Math.Max(w.Shallow[0], Math.Max(w.Shallow[1], w.Shallow[2])) : 0;
            if (!(top > 0)) return new Color(0.45f, 0.75f, 0.8f, 1f);
            float C(int k) { return Mathf.Clamp((float)(w.Shallow[k] / top) * 0.8f, 0.05f, 0.8f); }
            return new Color(C(0), C(1), C(2), 1f);
        }

        public static float FogDistance(WorldManifest.WaterEntry w)
        {
            return w != null && w.DepthAttenuation > 0 ? Mathf.Clamp((float)w.DepthAttenuation * FogPerAttenuation, 0.5f, 100f) : 3f;
        }

        static void Set(Material mat, string name, float v) { if (mat.HasProperty(name)) mat.SetFloat(name, v); }
        static void Set(Material mat, string name, Color v) { if (mat.HasProperty(name)) mat.SetColor(name, v); }

        /// Mochie's own editor sets the keywords, passes and stencil that go with the settings, as when a user picks the shader.
        static void Setup(Material mat, Shader shader)
        {
            Type gui = SceneSetup.FindType("Mochie.WaterEditor");
            try { if (gui != null && Activator.CreateInstance(gui) is ShaderGUI g) g.AssignNewShaderToMaterial(mat, shader, shader); }
            catch (Exception e) { Debug.LogWarning("CASTLEMIST water: Mochie's editor did not set up " + mat.name + " (" + e.Message + "): click the material once"); }
            mat.renderQueue = Queue;
        }

        // ---- the haze sheets ----

        static Material Haze(string root, WorldManifest m, string kind, float lift)
        {
            Material haze = HazeCopy.HazeOf(root, m.MapFileId);
            Shader shader = Shader.Find("Castlemist/GW2 Water Haze");
            if (haze == null || shader == null) return null;
            string path = root + "/Materials/water/GW2_WaterHaze" + kind + ".mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat == null) { mat = new Material(shader) { name = "GW2_WaterHaze" + kind, enableInstancing = true }; mat.SetFloat("_Lift", lift); AssetDatabase.CreateAsset(mat, path); }
            HazeCopy.CopyTo(mat, haze);
            return mat;
        }

        static void Sheet(GameObject water, Material haze, Mesh mesh)
        {
            Unsheet(water.transform);
            if (haze == null) return;
            var go = new GameObject(HazeName);
            go.transform.SetParent(water.transform, false);
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            var r = go.AddComponent<MeshRenderer>();
            r.sharedMaterial = haze;
            r.shadowCastingMode = ShadowCastingMode.Off;
            r.receiveShadows = false;
            r.lightProbeUsage = LightProbeUsage.Off;
            r.reflectionProbeUsage = ReflectionProbeUsage.Off;
            GameObjectUtility.SetStaticEditorFlags(go, 0);
        }

        static void Unsheet(Transform water)
        {
            Transform t = water.Find(HazeName);
            if (t != null) Object.DestroyImmediate(t.gameObject);
        }

        // ---- the rivers' flow ----

        /// One picture of every river's flow, Materials/water/Mochie_RiverFlow.png, laid over the map by the rivers' uv0 (map x,
        /// z). It repeats after its own width, which is more than the rivers span, so no two places share a pixel. Red and green
        /// are the way the water runs, alpha a slow noise that keeps the flow from pulsing everywhere at once.
        static void Flow(Material mat, List<MeshRenderer> rivers, string root)
        {
            if (!mat.HasProperty("_FlowMap") || !mat.HasProperty("_FlowMapScale")) return;
            string path = root + "/Materials/water/Mochie_RiverFlow.png";
            var made = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
            if (made != null && mat.GetTexture("_FlowMap") != made) return;   // the user chose another flow picture
            Color[] px = FlowPixels(rivers.Select(r => r.GetComponent<MeshFilter>().sharedMesh).ToList(), FlowSize, out float span);
            if (px == null) return;
            var tex = new Texture2D(FlowSize, FlowSize, TextureFormat.RGBA32, false, true);
            tex.SetPixels(px);
            File.WriteAllBytes(path, tex.EncodeToPNG());
            Object.DestroyImmediate(tex);
            AssetDatabase.ImportAsset(path);
            if (AssetImporter.GetAtPath(path) is TextureImporter ti && (ti.sRGBTexture || ti.wrapMode != TextureWrapMode.Repeat))
            {
                ti.sRGBTexture = false;
                ti.wrapMode = TextureWrapMode.Repeat;
                ti.textureCompression = TextureImporterCompression.CompressedHQ;
                ti.SaveAndReimport();
            }
            mat.SetTexture("_FlowMap", AssetDatabase.LoadAssetAtPath<Texture2D>(path));
            float once = 1f / (span * Mathf.Max(1e-6f, mat.HasProperty("_GlobalTexCoordScaleUV") ? mat.GetFloat("_GlobalTexCoordScaleUV") : 1f));   // the picture once over its width
            mat.SetVector("_FlowMapScale", new Vector4(once, once, 0, 0));
            Set(mat, "_FlowMapUV", 0);
            EditorUtility.SetDirty(mat);
        }

        /// The flow picture of river @p meshes (uv0 = place, uv1.x = distance downstream); @p span: how wide it is, in uv0 units.
        public static Color[] FlowPixels(List<Mesh> meshes, int size, out float span)
        {
            span = 0;
            Vector2 min = Vector2.positiveInfinity, max = Vector2.negativeInfinity;
            var data = new List<(Vector2[] place, Vector2[] along, int[] tris)>();
            foreach (Mesh mesh in meshes)
            {
                Vector2[] a = mesh.uv, b = mesh.uv2;
                if (a.Length == 0 || b.Length != a.Length) continue;
                data.Add((a, b, mesh.triangles));
                foreach (Vector2 p in a) { min = Vector2.Min(min, p); max = Vector2.Max(max, p); }
            }
            if (data.Count == 0) return null;
            span = Mathf.Max(1f, Mathf.Max(max.x - min.x, max.y - min.y) * 1.1f);
            var sum = new Vector2[size * size];
            float texel = span / size;
            int Cell(int i) { return ((i % size) + size) % size; }
            foreach (var (place, along, tris) in data)
                for (int k = 0; k + 2 < tris.Length; k += 3)
                {
                    Vector2 a = place[tris[k]], e1 = place[tris[k + 1]] - a, e2 = place[tris[k + 2]] - a;
                    float d1 = along[tris[k + 1]].x - along[tris[k]].x, d2 = along[tris[k + 2]].x - along[tris[k]].x;
                    float det = e1.x * e2.y - e1.y * e2.x;
                    if (Mathf.Abs(det) < 1e-6f) continue;
                    // downstream = where the distance grows fastest
                    Vector2 g = new Vector2(d1 * e2.y - d2 * e1.y, d2 * e1.x - d1 * e2.x) / det;
                    if (!(g.sqrMagnitude > 0)) continue;
                    g = g.normalized;
                    Vector2 lo = Vector2.Min(a, Vector2.Min(a + e1, a + e2)), hi = Vector2.Max(a, Vector2.Max(a + e1, a + e2));
                    // two pixels more: the shader reads between pixels, and a bank must not read "no flow"
                    int i0 = Mathf.FloorToInt(lo.x / texel) - 2, i1 = Mathf.FloorToInt(hi.x / texel) + 2;
                    int j0 = Mathf.FloorToInt(lo.y / texel) - 2, j1 = Mathf.FloorToInt(hi.y / texel) + 2;
                    for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) sum[Cell(j) * size + Cell(i)] += g;
                }
            var px = new Color[size * size];
            for (int j = 0; j < size; ++j)
                for (int i = 0; i < size; ++i)
                {
                    Vector2 d = sum[j * size + i];
                    if (d.sqrMagnitude > 1e-8f) d = d.normalized;
                    // waves with whole periods, so the noise repeats with the picture
                    float u = i * 2 * Mathf.PI / size, v = j * 2 * Mathf.PI / size;
                    float n = 0.5f + 0.25f * Mathf.Sin(13 * u + 3 * Mathf.Sin(7 * v)) + 0.25f * Mathf.Sin(11 * v + 3 * Mathf.Sin(9 * u));
                    px[j * size + i] = new Color(d.x * 0.5f + 0.5f, d.y * 0.5f + 0.5f, 0f, n);
                }
            return px;
        }
    }
}
