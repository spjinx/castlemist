// castlemist: EditMode test for CastlemistMaterials.SwapShader: a material keeps its render queue and RenderType tag.
using NUnit.Framework;
using UnityEngine;

namespace Castlemist.Tests
{
    public class MaterialTests
    {
        [Test]
        public void ANewShaderKeepsTheQueueAndTheTag()
        {
            var mat = new Material(Shader.Find("Standard")) { renderQueue = 2450 };
            mat.SetOverrideTag("RenderType", "TransparentCutout");
            CastlemistMaterials.SwapShader(mat, Shader.Find("Unlit/Texture"));
            Assert.AreEqual("Unlit/Texture", mat.shader.name);
            Assert.AreEqual(2450, mat.renderQueue);
            Assert.AreEqual("TransparentCutout", mat.GetTag("RenderType", false));
            Object.DestroyImmediate(mat);
        }
    }
}
