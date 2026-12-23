// castlemist avatar import (G2-T3): the avatar .fbx as a Unity humanoid, mapped from its
// manifest ("<name>.avatar.json", character-vrchat) instead of Unity's auto-mapper.
// Castlemist > Avatar > Import Humanoid from Manifest (selected avatar .fbx); GW2Animator.Build
// runs it first when the manifest is there. A plain model export with a humanoid rig carries
// the same manifest ("kind": "model"): Castlemist > Make Humanoid (GW2ModelHumanoid) applies it,
// and such a model also gets a T-pose worked out from its rest pose (LevelArms) and its clips a
// mask that keeps the bones outside the human body moving (GW2ModelHumanoid.HumanoidClips).
//
//   - Rig: Animation Type Humanoid, Avatar Definition "Create From This Model", no auto-mapping.
//   - HumanDescription.human: one HumanBone per manifest entry (AvatarHumanoidMap). Jaw is mapped
//     (owner Q8): its bone is "JawBone". Limits: an existing limit is kept for every pair mapped
//     again; new pairs get Unity's defaults (AvatarHumanoidMap.KeepLimits). Twist and stretch are
//     kept; set to Unity's defaults only when the description never held a human mapping.
//   - HumanDescription.skeleton: what Unity's Configure Avatar records (R14-F01): every transform
//     of an instance of the model (deoptimized when Optimize Game Objects is on), depth-first from
//     the root "<model>(Clone)", each with its parent's name, and skeletonHasParents set. Which
//     pose it carries: AvatarHumanoidMap.ChoosePose (a Configure Avatar pose is kept while the
//     file's rest pose is unchanged; the file pose otherwise). The file pose's key goes in the
//     importer's userData ("castlemist-humanoid-pose:<key>"), other userData kept. For a plain
//     model the file pose is written with its arms turned level; the key stays the file's.
//   - Before writing anything, the proposed description is built into an Avatar on that instance
//     (AvatarBuilder.BuildHumanAvatar); a rejected one stops here, the importer untouched.
//   - Then the settings are written and reimported. If Unity's Avatar is still not the mapped
//     humanoid, the previous settings (animation type, avatar setup, source avatar, description,
//     auto-mapping, clips, userData) are written back and reimported (R14-F02), and the error says why
//     and whether the restore held.
//   - Idempotent: when the importer already holds all of this, nothing is written or reimported.
//   - Fails loudly (AvatarImportException, logged as an error) naming the bone or the cause.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

[assembly: InternalsVisibleTo("Castlemist.Avatar.Editor.Tests")]

namespace Castlemist.Avatar
{
    public static class GW2AvatarImport
    {
        /// The selected .fbx, for the Avatar package's menu item (GW2AvatarImportMenu). The code
        /// lives here, in the base package, so a plain model with a human rig can become a Humanoid
        /// without the Avatar package or the VRChat SDK (GW2ModelHumanoid).
        public static void ApplyToSelection()
        {
            string path = Selection.activeObject != null ? AssetDatabase.GetAssetPath(Selection.activeObject) : null;
            if (string.IsNullOrEmpty(path) || !path.EndsWith(".fbx", StringComparison.OrdinalIgnoreCase))
            {
                Debug.LogError("CASTLEMIST gw2 humanoid: select an .fbx that has its .avatar.json beside it (a Character Ripper avatar, or a model with a humanoid rig)");
                return;
            }
            try { Debug.Log("CASTLEMIST " + Apply(path)); }
            catch (AvatarImportException e) { Debug.LogError("CASTLEMIST gw2 humanoid: " + path + ": " + e.Message); }
        }

        /// True when the .fbx has an avatar manifest beside it.
        public static bool HasManifest(string fbxPath) =>
            !string.IsNullOrEmpty(fbxPath) && File.Exists(AvatarHumanoidMap.ManifestPath(fbxPath));

        /// Tests only: when set, called with the reimported Avatar; a non-null result fails the
        /// check after the reimport (so the restore path runs whatever Unity accepts).
        internal static Func<UnityEngine.Avatar, string> FaultAfterReimport;

