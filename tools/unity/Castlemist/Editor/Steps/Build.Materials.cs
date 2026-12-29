// castlemist: WorldImporter.Build, the "Materials" step(s), moved here unchanged from WorldImporter.cs
// (exhaustive-importer WP03, 2026-11-19: one file per import step; Build is a partial class).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            // Step 3.
            public void Materials()
            {
                ctx = MaterialContext.Create(sum.warnings, opts.shader);
                ctx.Uv1InUv4 = m.Uv1InUv4;
                ctx.UnityScale = UnityScale;
                ctx.TessellateCloth = opts.tessellateCloth;
                CastlemistMaterials.VegWindFrom(m.Environment != null ? m.Environment.Wind : null, out ctx.VegWind, out ctx.VegWindGust);
                sum.shaderLine = ctx.Line;
                EnsureFolder(root + "/Materials/terrain");
                EnsureFolder(root + "/Materials/water");
                bool anyKeys = false;
                foreach (WorldManifest.ModelEntry e in m.Models)
                    if (e.Ok && e.Materials != null)
                    {
                        if (e.MaterialKeys.Count > 0) anyKeys = true;
                        else EnsureFolder(root + "/Materials/" + e.AssetId);
                    }
                if (anyKeys) EnsureFolder(root + "/Materials/Shared");
                var shared = new Dictionary<string, Material>(StringComparer.Ordinal);   // variant -> .mat (Task 15d)
                Dictionary<string, string> stems = SharedMaterialStems(root, m);
                if (anyKeys)
                {
                    // An earlier import's .mat files (key-named before 2026-10-21, or a variant gone).
                    var keep = new HashSet<string>(stems.Values, StringComparer.Ordinal);
                    int stale = 0;
                    foreach (string guid in AssetDatabase.FindAssets("t:Material", new[] { root + "/Materials/Shared" }))
                    {
                        string mp = AssetDatabase.GUIDToAssetPath(guid);
                        if (keep.Contains(Path.GetFileNameWithoutExtension(mp))) continue;
                        if (AssetDatabase.DeleteAsset(mp)) ++stale;
                    }
                    if (stale > 0) sum.warnings.Add("materials: " + stale + " Materials/Shared .mat file(s) no material names any more: deleted");
                }

                AssetDatabase.StartAssetEditing();
                try
                {
                    foreach (WorldManifest.ModelEntry e in m.Models)
                    {
                        if (Skip(e)) continue;
                        if (!e.Ok)
                        {
                            // "empty": no drawable meshes, nothing to place; not an error (final review M1).
                            if (e.Status == "empty") continue;
                            sum.warnings.Add("model " + e.FileId + ": status " + e.Status + (e.Error != null ? " (" + e.Error + ")" : "") + ": skipped");
                            continue;
                        }
                        if (e.Materials == null || !Exists(e.Materials, "model " + e.FileId + " materials")) continue;
                        MaterialsFile f;
                        try { f = MaterialsFile.Parse(File.ReadAllText(P(e.Materials)), P(e.Materials)).TakeLayers(e); }
                        catch (ManifestException ex) { sum.errors.Add(ex.Message); continue; }
                        if (f.Poiyomi != "10") sum.warnings.Add(P(e.Materials) + ": poiyomi '" + f.Poiyomi + "', expected '10'");
                        string folder = Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/');
                        var mats = new Dictionary<string, Material>(StringComparer.Ordinal);
                        var entries = new Dictionary<Material, MaterialsFile.MaterialEntry>();
                        var seen = new Dictionary<string, int>(StringComparer.Ordinal);
                        var cutSeen = new Dictionary<string, int>(StringComparer.Ordinal);   // Blender's 63-byte cuts
                        var byIndex = new List<Material>();
                        foreach (MaterialsFile.MaterialEntry me in f.Materials)
                        {
                            byIndex.Add(null);
                            int k;
                            seen.TryGetValue(me.Name, out k);
                            seen[me.Name] = k + 1;
                            if (!me.UsedByMeshes) continue;  // particle-only materials (VRChat export §1)
                            NoteWater(e.Position, me);   // WP09: the water report counts per model, not per shared .mat
                            bool dark = m.DarkDecalRule && e.DarkDecalMaterials.Contains(me.Name);
                            WorldManifest.UvScroll sc = e.UvScroll.FirstOrDefault(u => u.Material == me.Name);
                            Material mat;
                            if (me.Key != null)
                            {
                                // Task 15d: one .mat per key, built from its first used entry; the manifest's
                                // per-model dark decal and uvScroll make a variant of it when they differ.
                                string variant = SharedMaterialVariant(me.Key, dark, sc);
                                if (!shared.TryGetValue(variant, out mat))
                                {
                                    mat = PoiyomiMaterials.BuildModelMaterial(ctx, me, folder, dark, sc,
                                        root + "/Materials/Shared/" + stems[variant] + ".mat");
                                    shared[variant] = mat;
                                }
                            }
                            else
                                mat = PoiyomiMaterials.BuildModelMaterial(ctx, me, folder, dark, sc,
                                    root + "/Materials/" + e.AssetId + "/" + Safe(me.FileName) + ".mat");
                            if (!entries.ContainsKey(mat)) entries[mat] = me;
                            byIndex[byIndex.Count - 1] = mat;
                            if (me.LookOf >= 0) continue;   // no mesh of the .fbx draws a placement's look (PropLooks)
                            // A name only a cut shares keeps the first material's claim (2026-10-25): two long
                            // names alike in their first 63 bytes cut to one key, and the later overwrote it.
                            string full = me.FileName ?? me.Name;
                            foreach (string key in FbxMaterialNames(me, k))
                                if (key == me.Name || key == me.FileName || !mats.ContainsKey(key)) mats[key] = mat;
                            // Blender cuts a material name to 63 bytes; a cut already taken, it cuts one byte
                            // shorter, up to four times, then numbers the 59-byte cut (1011494, six alike:
                            // "..Mega", "..Meg", "..Me", "..M", "..LionsArch", "..LionsArch.001"), in the
                            // file's (the glb's) material order.
                            if (k == 0 && System.Text.Encoding.UTF8.GetByteCount(full) > 63)
                            {
                                string cut = CutUtf8(full, 63);
                                cutSeen.TryGetValue(cut, out int n);
                                cutSeen[cut] = n + 1;
                                if (n > 0)
                                {
                                    string BlenderName(string s0) => n <= 4 ? CutUtf8(s0, 63 - n) : CutUtf8(s0, 59) + "." + (n - 4).ToString("D3");
                                    mats[BlenderName(full)] = mat;
                                    mats[BlenderName(me.Name)] = mat;
                                }
                            }
                        }
                        modelMats[e.Position] = mats;
                        modelEntries[e.Position] = entries;
                        modelByIndex[e.Position] = byIndex;
                    }
                    // 2026-11-20: a refresh of chosen models (Only) leaves the cells' terrain and water materials alone; it rebuilt all
                    // of them before (Syntri and Lowland Shore, 11:03), while asked for 32 models.
                    foreach (WorldManifest.CellEntry c in Only != null ? new List<WorldManifest.CellEntry>() : m.Cells)
                    {
                        if (!UnityTerrainMode && c.HasTerrain && c.Albedo != null && Exists(c.Albedo, "cell " + c.Id + " albedo"))
                            terrainMats[c.Id] = PoiyomiMaterials.BuildSimple(ctx, root + "/Materials/terrain/" + Safe(c.Id) + ".mat",
                                AssetDatabase.LoadAssetAtPath<Texture2D>(P(c.Albedo)), PoiyomiMaterials.Opaque);
                        if (c.WaterTexture != null && Exists(c.WaterTexture, "cell " + c.Id + " water"))
                            waterMats[c.Id] = PoiyomiMaterials.BuildSimple(ctx, root + "/Materials/water/" + Safe(c.Id) + ".mat",
                                AssetDatabase.LoadAssetAtPath<Texture2D>(P(c.WaterTexture)), PoiyomiMaterials.Fade);
                    }
                }
                finally { AssetDatabase.StopAssetEditing(); }
                sum.materials = ctx.Built;
                if (ctx.ColorLayers > 0 || ctx.LayersKept.Count > 0)
                    Debug.Log("CASTLEMIST colour layers: " + ctx.ColorLayers + " material(s) drawn with all of the game's colour textures" +
                              (ctx.LayersKept.Count > 0 ? "; kept as they are: " + string.Join(", ", ctx.LayersKept.Select(k => k.Value + " " + k.Key)) : ""));
            }

            /// The names the .fbx may give material `me`, the k-th (from 0) of
            /// that name in materials.json. Blender names glTF materials that
            /// share a name "<name>", "<name>.001", ... in file order, and cuts a
            /// name to 63 bytes (suffix included); Unity's FBX importer turns ':'
            /// into '_'. materials.json's fileName is the export's own unique,
            /// file-safe form. Measured on Spirit Vale (Task 12).
            static IEnumerable<string> FbxMaterialNames(MaterialsFile.MaterialEntry me, int k)
            {
                string suffix = k > 0 ? "." + k.ToString("D3") : "";
                string b = CutUtf8(me.Name, 63 - suffix.Length) + suffix;
                if (k == 0) yield return me.Name;
                yield return me.FileName;
                yield return b;
                yield return b.Replace(':', '_');
            }

            static string CutUtf8(string s, int maxBytes)
            {
                if (System.Text.Encoding.UTF8.GetByteCount(s) <= maxBytes) return s;
                int n = s.Length;
                while (n > 0 && System.Text.Encoding.UTF8.GetByteCount(s.Substring(0, n)) > maxBytes) --n;
                if (n > 0 && char.IsHighSurrogate(s[n - 1])) --n;
                return s.Substring(0, n);
            }
        }
    }
}
