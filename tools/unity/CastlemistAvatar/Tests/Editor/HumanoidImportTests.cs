// castlemist avatar import, Unity EditMode tests (G2-T3, R14-F05): GW2AvatarImport.Apply on a
// real ModelImporter. Window > General > Test Runner > EditMode > Castlemist.Avatar.Editor.Tests.
//
// Each test copies Fixtures~/humanoid_synth.fbx (a T-posed humanoid with unmapped transforms and a
// jaw-keyed clip; make_humanoid_synth.py writes it) into a temporary Assets folder as a fresh
// Generic import, writes its avatar manifest beside it, and deletes the folder afterwards.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;
using Object = UnityEngine.Object;

namespace Castlemist.Avatar.Tests
{
    public class HumanoidImportTests
    {
        string folder, fbx, manifest;

        static string FixturePath([CallerFilePath] string here = "") =>
            Path.Combine(Path.GetDirectoryName(here) ?? "", "Fixtures~", "humanoid_synth.fbx");

        // The fixture's humanoid map, as character-vrchat writes it: Unity bone -> GW2 joint, and
        // each joint's exported bone (the jaw's is "JawBone"). `patch` edits the humanoid map.
        static string Manifest(Action<Dictionary<string, string>> patch)
        {
            var h = new Dictionary<string, string>
            {
                ["Hips"] = "bone:Hips", ["Spine"] = "bone:Spine", ["Chest"] = "bone:Chest", ["Neck"] = "bone:Neck",
                ["Head"] = "bone:Head", ["Jaw"] = "bone:Jaw",
            };
            foreach (string s in new[] { "Left", "Right" })
                foreach (string b in new[] { "Shoulder", "UpperArm", "LowerArm", "Hand", "UpperLeg", "LowerLeg", "Foot", "Toes" })
                    h[s + b] = "bone:" + s + b;
            var joints = h.Values.Distinct().Select(j => (j, j == "bone:Jaw" ? "JawBone" : j.Substring(5))).ToList();
            joints.Add(("bone:HipsHelper", "HipsHelper"));
            patch?.Invoke(h);
            string Q(string x) => "\"" + x + "\"";
            return "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1,\"humanoid\":{" +
                   string.Join(",", h.Select(kv => Q(kv.Key) + ":" + Q(kv.Value))) + "},\"joints\":[" +
                   string.Join(",", joints.Select(j => "{\"original\":" + Q(j.Item1) + ",\"to\":" + Q(j.Item2) + "}")) + "]}";
        }

        [SetUp]
        public void SetUp()
        {
            string fixture = FixturePath();
            Assert.That(File.Exists(fixture), "fixture missing: " + fixture);
            string name = "CastlemistAvatarTest_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            folder = "Assets/" + name;
            AssetDatabase.CreateFolder("Assets", name);
            fbx = folder + "/Synth.fbx";
            manifest = folder + "/Synth.avatar.json";
            File.Copy(fixture, fbx);
            File.WriteAllText(manifest, Manifest(null));
            AssetDatabase.ImportAsset(fbx, ImportAssetOptions.ForceSynchronousImport);
            ModelImporter imp = Importer();
            imp.animationType = ModelImporterAnimationType.Generic;
            imp.SaveAndReimport();
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType, "a fresh Generic import");
        }

        [TearDown]
        public void TearDown()
        {
            GW2AvatarImport.FaultAfterReimport = null;
            LogAssert.ignoreFailingMessages = false;
            if (!string.IsNullOrEmpty(folder)) AssetDatabase.DeleteAsset(folder);
        }

        ModelImporter Importer() => (ModelImporter)AssetImporter.GetAtPath(fbx);
        UnityEngine.Avatar BuiltAvatar() => AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<UnityEngine.Avatar>().FirstOrDefault();
        string Meta() => File.ReadAllText(fbx + ".meta");
        static HashSet<string> Pairs(HumanDescription d) => new HashSet<string>(d.human.Select(h => h.humanName + "=" + h.boneName));

