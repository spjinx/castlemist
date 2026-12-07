// HazeCopy (2026-10-25): the GW2 Haze material's values onto a material that fogs itself
// (Shaders/GW2HazeFog.cginc: Castlemist/GW2 Water and Castlemist/GW2 Distort, drawn after the haze
// volume, which does not fog them). Apply(mapRoot, ...) does every such material under the map root.
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Castlemist
{
    public static class HazeCopy
    {
        /// The haze volume's material of map @p mapFileId in export folder @p root, or null.
        public static Material HazeOf(string root, long mapFileId)
        {
            return AssetDatabase.LoadAssetAtPath<Material>(root + "/GW2_" + mapFileId + "_Haze.mat");
        }

        /// @p haze's values onto @p m (_UseHaze 0 when @p haze is null). False when @p m cannot fog itself.
        public static bool CopyTo(Material m, Material haze)
        {
            if (m == null || !m.HasProperty("_UseHaze")) return false;
            m.SetFloat("_UseHaze", haze != null ? 1f : 0f);
            if (haze != null)
            {
                foreach (string c in new[] { "_HazeNear", "_HazeFar", "_HazeHeight" }) m.SetColor(c, haze.GetColor(c));
                m.SetVector("_HazeDistRange", haze.GetVector("_DistRange"));
                m.SetVector("_HazeHeightRange", haze.GetVector("_HeightRange"));
                m.SetFloat("_HazeDepthCue", haze.GetFloat("_DepthCue"));
                m.SetFloat("_HazeNearFade", haze.HasProperty("_NearFade") ? haze.GetFloat("_NearFade") : 0f);
                m.SetFloat("_HazeMapOriginY", haze.GetFloat("_MapOriginY"));
                m.SetFloat("_HazeUnityScale", haze.GetFloat("_UnityScale"));
                m.SetFloat("_HazeAmount", haze.HasProperty("_Amount") ? haze.GetFloat("_Amount") : 1f);
            }
            EditorUtility.SetDirty(m);
            return true;
        }

        // ---- Haze Near Fade (2026-11-20) ----------------------------------------------------------------------
        // The user on Janthir Syntri: the haze at water level was dense near the camera; it should show from afar and
        // rarely close by. GW2's formula (GW2 Haze.shader header) starts the distance haze at distRange.x but ramps the
        // height haze from the camera (min(dist x depthCue, 1)). _NearFade 1 starts that ramp at distRange.x too:
        // castlemist's choice, UNPROVEN (no data field says so; GW2's own VSCalculateFog does not), so it is off by
        // default and these menus set it in place on the open scene's GW2 Haze materials (the map's and the zones'; the
        // underwater haze is left alone) and copy it to the self-fogging water / glass. A reimport keeps it (the importer
        // reuses the haze material asset and does not touch _NearFade).

        [MenuItem("Castlemist/Haze Near Fade On (in place)")]
        static void NearFadeOn() { Debug.Log("CASTLEMIST " + SetNearFade(true)); }

        [MenuItem("Castlemist/Haze Near Fade Off (in place)")]
        static void NearFadeOff() { Debug.Log("CASTLEMIST " + SetNearFade(false)); }

        /// _NearFade on every GW2 Haze material of the open scene but the underwater one, then HazeCopy onto the water.
        public static string SetNearFade(bool on)
        {
            var done = new HashSet<Material>();
            int copied = 0;
            foreach (Renderer r in Object.FindObjectsByType<Renderer>(FindObjectsInactive.Include, FindObjectsSortMode.None))
            {
                Material m = r.sharedMaterial;
                if (m == null || m.shader == null || m.shader.name != "Castlemist/GW2 Haze" || !m.HasProperty("_NearFade")) continue;
                if (r.name == "GW2 Underwater Haze") continue;   // its own look (Underwater.cs), d0 = 0 anyway
                if (done.Add(m)) { m.SetFloat("_NearFade", on ? 1f : 0f); EditorUtility.SetDirty(m); }
                // the map's haze (under its map root) feeds the water and glass under that root
                if (r.name == "GW2 Haze" && r.transform.parent != null) copied += Apply(r.transform.parent.gameObject, m).Count;
            }
            if (done.Count == 0) return "haze near fade: no Castlemist/GW2 Haze material in the open scene";
            AssetDatabase.SaveAssets();
            return "haze near fade " + (on ? "on" : "off") + ": " + done.Count + " haze material(s), " + copied +
                   " self-fogging material(s) updated (no scene change; UNPROVEN deviation from GW2's height haze ramp)";
        }

        /// Every self-fogging material the renderers under @p mapRoot use; returns them.
        public static List<Material> Apply(GameObject mapRoot, Material haze)
        {
            var done = new HashSet<Material>();
            foreach (Renderer r in mapRoot.GetComponentsInChildren<Renderer>(true))
                foreach (Material m in r.sharedMaterials)
                    if (m != null && !done.Contains(m) && m.HasProperty("_UseHaze") && CopyTo(m, haze)) done.Add(m);
            return new List<Material>(done);
        }
    }
}
