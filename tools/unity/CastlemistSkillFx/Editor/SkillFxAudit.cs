// castlemist skill FX: a health and cost audit of imported skill prefabs (2026-11-06).
//
// Castlemist > Skill FX > Audit Prefabs... (or SkillFxAudit.Batch with -castlemistAuditRoot <folder>
// [-castlemistAuditOut <file.csv>]) scans every prefab under a folder and writes one CSV row per
// prefab plus a summary next to it:
//   * broken: renderers with a null / error / failed-to-compile shader, empty material slots, a
//     particle renderer whose material has no _MainTex (draws as a solid quad), mesh renderers without
//     a mesh, missing scripts, Light components (NEVER on avatars), audio sources without a clip;
//   * cost: particle systems, the sum of their max particles, mesh particle triangles, mesh renderers,
//     skinned meshes, triangles, material slots, distinct materials, distinct textures (and their
//     memory), audio sources, animators, constraints;
//   * the VRChat PC performance rank those counts reach (the SDK's PC limits, 2026: Excellent / Good /
//     Medium / Poor, else Very Poor), the worst stat named.
// Nothing is changed.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

namespace Castlemist.SkillFx
{
    public static class SkillFxAudit
    {
        public sealed class Row
        {
            public string Path, Name;
            public int ParticleSystems, MaxParticles, MeshParticleTris, MeshRenderers, Skinned, Tris, MaterialSlots, Materials,
                       Textures, AudioSources, Animators, Constraints, Lights, MissingScripts, NullMaterials, BadShaders,
                       NoMainTex, NoMesh, NoClip;
            public long TextureBytes;
            public string Rank, RankBy;
            public List<string> Problems = new List<string>();
        }

        // VRChat PC performance limits (Excellent, Good, Medium, Poor); above Poor is Very Poor.
        static readonly (string stat, int[] lim)[] Limits =
        {
            ("triangles", new[] { 32000, 70000, 70000, 70000 }),
            ("skinned meshes", new[] { 1, 2, 8, 16 }),
            ("meshes", new[] { 4, 8, 16, 24 }),
            ("material slots", new[] { 4, 8, 16, 32 }),
            ("particle systems", new[] { 0, 4, 8, 16 }),
            ("total max particles", new[] { 0, 1000, 2500, 5000 }),
            ("mesh particle polys", new[] { 0, 1000, 2000, 5000 }),
            ("animators", new[] { 1, 4, 16, 32 }),
            ("lights", new[] { 0, 0, 0, 1 }),
            ("audio sources", new[] { 1, 4, 8, 8 }),
            ("constraints", new[] { 100, 250, 300, 350 }),
        };
        static readonly string[] Ranks = { "Excellent", "Good", "Medium", "Poor", "VeryPoor" };

        [MenuItem("Castlemist/Skill FX/Audit Prefabs...")]
        static void Menu()
        {
            string abs = EditorUtility.OpenFolderPanel("Skill FX prefab folder to audit", Application.dataPath, "");
            if (string.IsNullOrEmpty(abs)) return;
            string root = ToAssetPath(abs);
            if (root == null) { EditorUtility.DisplayDialog("Skill FX audit", "Pick a folder inside this project's Assets.", "OK"); return; }
            string csv = Path.Combine(Path.GetDirectoryName(Application.dataPath), "SkillFxAudit_" + Path.GetFileName(abs) + ".csv");
            string summary = Run(root, csv);
            Debug.Log(summary);
            EditorUtility.DisplayDialog("Skill FX audit", summary.Length > 1500 ? summary.Substring(0, 1500) + "\n..." : summary, "OK");
            EditorUtility.RevealInFinder(csv);
        }

        /// Batch mode: -castlemistAuditRoot Assets/... [-castlemistAuditOut path.csv]
        public static void Batch()
        {
            string root = Arg("-castlemistAuditRoot") ?? "Assets/GW2SkillFx";
            string csv = Arg("-castlemistAuditOut") ?? Path.Combine(Path.GetDirectoryName(Application.dataPath), "SkillFxAudit.csv");
            Debug.Log("CASTLEMIST audit: " + Run(root, csv).Replace("\n", " | "));
        }

