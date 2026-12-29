// castlemist world import: the map's decals (2026-12-22), the pictures a map prints on its ground and walls (dcal).
//
// The export cuts each decal out of the ground and the props it lies on and writes it as a node "Decal_<id>" of its
// cell, with one picture (cells[].decals[].picture, opacity in alpha). The .fbx loses how it blends, so that is read
// from the cell's .glb, where Castlemist wrote it: alphaMode BLEND or MASK, KHR_materials_unlit, extras.blend
// "additive". One .mat per picture and blend in Materials/Decals/, shared by every decal with it.
//
// Drawn right after the solid things and before the water and everything see-through, like the ground bump decals
// (CastlemistMaterials.MultiplyAndCubeFx). They write no depth, cast no shadow and have no collider. The exporter has
// already lifted them off the ground. An older export has boxes without a picture: those are left out, as before.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static partial class WorldImporter
    {
        /// How one decal is drawn, from its material in the cell's .glb.
        internal struct DecalDraw { public bool Cutout, Unlit, Additive, Clamp; }

        /// Each "Decal_" node of a cell's .glb -> how it is drawn; empty when the file does not read.
        internal static Dictionary<string, DecalDraw> GlbDecals(string glbPath)
        {
            var r = new Dictionary<string, DecalDraw>(StringComparer.Ordinal);
            Dictionary<string, List<int>> nodes = File.Exists(glbPath) ? GlbNodeMaterials(glbPath) : null;
            if (nodes == null) return r;
            byte[] head = new byte[20];
            Dictionary<string, object> j;
            using (FileStream f = File.OpenRead(glbPath))
            {
                f.Read(head, 0, 20);
                var text = new byte[BitConverter.ToUInt32(head, 12)];
                int at = 0, n;
                while (at < text.Length && (n = f.Read(text, at, text.Length - at)) > 0) at += n;
                j = MiniJson.Parse(System.Text.Encoding.UTF8.GetString(text)) as Dictionary<string, object>;
            }
            List<object> mats = List(j, "materials"), texs = List(j, "textures"), samplers = List(j, "samplers");
            foreach (KeyValuePair<string, List<int>> kv in nodes)
            {
                if (!kv.Key.StartsWith("Decal_", StringComparison.Ordinal) || kv.Value.Count == 0) continue;
                Dictionary<string, object> mat = At(mats, kv.Value[0]);
                if (mat == null) continue;
                Dictionary<string, object> tex = At(texs, Int(Dict(Dict(mat, "pbrMetallicRoughness"), "baseColorTexture"), "index"));
                Dictionary<string, object> sampler = At(samplers, Int(tex, "sampler"));
                r[kv.Key] = new DecalDraw
                {
                    Cutout = Get(mat, "alphaMode") as string == "MASK",
                    Unlit = Dict(Dict(mat, "extensions"), "KHR_materials_unlit") != null,
                    Additive = Get(Dict(mat, "extras"), "blend") as string == "additive",
                    Clamp = Int(sampler, "wrapS") == 33071,   // CLAMP_TO_EDGE
                };
            }
            return r;
        }

        static object Get(Dictionary<string, object> d, string k) { return d != null && d.TryGetValue(k, out object v) ? v : null; }
        static Dictionary<string, object> Dict(Dictionary<string, object> d, string k) { return Get(d, k) as Dictionary<string, object>; }
        static List<object> List(Dictionary<string, object> d, string k) { return Get(d, k) as List<object>; }
        static int Int(Dictionary<string, object> d, string k) { return Get(d, k) is double v ? (int)v : -1; }
        static Dictionary<string, object> At(List<object> l, int i) { return l != null && i >= 0 && i < l.Count ? l[i] as Dictionary<string, object> : null; }

        /// The queue of a decal: after the solid, cut-out and ground bump ones, before the water's grab.
        internal const int DecalQueue = (int)RenderQueue.AlphaTest + 31;

        sealed partial class Build
        {
            readonly Dictionary<string, Material> decalMats = new Dictionary<string, Material>(StringComparer.Ordinal);
            readonly Dictionary<string, Dictionary<string, DecalDraw>> decalDraws = new Dictionary<string, Dictionary<string, DecalDraw>>(StringComparer.Ordinal);

            /// The .mat of decal node @p node of cell @p c; null when the export has no picture for it.
            Material DecalMaterial(WorldManifest.CellEntry c, string node)
            {
                if (!c.Decals.TryGetValue(node, out string picture)) return null;
                if (!Exists(picture, "cell " + c.Id + " " + node)) return null;
                if (!decalDraws.TryGetValue(c.Id, out Dictionary<string, DecalDraw> draws))
                    decalDraws[c.Id] = draws = c.Glb != null ? GlbDecals(P(c.Glb)) : new Dictionary<string, DecalDraw>();
                draws.TryGetValue(node, out DecalDraw d);
                string name = Safe(Path.GetFileNameWithoutExtension(picture)) + (d.Additive ? "_add" : d.Cutout ? "_cut" : "") + (d.Unlit ? "_unlit" : "");
                if (decalMats.TryGetValue(name, out Material mat)) return mat;
                EnsureFolder(root + "/Materials/Decals");
                if (AssetImporter.GetAtPath(P(picture)) is TextureImporter ti && d.Clamp && ti.wrapMode != TextureWrapMode.Clamp)
                {
                    ti.wrapMode = TextureWrapMode.Clamp;   // its picture fills the decal once: no line of the far side at an edge
                    ti.SaveAndReimport();
                }
                var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(P(picture));
                int mode = d.Cutout ? PoiyomiMaterials.Cutout : PoiyomiMaterials.Fade;
                mat = PoiyomiMaterials.BuildSimple(ctx, root + "/Materials/Decals/" + name + ".mat", tex, mode);
                if (mat.HasProperty("_Cull")) mat.SetFloat("_Cull", (float)CullMode.Off);   // a wall's decal can face either way
                if (d.Cutout)
                {
                    if (mat.HasProperty("_AlphaTest")) mat.SetFloat("_AlphaTest", 1f);
                    if (mat.HasProperty("_Cutoff")) mat.SetFloat("_Cutoff", 0.5f);
                }
                if (d.Additive)   // colour x opacity, added: it lights what is under it and never darkens it
                {
                    foreach (string p in new[] { "_DstBlend", "_DstBlendAlpha" }) if (mat.HasProperty(p)) mat.SetFloat(p, (float)BlendMode.One);
                    if (mat.HasProperty("_AdditiveFog")) mat.SetFloat("_AdditiveFog", 1f);
                }
                if (mat.HasProperty("_Unlit")) mat.SetFloat("_Unlit", d.Unlit ? 1f : 0f);
                mat.enableInstancing = false;   // no two decals share a mesh
                mat.renderQueue = DecalQueue;
                EditorUtility.SetDirty(mat);
                decalMats[name] = mat;
                return mat;
            }

            /// A cell's node @p t, a decal: drawn under Cell_<id>/Decals, or false when it has no picture.
            bool PlaceDecal(WorldManifest.CellEntry c, Transform cell, Transform t, string node, MeshRenderer mr, bool isRoot)
            {
                Material mat = mr != null ? DecalMaterial(c, node) : null;
                if (mat == null) return false;
                if (!isRoot) t.SetParent(FindOrChild(cell, "Decals"), true);
                t.name = node;
                mr.sharedMaterials = Enumerable.Repeat(mat, Mathf.Max(1, mr.sharedMaterials.Length)).ToArray();
                mr.shadowCastingMode = ShadowCastingMode.Off;
                GameObjectUtility.SetStaticEditorFlags(t.gameObject, StaticEditorFlags.OccludeeStatic);
                sum.decals++;
                return true;
            }
        }
    }
}
