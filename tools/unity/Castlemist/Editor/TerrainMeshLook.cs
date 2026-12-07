// castlemist: GW2's terrain shading on a mesh-terrain scene (2026-11-21, the user: "texture maps for terrain in the main
// janthir syntri project are missing all of their normal maps"). A Mesh-terrain import gives each cell's Terrain renderer a
// plain material from its baked albedo (Build.Materials, PoiyomiMaterials.BuildSimple): no ground normals, no specular mask,
// no wet reflection. The export also writes, per Unity-terrain tile (manifest unityTerrain.tiles), the blended ground colour
// with the specular mask (terrain/<id>_albedo.png) and the ground normal with the wet mask (terrain/<id>_normal.png), which
// the Unity-terrain path draws with Shaders/GW2 Terrain. This puts the same shading on the mesh cells: one
// "Castlemist/GW2 Terrain Mesh" material per tile (Materials/terrain/GW2Tile_<id>.mat; its _TileRect the tile's world rect),
// given to every cell Terrain renderer whose centre lies in that tile. The cells' old materials stay on disk (Restore puts
// them back from the cell id). Normal maps import as data (their alpha is the wet mask), capped at NormalMaxSize.
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class TerrainMeshLook
    {
        public const string ShaderName = "Castlemist/GW2 Terrain Mesh";
        public const int NormalMaxSize = 2048;

        [MenuItem("Castlemist/Terrain: GW2 Look on Mesh Cells (in place)")]
        static void Menu() { Debug.Log("CASTLEMIST " + Apply()); }

        [MenuItem("Castlemist/Terrain: Plain Mesh Cell Materials (undo the GW2 look)")]
        static void RestoreMenu() { Debug.Log("CASTLEMIST " + Restore()); }

        static bool Open(out string root, out WorldManifest m, out GameObject mapRoot, out string why)
        {
            var scene = EditorSceneManager.GetActiveScene();
            root = Path.GetDirectoryName(scene.path)?.Replace('\\', '/');
            m = null; mapRoot = null; why = null;
            if (string.IsNullOrEmpty(root) || !File.Exists(root + "/manifest.json")) { why = "the open scene is not in a castlemist export folder"; return false; }
            m = WorldManifest.Parse(File.ReadAllText(root + "/manifest.json"));
            long id = m.MapFileId;
            mapRoot = MapRoots.All(scene).FirstOrDefault(g => g.name == "GW2_" + id);
            if (mapRoot == null) { why = "no GW2_" + id + " root"; return false; }
            return true;
        }

        public static string Apply()
        {
            if (!Open(out string root, out WorldManifest m, out GameObject mapRoot, out string why)) return "terrain look: " + why;
            Shader sh = Shader.Find(ShaderName);
            if (sh == null) return "terrain look: " + ShaderName + " is not compiled";
            if (m.UnityTerrain == null || m.UnityTerrain.Tiles.Count == 0) return "terrain look: the export has no unityTerrain tiles (re-export with them)";
            float s = mapRoot.transform.lossyScale.x;
            var rects = new List<(Rect r, Material mat, string id)>();
            int missing = 0;
            foreach (var tile in m.UnityTerrain.Tiles)
            {
                string alb = root + "/" + tile.Albedo, nrm = tile.Normal != null ? root + "/" + tile.Normal : null;
                if (tile.Albedo == null || !File.Exists(alb) || nrm == null || !File.Exists(nrm)) { ++missing; continue; }
                Import(nrm, false, NormalMaxSize);
                Import(alb, true, 0);
                Vector3 o = mapRoot.transform.TransformPoint(new Vector3((float)tile.Position[0], 0f, (float)tile.Position[2]));
                var rect = new Rect(o.x, o.z, (float)tile.Size[0] * s, (float)tile.Size[2] * s);
                string path = root + "/Materials/terrain/GW2Tile_" + tile.Id + ".mat";
                var mat = AssetDatabase.LoadAssetAtPath<Material>(path);
                if (mat == null) { mat = new Material(sh) { enableInstancing = true }; AssetDatabase.CreateAsset(mat, path); }
                mat.shader = sh;
                mat.SetTexture("_Splat0", AssetDatabase.LoadAssetAtPath<Texture2D>(alb));
                mat.SetTexture("_Normal0", AssetDatabase.LoadAssetAtPath<Texture2D>(nrm));
                mat.SetVector("_TileRect", new Vector4(rect.x, rect.y, rect.width, rect.height));
                EditorUtility.SetDirty(mat);
                rects.Add((rect, mat, tile.Id));
            }
            int cells = 0, unmatched = 0;
            foreach (Transform cell in mapRoot.transform)
            {
                if (!cell.name.StartsWith("Cell_")) continue;
                Transform t = cell.Find("Terrain");
                Renderer r = t != null ? t.GetComponent<Renderer>() : null;
                if (r == null) continue;
                Vector3 c = r.bounds.center;
                var hit = rects.FirstOrDefault(x => x.r.Contains(new Vector2(c.x, c.z)));
                if (hit.mat == null) { ++unmatched; continue; }
                r.sharedMaterial = hit.mat;
                ++cells;
            }
            AssetDatabase.SaveAssets();
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "terrain look: " + cells + " mesh cell(s) on " + rects.Count + " GW2 terrain tile material(s) (" + ShaderName + ")" +
                   (missing > 0 ? ", " + missing + " tile(s) without albedo / normal" : "") + (unmatched > 0 ? ", " + unmatched + " cell(s) outside every tile" : "");
        }

        /// The cells' own plain materials back (Materials/terrain/<cell id>.mat).
        public static string Restore()
        {
            if (!Open(out string root, out WorldManifest m, out GameObject mapRoot, out string why)) return "terrain look: " + why;
            int n = 0;
            foreach (Transform cell in mapRoot.transform)
            {
                if (!cell.name.StartsWith("Cell_")) continue;
                Renderer r = cell.Find("Terrain")?.GetComponent<Renderer>();
                var mat = AssetDatabase.LoadAssetAtPath<Material>(root + "/Materials/terrain/" + cell.name.Substring(5) + ".mat");
                if (r == null || mat == null) continue;
                r.sharedMaterial = mat;
                ++n;
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "terrain look: " + n + " cell(s) back on their plain materials";
        }

        static void Import(string path, bool srgb, int maxSize)
        {
            var ti = AssetImporter.GetAtPath(path) as TextureImporter;
            if (ti == null) return;
            bool changed = false;
            if (ti.textureType != TextureImporterType.Default) { ti.textureType = TextureImporterType.Default; changed = true; }
            if (ti.sRGBTexture != srgb) { ti.sRGBTexture = srgb; changed = true; }
            if (ti.wrapMode != TextureWrapMode.Clamp) { ti.wrapMode = TextureWrapMode.Clamp; changed = true; }
            if (ti.alphaIsTransparency) { ti.alphaIsTransparency = false; changed = true; }
            if (maxSize > 0 && ti.maxTextureSize > maxSize) { ti.maxTextureSize = maxSize; changed = true; }
            if (changed) ti.SaveAndReimport();
        }
    }
}