        /// Imports the .fbx as a humanoid mapped from its manifest; returns a one-line report.
        /// Throws AvatarImportException, naming the bone or the cause, when it cannot; the
        /// importer then holds what it held before.
        public static string Apply(string fbxPath)
        {
            var imp = AssetImporter.GetAtPath(fbxPath) as ModelImporter;
            if (imp == null) throw new AvatarImportException("not a model: " + fbxPath);
            string manifestPath = AvatarHumanoidMap.ManifestPath(fbxPath);
            if (!File.Exists(manifestPath)) throw new AvatarImportException("no avatar manifest " + manifestPath);
            string manifestText = File.ReadAllText(manifestPath);
            bool plainModel = AvatarHumanoidMap.IsModelManifest(manifestText);
            List<HumanoidBone> map = AvatarHumanoidMap.FromManifest(manifestText);
            foreach (HumanoidBone b in map)
                if (Array.IndexOf(HumanTrait.BoneName, b.HumanName) < 0)
                    throw new AvatarImportException("humanoid bone '" + b.Human + "': Unity has no human bone '" + b.HumanName + "'");

            var model = AssetDatabase.LoadAssetAtPath<GameObject>(fbxPath);
            if (model == null) throw new AvatarImportException("cannot load " + fbxPath);

            // A copy of the model in a preview scene, as Configure Avatar instantiates it: its root is
            // "<model>(Clone)" and, deoptimized, it shows every transform of the file.
            Scene scene = EditorSceneManager.NewPreviewScene();
            var notes = new List<string>();
            try
            {
                var inst = (GameObject)Object.Instantiate(model);
                UnityEngine.SceneManagement.SceneManager.MoveGameObjectToScene(inst, scene);
                if (imp.optimizeGameObjects)
                {
                    if (inst.GetComponent<Animator>() == null || inst.GetComponent<Animator>().avatar == null)
                        throw new AvatarImportException("Optimize Game Objects is on and the model has no Avatar to restore its transforms from; turn it off (Rig tab) and apply again");
                    AnimatorUtility.DeoptimizeTransformHierarchy(inst);
                }
                Transform[] transforms = inst.GetComponentsInChildren<Transform>(true);
                AvatarHumanoidMap.CheckBones(map, transforms.Select(t => t.name));
                List<SkeletonEntry> Read() => transforms.Select(t => Entry(t, t == inst.transform ? "" : t.parent.name)).ToList();
                List<SkeletonEntry> file = Read();

                HumanDescription before = imp.humanDescription;
                bool neverHuman = before.human == null || before.human.Length == 0;

                // The pose (AvatarHumanoidMap.ChoosePose).
                List<SkeletonEntry> stored = (before.skeleton ?? new SkeletonBone[0]).Select(s => Entry(s)).ToList();
                string fileKey = AvatarHumanoidMap.PoseKey(file);
                string hips = map.First(b => b.Human == "Hips").Bone;
                // A plain model that never held a mapping has no pose of the owner's to keep.
                PoseSource source = AvatarHumanoidMap.ChoosePose(plainModel && neverHuman ? null : stored, file,
                                                                 AvatarHumanoidMap.ReadPoseTag(imp.userData), hips, out string poseWhy);
                List<SkeletonEntry> pose = AvatarHumanoidMap.PoseFor(source, stored, file);
                notes.Add(poseWhy);
                if (plainModel && source == PoseSource.File && LevelArms(inst, map))
                {
                    pose = Read();
                    notes.Add("arms turned level for the T-pose");
                }

                // The bones, with the limits kept for unchanged pairs.
                List<HumanLimit> limits = AvatarHumanoidMap.KeepLimits(
                    (before.human ?? new HumanBone[0]).Select(h => (h.humanName, h.boneName, h.limit)), map,
                    new HumanLimit { useDefaultValues = true }, out int keptLimits);
                if (!neverHuman && keptLimits < map.Count)
                    notes.Add((map.Count - keptLimits) + " new bone pairs on default limits");

                HumanDescription want = before;
                want.human = map.Select((b, i) => new HumanBone { humanName = b.HumanName, boneName = b.Bone, limit = limits[i] }).ToArray();
                want.skeleton = pose.Select(ToBone).ToArray();
                SetHasParents(ref want, true);
                if (neverHuman)
                {
                    // A description that never held a mapping is all zeros; Unity's defaults (as
                    // Musa's import records them).
                    want.upperArmTwist = want.lowerArmTwist = want.upperLegTwist = want.lowerLegTwist = 0.5f;
                    want.armStretch = want.legStretch = 0.05f;
                    notes.Add("twist and stretch set to Unity's defaults (no previous mapping)");
                }
                string wantUserData = AvatarHumanoidMap.WritePoseTag(imp.userData, fileKey);
                ModelImporterClipAnimation[] clips = null;
                if (plainModel)
                {
                    List<string> paths = transforms.Select(t => AnimationUtility.CalculateTransformPath(t, inst.transform)).ToList();
                    clips = GW2ModelHumanoid.HumanoidClips(imp, paths);
                    wantUserData = AvatarHumanoidMap.WriteTag(wantUserData, AvatarHumanoidMap.MaskTag, AvatarHumanoidMap.PathsKey(paths));
                }

                bool changed = imp.animationType != ModelImporterAnimationType.Human ||
                               imp.avatarSetup != ModelImporterAvatarSetup.CreateFromThisModel ||
                               imp.autoGenerateAvatarMappingIfUnspecified ||
                               (imp.userData ?? "") != wantUserData || clips != null ||
                               !SameDescription(before, want);

                if (changed)
                {
                    if (source == PoseSource.File) notes.AddRange(PoseWarnings(inst, map));
                    Preflight(inst, want);
                    Commit(fbxPath, imp, map, want, wantUserData, clips);
                }
                else
                {
                    string bad = Check(fbxPath, map, null, false);
                    if (bad != null) throw new AvatarImportException(bad);
                }

                HumanoidBone jaw = map.FirstOrDefault(b => b.Human == "Jaw");
                return "gw2 humanoid: " + fbxPath + " " + map.Count + " bones from " + Path.GetFileName(manifestPath) +
                       (jaw != null ? " (Jaw -> " + jaw.Bone + ")" : " (no Jaw)") +
                       (changed ? ", reimported; " + string.Join("; ", notes) : ", unchanged") +
                       (plainModel ? ". " + GW2ModelHumanoid.WhatIsLost(AvatarHumanoidMap.HeldStill(file, map)) : "");
            }
            finally { EditorSceneManager.ClosePreviewScene(scene); }
        }

