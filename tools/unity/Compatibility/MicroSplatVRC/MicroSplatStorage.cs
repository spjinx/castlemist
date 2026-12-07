#if UNITY_EDITOR
using UnityEngine;

public class MicroSplatStorage : MonoBehaviour {
    public GameObject originalGameObject;
    public Material material;
    public string serializedTerrain;
    public float basemapDistance;
    public bool hasBasemapDistance;
}
#endif
