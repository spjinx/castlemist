// castlemist avatar: the avatar's GW2 weapons merged into one skinned mesh (2026-11-07).
// Castlemist > Avatar > Merge GW2 Weapons (selected avatar). Needs VRCFury.
//
// Weapons: every "GW2 <name>" object inside the armature (GW2 Axe Hip, GW2 Torch Hip, GW2 Greatsword Back...)
// with renderers under it, numbered 1..n by name. Its renderers (skinned, or a plain mesh: skinned to its own
// transform) go into one renderer "GW2 Weapons Mesh" on the avatar root, posed as they are now (bind poses
// taken from the current bone transforms; a missing bone = the renderer's own transform, unskinned, as Unity
// draws it); each material stays one submesh, shared across weapons.
// Toggles, per weapon:
//   Poiyomi materials  UV Tile Discard on UV3 (no weapon material samples UV3), the weapon's tile
//                      (row (n / 4), column (n % 4)): unlocked, switched on, locked again (ThryEditor)
//   Castlemist GW2 /   the weapon's number in UV6; material._OutfitHide<n> drops its triangles
//   GW2 Distort
// A VRCFury Full Controller on the merged object: a layer, a saved synced Bool "GW2Weapon/<name>" (on) and a
// "GW2 Weapons" submenu toggle per weapon. The original renderers are removed (Undo restores them);
// running it again on a merged avatar does nothing.
#if CASTLEMIST_VRC_AVATARS && CASTLEMIST_VRCFURY
using System;
using System.Collections.Generic;
using System.Linq;
using com.vrcfury.api;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Avatars.ScriptableObjects;

namespace Castlemist.Avatar
{
    public static class GW2Weapons
    {
        const string MergedName = "GW2 Weapons Mesh", ParamPrefix = "GW2Weapon/", OutDir = "Assets/CastlemistAvatar/Generated/GW2 Weapons";
        const int DiscardUv = 3, MaxWeapons = 8;
        static readonly string[] NotWeapons = { "GW2 HUD", "GW2 Outfit", "GW2 Warclaw" };

        [MenuItem("Castlemist/Avatar/Merge GW2 Weapons (selected avatar)")]
        public static void Menu()
        {
            var avatar = Selection.gameObjects.Select(g => g.GetComponent<VRCAvatarDescriptor>()).FirstOrDefault(d => d != null);
            if (avatar == null) { EditorUtility.DisplayDialog("GW2 weapons", "Select the avatar in the scene first.", "OK"); return; }
            Debug.Log("CASTLEMIST " + Merge(avatar));
        }

        static string Tag(Transform w) => w.name.StartsWith("GW2 ") ? w.name.Substring(4) : w.name;

        /// Merges `avatar`'s GW2 weapons; a one-line report.
        public static string Merge(VRCAvatarDescriptor avatar)
        {
            Transform av = avatar.transform;
            if (av.Find(MergedName) != null) return "gw2 weapons on " + avatar.name + ": already merged";
            var anim = av.GetComponent<Animator>();
            Transform hips = anim != null && anim.isHuman ? anim.GetBoneTransform(HumanBodyBones.Hips) : null;
            if (hips == null) return "gw2 weapons: " + avatar.name + " has no humanoid hips";
            Transform armature = hips.parent;
            var weapons = armature.GetComponentsInChildren<Transform>(true)
                .Where(t => t.name.StartsWith("GW2 ") && !NotWeapons.Contains(t.name) && (t.parent == null || !t.parent.GetComponentsInParent<Transform>(true).Any(p => p.name.StartsWith("GW2 "))))
                .Where(t => t.GetComponentsInChildren<Renderer>(true).Any(r => r is SkinnedMeshRenderer || r is MeshRenderer))
                .OrderBy(t => t.name).ToList();
            if (weapons.Count == 0) return "gw2 weapons: none on " + avatar.name;
            if (weapons.Count > MaxWeapons) return "gw2 weapons: more than " + MaxWeapons;
            var notes = new List<string>();
            if (!AssetDatabase.IsValidFolder(OutDir)) { AssetDatabase.CreateFolder("Assets/CastlemistAvatar/Generated", "GW2 Weapons"); }

            // their meshes readable (an fbx imported without Read/Write)
            foreach (Renderer r in weapons.SelectMany(w => w.GetComponentsInChildren<Renderer>(true)))
            {
                Mesh me = r is SkinnedMeshRenderer s0 ? s0.sharedMesh : r.GetComponent<MeshFilter>()?.sharedMesh;
                if (me == null || me.isReadable) continue;
                if (AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(me)) is ModelImporter mi && !mi.isReadable) { mi.isReadable = true; mi.SaveAndReimport(); notes.Add(System.IO.Path.GetFileName(mi.assetPath) + " made readable"); }
            }

            var go = new GameObject(MergedName);
            Undo.RegisterCreatedObjectUndo(go, "Merge GW2 weapons");
            go.transform.SetParent(av, false);
            Matrix4x4 toMerged = go.transform.worldToLocalMatrix;

            var bones = new List<Transform>(); var boneAt = new Dictionary<Transform, int>();
            int Bone(Transform t) { if (!boneAt.TryGetValue(t, out int i)) { i = bones.Count; boneAt[t] = i; bones.Add(t); } return i; }
            var pos = new List<Vector3>(); var nrm = new List<Vector3>(); var tan = new List<Vector4>(); var col = new List<Color>();
            var uvs = Enumerable.Range(0, 5).Select(_ => new List<Vector2>()).ToArray();
            var num = new List<Vector2>(); var bw = new List<BoneWeight>();
            var tris = new Dictionary<Material, List<int>>();
            var materials = new List<Material>();
            var sources = new List<Renderer>();