        // The proposed description, built into an Avatar on the instance before anything is written.
        static void Preflight(GameObject inst, HumanDescription want)
        {
            UnityEngine.Avatar trial;
            try { trial = AvatarBuilder.BuildHumanAvatar(inst, want); }
            catch (Exception e)
            {
                throw new AvatarImportException("Unity rejects this humanoid mapping (nothing was changed): " + e.GetType().Name + ": " + e.Message);
            }
            try
            {
                if (trial == null || !trial.isValid || !trial.isHuman)
                    throw new AvatarImportException("Unity rejects this humanoid mapping (nothing was changed; the Console above shows Unity's reason)");
            }
            finally { if (trial != null) Object.DestroyImmediate(trial); }
        }

        // Writes, reimports and checks; on a failed check writes the previous settings back.
        // `clips` null: the clip list stays as it is.
        static void Commit(string fbxPath, ModelImporter imp, List<HumanoidBone> map, HumanDescription want, string wantUserData,
                           ModelImporterClipAnimation[] clips)
        {
            var was = new Snapshot(imp);
            string cause;
            try
            {
                imp.animationType = ModelImporterAnimationType.Human;
                imp.avatarSetup = ModelImporterAvatarSetup.CreateFromThisModel;
                imp.autoGenerateAvatarMappingIfUnspecified = false;
                imp.humanDescription = want;
                if (clips != null) imp.clipAnimations = clips;
                imp.userData = wantUserData;
                imp.SaveAndReimport();
                cause = Check(fbxPath, map, want, true);
            }
            catch (Exception e) { cause = e is AvatarImportException ? e.Message : e.GetType().Name + ": " + e.Message; }
            if (cause == null) return;

            string restore = was.Restore(fbxPath);
            throw new AvatarImportException(cause + (restore == null
                ? "; the previous rig settings were restored"
                : "; restoring the previous rig settings FAILED (" + restore + "), check Rig > Animation Type and Configure Avatar"));
        }