        /// Audits every prefab under @p root, writes @p csv (+ .summary.txt), returns the summary.
        public static string Run(string root, string csv)
        {
            var rows = new List<Row>();
            string[] guids = AssetDatabase.FindAssets("t:Prefab", new[] { root });
            for (int i = 0; i < guids.Length; ++i)
            {
                string p = AssetDatabase.GUIDToAssetPath(guids[i]);
                if (i % 25 == 0 && !Application.isBatchMode &&
                    EditorUtility.DisplayCancelableProgressBar("Skill FX audit", p, (float)i / guids.Length)) break;
                var go = AssetDatabase.LoadAssetAtPath<GameObject>(p);
                if (go != null) rows.Add(Audit(go, p));
            }
            if (!Application.isBatchMode) EditorUtility.ClearProgressBar();

            var sb = new StringBuilder();
            sb.AppendLine("path,rank,rank_by,particle_systems,max_particles,mesh_particle_tris,mesh_renderers,skinned,tris,material_slots,materials,textures,texture_mb,audio,animators,constraints,lights,problems");
            foreach (Row r in rows.OrderBy(r => r.Path))
                sb.AppendLine(string.Join(",", Q(r.Path), r.Rank, Q(r.RankBy), r.ParticleSystems, r.MaxParticles, r.MeshParticleTris, r.MeshRenderers,
                    r.Skinned, r.Tris, r.MaterialSlots, r.Materials, r.Textures, (r.TextureBytes / 1048576.0).ToString("0.0"), r.AudioSources,
                    r.Animators, r.Constraints, r.Lights, Q(string.Join("; ", r.Problems))));
            File.WriteAllText(csv, sb.ToString());

            var s = new StringBuilder();
            s.AppendLine("Skill FX audit of " + root + ": " + rows.Count + " prefabs (" + csv + ")");
            foreach (string rk in Ranks) s.AppendLine("  " + rk + ": " + rows.Count(r => r.Rank == rk));
            var broken = rows.Where(r => r.Problems.Count > 0).ToList();
            s.AppendLine("  with problems: " + broken.Count);
            foreach (var g in broken.SelectMany(r => r.Problems.Select(x => Kind(x))).GroupBy(x => x).OrderByDescending(g => g.Count()))
                s.AppendLine("    " + g.Key + ": " + g.Count());
            s.AppendLine("  what makes them Poor / Very Poor: " + string.Join(", ", rows.Where(r => r.Rank == "VeryPoor" || r.Rank == "Poor")
                .GroupBy(r => Regex.Replace(r.RankBy, " [0-9]+$", "")).OrderByDescending(g => g.Count()).Select(g => g.Key + " (" + g.Count() + ")")));
            s.AppendLine("  heaviest (max particles): " + string.Join(", ", rows.OrderByDescending(r => r.MaxParticles).Take(5).Select(r => r.Name + " " + r.MaxParticles)));
            s.AppendLine("  heaviest (textures): " + string.Join(", ", rows.OrderByDescending(r => r.TextureBytes).Take(5)
                .Select(r => r.Name + " " + (r.TextureBytes / 1048576.0).ToString("0") + " MB")));
            File.WriteAllText(Path.ChangeExtension(csv, ".summary.txt"), s.ToString());
            return s.ToString();
        }

