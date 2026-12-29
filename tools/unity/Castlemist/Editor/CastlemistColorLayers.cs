// castlemist (0.6.3): a map object's colour textures, all of them. The world manifest's models[].colorLayers has, for each
// material, what its GW2 pixel shader adds up: the trim and the lit windows of a house, a gift's ribbon, moss, the snow or sand
// on a rock (docs/research/gw2-map-layers.md). Castlemist/GW2 runs the same sum (Shaders/GW2ColorLayers.cginc), as the Map
// Window's Materials look and the Blender import do.
//
// One source per material. Four older blocks drew some of these textures already: the decal (_UseInterior modes 2-4), the
// second decal (_UseScreenLayer mode 1), the mod (_UseDetailMod) and the projector (_R6Proj). Where the export has the layers,
// they win and those blocks are switched off, so nothing is drawn twice: the sum is read from the game's own shader for that
// material, with every texture, its order and its weights, and it is done in the numbers the game uses; the blocks are
// stand-ins picked by texture names, each for one texture, in linear light. The shine those blocks took from a decal or a
// projector goes along (Layer<n>C.w). A material whose colour an effect block makes (ColourBlock: parallax, windows with a
// room behind, water, fire, a moving UV ...) keeps that block and ignores the layers: the sum does not describe it.
//
// No keywords and no new samplers; the textures go in the slots of blocks that are off (LayerSlots, the 64-texture limit).