        // What Unity built: a valid human Avatar carrying every bone of map, and (want) the
        // description it stored keeping the parent records. Null when it holds, else why not.
        static string Check(string fbxPath, List<HumanoidBone> map, HumanDescription? want, bool afterWrite)
        {
            UnityEngine.Avatar avatar = AssetDatabase.LoadAllAssetsAtPath(fbxPath).OfType<UnityEngine.Avatar>().FirstOrDefault();
            if (avatar == null || !avatar.isValid || !avatar.isHuman)
                return "Unity did not build a valid humanoid Avatar (Rig > Configure Avatar shows why)";
            {
                var got = new HashSet<string>(avatar.humanDescription.human?.Select(x => x.humanName + "\n" + x.boneName) ?? new string[0]);
                foreach (HumanoidBone b in map)
                    if (!got.Contains(b.HumanName + "\n" + b.Bone))
                        return "humanoid bone '" + b.Human + "' (" + b.Bone + ") is not in the built Avatar";
            }
            if (want.HasValue)
            {
                var imp = AssetImporter.GetAtPath(fbxPath) as ModelImporter;
                if (imp == null) return "the importer is gone after the reimport";
                HumanDescription got = imp.humanDescription;
                if (!HasParents(got)) return "the stored description lost skeletonHasParents";
                List<SkeletonEntry> a = (got.skeleton ?? new SkeletonBone[0]).Select(s => Entry(s)).ToList(), b = want.Value.skeleton.Select(s => Entry(s)).ToList();
                if (a.Count != b.Count) return "the stored skeleton has " + a.Count + " transforms, " + b.Count + " were written";
                for (int i = 0; i < a.Count; i++)
                    if (a[i].Name != b[i].Name || (a[i].Parent ?? "") != (b[i].Parent ?? ""))
                        return "the stored skeleton lost the parent of '" + b[i].Name + "'";
            }
            if (afterWrite && FaultAfterReimport != null)
                return FaultAfterReimport(avatar);
            return null;
        }

        // Turns both arms of the instance level and straight out to the side, as a T-pose holds
        // them. Only the upper and lower arm turn; the hands and all else follow. False when no arm
        // moved (a bone is missing, or the arms are level already).
        static bool LevelArms(GameObject inst, List<HumanoidBone> map)
        {
            var byName = new Dictionary<string, Transform>();
            foreach (Transform t in inst.GetComponentsInChildren<Transform>(true)) byName[t.name] = t;
            Transform Find(string human)
            {
                HumanoidBone b = map.FirstOrDefault(m => m.Human == human);
                return b != null && byName.TryGetValue(b.Bone, out Transform t) ? t : null;
            }
            Transform left = Find("LeftUpperArm"), right = Find("RightUpperArm");
            if (left == null || right == null) return false;
            Vector3 side = Vector3.ProjectOnPlane(left.position - right.position, Vector3.up);
            if (side.sqrMagnitude < 1e-10f) return false;
            side.Normalize();
            bool moved = false;
            foreach (string s in new[] { "Left", "Right" })
            {
                Vector3 outward = s == "Left" ? side : -side;
                Transform up = Find(s + "UpperArm"), low = Find(s + "LowerArm"), hand = Find(s + "Hand");
                foreach ((Transform from, Transform to) in new[] { (up, low), (low, hand) })
                {
                    if (from == null || to == null) continue;
                    Vector3 d = to.position - from.position;
                    if (d.sqrMagnitude < 1e-10f || Vector3.Angle(d, outward) < 0.5f) continue;
                    from.rotation = Quaternion.FromToRotation(d, outward) * from.rotation;
                    moved = true;
                }
            }
            return moved;
        }

