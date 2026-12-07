// castlemist world import: the record of the cells the importer last placed (2026-12-05, R15-5), scene-owned
// metadata that Refresh Open World Scene In Place reads to tell hand edits from an export's changes.
//
// Why a component in its own assembly: a MonoBehaviour cannot live in an Editor assembly (Unity will not add it
// to a GameObject), and Castlemist.Runtime depends on the VRChat SDK and UdonSharp, which the importer must not
// need. This assembly has no references at all.
//
// Why it never reaches a VRChat upload: the importer puts it only on a GameObject tagged EditorOnly (under the
// map root's EditorOnly "GW2 Import Settings" node). Unity strips EditorOnly objects, with their components,
// from every player and AssetBundle build, which is how the VRChat SDK builds a world, so the world contains no
// such component and no script reference to it. It holds plain data and runs no code.
//
// The fields are written and checked by the editor importer (CellRecordData in RefreshPlan.cs: version, map,
// counts, unique ids, finite coordinates and a SHA-256 digest over all of them); anything that does not check out
// counts as no record. mapRoot points at the map root it was written for: a record copied under another map root,
// or pasted from another scene, no longer points at its own root and is not trusted.
using UnityEngine;

namespace Castlemist
{
    [AddComponentMenu("")]
    [DisallowMultipleComponent]
    public sealed class CastlemistCellRecord : MonoBehaviour
    {
        public int version;
        public long mapFileId;
        public GameObject mapRoot;
        public int count;
        public string[] ids = new string[0];
        /// x, y, z per id: the node's local position under the map root as the importer placed it.
        public float[] placed = new float[0];
        public string digest = "";
        /// When and by what it was written (informational, not checked).
        public string written = "";
    }
}
