// castlemist: WorldImporter.Build, the "Lights" step(s), moved here unchanged from WorldImporter.cs
// (exhaustive-importer WP03, 2026-11-19: one file per import step; Build is a partial class).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        sealed partial class Build
        {
            /// 2026-10-25: the map's lght lights and each prop's effect lights (GW2Lights).
            public void Lights(GameObject mapRoot, float unityScale)
            {
                sum.mapLights = GW2Lights.MapLights(mapRoot, m, unityScale, sum.warnings);
                foreach (WorldManifest.CellEntry c in m.Cells)
                {
                    Transform props = mapRoot.transform.Find("Cell_" + c.Id + "/Props");
                    if (props == null) continue;
                    foreach (WorldManifest.InstanceEntry i in c.Instances)
                    {
                        if (i.Model < 0 || i.Model >= m.Models.Count) continue;
                        WorldManifest.ModelEntry e = m.Models[i.Model];
                        if (e.Materials == null) continue;
                        Transform inst = props.Find(e.FileId + "_" + i.Prop);
                        if (inst == null) continue;
                        string sidecar = ParticleEffects.SidecarFor(Path.GetDirectoryName(P(e.Materials)).Replace('\\', '/'), e.AssetId);
                        sum.modelLights += GW2Lights.ModelLights(inst.gameObject, sidecar);
                    }
                }
                LightReport();
            }

            /// WP10 (2026-11-20): every import and refresh ends with lit map lights and no bake: the Lights become VRC Light
            /// Volumes point lights with the streamer (GW2Realtime), after the layers step has grouped them. EditorPrefs
            /// "Castlemist.ImportWorld.Lights" = "Baked" keeps plain Unity lights (for a bake); "Auto" (the default) converts
            /// when the project has Light Volumes 3.x and the compiled GW2Streamer, else says why it did not.
            public void RealtimeLights(GameObject mapRoot)
            {
                List<string> lines = sum.report.Section("lights");
                string mode = EditorPrefs.GetString("Castlemist.ImportWorld.Lights", "Auto");
                if (mode == "Baked") { lines.Add("realtime lights: off (Castlemist.ImportWorld.Lights = Baked): Unity lights kept for a bake"); return; }
                if (!GW2Realtime.Available())
                {
                    string why = "realtime lights: not converted (needs VRC Light Volumes 3.x and the compiled GW2Streamer; refresh again once UdonSharp has compiled)";
                    lines.Add(why); sum.warnings.Add(why); return;
                }
                string r = GW2Realtime.Apply(root);
                lines.Add(r);
                if (r.StartsWith("realtime lights: no", StringComparison.Ordinal) || r.Contains("not compiled") || r.Contains("not a castlemist")) { sum.warnings.Add(r); return; }
                lines.Add(Flicker(mapRoot));
                lines.Add(Receivers(mapRoot));
            }

            /// WP10 step 7: renderers within reach of a converted map light whose shader cannot take VRC Light Volumes point
            /// lights (no property naming LightVolume: Standard, MicroSplat, most particles ...): they stay unlit by them.
            /// Counted per shader, on a 32 m grid (no lights x renderers loop).
            public string Receivers(GameObject mapRoot)
            {
                Transform lightsRoot = mapRoot != null ? mapRoot.transform.Find(GW2Lights.MapLightsName) : null;
                if (lightsRoot == null) return "receivers: no map lights";
                const float G = 32f;
                var grid = new Dictionary<Vector2Int, List<Light>>();
                Light[] allLights = lightsRoot.GetComponentsInChildren<Light>(true);
                foreach (Light l in allLights)
                {
                    float r = l.range;
                    Vector3 p = l.transform.position;
                    for (int x = Mathf.FloorToInt((p.x - r) / G); x <= Mathf.FloorToInt((p.x + r) / G); ++x)
                        for (int z = Mathf.FloorToInt((p.z - r) / G); z <= Mathf.FloorToInt((p.z + r) / G); ++z)
                        {
                            var k = new Vector2Int(x, z);
                            if (!grid.TryGetValue(k, out var list)) grid[k] = list = new List<Light>();
                            list.Add(l);
                        }
                }
                var supports = new Dictionary<Shader, bool>();
                bool Supports(Shader sh)
                {
                    if (sh == null) return true;
                    if (supports.TryGetValue(sh, out bool v)) return v;
                    v = false;
                    for (int i = 0; i < sh.GetPropertyCount() && !v; ++i) v = sh.GetPropertyName(i).IndexOf("LightVolume", StringComparison.OrdinalIgnoreCase) >= 0;
                    return supports[sh] = v;
                }
                var miss = new SortedDictionary<string, int>(StringComparer.Ordinal);
                int unlit = 0, renderers = 0;
                foreach (Renderer rd in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                {
                    bool any = false;   // the shader test first: most renderers are on GW2 shaders, which take them
                    foreach (Material mt in rd.sharedMaterials) if (mt != null && !Supports(mt.shader)) { any = true; break; }
                    if (!any) continue;
                    Bounds b = rd.bounds;
                    bool reached = false;
                    long span = (long)(Mathf.FloorToInt(b.max.x / G) - Mathf.FloorToInt(b.min.x / G) + 1) * (Mathf.FloorToInt(b.max.z / G) - Mathf.FloorToInt(b.min.z / G) + 1);
                    if (span > allLights.Length)   // a km-wide renderer (cell proxies, backdrops): the lights directly
                        foreach (Light l in allLights) { if (b.SqrDistance(l.transform.position) <= l.range * l.range) { reached = true; break; } }
                    else
                    for (int x = Mathf.FloorToInt(b.min.x / G); x <= Mathf.FloorToInt(b.max.x / G) && !reached; ++x)
                        for (int z = Mathf.FloorToInt(b.min.z / G); z <= Mathf.FloorToInt(b.max.z / G) && !reached; ++z)
                            if (grid.TryGetValue(new Vector2Int(x, z), out var ls))
                                foreach (Light l in ls)
                                    if (b.SqrDistance(l.transform.position) <= l.range * l.range) { reached = true; break; }
                    if (!reached) continue;
                    ++renderers;
                    foreach (Material mt in rd.sharedMaterials)
                    {
                        if (mt == null || Supports(mt.shader)) continue;
                        string key = mt.shader.name + (rd is ParticleSystemRenderer ? " (particles)" : "");
                        miss[key] = (miss.TryGetValue(key, out int n) ? n : 0) + 1;
                        ++unlit;
                    }
                }
                if (miss.Count == 0) return "receivers: every renderer in reach of a map light takes Light Volumes point lights";
                return "receivers: " + renderers + " renderer(s) in reach of a map light, " + unlit + " material slot(s), on shaders without Light Volumes (unlit by them): " +
                       string.Join(", ", miss.OrderByDescending(kv => kv.Value).Take(8).Select(kv => kv.Key + " " + kv.Value)) +
                       (miss.Count > 8 ? " and " + (miss.Count - 8) + " more" : "");
            }

            public const string FlickerName = "GW2 Light Flicker";

            /// WP10 step 5: the placed map lights whose curve flickers (MapLight.Flickers), as one GW2LightFlicker under the
            /// environment root, by their manifest names (GW2Lights.Names). Their base intensity is the point light's own.
            string Flicker(GameObject mapRoot)
            {
                GameObject env = ImmersiveLighting.EnvRoot();
                if (env != null) { Transform old = env.transform.Find(FlickerName); if (old != null) Object.DestroyImmediate(old.gameObject); }
                Transform lightsRoot = mapRoot != null ? mapRoot.transform.Find(GW2Lights.MapLightsName) : null;
                if (lightsRoot == null || env == null) return "flicker: no map lights or environment root";
                Type ft = SceneSetup.FindType("Castlemist.GW2LightFlicker"), pt = SceneSetup.FindType("VRCLightVolumes.PointLightVolumeInstance");
                if (ft == null || pt == null) return "flicker: GW2LightFlicker is not compiled yet (refresh again once UdonSharp has compiled)";
                var byName = new Dictionary<string, Transform>(StringComparer.Ordinal);
                foreach (Transform t in lightsRoot.GetComponentsInChildren<Transform>(true)) if (!byName.ContainsKey(t.name)) byName[t.name] = t;
                var gos = new List<GameObject>(); var bi = new List<float>(); var no = new List<float>(); var gu = new List<float>();
                var fr = new List<float>(); var am = new List<float>(); var se = new List<float>();
                // 2026-12-29: with strengths the game's own curve (GW2LightMath); an older export keeps the made-up one.
                bool real = m.HasLightStrength;
                var cu = new List<int>(); var st = new List<float>(); var me = new List<float>(); var ph = new List<float>(); var of = new List<float>();
                FieldInfo inten = pt.GetField("Intensity");
                foreach (KeyValuePair<int, string> kv in GW2Lights.Names(m))
                {
                    WorldManifest.MapLight l = m.MapLights[kv.Key];
                    if (!l.Flickers || !byName.TryGetValue(kv.Value, out Transform t)) continue;
                    Component p = t.GetComponent(pt);
                    if (p == null || inten == null) continue;
                    gos.Add(t.gameObject);
                    bi.Add((float)inten.GetValue(p));
                    no.Add((float)l.CurveNoise); gu.Add((float)l.CurveGust); fr.Add((float)l.CurveGustFreq); am.Add((float)l.CurveAmplitude);
                    se.Add(Mathf.Repeat(t.position.x * 0.137f + t.position.z * 0.311f, 97f));
                    if (!real) continue;
                    cu.Add(GW2LightMath.Wanders(l.CurveType) ? -1 : GW2LightMath.CurveIndex(l.CurveType));
                    st.Add((float)l.Intensity); me.Add((float)l.Strength); ph.Add((float)l.CurvePhase); of.Add((float)l.CurveOffset);
                }
                if (gos.Count == 0) return "flicker: no placed light flickers";
                var go = new GameObject(FlickerName);
                go.transform.SetParent(env.transform, false);
                Component c = SceneSetup.AddUdonAware(go, ft);
                SceneSetup.SetField(c, "lights", gos.ToArray());
                SceneSetup.SetField(c, "baseIntensity", bi.ToArray()); SceneSetup.SetField(c, "noise", no.ToArray());
                SceneSetup.SetField(c, "gust", gu.ToArray()); SceneSetup.SetField(c, "freq", fr.ToArray());
                SceneSetup.SetField(c, "amplitude", am.ToArray()); SceneSetup.SetField(c, "seed", se.ToArray());
                if (real)
                {
                    SceneSetup.SetField(c, "curve", cu.ToArray()); SceneSetup.SetField(c, "stored", st.ToArray()); SceneSetup.SetField(c, "mean", me.ToArray());
                    SceneSetup.SetField(c, "phase", ph.ToArray()); SceneSetup.SetField(c, "offset", of.ToArray()); SceneSetup.SetField(c, "table", GW2LightMath.Table());
                }
                SceneSetup.CopyProxyToUdon(c);
                return "flicker: " + gos.Count + " light(s) driven by " + FlickerName + (real ? " (the game's curves" : " (curve mapping UNPROVEN") + "; at most 24 per 30 Hz tick, within 80 m)";
            }

            /// WP10 (2026-11-20): what the map's lght holds against what was placed: twins, subtractive and zero lights,
            /// flickering curves, the portal / volume records nobody places, layered lights,
            /// and lights outside the map's cells (counted only: no light is dropped on this test).
            void LightReport()
            {
                List<string> lines = sum.report.Section("lights");
                Dictionary<int, string> names = GW2Lights.Names(m);
                int subtractive = m.MapLights.Count(l => l.Intensity < 0);
                int zero = m.MapLights.Count(l => !(l.Intensity < 0) && (!(l.Intensity > 0) || l.Far <= 0));
                int twins = m.MapLights.Count - names.Count - subtractive - zero;
                int flicker = names.Keys.Count(i => m.MapLights[i].Flickers);
                int layered = names.Keys.Count(i => GW2Lights.RealLayers(m.MapLights[i].Layers).Length > 0);
                double[] bounds = GW2Lights.MapBounds(m);
                int outside = names.Keys.Count(i => GW2Lights.OutOfBounds(m.MapLights[i], bounds));
                string held = m.HasLightStrength
                    ? m.MapLights.Count(l => l.State == 0) + " in the map (" + m.MapLights.Count + " records, two states of a light), " + names.Count + " shine by " +
                      (DayNight.NightByDefault.Contains(m.MapFileId) ? "night" : "day")
                    : m.MapLights.Count + " stored, " + names.Count + " named (" + twins + " twin(s), " + subtractive + " subtractive, " + zero + " zero)";
                lines.Add("map lights: " + held + ", " + layered + " on layers, " + sum.modelLights + " prop effect light(s)");
                if (flicker > 0) lines.Add("flicker: " + flicker + " placed light(s) have a flickering curve; steady unless GW2LightFlicker drives them (the realtime lights step below)");
                if (m.PortalLights + m.VolumeLights > 0)
                {
                    lines.Add("not placed: " + m.PortalLights + " portal light(s), " + m.VolumeLights + " volume light(s) (no Unity counterpart yet)");
                    sum.warnings.Add("lights: " + (m.PortalLights + m.VolumeLights) + " portal / volume light record(s) not placed");
                }
                if (outside > 0) lines.Add("out of bounds: " + outside + " light(s) whose reach ends before the map's cells, not placed");
            }
        }
    }
}
