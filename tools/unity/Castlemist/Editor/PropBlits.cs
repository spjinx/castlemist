// castlemist world import: each placed prop's texture swaps (2026-11-10, the user: Comosus Isle's beach rocks drew
// white / green where GW2 shows sand). A map placement (prp2 PackMapPropObj.blitTextures, the export's
// instances[].blit) replaces the model textures whose blitId names a slot: the rocks' "projector" (the layer GW2
// lays on their upward faces) is snow (69603) in the model and sand (645820) or grass (3414856) per placement.
// Slots: Gw2-64.exe's token table (file offset 0x2599fb0, 2026-11-11 build) lists, in slot order, "propmata",
// "propmatb", "propmatc", "propmatd", "proplod", "propmate", "propmatf" (7 entries = blitTextures' 7 filenames).
// Which texture a name stands for is per model (its textures' blitId): Comosus/Hearth's Glow rocks use any of
// them for the top projector (2597791: propmate; 1831280: propmatd).
// Each materials.json entry names its swappable textures ("blit": name -> the fileId it replaces); every texture
// property of the Unity material made from a file of that fileId (by the map entries' file names) takes the
// placement's file, textures/<fileId>.png. One shared variant material per (material, swaps) under
// Materials/Blit/ (GPU instancing kept: no property blocks). The baked Packed map (shine from the old diffuse
// alpha) is not rebuilt. Setting, not multiplying: safe to run again.

