// castlemist world import: a map's GW2 ambient script as map-wide ambience (2026-11-03). GW2 plays a map's
// ambience through its ambience system (the client's per-frame driver takes the current ambient script from
// another system and cross-fades two players), not from the map file: the Mad King's Labyrinth's audi chunk is
// empty and no prop carries it.
// 2026-12-22: the scripts come from the export's manifest for every map (audio.ambient: the map object's slot
// 56, the surface bed, and slot 64, the underwater bed), and their sounds from <export>/audio/<script>. The
// table below is only for a map whose manifest names none (an older export) or whose script is not in the
// export.
//   Mad King's Labyrinth (2499169): its map object 866 names 499710, the same bed as the Raceway (wind drones,
//   wolves, crows, thunder). 888745 (handler "hmadkingmaze": a hollow wind loop, Mad King and ghost one-shots)
//   was found by name on 2026-11-03; no map data names it, so the manifest's script is used when it is there.
// This builds "<env root>/GW2 Ambience" with one AudioSource per sound and Runtime/GW2Ambience (loops 2D
// everywhere, the one-shots from random directions around the player), and "GW2 Ambience Underwater" for an
// underwater bed that is another script.
// Day and night: a surface script holds its day and its night sounds together (drnranlpdaya, drnranlpngta ...).
// Day sounds play by day, night sounds by night (GW2DayNight's weight; day when the scene has none). The names
// also come in letter sets a, b, c; one set is kept. What the letters stand for is not proven.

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
        public const string UnderwaterObjectName = "GW2 Ambience Underwater";

        /// The hand table: used when the export's manifest names no ambience script for the map, or the
        /// manifest's script is not in the export folder.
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

        /// Scripts that are underwater drones (played only below the water plane), whatever slot names them.
        static readonly HashSet<long> UnderwaterScripts = new HashSet<long> { 2666519, 729665, 771358 };

        /// The surface and underwater ambience scripts the export's manifest names (audio.ambient.daySurface /
        /// dayUnderwater). 0 = none: no manifest, an export from before the audio block, or a map without one.
        static void ManifestScripts(string root, out long surface, out long underwater)
        {
            surface = 0; underwater = 0;
            string path = root + "/manifest.json";
            if (!File.Exists(path)) return;
            try
            {
                var doc = MiniJson.Parse(File.ReadAllText(path)) as Dictionary<string, object>;
                var audio = doc != null && doc.TryGetValue("audio", out object ao) ? ao as Dictionary<string, object> : null;
                var ambient = audio != null && audio.TryGetValue("ambient", out object bo) ? bo as Dictionary<string, object> : null;
                if (ambient == null) return;
                surface = SlotScript(ambient, "daySurface");
                underwater = SlotScript(ambient, "dayUnderwater");
            }
            catch (Exception) { surface = 0; underwater = 0; }   // an unreadable manifest: the hand table decides
        }

        static long SlotScript(Dictionary<string, object> ambient, string key)
        {
            if (!ambient.TryGetValue(key, out object so)) return 0;
            var slot = so as Dictionary<string, object>;
            if (slot == null || !slot.TryGetValue("script", out object v) || !(v is double)) return 0;
            return (long)(double)v;
        }

        /// When a kept sound plays: Always, by Day, by Night, or while day and night change over (Dusk and Dawn:
        /// the day weight does not say which of the two it is, so both play at both).
        public const int Always = 0, Day = 1, Night = 2, Dusk = 3, Dawn = 4;

        /// One sound of a script that the ambience plays.
        public struct Kept { public int Index; public int When; }

        /// A sound name split into its stem, its time of day and its set letter: "drnranlpdaya" is
        /// ("drnranlp", Day, 'a'), "drnwhilpb" is ("drnwhilp", Always, 'b') when a sibling "drnwhilp<other letter>"
        /// exists, "osghost" is ("osghost", Always, none).
        static void Split(string name, HashSet<string> all, out string stem, out int when, out char letter)
        {
            stem = name ?? ""; when = Always; letter = '\0';
            string n = stem;
            char last = n.Length > 0 ? n[n.Length - 1] : '\0';
            bool abc = last == 'a' || last == 'b' || last == 'c';
            string body = abc ? n.Substring(0, n.Length - 1) : n;
            if (body.EndsWith("day", StringComparison.Ordinal)) when = Day;
            else if (body.EndsWith("ngt", StringComparison.Ordinal)) when = Night;
            else if (body.EndsWith("dsk", StringComparison.Ordinal)) when = Dusk;
            else if (body.EndsWith("dwn", StringComparison.Ordinal)) when = Dawn;
            if (when != Always) stem = body.Substring(0, body.Length - 3);
            if (when != Always) { if (abc) letter = last; return; }
            // no time of day: a set letter only when another letter of the same stem is in the script
            if (abc && "abc".Any(c => c != last && all.Contains(body + c))) { stem = body; letter = last; }
            else stem = n;
        }

        /// Which sounds of an ambience script play, and when. Names ending in day / ngt play by day / by night,
        /// dsk / dwn at dusk / dawn;
        /// of the letter sets a, b, c one is kept (a, else the first there is); a loop that plays the same files
        /// at the same time of day as one already kept is dropped (729665 starts each drone three times).
        public static List<Kept> PickSounds(IList<string> names, IList<bool> loops, IList<string> files)
        {
            var all = new HashSet<string>(names.Where(n => n != null), StringComparer.Ordinal);
            int count = names.Count;
            var when = new int[count]; var letter = new char[count];
            for (int i = 0; i < count; ++i) Split(names[i], all, out string _, out when[i], out letter[i]);
            char keep = '\0';
            foreach (char c in "abc") if (letter.Contains(c)) { keep = c; break; }
            var kept = new List<Kept>();
            var seenLoops = new HashSet<string>(StringComparer.Ordinal);
            for (int i = 0; i < count; ++i)
            {
                if (letter[i] != '\0' && letter[i] != keep) continue;
                if (loops[i] && !seenLoops.Add(when[i] + "|" + files[i])) continue;
                kept.Add(new Kept { Index = i, When = when[i] });
            }
            return kept;
        }

        [MenuItem("Castlemist/Map Ambience (GW2 ambient script)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Setup()); }

        public static string Setup() { return Setup(ImmersiveLighting.EnvRoot()); }

        static string Sidecar(string root, long script)
        {
            // The world export writes the map's scripts to audio/<script>; ambience/<script> is the older place.
            foreach (string folder in new[] { root + "/audio/" + script, root + "/ambience/" + script })
                if (File.Exists(folder + "/" + script + "_sounds.json")) return folder;
            return null;
        }

        /// For @p env (a GW2_<id>_Environment root); a scene with several maps (zones) runs it once per root.
        public static string Setup(GameObject env)
        {
            if (env == null) return "ambience: no GW2_<id>_Environment root in the open scene";
            if (!long.TryParse(env.name.Replace("GW2_", "").Replace("_Environment", ""), out long mapId)) return "ambience: cannot read the map id";
            string root = Music.MapFolder(env, mapId);
            ManifestScripts(root, out long fromSurface, out long fromUnderwater);
            bool hand = Scripts.TryGetValue(mapId, out long handScript);
            // The manifest's script first; the hand entry when the manifest names none or its script is not in the folder.
            long script = fromSurface != 0 ? fromSurface : fromUnderwater;
            bool fromSlot64Alone = fromSurface == 0 && fromUnderwater != 0;
            if (script == 0 || Sidecar(root, script) == null)
            {
                if (hand && Sidecar(root, handScript) != null) { script = handScript; fromSlot64Alone = false; }
                else if (script == 0 && hand) script = handScript;
                else if (script == 0) return "ambience: map " + mapId + " has no ambient script (the export's manifest names none)";
            }
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "ambience: UdonSharp is not in this project";
            if (made.Count > 0) return "ambience: UdonSharp program assets made: run again once UdonSharp has compiled";
            if (!Demolishables.ProgramCompiled("GW2Ambience")) return "ambience: UdonSharp has not compiled Castlemist's scripts yet: run again when it has";
            Type type = SceneSetup.FindType("Castlemist.GW2Ambience");
            if (type == null) return "ambience: Castlemist.GW2Ambience is not compiled yet";
            string folder = Sidecar(root, script);
            if (folder == null) return "ambience: no " + root + "/audio/" + script + "/" + script + "_sounds.json (export the map again with sounds on)";

            foreach (string name in new[] { ObjectName, UnderwaterObjectName })
            {
                Transform old = env.transform.Find(name);
                if (old != null) Object.DestroyImmediate(old.gameObject);
            }
            string report = Build(env, type, folder, script, ObjectName, fromSlot64Alone);
            // The underwater bed, when the map names another script for it: its own object, heard below the water only.
            if (fromSurface != 0 && fromUnderwater != 0 && fromUnderwater != script)
            {
                string under = Sidecar(root, fromUnderwater);
                if (under != null) report += "; underwater: " + Build(env, type, under, fromUnderwater, UnderwaterObjectName, true);
            }
            EditorSceneManager.MarkSceneDirty(env.scene);
            return "ambience: " + report;
        }

        /// One ambience object for @p script under @p env. @p underwaterOnly: the script came from the map's
        /// underwater slot; a script of underwater drones is underwater-only whatever slot names it.
        static string Build(GameObject env, Type type, string folder, long script, string objectName, bool underwaterOnly)
        {
            GW2Sounds.Sidecar sc = GW2Sounds.Load(folder + "/" + script + "_sounds.json");
            if (sc == null) return "script " + script + " did not read";
            var go = new GameObject(objectName);
            go.transform.SetParent(env.transform, false);

            var warnings = new List<string>();
            List<Kept> kept = PickSounds(sc.Sounds.Select(s => s.Name).ToList(), sc.Sounds.Select(s => s.Loop).ToList(),
                                         sc.Sounds.Select(s => string.Join(",", s.Paths)).ToList());
            int n = kept.Count;
            var sources = new AudioSource[n];
            var clips = new List<AudioClip>(); var weight = new List<float>(); var baseVolume = new List<float>();
            var firstA = new int[n]; var countA = new int[n]; var when = new int[n];
            var volMin = new float[n]; var volMax = new float[n]; var pitchMin = new float[n]; var pitchMax = new float[n];
            var loop = new bool[n]; var delayMin = new float[n]; var delayMax = new float[n];
            for (int i = 0; i < n; ++i)
            {
                GW2Sounds.Sound s = sc.Sounds[kept[i].Index];
                var sg = new GameObject("Sound " + kept[i].Index + " " + s.Name);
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
                when[i] = kept[i].When;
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
            SceneSetup.SetField(amb, "when", when);
            Type perfType = SceneSetup.FindType("Castlemist.GW2Performance");
            Component perf = perfType != null ? Object.FindObjectsOfType(perfType, true).Cast<Component>().FirstOrDefault() : null;
            if (perf != null) SceneSetup.SetField(amb, "settings", perf);
            // Day and night: the scene's GW2DayNight, when it has one (its weight is read every half second).
            Type dnType = SceneSetup.FindType("Castlemist.GW2DayNight");
            Component dayNight = dnType != null ? Object.FindObjectsOfType(dnType, true).Cast<Component>().FirstOrDefault(c => c.gameObject.scene == env.scene) : null;
            if (dayNight != null) SceneSetup.SetField(amb, "dayNight", dayNight);
            // 2026-11-10 (the user: "it sounds like I'm constantly underwater"): the homesteads' script is underwater drones:
            // heard only below the water plane.
            // 2026-12-22: underwater-only = the script came from the underwater slot alone, or it is a known drone
            // script, or every sound it holds is an underwater drone (drnundwtr...). A bed that both slots name
            // (234377, wind and rain, on two maps) plays on land.
            bool drones = sc.Sounds.Count > 0 && sc.Sounds.All(s => s.Name != null && s.Name.StartsWith("drnundwtr", StringComparison.Ordinal));
            bool underwater = underwaterOnly || UnderwaterScripts.Contains(script) || drones;
            Transform water = Object.FindObjectsOfType<Transform>(true).FirstOrDefault(t => t.name == "GW2 Water Plane" && t.gameObject.scene == env.scene);
            SceneSetup.SetField(amb, "underwaterOnly", underwater);
            SceneSetup.SetField(amb, "waterHeight", water != null ? water.position.y : 0f);
            if (underwater) warnings.Insert(0, "heard only below the water plane (y " + (water != null ? water.position.y : 0f).ToString("0.##") + ")");
            int nights = when.Count(w => w == Night), days = when.Count(w => w == Day), between = when.Count(w => w == Dusk || w == Dawn);
            if (between > 0) warnings.Insert(0, between + " dusk and dawn sounds" + (dayNight != null ? ", heard while day and night change over" : " (no day/night in the scene: they stay silent)"));
            if (nights + days > 0) warnings.Insert(0, days + " day and " + nights + " night sounds" + (dayNight != null ? ", following the scene's day and night" : " (no day/night in the scene: day plays)"));
            if (n < sc.Sounds.Count) warnings.Add((sc.Sounds.Count - n) + " of " + sc.Sounds.Count + " sounds not used (other letter sets, repeated loops)");
            SceneSetup.CopyProxyToUdon(amb);
            return "script " + script + ", " + n + " sound(s) (" + string.Join(", ", kept.Select(k => sc.Sounds[k.Index].Name + (sc.Sounds[k.Index].Loop ? " loop" : ""))) + "), " +
                   clips.Count + " files" + (perf != null ? ", on the Sound Effects slider" : "") + (warnings.Count > 0 ? "; " + string.Join("; ", warnings.Take(6)) : "");
        }
    }
}
