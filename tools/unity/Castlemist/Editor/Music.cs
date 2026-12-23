// castlemist world import: a map's GW2 music playlist as world music (2026-10-26). GW2 picks a map's
// music by its music script's conditions (AMSP 105242, bytecode: not decoded); the playlists themselves
// are named in the global audio settings (AMSP 14897, MusicPlaylistData), so each map's table here names
// its playlist with that playlist's files and timing as stored. The files are the decoded audio
// (gw2dat_cli audio-extract) at <export>/music/<playlist>/<fileId>.mp3; Runtime/GW2MusicPlayer plays them.
//   Mad King's Labyrinth (2499169): "madkingmaze" (ambient; 6 files, initial silence 8-15 s, between
//   tracks 60-180 s, fade out 5 s, volume 0.7079, iterate mode 2).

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
    public static class Music
    {
        public const string ObjectName = "GW2 Music";

        sealed class Playlist
        {
            public string Name;
            public long[] Files;
            public float InitialMin, InitialMax, IntervalMin, IntervalMax, FadeOut, Volume;
        }

        static readonly Dictionary<long, Playlist> Maps = new Dictionary<long, Playlist>
        {
            [2499169] = new Playlist { Name = "madkingmaze", Files = new long[] { 77539, 274721, 274720, 274746, 274677, 77538 },
                                       InitialMin = 8f, InitialMax = 15f, IntervalMin = 60f, IntervalMax = 180f, FadeOut = 5f, Volume = 0.7079f },
            // 2026-11-09, from each map content object's ambient script (cgraph: map object -> AMSP -> its automusic
            // handler). Clock Tower (865 -> 499712) has no automusic: its dock plays the realm's madkingmaze (the
            // other map object on the file, 1522 -> 499710); the round plays bossmktower (GW2ClockTower).
            [506739] = new Playlist { Name = "madkingmaze", Files = new long[] { 77539, 274721, 274720, 274746, 274677, 77538 },
                                      InitialMin = 8f, InitialMax = 15f, IntervalMin = 60f, IntervalMax = 180f, FadeOut = 5f, Volume = 0.7079f },
            // Mad King's Raceway (1304 -> 499710): madkingmaze; races play btlracehallo (GW2RaceCourse).
            [506539] = new Playlist { Name = "madkingmaze", Files = new long[] { 77539, 274721, 274720, 274746, 274677, 77538 },
                                      InitialMin = 8f, InitialMax = 15f, IntervalMin = 60f, IntervalMax = 180f, FadeOut = 5f, Volume = 0.7079f },
            // Ascent to Madness (863 -> 499708): questctcmb.
            [506592] = new Playlist { Name = "questctcmb", Files = new long[] { 77538, 105483, 77539, 274721, 274720, 274746, 274677 },
                                      InitialMin = 0f, InitialMax = 0f, IntervalMin = 30f, IntervalMax = 60f, FadeOut = 5f, Volume = 0.7079f },
            // 2026-11-11, Comosus Isle (homestead; map objects 1596/1597 "Magic"/"Homestead" -> AMSP 2666519, which has no
            // automusic, only drnundwtrhi/lo). No script or map object names its playlist (amsp-token, cgraph type 45), so
            // this is by name: the audio settings (AMSP 184774 since the 11-10 patch) hold homesteadday/ngt (Hearth's Glow,
            // "HomesteadBoreal") and hmestdmagday/ngt (the "Magic" homestead; day is the entry after homesteadday), whose files are a subset of
            // the Visions of Eternity maps' magcoast*/magforest*. Day used; hmestdmagngt (3717518, 3717508, 3717537,
            // 3717538, 3717542) is exported beside it. fadeIn 0, file weights 10 each, iterate mode 3.
            // 2026-11-11, Hearth's Glow (homestead "HomesteadBoreal"): homesteadday, audio settings index 1280; same
            // timing as hmestdmagday, fade out 7.5 s. By name, like Comosus Isle (no script names it).
            [3399578] = new Playlist { Name = "homesteadday", Files = new long[] { 3384270, 3384274, 3384271, 3384272 },
                                       InitialMin = 8f, InitialMax = 15f, IntervalMin = 60f, IntervalMax = 180f, FadeOut = 7.5f, Volume = 0.4467f },
            [3718508] = new Playlist { Name = "hmestdmagday", Files = new long[] { 3717524, 3717531, 3717536, 3717537, 3717538 },
                                       InitialMin = 8f, InitialMax = 15f, IntervalMin = 60f, IntervalMax = 180f, FadeOut = 0.5f, Volume = 0.4467f },
        };

        [MenuItem("Castlemist/World Music (the map's GW2 playlist)")]
        public static void Menu() { Debug.Log("CASTLEMIST " + Setup()); }


        /// The map's export folder (Assets/Castlemist_Exports/map_<id>_<name>), else the scene's own folder: a zone of a
        /// several-map scene keeps its music and ambience with its own export.
        internal static string MapFolder(GameObject env, long mapId)
        {
            // (a project that keeps its exports elsewhere has no Castlemist_Exports folder: the scene's folder then)
            string d = Directory.Exists("Assets/Castlemist_Exports")
                ? Directory.GetDirectories("Assets/Castlemist_Exports", "map_" + mapId + "_*").FirstOrDefault() : null;
            return (d ?? Path.GetDirectoryName(env.scene.path)).Replace(Path.DirectorySeparatorChar, '/');
        }

        public static string Setup() { return Setup(ImmersiveLighting.EnvRoot()); }

        /// For @p env (a GW2_<id>_Environment root); a scene with several maps (zones) runs it once per root.
        public static string Setup(GameObject env)
        {
            if (env == null) return "music: no GW2_<id>_Environment root in the open scene";
            if (!long.TryParse(env.name.Replace("GW2_", "").Replace("_Environment", ""), out long mapId)) return "music: cannot read the map id";
            if (!Maps.TryGetValue(mapId, out Playlist pl)) return "music: map " + mapId + " has no playlist";
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "music: UdonSharp is not in this project";
            if (made.Count > 0) return "music: UdonSharp program assets made: run again once UdonSharp has compiled";
            Type playerType = SceneSetup.FindType("Castlemist.GW2MusicPlayer");
            if (playerType == null) return "music: GW2MusicPlayer is not compiled yet";

            string dir = MapFolder(env, mapId) + "/music/" + pl.Name;
            var clips = new List<AudioClip>();
            var missing = new List<long>();
            foreach (long f in pl.Files)
            {
                string path = new[] { ".mp3", ".ogg", ".wav" }.Select(x => dir + "/" + f + x).FirstOrDefault(File.Exists);
                if (path == null) { missing.Add(f); continue; }
                if (AssetImporter.GetAtPath(path) is AudioImporter ai)
                {
                    AudioImporterSampleSettings s = ai.defaultSampleSettings;
                    if (s.loadType != AudioClipLoadType.Streaming || s.compressionFormat != AudioCompressionFormat.Vorbis)
                    {
                        s.loadType = AudioClipLoadType.Streaming;   // long tracks: not held in memory
                        s.compressionFormat = AudioCompressionFormat.Vorbis;
                        s.quality = 0.6f;
                        ai.defaultSampleSettings = s;
                        ai.loadInBackground = true;
                        ai.SaveAndReimport();
                    }
                }
                AudioClip c = AssetDatabase.LoadAssetAtPath<AudioClip>(path);
                if (c != null) clips.Add(c);
            }
            if (clips.Count == 0) return "music: no files in " + dir + " (gw2dat_cli audio-extract --file-ids " + string.Join(",", pl.Files) + " --out-dir <that folder>)";

            Transform old = env.transform.Find(ObjectName);
            if (old != null) Object.DestroyImmediate(old.gameObject);
            var go = new GameObject(ObjectName);
            go.transform.SetParent(env.transform, false);
            var src = go.AddComponent<AudioSource>();
            src.playOnAwake = false; src.loop = false; src.spatialBlend = 0f; src.priority = 0;
            Component comp = SceneSetup.AddUdonAware(go, playerType);
            SceneSetup.SetField(comp, "source", src);
            SceneSetup.SetField(comp, "clips", clips.ToArray());
            SceneSetup.SetField(comp, "weights", clips.Select(_ => 1f).ToArray());
            SceneSetup.SetField(comp, "volume", pl.Volume);
            SceneSetup.SetField(comp, "initialMin", pl.InitialMin);
            SceneSetup.SetField(comp, "initialMax", pl.InitialMax);
            SceneSetup.SetField(comp, "intervalMin", pl.IntervalMin);
            SceneSetup.SetField(comp, "intervalMax", pl.IntervalMax);
            SceneSetup.SetField(comp, "fadeOut", pl.FadeOut);
            SceneSetup.CopyProxyToUdon(comp);
            EditorSceneManager.MarkSceneDirty(env.scene);
            return "music: \"" + pl.Name + "\", " + clips.Count + " track(s) (silence " + pl.InitialMin + "-" + pl.InitialMax + " s, then " + pl.IntervalMin + "-" + pl.IntervalMax +
                   " s between tracks)" + (missing.Count > 0 ? "; missing " + string.Join(", ", missing) : "");
        }
    }
}
