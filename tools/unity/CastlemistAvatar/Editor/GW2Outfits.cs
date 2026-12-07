// castlemist bodyfit: a modular GW2 outfit on your own avatar (2026-11-03). The folder
// tools/blender/castlemist_bodyfit.py writes (outfit.json, <avatar>_body.fbx, pieces/*.fbx,
// Textures/, materials.json), copied anywhere under Assets.
//
// Castlemist > Avatar > Wear GW2 Outfit (selected avatar + outfit.json)
//   with the avatar (VRCAvatarDescriptor) selected in the scene and the outfit.json in the Project
//   window (ctrl-click): asks first, then
//   body     the avatar's body renderer (outfit.json bodyObject) takes the exported body mesh: the
//            same mesh with one more UV map, GW2Discard (UV index discardUvIndex), every vertex in a
//            region's Poiyomi UV Tile Discard tile; its shape-key weights are kept by name
//   material UV Tile Discard on the body's Poiyomi materials (POI_UDIMDISCARD, _UDIMDiscardUV), the
//            sixteen _UDIMDiscardRow<row>_<column> tiles marked animated (ThryEditor's "<prop>Animated"
//            tag) so the toggles can drive them once locked. A material already locked cannot take a
//            new feature: unlock it, run this again, lock it (the report says which)
//   pieces   each piece under "GW2 Outfit" on the avatar, its skinned meshes on the avatar's own
//            bones (by name); materials built from materials.json on Castlemist/GW2 (lit; dissolve on,
//            _DissolveAmount 0, CastlemistDissolveNoise): cut-out at 0.5 where
//            the base colour's alpha is linked (castlemist's assembler leaves the atlas alpha 0 for
//            GW2's holes and 255 elsewhere, the shine moved to the metal/roughness map), transparent
//            and unlit for GW2's blended glows; GW2's holographic material (an entry with "holo") on
//            Castlemist/GW2's holograph block; GW2's shader dyes (a cape: "dye", its dyemask and rows) on
//            its dye block. A piece switched off by hand stays off when rebuilt
//   bones    GW2's own bones the pieces carry (GW2_<name>: cloth flaps, cape chains) made on the
//            avatar's armature, a PhysBone on each chain (colliders: her skirt PhysBones' own)
//   toggles  an FX layer per piece ("GW2 Outfit <slot>": Bool GW2Outfit/<slot>, saved, synced, on by
//            default) and one per discard tile ("GW2 Discard <tile>"): its tile turns on while ANY piece
//            of its set is worn and off again once none is (an Eval state re-checks each frame); a
//            "GW2 Outfit" submenu with the toggles
//   tiles    (2026-11-10) the body's discard tiles are made HERE, per vertex, from what covers it: a ray
//            from just under the skin out along its normal into each piece (outfit.json's regions / rules
//            are not used). A tile per (kind, set of covering pieces); a strip no piece covers (the wrist
//            between a cuff and a gauntlet) stays, and a tile comes back the moment its last cover is off.
//            A region's skin (the Blender tiles, outfit.json regions) is only ever hidden by the pieces
//            "regionPieces" allows for it (and only where they actually cover it). Kinds: skin; the undergarment (the vertices outfit.json "underwearShape" moves -- that shape
//            is dropped, the garment stays as geometry under its own two tiles: the top, weighted to the
//            spine side, hidden by the "underwearTopSlots" pieces (Coat), the bottom by the
//            "underwearBottomSlots" ones (Leggings) -- by slot, not by ray: a loose vest sits 5-20 cm off
//            the bra); hair (bones under "hairRoots", hidden by pieces with "hidesHair": a helm). The body takes a copy of its mesh with the new
//            UV map (Merged/GW2 Body Tiled.asset); the tiles are listed in Merged/GW2 Body Tiles.json
//   stow     a piece in StowSlots (the helm) can hang from the hip instead: a baked copy of it on a
//            PhysBone chain off the hips ("GW2 Stow Helm"), Bool GW2Outfit/HelmStow, menu "Helm on hip"
//   view     pieces in FpvHideSlots (the scarf) are skinned to proxy bones (children of the real ones)
//            that a head chop scales to 0: out of the wearer's own first-person view, seen by everyone
//            else; the back item's own chains the same
//   Rebuilt in place: running it again replaces its own objects, layers and parameters. Undo
//   reverts the scene objects and the body; the controller and menu assets keep their changes.
#if CASTLEMIST_VRC_AVATARS
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using VRC.SDK3.Avatars.Components;
using VRC.SDK3.Avatars.ScriptableObjects;
using VRC.SDK3.Dynamics.PhysBone.Components;
using VRC.Dynamics;

namespace Castlemist.Avatar
{
    public static class GW2Outfits
    {
        const string Root = "GW2 Outfit", PortPrefix = "GW2_", ParamPrefix = "GW2Outfit/", PieceLayer = "GW2 Outfit ", DiscardLayer = "GW2 Discard ";
        const string BackSlot = "Backpack";   // outfit.json's slot for the back item
        // the aquatic helm (character-assemble --aquatic): shown underwater, in the helm's place
        const string AquaSlot = "HelmAquatic";

        [Serializable] class Region { public string name; public int[] tile; public int verts; }
        [Serializable] class Rule { public string region; public string[] when; public float coverage; }
        [Serializable] class Piece { public string file; public string @object; public string slot; public string item; public string[] materials; public string[] hides; public bool hidesHair; }
        [Serializable] class Outfit { public string avatar; public string body; public string bodyObject; public string discardUv; public int discardUvIndex; public Region[] regions; public Rule[] rules; public Piece[] pieces; public string underwearShape; public string[] underwearTopSlots; public string[] underwearBottomSlots; public string[] hairRoots; public RegionPieces[] regionPieces; }
        // which pieces MAY hide a Blender region's skin (outfit.json "regionPieces", by slot; a region not listed: any piece
        // that covers it; an empty list: never). The user's rules, 2026-11-10: the head never, hands and forearms only the
        // gauntlets, hips and thighs only the leggings, upper arms only the coat, the neck only the scarf.
        [Serializable] class RegionPieces { public string region; public string[] slots; }
        // the discard tiles (see the header): a tile per kind + set of covering pieces, hidden while any is worn
        [Serializable] class TileDef { public string name; public int row, col, verts; public string cls; public string[] pieces; }
        [Serializable] class TileSet { public TileDef[] tiles; }
        const string TiledMesh = "GW2 Body Tiled", TilesJson = "GW2 Body Tiles.json";
        const float CoverIn = 0.005f, CoverOut = 0.08f, CoverCell = 0.04f;   // m: the coverage ray, from under the skin out; the triangle grid's cell
        const int MaxTiles = 16;                                              // Poiyomi's 4 x 4
        static readonly string[] NoDiscardSlots = { BackSlot, AquaSlot };    // never hide skin: a chain cape has gaps, the breather is only underwater
        static readonly string[] StowSlots = { "Helm" };                      // can hang from the hip (a baked copy on a PhysBone) instead of being worn
        const string StowPrefix = "GW2 Stow ";
        static readonly string[] FpvHideSlots = { "Shoulders" };              // out of the wearer's own view: proxy bones, head-chopped
        const string FpvSuffix = " FPV)";                                     // the proxies: "<bone> (<slot> FPV)"
        [Serializable] class Holo { public string cloud, scan, detail, hex, ramp, flow; public float[] a, b, c, d, color; }
        [Serializable] class MatEntry { public string name; public string blend; public string @base; public string normal; public bool alpha_linked; public string emission; public string metal; public bool double_sided = true; public float tint = 1; public Holo holo; public Dye dye; public Fade fade; }
        [Serializable] class Fade { public string ramp, mask; public int mask_uv; public float scale = 1; public bool additive; public float depth; }
        [Serializable] class Dye { public string mask; public int uv; public float[] rows; }

        [MenuItem("Castlemist/Avatar/Wear GW2 Outfit (selected avatar + outfit.json)")]
        public static void Menu()
        {
            VRCAvatarDescriptor avatar = Selection.gameObjects.Select(g => g.GetComponent<VRCAvatarDescriptor>()).FirstOrDefault(d => d != null);
            string json = Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).FirstOrDefault(p => Path.GetFileName(p) == "outfit.json");
            if (avatar == null || json == null)
            {
                EditorUtility.DisplayDialog("GW2 outfit", "Select the avatar in the scene AND the outfit.json in the Project window (ctrl-click), then run this again.", "OK");
                return;
            }
            if (!EditorUtility.DisplayDialog("GW2 outfit", "On " + avatar.name + ":\n- its body takes the exported body mesh (with the GW2Discard UV map)\n- UV Tile Discard on its body material\n- the outfit's pieces as toggles (FX layers, parameters, a GW2 Outfit submenu)\n\nUndo reverts the scene objects and the body.", "Wear", "Cancel"))
                return;
            Debug.Log("CASTLEMIST " + Wear(avatar, json));
        }

        /// Puts the outfit `json` (an outfit.json under Assets) on `avatar`; a one-line report.
        public static string Wear(VRCAvatarDescriptor avatar, string json)
        {
            string dir = Path.GetDirectoryName(json).Replace('\\', '/');
            Outfit o = JsonUtility.FromJson<Outfit>(File.ReadAllText(json));
            var notes = new List<string>();
            GameObject av = avatar.gameObject;
            Dictionary<string, Transform> bones = av.GetComponentsInChildren<Transform>(true)
                .Where(t => !t.GetComponent<Renderer>()).GroupBy(t => t.name).ToDictionary(g => g.Key, g => g.First());
            SkinnedMeshRenderer body = av.GetComponentsInChildren<SkinnedMeshRenderer>(true).FirstOrDefault(r => r.name == o.bodyObject);
            if (body == null) return "gw2 outfit: no renderer named " + o.bodyObject + " on " + av.name;

            // import settings from the avatar's own model, as Generic (bone names, no avatar)
            var src = AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(body.sharedMesh)) as ModelImporter;
            // the avatar's own model (a castlemist-built avatar whose body is the outfit's body .fbx) keeps
            // its rig and scale: only the pieces and a separate body are set up here
            Animator anim = av.GetComponent<Animator>();
            string ownModel = anim != null && anim.avatar != null ? AssetDatabase.GetAssetPath(anim.avatar) : null;
            void Setup(string fbx)
            {
                var mi = AssetImporter.GetAtPath(fbx) as ModelImporter;
                if (mi == null || fbx == ownModel) return;
                if (src != null) { mi.globalScale = src.globalScale; mi.useFileScale = src.useFileScale; mi.bakeAxisConversion = src.bakeAxisConversion; }
                mi.animationType = ModelImporterAnimationType.Generic;
                mi.importAnimation = false;
                mi.importBlendShapes = true;
                mi.materialImportMode = ModelImporterMaterialImportMode.ImportStandard;
                mi.SaveAndReimport();
            }
            Transform[] Map(SkinnedMeshRenderer s, ref int missing)
            {
                int miss = 0;
                Transform[] r = s.bones.Select(b => { if (b != null && bones.TryGetValue(b.name, out Transform t)) return t; miss++; return null; }).ToArray();
                missing += miss;
                return r;
            }
            int missingBones = 0;

            // GW2's own bones (cloth flaps, cape chains: GW2_<name> in the pieces' armature) made on the
            // avatar's, each chain with a PhysBone; the last run's removed first
            // (only its own: not inside the merged weapons, whose rigs carry GW2's own "GW2_" names -- re-wearing deleted
            // the torch's rig once, leaving its mesh unskinned and 40 m wide, 2026-11-07)
            Transform weaponsMesh = av.transform.Find("GW2 Weapons Mesh");
            foreach (Transform t in av.GetComponentsInChildren<Transform>(true).Where(t => t.name.StartsWith(PortPrefix) && t.parent != null && !t.parent.name.StartsWith(PortPrefix) && (weaponsMesh == null || !t.IsChildOf(weaponsMesh))).ToList())
                Undo.DestroyObjectImmediate(t.gameObject);
            foreach (string k in bones.Keys.Where(k => k.StartsWith(PortPrefix)).ToList()) bones.Remove(k);
            // the last run's view proxies and stow chains
            foreach (Transform t in av.GetComponentsInChildren<Transform>(true).Where(t => t.name.EndsWith(FpvSuffix) || t.name.StartsWith(StowPrefix)).ToList())
                if (t != null) Undo.DestroyObjectImmediate(t.gameObject);
            foreach (string k in bones.Keys.Where(k => k.EndsWith(FpvSuffix)).ToList()) bones.Remove(k);
            var portRoots = new List<Transform>();
            Transform Port(Transform s)
            {
                if (s == null) return null;
                if (bones.TryGetValue(s.name, out Transform have)) return have;
                if (!s.name.StartsWith(PortPrefix)) return null;
                Transform parent = Port(s.parent);
                if (parent == null) return null;
                var t = new GameObject(s.name).transform;
                Undo.RegisterCreatedObjectUndo(t.gameObject, "Wear GW2 outfit");
                t.SetParent(parent, false);
                t.localPosition = s.localPosition; t.localRotation = s.localRotation; t.localScale = s.localScale;
                bones[s.name] = t;
                if (!parent.name.StartsWith(PortPrefix)) portRoots.Add(t);
                return t;
            }

