// castlemist: EditMode tests for the props' LODGroups: particles do not change a prop's size (Performance.ParticlesInLods),
// and a placement's own distances beyond the cull distance keep its full model (LodGroups.Placed).
using System.Linq;
using NUnit.Framework;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Castlemist.Tests
{
    public class LodTests
    {
        [SetUp]
        public void NewScene() { EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single); }

        /// A prop of cubes "a", "a_LOD1", ... of 100 units.
        static GameObject Prop(int levels, double[] distances, double cull)
        {
            var root = new GameObject("prop");
            for (int k = 0; k < levels; ++k)
            {
                GameObject c = GameObject.CreatePrimitive(PrimitiveType.Cube);
                c.name = k == 0 ? "a" : "a_LOD" + k;
                c.transform.SetParent(root.transform, false);
                c.transform.localScale = Vector3.one * 100f;
            }
            Assert.AreEqual(levels, LodGroups.Build(root, levels, null, distances, size => cull, null, "prop"));
            return root;
        }

        static ParticleSystem Smoke(GameObject root)
        {
            var go = new GameObject("smoke");
            go.transform.SetParent(root.transform, false);
            var ps = go.AddComponent<ParticleSystem>();
            var main = ps.main;
            main.startSpeed = 1000f; main.startLifetime = 5f; main.startSize = 50f;
            ps.Simulate(3f, true, true);
            return ps;
        }

        static float[] Heights(LODGroup g) { return g.GetLODs().Select(l => l.screenRelativeTransitionHeight).ToArray(); }

        [Test]
        public void ParticlesDoNotChangeTheSize()
        {
            GameObject root = Prop(2, new[] { 500.0 }, 0.01);
            LODGroup g = root.GetComponent<LODGroup>();
            float size = g.size;
            Vector3 centre = g.localReferencePoint;
            float[] heights = Heights(g);
            Smoke(root);
            Assert.AreEqual(1, Performance.ParticlesInLods(root));
            Assert.IsTrue(g.GetLODs().All(l => l.renderers.Any(r => r is ParticleSystemRenderer)));
            Assert.AreEqual(size, g.size, size * 1e-5f);
            Assert.Less((centre - g.localReferencePoint).magnitude, 1e-3f);
            CollectionAssert.AreEqual(heights, Heights(g));
            // what the fix is for: Unity's own SetLODs measures the flying particles
            g.SetLODs(g.GetLODs());
            Assert.Greater(g.size, size * 2f);
        }

        [Test]
        public void ParticlesAloneAreMeasured()
        {
            var root = new GameObject("fx");
            LODGroup g = root.AddComponent<LODGroup>();
            g.SetLODs(new[] { new LOD(0.01f, new Renderer[0]) });
            float size = g.size;
            Smoke(root);
            Assert.AreEqual(1, Performance.ParticlesInLods(root));
            Assert.Greater(g.size, size * 2f);
        }

        [Test]
        public void DistancesBeyondTheCullKeepTheFullModel()
        {
            GameObject root = Prop(3, new[] { 500.0, 1000.0 }, 0.01);
            LODGroup g = root.GetComponent<LODGroup>();
            Assert.Greater(Heights(g)[0], 0.05f);
            Assert.IsTrue(LodGroups.Placed(root, new[] { 1e6, 2e6 }));
            float[] h = Heights(g);
            Assert.IsNull(LodGroups.Problem(g, 3));
            Assert.AreEqual(0.01f, h[2]);
            Assert.Less(h[0], 0.01f * 1.01f);
        }

        [Test]
        public void ThePlacementsCullIsLoweredFirst()
        {
            // a small copy: 40 m needs a lower cull height, and the second distance lies between the two culls
            GameObject root = Prop(3, new[] { 500.0, 1000.0 }, 0.01);
            root.transform.localScale = Vector3.one * 0.001f;
            LODGroup g = root.GetComponent<LODGroup>();
            Smoke(root);
            double size = g.size, near = size / (2 * 0.02 * Mathf.Tan(Mathf.Deg2Rad * (float)FoliageRecords.CullFovDeg / 2));
            Assert.IsTrue(LodGroups.Placed(root, new[] { near, near * 4 }));
            float[] h = Heights(g);
            Assert.Less(h[2], 0.005f);
            Assert.AreEqual(0.02f, h[0], 1e-4f);
            Assert.AreEqual(0.005f, h[1], 1e-4f);
            Assert.AreEqual(size, g.size, size * 1e-5);
        }

        [Test]
        public void KeptHeightsAlwaysFall()
        {
            foreach (double cull in new[] { 0.0, 1e-4, 0.01, 0.5 })
                foreach (double d in new[] { 0.0, 10.0, 4000.0, 5000.0, 1e9 })
                    for (int levels = 1; levels <= 5; ++levels)
                    {
                        double[] h = ModelLods.KeptHeights(100, new[] { d, d * 1.5, d * 2, d * 3 }, levels, cull);
                        Assert.AreEqual(levels, h.Length);
                        Assert.AreEqual(cull, h[levels - 1]);
                        for (int k = 1; k < levels; ++k) Assert.Less((float)h[k], (float)h[k - 1], cull + " " + d + " " + levels + " " + k);
                    }
        }
    }
}
