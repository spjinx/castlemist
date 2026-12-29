// Lean vertex layout for meshes drawn with the Castlemist/GW2 shader (2026-11-24, Guildstone audit "meshes").
//
// A merged mesh carried every channel any of its sources had, all Float32: 80-84 bytes a vertex. MeshLean.Apply keeps
// only what the materials read (the same switches as GW2Core.cginc), stores normals and tangents as SNorm8, colours as
// UNorm8 and each kept 2-component UV set as Float16 when its values stay within +-32 (Float32 otherwise). Piloted on
// Guildstone's Cell_c6_12_2x2 (2.81 -> 1.16 MiB, renders unchanged) before the merged cells were converted map-wide.
//
// A material on any other shader, or with one of the special modes on, keeps every channel. A 3- or 4-component UV set
// that is read leaves the mesh's UVs at their source format.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static class MeshLean
    {
        // bit i = vertex attribute i is read: 0 position, 1 normal, 2 tangent, 3 colour, 4..11 uv0..uv7
        public const int All = 0xFFF;
        static readonly string[] Special = { "_UseFire", "_UseCensusFx", "_CxMode", "_R3DMode", "_MeshParticle", "_UseWave", "_UseVolDecal", "_SmLift", "_UseStepMask",
                                             "_UseVoid", "_UseFlow", "_UseTwirl", "_UseFresnel", "_UseTar", "_UseBumpShade", "_UseDissolve", "_UseDye", "_VegMode" };

        static float F(Material m, string p) { return m.HasProperty(p) ? m.GetFloat(p) : 0f; }
        static bool On(Material m, string p) { return F(m, p) > 0.5f; }

        /// The vertex channels @p m reads, as a bit mask (All when it can't tell).
        public static int Needs(Material m)
        {
            if (m == null || m.shader == null) return All;
            string sn = m.shader.name;
            if (sn != "Castlemist/GW2" && !sn.StartsWith("Hidden/Castlemist/Locked/")) return All;
            foreach (string s in Special) if (Mathf.Abs(F(m, s)) > 1e-6f) return All;
            var sel = new List<float> { F(m, "_MainTexUV") };
            bool maskTex = !On(m, "_UseMaskConstant");
            if (On(m, "_UseDetailMod")) { sel.Add(F(m, "_DetailModUV")); if (Mathf.Abs(F(m, "_ModPtrb")) > 1e-6f && maskTex) sel.Add(F(m, "_MaskUV")); }
            if (On(m, "_UseNormalMap")) sel.Add(F(m, "_BumpMapUV"));
            if (On(m, "_UsePacked")) sel.Add(F(m, "_PackedMapUV"));
            if (On(m, "_UseParallax")) { sel.Add(F(m, "_OffsetUV")); sel.Add(F(m, "_ParallaxUV")); }
            if (On(m, "_UseInterior")) { sel.Add(F(m, "_InteriorUV")); sel.Add(F(m, "_InteriorAddUV")); if (maskTex) sel.Add(F(m, "_MaskUV")); }
            if (On(m, "_UseScreenLayer")) { sel.Add(F(m, "_ScreenUV")); if (maskTex) sel.Add(F(m, "_MaskUV")); }
            if (On(m, "_UseColorLayers"))
                for (int k = 0, n = Mathf.RoundToInt(F(m, "_UseLayerTex")); k < n; ++k) sel.Add(m.GetVector(k < 4 ? "_LayerUVA" : "_LayerUVB")[k & 3]);
            if (On(m, "_UseMask") && maskTex) sel.Add(F(m, "_MaskUV"));
            if (On(m, "_UseEmission")) { sel.Add(F(m, "_EmissionMapUV")); sel.Add(F(m, "_EmissionMaskUV")); }
            if (On(m, "_UseCutout")) sel.Add(F(m, "_CutoutUV"));
            if (Mathf.Abs(F(m, "_BasePtrb")) > 1e-6f || Mathf.Abs(F(m, "_MskPtrb")) > 1e-6f || Mathf.Abs(F(m, "_ModPtrb")) > 1e-6f || Mathf.Abs(F(m, "_EmissionPtrb")) > 1e-6f)
                sel.Add(F(m, "_PerturbUV"));
            int need = 1 | 2 | 1 << 10;   // position, normal, and uv6 where the mesh has it (a patch's plant colours, an outfit's pieces)
            bool from4 = On(m, "_UV1FromUV4");
            foreach (float s in sel)
            {
                int k = Mathf.Clamp(Mathf.RoundToInt(s), 0, 4);
                if (k == 1 && from4) k = 4;
                need |= 1 << (4 + k);
            }
            if (On(m, "_UseNormalMap") || On(m, "_UseParallax") || On(m, "_UseInterior")) need |= 4;
            if (On(m, "_UseVertexColor")) need |= 8;
            return need;
        }

        /// Rewrites @p mesh (readable) to the lean layout for @p mats. @p keepUv1: a baked lightmap will read UV1.
        public static void Apply(Mesh mesh, IEnumerable<Material> mats, bool keepUv1 = false)
        {
            if (mesh == null || mesh.vertexCount == 0 || !mesh.isReadable || !mesh.HasVertexAttribute(VertexAttribute.Normal)) return;
            int want = 1 | 2;
            foreach (Material m in mats) want |= Needs(m);
            if (keepUv1) want |= 1 << 5;

            Bounds bounds = mesh.bounds;
            var desc = new List<VertexAttributeDescriptor>();
            var uv = new List<Vector2>();
            foreach (VertexAttributeDescriptor a in mesh.GetVertexAttributes())
            {
                VertexAttribute at = a.attribute;
                if (at == VertexAttribute.Position) { desc.Add(new VertexAttributeDescriptor(at, VertexAttributeFormat.Float32, 3)); continue; }
                if (at == VertexAttribute.Normal) { desc.Add(new VertexAttributeDescriptor(at, VertexAttributeFormat.SNorm8, 4)); continue; }
                if (at == VertexAttribute.Tangent) { if ((want & 4) != 0) desc.Add(new VertexAttributeDescriptor(at, VertexAttributeFormat.SNorm8, 4)); continue; }
                if (at == VertexAttribute.Color) { if ((want & 8) != 0) desc.Add(new VertexAttributeDescriptor(at, VertexAttributeFormat.UNorm8, 4)); continue; }
                if (at >= VertexAttribute.TexCoord0 && at <= VertexAttribute.TexCoord7)
                {
                    int ch = at - VertexAttribute.TexCoord0;
                    if ((want & (1 << (4 + ch))) == 0) continue;
                    if (a.dimension != 2) { desc.Add(a); continue; }
                    mesh.GetUVs(ch, uv);
                    bool half = true;
                    foreach (Vector2 v in uv)
                        if (float.IsNaN(v.x) || float.IsNaN(v.y) || Mathf.Abs(v.x) > 32f || Mathf.Abs(v.y) > 32f) { half = false; break; }
                    desc.Add(new VertexAttributeDescriptor(at, half ? VertexAttributeFormat.Float16 : VertexAttributeFormat.Float32, 2));
                    continue;
                }
                desc.Add(a);   // blend weights / indices: as they are
            }
            // converts the mesh's existing data to the new formats and drops the channels left out
            mesh.SetVertexBufferParams(mesh.vertexCount, desc.ToArray());
            mesh.bounds = bounds;
        }
    }
}
