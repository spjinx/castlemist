// castlemist: an imported map's Unity Terrain tiles on MicroSplat, with the game's own ground textures instead of one baked
// picture per tile. Compiled only in a project that has MicroSplat (3.9 or newer).
//
//   terrain/ground/                        the ground textures (colour, height, normal, shine) and the map's colour picture
//   TerrainLayers/ground_<id>.terrainlayer
//   Materials/terrain/MicroSplat/          MicroSplat's own files: material, shader, keywords, settings, texture arrays
//
// Run again (an import, or the menu), the pictures and arrays follow the export; the material and its settings are the
// user's from the first time on and are left as they are, and so is what they painted on a tile that is on this ground
// (an import builds new tiles). In a build MicroSplat's component is not allowed
// (VRChat), so each tile gets its finished material there; the scene itself is not changed.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using JBooth.MicroSplat;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class MicroSplatGround : IGroundTool
    {
        public const int MaxLayers = 32;            // MicroSplat's
        const int FineLayers = 8;                   // up to this many get the game's full size, more get half
        const int MaxModx = 4096;
        const float Contrast = 0.99f;               // weight x height with nothing cut off: how the game blends

        [InitializeOnLoadMethod]
        static void SignIn()
        {
            WorldTools.MicroSplat = new MicroSplatGround();
            EditorSceneManager.sceneSaving -= OnSaving;
            EditorSceneManager.sceneSaving += OnSaving;
        }

        [MenuItem("Castlemist/Ground: MicroSplat (in place)")]
        static void ToMicroSplat() { Debug.Log("CASTLEMIST " + WorldTools.GroundInPlace(GroundMode.MicroSplat)); }

        [MenuItem("Castlemist/Ground: Castlemist's Own (in place)")]
        static void ToOwn() { Debug.Log("CASTLEMIST " + WorldTools.GroundInPlace(GroundMode.Castlemist)); }

        public string Name { get { return "MicroSplat"; } }

        public bool Uses(Terrain t) { return t != null && t.GetComponent<MicroSplatTerrain>() != null; }

        public void Remove(Terrain t)
        {
            var c = t.GetComponent<MicroSplatTerrain>();
            if (c != null) Object.DestroyImmediate(c);
        }

        public string Apply(string root, WorldManifest m, Terrain[] tiles, List<string> warnings)
        {
            if (tiles.Length == 0) { warnings.Add("the map has no Unity Terrain tiles"); return null; }
            string folder = GroundSplats.Find(root);
            if (folder == null) { warnings.Add(GroundSplats.HowToMake(root, m.MapFileId)); return null; }
            GroundSplats g = GroundSplats.Read(folder);
            int[] slot = g.Fit(MaxLayers, warnings);
            List<GroundSplats.Layer> kept = g.Kept(slot);
            if (kept.Count == 0) return null;

            string dir = root + "/Materials/terrain/MicroSplat", pics = root + "/terrain/ground";
            Folder(dir); Folder(pics); Folder(root + "/TerrainLayers");
            bool picsChanged;
            List<TextureArrayConfig.TextureEntry> entries = Entries(root, pics, g, kept, tiles[0], out picsChanged, warnings);

            // The weights. A tile the export has no weights for keeps the first layer.
            var repeats = kept.Select(k => new Dictionary<double, double>()).ToArray();
            TerrainLayer[] layers = entries.Select(e => e.terrainLayer).ToArray();
            int without = 0;
            foreach (Terrain t in tiles)
            {
                TerrainData td = t.terrainData;
                // A tile already on this ground keeps its weights: the user may have painted it since.
                bool there = Uses(t) && td.alphamapResolution == g.Resolution && td.terrainLayers.SequenceEqual(layers);
                td.terrainLayers = layers;
                td.alphamapResolution = g.Resolution;
                td.baseMapResolution = 16;   // MicroSplat has a far shader of its own
                GroundSplats.Tile tile = g.Tiles.Find(x => "Tile_" + x.Id == t.name);
                if (tile == null) { ++without; continue; }
                float[,,] weights = g.Weights(tile, slot, kept.Count, repeats, warnings);
                if (!there) td.SetAlphamaps(0, 0, weights);
                EditorUtility.SetDirty(td);
            }
            if (without > 0) warnings.Add(without + " tile(s) are not in the export's ground layers and show one ground only");

            // MicroSplat's files: made once, then the user's.
            string matPath = dir + "/MicroSplat.mat";
            var mat = AssetDatabase.LoadAssetAtPath<Material>(matPath);
            bool fresh = mat == null;
            double[] main = repeats.Select(g.MainRepeat).ToArray();
            bool mixed = main.Any(r => Math.Abs(r - g.RepeatsPerChunk) > 1e-6);
            string max = MaxKeyword(kept.Count);
            if (fresh)
            {
                var words = new List<string> { "_MICROSPLAT", "_BRANCHSAMPLES", "_BRANCHSAMPLESAGR", "_USEGRADMIP", "_MICROTERRAIN", "_MSRENDERLOOP_SURFACESHADER", "_BDRF3", GW2GroundModule.Keyword };
                if (max != null) words.Add(max);
                if (mixed) words.Add("_PERTEXUVSCALEOFFSET");
                mat = MicroSplatShaderGUI.NewShaderAndMaterial(dir, "MicroSplat/GW2 " + m.MapFileId.ToString(CultureInfo.InvariantCulture), words.ToArray());
                mat.SetFloat("_Contrast", Contrast);
            }
            MicroSplatKeywords keywords = MicroSplatUtilities.FindOrCreateKeywords(mat);
            MicroSplatPropData props = MicroSplatShaderGUI.FindOrCreatePropTex(mat);
            bool compile = fresh | SetMax(keywords, max) | !GW2GroundModule.UpToDate(AssetDatabase.GetAssetPath(mat.shader));
            if (mixed && !keywords.IsKeywordEnabled("_PERTEXUVSCALEOFFSET")) { keywords.EnableKeyword("_PERTEXUVSCALEOFFSET"); compile = true; }
            if (mixed)
                for (int i = 0; i < MaxLayers; ++i)
                {
                    float r = i < main.Length ? (float)(main[i] / g.RepeatsPerChunk) : 1f;
                    props.SetValue(i, MicroSplatPropData.PerTexVector2.SplatUVScale, new Vector2(r, r));
                    if (fresh) props.SetValue(i, MicroSplatPropData.PerTexVector2.SplatUVOffset, Vector2.zero);
                }
            if (fresh)
            {
                float across = (float)(g.RepeatsPerChunk * g.TileChunks);
                mat.SetVector("_UVScale", new Vector4(across, across, 0, 0));
            }

            TextureArrayConfig cfg = Config(dir, entries, kept.Count, picsChanged);
            mat.SetTexture("_Diffuse", cfg.diffuseArray);
            mat.SetTexture("_NormalSAO", cfg.normalSAOArray);

            Modx(pics, g, mat, tiles, warnings);
            EditorUtility.SetDirty(keywords); EditorUtility.SetDirty(props); EditorUtility.SetDirty(mat);
            AssetDatabase.SaveAssets();
            if (compile) new MicroSplatShaderGUI.MicroSplatCompiler().Compile(mat);

            foreach (Terrain t in tiles)
            {
                var c = t.GetComponent<MicroSplatTerrain>();
                if (c == null) c = t.gameObject.AddComponent<MicroSplatTerrain>();
                c.terrain = t; c.templateMaterial = mat; c.keywordSO = keywords; c.propData = props;
                t.drawInstanced = true;
                t.basemapDistance = 20000f;
                c.Sync();
                EditorUtility.SetDirty(c); EditorUtility.SetDirty(t);
            }
            return tiles.Length + " tile(s) on MicroSplat with " + kept.Count + " ground texture(s)" + (fresh ? "" : ", your material settings kept") +
                   (mixed ? "; some textures repeat another number of times here, each has the count most of its ground uses" : "");
        }

        /// The MicroSplat keyword that caps the shader at the fewest textures that fit (none = 16).
        static string MaxKeyword(int layers)
        {
            foreach (int n in new[] { 4, 8, 12, 16, 20, 24, 28 }) if (layers <= n) return n == 16 ? null : "_MAX" + n + "TEXTURES";
            return "_MAX32TEXTURES";
        }

        /// Raises the cap when the ground has more textures than it allows; a higher one the user picked stays.
        static bool SetMax(MicroSplatKeywords k, string want)
        {
            int Cap(string w) { return w == null ? 16 : int.Parse(w.Substring(4, w.Length - 12), CultureInfo.InvariantCulture); }
            string has = k.keywords.FirstOrDefault(w => w.StartsWith("_MAX", StringComparison.Ordinal) && w.EndsWith("TEXTURES", StringComparison.Ordinal));
            if (Cap(has) >= Cap(want)) return false;
            if (has != null) k.DisableKeyword(has);
            if (want != null) k.EnableKeyword(want);
            return true;
        }

        static List<TextureArrayConfig.TextureEntry> Entries(string root, string pics, GroundSplats g, List<GroundSplats.Layer> kept, Terrain t, out bool changed, List<string> warnings)
        {
            var res = new List<TextureArrayConfig.TextureEntry>();
            changed = false;
            float across = t.terrainData.size.x / (float)(g.RepeatsPerChunk * g.TileChunks);
            try
            {
                for (int i = 0; i < kept.Count; ++i)
                {
                    GroundSplats.Layer l = kept[i];
                    EditorUtility.DisplayProgressBar("Castlemist: ground textures", l.Id.ToString(CultureInfo.InvariantCulture), (float)i / kept.Count);
                    string at = pics + "/" + l.Id.ToString(CultureInfo.InvariantCulture);
                    var e = new TextureArrayConfig.TextureEntry { heightChannel = TextureArrayConfig.TextureChannel.R, smoothnessChannel = TextureArrayConfig.TextureChannel.R };
                    e.diffuse = Picture(at + "_color.png", File.ReadAllBytes(g.Folder + "/" + l.Color), TextureImporterType.Default, true, ref changed);
                    if (l.Height != null && File.Exists(g.Folder + "/" + l.Height))
                        e.height = Picture(at + "_height.png", File.ReadAllBytes(g.Folder + "/" + l.Height), TextureImporterType.Default, false, ref changed);
                    byte[] normal, shine;
                    if (g.NormalAndShine(l, out normal, out shine))
                    {
                        e.normal = Picture(at + "_normal.png", normal, TextureImporterType.NormalMap, false, ref changed);
                        e.smoothness = Picture(at + "_shine.png", shine, TextureImporterType.Default, false, ref changed);
                    }
                    else
                    {
                        warnings.Add("ground texture " + l.Id + " has no normal map: it is flat and matte");
                        e.smoothness = Picture(at + "_shine.png", Black(), TextureImporterType.Default, false, ref changed);
                    }
                    string path = root + "/TerrainLayers/ground_" + l.Id.ToString(CultureInfo.InvariantCulture) + ".terrainlayer";
                    var layer = AssetDatabase.LoadAssetAtPath<TerrainLayer>(path);
                    if (layer == null) { layer = new TerrainLayer(); AssetDatabase.CreateAsset(layer, path); }
                    layer.diffuseTexture = e.diffuse;
                    layer.normalMapTexture = e.normal;
                    layer.tileSize = new Vector2(across, across);
                    EditorUtility.SetDirty(layer);
                    e.terrainLayer = layer;
                    res.Add(e);
                }
            }
            finally { EditorUtility.ClearProgressBar(); }
            return res;
        }

        static byte[] Black()
        {
            var tex = new Texture2D(4, 4, TextureFormat.RGB24, false, true);
            try { tex.SetPixels32(Enumerable.Repeat(new Color32(0, 0, 0, 255), 16).ToArray()); return tex.EncodeToPNG(); }
            finally { Object.DestroyImmediate(tex); }
        }

        /// The picture in the project, its import set up the first time only (MicroSplat changes it later on).
        static Texture2D Picture(string path, byte[] bytes, TextureImporterType type, bool colour, ref bool changed)
        {
            bool known = File.Exists(path + ".meta");
            if (GroundSplats.WriteIfNew(path, bytes)) changed = true;
            var imp = AssetImporter.GetAtPath(path) as TextureImporter;
            if (!known && imp != null)
            {
                imp.textureType = type;
                imp.sRGBTexture = colour;
                imp.wrapMode = TextureWrapMode.Repeat;
                imp.maxTextureSize = 4096;
                imp.textureCompression = TextureImporterCompression.Uncompressed;   // the arrays are packed from it
                imp.SaveAndReimport();
            }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        }

        /// The texture arrays, packed again only when a picture or the list of them changed.
        static TextureArrayConfig Config(string dir, List<TextureArrayConfig.TextureEntry> entries, int count, bool changed)
        {
            string path = dir + "/MicroSplatConfig.asset";
            var cfg = AssetDatabase.LoadAssetAtPath<TextureArrayConfig>(path);
            if (cfg == null)
            {
                cfg = ScriptableObject.CreateInstance<TextureArrayConfig>();
                cfg.allTextureChannelHeight = cfg.allTextureChannelSmoothness = TextureArrayConfig.AllTextureChannel.R;
                cfg.sourceTextureSize = TextureArrayConfig.SourceTextureSize.k256;   // the packed arrays are what a build needs
                TextureArrayConfig.TextureArrayGroup s = cfg.defaultTextureSettings;
                s.diffuseSettings.textureSize = s.normalSettings.textureSize = count <= FineLayers ? TextureArrayConfig.TextureSize.k1024 : TextureArrayConfig.TextureSize.k512;
                s.diffuseSettings.filterMode = s.normalSettings.filterMode = FilterMode.Trilinear;
                s.diffuseSettings.Aniso = s.normalSettings.Aniso = 4;
                AssetDatabase.CreateAsset(cfg, path);
                changed = true;
            }
            bool same = cfg.sourceTextures.Count == entries.Count;
            for (int i = 0; same && i < entries.Count; ++i) same = cfg.sourceTextures[i].diffuse == entries[i].diffuse && cfg.sourceTextures[i].terrainLayer == entries[i].terrainLayer;
            if (!same)
            {
                // a texture the user put in for one of ours stays with its layer
                List<TextureArrayConfig.TextureEntry> was = cfg.sourceTextures;
                cfg.sourceTextures = entries.Select(e => was.Find(w => w.terrainLayer != null && w.terrainLayer == e.terrainLayer) ?? e).ToList();
            }
            if (same && !changed && cfg.diffuseArray != null && cfg.normalSAOArray != null) return cfg;
            EditorUtility.SetDirty(cfg);
            TextureArrayConfigEditor.CompileConfig(cfg);
            return cfg;
        }

        /// The map's colour picture on the material, and where in the world it lies.
        static void Modx(string pics, GroundSplats g, Material mat, Terrain[] tiles, List<string> warnings)
        {
            if (!mat.HasProperty("_GW2Modx")) { warnings.Add("the MicroSplat material has GW2 ground switched off: the map's own colours do not show"); return; }
            string path = pics + "/map_colour.png";
            bool known = File.Exists(path + ".meta");
            GroundSplats.WriteIfNew(path, g.ModxMosaic(MaxModx, warnings));
            var imp = AssetImporter.GetAtPath(path) as TextureImporter;
            if (!known && imp != null)
            {
                imp.sRGBTexture = false;
                imp.wrapMode = TextureWrapMode.Clamp;
                imp.npotScale = TextureImporterNPOTScale.None;
                imp.maxTextureSize = MaxModx;
                imp.textureCompression = TextureImporterCompression.CompressedHQ;   // steps would show in soft shading
                imp.SaveAndReimport();
            }
            mat.SetTexture("_GW2Modx", AssetDatabase.LoadAssetAtPath<Texture2D>(path));
            int[] c = g.ChunkRect();
            mat.SetVector("_GW2ModxChunks", new Vector4(c[0], c[1], c[2], c[3]));
            mat.SetFloat("_GW2TileChunks", g.TileChunks);
            Place(mat, tiles[0]);
        }

        /// Sets where the map's colour picture lies from one of its tiles; true when it moved.
        static bool Place(Material mat, Terrain t)
        {
            if (mat == null || !mat.HasProperty("_GW2ModxChunks") || !mat.HasProperty("_GW2ModxRect")) return false;
            string[] at = t.name.StartsWith("Tile_t", StringComparison.Ordinal) ? t.name.Substring(6).Split('_') : new string[0];
            int cx, cy;
            if (at.Length != 2 || !int.TryParse(at[0], out cx) || !int.TryParse(at[1], out cy)) return false;
            Vector4 c = mat.GetVector("_GW2ModxChunks");
            float tc = mat.GetFloat("_GW2TileChunks");
            if (c.z <= 0 || c.w <= 0 || tc <= 0) return false;
            Vector3 p = t.transform.position, s = t.terrainData.size;
            float w = s.x / tc, d = s.z / tc;
            float x0 = p.x - (cx - c.x) * w, north = p.z + s.z + (cy - c.y) * d;
            var rect = new Vector4(x0, north - c.w * d, 1f / (c.z * w), 1f / (c.w * d));
            if ((rect - mat.GetVector("_GW2ModxRect")).sqrMagnitude < 1e-8f) return false;
            mat.SetVector("_GW2ModxRect", rect);
            return true;
        }

        /// A map that was moved takes its colour picture along when the scene is saved.
        static void OnSaving(Scene scene, string path)
        {
            var done = new HashSet<Material>();
            foreach (GameObject r in scene.GetRootGameObjects())
                foreach (MicroSplatTerrain c in r.GetComponentsInChildren<MicroSplatTerrain>(true))
                    if (c.templateMaterial != null && c.GetComponent<Terrain>() != null && done.Add(c.templateMaterial) && Place(c.templateMaterial, c.GetComponent<Terrain>()))
                        EditorUtility.SetDirty(c.templateMaterial);
        }

        static void Folder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            int slash = path.LastIndexOf('/');
            Folder(path.Substring(0, slash));
            AssetDatabase.CreateFolder(path.Substring(0, slash), path.Substring(slash + 1));
        }

        /// The tile with its finished material and without MicroSplat's component: what a build gets. Call it on the build's
        /// copy of a scene only.
        public static void Freeze(MicroSplatTerrain c)
        {
            Terrain t = c.GetComponent<Terrain>();
            c.terrain = t;
            c.Sync();
            if (t.materialTemplate == null) throw new BuildFailedException("Castlemist: the ground tile " + t.name + " has no MicroSplat material");
            var baked = new Material(t.materialTemplate) { name = t.name + " (build)", hideFlags = HideFlags.None };
            Place(baked, t);
            if (baked.HasProperty("_PerPixelNormal")) baked.SetTexture("_PerPixelNormal", null);   // Unity's own, not a file
            Object.DestroyImmediate(c);
            t.materialTemplate = baked;
            t.basemapDistance = 20000f;   // the far shader does not come along into a world file
        }

        sealed class BuildStep : IProcessSceneWithReport
        {
            public int callbackOrder { get { return -10001; } }   // before the MicroSplatVRC fix, which then finds nothing of ours to do
            public void OnProcessScene(Scene scene, BuildReport report)
            {
                if (EditorApplication.isPlayingOrWillChangePlaymode) return;   // in Play mode the component does its own work
                foreach (GameObject r in scene.GetRootGameObjects())
                    foreach (MicroSplatTerrain c in r.GetComponentsInChildren<MicroSplatTerrain>(true))
                        if (c.GetComponent<Terrain>() != null && c.templateMaterial != null && c.templateMaterial.HasProperty("_GW2Modx")) Freeze(c);
            }
        }
    }
}