            // --- the body ------------------------------------------------------------------
            string bodyFbx = dir + "/" + o.body;
            Setup(bodyFbx);
            SkinnedMeshRenderer srcBody = AssetDatabase.LoadAssetAtPath<GameObject>(bodyFbx)?.GetComponentsInChildren<SkinnedMeshRenderer>(true).FirstOrDefault(r => r.name == o.bodyObject);
            if (srcBody == null) return "gw2 outfit: " + bodyFbx + " has no " + o.bodyObject;
            Undo.RecordObject(body, "Wear GW2 outfit");
            var weights = new Dictionary<string, float>();
            for (int i = 0; i < body.sharedMesh.blendShapeCount; i++) weights[body.sharedMesh.GetBlendShapeName(i)] = body.GetBlendShapeWeight(i);
            body.sharedMesh = srcBody.sharedMesh;
            foreach (Transform b in srcBody.bones) Port(b);
            body.bones = Map(srcBody, ref missingBones);
            if (srcBody.rootBone != null && bones.TryGetValue(srcBody.rootBone.name, out Transform rb)) body.rootBone = rb;
            body.localBounds = srcBody.localBounds;
            for (int i = 0; i < body.sharedMesh.blendShapeCount; i++)
                body.SetBlendShapeWeight(i, weights.TryGetValue(body.sharedMesh.GetBlendShapeName(i), out float w) ? w : 0);

            // --- UV Tile Discard on the body's materials --------------------------------------
            foreach (Material m in body.sharedMaterials.Where(m => m != null).Distinct())
            {
                bool wasLocked = m.shader.name.Contains("Locked");
                if (wasLocked && !ThryLock(m, false))
                {
                    notes.Add(m.name + " is locked and ThryEditor could not unlock it: unlock it, run this again, lock it");
                    continue;
                }
                if (!m.HasProperty("_EnableUDIMDiscardOptions")) { notes.Add(m.name + " is not Poiyomi: no UV Tile Discard"); continue; }
                Undo.RecordObject(m, "Wear GW2 outfit");
                m.SetFloat("_EnableUDIMDiscardOptions", 1); m.EnableKeyword("POI_UDIMDISCARD");
                m.SetFloat("_UDIMDiscardUV", o.discardUvIndex);
                m.SetFloat("_UDIMDiscardMode", 0);
                for (int r = 0; r < 4; r++)
                    for (int c = 0; c < 4; c++)
                    {
                        m.SetFloat(Tile(r, c), 0);
                        m.SetOverrideTag(Tile(r, c) + "Animated", "1");
                    }
                EditorUtility.SetDirty(m);
                if (wasLocked && !ThryLock(m, true)) notes.Add(m.name + " unlocked for UV Tile Discard but not locked again: lock it in its inspector");
            }

            // --- the pieces --------------------------------------------------------------------
            var mats = BuildMaterials(dir, notes);
            Transform old = av.transform.Find(Root);
            var wasOff = new HashSet<string>();
            if (old != null)
            {
                foreach (Transform t in old) if (!t.gameObject.activeSelf) wasOff.Add(t.name);
                Undo.DestroyObjectImmediate(old.gameObject);
            }
            var root = new GameObject(Root);
            Undo.RegisterCreatedObjectUndo(root, "Wear GW2 outfit");
            root.transform.SetParent(av.transform, false);
            var pieceObjects = new Dictionary<string, GameObject>();
            var pieceMeshes = new Dictionary<string, List<Mesh>>();   // the pieces' meshes (the body's rest-pose space): the tiles' coverage
            var backRoots = new List<Transform>();   // the back item's own bone chains (its chop, below)
            var fpvProxies = new List<Transform>();  // the view-hidden pieces' proxy bones (chopped with them)
            var stowed = new Dictionary<string, GameObject>();   // piece object -> its baked copy on the hip
            foreach (Piece p in o.pieces)
            {
                string fbx = dir + "/" + p.file;
                Setup(fbx);
                var asset = AssetDatabase.LoadAssetAtPath<GameObject>(fbx);
                if (asset == null) { notes.Add("missing " + p.file); continue; }
                var go = new GameObject(p.slot + " - " + p.item);
                go.transform.SetParent(root.transform, false);
                pieceMeshes[p.@object] = new List<Mesh>();
                foreach (SkinnedMeshRenderer s in asset.GetComponentsInChildren<SkinnedMeshRenderer>(true))
                {
                    foreach (Transform b in s.bones) Port(b);
                    var child = new GameObject(s.name);
                    child.transform.SetParent(go.transform, false);
                    var r = child.AddComponent<SkinnedMeshRenderer>();
                    r.sharedMesh = s.sharedMesh;
                    r.bones = Map(s, ref missingBones);
                    // out of the wearer's own view (2026-11-10, user: the scarf made it "impossible to see"): skinned to
                    // proxies of its bones, children of them, that the head chop below scales to 0
                    if (FpvHideSlots.Contains(p.slot)) r.bones = Proxies(r.bones, s.sharedMesh, p.slot, fpvProxies);
                    r.rootBone = s.rootBone != null && bones.TryGetValue(s.rootBone.name, out Transform pr) ? pr : body.rootBone;
                    r.sharedMaterials = s.sharedMaterials.Select(m => m != null && mats.TryGetValue(m.name, out Material mm) ? mm : m).ToArray();
                    r.localBounds = s.localBounds;
                    pieceMeshes[p.@object].Add(s.sharedMesh);
                }
                if (StowSlots.Contains(p.slot) && anim != null && anim.isHuman)
                {
                    GameObject st = MakeStowed(av, anim, go, p, dir, notes);
                    if (st != null) stowed[p.@object] = st;
                }
                // the back item's chains: the GW2_ bone roots its meshes are actually weighted to (every piece's FBX
                // lists the whole armature in its bones, so the coat ported the cape's chain first and "whatever this
                // piece ported" found nothing, 2026-11-09)
                if (p.slot == BackSlot)
                    foreach (SkinnedMeshRenderer s in asset.GetComponentsInChildren<SkinnedMeshRenderer>(true))
                    {
                        var used = new HashSet<int>();
                        foreach (BoneWeight w in s.sharedMesh.boneWeights)
                        {
                            if (w.weight0 > 0) used.Add(w.boneIndex0); if (w.weight1 > 0) used.Add(w.boneIndex1);
                            if (w.weight2 > 0) used.Add(w.boneIndex2); if (w.weight3 > 0) used.Add(w.boneIndex3);
                        }
                        foreach (int i in used)
                        {
                            Transform b = i < s.bones.Length ? s.bones[i] : null;
                            if (b == null || !b.name.StartsWith(PortPrefix)) continue;
                            while (b.parent != null && b.parent.name.StartsWith(PortPrefix)) b = b.parent;   // its chain's root
                            if (bones.TryGetValue(b.name, out Transform ported) && !backRoots.Contains(ported)) backRoots.Add(ported);
                        }
                    }
                if (wasOff.Contains(go.name)) go.SetActive(false);
                pieceObjects[p.@object] = go;
            }

            AddPhysBones(av, portRoots);
            if (portRoots.Count > 0) notes.Add(portRoots.Count + " GW2 bone chains with PhysBones (" + string.Join(", ", portRoots.Select(t => t.name)) + ")");
            // the back item out of the wearer's own first-person view (user, 2026-11-09: the Undying Shackles' chains
            // hung in front of her eyes in VR): a head chop scaling its bone roots to 0 for the local view only --
            // everyone else sees it, and its PhysBones keep swinging for them. Its chains are the back item's own
            // bones (GW2_<name> under the chest), never the body's, so nothing else is touched.
            var chopBones = backRoots.Concat(fpvProxies).ToList();
            if (chopBones.Count > 0)
            {
                var chop = Undo.AddComponent<VRCHeadChop>(root);
                chop.targetBones = chopBones.Select(b => new VRCHeadChop.HeadChopBone { transform = b, scaleFactor = 0, applyCondition = VRCHeadChop.HeadChopBone.ApplyCondition.AlwaysApply }).ToArray();
                chop.globalScaleFactor = 1;
                notes.Add("hidden from the wearer's own view (head chop on " + string.Join(", ", chopBones.Select(t => t.name)) + ")");
            }

            // --- the discard tiles (see the header) ------------------------------------------------
            var hairBones = new HashSet<Transform>((o.hairRoots ?? new string[0]).Select(nm => bones.TryGetValue(nm, out Transform t) ? t : null)
                .Where(t => t != null).SelectMany(t => t.GetComponentsInChildren<Transform>(true)));
            List<TileDef> tiles = Retile(o, body, dir, pieceMeshes, hairBones, anim != null && anim.isHuman ? anim.GetBoneTransform(HumanBodyBones.Spine) : null, notes);

            // --- one mesh ------------------------------------------------------------------------
            var pieceNum = new Dictionary<string, int>();
            foreach (Piece p in o.pieces) if (pieceObjects.ContainsKey(p.@object)) pieceNum[p.@object] = pieceNum.Count + 1;
            SkinnedMeshRenderer merged = MergePieces(root.transform, o.pieces.Where(p => pieceObjects.ContainsKey(p.@object)).Select(p => (pieceNum[p.@object], pieceObjects[p.@object])).ToList(), dir, notes);

