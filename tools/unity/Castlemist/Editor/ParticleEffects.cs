// castlemist world export: GW2 particle clouds as Unity particle systems (2026-10-22).
//
// A model's <fileId>_particles.json (src/exportgltf/particle_export.cpp) lists its particle clouds
// and emitters; AddTo builds one Shuriken ParticleSystem per emitter into the model (its prefab), at
// the emitter's (or cloud's) bone, and Fit sets each placed instance up for the clip it plays.
// The emitter semantics are the client's, read in Gw2-64.exe (GrCloud.cpp; docs/research/
// gw2-particle-system.md, amendment 2026-10-22):
//   * every float2 is {min, max}; the client turns it into {min, max - min} at load and samples
//     min + rand * span
//   * spawnProbability is a percent; rotations are degrees
//   * spawnShape (file value): 0 disc (radius min..max), 1 line, 2 / 6 mesh surface, 3 flat
//     rectangle (half-sizes max x min), 4 sphere (radius min..max), 5 cylinder (ring at min, up to
//     max high)
//   * velocity / acceleration rows are (dirX, dirY, dirZ, magnitude) in model space (GW2 Z down);
//     a particle gets normalize(direction sample) * magnitude sample, none when every direction
//     range is 0
//   * sizes are half-sizes: scaleInitial[0] the X, [1] the Y half-size, Y = X when flags bit 0x10;
//     scaleChange adds to them per second
//   * flags bit 0x4: the particles ignore the scale of joint x transform (their sizes are absolute
//     model units); without it every size is multiplied by it. Spawn offsets and speeds go through
//     joint x transform either way (`joint`: the bone's bind-pose 3x3, exported since 2026-12-22)
//   * flags bit 0x1000: the spin takes a random sign
//   * emitterFlags bit 0x8: a burst, one group each time the emitter's bone turns visible;
//     bits 0x4 / 0x2: the rate scales with the wind (spawnWindEmit over spawnWindSpeed): taken at the
//     middle of spawnWindEmit, Unity having no GW2 wind
//   * an emitter spawns only while its bone is visible: the sidecar's clips[].vis (visible at the
//     start of a clip, each key toggles: "on" clips carry no keys and "off" clips one key at 0;
//     castlemist's reading of the keys)
//   * opacity / scale curve presets: the client's 18 curves (GW2ParticleMath, 2026-10-28), flags
//     0x80 (opacity inverted), 0x400 (scale reversed), 0x200 (scale inverted); colorPeriod /
//     colorFalloff as the client's ping-pong weight
//   * alignment (file value -> client case): 1 (5, axis billboard) and 2 (4, along the on-screen
//     motion) as Stretch along the velocity (length scaleInitial[0], width [1]); 0 camera-facing
// Stand-ins (castlemist's, not the client's): alignments 3, 4, 5 (planes facing the motion or
// alignmentDir) drawn camera-facing; wind and turbulence; the distance-tier flags; MaxAlive 2000
// per system (the client allows 0x4000 per cloud: kept low for VRChat frame time).
// Distortion emitters (heat haze, refraction: a normal stored as their colour) are skipped.
// Materials: the cloud's materials.json entry on Castlemist/GW2 Particle, one .mat per atlas
// rect (texCoordRect as the material's tiling / offset; a flipbook animates inside it).

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class ParticleEffects
    {
        public const string ObjectPrefix = "GW2 FX ";
        /// An animated model's emitter follows its bone's position through this child of the bone.
        public const string AnchorPrefix = "GW2 FX anchor ";
        /// Marks an emitter whose particle sizes ignore the transform's scale (flags bit 0x4).
        const string AbsoluteTag = " abs";
        const int MaxAlive = 2000;

        /// The <fileId>_particles.json beside a model's materials.json, or null.
        public static string SidecarFor(string modelFolder, long fileId) { return SidecarFor(modelFolder, fileId.ToString()); }

        /// The same for a world export's model: its AssetId.
        public static string SidecarFor(string modelFolder, string fileId)
        {
            string p = modelFolder + "/" + fileId + "_particles.json";
            return File.Exists(p) ? p : null;
        }

        /// Builds every emitter of @p sidecar under @p instance (replacing an earlier build); returns
        /// the particle systems made. @p matFolder holds the particle .mat files. Each system runs as
        /// if its bone were always visible until Fit times it to a clip.
        public static int AddTo(GameObject instance, string sidecar, MaterialsFile mats, string modelFolder,
                                MaterialContext ctx, string matFolder, List<string> warnings)
        {
            if (ctx.ParticleShader == null)
            {
                warnings.Add(Path.GetFileName(modelFolder) + ": particles need the Castlemist shaders (Castlemist/GW2 Particle): not built");
                return 0;
            }
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            if (doc == null) return 0;
            foreach (ParticleSystem old in instance.GetComponentsInChildren<ParticleSystem>(true))
                if (old != null && old.name.StartsWith(ObjectPrefix, StringComparison.Ordinal))
                    UnityEngine.Object.DestroyImmediate(old.gameObject);
            foreach (Transform old in instance.GetComponentsInChildren<Transform>(true))
                if (old != null && old.name.StartsWith(AnchorPrefix, StringComparison.Ordinal))
                    UnityEngine.Object.DestroyImmediate(old.gameObject);

            string tag = Path.GetFileName(modelFolder);
            int built = 0, distortion = 0, ci = -1;
            foreach (object co in List(doc, "clouds"))
            {
                ++ci;
                var cloud = co as Dictionary<string, object>;
                if (cloud == null) continue;
                int matIndex = (int)Num(cloud, "materialIndex", -1);
                MaterialsFile.MaterialEntry me = matIndex >= 0 && matIndex < mats.Materials.Count ? mats.Materials[matIndex] : null;
                if (me == null) { warnings.Add(tag + ": cloud " + ci + " has no materials.json entry: skipped"); continue; }
                var cl = new CloudInfo
                {
                    Velocity = Conv(Vec(cloud, "velocity")),
                    Acceleration = Conv(Vec(cloud, "acceleration")),
                    Drag = (float)Num(cloud, "drag", 0),
                };
                string cloudBone = Str(cloud, "bone");
                int ei = -1;
                foreach (object eo in List(cloud, "emitters"))
                {
                    ++ei;
                    var e = eo as Dictionary<string, object>;
                    if (e == null) continue;
                    // 2026-10-26: also a heat-haze material on an emitter without the flag (71674's fire:
                    // fx-distort-soft drawn as a 6 m tan sprite over the flames)
                    if ((Bool(e, "isDistortion") || (me.Profile ?? "").StartsWith("fx-distort", StringComparison.Ordinal)) &&
                        !(ctx.ParticleDistortion && ctx.DistortShader != null && CastlemistMaterials.IsParticleDistort(me))) { ++distortion; continue; }
                    if (Num(e, "spawnPeriodSec", 0) <= 1e-5) continue;
                    string bone = Str(e, "bone") ?? cloudBone;
                    Transform at = bone != null ? FindDeep(instance.transform, bone) : null;
                    if (bone != null && at == null) warnings.Add(tag + ": bone '" + bone + "' not in the model: cloud " + ci + " at its origin");
                    Material mat = MaterialFor(ctx, me, modelFolder, matFolder, Rect4(e));
                    string name = ObjectPrefix + (bone ?? "cloud") + " " + ci + "." + ei + (Flag(e, "flags", 0x4) ? AbsoluteTag : "");
                    Build(instance.transform, at ?? instance.transform, e, mat, cl, name);
                    ++built;
                }
            }
            if (distortion > 0) warnings.Add(tag + ": " + distortion + " distortion emitter(s) skipped (heat haze / refraction)");
            return built;
        }

        /// Sets the particle systems of one placed instance up for its clip (null: every bone
        /// visible; zeropose, an edit pose, hides most effect bones) and its scale: an emitter spawns
        /// while its bone is visible in the clip, a burst fires at each hidden -> visible change, both repeating with
        /// the clip; sizes that ignore the transform's scale are divided by it. @p mapScale is the
        /// import's unityScale (metres per GW2 unit). @p onDemand (2026-10-25, GW2Demolishable): one
        /// pass of the clip's timing that does not loop or play on awake, for a script to Play().
        /// Returns the systems set.
        public static int Fit(GameObject instance, string sidecar, string clip, float mapScale, bool onDemand = false)
        {
            var systems = new List<ParticleSystem>();
            foreach (ParticleSystem ps in instance.GetComponentsInChildren<ParticleSystem>(true))
                if (ps.name.StartsWith(ObjectPrefix, StringComparison.Ordinal)) systems.Add(ps);
            if (systems.Count == 0 || sidecar == null) return 0;
            var doc = MiniJson.Parse(File.ReadAllText(sidecar)) as Dictionary<string, object>;
            if (doc == null) return 0;
            // "a+b": the clips played one after another (an Animator cycling them); each starts with
            // every bone visible again
            Dictionary<string, object> vis = null, lastVis = null;
            float duration = 0f, lastLen = 0f;
            int parts = 0;
            foreach (string part in clip != null ? clip.TrimEnd('~').Split('+') : new string[0])
            {
                Dictionary<string, object> clipEntry = null;
                foreach (object o in List(doc, "clips"))
                    if (o is Dictionary<string, object> c && Str(c, "name") == part) clipEntry = c;
                if (clipEntry == null) continue;
                vis = AppendVis(vis, Obj(clipEntry, "vis"), duration);
                lastVis = Obj(clipEntry, "vis") ?? new Dictionary<string, object>();
                lastLen = (float)Num(clipEntry, "duration", 0);
                duration += lastLen;
                ++parts;
            }
            bool loops = clip != null && duration > 0.05f;   // an instance without a clip does not animate
            // Without a clip the effects are those of the model's rest pose: its zeropose clip's first
            // frame when it has one (2026-10-25: door 226415's demolish dust, hidden in every clip but
            // DemolishClose, played forever), else a bone every clip hides from its first frame and
            // never shows stays hidden (airship 1768614's "pasted" fires, 390 m up, hidden in all ten).
            if (clip == null) vis = RestPose(List(doc, "clips")) ?? NeverShown(List(doc, "clips"));

            var clouds = List(doc, "clouds");
            foreach (ParticleSystem ps in systems)
            {
                int ci, ei;
                string bone;
                if (!ParseName(ps.name, out bone, out ci, out ei) || ci >= clouds.Count) continue;
                var cloud = clouds[ci] as Dictionary<string, object>;
                var emitters = cloud != null ? List(cloud, "emitters") : null;
                var e = emitters != null && ei < emitters.Count ? emitters[ei] as Dictionary<string, object> : null;
                if (e == null) continue;
                // world size = startSize x lossyScale: an "abs" emitter keeps the GW2 size in metres
                float k = 1f;
                if (ps.name.EndsWith(AbsoluteTag, StringComparison.Ordinal))
                {
                    float s = ps.transform.lossyScale.x / Mathf.Max(mapScale, 1e-6f);
                    k = s > 1e-6f ? 1f / s : 1f;
                }
                Vector2 sx, sy;
                StartSize(ps, e, k, out sx, out sy);
                // offset (0x140ad11b0): the sprite moved along the camera ray by offset world units
                // (< 0: toward the camera); the renderer's pivot z is in particle sizes, + toward it
                float offset = (float)Num(e, "offset", 0);
                var rend = ps.GetComponent<ParticleSystemRenderer>();
                if (rend != null)
                {
                    bool streak = (int)Num(e, "alignmentType", 0) == 1;
                    Vector2 w = streak || Flag(e, "flags", 0x10) ? (streak ? sy : sx) : (sx + sy) * 0.5f;
                    float size = (w.x + w.y) * 0.5f * k * ps.transform.lossyScale.x;
                    rend.pivot = Mathf.Abs(offset) > 1e-6f && size > 1e-6f ? new Vector3(0f, 0f, -offset * mapScale / size) : Vector3.zero;
                    // 2026-11-06: the offset runs along the camera ray. A quad aligned to a direction (alignment 3-5,
                    // render space Local) has its own z there instead: 1764457's GlowFlat (offset -50) lay 1.3 m
                    // under the ground. Those keep their place.
                    if (rend.alignment == ParticleSystemRenderSpace.Local) rend.pivot = Vector3.zero;
                }
                Timing(ps, e, vis != null && bone != null && vis.ContainsKey(bone) ? List(vis, bone) : null, duration, loops);
                // 2026-11-06: an intro + loop sequence (castc04+castc08): the Animator plays the intro once and
                // loops the last clip. An emitter that clip keeps hidden belongs to the intro alone and plays
                // once; looping the whole timeline re-fired Scorched Aftermath's blast every 2 s.
                if (loops && parts > 1 && lastVis != null && bone != null)
                {
                    var keys = lastVis.ContainsKey(bone) ? List(lastVis, bone) : null;
                    if (keys != null && keys.Count == 1 && keys[0] is double h && h <= 1e-4)
                    {
                        var main = ps.main;
                        main.loop = false;
                        main.prewarm = false;
                    }
                    else if (lastLen > 0.01f)
                    {
                        // 2026-11-06: shown in the loop clip: timed on that clip alone, after the intro (the Animator
                        // plays the intro once, then loops the last clip). Over the whole intro + loop timeline the
                        // emitter only ran in the loop's slice of each pass: Cleansing Flame's jet (castw04 0.17 s +
                        // castw08 0.07 s) emitted 29 % of the time and drew a short clump instead of a 6 m stream.
                        Timing(ps, e, keys, lastLen, true);
                        var main = ps.main;
                        main.startDelay = duration - lastLen;
                    }
                }
                if (onDemand)
                {
                    var main = ps.main;
                    main.loop = false;
                    main.prewarm = false;
                    main.playOnAwake = false;
                    if (loops) main.duration = duration;
                    ps.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear);
                }
                CapParticles(ps, LoopAwareFor(SidecarFileId(sidecar)));
            }
            return systems.Count;
        }

        /// 2026-11-06: the system's cap from its own emission, not the blanket MaxAlive: the stream's
        /// peak rate x the longest lifetime, plus every burst particle that can still be alive one
        /// lifetime after it fired, x 1.25 (+ 2), within 1..MaxAlive. VRChat ranks an avatar by the sum of
        /// its systems' max particles: a 12-emitter skill at 2000 each read 24000 though a few hundred
        /// are ever alive. The cap never cuts what GW2 shows (the estimate is the worst case).
        /// @p loopAware (2026-11-20): a looping system's bursts fire again every loop, and every loop whose
        /// particles can still be alive counts. Without it a burst counts once per loop's worth: the no-clip pulsed
        /// emitters loop one single-cycle burst per spawnPeriodSec, so one lifetime holds about life / period groups,
        /// but the cap held one group (Janthir Syntri's bloodstone clouds: 1466198's RGBMist 9 alive of ~75,
        /// 1634752's leaking clouds 6 of ~45; how thin that looks was not checked visually: UNPROVEN). Off by default: the same undercount caps ~190
        /// other Syntri systems (waterfalls, mists, ripples; on for all, 219 systems change, caps 12464 -> 26387), whose look the
        /// bloodstone fix leaves alone (LoopAwareFor: an allow-list, or EditorPrefs LoopAwarePref for every model).
        public static void CapParticles(ParticleSystem ps, bool loopAware = false)
        {
            var main = ps.main;
            var em = ps.emission;
            float life = CurveMax(main.startLifetime);
            float peak = 0f;
            if (em.enabled)
            {
                peak += CurveMax(em.rateOverTime) * life;
                peak += CurveMax(em.rateOverDistance) > 0 ? 50f : 0f;   // distance-driven: a modest allowance
                var bursts = new ParticleSystem.Burst[em.burstCount];
                em.GetBursts(bursts);
                int loopsAlive = loopAware && main.loop && main.duration > 1e-4f ? Mathf.CeilToInt(life / main.duration) + 1 : 1;
                foreach (ParticleSystem.Burst b in bursts)
                {
                    float count = CurveMax(b.count);
                    int fires = loopsAlive;
                    if (b.repeatInterval > 1e-4f && b.cycleCount != 1)
                    {
                        int within = Mathf.CeilToInt(life / b.repeatInterval) + 1;   // repeats alive at once
                        int perLoop = b.cycleCount <= 0 ? within : Mathf.Min(b.cycleCount, within);
                        // the loops' repeats overlap one lifetime by at most life / interval + one per loop
                        // (loopsAlive 1: min(perLoop, within), the count before 2026-11-20)
                        fires = Mathf.Min(perLoop * loopsAlive, within - 1 + loopsAlive);
                    }
                    peak += count * fires;
                }
            }
            int cap = Mathf.Clamp(Mathf.CeilToInt(peak * 1.25f) + 2, 1, MaxAlive);
            main.maxParticles = cap;
        }

        /// EditorPrefs key: true caps every model's looping bursts loop-aware (CapParticles), not only LoopAwareCapModels.
        public const string LoopAwarePref = "Castlemist.Particles.LoopAwareCapsEverywhere";

        /// 2026-11-20: the models whose looping bursts are capped loop-aware by default: Janthir Syntri's bloodstones
        /// (1466198's RGBMist, 1634752's leaking clouds). 2599381's GlowCloud (one group per 5 s, 10 s life: 3 alive at
        /// most, cap 4) needs nothing; 1465844 has no bursts and emits nothing at rest: its zeropose hides all three effect bones
        /// (DarkBloodsto, DarkBloodsto01, DrainMist) on both placements (5114 no clip, 5870 clip zeropose). UNPROVEN that GW2
        /// also shows nothing there at rest (its Leaking / drained08 clips show them).
        static readonly HashSet<long> LoopAwareCapModels = new HashSet<long> { 1466198, 1634752 };

        public static bool LoopAwareFor(long fileId)
        {
            return LoopAwareCapModels.Contains(fileId) || EditorPrefs.GetBool(LoopAwarePref, false);
        }

        /// The model fileId of a "<fileId>_particles.json" sidecar (or a "<fileId>_<prop>" placement name); -1 if none.
        static long SidecarFileId(string path)
        {
            string n = Path.GetFileName(path ?? "");
            int u = n.IndexOf('_');
            return u > 0 && long.TryParse(n.Substring(0, u), NumberStyles.Integer, CultureInfo.InvariantCulture, out long id) ? id : -1;
        }

        /// 2026-11-20, in place: the GW2 FX systems of the open scene's placements whose model LoopAwareFor names get
        /// their cap again (CapParticles; nothing else on a system changes, every other system is left as it is), then
        /// the placements' colours (PropColors.Apply, as after any particle pass).
        [MenuItem("Castlemist/Particle Caps: Loop-Aware (in place)")]
        public static void RecapOpenScene()
        {
            var scene = UnityEditor.SceneManagement.EditorSceneManager.GetActiveScene();
            int n = 0, changed = 0;
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                {
                    if (t.parent == null || t.parent.name != "Props" || !LoopAwareFor(SidecarFileId(t.name))) continue;
                    foreach (ParticleSystem ps in t.GetComponentsInChildren<ParticleSystem>(true))
                    {
                        if (ps == null || !ps.name.StartsWith(ObjectPrefix, StringComparison.Ordinal)) continue;
                        int before = ps.main.maxParticles;
                        CapParticles(ps, true);
                        ++n;
                        if (ps.main.maxParticles == before) continue;
                        ++changed;
                        if (PrefabUtility.IsPartOfPrefabInstance(ps)) PrefabUtility.RecordPrefabInstancePropertyModifications(ps);
                        EditorUtility.SetDirty(ps);
                    }
                }
            if (changed > 0) UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(scene);
            Debug.Log("CASTLEMIST particle caps: " + changed + " of " + n + " loop-aware GW2 FX system(s) changed; " + PropColors.Apply());
        }

        static float CurveMax(ParticleSystem.MinMaxCurve c)
        {
            switch (c.mode)
            {
                case ParticleSystemCurveMode.Constant: return c.constant;
                case ParticleSystemCurveMode.TwoConstants: return Mathf.Max(c.constantMin, c.constantMax);
                case ParticleSystemCurveMode.Curve: return c.curveMultiplier * KeyMax(c.curve);
                case ParticleSystemCurveMode.TwoCurves: return c.curveMultiplier * Mathf.Max(KeyMax(c.curveMin), KeyMax(c.curveMax));
            }
            return 0f;
        }

        static float KeyMax(AnimationCurve k)
        {
            float m = 0f;
            if (k != null) foreach (Keyframe f in k.keys) m = Mathf.Max(m, f.value);
            return m;
        }

        /// The bones zeropose (or zeropose04, the intro of a "zeropose04+08" pair) hides at its first
        /// frame, keyed hidden at 0; null when the model has no such clip.
        static Dictionary<string, object> RestPose(List<object> clips)
        {
            Dictionary<string, object> rest = null;
            foreach (object o in clips)
                if (o is Dictionary<string, object> c && (Str(c, "name") == "zeropose" || (rest == null && Str(c, "name") == "zeropose04")))
                    rest = c;
            if (rest == null) return null;
            var v = Obj(rest, "vis");
            var r = new Dictionary<string, object>();
            if (v != null)
                foreach (var kv in v)
                    if (kv.Value is List<object> keys && keys.Count > 0 && keys[0] is double d && d <= 1e-4) r[kv.Key] = new List<object> { 0.0 };
            return r;
        }

        /// The bones each of @p clips hides at 0 and never shows again, keyed hidden at 0 (null: none).
        static Dictionary<string, object> NeverShown(List<object> clips)
        {
            HashSet<string> bones = null;
            foreach (object o in clips)
            {
                var c = o as Dictionary<string, object>;
                var v = c != null ? Obj(c, "vis") : null;
                var hidden = new HashSet<string>();
                if (v != null)
                    foreach (var kv in v)
                        if (kv.Value is List<object> keys && keys.Count == 1 && keys[0] is double d && d <= 1e-4) hidden.Add(kv.Key);
                if (bones == null) bones = hidden;
                else bones.IntersectWith(hidden);
            }
            if (bones == null || bones.Count == 0) return null;
            var r = new Dictionary<string, object>();
            foreach (string b in bones) r[b] = new List<object> { 0.0 };
            return r;
        }

        /// The visibility keys of @p next (starting at @p offset) after those of @p acc: a bone left
        /// hidden by the earlier clips toggles back on at @p offset, as each clip starts visible.
        static Dictionary<string, object> AppendVis(Dictionary<string, object> acc, Dictionary<string, object> next, float offset)
        {
            if (acc == null)
                return next ?? new Dictionary<string, object>();
            var bones = new HashSet<string>(acc.Keys);
            if (next != null) bones.UnionWith(next.Keys);
            var r = new Dictionary<string, object>();
            foreach (string b in bones)
            {
                var keys = new List<object>(acc.ContainsKey(b) ? List(acc, b) : new List<object>());
                if (keys.Count % 2 == 1) keys.Add((double)offset);
                if (next != null && next.ContainsKey(b))
                    foreach (object k in List(next, b)) keys.Add((k is double d ? d : 0.0) + offset);
                r[b] = keys;
            }
            return r;
        }

        sealed class CloudInfo
        {
            public Vector3 Velocity, Acceleration;
            public float Drag;
        }

        static void Build(Transform model, Transform bone, Dictionary<string, object> e, Material mat, CloudInfo cl, string name)
        {
            var go = new GameObject(name);
            // 2026-12-22 (castlemist's reference sim): the emitter sits at the bone's position
            // and is turned and scaled by joint x transform: `joint` is the bone's 3x3 in the bind
            // pose, `transform` the emitter's own matrix. Spawn offsets, velocities and
            // accelerations go through both. Without file flags 0x4 the sizes take the scale too
            // (the object carries it); with 0x4 the object keeps the model's scale and the spawn
            // shape and speeds are multiplied instead, so the sizes stay. A sidecar without
            // `joint` (older export) is read as before: the transform alone turns the emitter.
            Vector3 local = model.InverseTransformPoint(bone.position);
            // 2026-11-05: an animated / skinned effect .fbx keeps the FBX axis conversion on its root
            // (localRotation (90, 0, 0) = Conv: GW2 axes inside it) instead of baking it: the emitter
            // then takes the root's parent's (Unity) axes, or every shape and velocity is turned a
            // second time (Scorched Aftermath's 7 m ground ring of fire stood up as a wall).
            Quaternion frame = IsGw2Frame(model) ? Quaternion.Inverse(model.localRotation) : Quaternion.identity;
            Quaternion rot = frame;
            bool absolute = Flag(e, "flags", 0x4);
            double[] t = Has(e, "transform") ? Arr(e, "transform") : null;
            if (t != null && t.Length < 12) t = null;
            double[] joint = Has(e, "joint") ? Arr(e, "joint") : null;
            if (joint != null && joint.Length < 9) joint = null;
            double[] m = JointTimesTransform(joint, t);
            float tScale = t != null ? MeanScale(t) : 1f, mScale = m != null ? MeanScale(m) : 1f;
            if (m != null)
            {
                local += frame * Conv(new Vector3((float)m[3], (float)m[7], (float)m[11]));
                rot = frame * ConvRot(m);
            }
            go.transform.SetParent(model, false);
            go.transform.localPosition = local;
            go.transform.localRotation = rot;
            go.transform.localScale = Vector3.one;
            bool animated = bone != model && model.GetComponentInParent<Animator>(true) != null;
            if (!animated)
            {
                go.transform.SetParent(bone, true);
                // Without file flags 0x4 GW2 multiplies every size (and the spawn shape and speeds) by the
                // emitter transform's scale, the bone's included (2026-10-25: 84108's FallingDust bone is
                // scaled x7.91 and its dust was 1/8 size). With `joint` the scale is the file's own
                // (joint x transform, over the model's); without it, the bone's as Unity has it.
                if (!absolute) go.transform.localScale = joint != null ? go.transform.localScale * mScale : Vector3.one * tScale;
            }
            else
            {
                // 2026-11-02: an animated model's emitter stays under the model and follows its bone
                // through an anchor under the bone. 2026-12-22: the bone's turning too (a
                // RotationConstraint beside the PositionConstraint), since the emitter's own speeds go
                // through the joint. The cloud's drift (no flags 0x4) is set in the bind pose, so it
                // turns with the bone as well; GW2 keeps that part in model axes. Watch Mad King
                // Thorn's head fire: parented to the bone it once streamed sideways instead of up.
                if (!absolute)
                {
                    float s = joint != null ? mScale : tScale * bone.lossyScale.magnitude / Mathf.Max(model.lossyScale.magnitude, 1e-6f);
                    go.transform.localScale = new Vector3(s, s, s);
                }
                var anchor = new GameObject(AnchorPrefix + name.Substring(ObjectPrefix.Length));
                anchor.transform.SetParent(bone, false);
                anchor.transform.position = go.transform.position;
                anchor.transform.rotation = go.transform.rotation;
                GameObjectUtility.SetStaticEditorFlags(anchor, 0);
                var pc = go.AddComponent<UnityEngine.Animations.PositionConstraint>();
                pc.AddSource(new UnityEngine.Animations.ConstraintSource { sourceTransform = anchor.transform, weight = 1f });
                pc.translationAtRest = go.transform.localPosition;
                pc.translationOffset = Vector3.zero;
                pc.locked = true;
                pc.constraintActive = true;
                var rc = go.AddComponent<UnityEngine.Animations.RotationConstraint>();
                rc.AddSource(new UnityEngine.Animations.ConstraintSource { sourceTransform = anchor.transform, weight = 1f });
                rc.rotationAtRest = go.transform.localEulerAngles;
                rc.rotationOffset = Vector3.zero;
                rc.locked = true;
                rc.constraintActive = true;
            }
            GameObjectUtility.SetStaticEditorFlags(go, 0);

            var ps = go.AddComponent<ParticleSystem>();
            ps.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear);
            var main = ps.main;
            Vector2 life = Range(e, "lifetimeSec", 1);
            life.x = Mathf.Max(life.x, 0.05f); life.y = Mathf.Max(life.y, life.x);
            main.duration = Mathf.Max(life.y, 1f);
            main.loop = true;
            main.prewarm = true;
            main.playOnAwake = true;
            // 2026-10-26: off screen it stops (a looping cloud resumes where it was). Automatic only pauses
            // procedural systems; GW2's curves make every one non-procedural, so 5272 simulated unseen.
            main.cullingMode = ParticleSystemCullingMode.Pause;
            // Local: the placement's scale applies to sizes and speeds (GW2 model units); in World
            // space Unity leaves particle sizes unscaled.
            main.simulationSpace = ParticleSystemSimulationSpace.Local;
            main.scalingMode = ParticleSystemScalingMode.Hierarchy;
            main.startLifetime = new ParticleSystem.MinMaxCurve(life.x, life.y);
            main.startSpeed = 0f;
            main.maxParticles = MaxAlive;

            Vector2 sx, sy;
            float streakLength = StartSize(ps, e, 1f, out sx, out sy);
            bool square = Flag(e, "flags", 0x10);
            int align = (int)Num(e, "alignmentType", 0);
            Vector2 rot0 = Range(e, "rotationInitial", 0);
            main.startRotation = new ParticleSystem.MinMaxCurve(rot0.x * Mathf.Deg2Rad, rot0.y * Mathf.Deg2Rad);
            main.startColor = Color.white;

            var em = ps.emission;
            em.rateOverTime = Rate(e);
            if (Pulsed(e))
            {
                // 2026-11-05 (fx-parity): GW2 spawns a whole group each period (fxsim: the first one period in),
                // not a stream: a group of N every period, at its chance (Measure: Sparklines 26x live)
                float period = (float)Num(e, "spawnPeriodSec", 1);
                em.rateOverTime = 0f;
                em.SetBursts(new[] { GroupBurst(e, 0f, 1) });
                var mm = ps.main;
                mm.duration = period;
                mm.loop = true;
                mm.startDelay = period;
            }

            Shape(ps, e);
            // 2026-12-22 (replaces the 2026-11-06 divide): the object's scale now carries joint x
            // transform to the spawn shape and the emitter's own speeds, as the reference sim does.
            // The cloud's velocity and acceleration:
            //   * without flags 0x4 they stay in model axes and model units: turned back into the
            //     emitter's frame and divided by its share of the scale;
            //   * with flags 0x4 they go through joint x transform like the emitter's own, and
            //     since the object keeps the model's scale, all of them and the spawn shape are
            //     multiplied by the joint scale here. Sizes are not.
            var drift = new CloudInfo { Velocity = cl.Velocity, Acceleration = cl.Acceleration, Drag = cl.Drag };
            float gain = 1f;
            if (absolute)
            {
                gain = mScale;
                drift.Velocity *= mScale;
                drift.Acceleration *= mScale;
                var sh = ps.shape;
                sh.scale = sh.scale * mScale;
                sh.position = sh.position * mScale;
            }
            else
            {
                float k = joint != null ? mScale : go.transform.lossyScale.magnitude / Mathf.Max(model.lossyScale.magnitude, 1e-6f);
                if (!(k > 1e-6f)) k = 1f;
                Quaternion toEmitter = Quaternion.Inverse(rot) * frame;
                drift.Velocity = toEmitter * cl.Velocity / k;
                drift.Acceleration = toEmitter * cl.Acceleration / k;
            }
            Motion(ps, e, drift, gain);
            ColourAndSize(ps, e, life, sx, sy, square, Stretched(e));
            Sheet(ps, e);

            var r = go.GetComponent<ParticleSystemRenderer>();
            r.sharedMaterial = mat;
            // Castlemist/GW2 Particle reads the custom vertex streams (frame blend, per-particle
            // randoms); without them the next-frame UV is one texel, blended over the whole quad.
            if (mat != null && mat.shader != null && mat.shader.name == MaterialContext.ParticleShaderName)
                CastlemistMaterials.ApplyParticleStreams(r);
            r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            r.receiveShadows = false;
            r.lightProbeUsage = UnityEngine.Rendering.LightProbeUsage.Off;
            r.reflectionProbeUsage = UnityEngine.Rendering.ReflectionProbeUsage.Off;
            r.sortMode = ParticleSystemSortMode.Distance;
            r.allowRoll = false;   // 2026-11-11 (the user): never roll with the VR head (VrRules)
            // 2026-11-06: no cap. Unity's default (0.5 of the screen) shrank every big flash: 1764457's Glow
            // (5 x 3.5 m) and its 15 m lens streak (Scorched Aftermath) drew a fraction of the game's size.
            // GW2 has no such clamp; a blast that fills the screen in the game fills it here.
            r.maxParticleSize = 100f;
            if (Stretched(e))
            {
                r.renderMode = ParticleSystemRenderMode.Stretch;
                r.velocityScale = 0f;
                // 2026-10-26: the length is the particle's own Y size (StartSize, ColourAndSize: GW2's X
                // half-size and its growth), so the renderer adds none. Before, one mid-life length / width
                // ratio x the growing width made 506650's mist puffs 3x too long early on, and square
                // (flags 0x10) emitters streaks at all.
                // 2026-11-07: negative. Shuriken's stretched quad trails BEHIND the particle (position to
                // position - length along the velocity) with texture u = 0 at the particle; GW2's grows
                // forward from it, u0 at the particle (the client's axis billboard runs u along the motion,
                // u0 at the trailing corner). A negative length mirrors the quad about the particle, which is
                // exactly that (lab test, LabStretchTest: lengthScale -1 spans 0..+L, u = 0 at the particle).
                // Valiant Bulwark's RingBeams (1764345; bone 40 units under the ground, 80 long, rising) hung
                // 2 m into the ground, bright end up; now they rise 1 m from the ring with the base hidden.
                r.lengthScale = -streakLength;
            }
            else r.renderMode = ParticleSystemRenderMode.Billboard;
            if (align == 4)
            {
                // 2026-10-26, confirmed 2026-10-28 (client case 0, FUN_140d52110): alignment 4 as a quad fixed facing alignmentDir (model space), not
                // the camera; 506650's whirl (dir -Y, line spawn 100-250 units) as camera-facing 5-12 m
                // sprites filled the view. Its spin stays in the quad's plane (Unity's Z is applied first).
                Vector3 n = Conv(Vec(e, "alignmentDir"));
                if (n.sqrMagnitude > 1e-8f)
                {
                    Vector3 eul = Quaternion.FromToRotation(Vector3.forward, n.normalized).eulerAngles * Mathf.Deg2Rad;
                    r.alignment = ParticleSystemRenderSpace.Local;
                    main.startRotation3D = true;
                    main.startRotationX = eul.x;
                    main.startRotationY = eul.y;
                    main.startRotationZ = new ParticleSystem.MinMaxCurve(eul.z + rot0.x * Mathf.Deg2Rad, eul.z + rot0.y * Mathf.Deg2Rad);
                }
            }
            if (align == 3 || align == 5)
            {
                // 2026-11-06: file 3 / 5 (client case 2 / 3): the quad faces the motion direction (case 3 away
                // from it). Read here as the emitter's mean velocity direction, else its acceleration's; the
                // spawn-position fallback is not coded (those stay camera-facing). 1764457's shockwave and
                // GlowFlat accelerate up (GW2 -Z): rings flat on the ground, which drew as standing blue arcs.
                Vector3 n = Conv(MeanDir(e, "velocity"));
                if (n.sqrMagnitude < 1e-8f) n = Conv(MeanDir(e, "acceleration"));
                if (n.sqrMagnitude > 1e-8f && !Stretched(e))
                {
                    if (align == 5) n = -n;
                    // the quad's front (a billboard's -Z, toward the viewer) along n
                    Vector3 eul = Quaternion.FromToRotation(Vector3.back, n.normalized).eulerAngles * Mathf.Deg2Rad;
                    r.alignment = ParticleSystemRenderSpace.Local;
                    main.startRotation3D = true;
                    main.startRotationX = eul.x;
                    main.startRotationY = eul.y;
                    main.startRotationZ = new ParticleSystem.MinMaxCurve(eul.z + rot0.x * Mathf.Deg2Rad, eul.z + rot0.y * Mathf.Deg2Rad);
                }
            }
            // Until Fit: a burst fires once, a continuous emitter runs.
            Timing(ps, e, null, 0f, false);
            ps.Play(true);
        }

        /// The middle of a velocity / acceleration array's direction ({dirX, dirY, dirZ, magnitude}, each {min, max}),
        /// in GW2 axes; zero when the direction or the magnitude is.
        static Vector3 MeanDir(Dictionary<string, object> e, string key)
        {
            var l = List(e, key);
            if (l.Count < 4) return Vector3.zero;
            float M(int k) { var p = l[k] as List<object>; return p != null && p.Count >= 2 ? (float)(Convert.ToDouble(p[0]) + Convert.ToDouble(p[1])) * 0.5f : 0f; }
            var d = new Vector3(M(0), M(1), M(2));
            return Mathf.Abs(M(3)) < 1e-6f || d.sqrMagnitude < 1e-12f ? Vector3.zero : d.normalized * Mathf.Sign(M(3));
        }

        /// Groups a second: spawnProbability (percent) x the mean group / spawnPeriod, x the middle
        /// of spawnWindEmit for a wind-driven emitter.
        static float Rate(Dictionary<string, object> e)
        {
            float period = (float)Num(e, "spawnPeriodSec", 1);
            Vector2 group = Range(e, "spawnGroupSize", 1);
            float keep = Mathf.Clamp01((float)Num(e, "spawnProbability", 100) * 0.01f);
            float rate = keep * Mathf.Max((group.x + group.y) * 0.5f, 0f) / Mathf.Max(period, 1e-4f);
            // 2026-11-05 (fx-parity): no wind multiplier. Bits 0x2 / 0x4 scale the rate by spawnWindEmit as the
            // wind blows between spawnWindSpeed's bounds; with no GW2 wind (an avatar, castlemist's reference sim)
            // the rate is the base one. The middle of spawnWindEmit made 55436's flames 4.5x too many (Measure).
            return rate;
        }

        /// Groups this far apart or more show as pulses: emitted as bursts (faster ones stay a rate).
        const float PulsePeriod = 0.05f;

        /// A wind-free periodic emitter whose groups come at least PulsePeriod apart.
        static bool Pulsed(Dictionary<string, object> e)
        {
            return !Flag(e, "emitterFlags", 0x8) && !Flag(e, "emitterFlags", 0x2) && !Flag(e, "emitterFlags", 0x4) &&
                   Num(e, "spawnPeriodSec", 0) >= PulsePeriod;
        }

        /// One group at @p time, repeated @p cycles times (0: forever) every spawnPeriodSec, at spawnProbability.
        static ParticleSystem.Burst GroupBurst(Dictionary<string, object> e, float time, int cycles)
        {
            Vector2 group = Range(e, "spawnGroupSize", 1);
            float keep = Mathf.Clamp01((float)Num(e, "spawnProbability", 100) * 0.01f);
            float period = Mathf.Max((float)Num(e, "spawnPeriodSec", 1), 1e-3f);
            return new ParticleSystem.Burst(time, (short)Mathf.Max(0, Mathf.RoundToInt(group.x)), (short)Mathf.Max(0, Mathf.RoundToInt(group.y)),
                                            cycles, period) { probability = keep };
        }

        /// Emission over one loop of the clip from the bone's visibility keys (null: visible
        /// throughout). Bursts: one group at each hidden -> visible change; otherwise the rate while
        /// visible. @p loops repeats with the clip; else the system plays once (a burst) or runs.
        static void Timing(ParticleSystem ps, Dictionary<string, object> e, List<object> keys, float duration, bool loops)
        {
            var main = ps.main;
            var em = ps.emission;
            bool burst = Flag(e, "emitterFlags", 0x8);
            var rises = new List<float>();
            var spans = new List<Vector2>();   // visible intervals within [0, duration]
            if (keys == null) { rises.Add(0f); spans.Add(new Vector2(0f, float.MaxValue)); }
            else
            {
                bool visible = true;
                float start = 0f;
                rises.Add(0f);
                foreach (object k in keys)
                {
                    float t = k is double d ? (float)d : 0f;
                    visible = !visible;
                    if (visible) { rises.Add(t); start = t; }
                    else
                    {
                        // a key at the rise's own time hides the bone before anything spawns
                        if (t <= start) rises.RemoveAt(rises.Count - 1);
                        else spans.Add(new Vector2(start, t));
                    }
                }
                if (visible) spans.Add(new Vector2(start, float.MaxValue));
            }
            float rate = Rate(e);
            if (burst)
            {
                Vector2 group = Range(e, "spawnGroupSize", 1);
                float keep = Mathf.Clamp01((float)Num(e, "spawnProbability", 100) * 0.01f);
                var bursts = new List<ParticleSystem.Burst>();
                foreach (float t in rises)
                    if (!loops || t < duration)
                        bursts.Add(new ParticleSystem.Burst(t, (short)Mathf.Max(0, Mathf.RoundToInt(group.x)),
                                                            (short)Mathf.Max(0, Mathf.RoundToInt(group.y)), 1, 0.01f) { probability = keep });
                em.rateOverTime = 0f;
                em.SetBursts(bursts.ToArray());
                main.loop = loops;
                main.prewarm = false;
                main.duration = loops ? duration : Mathf.Max(main.startLifetime.constantMax, 0.05f);
                return;
            }
            em.SetBursts(new ParticleSystem.Burst[0]);
            if (Pulsed(e))
            {
                float period = (float)Num(e, "spawnPeriodSec", 1);
                em.rateOverTime = 0f;
                main.startDelay = 0f;
                if (!loops)
                {
                    // no clip: visible throughout (or never), a group every period from one period in
                    if (spans.Count > 0) em.SetBursts(new[] { GroupBurst(e, 0f, 1) });
                    main.loop = true;
                    main.prewarm = false;
                    main.duration = period;
                    main.startDelay = period;
                    return;
                }
                var pb = new List<ParticleSystem.Burst>();
                foreach (Vector2 sp in spans)
                {
                    // 2026-11-06: a bone a clip shows spawns its first group as it shows (then one per period),
                    // not one period in: Scorched Aftermath's GlowFlat (visible 0-0.13 s, period 1 s) is the pale
                    // ground flash the game shows at once (video 2026-11-05 204.4 s); one period in, it never came.
                    float a = sp.x, b = Mathf.Min(sp.y, duration);
                    if (a >= b && !(a == 0f && b > 0f)) continue;
                    int n = Mathf.Max(1, Mathf.FloorToInt((b - a) / period) + 1);
                    pb.Add(GroupBurst(e, a, n));
                }
                em.SetBursts(pb.ToArray());
                main.loop = true;
                main.prewarm = false;
                main.duration = duration;
                return;
            }
            if (!loops)
            {
                bool on = spans.Count > 0;
                em.rateOverTime = on ? rate : 0f;
                main.loop = true;
                main.prewarm = on;
                main.duration = Mathf.Max(main.startLifetime.constantMax, 1f);
                return;
            }
            // the rate as a step curve over the clip (normalised time)
            var curve = new AnimationCurve();
            float prev = -1f;
            for (int i = 0; i <= 64; ++i)
            {
                float t = duration * i / 64f, v = 0f;
                foreach (Vector2 s in spans) if (t >= s.x && t < s.y) v = 1f;
                if (v != prev) { var kf = new Keyframe(i / 64f, v, 0f, 0f) { weightedMode = WeightedMode.None }; curve.AddKey(kf); prev = v; }
            }
            for (int i = 0; i < curve.length; ++i) AnimationUtility.SetKeyLeftTangentMode(curve, i, AnimationUtility.TangentMode.Constant);
            for (int i = 0; i < curve.length; ++i) AnimationUtility.SetKeyRightTangentMode(curve, i, AnimationUtility.TangentMode.Constant);
            em.rateOverTime = new ParticleSystem.MinMaxCurve(rate, curve);
            main.loop = true;
            main.prewarm = false;
            main.duration = duration;
        }

        static void Shape(ParticleSystem ps, Dictionary<string, object> e)
        {
            var sh = ps.shape;
            Vector2 rad = Range(e, "spawnRadius", 0);
            float min = Mathf.Max(rad.x, 0f), max = Mathf.Max(rad.y, 0f);
            sh.enabled = true;
            sh.randomDirectionAmount = 0f;
            sh.alignToDirection = false;
            // GW2's shapes lie in the model's XY plane (Z is up / down there, Y here): Unity's circle
            // and edge lie in XY, turned flat.
            sh.rotation = new Vector3(90f, 0f, 0f);
            switch ((int)Num(e, "spawnShape", 6))
            {
                case 0:   // disc: radius min..max
                    sh.shapeType = ParticleSystemShapeType.Circle;
                    sh.radius = Mathf.Max(max, 0.001f);
                    sh.radiusThickness = max > 0 ? Mathf.Clamp01((max - min) / max) : 1f;
                    break;
                case 1:   // line along X, max long, min thick
                    sh.shapeType = ParticleSystemShapeType.Box;
                    sh.rotation = Vector3.zero;
                    sh.scale = new Vector3(Mathf.Max(max * 2f, 0.001f), Mathf.Max(min * 2f, 0.001f), Mathf.Max(min * 2f, 0.001f));
                    break;
                case 3:   // flat rectangle: half-sizes max (X) by min (Y)
                    sh.shapeType = ParticleSystemShapeType.Rectangle;
                    sh.scale = new Vector3(Mathf.Max(max * 2f, 0.001f), Mathf.Max(min * 2f, 0.001f), 1f);
                    break;
                case 4:   // sphere: radius min..max
                    sh.shapeType = ParticleSystemShapeType.Sphere;
                    sh.rotation = Vector3.zero;
                    sh.radius = Mathf.Max(max, 0.001f);
                    sh.radiusThickness = max > 0 ? Mathf.Clamp01((max - min) / max) : 1f;
                    break;
                case 5:   // cylinder: a ring at min, risen up to max
                    sh.shapeType = ParticleSystemShapeType.Box;
                    sh.rotation = Vector3.zero;
                    sh.position = new Vector3(0f, max * 0.5f, 0f);
                    sh.scale = new Vector3(Mathf.Max(min * 2f, 0.001f), Mathf.Max(max, 0.001f), Mathf.Max(min * 2f, 0.001f));
                    break;
                case 2:
                case 6:   // the model's surface: no mesh here, a sphere of the radius
                    sh.shapeType = ParticleSystemShapeType.Sphere;
                    sh.rotation = Vector3.zero;
                    sh.radius = Mathf.Max(max, 0.001f);
                    break;
                default:
                    sh.enabled = false;
                    break;
            }
        }

        /// @p cl: the cloud's drift, already in the emitter's frame and units (Build). @p gain
        /// multiplies the emitter's own velocity and acceleration (the joint scale under flags 0x4).
        static void Motion(ParticleSystem ps, Dictionary<string, object> e, CloudInfo cl, float gain)
        {
            Vector3 vMin, vMax, aMin, aMax;
            DirRange(e, "velocity", out vMin, out vMax);
            DirRange(e, "acceleration", out aMin, out aMax);
            vMin *= gain; vMax *= gain; aMin *= gain; aMax *= gain;
            // 2026-11-05 (fx-parity): GrCloud / castlemist's reference sim integrate v += a dt, then
            // v *= 1 - drag dt: v(t) = v0 e^(-k t) + (a / k)(1 - e^(-k t)) (k = emitter + cloud drag; a t
            // without drag). As velocity-over-lifetime curves, the start velocity random between the axis's
            // two curves and the acceleration term shared, over the mean life (Shuriken's curves run on
            // normalised age). The force module, the speed modifier and the limit-velocity drag stacked two
            // dampings (Measure: 1764428's falling pages at 0.23x speed).
            var v = ps.velocityOverLifetime;
            v.enabled = true;
            v.space = ParticleSystemSimulationSpace.Local;
            // the acceleration's per-axis range rides the same random as the start velocity (a lo / hi curve each):
            // its mean is 0 for a random direction (56940's bubbles, 55222's bits: GW2 gives each particle its own),
            // which left them still (Measure 2026-11-05)
            Vector3 aLo = aMin + cl.Acceleration, aHi = aMax + cl.Acceleration;
            Vector3 a = (aLo + aHi) * 0.5f;
            float k = (float)Num(e, "drag", 0) + cl.Drag;
            Vector2 lifeRange = Range(e, "lifetimeSec", 1f);
            float meanLife = Mathf.Max((lifeRange.x + lifeRange.y) * 0.5f, 1e-3f);
            Vector3 lo = vMin + cl.Velocity, hi = vMax + cl.Velocity;
            bool moves = lo.sqrMagnitude + hi.sqrMagnitude + aLo.sqrMagnitude + aHi.sqrMagnitude > 1e-10f;
            if (!moves)
            {
                v.x = v.y = v.z = new ParticleSystem.MinMaxCurve(0f);
            }
            else if (k <= 1e-5f && aLo.sqrMagnitude + aHi.sqrMagnitude <= 1e-10f)
            {
                v.x = new ParticleSystem.MinMaxCurve(lo.x, hi.x);
                v.y = new ParticleSystem.MinMaxCurve(lo.y, hi.y);
                v.z = new ParticleSystem.MinMaxCurve(lo.z, hi.z);
            }
            else
            {
                ParticleSystem.MinMaxCurve Axis(float v0lo, float v0hi, float alo, float ahi)
                {
                    var cLo = new AnimationCurve();
                    var cHi = new AnimationCurve();
                    for (int i = 0; i <= 16; ++i)
                    {
                        float u = i / 16f, t = meanLife * u;
                        float E = k > 1e-5f ? Mathf.Exp(-k * t) : 1f;
                        float G = k > 1e-5f ? (1f - E) / k : t;
                        cLo.AddKey(u, v0lo * E + alo * G);
                        cHi.AddKey(u, v0hi * E + ahi * G);
                    }
                    return new ParticleSystem.MinMaxCurve(1f, cLo, cHi);
                }
                v.x = Axis(lo.x, hi.x, aLo.x, aHi.x);
                v.y = Axis(lo.y, hi.y, aLo.y, aHi.y);
                v.z = Axis(lo.z, hi.z, aLo.z, aHi.z);
            }
            v.speedModifier = new ParticleSystem.MinMaxCurve(1f);
            var f = ps.forceOverLifetime;
            f.enabled = false;
            var l = ps.limitVelocityOverLifetime;
            l.enabled = false;
            Vector2 spin = Range(e, "rotationChange", 0);
            if (Mathf.Abs(spin.x) + Mathf.Abs(spin.y) > 1e-4f)
            {
                var ro = ps.rotationOverLifetime;
                ro.enabled = true;
                if (Flag(e, "flags", 0x1000))
                {
                    float m = Mathf.Max(Mathf.Abs(spin.x), Mathf.Abs(spin.y));
                    ro.z = new ParticleSystem.MinMaxCurve(-m * Mathf.Deg2Rad, m * Mathf.Deg2Rad);
                }
                else ro.z = new ParticleSystem.MinMaxCurve(spin.x * Mathf.Deg2Rad, spin.y * Mathf.Deg2Rad);
            }
        }

        /// Velocity (or acceleration) as Unity ranges: each direction axis {min, max}, scaled so a
        /// typical sample has the mean magnitude (the client normalises each sample); zero when
        /// every direction range is zero (the client then gives no velocity at all).
        static void DirRange(Dictionary<string, object> e, string key, out Vector3 min, out Vector3 max)
        {
            min = max = Vector3.zero;
            var rows = List(e, key);
            if (rows.Count < 4) return;
            var lo = new float[3];
            var hi = new float[3];
            bool any = false;
            for (int k = 0; k < 3; ++k)
            {
                double[] r = Pair(rows[k]);
                lo[k] = (float)Math.Min(r[0], r[1]);
                hi[k] = (float)Math.Max(r[0], r[1]);
                if (lo[k] != 0f || hi[k] != 0f) any = true;
            }
            if (!any) return;
            double[] m = Pair(rows[3]);
            float speed = (float)(m[0] + m[1]) * 0.5f;
            var mid = new Vector3((lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f);
            var ext = new Vector3(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) * 0.5f;
            float len = Mathf.Max(mid.magnitude, ext.magnitude * 0.577f, 1e-4f);
            Vector3 a = Conv(new Vector3(lo[0], lo[1], lo[2])) * (speed / len);
            Vector3 b = Conv(new Vector3(hi[0], hi[1], hi[2])) * (speed / len);
            min = Vector3.Min(a, b);
            max = Vector3.Max(a, b);
        }

        /// The start size from the sidecar, x @p k (Fit's scale compensation; Build passes 1). Half-
        /// sizes: X from scaleInitial[0], Y from [1] or X (flags 0x10); a streak (alignment 1) takes
        /// Y as its width and returns length / width for the renderer, else 1. Set whole, never
        /// through startSizeMultiplier: on a two-constant size that setter replaces the maximum.
        static float StartSize(ParticleSystem ps, Dictionary<string, object> e, float k, out Vector2 sx, out Vector2 sy)
        {
            var main = ps.main;
            bool square = Flag(e, "flags", 0x10);
            sx = Range(e, "scaleInitial", 0, 1) * 2f;
            sy = square ? sx : Range(e, "scaleInitial", 1, 1) * 2f;
            ParticleSystem.MinMaxCurve C(Vector2 r) { return new ParticleSystem.MinMaxCurve(Mathf.Max(r.x, 0.01f) * k, Mathf.Max(r.y, 0.01f) * k); }
            float streakLength = 1f;
            if (Stretched(e) && !square)
            {
                // along the motion (client cases 5 and 4): X along the velocity (the stretched billboard's length is its Y size), Y across
                main.startSize3D = true;
                main.startSizeX = C(sy);
                main.startSizeY = C(sx);
                main.startSizeZ = C(sy);
            }
            else if (square)
            {
                main.startSize3D = false;
                main.startSize = C(sx);
            }
            else
            {
                main.startSize3D = true;
                main.startSizeX = C(sx);
                main.startSizeY = C(sy);
                main.startSizeZ = C(sx);
            }
            return streakLength;
        }

        static void ColourAndSize(ParticleSystem ps, Dictionary<string, object> e, Vector2 life, Vector2 sx, Vector2 sy, bool uniform, bool streak = false)
        {
            // colorBegin / colorEnd are {min, max} colours: their middles, blended by the client's
            // weight w(t) (ColourWeight), alpha too, then alpha x the opacity curve
            Color c0 = Mid(e, "colorBegin"), c1 = Mid(e, "colorEnd");
            List<Vector2> op = Curve(e, "opacityCurve");
            uint fileFlags = (uint)Num(e, "flags", 0);
            if (op.Count == 0)   // the client's preset (0 = constant 1), flag 0x80 inverting it
                op = PresetKeys(t => GW2ParticleMath.OpacityPreset((int)Num(e, "opacityCurvePreset", 0), t, fileFlags));
            float period = (float)Num(e, "colorPeriod", Num(e, "colorPeriodSec", 1));
            double[] fo = Arr(e, "colorFalloff");   // as stored: the order matters
            Vector2 falloff = fo.Length >= 2 ? new Vector2((float)fo[0], (float)fo[1]) : new Vector2(0f, 1f);
            const int samples = 128;
            var ws = new List<Vector2>();
            var alphas = new List<Vector2>();
            float wMean = 0f;
            for (int i = 0; i <= samples; ++i)
            {
                float t = i / (float)samples;
                float w = GW2ParticleMath.ColourWeight(t, period, falloff.x, falloff.y);
                ws.Add(new Vector2(t, w));
                wMean += w / (samples + 1);
            }
            // A colour bouncing more than 3 times a life is a flicker the 8 gradient keys cannot
            // follow: its mean colour instead.
            bool flicker = period > 0f && period < 1f / 6f;
            for (int i = 0; i <= samples; ++i)
            {
                float t = i / (float)samples, w = flicker ? wMean : ws[i].y;
                alphas.Add(new Vector2(t, Mathf.Clamp01(Mathf.Lerp(c0.a, c1.a, w) * Mathf.Clamp01(CurveAt(op, t)))));
            }
            var g = new Gradient();
            var ck = new List<GradientColorKey>();
            foreach (Vector2 k in flicker ? new List<Vector2> { new Vector2(0, wMean), new Vector2(1, wMean) } : Reduce(ws, 8))
            {
                Color c = Color.Lerp(c0, c1, k.y);
                ck.Add(new GradientColorKey(new Color(c.r, c.g, c.b), k.x));
            }
            var ak = new List<GradientAlphaKey>();
            foreach (Vector2 k in Reduce(alphas, 8)) ak.Add(new GradientAlphaKey(k.y, k.x));
            g.SetKeys(ck.ToArray(), ak.ToArray());
            var col = ps.colorOverLifetime;
            col.enabled = true;
            col.color = new ParticleSystem.MinMaxGradient(g);

            // size: (start + scaleChange x age) x scaleCurve (0..1 in the client), per axis
            float meanLife = (life.x + life.y) * 0.5f;
            Vector2 dx = Range(e, "scaleChange", 0, 0) * 2f, dy = Range(e, "scaleChange", 1, 0) * 2f;
            if (Flag(e, "flags", 0x10)) dy = dx;
            // relative to the start size StartSize actually sets (each bound at least 0.01): a 1e-3 floor here made
            // a zero-width start (57469's rays, scaleInitial.x 0) grow 10x too wide (Measure 2026-11-05)
            float StartMean(Vector2 r) { return (Mathf.Max(r.x, 0.01f) + Mathf.Max(r.y, 0.01f)) * 0.5f; }
            float gx = (dx.x + dx.y) * 0.5f * meanLife / StartMean(sx);
            float gy = (dy.x + dy.y) * 0.5f * meanLife / StartMean(sy);
            // a streak (not square): the width (x) is GW2's Y, the length (y) GW2's X (StartSize)
            if (streak && !uniform) { float t = gx; gx = gy; gy = t; }
            List<Vector2> sc = Curve(e, "scaleCurve");
            int scalePreset = (int)Num(e, "scaleCurvePreset", 0);
            if (sc.Count == 0 && scalePreset == 0 && Mathf.Abs(gx) < 1e-3f && Mathf.Abs(gy) < 1e-3f) return;
            if (sc.Count == 0)   // the client's preset, flags 0x400 (reversed) / 0x200 (inverted)
                sc = PresetKeys(t => GW2ParticleMath.ScalePreset(scalePreset, t, fileFlags));
            AnimationCurve Grow(float k)
            {
                var c = new AnimationCurve();
                foreach (Vector2 p in sc) c.AddKey(Mathf.Clamp01(p.x), Mathf.Max(0f, Mathf.Clamp01(p.y) * (1f + k * Mathf.Clamp01(p.x))));
                if (c.length == 1) c.AddKey(1f, c.keys[0].value);
                return c;
            }
            var so = ps.sizeOverLifetime;
            so.enabled = true;
            if (uniform || Mathf.Abs(gx - gy) < 1e-3f) so.size = new ParticleSystem.MinMaxCurve(1f, Grow(gx));
            else
            {
                so.separateAxes = true;
                so.x = new ParticleSystem.MinMaxCurve(1f, Grow(gx));
                so.y = new ParticleSystem.MinMaxCurve(1f, Grow(gy));
                so.z = new ParticleSystem.MinMaxCurve(1f, Grow(gx));
            }
        }

        static void Sheet(ParticleSystem ps, Dictionary<string, object> e)
        {
            var fb = Obj(e, "flipbook");
            if (fb == null) return;
            int cols = (int)Num(fb, "columns", 1), rows = (int)Num(fb, "rows", 1), count = (int)Num(fb, "count", 1), first = (int)Num(fb, "start", 0);
            float fps = (float)Num(fb, "fps", 0);
            if (cols < 1 || rows < 1 || count < 1 || cols * rows < 2) return;
            int total = cols * rows;
            var t = ps.textureSheetAnimation;
            t.enabled = true;
            t.mode = ParticleSystemAnimationMode.Grid;
            t.numTilesX = cols;
            t.numTilesY = rows;
            t.animation = ParticleSystemAnimationType.WholeSheet;
            float a = (float)first / total, b = (float)Math.Min(first + count, total) / total;
            if (count == 1)
            {
                t.frameOverTime = new ParticleSystem.MinMaxCurve(a);   // one fixed cell
                return;
            }
            if (fps > 0.01f)
            {
                t.timeMode = ParticleSystemAnimationTimeMode.FPS;
                t.fps = fps;
                t.startFrame = new ParticleSystem.MinMaxCurve(first, first + count - 1);
                t.frameOverTime = new ParticleSystem.MinMaxCurve(1f, AnimationCurve.Linear(0, a, 1, b));
            }
            else t.frameOverTime = new ParticleSystem.MinMaxCurve(1f, AnimationCurve.Linear(0, a, 1, b - 1e-4f));
        }

        static MaterialContext builtCtx;
        static readonly HashSet<string> built = new HashSet<string>();

        /// The cloud's material on Castlemist/GW2 Particle, one .mat per atlas rect.
        static Material MaterialFor(MaterialContext ctx, MaterialsFile.MaterialEntry me, string modelFolder, string matFolder, Vector4 rect)
        {
            bool full = rect.x <= 0 && rect.y <= 0 && rect.z >= 1 && rect.w >= 1 || rect.z <= rect.x || rect.w <= rect.y;
            string suffix = full ? "" : "_" + string.Format(CultureInfo.InvariantCulture, "{0:0.###}_{1:0.###}_{2:0.###}_{3:0.###}", rect.x, rect.y, rect.z, rect.w).Replace('.', 'p');
            string path = matFolder + "/" + me.FileName + "_fx" + suffix + ".mat";
            // Rebuilt in place (same GUID) once per import, so a shader or builder change reaches
            // existing .mats; later instances of the model reuse it.
            if (builtCtx != ctx) { builtCtx = ctx; built.Clear(); }
            Material mat = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (mat != null && built.Contains(path)) return mat;
            built.Add(path);
            mat = CastlemistMaterials.BuildParticleMaterial(ctx, me, modelFolder, false, null, path);
            // Interim until the particle shader has a nebula family: AMATs such as 728777 have no
            // diffuse, their shape is the mask (a cloud flipbook) over a tiled background and a
            // perturb flow. The mask alone draws the shape instead of a solid white quad.
            MaterialsFile.Extra mask = me.Map("baseColor") == null && !mat.GetTexture("_MainTex") ? me.ExtraOf("mask") : null;
            if (mask != null)
            {
                PoiyomiMaterials.SetTex(ctx, mat, "_MainTex", modelFolder, mask.Map, Path.GetFileName(modelFolder) + "/" + me.Name);
                EditorUtility.SetDirty(mat);
            }
            if (!full)
            {
                // texCoordRect (u0, v0, u1, v1), v from the image bottom as in Unity
                // (the Tome atlas 1653632: SpawnFlare 0.37..0.5 is its flare strip only so).
                mat.SetTextureScale("_MainTex", new Vector2(rect.z - rect.x, rect.w - rect.y));
                mat.SetTextureOffset("_MainTex", new Vector2(rect.x, rect.y));
                EditorUtility.SetDirty(mat);
            }
            return mat;
        }

        /// "GW2 FX <bone> <cloud>.<emitter>[ abs]" -> its parts.
        internal static bool ParseName(string name, out string bone, out int cloud, out int emitter)
        {
            bone = null; cloud = emitter = -1;
            string s = name.Substring(ObjectPrefix.Length);
            if (s.EndsWith(AbsoluteTag, StringComparison.Ordinal)) s = s.Substring(0, s.Length - AbsoluteTag.Length);
            int sp = s.LastIndexOf(' ');
            if (sp < 0) return false;
            string[] ix = s.Substring(sp + 1).Split('.');
            if (ix.Length != 2 || !int.TryParse(ix[0], out cloud) || !int.TryParse(ix[1], out emitter)) return false;
            bone = s.Substring(0, sp);
            if (bone == "cloud") bone = null;
            return true;
        }

        // ---- GW2 model space (X east, Y north, Z down) -> Unity (map_to_unity: x, -z, y) ----
        static Vector3 Conv(Vector3 g) { return new Vector3(g.x, -g.z, g.y); }

        /// The model root carries the FBX axis conversion (Conv as a rotation: +90 about X), so its
        /// local axes are GW2's.
        static bool IsGw2Frame(Transform model)
        {
            return Quaternion.Angle(model.localRotation, Quaternion.Euler(90f, 0f, 0f)) < 1f;
        }

        /// joint (3x3 row-major, model = joint * local) times the emitter's 3x4 transform, as a 3x4
        /// in the transform's layout. Either may be null (identity); null when both are.
        internal static double[] JointTimesTransform(double[] joint, double[] t)
        {
            if (joint == null) return t;
            var r = new double[12];
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 4; ++col)
                {
                    double v = 0;
                    for (int k = 0; k < 3; ++k)
                    {
                        double tk = t != null ? t[k * 4 + col] : (k == col ? 1.0 : 0.0);
                        v += joint[row * 3 + k] * tk;
                    }
                    r[row * 4 + col] = v;
                }
            return r;
        }

        /// The geometric mean of the three axis lengths of a 3x4 matrix (castlemist's jointScale).
        internal static float MeanScale(double[] m)
        {
            double volume = 1;
            for (int col = 0; col < 3; ++col)
                volume *= Math.Sqrt(m[col] * m[col] + m[4 + col] * m[4 + col] + m[8 + col] * m[8 + col]);
            double s = Math.Pow(volume, 1.0 / 3.0);
            return double.IsNaN(s) || double.IsInfinity(s) ? 1f : (float)s;
        }

        static Quaternion ConvRot(double[] t)
        {
            // rows of the 3x4 emitter matrix; columns are its axes in model space
            var cx = Conv(new Vector3((float)t[0], (float)t[4], (float)t[8]));
            var cy = Conv(new Vector3((float)t[1], (float)t[5], (float)t[9]));
            var cz = Conv(new Vector3((float)t[2], (float)t[6], (float)t[10]));
            // Unity axes x, y, z come from GW2 x, -z, y
            Vector3 uy = -cz, uz = cy;
            if (uy.sqrMagnitude < 1e-8f || uz.sqrMagnitude < 1e-8f) return Quaternion.identity;
            return Quaternion.LookRotation(uz.normalized, uy.normalized);
        }

        // ---- JSON helpers ----
        static List<object> List(Dictionary<string, object> d, string k)
        {
            object v; return d.TryGetValue(k, out v) && v is List<object> l ? l : new List<object>();
        }
        static Dictionary<string, object> Obj(Dictionary<string, object> d, string k)
        {
            object v; return d.TryGetValue(k, out v) ? v as Dictionary<string, object> : null;
        }
        static bool Has(Dictionary<string, object> d, string k) { object v; return d.TryGetValue(k, out v) && v != null; }
        static double Num(Dictionary<string, object> d, string k, double def)
        {
            object v; return d.TryGetValue(k, out v) && v is double x ? x : def;
        }
        static bool Flag(Dictionary<string, object> d, string k, uint bit) { return ((uint)Num(d, k, 0) & bit) != 0; }
        static bool Bool(Dictionary<string, object> d, string k) { object v; return d.TryGetValue(k, out v) && v is bool b && b; }
        static string Str(Dictionary<string, object> d, string k) { object v; return d.TryGetValue(k, out v) ? v as string : null; }
        static double[] Arr(Dictionary<string, object> d, string k)
        {
            var l = List(d, k);
            var r = new double[l.Count];
            for (int i = 0; i < l.Count; ++i) r[i] = l[i] is double x ? x : 0;
            return r;
        }
        static double[] Pair(object o)
        {
            var l = o as List<object>;
            if (l == null || l.Count < 2) return new double[] { 0, 0 };
            return new[] { l[0] is double a ? a : 0, l[1] is double b ? b : 0 };
        }
        static Vector3 Vec(Dictionary<string, object> d, string k)
        {
            double[] a = Arr(d, k);
            return a.Length >= 3 ? new Vector3((float)a[0], (float)a[1], (float)a[2]) : Vector3.zero;
        }
        /// A {min, max} pair, sorted; @p def for both when absent.
        static Vector2 Range(Dictionary<string, object> d, string k, float def)
        {
            if (!Has(d, k)) return new Vector2(def, def);
            double[] p = Pair(d[k]);
            return new Vector2((float)Math.Min(p[0], p[1]), (float)Math.Max(p[0], p[1]));
        }
        /// Row @p row of an array of {min, max} pairs (scaleInitial, scaleChange).
        static Vector2 Range(Dictionary<string, object> d, string k, int row, float def)
        {
            var l = List(d, k);
            if (row >= l.Count) return new Vector2(def, def);
            double[] p = Pair(l[row]);
            return new Vector2((float)Math.Min(p[0], p[1]), (float)Math.Max(p[0], p[1]));
        }
        static Vector4 Rect4(Dictionary<string, object> d)
        {
            double[] a = Arr(d, "texCoordRect");
            return a.Length >= 4 ? new Vector4((float)a[0], (float)a[1], (float)a[2], (float)a[3]) : new Vector4(0, 0, 1, 1);
        }
        /// colorBegin / colorEnd: [min RGBA, max RGBA]; their middle.
        static Color Mid(Dictionary<string, object> d, string k)
        {
            var l = List(d, k);
            Color C(int i)
            {
                if (i >= l.Count || !(l[i] is List<object> c) || c.Count < 4) return i == 0 ? Color.white : C(0);
                float F(int j) { return c[j] is double x ? Mathf.Clamp01((float)x) : 1f; }
                return new Color(F(0), F(1), F(2), F(3));
            }
            return Color.Lerp(C(0), C(1), 0.5f);
        }
        static List<Vector2> Curve(Dictionary<string, object> d, string k)
        {
            var r = new List<Vector2>();
            foreach (object o in List(d, k))
                if (o is Dictionary<string, object> key) r.Add(new Vector2((float)Num(key, "t", 0), (float)Num(key, "value", 1)));
            r.Sort((a, b) => a.x.CompareTo(b.x));
            return r;
        }
        /// At most @p n keys (a gradient takes 8), keeping the first and last.
        /// The client's colour weight at life fraction @p t (0x140ad3a30): with m = t mod period and
        /// n = floor(t / period), x = m / period on even n and 1 - m / period on odd n (a ping-pong;
        /// period 0: x = 0), remapped from [falloff.x, falloff.y] to [0, 1] and clamped
        /// File alignment 1 (case 5, an axis billboard along the motion) and 2 (case 4, along the
        /// on-screen motion): both lie along the velocity, as Shuriken's Stretch mode does.
        static bool Stretched(Dictionary<string, object> e)
        {
            int c = GW2ParticleMath.AlignmentCase((int)Num(e, "alignmentType", 0));
            return c == 5 || c == 4;
        }

        /// A client preset as curve keys over the life (33 samples).
        static List<Vector2> PresetKeys(Func<float, float> f)
        {
            var keys = new List<Vector2>();
            for (int i = 0; i <= 32; ++i) { float t = i / 32f; keys.Add(new Vector2(t, f(t))); }
            return keys;
        }

        /// A piecewise-linear curve through @p keys sampled at @p t.
        static float CurveAt(List<Vector2> keys, float t)
        {
            if (keys.Count == 0) return 1f;
            if (t <= keys[0].x) return keys[0].y;
            for (int i = 1; i < keys.Count; ++i)
                if (t <= keys[i].x)
                {
                    float span = keys[i].x - keys[i - 1].x;
                    return span > 1e-6f ? Mathf.Lerp(keys[i - 1].y, keys[i].y, (t - keys[i - 1].x) / span) : keys[i].y;
                }
            return keys[keys.Count - 1].y;
        }

        /// At most @p n of the dense samples @p s: the ends, then repeatedly the sample farthest
        /// from the line the kept ones draw (Unity's gradients take 8 keys).
        static List<Vector2> Reduce(List<Vector2> s, int n)
        {
            if (s.Count <= n) return s;
            var keep = new List<int> { 0, s.Count - 1 };
            while (keep.Count < n)
            {
                keep.Sort();
                int best = -1;
                float err = 1e-4f;
                for (int k = 1; k < keep.Count; ++k)
                    for (int i = keep[k - 1] + 1; i < keep[k]; ++i)
                    {
                        Vector2 a = s[keep[k - 1]], b = s[keep[k]];
                        float f = (s[i].x - a.x) / Mathf.Max(b.x - a.x, 1e-6f);
                        float d = Mathf.Abs(s[i].y - Mathf.Lerp(a.y, b.y, f));
                        if (d > err) { err = d; best = i; }
                    }
                if (best < 0) break;
                keep.Add(best);
            }
            keep.Sort();
            var r = new List<Vector2>();
            foreach (int i in keep) r.Add(s[i]);
            return r;
        }

        static Transform FindDeep(Transform t, string name)
        {
            if (t.name == name) return t;
            foreach (Transform c in t)
            {
                Transform f = FindDeep(c, name);
                if (f != null) return f;
            }
            return null;
        }
    }
}