            for (int wi = 0; wi < weapons.Count; wi++)
            {
                int n = wi + 1;
                Vector2 tile = new Vector2(n % 4 + 0.5f, n / 4 + 0.5f);
                foreach (Renderer r in weapons[wi].GetComponentsInChildren<Renderer>(true).Where(r => r is SkinnedMeshRenderer || r is MeshRenderer))
                {
                    var smr = r as SkinnedMeshRenderer;
                    Mesh me = smr != null ? smr.sharedMesh : r.GetComponent<MeshFilter>()?.sharedMesh;
                    if (me == null) continue;
                    if (!me.isReadable) { notes.Add(r.name + ": mesh not readable, skipped"); continue; }
                    sources.Add(r);
                    Vector3[] v = me.vertices, nm = me.normals; Vector4[] tg = me.tangents; Color[] c = me.colors;
                    var muv = Enumerable.Range(0, 5).Select(u => { var l = new List<Vector2>(); me.GetUVs(u, l); return l; }).ToArray();
                    BoneWeight[] w = smr != null ? me.boneWeights : null;
                    Matrix4x4[] skin = null; int[] map = null;
                    if (smr != null)
                    {
                        // this mesh's skinning matrices now (bone now x bind pose): its vertices posed as they are
                        Matrix4x4[] bp = me.bindposes;
                        skin = new Matrix4x4[smr.bones.Length]; map = new int[smr.bones.Length];
                        for (int b = 0; b < smr.bones.Length; b++)
                        {
                            // a missing bone: Unity draws such vertices unskinned, in the renderer's own space
                            // (the weapons came with all their bones missing), so that's where they go
                            Transform bt = smr.bones[b];
                            skin[b] = bt != null ? bt.localToWorldMatrix * bp[b] : r.transform.localToWorldMatrix;
                            map[b] = Bone(bt != null ? bt : r.transform);
                        }
                    }
                    int rigid = smr == null ? Bone(r.transform) : -1;
                    for (int sm = 0; sm < me.subMeshCount && sm < r.sharedMaterials.Length; sm++)
                    {
                        Material mat = r.sharedMaterials[sm];
                        if (mat == null) continue;
                        // a GrabPass heat haze (GW2 Distort) on an always-visible weapon is a full screen copy per frame for
                        // every viewer (two in VR; 2026-11-09): left out of the merge
                        if (mat.shader != null && mat.shader.name == "Castlemist/GW2 Distort") { notes.Add(r.name + ": " + mat.name + " (GW2 Distort haze) left out"); continue; }
                        if (!tris.TryGetValue(mat, out var list)) { list = tris[mat] = new List<int>(); materials.Add(mat); }
                        bool poi = mat.shader.name.ToLowerInvariant().Contains("poiyomi");
                        var local = new Dictionary<int, int>();
                        foreach (int i in me.GetTriangles(sm))
                        {
                            if (!local.TryGetValue(i, out int ni))
                            {
                                ni = pos.Count; local[i] = ni;
                                Matrix4x4 m;
                                BoneWeight x;
                                if (smr != null)
                                {
                                    BoneWeight s = w.Length > 0 ? w[i] : new BoneWeight { weight0 = 1 };
                                    m = Blend(skin, s);
                                    x = s;
                                    x.boneIndex0 = map[s.boneIndex0]; x.boneIndex1 = map[s.boneIndex1]; x.boneIndex2 = map[s.boneIndex2]; x.boneIndex3 = map[s.boneIndex3];
                                }
                                else { m = r.transform.localToWorldMatrix; x = new BoneWeight { boneIndex0 = rigid, weight0 = 1 }; }
                                Matrix4x4 full = toMerged * m;
                                pos.Add(full.MultiplyPoint3x4(v[i]));
                                nrm.Add(nm.Length > 0 ? full.MultiplyVector(nm[i]).normalized : Vector3.up);
                                Vector4 t4 = tg.Length > 0 ? tg[i] : new Vector4(1, 0, 0, 1);
                                Vector3 t3 = full.MultiplyVector(t4).normalized;
                                tan.Add(new Vector4(t3.x, t3.y, t3.z, t4.w));
                                col.Add(c.Length > 0 ? c[i] : Color.white);
                                for (int u = 0; u < 5; u++) uvs[u].Add(muv[u].Count > 0 ? muv[u][i] : Vector2.zero);
                                if (poi) uvs[DiscardUv][ni] = tile;
                                num.Add(new Vector2(n, 0));
                                bw.Add(x);
                            }
                            list.Add(ni);
                        }
                    }
                }
            }
            if (pos.Count == 0) { Undo.DestroyObjectImmediate(go); return "gw2 weapons: nothing to merge"; }

            // bind poses: the merged mesh's space to each bone, as they stand now
            var bind = bones.Select(b => b.worldToLocalMatrix * go.transform.localToWorldMatrix).ToArray();
            var mesh = new Mesh { name = MergedName, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            mesh.SetVertices(pos); mesh.SetNormals(nrm); mesh.SetTangents(tan); mesh.SetColors(col);
            for (int u = 0; u < 5; u++) mesh.SetUVs(u, uvs[u]);
            mesh.SetUVs(6, num);
            mesh.boneWeights = bw.ToArray(); mesh.bindposes = bind;
            mesh.subMeshCount = materials.Count;
            for (int s = 0; s < materials.Count; s++) mesh.SetTriangles(tris[materials[s]], s, false);
            mesh.RecalculateBounds();
            string meshPath = OutDir + "/" + avatar.name + " " + MergedName + ".asset";
            AssetDatabase.DeleteAsset(meshPath);
            AssetDatabase.CreateAsset(mesh, meshPath);

            var smrOut = go.AddComponent<SkinnedMeshRenderer>();
            smrOut.sharedMesh = mesh; smrOut.bones = bones.ToArray(); smrOut.sharedMaterials = materials.ToArray();
            smrOut.rootBone = hips;
            // bounds round the hips: the weapons at the hips and on the back, reaching out to the hands
            smrOut.localBounds = new Bounds(Vector3.zero, Vector3.one * 2.5f);
            foreach (Renderer r in sources) Undo.DestroyObjectImmediate(r is SkinnedMeshRenderer ? (UnityEngine.Object)r : r.gameObject.GetComponent<MeshFilter>());
            foreach (Renderer r in sources.Where(r => r != null)) Undo.DestroyObjectImmediate(r);

            // UV Tile Discard on the Poiyomi materials (UV3)
            foreach (Material m in materials.Where(m => m.shader.name.ToLowerInvariant().Contains("poiyomi")))
            {
                bool wasLocked = m.shader.name.Contains("Locked");
                if (wasLocked && !GW2Outfits.ThryLock(m, false)) { notes.Add(m.name + ": locked, ThryEditor couldn't unlock it (no tile discard)"); continue; }
                if (!m.HasProperty("_EnableUDIMDiscardOptions")) { notes.Add(m.name + ": no UV Tile Discard in its shader"); continue; }
                Undo.RecordObject(m, "Merge GW2 weapons");
                m.SetFloat("_EnableUDIMDiscardOptions", 1); m.EnableKeyword("POI_UDIMDISCARD");
                m.SetFloat("_UDIMDiscardUV", DiscardUv); m.SetFloat("_UDIMDiscardMode", 0);
                for (int row = 0; row < 4; row++)
                    for (int c = 0; c < 4; c++) { m.SetFloat(Tile(row, c), 0); m.SetOverrideTag(Tile(row, c) + "Animated", "1"); }
                EditorUtility.SetDirty(m);
                if (wasLocked && !GW2Outfits.ThryLock(m, true)) notes.Add(m.name + ": unlocked for tile discard but not locked again: lock it in its inspector");
            }

            Toggles(avatar, go, weapons.Select(w => (Tag(w), -1)).ToList(), materials.Any(m => m.shader.name.ToLowerInvariant().Contains("poiyomi")), notes);
            EditorUtility.SetDirty(av.gameObject);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(av.gameObject.scene);
            AssetDatabase.SaveAssets();
            return "gw2 weapons on " + avatar.name + ": " + sources.Count + " renderers of " + weapons.Count + " weapons (" + string.Join(", ", weapons.Select((w, i) => (i + 1) + " " + Tag(w))) +
                   ") into one: " + pos.Count + " vertices, " + materials.Count + " materials" + (notes.Count > 0 ? " -- " + string.Join("; ", notes) : "");
        }

