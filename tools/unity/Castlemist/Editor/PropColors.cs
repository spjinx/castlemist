// castlemist world import: each placed prop's colour (2026-10-27). A map prop stores a byte4 colour
// (PackMapPropObj.color; the export's instances[].color when it is not the neutral 0x80 x 4 or unset): the
// shaders' ModelColor, x 2 in them (75834's fire: rgb x ModelColor x 2; 233257's torch glow x ModelColor).
// Mad King's Labyrinth's torches 233262 burn green by it (00 B9 22 80). Applied here to the prop's particle
// systems (their start colour: the GW2 particle shader multiplies the vertex colour in) and its glowing
// materials (_EmissionColor in a property block, the material left shared). Byte order B, G, R, A (the
// D3D colour layout; UNPROVEN). Setting, not multiplying: safe to run again.
//
// 2026-11-20 (Janthir Syntri's autumn trees 89185, bloodstone rocks 3399265 / 3399110 / 3398884, ivy 3193343 drew in their
// base colours; GW2 shows them orange / red): the placement colour on the props' meshes too. The materials whose GW2 vertex
// shader reads ModelColor (shader facts: a "ModelColor" uniform at stage vs, or at ps feeding the lit colour) get it as
// albedo x ModelColor x 2: src/render/world_view.cpp's foliage read (65 Queensdale materials: the VS passes ModelColor, the
// PS multiplies the albedo by it and doubles it) and 57644's ps 71 read (v5.rgb x 2, a runtime tint the mesh's COLOR_0
// cannot be). That every vs-ModelColor AMAT applies it this way is UNPROVEN (the dat was locked by the running game: the
// 56795 / 3378615 / 594478 vertex shaders were not disassembled). Per placement colour, a variant of the renderer's material
// with _Color x tint (gamma, a Color property: Unity linearises it) under Materials/Tint/ (no property blocks: a renderer's
// block is not saved with the scene, and the variants keep GPU instancing within a colour). 57644's _Color is castlemist's
// ivy-green stand-in for that same tint: a placement colour replaces it. B, G, R order: 89185's 13 8D FF reads orange
// (autumn), 3399265's 11 1E D0 red (bloodstone) and 3193343's 1E 46 40 olive (ivy, near the stand-in); R, G, B would make
// them azure, blue and teal (consistent with B, G, R; still UNPROVEN). _Color tints the base layer only (with
// _UseColorLayers: the layers that take the placement's colour in the game): a decal / interior
// layer lerped over it stays untinted (UNPROVEN either way for those AMATs).

