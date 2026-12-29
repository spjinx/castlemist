// castlemist: EditMode tests for the maps' ambient particles (ParticleFields.cs, GW2 Particle Field.shader): which ones
// show, when they blink and how they fade, read back from the shader.
using System.Collections.Generic;
using System.IO;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist.Tests
{
    public class ParticleFieldTests
    {
        const string Root = "Assets/CastlemistFieldTest";
        const float Tile = 1000;

        /// One particle in the middle of its tile, 100 x 100 units, seed 0 (so its twinkle is 1), and a material that draws
        /// it plain: twice @p grey x alpha.
        static Material Plain(out Mesh mesh, out Texture2D tex, float grey = 0.25f)
        {
            mesh = new Mesh();
            var at = new Vector3(0.5f, 0.5f, 0.5f);
            mesh.vertices = new[] { at, at, at, at };
            mesh.colors = new[] { new Color(0, 1, 0, 1), new Color(1, 1, 0, 1), new Color(0, 0, 0, 1), new Color(1, 0, 0, 1) };
            var size = new Vector2(100, 100);
            mesh.SetUVs(0, new[] { size, size, size, size });
            mesh.SetUVs(1, new Vector2[4]);
            mesh.SetUVs(2, new[] { new Vector2(0, 0.25f), new Vector2(0, 0.75f), new Vector2(0, -0.25f), new Vector2(0, -0.75f) });
            mesh.triangles = new[] { 0, 1, 2, 2, 1, 3 };
            tex = new Texture2D(2, 2, TextureFormat.RGBAFloat, false, true);
            var c = new Color(grey, grey, grey, 1);
            tex.SetPixels(new[] { c, c, c, c });
            tex.Apply();
            var mat = new Material(Shader.Find("Castlemist/GW2 Particle Field"));
            mat.SetTexture("_MainTex", tex);
            mat.SetFloat("_Extent", Tile);
            mat.SetVector("_Speed", Vector4.zero);
            mat.SetFloat("_UnityScale", 1);
            mat.SetFloat("_SoftFade", 0);
            mat.SetVector("_ShowIn", new Vector4(1, 1, 0, 0));
            return mat;
        }

        /// What the shader draws at @p seconds, 64 x 64, 200 units across at the particle. @p off: how far the particle is from the
        /// middle of the camera's tile along its view, as a share of the tile.
        static Color[] Drawn(Material mat, Mesh mesh, float seconds, float off = 0, float roll = 0)
        {
            // map (500, 500, 500) is (500, -500, 500) here; the tile's middle lies 565.05 ahead of the camera
            var middle = new Vector3(500, -500, 500);
            Vector3 eye = middle - Vector3.forward * (Tile * (0.5f + off) + 65.05f);
            Matrix4x4 view = Matrix4x4.Scale(new Vector3(1, 1, -1)) * Matrix4x4.TRS(eye, Quaternion.Euler(0, 0, roll), Vector3.one).inverse;
            var rt = new RenderTexture(64, 64, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            var cmd = new CommandBuffer();
            cmd.SetRenderTarget(rt);
            cmd.ClearRenderTarget(false, true, new Color(0.5f, 0, 0, 1));
            cmd.SetViewProjectionMatrices(view, Matrix4x4.Ortho(-100, 100, -100, 100, 0.1f, 5000));
            cmd.SetGlobalVector("_WorldSpaceCameraPos", eye);
            cmd.SetGlobalVector("_Time", new Vector4(seconds / 20, seconds, seconds * 2, seconds * 3));
            cmd.DrawMesh(mesh, Matrix4x4.identity, mat, 0, 0);
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();
            RenderTexture.active = rt;
            var t = new Texture2D(64, 64, TextureFormat.RGBAFloat, false, true);
            t.ReadPixels(new Rect(0, 0, 64, 64), 0, 0);
            t.Apply();
            RenderTexture.active = null;
            Color[] px = t.GetPixels();
            Object.DestroyImmediate(t);
            Object.DestroyImmediate(rt);
            return px;
        }

        /// How much of the particle shows at its middle, 0..1 (green: the background has none).
        static float Shown(Material mat, Mesh mesh, float seconds, float off = 0) { return Drawn(mat, mesh, seconds, off)[32 * 64 + 32].g / 0.5f; }

        [Test]
        public void NoLifetimeAndNoPeriodIsAlwaysOn()
        {
            Material mat = Plain(out Mesh mesh, out _);
            mat.SetVector("_Life", Vector4.zero);
            foreach (float t in new[] { 0f, 0.4f, 3.3f, 57f, 901f }) Assert.AreEqual(1, Shown(mat, mesh, t), 0.01f, t + " s");
        }

        [Test]
        public void AParticleWithALifetimeBlinksAsBefore()
        {
            Material mat = Plain(out Mesh mesh, out _);
            mat.SetVector("_Life", new Vector4(3, 3, 2, 2));   // 3 s off, 2 s on
            foreach (float t in new[] { 0.1f, 1f, 1.9f, 5.1f, 6.9f, 101f }) Assert.AreEqual(1, Shown(mat, mesh, t), 0.01f, t + " s: on");
            foreach (float t in new[] { 2.1f, 3.5f, 4.9f, 7.1f, 9.8f, 104f }) Assert.AreEqual(0, Shown(mat, mesh, t), 1e-4f, t + " s: off");
            mat.SetVector("_Life", new Vector4(0, 0, 2, 2));   // no pause
            foreach (float t in new[] { 0.1f, 1.9f, 2.1f, 9f }) Assert.AreEqual(1, Shown(mat, mesh, t), 0.01f, t + " s: no pause");
            mat.SetVector("_Life", new Vector4(3, 3, 0, 0));   // only a pause
            foreach (float t in new[] { 0.5f, 2f, 9f }) Assert.AreEqual(0, Shown(mat, mesh, t), 1e-4f, t + " s: only a pause");
        }

        [Test]
        public void ItFadesTowardsTheTilesEdge()
        {
            Material mat = Plain(out Mesh mesh, out _);
            foreach (Vector4 life in new[] { Vector4.zero, new Vector4(0, 0, 5, 5) })
            {
                mat.SetVector("_Life", life);
                foreach (float off in new[] { 0f, 0.2f, 0.35f, 0.45f }) Assert.AreEqual(1 - Mathf.Pow(2 * off, 4), Shown(mat, mesh, 1, off), 0.01f, off + " of the tile");
            }
        }

        [Test]
        public void AMaterialFromBeforeStaysAsItWas()
        {
            Material mat = Plain(out Mesh mesh, out _);
            mat.SetVector("_ShowIn", new Vector4(-1, -1, -1, 0));
            Assert.AreEqual(mat.GetVector("_ShowIn"), new Material(mat.shader).GetVector("_ShowIn"), "what a .mat without the property gets");
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "hidden, as nothing says where it belongs");
            mat.SetVector("_Life", new Vector4(3, 3, 2, 2));
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f);
            Assert.AreEqual(0, Shown(mat, mesh, 3), 1e-4f);
        }

        [Test]
        public void BubblesShowOnlyUnderWater()
        {
            Material mat = Plain(out Mesh mesh, out _);   // the camera's map z is 500, down
            mat.SetVector("_ShowIn", new Vector4(0, 0, 1, 0));
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "a map without water");
            mat.SetFloat("_WaterZ", 0);
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f, "the camera under water");
            mat.SetFloat("_WaterZ", 600);
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "above it");
            mat.SetVector("_ShowIn", new Vector4(1, 1, 0, 0));
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f, "snow above it");
            mat.SetFloat("_WaterZ", 0);
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "no snow under water");
        }

        [Test]
        public void DayAndNightFieldsShowInTheirTime()
        {
            Material mat = Plain(out Mesh mesh, out _);
            mat.SetVector("_ShowIn", new Vector4(0, 1, 0, 0));
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "a night field by day");
            mat.SetFloat("_DayWeight", 0);
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f, "by night");
            mat.SetVector("_ShowIn", new Vector4(1, 0, 0, 0));
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-4f, "a day field by night");
        }

        [Test]
        public void NothingShowsInsideACutout()
        {
            Material mat = Plain(out Mesh mesh, out _);
            // a box of half size 200 round the particle, map axes; then one beside it
            void Box(float x) { mat.SetVector("_Cut0X", new Vector4(1 / 200f, 0, 0, -x / 200)); mat.SetVector("_Cut0Y", new Vector4(0, 1 / 200f, 0, -500 / 200f)); mat.SetVector("_Cut0Z", new Vector4(0, 0, 1 / 200f, -500 / 200f)); }
            Box(500);
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f, "a box that is not counted");
            mat.SetFloat("_Cuts", 1);
            Assert.AreEqual(0, Shown(mat, mesh, 1), 1e-3f, "inside");
            Box(900);
            Assert.AreEqual(1, Shown(mat, mesh, 1), 0.01f, "outside");
        }

        [Test]
        public void RainFallsInStreaksHoweverTheHeadIsTilted()
        {
            Material mat = Plain(out Mesh mesh, out _);
            var size = new Vector2(10, 80);
            mesh.SetUVs(0, new[] { size, size, size, size });
            mat.SetFloat("_FieldType", 0);
            mat.SetVector("_Direction", new Vector4(0, 0, 1, 0));   // down: a map's up is -z
            foreach (float roll in new[] { 0f, 90f })
            {
                Color[] px = Drawn(mat, mesh, 0, 0, roll);
                // 50 units from the middle along the picture's height and its width (64 px = 200 units)
                float high = px[48 * 64 + 32].g, wide = px[32 * 64 + 48].g;
                Assert.AreEqual(0.5f, roll == 0 ? high : wide, 0.01f, roll + ": along the fall");
                Assert.AreEqual(0, roll == 0 ? wide : high, 1e-4f, roll + ": across it");
            }
        }

        [Test]
        public void TheImportReadsAFieldsFlags()
        {
            Directory.CreateDirectory(Root);
            var t = new Texture2D(4, 4);
            File.WriteAllBytes(Root + "/dot.png", t.EncodeToPNG());
            Object.DestroyImmediate(t);
            AssetDatabase.ImportAsset(Root + "/dot.png");
            var map = new GameObject("GW2_1");
            try
            {
                string F(string name, int flags, int type = 2) => "{\"name\":\"" + name + "\",\"flags\":" + flags + ",\"type\":" + type + ",\"particleCount\":3,\"extent\":500,\"opacity\":[1,1],\"scaleX\":[1,1],\"scaleY\":[1,1],\"lifetime\":[0,0],\"period\":[0,0],\"texColRow\":[1,1]}";
                var fields = (List<object>)MiniJson.Parse("[" + string.Join(",", F("glow", 0x26), F("snow", 0x46), F("night", 0x24), F("day", 0x42), F("bubbles", 0x28), F("rain", 0x46, 0), F("smoke", 0x86), F("other", 0x36)) + "]");
                var cuts = (List<object>)MiniJson.Parse("[{\"name\":\"hall\",\"x\":[1,2,3,4],\"y\":[5,6,7,8],\"z\":[9,10,11,12]}]");
                var warnings = new List<string>();
                Assert.AreEqual(6, ParticleFields.Build(map, fields, f => Root + "/dot.png", Root + "/Mats", 0.0254f, warnings, cuts, 40));
                Assert.IsTrue(warnings.Exists(w => w.Contains("smoke") && w.Contains("0x80")), string.Join("\n", warnings));
                Material M(string name) => AssetDatabase.LoadAssetAtPath<Material>(Root + "/Mats/" + name + ".mat");
                Assert.AreEqual((float)BlendMode.One, M("glow").GetFloat("_DstBlend"));
                Assert.AreEqual((float)BlendMode.OneMinusSrcAlpha, M("snow").GetFloat("_DstBlend"));
                Assert.AreEqual(new Vector4(1, 1), M("glow").GetVector("_ShowIn"));
                Assert.AreEqual(new Vector4(0, 1), M("night").GetVector("_ShowIn"));
                Assert.AreEqual(new Vector4(1, 0), M("day").GetVector("_ShowIn"));
                Assert.AreEqual(new Vector4(0, 0, 1), M("bubbles").GetVector("_ShowIn"));
                Assert.AreEqual(40f, M("bubbles").GetFloat("_WaterZ"));
                Assert.AreEqual(0f, M("rain").GetFloat("_FieldType"));
                Assert.AreEqual(1f, M("glow").GetFloat("_Cuts"));
                Assert.AreEqual(new Vector4(5, 6, 7, 8), M("glow").GetVector("_Cut0Y"));
                CollectionAssert.AreEquivalent(new[] { M("night"), M("day") }, ParticleFields.DayNightMaterials(map));
            }
            finally
            {
                Object.DestroyImmediate(map);
                AssetDatabase.DeleteAsset(Root);
            }
        }
    }
}
