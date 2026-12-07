#if UNITY_EDITOR
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEditor;
using System.Collections;
using System.Collections.Generic;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using VRC.SDKBase.Editor.BuildPipeline;
using JBooth.MicroSplat;

public class MicroSplatFix : Editor {
#if __MICROSPLAT__
    static readonly HashSet<int> authoringScenes = new HashSet<int>();
    static bool worldBuildRequested;
    [InitializeOnLoadMethod]
    static void Initialize() {
        EditorSceneManager.sceneOpened += OnEditorSceneManagerSceneOpened;
    }

    static void OnEditorSceneManagerSceneOpened(Scene scene, OpenSceneMode mode) {
        EditorCoroutine.Start(ApplyTerrainStorage());
    }

    public static IEnumerator ApplyTerrainStorage() {
        yield return new WaitForSeconds(0.5f);
        MicroSplatStorage[] terrainStorage = FindObjectsOfType<MicroSplatStorage>();

        foreach (MicroSplatStorage clone in terrainStorage) {
            if (clone.originalGameObject == null) continue;
            Terrain terrain = clone.originalGameObject.GetComponent<Terrain>();
            if (terrain == null) continue;
            MicroSplatTerrain storageTerrain = clone.originalGameObject.GetComponent<MicroSplatTerrain>();
            if (storageTerrain == null) storageTerrain = clone.originalGameObject.AddComponent<MicroSplatTerrain>();
            if (!string.IsNullOrEmpty(clone.serializedTerrain))
                EditorJsonUtility.FromJsonOverwrite(clone.serializedTerrain, storageTerrain);

            storageTerrain.terrain = terrain;
            storageTerrain.templateMaterial = clone.material;
            storageTerrain.enabled = true;
            storageTerrain.Sync();
            if (clone.hasBasemapDistance) terrain.basemapDistance = clone.basemapDistance;

            // Old versions added a broken MicroSplatTerrain to the storage object. Give its
            // Cleanup a valid reference before removing it, then restore the real terrain state.
            MicroSplatTerrain legacy = clone.GetComponent<MicroSplatTerrain>();
            float distance = terrain.basemapDistance;
            Material current = terrain.materialTemplate;
            if (legacy != null) legacy.terrain = terrain;
            try { DestroyImmediate(clone.gameObject); }
            finally { terrain.basemapDistance = distance; terrain.materialTemplate = current; }
        }
    }

    class BuildRequested : IVRCSDKBuildRequestedCallback {
        public int callbackOrder { get { return 0; } }

        public bool OnBuildRequested(VRCSDKRequestedBuildType type) {
            if (type != VRCSDKRequestedBuildType.Scene) return true;
            // Capture the editable scenes so the scene processor can refuse to modify them.
            authoringScenes.Clear();
            for (int i = 0; i < SceneManager.sceneCount; ++i) {
                Scene scene = SceneManager.GetSceneAt(i);
                if (scene.isLoaded) authoringScenes.Add(scene.handle);
            }
            worldBuildRequested = true;
            return true;
        }
    }

    class TerrainBuildProcessor : IProcessSceneWithReport {
        // Prepare materials before the SDK strips unsupported components from the build copy.
        public int callbackOrder { get { return -10000; } }
        public void OnProcessScene(Scene scene, BuildReport report) {
            if (!worldBuildRequested || EditorApplication.isPlayingOrWillChangePlaymode) return;
            if (authoringScenes.Contains(scene.handle))
                throw new BuildFailedException("MicroSplat: refusing to process an editable scene instead of the build copy.");
            foreach (GameObject root in scene.GetRootGameObjects())
                foreach (MicroSplatTerrain terrain in root.GetComponentsInChildren<MicroSplatTerrain>(true))
                    if (terrain.GetComponent<Terrain>() != null) FreezeBuildTerrain(terrain);
        }
    }

    // Called on the isolated build scene, never on the user's editable terrain.
    public static void FreezeBuildTerrain(MicroSplatTerrain component) {
        if (component == null) throw new System.ArgumentNullException("component");
        Terrain terrain = component.GetComponent<Terrain>();
        if (terrain == null) throw new BuildFailedException("MicroSplat component has no Terrain: " + component.name);
        component.terrain = terrain;
        float distance = terrain.basemapDistance;
        component.Sync();
        Material source = terrain.materialTemplate;
        if (source == null) throw new BuildFailedException("MicroSplat terrain has no synchronized material: " + component.name);
        // Copy the synchronized per-tile properties, not the shared template's unbound controls.
        Material baked = new Material(source);
        baked.name = terrain.name + " (VRC baked)";
        baked.hideFlags = HideFlags.None;
        DestroyImmediate(component);
        terrain.materialTemplate = baked;
        terrain.basemapDistance = distance;
    }
#endif
}
#endif