        [MenuItem("Castlemist/Avatar/Rebuild GW2 Weapons from Set FBX (merged avatar + weapon set fbx)")]
        public static void MenuSet()
        {
            var avatar = Selection.gameObjects.Select(g => g.GetComponent<VRCAvatarDescriptor>()).FirstOrDefault(d => d != null);
            string fbx = Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).FirstOrDefault(x => x.EndsWith(".fbx", StringComparison.OrdinalIgnoreCase));
            if (avatar == null || fbx == null) { EditorUtility.DisplayDialog("GW2 weapons", "Select the avatar (its weapons merged) in the scene AND the weapon set .fbx in the Project window.", "OK"); return; }
            Debug.Log("CASTLEMIST " + FromSet(avatar, fbx));
        }

        /// Rebuilds "GW2 Weapons Mesh" from a castlemist weapon set (character-assemble's weapons fbx: per weapon
        /// "<Kind> <Stow>|..." pieces -- Hip, Back -- where GW2 stows it and "<Kind> Hand|..." where it is drawn, each
        /// on the set's own armature (x100 bone scale, facing 180 degrees about Y from the avatar)). Every weapon is
        /// ONE copy of its geometry, skinned to its own root "GW2 Weapons Mesh/<tag>"; a VRC Parent Constraint moves
        /// the root between a stow anchor (on the stowed pieces' bone) and a hand anchor (on the drawn pieces' bone),
        /// both placed by fitting the weapon onto the set's two placements. A weapon with a rig (`rigs`: kind -> its
        /// own model fbx) is that model with a copy of its armature under the root (its chain: a hanging PhysBone).
        /// Weapons are numbered by their stowed group's name (the toggles keep their names). Materials: the merged
        /// mesh's own, matched to the pieces by UV0 bounds and vertex count. Stances: GW2Stance's machines in the
        /// avatar's Base controller (else Unarmed 0, One-handed 1, Greatsword 2); a weapon draws in the one its kind
        /// names, else One-handed.
        public static string FromSet(VRCAvatarDescriptor avatar, string setFbx, Dictionary<string, string> rigs = null, Dictionary<string, Material> extraMats = null)
        {
            Transform av = avatar.transform;
            var old = av.Find(MergedName)?.GetComponent<SkinnedMeshRenderer>();
            if (old == null) return "gw2 weapons: merge " + avatar.name + "'s weapons first (their materials come from it)";
            var set = AssetDatabase.LoadAssetAtPath<GameObject>(setFbx);
            if (set == null) return "gw2 weapons: no " + setFbx;
            var notes = new List<string>();
            foreach (Transform t in av.GetComponentsInChildren<Transform>(true).Where(t => t.name.StartsWith("GW2 ") && (t.name.EndsWith(" Rig (stowed)") || t.name.EndsWith(" Rig (drawn)") || t.name.StartsWith(AnchorPrefix))).ToList())
                if (t != null) Undo.DestroyObjectImmediate(t.gameObject);
            var avBones = av.GetComponentsInChildren<Transform>(true).Where(t => !t.GetComponent<Renderer>() && !t.IsChildOf(old.transform)).GroupBy(t => t.name).ToDictionary(g => g.Key, g => g.First());

            // the merged mesh's pieces per weapon (its first 4 piece numbers): (material, UV0 bounds, vertex count)
            Mesh om = old.sharedMesh;
            var ouv0 = new List<Vector2>(); om.GetUVs(0, ouv0); var ouv6 = new List<Vector2>(); om.GetUVs(6, ouv6);
            var oldPieces = new Dictionary<int, List<(Material m, Rect r, int count)>>();
            for (int sm = 0; sm < om.subMeshCount; sm++)
                foreach (var g in om.GetIndices(sm).Distinct().GroupBy(i => (int)(ouv6[i].x + 0.5f)).Where(g => g.Key >= 1 && g.Key <= 4))
                {
                    var pts = g.Select(i => ouv0[i]).ToList();
                    if (!oldPieces.TryGetValue(g.Key, out var l)) oldPieces[g.Key] = l = new List<(Material, Rect, int)>();
                    l.Add((old.sharedMaterials[sm], Rect.MinMaxRect(pts.Min(q => q.x), pts.Min(q => q.y), pts.Max(q => q.x), pts.Max(q => q.y)), pts.Count));
                }

            var groups = set.GetComponentsInChildren<SkinnedMeshRenderer>(true).Where(r => r.sharedMesh != null && r.name.Contains("|"))
                .GroupBy(r => r.name.Split('|')[0]).ToDictionary(g => g.Key, g => g.OrderBy(r => r.name).ToList());
            // land weapons first, by name (their numbers, tiles and toggles as before), then the water ones
            var stowNames = groups.Keys.Where(k => !k.EndsWith(" Hand")).OrderBy(k => IsWater(k) ? 1 : 0).ThenBy(k => k).ToList();
            if (stowNames.Count == 0 || stowNames.Count > MaxWeapons) return "gw2 weapons: " + stowNames.Count + " stowed weapons in the set";

            var stances = new Dictionary<string, int>();
            var baseAc = avatar.baseAnimationLayers.FirstOrDefault(l => l.type == VRCAvatarDescriptor.AnimLayerType.Base).animatorController as AnimatorController;
            if (baseAc != null)
                foreach (var t in baseAc.layers[0].stateMachine.states.SelectMany(x => x.state.transitions))
                    if (t.destinationStateMachine != null && t.conditions.Length == 1 && t.conditions[0].parameter == GW2Animator.StanceParam && t.conditions[0].mode == AnimatorConditionMode.Equals)
                        stances[t.destinationStateMachine.name] = (int)t.conditions[0].threshold;
            if (stances.Count == 0) { stances["Unarmed"] = 0; stances["One-handed"] = 1; stances["Greatsword"] = 2; notes.Add("no GW2Stance machines in its Base controller: stances Unarmed 0, One-handed 1, Greatsword 2"); }
            int StanceOf(string kind) => stances.TryGetValue(kind, out int k) ? k : stances.TryGetValue("One-handed", out k) ? k : 1;

            var go = new GameObject(MergedName + " (new)");
            Undo.RegisterCreatedObjectUndo(go, "Rebuild GW2 weapons");
            go.transform.SetParent(av, false);
            go.transform.SetPositionAndRotation(old.transform.position, old.transform.rotation);
            Matrix4x4 setToAvatar = av.localToWorldMatrix * Matrix4x4.Rotate(Quaternion.Euler(0, 180, 0));

            // a set piece's vertices where the set puts them, on the avatar (world)
            Vector3[] SetWorld(SkinnedMeshRenderer r)
            {
                Mesh me = r.sharedMesh; var bp = me.bindposes; var w = me.boneWeights;
                var skin = r.bones.Select((bt, i) => bt != null ? bt.localToWorldMatrix * bp[i] : r.transform.localToWorldMatrix).ToArray();
                return me.vertices.Select((v, i) => (setToAvatar * Blend(skin, w[i])).MultiplyPoint3x4(v)).ToArray();
            }
            Transform BoneOf(SkinnedMeshRenderer r)
            {
                var w = r.sharedMesh.boneWeights;
                return w.Length > 0 && r.bones[w[0].boneIndex0] != null && avBones.TryGetValue(r.bones[w[0].boneIndex0].name, out Transform t) ? t : null;
            }

            // one geometry per weapon: (renderer to read, skinning matrices, bone per index, piece number)
            var bones = new List<Transform>(); var boneAt = new Dictionary<Transform, int>();
            int Bone(Transform t) { if (!boneAt.TryGetValue(t, out int i)) { i = bones.Count; boneAt[t] = i; bones.Add(t); } return i; }
            var pos = new List<Vector3>(); var nrm = new List<Vector3>(); var tan = new List<Vector4>();
            var uvs = Enumerable.Range(0, 5).Select(_ => new List<Vector2>()).ToArray();
            var num = new List<Vector2>(); var bw = new List<BoneWeight>();
            var tris = new Dictionary<Material, List<int>>(); var materials = new List<Material>();
            var weapons = new List<(string tag, int stance, bool water)>();
            Matrix4x4 toMerged = go.transform.worldToLocalMatrix;

            for (int wi = 0; wi < stowNames.Count; wi++)
            {
                int n = wi + 1; string stowName = stowNames[wi]; string kind = stowName.Split(' ')[0];
                var stowPieces = groups[stowName];
                groups.TryGetValue(kind + " Hand", out var handPieces);
                // a water weapon: shown underwater only; the first set (AquaticA) drawn in any weapon stance, the
                // second stays on the back (GW2 swaps between them)
                bool water = IsWater(stowName);
                int stance = handPieces == null ? -1 : !water ? StanceOf(kind) : kind == "AquaticA" ? AnyStance : -1;
                weapons.Add((stowName, stance, water));
                oldPieces.TryGetValue(n, out var cands);
                if (cands == null && extraMats == null) { notes.Add(stowName + ": no materials (not in the merged mesh, no model materials given)"); continue; }
                Transform stowBone = BoneOf(stowPieces[0]), handBone = handPieces != null ? BoneOf(handPieces[0]) : null;
                if (stowBone == null) { notes.Add(stowName + ": its bone isn't on the avatar"); continue; }

                // the weapon's model: its rig (skinned at rest, in the rig fbx's space) or the set's stowed pieces
                // (avatar world); the root's pose for each placement
                GameObject rigFbx = rigs != null && rigs.TryGetValue(kind, out string rp) ? AssetDatabase.LoadAssetAtPath<GameObject>(rp) : null;
                List<SkinnedMeshRenderer> model; Matrix4x4 stowPose, handPose = Matrix4x4.identity; bool hasHand = handPieces != null && handBone != null;
                if (rigFbx != null)
                {
                    model = rigFbx.GetComponentsInChildren<SkinnedMeshRenderer>(true).Where(x => x.sharedMesh != null).ToList();
                    var stowPairs = RigPairs(model, stowPieces, SetWorld);
                    stowPose = Fit(stowPairs, out float e1, out bool mir);
                    if (mir) notes.Add(kind + ": the set stows it mirrored; placed unmirrored nearest to that (" + (e1 * 1000).ToString("F0") + " mm mean)");
                    if (hasHand) handPose = Fit(RigPairs(model, handPieces, SetWorld), out float e2);
                    if (hasHand) stowPose = Resize(stowPose, handPose.lossyScale.x, stowPairs.Select(q => q.Item1));
                    float e2b = 0; if (hasHand) Fit(RigPairs(model, handPieces, SetWorld), out e2b);
                    notes.Add(kind + ": its rig fitted on the set (stowed " + (e1 * 1000).ToString("F0") + " mm" + (hasHand ? ", drawn " + (e2b * 1000).ToString("F0") + " mm" : "") + ")");
                }
                else
                {
                    model = hasHand ? handPieces : stowPieces;
                    var all = model.SelectMany(SetWorld).ToList();
                    stowPose = Matrix4x4.Translate(all.Aggregate(Vector3.zero, (x, y) => x + y) / all.Count) * Matrix4x4.Rotate(av.rotation);
                    if (hasHand)
                    {
                        // the drawn placement: the stowed pieces moved rigidly onto the drawn ones (same exports, same order)
                        var pairs = new List<(Vector3, Vector3)>();
                        foreach (var sp in stowPieces)
                        {
                            Vector2[] su0 = sp.sharedMesh.uv;
                            var hp = handPieces.FirstOrDefault(h => h.sharedMesh.vertexCount == sp.sharedMesh.vertexCount && h.sharedMesh.uv.Length > 0 && su0.Length > 0 && (h.sharedMesh.uv[0] - su0[0]).sqrMagnitude < 1e-8f);
                            if (hp == null) continue;
                            var a = SetWorld(sp); var b = SetWorld(hp);
                            Vector2[] ua = sp.sharedMesh.uv, ub = hp.sharedMesh.uv;
                            for (int i = 0; i < a.Length; i++) if ((ua[i] - ub[i]).sqrMagnitude < 1e-8f) pairs.Add((a[i], b[i]));
                        }
                        Matrix4x4 move = Fit(pairs, out float e);
                        // the model is the drawn pieces, its root at their centre; stowed = the move undone, one size
                        handPose = stowPose;
                        stowPose = Resize(move.inverse * handPose, 1, new[] { Vector3.zero });
                        notes.Add(kind + ": stowed placement fitted (" + (e * 1000).ToString("F0") + " mm" + (Mathf.Abs(move.lossyScale.x - 1) > 0.01f ? ", the set stows it at " + (1 / move.lossyScale.x).ToString("F2") + "x: kept at its drawn size" : "") + ")");
                    }
                }

                // the root, the anchors, the constraint
                Transform root = new GameObject(stowName).transform;
                root.SetParent(go.transform, false);
                root.SetPositionAndRotation(stowPose.GetColumn(3), stowPose.rotation);
                root.localScale = Vector3.one * stowPose.lossyScale.x;
                Transform Anchor(string label, Transform on, Matrix4x4 pose)
                {
                    var t = new GameObject(AnchorPrefix + stowName + " (" + label + ")").transform;
                    Undo.RegisterCreatedObjectUndo(t.gameObject, "Rebuild GW2 weapons");
                    t.SetParent(on, false); t.SetPositionAndRotation(pose.GetColumn(3), pose.rotation);
                    return t;
                }
                var pc = root.gameObject.AddComponent<VRC.SDK3.Dynamics.Constraint.Components.VRCParentConstraint>();
                pc.Sources.Add(new VRC.Dynamics.VRCConstraintSource { SourceTransform = Anchor("stowed", stowBone, stowPose), Weight = 1 });
                if (hasHand) pc.Sources.Add(new VRC.Dynamics.VRCConstraintSource { SourceTransform = Anchor("drawn", handBone, handPose), Weight = 0 });
                pc.IsActive = true; pc.Locked = true;

                Dictionary<string, Transform> rigBones = null;
                if (rigFbx != null)
                {
                    foreach (Transform top in rigFbx.transform)
                    {
                        if (top.GetComponent<Renderer>() != null) continue;
                        var copy = UnityEngine.Object.Instantiate(top.gameObject, root, false);
                        copy.name = "Rig " + top.name;   // not "GW2_...": the outfit tool clears its own GW2_ bones by that prefix
                        copy.transform.localPosition = top.localPosition; copy.transform.localRotation = top.localRotation; copy.transform.localScale = top.localScale;
                    }
                    rigBones = root.GetComponentsInChildren<Transform>(true).GroupBy(t => t.name).ToDictionary(g => g.Key, g => g.First());
                    Transform joint = root.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name.StartsWith("bone:"));
                    if (joint != null && joint.parent != null)
                    {
                        var pb = joint.parent.gameObject.AddComponent<VRC.SDK3.Dynamics.PhysBone.Components.VRCPhysBone>();
                        pb.rootTransform = joint.parent;
                        pb.integrationType = VRC.Dynamics.VRCPhysBoneBase.IntegrationType.Advanced;
                        pb.pull = 0.3f; pb.spring = 0.35f; pb.stiffness = 0.2f; pb.gravity = 0.5f; pb.gravityFalloff = 0.3f; pb.immobile = 0.9f;   // immobile 0.9: it sways, it does not trail behind her at riding speed (0.25 flung it, 2026-11-08)
                        pb.limitType = VRC.Dynamics.VRCPhysBoneBase.LimitType.Angle; pb.maxAngleX = 70;
                        pb.radius = 0.01f;
                        pb.allowGrabbing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.True; pb.allowPosing = VRC.Dynamics.VRCPhysBoneBase.AdvancedBool.False;
                        notes.Add(kind + ": PhysBone on its chain (" + joint.parent.name + ")");
                    }
                }

                // the geometry, once, as it stands now (stowed)
                var used = new HashSet<int>();
                foreach (var r in model)
                {
                    Mesh me = r.sharedMesh;
                    var u0 = new List<Vector2>(); me.GetUVs(0, u0);
                    Rect rb = Rect.MinMaxRect(u0.Min(q => q.x), u0.Min(q => q.y), u0.Max(q => q.x), u0.Max(q => q.y));
                    int best = -1; float bestD = float.MaxValue;
                    Material byName = null;
                    if (cands == null)
                    {
                        // a new weapon: its model's own materials, by the piece's material name (Blender's ".001" off)
                        string mn = System.Text.RegularExpressions.Regex.Replace(r.sharedMaterials.Length > 0 && r.sharedMaterials[0] ? r.sharedMaterials[0].name : "", @"\.\d+$", "");
                        if (!extraMats.TryGetValue(mn, out byName)) { notes.Add(r.name + ": no model material " + mn); continue; }
                    }
                    for (int c = 0; cands != null && c < cands.Count; c++)
                    {
                        if (used.Contains(c)) continue;
                        Rect cr = cands[c].r;
                        float dd = Mathf.Abs(cr.xMin - rb.xMin) + Mathf.Abs(cr.yMin - rb.yMin) + Mathf.Abs(cr.xMax - rb.xMax) + Mathf.Abs(cr.yMax - rb.yMax) + Mathf.Abs(cands[c].count - me.vertexCount) * 0.001f;
                        if (dd < bestD - 1e-5f) { bestD = dd; best = c; }
                    }
                    if (best < 0 && byName == null) { notes.Add(r.name + ": no material left to match"); continue; }
                    if (best >= 0) used.Add(best);
                    Material mat = byName ?? cands[best].m;
                    if (!tris.TryGetValue(mat, out var list)) { list = tris[mat] = new List<int>(); materials.Add(mat); }
                    bool poi = mat.shader.name.ToLowerInvariant().Contains("poiyomi");
                    Vector2 tile = new Vector2(n % 4 + 0.5f, n / 4 + 0.5f);
                    Vector3[] v = me.vertices, nm = me.normals; Vector4[] tg = me.tangents; BoneWeight[] w = me.boneWeights; Matrix4x4[] bp = me.bindposes;
                    var muv = Enumerable.Range(0, 5).Select(u => { var l = new List<Vector2>(); me.GetUVs(u, l); return l; }).ToArray();
                    var skin = new Matrix4x4[r.bones.Length]; var map = new int[r.bones.Length];
                    Matrix4x4 pre;
                    if (rigBones != null)
                    {
                        // the rig copy under the root stands at the stowed pose: its bones are the skinning
                        for (int b = 0; b < r.bones.Length; b++)
                        {
                            Transform cb = r.bones[b] != null && rigBones.TryGetValue(r.bones[b].name, out Transform x2) ? x2 : root;
                            skin[b] = cb != root ? cb.localToWorldMatrix * bp[b] : root.localToWorldMatrix;
                            map[b] = Bone(cb);
                        }
                        pre = Matrix4x4.identity;
                    }
                    else
                    {
                        // the set piece, all on the weapon's root: where it lies relative to the root's pose for it
                        // (drawn pieces: the drawn pose), carried to where the root stands now
                        Matrix4x4 rel = root.localToWorldMatrix * (hasHand ? handPose : stowPose).inverse;
                        for (int b = 0; b < r.bones.Length; b++) { skin[b] = r.bones[b] != null ? r.bones[b].localToWorldMatrix * bp[b] : r.transform.localToWorldMatrix; map[b] = Bone(root); }
                        pre = rel * setToAvatar;
                    }
                    var local = new Dictionary<int, int>();
                    foreach (int i in me.triangles)
                    {
                        if (!local.TryGetValue(i, out int ni))
                        {
                            ni = pos.Count; local[i] = ni;
                            BoneWeight sw = w.Length > 0 ? w[i] : new BoneWeight { weight0 = 1 };
                            Matrix4x4 full = toMerged * pre * Blend(skin, sw);
                            pos.Add(full.MultiplyPoint3x4(v[i]));
                            nrm.Add(nm.Length > 0 ? full.MultiplyVector(nm[i]).normalized : Vector3.up);
                            Vector4 t4 = tg.Length > 0 ? tg[i] : new Vector4(1, 0, 0, 1); Vector3 t3 = full.MultiplyVector(t4).normalized;
                            tan.Add(new Vector4(t3.x, t3.y, t3.z, t4.w));
                            for (int u = 0; u < 5; u++) uvs[u].Add(muv[u].Count > 0 ? muv[u][i] : Vector2.zero);
                            if (poi) uvs[DiscardUv][ni] = tile;
                            num.Add(new Vector2(n, 0));
                            var x = sw; x.boneIndex0 = map[sw.boneIndex0]; x.boneIndex1 = map[sw.boneIndex1]; x.boneIndex2 = map[sw.boneIndex2]; x.boneIndex3 = map[sw.boneIndex3];
                            bw.Add(x);
                        }
                        list.Add(ni);
                    }
                }
            }
            if (pos.Count == 0) { Undo.DestroyObjectImmediate(go); return "gw2 weapons: nothing built" + (notes.Count > 0 ? " -- " + string.Join("; ", notes) : ""); }

