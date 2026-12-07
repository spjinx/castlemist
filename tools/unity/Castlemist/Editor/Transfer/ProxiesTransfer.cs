// castlemist: the far stand-ins transfer contributor (2026-11-20). Guildstone ran at 12 fps on desktop at spawn: from
// there 14,205 of the Syntri props' 14,768 LOD groups drew (about 11.7M triangles), a draw call each and again in the
// sun's shadow pass. The source map already has the answer, built and tuned in GW2Porting (CellProxies.cs): 64 m tiles
// drawn as one textured proxy mesh beyond NearDistance, a second pass for the big props, and GW2CellSwitcher swapping
// them by the player's distance. This carries them:
//   proxies     every "GW2 Proxies" container under the source's environment root (the small and the "(big)" pass),
//               cloned under Systems; their meshes and atlases come along through the GUID closure;
//   switchers   every "GW2 Cell Switcher" rebuilt under Systems with the same per-tile lists, each reference re-pointed
//               at the work copy's object by its path under the map root (a renderer the props contributor dropped
//               becomes null, which the switcher skips); the tile rects move by the placement (world XZ, yaw 0 only).
// The scene's real props stay on and the proxies off, as in the source; the switcher flips them at runtime.
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public sealed class ProxiesTransfer : ITransferContributor
    {
        public string Name => "proxies";
        public int Order => 30;
        public IEnumerable<string> CellChildren => new string[0];

        static IEnumerable<Transform> Under(TransferContext ctx, string prefix)
        {
            if (ctx.EnvRoot == null) yield break;
            foreach (Transform t in ctx.EnvRoot.transform)
                if (t.name.StartsWith(prefix, System.StringComparison.Ordinal)) yield return t;
        }

        public IEnumerable<TransferItem> Inventory(TransferContext ctx)
        {
            int containers = Under(ctx, CellProxies.ContainerName).Count(), switchers = Under(ctx, CellProxies.SwitcherName).Count();
            yield return new TransferItem("environment", CellProxies.ContainerName + "*", containers, TransferRule.Carry, "far stand-ins per 64 m tile", Name);
            yield return new TransferItem("environment", CellProxies.SwitcherName + "*", switchers, TransferRule.CarryRebind,
                                          "rebuilt against the work copy's renderers; rects moved by the placement", Name);
        }

        public void BuildCell(TransferContext ctx, Transform src, Transform clone) { }

        public IEnumerable<TransferBinding> Bindings(TransferContext ctx) { yield break; }

        /// The path of @p t under the source map root ("Cell_x/Props/123_4/lod_0"), null when it is not under it.
        static string PathUnder(Transform t, Transform root)
        {
            var parts = new List<string>();
            for (Transform x = t; x != null; x = x.parent)
            {
                if (x == root) { parts.Reverse(); return string.Join("/", parts); }
                parts.Add(x.name);
            }
            return null;
        }

        T Map<T>(TransferContext ctx, T src) where T : Component
        {
            if (src == null) return null;
            string p = PathUnder(src.transform, ctx.MapRoot.transform);
            if (p == null) { ++unmapped; return null; }
            Transform t = ctx.Cells.Find(p);
            if (t == null) { ++missing; return null; }
            T c = t.GetComponent<T>();
            if (c == null) ++missing;
            return c;
        }

        GameObject MapGo(TransferContext ctx, GameObject src)
        {
            if (src == null) return null;
            string p = PathUnder(src.transform, ctx.MapRoot.transform);
            if (p == null) { ++unmapped; return null; }
            Transform t = ctx.Cells.Find(p);
            if (t == null) { ++missing; return null; }
            return t.gameObject;
        }

        int missing, unmapped;

        public void Build(TransferContext ctx)
        {
            missing = 0; unmapped = 0;
            if (Mathf.Abs(ctx.Yaw) > 0.01f) { ctx.Lines.Add("proxies: not carried (the switcher's world rects assume a placement without yaw)"); return; }
            var cloned = new Dictionary<GameObject, GameObject>();
            int containers = 0, proxyCount = 0;
            foreach (Transform cont in Under(ctx, CellProxies.ContainerName).ToList())
            {
                GameObject copy = Object.Instantiate(cont.gameObject, ctx.Systems, true);
                copy.name = cont.name;
                copy.transform.SetPositionAndRotation(cont.position, cont.rotation);
                ++containers;
                // pair the copies with their sources by sibling order (Instantiate keeps the hierarchy)
                Transform[] a = cont.GetComponentsInChildren<Transform>(true), b = copy.GetComponentsInChildren<Transform>(true);
                for (int i = 0; i < a.Length && i < b.Length; ++i) cloned[a[i].gameObject] = b[i].gameObject;
                proxyCount += cont.childCount;
            }
            System.Type sw = SceneSetup.FindType("Castlemist.GW2CellSwitcher");
            int switchers = 0;
            Vector3 shift = ctx.Position;
            foreach (Transform sT in Under(ctx, CellProxies.SwitcherName).ToList())
            {
                Component src = sw != null ? sT.GetComponent(sw) : null;
                if (src == null) { ctx.Lines.Add("proxies: " + sT.name + " has no GW2CellSwitcher (not compiled?)"); continue; }
                T[] Arr<T>(string f) { return sw.GetField(f)?.GetValue(src) as T[]; }
                var go = new GameObject(sT.name);
                go.transform.SetParent(ctx.Systems, false);
                Component c = SceneSetup.AddUdonAware(go, sw);
                GameObject[] proxies = Arr<GameObject>("proxies") ?? new GameObject[0];
                SceneSetup.SetField(c, "proxies", proxies.Select(p => p != null && cloned.TryGetValue(p, out GameObject q) ? q : null).ToArray());
                SceneSetup.SetField(c, "rectMin", (Arr<Vector2>("rectMin") ?? new Vector2[0]).Select(v => v + new Vector2(shift.x, shift.z)).ToArray());
                SceneSetup.SetField(c, "rectMax", (Arr<Vector2>("rectMax") ?? new Vector2[0]).Select(v => v + new Vector2(shift.x, shift.z)).ToArray());
                SceneSetup.SetField(c, "cellStart", Arr<int>("cellStart") ?? new int[0]);
                SceneSetup.SetField(c, "renderers", (Arr<Renderer>("renderers") ?? new Renderer[0]).Select(r => Map(ctx, r)).ToArray());
                SceneSetup.SetField(c, "animStart", Arr<int>("animStart") ?? new int[0]);
                SceneSetup.SetField(c, "animators", (Arr<Animator>("animators") ?? new Animator[0]).Select(r => Map(ctx, r)).ToArray());
                SceneSetup.SetField(c, "particleStart", Arr<int>("particleStart") ?? new int[0]);
                SceneSetup.SetField(c, "particles", (Arr<GameObject>("particles") ?? new GameObject[0]).Select(p => MapGo(ctx, p)).ToArray());
                // Rebuilding the component must preserve the complete visibility policy. In particular,
                // farDistance defaults to zero (unlimited proxies), so losing it undoes the outer cutoff.
                foreach (string fieldName in new[] { "nearDistance", "farDistance", "margin", "maxFlips", "checkInterval", "proxiesOn", "particlesOn", "maxChangesPerFrame", "scanCellsPerFrame" })
                {
                    var field = sw.GetField(fieldName);
                    if (field != null) SceneSetup.SetField(c, fieldName, field.GetValue(src));
                }
                SceneSetup.CopyProxyToUdon(c);
                ++switchers;
            }
            ctx.Add("proxy containers carried", containers);
            ctx.Add("cell switchers rebuilt", switchers);
            ctx.Lines.Add("proxies: " + containers + " container(s), " + proxyCount + " tile proxy object(s), " + switchers + " switcher(s); references not in the work copy " +
                          missing + " (dropped props: skipped at runtime), outside the map root " + unmapped);
        }
    }
}
