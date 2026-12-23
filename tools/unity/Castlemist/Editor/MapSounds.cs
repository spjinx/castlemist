// castlemist world import: a map's prop sounds and weather sounds (2026-12-22).
//
// The export writes <export>/audio/map_sounds.json (src/exportgltf/map_sound_export.cpp): which placed props
// have a sound script, the sounds of each script that keep going by themselves (loops, and sounds with a repeat
// time), their files in audio/map_sounds/, volume, pitch and range in metres, and the weather sounds of the
// map's environments. Here:
//   * an AudioSource per played sound at each prop (a child "GW2 Prop Sound ..." of the prop, so it loads and
//     unloads with the prop's cell): 3D, the stored range.
//   * weather sounds as 2D sources under "<env root>/GW2 Weather Sounds", one child per weather. They start
//     switched off when the map has more than one, or when only a local environment names it.
//   * one Runtime/GW2MapSounds on the map: it starts the loops near the listener at a random place in the clip,
//     stops the far ones, plays the repeating sounds, and in VRChat follows the Sound Effects slider. Without it
//     (UdonSharp has not compiled yet) the loops play on start and the repeating sounds stay silent.
//   * in VRChat, a VRCSpatialAudioSource per source: without one the SDK adds its own, with its own range and gain.
// Nothing plays twice: a script that is the map's ambience is skipped, and where a prop's bound sound plays the
// files a sound of its model's own player (GW2Sounds, "GW2 Sounds") uses, that sound of the model is dropped.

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
    public static class MapSounds
    {
        public const string FileName = "audio/map_sounds.json";
        public const string SourcePrefix = "GW2 Prop Sound";
        public const string GroupName = "GW2 Prop Sounds";
        public const string WeatherName = "GW2 Weather Sounds";
        /// Without a stored range (metres).
        public const float DefaultMinDistance = 3f, DefaultMaxDistance = 25f;
        /// With more loops than this and no GW2MapSounds to stop the far ones, the import warns.
        public const int ManyEmitters = 200;
        /// The reach of a weather sound: everywhere.
        const float Everywhere = 1e9f;

        public sealed class Result
        {
            public int Emitters, Sources, Repeating, Weather, WeatherOff, Clips, OwnDropped, SkippedAmbience, NoProp, NoRange;
            public bool Manager;
            public string Note;
            public override string ToString()
            {
                if (Note != null) return "map sounds: " + Note;
                return "map sounds: " + Emitters + " prop(s) with a sound, " + Sources + " looping source(s), " + Repeating +
                       " repeating, " + Weather + " weather sound(s)" + (WeatherOff > 0 ? " (" + WeatherOff + " switched off: several weathers, or only in a local environment; turn on under " + WeatherName + ")" : "") +
                       ", " + Clips + " clip(s)" + (Manager ? ", GW2MapSounds added" : "") +
                       (OwnDropped > 0 ? "; " + OwnDropped + " of the models' own sounds dropped (the same files play there already)" : "") +
                       (SkippedAmbience > 0 ? "; " + SkippedAmbience + " left to the map ambience" : "") +
                       (NoRange > 0 ? "; " + NoRange + " without a stored range (" + DefaultMinDistance + " to " + DefaultMaxDistance + " m)" : "");
            }
        }

        [MenuItem("Castlemist/Prop and Weather Sounds (in place)")]
        public static void Menu()
        {
            GameObject env = ImmersiveLighting.EnvRoot();
            GameObject map = env != null ? env.scene.GetRootGameObjects().FirstOrDefault(g => g.name == env.name.Replace("_Environment", "")) : null;
            if (map == null) { Debug.Log("CASTLEMIST map sounds: no GW2_<id> map root in the open scene"); return; }
            string root = Path.GetDirectoryName(map.scene.path).Replace('\\', '/');
            var warnings = new List<string>();
            Debug.Log("CASTLEMIST " + Setup(map, root, true, warnings) + (warnings.Count > 0 ? "; " + string.Join("; ", warnings.Take(6)) : ""));
        }

        /// Removes what an earlier Setup made under @p mapRoot and its environment root.
        public static void Clear(GameObject mapRoot)
        {
            var old = new List<GameObject>();
            foreach (Transform t in mapRoot.GetComponentsInChildren<Transform>(true))
                if (t.name.StartsWith(SourcePrefix, StringComparison.Ordinal) || t.name == GroupName) old.Add(t.gameObject);
            GameObject env = EnvOf(mapRoot);
            Transform w = env != null ? env.transform.Find(WeatherName) : null;
            if (w != null) old.Add(w.gameObject);
            w = mapRoot.transform.Find(WeatherName);
            if (w != null) old.Add(w.gameObject);
            foreach (GameObject g in old) if (g != null) Object.DestroyImmediate(g);
        }

        static GameObject EnvOf(GameObject mapRoot)
        {
            return mapRoot.scene.GetRootGameObjects().FirstOrDefault(g => g.name == mapRoot.name + "_Environment");
        }

        /// Builds the sounds of @p root's audio/map_sounds.json under @p mapRoot (a GW2_<id> root whose children
        /// are in map units, Unity axes). @p on false only removes them. An export without the file is not an error.
        public static Result Setup(GameObject mapRoot, string root, bool on, List<string> warnings)
        {
            var res = new Result();
            Clear(mapRoot);
            if (!on) { res.Note = "switched off"; return res; }
            string path = root + "/" + FileName;
            if (!File.Exists(path)) { res.Note = "this export has none (made before prop sounds, or with them off)"; return res; }
            Dictionary<string, object> doc;
            try { doc = MiniJson.Parse(File.ReadAllText(path)) as Dictionary<string, object>; }
            catch (Exception e) { res.Note = FileName + " did not read: " + e.Message; return res; }
            if (doc == null) { res.Note = FileName + " did not read"; return res; }
            var scripts = Obj(doc, "scripts") ?? new Dictionary<string, object>();
            HashSet<long> ambience = AmbienceScripts(root);

            // every placed prop by its name "<model fileId>_<prop index>"
            var props = new Dictionary<string, Transform>(StringComparer.Ordinal);
            foreach (Transform cell in mapRoot.transform)
            {
                Transform ps = cell.name.StartsWith("Cell_", StringComparison.Ordinal) ? cell.Find("Props") : null;
                if (ps == null) continue;
                foreach (Transform p in ps) props[p.name] = p;
            }
            var clips = new Dictionary<string, AudioClip>(StringComparer.Ordinal);
            Func<string, AudioClip> clipAt = rel =>
            {
                if (rel == null) return null;
                if (clips.TryGetValue(rel, out AudioClip c)) return c;
                CompressInMemory(root + "/" + rel);
                c = AssetDatabase.LoadAssetAtPath<AudioClip>(root + "/" + rel);
                if (c == null) warnings.Add("map sounds: " + rel + " did not import");
                clips[rel] = c;
                return c;
            };

            Transform group = null;
            Func<Transform> groupRoot = () =>
            {
                if (group != null) return group;
                var g = new GameObject(GroupName);
                g.transform.SetParent(mapRoot.transform, false);
                group = g.transform;
                return group;
            };
            // The manager: a U# behaviour in a VRChat project (its program must be compiled first), else a plain one.
            Type manager = SceneSetup.FindType("Castlemist.GW2MapSounds");
            Type usb = SceneSetup.FindType("UdonSharp.UdonSharpBehaviour");
            bool udon = manager != null && usb != null && usb.IsAssignableFrom(manager);
            if (udon)
            {
                var made = new List<string>();
                if (!Demolishables.EnsurePrograms(made) || made.Count > 0 || !Demolishables.ProgramCompiled("GW2MapSounds")) manager = null;
            }
            var loops = new List<AudioSource>(); var loopReach = new List<float>();
            var repeaters = new List<AudioSource>(); var repReach = new List<float>();
            var repClips = new List<AudioClip>(); var repFirst = new List<int>(); var repCount = new List<int>();
            var repMin = new List<float>(); var repMax = new List<float>();
            // Hands source @p src of sound @p s to the manager's lists.
            Action<AudioSource, Dictionary<string, object>, bool> list = (src, s, spatial) =>
            {
                float reach = spatial ? src.maxDistance + 5f : Everywhere;
                if (Str(s, "mode") != "repeat")
                {
                    src.playOnAwake = manager == null;   // the manager starts it
                    loops.Add(src); loopReach.Add(reach);
                    return;
                }
                // a repeating sound: started by the manager every repeatTime seconds
                src.loop = false; src.playOnAwake = false;
                repeaters.Add(src); repReach.Add(reach);
                repFirst.Add(repClips.Count);
                foreach (object fo in Arr(s, "files"))
                {
                    AudioClip c = clipAt(Str(fo as Dictionary<string, object>, "path"));
                    if (c != null) repClips.Add(c);
                }
                repCount.Add(repClips.Count - repFirst[repFirst.Count - 1]);
                double[] rt = Doubles(s, "repeatTime");
                repMin.Add(rt.Length > 0 ? (float)rt[0] : 5f);
                repMax.Add(rt.Length > 1 ? (float)rt[1] : 10f);
            };
            // per prop: the files of each sound placed there
            var boundLoops = new Dictionary<Transform, List<HashSet<string>>>();
            var boundRepeats = new Dictionary<Transform, List<HashSet<string>>>();

            foreach (object eo in Arr(doc, "emitters"))
            {
                var e = eo as Dictionary<string, object>;
                if (e == null) continue;
                long script = (long)Num(e, "script", 0), prop = (long)Num(e, "prop", -1), model = (long)Num(e, "model", 0);
                if (ambience.Contains(script)) { ++res.SkippedAmbience; continue; }
                var sc = Obj(scripts, script.ToString());
                if (sc == null) continue;
                props.TryGetValue(model + "_" + prop, out Transform at);
                double[] map = Doubles(e, "map");
                if (at == null && map.Length < 3) continue;
                bool any = false;
                foreach (object po in Arr(e, "play"))
                {
                    if (!(po is double pd)) continue;
                    var s = SoundAt(sc, (int)pd);
                    if (s == null) continue;
                    var go = new GameObject(SourcePrefix + " " + script + " " + Str(s, "name"));
                    if (at != null) go.transform.SetParent(at, false);
                    else
                    {
                        go.transform.SetParent(groupRoot(), false);
                        go.transform.localPosition = new Vector3((float)map[0], (float)-map[2], (float)map[1]);   // map (x, y, z) -> Unity (x, -z, y)
                        go.name += " (prop " + prop + ")";
                    }
                    GameObjectUtility.SetStaticEditorFlags(go, 0);
                    bool repeat = Str(s, "mode") == "repeat";
                    AudioSource src = Source(go, s, (float)Num(sc, "volume", 1), true, (int)prop, clipAt, res);
                    if (src == null) { Object.DestroyImmediate(go); continue; }
                    any = true;
                    list(src, s, true);
                    if (repeat) ++res.Repeating; else ++res.Sources;
                    if (at == null) continue;
                    Dictionary<Transform, List<HashSet<string>>> bound = repeat ? boundRepeats : boundLoops;
                    if (!bound.TryGetValue(at, out List<HashSet<string>> sets)) bound[at] = sets = new List<HashSet<string>>();
                    sets.Add(new HashSet<string>(Arr(s, "files").OfType<Dictionary<string, object>>().Select(f => ((long)Num(f, "fileId", 0)).ToString())));
                }
                if (any) { ++res.Emitters; if (at == null) ++res.NoProp; }
            }

            foreach (Transform at in boundLoops.Keys.Union(boundRepeats.Keys))
                res.OwnDropped += DropOwn(at, boundLoops.TryGetValue(at, out var bl) ? bl : null, boundRepeats.TryGetValue(at, out var br) ? br : null);

            // Weather: 2D sounds with the environment. On from the start only when the map has one weather and it
            // belongs to the global environment: a local environment's rain falls in its own area, and where that
            // area lies is not in the export, so it starts switched off (else it rains on the whole map).
            var weather = Arr(doc, "weather").OfType<Dictionary<string, object>>()
                .Where(w => !ambience.Contains((long)Num(w, "script", 0))).ToList();
            res.SkippedAmbience += Arr(doc, "weather").Count - weather.Count;
            var distinct = weather.GroupBy(w => (long)Num(w, "script", 0))
                .Select(g => g.FirstOrDefault(w => Str(w, "block") == "global") ?? g.First()).ToList();
            if (distinct.Count > 0)
            {
                GameObject env = EnvOf(mapRoot);
                var wg = new GameObject(WeatherName);
                wg.transform.SetParent(env != null ? env.transform : mapRoot.transform, false);
                bool several = distinct.Count > 1;
                foreach (var w in distinct)
                {
                    long script = (long)Num(w, "script", 0);
                    var sc = Obj(scripts, script.ToString());
                    if (sc == null) continue;
                    var wo = new GameObject("Weather " + Str(w, "token") + " (" + Str(w, "block") + " " + (long)Num(w, "index", 0) + ")");
                    wo.transform.SetParent(wg.transform, false);
                    int made = 0;
                    foreach (object po in Arr(w, "play"))
                    {
                        if (!(po is double pd)) continue;
                        var s = SoundAt(sc, (int)pd);
                        if (s == null) continue;
                        var go = new GameObject("Sound " + (int)pd + " " + Str(s, "name"));
                        go.transform.SetParent(wo.transform, false);
                        AudioSource src = Source(go, s, (float)Num(sc, "volume", 1), false, made, clipAt, res);
                        if (src == null) { Object.DestroyImmediate(go); continue; }
                        list(src, s, false);
                        ++made;
                    }
                    if (made == 0)
                    {
                        Object.DestroyImmediate(wo);
                        warnings.Add("map sounds: weather " + Str(w, "token") + " has no sound that plays by itself");
                        continue;
                    }
                    ++res.Weather;
                    if (several || Str(w, "block") != "global") { wo.SetActive(false); ++res.WeatherOff; }
                }
                if (wg.transform.childCount == 0) Object.DestroyImmediate(wg);
            }
            res.Clips = clips.Values.Count(c => c != null);

            if (repeaters.Count + loops.Count > 0 && manager != null)
            {
                Component comp = SceneSetup.AddUdonAware(groupRoot().gameObject, manager);
                SceneSetup.SetField(comp, "loops", loops.ToArray());
                SceneSetup.SetField(comp, "loopReach", loopReach.ToArray());
                SceneSetup.SetField(comp, "repeaters", repeaters.ToArray());
                SceneSetup.SetField(comp, "repeatReach", repReach.ToArray());
                SceneSetup.SetField(comp, "clips", repClips.ToArray());
                SceneSetup.SetField(comp, "first", repFirst.ToArray());
                SceneSetup.SetField(comp, "count", repCount.ToArray());
                SceneSetup.SetField(comp, "repeatMin", repMin.ToArray());
                SceneSetup.SetField(comp, "repeatMax", repMax.ToArray());
                // the menu's Sound Effects slider (GW2MenuLook links it again when it rebuilds the menu)
                Type perfType = SceneSetup.FindType("Castlemist.GW2Performance");
                Component perf = perfType != null ? Object.FindObjectsOfType(perfType, true).Cast<Component>().FirstOrDefault() : null;
                if (perf != null) SceneSetup.SetField(comp, "settings", perf);
                if (udon) SceneSetup.CopyProxyToUdon(comp);
                res.Manager = true;
            }
            else if (repeaters.Count + loops.Count > 0)
            {
                warnings.Add("map sounds: UdonSharp has not compiled Castlemist's scripts yet. When it has, run Castlemist > Prop and Weather Sounds again" +
                             (repeaters.Count > 0 ? "; until then " + repeaters.Count + " repeating sound(s) stay silent" : "") +
                             (loops.Count > ManyEmitters ? "; until then all " + loops.Count + " loops play at once" : ""));
            }
            if (res.NoProp > 0) warnings.Add("map sounds: " + res.NoProp + " sound(s) placed by position: their prop is not in the scene");
            EditorSceneManager.MarkSceneDirty(mapRoot.scene);
            return res;
        }

        /// Drops the sounds of the model's own player on prop @p at that play nothing but the files of one sound
        /// placed there: its loops against @p loops, its other sounds against @p repeats. Returns how many.
        static int DropOwn(Transform at, List<HashSet<string>> loops, List<HashSet<string>> repeats)
        {
            Type type = SceneSetup.FindType("Castlemist.GW2SoundPlayer");
            Component own = type != null ? at.GetComponent(type) : null;
            if (own == null) return 0;
            var clips = type.GetField("clips")?.GetValue(own) as AudioClip[];
            var first = type.GetField("first")?.GetValue(own) as int[];
            var count = type.GetField("count")?.GetValue(own) as int[];
            var loop = type.GetField("loop")?.GetValue(own) as bool[];
            if (clips == null || first == null || count == null || loop == null) return 0;
            count = (int[])count.Clone();
            int dropped = 0;
            for (int i = 0; i < count.Length; ++i)
            {
                List<HashSet<string>> sets = loop[i] ? loops : repeats;
                if (count[i] <= 0 || sets == null) continue;
                List<string> mine = clips.Skip(first[i]).Take(count[i]).Select(c => c != null ? c.name : "").ToList();   // a clip is named <fileId>
                if (!sets.Any(s => mine.All(s.Contains))) continue;
                count[i] = 0;   // GW2SoundPlayer.Play leaves a sound without files alone
                ++dropped;
            }
            if (dropped == 0) return 0;
            SceneSetup.SetField(own, "count", count);
            SceneSetup.CopyProxyToUdon(own);
            return dropped;
        }

        /// Many small clips that may all play at once: kept compressed in memory, not unpacked.
        static void CompressInMemory(string path)
        {
            if (!(AssetImporter.GetAtPath(path) is AudioImporter ai)) return;
            AudioImporterSampleSettings s = ai.defaultSampleSettings;
            if (s.loadType == AudioClipLoadType.CompressedInMemory) return;
            s.loadType = AudioClipLoadType.CompressedInMemory;
            ai.defaultSampleSettings = s;
            ai.SaveAndReimport();
        }

        /// VRChat's own component beside @p src, as Dialogues' voices have it. Without one the SDK adds its default,
        /// with its own range and gain.
        static void Spatial(AudioSource src, bool spatial)
        {
            Type type = SceneSetup.FindType("VRC.SDK3.Components.VRCSpatialAudioSource");
            if (type == null) return;
            Component sp = src.GetComponent(type) ?? src.gameObject.AddComponent(type);
            SceneSetup.SetField(sp, "EnableSpatialization", spatial);
            SceneSetup.SetField(sp, "UseAudioSourceVolumeCurve", true);
            SceneSetup.SetField(sp, "Near", 0f);
            SceneSetup.SetField(sp, "Far", src.maxDistance);
            SceneSetup.SetField(sp, "Gain", 0f);
        }

        /// An AudioSource on @p go for sound @p s: its first clip (one of several by @p seed: the game picks one
        /// at random each time), the middle of its volume and pitch ranges, its range. Null when no clip imports.
        static AudioSource Source(GameObject go, Dictionary<string, object> s, float scriptVolume, bool spatial, int seed,
                                  Func<string, AudioClip> clipAt, Result res)
        {
            var files = Arr(s, "files").OfType<Dictionary<string, object>>().Where(f => Str(f, "path") != null).ToList();
            if (files.Count == 0) return null;
            var f0 = files[Math.Abs(seed) % files.Count];
            AudioClip clip = clipAt(Str(f0, "path"));
            if (clip == null) return null;
            var src = go.AddComponent<AudioSource>();
            src.clip = clip;
            src.loop = true;
            src.playOnAwake = true;
            src.dopplerLevel = 0f;
            src.priority = 200;   // below music, ambience and one-shots
            double[] v = Doubles(s, "volume"), p = Doubles(s, "pitch");
            float vol = v.Length >= 2 ? (float)((v[0] + v[1]) * 0.5) : 1f;
            src.volume = Mathf.Clamp01(vol * (float)Num(f0, "volume", 1) * (scriptVolume > 0f ? scriptVolume : 1f));
            src.pitch = p.Length >= 2 ? Mathf.Clamp((float)((p[0] + p[1]) * 0.5), 0.1f, 3f) : 1f;
            if (!spatial) { src.spatialBlend = 0f; Spatial(src, false); return src; }
            src.spatialBlend = 1f;
            var range = Obj(s, "range");
            float min = range != null ? (float)Num(range, "min", 0) : DefaultMinDistance;
            float max = range != null ? (float)Num(range, "max", DefaultMaxDistance) : DefaultMaxDistance;
            if (range == null) ++res.NoRange;
            max = Mathf.Max(max, 1f);
            var keys = new List<Keyframe>();
            foreach (object po in Arr(s, "rolloff"))
                if (po is List<object> xy && xy.Count >= 2 && xy[0] is double x && xy[1] is double y)
                    keys.Add(new Keyframe(Mathf.Clamp01((min + (float)x * (max - min)) / max), Mathf.Clamp01((float)y)));
            if (keys.Count >= 2)
            {
                keys = keys.OrderBy(k => k.time).ToList();
                if (keys[0].time > 0f) keys.Insert(0, new Keyframe(0f, keys[0].value));
                if (keys[keys.Count - 1].time < 1f || keys[keys.Count - 1].value > 0f) keys.Add(new Keyframe(1f, 0f));   // silent at the range
                src.rolloffMode = AudioRolloffMode.Custom;
                src.maxDistance = max;
                src.SetCustomCurve(AudioSourceCurveType.CustomRolloff, new AnimationCurve(keys.ToArray()));
            }
            else
            {
                src.rolloffMode = AudioRolloffMode.Linear;   // logarithmic never goes silent
                src.minDistance = Mathf.Clamp(min, 0.1f, max - 0.1f);
                src.maxDistance = max;
            }
            Spatial(src, true);
            return src;
        }

        static Dictionary<string, object> SoundAt(Dictionary<string, object> script, int index)
        {
            foreach (object o in Arr(script, "sounds"))
                if (o is Dictionary<string, object> s && (int)Num(s, "index", -1) == index) return s;
            return null;
        }

        /// The map's ambience scripts (manifest audio.ambient): they belong to Ambience.cs, not to this step.
        static HashSet<long> AmbienceScripts(string root)
        {
            var set = new HashSet<long>();
            try
            {
                var doc = MiniJson.Parse(File.ReadAllText(root + "/manifest.json")) as Dictionary<string, object>;
                var ambient = Obj(Obj(doc, "audio"), "ambient");
                if (ambient == null) return set;
                foreach (object o in ambient.Values)
                    if (o is Dictionary<string, object> slot && slot.TryGetValue("script", out object v) && v is double d) set.Add((long)d);
            }
            catch (Exception) { }
            return set;
        }

        static string Str(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) ? v as string : null; }
        static double Num(Dictionary<string, object> d, string k, double def) { return d != null && d.TryGetValue(k, out object v) && v is double x ? x : def; }
        static Dictionary<string, object> Obj(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) ? v as Dictionary<string, object> : null; }
        static List<object> Arr(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) && v is List<object> l ? l : new List<object>(); }
        static double[] Doubles(Dictionary<string, object> d, string k) { return Arr(d, k).Select(o => o is double x ? x : 0).ToArray(); }
    }
}