            var bind = bones.Select(b => b.worldToLocalMatrix * go.transform.localToWorldMatrix).ToArray();
            var mesh = new Mesh { name = MergedName, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            mesh.SetVertices(pos); mesh.SetNormals(nrm); mesh.SetTangents(tan);
            for (int u = 0; u < 5; u++) mesh.SetUVs(u, uvs[u]);
            mesh.SetUVs(6, num);
            mesh.boneWeights = bw.ToArray(); mesh.bindposes = bind;
            mesh.subMeshCount = materials.Count;
            for (int sIdx = 0; sIdx < materials.Count; sIdx++) mesh.SetTriangles(tris[materials[sIdx]], sIdx, false);
            mesh.RecalculateBounds();
            string meshPath = OutDir + "/" + avatar.name + " " + MergedName + ".asset";
            AssetDatabase.DeleteAsset(meshPath);
            AssetDatabase.CreateAsset(mesh, meshPath);

            Transform hips = old.rootBone;
            Undo.DestroyObjectImmediate(old.gameObject);
            go.name = MergedName;
            var smr = go.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = mesh; smr.bones = bones.ToArray(); smr.sharedMaterials = materials.ToArray();
            smr.rootBone = hips; smr.localBounds = new Bounds(Vector3.zero, Vector3.one * 3f);
            Toggles(avatar, go, weapons, materials.Any(m => m.shader.name.ToLowerInvariant().Contains("poiyomi")), notes);
            EditorUtility.SetDirty(av.gameObject);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(av.gameObject.scene);
            AssetDatabase.SaveAssets();
            return "gw2 weapons on " + avatar.name + " from " + System.IO.Path.GetFileName(setFbx) + ": " + string.Join(", ", weapons.Select((w, i) => (i + 1) + " " + w.tag + (w.stance >= 0 ? " (drawn in stance " + w.stance + ")" : ""))) +
                   "; " + pos.Count + " vertices, " + materials.Count + " materials" + (notes.Count > 0 ? " -- " + string.Join("; ", notes) : "");
        }

