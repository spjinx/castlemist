using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Castlemist
{
    // Alpha-tested cards must retain the source UV channels and textures. Unwrapping each card
    // into the cell atlas destroys its silhouette, even when the atlas itself is large.
    public static class FoliageProxyBatches
    {
        /// Batches with fewer triangles are not built (Guildstone: 1,701 of 4,517, 6% of the triangles, 16-38% of the draws).
        public const int MinTriangles = 200;

        public static bool PreserveTextures(MeshRenderer renderer)
        {
            return renderer.sharedMaterials.Any(m => m != null &&
                ((m.HasProperty("_AlphaTest") && m.GetFloat("_AlphaTest") > .5f) ||
                 (m.HasProperty("_UseCutout") && m.GetFloat("_UseCutout") > .5f)));
        }

        public static void Build(IEnumerable<MeshRenderer> sources, Transform frame, string directory, string name)
        {
            var batches = new Dictionary<Material, List<CombineInstance>>();
            foreach (var renderer in sources)
            {
                var filter = renderer.GetComponent<MeshFilter>();
                if (filter == null || filter.sharedMesh == null) throw new InvalidOperationException("Missing foliage mesh: " + renderer.name);
                var materials = renderer.sharedMaterials;
                for (int sub = 0; sub < filter.sharedMesh.subMeshCount; sub++)
                {
                    if (sub >= materials.Length || materials[sub] == null) throw new InvalidOperationException("Missing foliage material: " + renderer.name);
                    if (!batches.TryGetValue(materials[sub], out var list)) batches[materials[sub]] = list = new List<CombineInstance>();
                    list.Add(new CombineInstance { mesh = filter.sharedMesh, subMeshIndex = sub,
                        transform = frame.worldToLocalMatrix * renderer.localToWorldMatrix });
                }
            }
            if (batches.Count == 0) return;
            string folder = directory + "/Foliage";
            if (!AssetDatabase.IsValidFolder(folder)) AssetDatabase.CreateFolder(directory, "Foliage");
            var root = new GameObject("Shared Material Foliage");
            root.transform.SetParent(frame, false);
            int index = 0;
            foreach (var pair in batches)
            {
                var mesh = new Mesh { name = name + "_Foliage_" + index++, indexFormat = IndexFormat.UInt32 };
                mesh.CombineMeshes(pair.Value.ToArray(), true, true, false);
                // 2026-11-25 (audit R2): a batch this small is a distant tuft costing a draw for almost no pixels.
                long tris = 0; for (int s = 0; s < mesh.subMeshCount; ++s) tris += mesh.GetIndexCount(s) / 3;
                if (tris < MinTriangles) { UnityEngine.Object.DestroyImmediate(mesh); continue; }
                MeshSimplify.DropUnused(mesh); // Retains all UV channels, tangents and vertex colours; no atlas UV quantization.
                // 2026-11-25 (audit row 5): lean layout, every channel kept and checked per vertex; unchanged if a check fails.
                if (!MeshPack.Pack(mesh, true, out string packWhy)) Debug.LogWarning("[FoliageProxyBatches] " + mesh.name + " kept its full layout: " + packWhy);
                string meshPath = folder + "/" + mesh.name + ".asset";
                var existing = AssetDatabase.LoadAssetAtPath<Mesh>(meshPath);
                if (existing != null) { EditorUtility.CopySerialized(mesh, existing); UnityEngine.Object.DestroyImmediate(mesh); mesh = existing; }
                else AssetDatabase.CreateAsset(mesh, meshPath);
                var meshSettings = new SerializedObject(mesh);
                var readable = meshSettings.FindProperty("m_IsReadable");
                if (readable == null) throw new InvalidOperationException("Generated mesh Read/Write setting unavailable: " + meshPath);
                readable.boolValue = false;
                meshSettings.ApplyModifiedProperties();
                AssetDatabase.SaveAssetIfDirty(mesh);
                AssetDatabase.TryGetGUIDAndLocalFileIdentifier(pair.Key, out string guid, out long localId);
                string materialPath = folder + "/Material_" + guid + "_" + localId + ".mat";
                var material = AssetDatabase.LoadAssetAtPath<Material>(materialPath);
                if (material == null)
                {
                    material = new Material(pair.Key) { name = pair.Key.name + " (batched distance foliage)", enableInstancing = true };
                    AssetDatabase.CreateAsset(material, materialPath);
                }
                else EditorUtility.CopySerialized(pair.Key, material);
                material.name = pair.Key.name + " (batched distance foliage)";
                material.enableInstancing = true;
                // The original object-space wind origin/scale is invalid after merging. Far proxies were static already.
                if (material.HasProperty("_VegMode")) material.SetFloat("_VegMode", 0);
                EditorUtility.SetDirty(material);
                AssetDatabase.SaveAssetIfDirty(material);
                var child = new GameObject("Foliage " + pair.Key.name);
                child.transform.SetParent(root.transform, false);
                child.layer = frame.gameObject.layer;
                child.AddComponent<MeshFilter>().sharedMesh = mesh;
                var output = child.AddComponent<MeshRenderer>();
                output.sharedMaterial = material;
                output.shadowCastingMode = ShadowCastingMode.Off;
                output.receiveShadows = false;
                output.lightProbeUsage = LightProbeUsage.Off;
                output.reflectionProbeUsage = ReflectionProbeUsage.Off;
                // New batches can use the existing occlusion bake as dynamic occludees. They never
                // occlude other tiles and do not need a new static-occludee bake to be culled.
                output.allowOcclusionWhenDynamic = true;
                GameObjectUtility.SetStaticEditorFlags(child, 0);
            }
        }
    }
}
