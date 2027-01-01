using System.Collections.Generic;
using System.IO;
using NUnit.Framework;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist.Tests
{
    /// The painted ground layers of an export (terrain-splats~), read for a terrain tool.
    public class GroundSplatsTests
    {
        string dir;

        [SetUp] public void Make() { dir = Path.Combine(Path.GetTempPath(), "cm_splats_" + System.Guid.NewGuid().ToString("N")); Directory.CreateDirectory(dir); }
        [TearDown] public void Clear() { Directory.Delete(dir, true); }

        /// @p rows from the top of the file down.
        void Picture(string name, int n, System.Func<int, int, Color32> at)
        {
            var t = new Texture2D(n, n, TextureFormat.RGBA32, false, true);
            var px = new Color32[n * n];
            for (int row = 0; row < n; ++row) for (int x = 0; x < n; ++x) px[(n - 1 - row) * n + x] = at(x, row);
            t.SetPixels32(px);
            File.WriteAllBytes(dir + "/" + name, t.EncodeToPNG());
            Object.DestroyImmediate(t);
        }

        static Color32 Grey(int v) { return new Color32((byte)v, (byte)v, (byte)v, 255); }

        const string Terrain = "\"terrain\":{\"tileChunks\":2,\"texelsPerChunk\":2,\"groundRepeatsPerChunk\":8}";

        static string Layer(int i, double cover, double grey)
        {
            string c = cover.ToString(System.Globalization.CultureInfo.InvariantCulture), g = grey.ToString(System.Globalization.CultureInfo.InvariantCulture);
            return "{\"index\":" + i + ",\"colorFileId\":" + (100 + i) + ",\"coverage\":" + c + ",\"color\":\"c.png\",\"meanColor\":[" + g + "," + g + "," + g + "]}";
        }

        [Test]
        public void Weights_FirstPictureRowIsSouth_AndAddUpToOne()
        {
            Picture("a.png", 4, (x, row) => Grey(row == 0 ? 255 : 0));       // the south edge
            Picture("b.png", 4, (x, row) => Grey(row == 0 ? 0 : 100));
            var g = GroundSplats.Parse("{" + Terrain + ",\"layers\":[" + Layer(0, 0.5, 0.2) + "," + Layer(1, 0.5, 0.8) +
                "],\"tiles\":[{\"id\":\"t0_0\",\"chunks\":[0,0,1,1],\"weights\":[{\"layer\":0,\"file\":\"a.png\"},{\"layer\":1,\"file\":\"b.png\"}]," +
                "\"groundRepeats\":[{\"chunk\":[1,0],\"repeats\":4}]}]}", dir);
            var notes = new List<string>();
            int[] slot = g.Fit(32, notes);
            var repeats = new[] { new Dictionary<double, double>(), new Dictionary<double, double>() };
            float[,,] w = g.Weights(g.Tiles[0], slot, 2, repeats, notes);
            Assert.AreEqual(0, notes.Count);
            Assert.AreEqual(1f, w[0, 0, 0], 1e-4f);
            Assert.AreEqual(0f, w[1, 0, 0], 1e-4f);
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) Assert.AreEqual(1f, w[y, x, 0] + w[y, x, 1], 1e-4f);
            // chunk 1,0 is the north-east one: it holds layer 1 only
            Assert.IsFalse(repeats[0].ContainsKey(4));
            Assert.AreEqual(4, repeats[1][4], 1e-4);
            Assert.AreEqual(8, g.MainRepeat(repeats[1]));
        }

        [Test]
        public void Fit_KeepsTheMostGround_TheRestTakeTheClosestColour()
        {
            var g = GroundSplats.Parse("{" + Terrain + ",\"layers\":[" + Layer(0, 0.5, 0.1) + "," + Layer(1, 0.1, 0.8) + "," + Layer(2, 0.4, 0.9) + "],\"tiles\":[]}", dir);
            var notes = new List<string>();
            CollectionAssert.AreEqual(new[] { 0, 1, 1 }, g.Fit(2, notes));
            Assert.AreEqual(1, notes.Count);
            Assert.AreEqual(102, g.Kept(new[] { 0, 1, 1 })[1].Id);
            notes.Clear();
            CollectionAssert.AreEqual(new[] { 0, 1, 2 }, g.Fit(32, notes));
            Assert.AreEqual(0, notes.Count);
        }

        [Test]
        public void ModxMosaic_NorthIsUp()
        {
            Picture("n.png", 4, (x, row) => Grey(row < 2 ? 10 : 20));        // the northern tile: its south half is 10
            Picture("s.png", 4, (x, row) => Grey(row < 2 ? 30 : 40));
            var g = GroundSplats.Parse("{" + Terrain + ",\"layers\":[],\"tiles\":[{\"id\":\"t0_0\",\"chunks\":[0,0,1,1],\"weights\":[],\"modx\":\"n.png\"}," +
                "{\"id\":\"t0_2\",\"chunks\":[0,2,1,3],\"weights\":[],\"modx\":\"s.png\"}]}", dir);
            var notes = new List<string>();
            CollectionAssert.AreEqual(new[] { 0, 0, 2, 4 }, g.ChunkRect());
            var t = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            t.LoadImage(g.ModxMosaic(4096, notes));
            Assert.AreEqual(4, t.width); Assert.AreEqual(8, t.height);
            var rows = new int[8];
            for (int y = 0; y < 8; ++y) rows[y] = t.GetPixels32()[y * 4].r;  // from the south
            CollectionAssert.AreEqual(new[] { 30, 30, 40, 40, 10, 10, 20, 20 }, rows);
            t.LoadImage(g.ModxMosaic(4, notes));
            Assert.AreEqual(4, t.height);
            Object.DestroyImmediate(t);
        }

        [Test]
        public void Terrain_MicroSplatIsAUnityTerrain()
        {
            var o = new ImportOptions();
            Assert.AreEqual(GroundMode.Castlemist, o.ground);
            o.SetTerrain("microsplat");
            Assert.AreEqual(TerrainMode.UnityTerrain, o.terrain);
            Assert.AreEqual(GroundMode.MicroSplat, o.ground);
            o.SetTerrain("mesh");
            Assert.AreEqual(GroundMode.Castlemist, o.ground);
        }
    }
}
