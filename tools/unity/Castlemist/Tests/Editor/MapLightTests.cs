// castlemist: EditMode tests for a map's own lights (GW2Lights.cs): two records are one light, its strength, and an export
// from before 0.6.3 as before. Also the Standard fallback's thin paint (PoiyomiMaterials.ModeOf).
using System.Collections.Generic;
using System.IO;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist.Tests
{
    public class MapLightTests
    {
        // a lamp dim by day and bright by night; a lamp only for the night; a spot down map +y
        const string Now = @"
 {""unity"":[1,2,3],""color"":[1,0.5,0.25],""intensity"":-0.6,""near"":10,""far"":100,""flags"":8,""spot"":false,""groupIndex"":0,""state"":0,""strength"":0.4},
 {""unity"":[1,2,3],""color"":[1,0.5,0.25],""intensity"":1,""near"":50,""far"":200,""flags"":8,""spot"":false,""groupIndex"":0,""state"":1,""strength"":2},
 {""unity"":[4,5,6],""color"":[1,1,1],""intensity"":-1,""near"":0,""far"":100,""flags"":8,""spot"":false,""groupIndex"":1,""state"":0,""strength"":0},
 {""unity"":[4,5,6],""color"":[1,1,1],""intensity"":0,""near"":0,""far"":100,""flags"":8,""spot"":false,""groupIndex"":1,""state"":1,""strength"":1},
 {""unity"":[7,8,9],""color"":[1,1,1],""intensity"":0.5,""near"":0,""far"":300,""flags"":8,""spot"":true,""groupIndex"":2,""state"":0,""strength"":1.5,""unityDirection"":[0,0,1],""mapDirection"":[0,1,0],""innerAngle"":0.3,""outerAngle"":0.6},
 {""unity"":[7,8,9],""color"":[1,1,1],""intensity"":0.5,""near"":0,""far"":300,""flags"":8,""spot"":true,""groupIndex"":2,""state"":1,""strength"":1.5,""unityDirection"":[0,0,1],""mapDirection"":[0,1,0],""innerAngle"":0.3,""outerAngle"":0.6}";

        static WorldManifest Map(string lights, long id = 7)
        {
            return WorldManifest.Parse(@"{""format"":""castlemist-world"",""version"":1,""map"":{""fileId"":" + id + @",""bounds"":null},""models"":[],""cells"":[],
 ""light"":null,""water"":null,""frameProbe"":null,""sky"":null,""spawn"":null,""mapLights"":{""present"":true,""lights"":[" + lights + @"]},""warnings"":[]}");
        }

        static Light[] Place(WorldManifest m, out List<string> warnings)
        {
            var root = new GameObject("GW2_7");
            warnings = new List<string>();
            int made = GW2Lights.MapLights(root, m, 0.0254f, warnings);
            Light[] l = root.GetComponentsInChildren<Light>();
            Assert.AreEqual(made, l.Length);
            return l;
        }

        static void Clear(Light[] l) { if (l.Length > 0) Object.DestroyImmediate(l[0].transform.root.gameObject); }

        [Test]
        public void OneLightPerPairWithItsStrength()
        {
            Light[] l = Place(Map(Now), out List<string> warnings);
            Assert.AreEqual(2, l.Length, "by day: the dim lamp and the spot");
            Assert.AreEqual("Point 0", l[0].name);
            Assert.AreEqual(0.4f, l[0].intensity, 1e-5f);
            Assert.AreEqual(100 * 0.0254f, l[0].range, 1e-5f);
            Assert.AreEqual(LightmapBakeType.Baked, l[0].lightmapBakeType);
            Assert.AreEqual(1.5f, l[1].intensity, 1e-5f);
            Assert.AreEqual(LightType.Spot, l[1].type);
            Assert.AreEqual(1, Vector3.Dot(l[1].transform.forward, Vector3.forward), 1e-4f, "map +y is Unity +z");
            Assert.AreEqual(1.2f * Mathf.Rad2Deg, l[1].spotAngle, 1e-3f);
            Assert.IsEmpty(warnings);
            Clear(l);
        }

        [Test]
        public void AMapThatStartsAtNightTakesTheNightState()
        {
            long id = 0;
            foreach (long n in DayNight.NightByDefault) id = n;
            Light[] l = Place(Map(Now, id), out _);
            Assert.AreEqual(3, l.Length);
            Assert.AreEqual(2f, l[0].intensity, 1e-5f);
            Assert.AreEqual(200 * 0.0254f, l[0].range, 1e-5f);
            Assert.AreEqual(1f, l[1].intensity, 1e-5f);
            Clear(l);
        }

        [Test]
        public void AnOlderExportImportsAsBefore()
        {
            string old = System.Text.RegularExpressions.Regex.Replace(Now, @",""(state|strength)"":[0-9.]+|,""mapDirection"":\[[^\]]*\]", "");
            Assert.IsFalse(old.Contains("strength") || old.Contains("state") || old.Contains("mapDirection"));
            Light[] l = Place(Map(old), out List<string> warnings);
            Assert.AreEqual(2, l.Length, "the stored intensity above 0, a pair with the same values once");
            Assert.AreEqual(1f, l[0].intensity, 1e-5f);
            Assert.AreEqual(200 * 0.0254f, l[0].range, 1e-5f);
            Assert.AreEqual(0.5f, l[1].intensity, 1e-5f);
            Assert.AreEqual(1, Vector3.Dot(l[1].transform.forward, Vector3.forward), 1e-4f);
            Assert.IsTrue(warnings.Exists(w => w.Contains("2 subtractive")), string.Join("\n", warnings));
            Clear(l);
        }

        [Test]
        public void StandardBlendsThinPaintAndCutsHairAndLeaves()
        {
            const string Root = "Assets/CastlemistPaintTest";
            Directory.CreateDirectory(Root);
            AssetDatabase.Refresh();
            try
            {
                var ctx = new MaterialContext { Shader = Shader.Find("Standard") };
                MaterialsFile f = MaterialsFile.Parse(@"{""poiyomi"":""10"",""materials"":[
 {""name"":""paint"",""mode"":9,""thinPaint"":true,""alphaCutoff"":0.25,""maps"":{}},{""name"":""leaf"",""mode"":9,""alphaCutoff"":0.25,""maps"":{}}]}", "t");
                Material Made(int i) => PoiyomiMaterials.BuildModelMaterial(ctx, f.Materials[i], Root, false, null, Root + "/" + i + ".mat");
                Assert.AreEqual(PoiyomiMaterials.Fade, PoiyomiMaterials.ModeOf(ctx, f.Materials[0], false));
                Assert.AreEqual(PoiyomiMaterials.TransClipping, PoiyomiMaterials.ModeOf(ctx, f.Materials[1], false));
                Material paint = Made(0), leaf = Made(1);
                Assert.AreEqual("Standard", paint.shader.name);
                Assert.AreEqual(2f, paint.GetFloat("_Mode"), "Fade");
                Assert.AreEqual(0f, paint.GetFloat("_ZWrite"));
                Assert.AreEqual(3000, paint.renderQueue);
                Assert.IsTrue(paint.IsKeywordEnabled("_ALPHABLEND_ON") && !paint.IsKeywordEnabled("_ALPHATEST_ON"));
                Assert.AreEqual(1f, leaf.GetFloat("_Mode"), "Cutout");
                Assert.AreEqual(1f, leaf.GetFloat("_ZWrite"));
                Assert.Less(leaf.renderQueue, 3000);
                Assert.IsTrue(leaf.IsKeywordEnabled("_ALPHATEST_ON") && !leaf.IsKeywordEnabled("_ALPHABLEND_ON"));
            }
            finally { AssetDatabase.DeleteAsset(Root); }
        }
    }
}