        const string AnchorPrefix = "GW2 Weapon Anchor ";
        const int AnyStance = 1000;   // a draw stance meaning "any weapon stance" (GW2Stance != 0)
        static bool IsWater(string group) => group.StartsWith("Aquatic");

        /// Castlemist/GW2 materials for a `gw2dat_cli model-export` folder under Assets (materials.json, Textures/),
        /// as the skill-effect and weapon imports build them, keyed by the materials' names.
        public static Dictionary<string, Material> ModelMaterials(string folder, List<string> notes)
        {
            var result = new Dictionary<string, Material>(StringComparer.Ordinal);
            string mp = folder + "/materials.json";
            if (!System.IO.File.Exists(mp)) { notes.Add("no " + mp); return result; }
            var warnings = new List<string>();
            var ctx = Castlemist.MaterialContext.Create(warnings, Castlemist.ShaderMode.Castlemist);
            var mf = Castlemist.MaterialsFile.Parse(System.IO.File.ReadAllText(mp), mp);
            string matFolder = folder + "/materials";
            if (!AssetDatabase.IsValidFolder(matFolder)) AssetDatabase.CreateFolder(folder, "materials");
            foreach (var me in mf.Materials)
            {
                if (!me.UsedByMeshes) continue;
                string safe = string.Concat(me.FileName.Select(ch => System.IO.Path.GetInvalidFileNameChars().Contains(ch) ? '_' : ch));
                Material m = Castlemist.CastlemistMaterials.BuildModelMaterial(ctx, me, folder, false, null, matFolder + "/" + safe + ".mat");
                if (m == null) continue;
                result[me.Name] = m; result[me.FileName] = m;
            }
            notes.AddRange(warnings.Take(5));
            return result;
        }

