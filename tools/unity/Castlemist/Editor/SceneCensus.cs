// castlemist: scene census (exhaustive-importer WP02, 2026-11-19). Writes the open scene as sorted text:
// one line per GameObject (hierarchy path with sibling indices dropped, active flag, layer, tag, static
// flags) and one per component with the settings an import decides (lights, renderers and their
// materials, colliders, audio, particle systems, LOD groups, Udon programs, volumes, terrain). Two
// censuses of the same export imported before and after a refactor diff to exactly what changed.
// Read-only: it never modifies or saves the scene.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist
{
    public static class SceneCensus
    {
        public static string Dump(string outFile)
        {
            var scene = EditorSceneManager.GetActiveScene();
            var lines = new List<string>();
            var counts = new SortedDictionary<string, int>(StringComparer.Ordinal);
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (Transform t in root.GetComponentsInChildren<Transform>(true))
                {
                    string path = Path(t);
                    GameObject g = t.gameObject;
                    lines.Add(path + " | go active=" + g.activeSelf + " layer=" + g.layer + " tag=" + g.tag + " static=" +
                              (int)GameObjectUtility.GetStaticEditorFlags(g) + " pos=" + V(t.localPosition) + " rot=" +
                              V(t.localEulerAngles) + " scale=" + V(t.localScale));
                    foreach (Component c in g.GetComponents<Component>())
                    {
                        string type = c == null ? "MISSING" : c.GetType().Name;
                        counts[type] = counts.TryGetValue(type, out int n) ? n + 1 : 1;
                        lines.Add(path + " | " + type + Detail(c));
                    }
                }
            lines.Sort(StringComparer.Ordinal);
            var sb = new StringBuilder();
            sb.Append("# scene ").Append(scene.path).Append('\n');
            foreach (var kv in counts) sb.Append("# count ").Append(kv.Key).Append(' ').Append(kv.Value).Append('\n');
            foreach (string l in lines) sb.Append(l).Append('\n');
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(outFile));
            File.WriteAllText(outFile, sb.ToString());
            return "census " + scene.path + ": " + lines.Count + " lines, " + counts.Sum(kv => kv.Value) + " components -> " + outFile;
        }

        static string Path(Transform t)
        {
            var parts = new List<string>();
            for (Transform x = t; x != null; x = x.parent) parts.Add(x.name);
            parts.Reverse();
            return string.Join("/", parts);
        }

        static string F(float f) { return f.ToString("0.####", CultureInfo.InvariantCulture); }
        static string V(Vector3 v) { return F(v.x) + "," + F(v.y) + "," + F(v.z); }
        static string C(Color c) { return F(c.r) + "," + F(c.g) + "," + F(c.b) + "," + F(c.a); }
        static string M(UnityEngine.Object o) { return o == null ? "null" : o.name; }

        static string Detail(Component c)
        {
            switch (c)
            {
                case null: return "";
                case Light l:
                    return " type=" + l.type + " mode=" + l.lightmapBakeType + " color=" + C(l.color) + " intensity=" + F(l.intensity) +
                           " range=" + F(l.range) + " shadows=" + l.shadows + " enabled=" + l.enabled;
                case LODGroup lg:
                    return " lods=" + string.Join(";", lg.GetLODs().Select(x => F(x.screenRelativeTransitionHeight) + ":" + x.renderers.Length));
                case ParticleSystemRenderer pr:
                    return " mat=" + M(pr.sharedMaterial) + " mode=" + pr.renderMode + " enabled=" + pr.enabled;
                case Renderer r:
                    return " mats=" + string.Join(";", r.sharedMaterials.Select(M)) + " shadows=" + r.shadowCastingMode + " enabled=" + r.enabled;
                case MeshFilter mf:
                    return " mesh=" + M(mf.sharedMesh);
                case MeshCollider mc:
                    return " mesh=" + M(mc.sharedMesh) + " convex=" + mc.convex + " trigger=" + mc.isTrigger + " enabled=" + mc.enabled;
                case Collider col:
                    return " trigger=" + col.isTrigger + " enabled=" + col.enabled;
                case AudioSource a:
                    return " clip=" + M(a.clip) + " volume=" + F(a.volume) + " loop=" + a.loop + " spatial=" + F(a.spatialBlend) +
                           " min=" + F(a.minDistance) + " max=" + F(a.maxDistance) + " awake=" + a.playOnAwake;
                case ParticleSystem ps:
                    var main = ps.main;
                    return " max=" + main.maxParticles + " loop=" + main.loop + " awake=" + main.playOnAwake + " dur=" + F(main.duration);
                case Animator an:
                    return " controller=" + M(an.runtimeAnimatorController) + " enabled=" + an.enabled;
                case Terrain te:
                    return " data=" + M(te.terrainData) + " mat=" + M(te.materialTemplate);
                case ReflectionProbe rp:
                    return " mode=" + rp.mode + " size=" + V(rp.size) + " importance=" + rp.importance;
                case OcclusionArea oa:
                    return " size=" + V(oa.size) + " center=" + V(oa.center);
                case MonoBehaviour mb:
                    return Behaviour(mb);
                default:
                    return "";
            }
        }

        // MonoBehaviours (Udon, UdonSharp proxies, post volumes, light volumes): their serialized object
        // references and a few scalar fields, by property path, so a lost wiring shows up.
        static string Behaviour(MonoBehaviour mb)
        {
            var sb = new StringBuilder(" enabled=" + mb.enabled);
            try
            {
                var so = new SerializedObject(mb);
                SerializedProperty p = so.GetIterator();
                int n = 0;
                bool enter = true;
                while (p.Next(enter) && n < 40)
                {
                    enter = p.propertyType == SerializedPropertyType.Generic && !p.isArray && p.depth < 2;
                    if (p.name == "m_Script" || p.name == "m_ObjectHideFlags") continue;
                    switch (p.propertyType)
                    {
                        case SerializedPropertyType.ObjectReference:
                            sb.Append(' ').Append(p.propertyPath).Append('=').Append(M(p.objectReferenceValue)); ++n; break;
                        case SerializedPropertyType.Float:
                            sb.Append(' ').Append(p.propertyPath).Append('=').Append(F(p.floatValue)); ++n; break;
                        case SerializedPropertyType.Integer:
                            sb.Append(' ').Append(p.propertyPath).Append('=').Append(p.intValue); ++n; break;
                        case SerializedPropertyType.Boolean:
                            sb.Append(' ').Append(p.propertyPath).Append('=').Append(p.boolValue); ++n; break;
                        case SerializedPropertyType.String:
                            sb.Append(' ').Append(p.propertyPath).Append('=').Append(p.stringValue.Length > 60 ? p.stringValue.Substring(0, 60) : p.stringValue); ++n; break;
                    }
                    if (p.isArray && p.propertyType == SerializedPropertyType.Generic) { sb.Append(' ').Append(p.propertyPath).Append(".size=").Append(p.arraySize); ++n; }
                }
            }
            catch (Exception ex) { sb.Append(" census-error=").Append(ex.GetType().Name); }
            return sb.ToString();
        }
    }
}
