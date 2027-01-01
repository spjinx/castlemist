// castlemist: tools the Unity project may have that can take over a part of an imported map. Castlemist's own ground and
// water stay the default; the importer offers another one only when it is in the project. Each integration that needs the
// tool's own code sits in its own assembly, which Unity compiles only with the tool, and signs in here when it loads. So
// a project without the tool compiles nothing of it and imports as before.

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
    /// A terrain tool that can dress the tiles TerrainBuilder made.
    public interface IGroundTool
    {
        string Name { get; }
        /// Puts the tool on @p tiles (the map's Unity Terrain tiles, named Tile_<id>); what it did in one line, or null when
        /// it could not (the reason is in @p warnings and the tiles keep Castlemist's ground).
        string Apply(string root, WorldManifest m, Terrain[] tiles, List<string> warnings);
        /// Takes the tool off a tile. The caller gives the tile its own ground back.
        void Remove(Terrain tile);
        /// The tile is on this tool now.
        bool Uses(Terrain tile);
    }

    public static class WorldTools
    {
        /// The project's MicroSplat, or null without it (set by Castlemist.MicroSplat.Editor as it loads).
        public static IGroundTool MicroSplat;

        public static bool UsesTool(Terrain t) { return MicroSplat != null && MicroSplat.Uses(t); }

        /// The Unity Terrain tiles of map @p id in @p scene.
        public static Terrain[] TilesOf(UnityEngine.SceneManagement.Scene scene, long id)
        {
            string prefix = "GW2_" + id;
            return Object.FindObjectsOfType<Terrain>(true)
                .Where(t => t.gameObject.scene == scene && t.name.StartsWith("Tile_", StringComparison.Ordinal) &&
                            (t.transform.root.name == prefix || t.transform.root.name.StartsWith(prefix + "_", StringComparison.Ordinal)))
                .ToArray();
        }

        /// The open scene's Unity Terrain ground on @p mode; one line of what was done.
        public static string GroundInPlace(GroundMode mode)
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = string.IsNullOrEmpty(scene.path) ? null : Path.GetDirectoryName(scene.path).Replace('\\', '/');
            if (root == null || !File.Exists(root + "/manifest.json")) return "ground: open the map's own scene first (the one in its export folder)";
            WorldManifest m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            Terrain[] tiles = TilesOf(scene, m.MapFileId);
            if (tiles.Length == 0) return "ground: this map's ground is a mesh, not a Unity Terrain. Import it again with Terrain set to Unity Terrain";
            var warnings = new List<string>();
            string done;
            if (mode == GroundMode.MicroSplat)
            {
                if (MicroSplat == null) return "ground: MicroSplat is not in this project";
                done = MicroSplat.Apply(root, m, tiles, warnings);
            }
            else
            {
                int n = 0;
                foreach (Terrain t in tiles)
                {
                    if (MicroSplat != null) MicroSplat.Remove(t);
                    if (TerrainBuilder.OwnGround(root, t)) ++n; else warnings.Add(t.name + ": its baked ground is missing in " + root + "/TerrainLayers");
                }
                done = n + " tile(s) back on Castlemist's own ground";
            }
            foreach (string w in warnings) Debug.LogWarning("CASTLEMIST ground: " + w);
            if (done == null) return "ground: nothing changed (" + string.Join("; ", warnings) + ")";
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(scene);
            return "ground: " + done + (warnings.Count > 0 ? " (" + string.Join("; ", warnings) + ")" : "");
        }
    }
}
