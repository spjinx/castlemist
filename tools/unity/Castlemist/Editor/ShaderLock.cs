// Castlemist > Lock GW2 Materials / Unlock GW2 Materials (2026-11-12, the user: "JUST ADD A LOCK OPTION!").
//
// Why: Castlemist/GW2 is one shader for every GW2 material, its features chosen by float switches. Each draw then pays
// for every feature's code and uniforms: Hearth's Glow rendered the same ~1000-1800 draws in 15-28 ms with it and in
// 5-10 ms with a plain shader (the CPU side: constant-buffer uploads and state per draw). Locking, as Poiyomi's does,
// bakes each material's switches into its own copy of the shader, so the compiler strips the unused features and the
// uniforms only they read.
//
// What is locked: the scalar properties that pick features (Toggle / ToggleUI / Enum / IntRange / KeywordEnum, and
// _Use* / *UV / *Mode / *Channel and the census round switches _Cx*/_Vd*/_R<n>*), and every other scalar whose value
// is 0 (a feature's strength at 0 is the feature off). Colours, vectors, textures and non-zero strengths stay live
// uniforms, so materials that share their switches share one locked shader. Never locked: what runtime scripts set
// (_DayWeight, GW2DayNight), and materials on animated renderers (an Animator may drive their properties).
//
// How: Shaders/Locked/<hash>/ holds a copy of the source shader (renamed Hidden/Castlemist/Locked/<hash>) and of every
// .cginc beside it, each locked scalar's uniform declaration replaced by "static const <type> <name> = <value>;". The
// material keeps its properties and render queue; its original shader's name is kept in the CastlemistLockedFrom tag.
// Unlock puts every locked material back. Re-locking after a material change: unlock, then lock.
//
// 2026-12-19 (Start Here review): the shader sources are read through their physical paths (a package lives in
// Library/PackageCache or elsewhere, not under its "Packages/<name>" asset path), and the locked copies go to
// Assets/CastlemistGenerated/Locked unless the package itself sits at Assets/Castlemist (where they always went).
// IsLockable / LockSkips / SceneMaterials let the Start Here window count and unlock exactly what these touch.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Castlemist
{
    public static class ShaderLock
    {
        public const string Tag = "CastlemistLockedFrom";
        const string LegacyLockedRoot = "Assets/Castlemist/Shaders/Locked", GeneratedLockedRoot = "Assets/CastlemistGenerated/Locked";

        /// Where locked copies go: the old place when the package is copied into Assets/Castlemist (existing
        /// projects keep their copies), else a folder of their own in Assets (a package folder is read-only).
        static string LockedRoot
        {
            get { return SetupCheck.RootOfAssembly("Castlemist.Editor") == SetupCheck.AssetsRoot ? LegacyLockedRoot : GeneratedLockedRoot; }
        }
        static readonly string[] Lockable = { "Castlemist/GW2", "Castlemist/GW2 Tessellated" };
        static readonly HashSet<string> Dynamic = new HashSet<string> { "_DayWeight" };
        static readonly Regex Structural = new Regex(@"^_Use|UV$|Mode$|Channel$|^_Cx|^_Vd|^_R\d|^_Alpha|^_Cull$|^_ZWrite$|^_ZTest$|^_SrcBlend|^_DstBlend|^_BlendOp|^_Gamma");
        static readonly Regex Decl = new Regex(@"(?<![\w.])(uniform\s+)?(half|float|fixed|int|uint)\s+(_\w+(?:\s*,\s*_\w+)*)\s*;");

        /// The shader name @p m stands for: its own, or for a locked material the one it was locked from. Tools that pick
        /// materials by shader (LayoutMerge, CellProxies, ImmersiveLighting) ask this, so locking does not hide materials.
        public static string BaseShaderName(Material m)
        {
            if (m == null || m.shader == null) return null;
            string from = m.GetTag(Tag, false, "");
            return string.IsNullOrEmpty(from) ? m.shader.name : from;
        }

        [MenuItem("Castlemist/Lock GW2 Materials (open scene)")]
        static void LockMenu() { Debug.Log("CASTLEMIST " + LockScene()); }

        [MenuItem("Castlemist/Unlock GW2 Materials (open scene)")]
        static void UnlockMenu() { Debug.Log("CASTLEMIST " + UnlockScene()); }

        sealed class Prop { public string Name; public bool Switch; }

        static readonly Dictionary<string, List<Prop>> propsOf = new Dictionary<string, List<Prop>>();

        /// The scalar properties of the shader at @p path, from its Properties block (with whether they are switches).
        static List<Prop> ScalarProps(Shader sh)
        {
            string path = AssetDatabase.GetAssetPath(sh);
            if (propsOf.TryGetValue(path, out var l)) return l;
            string file = SetupCheck.Physical(path);
            l = new List<Prop>();
            var attrsOf = new Dictionary<string, string>();
            var rx = new Regex(@"^\s*((?:\[[^\]]*\]\s*)*)(_\w+)\s*\(");
            foreach (string line in File.ReadAllLines(file))
            {
                Match m = rx.Match(line);
                if (m.Success && !attrsOf.ContainsKey(m.Groups[2].Value)) attrsOf[m.Groups[2].Value] = m.Groups[1].Value;
            }
            for (int i = 0; i < sh.GetPropertyCount(); ++i)
            {
                var t = sh.GetPropertyType(i);
                if (t != UnityEngine.Rendering.ShaderPropertyType.Float && t != UnityEngine.Rendering.ShaderPropertyType.Range &&
                    t != UnityEngine.Rendering.ShaderPropertyType.Int) continue;
                string n = sh.GetPropertyName(i);
                if (Dynamic.Contains(n)) continue;
                attrsOf.TryGetValue(n, out string a);
                a = a ?? "";
                bool sw = a.Contains("Toggle") || a.Contains("Enum") || a.Contains("IntRange") || Structural.IsMatch(n);
                l.Add(new Prop { Name = n, Switch = sw });
            }
            propsOf[path] = l;
            return l;
        }

        static string Num(float v) { return v.ToString("R", CultureInfo.InvariantCulture); }

        /// The (name, value) pairs @p m locks, sorted.
        static List<KeyValuePair<string, float>> Locked(Material m, Shader src)
        {
            var o = new List<KeyValuePair<string, float>>();
            foreach (Prop p in ScalarProps(src))
            {
                if (!m.HasProperty(p.Name)) continue;
                float v = m.GetFloat(p.Name);
                if (p.Switch || v == 0f) o.Add(new KeyValuePair<string, float>(p.Name, v));
            }
            o.Sort((a, b) => string.CompareOrdinal(a.Key, b.Key));
            return o;
        }

        static string Hash(string s)
        {
            using (var sha = SHA1.Create())
                return BitConverter.ToString(sha.ComputeHash(Encoding.UTF8.GetBytes(s))).Replace("-", "").Substring(0, 12).ToLowerInvariant();
        }

        // Include source code in the key: edited shaders must never reuse stale generated copies.
        static string SourceHash(Shader shader)
        {
            string path = SetupCheck.Physical(AssetDatabase.GetAssetPath(shader));
            string dir = Path.GetDirectoryName(path);
            var source = new StringBuilder(File.ReadAllText(path));
            foreach (string inc in Directory.GetFiles(dir, "*.cginc").OrderBy(p => p, StringComparer.Ordinal))
                source.Append('\n').Append(Path.GetFileName(inc)).Append('\n').Append(File.ReadAllText(inc));
            return Hash(source.ToString());
        }

        /// @p text with each locked scalar's uniform declaration turned into a constant.
        static string Rewrite(string text, Dictionary<string, float> locked)
        {
            return Decl.Replace(text, m =>
            {
                string type = m.Groups[2].Value;
                var names = m.Groups[3].Value.Split(',').Select(x => x.Trim()).ToList();
                var keep = names.Where(n => !locked.ContainsKey(n)).ToList();
                if (keep.Count == names.Count) return m.Value;
                var sb = new StringBuilder();
                if (keep.Count > 0) sb.Append(m.Groups[1].Value).Append(type).Append(' ').Append(string.Join(", ", keep)).Append("; ");
                foreach (string n in names.Where(n => locked.ContainsKey(n)))
                {
                    float v = locked[n];
                    string lit = type == "int" || type == "uint" ? ((int)v).ToString(CultureInfo.InvariantCulture) : Num(v);
                    sb.Append("static const ").Append(type).Append(' ').Append(n).Append(" = ").Append(lit).Append("; ");
                }
                return sb.ToString().TrimEnd();
            });
        }

        /// Makes (once) the locked copy of @p src for @p lockedProps; returns its shader name.
        static string Generate(Shader src, List<KeyValuePair<string, float>> lockedProps, string hash, string lockedRoot, List<string> made)
        {
            string name = "Hidden/Castlemist/Locked/" + hash;
            string dir = lockedRoot + "/" + hash;
            if (Shader.Find(name) != null && (Directory.Exists(dir) || Directory.Exists(LegacyLockedRoot + "/" + hash))) return name;
            Directory.CreateDirectory(dir);
            var locked = lockedProps.ToDictionary(k => k.Key, k => k.Value);
            string srcPath = SetupCheck.Physical(AssetDatabase.GetAssetPath(src));
            string srcDir = Path.GetDirectoryName(srcPath);
            foreach (string inc in Directory.GetFiles(srcDir, "*.cginc"))
                File.WriteAllText(dir + "/" + Path.GetFileName(inc), Rewrite(File.ReadAllText(inc), locked));
            string shaderText = File.ReadAllText(srcPath);
            shaderText = Regex.Replace(shaderText, "Shader\\s+\"[^\"]+\"", "Shader \"" + name + "\"", RegexOptions.None, TimeSpan.FromSeconds(5));
            var header = new StringBuilder("// Castlemist locked shader (ShaderLock.cs) of " + src.name + ": generated, do not edit.\n// locked: ");
            header.Append(string.Join(" ", lockedProps.Select(k => k.Key + "=" + Num(k.Value)))).Append('\n');
            File.WriteAllText(dir + "/" + hash + ".shader", header + Rewrite(shaderText, locked));
            made.Add(dir);
            return name;
        }

        // 2026-11-25: an Animator / Animation above the renderer only keeps its materials unlocked when one of its clips
        // has a material curve ("material.*"). Guildstone's zeropose skinned trees animate bones only, so their shared
        // materials (3399259_Mat_564875, 3399259_Mat_57701, 3378901_Mat_564875_2) can lock like any other.
        static readonly Dictionary<Object, bool> materialCurveCache = new Dictionary<Object, bool>();

        static bool ClipsAnimateMaterials(Object owner, IEnumerable<AnimationClip> clips)
        {
            if (owner == null) return false;
            if (materialCurveCache.TryGetValue(owner, out bool known)) return known;
            bool any = false;
            foreach (AnimationClip clip in clips)
            {
                if (clip == null) continue;
                foreach (EditorCurveBinding b in AnimationUtility.GetCurveBindings(clip))
                    if (b.propertyName.StartsWith("material.")) { any = true; break; }
                if (!any)
                    foreach (EditorCurveBinding b in AnimationUtility.GetObjectReferenceCurveBindings(clip))
                        if (b.propertyName.StartsWith("m_Materials")) { any = true; break; }
                if (any) break;
            }
            materialCurveCache[owner] = any;
            return any;
        }

        static bool AnimatesMaterials(Renderer r)
        {
            foreach (Animator a in r.GetComponentsInParent<Animator>(true))
            {
                if (a.runtimeAnimatorController == null) continue;
                if (ClipsAnimateMaterials(a.runtimeAnimatorController, a.runtimeAnimatorController.animationClips)) return true;
            }
            foreach (Animation a in r.GetComponentsInParent<Animation>(true))
                if (ClipsAnimateMaterials(a, AnimationUtility.GetAnimationClips(a.gameObject))) return true;
            return false;
        }

        /// Every lockable material of the open scene's renderers (not under an Animator), locked.
        public static string LockScene() { return Lock(null); }

        /// @p only (null: every lockable material of the open scene's renderers not under an Animator), locked.
        public static string Lock(IEnumerable<Material> only)
        {
            materialCurveCache.Clear();
            var mats = new HashSet<Material>();
            var animatedMaterials = new HashSet<Material>();
            int animatedSkipped = 0;
            if (only != null) foreach (Material m in only) if (m != null && m.shader != null && Lockable.Contains(m.shader.name)) mats.Add(m);
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                if (r is ParticleSystemRenderer) continue;
                bool animated = AnimatesMaterials(r);
                foreach (Material m in r.sharedMaterials)
                {
                    if (m == null || m.shader == null || !Lockable.Contains(m.shader.name)) continue;
                    if (animated) { ++animatedSkipped; animatedMaterials.Add(m); continue; }
                    if (only == null) mats.Add(m);
                }
            }
            // A material shared by static and animated objects must remain dynamic for both.
            mats.ExceptWith(animatedMaterials);
            propsOf.Clear();
            var sourceHashes = new Dictionary<Shader, string>();
            var groups = new Dictionary<string, (Shader src, List<KeyValuePair<string, float>> locked, List<Material> mats)>();
            foreach (Material m in mats)
            {
                var lk = Locked(m, m.shader);
                if (!sourceHashes.TryGetValue(m.shader, out string sourceHash))
                    sourceHashes[m.shader] = sourceHash = SourceHash(m.shader);
                string key = m.shader.name + "|" + sourceHash + "|" + string.Join(";", lk.Select(k => k.Key + "=" + Num(k.Value)));
                string h = Hash(key);
                if (!groups.TryGetValue(h, out var g)) groups[h] = g = (m.shader, lk, new List<Material>());
                g.mats.Add(m);
            }
            var made = new List<string>();
            AssetDatabase.StartAssetEditing();
            var names = new Dictionary<string, string>();
            string lockedRoot = LockedRoot;
            try { foreach (var kv in groups) names[kv.Key] = Generate(kv.Value.src, kv.Value.locked, kv.Key, lockedRoot, made); }
            finally { AssetDatabase.StopAssetEditing(); }
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);

            int locked = 0, failed = 0;
            var bad = new List<string>();
            foreach (var kv in groups)
            {
                Shader ls = Shader.Find(names[kv.Key]);
                if (ls == null || ShaderUtil.ShaderHasError(ls)) { failed += kv.Value.mats.Count; bad.Add(kv.Key); continue; }
                foreach (Material m in kv.Value.mats)
                {
                    int q = m.renderQueue;
                    string from = m.shader.name;
                    Undo.RecordObject(m, "Specialize GW2 shader");
                    m.shader = ls;
                    m.renderQueue = q;
                    m.SetOverrideTag(Tag, from);
                    EditorUtility.SetDirty(m);
                    AssetDatabase.SaveAssetIfDirty(m);
                    ++locked;
                }
            }
            EditorSceneManager.MarkSceneDirty(EditorSceneManager.GetActiveScene());
            return "lock: " + locked + " material(s) on " + (groups.Count - bad.Count) + " locked shader(s) (" + made.Count + " new)" +
                   (failed > 0 ? ", " + failed + " left unlocked (" + bad.Count + " locked shader(s) did not compile: " + string.Join(", ", bad.Take(5)) + ")" : "") +
                   (animatedSkipped > 0 ? ", " + animatedSkipped + " animated material slot(s) skipped" : "");
        }

        /// A material Lock would lock or has locked: on (or locked from) Castlemist/GW2 or GW2 Tessellated.
        public static bool IsLockable(Material m)
        {
            string b = BaseShaderName(m);
            return b != null && Lockable.Contains(b);
        }

        /// The open scene's renderers' materials (what Start Here shows and unlocks).
        public static HashSet<Material> SceneMaterials()
        {
            var mats = new HashSet<Material>();
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                foreach (Material m in r.sharedMaterials)
                    if (m != null) mats.Add(m);
            return mats;
        }

        /// A renderer whose materials Lock leaves alone: a particle renderer, or one an animation may drive.
        public static bool LockSkips(Renderer r)
        {
            return r is ParticleSystemRenderer || AnimatesMaterials(r);
        }

        /// Forgets what LockSkips learned about animation clips (call before a new count).
        public static void ForgetClips() { materialCurveCache.Clear(); }

        /// Every material locked by LockScene back on its original shader (all project materials with the tag).
        public static string UnlockScene()
        {
            return Unlock(AssetDatabase.FindAssets("t:Material").Select(g => AssetDatabase.LoadAssetAtPath<Material>(AssetDatabase.GUIDToAssetPath(g))));
        }

        /// @p mats that are locked, back on their original shader.
        public static string Unlock(IEnumerable<Material> mats)
        {
            int n = 0;
            foreach (Material m in mats)
            {
                if (m == null) continue;
                string from = m.GetTag(Tag, false, "");
                if (string.IsNullOrEmpty(from)) continue;
                Shader s = Shader.Find(from);
                if (s == null) continue;
                int q = m.renderQueue;
                Undo.RecordObject(m, "Restore GW2 shader");
                m.shader = s;
                m.renderQueue = q;
                m.SetOverrideTag(Tag, "");
                EditorUtility.SetDirty(m);
                AssetDatabase.SaveAssetIfDirty(m);
                ++n;
            }
            return "unlock: " + n + " material(s) back on their shader";
        }
    }
}
