// castlemist: Castlemist > Set Up Selected Model (2026-12-19, Unity onboarding U2). One exported model folder
// (Castlemist's "Export for VRChat (Model)": <name>.fbx, materials.json, Textures/) dragged into Assets came in
// about 40 times too big, with Unity's Standard materials (colour and normal only) and its normal map marked as
// a plain texture. This sets, for the selected .fbx:
//   scale     Scale Factor 0.0254 (GW2 measures in inches); an avatar export (an avatar's .avatar.json beside it)
//             is already in metres and keeps 1
//   axes      the importer's bake-axis setting, as for every castlemist .fbx (CastlemistPostprocessor)
//   textures  the import type by role, only for the textures this model's materials.json names (by "<Mat> - <Role>"
//             or a world's "<sha1>_<Role>", CastlemistPostprocessor.RoleOf) and the .fbx's own copies
//             ("<name> Textures/", "<name>.fbm/") by Blender's names ("... NORMAL MAP ..."). A BaseColor map keeps
//             its alpha.
//   materials one GW2 material per materials.json entry in <folder>/Materials, as Import NPC Model Folder builds
//             them (PoiyomiMaterials.BuildModelMaterial: Castlemist/GW2, or Poiyomi / Standard when the GW2
//             shaders don't compile), remapped onto the .fbx
// Materials and .fbx material links that are already there are kept unless the caller asks to replace them (the
// menu asks the user). Afterwards it counts the .fbx's material slots that still show its own materials.
// Safe to run again. Batch: -executeMethod Castlemist.ModelSetup.Batch -castlemistModel Assets/<folder>/<name>.fbx
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class ModelSetup
    {
        public const float InchesToMetres = 0.0254f;
        public const string MenuPath = "Castlemist/Set Up Selected Model";

        [MenuItem(MenuPath)]
        static void Menu()
        {
            string fbx = SelectedFbx();
            if (fbx == null)
            {
                EditorUtility.DisplayDialog("Set Up Model", "Click the model's .fbx in the Project window first.", "OK");
                return;
            }
            Result r = RunWithDialog(fbx);
            if (r != null) Debug.Log("CASTLEMIST " + r.Line);
        }

        [MenuItem(MenuPath, true)]
        static bool MenuValid() { return SelectedFbx() != null; }

        /// Sets up @p fbx, asking first when it would replace materials or links that are already there, and says
        /// how it went in a dialog. Null when the user cancelled.
        public static Result RunWithDialog(string fbx)
        {
            Existing ex = FindExisting(fbx);
            bool replace = false;
            if (ex.Materials > 0 || ex.Links > 0)
            {
                int choice = EditorUtility.DisplayDialogComplex("Set Up Model",
                    "This model already has " + ex.Materials + " material(s) in its Materials folder and " + ex.Links +
                    " material link(s) on the .fbx.\n\nKeep: leave those as they are and add only what is missing.\n" +
                    "Replace: build them again from the export. Changes you made to them are lost.",
                    "Keep", "Cancel", "Replace");
                if (choice == 1) return null;
                replace = choice == 2;
            }
            Result r = Setup(fbx, replace);
            string msg = !r.Ok ? "Could not set it up: " + r.Error :
                         r.SlotsMissed > 0 ? "Done, but " + r.SlotsMissed + " of " + r.Slots + " material slots still use the model's own materials. See the Console." :
                         r.Warnings.Count > 0 ? "Done. Some notes are in the Console." : "Done.";
            EditorUtility.DisplayDialog("Set Up Model", msg, "OK");
            return r;
        }

        /// The .fbx selected in the Project window, or the only one in a selected folder; null otherwise.
        public static string SelectedFbx()
        {
            Object o = Selection.activeObject;
            if (o == null) return null;
            string p = AssetDatabase.GetAssetPath(o);
            if (string.IsNullOrEmpty(p)) return null;
            if (p.EndsWith(".fbx", StringComparison.OrdinalIgnoreCase)) return p;
            if (!AssetDatabase.IsValidFolder(p)) return null;
            string[] fbx = Directory.GetFiles(p, "*.fbx").Select(x => x.Replace('\\', '/')).ToArray();
            return fbx.Length == 1 ? fbx[0] : null;
        }

        /// The scale factor for a model folder: 1 for an avatar export (metres), else 0.0254 (GW2 inches).
        public static float ScaleFor(string folder)
        {
            return ScaleFor(Directory.GetFiles(folder).Select(Path.GetFileName), n => IsAvatarManifest(Path.Combine(folder, n)));
        }

        /// The same from the folder's file names; @p isAvatar tells an avatar's .avatar.json from a plain model's
        /// (a model with a human body has one too, but stays in inches).
        public static float ScaleFor(IEnumerable<string> folderFileNames, Func<string, bool> isAvatar)
        {
            return folderFileNames.Any(n => n.EndsWith(".avatar.json", StringComparison.OrdinalIgnoreCase) && isAvatar(n)) ? 1f : InchesToMetres;
        }

        /// True for an avatar's manifest: it is there and does not say it belongs to a plain model.
        public static bool IsAvatarManifest(string path)
        {
            try { return File.Exists(path) && !Avatar.AvatarHumanoidMap.IsModelManifest(File.ReadAllText(path)); }
            catch (IOException) { return true; }
        }

        static readonly Regex BlenderRole = new Regex(@"\s(BASE COLOR|NORMAL MAP|METALLIC ROUGHNESS|METALLIC|ROUGHNESS|OCCLUSION|SPECULAR|EMISSIVE|ALPHA)\s",
                                                      RegexOptions.None, TimeSpan.FromSeconds(1));

        /// A texture's role from its file name (no extension): Castlemist's "<Mat> - <Role>", a world's pooled
        /// "<sha1>_<Role>", or the names Blender gives the .fbx's own copies ("<Mat> BASE COLOR <id>", ...).
        public static CastlemistPostprocessor.Role RoleOfTexture(string stem)
        {
            CastlemistPostprocessor.Role r = CastlemistPostprocessor.RoleOf(stem);
            if (r != CastlemistPostprocessor.Role.Unknown) return r;
            r = CastlemistPostprocessor.RoleOfPooled(stem);
            if (r != CastlemistPostprocessor.Role.Unknown) return r;
            Match m = BlenderRole.Match(" " + stem + " ");
            if (!m.Success) return CastlemistPostprocessor.Role.Unknown;
            switch (m.Groups[1].Value)
            {
                case "BASE COLOR": return CastlemistPostprocessor.Role.BaseColor;
                case "NORMAL MAP": return CastlemistPostprocessor.Role.Normal;
                case "EMISSIVE": return CastlemistPostprocessor.Role.Colour;
                default: return CastlemistPostprocessor.Role.Data;   // metallic, roughness, occlusion, specular, alpha
            }
        }

        public sealed class Result
        {
            public bool Ok;
            public string Fbx, Error, Shader;
            public float Scale;
            public int TexturesFixed, Materials, MaterialsKept;
            /// The .fbx's material slots after the setup, and how many still show the .fbx's own (or no) material.
            public int Slots, SlotsMissed;
            public List<string> Warnings = new List<string>();

            public string Line
            {
                get
                {
                    if (!Ok) return "model setup: " + Error;
                    return "model setup " + Fbx + ": scale " + Scale.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture) +
                           ", " + TexturesFixed + " texture(s) fixed, " + Materials + " GW2 material(s) on " + Shader +
                           (MaterialsKept > 0 ? " (" + MaterialsKept + " kept as they were)" : "") +
                           ", " + (Slots - SlotsMissed) + " of " + Slots + " material slot(s) linked" +
                           (Warnings.Count > 0 ? " | " + string.Join(" | ", Warnings.Distinct().Take(6)) : "");
                }
            }
        }

        /// What a setup of @p fbx would replace: .mat files already at the paths it writes, and material links
        /// (remaps) already on the .fbx.
        public struct Existing { public int Materials, Links; }

        public static Existing FindExisting(string fbx)
        {
            var ex = new Existing();
            var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
            if (mi != null) ex.Links = mi.GetExternalObjectMap().Count(kv => kv.Key.type == typeof(Material) && kv.Value != null);
            string folder = Path.GetDirectoryName(fbx).Replace('\\', '/');
            string matsPath = folder + "/materials.json";
            if (!File.Exists(matsPath)) return ex;
            try
            {
                MaterialsFile mf = MaterialsFile.Parse(File.ReadAllText(matsPath), matsPath);
                foreach (MaterialsFile.MaterialEntry me in mf.Materials)
                    if (me.UsedByMeshes && File.Exists(MaterialPath(folder, me))) ++ex.Materials;
            }
            catch (ManifestException) { }
            catch (IOException) { }
            return ex;
        }

        static string MaterialPath(string folder, MaterialsFile.MaterialEntry me) { return folder + "/Materials/" + Safe(me.FileName ?? me.Name) + ".mat"; }

        /// Sets up @p fbx (see the top of the file). @p replaceExisting: build again the .mat files that are already
        /// there and overwrite the .fbx's material links; otherwise those are kept.
        public static Result Setup(string fbx, bool replaceExisting = false)
        {
            var res = new Result { Fbx = fbx };
            string folder = Path.GetDirectoryName(fbx).Replace('\\', '/');
            string stem = Path.GetFileNameWithoutExtension(fbx);
            string matsPath = folder + "/materials.json";
            var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
            if (mi == null) { res.Error = fbx + " is not imported as a model yet. Wait for Unity to finish importing."; return res; }
            res.Scale = ScaleFor(folder);
            bool avatar = res.Scale == 1f;
            MaterialsFile mf = null;
            string matsText = null;
            if (File.Exists(matsPath))
            {
                try { matsText = File.ReadAllText(matsPath); mf = MaterialsFile.Parse(matsText, matsPath); }
                catch (ManifestException ex) { res.Error = ex.Message; return res; }
            }
            else if (!avatar) { res.Error = "no materials.json beside " + fbx + ". Copy the whole export folder, not just the .fbx."; return res; }
            else res.Warnings.Add("no materials.json: the model keeps its own materials");

            // 1. Textures, so the materials below pick up the right types: the ones materials.json names, and the
            //    .fbx's own copies (folders named after it).
            var pngs = new List<string>();
            if (matsText != null)
                foreach (string rel in SetupCheck.TextureFiles(matsText))
                {
                    string p = AssetPathOf(folder, rel);
                    if (p != null && !pngs.Contains(p)) pngs.Add(p);
                }
            foreach (string d in new[] { folder + "/" + stem + " Textures", folder + "/" + stem + ".fbm" })
                if (Directory.Exists(d))
                    foreach (string png in Directory.GetFiles(d, "*.png", SearchOption.AllDirectories))
                        pngs.Add(png.Replace('\\', '/'));
            var changed = new List<TextureImporter>();
            var baseColors = new List<TextureImporter>();
            foreach (string png in pngs)
            {
                var ti = AssetImporter.GetAtPath(png) as TextureImporter;
                if (ti == null) continue;
                CastlemistPostprocessor.Role role = RoleOfTexture(Path.GetFileNameWithoutExtension(png));
                bool c = CastlemistPostprocessor.ApplyRoleSettings(ti, role);
                if (role == CastlemistPostprocessor.Role.BaseColor)
                {
                    baseColors.Add(ti);
                    if (ti.alphaSource == TextureImporterAlphaSource.None && ti.DoesSourceTextureHaveAlpha())
                    {
                        ti.alphaSource = TextureImporterAlphaSource.FromInput;
                        c = true;
                    }
                }
                if (c) changed.Add(ti);
            }
            if (changed.Count > 0)
            {
                AssetDatabase.StartAssetEditing();
                try { foreach (TextureImporter ti in changed) ti.SaveAndReimport(); }
                finally { AssetDatabase.StopAssetEditing(); }
            }
            res.TexturesFixed = changed.Count;
            foreach (TextureImporter ti in baseColors)
                if (ti.alphaSource == TextureImporterAlphaSource.None && ti.DoesSourceTextureHaveAlpha())
                    res.Warnings.Add(Path.GetFileName(ti.assetPath) + ": its alpha is off, so see-through parts may look solid");

            // 2. GW2 materials, as NpcImporter builds them (one .mat per entry, Blender's names remapped). A .mat
            //    that is already there is kept unless replaceExisting.
            var remap = new Dictionary<string, Material>(StringComparer.Ordinal);
            if (mf != null)
            {
                var ctx = MaterialContext.Create(res.Warnings, ShaderMode.Castlemist);
                ctx.UnityScale = InchesToMetres;   // metres per GW2 unit: an avatar file is already in metres, its scale factor is 1
                res.Shader = ctx.Shader != null ? ctx.Shader.name : "none";
                string matFolder = folder + "/Materials";
                if (!AssetDatabase.IsValidFolder(matFolder)) AssetDatabase.CreateFolder(folder, "Materials");
                var seen = new Dictionary<string, int>(StringComparer.Ordinal);
                foreach (MaterialsFile.MaterialEntry me in mf.Materials)
                {
                    seen.TryGetValue(me.Name, out int k);
                    seen[me.Name] = k + 1;
                    if (!me.UsedByMeshes) continue;
                    string matPath = MaterialPath(folder, me);
                    Material mat = replaceExisting ? null : AssetDatabase.LoadAssetAtPath<Material>(matPath);
                    if (mat != null) ++res.MaterialsKept;
                    else mat = PoiyomiMaterials.BuildModelMaterial(ctx, me, folder, false, null, matPath);
                    string suffix = k > 0 ? "." + k.ToString("D3") : "";
                    foreach (string key in new[] { me.Name + suffix, me.FileName, (me.Name + suffix).Replace(':', '_') })
                        if (key != null && !remap.ContainsKey(key)) remap[key] = mat;
                    ++res.Materials;
                }
            }
            else res.Shader = "the model's own";

            // 3. The .fbx: scale, axes, materials. A link that is already there stays unless replaceExisting.
            CastlemistPostprocessor.ApplyModelSettings(mi, Path.GetFileName(fbx));
            bool rescaled = Mathf.Abs(mi.globalScale - res.Scale) > 1e-5f;
            mi.globalScale = res.Scale;
            mi.importCameras = false;
            mi.importLights = false;
            Dictionary<AssetImporter.SourceAssetIdentifier, Object> links = mi.GetExternalObjectMap();
            void Link(string name, Material target)
            {
                var id = new AssetImporter.SourceAssetIdentifier(typeof(Material), name);
                if (!replaceExisting && links.TryGetValue(id, out Object had) && had != null) return;
                mi.AddRemap(id, target);
            }
            foreach (KeyValuePair<string, Material> kv in remap) Link(kv.Key, kv.Value);
            foreach (Object sub in AssetDatabase.LoadAllAssetRepresentationsAtPath(fbx))
            {
                if (!(sub is Material fm) || remap.ContainsKey(fm.name)) continue;
                Match mm = Regex.Match(fm.name, @"^(.*)\.\d{3}$");
                if (mm.Success && remap.TryGetValue(mm.Groups[1].Value, out Material target)) Link(fm.name, target);
            }
            mi.SaveAndReimport();
            // A model made Humanoid at the old size: its avatar holds the old bone positions.
            if (rescaled && Avatar.GW2ModelHumanoid.IsOurs(fbx))
            {
                try { Avatar.GW2AvatarImport.Apply(fbx); }
                catch (Avatar.AvatarImportException ex) { res.Warnings.Add("the Humanoid rig does not fit the new size: " + ex.Message); }
            }
            AssetDatabase.SaveAssets();

            // 4. Did the materials reach the .fbx's slots?
            if (mf != null) CountSlots(fbx, res);
            res.Ok = true;
            return res;
        }

        /// The asset path of @p rel (a materials.json "file", maybe with "../") under @p folder, or null when it is
        /// outside Assets.
        static string AssetPathOf(string folder, string rel)
        {
            string project = Path.GetDirectoryName(Application.dataPath).Replace('\\', '/') + "/";
            string full = Path.GetFullPath(Path.Combine(folder, rel)).Replace('\\', '/');
            if (!full.StartsWith(project + "Assets/", StringComparison.OrdinalIgnoreCase)) return null;
            return full.Substring(project.Length);
        }

        static void CountSlots(string fbx, Result res)
        {
            var asset = AssetDatabase.LoadAssetAtPath<GameObject>(fbx);
            if (asset == null) return;
            foreach (Renderer r in asset.GetComponentsInChildren<Renderer>(true))
                foreach (Material m in r.sharedMaterials)
                {
                    ++res.Slots;
                    if (m == null || AssetDatabase.GetAssetPath(m) == fbx) ++res.SlotsMissed;
                }
            if (res.SlotsMissed > 0)
                res.Warnings.Add(res.SlotsMissed + " of " + res.Slots + " material slot(s) still use the .fbx's own material: their names don't match materials.json");
        }

        /// A model looks set up: the scale factor its folder needs and, when it has a materials.json, material links
        /// on the .fbx. Cheap enough to run when the selection changes.
        public static bool LooksSetUp(string fbx)
        {
            var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
            if (mi == null) return false;
            string folder = Path.GetDirectoryName(fbx).Replace('\\', '/');
            if (Mathf.Abs(mi.globalScale - ScaleFor(folder)) > 1e-5f) return false;
            return !File.Exists(folder + "/materials.json") ||
                   mi.GetExternalObjectMap().Any(kv => kv.Key.type == typeof(Material) && kv.Value != null);
        }

        static string Safe(string s)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s.Trim();
        }

        /// Batch mode: sets up -castlemistModel <Assets/...fbx> and prints "MODEL_SETUP ... OK" with the model's
        /// height in metres and each renderer's materials and shaders, and the normal maps' types. Exit 0 when the
        /// setup ran, every renderer has a non-Standard material, and every "Normal" texture is a normal map.
        public static void Batch()
        {
            string[] args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, "-castlemistModel");
            string fbx = i >= 0 && i + 1 < args.Length ? args[i + 1] : null;
            bool ok = false;
            try
            {
                if (fbx == null) { Debug.LogError("MODEL_SETUP missing -castlemistModel"); return; }
                AssetDatabase.Refresh();
                Result r = Setup(fbx);
                Debug.Log("MODEL_SETUP " + r.Line);
                if (!r.Ok) return;
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(fbx);
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(asset);
                try
                {
                    Renderer[] rs = inst.GetComponentsInChildren<Renderer>(true);
                    Bounds b = rs.Length > 0 ? rs[0].bounds : new Bounds();
                    foreach (Renderer x in rs) b.Encapsulate(x.bounds);
                    Debug.Log("MODEL_SETUP size=" + b.size.ToString("F2") + " m (scale factor " + r.Scale + ")");
                    bool allGw2 = true;
                    foreach (Renderer x in rs)
                        foreach (Material m in x.sharedMaterials)
                        {
                            string sh = m != null && m.shader != null ? m.shader.name : "none";
                            Debug.Log("MODEL_SETUP renderer " + x.name + ": " + (m != null ? m.name : "null") + " on " + sh);
                            if (m == null || sh == "Standard" || AssetDatabase.GetAssetPath(m) == fbx) allGw2 = false;
                        }
                    string folder = Path.GetDirectoryName(fbx).Replace('\\', '/');
                    bool normalsOk = true;
                    foreach (string png in Directory.GetFiles(folder, "*.png", SearchOption.AllDirectories))
                    {
                        string p = png.Replace('\\', '/');
                        var ti = AssetImporter.GetAtPath(p) as TextureImporter;
                        if (ti == null) continue;
                        CastlemistPostprocessor.Role role = RoleOfTexture(Path.GetFileNameWithoutExtension(p));
                        Debug.Log("MODEL_SETUP texture " + p.Substring(folder.Length + 1) + ": " + role + " type=" + ti.textureType + " sRGB=" + ti.sRGBTexture);
                        if (role == CastlemistPostprocessor.Role.Normal && ti.textureType != TextureImporterType.NormalMap) normalsOk = false;
                        if (role == CastlemistPostprocessor.Role.Data && ti.sRGBTexture) normalsOk = false;
                    }
                    ok = allGw2 && normalsOk && r.SlotsMissed == 0 && b.size.y > 0.05f && b.size.y < 10f;
                    Debug.Log("MODEL_SETUP " + (ok ? "OK" : "FAIL") + " gw2Materials=" + allGw2 + " textureTypes=" + normalsOk + " slotsMissed=" + r.SlotsMissed);
                }
                finally { Object.DestroyImmediate(inst); }
            }
            finally { EditorApplication.Exit(ok ? 0 : 1); }
        }
    }
}