        /// A rig model's vertices (skinned at rest, in its fbx's space) paired with a set placement's (avatar world):
        /// pieces with the same vertex count and first UV; vertex pairs whose UVs agree and that the rig holds wholly
        /// on its root-most weighted bone (the set may pose a chain differently).
        static List<(Vector3, Vector3)> RigPairs(List<SkinnedMeshRenderer> model, List<SkinnedMeshRenderer> placed, Func<SkinnedMeshRenderer, Vector3[]> world)
        {
            var pairs = new List<(Vector3, Vector3)>();
            // the rig's root-most weighted bone (the set may pose the chain below it differently)
            int Depth(Transform t) { int d = 0; while (t != null) { d++; t = t.parent; } return d; }
            string rootBone = model.SelectMany(r => r.sharedMesh.boneWeights.Where(x => x.weight0 > 0.999f).Select(x => r.bones[x.boneIndex0]))
                .Where(t => t != null).Distinct().OrderBy(Depth).Select(t => t.name).FirstOrDefault();
            foreach (var sp in placed)
            {
                Vector2[] su = sp.sharedMesh.uv;
                var rr = model.FirstOrDefault(r => r.sharedMesh.vertexCount == sp.sharedMesh.vertexCount && r.sharedMesh.uv.Length > 0 && su.Length > 0 && (r.sharedMesh.uv[0] - su[0]).sqrMagnitude < 1e-8f);
                if (rr == null) continue;
                Mesh rm = rr.sharedMesh; Vector3[] rv = rm.vertices; BoneWeight[] rw = rm.boneWeights; Matrix4x4[] rbp = rm.bindposes; Vector2[] ru = rm.uv;
                var rskin = rr.bones.Select((bt, i) => bt != null ? bt.localToWorldMatrix * rbp[i] : rr.transform.localToWorldMatrix).ToArray();
                int main = Array.FindIndex(rr.bones, t => t != null && t.name == rootBone);
                var b = world(sp);
                for (int i = 0; i < rv.Length; i++)
                    if ((ru[i] - su[i]).sqrMagnitude < 1e-8f && rw[i].boneIndex0 == main && rw[i].weight0 > 0.999f)
                        pairs.Add((Blend(rskin, rw[i]).MultiplyPoint3x4(rv[i]), b[i]));
            }
            return pairs;
        }

        /// The similarity (rotation, uniform scale, offset) taking the pairs' first points onto their second, from three
        /// far-apart pairs; `err` the worst miss over all pairs.
        static Matrix4x4 Fit(List<(Vector3 a, Vector3 b)> p, out float err) => Fit(p, out err, out _);

