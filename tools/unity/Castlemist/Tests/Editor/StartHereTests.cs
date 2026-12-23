// castlemist: EditMode tests for the Start Here window's setup check (SetupCheck.Evaluate on made-up facts, the
// Light Volumes switch edit, the materials.json texture list) and the model step (ModelSetup's scale and texture
// roles, and the texture import settings it writes on a real PNG). 2026-12-19, Unity onboarding U2.
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Castlemist.Tests
{
    public class SetupCheckTests
    {
        static SetupFacts Good()
        {
            var f = new SetupFacts
            {
                UnityVersion = SetupCheck.RecommendedUnity,
                CastlemistRoot = SetupCheck.AssetsRoot,
                ShadersOk = true,
                ExportFolders = 1,
            };
            f.Packages.UnionWith(new[] { SetupCheck.UguiPackage, SetupCheck.PostPackage, SetupCheck.LightVolumesPackage });
            return f;
        }

        static CheckItem Row(SetupFacts f, string id) { return SetupCheck.Evaluate(f).Single(r => r.Id == id); }

        [Test]
        public void AFullProjectIsReady()
        {
            var rows = SetupCheck.Evaluate(Good());
            Assert.IsTrue(SetupCheck.Ready(rows));
            Assert.AreEqual(CheckState.Ok, rows.Single(r => r.Id == "unity").State);
        }

        [Test]
        public void OptionalThingsNeverBlock()
        {
            var rows = SetupCheck.Evaluate(Good());   // no VRChat SDK, Poiyomi, Bakery or CastlemistAvatar
            foreach (string id in new[] { "vrchat", "poiyomi", "bakery", "avatar" })
                Assert.AreEqual(CheckState.Optional, rows.Single(r => r.Id == id).State, id);
            Assert.IsTrue(SetupCheck.Ready(rows));
        }

        [Test]
        public void AnotherUnityVersionIsAdviceOnly()
        {
            var f = Good();
            f.UnityVersion = "6000.0.42f1";
            CheckItem r = Row(f, "unity");
            Assert.AreEqual(CheckState.Info, r.State);
            StringAssert.Contains(SetupCheck.RecommendedUnity, r.Detail);
            Assert.IsTrue(SetupCheck.Ready(SetupCheck.Evaluate(f)));
        }

        [Test]
        public void MissingUguiAndPostOfferAnInstall()
        {
            var f = Good();
            f.Packages.Remove(SetupCheck.UguiPackage);
            f.Packages.Remove(SetupCheck.PostPackage);
            foreach (string id in new[] { "ugui", "post" })
            {
                CheckItem r = Row(f, id);
                Assert.AreEqual(CheckState.Missing, r.State, id);
                Assert.IsNotNull(r.Fix, id);
                Assert.AreEqual("Install", r.FixLabel);
            }
            Assert.IsFalse(SetupCheck.Ready(SetupCheck.Evaluate(f)));
        }

        [Test]
        public void NoLightVolumesIsMissingUntilTheSwitchIsOn()
        {
            var f = Good();
            f.Packages.Remove(SetupCheck.LightVolumesPackage);
            f.ShadersOk = false;
            CheckItem lv = Row(f, "lightvolumes");
            Assert.AreEqual(CheckState.Missing, lv.State);
            Assert.IsNotNull(lv.Fix);
            StringAssert.Contains("pink", lv.Detail);
            StringAssert.Contains("Light Volumes", Row(f, "shaders").Detail);   // points back at the real cause

            f.LightVolumesSwitchOn = true;
            f.ShadersOk = true;
            lv = Row(f, "lightvolumes");
            Assert.AreEqual(CheckState.Ok, lv.State);
            Assert.IsNull(lv.Fix);
        }

        [Test]
        public void TheFolderMustBeInAssetsCastlemistOrAPackage()
        {
            var f = Good();
            f.CastlemistRoot = "Assets/Tools/Castlemist";
            f.CastlemistIsPackageFolder = true;
            CheckItem r = Row(f, "folder");
            Assert.AreEqual(CheckState.Missing, r.State);
            Assert.IsNotNull(r.Fix);
            StringAssert.Contains("Assets/Tools/Castlemist", r.Detail);

            // Unpacked into a folder of the user's own (no package.json of ours at the root): never moved for them.
            f.CastlemistRoot = "Assets/Tools";
            f.CastlemistIsPackageFolder = false;
            r = Row(f, "folder");
            Assert.AreEqual(CheckState.Missing, r.State);
            Assert.IsNull(r.Fix);
            StringAssert.Contains("by hand", r.Detail);

            f.CastlemistRoot = "Packages/" + SetupCheck.PackageName;
            Assert.AreEqual(CheckState.Ok, Row(f, "folder").State);

            f.CastlemistRoot = "Packages/some.other.name";   // not ours to move
            r = Row(f, "folder");
            Assert.AreEqual(CheckState.Missing, r.State);
            Assert.IsNull(r.Fix);
        }

        [Test]
        public void AMisplacedAvatarFolderIsMissingButAnAbsentOneIsOptional()
        {
            var f = Good();
            f.AvatarRoot = "Assets/Stuff/CastlemistAvatar";
            f.AvatarIsPackageFolder = true;
            Assert.AreEqual(CheckState.Missing, Row(f, "avatar").State);
            Assert.IsNotNull(Row(f, "avatar").Fix);
            f.AvatarIsPackageFolder = false;
            Assert.IsNull(Row(f, "avatar").Fix);
            f.AvatarRoot = SetupCheck.AvatarAssetsRoot;
            Assert.AreEqual(CheckState.Ok, Row(f, "avatar").State);
        }

        [Test]
        public void ExportsAndTheirMissingTextures()
        {
            var f = Good();
            f.ExportFolders = 0;
            var rows = SetupCheck.Evaluate(f);
            Assert.AreEqual(CheckState.Info, rows.Single(r => r.Id == "exports").State);
            Assert.IsFalse(rows.Any(r => r.Id == "textures"));

            f.ExportFolders = 2;
            f.MissingTextures = 3;
            f.FirstMissingTexture = "Assets/chest/Textures/a - Normal.png";
            CheckItem t = Row(f, "textures");
            Assert.AreEqual(CheckState.Missing, t.State);
            StringAssert.Contains("3 missing", t.Detail);
            StringAssert.Contains("a - Normal.png", t.Detail);
        }

        [Test]
        public void ATextureCheckThatStoppedShortDoesNotSayNoneMissing()
        {
            var f = Good();
            f.ExportFolders = 400;
            f.ExportFilesFound = 400;
            f.ExportFilesRead = SetupCheck.MaxExportFilesRead;
            CheckItem t = Row(f, "textures");
            Assert.AreEqual(CheckState.Info, t.State);
            StringAssert.DoesNotContain("None missing.", t.Detail);
            StringAssert.Contains("not checked", t.Detail);

            f.ExportFilesRead = 400;
            Assert.AreEqual(CheckState.Ok, Row(f, "textures").State);
        }

        [Test]
        public void WhileTheExportScanRunsItSaysChecking()
        {
            var f = Good();
            f.ExportScanRunning = true;
            var rows = SetupCheck.Evaluate(f);
            StringAssert.Contains("Checking", rows.Single(r => r.Id == "exports").Detail);
            Assert.IsFalse(rows.Any(r => r.Id == "textures"));
        }

        [Test]
        public void PackageJsonNameAndTheEmbeddedCopy()
        {
            Assert.AreEqual(SetupCheck.PackageName, SetupCheck.PackageJsonName("{\n  \"name\": \"com.castlemist.unity\",\n  \"version\": \"1\"}"));
            Assert.IsNull(SetupCheck.PackageJsonName("{}"));

            var f = Good();
            f.Packages.Remove(SetupCheck.LightVolumesPackage);
            f.EmbeddedCopyExists = true;   // the fix ran, Unity has not switched yet: no second copy
            f.PackageReadOnly = true;
            CheckItem lv = Row(f, "lightvolumes");
            Assert.AreEqual(CheckState.Missing, lv.State);
            Assert.IsNull(lv.Fix);
            StringAssert.Contains("Restart Unity", lv.Detail);

            f.PackageReadOnly = false;      // Unity uses the copy: the switch can be turned on in place
            Assert.IsNotNull(Row(f, "lightvolumes").Fix);
        }

        [Test]
        public void TheLightVolumesSwitchLine()
        {
            const string off = "// A project without it...\n//\n// #define CASTLEMIST_NO_LIGHT_VOLUMES\n\n#ifndef X\n#endif\n";
            Assert.IsFalse(SetupCheck.IsSwitchOn(off));
            string on = SetupCheck.SwitchLine(off);
            Assert.IsNotNull(on);
            Assert.IsTrue(SetupCheck.IsSwitchOn(on));
            StringAssert.Contains("\n#define CASTLEMIST_NO_LIGHT_VOLUMES\n", on);
            Assert.IsNull(SetupCheck.SwitchLine("no switch here"));
        }

        [Test]
        public void TheShippedCgincHasTheSwitchLineOff()
        {
            string root = SetupCheck.RootOfAssembly("Castlemist.Editor");
            Assert.IsNotNull(root);
            string text = File.ReadAllText(SetupCheck.Physical(root + "/Shaders/CastlemistLightVolumes.cginc"));
            Assert.IsNotNull(SetupCheck.SwitchLine(text), "the fix looks for this exact line");
        }

        [Test]
        public void TextureFilesReadsMapsAndExtras()
        {
            const string json = "{\"materials\":[{\"maps\":{\"baseColor\":{\"file\":\"Textures/A - BaseColor.png\"},\"normal\":null," +
                                "\"extras\":[{\"file\":\"Textures\\/A - ramp.png\"}]},\"particles\":\"x_particles.json\"}]," +
                                "\"other\":{\"file\":\"notes.txt\"}}";
            CollectionAssert.AreEqual(new[] { "Textures/A - BaseColor.png", "Textures/A - ramp.png" }, SetupCheck.TextureFiles(json).ToArray());
            CollectionAssert.AreEqual(new[] { "../../textures/sky.dds" }, SetupCheck.TextureFiles("{\"file\":\"../../textures/sky.dds\"}").ToArray());
        }
    }

    public class ModelSetupTests
    {
        const string Dir = "Assets/CastlemistModelSetupTest";

        [TearDown]
        public void TearDown() { if (AssetDatabase.IsValidFolder(Dir)) AssetDatabase.DeleteAsset(Dir); }

        [Test]
        public void ScaleIsInchesUnlessTheFolderIsAnAvatar()
        {
            Assert.AreEqual(0.0254f, ModelSetup.ScaleFor(new[] { "model_1.fbx", "materials.json" }, n => true));
            Assert.AreEqual(1f, ModelSetup.ScaleFor(new[] { "me.fbx", "me.avatar.json", "materials.json" }, n => true));
            // a plain model with a human body has an .avatar.json too, and is in inches
            Assert.AreEqual(0.0254f, ModelSetup.ScaleFor(new[] { "npc.fbx", "npc.avatar.json", "materials.json" }, n => false));
        }

        [Test]
        public void AModelManifestIsNoAvatar()
        {
            string p = Path.GetTempFileName();
            try
            {
                File.WriteAllText(p, "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1}");
                Assert.IsTrue(ModelSetup.IsAvatarManifest(p));
                File.WriteAllText(p, "{\"format\":\"castlemist-avatar\",\"manifestVersion\":1,\"kind\":\"model\"}");
                Assert.IsFalse(ModelSetup.IsAvatarManifest(p));
            }
            finally { File.Delete(p); }
            Assert.IsFalse(ModelSetup.IsAvatarManifest(p), "no file");
        }

        [Test]
        public void TextureRolesFromBothNamings()
        {
            Assert.AreEqual(CastlemistPostprocessor.Role.Normal, ModelSetup.RoleOfTexture("AmatShader1 - Normal"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Data, ModelSetup.RoleOfTexture("AmatShader1 - Packed"));
            Assert.AreEqual(CastlemistPostprocessor.Role.BaseColor, ModelSetup.RoleOfTexture("AmatShader1 - BaseColor"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Data, ModelSetup.RoleOfTexture("chestFX_Rays - ramp"));
            // Blender's names for the .fbx's own copies (model_499306 Textures/fbx/)
            Assert.AreEqual(CastlemistPostprocessor.Role.Normal, ModelSetup.RoleOfTexture("AmatShader1 NORMAL MAP 499304"));
            Assert.AreEqual(CastlemistPostprocessor.Role.BaseColor, ModelSetup.RoleOfTexture("AmatShader1 BASE COLOR 499302"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Data, ModelSetup.RoleOfTexture("AmatShader1 METALLIC ROUGHNESS AmatShader1_metalRough"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Data, ModelSetup.RoleOfTexture("chestFX_Rays OCCLUSION 23493"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Colour, ModelSetup.RoleOfTexture("chestFX_Rays EMISSIVE 60153_emissive"));
            Assert.AreEqual(CastlemistPostprocessor.Role.Unknown, ModelSetup.RoleOfTexture("photo"));
            // a world export's pooled maps: "<sha1>_<Role>"
            Assert.AreEqual(CastlemistPostprocessor.Role.Normal, ModelSetup.RoleOfTexture(new string('a', 40) + "_Normal"));
        }

        [Test]
        public void RoleSettingsLandOnARealTexture()
        {
            Directory.CreateDirectory(Dir + "/fbx");
            var tex = new Texture2D(4, 4);
            byte[] png = tex.EncodeToPNG();
            Object.DestroyImmediate(tex);
            string n = Dir + "/fbx/Mat NORMAL MAP 1.png", m = Dir + "/fbx/Mat METALLIC ROUGHNESS 2.png";
            File.WriteAllBytes(n, png);
            File.WriteAllBytes(m, png);
            AssetDatabase.Refresh();
            var tn = (TextureImporter)AssetImporter.GetAtPath(n);
            var tm = (TextureImporter)AssetImporter.GetAtPath(m);
            Assert.AreEqual(TextureImporterType.Default, tn.textureType);   // outside a model folder: nothing set it
            Assert.IsTrue(CastlemistPostprocessor.ApplyRoleSettings(tn, ModelSetup.RoleOfTexture("Mat NORMAL MAP 1")));
            Assert.IsTrue(CastlemistPostprocessor.ApplyRoleSettings(tm, ModelSetup.RoleOfTexture("Mat METALLIC ROUGHNESS 2")));
            tn.SaveAndReimport();
            tm.SaveAndReimport();
            tn = (TextureImporter)AssetImporter.GetAtPath(n);
            tm = (TextureImporter)AssetImporter.GetAtPath(m);
            Assert.AreEqual(TextureImporterType.NormalMap, tn.textureType);
            Assert.IsFalse(tm.sRGBTexture);
            Assert.IsFalse(CastlemistPostprocessor.ApplyRoleSettings(tn, CastlemistPostprocessor.Role.Normal), "a second run changes nothing");
        }

        [Test]
        public void SetupRefusesALooseFbxWithoutMaterialsJson()
        {
            ModelSetup.Result r = ModelSetup.Setup(Dir + "/nothing.fbx");
            Assert.IsFalse(r.Ok);
            StringAssert.Contains("not imported", r.Error);
        }
    }
}