        static Row Audit(GameObject go, string path)
        {
            var r = new Row { Path = path, Name = go.name };
            var mats = new HashSet<Material>();
            var texs = new HashSet<Texture>();
            foreach (Transform t in go.GetComponentsInChildren<Transform>(true))
            {
                int missing = GameObjectUtility.GetMonoBehavioursWithMissingScriptCount(t.gameObject);
                if (missing > 0) { r.MissingScripts += missing; r.Problems.Add("missing script on " + Rel(go, t)); }
            }
            foreach (Light l in go.GetComponentsInChildren<Light>(true)) { r.Lights++; r.Problems.Add("light (never on avatars) on " + Rel(go, l.transform)); }
            foreach (AudioSource a in go.GetComponentsInChildren<AudioSource>(true))
            {
                r.AudioSources++;
                if (a.clip == null) { r.NoClip++; r.Problems.Add("audio without clip on " + Rel(go, a.transform)); }
            }
            r.Animators = go.GetComponentsInChildren<Animator>(true).Length;
            r.Constraints = go.GetComponentsInChildren<Component>(true).Count(c => c != null && IsConstraint(c));

            foreach (ParticleSystem ps in go.GetComponentsInChildren<ParticleSystem>(true))
            {
                r.ParticleSystems++;
                r.MaxParticles += ps.main.maxParticles;
                var pr = ps.GetComponent<ParticleSystemRenderer>();
                if (pr != null && pr.enabled && pr.renderMode == ParticleSystemRenderMode.Mesh && pr.mesh != null)
                    r.MeshParticleTris += Tris(pr.mesh) * Math.Max(1, ps.main.maxParticles);
                // 2026-11-07: sprites only; a mesh particle (a converted effect mesh) on the GW2 mesh shader draws
                // from its other maps (42925's WaterFalling) as it did as a skinned mesh
                if (pr != null && pr.enabled && pr.renderMode != ParticleSystemRenderMode.Mesh)
                {
                    Material m = pr.sharedMaterial;
                    if (m != null && m.HasProperty("_MainTex") && m.GetTexture("_MainTex") == null && !m.shader.name.Contains("Distort"))
                    { r.NoMainTex++; r.Problems.Add("particle material without _MainTex (solid quads): " + m.name); }
                }
            }
            foreach (Renderer rd in go.GetComponentsInChildren<Renderer>(true))
            {
                if (rd is MeshRenderer)
                {
                    r.MeshRenderers++;
                    var mf = rd.GetComponent<MeshFilter>();
                    if (mf == null || mf.sharedMesh == null) { r.NoMesh++; r.Problems.Add("mesh renderer without mesh on " + Rel(go, rd.transform)); }
                    else r.Tris += Tris(mf.sharedMesh);
                }
                else if (rd is SkinnedMeshRenderer smr)
                {
                    r.Skinned++;
                    if (smr.sharedMesh == null) { r.NoMesh++; r.Problems.Add("skinned renderer without mesh on " + Rel(go, rd.transform)); }
                    else r.Tris += Tris(smr.sharedMesh);
                }
                foreach (Material m in rd.sharedMaterials)
                {
                    r.MaterialSlots++;
                    if (m == null) { r.NullMaterials++; r.Problems.Add("empty material slot on " + Rel(go, rd.transform)); continue; }
                    if (!mats.Add(m)) continue;
                    if (m.shader == null || m.shader.name == "Hidden/InternalErrorShader" || ShaderUtil.ShaderHasError(m.shader))
                    { r.BadShaders++; r.Problems.Add("broken shader (" + (m.shader != null ? m.shader.name : "none") + ") on material " + m.name); }
                    if (m.shader == null) continue;
                    for (int k = 0; k < m.shader.GetPropertyCount(); ++k)
                        if (m.shader.GetPropertyType(k) == UnityEngine.Rendering.ShaderPropertyType.Texture)
                        {
                            Texture tx = m.GetTexture(m.shader.GetPropertyName(k));
                            if (tx != null && texs.Add(tx)) r.TextureBytes += UnityEngine.Profiling.Profiler.GetRuntimeMemorySizeLong(tx);
                        }
                }
            }
            r.Materials = mats.Count;
            r.Textures = texs.Count;

            int worst = 0;
            string by = "";
            int[] vals = { r.Tris, r.Skinned, r.MeshRenderers, r.MaterialSlots, r.ParticleSystems, r.MaxParticles, r.MeshParticleTris,
                           r.Animators, r.Lights, r.AudioSources, r.Constraints };
            for (int k = 0; k < Limits.Length; ++k)
            {
                int rank = 0;
                while (rank < 4 && vals[k] > Limits[k].lim[rank]) rank++;
                if (rank > worst) { worst = rank; by = Limits[k].stat + " " + vals[k]; }
            }
            r.Rank = Ranks[worst];
            r.RankBy = by;
            return r;
        }

        static bool IsConstraint(Component c)
        {
            if (c is UnityEngine.Animations.IConstraint) return true;
            string n = c.GetType().Name;
            return n.StartsWith("VRC", StringComparison.Ordinal) && n.EndsWith("Constraint", StringComparison.Ordinal);
        }

        static int Tris(Mesh m)
        {
            long n = 0;
            for (int i = 0; i < m.subMeshCount; ++i) n += m.GetIndexCount(i) / 3;
            return (int)n;
        }

        static string Rel(GameObject root, Transform t)
        {
            var parts = new List<string>();
            for (Transform x = t; x != null && x != root.transform; x = x.parent) parts.Insert(0, x.name);
            return parts.Count == 0 ? root.name : string.Join("/", parts);
        }

        static string Kind(string problem)
        {
            int i = problem.IndexOfAny(new[] { ':', '(' });
            string k = problem.Contains(" on ") ? problem.Substring(0, problem.IndexOf(" on ", StringComparison.Ordinal)) : problem;
            return i > 0 && i < k.Length ? problem.Substring(0, i).Trim() : k;
        }

        static string Q(string s) => "\"" + (s ?? "").Replace("\"", "\"\"") + "\"";

        static string ToAssetPath(string abs)
        {
            string data = Application.dataPath.Replace('\\', '/');
            abs = abs.Replace('\\', '/');
            if (!abs.StartsWith(data, StringComparison.OrdinalIgnoreCase)) return null;
            return "Assets" + abs.Substring(data.Length);
        }

        static string Arg(string name)
        {
            string[] a = Environment.GetCommandLineArgs();
            for (int i = 0; i < a.Length - 1; ++i) if (a[i] == name) return a[i + 1];
            return null;
        }
    }
}
