#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEngine;
using UnityEngine.SceneManagement;
using UdonSharpEditor;
using VRC.SDKBase.Editor.BuildPipeline;
using Castlemist;

// Pre-initialize only the exported scene. The editable map stays fully visible for authoring/bakes.
public class GuildstoneStreamingBuildBootstrap : IVRCSDKBuildRequestedCallback, IProcessSceneWithReport
{
    static readonly HashSet<int> authoringScenes = new HashSet<int>();
    static bool requested;
    public int callbackOrder { get { return -9000; } }

    public bool OnBuildRequested(VRCSDKRequestedBuildType type)
    {
        requested = type == VRCSDKRequestedBuildType.Scene &&
            Application.dataPath == "C:/UnityProjects/2019WorldUDON-Migrated/Assets" &&
            SceneManager.GetActiveScene().path == "Assets/Guildstone.unity";
        authoringScenes.Clear();
        if (requested)
            for (int i = 0; i < SceneManager.sceneCount; ++i)
                if (SceneManager.GetSceneAt(i).isLoaded) authoringScenes.Add(SceneManager.GetSceneAt(i).handle);
        return true;
    }

    public void OnProcessScene(Scene scene, BuildReport report)
    {
        if (!requested || EditorApplication.isPlayingOrWillChangePlaymode) return;
        if (authoringScenes.Contains(scene.handle))
            throw new BuildFailedException("Guildstone streaming: refusing to modify the editable scene.");
        ApplyToBuildScene(scene);
    }

