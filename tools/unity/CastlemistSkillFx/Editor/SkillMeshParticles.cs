// castlemist skill FX: effect meshes drawn as mesh particles (2026-11-07).
//
// The user: "if a mesh doesnt have an animation it NEEDS to be drawn as a mesh particle to keep our actual mesh count
// down", and "if they have to stay meshes find a way to make them work as a particle". 885 SkinnedMeshRenderers sat
// in the 644 Guardian prefabs; nearly all of them are rigid: every vertex 100 % on one bone, the bone's animation
// (scale, rotation, position) moving the whole mesh.
//
// Such a mesh is baked into its bone's space with the bindpose (or, when that bone never moves against the mesh's own
// object, into that object's space) and drawn by a ParticleSystem holding one particle that never dies: local
// simulation space, hierarchy scaling, render mode Mesh aligned Local, so the particle carries the bone's animated
// TRS exactly as the skin did (lab check 2026-11-07: Unity applies the parents' scale and rotation, even moved after
// the simulation step, to a local-space mesh particle). Its GameObject keeps the renderer's name, so the clip's
// meshVis toggles and material curves (WithConstants, built after this) bind it as ParticleSystemRenderer; the
// importer's clips are written after the conversion, so nothing is left bound to SkinnedMeshRenderer.
// A mesh rigid per vertex to a few bones (MaxSplitBones) is split into one particle per bone.
//
// The shader side (GW2Core.cginc / GW2 Distort.shader, _MeshParticle): mesh particles arrive in world space, so the
// object space some blocks read is baked: the custom vertex streams (Streams) put UV0-3 in TEXCOORD0-3.xy and the
// particle centre (the object origin) in TEXCOORD5; _MeshParticleObj bakes the object position into UV2/UV3, or for a
// volume decal the inverse matrix's rows (normal = object +Z, tangent = object +X). Unity reads mesh colours for
// particles as Color32 only (float colours came out as garbage), so the baked mesh stores them that way.
//
// Kept as SkinnedMeshRenderers: skins that deform (a vertex on two bones, blend shapes), meshes rigid to more than
// MaxSplitBones bones, and meshes whose object-space shading cannot be rebuilt on a moving bone (Stats lists why).

