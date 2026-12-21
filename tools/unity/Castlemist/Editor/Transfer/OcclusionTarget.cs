// castlemist: occlusion culling for a transfer target (2026-11-21). The target project holds no Castlemist Editor script,
// so Occlusion.cs's rules travel as snippets: TransferTemplates/occlusion_template.cs.txt filled from the target profile
// (TransferTargets/<target>.json: scene, every map's rootName, ground tiles, targetObjects.hazeMaterial, and an optional
// "occlusion": {"extraRoots": [...]} for more roots whose renderers and colliders follow the same rules) into one file per
// bridge call under <packageDir>/occlusion. Run them in the target editor through the kitwright bridge, in file order:
//   01_scene           whole scene, removals only: haze / far stand-ins / anything over 4 km out of the bake, see-through
//                      renderers never occluders, BatchingStatic cleared, every Terrain occluder + occludee
//   02_flags_<k>       Occlusion.Resync's rules on the props root(s), FlagsChunk transforms per call (each says DONE or MORE;
//                      a file past the end says "nothing to do")
//   03_areas_<i>       walkable occlusion areas for terrain tile i (x = i % tiles, z = i / tiles): terrain + props colliders
//   04_spawn           a cube around each VRC spawn no area holds
//   05_settings        smallest occluder / hole / backface threshold (Occlusion's values)
//   06_check           PASS / FAIL, then the bake status
//   07_bake            GenerateInBackground (refuses while running, without areas, off-settings or with other scenes loaded)
//   08_status          running or idle, umbraDataSize
// Nothing in the target is saved by a snippet. Re-running the place snippet replaces the props root: flags, then bake, again.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class OcclusionTarget
    {
        public const int FlagsChunk = 20000;   // transforms per flags call (UNPROVEN timing: SetStaticEditorFlags on ~20k objects)

        [MenuItem("Castlemist/Transfer/Write Occlusion Snippets For Guildstone")]
        static void Menu()
        {
            if (!TransferTarget.Exists("guildstone")) { Debug.LogWarning("CASTLEMIST " + TransferTarget.MissingMessage("guildstone")); return; }
            Debug.Log("CASTLEMIST " + Write("guildstone", 3415804));
        }

        static string F(double f) { return f.ToString("0.###", CultureInfo.InvariantCulture); }

        /// Writes the snippets for @p target into <packageDir of @p mapId>/occlusion; returns a line naming the folder and the files.
        public static string Write(string target, long mapId)
        {
            TransferTarget t = TransferTarget.Load(target);
            string tplPath = TransferTarget.TemplatesFolder() + "/occlusion_template.cs.txt";
            if (!File.Exists(tplPath)) return "ERROR: no template " + tplPath;
            string tpl = File.ReadAllText(tplPath);

            // every map's props root (absent ones are skipped by the snippet) + the profile's extra roots
            var roots = new List<string>();
            if (t.Raw.TryGetValue("maps", out object mo) && mo is Dictionary<string, object> maps)
                foreach (var kv in maps)
                {
                    var m = kv.Value as Dictionary<string, object>;
                    string mapName = TransferTarget.Str(m, "mapName") ?? kv.Key;
                    roots.Add((TransferTarget.Str(m, "rootName") ?? target + " {Map} Props").Replace("{Map}", mapName));
                }
            roots.AddRange(TransferTarget.Strs(TransferTarget.Obj(t.Raw, "occlusion"), "extraRoots"));
            if (roots.Count == 0) return "ERROR: the profile names no map root";
            if (roots.Any(r => r.Contains("|") || r.Contains("\""))) return "ERROR: a root name holds '|' or a quote";

            Dictionary<string, object> ground = TransferTarget.Obj(t.Raw, "ground");
            int tiles = (int)TransferTarget.Num(ground, "tiles", 0);
            double tileSize = TransferTarget.Num(ground, "tileSize", 0);
            if (tiles <= 0 || tileSize <= 0) return "ERROR: the profile's ground block has no tiles / tileSize";
            string haze = TransferTarget.Str(TransferTarget.Obj(t.Raw, "targetObjects"), "hazeMaterial") ?? "";

            // how many flags calls: the root prefab's transforms when the package exists here, else a generous default
            int transforms = 0;
            string prefabName = "GW2_" + mapId + " Transfer.prefab";
            string guid = AssetDatabase.FindAssets("GW2_" + mapId + " Transfer t:Prefab").FirstOrDefault(g => Path.GetFileName(AssetDatabase.GUIDToAssetPath(g)) == prefabName);
            if (guid != null)
            {
                var prefab = AssetDatabase.LoadAssetAtPath<GameObject>(AssetDatabase.GUIDToAssetPath(guid));
                if (prefab != null) transforms = prefab.GetComponentsInChildren<Transform>(true).Length + 1;
            }
            int flagFiles = transforms > 0 ? (int)Math.Ceiling(transforms * 1.1 / FlagsChunk) + 1 : 8;

            string common = tpl.Replace("@@SCENE@@", t.Scene).Replace("@@ROOTS@@", string.Join("|", roots)).Replace("@@HAZEMAT@@", haze)
                .Replace("@@CHUNK@@", FlagsChunk.ToString(CultureInfo.InvariantCulture)).Replace("@@TILES@@", tiles.ToString(CultureInfo.InvariantCulture))
                .Replace("@@TILESIZE@@", F(tileSize)).Replace("@@ORIGINX@@", F(TransferTarget.Num(ground, "originX", 0))).Replace("@@ORIGINZ@@", F(TransferTarget.Num(ground, "originZ", 0)))
                .Replace("@@CELL@@", F(Occlusion.AreaCell)).Replace("@@HEIGHT@@", F(Occlusion.AreaHeight)).Replace("@@MAXBOX@@", F(ImmersiveLighting.MaxBox))
                .Replace("@@POINTBOX@@", F(Occlusion.PointBox)).Replace("@@OCC@@", F(Occlusion.SmallestOccluder)).Replace("@@OCCLARGE@@", F(Occlusion.SmallestOccluderLarge))
                .Replace("@@LARGEMAP@@", F(Occlusion.LargeMap)).Replace("@@HOLE@@", F(Occlusion.SmallestHole)).Replace("@@BACKFACE@@", F(Occlusion.BackfaceThreshold))
                .Replace("@@BACKDROP@@", F(Occlusion.BackdropSize));

            string dir = t.PackageFolder(mapId.ToString(CultureInfo.InvariantCulture)) + "/occlusion";
            Directory.CreateDirectory(dir);
            foreach (string old in Directory.GetFiles(dir, "*.cs.txt")) File.Delete(old);   // our own previous snippets only
            var files = new List<string>();
            void Emit(string name, string mode, int index)
            {
                string s = common.Replace("@@MODE@@", mode).Replace("@@INDEX@@", index.ToString(CultureInfo.InvariantCulture));
                if (s.Contains("@@")) throw new InvalidOperationException("unfilled placeholder in " + name);
                File.WriteAllText(dir + "/" + name + ".cs.txt", s);
                files.Add(name);
            }
            Emit("01_scene", "scene", 0);
            for (int k = 0; k < flagFiles; ++k) Emit("02_flags_" + k.ToString("D2"), "flags", k * FlagsChunk);
            for (int i = 0; i < tiles * tiles; ++i) Emit("03_areas_" + i.ToString("D2"), "areas", i);
            Emit("04_spawn", "spawn", 0);
            Emit("05_settings", "settings", 0);
            Emit("06_check", "check", 0);
            Emit("07_bake", "bake", 0);
            Emit("08_status", "status", 0);
            return "occlusion snippets for " + target + " (" + t.Scene + ", roots " + string.Join(", ", roots) + "): " + files.Count + " file(s) in " + dir +
                   " (" + flagFiles + " flags call(s) for ~" + transforms + " transforms, " + tiles * tiles + " area tile(s)); run them in name order";
        }
    }
}
