// castlemist: EditMode tests for the game's colour layers on Castlemist/GW2 (CastlemistColorLayers.cs, GW2ColorLayers.cginc):
// the shader's sum against the same sum worked out here, faces up on a turned object, and what is switched off for it.
using System.Collections.Generic;
using System.IO;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist.Tests
{
    public class ColorLayerTests
    {
        const string Root = "Assets/CastlemistLayerTest", Folder = Root + "/models/1";

        // file id -> its one colour (stored bytes)
        static readonly Dictionary<long, Color32> Files = new Dictionary<long, Color32>
        {
            { 10, new Color32(180, 90, 40, 255) }, { 11, new Color32(40, 200, 90, 100) }, { 12, new Color32(210, 150, 60, 255) },
            { 13, new Color32(70, 190, 128, 255) }, { 14, new Color32(230, 235, 245, 110) }, { 15, new Color32(20, 40, 220, 200) },
        };

        static void Write(string path, Color32 c, bool srgb)
        {
            var t = new Texture2D(8, 8, TextureFormat.RGBA32, false);
            var px = new Color32[64];
            for (int i = 0; i < 64; ++i) px[i] = c;
            t.SetPixels32(px);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllBytes(path, t.EncodeToPNG());
            Object.DestroyImmediate(t);
            AssetDatabase.ImportAsset(path);
            var ti = (TextureImporter)AssetImporter.GetAtPath(path);
            ti.textureCompression = TextureImporterCompression.Uncompressed;
            ti.sRGBTexture = srgb;
            ti.SaveAndReimport();
        }

        [OneTimeSetUp]
        public void Make()
        {
            foreach (KeyValuePair<long, Color32> f in Files) Write(Root + "/textures/" + f.Key + ".png", f.Value, true);
            // as the exporter writes them: the base's alpha 1, the decal's doubled, the rest the file as it is
            Color32 b = Files[10], d = Files[11];
            Write(Root + "/textures/gen/base.png", new Color32(b.r, b.g, b.b, 255), true);
            Write(Root + "/textures/gen/decal.png", new Color32(d.r, d.g, d.b, 200), true);
            Write(Root + "/textures/gen/mod.png", Files[12], true);
            Write(Root + "/textures/gen/mask.png", Files[13], false);
            Write(Root + "/textures/gen/snow.png", Files[14], true);
            Directory.CreateDirectory(Folder);
        }

        [OneTimeTearDown]
        public void Clear() { AssetDatabase.DeleteAsset(Root); }

        const string Json = @"{""poiyomi"":""10"",""materials"":[{""name"":""M"",""key"":""k"",""amat"":69887,""mode"":0,""maps"":{
 ""baseColor"":{""file"":""../../textures/gen/base.png"",""uv"":0,""fileId"":10},""decal"":{""file"":""../../textures/gen/decal.png"",""uv"":0,""fileId"":11},
 ""decalMask"":{""file"":""../../textures/gen/mask.png"",""uv"":0,""fileId"":13},
 ""extras"":[{""file"":""../../textures/gen/mod.png"",""uv"":0,""fileId"":12,""role"":""mod"",""use"":""detail-multiply2x""},
  {""file"":""../../textures/gen/mask.png"",""uv"":0,""fileId"":13,""role"":""mask""}]},
 ""projector"":{""file"":""../../textures/gen/snow.png"",""uv"":0,""fileId"":14},""gw2"":{""prjfall"":0.4},""gw2Vectors"":{""prjfall"":[0.4,0.7,0,0]}}]}";

        static readonly string Layers = @"[{""texture"":10,""uv"":0,""weight"":[],""color"":[0.9,0.8,1.1],""multiply"":[{""texture"":12,""uv"":0,""fade"":1.0}],""placementColor"":true},
 {""texture"":11,""uv"":0,""strength"":0.9,""weight"":[{""texture"":11,""uv"":0,""channel"":""a"",""curve"":""2x""},{""texture"":13,""uv"":0,""channel"":""r"",""curve"":""1-x""}],
  ""multiply"":[{""texture"":12,""uv"":0,""fade"":0.5},{""texture"":13,""uv"":0,""fade"":0.25}],""placementColor"":false},
 {""texture"":15,""uv"":3,""weight"":[{""texture"":13,""uv"":0,""channel"":""g"",""curve"":""2-2x""},{""texture"":15,""uv"":3,""channel"":""b"",""curve"":""2x-1""}],""multiply"":[],""placementColor"":false},
 {""texture"":14,""uv"":0,""weight"":[{""texture"":14,""uv"":0,""channel"":""a"",""curve"":""x""}],""upFall"":[0.4,0.7],""multiply"":[],""placementColor"":true}]";

        static MaterialsFile.MaterialEntry Entry(string layers, string json = Json)
        {
            MaterialsFile f = MaterialsFile.Parse(json, "t");
            if (layers == null) return f.Materials[0];
            var root = (Dictionary<string, object>)MiniJson.Parse("{\"layers\":" + layers + "}");
            var model = new WorldManifest.ModelEntry();
            model.ColorLayers["k"] = WorldManifest.ColorLayer.Read(new JObj(root, "t"));
            return f.TakeLayers(model).Materials[0];
        }

        static Material Build(MaterialsFile.MaterialEntry e, out List<string> warnings)
        {
            warnings = new List<string>();
            MaterialContext ctx = MaterialContext.Create(warnings, ShaderMode.Castlemist);
            return PoiyomiMaterials.BuildModelMaterial(ctx, e, Folder, false, null, Folder + "/m.mat");
        }

        /// The colour the baker gets (the Meta pass), linear, with the object turned by @p turn.
        static Color Drawn(Material mat, Quaternion turn)
        {
            var mesh = new Mesh();
            mesh.vertices = new[] { new Vector3(0, 0, 0), new Vector3(1, 0, 0), new Vector3(0, 0, 1), new Vector3(1, 0, 1) };
            mesh.normals = new[] { Vector3.up, Vector3.up, Vector3.up, Vector3.up };
            var uv = new[] { new Vector2(0, 0), new Vector2(1, 0), new Vector2(0, 1), new Vector2(1, 1) };
            for (int k = 0; k < 4; ++k) mesh.SetUVs(k, uv);
            mesh.triangles = new[] { 0, 2, 1, 2, 3, 1 };
            var rt = new RenderTexture(8, 8, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            var cmd = new CommandBuffer();
            cmd.SetRenderTarget(rt);
            cmd.ClearRenderTarget(false, true, Color.clear);
            cmd.SetGlobalVector("unity_MetaVertexControl", new Vector4(1, 0, 0, 0));
            cmd.SetGlobalVector("unity_LightmapST", new Vector4(1, 1, 0, 0));
            cmd.SetGlobalFloat("_CmProxyBake", 1f);
            cmd.SetViewProjectionMatrices(Matrix4x4.identity, GL.GetGPUProjectionMatrix(Matrix4x4.Ortho(0, 1, 0, 1, -1, 1), true));
            cmd.DrawMesh(mesh, Matrix4x4.Rotate(turn), mat, 0, mat.FindPass("META"));
            cmd.SetGlobalFloat("_CmProxyBake", 0f);
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();
            RenderTexture.active = rt;
            var t = new Texture2D(8, 8, TextureFormat.RGBAFloat, false, true);
            t.ReadPixels(new Rect(0, 0, 8, 8), 0, 0);
            t.Apply();
            RenderTexture.active = null;
            Color c = t.GetPixel(4, 4);
            Object.DestroyImmediate(t);
            Object.DestroyImmediate(rt);
            Object.DestroyImmediate(mesh);
            return c;
        }

        static float[] File4(long id) { Color32 c = Files[id]; return new[] { c.r / 255f, c.g / 255f, c.b / 255f, c.a / 255f }; }

        /// The same sum on the CPU (docs/research/gw2-map-layers.md). @p tint: the placement's colour, stored numbers.
        static Color Sum(List<WorldManifest.ColorLayer> layers, float up, float[] tint)
        {
            var c = new float[3];
            for (int n = 0; n < layers.Count; ++n)
            {
                WorldManifest.ColorLayer l = layers[n];
                float w = (float)l.Strength;
                if (l.UpFall != null)
                {
                    float f = 0.5f + 0.5f * up, t = Mathf.Clamp01((f * f - (float)l.UpFall[0]) / (float)(l.UpFall[1] - l.UpFall[0]));
                    w *= t * t * (3 - 2 * t);
                }
                foreach (WorldManifest.LayerWeight x in l.Weights)
                {
                    float v = File4(x.Texture)[x.Channel];
                    w *= Mathf.Clamp01(x.Curve == 0 ? 2 * v : x.Curve == 1 ? v : x.Curve == 2 ? 1 - v : x.Curve == 3 ? 2 * v - 1 : 2 - 2 * v);
                }
                for (int k = 0; k < 3; ++k)
                {
                    float v = File4(l.Texture)[k] * (l.Color != null ? (float)l.Color[k] : 1f) * (l.PlacementColor ? tint[k] : 1f);
                    foreach (WorldManifest.LayerMod m in l.Mods) v *= 1 + (float)m.Fade * (2 * File4(m.Texture)[k] - 1);
                    c[k] = n == 0 ? v : Mathf.Lerp(c[k], v, w);
                }
            }
            float Lin(float v) => v <= 0.04045f ? v / 12.92f : Mathf.Pow((v + 0.055f) / 1.055f, 2.4f);
            return QualitySettings.activeColorSpace == ColorSpace.Linear ? new Color(Lin(c[0]), Lin(c[1]), Lin(c[2])) : new Color(c[0], c[1], c[2]);
        }

        static void Same(Color want, Color have, string what)
        {
            for (int k = 0; k < 3; ++k) Assert.AreEqual(want[k], have[k], 0.004f, what + ": want " + want + ", drawn " + have);
        }

        [Test]
        public void TheShaderAddsUpWhatTheGameDoes()
        {
            MaterialsFile.MaterialEntry e = Entry(Layers);
            Material mat = Build(e, out List<string> warnings);
            Assert.AreEqual(4f, mat.GetFloat("_UseColorLayers"), string.Join("\n", warnings));
            var white = new[] { 1f, 1f, 1f };
            Same(Sum(e.ColorLayers, 1, white), Drawn(mat, Quaternion.identity), "lying");
            Same(Sum(e.ColorLayers, 0, white), Drawn(mat, Quaternion.Euler(90, 0, 0)), "on its side");
            Same(Sum(e.ColorLayers, -1, white), Drawn(mat, Quaternion.Euler(180, 0, 0)), "upside down");
            float tilt = Mathf.Cos(40 * Mathf.Deg2Rad);
            Same(Sum(e.ColorLayers, tilt, white), Drawn(mat, Quaternion.Euler(0, 30, 0) * Quaternion.Euler(40, 0, 0)), "tilted");
            Assert.Greater(Sum(e.ColorLayers, 1, white).b, Sum(e.ColorLayers, 0, white).b, "the snow is only on top");
            // a placement's colour: the layers that take it, no other
            var tint = new[] { 1.5f, 0.5f, 0.8f };
            mat.SetColor("_Color", new Color(tint[0], tint[1], tint[2], 1));
            Same(Sum(e.ColorLayers, 0.2f, tint), Drawn(mat, Quaternion.Euler(Mathf.Acos(0.2f) * Mathf.Rad2Deg, 0, 0)), "tinted");
        }

        [Test]
        public void NothingIsDrawnTwice()
        {
            Material mat = Build(Entry(Layers), out List<string> warnings);
            foreach (string f in new[] { "_UseInterior", "_UseDetailMod", "_UseScreenLayer", "_R6Proj" }) Assert.AreEqual(0f, mat.GetFloat(f), f);
            Assert.AreEqual(Color.white, mat.GetColor("_Color"));
            Assert.IsNull(mat.GetTexture("_MaskTex"));
            Assert.IsFalse(warnings.Exists(w => w.Contains("not mapped")), string.Join("\n", warnings));
            // the files the material had stay shared, the decal is the file itself (its alpha is not the exported one's)
            var used = new List<string>();
            foreach (string s in CastlemistMaterials.LayerSlots) if (mat.GetTexture(s) != null) used.Add(AssetDatabase.GetAssetPath(mat.GetTexture(s)));
            CollectionAssert.AreEquivalent(new[] { Root + "/textures/11.png", Root + "/textures/gen/mod.png", Root + "/textures/gen/mask.png", Root + "/textures/15.png", Root + "/textures/gen/snow.png" }, used);
            // the decal's and the projector's shine go along, x the mask's blue (69887)
            Assert.AreEqual(1f, mat.GetVector("_Layer1C").w);
            Assert.AreEqual(3f, mat.GetVector("_Layer3C").w);
            Assert.Greater(mat.GetVector("_LayerShine").x, 1f);
            Assert.IsTrue(mat.enableInstancing);
            Assert.AreEqual(0, mat.shaderKeywords.Length);
        }

        [Test]
        public void OnlyAPatternIsCappedAsOne()
        {
            Material mat = Build(Entry(Layers), out _);
            foreach (string s in CastlemistMaterials.LayerSlots)
            {
                string file = Path.GetFileName(AssetDatabase.GetAssetPath(mat.GetTexture(s)));
                Assert.AreEqual(file == "mod.png" || file == "mask.png", CastlemistMaterials.IsLayerMod(mat, s) == true, s + " " + file);
            }
            Assert.IsNull(CastlemistMaterials.IsLayerMod(mat, "_BumpMap"));
            Assert.IsNull(CastlemistMaterials.IsLayerMod(Build(Entry(null), out _), "_DetailMod"));
        }

        [Test]
        public void AnExportWithoutLayersDrawsAsBefore()
        {
            Material mat = Build(Entry(null), out _);
            Assert.AreEqual(0f, mat.GetFloat("_UseColorLayers"));
            Assert.AreEqual(1f, mat.GetFloat("_UseInterior"));
            Assert.AreEqual(3f, mat.GetFloat("_InteriorMode"));
            Assert.AreEqual(1f, mat.GetFloat("_UseDetailMod"));
            Assert.AreEqual(1f, mat.GetFloat("_R6Proj"));
            Assert.AreEqual(Root + "/textures/gen/decal.png", AssetDatabase.GetAssetPath(mat.GetTexture("_InteriorTex")));
        }

        [Test]
        public void ALayerItCannotDrawLeavesTheMaterialAsItWas()
        {
            Material mat = Build(Entry(@"[{""texture"":10,""uv"":0,""weight"":[],""multiply"":[]},{""texture"":99,""uv"":0,""weight"":[],""multiply"":[]}]"), out List<string> warnings);
            Assert.AreEqual(0f, mat.GetFloat("_UseColorLayers"));
            Assert.AreEqual(1f, mat.GetFloat("_UseInterior"));
            Assert.IsTrue(warnings.Exists(w => w.Contains("textures/99.png")));
            // a second build of the same .mat, with layers it can draw
            mat = Build(Entry(Layers), out _);
            Assert.AreEqual(4f, mat.GetFloat("_UseColorLayers"));
            mat = Build(Entry(null), out _);
            Assert.AreEqual(0f, mat.GetFloat("_UseColorLayers"));
            Assert.AreEqual(1f, mat.GetFloat("_UseInterior"));
        }

        [Test]
        public void AnEffectKeepsItsOwnColour()
        {
            Material mat = Build(Entry(Layers, Json.Replace("\"mode\":0", "\"mode\":0,\"unlit\":true")), out _);
            Assert.AreEqual(0f, mat.GetFloat("_UseColorLayers"));
        }

        [Test]
        public void AScaleIsAboutTheGamesOrigin()
        {
            // uv 0.25 (from the top) x 2 = 0.5 from the top: Unity v = 2 v + (1 - 2)
            Material mat = Build(Entry(@"[{""texture"":15,""uv"":2,""uvScale"":2.0,""weight"":[],""multiply"":[]}]"), out _);
            Assert.AreEqual(1f, mat.GetFloat("_UseColorLayers"));
            Assert.AreEqual(2f, mat.GetVector("_LayerScaleA").x);
            Assert.AreEqual(2f, mat.GetVector("_LayerUVA").x);
            Same(Sum(Entry(@"[{""texture"":15,""uv"":2,""weight"":[],""multiply"":[]}]").ColorLayers, 1, new[] { 1f, 1f, 1f }), Drawn(mat, Quaternion.identity), "scaled");
        }

        [Test]
        public void AMeshKeepsTheUvSetsItsLayersRead()
        {
            Material mat = Build(Entry(Layers), out _);
            int need = MeshLean.Needs(mat);
            Assert.AreNotEqual(0, need & 1 << 4, "UV0");
            Assert.AreNotEqual(0, need & 1 << 7, "UV3, of the third layer");
            Assert.AreEqual(0, need & 1 << 6, "UV2, read by nothing");
        }
    }
}
