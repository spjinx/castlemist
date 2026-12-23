// castlemist: EditMode tests for a map's prop and weather sounds (MapSounds.Setup): no sound twice at a prop, VRChat's
// spatial component, the Sound Effects slider, and a second run that adds nothing.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist.Tests
{
    public class MapSoundsTests
    {
        const string Root = "Assets/CastlemistMapSoundsTest";
        GameObject map, env, torch, flag;

        static string Sound(int index, string name, string mode, params int[] files)
        {
            return "{\"index\":" + index + ",\"name\":\"" + name + "\",\"mode\":\"" + mode + "\",\"files\":[" +
                   string.Join(",", files.Select(f => "{\"fileId\":" + f + ",\"path\":\"audio/map_sounds/" + f + ".wav\",\"weight\":1,\"volume\":1}")) +
                   "],\"volume\":[1,1],\"pitch\":[1,1],\"range\":{\"min\":2,\"max\":20},\"rolloff\":null,\"repeatTime\":" +
                   (mode == "repeat" ? "[4,12]" : "null") + "}";
        }

        static byte[] Wav()
        {
            const int samples = 4410;
            using (var ms = new MemoryStream())
            using (var w = new BinaryWriter(ms))
            {
                w.Write(new[] { 'R', 'I', 'F', 'F' }); w.Write(36 + samples * 2); w.Write(new[] { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
                w.Write(16); w.Write((short)1); w.Write((short)1); w.Write(44100); w.Write(88200); w.Write((short)2); w.Write((short)16);
                w.Write(new[] { 'd', 'a', 't', 'a' }); w.Write(samples * 2);
                for (int i = 0; i < samples; ++i) w.Write((short)(i % 100 * 50));
                return ms.ToArray();
            }
        }

        [SetUp]
        public void Make()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Directory.CreateDirectory(Root + "/audio/map_sounds");
            foreach (int f in new[] { 11, 12, 13, 14 }) File.WriteAllBytes(Root + "/audio/map_sounds/" + f + ".wav", Wav());
            File.WriteAllText(Root + "/manifest.json", "{\"audio\":{\"ambient\":{}}}");
            File.WriteAllText(Root + "/audio/map_sounds.json",
                "{\"scripts\":{" +
                "\"900\":{\"volume\":1,\"sounds\":[" + Sound(0, "fire", "loop", 11) + "]}," +
                "\"901\":{\"volume\":1,\"sounds\":[" + Sound(0, "flap", "loop", 12) + "," + Sound(1, "creak", "repeat", 13) + "]}," +
                "\"902\":{\"volume\":1,\"sounds\":[" + Sound(0, "rainfire", "repeat", 14) + "]}}," +
                "\"emitters\":[{\"prop\":0,\"model\":7,\"script\":900,\"play\":[0],\"map\":[0,0,0],\"alsoModelScript\":true}," +
                "{\"prop\":1,\"model\":8,\"script\":901,\"play\":[0,1],\"map\":[100,0,0]}]," +
                "\"weather\":[{\"block\":\"global\",\"index\":0,\"token\":\"rainfire\",\"script\":902,\"play\":[0]}]}");
            AssetDatabase.Refresh();
            map = new GameObject("GW2_1");
            env = new GameObject("GW2_1_Environment");
            var cell = new GameObject("Cell_c0"); cell.transform.SetParent(map.transform);
            var props = new GameObject("Props"); props.transform.SetParent(cell.transform);
            torch = new GameObject("7_0"); torch.transform.SetParent(props.transform);
            flag = new GameObject("8_1"); flag.transform.SetParent(props.transform);
        }

        [TearDown]
        public void Remove()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            AssetDatabase.DeleteAsset(Root);
        }

        static AudioSource[] Sources() { return UnityEngine.Object.FindObjectsOfType<AudioSource>(true); }

        Component Manager()
        {
            Type type = SceneSetup.FindType("Castlemist.GW2MapSounds");
            Assert.IsNotNull(type, "GW2MapSounds exists with and without the VRChat SDK");
            Component[] all = UnityEngine.Object.FindObjectsOfType(type, true).Cast<Component>().ToArray();
            if (all.Length == 0 && SceneSetup.FindType("UdonSharp.UdonSharpBehaviour") != null) Assume.That(false, "UdonSharp has not compiled the programs");
            Assert.AreEqual(1, all.Length);
            return all[0];
        }

        static T Get<T>(Component c, string field) { return (T)c.GetType().GetField(field).GetValue(c); }

        [Test]
        public void LoopsRepeatsAndWeatherAreManaged()
        {
            var warnings = new List<string>();
            MapSounds.Result res = MapSounds.Setup(map, Root, true, warnings);
            Assert.AreEqual(2, res.Emitters);
            Assert.AreEqual(2, res.Sources);
            Assert.AreEqual(1, res.Repeating);
            Assert.AreEqual(1, res.Weather);
            Assert.AreEqual(4, Sources().Length);
            Component m = Manager();
            Assert.IsEmpty(warnings);
            Assert.AreEqual(2, Get<AudioSource[]>(m, "loops").Length);
            AudioSource[] rep = Get<AudioSource[]>(m, "repeaters");
            Assert.AreEqual(2, rep.Length);   // the creak, and the weather that only repeats
            AudioSource rain = rep.Single(a => a.transform.IsChildOf(env.transform));
            Assert.AreEqual(0f, rain.spatialBlend);
            Assert.IsTrue(rain.gameObject.activeInHierarchy);
            Assert.Greater(Get<float[]>(m, "repeatReach")[Array.IndexOf(rep, rain)], 1e6f);
            Assert.IsTrue(Sources().All(a => !a.playOnAwake), "the manager starts them, each at its own place");
            Assert.IsTrue(Sources().All(a => a.clip.loadType == AudioClipLoadType.CompressedInMemory));
        }

        [Test]
        public void SecondRunAddsNothingAndOffRemovesAll()
        {
            var warnings = new List<string>();
            MapSounds.Setup(map, Root, true, warnings);
            int objects = UnityEngine.Object.FindObjectsOfType<Transform>(true).Length;
            string first = MapSounds.Setup(map, Root, true, warnings).ToString();
            Assert.AreEqual(objects, UnityEngine.Object.FindObjectsOfType<Transform>(true).Length);
            Assert.AreEqual(4, Sources().Length);
            Assert.AreEqual(first, MapSounds.Setup(map, Root, true, warnings).ToString());
            MapSounds.Setup(map, Root, false, warnings);
            Assert.AreEqual(0, Sources().Length);
        }

        [Test]
        public void ModelsOwnLoopWithTheSameFileIsDropped()
        {
            Type player = SceneSetup.FindType("Castlemist.GW2SoundPlayer");
            Assume.That(player != null, "GW2SoundPlayer needs the VRChat SDK");
            Assume.That(Demolishables.EnsurePrograms(new List<string>()) && Demolishables.ProgramCompiled("GW2SoundPlayer"));
            Component own = SceneSetup.AddUdonAware(torch, player);
            var clip = AssetDatabase.LoadAssetAtPath<AudioClip>(Root + "/audio/map_sounds/11.wav");
            var other = AssetDatabase.LoadAssetAtPath<AudioClip>(Root + "/audio/map_sounds/12.wav");
            SceneSetup.SetField(own, "clips", new[] { clip, other, clip });
            SceneSetup.SetField(own, "first", new[] { 0, 1, 2 });
            SceneSetup.SetField(own, "count", new[] { 1, 1, 1 });
            SceneSetup.SetField(own, "loop", new[] { true, true, false });
            MapSounds.Result res = MapSounds.Setup(map, Root, true, new List<string>());
            Assert.AreEqual(1, res.OwnDropped);
            CollectionAssert.AreEqual(new[] { 0, 1, 1 }, Get<int[]>(own, "count"));   // the other loop and the one-shot stay
            Assert.AreEqual(1, torch.GetComponentsInChildren<AudioSource>(true).Length);   // the bound one plays
            Assert.AreEqual(0, MapSounds.Setup(map, Root, true, new List<string>()).OwnDropped);
        }

        [Test]
        public void SourcesHaveVrchatsSpatialComponent()
        {
            Type type = SceneSetup.FindType("VRC.SDK3.Components.VRCSpatialAudioSource");
            Assume.That(type != null, "the VRChat SDK is not in this project");
            MapSounds.Setup(map, Root, true, new List<string>());
            foreach (AudioSource a in Sources())
            {
                Component sp = a.GetComponent(type);
                Assert.IsNotNull(sp, a.name);
                Assert.AreEqual(a.spatialBlend > 0f, Get<bool>(sp, "EnableSpatialization"), a.name);
                Assert.IsTrue(Get<bool>(sp, "UseAudioSourceVolumeCurve"));
                Assert.AreEqual(0f, Get<float>(sp, "Near"));
                Assert.AreEqual(a.maxDistance, Get<float>(sp, "Far"));
                Assert.AreEqual(0f, Get<float>(sp, "Gain"));
            }
        }

        [Test]
        public void SoundEffectsSliderIsLinked()
        {
            Type perf = SceneSetup.FindType("Castlemist.GW2Performance");
            Assume.That(perf != null, "GW2Performance needs the VRChat SDK");
            Assume.That(Demolishables.EnsurePrograms(new List<string>()) && Demolishables.ProgramCompiled("GW2Performance"));
            Component menu = SceneSetup.AddUdonAware(new GameObject("Menu"), perf);
            MapSounds.Setup(map, Root, true, new List<string>());
            Assert.AreSame(menu, Get<Component>(Manager(), "settings"));
        }
    }
}
