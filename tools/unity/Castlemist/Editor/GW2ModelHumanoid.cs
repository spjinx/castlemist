// castlemist: Castlemist > Make Humanoid (selected models) and Set Back to Generic, also on the right-click
// menu of the Project window (Assets > Castlemist).
//
// Castlemist writes "<name>.avatar.json" with "kind": "model" beside the .fbx of a plain model whose rig has a
// human body (a creature, an NPC; ripper/avatar_manifest.h write_model_humanoid_manifest). Such a model imports
// as Generic and plays its clips as GW2 does; one quiet Console line says it can become a Humanoid. Nothing
// changes until the owner picks the menu item.
//
//   Make Humanoid        GW2AvatarImport.Apply (bone map, T-pose, checks, restore on failure) and a clip mask
//                        with every transform on, so tail, ears, cloth and hair keep moving (Unity drops every
//                        curve outside the human body without it). Root motion is baked into the pose, so the
//                        body sways and bobs in place as it does as Generic. Lost: the few bones between two
//                        human bones (pelvis, middle spine) stand still, and the report names them.
//   Set Back to Generic  the rig type and avatar setup from before, and no clip list when it holds nothing but
//                        the file's own clips. Changing Rig > Animation Type by hand works too, and stays.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist.Avatar
{
    public class GW2ModelHumanoid : AssetPostprocessor
    {
        const string MakeName = "Make Humanoid", BackName = "Set Back to Generic";
        public const string MakeMenu = "Castlemist/" + MakeName + " (selected models)";
        public const string BackMenu = "Castlemist/" + BackName + " (selected models)";
        const string Log = "CASTLEMIST gw2 humanoid: ";

        [MenuItem(MakeMenu)]
        static void Make() => ForSelection(MakeName, MakeHumanoid);
        [MenuItem(BackMenu)]
        static void Back() => ForSelection(BackName, SetBackToGeneric);
        [MenuItem("Assets/Castlemist/" + MakeName)]
        static void MakeAsset() => Make();
        [MenuItem("Assets/Castlemist/" + BackName)]
        static void BackAsset() => Back();
        [MenuItem(MakeMenu, true), MenuItem(BackMenu, true), MenuItem("Assets/Castlemist/" + MakeName, true), MenuItem("Assets/Castlemist/" + BackName, true)]
        static bool AnySelected() => Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).Any(p => IsFbx(p) || AssetDatabase.IsValidFolder(p));

        static bool IsFbx(string p) => p.EndsWith(".fbx", StringComparison.OrdinalIgnoreCase);

        /// The selected .fbx files, and those directly inside selected folders.
        internal static List<string> SelectedModels()
        {
            var found = new List<string>();
            foreach (string p in Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath))
            {
                if (IsFbx(p)) found.Add(p);
                else if (AssetDatabase.IsValidFolder(p)) found.AddRange(Directory.GetFiles(p).Where(IsFbx).Select(f => f.Replace('\\', '/')));
            }
            return found.Distinct().ToList();
        }

        static void ForSelection(string title, Func<string, string> act)
        {
            List<string> models = SelectedModels();
            if (models.Count == 0) { Debug.LogWarning(Log + "there is no .fbx in the selected folder"); return; }
            try
            {
                for (int i = 0; i < models.Count; ++i)
                {
                    if (EditorUtility.DisplayCancelableProgressBar(title, Path.GetFileName(models[i]), (float)i / models.Count))
                    {
                        Debug.Log(Log + "stopped after " + i + " of " + models.Count + " models");
                        break;
                    }
                    try { Debug.Log("CASTLEMIST " + act(models[i]), AssetDatabase.LoadMainAssetAtPath(models[i])); }
                    catch (AvatarImportException e) { Debug.LogError(Log + models[i] + ": " + e.Message); }
                }
            }
            finally { EditorUtility.ClearProgressBar(); }
        }

        /// Makes @p fbx a Humanoid. Returns a one-line report; throws AvatarImportException with the reason, the
        /// model unchanged.
        public static string MakeHumanoid(string fbx)
        {
            if (!GW2AvatarImport.HasManifest(fbx))
                throw new AvatarImportException("this model stays as it is: Castlemist found no human body in it (or the .avatar.json from the export " +
                                                "folder was not copied). A Humanoid needs two arms, two legs and an upright back, so animals can't be one");
            string line = GW2AvatarImport.Apply(fbx);
            return ReadManifest(fbx) == Kind.Model
                ? line + " To undo: Castlemist > " + BackName + "."
                : line;
        }

        /// What a Humanoid plays differently from the Generic model, in one or two sentences.
        internal static string WhatIsLost(IList<string> held) =>
            "Tail, ears, cloth and hair still move. " +
            (held.Count == 0 ? "" : "Lost: " + string.Join(", ", held.Take(8)) + (held.Count > 8 ? " and " + (held.Count - 8) + " more" : "") +
                                    " can't move on their own in a Humanoid, so cloth and tail may sit a little off. ") +
            "Fingers bend in a simpler way.";

        /// Makes @p fbx Generic again, as it was before MakeHumanoid.
        public static string SetBackToGeneric(string fbx)
        {
            var imp = AssetImporter.GetAtPath(fbx) as ModelImporter;
            if (imp == null) throw new AvatarImportException("not a model");
            if (imp.animationType != ModelImporterAnimationType.Human) return "gw2 humanoid: " + fbx + " is not a Humanoid, nothing to do";
            imp.animationType = ModelImporterAnimationType.Generic;
            imp.avatarSetup = ModelImporterAvatarSetup.NoAvatar;
            ModelImporterClipAnimation[] defaults = imp.defaultClipAnimations;
            if (imp.clipAnimations.Length > 0 && ReadManifest(fbx) == Kind.Model)
            {
                ModelImporterClipAnimation[] clips = imp.clipAnimations;
                imp.clipAnimations = clips.Length == defaults.Length && clips.All(c => defaults.Any(d => SameButForUs(c, d)))
                    ? new ModelImporterClipAnimation[0]
                    : clips;
            }
            imp.SaveAndReimport();
            return "gw2 humanoid: " + fbx + " is Generic again";
        }

        /// True for a plain model that is a Humanoid now, made by MakeHumanoid.
        public static bool IsOurs(string fbx) =>
            AssetImporter.GetAtPath(fbx) is ModelImporter imp && imp.animationType == ModelImporterAnimationType.Human &&
            AvatarHumanoidMap.ReadPoseTag(imp.userData) != null && ReadManifest(fbx) == Kind.Model;

        // ---- The clips ----

        /// The clip list a Humanoid needs: the importer's own (else the file's), without clips the file no longer
        /// has, with the ones it has gained, each with a mask that has every one of @p paths on. A clip with a
        /// mask file of the owner's keeps it. Null when the importer holds all of that already.
        internal static ModelImporterClipAnimation[] HumanoidClips(ModelImporter imp, IList<string> paths)
        {
            ModelImporterClipAnimation[] had = imp.clipAnimations, defaults = imp.defaultClipAnimations;
            List<ModelImporterClipAnimation> list = had.Where(c => defaults.Any(d => d.takeName == c.takeName)).ToList();
            list.AddRange(defaults.Where(d => had.All(c => c.takeName != d.takeName)));
            if (list.Count == 0) return had.Length == 0 ? null : list.ToArray();

            string key = AvatarHumanoidMap.PathsKey(paths);
            bool same = had.Length == list.Count && AvatarHumanoidMap.ReadTag(imp.userData, AvatarHumanoidMap.MaskTag) == key &&
                        list.All(c => c.maskType == ClipAnimationMaskType.CreateFromThisModel || c.maskType == ClipAnimationMaskType.CopyFromOther);
            if (same) return null;

            var all = new AvatarMask { transformCount = paths.Count };
            for (int i = 0; i < paths.Count; ++i) { all.SetTransformPath(i, paths[i]); all.SetTransformActive(i, true); }
            foreach (ModelImporterClipAnimation c in list)
            {
                if (c.maskType == ClipAnimationMaskType.CopyFromOther) continue;
                if (c.maskType != ClipAnimationMaskType.CreateFromThisModel)
                {
                    c.lockRootRotation = c.lockRootHeightY = c.lockRootPositionXZ = true;  // "Bake Into Pose"
                    c.keepOriginalOrientation = c.keepOriginalPositionY = c.keepOriginalPositionXZ = true;
                }
                c.maskType = ClipAnimationMaskType.CreateFromThisModel;
                c.ConfigureClipFromMask(all);
            }
            Object.DestroyImmediate(all);
            return list.ToArray();
        }

        // Equal but for what HumanoidClips sets.
        static bool SameButForUs(ModelImporterClipAnimation a, ModelImporterClipAnimation b) =>
            a.name == b.name && a.takeName == b.takeName && a.maskType != ClipAnimationMaskType.CopyFromOther &&
            Mathf.Abs(a.firstFrame - b.firstFrame) < 0.01f && Mathf.Abs(a.lastFrame - b.lastFrame) < 0.01f &&
            a.loop == b.loop && a.loopTime == b.loopTime && a.loopPose == b.loopPose && a.cycleOffset == b.cycleOffset &&
            a.mirror == b.mirror && a.wrapMode == b.wrapMode && a.rotationOffset == b.rotationOffset && a.heightOffset == b.heightOffset &&
            a.heightFromFeet == b.heightFromFeet && a.hasAdditiveReferencePose == b.hasAdditiveReferencePose &&
            a.events.Length == b.events.Length && a.curves.Length == b.curves.Length;

        // ---- The Console lines ----

        enum Kind { None, Model, Avatar }

        static Kind ReadManifest(string fbx)
        {
            string manifest = AvatarHumanoidMap.ManifestPath(fbx);
            if (!File.Exists(manifest)) return Kind.None;
            try { return AvatarHumanoidMap.IsModelManifest(File.ReadAllText(manifest)) ? Kind.Model : Kind.Avatar; }
            catch (IOException) { return Kind.None; }
        }

        /// The .fbx a path is about: itself, or the model a "<name>.avatar.json" sits beside.
        internal static string ModelFor(string path)
        {
            if (string.IsNullOrEmpty(path)) return null;
            if (IsFbx(path)) return path;
            const string tail = ".avatar.json";
            return path.EndsWith(tail, StringComparison.OrdinalIgnoreCase) ? path.Substring(0, path.Length - tail.Length) + ".fbx" : null;
        }

        /// The model could become a Humanoid and never was one.
        internal static bool CanBeHumanoid(string fbx) =>
            AssetImporter.GetAtPath(fbx) is ModelImporter imp && imp.animationType != ModelImporterAnimationType.Human &&
            AvatarHumanoidMap.ReadPoseTag(imp.userData) == null && ReadManifest(fbx) == Kind.Model;

        // A Humanoid of ours whose file was exported again with other clips: Unity goes on importing the old list.
        static bool ClipsChanged(string fbx)
        {
            if (!IsOurs(fbx)) return false;
            var imp = (ModelImporter)AssetImporter.GetAtPath(fbx);
            var has = new HashSet<string>(imp.clipAnimations.Select(c => c.takeName));
            return has.Count > 0 && !has.SetEquals(imp.defaultClipAnimations.Select(c => c.takeName));
        }

        // Once per editor session for each model: SessionState outlives a script reload.
        static bool First(string what, string fbx)
        {
            string key = "castlemist-humanoid-" + what + ":" + fbx;
            if (SessionState.GetBool(key, false)) return false;
            SessionState.SetBool(key, true);
            return true;
        }

        static void OnPostprocessAllAssets(string[] imported, string[] deleted, string[] moved, string[] movedFrom)
        {
            List<string> models = imported.Select(ModelFor).Where(f => f != null).Distinct().ToList();
            List<string> can = models.Where(f => CanBeHumanoid(f) && First("can", f)).ToList();
            if (can.Count > 0)
                Debug.Log(Log + (can.Count == 1 ? can[0] + " has a human body. " : can.Count + " new models have a human body (" + Names(can) + "). ") +
                          "To use it as a Unity Humanoid, select it and pick Castlemist > " + MakeName + ". Nothing was changed.");
            List<string> old = models.Where(f => ClipsChanged(f) && First("clips", f)).ToList();
            if (old.Count > 0)
                Debug.Log(Log + "the animations changed in " + Names(old) + ". Select it and pick Castlemist > " + MakeName + " again to get the new ones.");
        }

        static string Names(List<string> paths) =>
            string.Join(", ", paths.Take(3).Select(Path.GetFileName)) + (paths.Count > 3 ? " and " + (paths.Count - 3) + " more" : "");
    }
}