    public static string ApplyToBuildScene(Scene scene)
    {
        var roots = scene.GetRootGameObjects();
        var descriptor = roots.SelectMany(g => g.GetComponentsInChildren<VRC.SDK3.Components.VRCSceneDescriptor>(true)).FirstOrDefault();
        if (descriptor == null) throw new BuildFailedException("Guildstone streaming: missing scene descriptor.");
        Vector3[] spawns = descriptor.spawns != null && descriptor.spawns.Any(t => t != null)
            ? descriptor.spawns.Where(t => t != null).Select(t => t.position).ToArray()
            : new[] { descriptor.transform.position };
        int dormantLods = 0;
        foreach (var group in roots.SelectMany(g => g.GetComponentsInChildren<LODGroup>(true)))
        {
            if (!group.enabled || group.GetComponentInParent<Animator>(true) != null || group.GetComponentInParent<Animation>(true) != null || group.GetComponentInParent<VRC.Udon.UdonBehaviour>(true) != null) continue;
            var members = group.GetLODs().SelectMany(l => l.renderers).Where(r => r != null).ToArray();
            if (members.Length > 0 && members.All(r => !r.enabled)) { group.enabled = false; dormantLods++; }
        }
        var switchers = roots.SelectMany(g => g.GetComponentsInChildren<GW2CellSwitcher>(true)).ToArray();
        // The menu applies these same defaults at runtime. Serialize matching startup rings.
        foreach (var view in roots.SelectMany(g => g.GetComponentsInChildren<GW2ViewDistance>(true)))
            if (view.enabled && view.gameObject.activeInHierarchy && view.propsOnly && view.cellSwitchers != null)
                foreach (var c in view.cellSwitchers)
                    if (c != null) { c.nearDistance = Mathf.Max(c.minNear, view.detailDefault); c.farDistance = view.propsDefault; }

        var owned = new HashSet<Renderer>();
        foreach (var c in switchers)
        {
            int n = c.proxies != null ? c.proxies.Length : 0;
            if (n == 0 || c.rectMin == null || c.rectMax == null || c.cellStart == null || c.renderers == null ||
                c.rectMin.Length != n || c.rectMax.Length != n || c.cellStart.Length != n + 1 ||
                c.cellStart[0] != 0 || c.cellStart[n] != c.renderers.Length)
                throw new BuildFailedException("Guildstone streaming: malformed renderer bindings on " + c.name);
            if (c.detailRootStart != null && (c.detailRoots == null || c.detailRootStart.Length != n + 1 || c.detailRootStart[0] != 0 || c.detailRootStart[n] != c.detailRoots.Length))
                throw new BuildFailedException("Guildstone streaming: malformed LOD bindings on " + c.name);
            if (c.animStart != null && (c.animators == null || c.animStart.Length != n + 1 || c.animStart[n] != c.animators.Length))
                throw new BuildFailedException("Guildstone streaming: malformed animator bindings on " + c.name);
            if (c.particleStart != null && (c.particles == null || c.particleStart.Length != n + 1 || c.particleStart[n] != c.particles.Length))
                throw new BuildFailedException("Guildstone streaming: malformed particle bindings on " + c.name);
            for (int i = 0; i < n; ++i)
                if (c.cellStart[i] > c.cellStart[i + 1] ||
                    (c.detailRootStart != null && c.detailRootStart[i] > c.detailRootStart[i + 1]) ||
                    (c.animStart != null && c.animStart[i] > c.animStart[i + 1]) ||
                    (c.particleStart != null && c.particleStart[i] > c.particleStart[i + 1]))
                    throw new BuildFailedException("Guildstone streaming: unsorted bindings on " + c.name);
            foreach (var r in c.renderers)
                if (r != null && !owned.Add(r)) throw new BuildFailedException("Guildstone streaming: renderer has multiple cell owners: " + r.name);
        }

        int disabled = 0, real = 0, proxy = 0, hidden = 0;
        foreach (var c in switchers)
        {
            c.builtDetailRootActive = c.detailRoots != null ? c.detailRoots.Select(g => g != null && g.activeSelf).ToArray() : new bool[0];
            c.builtCellStates = new int[c.proxies.Length];
            c.builtRendererEnabled = c.renderers.Select(r => r != null && r.enabled).ToArray();
            c.builtAnimatorEnabled = c.animators != null ? c.animators.Select(a => a != null && a.enabled).ToArray() : new bool[0];
            c.builtParticleActive = c.particles != null ? c.particles.Select(p => p != null && p.activeSelf).ToArray() : new bool[0];
            c.builtParticlesOn = c.particlesOn;
            for (int i = 0; i < c.proxies.Length; ++i)
            {
                float distance2 = float.PositiveInfinity;
                foreach (Vector3 p in spawns)
                {
                    float dx = Mathf.Max(0, Mathf.Max(c.rectMin[i].x - p.x, p.x - c.rectMax[i].x));
                    float dz = Mathf.Max(0, Mathf.Max(c.rectMin[i].y - p.z, p.z - c.rectMax[i].y));
                    distance2 = Mathf.Min(distance2, dx * dx + dz * dz);
                }
                float near = Mathf.Max(0, c.nearDistance + c.margin), far = Mathf.Max(0, c.farDistance + c.margin);
                int state = !c.proxiesOn ? 0 : (c.farDistance > 0 && distance2 > far * far ? 2 : (distance2 < near * near ? 0 : 1));
                c.builtCellStates[i] = state;
                if (state == 0) real++; else if (state == 1) proxy++; else hidden++;
                for (int k = c.cellStart[i]; k < c.cellStart[i + 1]; ++k)
                    if (c.renderers[k] != null && state != 0) { if (c.renderers[k].enabled) disabled++; c.renderers[k].enabled = false; }
                if (c.detailRootStart != null)
                    for (int k = c.detailRootStart[i]; k < c.detailRootStart[i + 1]; k++)
                        if (c.detailRoots[k] != null && state != 0) c.detailRoots[k].SetActive(false);
                if (c.animStart != null)
                    for (int k = c.animStart[i]; k < c.animStart[i + 1]; ++k)
                        if (c.animators[k] != null && state != 0) c.animators[k].enabled = false;
                if (c.particleStart != null)
                    for (int k = c.particleStart[i]; k < c.particleStart[i + 1]; ++k)
                        if (c.particles[k] != null && (state != 0 || !c.particlesOn)) c.particles[k].SetActive(false);
                if (c.proxies[i] != null) c.proxies[i].SetActive(state == 1);
            }
            UdonSharpEditorUtility.CopyProxyToUdon(c);
        }
        int budgetHidden = 0;
        foreach (var budget in roots.SelectMany(g => g.GetComponentsInChildren<GW2EffectBudget>(true)))
        {
            if (!budget.enabled || !budget.gameObject.activeInHierarchy || budget.targets == null) continue;
            budget.builtAuthoredOff = budget.targets.Select(r => r != null && r.forceRenderingOff).ToArray();
            budget.builtCulled = new bool[budget.targets.Length];
            for (int i = 0; i < budget.targets.Length; i++)
            {
                var renderer = budget.targets[i]; if (renderer == null || budget.builtAuthoredOff[i]) continue;
                float edge = Mathf.Max(0f, budget.distance + budget.hysteresis);
                bool hide = spawns.All(p => renderer.bounds.SqrDistance(p) > edge * edge);
                budget.builtCulled[i] = hide; renderer.forceRenderingOff = hide; if (hide) budgetHidden++;
            }
            UdonSharpEditorUtility.CopyProxyToUdon(budget);
        }
        int lamps = 0;
        foreach (var stream in roots.SelectMany(g => g.GetComponentsInChildren<GW2Streamer>(true)))
        {
            if (stream.items == null || stream.cellStart == null || stream.cellItems == null || stream.cellsX <= 0 || stream.cellsZ <= 0 || stream.cellSize <= 0 ||
                stream.cellStart.Length != stream.cellsX * stream.cellsZ + 1 || stream.cellStart[0] != 0 || stream.cellStart[stream.cellStart.Length - 1] != stream.cellItems.Length)
                throw new BuildFailedException("Guildstone streaming: malformed lamp grid on " + stream.name);
            if (stream.cellItems.Any(i => i < 0 || i >= stream.items.Length))
                throw new BuildFailedException("Guildstone streaming: lamp grid contains an invalid item index on " + stream.name);
            for (int i = 0; i + 1 < stream.cellStart.Length; i++)
                if (stream.cellStart[i] > stream.cellStart[i + 1]) throw new BuildFailedException("Guildstone streaming: lamp grid is not ordered.");
            int x = Mathf.Clamp(Mathf.FloorToInt((spawns[0].x - stream.origin.x) / stream.cellSize), 0, stream.cellsX - 1);
            int z = Mathf.Clamp(Mathf.FloorToInt((spawns[0].z - stream.origin.y) / stream.cellSize), 0, stream.cellsZ - 1);
            int cell = x + z * stream.cellsX;
            var active = new bool[stream.items.Length];
            if (stream.itemsOn)
                for (int k = stream.cellStart[cell]; k < stream.cellStart[cell + 1]; k++) active[stream.cellItems[k]] = true;
            for (int i = 0; i < stream.items.Length; i++)
                if (stream.items[i] != null) { stream.items[i].SetActive(active[i]); if (active[i]) lamps++; }
            stream.builtCell = cell;
            stream.hasBuiltVisibility = true;
            UdonSharpEditorUtility.CopyProxyToUdon(stream);
        }
        string result = "Guildstone startup visibility: " + disabled + " distant detailed renderers hidden before frame one; " +
            real + " real / " + proxy + " proxy / " + hidden + " hidden cells; " + spawns.Length + " spawn(s).";
        result += " " + lamps + " spawn lamps initialized without an off/on registry burst.";
        result += " " + dormantLods + " unused source LOD groups disabled; " + budgetHidden + " out-of-range animated/effect renderers hidden.";
        SessionState.SetString("Guildstone.StreamingBuild.Last", result);
        Debug.Log(result);
        return result;
    }
}
#endif