using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class PropBlits
    {
        static readonly string[] SlotNames = { "propmata", "propmatb", "propmatc", "propmatd", "proplod", "propmate", "propmatf" };

        [MenuItem("Castlemist/Apply Prop Texture Swaps (GW2 blitTextures)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        sealed class Entry
        {
            public string Key, FileName;
            public Dictionary<string, long> Blit = new Dictionary<string, long>();
            public Dictionary<long, HashSet<string>> FilesOf = new Dictionary<long, HashSet<string>>();   // fileId -> file names
        }

        public static string Apply()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) return "prop blits: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "prop blits: no GW2_" + m.MapFileId + " root";

            var entriesOf = new Dictionary<long, List<Entry>>();   // model fileId -> its materials.json entries
            List<Entry> Entries(WorldManifest.ModelEntry e)
            {
                if (entriesOf.TryGetValue(e.FileId, out var l)) return l;
                l = new List<Entry>();
                entriesOf[e.FileId] = l;
                if (e.Materials == null) return l;
                string path = root + "/" + e.Materials;
                if (!File.Exists(path)) return l;
                var top = MiniJson.Parse(File.ReadAllText(path)) as Dictionary<string, object>;
                if (top == null || !(top.TryGetValue("materials", out object mo) && mo is List<object> mats)) return l;
                foreach (object o in mats)
                {
                    var d = o as Dictionary<string, object>;
                    if (d == null) continue;
                    var en = new Entry { Key = d.TryGetValue("key", out object k) ? k as string : null,
                                         FileName = d.TryGetValue("fileName", out object fn) ? fn as string : null };
                    if (d.TryGetValue("blit", out object bo) && bo is Dictionary<string, object> bd)
                        foreach (var kv in bd) en.Blit[kv.Key] = System.Convert.ToInt64(kv.Value);
                    Collect(d, en.FilesOf);
                    l.Add(en);
                }
                return l;
            }

            // A Unity material's materials.json entry key: its name is <model fileId>_<entry fileName>.
            var keyOfMat = new Dictionary<Material, string>();
            string KeyOf(Material mat)
            {
                if (keyOfMat.TryGetValue(mat, out string k)) return k;
                k = null;
                string n = mat.name;
                int us = n.IndexOf('_');
                if (us > 0 && long.TryParse(n.Substring(0, us), out long mid))
                {
                    WorldManifest.ModelEntry me = m.Models.FirstOrDefault(x => x.FileId == mid);
                    if (me != null) k = Entries(me).FirstOrDefault(x => x.FileName == n.Substring(us + 1))?.Key;
                }
                keyOfMat[mat] = k;
                return k;
            }

            var variants = new Dictionary<string, Material>();
            int props = 0, swapped = 0, made = 0, missing = 0;
            var texCache = new Dictionary<string, Texture2D>();
            foreach (WorldManifest.CellEntry c in m.Cells)
            {
                Transform cellProps = mapRoot.transform.Find("Cell_" + c.Id + "/Props");
                if (cellProps == null) continue;
                foreach (WorldManifest.InstanceEntry i in c.Instances)
                {
                    if (i.Blit == null || i.Model < 0 || i.Model >= m.Models.Count) continue;
                    WorldManifest.ModelEntry e = m.Models[i.Model];
                    Transform inst = cellProps.Find(e.FileId + "_" + i.Prop);
                    if (inst == null) continue;
                    List<Entry> ents = Entries(e);
                    bool any = false;
                    foreach (Renderer r in inst.GetComponentsInChildren<Renderer>(true))
                    {
                        Material[] mats = r.sharedMaterials;
                        bool changed = false;
                        for (int s = 0; s < mats.Length; ++s)
                        {
                            Material mat = mats[s];
                            if (mat == null) continue;
                            Material baseMat = Base(mat);
                            string key = KeyOf(baseMat);
                            Entry en = key == null ? null : ents.FirstOrDefault(x => x.Key == key);
                            if (en == null || en.Blit.Count == 0) continue;
                            // file name -> the placement's file
                            var swaps = new SortedDictionary<string, long>();
                            for (int k = 0; k < i.Blit.Length && k < SlotNames.Length; ++k)
                            {
                                if (i.Blit[k] == 0 || SlotNames[k] == null || !en.Blit.TryGetValue(SlotNames[k], out long from)) continue;
                                if (!en.FilesOf.TryGetValue(from, out var files)) continue;
                                foreach (string f in files) swaps[f] = i.Blit[k];
                            }
                            if (swaps.Count == 0) continue;
                            Material v = Variant(baseMat, swaps, root, variants, texCache, ref made, ref missing);
                            if (v != null && v != mat) { mats[s] = v; changed = true; }
                        }
                        if (changed) { r.sharedMaterials = mats; any = true; }
                    }
                    if (any) { ++props; ++swapped; }
                }
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(scene);
            // 2026-11-20: a swap replaces a placement-colour variant with an untinted one: the colours go back on top of the swaps
            string colours = PropColors.Apply();
            return "prop blits: " + props + " placement(s) given their own textures, " + made + " variant material(s)" +
                   (missing > 0 ? ", " + missing + " swap file(s) missing (re-export with castlemist from 2026-11-10 on)" : "") + "; " + colours;
        }

        /// A variant's base material (its own asset when the renderer already has a variant).
        static Material Base(Material mat)
        {
            mat = PropColors.UntintedBase(mat);   // 2026-11-20: a placement-colour variant (Materials/Tint/) is re-tinted after the swap
            string p = AssetDatabase.GetAssetPath(mat);
            if (!p.Contains("/Materials/Blit/")) return mat;
            string baseName = mat.name.Substring(0, Mathf.Max(0, mat.name.LastIndexOf("_b")));
            string guid = AssetDatabase.FindAssets(baseName + " t:Material").FirstOrDefault(g => !AssetDatabase.GUIDToAssetPath(g).Contains("/Materials/Blit/") &&
                                                                                                   Path.GetFileNameWithoutExtension(AssetDatabase.GUIDToAssetPath(g)) == baseName);
            return guid != null ? AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(guid)) : mat;
        }

        static Material Variant(Material baseMat, SortedDictionary<string, long> swaps, string root, Dictionary<string, Material> variants,
                                Dictionary<string, Texture2D> texCache, ref int made, ref int missing)
        {
            string sig = string.Join(",", swaps.Select(kv => kv.Key + "=" + kv.Value));
            string cacheKey = AssetDatabase.GetAssetPath(baseMat) + "|" + sig;
            if (variants.TryGetValue(cacheKey, out Material have)) return have;
            string dir = root + "/Materials/Blit";
            if (!AssetDatabase.IsValidFolder(dir)) AssetDatabase.CreateFolder(root + "/Materials", "Blit");
            string path = dir + "/" + baseMat.name + "_b" + Hash(sig) + ".mat";
            Material v = AssetDatabase.LoadAssetAtPath<Material>(path);
            bool fresh = v == null;
            if (fresh) v = new Material(baseMat);
            else v.CopyPropertiesFromMaterial(baseMat);
            v.name = Path.GetFileNameWithoutExtension(path);
            bool changedAny = false;
            Shader sh = baseMat.shader;
            for (int p = 0; p < sh.GetPropertyCount(); ++p)
            {
                if (sh.GetPropertyType(p) != UnityEngine.Rendering.ShaderPropertyType.Texture) continue;
                string prop = sh.GetPropertyName(p);
                Texture t = baseMat.GetTexture(prop);
                if (t == null) continue;
                string tp = AssetDatabase.GetAssetPath(t);
                if (!swaps.TryGetValue(Path.GetFileName(tp), out long to) && !SwapByContent(root, swaps, tp, out to)) continue;
                Texture2D nt = SwapTexture(root, to, tp, texCache);
                if (nt == null) { ++missing; continue; }
                v.SetTexture(prop, nt);
                changedAny = true;
            }
            if (!changedAny) { if (fresh) Object.DestroyImmediate(v); variants[cacheKey] = baseMat; return baseMat; }
            v.enableInstancing = baseMat.enableInstancing;
            if (fresh) { AssetDatabase.CreateAsset(v, path); ++made; }
            else EditorUtility.SetDirty(v);
            variants[cacheKey] = v;
            return v;
        }

        static readonly Dictionary<string, string> shaOf = new Dictionary<string, string>();
        static string Sha(string path)
        {
            if (shaOf.TryGetValue(path, out string h)) return h;
            h = File.Exists(path) ? System.BitConverter.ToString(System.Security.Cryptography.SHA1.Create().ComputeHash(File.ReadAllBytes(path))) : null;
            shaOf[path] = h;
            return h;
        }

        /// 2026-11-11 (Hearth's Glow's cliff tops stayed moss): Deduplicate Textures repoints a material to a byte-identical
        /// copy (textures/85502.png for gen/..._Projector.png), so the file name no longer matches a swap. Same bytes
        /// as a swap's source file (textures/gen/<name>) counts as that file.
        static bool SwapByContent(string root, SortedDictionary<string, long> swaps, string texPath, out long to)
        {
            to = 0;
            string h = Sha(texPath);
            if (h == null) return false;
            foreach (var kv in swaps)
                if (Sha(root + "/textures/gen/" + kv.Key) == h) { to = kv.Value; return true; }
            return false;
        }

        /// textures/<fileId>.png, imported like the texture it replaces (normal map / sRGB / size).
        static Texture2D SwapTexture(string root, long fileId, string likePath, Dictionary<string, Texture2D> cache)
        {
            string path = root + "/textures/" + fileId + ".png";
            if (cache.TryGetValue(path + "|" + likePath, out Texture2D c)) return c;
            if (!File.Exists(path)) { cache[path + "|" + likePath] = null; return null; }
            var like = AssetImporter.GetAtPath(likePath) as TextureImporter;
            var imp = AssetImporter.GetAtPath(path) as TextureImporter;
            if (imp == null) { AssetDatabase.ImportAsset(path); imp = AssetImporter.GetAtPath(path) as TextureImporter; }
            if (imp != null && like != null &&
                (imp.textureType != like.textureType || imp.sRGBTexture != like.sRGBTexture || imp.wrapMode != like.wrapMode))
            {
                imp.textureType = like.textureType;
                imp.sRGBTexture = like.sRGBTexture;
                imp.wrapMode = like.wrapMode;
                imp.mipmapEnabled = true;
                imp.SaveAndReimport();
            }
            Texture2D t = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
            cache[path + "|" + likePath] = t;
            return t;
        }

        static void Collect(object o, Dictionary<long, HashSet<string>> filesOf)
        {
            if (o is Dictionary<string, object> d)
            {
                if (d.TryGetValue("file", out object f) && f is string fs && d.TryGetValue("fileId", out object id) && id != null)
                {
                    long fid = System.Convert.ToInt64(id);
                    if (!filesOf.TryGetValue(fid, out var set)) filesOf[fid] = set = new HashSet<string>();
                    set.Add(Path.GetFileName(fs));
                }
                foreach (var kv in d) if (kv.Key != "blit") Collect(kv.Value, filesOf);
            }
            else if (o is List<object> l) foreach (object x in l) Collect(x, filesOf);
        }

        static string Hash(string s)
        {
            unchecked
            {
                uint h = 2166136261;
                foreach (char ch in s) { h ^= ch; h *= 16777619; }
                return h.ToString("x8");
            }
        }
    }
}
