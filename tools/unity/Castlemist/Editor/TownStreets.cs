// castlemist: Skywatch town plan v2's streets (2026-11-14): the open ground the town keeps clear (streets, the square,
// each door's forecourt), and the loose props (not in a building group) standing on it. See Town.cs.
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace Castlemist
{
    public static class TownStreets
    {
        /// A street: a segment (x, z) -> (x, z) with a width. The square: a circle.
        public struct Seg { public Vector2 a, b; public float w; public string name; public Seg(string n, float ax, float az, float bx, float bz, float w) { name = n; a = new Vector2(ax, az); b = new Vector2(bx, bz); this.w = w; } }

        public static readonly Vector2 Square = new Vector2(110, 43);
        public const float SquareRadius = 26f;

        public static readonly Seg[] Streets =
        {
            new Seg("main street", 110, -48, 110, 20, 14),
            new Seg("north street (Kraken's Bite)", 110, 66, 100, 140, 14),
            new Seg("lane to house 3", 86, 16, 28, 16, 9),
            new Seg("house 3 frontage", 28, 16, 28, -30, 9),
            new Seg("east street (Church)", 130, 60, 180, 74, 10),
            new Seg("east street 2", 180, 74, 285, 72, 10),
            new Seg("north-west path (Cottage)", -20, 62, -42, 128, 8),
            new Seg("north-west path 2", -42, 128, -52, 148, 8),
        };

        static float DistSeg(Vector2 p, Seg s)
        {
            Vector2 d = s.b - s.a; float t = Mathf.Clamp01(Vector2.Dot(p - s.a, d) / Mathf.Max(d.sqrMagnitude, 1e-4f));
            return Vector2.Distance(p, s.a + d * t);
        }

        /// The clear area @p p (x, z) is in, with @p margin metres added (null: none).
        public static string ClearAt(Vector2 p, float margin)
        {
            if (Vector2.Distance(p, Square) < SquareRadius + margin) return "the square";
            foreach (Seg s in Streets) if (DistSeg(p, s) < s.w / 2 + margin) return s.name;
            return null;
        }

        // ---- painting the streets into the terrain albedo ----------------------------------------------------------------
        // Each terrain tile's look is one baked GW2 albedo (terrain/<tile>_albedo.png, 4096 px over 312 m). A street: GW2's own
        // gravel road (the wide road west of the town, copied from RoadPatch, mirror-tiled so no seam shows), a grey-blue
        // verge like GW2's (RimColor) at its edge, then a soft fade into the ground, the border jittered by noise so it isn't
        // ruler-straight. The originals are copied to <project>/CastlemistBackup/terrain_streets/ first (once).
        public static readonly Rect RoadPatch = new Rect(-85.5f, -36.5f, 15f, 15f);   // world x, z: the gravel road's middle
        static readonly Color RimColor = new Color(0.60f, 0.63f, 0.65f);
        const float Rim = 1.2f, Fade = 1.4f, Jitter = 0.9f;

        [UnityEditor.MenuItem("Castlemist/Town: Paint Streets Into The Terrain")]
        static void PaintMenu() { Debug.Log("CASTLEMIST " + PaintStreets()); }

        static float Noise(float x, float z) => Mathf.PerlinNoise(x * 0.35f + 17.3f, z * 0.35f + 4.1f) * 2 - 1;

        /// How far @p p is inside the clear area's edge (negative: inside, by metres).
        static float EdgeDistance(Vector2 p)
        {
            float d = Vector2.Distance(p, Square) - SquareRadius;
            foreach (Seg s in Streets) d = Mathf.Min(d, DistSeg(p, s) - s.w / 2);
            return d;
        }

        public static string PaintStreets()
        {
            string project = System.IO.Path.GetDirectoryName(Application.dataPath).Replace('\\', '/');
            string backup = project + "/CastlemistBackup/terrain_streets";
            System.IO.Directory.CreateDirectory(backup);
            // the area the streets cover (+ the fade)
            Rect area = Rect.MinMaxRect(Square.x - SquareRadius, Square.y - SquareRadius, Square.x + SquareRadius, Square.y + SquareRadius);
            foreach (Seg s in Streets)
            {
                float m = s.w / 2 + Rim + Fade + Jitter;
                area = Rect.MinMaxRect(Mathf.Min(area.xMin, Mathf.Min(s.a.x, s.b.x) - m), Mathf.Min(area.yMin, Mathf.Min(s.a.y, s.b.y) - m),
                                       Mathf.Max(area.xMax, Mathf.Max(s.a.x, s.b.x) + m), Mathf.Max(area.yMax, Mathf.Max(s.a.y, s.b.y) + m));
            }
            // the road patch, from whichever tile holds it
            Color32[] patch = null; int pw = 0, ph = 0;
            var tiles = new List<(Terrain t, string path)>();
            foreach (Terrain t in Terrain.activeTerrains)
            {
                var layers = t.terrainData.terrainLayers;
                if (layers.Length == 0 || layers[0] == null || layers[0].diffuseTexture == null) continue;
                tiles.Add((t, UnityEditor.AssetDatabase.GetAssetPath(layers[0].diffuseTexture)));
            }
            Texture2D Load(string path)
            {
                string src = System.IO.File.Exists(backup + "/" + System.IO.Path.GetFileName(path)) ? backup + "/" + System.IO.Path.GetFileName(path) : project + "/" + path;
                var tx = new Texture2D(2, 2, TextureFormat.RGBA32, false, false);
                tx.LoadImage(System.IO.File.ReadAllBytes(src));
                return tx;
            }
            foreach (var (t, path) in tiles)
            {
                Vector3 o = t.transform.position, sz = t.terrainData.size;
                if (!new Rect(o.x, o.z, sz.x, sz.z).Contains(RoadPatch.center)) continue;
                Texture2D tx = Load(path);
                int x0 = Mathf.RoundToInt((RoadPatch.xMin - o.x) / sz.x * tx.width), y0 = Mathf.RoundToInt((RoadPatch.yMin - o.z) / sz.z * tx.height);
                pw = Mathf.RoundToInt(RoadPatch.width / sz.x * tx.width); ph = Mathf.RoundToInt(RoadPatch.height / sz.z * tx.height);
                patch = new Color32[pw * ph];
                Color32[] all = tx.GetPixels32();
                for (int y = 0; y < ph; ++y) for (int x = 0; x < pw; ++x) patch[y * pw + x] = all[(y0 + y) * tx.width + x0 + x];
                Object.DestroyImmediate(tx);
            }
            if (patch == null) return "streets: no terrain holds the road patch";

            var parts = new List<string>();
            foreach (var (t, path) in tiles)
            {
                Vector3 o = t.transform.position, sz = t.terrainData.size;
                Rect tr = new Rect(o.x, o.z, sz.x, sz.z);
                if (!tr.Overlaps(area)) continue;
                string bk = backup + "/" + System.IO.Path.GetFileName(path);
                if (!System.IO.File.Exists(bk)) System.IO.File.Copy(project + "/" + path, bk);
                Texture2D tx = Load(path);   // always from the original: re-running repaints, never stacks
                int W = tx.width, H = tx.height;
                Color32[] px = tx.GetPixels32();
                float mpp = sz.x / W;   // metres per pixel
                int xa = Mathf.Max(0, Mathf.FloorToInt((area.xMin - o.x) / mpp)), xb = Mathf.Min(W - 1, Mathf.CeilToInt((area.xMax - o.x) / mpp));
                int ya = Mathf.Max(0, Mathf.FloorToInt((area.yMin - o.z) / mpp)), yb = Mathf.Min(H - 1, Mathf.CeilToInt((area.yMax - o.z) / mpp));
                long n = 0;
                for (int y = ya; y <= yb; ++y)
                    for (int x = xa; x <= xb; ++x)
                    {
                        var p = new Vector2(o.x + (x + 0.5f) * mpp, o.z + (y + 0.5f) * mpp);
                        float e = EdgeDistance(p) + Noise(p.x, p.y) * Jitter;
                        if (e > Rim + Fade) continue;
                        // the gravel: the patch mirror-tiled in world space
                        int u = Mathf.FloorToInt((p.x - RoadPatch.xMin) / mpp), v = Mathf.FloorToInt((p.y - RoadPatch.yMin) / mpp);
                        int tu = ((u % (2 * pw)) + 2 * pw) % (2 * pw), tv = ((v % (2 * ph)) + 2 * ph) % (2 * ph);
                        if (tu >= pw) tu = 2 * pw - 1 - tu; if (tv >= ph) tv = 2 * ph - 1 - tv;
                        Color road = patch[tv * pw + tu];
                        Color g = px[y * W + x];
                        Color c;
                        if (e <= 0) c = road;
                        else if (e <= Rim) c = Color.Lerp(road, Color.Lerp(road, RimColor, 0.55f), e / Rim);
                        else c = Color.Lerp(Color.Lerp(road, RimColor, 0.55f), g, (e - Rim) / Fade);
                        c.a = g.a;
                        px[y * W + x] = c;
                        ++n;
                    }
                tx.SetPixels32(px);
                System.IO.File.WriteAllBytes(project + "/" + path, tx.EncodeToPNG());
                Object.DestroyImmediate(tx);
                UnityEditor.AssetDatabase.ImportAsset(path, UnityEditor.ImportAssetOptions.ForceUpdate);
                parts.Add(System.IO.Path.GetFileName(path) + " " + (n * mpp * mpp).ToString("F0") + " m2");
            }
            return "streets: painted " + string.Join(", ", parts) + " (originals in " + backup + ")";
        }

        /// The loose props of @p props (not building groups) whose footprint touches the clear area: name, centre, radius, height, where.
        public static List<(Transform t, Vector3 c, float r, float h, string where)> Blocking(Transform props)
        {
            var o = new List<(Transform, Vector3, float, float, string)>();
            foreach (Transform t in props)
            {
                if (LayoutMerge.BuildingOf(t) == t || t.name == "GW2 Merged") continue;
                Bounds b = Town.MeshBounds(t);
                if (b.size == Vector3.zero) continue;
                float r = Mathf.Max(b.extents.x, b.extents.z);
                // a tree's trunk is what blocks; its crown overhangs: test the centre with a third of its radius
                string w = ClearAt(new Vector2(b.center.x, b.center.z), r / 3f);
                if (w != null) o.Add((t, b.center, r, b.size.y, w));
            }
            return o;
        }
    }
}