using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class PropColors
    {
        [MenuItem("Castlemist/Apply Prop Colours (GW2 ModelColor)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        public static string Apply()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            string manPath = root + "/manifest.json";
            if (!File.Exists(manPath)) return "prop colours: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(manPath));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            if (mapRoot == null) return "prop colours: no GW2_" + m.MapFileId + " root";
            return ApplyTo(mapRoot, m);
        }

        /// WP14 (2026-11-20): the colours of @p m's placements on the props under @p root (a map root, or a homestead layer
        /// root whose layer import had no colour step). Any rebuild of a prop's particle systems must end with this: their
        /// start colour is where the placement's ModelColor lives (2026-11-19: Janthir Syntri's GlowCloud 2599381 went
        /// white and huge after the 11-18 particle rebuild dropped it).
        public static string ApplyTo(GameObject root, WorldManifest m)
        {
            var scene = root.scene;
            var tints = new Dictionary<string, Color>();
            var tintBytes = new Dictionary<string, double[]>();
            var modelOf = new Dictionary<string, WorldManifest.ModelEntry>();
            foreach (WorldManifest.CellEntry c in m.Cells)
                foreach (WorldManifest.InstanceEntry i in c.Instances)
                    if (i.Color != null && i.Model >= 0 && i.Model < m.Models.Count)
                    {
                        tints[m.Models[i.Model].FileId + "_" + i.Prop] = Tint(i.Color);
                        tintBytes[m.Models[i.Model].FileId + "_" + i.Prop] = i.Color;
                        modelOf[m.Models[i.Model].FileId + "_" + i.Prop] = m.Models[i.Model];
                    }
            if (tints.Count == 0) return "prop colours: the export has none (re-export with a castlemist from 2026-10-27 on)";
            int props = 0, systems = 0, glows = 0, meshProps = 0;
            var mesh = new MeshTint(m);
            var mpb = new MaterialPropertyBlock();
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
            {
                if (!tints.TryGetValue(t.name, out Color tint)) continue;
                ++props;
                foreach (ParticleSystem ps in t.GetComponentsInChildren<ParticleSystem>(true))
                {
                    ParticleSystem.MainModule main = ps.main;
                    main.startColor = new Color(tint.r, tint.g, tint.b, 1f);
                    ++systems;
                }
                foreach (Renderer r in t.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer) continue;
                    Material mat = r.sharedMaterial;
                    if (m.HasColorMaterials && !mesh.Takes(mat, modelOf[t.name])) continue;   // 1957526's girders went bright red
                    if (mat == null || !mat.HasProperty("_UseEmission") || mat.GetFloat("_UseEmission") < 0.5f || !mat.HasProperty("_EmissionColor")) continue;
                    r.GetPropertyBlock(mpb);
                    Color e = mat.GetColor("_EmissionColor");
                    mpb.SetColor("_EmissionColor", new Color(e.r * tint.r, e.g * tint.g, e.b * tint.b, e.a));
                    r.SetPropertyBlock(mpb);
                    ++glows;
                }
                if (mesh.Tint(t, tintBytes[t.name], modelOf[t.name])) ++meshProps;
                EditorUtility.SetDirty(t.gameObject);
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(scene);
            return "prop colours: " + props + " placed prop(s) tinted (" + systems + " particle system(s), " + glows + " glowing renderer(s), " +
                   meshProps + " prop(s) with ModelColor meshes: " + mesh.Slots + " material slot(s), " + mesh.Made + " new tint variant(s))";
        }

        /// The mesh half (2026-11-20, see the header): material variants per placement colour.
        sealed class MeshTint
        {
            readonly Dictionary<string, MaterialsFile> filesOf = new Dictionary<string, MaterialsFile>();
            readonly Dictionary<string, int> modeOf = new Dictionary<string, int>();   // base .mat path | model -> 0 none, 1 multiply, 2 replace
            readonly Dictionary<string, Material> variants = new Dictionary<string, Material>();
            public int Slots, Made;

            readonly WorldManifest manifest;
            readonly Dictionary<string, Dictionary<string, string>> keysIn = new Dictionary<string, Dictionary<string, string>>();   // export folder -> .mat name -> material key

            /// The material key of the shared .mat named @p stem: it has the name of the first model with that key.
            string KeyOf(string folder, string stem)
            {
                if (!keysIn.TryGetValue(folder, out Dictionary<string, string> keys))
                {
                    keysIn[folder] = keys = new Dictionary<string, string>();
                    foreach (KeyValuePair<string, string> kv in WorldImporter.SharedMaterialStems(folder, manifest)) keys[kv.Value] = kv.Key.Split('|')[0];
                }
                return keys.TryGetValue(stem, out string key) ? key : null;
            }

            public MeshTint(WorldManifest m)
            {
                manifest = m;
            }

            /// Gives @p t's mesh renderers the variants for colour @p c (B, G, R, A as stored); true when any slot reads ModelColor.
            public bool Tint(Transform t, double[] c, WorldManifest.ModelEntry model)
            {
                Color tint = PropColors.Tint(c);
                string hex = ((int)c[2]).ToString("x2") + ((int)c[1]).ToString("x2") + ((int)c[0]).ToString("x2");
                bool any = false;
                foreach (Renderer r in t.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer) continue;
                    Material[] mats = r.sharedMaterials;
                    bool changed = false;
                    for (int s = 0; s < mats.Length; ++s)
                    {
                        if (mats[s] == null) continue;
                        Material baseMat = UntintedBase(mats[s]);
                        int mode = Mode(baseMat, model);
                        Material want = mode == 0 ? baseMat : Variant(baseMat, mode, tint, hex);
                        if (mode != 0) { ++Slots; any = true; }
                        if (want != null && want != mats[s]) { mats[s] = want; changed = true; }
                    }
                    if (changed) r.sharedMaterials = mats;
                }
                return any;
            }

            /// Whether @p mat (or the one it is a tint of) takes a placement's colour in @p model.
            public bool Takes(Material mat, WorldManifest.ModelEntry model) { return mat != null && Mode(UntintedBase(mat), model) != 0; }

            /// 0: the material's GW2 shader does not read ModelColor (or it is not a castlemist material of @p model); 1: x tint;
            /// 2: 57644, whose _Color stands in for the tint.
            int Mode(Material baseMat, WorldManifest.ModelEntry model)
            {
                string path = AssetDatabase.GetAssetPath(baseMat);
                string ck = path + "|" + model.AssetId;
                if (modeOf.TryGetValue(ck, out int mode)) return mode;
                mode = 0;
                int mi = path.IndexOf("/Materials/", System.StringComparison.Ordinal);
                if (mi > 0 && model.Materials != null && baseMat.HasProperty("_Color"))
                {
                    MaterialsFile f = Load(path.Substring(0, mi) + "/" + model.Materials.Replace('\\', '/'));
                    string core = Regex.Replace(baseMat.name, "_b[0-9a-f]{8}$", "");   // a PropBlits variant: <base>_b<hash>
                    string key = KeyOf(path.Substring(0, mi), core);
                    MaterialsFile.MaterialEntry e = f == null ? null : f.Materials.FirstOrDefault(x => x.UsedByMeshes && key != null && x.Key == key) ??
                                                                       f.Materials.FirstOrDefault(x => x.UsedByMeshes &&
                        (core == Safe(x.FileName) || core.EndsWith("_" + Safe(x.FileName), System.StringComparison.Ordinal)));
                    if (e != null && (manifest.HasColorMaterials ? Listed(model, f, e) : ReadsModelColor(e))) mode = e.Amat == 57644 ? 2 : 1;
                }
                modeOf[ck] = mode;
                return mode;
            }

            MaterialsFile Load(string path)
            {
                if (filesOf.TryGetValue(path, out MaterialsFile f)) return f;
                f = null;
                if (File.Exists(path))
                    try { f = MaterialsFile.Parse(File.ReadAllText(path), path); } catch (ManifestException) { f = null; }
                filesOf[path] = f;
                return f;
            }

            /// models[].colorMaterials names @p e, or the material it is a placement's look of.
            static bool Listed(WorldManifest.ModelEntry model, MaterialsFile f, MaterialsFile.MaterialEntry e)
            {
                if (model.ColorMaterials.Contains(e.Name)) return true;
                // a layer of its own takes the placement's colour in the pixel shader (models[].colorLayers)
                if (e.Key != null && model.ColorLayers.TryGetValue(e.Key, out List<WorldManifest.ColorLayer> cl) && cl.Exists(l => l.PlacementColor)) return true;
                return e.LookOf >= 0 && e.LookOf < f.Materials.Count && model.ColorMaterials.Contains(f.Materials[e.LookOf].Name);
            }

            /// The exporter's shader facts: a ModelColor uniform in the vertex shader (passed on to the pixel shader), or in the
            /// pixel shader feeding the lit colour. An export without facts (before WP07) tints nothing.
            static bool ReadsModelColor(MaterialsFile.MaterialEntry e)
            {
                if (e.Facts == null || !e.Facts.TryGetValue("uniforms", out object uo) || !(uo is List<object> us)) return false;
                foreach (object o in us)
                {
                    var u = o as Dictionary<string, object>;
                    if (u == null || !u.TryGetValue("name", out object n) || n as string != "ModelColor") continue;
                    string stage = u.TryGetValue("stage", out object so) ? so as string : null;
                    if (stage == "vs") return true;
                    if (stage == "ps" && u.TryGetValue("feeds", out object fo) && fo is List<object> feeds && feeds.Contains("lit")) return true;
                }
                return false;
            }

            public Material Variant(Material baseMat, int mode, Color tint, string hex)
            {
                string basePath = AssetDatabase.GetAssetPath(baseMat);
                string ck = basePath + "|" + mode + "|" + hex;
                if (variants.TryGetValue(ck, out Material have)) return have;
                int mi = basePath.IndexOf("/Materials/", System.StringComparison.Ordinal);
                if (mi <= 0) { variants[ck] = baseMat; return baseMat; }
                string dir = basePath.Substring(0, mi) + "/Materials/Tint";
                if (!AssetDatabase.IsValidFolder(dir)) AssetDatabase.CreateFolder(basePath.Substring(0, mi) + "/Materials", "Tint");
                string path = dir + "/" + baseMat.name + TintSuffix + hex + ".mat";
                Material v = AssetDatabase.LoadAssetAtPath<Material>(path);
                bool fresh = v == null;
                if (fresh) v = new Material(baseMat);
                else { v.shader = baseMat.shader; v.CopyPropertiesFromMaterial(baseMat); }
                v.name = Path.GetFileNameWithoutExtension(path);
                Color bc = baseMat.GetColor("_Color");
                v.SetColor("_Color", mode == 2 ? new Color(tint.r, tint.g, tint.b, bc.a) : new Color(bc.r * tint.r, bc.g * tint.g, bc.b * tint.b, bc.a));
                v.enableInstancing = baseMat.enableInstancing;
                v.renderQueue = baseMat.renderQueue;
                if (fresh) { AssetDatabase.CreateAsset(v, path); ++Made; }
                else EditorUtility.SetDirty(v);
                // the base's GUID in the variant's .meta (UntintedBase): a name alone is not unique (Materials/<fileId>/ folders)
                AssetImporter imp = AssetImporter.GetAtPath(path);
                string tag = BaseTag + AssetDatabase.AssetPathToGUID(basePath);
                if (imp != null && imp.userData != tag) { imp.userData = tag; imp.SaveAndReimport(); }
                variants[ck] = v;
                return v;
            }

            static string Safe(string s)
            {
                if (s == null) return "";
                foreach (char ch in Path.GetInvalidFileNameChars()) s = s.Replace(ch, '_');
                return s.Replace('|', '_');
            }
        }

        /// The colour variants of materials (Materials/Tint/) for things that are not placed props: the map's plants.
        public sealed class Variants
        {
            readonly MeshTint of = new MeshTint(null);

            /// @p mat in the stored colour @p r, @p g, @p b (128 changes nothing).
            public Material Of(Material mat, int r, int g, int b)
            {
                return of.Variant(mat, StandsIn(mat) ? 2 : 1, Tint(new double[] { b, g, r }), r.ToString("x2") + g.ToString("x2") + b.ToString("x2"));
            }
        }

        /// 57644's _Color is castlemist's stand-in for the placement's colour, not a part of the material.
        public static bool StandsIn(Material mat) { return mat != null && mat.HasProperty("_Color") && mat.GetColor("_Color") == CastlemistMaterials.IvyTint; }

        const string TintSuffix = "_c", BaseTag = "castlemist-tint-base:";

        /// @p mat itself, or the material a tint variant (Materials/Tint/) was made from: a renderer re-tinted starts from it.
        public static Material UntintedBase(Material mat)
        {
            if (mat == null) return null;
            string p = AssetDatabase.GetAssetPath(mat);
            if (!p.Contains("/Materials/Tint/")) return mat;
            AssetImporter imp = AssetImporter.GetAtPath(p);
            if (imp != null && imp.userData != null && imp.userData.StartsWith(BaseTag, System.StringComparison.Ordinal))
            {
                Material b = AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(imp.userData.Substring(BaseTag.Length)));
                if (b != null) return b;
            }
            return mat;
        }

        /// The stored bytes (B, G, R, A) as ModelColor x 2: 0x80 is 1.
        static Color Tint(double[] c)
        {
            return new Color((float)(c[2] / 255.0 * 2.0), (float)(c[1] / 255.0 * 2.0), (float)(c[0] / 255.0 * 2.0), 1f);
        }
    }
}