        // A file pose that is not a T-pose: the arms far from level. Unity builds the Avatar
        // anyway, but retargeted clips then hold the arms off; Configure Avatar > Pose > Enforce
        // T-Pose fixes it, and the next apply keeps that pose (ChoosePose rule 3/5).
        static IEnumerable<string> PoseWarnings(GameObject inst, List<HumanoidBone> map)
        {
            Transform Find(string human)
            {
                HumanoidBone b = map.FirstOrDefault(m => m.Human == human);
                return b == null ? null : inst.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == b.Bone);
            }
            foreach (string side in new[] { "Left", "Right" })
            {
                Transform up = Find(side + "UpperArm"), low = Find(side + "LowerArm");
                if (up == null || low == null) continue;
                Vector3 d = low.position - up.position;
                if (d.sqrMagnitude < 1e-10f) continue;
                float tilt = Mathf.Abs(90f - Vector3.Angle(d, Vector3.up));
                if (tilt > 25f)
                {
                    string w = "the file pose is not a T-pose (" + side + " upper arm " + tilt.ToString("F0") +
                               " degrees from level): Configure Avatar > Pose > Enforce T-Pose, Apply, then this keeps that pose";
                    Debug.LogWarning("CASTLEMIST gw2 humanoid: " + w);
                    yield return w;
                }
            }
        }

        // ---- The previous settings (R14-F02) ----

        sealed class Snapshot
        {
            readonly ModelImporterAnimationType animationType;
            readonly ModelImporterAvatarSetup avatarSetup;
            readonly UnityEngine.Avatar sourceAvatar;
            readonly HumanDescription description;
            readonly bool autoMapping;
            readonly ModelImporterClipAnimation[] clips;
            readonly string userData;

            public Snapshot(ModelImporter imp)
            {
                animationType = imp.animationType;
                avatarSetup = imp.avatarSetup;
                sourceAvatar = imp.sourceAvatar;
                description = imp.humanDescription;
                autoMapping = imp.autoGenerateAvatarMappingIfUnspecified;
                clips = imp.clipAnimations;
                userData = imp.userData;
            }

            /// Writes the settings back and reimports; null when the importer then holds them.
            public string Restore(string fbxPath)
            {
                try
                {
                    var imp = AssetImporter.GetAtPath(fbxPath) as ModelImporter;
                    if (imp == null) return "the importer is gone";
                    imp.animationType = animationType;
                    imp.avatarSetup = avatarSetup;
                    if (avatarSetup == ModelImporterAvatarSetup.CopyFromOther) imp.sourceAvatar = sourceAvatar;
                    imp.humanDescription = description;
                    imp.autoGenerateAvatarMappingIfUnspecified = autoMapping;
                    imp.clipAnimations = clips;
                    imp.userData = userData;
                    imp.SaveAndReimport();

                    imp = AssetImporter.GetAtPath(fbxPath) as ModelImporter;
                    if (imp == null) return "the importer is gone after the reimport";
                    var bad = new List<string>();
                    if (imp.animationType != animationType) bad.Add("animation type " + imp.animationType);
                    if (imp.avatarSetup != avatarSetup) bad.Add("avatar setup " + imp.avatarSetup);
                    if (avatarSetup == ModelImporterAvatarSetup.CopyFromOther && imp.sourceAvatar != sourceAvatar) bad.Add("source avatar");
                    if (imp.autoGenerateAvatarMappingIfUnspecified != autoMapping) bad.Add("auto-mapping");
                    if (imp.clipAnimations.Length != clips.Length) bad.Add("clips");
                    if ((imp.userData ?? "") != (userData ?? "")) bad.Add("userData");
                    if (!SameDescription(imp.humanDescription, description)) bad.Add("human description");
                    return bad.Count == 0 ? null : "still differs: " + string.Join(", ", bad);
                }
                catch (Exception e) { return e.GetType().Name + ": " + e.Message; }
            }
        }

        // ---- HumanDescription, compared and converted ----