        /// `pose` at uniform scale `scale`, the model points `about` (their centre) staying where `pose` puts them.
        static Matrix4x4 Resize(Matrix4x4 pose, float scale, IEnumerable<Vector3> about)
        {
            var pts = about.ToList();
            Vector3 c = pts.Count > 0 ? pts.Aggregate(Vector3.zero, (x, y) => x + y) / pts.Count : Vector3.zero;
            Quaternion r = pose.rotation;
            Vector3 t = pose.MultiplyPoint3x4(c) - r * (c * scale);
            return Matrix4x4.TRS(t, r, Vector3.one * scale);
        }

        /// As Fit, but when the placement is a mirror image of the model (a reflection fits, a rotation doesn't --
        /// the set stows an off-hand weapon mirrored), the unmirrored placement closest to it on average: a mirrored
        /// skinned mesh would show its back-culled faces inside out. `mirrored` says so; `err` is then the mean miss.
        static Matrix4x4 Fit(List<(Vector3 a, Vector3 b)> p, out float err, out bool mirrored)
        {
            mirrored = false;
            Matrix4x4 m = Fit3(p, out err);
            if (err < 0.005f || p.Count < 3) return m;
            float Mean(Matrix4x4 x) => p.Average(q => (x.MultiplyPoint3x4(q.a) - q.b).magnitude);
            Matrix4x4 bestM = m; float bestE = Mean(m);
            foreach (var refl in new[] { new Vector3(-1, 1, 1), new Vector3(1, -1, 1), new Vector3(1, 1, -1) })
            {
                var rp = p.Select(q => (Vector3.Scale(q.a, refl), q.b)).ToList();
                Matrix4x4 mr = Fit3(rp, out float er);
                if (er > 0.005f) continue;
                mirrored = true;
                float e = Mean(mr);   // the reflection's rotation, scale and offset, without the reflection
                if (e < bestE) { bestE = e; bestM = mr; }
            }
            if (mirrored) err = bestE;
            return bestM;
        }

        static Matrix4x4 Fit3(List<(Vector3 a, Vector3 b)> p, out float err)
        {
            err = float.MaxValue;
            if (p.Count < 3) return Matrix4x4.identity;
            int i0 = 0, i1 = 0, i2 = 0; float best = -1;
            for (int i = 0; i < p.Count; i++) { float d = (p[i].a - p[i0].a).sqrMagnitude; if (d > best) { best = d; i1 = i; } }
            best = -1; Vector3 ax = (p[i1].a - p[i0].a).normalized;
            for (int i = 0; i < p.Count; i++) { Vector3 o = p[i].a - p[i0].a; float d = (o - Vector3.Dot(o, ax) * ax).sqrMagnitude; if (d > best) { best = d; i2 = i; } }
            Quaternion Frame(Vector3 q0, Vector3 q1, Vector3 q2) { Vector3 f = q1 - q0; Vector3 u = q2 - q0; return Quaternion.LookRotation(f, u - Vector3.Dot(u, f.normalized) * f.normalized); }
            Quaternion rot = Frame(p[i0].b, p[i1].b, p[i2].b) * Quaternion.Inverse(Frame(p[i0].a, p[i1].a, p[i2].a));
            float scale = (p[i1].b - p[i0].b).magnitude / Mathf.Max((p[i1].a - p[i0].a).magnitude, 1e-9f);
            Vector3 off = p[i0].b - rot * (p[i0].a * scale);
            var m = Matrix4x4.TRS(off, rot, Vector3.one * scale);
            err = 0; foreach (var (a, b) in p) err = Mathf.Max(err, (m.MultiplyPoint3x4(a) - b).magnitude);
            return m;
        }

        static string Tile(int row, int col) => "_UDIMDiscardRow" + row + "_" + col;

        static Matrix4x4 Blend(Matrix4x4[] skin, BoneWeight s)
        {
            var m = new Matrix4x4();
            void Add(int b, float w) { if (w <= 0) return; Matrix4x4 x = skin[b]; for (int k = 0; k < 16; k++) m[k] += x[k] * w; }
            Add(s.boneIndex0, s.weight0); Add(s.boneIndex1, s.weight1); Add(s.boneIndex2, s.weight2); Add(s.boneIndex3, s.weight3);
            return m;
        }

        // a VRCFury Full Controller: per weapon a layer, a saved synced Bool "GW2Weapon/<tag>" (on) and a menu toggle.
        // A weapon with a draw stance (>= 0) is moved to the hand by its root's parent constraint: drawn DrawDelay s into that
        // GW2Stance (its draw clip reaching for it), stowed StowDelay s after leaving it. Clip paths are relative to
        // the object the Full Controller is on (the merged renderer itself: "").
        const float DrawDelay = 0.4f, StowDelay = 0.25f;
        static void Toggles(VRCAvatarDescriptor avatar, GameObject merged, List<(string tag, int stance)> weapons, bool anyPoi, List<string> notes) =>
            Toggles(avatar, merged, weapons.Select(w => (w.tag, w.stance, false)).ToList(), anyPoi, notes);

