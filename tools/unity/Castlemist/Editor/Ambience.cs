// castlemist world import: a map's GW2 ambient script as map-wide ambience (2026-11-03). GW2 plays a map's
// ambience through its ambience system (the client's per-frame driver takes the current ambient script from
// another system and cross-fades two players), not from the map file: the Mad King's Labyrinth's audi chunk is
// empty and no prop carries it. Each map's script is named here (found by soundscan over every AMSP):
//   Mad King's Labyrinth (2499169): 888745, handler "hmadkingmaze": lphallowwind (hollow wind loop), osmadkngmaze
//   (19 Mad King one-shots), osghost (23), oswaterphone (9).
// The script is exported by `gw2dat_cli sound-folder --script <id> --out <export>/ambience/<id>`; this builds
// "<env root>/GW2 Ambience" with one AudioSource per sound and Runtime/GW2Ambience (loops 2D everywhere, the
// one-shots from random directions around the player).

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class Ambience
    {
        public const string ObjectName = "GW2 Ambience";

        static readonly Dictionary<long, long> Scripts = new Dictionary<long, long>
        {
            [2499169] = 888745,   // Mad King's Labyrinth (found by name; the map object 866 names 499710)
            // 2026-11-09, from each map content object's ambient script (cgraph: map object field 56):
            [506739] = 499712,    // Mad King's Clock Tower (865): htower, tower gears and chimes
            [506539] = 499710,    // Mad King's Raceway (1304)
            [506592] = 499708,    // Ascent to Madness (863)
            // 2026-11-10: the homesteads' map objects (Comosus Isle 1596, Hearth's Glow 1558) name 2666519 as both their
            // surface (field 56) and underwater (field 64) script: two underwater drones (drnundwtrhi / drnundwtrlo)
            [3718508] = 2666519,  // Comosus Isle
            [3399578] = 2666519,  // Hearth's Glow
        };

        // Scripts that are underwater ambience (played only below the water plane)
        static readonly HashSet<long> UnderwaterScripts = new HashSet<long> { 2666519 };

        [MenuItem("Castlemist/Map Ambience (GW2 ambient script)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Setup()); }

        public static string Setup() { return Setup(ImmersiveLighting.EnvRoot()); }

        /// For @p env (a GW2_<id>_Environment root); a scene with several maps (zones) runs it once per root.
        public static string Setup(GameObject env)
        {
            if (env == null) return "ambience: no GW2_<id>_Environment root in the open scene";
            if (!long.TryParse(env.name.Replace("GW2_", "").Replace("_Environment", ""), out long mapId)) return "ambience: cannot read the map id";
            if (!Scripts.TryGetValue(mapId, out long script)) return "ambience: map " + mapId + " has no ambient script named";
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "ambience: UdonSharp is not in this project";
            if (made.Count > 0) return "ambience: UdonSharp program assets made: run again once UdonSharp has compiled";
            Type type = SceneSetup.FindType("Castlemist.GW2Ambience");
            if (type == null) return "ambience: Castlemist.GW2Ambience is not compiled yet";
            string root = Music.MapFolder(env, mapId);
            string folder = root + "/ambience/" + script;
            GW2Sounds.Sidecar sc = GW2Sounds.Load(folder + "/" + script + "_sounds.json");
            if (sc == null) return "ambience: no " + folder + "/" + script + "_sounds.json (gw2dat_cli sound-folder --script " + script + ")";

            Transform old = env.transform.Find(ObjectName);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            var go = new GameObject(ObjectName);
            go.transform.SetParent(env.transform, false);

            var warnings = new List<string>();
            int n = sc.Sounds.Count;
            var sources = new AudioSource[n];
            var clips = new List<AudioClip>(); var weight = new List<float>(); var baseVolume = new List<float>();
            var firstA = new int[n]; var countA = new int[n];
            var volMin = new float[n]; var volMax = new float[n]; var pitchMin = new float[n]; var pitchMax = new float[n];
            var loop = new bool[n]; var delayMin = new float[n]; var delayMax = new float[n];
            for (int i = 0; i < n; ++i)
            {
                GW2Sounds.Sound s = sc.Sounds[i];
                var sg = new GameObject("Sound " + i + " " + s.Name);
                sg.transform.SetParent(go.transform, false);
                var src = sg.AddComponent<AudioSource>();
                src.playOnAwake = false;
                src.dopplerLevel = 0f;
                if (s.Loop) { src.spatialBlend = 0f; src.priority = 64; }   // the bed, everywhere
                else
                {
                    src.spatialBlend = 1f; src.priority = 96;
                    src.rolloffMode = AudioRolloffMode.Linear; src.minDistance = 10f; src.maxDistance = 90f;   // distant, not silent
                    src.spread = 60f;
                }
                sources[i] = src;
                firstA[i] = clips.Count;
                for (int k = 0; k < s.Paths.Count; ++k)
                {
                    var clip = AssetDatabase.LoadAssetAtPath<AudioClip>(folder + "/" + s.Paths[k]);
                    if (clip == null) { warnings.Add(s.Paths[k] + " did not import"); continue; }
                    clips.Add(clip); weight.Add(Mathf.Max(s.Weights[k], 0f)); baseVolume.Add(Mathf.Clamp01(s.Volumes[k] * sc.Volume));
                }
                countA[i] = clips.Count - firstA[i];
                volMin[i] = s.VolMin; volMax[i] = s.VolMax; pitchMin[i] = s.PitchMin; pitchMax[i] = s.PitchMax;
                loop[i] = s.Loop; delayMin[i] = s.DelayMin; delayMax[i] = s.DelayMax;
            }
            Component amb = SceneSetup.AddUdonAware(go, type);
            SceneSetup.SetField(amb, "sources", sources);
            SceneSetup.SetField(amb, "clips", clips.ToArray());
            SceneSetup.SetField(amb, "first", firstA);
            SceneSetup.SetField(amb, "count", countA);
            SceneSetup.SetField(amb, "weight", weight.ToArray());
            SceneSetup.SetField(amb, "baseVolume", baseVolume.ToArray());
            SceneSetup.SetField(amb, "volMin", volMin);
            SceneSetup.SetField(amb, "volMax", volMax);
            SceneSetup.SetField(amb, "pitchMin", pitchMin);
            SceneSetup.SetField(amb, "pitchMax", pitchMax);
            SceneSetup.SetField(amb, "loop", loop);
            SceneSetup.SetField(amb, "delayMin", delayMin);
            SceneSetup.SetField(amb, "delayMax", delayMax);
            Type perfType = SceneSetup.FindType("Castlemist.GW2Performance");
            Component perf = perfType != null ? Object.FindObjectsOfType(perfType, true).Cast<Component>().FirstOrDefault() : null;
            if (perf != null) SceneSetup.SetField(amb, "settings", perf);
            // 2026-11-10 (the user: "it sounds like I'm constantly underwater"): the homesteads' script is underwater drones:
            // heard only below the water plane
            bool underwater = UnderwaterScripts.Contains(script);
            Transform water = Object.FindObjectsOfType<Transform>(true).FirstOrDefault(t => t.name == "GW2 Water Plane" && t.gameObject.scene == env.scene);
            SceneSetup.SetField(amb, "underwaterOnly", underwater);
            SceneSetup.SetField(amb, "waterHeight", water != null ? water.position.y : 0f);
            if (underwater) warnings.Insert(0, "underwater drones: heard only below the water plane (y " + (water != null ? water.position.y : 0f).ToString("0.##") + ")");
            SceneSetup.CopyProxyToUdon(amb);
            EditorSceneManager.MarkSceneDirty(env.scene);
            return "ambience: script " + script + ", " + n + " sound(s) (" + string.Join(", ", sc.Sounds.Select(s => s.Name + (s.Loop ? " loop" : ""))) + "), " +
                   clips.Count + " files" + (perf != null ? ", on the Sound Effects slider" : "") + (warnings.Count > 0 ? "; " + string.Join("; ", warnings.Take(5)) : "");
        }
    }
}
