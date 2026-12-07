// castlemist: pack a generated mesh into a lean vertex layout without dropping anything a shader could read
// (2026-11-25; the Guildstone audit rows 5 and 6).
//
// Every channel the mesh has is kept. Position stays Float32. Normal and tangent become SNorm8 (far meshes) or
// SNorm16 (near meshes). Colour becomes UNorm8 when every value is inside 0..1. A 2-D UV channel becomes Float16 only
// when every value survives the round trip within 0.0005; anything else stays Float32 at its own dimension. Indices
// become 16-bit when they fit. The packed mesh is then read back and compared with the source vertex by vertex
// (positions exact, normal/tangent direction, colours, UVs, the whole index buffer, submesh descriptors); if any
// check fails the mesh is left as it was and Pack returns false.
//
// Never choose channels to drop by reading material switches here: a lean pilot that did (11-24) shipped corrupt
// merged meshes. And never set Unity's mesh compression on .asset meshes: it is lossy on disk.

using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    public static class MeshPack
    {
        public const float UvTolerance = 0.0005f;

        /// Packs @p mesh in place. @p far: SNorm8 normals/tangents (stand-ins seen from 80 m or more), else SNorm16.
        public static bool Pack(Mesh mesh, bool far, out string why)
        {
            why = null;
            if (mesh == null || mesh.vertexCount == 0) { why = "empty"; return false; }
            if (!mesh.isReadable) { why = "not readable"; return false; }
            if (mesh.HasVertexAttribute(VertexAttribute.BlendWeight) || mesh.blendShapeCount > 0) { why = "skinned"; return false; }
            if (!mesh.HasVertexAttribute(VertexAttribute.Normal)) { why = "no normals"; return false; }
            int vc = mesh.vertexCount;
            var pos = new List<Vector3>(); mesh.GetVertices(pos);
            var nrm = new List<Vector3>(); mesh.GetNormals(nrm);
            bool tan = mesh.HasVertexAttribute(VertexAttribute.Tangent);
            var tg = new List<Vector4>(); if (tan) mesh.GetTangents(tg);
            bool col = mesh.HasVertexAttribute(VertexAttribute.Color);
            var cl = new List<Color>(); if (col) mesh.GetColors(cl);
            bool col8 = col;
            if (col) foreach (var c in cl) if (c.r < 0 || c.g < 0 || c.b < 0 || c.a < 0 || c.r > 1 || c.g > 1 || c.b > 1 || c.a > 1) { col8 = false; break; }
            var uvCh = new List<int>(); var uvDim = new List<int>(); var uvHalf = new List<bool>(); var uvData = new List<List<Vector4>>();
            for (int ch = 0; ch < 8; ++ch)
            {
                var a = VertexAttribute.TexCoord0 + ch;
                if (!mesh.HasVertexAttribute(a)) continue;
                int dim = mesh.GetVertexAttributeDimension(a);
                var data = new List<Vector4>(); mesh.GetUVs(ch, data);
                bool half = dim == 2;
                if (half)
                    foreach (var v in data)
                        if (float.IsNaN(v.x) || float.IsNaN(v.y) ||
                            Mathf.Abs(Mathf.HalfToFloat(Mathf.FloatToHalf(v.x)) - v.x) > UvTolerance ||
                            Mathf.Abs(Mathf.HalfToFloat(Mathf.FloatToHalf(v.y)) - v.y) > UvTolerance) { half = false; break; }
                uvCh.Add(ch); uvDim.Add(dim); uvHalf.Add(half); uvData.Add(data);
            }

            var nf = far ? VertexAttributeFormat.SNorm8 : VertexAttributeFormat.SNorm16;
            int nSize = far ? 4 : 8;
            var desc = new List<VertexAttributeDescriptor>
            {
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Normal, nf, 4),
            };
            if (tan) desc.Add(new VertexAttributeDescriptor(VertexAttribute.Tangent, nf, 4));
            if (col) desc.Add(new VertexAttributeDescriptor(VertexAttribute.Color, col8 ? VertexAttributeFormat.UNorm8 : VertexAttributeFormat.Float32, 4));
            for (int u = 0; u < uvCh.Count; ++u)
                desc.Add(new VertexAttributeDescriptor(VertexAttribute.TexCoord0 + uvCh[u], uvHalf[u] ? VertexAttributeFormat.Float16 : VertexAttributeFormat.Float32, uvDim[u]));
            int stride = 12 + nSize + (tan ? nSize : 0) + (col ? (col8 ? 4 : 16) : 0);
            for (int u = 0; u < uvCh.Count; ++u) stride += uvHalf[u] ? 4 : 4 * uvDim[u];

            var buf = new byte[vc * stride];
            for (int i = 0; i < vc; ++i)
            {
                int o = i * stride;
                F32(buf, o, pos[i].x); F32(buf, o + 4, pos[i].y); F32(buf, o + 8, pos[i].z); o += 12;
                Vector3 n = nrm[i].sqrMagnitude > 1e-12f ? nrm[i].normalized : Vector3.up;
                o = Norm(buf, o, far, n.x, n.y, n.z, 0f);
                if (tan)
                {
                    var t = new Vector3(tg[i].x, tg[i].y, tg[i].z);
                    t = t.sqrMagnitude > 1e-12f ? t.normalized : Vector3.right;
                    o = Norm(buf, o, far, t.x, t.y, t.z, tg[i].w < 0 ? -1f : 1f);
                }
                if (col)
                {
                    var c = cl[i];
                    if (col8) { buf[o] = U8(c.r); buf[o + 1] = U8(c.g); buf[o + 2] = U8(c.b); buf[o + 3] = U8(c.a); o += 4; }
                    else { F32(buf, o, c.r); F32(buf, o + 4, c.g); F32(buf, o + 8, c.b); F32(buf, o + 12, c.a); o += 16; }
                }
                for (int u = 0; u < uvCh.Count; ++u)
                {
                    var v = uvData[u][i];
                    if (uvHalf[u]) { H16(buf, o, v.x); H16(buf, o + 2, v.y); o += 4; }
                    else { for (int k = 0; k < uvDim[u]; ++k) F32(buf, o + 4 * k, v[k]); o += 4 * uvDim[u]; }
                }
            }

            // indices: the whole buffer as it is, submeshes as they are
            int subs = mesh.subMeshCount;
            var subDesc = new SubMeshDescriptor[subs];
            for (int s = 0; s < subs; ++s) subDesc[s] = mesh.GetSubMesh(s);
            int[] ix;
            using (var arr = Mesh.AcquireReadOnlyMeshData(mesh))
            {
                var d = arr[0];
                if (d.indexFormat == IndexFormat.UInt16) { var a16 = d.GetIndexData<ushort>(); ix = new int[a16.Length]; for (int i = 0; i < ix.Length; ++i) ix[i] = a16[i]; }
                else { var a32 = d.GetIndexData<uint>(); ix = new int[a32.Length]; for (int i = 0; i < ix.Length; ++i) ix[i] = (int)a32[i]; }
            }
            int maxIx = 0; foreach (int q in ix) if (q > maxIx) maxIx = q;
            bool small = maxIx < 65535 && vc <= 65535;
            Bounds bounds = mesh.bounds;

            var packed = new Mesh { name = mesh.name };
            packed.SetVertexBufferParams(vc, desc.ToArray());
            packed.SetVertexBufferData(buf, 0, 0, buf.Length);
            if (small)
            {
                var o16 = new ushort[ix.Length]; for (int i = 0; i < ix.Length; ++i) o16[i] = (ushort)ix[i];
                packed.SetIndexBufferParams(ix.Length, IndexFormat.UInt16);
                packed.SetIndexBufferData(o16, 0, 0, ix.Length, MeshUpdateFlags.DontValidateIndices);
            }
            else
            {
                var o32 = new uint[ix.Length]; for (int i = 0; i < ix.Length; ++i) o32[i] = (uint)ix[i];
                packed.SetIndexBufferParams(ix.Length, IndexFormat.UInt32);
                packed.SetIndexBufferData(o32, 0, 0, ix.Length, MeshUpdateFlags.DontValidateIndices);
            }
            packed.subMeshCount = subs;
            for (int s = 0; s < subs; ++s) packed.SetSubMesh(s, subDesc[s], MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices);
            packed.bounds = bounds;

            why = Verify(packed, pos, nrm, tan ? tg : null, col ? cl : null, uvCh, uvHalf, uvData, ix, subDesc, far);
            if (why != null) { Object.DestroyImmediate(packed); return false; }
            // keep the asset identity: copy the packed data into the original object
            mesh.Clear();
            mesh.SetVertexBufferParams(vc, desc.ToArray());
            mesh.SetVertexBufferData(buf, 0, 0, buf.Length);
            if (small)
            {
                var o16 = new ushort[ix.Length]; for (int i = 0; i < ix.Length; ++i) o16[i] = (ushort)ix[i];
                mesh.SetIndexBufferParams(ix.Length, IndexFormat.UInt16);
                mesh.SetIndexBufferData(o16, 0, 0, ix.Length, MeshUpdateFlags.DontValidateIndices);
            }
            else
            {
                var o32 = new uint[ix.Length]; for (int i = 0; i < ix.Length; ++i) o32[i] = (uint)ix[i];
                mesh.SetIndexBufferParams(ix.Length, IndexFormat.UInt32);
                mesh.SetIndexBufferData(o32, 0, 0, ix.Length, MeshUpdateFlags.DontValidateIndices);
            }
            mesh.subMeshCount = subs;
            for (int s = 0; s < subs; ++s) mesh.SetSubMesh(s, subDesc[s], MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices);
            mesh.bounds = bounds;
            Object.DestroyImmediate(packed);
            return true;
        }

        static string Verify(Mesh m, List<Vector3> pos, List<Vector3> nrm, List<Vector4> tg, List<Color> cl,
                             List<int> uvCh, List<bool> uvHalf, List<List<Vector4>> uvData, int[] ix, SubMeshDescriptor[] subs, bool far)
        {
            float minDot = far ? 0.995f : 0.9999f;
            int vc = pos.Count;
            if (m.vertexCount != vc || m.subMeshCount != subs.Length) return "count";
            var p2 = new List<Vector3>(); m.GetVertices(p2);
            for (int i = 0; i < vc; ++i) if (p2[i] != pos[i]) return "position " + i;
            var n2 = new List<Vector3>(); m.GetNormals(n2);
            for (int i = 0; i < vc; ++i) if (nrm[i].sqrMagnitude > 1e-12f && Vector3.Dot(n2[i].normalized, nrm[i].normalized) < minDot) return "normal " + i;
            if (tg != null)
            {
                var t2 = new List<Vector4>(); m.GetTangents(t2);
                for (int i = 0; i < vc; ++i)
                {
                    var a = new Vector3(tg[i].x, tg[i].y, tg[i].z); if (a.sqrMagnitude < 1e-12f) continue;
                    var b = new Vector3(t2[i].x, t2[i].y, t2[i].z);
                    if (Vector3.Dot(a.normalized, b.normalized) < minDot || (tg[i].w < 0) != (t2[i].w < 0)) return "tangent " + i;
                }
            }
            if (cl != null)
            {
                var c2 = new List<Color>(); m.GetColors(c2);
                for (int i = 0; i < vc; ++i)
                    if (Mathf.Abs(c2[i].r - cl[i].r) > 0.0025f || Mathf.Abs(c2[i].g - cl[i].g) > 0.0025f ||
                        Mathf.Abs(c2[i].b - cl[i].b) > 0.0025f || Mathf.Abs(c2[i].a - cl[i].a) > 0.0025f) return "colour " + i;
            }
            for (int u = 0; u < uvCh.Count; ++u)
            {
                var u2 = new List<Vector4>(); m.GetUVs(uvCh[u], u2);
                float tol = uvHalf[u] ? UvTolerance : 0f;
                for (int i = 0; i < vc; ++i)
                {
                    var d = u2[i] - uvData[u][i];
                    if (Mathf.Abs(d.x) > tol || Mathf.Abs(d.y) > tol || Mathf.Abs(d.z) > tol || Mathf.Abs(d.w) > tol) return "uv" + uvCh[u] + " " + i;
                }
            }
            using (var arr = Mesh.AcquireReadOnlyMeshData(m))
            {
                var d = arr[0];
                int n = d.indexFormat == IndexFormat.UInt16 ? d.GetIndexData<ushort>().Length : d.GetIndexData<uint>().Length;
                if (n != ix.Length) return "index count";
                if (d.indexFormat == IndexFormat.UInt16) { var a = d.GetIndexData<ushort>(); for (int i = 0; i < n; ++i) if (a[i] != ix[i]) return "index " + i; }
                else { var a = d.GetIndexData<uint>(); for (int i = 0; i < n; ++i) if ((int)a[i] != ix[i]) return "index " + i; }
            }
            for (int s = 0; s < subs.Length; ++s)
            {
                var a = subs[s]; var b = m.GetSubMesh(s);
                if (a.indexStart != b.indexStart || a.indexCount != b.indexCount || a.baseVertex != b.baseVertex ||
                    a.topology != b.topology || a.firstVertex != b.firstVertex || a.vertexCount != b.vertexCount) return "submesh " + s;
            }
            return null;
        }

        static void F32(byte[] b, int o, float v)
        {
            int bits = System.BitConverter.SingleToInt32Bits(v);
            b[o] = (byte)bits; b[o + 1] = (byte)(bits >> 8); b[o + 2] = (byte)(bits >> 16); b[o + 3] = (byte)(bits >> 24);
        }
        static void H16(byte[] b, int o, float v) { ushort h = Mathf.FloatToHalf(v); b[o] = (byte)h; b[o + 1] = (byte)(h >> 8); }
        static byte U8(float v) { return (byte)Mathf.Clamp(Mathf.RoundToInt(v * 255f), 0, 255); }
        static int Norm(byte[] b, int o, bool far, float x, float y, float z, float w)
        {
            if (far)
            {
                b[o] = S8(x); b[o + 1] = S8(y); b[o + 2] = S8(z); b[o + 3] = S8(w);
                return o + 4;
            }
            S16(b, o, x); S16(b, o + 2, y); S16(b, o + 4, z); S16(b, o + 6, w);
            return o + 8;
        }
        static byte S8(float v) { return (byte)(sbyte)Mathf.Clamp(Mathf.RoundToInt(v * 127f), -127, 127); }
        static void S16(byte[] b, int o, float v)
        {
            short s = (short)Mathf.Clamp(Mathf.RoundToInt(v * 32767f), -32767, 32767);
            b[o] = (byte)s; b[o + 1] = (byte)(s >> 8);
        }
    }
}