            // --- toggles -------------------------------------------------------------------------
            string fxNote = Toggles(avatar, o, dir, body, pieceObjects, merged, pieceNum, tiles, stowed);
            if (fxNote != null) notes.Add(fxNote);
            ApplyDefaults(tiles, body, pieceObjects, merged, pieceNum);
            EditorUtility.SetDirty(av);
            UnityEditor.SceneManagement.EditorSceneManager.MarkSceneDirty(av.scene);
            AssetDatabase.SaveAssets();
            return "gw2 outfit on " + av.name + ": " + pieceObjects.Count + " pieces, " + tiles.Count + " discard tiles, missing bones " + missingBones +
                   (notes.Count > 0 ? " -- " + string.Join("; ", notes) : "");
        }

        // ------------------------------------------------------------------ one mesh (2026-11-07)
        const string MergedName = "GW2 Outfit Mesh", MergedDir = "Merged";
        static readonly string[] AtlasMaps = { "_MainTex", "_BumpMap", "_PackedMap" };
        const int AtlasPad = 8, MaxPieces = 8;

        /// The pieces' skinned meshes merged into one renderer (VRChat counts meshes and materials):
        ///   materials   the same in content (textures compared by their files' bytes) become one;
        ///               opaque ones that differ only in their atlas maps (each piece came with its own
        ///               atlas) share one repacked atlas: each piece's used UV area cropped (AtlasPad
        ///               texels round it), shelf-packed, its UV0 remapped
        ///   toggles     each piece's vertices carry its number in UV6; Castlemist/GW2 drops a piece's
        ///               triangles while material._OutfitHide<n> is 1 (the FX toggles animate it)
        ///   bones       the union of the pieces' bones (by object), bind poses checked against each other
        /// The pieces' own renderers are removed (their objects stay, empty, for the toggles' state).
        /// Null (and the pieces left as they are) when a material is not Castlemist/GW2 or there are too many.
        static SkinnedMeshRenderer MergePieces(Transform root, List<(int num, GameObject go)> pieces, string dir, List<string> notes)
        {
            var parts = pieces.SelectMany(pg => pg.go.GetComponentsInChildren<SkinnedMeshRenderer>(true).Where(r => r.sharedMesh != null).Select(r => (pg.num, r))).ToList();
            if (parts.Count < 2) return null;
            if (pieces.Count > MaxPieces) { notes.Add("more than " + MaxPieces + " pieces: not merged"); return null; }
            var bad = parts.SelectMany(x => x.r.sharedMaterials).Where(m => m == null || !m.HasProperty("_OutfitHide1")).Select(m => m ? m.name : "none").Distinct().ToList();
            if (bad.Count > 0) { notes.Add("not merged (no piece toggle in their shader: " + string.Join(", ", bad) + ")"); return null; }
            string outDir = dir + "/" + MergedDir;
            if (!AssetDatabase.IsValidFolder(outDir)) AssetDatabase.CreateFolder(dir, MergedDir);

            // materials: content duplicates -> one; atlas families -> one packed atlas each
            var hashes = new Dictionary<Texture, string>();
            string TexKey(Texture t)
            {
                if (t == null) return "-";
                if (hashes.TryGetValue(t, out string h)) return h;
                string p = AssetDatabase.GetAssetPath(t);
                using (var md5 = System.Security.Cryptography.MD5.Create())
                    h = File.Exists(p) ? Convert.ToBase64String(md5.ComputeHash(File.ReadAllBytes(p))) : p;
                return hashes[t] = h;
            }
            string Sig(Material m, bool skipAtlas)
            {
                var sh = m.shader; var sb = new System.Text.StringBuilder(sh.name);
                for (int i = 0; i < sh.GetPropertyCount(); i++)
                {
                    string n = sh.GetPropertyName(i);
                    if (n.StartsWith("_OutfitHide")) continue;
                    sb.Append(';').Append(n).Append('=');
                    switch (sh.GetPropertyType(i))
                    {
                        case UnityEngine.Rendering.ShaderPropertyType.Texture:
                            if (skipAtlas && AtlasMaps.Contains(n)) sb.Append('*');
                            else sb.Append(TexKey(m.GetTexture(n))).Append(m.GetTextureScale(n)).Append(m.GetTextureOffset(n));
                            break;
                        case UnityEngine.Rendering.ShaderPropertyType.Color: sb.Append(m.GetColor(n)); break;
                        case UnityEngine.Rendering.ShaderPropertyType.Vector: sb.Append(m.GetVector(n)); break;
                        default: sb.Append(m.GetFloat(n)); break;
                    }
                }
                return sb.Append("|q").Append(m.renderQueue).Append("|k").Append(string.Join(",", m.shaderKeywords.OrderBy(k => k))).ToString();
            }
            var srcMats = parts.SelectMany(x => x.r.sharedMaterials).Distinct().ToList();
            var canon = new Dictionary<Material, Material>();
            foreach (var g in srcMats.GroupBy(m => Sig(m, false))) foreach (var m in g) canon[m] = g.First();
            bool Packable(Material m)
            {
                if (m.renderQueue >= 3000 || m.GetTexture("_MainTex") == null) return false;
                foreach (string n in AtlasMaps)
                {
                    if (m.HasProperty(n + "UV") && m.GetFloat(n + "UV") != 0) return false;
                    if (m.GetTexture(n) != null && (m.GetTextureScale(n) != Vector2.one || m.GetTextureOffset(n) != Vector2.zero)) return false;
                }
                return true;
            }
            var families = canon.Values.Distinct().Where(Packable).GroupBy(m => Sig(m, true)).Where(g => g.Count() > 1).Select(g => g.ToList()).ToList();

            // the vertices: each (part, submesh) copied with its own used vertices
            var pos = new List<Vector3>(); var nrm = new List<Vector3>(); var tan = new List<Vector4>(); var col = new List<Color>();
            var uvs = new List<Vector2>[4] { new List<Vector2>(), new List<Vector2>(), new List<Vector2>(), new List<Vector2>() };
            var num = new List<Vector2>(); var bw = new List<BoneWeight>();
            var ub = new List<Transform>(); var ubIndex = new Dictionary<Transform, int>(); var bps = new List<Matrix4x4>();
            var shapeNames = parts.SelectMany(x => Enumerable.Range(0, x.r.sharedMesh.blendShapeCount).Select(i => x.r.sharedMesh.GetBlendShapeName(i))).Distinct().ToList();
            var shapeD = shapeNames.ToDictionary(n => n, n => (new List<Vector3>(), new List<Vector3>(), new List<Vector3>()));
            var shapeW = new Dictionary<string, float>();
            var tris = new Dictionary<Material, List<int>>();
            var copied = new List<(Material m, int start, int count)>();   // the atlas members' vertex ranges
            bool anyColor = parts.Any(x => x.r.sharedMesh.colors.Length > 0);
            foreach (var (pn, r) in parts)
            {
                Mesh me = r.sharedMesh;
                Matrix4x4[] bp = me.bindposes;
                // its bones into the union; a bind pose off from the union's means another mesh space: carry the vertices over
                var map = new int[r.bones.Length];
                Matrix4x4 fix = Matrix4x4.identity; bool fixSet = false;
                for (int b = 0; b < r.bones.Length; b++)
                {
                    Transform t = r.bones[b];
                    if (t == null) { map[b] = 0; continue; }
                    if (ubIndex.TryGetValue(t, out int at))
                    {
                        map[b] = at;
                        if (!fixSet) { fix = bps[at].inverse * bp[b]; fixSet = true; }
                    }
                    else { map[b] = ub.Count; ubIndex[t] = ub.Count; ub.Add(t); bps.Add(bp[b]); }
                }
                bool doFix = fixSet && !Approximately(fix, Matrix4x4.identity);
                if (doFix)
                    for (int b = 0; b < r.bones.Length; b++)
                        if (r.bones[b] != null && bps[map[b]] == bp[b]) bps[map[b]] = bp[b] * fix.inverse;   // only bones it added
                Vector3[] v = me.vertices, n = me.normals; Vector4[] tg = me.tangents; Color[] c = me.colors; BoneWeight[] w = me.boneWeights;
                var muv = new List<Vector2>[4];
                for (int u = 0; u < 4; u++) { muv[u] = new List<Vector2>(); me.GetUVs(u, muv[u]); }
                var sv = new Vector3[me.vertexCount]; var sn = new Vector3[me.vertexCount]; var st = new Vector3[me.vertexCount];
                var frames = new List<(string name, Vector3[] dv, Vector3[] dn, Vector3[] dt)>();
                for (int s = 0; s < me.blendShapeCount; s++)
                {
                    var dv = new Vector3[me.vertexCount]; var dn = new Vector3[me.vertexCount]; var dt = new Vector3[me.vertexCount];
                    int f = me.GetBlendShapeFrameCount(s) - 1;
                    me.GetBlendShapeFrameVertices(s, f, dv, dn, dt);
                    string name = me.GetBlendShapeName(s);
                    frames.Add((name, dv, dn, dt));
                    shapeW[name] = r.GetBlendShapeWeight(s);
                }
                for (int sm = 0; sm < me.subMeshCount && sm < r.sharedMaterials.Length; sm++)
                {
                    Material mat = canon[r.sharedMaterials[sm]];
                    int[] idx = me.GetTriangles(sm);
                    var local = new Dictionary<int, int>();
                    int start = pos.Count;
                    var list = tris.TryGetValue(mat, out var l) ? l : tris[mat] = new List<int>();
                    foreach (int i in idx)
                    {
                        if (!local.TryGetValue(i, out int ni))
                        {
                            ni = pos.Count; local[i] = ni;
                            pos.Add(doFix ? fix.MultiplyPoint3x4(v[i]) : v[i]);
                            nrm.Add(n.Length > 0 ? (doFix ? fix.MultiplyVector(n[i]).normalized : n[i]) : Vector3.up);
                            Vector4 t4 = tg.Length > 0 ? tg[i] : new Vector4(1, 0, 0, 1);
                            if (doFix) { Vector3 t3 = fix.MultiplyVector(t4).normalized; t4 = new Vector4(t3.x, t3.y, t3.z, t4.w); }
                            tan.Add(t4);
                            col.Add(c.Length > 0 ? c[i] : Color.white);
                            for (int u = 0; u < 4; u++) uvs[u].Add(muv[u].Count > 0 ? muv[u][i] : Vector2.zero);
                            num.Add(new Vector2(pn, 0));
                            BoneWeight x = w.Length > 0 ? w[i] : new BoneWeight { weight0 = 1 };
                            x.boneIndex0 = map[x.boneIndex0]; x.boneIndex1 = map[x.boneIndex1]; x.boneIndex2 = map[x.boneIndex2]; x.boneIndex3 = map[x.boneIndex3];
                            bw.Add(x);
                            foreach (string sname in shapeNames)
                            {
                                var fr = frames.FirstOrDefault(q => q.name == sname);
                                var (lv, ln, lt) = shapeD[sname];
                                if (fr.name == null) { lv.Add(Vector3.zero); ln.Add(Vector3.zero); lt.Add(Vector3.zero); continue; }
                                lv.Add(doFix ? fix.MultiplyVector(fr.dv[i]) : fr.dv[i]); ln.Add(doFix ? fix.MultiplyVector(fr.dn[i]) : fr.dn[i]); lt.Add(doFix ? fix.MultiplyVector(fr.dt[i]) : fr.dt[i]);
                            }
                        }
                        list.Add(ni);
                    }
                    copied.Add((mat, start, pos.Count - start));
                }
            }

            // atlas families: crop, pack, remap
            var final = new Dictionary<Material, Material>();
            foreach (var fam in families)
            {
                Material packed = PackAtlas(fam, copied, uvs[0], outDir, notes);
                if (packed != null) foreach (var m in fam) final[m] = packed;
            }
            Material Final(Material m) => final.TryGetValue(m, out var f) ? f : m;
            var byFinal = tris.GroupBy(kv => Final(kv.Key)).Select(g => (mat: g.Key, idx: g.SelectMany(kv => kv.Value).ToList()))
                              .OrderBy(x => x.mat.renderQueue).ToList();

            var mesh = new Mesh { name = MergedName, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            mesh.SetVertices(pos); mesh.SetNormals(nrm); mesh.SetTangents(tan);
            if (anyColor) mesh.SetColors(col);
            for (int u = 0; u < 4; u++) if (uvs[u].Any(x => x != Vector2.zero)) mesh.SetUVs(u, uvs[u]);
            mesh.SetUVs(6, num);
            mesh.boneWeights = bw.ToArray(); mesh.bindposes = bps.ToArray();
            mesh.subMeshCount = byFinal.Count;
            for (int s = 0; s < byFinal.Count; s++) mesh.SetTriangles(byFinal[s].idx, s, false);
            foreach (string sname in shapeNames)
            {
                var (lv, ln, lt) = shapeD[sname];
                mesh.AddBlendShapeFrame(sname, 100, lv.ToArray(), ln.ToArray(), lt.ToArray());
            }
            mesh.RecalculateBounds();
            string meshPath = outDir + "/" + MergedName + ".asset";
            mesh = SaveInPlace(mesh, meshPath);   // other avatars wearing this outfit keep their reference

            var go = new GameObject(MergedName);
            Undo.RegisterCreatedObjectUndo(go, "Wear GW2 outfit");
            go.transform.SetParent(root, false);
            var smr = go.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = mesh; smr.bones = ub.ToArray();
            smr.rootBone = parts[0].r.rootBone;
            smr.sharedMaterials = byFinal.Select(x => x.mat).ToArray();
            Bounds bounds = parts[0].r.localBounds;
            foreach (var (_, r) in parts) if (r.rootBone == smr.rootBone) bounds.Encapsulate(r.localBounds);
            smr.localBounds = bounds;
            for (int s = 0; s < shapeNames.Count; s++) smr.SetBlendShapeWeight(s, shapeW.TryGetValue(shapeNames[s], out float sw) ? sw : 0);
            foreach (var (_, r) in parts) Undo.DestroyObjectImmediate(r.gameObject);
            notes.Add("merged " + parts.Count + " meshes into one (" + pos.Count + " vertices, " + byFinal.Count + " materials: " + string.Join(", ", byFinal.Select(x => x.mat.name)) + ")");
            return smr;
        }

        /// `obj` saved at `path`: copied over the asset already there (same GUID), else created.
        static T SaveInPlace<T>(T obj, string path) where T : UnityEngine.Object
        {
            var have = AssetDatabase.LoadAssetAtPath<T>(path);
            if (have == null) { AssetDatabase.CreateAsset(obj, path); return obj; }
            if (obj is Mesh src && have is Mesh dst)
            {
                // a mesh through its own API: CopySerialized onto a mesh asset left its GPU buffers stale (it drew
                // nothing until Unity restarted, 2026-11-07)
                CopyMesh(src, dst);
                EditorUtility.SetDirty(dst);
                UnityEngine.Object.DestroyImmediate(src);
                return have;
            }
            string name = have.name;
            EditorUtility.CopySerialized(obj, have);
            have.name = name;
            EditorUtility.SetDirty(have);
            UnityEngine.Object.DestroyImmediate(obj);
            return have;
        }

        static void CopyMesh(Mesh src, Mesh dst, string skipShape = null)
        {
            string name = dst.name;
            dst.Clear();
            dst.indexFormat = src.indexFormat;
            dst.SetVertices(src.vertices);
            if (src.normals.Length > 0) dst.SetNormals(src.normals);
            if (src.tangents.Length > 0) dst.SetTangents(src.tangents);
            if (src.colors.Length > 0) dst.SetColors(src.colors);
            for (int u = 0; u < 8; u++)
            {
                if (!src.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.TexCoord0 + u)) continue;
                var l = new List<Vector2>(); src.GetUVs(u, l); dst.SetUVs(u, l);
            }
            dst.boneWeights = src.boneWeights; dst.bindposes = src.bindposes;
            dst.subMeshCount = src.subMeshCount;
            for (int s = 0; s < src.subMeshCount; s++) dst.SetTriangles(src.GetTriangles(s), s, false);
            for (int b = 0; b < src.blendShapeCount; b++)
            {
                if (skipShape != null && src.GetBlendShapeName(b) == skipShape) continue;
                for (int f = 0; f < src.GetBlendShapeFrameCount(b); f++)
                {
                    var dv = new Vector3[src.vertexCount]; var dn = new Vector3[src.vertexCount]; var dt = new Vector3[src.vertexCount];
                    src.GetBlendShapeFrameVertices(b, f, dv, dn, dt);
                    dst.AddBlendShapeFrame(src.GetBlendShapeName(b), src.GetBlendShapeFrameWeight(b, f), dv, dn, dt);
                }
            }
            dst.RecalculateBounds();
            dst.name = name;
        }

        // ------------------------------------------------------------------ view proxies, stowing, tiles (2026-11-10)

        /// @p bones with every bone @p mesh is weighted to swapped for a proxy "<bone> (<slot> FPV)", a child of it in
        /// its pose (the skinning is the same), collected in @p proxies for the head chop.
        static Transform[] Proxies(Transform[] bones, Mesh mesh, string slot, List<Transform> proxies)
        {
            var used = new HashSet<int>();
            foreach (BoneWeight w in mesh.boneWeights)
            {
                if (w.weight0 > 0) used.Add(w.boneIndex0); if (w.weight1 > 0) used.Add(w.boneIndex1);
                if (w.weight2 > 0) used.Add(w.boneIndex2); if (w.weight3 > 0) used.Add(w.boneIndex3);
            }
            var r = (Transform[])bones.Clone();
            foreach (int i in used)
            {
                if (i >= r.Length || r[i] == null) continue;
                string n = r[i].name + " (" + slot + FpvSuffix;
                Transform px = r[i].Find(n);
                if (px == null)
                {
                    px = new GameObject(n).transform;
                    Undo.RegisterCreatedObjectUndo(px.gameObject, "Wear GW2 outfit");
                    px.SetParent(r[i], false);
                }
                if (!proxies.Contains(px)) proxies.Add(px);
                r[i] = px;
            }
            return r;
        }

        /// A baked copy of the piece (its renderers skinned in the avatar's rest pose, re-centred on the head and
        /// turned on its side) hanging from the left hip on a PhysBone chain "GW2 Stow <slot> Hook" -> "... Swing";
        /// the renderer "GW2 Stow <slot>" under the swing bone, off until the piece's layer is in its Stowed state.
        static GameObject MakeStowed(GameObject av, Animator anim, GameObject pieceGo, Piece p, string dir, List<string> notes)
        {
            Transform hips = anim.GetBoneTransform(HumanBodyBones.Hips), head = anim.GetBoneTransform(HumanBodyBones.Head);
            if (hips == null || head == null) { notes.Add(p.slot + ": no hips / head bone, cannot be stowed"); return null; }
            var rends = pieceGo.GetComponentsInChildren<SkinnedMeshRenderer>(true).Where(r => r.sharedMesh != null).ToList();
            if (rends.Count == 0) return null;
            Transform avT = av.transform;
            Vector3 centre = avT.InverseTransformPoint(head.position);
            Matrix4x4 place = Matrix4x4.TRS(Vector3.zero, Quaternion.Euler(0, 0, 90), Vector3.one) * Matrix4x4.Translate(-centre);   // top outward on the left hip
            var combine = new List<CombineInstance>(); var mats = new List<Material>(); var baked = new List<Mesh>();
            foreach (SkinnedMeshRenderer r in rends)
            {
                var m = new Mesh(); r.BakeMesh(m); baked.Add(m);
                Matrix4x4 toAv = place * avT.worldToLocalMatrix * r.transform.localToWorldMatrix;
                for (int sub = 0; sub < m.subMeshCount; sub++)
                {
                    combine.Add(new CombineInstance { mesh = m, subMeshIndex = sub, transform = toAv });
                    mats.Add(r.sharedMaterials[Mathf.Min(sub, r.sharedMaterials.Length - 1)]);
                }
            }
            var mesh = new Mesh { name = StowPrefix + p.slot, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
            mesh.CombineMeshes(combine.ToArray(), false, true);
            mesh.RecalculateBounds();
            foreach (Mesh m in baked) UnityEngine.Object.DestroyImmediate(m);
            string outDir = dir + "/" + MergedDir;
            if (!AssetDatabase.IsValidFolder(outDir)) AssetDatabase.CreateFolder(dir, MergedDir);
            mesh = SaveInPlace(mesh, outDir + "/" + StowPrefix + p.slot + ".asset");

            Transform hook = new GameObject(StowPrefix + p.slot + " Hook").transform;
            Undo.RegisterCreatedObjectUndo(hook.gameObject, "Wear GW2 outfit");
            hook.SetParent(hips, false);
            hook.position = hips.position - avT.right * 0.17f - avT.up * 0.04f + avT.forward * 0.03f; hook.rotation = avT.rotation;
            Transform swing = new GameObject(StowPrefix + p.slot + " Swing").transform;
            swing.SetParent(hook, false); swing.position = hook.position - avT.up * 0.12f; swing.rotation = avT.rotation;
            var go = new GameObject(StowPrefix + p.slot);
            go.transform.SetParent(swing, false); go.transform.position = swing.position; go.transform.rotation = avT.rotation;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterials = mats.ToArray();
            var pb = Undo.AddComponent<VRCPhysBone>(hook.gameObject);
            pb.rootTransform = hook; pb.ignoreTransforms = new List<Transform> { go.transform };
            pb.integrationType = VRCPhysBoneBase.IntegrationType.Simplified;
            pb.pull = 0.2f; pb.spring = 0.15f; pb.stiffness = 0f; pb.gravity = 0.9f; pb.gravityFalloff = 0f; pb.immobile = 0.2f;
            pb.limitType = VRCPhysBoneBase.LimitType.Angle; pb.maxAngleX = 70;
            pb.allowGrabbing = VRCPhysBoneBase.AdvancedBool.False; pb.allowPosing = VRCPhysBoneBase.AdvancedBool.False; pb.allowCollision = VRCPhysBoneBase.AdvancedBool.False;
            go.SetActive(false);
            notes.Add(p.slot + " can hang from the hip (\"" + go.name + "\", " + mesh.vertexCount + " vertices baked)");
            return go;
        }

        static Vector3Int Cell(Vector3 p) => new Vector3Int(Mathf.FloorToInt(p.x / CoverCell), Mathf.FloorToInt(p.y / CoverCell), Mathf.FloorToInt(p.z / CoverCell));

        /// Moeller-Trumbore, both sides: the ray @p o + t @p d hits the triangle within @p maxT.
        static bool RayTri(Vector3 o, Vector3 d, Vector3 a, Vector3 b, Vector3 c, float maxT)
        {
            Vector3 e1 = b - a, e2 = c - a, pv = Vector3.Cross(d, e2);
            float det = Vector3.Dot(e1, pv);
            if (Mathf.Abs(det) < 1e-12f) return false;
            float inv = 1 / det; Vector3 tv = o - a;
            float u = Vector3.Dot(tv, pv) * inv; if (u < 0 || u > 1) return false;
            Vector3 qv = Vector3.Cross(tv, e1);
            float v = Vector3.Dot(d, qv) * inv; if (v < 0 || u + v > 1) return false;
            float t = Vector3.Dot(e2, qv) * inv;
            return t > 0 && t <= maxT;
        }

        /// The body's discard tiles from what covers each of its vertices (see the header): the body renderer
        /// takes a copy of its mesh with the tiles in the discard UV map (and without the undergarment shape),
        /// saved in place as Merged/<TiledMesh>.asset; the tiles written to Merged/<TilesJson>.
        static List<TileDef> Retile(Outfit o, SkinnedMeshRenderer body, string dir, Dictionary<string, List<Mesh>> pieceMeshes, HashSet<Transform> hairBones, Transform spine, List<string> notes)
        {
            Mesh src = body.sharedMesh;
            Vector3[] v = src.vertices, n = src.normals;
            int[] cover = new int[v.Length];   // bit i: o.pieces[i] covers the vertex
            for (int pi = 0; pi < o.pieces.Length; pi++)
            {
                Piece p = o.pieces[pi];
                if (NoDiscardSlots.Contains(p.slot) || !pieceMeshes.TryGetValue(p.@object, out List<Mesh> meshes)) continue;
                var grid = new Dictionary<Vector3Int, List<(Vector3 a, Vector3 b, Vector3 c)>>();
                foreach (Mesh m in meshes)
                {
                    Vector3[] pv = m.vertices; int[] tri = m.triangles;
                    for (int t = 0; t < tri.Length; t += 3)
                    {
                        Vector3 a = pv[tri[t]], b = pv[tri[t + 1]], c = pv[tri[t + 2]];
                        Vector3Int k0 = Cell(Vector3.Min(a, Vector3.Min(b, c))), k1 = Cell(Vector3.Max(a, Vector3.Max(b, c)));
                        for (int x = k0.x; x <= k1.x; x++) for (int y = k0.y; y <= k1.y; y++) for (int z = k0.z; z <= k1.z; z++)
                        {
                            var k = new Vector3Int(x, y, z);
                            if (!grid.TryGetValue(k, out var l)) grid[k] = l = new List<(Vector3, Vector3, Vector3)>();
                            l.Add((a, b, c));
                        }
                    }
                }
                float len = CoverIn + CoverOut;
                for (int i = 0; i < v.Length; i++)
                {
                    Vector3 d = n[i].normalized; if (d == Vector3.zero) continue;
                    Vector3 from = v[i] - d * CoverIn;
                    bool hit = false; var seen = new HashSet<Vector3Int>();
                    for (float s = 0; s <= len && !hit; s += CoverCell * 0.5f)
                    {
                        var k = Cell(from + d * s);
                        if (!seen.Add(k) || !grid.TryGetValue(k, out var l)) continue;
                        foreach (var (a, b, c) in l) if (RayTri(from, d, a, b, c, len)) { hit = true; break; }
                    }
                    if (hit) cover[i] |= 1 << pi;
                }
            }
            // kinds: the undergarment (what its shape moves), hair (under the hair roots; hidden by the hidesHair pieces), skin
            int under = string.IsNullOrEmpty(o.underwearShape) ? -1 : src.GetBlendShapeIndex(o.underwearShape);
            if (!string.IsNullOrEmpty(o.underwearShape) && under < 0) notes.Add("no shape " + o.underwearShape + " on the body: no undergarment tiles");
            var isUnder = new bool[v.Length];
            if (under >= 0)
            {
                var dv = new Vector3[v.Length];
                src.GetBlendShapeFrameVertices(under, src.GetBlendShapeFrameCount(under) - 1, dv, new Vector3[v.Length], new Vector3[v.Length]);
                for (int i = 0; i < v.Length; i++) isUnder[i] = dv[i].sqrMagnitude > 1e-10f;
            }
            int hairMask = 0, topMask = 0, bottomMask = 0;
            string[] topSlots = o.underwearTopSlots != null && o.underwearTopSlots.Length > 0 ? o.underwearTopSlots : new[] { "Coat" };
            string[] bottomSlots = o.underwearBottomSlots != null && o.underwearBottomSlots.Length > 0 ? o.underwearBottomSlots : new[] { "Leggings" };
            for (int pi = 0; pi < o.pieces.Length; pi++)
            {
                if (!pieceMeshes.ContainsKey(o.pieces[pi].@object)) continue;
                if (o.pieces[pi].hidesHair) hairMask |= 1 << pi;
                if (topSlots.Contains(o.pieces[pi].slot)) topMask |= 1 << pi;
                if (bottomSlots.Contains(o.pieces[pi].slot)) bottomMask |= 1 << pi;
            }
            // the Blender regions (the body's own discard map) and which pieces may hide each
            var regionUv = new List<Vector2>(); src.GetUVs(o.discardUvIndex, regionUv);
            var allowed = new Dictionary<string, int>();
            foreach (RegionPieces rp in o.regionPieces ?? new RegionPieces[0])
            {
                int mask = 0;
                for (int pi = 0; pi < o.pieces.Length; pi++) if ((rp.slots ?? new string[0]).Contains(o.pieces[pi].slot)) mask |= 1 << pi;
                allowed[rp.region] = mask;
            }
            int Allowed(int i)
            {
                if (regionUv.Count != v.Length || o.regions == null) return ~0;
                int tx = Mathf.FloorToInt(regionUv[i].x), ty = Mathf.FloorToInt(regionUv[i].y);
                Region reg = o.regions.FirstOrDefault(r => r.tile != null && r.tile.Length == 2 && r.tile[0] == tx && r.tile[1] == ty);
                return reg != null && allowed.TryGetValue(reg.name, out int m) ? m : ~0;
            }
            BoneWeight[] bw = src.boneWeights; Transform[] bones = body.bones;
            Transform Lead(int i) => bw[i].boneIndex0 < bones.Length ? bones[bw[i].boneIndex0] : null;
            var key = new (string cls, int set)[v.Length];
            for (int i = 0; i < v.Length; i++)
            {
                Transform lead = Lead(i);
                if (isUnder[i]) key[i] = spine != null && lead != null && (lead == spine || lead.IsChildOf(spine)) ? ("under-top", topMask) : ("under-bottom", bottomMask);
                else if (hairMask != 0 && lead != null && hairBones.Contains(lead)) key[i] = ("hair", hairMask);
                else key[i] = ("skin", cover[i] & Allowed(i));
            }
            // a tile per (kind, set), biggest first; over the budget a group joins the biggest tile of its kind whose
            // set is within its own (so it is only ever hidden by a piece that does cover it), else its kind's
            // uncovered tile, else the never-hidden skin tile
            var groups = new Dictionary<(string cls, int set), int>();
            foreach (var k in key) groups[k] = (groups.TryGetValue(k, out int c) ? c : 0) + 1;
            var tiles = new List<TileDef>(); var tileKey = new List<(string cls, int set)>();
            var tileOf = new Dictionary<(string cls, int set), int>();
            string Short(int set) => string.Join("-", Enumerable.Range(0, o.pieces.Length).Where(b => (set & (1 << b)) != 0).Select(b => o.pieces[b].slot));
            foreach (var g in groups.OrderByDescending(x => x.Value).ThenBy(x => x.Key.cls).ThenBy(x => x.Key.set).Select(x => x.Key))
            {
                if (tiles.Count < MaxTiles)
                {
                    tileOf[g] = tiles.Count;
                    tiles.Add(new TileDef { name = g.cls + (g.set == 0 ? "" : "-" + Short(g.set)), cls = g.cls, row = tiles.Count / 4, col = tiles.Count % 4,
                                            pieces = Enumerable.Range(0, o.pieces.Length).Where(b => (g.set & (1 << b)) != 0).Select(b => o.pieces[b].@object).ToArray() });
                    tileKey.Add(g);
                    continue;
                }
                int best = -1;
                for (int t = 0; t < tiles.Count; t++)
                    if (tileKey[t].cls == g.cls && (tileKey[t].set & ~g.set) == 0 && (best < 0 || groups[tileKey[t]] > groups[tileKey[best]])) best = t;
                if (best < 0) best = tileKey.IndexOf(("skin", 0));
                if (best < 0) best = 0;
                tileOf[g] = best;
            }
            var uv = new Vector2[v.Length];
            for (int i = 0; i < v.Length; i++)
            {
                int t = tileOf[key[i]]; tiles[t].verts++;
                uv[i] = new Vector2(tiles[t].col + 0.5f, tiles[t].row + 0.5f);
            }
            // the body's mesh with the new map (its shape weights kept by name; the undergarment shape gone)
            var weights = new Dictionary<string, float>();
            for (int i = 0; i < src.blendShapeCount; i++) weights[src.GetBlendShapeName(i)] = body.GetBlendShapeWeight(i);
            var mesh = new Mesh { name = TiledMesh, indexFormat = src.indexFormat };
            CopyMesh(src, mesh, under >= 0 ? o.underwearShape : null);
            mesh.SetUVs(o.discardUvIndex, uv);
            string outDir = dir + "/" + MergedDir;
            if (!AssetDatabase.IsValidFolder(outDir)) AssetDatabase.CreateFolder(dir, MergedDir);
            mesh = SaveInPlace(mesh, outDir + "/" + TiledMesh + ".asset");
            if (mesh.name != TiledMesh) mesh.name = TiledMesh;
            body.sharedMesh = mesh;
            for (int i = 0; i < mesh.blendShapeCount; i++) body.SetBlendShapeWeight(i, weights.TryGetValue(mesh.GetBlendShapeName(i), out float w) ? w : 0);
            string tilesPath = outDir + "/" + TilesJson;
            File.WriteAllText(tilesPath, JsonUtility.ToJson(new TileSet { tiles = tiles.ToArray() }, true));
            AssetDatabase.ImportAsset(tilesPath);
            notes.Add(tiles.Count + " discard tiles from per-vertex coverage: " + string.Join(", ", tiles.Select(t => t.name + " " + t.verts)) + (groups.Count > tiles.Count ? " (" + (groups.Count - tiles.Count) + " smaller groups folded in)" : ""));
            return tiles;
        }

        static bool Approximately(Matrix4x4 a, Matrix4x4 b)
        {
            for (int i = 0; i < 16; i++) if (Mathf.Abs(a[i] - b[i]) > 1e-4f) return false;
            return true;
        }

        /// One atlas for `fam` (materials alike but for their atlas maps, all the same size): each member's
        /// used UV0 area (its copied vertex ranges) cropped from every map with AtlasPad texels, shelf-packed
        /// into the smallest power-of-two square that holds them, written as PNGs with the first member's import
        /// settings; the members' UV0 remapped in place. Null when the maps' sizes differ or it won't fit 8192.
        static Material PackAtlas(List<Material> fam, List<(Material m, int start, int count)> ranges, List<Vector2> uv0, string outDir, List<string> notes)
        {
            Material first = fam[0];
            int S = first.GetTexture("_MainTex").width;
            foreach (var m in fam) foreach (string n in AtlasMaps)
                {
                    Texture t = m.GetTexture(n);
                    if ((t == null) != (first.GetTexture(n) == null) || (t != null && (t.width != S || t.height != S)))
                    { notes.Add("atlas not packed (" + m.name + " " + n + " differs in size or presence)"); return null; }
                }
            // each member's pixel rect
            var rects = new Dictionary<Material, RectInt>();
            foreach (var m in fam)
            {
                float u0 = 1, v0 = 1, u1 = 0, v1 = 0;
                foreach (var rg in ranges.Where(x => x.m == m))
                    for (int i = rg.start; i < rg.start + rg.count; i++)
                    {
                        Vector2 uv = uv0[i];
                        u0 = Mathf.Min(u0, uv.x); v0 = Mathf.Min(v0, uv.y); u1 = Mathf.Max(u1, uv.x); v1 = Mathf.Max(v1, uv.y);
                    }
                if (u1 < u0) continue;
                int x0 = Mathf.Clamp(Mathf.FloorToInt(Mathf.Clamp01(u0) * S) - AtlasPad, 0, S), y0 = Mathf.Clamp(Mathf.FloorToInt(Mathf.Clamp01(v0) * S) - AtlasPad, 0, S);
                int x1 = Mathf.Clamp(Mathf.CeilToInt(Mathf.Clamp01(u1) * S) + AtlasPad, 0, S), y1 = Mathf.Clamp(Mathf.CeilToInt(Mathf.Clamp01(v1) * S) + AtlasPad, 0, S);
                rects[m] = new RectInt(x0, y0, x1 - x0, y1 - y0);
            }
            // shelf packing, tallest first
            var order = rects.Keys.OrderByDescending(m => rects[m].height).ToList();
            int W = Mathf.NextPowerOfTwo(Math.Max(S, order.Max(m => rects[m].width)));
            Dictionary<Material, Vector2Int> place = null;
            for (; W <= 8192; W *= 2)
            {
                place = new Dictionary<Material, Vector2Int>();
                int x = 0, y = 0, shelf = 0; bool ok = true;
                foreach (var m in order)
                {
                    RectInt rc = rects[m];
                    if (x + rc.width > W) { x = 0; y += shelf; shelf = 0; }
                    if (y + rc.height > W) { ok = false; break; }
                    place[m] = new Vector2Int(x, y);
                    x += rc.width; shelf = Math.Max(shelf, rc.height);
                }
                if (ok) break;
            }
            if (W > 8192) { notes.Add("atlas not packed (too big)"); return null; }

            Material packed = UnityEngine.Object.Instantiate(first);
            packed.name = "GW2 Outfit Atlas";
            foreach (string n in AtlasMaps)
            {
                if (first.GetTexture(n) == null) continue;
                var dst = new Texture2D(W, W, TextureFormat.RGBA32, false, true);
                Color32 fill = n == "_BumpMap" ? new Color32(128, 128, 255, 255) : new Color32(0, 0, 0, 0);
                dst.SetPixels32(Enumerable.Repeat(fill, W * W).ToArray());
                foreach (var m in order)
                {
                    // the source file's own pixels (an importer's normal-map encoding would be read back otherwise)
                    var src = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
                    src.LoadImage(File.ReadAllBytes(AssetDatabase.GetAssetPath(m.GetTexture(n))));
                    RectInt rc = rects[m]; Vector2Int at = place[m];
                    dst.SetPixels(at.x, at.y, rc.width, rc.height, src.GetPixels(rc.x, rc.y, rc.width, rc.height));
                    UnityEngine.Object.DestroyImmediate(src);
                }
                string tname = n == "_MainTex" ? "BaseColor" : n == "_BumpMap" ? "Normal" : "Packed";
                string tp = outDir + "/GW2 Outfit Atlas " + tname + ".png";
                File.WriteAllBytes(tp, dst.EncodeToPNG());
                UnityEngine.Object.DestroyImmediate(dst);
                AssetDatabase.ImportAsset(tp, ImportAssetOptions.ForceUpdate);
                var srcImp = AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(first.GetTexture(n))) as TextureImporter;
                var imp = AssetImporter.GetAtPath(tp) as TextureImporter;
                if (srcImp != null && imp != null)
                {
                    var set = new TextureImporterSettings(); srcImp.ReadTextureSettings(set); imp.SetTextureSettings(set);
                    imp.maxTextureSize = W; imp.textureCompression = srcImp.textureCompression; imp.crunchedCompression = srcImp.crunchedCompression;
                    imp.SaveAndReimport();
                }
                packed.SetTexture(n, AssetDatabase.LoadAssetAtPath<Texture2D>(tp));
            }
            string mp = outDir + "/GW2 Outfit Atlas.mat";
            packed = SaveInPlace(packed, mp);

            // UV0 into the packed atlas
            foreach (var rg in ranges.Where(x => rects.ContainsKey(x.m)))
            {
                RectInt rc = rects[rg.m]; Vector2Int at = place[rg.m];
                for (int i = rg.start; i < rg.start + rg.count; i++)
                    uv0[i] = new Vector2((at.x + uv0[i].x * S - rc.x) / W, (at.y + uv0[i].y * S - rc.y) / W);
            }
            notes.Add("atlas " + W + "x" + W + " from " + fam.Count + " (" + string.Join(", ", fam.Select(m => m.name)) + ")");
            return packed;
        }

        // a PhysBone on each GW2 chain: cloth that swings and settles back (GW2's cloth is stiffer than hair),
        // kept off her legs by the colliders her own skirt's PhysBones use, if she has any
        static void AddPhysBones(GameObject av, List<Transform> roots)
        {
            var skirtColliders = av.GetComponentsInChildren<VRCPhysBone>(true)
                .Where(pb => (pb.rootTransform != null ? pb.rootTransform : pb.transform).name.ToLowerInvariant().Contains("skirt"))
                .SelectMany(pb => pb.colliders).Where(c => c != null).Distinct().ToList();
            foreach (Transform r in roots)
            {
                var pb = Undo.AddComponent<VRCPhysBone>(r.gameObject);
                pb.rootTransform = r;
                pb.integrationType = VRCPhysBoneBase.IntegrationType.Simplified;
                pb.pull = 0.25f; pb.spring = 0.3f; pb.stiffness = 0.2f;
                pb.gravity = 0.25f; pb.gravityFalloff = 0.6f; pb.immobile = 0.5f;
                pb.limitType = VRCPhysBoneBase.LimitType.Angle; pb.maxAngleX = 50;
                pb.radius = 0.02f;
                pb.allowGrabbing = VRCPhysBoneBase.AdvancedBool.False; pb.allowPosing = VRCPhysBoneBase.AdvancedBool.False;
                pb.colliders = new List<VRCPhysBoneColliderBase>(skirtColliders);
            }
        }

        static string Tile(int row, int col) => "_UDIMDiscardRow" + row + "_" + col;

        // The body material's tiles as the pieces are now (on unless switched off): what the FX layers
        // would set, so the Scene view and the avatar's first frame show the skin hidden under the
        // armor too (the layers only run in Play mode and in VRChat).
        static void ApplyDefaults(List<TileDef> tiles, SkinnedMeshRenderer body, Dictionary<string, GameObject> pieces, SkinnedMeshRenderer merged, Dictionary<string, int> pieceNum)
        {
            bool Worn(string p) => pieces.TryGetValue(p, out GameObject g) && g.activeSelf;
            foreach (Material m in body.sharedMaterials.Where(m => m != null && m.HasProperty("_UDIMDiscardRow0_0")).Distinct())
            {
                Undo.RecordObject(m, "GW2 outfit defaults");
                for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m.SetFloat(Tile(r, c), 0);
                foreach (TileDef t in tiles) m.SetFloat(Tile(t.row, t.col), t.pieces.Any(Worn) ? 1 : 0);
                EditorUtility.SetDirty(m);
            }
            // the merged outfit at rest: a piece switched off has its triangles dropped (the layers only run in Play mode)
            if (merged != null && pieceNum != null)
                foreach (Material m in merged.sharedMaterials.Where(m => m != null && m.HasProperty("_OutfitHide1")).Distinct())
                {
                    Undo.RecordObject(m, "GW2 outfit defaults");
                    foreach (var kv in pieceNum) if (m.HasProperty("_OutfitHide" + kv.Value)) m.SetFloat("_OutfitHide" + kv.Value, Worn(kv.Key) ? 0 : 1);
                    EditorUtility.SetDirty(m);
                }
        }

        [MenuItem("Castlemist/Avatar/Update GW2 Outfit Skin Hiding (selected avatar + outfit.json)")]
        public static void RefreshDefaults()
        {
            VRCAvatarDescriptor avatar = Selection.gameObjects.Select(g => g.GetComponent<VRCAvatarDescriptor>()).FirstOrDefault(d => d != null);
            string json = Selection.assetGUIDs.Select(AssetDatabase.GUIDToAssetPath).FirstOrDefault(p => Path.GetFileName(p) == "outfit.json");
            if (avatar == null || json == null) { EditorUtility.DisplayDialog("GW2 outfit", "Select the avatar in the scene AND its outfit.json in the Project window.", "OK"); return; }
            Debug.Log("CASTLEMIST " + Defaults(avatar, json));
        }

        /// Re-sets the body material's discard tiles from which pieces are switched on (after toggling a
        /// piece by hand in the editor); a one-line report.
        public static string Defaults(VRCAvatarDescriptor avatar, string json)
        {
            Outfit o = JsonUtility.FromJson<Outfit>(File.ReadAllText(json));
            SkinnedMeshRenderer body = avatar.GetComponentsInChildren<SkinnedMeshRenderer>(true).FirstOrDefault(r => r.name == o.bodyObject);
            Transform root = avatar.transform.Find(Root);
            if (body == null || root == null) return "gw2 outfit: no body or no " + Root + " on " + avatar.name;
            var pieces = new Dictionary<string, GameObject>();
            foreach (Piece p in o.pieces)
            {
                Transform t = root.Cast<Transform>().FirstOrDefault(c => c.name == p.slot + " - " + p.item);
                if (t != null) pieces[p.@object] = t.gameObject;
            }
            string dir = Path.GetDirectoryName(json).Replace('\\', '/');
            string tilesPath = dir + "/" + MergedDir + "/" + TilesJson;
            if (!File.Exists(tilesPath)) return "gw2 outfit: no " + tilesPath + " (wear the outfit first)";
            var tiles = JsonUtility.FromJson<TileSet>(File.ReadAllText(tilesPath)).tiles.ToList();
            var pieceNum = new Dictionary<string, int>();
            foreach (Piece p in o.pieces) if (pieces.ContainsKey(p.@object)) pieceNum[p.@object] = pieceNum.Count + 1;
            ApplyDefaults(tiles, body, pieces, root.Find(MergedName)?.GetComponent<SkinnedMeshRenderer>(), pieceNum);
            var hidden = tiles.Where(t => t.pieces.Any(w => pieces.TryGetValue(w, out GameObject g) && g.activeSelf)).Select(t => t.name);
            return "gw2 outfit on " + avatar.name + ": tiles hidden " + string.Join(", ", hidden);
        }

        // Poiyomi's ThryEditor ShaderOptimizer (lock = bake the material's shader; unlock = back to the
        // editable one), by reflection: no compile-time Poiyomi dependency. False when it is missing.
        internal static bool ThryLock(Material m, bool locked)
        {
            Type t = AppDomain.CurrentDomain.GetAssemblies().Select(a => a.GetType("Thry.ThryEditor.ShaderOptimizer")).FirstOrDefault(x => x != null);
            var f = t?.GetMethod("SetLockedForAllMaterials", System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Static);
            if (f == null) return false;
            var args = f.GetParameters().Select(p => p.HasDefaultValue ? p.DefaultValue : null).ToArray();
            args[0] = new[] { m };
            args[1] = locked ? 1 : 0;
            try { return f.Invoke(null, args) is bool ok && ok && m.shader.name.Contains("Locked") == locked; }
            catch (Exception e) { Debug.LogWarning("CASTLEMIST gw2 outfit: ThryEditor " + (locked ? "lock" : "unlock") + " failed: " + e.Message); return false; }
        }

        // Castlemist/GW2 materials from materials.json (by material name), in <dir>/Materials.
        static Dictionary<string, Material> BuildMaterials(string dir, List<string> notes)
        {
            var result = new Dictionary<string, Material>();
            string path = dir + "/materials.json";
            if (!File.Exists(path)) { notes.Add("no materials.json"); return result; }
            if (!AssetDatabase.IsValidFolder(dir + "/Materials")) AssetDatabase.CreateFolder(dir, "Materials");
            AssetDatabase.Refresh();
            // materials.json is an object keyed by material name: read it as name / entry pairs
            string text = File.ReadAllText(path);
            foreach (KeyValuePair<string, string> kv in TopLevelObjects(text))
            {
                MatEntry e = JsonUtility.FromJson<MatEntry>(kv.Value);
                string mp = dir + "/Materials/" + kv.Key.Replace(':', '_') + ".mat";
                Material m = AssetDatabase.LoadAssetAtPath<Material>(mp);
                Shader gw2 = Shader.Find("Castlemist/GW2");
                if (gw2 == null) { notes.Add("Castlemist/GW2 shader missing: materials not built"); return result; }
                bool holo = e.holo != null && !string.IsNullOrEmpty(e.holo.scan);
                if (m == null) { m = new Material(gw2); AssetDatabase.CreateAsset(m, mp); }
                else if (m.shader != gw2) m.shader = gw2;
                // dissolve on every piece (animate _DissolveAmount 0 -> 1 to dissolve it)
                m.SetFloat("_UseDissolve", 1);
                if (m.GetTexture("_DissolveTex") == null) m.SetTexture("_DissolveTex", DissolveNoise());
                m.SetFloat("_Cull", e.double_sided ? 0 : 2);
                Texture2D Tex(string f, bool normal, bool linear = false)
                {
                    if (string.IsNullOrEmpty(f)) return null;
                    string tp = dir + "/Textures/" + f;
                    if (AssetImporter.GetAtPath(tp) is TextureImporter ti)
                    {
                        bool dirty = false;
                        if (normal && ti.textureType != TextureImporterType.NormalMap) { ti.textureType = TextureImporterType.NormalMap; dirty = true; }
                        if (linear && ti.sRGBTexture) { ti.sRGBTexture = false; dirty = true; }
                        if (dirty) ti.SaveAndReimport();
                    }
                    return AssetDatabase.LoadAssetAtPath<Texture2D>(tp);
                }
                // The shader's packed map from the fit's metal/roughness (glTF: G roughness, B metal):
                // R metal, G smoothness, B reflection, A specular = GW2's shine (roughness 1 - shine x 0.6)
                Texture2D Packed(string f)
                {
                    if (string.IsNullOrEmpty(f)) return null;
                    string src = dir + "/Textures/" + f, dst = dir + "/Textures/" + Path.GetFileNameWithoutExtension(f) + "_packed.png";
                    if (!File.Exists(src)) return null;
                    if (!File.Exists(dst) || File.GetLastWriteTimeUtc(dst) < File.GetLastWriteTimeUtc(src))
                    {
                        var t = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
                        if (!t.LoadImage(File.ReadAllBytes(src))) { UnityEngine.Object.DestroyImmediate(t); return null; }
                        Color32[] px = t.GetPixels32();
                        for (int i = 0; i < px.Length; i++)
                        {
                            int smooth = 255 - px[i].g;
                            px[i] = new Color32(px[i].b, (byte)smooth, 255, (byte)Mathf.Min(255, smooth * 10 / 6));
                        }
                        t.SetPixels32(px);
                        File.WriteAllBytes(dst, t.EncodeToPNG());
                        UnityEngine.Object.DestroyImmediate(t);
                        AssetDatabase.ImportAsset(dst);
                    }
                    return Tex(Path.GetFileName(dst), false, true);
                }
                if (holo)
                {
                    // GW2 1709900's shader (GW2Core.cginc, holo): unlit, premultiplied, over the scene
                    Holo h = e.holo;
                    m.SetFloat("_UseHolo", 1);
                    m.SetFloat("_Unlit", 1);
                    m.SetTexture("_HoloCloud", Tex(h.cloud, false, true));
                    m.SetTexture("_HoloScan", Tex(h.scan, false));
                    m.SetTexture("_HoloDetail", Tex(h.detail, false, true));
                    m.SetTexture("_HoloHex", Tex(h.hex, false, true));
                    m.SetTexture("_HoloRamp", Tex(h.ramp, false, true));
                    m.SetTexture("_HoloFlow", Tex(h.flow, false, true));
                    Vector4 V(float[] f, float w = 0) => new Vector4(f[0], f[1], f.Length > 2 ? f[2] : 0, f.Length > 3 ? f[3] : w);
                    m.SetVector("_HoloA", V(h.a)); m.SetVector("_HoloB", V(h.b)); m.SetVector("_HoloC", V(h.c));
                    m.SetVector("_HoloD", new Vector4(h.d[0], h.d[1], 39.37f, 0));
                    if (h.color != null && h.color.Length >= 3) m.SetColor("_HoloColor", new Color(h.color[0], h.color[1], h.color[2], 1));
                    Texture2D hn = Tex(e.normal, true);
                    m.SetFloat("_UseNormalMap", hn != null ? 1 : 0);
                    m.SetTexture("_BumpMap", hn);
                    m.SetFloat("_SrcBlend", (float)UnityEngine.Rendering.BlendMode.One);
                    m.SetFloat("_DstBlend", (float)UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha);
                    m.SetFloat("_SrcBlendAlpha", (float)UnityEngine.Rendering.BlendMode.One);
                    m.SetFloat("_DstBlendAlpha", (float)UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha);
                    m.SetFloat("_ZWrite", 0);
                    m.SetOverrideTag("RenderType", "Transparent");
                    m.renderQueue = 3000;
                    EditorUtility.SetDirty(m);
                    result[kv.Key] = m;
                    continue;
                }
                bool blend = e.blend == "BLEND";
                m.SetFloat("_UseHolo", 0);
                // GW2's blended pieces are its glow and effect cards, drawn unlit: lit, Unity's specular and
                // reflections land on their transparent parts too (premultiplied: a white haze)
                m.SetFloat("_Unlit", blend ? 1 : 0);
                m.SetColor("_Color", new Color(e.tint, e.tint, e.tint, 1));   // --tint in the fit, else white
                m.SetTexture("_MainTex", Tex(e.@base, false));
                Texture2D n = Tex(e.normal, true);
                m.SetFloat("_UseNormalMap", n != null ? 1 : 0);
                m.SetTexture("_BumpMap", n);
                // GW2's shine (the diffuse alpha, which the fit wrote as roughness 0.4..1) masks the specular:
                // a flat full specular washed the dyes out grey (the orange chainmail read peach, black read grey)
                Texture2D pk = blend ? null : Packed(e.metal);
                m.SetFloat("_UsePacked", pk != null ? 1 : 0);
                m.SetTexture("_PackedMap", pk);
                m.SetFloat("_PackedMapUV", 0);
                m.SetFloat("_Metallic", pk != null ? 1 : 0); m.SetFloat("_Glossiness", pk != null ? 1 : 0.35f);
                m.SetFloat("_SpecularStrength", pk != null ? 0.5f : 0.3f);
                // GW2's shader dyes (a cape's dyemask and rows; undyed channels in Dye Remover)
                Texture2D dm = e.dye != null ? Tex(e.dye.mask, false, true) : null;
                m.SetFloat("_UseDye", dm != null && e.dye.rows != null && e.dye.rows.Length >= 48 ? 1 : 0);
                m.SetTexture("_DyeMask", dm);
                if (dm != null)
                {
                    m.SetFloat("_DyeMaskUV", e.dye.uv);
                    for (int ch = 0; ch < 4 && e.dye.rows.Length >= 48; ch++)
                        for (int r = 0; r < 3; r++)
                        {
                            int o = ch * 12 + r * 4;
                            m.SetVector("_Dye" + (ch + 1) + "RGB"[r], new Vector4(e.dye.rows[o], e.dye.rows[o + 1], e.dye.rows[o + 2], e.dye.rows[o + 3]));
                        }
                }
                // GW2's glow cards: alpha from the view-angle ramp, the mask and diffade; added to the scene, its
                // colour the dyed base alone (the baked emissive is the undyed base: it tinted the glow red)
                Fade fd = blend && e.fade != null && !string.IsNullOrEmpty(e.fade.ramp) ? e.fade : null;
                Texture2D rampT = fd != null ? Tex(fd.ramp, false, true) : null, maskT = fd != null ? Tex(fd.mask, false, true) : null;
                if (rampT != null) { var ri = AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(rampT)) as TextureImporter; if (ri != null && ri.wrapMode != TextureWrapMode.Clamp) { ri.wrapMode = TextureWrapMode.Clamp; ri.SaveAndReimport(); } }
                m.SetFloat("_UseRamp", rampT != null ? 1 : 0); m.SetTexture("_RampTex", rampT); m.SetFloat("_RampRGBA", 0);
                m.SetFloat("_UseMask", maskT != null ? 1 : 0); m.SetTexture("_MaskTex", maskT);
                m.SetFloat("_MaskUV", fd != null ? fd.mask_uv : 1); m.SetFloat("_MaskChannel", 0);
                m.SetFloat("_AlphaScale", fd != null ? fd.scale : 1);
                // GW2's soft depth fade: the glow only past the links' outlines (needs the camera's depth texture;
                // without one the cards draw whole)
                m.SetFloat("_SoftFade", fd != null && fd.depth > 0 ? 1 : 0);
                if (fd != null && fd.depth > 0) m.SetFloat("_DepDist", fd.depth);
                m.SetFloat("_GammaBlend", fd != null ? 1 : 0);   // GW2 adds its glow in gamma space
                // brighter than GW2's own: its bloom lights the outline up in game (matched to Musa's cape); the colour
                // boosted, not the alpha, which hardened the cards' soft edges into straight lines
                m.SetFloat("_GammaBoost", fd != null ? 20 : 1);
                // front faces only: the cards come in front/back pairs (glowa / glowaback, other UVs) that GW2 culls;
                // drawn double-sided, each pair's wrong side showed as flat slabs with straight edges
                if (fd != null) m.SetFloat("_Cull", 2);
                bool additive = fd != null && fd.additive;
                Texture2D em = fd == null && !string.IsNullOrEmpty(e.emission) && e.emission.Contains("emissive") ? Tex(e.emission, false) : null;
                m.SetFloat("_UseEmission", em != null ? 1 : 0);
                m.SetTexture("_EmissionMap", em);
                m.SetColor("_EmissionColor", Color.white); m.SetFloat("_EmissionStrength", 1);
                bool cutout = !blend && e.alpha_linked;
                m.SetFloat("_AlphaTest", cutout ? 1 : 0); m.SetFloat("_Cutoff", 0.5f);
                m.SetFloat("_AlphaPremultiply", blend ? 1 : 0);
                m.SetFloat("_SrcBlend", (float)UnityEngine.Rendering.BlendMode.One);
                m.SetFloat("_DstBlend", (float)(additive ? UnityEngine.Rendering.BlendMode.One : blend ? UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha : UnityEngine.Rendering.BlendMode.Zero));
                m.SetFloat("_SrcBlendAlpha", (float)UnityEngine.Rendering.BlendMode.One);
                m.SetFloat("_DstBlendAlpha", (float)(blend ? UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha : UnityEngine.Rendering.BlendMode.Zero));
                m.SetFloat("_ZWrite", blend ? 0 : 1);
                m.SetOverrideTag("RenderType", blend ? "Transparent" : cutout ? "TransparentCutout" : "Opaque");
                m.renderQueue = blend ? 3000 : cutout ? 2450 : 2000;
                EditorUtility.SetDirty(m);
                result[kv.Key] = m;
            }
            return result;
        }

        // The dissolve noise shipped with the Castlemist shaders (CastlemistDissolveNoise.png, linear).
        static Texture2D DissolveNoise()
        {
            string p = AssetDatabase.FindAssets("CastlemistDissolveNoise t:Texture2D").Select(AssetDatabase.GUIDToAssetPath).FirstOrDefault();
            if (p == null) return null;
            if (AssetImporter.GetAtPath(p) is TextureImporter ti && ti.sRGBTexture) { ti.sRGBTexture = false; ti.SaveAndReimport(); }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(p);
        }

        // The top-level "key": { ... } pairs of a JSON object (JsonUtility reads no dictionaries).
        static IEnumerable<KeyValuePair<string, string>> TopLevelObjects(string json)
        {
            int i = json.IndexOf('{') + 1;
            while (true)
            {
                int k0 = json.IndexOf('"', i);
                if (k0 < 0) yield break;
                int k1 = json.IndexOf('"', k0 + 1);
                string key = json.Substring(k0 + 1, k1 - k0 - 1);
                int b0 = json.IndexOf('{', k1), depth = 0, j = b0;
                for (; j < json.Length; j++)
                {
                    if (json[j] == '{') depth++;
                    else if (json[j] == '}' && --depth == 0) break;
                }
                yield return new KeyValuePair<string, string>(key, json.Substring(b0, j - b0 + 1));
                i = j + 1;
            }
        }

        // FX layers, parameters and menu; null, or a note.
        static string Toggles(VRCAvatarDescriptor avatar, Outfit o, string dir, SkinnedMeshRenderer body, Dictionary<string, GameObject> pieces,
                              SkinnedMeshRenderer merged, Dictionary<string, int> pieceNum, List<TileDef> tiles, Dictionary<string, GameObject> stowed)
        {
            string note = null;
            var layers = avatar.baseAnimationLayers;
            if (layers == null || layers.Length == 0)   // a descriptor added by script: its inspector has not filled them
                layers = new[] { VRCAvatarDescriptor.AnimLayerType.Base, VRCAvatarDescriptor.AnimLayerType.Additive, VRCAvatarDescriptor.AnimLayerType.Gesture,
                                 VRCAvatarDescriptor.AnimLayerType.Action, VRCAvatarDescriptor.AnimLayerType.FX }
                    .Select(t => new VRCAvatarDescriptor.CustomAnimLayer { type = t, isDefault = true }).ToArray();
            if (avatar.specialAnimationLayers == null || avatar.specialAnimationLayers.Length == 0)
                avatar.specialAnimationLayers = new[] { VRCAvatarDescriptor.AnimLayerType.Sitting, VRCAvatarDescriptor.AnimLayerType.TPose, VRCAvatarDescriptor.AnimLayerType.IKPose }
                    .Select(t => new VRCAvatarDescriptor.CustomAnimLayer { type = t, isDefault = true }).ToArray();
            avatar.baseAnimationLayers = layers;
            int fi = Array.FindIndex(layers, l => l.type == VRCAvatarDescriptor.AnimLayerType.FX);
            if (fi < 0) return "no FX layer slot on the descriptor";
            var fx = layers[fi].animatorController as AnimatorController;
            if (fx == null)
            {
                fx = AnimatorController.CreateAnimatorControllerAtPath(dir + "/" + avatar.name + " FX.controller");
                avatar.customizeAnimationLayers = true;
                layers[fi].isDefault = false; layers[fi].animatorController = fx;
                avatar.baseAnimationLayers = layers;
            }
            var all = fx.layers.SelectMany(l => l.stateMachine.states).Select(s => s.state).ToList();
            bool wd = all.Count > 0 && all.Count(s => s.writeDefaultValues) * 2 > all.Count;
            fx.layers = fx.layers.Where(l => !l.name.StartsWith(PieceLayer) && !l.name.StartsWith(DiscardLayer)).ToArray();
            string animDir = dir + "/Anim";
            if (!AssetDatabase.IsValidFolder(animDir)) AssetDatabase.CreateFolder(dir, "Anim");
            string Param(Piece p) => ParamPrefix + p.slot;
            AnimationClip Clip(string name, Action<AnimationClip> fill)
            {
                string cp = animDir + "/" + name + ".anim";
                var c = AssetDatabase.LoadAssetAtPath<AnimationClip>(cp);
                if (c == null) { c = new AnimationClip(); AssetDatabase.CreateAsset(c, cp); }
                c.ClearCurves(); fill(c); EditorUtility.SetDirty(c);
                return c;
            }
            AnimatorStateMachine Layer(string name)
            {
                var sm = new AnimatorStateMachine { name = name, hideFlags = HideFlags.HideInHierarchy };
                AssetDatabase.AddObjectToAsset(sm, fx);
                fx.AddLayer(new AnimatorControllerLayer { name = name, stateMachine = sm, defaultWeight = 1f });
                return sm;
            }
            AnimatorState State(AnimatorStateMachine sm, string name, Motion m, Vector3 at)
            {
                AnimatorState s = sm.AddState(name, at); s.motion = m; s.writeDefaultValues = wd; return s;
            }
            AnimatorStateTransition T(AnimatorState a, AnimatorState b)
            {
                var t = a.AddTransition(b); t.hasExitTime = false; t.duration = 0; return t;
            }
            string avPath(Transform t) => AnimationUtility.CalculateTransformPath(t, avatar.transform);

            // the GW2 locomotion's water bools (Base controller), if the avatar has them
            var baseAc = avatar.baseAnimationLayers.FirstOrDefault(l => l.type == VRCAvatarDescriptor.AnimLayerType.Base).animatorController as AnimatorController;
            string[] water = baseAc == null ? new string[0] : new[] { "GW2Swim", "GW2Dive" }.Where(w => baseAc.parameters.Any(x => x.name == w && x.type == AnimatorControllerParameterType.Bool)).ToArray();
            foreach (string w in water) if (!fx.parameters.Any(x => x.name == w)) fx.AddParameter(w, AnimatorControllerParameterType.Bool);

            // a layer per piece: its object on or off (merged: its triangles dropped by the shader, _OutfitHide<n>);
            // a stowable piece has a third state, Stowed, that shows its baked copy on the hip instead.
            // Each piece's "worn" and "not worn" as clauses (an OR of ANDs of conditions): the tiles below use them too
            string StowParam(Piece p) => Param(p) + "Stow";
            bool Stows(Piece p) => stowed != null && stowed.ContainsKey(p.@object);
            Piece aquaPiece = o.pieces.FirstOrDefault(x => x.slot == AquaSlot && pieces.ContainsKey(x.@object));
            var worn = new Dictionary<string, List<List<(AnimatorConditionMode m, string prm)>>>();
            var notWorn = new Dictionary<string, List<List<(AnimatorConditionMode m, string prm)>>>();
            List<(AnimatorConditionMode m, string prm)> Clause(params (AnimatorConditionMode m, string prm)[] c) => c.ToList();
            AnimatorStateTransition Cond(AnimatorState a, AnimatorState b, IEnumerable<(AnimatorConditionMode m, string prm)> conds)
            {
                var t = T(a, b);
                foreach (var (m, prm) in conds) t.AddCondition(m, 0, prm);
                return t;
            }
            foreach (Piece p in o.pieces)
            {
                if (!pieces.TryGetValue(p.@object, out GameObject go)) continue;
                string param = Param(p);
                if (!fx.parameters.Any(x => x.name == param)) fx.AddParameter(new AnimatorControllerParameter { name = param, type = AnimatorControllerParameterType.Bool, defaultBool = p.slot != AquaSlot || water.Length > 0 });
                if (Stows(p) && !fx.parameters.Any(x => x.name == StowParam(p))) fx.AddParameter(new AnimatorControllerParameter { name = StowParam(p), type = AnimatorControllerParameterType.Bool, defaultBool = false });
                void Show(AnimationClip c, float v)
                {
                    AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(avPath(go.transform), typeof(GameObject), "m_IsActive"), AnimationCurve.Constant(0, 1f / 60, v));
                    if (merged != null && pieceNum != null && pieceNum.TryGetValue(p.@object, out int n))
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(avPath(merged.transform), typeof(SkinnedMeshRenderer), "material._OutfitHide" + n), AnimationCurve.Constant(0, 1f / 60, 1 - v));
                    if (Stows(p))
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(avPath(stowed[p.@object].transform), typeof(GameObject), "m_IsActive"), AnimationCurve.Constant(0, 1f / 60, 0));
                }
                var on = Clip(p.slot + " On", c => Show(c, 1));
                var off = Clip(p.slot + " Off", c => Show(c, 0));
                var sm = Layer(PieceLayer + p.slot);
                AnimatorState sOn = State(sm, "On", on, new Vector3(300, 0)), sOff = State(sm, "Off", off, new Vector3(300, 80));
                if (p.slot == AquaSlot)
                {
                    // the aquatic helm: underwater only (the GW2 locomotion's swim / dive bools), in the helm's place; without
                    // those bools it is OFF until switched on by hand (2026-11-10: it defaulted on and rendered through the helm)
                    sm.defaultState = sOff;
                    if (water.Length > 0)
                    {
                        foreach (string w in water) Cond(sOff, sOn, Clause((AnimatorConditionMode.If, param), (AnimatorConditionMode.If, w)));
                        Cond(sOn, sOff, Clause((AnimatorConditionMode.IfNot, param)));
                        Cond(sOn, sOff, water.Select(w => (AnimatorConditionMode.IfNot, w)));
                    }
                    else
                    {
                        Cond(sOff, sOn, Clause((AnimatorConditionMode.If, param)));
                        Cond(sOn, sOff, Clause((AnimatorConditionMode.IfNot, param)));
                    }
                    continue;
                }
                // worn: on, not stowed, and (a helm underwater) not swapped for the aquatic one
                bool swaps = water.Length > 0 && p.slot == "Helm" && aquaPiece != null;
                string aq = swaps ? Param(aquaPiece) : null;
                var baseWorn = Clause((AnimatorConditionMode.If, param));
                if (Stows(p)) baseWorn.Add((AnimatorConditionMode.IfNot, StowParam(p)));
                var wornC = new List<List<(AnimatorConditionMode m, string prm)>>();
                if (!swaps) wornC.Add(baseWorn);
                else
                {
                    wornC.Add(baseWorn.Append((AnimatorConditionMode.IfNot, aq)).ToList());
                    foreach (string w in water) wornC.Add(baseWorn.Append((AnimatorConditionMode.IfNot, w)).ToList());
                }
                var offC = new List<List<(AnimatorConditionMode m, string prm)>> { Clause((AnimatorConditionMode.IfNot, param)) };
                if (swaps) foreach (string w in water)
                {
                    var c = Clause((AnimatorConditionMode.If, aq), (AnimatorConditionMode.If, w));
                    if (Stows(p)) c.Add((AnimatorConditionMode.IfNot, StowParam(p)));
                    offC.Add(c);
                }
                var stowC = Stows(p) ? new List<List<(AnimatorConditionMode m, string prm)>> { Clause((AnimatorConditionMode.If, param), (AnimatorConditionMode.If, StowParam(p))) } : null;
                worn[p.@object] = wornC;
                notWorn[p.@object] = offC.Concat(stowC ?? new List<List<(AnimatorConditionMode m, string prm)>>()).ToList();
                sm.defaultState = sOn;
                foreach (var c in offC) Cond(sOn, sOff, c);
                foreach (var c in wornC) Cond(sOff, sOn, c);
                if (Stows(p))
                {
                    var stowedClip = Clip(p.slot + " Stowed", c =>
                    {
                        Show(c, 0);
                        AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(avPath(stowed[p.@object].transform), typeof(GameObject), "m_IsActive"), AnimationCurve.Constant(0, 1f / 60, 1));
                    });
                    var sSt = State(sm, "Stowed", stowedClip, new Vector3(300, 160));
                    foreach (var c in stowC) { Cond(sOn, sSt, c); Cond(sOff, sSt, c); }
                    foreach (var c in wornC) Cond(sSt, sOn, c);
                    Cond(sSt, sOff, Clause((AnimatorConditionMode.IfNot, param)));
                }
            }

            // a layer per discard tile: on while ANY piece of its set is worn, off once none is. (The old region
            // layers' "shown" transition had no condition at all, so Unity never took it: a tile once hidden never
            // came back when the piece came off, 2026-11-10.)
            string bodyPath = avPath(body.transform);
            foreach (TileDef tile in tiles)
            {
                var ps = tile.pieces.Where(w => worn.ContainsKey(w)).ToList();
                if (ps.Count == 0) continue;   // never hidden
                string prop = "material." + Tile(tile.row, tile.col);
                var hid = Clip("Discard " + tile.name + " On", c => AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(bodyPath, typeof(SkinnedMeshRenderer), prop), AnimationCurve.Constant(0, 1f / 60, 1)));
                var shown = Clip("Discard " + tile.name + " Off", c => AnimationUtility.SetEditorCurve(c, EditorCurveBinding.FloatCurve(bodyPath, typeof(SkinnedMeshRenderer), prop), AnimationCurve.Constant(0, 1f / 60, 0)));
                var sm = Layer(DiscardLayer + tile.name);
                AnimatorState eval = State(sm, "Eval", null, new Vector3(300, 0));
                AnimatorState sHid = State(sm, "Hidden", hid, new Vector3(550, -60)), sShown = State(sm, "Shown", shown, new Vector3(550, 60));
                eval.writeDefaultValues = false;
                sm.defaultState = eval;
                foreach (string w in ps) foreach (var c in worn[w]) Cond(eval, sHid, c);
                // shown: every piece of the set not worn -- a transition per combination of their "not worn" clauses
                IEnumerable<List<(AnimatorConditionMode m, string prm)>> combos = new List<List<(AnimatorConditionMode m, string prm)>> { new List<(AnimatorConditionMode m, string prm)>() };
                foreach (string w in ps) combos = combos.SelectMany(c => notWorn[w].Select(cl => c.Concat(cl).ToList())).ToList();
                foreach (var c in combos) Cond(eval, sShown, c);
                foreach (AnimatorState st in new[] { sHid, sShown })
                {
                    var back = st.AddTransition(eval); back.hasExitTime = true; back.exitTime = 0; back.duration = 0;
                }
            }
            EditorUtility.SetDirty(fx);

            // parameters and menu
            if (avatar.expressionParameters == null) note = "no parameter list on the avatar: assign one";
            else
            {
                Undo.RecordObject(avatar.expressionParameters, "Wear GW2 outfit");
                var list = avatar.expressionParameters.parameters?.ToList() ?? new List<VRCExpressionParameters.Parameter>();
                foreach (Piece p in o.pieces.Where(p => pieces.ContainsKey(p.@object)))
                {
                    var have = list.FirstOrDefault(x => x.name == Param(p));
                    if (have == null) { have = new VRCExpressionParameters.Parameter { name = Param(p), valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true, defaultValue = 1 }; list.Add(have); }
                    if (p.slot == AquaSlot) have.defaultValue = water.Length > 0 ? 1 : 0;   // the breather: allowed underwater; nothing without water
                    if (Stows(p) && !list.Any(x => x.name == StowParam(p)))
                        list.Add(new VRCExpressionParameters.Parameter { name = StowParam(p), valueType = VRCExpressionParameters.ValueType.Bool, saved = true, networkSynced = true, defaultValue = 0 });
                }
                avatar.expressionParameters.parameters = list.ToArray();
                EditorUtility.SetDirty(avatar.expressionParameters);
            }
            string menuPath = dir + "/GW2 Outfit Menu.asset";
            var menu = AssetDatabase.LoadAssetAtPath<VRCExpressionsMenu>(menuPath);
            if (menu == null) { menu = ScriptableObject.CreateInstance<VRCExpressionsMenu>(); AssetDatabase.CreateAsset(menu, menuPath); }
            // the pieces (not the breather: underwater's own), then "<slot> on hip" for the stowable ones
            var controls = o.pieces.Where(p => pieces.ContainsKey(p.@object) && p.slot != AquaSlot).Select(p => new VRCExpressionsMenu.Control
            {
                name = p.slot, type = VRCExpressionsMenu.Control.ControlType.Toggle, value = 1,
                parameter = new VRCExpressionsMenu.Control.Parameter { name = Param(p) }
            }).ToList();
            controls.AddRange(o.pieces.Where(p => pieces.ContainsKey(p.@object) && Stows(p)).Select(p => new VRCExpressionsMenu.Control
            {
                name = p.slot + " on hip", type = VRCExpressionsMenu.Control.ControlType.Toggle, value = 1,
                parameter = new VRCExpressionsMenu.Control.Parameter { name = StowParam(p) }
            }));
            if (controls.Count > VRCExpressionsMenu.MAX_CONTROLS) note = (note == null ? "" : note + "; ") + "GW2 Outfit menu: only the first " + VRCExpressionsMenu.MAX_CONTROLS + " of " + controls.Count + " toggles fit";
            menu.controls = controls.Take(VRCExpressionsMenu.MAX_CONTROLS).ToList();
            EditorUtility.SetDirty(menu);
            if (avatar.expressionsMenu != null && !avatar.expressionsMenu.controls.Any(c => c.subMenu == menu))
            {
                if (avatar.expressionsMenu.controls.Count >= VRCExpressionsMenu.MAX_CONTROLS) note = (note == null ? "" : note + "; ") + "root menu full: add GW2 Outfit Menu by hand";
                else
                {
                    Undo.RecordObject(avatar.expressionsMenu, "Wear GW2 outfit");
                    avatar.expressionsMenu.controls.Add(new VRCExpressionsMenu.Control { name = "GW2 Outfit", type = VRCExpressionsMenu.Control.ControlType.SubMenu, subMenu = menu });
                    EditorUtility.SetDirty(avatar.expressionsMenu);
                }
            }
            return note;
        }
    }
}
#endif
