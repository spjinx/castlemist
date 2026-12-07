// castlemist: homestead decoration layouts as switchable layers over a homestead map export (2026-11-10).
// A layout is the game's own Decorations export XML (Hearth's Glow > Decorations > Export, or a
// gw2.homes download). `gw2dat_cli world-export --file-id <map> --homestead <layout.xml> --homestead-only
// --homestead-name "<name>" --cmap <content_map.bin> --out-dir <folder>` writes it as a layer folder
// (its decorations only, with homestead.json). ImportLayer places that folder into the OPEN base map
// scene as "GW2 Homesteads/Homestead: <name>", with mesh colliders (the export has no decoration
// collision: approximated from each prop's coarsest LOD). RebuildSwitch makes "GW2 Homestead Switch":
// one Runtime/GW2MapLayer per layout, driven by a synced Runtime/GW2Festival ("Empty plot" = none),
// so only one layout shows at a time; GW2MenuLook adds GM buttons for it ("Homestead"). Rerunning an
// import of the same name replaces it.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class HomesteadLayers
    {
        public const string GroupName = "GW2 Homesteads";
        public const string SwitchName = "GW2 Homestead Switch";
        public const string Prefix = "Homestead: ";
        public const string EmptyName = "Empty plot";

        [MenuItem("Castlemist/Homestead Layers/Import Layer Into Open Scene...")]
        static void ImportMenu()
        {
            string abs = EditorUtility.OpenFolderPanel("Homestead layer export folder (has homestead.json)", Application.dataPath, "");
            if (string.IsNullOrEmpty(abs)) return;
            string rel = ToAssetPath(abs);
            if (rel == null) { EditorUtility.DisplayDialog("Castlemist", "The folder must be inside this project's Assets.", "OK"); return; }
            Debug.Log("CASTLEMIST " + Import(rel, 0.0254f, "Castlemist"));
        }

        [MenuItem("Castlemist/Homestead Layers/Rebuild Switch")]
        static void RebuildMenu() { Debug.Log("CASTLEMIST " + RebuildSwitch(1)); }

        /// 2026-11-10: the open map's lit windows fixed in place: the models whose materials.json has a
        /// "windowglow" layer get their materials rebuilt (CastlemistMaterials.WindowGlow), then every lit
        /// window material in the scene (map and homestead layers) joins the GW2DayNight cycle. A homestead
        /// layer's own materials are rebuilt by importing that layer again (Import replaces it).
        [MenuItem("Castlemist/Window Glow: Fix Open Scene In Place")]
        static void WindowGlowMenu() { Debug.Log("CASTLEMIST " + FixWindowGlows()); }

        public static string FixWindowGlows()
        {
            var scene = EditorSceneManager.GetActiveScene();
            string root = Path.GetDirectoryName(scene.path).Replace('\\', '/');
            var ids = new List<long>();
            string models = root + "/models";
            if (Directory.Exists(models))
                foreach (string dir in Directory.GetDirectories(models))
                {
                    string mj = Path.Combine(dir, "materials.json");
                    if (File.Exists(mj) && File.ReadAllText(mj).Contains("\"windowglow\"") && long.TryParse(Path.GetFileName(dir), out long id)) ids.Add(id);
                }
            string rebuilt = "no window-glow models in " + root;
            if (ids.Count > 0)
            {
                ImportSummary sum = WorldImporter.RefreshMaterials(ids.ToArray());
                rebuilt = ids.Count + " window-glow model(s) rebuilt (" + string.Join(", ", ids) + ")" + (sum.errors.Count > 0 ? ", errors: " + string.Join("; ", sum.errors.Take(3)) : "");
            }
            Component dn = DayNight.FindInScene(scene);
            if (dn == null) return "window glow: " + rebuilt + "; no GW2DayNight in the scene: day glow only";
            int added = DayNight.AddWindowGlows(dn, scene.GetRootGameObjects());
            EditorSceneManager.MarkSceneDirty(scene);
            return "window glow: " + rebuilt + "; " + added + " material(s) added to the day/night cycle";
        }

        static string ToAssetPath(string abs)
        {
            string a = abs.Replace('\\', '/'), data = Application.dataPath.Replace('\\', '/');
            if (!a.StartsWith(data, StringComparison.OrdinalIgnoreCase)) return null;
            return "Assets" + a.Substring(data.Length);
        }

        /// The layer folder (an Assets path) placed into the open scene; a one-line report.
        /// @p shader: "Castlemist" or "Poiyomi" (ImportOptions.shader), as the base map was imported.
        public static string Import(string assetFolder, float unityScale, string shader)
        {
            string root = assetFolder.Replace('\\', '/').TrimEnd('/');
            string hjPath = root + "/homestead.json";
            if (!File.Exists(hjPath)) return "homestead: " + hjPath + " missing (export with --homestead ... --homestead-only)";
            var hj = MiniJson.Parse(File.ReadAllText(hjPath)) as Dictionary<string, object>;
            if (hj == null) return "homestead: " + hjPath + " is not a JSON object";
            string name = hj.TryGetValue("name", out object n) && n is string s && s.Length > 0 ? s : Path.GetFileName(root);
            long mapFileId = hj.TryGetValue("mapFileId", out object mf) ? Convert.ToInt64(mf) : 0;
            if (hj.TryGetValue("layerOnly", out object lo) && lo is bool b && !b)
                return "homestead: " + root + " is a full map export (no --homestead-only); import it with Import World instead";

            GameObject group = Group(mapFileId, unityScale, out Transform baseRoot);
            Transform old = group.transform.Find(Prefix + name);
            if (old != null) UnityEngine.Object.DestroyImmediate(old.gameObject);

            var opts = new ImportOptions();
            opts.shader = shader == "Poiyomi" ? ShaderMode.Poiyomi : ShaderMode.Castlemist;
            var sum = new ImportSummary();
            GameObject layer = WorldImporter.ImportLayer(root, unityScale, opts, Prefix + name, sum);
            if (layer == null) return "homestead: the import made no root (" + string.Join("; ", sum.errors) + ")";
            layer.transform.SetParent(group.transform, false);
            if (baseRoot != null) layer.transform.localScale = baseRoot.localScale;

            int colliders = AddColliders(layer, out long colliderTris);
            int unoccluding = NotOccluders(layer);
            int glows = DayNight.AddWindowGlows(DayNight.FindInScene(layer.scene), layer);   // lit windows: day / night glow
            string sw = RebuildSwitch(1);
            EditorSceneManager.MarkSceneDirty(layer.scene);
            return "homestead '" + name + "': " + sum.instances + " decorations, " + sum.prefabs + " prefabs, " + colliders +
                   " mesh colliders (" + colliderTris + " triangles, coarsest LODs), " + unoccluding + " no longer occluders, " + glows + " lit window material(s) on the day/night cycle; " +
                   (baseRoot != null ? "aligned to " + baseRoot.name : "NO base map root GW2_" + mapFileId + " in the scene: placed at the origin") +
                   "; " + sw + (sum.errors.Count > 0 ? "; errors: " + string.Join("; ", sum.errors.Take(5)) : "");
        }

        /// "GW2 Homesteads" at the scene root, on the base map root's position and rotation (scale 1).
        static GameObject Group(long mapFileId, float unityScale, out Transform baseRoot)
        {
            var scene = EditorSceneManager.GetActiveScene();
            GameObject g = scene.GetRootGameObjects().FirstOrDefault(o => o.name == GroupName);
            GameObject bm = scene.GetRootGameObjects().FirstOrDefault(o => o.name == "GW2_" + mapFileId);
            baseRoot = bm != null ? bm.transform : null;
            if (g == null) g = new GameObject(GroupName);
            if (baseRoot != null) { g.transform.SetPositionAndRotation(baseRoot.position, baseRoot.rotation); }
            g.transform.localScale = Vector3.one;
            return g;
        }

        /// A MeshCollider on each prop's coarsest LOD renderers (every MeshRenderer when it has no LODGroup).
        static int AddColliders(GameObject layer, out long tris)
        {
            tris = 0;
            int made = 0;
            foreach (Transform props in layer.GetComponentsInChildren<Transform>(true).Where(t => t.name == "Props").ToList())
                foreach (Transform inst in props)
                {
                    var renderers = new List<Renderer>();
                    LODGroup lg = inst.GetComponentInChildren<LODGroup>(true);
                    if (lg != null)
                    {
                        LOD[] lods = lg.GetLODs();
                        for (int k = lods.Length - 1; k >= 0 && renderers.Count == 0; --k)
                            renderers.AddRange(lods[k].renderers.Where(r => r is MeshRenderer));
                    }
                    if (renderers.Count == 0) renderers.AddRange(inst.GetComponentsInChildren<MeshRenderer>(true));
                    foreach (Renderer r in renderers)
                    {
                        MeshFilter mf = r.GetComponent<MeshFilter>();
                        if (mf == null || mf.sharedMesh == null || r.GetComponent<Collider>() != null) continue;
                        var mc = r.gameObject.AddComponent<MeshCollider>();
                        mc.sharedMesh = mf.sharedMesh;
                        tris += mf.sharedMesh.triangles.LongLength / 3;
                        ++made;
                    }
                }
            return made;
        }

        /// Switched layers must not occlude: hidden, they would still cull what is behind them after a bake.
        static int NotOccluders(GameObject layer)
        {
            int n = 0;
            foreach (Transform t in layer.GetComponentsInChildren<Transform>(true))
            {
                StaticEditorFlags f = GameObjectUtility.GetStaticEditorFlags(t.gameObject);
                if ((f & StaticEditorFlags.OccluderStatic) == 0) continue;
                GameObjectUtility.SetStaticEditorFlags(t.gameObject, f & ~StaticEditorFlags.OccluderStatic);
                ++n;
            }
            return n;
        }

        /// 2026-11-12 (the user: "add the library, apothecary and cottage to skywatch refuge tabs as their own buildings"):
        /// the layouts named by @p joiners (name contains) shown by @p tab's switch tab instead of their own (each stays its own
        /// object to move); the switch is rebuilt keeping its current tab. Rerun the GMMenu tool for the menu row.
        public static string JoinTab(string tab, params string[] joiners)
        {
            Type lt = SceneSetup.FindType("Castlemist.GW2MapLayer"), ft = SceneSetup.FindType("Castlemist.GW2Festival");
            GameObject group = EditorSceneManager.GetActiveScene().GetRootGameObjects().FirstOrDefault(o => o.name == GroupName);
            Transform sw = group != null ? group.transform.Find(SwitchName) : null;
            if (sw == null || lt == null || ft == null) return "join tab: no homestead switch";
            var layouts = group.transform.Cast<Transform>().Where(t => t.name.StartsWith(Prefix)).Select(t => t.gameObject).ToList();
            GameObject host = layouts.FirstOrDefault(o => o.name.Contains(tab));
            if (host == null) return "join tab: no layout named like " + tab;
            var join = layouts.Where(o => o != host && joiners.Any(j => o.name.Contains(j))).ToList();
            Component hostLayer = null;
            foreach (Component c in sw.GetComponentsInChildren(lt, true))
            {
                var objs = (lt.GetField("objects").GetValue(c) as GameObject[]) ?? new GameObject[0];
                if (objs.Contains(host)) hostLayer = c;
                var rest = objs.Where(o => !join.Contains(o)).ToArray();
                if (rest.Length != objs.Length) lt.GetField("objects").SetValue(c, rest);
            }
            if (hostLayer == null) return "join tab: " + host.name + " has no tab";
            var hostObjs = ((lt.GetField("objects").GetValue(hostLayer) as GameObject[]) ?? new GameObject[0]).Concat(join).Distinct().ToArray();
            lt.GetField("objects").SetValue(hostLayer, hostObjs);
            // the tab shown now, by name, survives the rebuild
            Component fest = sw.GetComponent(ft);
            string[] names = ft.GetField("names").GetValue(fest) as string[];
            int cur = (int)ft.GetField("current").GetValue(fest);
            string curName = names != null && cur < names.Length ? names[cur] : null;
            var tabs = layouts.Where(o => !join.Contains(o)).Select(o => o.name.Substring(Prefix.Length)).ToList();
            int idx = curName != null && tabs.Contains(curName) ? tabs.IndexOf(curName) + 1 : tabs.IndexOf(host.name.Substring(Prefix.Length)) + 1;
            return "join tab: " + string.Join(", ", join.Select(o => o.name.Substring(Prefix.Length))) + " -> " + host.name.Substring(Prefix.Length) + " | " + RebuildSwitch(idx);
        }

        /// "GW2 Homesteads/GW2 Homestead Switch" over every "Homestead: *" layer: GW2MapLayers driven by a
        /// GW2Festival named Empty plot + the layouts. @p current: the one shown at start (0 = none).
        public static string RebuildSwitch(int current)
        {
            var made = new List<string>();
            if (!Demolishables.EnsurePrograms(made)) return "switch: UdonSharp is not in this project";
            if (made.Count > 0) return "switch: UdonSharp program assets made: run Rebuild Switch again once UdonSharp has compiled";
            Type ft = SceneSetup.FindType("Castlemist.GW2Festival"), lt = SceneSetup.FindType("Castlemist.GW2MapLayer");
            if (ft == null || lt == null) return "switch: GW2Festival / GW2MapLayer not compiled yet (run Rebuild Switch again)";
            GameObject group = EditorSceneManager.GetActiveScene().GetRootGameObjects().FirstOrDefault(o => o.name == GroupName);
            if (group == null) return "switch: no " + GroupName + " in the scene";
            Transform oldSw = group.transform.Find(SwitchName);
            // 2026-11-12: a tab may show several layouts (JoinTab); the old switch's groupings are kept
            var tabOf = new Dictionary<GameObject, GameObject>();
            if (oldSw != null)
                foreach (Component c in oldSw.GetComponentsInChildren(lt, true))
                    if (lt.GetField("objects")?.GetValue(c) is GameObject[] objs && objs.Length > 0 && objs[0] != null)
                        foreach (GameObject o in objs) if (o != null && o != objs[0]) tabOf[o] = objs[0];
            if (oldSw != null) UnityEngine.Object.DestroyImmediate(oldSw.gameObject);
            var all = new List<GameObject>();
            foreach (Transform t in group.transform) if (t.name.StartsWith(Prefix)) all.Add(t.gameObject);
            var layouts = all.Where(o => !tabOf.ContainsKey(o) || !all.Contains(tabOf[o])).ToList();
            if (layouts.Count == 0) return "switch: no layouts";
            if (layouts.Count > 7) Debug.LogWarning("CASTLEMIST homestead switch: " + layouts.Count + " tabs; the menu buttons reach the first 7");
            current = Mathf.Clamp(current, 0, layouts.Count);

            var sw = new GameObject(SwitchName);
            sw.transform.SetParent(group.transform, false);
            var names = new List<string> { EmptyName };
            var comps = new List<Component>();
            var of = new List<int>();
            for (int k = 0; k < layouts.Count; ++k)
            {
                string nm = layouts[k].name.Substring(Prefix.Length);
                names.Add(nm);
                var go = new GameObject(nm);
                go.transform.SetParent(sw.transform, false);
                Component c = SceneSetup.AddUdonAware(go, lt);
                GameObject[] objs = new[] { layouts[k] }.Concat(all.Where(o => tabOf.TryGetValue(o, out GameObject t) && t == layouts[k])).ToArray();
                SceneSetup.SetField(c, "objects", objs);
                SceneSetup.SetField(c, "on", k + 1 == current);
                foreach (GameObject o in objs) o.SetActive(k + 1 == current);
                comps.Add(c);
                of.Add(k + 1);
            }
            Array arr = Array.CreateInstance(lt, comps.Count);
            for (int k = 0; k < comps.Count; ++k) arr.SetValue(comps[k], k);
            foreach (Component c in comps) { SceneSetup.SetField(c, "others", arr); SceneSetup.CopyProxyToUdon(c); }
            Component fest = SceneSetup.AddUdonAware(sw, ft);
            SceneSetup.SetField(fest, "names", names.ToArray());
            SceneSetup.SetField(fest, "layers", arr);
            SceneSetup.SetField(fest, "festivalOf", of.ToArray());
            SceneSetup.SetField(fest, "current", current);
            SceneSetup.CopyProxyToUdon(fest);
            EditorSceneManager.MarkSceneDirty(group.scene);
            return "switch: " + string.Join(", ", names) + " (start: " + names[current] + "; GMMenu > Options > Homestead after rerunning the GMMenu tool)";
        }
    }
}
