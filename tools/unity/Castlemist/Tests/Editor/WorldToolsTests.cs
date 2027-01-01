using System.Collections.Generic;
using NUnit.Framework;
using UnityEngine;

namespace Castlemist.Tests
{
    /// The map's water colours on Mochie's shader, the river flow picture, and the box of the snow and fog: the parts that need none of
    /// the tools.
    public class WorldToolsTests
    {
        static WorldManifest.WaterEntry Water(double attenuation)
        {
            return new WorldManifest.WaterEntry { Shallow = new[] { 0.404, 0.494, 0.545 }, Deep = new[] { 0.125, 0.169, 0.196 }, DepthAttenuation = attenuation };
        }

        [Test] public void WaterColoursComeFromTheMap()
        {
            Color t = MochieWater.Tint(Water(15)), a = MochieWater.Absorption(Water(15));
            Assert.AreEqual(0.2645f, t.r, 1e-3f); Assert.AreEqual(0.3315f, t.g, 1e-3f); Assert.AreEqual(0.3705f, t.b, 1e-3f);
            Assert.AreEqual(0.8f, a.b, 1e-3f); Assert.AreEqual(0.593f, a.r, 1e-3f);
            Assert.AreEqual(3f, MochieWater.FogDistance(Water(15)), 1e-4f);
        }

        [Test] public void WaterWithoutColoursGetsAStartingLook()
        {
            Assert.AreEqual(3f, MochieWater.FogDistance(null));
            Assert.AreEqual(1f, MochieWater.Tint(new WorldManifest.WaterEntry()).a);
            Assert.AreEqual(1f, MochieWater.Absorption(null).a);
        }

        /// A river of four corners, 10 wide and 100 long, that runs toward @p dir.
        static Mesh River(Vector2 at, Vector2 dir)
        {
            var side = new Vector2(-dir.y, dir.x) * 10;
            var m = new Mesh { vertices = new Vector3[4] };
            m.uv = new[] { at, at + side, at + dir * 100, at + dir * 100 + side };
            m.uv2 = new[] { new Vector2(0, 0), new Vector2(0, 10), new Vector2(100, 0), new Vector2(100, 10) };
            m.triangles = new[] { 0, 1, 2, 2, 1, 3 };
            return m;
        }

        [Test] public void RiverFlowPointsDownstream()
        {
            var rivers = new List<Mesh> { River(new Vector2(500, -300), Vector2.up), River(new Vector2(700, -300), Vector2.left) };
            Color[] px = MochieWater.FlowPixels(rivers, 256, out float span);
            Assert.Greater(span, 200f);
            Color At(Vector2 p)
            {
                int i = Mathf.FloorToInt(Mathf.Repeat(p.x / span, 1) * 256), j = Mathf.FloorToInt(Mathf.Repeat(p.y / span, 1) * 256);
                return px[j * 256 + i];
            }
            Color up = At(new Vector2(495, -250)), left = At(new Vector2(650, -305));
            Assert.AreEqual(0.5f, up.r, 0.02f); Assert.AreEqual(1f, up.g, 0.02f);
            Assert.AreEqual(0f, left.r, 0.02f); Assert.AreEqual(0.5f, left.g, 0.02f);
            Color none = At(new Vector2(600, -260));
            Assert.AreEqual(0.5f, none.r, 0.02f); Assert.AreEqual(0.5f, none.g, 0.02f);
            foreach (Mesh m in rivers) Object.DestroyImmediate(m);
        }

        [Test] public void WeatherBoxCoversTheMapAndTheAirAboveIt()
        {
            Bounds low = RedSimWeather.Box(new Bounds(new Vector3(100, 40, -50), new Vector3(1200, 100, 900)));
            Assert.AreEqual(new Vector3(100, 200, -50), low.center);
            Assert.AreEqual(new Vector3(1200, 760, 900), low.size);
            Bounds high = RedSimWeather.Box(new Bounds(new Vector3(0, 400, 0), new Vector3(100, 1200, 100)));
            Assert.AreEqual(-200f, high.min.y, 1e-3f); Assert.AreEqual(1200f, high.max.y, 1e-3f);
        }

        [Test] public void OptionsReadTheirNames()
        {
            Assert.AreEqual(WaterMode.Mochie, ImportOptions.ParseWater("mochie"));
            Assert.Throws<System.ArgumentException>(() => ImportOptions.ParseWater("sea"));
            var o = new ImportOptions();
            string before = o.ToString();
            Assert.IsFalse(before.Contains("water=") || before.Contains("ground=") || before.Contains("weather="), before);
            o.SetTerrain("microsplat"); o.water = WaterMode.Mochie; o.weather = true;
            StringAssert.Contains("ground=microsplat", o.ToString()); StringAssert.Contains("water=mochie", o.ToString()); StringAssert.Contains("weather=redsim", o.ToString());
        }
    }
}