        /// The same bones (pairs and limits), pose (names, parents, values), parent flag and settings.
        static bool SameDescription(HumanDescription a, HumanDescription b)
        {
            HumanBone[] ha = a.human ?? new HumanBone[0], hb = b.human ?? new HumanBone[0];
            if (ha.Length != hb.Length) return false;
            var byPair = new Dictionary<string, HumanLimit>();
            foreach (HumanBone h in ha) byPair[h.humanName + "\n" + h.boneName] = h.limit;
            foreach (HumanBone h in hb)
                if (!byPair.TryGetValue(h.humanName + "\n" + h.boneName, out HumanLimit l) || !SameLimit(l, h.limit)) return false;
            if (!AvatarHumanoidMap.SamePose((a.skeleton ?? new SkeletonBone[0]).Select(s => Entry(s)).ToList(),
                                            (b.skeleton ?? new SkeletonBone[0]).Select(s => Entry(s)).ToList())) return false;
            return HasParents(a) == HasParents(b) &&
                   a.upperArmTwist == b.upperArmTwist && a.lowerArmTwist == b.lowerArmTwist &&
                   a.upperLegTwist == b.upperLegTwist && a.lowerLegTwist == b.lowerLegTwist &&
                   a.armStretch == b.armStretch && a.legStretch == b.legStretch &&
                   a.feetSpacing == b.feetSpacing && a.hasTranslationDoF == b.hasTranslationDoF;
        }

        static bool SameLimit(HumanLimit a, HumanLimit b)
        {
            if (a.useDefaultValues != b.useDefaultValues) return false;
            if (a.useDefaultValues) return true;
            bool V(Vector3 x, Vector3 y) => AvatarHumanoidMap.Near(x.x, y.x) && AvatarHumanoidMap.Near(x.y, y.y) && AvatarHumanoidMap.Near(x.z, y.z);
            return V(a.min, b.min) && V(a.max, b.max) && V(a.center, b.center) && AvatarHumanoidMap.Near(a.axisLength, b.axisLength);
        }

        // SkeletonBone.parentName and HumanDescription.m_SkeletonHasParents are internal in
        // UnityEngine.AnimationModule (2022.3); Configure Avatar writes both. Missing fields are
        // an error, never skipped.
        static FieldInfo parentField, hasParentsField;
        static FieldInfo ParentField => parentField ??= typeof(SkeletonBone).GetField("parentName", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public)
            ?? throw new AvatarImportException("this Unity has no SkeletonBone.parentName (expected in 2022.3); the skeleton cannot record parents");
        static FieldInfo HasParentsField => hasParentsField ??= typeof(HumanDescription).GetField("m_SkeletonHasParents", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public)
            ?? throw new AvatarImportException("this Unity has no HumanDescription.m_SkeletonHasParents (expected in 2022.3)");

        internal static string ParentName(SkeletonBone b) => (string)ParentField.GetValue(b) ?? "";
        internal static bool HasParents(HumanDescription d) => (bool)HasParentsField.GetValue(d);

        static void SetHasParents(ref HumanDescription d, bool v)
        {
            object boxed = d;
            HasParentsField.SetValue(boxed, v);
            d = (HumanDescription)boxed;
        }

        static SkeletonBone ToBone(SkeletonEntry e)
        {
            object boxed = new SkeletonBone
            {
                name = e.Name,
                position = new Vector3(e.Px, e.Py, e.Pz),
                rotation = new Quaternion(e.Rx, e.Ry, e.Rz, e.Rw),
                scale = new Vector3(e.Sx, e.Sy, e.Sz),
            };
            ParentField.SetValue(boxed, e.Parent ?? "");
            return (SkeletonBone)boxed;
        }

        static SkeletonEntry Entry(SkeletonBone s) => Entry(s.name, ParentName(s), s.position, s.rotation, s.scale);
        static SkeletonEntry Entry(Transform t, string parent) => Entry(t.name, parent, t.localPosition, t.localRotation, t.localScale);
        static SkeletonEntry Entry(string name, string parent, Vector3 p, Quaternion r, Vector3 s) => new SkeletonEntry
        {
            Name = name, Parent = parent ?? "",
            Px = p.x, Py = p.y, Pz = p.z, Rx = r.x, Ry = r.y, Rz = r.z, Rw = r.w, Sx = s.x, Sy = s.y, Sz = s.z,
        };
    }
}
