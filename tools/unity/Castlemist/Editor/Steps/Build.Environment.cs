// castlemist: WorldImporter.Build, the "Environment" step(s), moved here unchanged from WorldImporter.cs
// (exhaustive-importer WP03, 2026-11-19: one file per import step; Build is a partial class).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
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
            // Step 8.
            public void SkyAndLight()
            {
                if (m.Sky != null)
                {
                    string eq = m.Sky.Equirect;
                    if (eq == null)
                    {
                        string dir = Path.GetDirectoryName(m.Sky.Json.Replace('\\', '/')).Replace('\\', '/');
                        eq = (dir.Length > 0 ? dir + "/" : "") + m.Sky.Default + "/baked/equirect.png";
                    }
                    Shader pano = Shader.Find("Skybox/Panoramic");
                    if (pano == null) sum.errors.Add("sky: shader Skybox/Panoramic not found");
                    else if (Exists(eq, "sky equirect"))
                    {
                        EnsureFolder(root + "/Materials");
                        string path = root + "/Materials/Skybox.mat";
                        var skyMat = AssetDatabase.LoadAssetAtPath<Material>(path);
                        if (skyMat == null) { skyMat = new Material(pano) { name = "Skybox" }; AssetDatabase.CreateAsset(skyMat, path); }
                        else skyMat.shader = pano;
                        skyMat.SetTexture("_MainTex", AssetDatabase.LoadAssetAtPath<Texture2D>(P(eq)));
                        if (skyMat.HasProperty("_Mapping")) skyMat.SetFloat("_Mapping", 1f);      // Latitude Longitude
                        if (skyMat.HasProperty("_ImageType")) skyMat.SetFloat("_ImageType", 0f);  // 360 degrees
                        EditorUtility.SetDirty(skyMat);
                        RenderSettings.skybox = skyMat;
                        sum.skybox = 1;
                    }
                }
                else sum.warnings.Add("sky: null in the manifest: no skybox");

                var sunGo = new GameObject("Sun");
                sunGo.transform.SetParent(mapRoot.transform, false);
                Light sun = sunGo.AddComponent<Light>();
                sun.type = LightType.Directional;
                sun.shadows = LightShadows.Soft;
                if (m.Light != null)
                {
                    Vector3 fwd = V(m.Light.SunUnityForward);
                    if (fwd.sqrMagnitude > 1e-12f) sunGo.transform.rotation = Quaternion.LookRotation(fwd.normalized);
                    else sum.warnings.Add("light: sun direction is zero: the light points along +Z");
                    if (fwd.y > 0f) sum.warnings.Add("light: sun.unityForward points up (y = " + fwd.y.ToString("F3") + "): used as given");
                    sun.color = new Color((float)m.Light.SunColor[0], (float)m.Light.SunColor[1], (float)m.Light.SunColor[2]);
                    sun.intensity = (float)m.Light.SunIntensity;  // raw (castlemist's choice, spec D5)
                    RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
                    RenderSettings.ambientLight = new Color((float)m.Light.Ambient[0], (float)m.Light.Ambient[1], (float)m.Light.Ambient[2]);
                    if (!m.Light.Present) sum.warnings.Add("light: the map has no lighting preset: the export's default light is used");
                }
                else
                {
                    sunGo.transform.rotation = Quaternion.Euler(50f, -30f, 0f);
                    sun.color = Color.white;
                    sun.intensity = 1f;
                    sum.warnings.Add("light: null in the manifest: a default white sun is used");
                }
                RenderSettings.sun = sun;
                sum.lights = 1;

                if (m.SpawnUnity != null)
                {
                    var sp = new GameObject("Spawn");
                    sp.transform.SetParent(mapRoot.transform, false);
                    sp.transform.localPosition = V(m.SpawnUnity);
                }
                else sum.warnings.Add("spawn: null in the manifest: no Spawn object");
            }

            // 2026-10-22: fog, ambient, post-processing, light volumes, reflection probes and
            // occlusion from manifest.environment (SceneSetup; each behind its ImportOptions toggle).
            public void Environment(float unityScale)
            {
                SceneSetup.Apply(new SceneSetup.Context { Root = root, M = m, Sum = sum, Opts = opts, UnityScale = unityScale, MapRoot = mapRoot });
                // 2026-10-23: the ambient particle fields (ParticleFields), from the raw manifest.
                try
                {
                    var doc = MiniJson.Parse(File.ReadAllText(root + "/manifest.json")) as Dictionary<string, object>;
                    object env, fields;
                    if (doc != null && doc.TryGetValue("environment", out env) && env is Dictionary<string, object> e &&
                        e.TryGetValue("particleFields", out fields) && fields is List<object> list && list.Count > 0)
                        sum.particleFields = ParticleFields.Build(mapRoot, list,
                            f => f.TryGetValue("texture", out object t) && t is string s ? P(s) : null,
                            root + "/Materials/ParticleFields", unityScale, sum.warnings,
                            e.TryGetValue("particleFieldCutouts", out object cuts) ? cuts as List<object> : null,
                            m.Water != null && m.Water.Plane ? (float)m.Water.Z : 1e9f);
                }
                catch (Exception ex) { sum.warnings.Add("particle fields: " + ex.Message); }
                Clouds(mapRoot, unityScale);
            }

            /// 2026-10-25: the cloud layers (GW2Clouds) and the texture sky cards (GW2SkyCards), from the
            /// raw manifest; also a refresh step.
            public void Clouds(GameObject mapRoot, float unityScale)
            {
                try
                {
                    var doc = MiniJson.Parse(File.ReadAllText(root + "/manifest.json")) as Dictionary<string, object>;
                    object env;
                    if (doc != null && doc.TryGetValue("environment", out env) && env is Dictionary<string, object> e)
                    {
                        sum.clouds = GW2Clouds.Build(mapRoot, e, P, root + "/Materials/Clouds", unityScale,
                                                     m.SpawnUnity != null ? m.SpawnUnity[1] : 0, sum.warnings);
                        sum.skyCards = GW2SkyCards.Build(mapRoot, e, P, root + "/Materials/SkyCards", unityScale, sum.warnings);
                        sum.stars = GW2Stars.Build(mapRoot, doc, P, root + "/Materials/Stars", unityScale, sum.warnings);
                    }
                }
                catch (Exception ex) { sum.warnings.Add("clouds / sky cards: " + ex.Message); }
            }

            // Step 9.
            public void Probe()
            {
                if (m.FrameProbe == null) { sum.warnings.Add("frameProbe: null in the manifest: frame not checked"); return; }
                if (m.FrameProbe.Fbx == null) { sum.warnings.Add("frameProbe: no .fbx (run gw2dat_cli world-fbx --dir <folder>, or castlemist_world.py --to-fbx <folder>): frame not checked"); return; }
                if (!Exists(m.FrameProbe.Fbx, "frame probe")) return;
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(P(m.FrameProbe.Fbx));
                if (asset == null) { sum.errors.Add(P(m.FrameProbe.Fbx) + ": no GameObject"); return; }
                var probe = (GameObject)Object.Instantiate(asset);
                probe.name = "FrameProbe";
                probe.transform.SetParent(mapRoot.transform, false);
                probe.transform.localPosition = V(m.FrameProbe.Unity);
                string line;
                sum.probeOk = FrameProbe.Check(probe, out line);
                sum.probeLine = line;
                if (!sum.probeOk) sum.errors.Add("frame probe failed (fix castlemist_world.py's FBX axes or bakeAxisConversion): " + line.Split('\n')[0]);
                probe.tag = "EditorOnly";
                probe.SetActive(false);
            }
        }
    }
}
