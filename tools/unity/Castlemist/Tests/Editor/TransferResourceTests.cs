// castlemist: EditMode tests for the transfer tools' shipped files (Unity 0.6.1 fix round 2). A package installed
// from a tarball or the VPM sits in Library/PackageCache, not under Packages/, so the templates and example.json
// must be found through the package's resolvedPath; and example.json must have a ground block the occlusion
// snippets accept.
using System.Collections.Generic;
using System.IO;
using NUnit.Framework;

namespace Castlemist.Tests
{
    public class TransferResourceTests
    {
        [Test]
        public void TemplatesAndExampleAreOnDisk()
        {
            string templates = TransferTarget.TemplatesFolder();
            foreach (string t in new[] { "place_template.cs.txt", "occlusion_template.cs.txt", "ground_dump_template.cs.txt",
                                         "plant_details_template.cs.txt", "terrain_trees_template.cs.txt", "texture_budget_template.cs.txt" })
                Assert.IsTrue(File.Exists(templates + "/" + t), templates + "/" + t);
            Assert.IsTrue(File.Exists(TransferTarget.TargetsFolder() + "/example.json"), TransferTarget.TargetsFolder());
        }

        [Test]
        public void ExampleHasAnOcclusionGround()
        {
            var raw = MiniJson.Parse(File.ReadAllText(TransferTarget.TargetsFolder() + "/example.json")) as Dictionary<string, object>;
            Assert.IsNotNull(raw);
            Dictionary<string, object> ground = TransferTarget.Obj(raw, "ground");
            Assert.Greater(TransferTarget.Num(ground, "tiles", 0), 0);
            Assert.Greater(TransferTarget.Num(ground, "tileSize", 0), 0);
        }

        [Test]
        public void DiskPathKeepsAssetsUnderTheProject()
        {
            Assert.AreEqual(Path.GetFullPath("Assets/X").Replace('\\', '/'), TransferTarget.DiskPath("Assets/X"));
        }
    }
}