        // R14-F01: a fresh Generic -> Humanoid apply records every transform from the root with
        // its parent, as Configure Avatar does, and Unity builds the mapped humanoid from it.
        [Test]
        public void FreshImport_RecordsEveryTransformWithItsParent()
        {
            string report = GW2AvatarImport.Apply(fbx);
            StringAssert.Contains("reimported", report);

            ModelImporter imp = Importer();
            Assert.AreEqual(ModelImporterAnimationType.Human, imp.animationType);
            Assert.AreEqual(ModelImporterAvatarSetup.CreateFromThisModel, imp.avatarSetup);
            Assert.IsFalse(imp.autoGenerateAvatarMappingIfUnspecified);
            HumanDescription hd = imp.humanDescription;
            Assert.IsTrue(GW2AvatarImport.HasParents(hd), "skeletonHasParents");

            var model = AssetDatabase.LoadAssetAtPath<GameObject>(fbx);
            var inst = (GameObject)Object.Instantiate(model);
            try
            {
                Transform[] all = inst.GetComponentsInChildren<Transform>(true);
                Assert.AreEqual(all.Length, hd.skeleton.Length, "one entry per transform");
                Assert.AreEqual("Synth(Clone)", hd.skeleton[0].name);
                Assert.AreEqual("", GW2AvatarImport.ParentName(hd.skeleton[0]), "the root has no parent");
                for (int i = 1; i < all.Length; i++)
                {
                    Assert.AreEqual(all[i].name, hd.skeleton[i].name, "entry " + i);
                    Assert.AreEqual(all[i].parent.name, GW2AvatarImport.ParentName(hd.skeleton[i]), "parent of " + all[i].name);
                }
                var parent = hd.skeleton.ToDictionary(s => s.name, GW2AvatarImport.ParentName);
                Assert.AreEqual("Synth(Clone)", parent["Armature"], "unmapped intermediary under the root");
                Assert.AreEqual("Armature", parent["root"], "unmapped intermediary above the hips");
                Assert.AreEqual("root", parent["Hips"]);
                Assert.AreEqual("Hips", parent["HipsHelper"], "unmapped leaf");
                Assert.AreEqual("Synth(Clone)", parent["Body"], "the mesh beside the armature");
            }
            finally { Object.DestroyImmediate(inst); }

            UnityEngine.Avatar avatar = BuiltAvatar();
            Assert.IsNotNull(avatar);
            Assert.IsTrue(avatar.isValid && avatar.isHuman, "a valid humanoid Avatar");
            var go = (GameObject)Object.Instantiate(model);
            try
            {
                Animator an = go.GetComponent<Animator>() ?? go.AddComponent<Animator>();
                an.avatar = avatar;
                Assert.AreEqual("JawBone", an.GetBoneTransform(HumanBodyBones.Jaw)?.name, "Jaw");
                Assert.AreEqual("Hips", an.GetBoneTransform(HumanBodyBones.Hips)?.name, "Hips");
                Assert.AreEqual("LeftLowerArm", an.GetBoneTransform(HumanBodyBones.LeftLowerArm)?.name);
                Assert.AreEqual("RightToes", an.GetBoneTransform(HumanBodyBones.RightToes)?.name);
                Assert.IsNull(an.GetBoneTransform(HumanBodyBones.UpperChest), "UpperChest is not mapped");
            }
            finally { Object.DestroyImmediate(go); }
        }

        // ---- A plain model ("kind": "model"): Castlemist > Make Humanoid ----

        void MakePlainModel()
        {
            File.WriteAllText(manifest, Manifest(null).Replace("\"manifestVersion\":1", "\"manifestVersion\":1,\"kind\":\"model\""));
            AssetDatabase.ImportAsset(manifest, ImportAssetOptions.ForceSynchronousImport);
            AssetDatabase.ImportAsset(fbx, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
        }

        // How many paths the first clip has curves for.
        HashSet<string> CurvePaths() => new HashSet<string>(AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>()
            .Where(c => !c.name.StartsWith("__preview")).SelectMany(AnimationUtility.GetCurveBindings).Select(b => b.path));

        [Test]
        public void PlainModel_StaysGenericUntilAsked()
        {
            MakePlainModel();
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType);
            Assert.AreEqual("", Importer().userData ?? "");
            Assert.IsTrue(GW2ModelHumanoid.CanBeHumanoid(fbx));
        }

