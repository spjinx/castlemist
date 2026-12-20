// castlemist avatar: shrink an avatar's upload (2026-11-09, user: "compress this model so it doesn't take eons to
// upload"). Castlemist > Avatar > Compress Selected Avatar for Upload, with the avatar selected. One pass over what
// the avatar actually references:
//   textures   every texture on its renderers' materials: crunched (DXT/BC crunch, quality CrunchQuality), capped at
//              MaxTexture px (normal / specular / mask maps of the mount at MaxDetail), mip streaming on; textures that
//              live inside .asset files (the dyed particle sprites) are compressed in place (crunched DXT5)
//   meshes     NO mesh compression: an earlier run set Medium on the .asset and FBX meshes and her fingers distorted,
//              the warclaw's skin came through its saddle (user, 2026-11-09); this pass sets Off wherever it finds it.
//              Setting Off does NOT undo it on a .asset mesh: Unity quantises a mesh asset ON DISK when it is saved
//              with compression on (positions / UVs to 16 bits, weights to ~0.07, normals to 8 bits), and the next
//              save with Off writes the degraded data back. The merged meshes had to be regenerated from their FBX
//              sources (GW2Outfits.Wear, GW2Weapons.FromSet, the Nian body from its FBX blocks). Never set it again.
//   animation  the FBX importers of the mount and rider clips: keyframe reduction at Unity's defaults (RotError deg /
//              PosError % / ScaleError %; 1.5 / 3 / 1 let the skin through the saddle). The size win is GW2Mount's
//              Flatten (the sub-millimetre position jitter on every bone: 95 % of the keys)
//   audio      every clip on its AudioSources and in GW2Mount.SoundDir: Vorbis at AudioQuality, compressed in memory
// Idempotent; re-running GW2Mount / the outfit or weapon merges does not undo the importer settings, but a
// regenerated merged mesh needs this run again.
#if CASTLEMIST_VRC_AVATARS
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using VRC.SDK3.Avatars.Components;

namespace Castlemist.Avatar
{
    public static class GW2Compress
    {
        const int MaxTexture = 2048, MaxDetail = 1024, MaxCoarse = 512, CrunchQuality = 50;
        // the mount's low-frequency maps (masks, specular, emission, distortion) go to MaxCoarse
        static readonly string[] CoarseHints = { "mask", "dyemask", "specular", "Emission", "EmissionMap", "Distortion", "perturb", "Packed" };
        // weapons are hand-sized props: every map at MaxWeapon
        const int MaxWeapon = 512;
        // the merged outfit atlas (user, 2026-11-09: "soften outfit", keep the body / hair map)
        const int MaxOutfitAtlas = 1024;
        // Unity's defaults (2026-11-09: 1.5 deg / 3 % let the warclaw's skin through its saddle; GW2Mount's Flatten
        // already drops the sub-millimetre position jitter, so the defaults are small enough)
        const float RotError = 0.5f, PosError = 0.5f, ScaleError = 0.5f, AudioQuality = 0.4f;
        static readonly string[] DetailHints = { "Normal", "Packed", "GlowColor", "BaseColor" };
#if CASTLEMIST_VRCFURY
        // The owner's warclaw clips and sounds (GW2Mount, which needs VRCFury). Skipped when those files are not there.
        static readonly string[] AnimFbx = { GW2Mount.MountFbx, GW2Mount.RiderFbx };
        const string MountFbx = GW2Mount.MountFbx, MountSoundDir = GW2Mount.SoundDir;
#else
        // 2026-12-19: without VRCFury GW2Mount does not compile, so there are no mount files to compress.
        static readonly string[] AnimFbx = new string[0];
        const string MountFbx = null, MountSoundDir = null;
#endif

        [MenuItem("Castlemist/Avatar/Compress Selected Avatar for Upload")]
        static void CompressSelected()
        {
            var avatar = Selection.activeGameObject ? Selection.activeGameObject.GetComponentInParent<VRCAvatarDescriptor>(true) : null;
            if (avatar == null) { EditorUtility.DisplayDialog("Compress Avatar", "Select an avatar (VRC Avatar Descriptor) in the scene.", "OK"); return; }
            Debug.Log(Compress(avatar));
        }

