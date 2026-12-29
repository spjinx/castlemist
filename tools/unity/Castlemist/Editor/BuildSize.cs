// castlemist world export: a smaller VRChat upload (2026-10-25). Castlemist > Optimize Build Size, on
// the open world scene's export folder (the scene's own folder). Lion's Arch built 4.2 GB uncompressed,
// 1.4 GB compressed: the Light Volume atlas 897 MB (RGBAHalf, uncompressible), the scene ("Levels")
// 1.4 GB (static batching's combined copy of every static mesh), textures 1.7 GB, meshes 609 MB.
//   static batching  off for Standalone (Player Settings): the copy goes; every castlemist material
//                    is GPU-instanced, so draw calls batch by instancing instead
//   meshes           every world .fbx with mesh compression off (2026-10-27: it quantized the UVs into blocks)
//   textures         every export texture capped at MaxTexture px, EXCEPT terrain/ (the baked ground),
//                    sky/, environment/ and Materials/ (the map, the water depth)
//   materials        (Clean Materials) every saved property the material's current shader does not
//                    have is removed: switching shaders keeps the old ones (Poiyomi's ~2000 floats on
//                    every castlemist material: 2600 materials, 518 MB on disk, 391 MB in the build)
//   light volumes    (separate: Coarse Light Volumes) the per-cell volumes at ~CoarseBudget voxels;
//                    the detail volumes over the walkable floors stay; needs a Light Volumes re-bake
//   prop textures    (separate: Smaller Prop Textures, 2026-10-26) textures/ at PropTexture px, crunched at
//                    CrunchQuality (Lion's Arch: 3833 of them in the build, 403 MB at 1024 px); only the
//                    ones the last build packed when it has a report
//   asset meshes     (in Optimize) the .asset meshes the importer writes (FoliagePatches, Meshes) at Medium
//                    mesh compression: the .fbx setting does not reach them (foliage patches: 186 MB)
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class BuildSize
    {
        public const int MaxTexture = 1024;
        public const int CoarseBudget = 24576;   // ~29^3 (ImmersiveLighting's 196608 made 18.9M voxels in 96 volumes)

        [MenuItem("Castlemist/Optimize Build Size")]
        public static void OptimizeMenu() { Debug.Log("CASTLEMIST " + Optimize(true, true, true)); }

        public const int PropTexture = 512;
        public const int CrunchQuality = 50;
        public const int NormalCrunchQuality = 75;

        [MenuItem("Castlemist/Crunch Export Textures (keep sizes; in place)")]
        static void CrunchMenu() { Debug.Log("CASTLEMIST " + CrunchExport(CrunchQuality, NormalCrunchQuality)); }

        /// 2026-11-11 (the user: Comosus Isle's build "is at 700, i want it to be around 150-180 mb"): every texture of the
        /// open scene's export folder crunched (DXT + crunch: ~3-4x smaller on disk than plain DXT), at its current size.
        /// Left as they are: BC7 ("CompressedHQ": crunch has no BC7), uncompressed ones (LUTs, cluts), and the scene's
        /// own baked folder (GW2_<id>/: lightmaps, light volumes, probes: crunch bands them). Normal maps at
        /// @p normalQuality. Also turns on Optimize Mesh Data (unused mesh channels stripped at build). Safe to run again.
        public static string CrunchExport(int quality, int normalQuality)
        {
            string scenePath = EditorSceneManager.GetActiveScene().path;
            string root = Path.GetDirectoryName(scenePath)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "crunch: the open scene is not in a castlemist export folder";
            return CrunchFolder(root, root + "/" + Path.GetFileNameWithoutExtension(scenePath) + "/", quality, normalQuality);
        }

        [MenuItem("Castlemist/Cap Big Textures (all export folders; in place)")]
        static void CapMenu() { Debug.Log("CASTLEMIST " + CapAll(1024, 2048)); }

        /// 2026-11-11 (the user: "compress textures that are really high ... i need this to be not a .76 gb upload"): every
        /// texture under Assets/Castlemist_Exports above @p max px capped at @p max, terrain colour maps at @p terrainColour
        /// (terrain normals at @p max too). Uncompressed ones (LUTs, cluts, light data) are left as they are. Every platform
        /// override is capped too. Safe to run again.
        public static string CapAll(int max, int terrainColour)
        {
            int n = 0, kept = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string g in AssetDatabase.FindAssets("t:Texture2D", new[] { "Assets/Castlemist_Exports" }))
                {
                    string p = AssetDatabase.GUIDToAssetPath(g);
                    if (!(AssetImporter.GetAtPath(p) is TextureImporter ti)) continue;
                    if (ti.textureCompression == TextureImporterCompression.Uncompressed) { ++kept; continue; }
                    bool terrainColourMap = p.Contains("/terrain/") && ti.textureType != TextureImporterType.NormalMap && !p.EndsWith("_normal.png");
                    int cap = terrainColourMap ? terrainColour : max;
                    bool changed = false;
                    if (ti.maxTextureSize > cap) { ti.maxTextureSize = cap; changed = true; }
                    foreach (string plat in new[] { "Standalone", "Android" })
                    {
                        var ps = ti.GetPlatformTextureSettings(plat);
                        if (ps.overridden && ps.maxTextureSize > cap) { ps.maxTextureSize = cap; ti.SetPlatformTextureSettings(ps); changed = true; }
                    }
                    if (!changed) continue;
                    ti.SaveAndReimport();
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "cap: " + n + " texture(s) capped (" + max + " px; terrain colour " + terrainColour + " px), " + kept + " uncompressed left as they are";
        }

        [MenuItem("Castlemist/Size Textures By Use (in place)")]
        static void ByUseMenu() { Debug.Log("CASTLEMIST " + SizeByUse()); }

        public const float TinyProp = 1.5f, SmallProp = 5f;   // metres across (the largest object using the texture)
        static readonly string[] TilingProps = { "_DetailMod", "_DetailTex", "_FlowTex", "_NoiseTex", "_VdTex", "_PatternTex", "_RampTex", "_ScreenTex" };

        /// 2026-11-11 (the user: "compress some of the repeating textures and textures that can be smaller as 256-512"):
        /// each texture of Assets/Castlemist_Exports capped by what uses it in the open scene(s): only on objects under
        /// TinyProp m across -> 256 px, under SmallProp m -> 512; a tiling / detail layer (TilingProps), a terrain layer
        /// or a particle texture -> 512. Uncompressed textures, the sky and the terrain tiles (terrain/t*_*) are left; a
        /// texture nothing in the scene uses is left (it is not built). Only ever lowers a size. Safe to run again.
        public static string SizeByUse()
        {
            var cap = new Dictionary<Texture, int>();
            void Want(Texture t, int px) { if (t == null) return; cap[t] = cap.TryGetValue(t, out int c) ? Mathf.Max(c, px) : px; }
            foreach (Renderer r in UnityEngine.Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                bool particle = r is ParticleSystemRenderer;
                float size = r.bounds.size.magnitude;
                int bySize = particle ? 512 : size < TinyProp ? 256 : size < SmallProp ? 512 : 4096;
                foreach (Material m in r.sharedMaterials)
                {
                    if (m == null || m.shader == null) continue;
                    Shader sh = m.shader;
                    for (int i = 0; i < sh.GetPropertyCount(); ++i)
                    {
                        if (sh.GetPropertyType(i) != UnityEngine.Rendering.ShaderPropertyType.Texture) continue;
                        string n = sh.GetPropertyName(i);
                        Texture t = m.GetTexture(n);
                        Want(t, (CastlemistMaterials.IsLayerMod(m, n) ?? System.Array.IndexOf(TilingProps, n) >= 0) ? Mathf.Min(bySize, 512) : bySize);
                    }
                }
            }
            foreach (Terrain te in UnityEngine.Object.FindObjectsByType<Terrain>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                if (te.terrainData != null)
                    foreach (TerrainLayer l in te.terrainData.terrainLayers)
                        if (l != null) { Want(l.diffuseTexture, 512); Want(l.normalMapTexture, 512); Want(l.maskMapTexture, 512); }
            int n256 = 0, n512 = 0, left = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (var kv in cap)
                {
                    string p = AssetDatabase.GetAssetPath(kv.Key);
                    if (string.IsNullOrEmpty(p) || !p.StartsWith("Assets/Castlemist_Exports/") || p.Contains("/sky/") || System.Text.RegularExpressions.Regex.IsMatch(p, @"/terrain/t\d")) { ++left; continue; }
                    if (!(AssetImporter.GetAtPath(p) is TextureImporter ti) || ti.textureCompression == TextureImporterCompression.Uncompressed) { ++left; continue; }
                    int want = kv.Value;
                    if (want >= 1024 || ti.maxTextureSize <= want) continue;
                    ti.maxTextureSize = want;
                    foreach (string plat in new[] { "Standalone", "Android" })
                    {
                        var ps = ti.GetPlatformTextureSettings(plat);
                        if (ps.overridden && ps.maxTextureSize > want) { ps.maxTextureSize = want; ti.SetPlatformTextureSettings(ps); }
                    }
                    ti.SaveAndReimport();
                    if (want <= 256) ++n256; else ++n512;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "size by use: " + n256 + " texture(s) to 256 px, " + n512 + " to 512 px (" + cap.Count + " in use, " + left + " left: sky, terrain tiles, uncompressed, outside the exports)";
        }

        [MenuItem("Castlemist/Deduplicate Textures (open map + its homesteads; in place)")]
        static void DedupeMenu() { Debug.Log("CASTLEMIST " + Dedupe(OpenMapFolders())); }

        /// The open scene's map export folder and the homestead layer folders of the same map id (map_<id>_*, homestead_<id>_*).
        public static string[] OpenMapFolders()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace(Path.DirectorySeparatorChar, '/');
            if (string.IsNullOrEmpty(root)) return new string[0];
            string name = Path.GetFileName(root);   // map_<id>_<Name>
            string id = name.Split('_').Length > 1 ? name.Split('_')[1] : "";
            return AssetDatabase.GetSubFolders("Assets/Castlemist_Exports")
                .Where(f => Path.GetFileName(f).StartsWith("map_" + id + "_") || Path.GetFileName(f).StartsWith("homestead_" + id + "_")).ToArray();
        }

        /// 2026-11-11 (the user: "there are some repeating textures in the world debugger"): Comosus Isle + Pirate Island had
        /// 1913 byte-identical copies among 6122 textures (one per role: BaseColor / Emission / x-mod ..., one per fileId,
        /// and a homestead layer's own copy of the map's), each a separate texture in the build. Textures under
        /// Assets/Castlemist_Exports with the same bytes and the same import kind (type, sRGB, alpha, wrap, filter, mips)
        /// become one: every material (and terrain layer) pointing at a copy points at the first (the map's first), which
        /// keeps the largest size any copy had. The copies stay on disk (unused, not built). Safe to run again.
        public static string Dedupe(string[] folders)
        {
            var keyOf = new Dictionary<string, string>();          // texture path -> content+import key
            var canon = new Dictionary<string, string>();          // key -> canonical path
            var groupMax = new Dictionary<string, int>();
            using (var sha = System.Security.Cryptography.SHA1.Create())
                foreach (string g in AssetDatabase.FindAssets("t:Texture2D", folders).OrderBy(g => AssetDatabase.GUIDToAssetPath(g).Contains("/map_") ? 0 : 1).ThenBy(g => AssetDatabase.GUIDToAssetPath(g)))
                {
                    string p = AssetDatabase.GUIDToAssetPath(g);
                    if (!(AssetImporter.GetAtPath(p) is TextureImporter ti) || !File.Exists(p)) continue;
                    string hash = System.BitConverter.ToString(sha.ComputeHash(File.ReadAllBytes(p)));
                    string key = hash + "|" + ti.textureType + "|" + ti.sRGBTexture + "|" + ti.alphaSource + "|" + ti.alphaIsTransparency + "|" + ti.wrapMode + "|" +
                                 ti.filterMode + "|" + ti.mipmapEnabled + "|" + ti.textureCompression + "|" + ti.crunchedCompression + "|" + ti.isReadable;
                    keyOf[p] = key;
                    if (!canon.ContainsKey(key)) canon[key] = p;
                    groupMax[key] = Mathf.Max(groupMax.TryGetValue(key, out int m) ? m : 0, ti.maxTextureSize);
                }
            Texture Canon(Texture t)
            {
                if (t == null) return null;
                string p = AssetDatabase.GetAssetPath(t);
                if (!keyOf.TryGetValue(p, out string k) || canon[k] == p) return null;
                return AssetDatabase.LoadAssetAtPath<Texture>(canon[k]);
            }
            int mats = 0, slots = 0, layers = 0;
            var used = new HashSet<string>();
            foreach (string g in AssetDatabase.FindAssets("t:Material", folders))
            {
                var m = AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(g));
                if (m == null || m.shader == null) continue;
                bool changed = false;
                foreach (string n in m.GetTexturePropertyNames())
                {
                    Texture t = m.GetTexture(n);
                    Texture c = Canon(t);
                    if (c != null) { m.SetTexture(n, c); changed = true; ++slots; used.Add(keyOf[AssetDatabase.GetAssetPath(c)]); }
                }
                if (changed) { EditorUtility.SetDirty(m); ++mats; }
            }
            foreach (string g in AssetDatabase.FindAssets("t:TerrainLayer", folders))
            {
                var l = AssetDatabase.LoadAssetAtPath<TerrainLayer>(AssetDatabase.GUIDToAssetPath(g));
                if (l == null) continue;
                Texture2D d = Canon(l.diffuseTexture) as Texture2D, nm = Canon(l.normalMapTexture) as Texture2D, mm = Canon(l.maskMapTexture) as Texture2D;
                if (d == null && nm == null && mm == null) continue;
                if (d != null) l.diffuseTexture = d; if (nm != null) l.normalMapTexture = nm; if (mm != null) l.maskMapTexture = mm;
                EditorUtility.SetDirty(l); ++layers;
            }
            // the kept copy at the largest size any copy had
            int grown = 0;
            foreach (string k in used)
                if (AssetImporter.GetAtPath(canon[k]) is TextureImporter ci && ci.maxTextureSize < groupMax[k]) { ci.maxTextureSize = groupMax[k]; ci.SaveAndReimport(); ++grown; }
            AssetDatabase.SaveAssets();
            int dupFiles = keyOf.Count - canon.Count;
            return "dedupe: " + keyOf.Count + " texture(s), " + dupFiles + " duplicate(s) of " + canon.Count + " distinct; " + slots + " material slot(s) in " + mats +
                   " material(s) and " + layers + " terrain layer(s) repointed; " + grown + " kept copies raised to their group's largest size";
        }

        [MenuItem("Castlemist/Mesh Compression Low (FBX models only; in place)")]
        static void MeshLowMenu() { Debug.Log("CASTLEMIST " + MeshCompressionLow(OpenMapFolders())); }

        /// 2026-11-11 (the user: "do a little bit of mesh compression"): every model (.fbx) under Assets/Castlemist_Exports
        /// at ModelImporterMeshCompression.Low. Only importer settings: the FBX stays as it was, so Off brings it back
        /// exactly. Saved .asset meshes (merged, proxies, outfits) are never touched (compression on those is lossy on
        /// disk). Low, not Medium: Medium quantised the UVs on 2026-10-27.
        public static string MeshCompressionLow(string[] folders)
        {
            int n = 0, already = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string g in AssetDatabase.FindAssets("t:Model", folders))
                {
                    string p = AssetDatabase.GUIDToAssetPath(g);
                    if (!p.EndsWith(".fbx", System.StringComparison.OrdinalIgnoreCase) || !(AssetImporter.GetAtPath(p) is ModelImporter mi)) continue;
                    if (mi.meshCompression != ModelImporterMeshCompression.Off) { ++already; continue; }
                    mi.meshCompression = ModelImporterMeshCompression.Low;
                    mi.SaveAndReimport();
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "mesh compression: " + n + " model(s) set to Low (" + already + " already compressed)";
        }

        /// CrunchExport on any export folder @p root (2026-11-11: homestead layer folders); paths starting @p baked left out.
        public static string CrunchFolder(string root, string baked, int quality, int normalQuality)
        {
            int n = 0, skipped = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string g in AssetDatabase.FindAssets("t:Texture2D", new[] { root }))
                {
                    string p = AssetDatabase.GUIDToAssetPath(g);
                    if (p.StartsWith(baked)) { ++skipped; continue; }
                    if (!(AssetImporter.GetAtPath(p) is TextureImporter ti)) continue;
                    var ps = ti.GetPlatformTextureSettings("Standalone");
                    TextureImporterCompression c = ps.overridden ? ps.textureCompression : ti.textureCompression;
                    bool fmtOverride = ps.overridden && ps.format != TextureImporterFormat.Automatic;
                    if (c != TextureImporterCompression.Compressed || fmtOverride) { ++skipped; continue; }
                    int q = ti.textureType == TextureImporterType.NormalMap ? normalQuality : quality;
                    if (ti.crunchedCompression && ti.compressionQuality == q && (!ps.overridden || (ps.crunchedCompression && ps.compressionQuality == q))) continue;
                    ti.crunchedCompression = true;
                    ti.compressionQuality = q;
                    if (ps.overridden) { ps.crunchedCompression = true; ps.compressionQuality = q; ti.SetPlatformTextureSettings(ps); }
                    ti.SaveAndReimport();
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            PlayerSettings.stripUnusedMeshComponents = true;
            return "crunch: " + n + " texture(s) crunched (colour q" + quality + ", normals q" + normalQuality + "), " + skipped + " left (BC7, uncompressed, baked); Optimize Mesh Data on";
        }

        [MenuItem("Castlemist/Smaller Prop Textures (512 px, crunched)")]
        public static void PropTexturesMenu() { Debug.Log("CASTLEMIST " + PropTextures(PropTexture, CrunchQuality)); }

        /// The export's prop textures (textures/: the ones the last build packed, else all) at @p max px,
        /// crunched at @p quality (0..100; below 0: not crunched); returns a one-line report.
        public static string PropTextures(int max, int quality)
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "prop textures: the open scene is not in a castlemist export folder";
            string folder = root + "/textures/";
            var paths = new HashSet<string>();
            foreach (UnityEngine.Object o in UnityEditorInternal.InternalEditorUtility.LoadSerializedFileAndForget("Library/LastBuild.buildreport"))
                if (o is UnityEditor.Build.Reporting.BuildReport rep)
                    foreach (var pa in rep.packedAssets)
                        foreach (var c in pa.contents)
                            if (c.type == typeof(Texture2D) && c.sourceAssetPath != null && c.sourceAssetPath.StartsWith(folder)) paths.Add(c.sourceAssetPath);
            bool fromBuild = paths.Count > 0;
            if (!fromBuild) foreach (string g in AssetDatabase.FindAssets("t:Texture2D", new[] { folder.TrimEnd('/') })) paths.Add(AssetDatabase.GUIDToAssetPath(g));
            int n = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string path in paths)
                {
                    if (!(AssetImporter.GetAtPath(path) is TextureImporter ti)) continue;
                    bool crunch = quality >= 0;
                    if (ti.maxTextureSize <= max && ti.crunchedCompression == crunch && (!crunch || ti.compressionQuality == quality)) continue;
                    ti.maxTextureSize = Mathf.Min(ti.maxTextureSize, max);
                    if (ti.textureCompression == TextureImporterCompression.Uncompressed) ti.textureCompression = TextureImporterCompression.Compressed;
                    ti.crunchedCompression = crunch;
                    if (crunch) ti.compressionQuality = quality;
                    ti.SaveAndReimport();
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "prop textures: " + n + " of " + paths.Count + (fromBuild ? " (the last build's)" : "") + " at " + max + " px" + (quality >= 0 ? ", crunched at " + quality : "");
        }

        /// The foliage patches (.asset meshes) at Medium mesh compression; returns how many.
        public static int AssetMeshes(string root)
        {
            int n = 0;
            // 2026-10-27: FoliagePatches only. Mesh compression quantizes the UVs, and the props' detail and
            // mask layers on their unwrap UVs (69887's rocks, Mad King's Labyrinth 506458) came out as
            // stair-stepped blocks; the baked static prop meshes in Meshes/ keep full precision.
            foreach (string sub in new[] { "FoliagePatches" })
            {
                if (!AssetDatabase.IsValidFolder(root + "/" + sub)) continue;
                foreach (string g in AssetDatabase.FindAssets("t:Mesh", new[] { root + "/" + sub }))
                {
                    string path = AssetDatabase.GUIDToAssetPath(g);
                    if (!path.EndsWith(".asset")) continue;
                    bool changed = false;
                    foreach (Mesh m in AssetDatabase.LoadAllAssetsAtPath(path).OfType<Mesh>())
                    {
                        if (MeshUtility.GetMeshCompression(m) != ModelImporterMeshCompression.Off) continue;
                        MeshUtility.SetMeshCompression(m, ModelImporterMeshCompression.Medium);
                        EditorUtility.SetDirty(m);
                        changed = true;
                    }
                    if (changed) ++n;
                }
            }
            AssetDatabase.SaveAssets();
            return n;
        }

        /// 2026-10-27: Vorbis quality of the sound effects (decompressed on load; the streamed music keeps its own).
        public const float SoundQuality = 0.5f;

        [MenuItem("Castlemist/Smaller Sound Effects (Vorbis 50%)")]
        public static void SoundsMenu() { Debug.Log("CASTLEMIST " + SmallerSounds(SoundQuality)); }

        /// The export's sound effects (every clip not streamed) at Vorbis @p quality when above it; returns a
        /// one-line report.
        public static string SmallerSounds(float quality)
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "sounds: the open scene is not in a castlemist export folder";
            int n = 0, all = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                foreach (string g in AssetDatabase.FindAssets("t:AudioClip", new[] { root }))
                {
                    if (!(AssetImporter.GetAtPath(AssetDatabase.GUIDToAssetPath(g)) is AudioImporter ai)) continue;
                    ++all;
                    AudioImporterSampleSettings s = ai.defaultSampleSettings;
                    if (s.loadType == AudioClipLoadType.Streaming || (s.compressionFormat == AudioCompressionFormat.Vorbis && s.quality <= quality + 1e-3f)) continue;
                    s.compressionFormat = AudioCompressionFormat.Vorbis;
                    s.quality = quality;
                    ai.defaultSampleSettings = s;
                    ai.SaveAndReimport();
                    ++n;
                }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            return "sounds: " + n + " of " + all + " sound effect(s) at Vorbis " + Mathf.RoundToInt(quality * 100) + "% (streamed music kept)";
        }

        [MenuItem("Castlemist/Coarse Light Volumes (smaller atlas)")]
        public static void CoarseMenu() { Debug.Log("CASTLEMIST " + ImmersiveLighting.CoarseVolumes(CoarseBudget) + ": re-bake the Light Volumes"); }

        [MenuItem("Castlemist/Clean Materials (strip unused properties)")]
        public static void CleanMenu() { Debug.Log("CASTLEMIST " + CleanMaterials()); }

        /// Reflection probe resolution for the build (2026-10-25: 96 probes at 256 px were 104 MB).
        public const int ProbeResolution = 128;

        [MenuItem("Castlemist/Smaller Reflection Probes (re-bake)")]
        public static void ProbesMenu() { Debug.Log("CASTLEMIST " + SmallerProbes(true)); }

        /// Every reflection probe under the open scene at ProbeResolution px; @p bake re-bakes them.
        public static string SmallerProbes(bool bake)
        {
            int n = 0;
            foreach (ReflectionProbe p in UnityEngine.Object.FindObjectsByType<ReflectionProbe>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (p.resolution <= ProbeResolution) continue;
                Undo.RecordObject(p, "Probe resolution");
                p.resolution = ProbeResolution;
                ++n;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            int baked = bake && n > 0 ? SceneSetup.BakeReflectionProbes() : 0;
            return "reflection probes: " + n + " set to " + ProbeResolution + " px" + (bake ? ", " + baked + " re-baked" : "");
        }

        /// Removes from every material of the open scene's export folder the saved properties (textures,
        /// floats, ints, colours) its shader does not declare; returns a one-line report.
        public static string CleanMaterials()
        {
            string root = Path.GetDirectoryName(EditorSceneManager.GetActiveScene().path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "materials: the open scene is not in a castlemist export folder";
            int mats = 0, removed = 0;
            // One copy per material, not a delete per entry: SerializedProperty deletes run in the square
            // of the list (2000 x 2600 of them held the editor for half an hour, 2026-10-25). A fresh
            // material of the same shader gets the shader's properties, keywords, queue, instancing,
            // GI flags and RenderType, and is copied over the original (its GUID and references kept).
            foreach (string g in AssetDatabase.FindAssets("t:Material", new[] { root }))
            {
                var m = AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(g));
                if (m == null || m.shader == null || m.shader.name == "Hidden/InternalErrorShader") continue;
                var so = new SerializedObject(m);
                int saved = 0;
                foreach (string list in new[] { "m_SavedProperties.m_TexEnvs", "m_SavedProperties.m_Floats", "m_SavedProperties.m_Ints", "m_SavedProperties.m_Colors" })
                {
                    SerializedProperty arr = so.FindProperty(list);
                    if (arr != null) saved += arr.arraySize;
                }
                Shader sh = m.shader;
                int count = sh.GetPropertyCount();
                if (saved <= count) continue;   // nothing extra
                var fresh = new Material(sh) { name = m.name };
                for (int i = 0; i < count; ++i)
                {
                    string pn = sh.GetPropertyName(i);
                    if (!m.HasProperty(pn)) continue;
                    switch (sh.GetPropertyType(i))
                    {
                        case UnityEngine.Rendering.ShaderPropertyType.Texture:
                            fresh.SetTexture(pn, m.GetTexture(pn));
                            fresh.SetTextureScale(pn, m.GetTextureScale(pn));
                            fresh.SetTextureOffset(pn, m.GetTextureOffset(pn));
                            break;
                        case UnityEngine.Rendering.ShaderPropertyType.Color: fresh.SetColor(pn, m.GetColor(pn)); break;
                        case UnityEngine.Rendering.ShaderPropertyType.Vector: fresh.SetVector(pn, m.GetVector(pn)); break;
                        case UnityEngine.Rendering.ShaderPropertyType.Int: fresh.SetInteger(pn, m.GetInteger(pn)); break;
                        default: fresh.SetFloat(pn, m.GetFloat(pn)); break;
                    }
                }
                fresh.shaderKeywords = m.shaderKeywords;
                fresh.renderQueue = m.renderQueue;
                fresh.enableInstancing = m.enableInstancing;
                fresh.doubleSidedGI = m.doubleSidedGI;
                fresh.globalIlluminationFlags = m.globalIlluminationFlags;
                string rt = m.GetTag("RenderType", false, "");
                if (rt != "") fresh.SetOverrideTag("RenderType", rt);
                EditorUtility.CopySerialized(fresh, m);
                UnityEngine.Object.DestroyImmediate(fresh);
                EditorUtility.SetDirty(m);
                removed += saved - count;
                ++mats;
            }
            AssetDatabase.SaveAssets();
            return "materials: " + removed + " unused saved propert(ies) removed from " + mats + " material(s)";
        }

        /// The optimisations above on the open scene's export folder; returns a one-line report.
        public static string Optimize(bool staticBatching, bool meshes, bool textures)
        {
            string scenePath = EditorSceneManager.GetActiveScene().path;
            string root = Path.GetDirectoryName(scenePath)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) return "build size: the open scene is not in a castlemist export folder";
            var parts = new List<string>();
            if (staticBatching) parts.Add(StaticBatchingOff());
            int nm = 0, nt = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
                if (meshes)
                    foreach (string g in AssetDatabase.FindAssets("t:Model", new[] { root }))
                    {
                        string p = AssetDatabase.GUIDToAssetPath(g);
                        // 2026-10-27: off, not Medium: compression quantizes the UVs (see AssetMeshes); a world
                        // compressed by an earlier pass is put back.
                        if (!(AssetImporter.GetAtPath(p) is ModelImporter mi) || mi.meshCompression == ModelImporterMeshCompression.Off) continue;
                        mi.meshCompression = ModelImporterMeshCompression.Off;
                        mi.SaveAndReimport();
                        ++nm;
                    }
                if (textures)
                    foreach (string g in AssetDatabase.FindAssets("t:Texture2D", new[] { root }))
                    {
                        string p = AssetDatabase.GUIDToAssetPath(g);
                        string rel = p.Substring(root.Length + 1);
                        if (rel.StartsWith("terrain/") || rel.StartsWith("sky/") || rel.StartsWith("environment/") || rel.StartsWith("Materials/") ||
                            rel.StartsWith("TerrainLayers/") || rel.StartsWith("GW2_")) continue;
                        if (!(AssetImporter.GetAtPath(p) is TextureImporter ti) || ti.maxTextureSize <= MaxTexture) continue;
                        ti.maxTextureSize = MaxTexture;
                        ti.SaveAndReimport();
                        ++nt;
                    }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            if (meshes) parts.Add(nm + " model(s) back to no mesh compression, " + AssetMeshes(root) + " foliage patch mesh(es) at Medium");
            if (textures) parts.Add(nt + " texture(s) capped at " + MaxTexture + " px (terrain, sky and environment kept)");
            return "build size: " + string.Join("; ", parts);
        }

        [MenuItem("Castlemist/GPU Instancing, Static Batching Off (in place)")]
        static void InstancingMenu() { Debug.Log("CASTLEMIST " + InstancingPass()); }

        /// 2026-11-10 (the user: "turn off batching statics and turn on gpu instancing to lower the size of the map and
        /// increase frames"): static batching off in Player Settings (Windows and Android), BatchingStatic cleared on
        /// every object of the open scene, and GPU instancing on for every material the scene uses whose shader
        /// supports it. Safe to run again.
        public static string InstancingPass()
        {
            string ps = StaticBatchingOff();
            MethodInfo get = typeof(PlayerSettings).GetMethod("GetBatchingForPlatform", BindingFlags.NonPublic | BindingFlags.Static);
            MethodInfo set = typeof(PlayerSettings).GetMethod("SetBatchingForPlatform", BindingFlags.NonPublic | BindingFlags.Static);
            if (get != null && set != null)
            {
                var args = new object[] { BuildTarget.Android, 0, 0 };
                get.Invoke(null, args);
                set.Invoke(null, new object[] { BuildTarget.Android, 0, args[2] });
            }
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            int cleared = 0;
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                {
                    StaticEditorFlags f = GameObjectUtility.GetStaticEditorFlags(t.gameObject);
                    if ((f & StaticEditorFlags.BatchingStatic) == 0) continue;
                    GameObjectUtility.SetStaticEditorFlags(t.gameObject, f & ~StaticEditorFlags.BatchingStatic);
                    ++cleared;
                }
            var mats = new HashSet<Material>();
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
                    foreach (Material m in r.sharedMaterials) if (m != null) mats.Add(m);
            int on = 0, already = 0, unsupported = 0;
            // ShaderUtil.HasInstancing is internal in this Unity: through reflection, else every material is set (Unity ignores
            // the flag on a shader without instancing variants)
            MethodInfo has = typeof(ShaderUtil).GetMethod("HasInstancing", BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static);
            foreach (Material m in mats)
            {
                if (m.enableInstancing) { ++already; continue; }
                if (m.shader == null || (has != null && !(bool)has.Invoke(null, new object[] { m.shader }))) { ++unsupported; continue; }
                m.enableInstancing = true;
                EditorUtility.SetDirty(m);
                ++on;
            }
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            AssetDatabase.SaveAssets();
            return ps + "; Android too; BatchingStatic cleared on " + cleared + " object(s); GPU instancing on " + on +
                   " more material(s) (" + already + " already, " + unsupported + " whose shader has no instancing)";
        }

        static string StaticBatchingOff()
        {
            MethodInfo get = typeof(PlayerSettings).GetMethod("GetBatchingForPlatform", BindingFlags.NonPublic | BindingFlags.Static);
            MethodInfo set = typeof(PlayerSettings).GetMethod("SetBatchingForPlatform", BindingFlags.NonPublic | BindingFlags.Static);
            if (get == null || set == null) return "static batching: not reachable in this Unity (untick Player Settings > Other > Static Batching)";
            var args = new object[] { BuildTarget.StandaloneWindows64, 0, 0 };
            get.Invoke(null, args);
            set.Invoke(null, new object[] { BuildTarget.StandaloneWindows64, 0, args[2] });
            AssetDatabase.SaveAssets();
            return "static batching off (was " + ((int)args[1] != 0 ? "on" : "off") + ")";
        }
    }
}