        [Test]
        public void PlainModel_BecomesHumanoid_KeepsTheOtherBones_AndGoesBack()
        {
            MakePlainModel();
            HashSet<string> generic = CurvePaths();
            Assert.That(generic.Any(p => p.EndsWith("/MouthTop")), "the fixture moves an unmapped bone");
            string report = GW2ModelHumanoid.MakeHumanoid(fbx);
            StringAssert.Contains("Set Back to Generic", report);
            Assert.IsTrue(BuiltAvatar().isValid && BuiltAvatar().isHuman);
            Assert.IsTrue(GW2ModelHumanoid.IsOurs(fbx));
            Assert.That(Importer().clipAnimations.Length > 0 && Importer().clipAnimations.All(c => c.maskType == ClipAnimationMaskType.CreateFromThisModel));
            Assert.That(CurvePaths().Any(p => p.EndsWith("/MouthTop")), "still moves as a Humanoid");
            string meta = Meta();
            StringAssert.Contains(", unchanged", GW2ModelHumanoid.MakeHumanoid(fbx));
            Assert.AreEqual(meta, Meta());

            GW2ModelHumanoid.SetBackToGeneric(fbx);
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType);
            Assert.AreEqual(0, Importer().clipAnimations.Length, "no clip list of ours left");
            Assert.That(CurvePaths().SetEquals(generic));
            AssetDatabase.ImportAsset(fbx, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType, "stays Generic");
            Assert.IsFalse(GW2ModelHumanoid.CanBeHumanoid(fbx), "and is not announced again");
        }

        // The owner's clip settings live through both menu items; a clip the file lost is dropped.
        [Test]
        public void PlainModel_KeepsTheOwnersClipSettings()
        {
            MakePlainModel();
            ModelImporter imp = Importer();
            ModelImporterClipAnimation[] clips = imp.defaultClipAnimations;
            clips[0].name = "Mine"; clips[0].loopTime = true;
            var gone = imp.defaultClipAnimations[0];
            gone.name = gone.takeName = "Gone";
            imp.clipAnimations = clips.Concat(new[] { gone }).ToArray();
            imp.SaveAndReimport();
            GW2ModelHumanoid.MakeHumanoid(fbx);
            Assert.That(Importer().clipAnimations.Any(c => c.name == "Mine" && c.loopTime));
            Assert.That(Importer().clipAnimations.All(c => c.name != "Gone"));
            GW2ModelHumanoid.SetBackToGeneric(fbx);
            Assert.That(Importer().clipAnimations.Any(c => c.name == "Mine" && c.loopTime), "kept when set back");
        }

        [Test]
        public void PlainModel_FailureRestoresTheClips()
        {
            MakePlainModel();
            GW2AvatarImport.FaultAfterReimport = a => "forced rejection";
            LogAssert.ignoreFailingMessages = true;
            var e = Assert.Throws<AvatarImportException>(() => GW2ModelHumanoid.MakeHumanoid(fbx));
            StringAssert.Contains("previous rig settings were restored", e.Message);
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType);
            Assert.AreEqual(0, Importer().clipAnimations.Length);
        }

        [Test]
        public void AModelWithoutAHumanBody_IsRefused()
        {
            File.Delete(manifest);
            string meta = Meta();
            var e = Assert.Throws<AvatarImportException>(() => GW2ModelHumanoid.MakeHumanoid(fbx));
            StringAssert.Contains("no human body", e.Message);
            Assert.AreEqual(meta, Meta());
        }

        // R14-F05: a second apply finds nothing to write: no reimport, the .meta byte-identical.
        [Test]
        public void SecondApply_ChangesNothing()
        {
            StringAssert.Contains("reimported", GW2AvatarImport.Apply(fbx));
            string meta = Meta();
            StringAssert.EndsWith(", unchanged", GW2AvatarImport.Apply(fbx));
            Assert.AreEqual(meta, Meta(), "the .meta after a second apply");
            StringAssert.EndsWith(", unchanged", GW2AvatarImport.Apply(fbx));
            Assert.AreEqual(meta, Meta(), "the .meta after a third apply");
        }

        // R14-F02: Unity rejects the result after the reimport -> the previous humanoid settings
        // are written back and the previous Avatar is rebuilt.
        [Test]
        public void RejectedAfterReimport_RestoresThePreviousHumanoid()
        {
            GW2AvatarImport.Apply(fbx);
            ModelImporter before = Importer();
            HashSet<string> pairs = Pairs(before.humanDescription);
            string userData = before.userData;
            int skeleton = before.humanDescription.skeleton.Length;
            Assert.That(pairs.Contains("Chest=Chest"));

            File.WriteAllText(manifest, Manifest(h => h.Remove("Chest")));  // a change to write
            GW2AvatarImport.FaultAfterReimport = a => "forced rejection";
            LogAssert.ignoreFailingMessages = true;
            var e = Assert.Throws<AvatarImportException>(() => GW2AvatarImport.Apply(fbx));
            StringAssert.Contains("forced rejection", e.Message);
            StringAssert.Contains("previous rig settings were restored", e.Message);

            ModelImporter after = Importer();
            Assert.AreEqual(ModelImporterAnimationType.Human, after.animationType);
            Assert.AreEqual(ModelImporterAvatarSetup.CreateFromThisModel, after.avatarSetup);
            Assert.IsFalse(after.autoGenerateAvatarMappingIfUnspecified);
            Assert.AreEqual(userData, after.userData);
            Assert.That(Pairs(after.humanDescription).SetEquals(pairs), "the previous mapping, Chest included");
            Assert.AreEqual(skeleton, after.humanDescription.skeleton.Length);
            UnityEngine.Avatar avatar = BuiltAvatar();
            Assert.IsTrue(avatar != null && avatar.isValid && avatar.isHuman, "the previous Avatar");
            Assert.That(avatar.humanDescription.human.Any(h => h.humanName == "Chest" && h.boneName == "Chest"));

            // With the fault gone the same apply goes through.
            GW2AvatarImport.FaultAfterReimport = null;
            StringAssert.Contains("reimported", GW2AvatarImport.Apply(fbx));
            Assert.That(!Pairs(Importer().humanDescription).Contains("Chest=Chest"));
        }

        // R14-F02: the same from a Generic rig: it is Generic again afterwards.
        [Test]
        public void RejectedAfterReimport_LeavesAGenericRigGeneric()
        {
            string userData = Importer().userData ?? "";
            GW2AvatarImport.FaultAfterReimport = a => "forced rejection";
            LogAssert.ignoreFailingMessages = true;
            var e = Assert.Throws<AvatarImportException>(() => GW2AvatarImport.Apply(fbx));
            StringAssert.Contains("previous rig settings were restored", e.Message);
            Assert.AreEqual(ModelImporterAnimationType.Generic, Importer().animationType);
            Assert.AreEqual(userData, Importer().userData ?? "");
            UnityEngine.Avatar avatar = BuiltAvatar();
            Assert.IsTrue(avatar == null || !avatar.isHuman, "no humanoid Avatar");
        }

        // R14-F02: a mapping Unity cannot build (LeftLowerArm on a helper under the hips) is
        // rejected before anything is written.
        [Test]
        public void ImpossibleMapping_IsRejectedBeforeAnyWrite()
        {
            GW2AvatarImport.Apply(fbx);
            string meta = Meta();
            File.WriteAllText(manifest, Manifest(h => h["LeftLowerArm"] = "bone:HipsHelper"));
            LogAssert.ignoreFailingMessages = true;
            var e = Assert.Throws<AvatarImportException>(() => GW2AvatarImport.Apply(fbx));
            StringAssert.Contains("nothing was changed", e.Message);
            Assert.AreEqual(meta, Meta(), "the .meta is untouched");
            Assert.IsTrue(BuiltAvatar().isHuman);
        }

        // R14-F03: a pose Configure Avatar set (hips moved, an arm turned) stays while the file is
        // unchanged, also across an apply that rewrites the mapping.
        [Test]
        public void ConfiguredPose_IsKeptWhileTheFileIsUnchanged()
        {
            GW2AvatarImport.Apply(fbx);
            ModelImporter imp = Importer();
            HumanDescription hd = imp.humanDescription;
            SkeletonBone[] sk = hd.skeleton;
            int hips = Array.FindIndex(sk, s => s.name == "Hips"), arm = Array.FindIndex(sk, s => s.name == "LeftUpperArm");
            sk[hips].position += new Vector3(0, -0.02f, 0);
            sk[arm].rotation = sk[arm].rotation * Quaternion.Euler(0, 0, 10);
            Vector3 hipsPos = sk[hips].position;
            Quaternion armRot = sk[arm].rotation;
            hd.skeleton = sk;
            imp.humanDescription = hd;
            imp.SaveAndReimport();

            StringAssert.EndsWith(", unchanged", GW2AvatarImport.Apply(fbx));
            File.WriteAllText(manifest, Manifest(h => h.Remove("Neck")));
            StringAssert.Contains("stored pose kept", GW2AvatarImport.Apply(fbx));
            SkeletonBone[] now = Importer().humanDescription.skeleton;
            Assert.That(Vector3.Distance(hipsPos, now[hips].position) < 1e-5f, "hips position kept");
            Assert.That(Quaternion.Angle(armRot, now[arm].rotation) < 0.01f, "arm rotation kept");
            Assert.AreEqual("root", GW2AvatarImport.ParentName(now[hips]));
        }

        // R14-F04: a custom muscle limit survives an apply that rewrites the mapping and every
        // later apply.
        [Test]
        public void CustomLimit_SurvivesEveryApply()
        {
            GW2AvatarImport.Apply(fbx);
            ModelImporter imp = Importer();
            HumanDescription hd = imp.humanDescription;
            HumanBone[] human = hd.human;
            int jaw = Array.FindIndex(human, h => h.humanName == "Jaw");
            human[jaw].limit = new HumanLimit { useDefaultValues = false, min = new Vector3(0, -5, -5), max = new Vector3(0, 5, 25), center = Vector3.zero, axisLength = 0.05f };
            hd.human = human;
            hd.upperArmTwist = 0.3f;
            imp.humanDescription = hd;
            imp.SaveAndReimport();

            void AssertJaw(string when)
            {
                HumanDescription d = Importer().humanDescription;
                HumanLimit l = d.human.Single(h => h.humanName == "Jaw").limit;
                Assert.IsFalse(l.useDefaultValues, "custom Jaw limit " + when);
                Assert.That(Mathf.Abs(l.max.z - 25) < 1e-4f, "Jaw max " + when);
                Assert.That(Mathf.Abs(d.upperArmTwist - 0.3f) < 1e-6f, "upper arm twist " + when);
            }
            StringAssert.EndsWith(", unchanged", GW2AvatarImport.Apply(fbx));
            AssertJaw("after an unchanged apply");
            File.WriteAllText(manifest, Manifest(h => h.Remove("Chest")));
            StringAssert.Contains("reimported", GW2AvatarImport.Apply(fbx));
            AssertJaw("after a rewrite");
            StringAssert.EndsWith(", unchanged", GW2AvatarImport.Apply(fbx));
            AssertJaw("after the next apply");
        }

        // Jaw through the humanoid import: the clip's jaw keys still turn JawBone when sampled on
        // the humanoid model (as GW2Face samples the export's clips).
        [Test]
        public void JawKeys_StillTurnTheJawBone()
        {
            GW2AvatarImport.Apply(fbx);
            AnimationClip clip = AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>()
                .FirstOrDefault(c => !c.name.StartsWith("__preview__") && c.name.Contains("Talk"));
            Assert.IsNotNull(clip, "the Talk clip");
            Assert.IsTrue(clip.isHumanMotion, "imported as a humanoid clip");
            var go = (GameObject)Object.Instantiate(AssetDatabase.LoadAssetAtPath<GameObject>(fbx));
            try
            {
                Transform jaw = go.GetComponentsInChildren<Transform>(true).Single(t => t.name == "JawBone");
                clip.SampleAnimation(go, 0f);
                Quaternion closed = jaw.localRotation;
                clip.SampleAnimation(go, clip.length * 0.45f);
                float open = Quaternion.Angle(closed, jaw.localRotation);
                Assert.That(open > 5f, "the jaw opens " + open.ToString("F1") + " degrees (keyed 20)");
            }
            finally { Object.DestroyImmediate(go); }
        }
    }
}