        public static string Compress(VRCAvatarDescriptor avatar)
        {
            var notes = new List<string>();
            int texImp = 0, texInPlace = 0, meshAssets = 0, meshFbx = 0, audio = 0, anim = 0, deduped = 0;
            long texBefore = 0, texAfter = 0;
            AssetDatabase.StartAssetEditing();
            try
            {
              try {
                // ---- textures
                var textures = new HashSet<Texture>();
                foreach (var r in avatar.GetComponentsInChildren<Renderer>(true))
                    foreach (var m in r.sharedMaterials)
                    {
                        if (m == null || m.shader == null) continue;
                        int n = ShaderUtil.GetPropertyCount(m.shader);
                        for (int i = 0; i < n; i++)
                            if (ShaderUtil.GetPropertyType(m.shader, i) == ShaderUtil.ShaderPropertyType.TexEnv)
                            { var t = m.GetTexture(ShaderUtil.GetPropertyName(m.shader, i)); if (t != null) textures.Add(t); }
                    }
                // identical texture FILES (the GW2 exporter wrote the six fur materials' maps six times, 2026-11-09): every
                // material slot is pointed at one of them, keyed by the bytes + import type, so the GPU loads it once
                {
                    var canon = new Dictionary<string, Texture>(); var alias = new Dictionary<Texture, Texture>();
                    foreach (var t in textures)
                    {
                        string path = AssetDatabase.GetAssetPath(t);
                        if (string.IsNullOrEmpty(path) || !(AssetImporter.GetAtPath(path) is TextureImporter ti) || !System.IO.File.Exists(path)) continue;
                        string key;
                        using (var sha = System.Security.Cryptography.SHA1.Create()) key = System.BitConverter.ToString(sha.ComputeHash(System.IO.File.ReadAllBytes(path))) + "|" + ti.textureType + "|" + ti.sRGBTexture + "|" + ti.alphaIsTransparency;
                        if (canon.TryGetValue(key, out var first)) { if (first != t) alias[t] = first; } else canon[key] = t;
                    }
                    if (alias.Count > 0)
                        foreach (var r in avatar.GetComponentsInChildren<Renderer>(true))
                            foreach (var m in r.sharedMaterials)
                            {
                                if (m == null || m.shader == null) continue;
                                int n = ShaderUtil.GetPropertyCount(m.shader); bool dirty = false;
                                for (int i = 0; i < n; i++)
                                {
                                    if (ShaderUtil.GetPropertyType(m.shader, i) != ShaderUtil.ShaderPropertyType.TexEnv) continue;
                                    string prop = ShaderUtil.GetPropertyName(m.shader, i); var t = m.GetTexture(prop);
                                    if (t != null && alias.TryGetValue(t, out var to)) { m.SetTexture(prop, to); dirty = true; deduped++; }
                                }
                                if (dirty) EditorUtility.SetDirty(m);
                            }
                    foreach (var kv in alias) textures.Remove(kv.Key);
                }
                foreach (var t in textures)
                {
                    texBefore += UnityEngine.Profiling.Profiler.GetRuntimeMemorySizeLong(t);
                    string path = AssetDatabase.GetAssetPath(t);
                    if (string.IsNullOrEmpty(path) || path.StartsWith("Resources/") || path.StartsWith("Library/")) continue;
                    if (AssetImporter.GetAtPath(path) is TextureImporter ti)
                    {
                        string fn = System.IO.Path.GetFileNameWithoutExtension(path); bool mountTex = path.Contains("CastlemistMounts");
                        string kind = fn.Contains(" - ") ? fn.Substring(fn.LastIndexOf(" - ") + 3) : fn;
                        int cap = path.Contains("CastlemistWeapons") ? MaxWeapon : fn.StartsWith("GW2 Outfit Atlas") ? MaxOutfitAtlas
                                : mountTex && CoarseHints.Contains(kind) ? MaxCoarse : mountTex && DetailHints.Contains(kind) ? MaxDetail : MaxTexture;
                        int max = Mathf.Min(ti.maxTextureSize, cap);
                        bool changed = false;
                        if (ti.maxTextureSize != max) { ti.maxTextureSize = max; changed = true; }
                        // CastlemistPostprocessor raises castlemist textures back to their source size unless marked capped
                        if (max < Mathf.Max(t.width, t.height) && (ti.userData == null || !ti.userData.Contains("castlemist-cap"))) { ti.userData = (ti.userData ?? "") + " castlemist-cap"; changed = true; }
                        if (!ti.crunchedCompression) { ti.crunchedCompression = true; changed = true; }
                        if (ti.compressionQuality != CrunchQuality) { ti.compressionQuality = CrunchQuality; changed = true; }
                        if (ti.textureCompression == TextureImporterCompression.Uncompressed) { ti.textureCompression = TextureImporterCompression.Compressed; changed = true; }
                        if (ti.mipmapEnabled && !ti.streamingMipmaps) { ti.streamingMipmaps = true; changed = true; }
                        // a platform override (Standalone) would win over the defaults: fold it in
                        var ps = ti.GetPlatformTextureSettings("Standalone");
                        if (ps.overridden) { ps.maxTextureSize = Mathf.Min(ps.maxTextureSize, max); ps.crunchedCompression = true; ps.compressionQuality = CrunchQuality; ti.SetPlatformTextureSettings(ps); changed = true; }
                        if (changed) { ti.SaveAndReimport(); texImp++; }
                    }
                    else if (t is Texture2D t2 && !path.EndsWith(".png") && !path.EndsWith(".tga") && !path.EndsWith(".jpg"))
                    {
                        // a texture inside an .asset (dyed particle sprites): compressed in place
                        if (!UnityEngine.Experimental.Rendering.GraphicsFormatUtility.IsCompressedFormat(t2.graphicsFormat))
                        {
                            try { EditorUtility.CompressTexture(t2, TextureFormat.DXT5Crunched, CrunchQuality); EditorUtility.SetDirty(t2); texInPlace++; }
                            catch (System.Exception e) { notes.Add("could not compress " + t2.name + ": " + e.Message); }
                        }
                    }
                }
              } catch (System.Exception e) { notes.Add("textures: " + e.Message); }
              try {
                // ---- meshes
                var meshes = new HashSet<Mesh>();
                foreach (var r in avatar.GetComponentsInChildren<Renderer>(true))
                {
                    Mesh me = null;
                    if (r is SkinnedMeshRenderer s) me = s.sharedMesh;
                    else if (r.TryGetComponent<MeshFilter>(out var mf)) me = mf.sharedMesh;   // (GetComponent on a trail / particle renderer logs an error)
                    if (me != null) meshes.Add(me);
                }
                var fbxDone = new HashSet<string>();
                foreach (var me in meshes)
                {
                    string path = AssetDatabase.GetAssetPath(me);
                    if (string.IsNullOrEmpty(path) || path.StartsWith("Library/")) continue;
                    // NO mesh compression (2026-11-09, user: with Medium her fingers distorted and the warclaw's skin poked
                    // through its saddle -- it quantises positions and normals); this puts back Off wherever a run set it
                    if (AssetImporter.GetAtPath(path) is ModelImporter mi)
                    {
                        if (fbxDone.Add(path) && mi.meshCompression != ModelImporterMeshCompression.Off) { mi.meshCompression = ModelImporterMeshCompression.Off; mi.SaveAndReimport(); meshFbx++; }
                    }
                    else if (path.EndsWith(".asset") && MeshUtility.GetMeshCompression(me) != ModelImporterMeshCompression.Off)
                    { MeshUtility.SetMeshCompression(me, ModelImporterMeshCompression.Off); EditorUtility.SetDirty(me); meshAssets++; }
                }
              } catch (System.Exception e) { notes.Add("meshes: " + e.Message); }
              try {
                // ---- animation import (the mount's and rider's clips)
                foreach (var fbx in AnimFbx)
                {
                    if (!(AssetImporter.GetAtPath(fbx) is ModelImporter mi)) continue;
                    bool changed = false;
                    if (mi.animationCompression != ModelImporterAnimationCompression.KeyframeReduction) { mi.animationCompression = ModelImporterAnimationCompression.KeyframeReduction; changed = true; }
                    if (mi.animationRotationError != RotError) { mi.animationRotationError = RotError; changed = true; }
                    if (mi.animationPositionError != PosError) { mi.animationPositionError = PosError; changed = true; }
                    if (mi.animationScaleError != ScaleError) { mi.animationScaleError = ScaleError; changed = true; }
                    // the project's DreadScripts post-processor turns any reimported FBX with Armature bones Humanoid; the mount
                    // must stay GENERIC (its clips are bone clips -- Humanoid turned them into 134 muscle curves, 2026-11-09)
                    bool generic = fbx == MountFbx;
                    if (generic && mi.animationType != ModelImporterAnimationType.Generic) { mi.animationType = ModelImporterAnimationType.Generic; changed = true; }
                    if (changed) { mi.SaveAndReimport(); anim++; }
                    if (generic && mi.animationType != ModelImporterAnimationType.Generic) { mi.animationType = ModelImporterAnimationType.Generic; mi.SaveAndReimport(); notes.Add("mount FBX set back to Generic after the reimport"); }
                }
              } catch (System.Exception e) { notes.Add("animation: " + e.Message); }
              try {
                // ---- audio
                var clips = new HashSet<string>();
                foreach (var au in avatar.GetComponentsInChildren<AudioSource>(true)) if (au.clip) clips.Add(AssetDatabase.GetAssetPath(au.clip));
                if (MountSoundDir != null && AssetDatabase.IsValidFolder(MountSoundDir))
                    foreach (var g in AssetDatabase.FindAssets("t:AudioClip", new[] { MountSoundDir })) clips.Add(AssetDatabase.GUIDToAssetPath(g));
                foreach (var path in clips.Where(p => !string.IsNullOrEmpty(p)))
                {
                    if (!(AssetImporter.GetAtPath(path) is AudioImporter ai)) continue;
                    var ss = ai.defaultSampleSettings;
                    if (ss.compressionFormat == AudioCompressionFormat.Vorbis && Mathf.Abs(ss.quality - AudioQuality) < 0.01f && ss.loadType == AudioClipLoadType.CompressedInMemory) continue;
                    ss.compressionFormat = AudioCompressionFormat.Vorbis; ss.quality = AudioQuality; ss.loadType = AudioClipLoadType.CompressedInMemory;
                    ai.defaultSampleSettings = ss; ai.SaveAndReimport(); audio++;
                }
              } catch (System.Exception e) { notes.Add("audio: " + e.Message); }
            }
            finally { AssetDatabase.StopAssetEditing(); }
            AssetDatabase.SaveAssets();
            AssetDatabase.Refresh();
            foreach (var r in avatar.GetComponentsInChildren<Renderer>(true))
                foreach (var m in r.sharedMaterials)
                {
                    if (m == null || m.shader == null) continue;
                    int n = ShaderUtil.GetPropertyCount(m.shader);
                    for (int i = 0; i < n; i++)
                        if (ShaderUtil.GetPropertyType(m.shader, i) == ShaderUtil.ShaderPropertyType.TexEnv)
                        { var t = m.GetTexture(ShaderUtil.GetPropertyName(m.shader, i)); if (t != null) texAfter += UnityEngine.Profiling.Profiler.GetRuntimeMemorySizeLong(t); }
                }
            return "Compress " + avatar.name + ": " + deduped + " material slots pointed at a shared duplicate texture, " + texImp + " textures reimported crunched, " + texInPlace + " compressed in place (texture memory " + (texBefore >> 20) + " -> ~" + (texAfter >> 20) + " MB, counted per material slot); "
                 + meshAssets + " mesh assets + " + meshFbx + " FBX set back to mesh compression Off; " + anim + " clip FBX set to keyframe reduction " + RotError + " deg / " + PosError + " % / " + ScaleError + " %; "
                 + audio + " audio clips to Vorbis " + (AudioQuality * 100) + " %" + (notes.Count > 0 ? "; " + string.Join("; ", notes) : "");
        }
    }
}
#endif
