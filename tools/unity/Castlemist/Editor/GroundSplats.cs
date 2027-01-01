// castlemist: a map's painted ground as the game stores it, from the export's terrain-splats~ folder (world-export writes
// it; `gw2dat_cli terrain-splats` makes the same files for an older export). The folder's name ends in ~, so Unity leaves
// it alone: only the pictures a terrain tool needs are copied into the project, and only when that tool is picked.
//
//   layers.json                       the layers (one ground texture each), the tiles and their weight pictures
//   layer_<id>_{color,height,normal}  the texture, its blend height, its normal map as stored (alpha = shine)
//   splat_<tile>_L<n>                 how much of layer n lies on the tile, first row south
//   modx_<tile>                       the map's own brightness (red), colour strength and wetness (green), first row south

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class GroundSplats
    {
        public sealed class Layer
        {
            public int Index;
            public long Id;                       // the colour texture's file id
            public string Color, Height, Normal;  // file names, null when the export could not write one
            public double Coverage;               // 0..1 of the map's ground
            public Vector3 Mean;                  // its average colour
        }

        public sealed class Tile
        {
            public string Id, Modx;
            public int Cx, Cy;                                        // the north-west chunk
            public readonly Dictionary<int, string> Weights = new Dictionary<int, string>();
            public readonly List<double[]> OddRepeats = new List<double[]>();   // chunk x, chunk y, repeats
        }

        public string Folder;
        public readonly List<Layer> Layers = new List<Layer>();
        public readonly List<Tile> Tiles = new List<Tile>();
        public int TileChunks = 4, TexelsPerChunk = 128;
        public double RepeatsPerChunk = 8;
        public int Resolution { get { return TileChunks * TexelsPerChunk; } }

        /// The folder's names, the export's first.
        static readonly string[] Names = { "terrain-splats~", "terrain-splats" };

        /// The splat folder of the export at @p root, or null.
        public static string Find(string root)
        {
            foreach (string n in Names) if (File.Exists(root + "/" + n + "/layers.json")) return root + "/" + n;
            return null;
        }

        /// What to tell someone whose export has no splat folder.
        public static string HowToMake(string root, long map)
        {
            return "this export has no painted ground layers (it was made before Castlemist 0.6.4). Export the map again, or run: gw2dat_cli terrain-splats " +
                   map.ToString(CultureInfo.InvariantCulture) + " --out-dir \"" + Path.GetFullPath(root).Replace('\\', '/') + "/" + Names[0] + "\"";
        }

        public static GroundSplats Read(string folder) { return Parse(File.ReadAllText(folder + "/layers.json"), folder); }

        public static GroundSplats Parse(string json, string folder)
        {
            JObj r = JObj.Root(MiniJson.Parse(json), "layers.json");
            var g = new GroundSplats { Folder = folder };
            JObj t = r.Obj("terrain");
            g.TileChunks = t.Int("tileChunks");
            g.TexelsPerChunk = t.Int("texelsPerChunk");
            g.RepeatsPerChunk = t.OptNum("groundRepeatsPerChunk", 8);
            foreach (JObj l in r.Objs("layers"))
            {
                double[] mean = l.OptVec("meanColor", 3);
                g.Layers.Add(new Layer
                {
                    Index = l.Int("index"), Id = (long)l.Num("colorFileId"), Coverage = l.OptNum("coverage", 0),
                    Color = l.OptStr("color"), Height = l.OptStr("height"), Normal = l.OptStr("normal"),
                    Mean = mean != null ? new Vector3((float)mean[0], (float)mean[1], (float)mean[2]) : Vector3.one * 0.5f,
                });
            }
            foreach (JObj o in r.Objs("tiles"))
            {
                double[] c = o.Vec("chunks", 4);
                var tile = new Tile { Id = o.Str("id"), Modx = o.OptStr("modx"), Cx = (int)c[0], Cy = (int)c[1] };
                foreach (JObj w in o.Objs("weights")) tile.Weights[w.Int("layer")] = w.Str("file");
                foreach (JObj e in o.Objs("groundRepeats"))
                {
                    double[] at = e.Vec("chunk", 2);
                    tile.OddRepeats.Add(new[] { at[0], at[1], e.OptNum("repeats", 0) });
                }
                g.Tiles.Add(tile);
            }
            return g;
        }

        /// Which slot each layer goes in: the @p max layers with the most ground keep their own (in the export's order), each
        /// of the others joins the kept one closest in colour. Layers with no picture join one too.
        public int[] Fit(int max, List<string> warnings)
        {
            var kept = Layers.Where(l => l.Color != null).OrderByDescending(l => l.Coverage).Take(max).OrderBy(l => l.Index).ToList();
            var slot = new int[Layers.Count];
            if (kept.Count == 0) { warnings.Add("none of the ground's layers has a picture"); return slot; }
            var merged = new List<Layer>();
            for (int i = 0; i < Layers.Count; ++i)
            {
                int k = kept.IndexOf(Layers[i]);
                if (k < 0)
                {
                    merged.Add(Layers[i]);
                    k = 0;
                    for (int j = 1; j < kept.Count; ++j)
                        if ((kept[j].Mean - Layers[i].Mean).sqrMagnitude < (kept[k].Mean - Layers[i].Mean).sqrMagnitude) k = j;
                }
                slot[i] = k;
            }
            if (merged.Count > 0)
                warnings.Add(merged.Count + " ground layer(s) did not fit in " + max + " and took the closest one's look (" +
                             (merged.Sum(l => l.Coverage) * 100).ToString("0.#", CultureInfo.InvariantCulture) + "% of the ground)");
            return slot;
        }

        /// The kept layers in slot order.
        public List<Layer> Kept(int[] slot)
        {
            int n = slot.Length == 0 ? 0 : slot.Max() + 1;
            var res = new List<Layer>();
            for (int s = 0; s < n; ++s)
                res.Add(Layers.Where((l, i) => slot[i] == s && l.Color != null).OrderByDescending(l => l.Coverage).First());
            return res;
        }

        /// The tile's weights as Terrain takes them ([row from the south, column from the west, slot], each texel adding up
        /// to 1), and per slot how much ground each repeat count covers, added to @p repeats.
        public float[,,] Weights(Tile t, int[] slot, int slots, Dictionary<double, double>[] repeats, List<string> warnings)
        {
            int n = Resolution;
            var w = new float[n, n, slots];
            foreach (KeyValuePair<int, string> kv in t.Weights)
            {
                Color32[] px = Pixels(Folder + "/" + kv.Value, n, n, warnings);
                if (px == null) continue;
                int s = slot[kv.Key];
                for (int y = 0; y < n; ++y)      // the picture's first row is south; Unity hands out its last row first
                    for (int x = 0; x < n; ++x) w[y, x, s] += px[(n - 1 - y) * n + x].r / 255f;
            }
            var sum = new double[TileChunks, TileChunks, slots];
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                {
                    float all = 0;
                    for (int s = 0; s < slots; ++s) all += w[y, x, s];
                    if (all <= 0) { w[y, x, 0] = 1; continue; }
                    for (int s = 0; s < slots; ++s)
                    {
                        w[y, x, s] /= all;
                        sum[TileChunks - 1 - y / TexelsPerChunk, x / TexelsPerChunk, s] += w[y, x, s];
                    }
                }
            for (int cy = 0; cy < TileChunks; ++cy)
                for (int cx = 0; cx < TileChunks; ++cx)
                {
                    double[] odd = t.OddRepeats.Find(o => (int)o[0] == t.Cx + cx && (int)o[1] == t.Cy + cy);
                    double r = odd != null && odd[2] > 0 ? odd[2] : RepeatsPerChunk;
                    for (int s = 0; s < slots; ++s)
                    {
                        if (sum[cy, cx, s] <= 0) continue;
                        double was;
                        repeats[s].TryGetValue(r, out was);
                        repeats[s][r] = was + sum[cy, cx, s];
                    }
                }
            return w;
        }

        /// The repeat count most of a layer's ground has.
        public double MainRepeat(Dictionary<double, double> repeats)
        {
            return repeats.Count == 0 ? RepeatsPerChunk : repeats.OrderByDescending(k => k.Value).First().Key;
        }

        /// The chunks the tiles span: first chunk x, y, and how many across and down.
        public int[] ChunkRect()
        {
            if (Tiles.Count == 0) return new[] { 0, 0, 0, 0 };
            int x0 = Tiles.Min(t => t.Cx), y0 = Tiles.Min(t => t.Cy);
            return new[] { x0, y0, Tiles.Max(t => t.Cx) + TileChunks - x0, Tiles.Max(t => t.Cy) + TileChunks - y0 };
        }

        /// The tiles' modx pictures as one map-wide picture (PNG, north up), at most @p maxSize across; grey = no change.
        public byte[] ModxMosaic(int maxSize, List<string> warnings)
        {
            int[] rect = ChunkRect();
            int step = 1;
            while (Math.Max(rect[2], rect[3]) * TexelsPerChunk / step > maxSize) step *= 2;
            int n = Resolution, w = rect[2] * TexelsPerChunk / step, h = rect[3] * TexelsPerChunk / step;
            var all = new Color32[w * h];
            for (int i = 0; i < all.Length; ++i) all[i] = new Color32(128, 128, 128, 255);
            foreach (Tile t in Tiles)
            {
                if (t.Modx == null) continue;
                Color32[] px = Pixels(Folder + "/" + t.Modx, n, n, warnings);
                if (px == null) continue;
                int ox = (t.Cx - rect[0]) * TexelsPerChunk / step;
                int oy = h - ((t.Cy - rect[1]) * TexelsPerChunk + n) / step;   // rows from the south
                for (int y = 0; y < n / step; ++y)
                    for (int x = 0; x < n / step; ++x)
                    {
                        int r = 0, g = 0, b = 0;
                        for (int j = 0; j < step; ++j)
                            for (int i = 0; i < step; ++i)
                            {
                                Color32 c = px[(n - 1 - (y * step + j)) * n + x * step + i];
                                r += c.r; g += c.g; b += c.b;
                            }
                        int q = step * step;
                        all[(oy + y) * w + ox + x] = new Color32((byte)((r + q / 2) / q), (byte)((g + q / 2) / q), (byte)((b + q / 2) / q), 255);
                    }
            }
            return Png(all, w, h);
        }

        /// The layer's normal map the way Unity reads one (green up), and its shine as a grey picture. Null without one.
        public bool NormalAndShine(Layer l, out byte[] normal, out byte[] shine)
        {
            normal = shine = null;
            if (l.Normal == null || !File.Exists(Folder + "/" + l.Normal)) return false;
            var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            try
            {
                if (!tex.LoadImage(File.ReadAllBytes(Folder + "/" + l.Normal))) return false;
                Color32[] n = tex.GetPixels32();
                var s = new Color32[n.Length];
                for (int i = 0; i < n.Length; ++i)
                {
                    Color32 c = n[i];
                    // stored as x and y only on some textures: the third axis is worked out for all of them
                    float x = c.r / 127.5f - 1, y = -(c.g / 127.5f - 1), z = Mathf.Sqrt(Mathf.Max(0, 1 - x * x - y * y));
                    n[i] = new Color32(c.r, (byte)(255 - c.g), (byte)Mathf.RoundToInt((z * 0.5f + 0.5f) * 255), 255);
                    s[i] = new Color32(c.a, c.a, c.a, 255);
                }
                normal = Png(n, tex.width, tex.height);
                shine = Png(s, tex.width, tex.height);
                return true;
            }
            finally { Object.DestroyImmediate(tex); }
        }

        static byte[] Png(Color32[] px, int w, int h)
        {
            var tex = new Texture2D(w, h, TextureFormat.RGB24, false, true);
            try { tex.SetPixels32(px); return tex.EncodeToPNG(); }
            finally { Object.DestroyImmediate(tex); }
        }

        /// A picture's pixels as Unity hands them out (its last row first), or null with a warning.
        static Color32[] Pixels(string path, int w, int h, List<string> warnings)
        {
            if (!File.Exists(path)) { warnings.Add("missing file " + path); return null; }
            var tex = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            try
            {
                if (tex.LoadImage(File.ReadAllBytes(path)) && tex.width == w && tex.height == h) return tex.GetPixels32();
                warnings.Add(path + " is not a " + w + " x " + h + " picture");
                return null;
            }
            finally { Object.DestroyImmediate(tex); }
        }

        /// Writes @p bytes to the asset path when they differ from what is there; true when it wrote.
        public static bool WriteIfNew(string path, byte[] bytes)
        {
            if (File.Exists(path))
            {
                byte[] was = File.ReadAllBytes(path);
                if (was.Length == bytes.Length && was.SequenceEqual(bytes)) return false;
            }
            File.WriteAllBytes(path, bytes);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            return true;
        }
    }
}
