// castlemist: a scene's top-level objects for the editor tools that look a map root up by name ("GW2_<id>",
// "<…>_Environment"). The scene's roots, plus the children of grouping roots: on a multi-map scene (the Metaverse
// map, 2026-11-09) each world's roots sit under a "Zone · <name>" parent and the shared scripts under "World Systems"
// (the user: "make it to where i can nest these worlds into objects"), so a lookup still finds them nested.

using System.Collections.Generic;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace Castlemist
{
    public static class MapRoots
    {
        public const string ZonePrefix = "Zone · ";
        public const string Systems = "World Systems";

        public static bool IsGroup(GameObject g)
        {
            return g.name.StartsWith(ZonePrefix, System.StringComparison.Ordinal) || g.name == Systems;
        }

        /// The scene's roots, with each grouping root replaced by its children.
        public static GameObject[] All(Scene scene)
        {
            var list = new List<GameObject>();
            foreach (GameObject g in scene.GetRootGameObjects())
            {
                if (!IsGroup(g)) { list.Add(g); continue; }
                foreach (Transform c in g.transform) list.Add(c.gameObject);
            }
            return list.ToArray();
        }
    }
}
