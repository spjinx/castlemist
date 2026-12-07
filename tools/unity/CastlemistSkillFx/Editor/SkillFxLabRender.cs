// castlemist skill effects: frame-by-frame renders of one effect for the parity loop (2026-11-05).
//
// Batch: -executeMethod Castlemist.SkillFx.SkillFxLabRender.Batch -fxPrefab <Assets/...prefab>
//        -fxOut <dir> [-fxTimes 0.25,0.5,1,2,3] [-fxDistance 3] [-fxHeight 1.3] [-fxYaw 0]
// The prefab is placed at the origin and stepped at 60 Hz from t = 0: every Animator plays its
// controller's states in order (an "intro+loop" sequence: each state until its clip ends, the last
// one looping), sampled with AnimationMode (bones and the material curves of the constAnims), and
// every particle system is simulated by the same steps. At each time a 960 x 720 PNG is written,
// from a camera fDistance in front of the effect looking at fHeight, with a depth texture (the soft
// fades). Unity's graphics device is needed: no -nographics.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist.SkillFx
{
    public static class SkillFxLabRender
    {
        const float Dt = 1f / 60f;

        public static void Batch()
        {
            string[] a = Environment.GetCommandLineArgs();
            string Arg(string n, string d) { int i = Array.IndexOf(a, n); return i >= 0 && i + 1 < a.Length ? a[i + 1] : d; }
            float F(string n, float d) { return float.Parse(Arg(n, d.ToString(CultureInfo.InvariantCulture)), CultureInfo.InvariantCulture); }
            var times = Arg("-fxTimes", "0.25,0.5,1,2,3").Split(',').Select(x => float.Parse(x, CultureInfo.InvariantCulture)).ToArray();
            // -fxPrefabs a.prefab;b.prefab: each into <fxOut>/<prefab file's leading id>, one launch
            string many = Arg("-fxPrefabs", null);
            string[] prefabs = many != null ? many.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries) : new[] { Arg("-fxPrefab", null) };
            foreach (string p in prefabs)
            {
                string outDir = Arg("-fxOut", "FxLab");
                if (many != null) outDir = Path.Combine(outDir, Path.GetFileNameWithoutExtension(p).Split('-')[0]);
                string log = Render(p, outDir, times, F("-fxDistance", 3f), F("-fxHeight", 1.3f), F("-fxYaw", 0f), F("-fxCamUp", 0.25f));
                Debug.Log("CASTLEMIST fxlab: " + p + ": " + log);
            }
        }

        /// Renders @p prefab at @p times (seconds); returns a summary line per frame.
        public static string Render(string prefab, string outDir, float[] times, float distance, float height, float yaw, float camUp = 0.25f)
        {
            var asset = AssetDatabase.LoadAssetAtPath<GameObject>(prefab);
            if (asset == null) return prefab + ": not found";
            Directory.CreateDirectory(outDir);
            var root = new GameObject("__CM_FxLab");
            var lines = new List<string>();
            try
            {
                var inst = (GameObject)PrefabUtility.InstantiatePrefab(asset);
                inst.transform.SetParent(root.transform, false);
                // FXLAB_SCALE (2026-11-07): an Effects/<model>.prefab is in GW2 units and fitted under the skill root's UnityScale
                // (SkillFxImporter: Skills/<id>.prefab localScale = UnityScale); rendered bare it is ~39x too large
                string fxs = Environment.GetEnvironmentVariable("FXLAB_SCALE");
                if (!string.IsNullOrEmpty(fxs)) inst.transform.localScale = Vector3.one * float.Parse(fxs, System.Globalization.CultureInfo.InvariantCulture);
                // FXLAB_HIDE=a,b: renderers whose path holds any of these are left out (which layer draws what)
                string hide = Environment.GetEnvironmentVariable("FXLAB_HIDE");
                if (!string.IsNullOrEmpty(hide))
                    foreach (Renderer hr in inst.GetComponentsInChildren<Renderer>(true))
                    {
                        string hp = hr.name;
                        for (Transform ht = hr.transform.parent; ht != null; ht = ht.parent) hp = ht.name + "/" + hp;
                        if (hide.Split(',').Any(h => h.Length > 0 && hp.Contains(h))) hr.enabled = false;
                    }
                if (Array.IndexOf(Environment.GetCommandLineArgs(), "-fxFigure") >= 0)
                {
                    // a 1.8 m stand-in figure at the origin, facing +Z (VRChat's forward)
                    var fig = GameObject.CreatePrimitive(PrimitiveType.Capsule);
                    fig.transform.SetParent(root.transform, false);
                    fig.transform.localPosition = new Vector3(0, 0.9f, 0);
                    fig.transform.localScale = new Vector3(0.45f, 0.9f, 0.3f);
                    var nose = GameObject.CreatePrimitive(PrimitiveType.Cube);
                    nose.transform.SetParent(root.transform, false);
                    nose.transform.localPosition = new Vector3(0, 1.6f, 0.2f);
                    nose.transform.localScale = new Vector3(0.1f, 0.1f, 0.2f);
                    // FXLAB_SUN=1: a directional light (lit models: summoned gadgets, the turret, the vines)
                    if (Environment.GetEnvironmentVariable("FXLAB_SUN") == "1")
                    {
                        var sun = new GameObject("sun").AddComponent<Light>();
                        sun.transform.SetParent(root.transform, false);
                        sun.type = LightType.Directional;
                        sun.intensity = 1.1f;
                        sun.transform.rotation = Quaternion.Euler(50f, -30f, 0f);
                        RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
                        RenderSettings.ambientLight = new Color(0.45f, 0.45f, 0.5f);
                    }
                    var floor = GameObject.CreatePrimitive(PrimitiveType.Plane);
                    floor.transform.SetParent(root.transform, false);
                    // FXLAB_FLOOR=r,g,b: an unlit ground of that colour (additive effects read against the
                    // game's sand, not black)
                    string fc = Environment.GetEnvironmentVariable("FXLAB_FLOOR");
                    if (!string.IsNullOrEmpty(fc))
                    {
                        float[] c = fc.Split(',').Select(x => float.Parse(x, CultureInfo.InvariantCulture)).ToArray();
                        // Standard, black albedo, the colour as emission: unlit-looking, and it draws into the
                        // camera's depth texture (Unlit/Color has no ShadowCaster pass, so depth-intersection
                        // rings and soft fades saw no ground)
                        // (2026-11-06: albedo the colour too, emission 3/4 of it as the ambient: effect lights show)
                        // 2026-11-06: the colour as shown (emission), as the game's sand reads in the video (0.74, 0.56, 0.32);
                        // with 0.75 emission and no light it drew at ~0.4 and every additive effect looked darker and bluer
                        var fm = new Material(Shader.Find("Standard")) { color = Color.black };
                        fm.EnableKeyword("_EMISSION");
                        fm.SetColor("_EmissionColor", new Color(c[0], c[1], c[2]));
                        fm.SetFloat("_Glossiness", 0f);
                        floor.GetComponent<Renderer>().sharedMaterial = fm;
                        floor.transform.localScale = new Vector3(4, 1, 4);
                    }
                }
                var camGo = new GameObject("cam");
                camGo.transform.SetParent(root.transform, false);
                var cam = camGo.AddComponent<Camera>();
                cam.clearFlags = CameraClearFlags.SolidColor;
                cam.backgroundColor = new Color(0.16f, 0.18f, 0.22f);
                cam.fieldOfView = 45f;
                cam.nearClipPlane = 0.03f;
                cam.farClipPlane = 200f;
                cam.depthTextureMode = DepthTextureMode.Depth;
                Quaternion q = Quaternion.Euler(0, yaw, 0);
                camGo.transform.position = q * new Vector3(0, height + camUp, -distance);
                camGo.transform.LookAt(new Vector3(0, height, 0));
                var rt = new RenderTexture(960, 720, 24, RenderTextureFormat.ARGB32);
                cam.targetTexture = rt;

                var animators = inst.GetComponentsInChildren<Animator>(true)
                    .Where(an => an.runtimeAnimatorController is AnimatorController).ToArray();
                var systems = inst.GetComponentsInChildren<ParticleSystem>(true);
                // Batch-mode renders do not re-skin skinned meshes: each frame bakes them into a stand-in
                // (with the property block the material curves write) and draws that instead.
                var skinned = inst.GetComponentsInChildren<SkinnedMeshRenderer>(true);
                var proxies = new List<KeyValuePair<SkinnedMeshRenderer, MeshRenderer>>();
                foreach (SkinnedMeshRenderer smr in skinned)
                {
                    if (!smr.enabled) continue;   // hidden (FXLAB_HIDE)
                    var p = new GameObject(smr.name + " (baked)");
                    p.transform.SetParent(root.transform, false);
                    p.AddComponent<MeshFilter>().sharedMesh = new Mesh();
                    var mr = p.AddComponent<MeshRenderer>();
                    mr.sharedMaterials = smr.sharedMaterials;
                    proxies.Add(new KeyValuePair<SkinnedMeshRenderer, MeshRenderer>(smr, mr));
                }
                foreach (ParticleSystem ps in systems)
                {
                    ps.useAutoRandomSeed = false;
                    ps.randomSeed = 1;
                    ps.Simulate(0f, false, true, false);
                }
                AnimationMode.StartAnimationMode();
                try
                {
                    float t = 0f;
                    int next = 0;
                    Array.Sort(times);
                    while (next < times.Length)
                    {
                        AnimationMode.BeginSampling();
                        foreach (Animator an in animators) SampleSequence(an, t);
                        AnimationMode.EndSampling();
                        foreach (ParticleSystem ps in systems)
                            if (ps.transform.parent == null || ps.transform.parent.GetComponentInParent<ParticleSystem>() == null)
                                ps.Simulate(Dt, true, false, false);
                        if (t + Dt * 0.5f >= times[next])
                        {
                            var block = new MaterialPropertyBlock();
                            foreach (KeyValuePair<SkinnedMeshRenderer, MeshRenderer> kv in proxies)
                            {
                                Mesh baked = kv.Value.GetComponent<MeshFilter>().sharedMesh;
                                // vertices in the renderer's space with its scale applied: the stand-in sits at
                                // the renderer's world position and rotation, unscaled
                                kv.Key.BakeMesh(baked, true);
                                kv.Value.transform.SetPositionAndRotation(kv.Key.transform.position, kv.Key.transform.rotation);
                                // the baked units are the renderer's own: GW2 units under the effect's scale
                                kv.Value.transform.localScale = Vector3.one * inst.transform.lossyScale.x;
                                // 2026-11-06: a volume decal reads its object space, which for a skinned box is its root bone's:
                                // the stand-in goes under that bone, its vertices in the bone's space (as the GPU skin is)
                                Material dm = kv.Key.sharedMaterial;
                                if (kv.Key.rootBone != null && dm != null && dm.HasProperty("_UseVolDecal") && dm.GetFloat("_UseVolDecal") > 0.5f)
                                {
                                    Transform rb = kv.Key.rootBone, sm = kv.Key.transform;
                                    var vs = baked.vertices;
                                    for (int vi = 0; vi < vs.Length; ++vi)
                                        vs[vi] = rb.InverseTransformPoint(sm.TransformPoint(vs[vi]));   // the bake is in the renderer's unscaled units
                                    baked.vertices = vs;
                                    baked.RecalculateBounds();
                                    kv.Value.transform.SetParent(rb, false);
                                    kv.Value.transform.localPosition = Vector3.zero;
                                    kv.Value.transform.localRotation = Quaternion.identity;
                                    kv.Value.transform.localScale = Vector3.one;
                                }
                                kv.Key.GetPropertyBlock(block);
                                kv.Value.SetPropertyBlock(block);
                                kv.Key.enabled = false;
                            }
                            cam.Render();
                            foreach (KeyValuePair<SkinnedMeshRenderer, MeshRenderer> kv in proxies) kv.Key.enabled = true;
                            string file = Path.Combine(outDir, "t" + times[next].ToString("0.00", CultureInfo.InvariantCulture) + ".png");
                            WritePng(rt, file);
                            lines.Add(file + " live=" + systems.Sum(p => p.particleCount) +
                                      string.Concat(proxies.Select(kv => " | " + kv.Key.name + " at " + kv.Value.bounds.center.ToString("F2") + " size " + kv.Value.bounds.size.ToString("F2"))));
                            ++next;
                        }
                        t += Dt;
                    }
                }
                finally { AnimationMode.StopAnimationMode(); }
                cam.targetTexture = null;
                Object.DestroyImmediate(rt);
            }
            finally { Object.DestroyImmediate(root); }
            return string.Join("\n", lines);
        }

        /// The controller's states in order (default first, then each exit-time transition), each
        /// for its clip's length, the last looping; samples the clip under @p t.
        static void SampleSequence(Animator an, float t)
        {
            var ctrl = (AnimatorController)an.runtimeAnimatorController;
            if (ctrl.layers.Length == 0) return;
            var seq = new List<AnimationClip>();
            AnimatorState s = ctrl.layers[0].stateMachine.defaultState;
            var seen = new HashSet<AnimatorState>();
            while (s != null && seen.Add(s))
            {
                if (s.motion is AnimationClip c) seq.Add(c);
                s = s.transitions.Length > 0 ? s.transitions[0].destinationState : null;
            }
            if (seq.Count == 0) return;
            float local = t;
            for (int k = 0; k < seq.Count; ++k)
            {
                float len = Mathf.Max(seq[k].length, 1e-3f);
                if (k == seq.Count - 1)
                {
                    // a one-shot clip (the projectile's flight) holds its end; a looping one wraps
                    bool loops = AnimationUtility.GetAnimationClipSettings(seq[k]).loopTime;
                    AnimationMode.SampleAnimationClip(an.gameObject, seq[k], loops ? local % len : Mathf.Min(local, len));
                    return;
                }
                if (local < len)
                {
                    AnimationMode.SampleAnimationClip(an.gameObject, seq[k], local);
                    return;
                }
                local -= len;
            }
        }

        static void WritePng(RenderTexture rt, string file)
        {
            RenderTexture prev = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(rt.width, rt.height, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            tex.Apply();
            RenderTexture.active = prev;
            File.WriteAllBytes(file, tex.EncodeToPNG());
            Object.DestroyImmediate(tex);
        }
    }
}