using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Castlemist.SkillFx
{
    public static class SkillMeshParticles
    {
        /// A mesh rigid per vertex to more bones than this stays skinned (one particle system per bone otherwise).
        public const int MaxSplitBones = 8;

        /// What the conversions of one import did.
        public sealed class Stats
        {
            public int Renderers, Systems, Split, Kept;
            public readonly SortedDictionary<string, int> Why = new SortedDictionary<string, int>(StringComparer.Ordinal);
            public readonly List<string> KeptList = new List<string>();

            public string Line()
            {
                return Renderers + " effect mesh(es) drawn as " + Systems + " mesh particle system(s) (" + Split + " split by bone), " +
                       Kept + " kept as meshes" + (Why.Count == 0 ? "" : ": " + string.Join(", ", Why.Select(kv => kv.Value + " " + kv.Key)));
            }
        }

        public static readonly Stats Last = new Stats();

        public static void Reset()
        {
            Last.Renderers = Last.Systems = Last.Split = Last.Kept = 0;
            Last.Why.Clear();
            Last.KeptList.Clear();
        }

        /// The renderer's streams (GW2Core.cginc, _MeshParticle): UV0-3 in TEXCOORD0-3.xy (each padded to a float4),
        /// the centre in TEXCOORD5.xyz.
        public static readonly List<ParticleSystemVertexStream> Streams = new List<ParticleSystemVertexStream>
        {
            ParticleSystemVertexStream.Position, ParticleSystemVertexStream.Normal, ParticleSystemVertexStream.Tangent,
            ParticleSystemVertexStream.Color,
            ParticleSystemVertexStream.UV, ParticleSystemVertexStream.SizeXY,
            ParticleSystemVertexStream.UV2, ParticleSystemVertexStream.Custom1XY,
            ParticleSystemVertexStream.UV3, ParticleSystemVertexStream.Custom2XY,
            ParticleSystemVertexStream.UV4, ParticleSystemVertexStream.StableRandomXY,
            ParticleSystemVertexStream.Velocity, ParticleSystemVertexStream.Speed,
            ParticleSystemVertexStream.Center,
        };

        /// A mesh this converted (a mesh-mode particle renderer with a _MeshParticle material).
        public static bool IsMeshParticle(Renderer r)
        {
            var p = r as ParticleSystemRenderer;
            if (p == null || p.renderMode != ParticleSystemRenderMode.Mesh) return false;
            Material m = p.sharedMaterial;
            return m != null && m.HasProperty("_MeshParticle") && m.GetFloat("_MeshParticle") > 0.5f;
        }

        /// An effect model's mesh: a mesh or skinned renderer, or one drawn as a mesh particle.
        public static bool IsEffectMesh(Renderer r) => !(r is ParticleSystemRenderer) || IsMeshParticle(r);

        /// Removes the mesh @p r draws (its GameObject when it has no children).
        public static void Remove(Renderer r)
        {
            if (r.transform.childCount == 0) { Object.DestroyImmediate(r.gameObject); return; }
            var ps = r.GetComponent<ParticleSystem>();
            if (ps != null) Object.DestroyImmediate(ps);
            if (r != null) Object.DestroyImmediate(r);
        }

        // ---- what a material's object-space blocks need

        sealed class Needs
        {
            public bool Gw2, Distort, Decal, ObjPos, ObjNormal, Origin, ReadsUv23, Uv1FromUv4;
            public int Mode => Decal ? 3 : ObjNormal ? 2 : ObjPos ? 1 : 0;
        }

        static float F(Material m, string p) => m.HasProperty(p) ? m.GetFloat(p) : 0f;

        static Needs NeedsOf(Material m)
        {
            var n = new Needs();
            if (m == null || m.shader == null) return n;
            n.Gw2 = m.shader.name == "Castlemist/GW2";
            n.Distort = m.shader.name == "Castlemist/GW2 Distort";
            if (n.Distort)
            {
                // its flow modes 7 (2478051's smoke) and 10 read the object origin (cntrpos)
                float mode = m.HasProperty("_FlowRamp") ? m.GetVector("_FlowRamp").x : 0f;
                n.Origin = Mathf.Abs(mode - 7f) < 0.5f || Mathf.Abs(mode - 10f) < 0.5f;
                return n;
            }
            if (!n.Gw2) return n;
            n.Decal = F(m, "_UseVolDecal") > 0.5f;
            n.ObjNormal = F(m, "_UseFlowStep") > 0.5f;
            n.ObjPos = F(m, "_UseRipple") > 0.5f || F(m, "_UseRimGlow") > 0.5f || F(m, "_UseHolo") > 0.5f;
            n.Origin = F(m, "_UseTunnel") > 0.5f || F(m, "_UseFlowEdge") > 0.5f || F(m, "_UseProjFlow") > 0.5f || F(m, "_UseHolo") > 0.5f;
            n.Uv1FromUv4 = F(m, "_UV1FromUV4") > 0.5f;
            // UV2 / UV3: a map's UV set (a _<Map>UV float of 2 or 3), the fire's and the flow step's own reads
            n.ReadsUv23 = F(m, "_UseFire") > 0.5f || F(m, "_UseFlowStep") > 0.5f;
            Shader sh = m.shader;
            for (int k = 0; k < sh.GetPropertyCount() && !n.ReadsUv23; ++k)
            {
                ShaderPropertyType t = sh.GetPropertyType(k);
                string name = sh.GetPropertyName(k);
                if ((t == ShaderPropertyType.Float || t == ShaderPropertyType.Range) && name.EndsWith("UV", StringComparison.Ordinal))
                {
                    // a map's set counts only while its block is on (the defaults name UV2 / UV3 for off blocks)
                    string gate = UvGate(name);
                    if (gate != null && F(m, gate) < 0.5f) continue;
                    // the perturb map is read only for a perturbed colour, mask, mod or emission (CM_Perturb)
                    if (name == "_PerturbUV" && new[] { "_BasePtrb", "_MskPtrb", "_ModPtrb", "_EmissionPtrb" }.All(x => F(m, x) == 0f)) continue;
                    float v = m.GetFloat(name);
                    if (v > 1.5f && v < 3.5f) n.ReadsUv23 = true;
                }
            }
            return n;
        }

        /// The block switch a _<Map>UV float belongs to (GW2Core.cginc); null: read whatever is on.
        static string UvGate(string prop)
        {
            switch (prop)
            {
                case "_PackedMapUV": return "_UsePacked";
                case "_EmissionMapUV": case "_EmissionMaskUV": return "_UseEmission";
                case "_ParallaxUV": case "_OffsetUV": return "_UseParallax";
                case "_InteriorUV": return "_UseInterior";
                case "_DissolveUV": return "_UseDissolve";
                case "_CutoutUV": return "_UseCutout";
                case "_BumpShadeUV": return "_UseBumpShadeTex";
                case "_ScreenUV": return "_UseScreenLayer";
                case "_TwirlRampUV": return "_UseTwirl";
                case "_FrBaseUV": case "_FrMaskUV": case "_FrModUV": case "_FrPerturbUV": return "_UseFresnel";
                case "_TarAddNormalUV": case "_TarRampNormalUV": case "_TarMaskUV": return "_UseTar";
                case "_DyeMaskUV": return "_UseDye";
                case "_VoidFlowUV": case "_VoidUV": return "_UseVoid";
                default: return null;
            }
        }

        // ---- the bones' motion over the model's clips

        sealed class Motion
        {
            readonly Transform root;
            readonly Dictionary<Transform, List<Matrix4x4>> samples = new Dictionary<Transform, List<Matrix4x4>>();

            public Motion(GameObject inst, string fbx, IEnumerable<Transform> watch)
            {
                root = inst.transform;
                var ts = watch.Where(t => t != null).Distinct().ToList();
                foreach (Transform t in ts) samples[t] = new List<Matrix4x4> { Rel(t) };
                var clips = AssetDatabase.LoadAllAssetsAtPath(fbx).OfType<AnimationClip>()
                    .Where(c => !c.name.StartsWith("__preview__", StringComparison.Ordinal)).ToList();
                if (clips.Count == 0 || ts.Count == 0) return;
                AnimationMode.StartAnimationMode();
                try
                {
                    foreach (AnimationClip c in clips)
                    {
                        int n = Mathf.Clamp(Mathf.CeilToInt(c.length * 30f), 1, 240);
                        for (int i = 0; i <= n; ++i)
                        {
                            AnimationMode.BeginSampling();
                            AnimationMode.SampleAnimationClip(inst, c, c.length * i / n);
                            AnimationMode.EndSampling();
                            foreach (Transform t in ts) samples[t].Add(Rel(t));
                        }
                    }
                }
                finally { AnimationMode.StopAnimationMode(); }
            }

            Matrix4x4 Rel(Transform t) => root.worldToLocalMatrix * t.localToWorldMatrix;

            /// @p t's frame never changes against the model's root.
            public bool Fixed(Transform t)
            {
                List<Matrix4x4> s;
                if (t == null || !samples.TryGetValue(t, out s)) return false;
                Matrix4x4 a = s[0];
                foreach (Matrix4x4 b in s)
                    for (int k = 0; k < 15; ++k)
                    {
                        if (k % 4 == 3) continue;   // the bottom row
                        // translation (12-14) in GW2 units, the rotation x scale part relative
                        float tol = k >= 12 ? 0.05f : 1e-3f * Mathf.Max(1f, Mathf.Abs(a[k]));
                        if (Mathf.Abs(a[k] - b[k]) > tol) return false;
                    }
                return true;
            }

            /// @p bone's origin stays at @p obj's origin through every sample.
            public bool SameOrigin(Transform bone, Transform obj)
            {
                List<Matrix4x4> sb, so;
                if (!samples.TryGetValue(bone, out sb) || !samples.TryGetValue(obj, out so)) return false;
                for (int i = 0; i < sb.Count && i < so.Count; ++i)
                {
                    Vector3 o = so[i].inverse.MultiplyPoint3x4(sb[i].MultiplyPoint3x4(Vector3.zero));
                    if (o.magnitude > 0.05f) return false;
                }
                return true;
            }
        }

        // ---- one renderer's plan

        sealed class Part
        {
            public Transform Frame;        // the particle's parent (a bone), or null: on the renderer's own GameObject
            public HashSet<int> Bones;     // the skin's bones of its vertices (null: every vertex, no skinning)
            public string Suffix = "";
        }

        /// Converts the effect meshes of @p inst (an instance of model @p fbx) to mesh particles; meshes go to
        /// @p meshFolder (rebuilt in place), material copies for meshes that share a material with a kept one to
        /// @p matFolder (added to @p entryOf). Returns the particle systems made.
        public static int Convert(GameObject inst, string fbx, string meshFolder, string matFolder,
                                  Dictionary<Material, MaterialsFile.MaterialEntry> entryOf, string tag)
        {
            var renderers = inst.GetComponentsInChildren<Renderer>(true)
                .Where(r => r is SkinnedMeshRenderer || (r is MeshRenderer && r.GetComponent<MeshFilter>() != null)).ToList();
            // a material an earlier import flagged draws as a mesh again unless converted below
            foreach (Material m in renderers.SelectMany(r => r.sharedMaterials)) SetFlags(m, false, 0);
            if (Environment.GetEnvironmentVariable("CM_NO_MESH_PARTICLES") == "1") return 0;   // A/B in the lab
            if (renderers.Count == 0) return 0;

            var watch = new List<Transform>();
            foreach (Renderer r in renderers)
            {
                watch.Add(r.transform);
                if (r is SkinnedMeshRenderer s && s.bones != null) watch.AddRange(s.bones);
            }
            var motion = new Motion(inst, fbx, watch);

            var plans = new Dictionary<Renderer, List<Part>>();
            var kept = new List<Renderer>();
            foreach (Renderer r in renderers)
            {
                string why;
                List<Part> parts = Plan(r, motion, out why);
                if (parts == null)
                {
                    kept.Add(r);
                    Last.Kept++;
                    Last.Why.TryGetValue(why, out int c);
                    Last.Why[why] = c + 1;
                    Last.KeptList.Add(tag + "/" + r.name + ": " + why);
                }
                else plans[r] = parts;
            }
            if (plans.Count == 0) return 0;
            if (PrefabUtility.IsPartOfPrefabInstance(inst))
                PrefabUtility.UnpackPrefabInstance(inst, PrefabUnpackMode.Completely, InteractionMode.AutomatedAction);

            // materials: a converted mesh's material is flagged; shared with a kept mesh, the converted one gets a copy
            var keptMats = new HashSet<Material>(kept.SelectMany(r => r.sharedMaterials).Where(m => m != null));
            var copies = new Dictionary<Material, Material>();
            foreach (Material m in keptMats) SetFlags(m, false, 0);
            Material ParticleMaterial(Material m)
            {
                if (m == null) return null;
                Needs n = NeedsOf(m);
                if (!keptMats.Contains(m)) { SetFlags(m, true, n.Mode); return m; }
                Material c;
                if (copies.TryGetValue(m, out c)) return c;
                string path = matFolder + "/" + m.name + "_ptc.mat";
                c = AssetDatabase.LoadAssetAtPath<Material>(path);
                if (c == null)
                {
                    c = new Material(m) { name = m.name + "_ptc" };
                    AssetDatabase.CreateAsset(c, path);
                }
                else
                {
                    c.shader = m.shader;
                    c.CopyPropertiesFromMaterial(m);
                    c.renderQueue = m.renderQueue;
                }
                SetFlags(c, true, n.Mode);
                if (entryOf != null && entryOf.TryGetValue(m, out MaterialsFile.MaterialEntry me)) entryOf[c] = me;
                copies[m] = c;
                return c;
            }

            var names = new HashSet<string>(StringComparer.Ordinal);
            int systems = 0;
            foreach (KeyValuePair<Renderer, List<Part>> kv in plans)
            {
                Renderer r = kv.Key;
                Mesh src = r is SkinnedMeshRenderer smr ? smr.sharedMesh : r.GetComponent<MeshFilter>().sharedMesh;
                Material mat = ParticleMaterial(r.sharedMaterial);
                Needs needs = NeedsOf(r.sharedMaterial);
                GameObject host = r.gameObject;
                string rname = r.name;
                bool onHost = kv.Value.Any(p => p.Frame == null);
                var meshes = new List<KeyValuePair<Part, Mesh>>();
                foreach (Part p in kv.Value)
                {
                    string baseName = Safe(rname + p.Suffix);
                    string n = baseName;
                    for (int k = 2; !names.Add(n); ++k) n = baseName + "_" + k;
                    meshes.Add(new KeyValuePair<Part, Mesh>(p, Bake(src, r, p, needs, meshFolder + "/" + n + ".asset", n)));
                }
                // the renderer goes; a part in the renderer's own frame takes its GameObject
                if (r is SkinnedMeshRenderer) Object.DestroyImmediate(r);
                else
                {
                    var mf = host.GetComponent<MeshFilter>();
                    Object.DestroyImmediate(r);
                    if (mf != null) Object.DestroyImmediate(mf);
                }
                foreach (KeyValuePair<Part, Mesh> pm in meshes)
                {
                    GameObject go;
                    if (pm.Key.Frame == null) go = host;
                    else
                    {
                        go = new GameObject(rname);
                        go.transform.SetParent(pm.Key.Frame, false);
                    }
                    AddSystem(go, pm.Value, mat);
                    ++systems;
                }
                if (!onHost && host.transform.childCount == 0 && host.GetComponents<Component>().Length == 1) Object.DestroyImmediate(host);
                Last.Renderers++;
                if (kv.Value.Count > 1) Last.Split++;
            }
            Last.Systems += systems;
            return systems;
        }

        static void SetFlags(Material m, bool on, int mode)
        {
            if (m == null || !m.HasProperty("_MeshParticle")) return;
            if (m.GetFloat("_MeshParticle") != (on ? 1f : 0f)) m.SetFloat("_MeshParticle", on ? 1f : 0f);
            if (m.HasProperty("_MeshParticleObj") && m.GetFloat("_MeshParticleObj") != mode) m.SetFloat("_MeshParticleObj", on ? mode : 0);
            EditorUtility.SetDirty(m);
        }

        /// Copies the mesh-particle switches of @p from onto @p to (a material made from it).
        public static void CopyFlags(Material from, Material to)
        {
            foreach (string p in new[] { "_MeshParticle", "_MeshParticleObj" })
                if (from.HasProperty(p) && to.HasProperty(p) && to.GetFloat(p) != from.GetFloat(p)) to.SetFloat(p, from.GetFloat(p));
        }

        /// The particles of @p r (null: kept as a mesh, @p why says why).
        static List<Part> Plan(Renderer r, Motion motion, out string why)
        {
            why = null;
            Material[] ms = r.sharedMaterials;
            Mesh mesh = r is SkinnedMeshRenderer s0 ? s0.sharedMesh : r.GetComponent<MeshFilter>().sharedMesh;
            if (mesh == null) { why = "no mesh"; return null; }
            if (ms.Length != 1 || ms[0] == null || mesh.subMeshCount != 1) { why = "more than one material"; return null; }
            Needs n = NeedsOf(ms[0]);
            if (!n.Gw2 && !n.Distort) { why = "shader " + (ms[0].shader != null ? ms[0].shader.name : "none") + " has no mesh-particle mode"; return null; }
            if (n.ObjNormal) { why = "flow step (object normal + UV2/UV3)"; return null; }
            if (n.Gw2 && !n.Uv1FromUv4 && HasUv(mesh, 4) && !SameUv(mesh, 1, 4)) { why = "UV4 apart from UV1"; return null; }
            bool needChannels = n.ObjPos;
            if (needChannels && n.ReadsUv23) { why = "object position with UV2/UV3 in use"; return null; }

            var smr = r as SkinnedMeshRenderer;
            Transform self = r.transform;
            if (smr == null || smr.bones == null || smr.bones.Length == 0 || mesh.boneWeights.Length == 0)
            {
                // a mesh renderer, or a skin without bones: drawn in its own frame, which moves it either way
                if (n.Decal && !DecalBoxOk(mesh, Matrix4x4.identity, -1)) { why = "volume decal vertex on an axis plane"; return null; }
                return new List<Part> { new Part { Frame = null } };
            }
            if (mesh.blendShapeCount > 0) { why = "blend shapes"; return null; }
            BoneWeight[] bw = mesh.boneWeights;
            var used = new SortedSet<int>();
            foreach (BoneWeight w in bw)
            {
                if (w.weight0 < 0.999f) { why = "deforming skin"; return null; }
                used.Add(w.boneIndex0);
            }
            if (used.Any(b => b >= smr.bones.Length || smr.bones[b] == null)) { why = "missing bone"; return null; }
            if (used.Count > MaxSplitBones) { why = "rigid to more than " + MaxSplitBones + " bones"; return null; }
            Matrix4x4[] bind = mesh.bindposes;
            var parts = new List<Part>();
            bool selfFixed = motion.Fixed(self);
            foreach (int b in used)
            {
                Transform bone = smr.bones[b];
                bool still = selfFixed && motion.Fixed(bone);
                if (n.Decal)
                {
                    // its box is the bone's (DecalBoxRoots): always in the bone's frame
                    if (!DecalBoxOk(mesh, bind[b], b)) { why = "volume decal vertex on an axis plane"; return null; }
                    parts.Add(new Part { Frame = bone, Bones = new HashSet<int> { b } });
                    continue;
                }
                if (still)
                {
                    // never moves against the mesh's object: drawn in that frame (its object space, as the skin's);
                    // every such bone shares the one particle
                    Part own = parts.FirstOrDefault(p => p.Frame == null);
                    if (own == null) parts.Add(own = new Part { Frame = null, Bones = new HashSet<int>() });
                    own.Bones.Add(b);
                    continue;
                }
                if (n.ObjPos) { why = "object-space position on a moving bone"; return null; }
                if (n.Origin && !motion.SameOrigin(bone, self)) { why = "object origin on a moving bone"; return null; }
                parts.Add(new Part { Frame = bone, Bones = new HashSet<int> { b } });
            }
            // a triangle across two bones that move apart stretches: a deforming skin
            int[] tris = mesh.triangles;
            for (int i = 0; i < tris.Length; i += 3)
            {
                int a = bw[tris[i]].boneIndex0, b1 = bw[tris[i + 1]].boneIndex0, c = bw[tris[i + 2]].boneIndex0;
                if (a == b1 && b1 == c) continue;
                if (PartOf(parts, a) != PartOf(parts, b1) || PartOf(parts, b1) != PartOf(parts, c)) { why = "triangles across moving bones"; return null; }
            }
            if (parts.Count > 1)
                foreach (Part p in parts)
                    if (p.Frame != null) p.Suffix = "_" + p.Frame.name;
            return parts;
        }

        static Part PartOf(List<Part> parts, int bone) => parts.FirstOrDefault(p => p.Bones.Contains(bone));

        static bool HasUv(Mesh m, int ch) => m.HasVertexAttribute((VertexAttribute)((int)VertexAttribute.TexCoord0 + ch));

        static bool SameUv(Mesh m, int a, int b)
        {
            var la = new List<Vector2>();
            var lb = new List<Vector2>();
            m.GetUVs(a, la);
            m.GetUVs(b, lb);
            if (la.Count != lb.Count) return false;
            for (int i = 0; i < la.Count; ++i) if ((la[i] - lb[i]).sqrMagnitude > 1e-10f) return false;
            return true;
        }

        /// The shader rebuilds a decal box's inverse matrix from each vertex's object coordinates: none may be ~0.
        static bool DecalBoxOk(Mesh mesh, Matrix4x4 toFrame, int bone)
        {
            Vector3[] vs = mesh.vertices;
            BoneWeight[] bw = bone >= 0 ? mesh.boneWeights : null;
            var pts = new List<Vector3>();
            for (int i = 0; i < vs.Length; ++i)
                if (bw == null || bw[i].boneIndex0 == bone) pts.Add(toFrame.MultiplyPoint3x4(vs[i]));
            if (pts.Count == 0) return false;
            float ext = pts.Max(p => Mathf.Max(Mathf.Abs(p.x), Mathf.Abs(p.y), Mathf.Abs(p.z)));
            return pts.All(p => Mathf.Abs(p.x) > 1e-3f * ext && Mathf.Abs(p.y) > 1e-3f * ext && Mathf.Abs(p.z) > 1e-3f * ext);
        }

        /// Part @p p of @p src in its frame, saved at @p path (the existing asset rebuilt in place, same GUID).
        static Mesh Bake(Mesh src, Renderer r, Part p, Needs n, string path, string name)
        {
            var smr = r as SkinnedMeshRenderer;
            Vector3[] vs = src.vertices, ns = src.normals;
            Vector4[] ts = src.tangents;
            Color32[] cs = src.HasVertexAttribute(VertexAttribute.Color) ? src.colors32 : null;
            BoneWeight[] bw = p.Bones != null ? src.boneWeights : null;
            Matrix4x4[] bind = src.bindposes;
            // vertex i into the part's frame: its bone's space (bindpose), or the renderer's own as skinned in the rest pose
            Matrix4x4 M(int i)
            {
                if (bw == null) return Matrix4x4.identity;
                int b = bw[i].boneIndex0;
                return p.Frame != null ? bind[b] : r.transform.worldToLocalMatrix * smr.bones[b].localToWorldMatrix * bind[b];
            }
            var map = new int[vs.Length];
            var keep = new List<int>();
            for (int i = 0; i < vs.Length; ++i)
            {
                map[i] = -1;
                if (bw != null && !p.Bones.Contains(bw[i].boneIndex0)) continue;
                map[i] = keep.Count;
                keep.Add(i);
            }
            var uv = new List<Vector2>[4];
            for (int ch = 0; ch < 4; ++ch)
            {
                // GW2's UV1 is read from UV4 by the mesh shader (_UV1FromUV4); the particle has no UV4 stream
                int from = ch == 1 && n.Gw2 && n.Uv1FromUv4 && HasUv(src, 4) ? 4 : ch;
                if (!HasUv(src, from)) continue;
                uv[ch] = new List<Vector2>();
                src.GetUVs(from, uv[ch]);
            }
            var pos = new Vector3[keep.Count];
            var nrm = new Vector3[keep.Count];
            var tan = new Vector4[keep.Count];
            var col = cs != null ? new Color32[keep.Count] : null;
            var outUv = new List<Vector2>[4];
            // every channel written: a mesh renderer reads a missing UV set as 0, a particle's UV stream does not
            for (int ch = 0; ch < 4; ++ch) outUv[ch] = new List<Vector2>(keep.Count);
            for (int j = 0; j < keep.Count; ++j)
            {
                int i = keep[j];
                Matrix4x4 m = M(i);
                Vector3 v = m.MultiplyPoint3x4(vs[i]);
                pos[j] = v;
                Vector3 nn = ns != null && ns.Length > i ? m.inverse.transpose.MultiplyVector(ns[i]).normalized : Vector3.up;
                Vector4 t4 = ts != null && ts.Length > i ? ts[i] : new Vector4(1, 0, 0, 1);
                Vector3 tt = m.MultiplyVector(new Vector3(t4.x, t4.y, t4.z)).normalized;
                if (n.Decal)
                {
                    nn = Vector3.forward;                 // object +Z: the shader's u2 row
                    tt = Vector3.right;                   // object +X: u0
                    t4.w = 1f;
                }
                nrm[j] = nn;
                tan[j] = new Vector4(tt.x, tt.y, tt.z, t4.w);
                if (col != null) col[j] = cs[i];
                for (int ch = 0; ch < 4; ++ch)
                {
                    if (n.Mode > 0 && ch == 2) outUv[ch].Add(new Vector2(v.x, v.y));
                    else if (n.Mode > 0 && ch == 3) outUv[ch].Add(new Vector2(v.z, 0f));
                    else outUv[ch].Add(uv[ch] != null ? uv[ch][i] : Vector2.zero);
                }
            }
            int[] tris = src.triangles;
            var outTris = new List<int>(tris.Length);
            for (int k = 0; k < tris.Length; k += 3)
            {
                int a = map[tris[k]], b = map[tris[k + 1]], c = map[tris[k + 2]];
                if (a < 0 || b < 0 || c < 0) continue;
                outTris.Add(a); outTris.Add(b); outTris.Add(c);
            }
            Mesh mesh = AssetDatabase.LoadAssetAtPath<Mesh>(path);
            bool created = mesh == null;
            if (created) mesh = new Mesh();
            mesh.Clear();
            mesh.name = name;
            mesh.indexFormat = keep.Count > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16;
            mesh.vertices = pos;
            mesh.normals = nrm;
            mesh.tangents = tan;
            if (col != null) mesh.colors32 = col;
            for (int ch = 0; ch < 4; ++ch) mesh.SetUVs(ch, outUv[ch]);
            mesh.SetTriangles(outTris, 0);
            mesh.RecalculateBounds();
            if (created)
            {
                EnsureFolder(path.Substring(0, path.LastIndexOf('/')));
                AssetDatabase.CreateAsset(mesh, path);
            }
            else EditorUtility.SetDirty(mesh);
            return mesh;
        }

        /// One particle that never dies, drawing @p mesh with @p mat in @p go's frame.
        static void AddSystem(GameObject go, Mesh mesh, Material mat)
        {
            var ps = go.AddComponent<ParticleSystem>();
            ps.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear);
            var main = ps.main;
            main.duration = 1f;
            main.loop = true;
            main.playOnAwake = true;
            main.startDelay = 0f;
            main.startLifetime = 100000f;
            main.startSpeed = 0f;
            main.startSize = 1f;
            main.startRotation = 0f;
            main.startColor = Color.white;
            main.gravityModifier = 0f;
            main.maxParticles = 1;
            main.simulationSpace = ParticleSystemSimulationSpace.Local;
            main.scalingMode = ParticleSystemScalingMode.Hierarchy;
            var em = ps.emission;
            em.rateOverTime = 0f;
            em.SetBursts(new[] { new ParticleSystem.Burst(0f, 1) });
            var shape = ps.shape;
            shape.enabled = false;
            var r = go.GetComponent<ParticleSystemRenderer>();
            r.renderMode = ParticleSystemRenderMode.Mesh;
            r.mesh = mesh;
            r.sharedMaterial = mat;
            r.alignment = ParticleSystemRenderSpace.Local;
            r.enableGPUInstancing = false;   // the CPU path: world-space vertices and the custom streams above
            r.SetActiveVertexStreams(Streams);
            r.sortMode = ParticleSystemSortMode.None;
            r.shadowCastingMode = ShadowCastingMode.Off;
            r.receiveShadows = false;
        }

        static string Safe(string s)
        {
            foreach (char c in System.IO.Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            return s;
        }

        static void EnsureFolder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            int slash = path.LastIndexOf('/');
            EnsureFolder(path.Substring(0, slash));
            AssetDatabase.CreateFolder(path.Substring(0, slash), path.Substring(slash + 1));
        }
    }
}
