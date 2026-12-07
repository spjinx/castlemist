// castlemist: material golden dump (exhaustive-importer WP02, 2026-11-19). Builds every material of an
// imported export folder's models/*/materials.json with the current material code into a throwaway
// folder (Assets/_cm_golden_tmp, deleted afterwards) and writes every shader property, keyword, render
// queue and texture path, sorted, to one JSON file outside Assets. Two dumps taken before and after a
// change to the material code diff to exactly what that change did. Never touches the map's own
// materials, prefabs or scenes.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class MaterialGolden
    {
        const string Tmp = "Assets/_cm_golden_tmp";

        /// root: an imported export folder (e.g. Assets/Castlemist_Exports/map_3414888_LowlandShore).
        /// outFile: where the JSON goes (outside Assets). Returns a one-line summary.
        public static string Dump(string root, string outFile, ShaderMode mode = ShaderMode.Castlemist)
        {
            root = root.Replace('\\', '/').TrimEnd('/');
            var warnings = new List<string>();
            MaterialContext ctx = MaterialContext.Create(warnings, mode);
            if (AssetDatabase.IsValidFolder(Tmp)) AssetDatabase.DeleteAsset(Tmp);
            AssetDatabase.CreateFolder("Assets", "_cm_golden_tmp");
            var rows = new SortedDictionary<string, string>(StringComparer.Ordinal);
            int built = 0, failed = 0, texSlots = 0, texNull = 0, n = 0;
            var files = Directory.GetFiles(root + "/models", "materials.json", SearchOption.AllDirectories)
                                 .Select(p => p.Replace('\\', '/')).OrderBy(p => p, StringComparer.Ordinal).ToList();
            try
            {
                AssetDatabase.StartAssetEditing();
                try
                {
                    foreach (string path in files)
                    {
                        string folder = Path.GetDirectoryName(path).Replace('\\', '/');
                        string model = Path.GetFileName(folder);
                        MaterialsFile f;
                        try { f = MaterialsFile.Parse(File.ReadAllText(path), path); }
                        catch (Exception ex) { rows[model + "/!parse"] = Quote(ex.Message); ++failed; continue; }
                        foreach (MaterialsFile.MaterialEntry e in f.Materials)
                        {
                            string id = (e.Key ?? (model + "/" + e.Name)) + (e.UsedByMeshes ? "" : "#particle");
                            if (rows.ContainsKey(id)) continue;
                            int w0 = warnings.Count;
                            string asset = Tmp + "/" + (n++) + ".mat";
                            try
                            {
                                Material mat = e.UsedByMeshes
                                    ? PoiyomiMaterials.BuildModelMaterial(ctx, e, folder, false, null, asset)
                                    : CastlemistMaterials.BuildParticleMaterial(ctx, e, folder, false, null, asset);
                                rows[id] = Describe(mat, e, warnings, w0, ref texSlots, ref texNull);
                                ++built;
                            }
                            catch (Exception ex) { rows[id] = "{\"error\":" + Quote(ex.GetType().Name + ": " + ex.Message) + "}"; ++failed; }
                        }
                    }
                }
                finally { AssetDatabase.StopAssetEditing(); }
            }
            finally { AssetDatabase.DeleteAsset(Tmp); }
            var sb = new StringBuilder();
            sb.Append("{\"root\":").Append(Quote(root)).Append(",\"mode\":").Append(Quote(mode.ToString()))
              .Append(",\"built\":").Append(built).Append(",\"failed\":").Append(failed)
              .Append(",\"textureSlots\":").Append(texSlots).Append(",\"textureSlotsNull\":").Append(texNull)
              .Append(",\"materials\":{\n");
            bool first = true;
            foreach (var kv in rows) { if (!first) sb.Append(",\n"); first = false; sb.Append(Quote(kv.Key)).Append(':').Append(kv.Value); }
            sb.Append("\n}}\n");
            Directory.CreateDirectory(Path.GetDirectoryName(outFile));
            File.WriteAllText(outFile, sb.ToString());
            // 2026-11-19 (WP05): the coverage rows (route + unread data per material), beside the dump.
            var rs = new StringBuilder("[\n");
            rs.Append(string.Join(",\n", ctx.Rows.Select(r => "{\"tag\":" + Quote(r.Tag) + ",\"kind\":" + Quote(r.Kind) + ",\"amat\":" + r.Amat +
                ",\"profile\":" + Quote(r.Profile) + ",\"route\":" + Quote(r.Route) + ",\"unread\":[" + string.Join(",", r.Unread.Select(Quote)) + "]}")));
            rs.Append("\n]\n");
            File.WriteAllText(Path.ChangeExtension(outFile, null) + ".routes.json", rs.ToString());
            return "golden " + root + ": " + built + " built, " + failed + " failed, texture slots " + texSlots + " (" + texNull +
                   " null) -> " + outFile;
        }

        static string Describe(Material m, MaterialsFile.MaterialEntry e, List<string> warnings, int w0, ref int texSlots, ref int texNull)
        {
            var sb = new StringBuilder("{");
            sb.Append("\"amat\":").Append(e.Amat).Append(",\"profile\":").Append(Quote(e.Profile ?? ""));
            if (m == null) { sb.Append(",\"material\":null}"); return sb.ToString(); }
            sb.Append(",\"shader\":").Append(Quote(m.shader != null ? m.shader.name : "")).Append(",\"queue\":").Append(m.renderQueue);
            sb.Append(",\"keywords\":[").Append(string.Join(",", m.shaderKeywords.OrderBy(k => k, StringComparer.Ordinal).Select(Quote))).Append(']');
            sb.Append(",\"props\":{");
            Shader s = m.shader;
            var props = new SortedDictionary<string, string>(StringComparer.Ordinal);
            if (s != null)
                for (int i = 0; i < s.GetPropertyCount(); ++i)
                {
                    string name = s.GetPropertyName(i);
                    switch (s.GetPropertyType(i))
                    {
                        case UnityEngine.Rendering.ShaderPropertyType.Float:
                        case UnityEngine.Rendering.ShaderPropertyType.Range:
                            props[name] = F(m.GetFloat(name)); break;
                        case UnityEngine.Rendering.ShaderPropertyType.Color:
                            Color c = m.GetColor(name); props[name] = "[" + F(c.r) + "," + F(c.g) + "," + F(c.b) + "," + F(c.a) + "]"; break;
                        case UnityEngine.Rendering.ShaderPropertyType.Vector:
                            Vector4 v = m.GetVector(name); props[name] = "[" + F(v.x) + "," + F(v.y) + "," + F(v.z) + "," + F(v.w) + "]"; break;
                        case UnityEngine.Rendering.ShaderPropertyType.Texture:
                            Texture t = m.GetTexture(name);
                            if (t != null) { ++texSlots; props[name] = Quote(AssetDatabase.GetAssetPath(t) + "|" + F(m.GetTextureScale(name).x) + "," + F(m.GetTextureScale(name).y) + "|" + F(m.GetTextureOffset(name).x) + "," + F(m.GetTextureOffset(name).y)); }
                            else { props[name] = "null"; if (TexRoleExpected(e, name)) ++texNull; }
                            break;
                    }
                }
            sb.Append(string.Join(",", props.Select(kv => Quote(kv.Key) + ":" + kv.Value))).Append('}');
            if (warnings.Count > w0)
                sb.Append(",\"warnings\":[").Append(string.Join(",", warnings.Skip(w0).Select(w => Quote(w)).OrderBy(x => x, StringComparer.Ordinal))).Append(']');
            sb.Append('}');
            return sb.ToString();
        }

        // A null texture counts as suspicious only for the base slot when the entry exports a base colour map.
        static bool TexRoleExpected(MaterialsFile.MaterialEntry e, string prop)
        {
            return (prop == "_MainTex" || prop == "_BaseMap") && e.Map("baseColor") != null;
        }

        static string F(float f) { return f.ToString("R", System.Globalization.CultureInfo.InvariantCulture); }

        static string Quote(string s)
        {
            var sb = new StringBuilder("\"");
            foreach (char ch in s ?? "")
            {
                if (ch == '"' || ch == '\\') sb.Append('\\').Append(ch);
                else if (ch < 0x20) sb.Append("\\u").Append(((int)ch).ToString("x4"));
                else sb.Append(ch);
            }
            return sb.Append('"').ToString();
        }
    }
}