using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace Castlemist
{
    public static partial class CastlemistMaterials
    {
        /// GW2ColorLayers.cginc's CM_LAYERTEX1..8.
        public static readonly string[] LayerSlots = { "_InteriorTex", "_DetailMod", "_ParallaxTex", "_ScreenTex", "_InteriorAddTex", "_VoidNoise", "_TarMask", "_TarRamp" };
        public const int MaxLayers = 4;

        /// Whether @p mat draws its colour layers.
        public static bool HasColorLayers(Material mat) { return mat != null && On(mat, "_UseColorLayers"); }

        /// The colour of @p mat's first layer over its base texture (white without layers), stored numbers.
        public static Color LayerBaseTint(Material mat)
        {
            if (!HasColorLayers(mat)) return Color.white;
            Vector4 c = mat.GetVector("_Layer0C");
            return new Color(c.x, c.y, c.z, 1f);
        }

        /// Whether @p mat's layers only multiply by the texture in @p prop (a fine pattern, often repeated); null: no slot of theirs.
        public static bool? IsLayerMod(Material mat, string prop)
        {
            int slot = System.Array.IndexOf(LayerSlots, prop) + 1;
            if (slot == 0 || !HasColorLayers(mat)) return null;
            bool mod = false;
            for (int i = 0, n = Mathf.RoundToInt(mat.GetFloat("_UseColorLayers")); i < n; ++i)
            {
                if (Mathf.RoundToInt(mat.GetVector("_Layer" + i + "A").x) == slot) return false;
                Vector4 m = mat.GetVector("_Layer" + i + "M");
                float mods = mat.GetVector("_Layer" + i + "B").w;
                mod |= mods > 0.5f && Mathf.RoundToInt(m.x) == slot || mods > 1.5f && Mathf.RoundToInt(m.z) == slot;
            }
            return mod;
        }

        /// The block that makes @p mat's colour itself, or null: then the layers can stand in for all that draws it.
        static string ColourBlock(Material mat)
        {
            foreach (string f in new[] { "_Unlit", "_UseParallax", "_UseWater", "_UseFlow", "_UseFire", "_UseTar", "_UseVoid", "_UseTwirl", "_UseDye", "_UseHolo",
                                         "_UseFogNeutral", "_UseBumpShade", "_PerturbAlphaOnly", "_PremultipliedBase", "_R4Rip", "_R7Void", "_InteriorStep" })
                if (On(mat, f)) return f;
            foreach (string f in Gw2PortedBlocks) if (On(mat, f)) return f;
            foreach (string f in new[] { "_BasePtrb", "_ModPtrb" }) if (mat.HasProperty(f) && mat.GetFloat(f) != 0f) return f;
            if (mat.HasProperty("_R6Lit") && mat.GetFloat("_R6Lit") > 601.5f) return "_R6Lit";
            if (On(mat, "_UseInterior"))
            {
                float mode = mat.GetFloat("_InteriorMode");
                if (mode < 1.5f || mode > 4.5f || mat.GetFloat("_ParDist") != 0f || mat.GetFloat("_InteriorNormalShift") != 0f) return "_UseInterior";
            }
            if (On(mat, "_UseScreenLayer") && !On(mat, "_ScreenLayerMode")) return "_UseScreenLayer";
            return null;
        }

        sealed class LayerSlot { public Texture Tex; public int Uv; public float Scale; }

        /// Gives @p mat the layers of @p e. False: it keeps what it has (no layers, an effect of its own, or a warning says why).
        static bool ColorLayers(MaterialContext ctx, Material mat, string tag, string folder, MaterialsFile.MaterialEntry e)
        {
            List<WorldManifest.ColorLayer> layers = e.ColorLayers;
            if (layers == null || !mat.HasProperty("_UseColorLayers")) return false;
            string own = ColourBlock(mat);
            if (own != null) { ctx.CountLayers(own); return false; }

            // the base texture, when _MainTex shows the file as it is
            MaterialsFile.MapRef bc = e.Map("baseColor");
            Texture main = mat.GetTexture("_MainTex");
            long baseId = bc != null && bc.FileId != 0 && main != null && AssetDatabase.GetAssetPath(main) == PoiyomiMaterials.AssetPath(folder + "/" + bc.File.Replace('\\', '/')) ? bc.FileId : 0;
            int baseUv = Mathf.RoundToInt(mat.GetFloat("_MainTexUV"));
            float baseScale = mat.GetTextureScale("_MainTex").x;

            var slots = new List<LayerSlot>();
            string bad = null;
            int Slot(WorldManifest.LayerTexture t, bool alpha)
            {
                if (t.Uv < 0 || t.Uv > 3) { bad = "UV set " + t.Uv; return 0; }
                float scale = (float)t.Scale;
                // the exported base colour's alpha is not the file's (opaque materials: 1)
                if (t.Texture == baseId && baseId != 0 && t.Uv == baseUv && Mathf.Approximately(scale, baseScale) && !alpha) return 0;
                Texture tex = LayerTextureOf(e, folder, t.Texture, alpha ? 0 : baseId, main);
                if (tex == null) { bad = "no textures/" + t.Texture + ".png"; return 0; }
                int k = slots.FindIndex(s => s.Tex == tex && s.Uv == t.Uv && Mathf.Approximately(s.Scale, scale));
                if (k >= 0) return k + 1;
                if (slots.Count >= LayerSlots.Length) { bad = "more than " + LayerSlots.Length + " textures"; return 0; }
                slots.Add(new LayerSlot { Tex = tex, Uv = t.Uv, Scale = scale });
                return slots.Count;
            }

            // what the older blocks draw of it, for the shine
            var shiny = new HashSet<long>();
            int shineMask = 0;
            bool interior = On(mat, "_UseInterior"), screen = On(mat, "_UseScreenLayer"), proj = On(mat, "_R6Proj"), mod = On(mat, "_UseDetailMod");
            if (interior && mat.GetFloat("_InteriorMode") > 2.5f)
            {
                MaterialsFile.MapRef d = e.Map("decal") ?? e.ExtraOf("decal")?.Map;
                if (d != null) shiny.Add(d.FileId);
                if (screen && e.ExtraOf("decalb") != null) shiny.Add(e.ExtraOf("decalb").Map.FileId);
            }
            MaterialsFile.MapRef pm = proj ? e.Map("projector") : null;
            bool projShine = pm != null && mat.GetVector("_R6ProjFall").z > 0.5f;

            int n = layers.Count;
            if (n > MaxLayers) bad = n + " layers";
            bool placed = layers.Exists(l => l.PlacementColor);
            var A = new Vector4[MaxLayers]; var B = new Vector4[MaxLayers]; var W = new Vector4[MaxLayers]; var M = new Vector4[MaxLayers]; var C = new Vector4[MaxLayers];
            for (int i = 0; i < n && bad == null; ++i)
            {
                WorldManifest.ColorLayer l = layers[i];
                if (l.Weights.Count > 4 || l.Mods.Count > 2) { bad = "layer " + i + ": " + l.Weights.Count + " weights, " + l.Mods.Count + " mods"; break; }
                bool projector = pm != null && l.UpFall != null && l.Texture == pm.FileId;
                bool shines = i > 0 && (projector ? projShine : shiny.Contains(l.Texture));
                A[i] = new Vector4(Slot(l, shines), (float)l.Strength, l.UpFall != null ? 1f : 0f, l.PlacementColor || !placed ? 1f : 0f);
                B[i] = new Vector4(l.UpFall != null ? (float)l.UpFall[0] : 0f, l.UpFall != null ? (float)l.UpFall[1] : 1f, l.Weights.Count, l.Mods.Count);
                for (int k = 0; k < l.Weights.Count; ++k)
                    W[i][k] = Slot(l.Weights[k], l.Weights[k].Channel == 3) + 16 * l.Weights[k].Channel + 64 * l.Weights[k].Curve;
                M[i] = new Vector4(0f, 1f, 0f, 1f);
                for (int k = 0; k < l.Mods.Count; ++k) { M[i][2 * k] = Slot(l.Mods[k], false); M[i][2 * k + 1] = (float)l.Mods[k].Fade; }
                double[] c = l.Color ?? new double[] { 1, 1, 1 };
                C[i] = new Vector4((float)c[0], (float)c[1], (float)c[2], (shines ? 1f : 0f) + (projector ? 2f : 0f));
            }
            MaterialsFile.MapRef dm = interior && Mathf.RoundToInt(mat.GetFloat("_InteriorMode")) == 3 ? e.Map("decalMask") : null;   // 69887: x the mask's blue
            if (bad == null && dm != null && dm.FileId != 0) shineMask = 1 + Slot(new WorldManifest.LayerTexture { Texture = dm.FileId, Uv = dm.Uv }, false);
            if (bad != null)
            {
                ctx.CountLayers("left out");
                ctx.Warnings.Add(tag + ": the game's colour layers are not drawn (" + bad + "): only the first texture");
                return false;
            }
            // one bare texture and nothing drawn over it: the plain material is the same, and cheaper
            Color was = mat.HasProperty("_Color") ? mat.GetColor("_Color") : Color.white;
            if (n == 1 && slots.Count == 0 && layers[0].Color == null && !interior && !screen && !proj && !mod) return false;

            if (interior)
            {
                SetF(mat, "_UseInterior", 0f);
                SetF(mat, "_InteriorMode", 0f);
                if (!On(mat, "_UseMask") && !On(mat, "_RimUseMask")) mat.SetTexture("_MaskTex", null);   // the decal's mask, made from a file the layers read
            }
            if (screen) { SetF(mat, "_UseScreenLayer", 0f); SetF(mat, "_ScreenLayerMode", 0f); }
            SetF(mat, "_UseDetailMod", 0f);
            SetF(mat, "_R6Proj", 0f);
            for (int k = 0; k < LayerSlots.Length; ++k)
            {
                bool on = k < slots.Count;
                mat.SetTexture(LayerSlots[k], on ? slots[k].Tex : null);
                mat.SetTextureScale(LayerSlots[k], Vector2.one);
                mat.SetTextureOffset(LayerSlots[k], Vector2.zero);
            }
            Vector4[] uv = new Vector4[2], scl = { Vector4.one, Vector4.one }, srgb = new Vector4[2];
            for (int k = 0; k < slots.Count; ++k)
            {
                uv[k / 4][k % 4] = slots[k].Uv;
                scl[k / 4][k % 4] = slots[k].Scale;
                srgb[k / 4][k % 4] = GraphicsFormatUtility.IsSRGBFormat(slots[k].Tex.graphicsFormat) ? 1f : 0f;
            }
            SetVec(mat, "_LayerUVA", uv[0]); SetVec(mat, "_LayerUVB", uv[1]);
            SetVec(mat, "_LayerScaleA", scl[0]); SetVec(mat, "_LayerScaleB", scl[1]);
            SetVec(mat, "_LayerSrgbA", srgb[0]); SetVec(mat, "_LayerSrgbB", srgb[1]);
            for (int i = 0; i < n; ++i)
            {
                SetVec(mat, "_Layer" + i + "A", A[i]); SetVec(mat, "_Layer" + i + "B", B[i]); SetVec(mat, "_Layer" + i + "W", W[i]);
                SetVec(mat, "_Layer" + i + "M", M[i]); SetVec(mat, "_Layer" + i + "C", C[i]);
            }
            SetVec(mat, "_LayerShine", new Vector4(shineMask, 0f, 0f, 0f));
            // GW2 scales about the top left, Unity about the bottom left
            if (baseScale != 1f) mat.SetTextureOffset("_MainTex", new Vector2(0f, 1f - baseScale));
            // _Color is the placement's (or your own) colour alone: a colour of the material's own is in its layers.
            // 57644's stays: it stands in for the placement's (PropColors.StandsIn).
            if (e.Amat != 57644) SetColor(mat, "_Color", new Color(1f, 1f, 1f, was.a));
            SetF(mat, "_UseLayerTex", slots.Count);
            SetF(mat, "_UseColorLayers", n);
            ctx.CountLayers(null);
            return true;
        }

        /// The texture of game file @p id: one the material has already when it is the same picture (a second import of it would
        /// cost its memory again), else textures/<id>.png. Null when the export has none.
        static Texture LayerTextureOf(MaterialsFile.MaterialEntry e, string folder, long id, long baseId, Texture main)
        {
            if (id == baseId && baseId != 0) return main;
            string path = null;
            // mask, mod, decal ... and the projector are the file as it is; the base colour's and the decal's alpha are changed,
            // a normal map is imported as one
            foreach (MaterialsFile.Extra x in (List<MaterialsFile.Extra>)e.Extras)
                if (x != null && x.Map != null && x.Map.FileId == id && (x.Role == null || !x.Role.Contains("normal"))) { path = x.Map.File; break; }
            if (path == null && ((Dictionary<string, MaterialsFile.MapRef>)e.Maps).TryGetValue("projector", out MaterialsFile.MapRef p) && p != null && p.FileId == id) path = p.File;
            if (path != null)
            {
                var have = AssetDatabase.LoadAssetAtPath<Texture2D>(PoiyomiMaterials.AssetPath(folder + "/" + path.Replace('\\', '/')));
                if (have != null && have.mipmapCount > 1 | have.width < 4) return have;
            }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(PoiyomiMaterials.AssetPath(folder + "/../../textures/" + id + ".png"));
        }

        /// The colour layers off and neutral (ResetBlocks).
        static void ResetColorLayers(Material mat)
        {
            if (!mat.HasProperty("_UseColorLayers")) return;
            SetF(mat, "_UseColorLayers", 0f);
            SetF(mat, "_UseLayerTex", 0f);
            foreach (string t in LayerSlots) if (mat.HasProperty(t)) mat.SetTexture(t, null);
            foreach (string v in new[] { "_LayerUVA", "_LayerUVB", "_LayerSrgbA", "_LayerSrgbB", "_LayerShine" }) SetVec(mat, v, Vector4.zero);
            SetVec(mat, "_LayerScaleA", Vector4.one);
            SetVec(mat, "_LayerScaleB", Vector4.one);
            for (int i = 0; i < MaxLayers; ++i)
            {
                SetVec(mat, "_Layer" + i + "A", new Vector4(0, 1, 0, 0)); SetVec(mat, "_Layer" + i + "B", new Vector4(0, 1, 0, 0));
                SetVec(mat, "_Layer" + i + "W", Vector4.zero); SetVec(mat, "_Layer" + i + "M", new Vector4(0, 1, 0, 1));
                SetVec(mat, "_Layer" + i + "C", new Vector4(1, 1, 1, 0));
            }
        }
    }
}
