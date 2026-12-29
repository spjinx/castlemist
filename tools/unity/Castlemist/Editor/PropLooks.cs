// castlemist world import: each placed prop's look (2026-12-22). A map placement can give a model other textures
// (prp2 blitTextures: map 1839188 draws the rocks 1493553 and 1493734 with its own ground on top) and other shader
// values (prp2 constants). The export writes every changed material as one more materials.json entry ("look": {of: the
// model's own material}), so the Materials step has built it like any other, one shared .mat per look with its own
// packed maps; models[].looks says which material stands in for which, instances[].look which look a placement has.
// This step gives the placed props' renderers those .mat files, on every LOD level.
//
// Only a slot that still draws the model's own material, or one of its looks, is set: a material put there by hand
// stays. Setting, not multiplying: safe to run again. The placement colours (PropColors) go on after it.
//
// An export from before models[].looks (no propLooks in its manifest) has the fileIds only: PropBlits, which swaps the
// textures in copies of the .mat files, draws those.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class PropLooks
    {
        /// The looks of the open world scene's placements, then their colours, which the looks replace.
        [MenuItem("Castlemist/Apply Prop Looks (GW2 texture swaps)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Apply() + "; " + PropColors.Apply()); }

        public static string Apply()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string folder = Path.GetDirectoryName(scene.path)?.Replace('\\', '/');
            if (string.IsNullOrEmpty(folder) || !File.Exists(folder + "/manifest.json")) return "prop looks: the open scene is not in a castlemist world export folder";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(folder + "/manifest.json"));
            GameObject mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + m.MapFileId);
            return mapRoot == null ? "prop looks: no GW2_" + m.MapFileId + " root" : ApplyTo(mapRoot, m, folder);
        }

        /// The looks of @p m's placements (an export in the asset folder @p folder) on the props under @p root.
        public static string ApplyTo(GameObject root, WorldManifest m, string folder)
        {
            if (!m.HasPropLooks) return PropBlits.ApplyTo(root, m, folder);
            Counts n = Run(root, m, folder, true);
            if (n.Slots > 0) EditorSceneManager.MarkSceneDirty(root.scene);
            return "prop looks: " + n.Looked + " placed prop(s) with another look than their model's, " + n.Slots + " material slot(s) set" +
                   (n.Missing.Count > 0 ? "; " + n.Missing.Count + " look material(s) have no .mat: " + string.Join(", ", n.Missing.Take(8)) : "");
        }

        /// What a run found. Slots: slots set, or, only looking, slots that still have to be.
        public sealed class Counts
        {
            public int Looked, Slots;
            public readonly SortedSet<string> Missing = new SortedSet<string>(StringComparer.Ordinal);
        }

        /// ApplyTo's work; with @p set false it only looks (BatchEntry's LOOKS check).
        public static Counts Run(GameObject root, WorldManifest m, string folder, bool set)
        {
            var n = new Counts();
            var lookOf = new Dictionary<string, KeyValuePair<WorldManifest.ModelEntry, int>>(StringComparer.Ordinal);
            foreach (WorldManifest.CellEntry c in m.Cells)
                foreach (WorldManifest.InstanceEntry i in c.Instances)
                    if (i.Model >= 0 && i.Model < m.Models.Count && m.Models[i.Model].Looks.Count > 0)
                        lookOf[m.Models[i.Model].FileId + "_" + i.Prop] = new KeyValuePair<WorldManifest.ModelEntry, int>(m.Models[i.Model], i.Look);
            if (lookOf.Count == 0) return n;
            Dictionary<string, string> stems = WorldImporter.SharedMaterialStems(folder, m);
            var models = new Dictionary<int, Model>();   // by ModelEntry.Position
            foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
            {
                if (!lookOf.TryGetValue(t.name, out KeyValuePair<WorldManifest.ModelEntry, int> hit)) continue;
                WorldManifest.ModelEntry e = hit.Key;
                if (!models.TryGetValue(e.Position, out Model model)) models[e.Position] = model = Model.Load(m, e, folder, stems);
                if (model == null) continue;
                WorldManifest.Look look = hit.Value >= 0 && hit.Value < e.Looks.Count ? e.Looks[hit.Value] : null;
                if (look != null) ++n.Looked;
                foreach (Renderer r in t.GetComponentsInChildren<Renderer>(true))
                {
                    if (r is ParticleSystemRenderer) continue;
                    Material[] mats = r.sharedMaterials;
                    bool changed = false;
                    for (int s = 0; s < mats.Length; ++s)
                    {
                        Material cur = PropColors.UntintedBase(mats[s]);
                        if (cur == null) continue;
                        int from = model.OwnOf(AssetDatabase.GetAssetPath(cur), r.name, s, mats.Length);
                        if (from < 0) continue;   // not a material of this model: set by hand, or water
                        int to = Target(look, r.name, from);
                        Material want = model.Mat(to);
                        if (want == null) { n.Missing.Add(e.FileId + "/" + model.NameOf(to)); continue; }
                        if (want == cur) continue;
                        mats[s] = want;
                        changed = true;
                        ++n.Slots;
                    }
                    if (!changed || !set) continue;
                    r.sharedMaterials = mats;
                    if (PrefabUtility.IsPartOfPrefabInstance(r)) PrefabUtility.RecordPrefabInstancePropertyModifications(r);
                    EditorUtility.SetDirty(r);
                }
            }
            return n;
        }

        /// The materials.json entry a mesh object named @p node draws under @p look (null: none) instead of entry @p from.
        public static int Target(WorldManifest.Look look, string node, int from)
        {
            if (look == null) return from;
            if (look.Meshes.Count > 0 && look.Meshes.TryGetValue(WorldManifest.ObjectName(node), out int own)) return own;
            return look.Materials.TryGetValue(from, out int to) ? to : from;
        }

        /// One model's materials.json entries and their .mat files.
        sealed class Model
        {
            readonly List<string> paths = new List<string>(), names = new List<string>();
            readonly List<int> of = new List<int>();
            readonly Dictionary<string, List<int>> atPath = new Dictionary<string, List<int>>(StringComparer.Ordinal);
            readonly Dictionary<int, Material> loaded = new Dictionary<int, Material>();
            readonly Dictionary<string, List<int>> slotsOf = new Dictionary<string, List<int>>(StringComparer.Ordinal);   // object name -> the entry of each slot

            public static Model Load(WorldManifest m, WorldManifest.ModelEntry e, string folder, Dictionary<string, string> stems)
            {
                if (!e.Ok || e.Materials == null || !File.Exists(folder + "/" + e.Materials)) return null;
                MaterialsFile f;
                try { f = MaterialsFile.Parse(File.ReadAllText(folder + "/" + e.Materials), folder + "/" + e.Materials); }
                catch (ManifestException) { return null; }   // the Materials step reported it
                var r = new Model();
                for (int i = 0; i < f.Materials.Count; ++i)
                {
                    MaterialsFile.MaterialEntry me = f.Materials[i];
                    string path = WorldImporter.MaterialPath(folder, m, e, me, stems);
                    r.paths.Add(path);
                    r.names.Add(me.Name);
                    r.of.Add(me.LookOf >= 0 ? me.LookOf : i);
                    if (path == null) continue;
                    if (!r.atPath.TryGetValue(path, out List<int> l)) r.atPath[path] = l = new List<int>();
                    l.Add(i);
                }
                Dictionary<string, List<int>> nodes = e.Glb != null ? WorldImporter.GlbNodeMaterials(folder + "/" + e.Glb) : null;
                if (nodes != null)
                    foreach (KeyValuePair<string, List<int>> kv in nodes) r.slotsOf[WorldManifest.ObjectName(kv.Key)] = kv.Value;
                return r;
            }

            /// The model's own material a slot draws whose .mat is at @p path: @p path is that material's or one of its
            /// looks'; -1 when it is neither. Two of the model's materials can share one .mat; the glb tells which it is.
            public int OwnOf(string path, string node, int slot, int slots)
            {
                if (path == null || !atPath.TryGetValue(path, out List<int> l)) return -1;
                if (slotsOf.TryGetValue(WorldManifest.ObjectName(node), out List<int> idx) && idx.Count == slots && idx[slot] >= 0)
                    foreach (int i in l) if (of[i] == idx[slot]) return idx[slot];
                return of[l[0]];
            }

            public string NameOf(int i) { return i >= 0 && i < names.Count ? names[i] : i.ToString(); }

            public Material Mat(int i)
            {
                if (loaded.TryGetValue(i, out Material mat)) return mat;
                mat = i >= 0 && i < paths.Count && paths[i] != null ? AssetDatabase.LoadAssetAtPath<Material>(paths[i]) : null;
                loaded[i] = mat;
                return mat;
            }
        }
    }
}