        // Underwater (the GW2 locomotion's GW2Swim / GW2Dive bools, when the avatar has them) the land weapons hide and
        // the water weapons show; without them a water weapon never shows.
        static void Toggles(VRCAvatarDescriptor avatar, GameObject merged, List<(string tag, int stance, bool water)> weapons, bool anyPoi, List<string> notes)
        {
            string path = OutDir + "/" + avatar.name + " GW2 Weapons FX.controller";
            AssetDatabase.DeleteAsset(path);
            var ac = AnimatorController.CreateAnimatorControllerAtPath(path);
            bool drawn = weapons.Any(w => w.stance >= 0);
            if (drawn) ac.AddParameter(GW2Animator.StanceParam, AnimatorControllerParameterType.Int);
            var baseAc = avatar.baseAnimationLayers.FirstOrDefault(l => l.type == VRCAvatarDescriptor.AnimLayerType.Base).animatorController as AnimatorController;
            string[] wet = baseAc == null ? new string[0] : new[] { "GW2Swim", "GW2Dive" }.Where(x => baseAc.parameters.Any(q => q.name == x && q.type == AnimatorControllerParameterType.Bool)).ToArray();
            foreach (string x in wet) ac.AddParameter(x, AnimatorControllerParameterType.Bool);
            var C = AnimatorConditionMode.If; var NC = AnimatorConditionMode.IfNot;
            // OR-of-ANDs condition sets: underwater = any wet bool; dry = none
            var wetSets = wet.Select(x => new List<(AnimatorConditionMode, float, string)> { (C, 0, x) }).ToList();
            var drySets = new List<List<(AnimatorConditionMode, float, string)>> { wet.Select(x => (NC, 0f, x)).ToList() };
            var prms = ScriptableObject.CreateInstance<VRCExpressionParameters>();
            var menu = ScriptableObject.CreateInstance<VRCExpressionsMenu>();
            var plist = new List<VRCExpressionParameters.Parameter>();
            for (int wi = 0; wi < weapons.Count; wi++)
            {
                int n = wi + 1; string tag = weapons[wi].tag; int stance = weapons[wi].stance; bool water = weapons[wi].water; string param = ParamPrefix + tag;
                ac.AddParameter(new AnimatorControllerParameter { name = param, type = AnimatorControllerParameterType.Bool, defaultBool = true });
                AnimationClip Clip(string name, float hide, float drawn, float len = 1f / 60)
                {
                    var c = new AnimationClip { name = name };
                    void Hide(int k, float v)
                    {
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve("", typeof(SkinnedMeshRenderer), "material._OutfitHide" + k), AnimationCurve.Constant(0, len, v));
                        if (anyPoi) AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve("", typeof(SkinnedMeshRenderer), "material." + Tile(k / 4, k % 4)), AnimationCurve.Constant(0, len, v));
                    }
                    Hide(n, hide);
                    if (stance >= 0)
                    {
                        // the weapon's root moves between its anchors (VRC Parent Constraint sources: stowed, drawn)
                        var ct = typeof(VRC.SDK3.Dynamics.Constraint.Components.VRCParentConstraint);
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(tag, ct, "Sources.source0.Weight"), AnimationCurve.Constant(0, len, 1 - drawn));
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(tag, ct, "Sources.source1.Weight"), AnimationCurve.Constant(0, len, drawn));
                    }
                    AssetDatabase.AddObjectToAsset(c, path);
                    return c;
                }
                AnimatorStateMachine sm;
                if (wi == 0) { sm = ac.layers[0].stateMachine; var ls = ac.layers; ls[0].name = "GW2 Weapon " + tag; ac.layers = ls; }
                else { sm = new AnimatorStateMachine { name = "GW2 Weapon " + tag, hideFlags = HideFlags.HideInHierarchy }; AssetDatabase.AddObjectToAsset(sm, path); ac.AddLayer(new AnimatorControllerLayer { name = sm.name, stateMachine = sm, defaultWeight = 1 }); }
                AnimatorState St(string name, Motion m, float y) { var x = sm.AddState(name, new Vector3(300, y)); x.motion = m; x.writeDefaultValues = false; return x; }
                AnimatorStateTransition T(AnimatorState a, AnimatorState b) { var t = a.AddTransition(b); t.hasExitTime = false; t.duration = 0; return t; }
                var stowed = St("Stowed", Clip(tag + " Stowed", 0, 0), 0);
                var hidden = St("Hidden", Clip(tag + " Hidden", 1, 0), 240);
                // shown: its toggle on, and dry (land) or underwater (water); hidden otherwise
                var param1 = (C, 0f, param);
                var shownSets = (water ? wetSets : wet.Length > 0 ? drySets : new List<List<(AnimatorConditionMode, float, string)>> { new List<(AnimatorConditionMode, float, string)>() })
                    .Select(l => l.Prepend(param1).ToList()).ToList();
                var hiddenSets = new List<List<(AnimatorConditionMode, float, string)>> { new List<(AnimatorConditionMode, float, string)> { (NC, 0, param) } };
                hiddenSets.AddRange(water ? drySets : wetSets);
                if (water && wet.Length == 0) hiddenSets = new List<List<(AnimatorConditionMode, float, string)>>();
                var drawSet = new List<(AnimatorConditionMode, float, string)> { stance == AnyStance ? (AnimatorConditionMode.NotEqual, 0f, GW2Animator.StanceParam) : (AnimatorConditionMode.Equals, (float)stance, GW2Animator.StanceParam) };
                var stowSet = new List<(AnimatorConditionMode, float, string)> { stance == AnyStance ? (AnimatorConditionMode.Equals, 0f, GW2Animator.StanceParam) : (AnimatorConditionMode.NotEqual, (float)stance, GW2Animator.StanceParam) };
                void Go(AnimatorState a, AnimatorState b, IEnumerable<(AnimatorConditionMode m, float t, string p)> conds)
                {
                    var t = T(a, b);
                    foreach (var c in conds) t.AddCondition(c.m, c.t, c.p);
                }
                sm.defaultState = water ? hidden : stowed;
                var all = new List<AnimatorState> { stowed };
                if (stance >= 0)
                {
                    var drawing = St("Drawing", Clip(tag + " Drawing", 0, 0, DrawDelay), 60);
                    var draw = St("Drawn", Clip(tag + " Drawn", 0, 1), 120);
                    var stowing = St("Stowing", Clip(tag + " Stowing", 0, 1, StowDelay), 180);
                    Go(stowed, drawing, drawSet);
                    { var t = drawing.AddTransition(draw); t.hasExitTime = true; t.exitTime = 1; t.duration = 0; }
                    Go(drawing, stowed, stowSet);
                    Go(draw, stowing, stowSet);
                    { var t = stowing.AddTransition(stowed); t.hasExitTime = true; t.exitTime = 1; t.duration = 0; }
                    Go(stowing, draw, drawSet);
                    foreach (var ss in shownSets) Go(hidden, draw, ss.Concat(drawSet));   // first: straight into the hand
                    all.AddRange(new[] { drawing, draw, stowing });
                }
                foreach (var ss in shownSets) Go(hidden, stowed, ss);
                foreach (var st in all) foreach (var hs in hiddenSets) Go(st, hidden, hs);
                plist.Add(new VRCExpressionParameters.Parameter { name = param, valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true, defaultValue = 1 });
                menu.controls.Add(new VRCExpressionsMenu.Control { name = tag, type = VRCExpressionsMenu.Control.ControlType.Toggle, value = 1, parameter = new VRCExpressionsMenu.Control.Parameter { name = param } });
            }
            prms.parameters = plist.ToArray();
            string pp = OutDir + "/" + avatar.name + " GW2 Weapons Params.asset", mp = OutDir + "/" + avatar.name + " GW2 Weapons Menu.asset";
            AssetDatabase.DeleteAsset(pp); AssetDatabase.DeleteAsset(mp);
            AssetDatabase.CreateAsset(prms, pp); AssetDatabase.CreateAsset(menu, mp);
            var fury = FuryComponents.CreateFullController(merged);
            fury.AddController(ac);
            fury.AddParams(prms);
            fury.AddMenu(menu, "GW2 Weapons");
            fury.AddGlobalParam(ParamPrefix + "*");
            if (drawn) fury.AddGlobalParam(GW2Animator.StanceParam);   // the locomotion's own (Base), not a copy
            foreach (string x in wet) fury.AddGlobalParam(x);
            notes.Add(weapons.Count + " toggles (" + weapons.Count + " synced bits), menu \"GW2 Weapons\"" + (drawn ? ", drawn by " + GW2Animator.StanceParam + " (" + string.Join(", ", weapons.Where(w => w.stance >= 0).Select(w => w.tag + " " + (w.stance == AnyStance ? "any" : w.stance.ToString()))) + ")" : "") +
                      (weapons.Any(w => w.water) ? (wet.Length > 0 ? "; underwater (" + string.Join("/", wet) + "): " + string.Join(", ", weapons.Where(w => w.water).Select(w => w.tag)) : "; no GW2Swim/GW2Dive on the avatar: the water weapons stay hidden") : ""));
        }
    }
}
#endif
