// castlemist: WorldImporter.Build, the "waterReport" step (exhaustive-importer WP09, 2026-11-20). GW2's rivers and streams are
// props on water materials, not part of the sea: this counts them per kind (materials, models, placements), so a map whose
// streams draw as bare normal maps, or whose water AMAT has no port yet, shows it in the report. Nothing is generated here;
// the flow comes from the meshes and their UV scroll.
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            static readonly HashSet<long> WaterRefractIds = new HashSet<long> { 57026, 71900, 500479, 595536, 2298448 };
            /// Water AMATs with no port yet (WP08: decompile their PS in the FxLab workflow): drawn by the generic path.
            static readonly Dictionary<long, string> WaterNotPorted = new Dictionary<long, string>
            {
                { 54122, "water material not ported" }, { 74575, "water material not ported" },
            };

            static string WaterKind(string profile, long amat)
            {
                if (profile == "river-water" || amat == 3135427) return "river-water (3135427 route)";
                if (profile == "water-refract" || WaterRefractIds.Contains(amat)) return "water-refract";
                if (amat == 56168) return "56168 (still water)";
                if (WaterNotPorted.TryGetValue(amat, out string why)) return amat + " (" + why + ")";
                return null;
            }

            /// kind -> (material entries, models by fileId, AMATs), filled by the materials step for every model it reads.
            readonly SortedDictionary<string, (int mats, HashSet<long> models, HashSet<long> amats)> waterKinds =
                new SortedDictionary<string, (int, HashSet<long>, HashSet<long>)>();

            void NoteWater(long model, MaterialsFile.MaterialEntry me)
            {
                string k = WaterKind(me.Profile, me.Amat);
                if (k == null) return;
                if (!waterKinds.TryGetValue(k, out var v)) v = (0, new HashSet<long>(), new HashSet<long>());
                v.models.Add(model);
                v.amats.Add(me.Amat);
                waterKinds[k] = (v.mats + 1, v.models, v.amats);
            }

            public void WaterReport()
            {
                List<string> lines = sum.report.Section("water");
                lines.Add(m.Water == null ? "manifest: no water block" :
                          "manifest: sea plane " + (m.Water.HasMaterial ? "preset" : "no preset") + ", z " + m.Water.Z.ToString("F0") + ", " +
                          m.Water.Surfaces.Count + " raised surface(s) stored");
                var posByFile = new Dictionary<long, int>();
                foreach (WorldManifest.ModelEntry me in m.Models) posByFile[me.FileId] = me.Position;
                var placements = new Dictionary<int, int>();
                foreach (WorldManifest.CellEntry c in m.Cells)
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                        placements[i.Model] = placements.TryGetValue(i.Model, out int n) ? n + 1 : 1;
                var kinds = waterKinds;
                if (kinds.Count == 0) lines.Add("water props: none on this map's materials");
                foreach (var kv in kinds)
                {
                    int place = kv.Value.models.Sum(f => posByFile.TryGetValue(f, out int p) && placements.TryGetValue(p, out int n) ? n : 0);
                    lines.Add("water props, " + kv.Key + ": " + kv.Value.mats + " material(s) on " + kv.Value.models.Count + " model(s), " +
                              place + " placement(s); AMAT " + string.Join(", ", kv.Value.amats.OrderBy(a => a)));
                    if (kv.Key.Contains("not ported")) sum.warnings.Add("water: " + kv.Key + " on " + place + " placement(s)");
                }
            }
        }
    }
}
