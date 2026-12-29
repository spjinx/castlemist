---
id: gw2-map-layers
type: research
title: "The colour layers of a map object's material"
topics:
  - binary-formats
  - materials-shaders
  - terrain-world
confidence: high
validation: partially-validated
provenance:
  - gw2dat_cli map-layers over all 289 maps, game file of 2026-12-22
  - the pixel shaders of AMAT 69856, 60027, 2414079, 987174, 2597095, 54889, 69913, 564821, read by hand
samples: []
implementation:
  - src/extract/color_layers.cpp
  - src/render/world_layers.cpp
  - src/exportgltf/world_folder.cpp
  - tools/blender/castlemist_world.py
  - tools/gw2dat_cli/main.cpp
---

# The colour layers of a map object's material

Most objects on a map draw more than one colour texture: green trim over red wood, snow
over a rock, a big soft dirt map times all of it. The Materials look and the exports
used to draw the first texture only.

    gw2dat_cli map-layers --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json [--map <file id>]

## 1. The sum

All common shaders do the same sum, in the numbers as the textures store them (0 to 1, no
sRGB decode), and put the light on after it:

    colour = L0
    colour = lerp(colour, L1, w1)
    colour = lerp(colour, L2, w2) ...
    Lk     = rgb x tint x every product
    product = 1 + fade x (2 x mod.rgb - 1)      a dirt map; 0.5 changes nothing
    wk     = every factor multiplied, and for a "projector" x facing
    facing = smoothstep(prjfall.x, prjfall.y, ((1 - N.z) / 2)^2)

- A **factor** is one channel of a texture through one of five curves, clamped to 0..1:
  `2x`, `x`, `1-x`, `2x-1`, `2-2x`. The usual one is `2x` of the layer's own alpha; its upper
  half (`2x-1`) is shine, not paint.
- **N** is the normal on the map; up is -Z. A projector is snow, sand or moss: it lies only
  where the surface faces up. `prjfall` is a constant of the material, and a placement
  can set its own (`prkfall`, [gw2-map-overrides.md](gw2-map-overrides.md)).
- **fade** is 1, or a constant such as `modfade`, `modbfad`, `modbfde`, `fademod`.
- **tint** is 1, or 2 x a constant such as `deccol`; `ModelColor` (2 x the placement's
  colour) is on the layers whose shader line has it, not always on all.
- Each texture has its own UV set (the MODL's `uvIndex`), and some a UV scale (`difscal`).
- A dirt map mostly covers the diffuse and the decal, not the projector.

Example, AMAT 69856 (textures by their place in the material: 0 diffuse, 2 decal, 5 mod, 6 mask, 7 projector):

    c = lerp(t0, t2, sat(2 t2.a) x t6.r) x 2 x t5
    c = lerp(c, t7, sat(2 t7.a) x facing)

## 2. How it is worked out

`find_color_layers` does not use texture names or a table of AMATs. It runs the pixel
shader's own arithmetic (`native/dxbc_slice.hpp`) on made-up texels:

1. A colour texture is one whose red moves the red of the result in a straight line, and not
   the green. What the light does not change is a glow and is left out.
2. How the pull of each one follows the others tells layers from products.
3. The layers are peeled from the top. Each weight is fitted to the five curves, the facing and
   the constants.
4. The rule is checked on 24 sets of values it was not fitted on, and once more with other
   constants. If one is off by more than 0.002 there is no rule, and the object keeps its first texture.

A second check: the hand-made decal table in `exportgltf/shader_profiles` (mask channels
of 19910, 60027 and 56533) and the rules agree.

## 3. How many

All 289 maps, 2,431,027 placements, 3,371,126 uses of a material. "Surface" is the area of
the triangles times the placement's scale squared.

| AMAT | textures | surface | uses | rule |
| ---: | --- | ---: | ---: | --- |
| 69856 | diffuse, decal, mod, mask, projector | 23.4% | 163,411 | decal by mask, dirt, projector on top |
| 77238 | diffuse, mod, projector | 8.7% | 106,025 | dirt, projector on top |
| 2414079 | diffuse, mod, projector | 6.8% | 83,792 | the same, with a UV scale |
| 57644 | diffuse, mod | 4.8% | 49,131 | dirt |
| 69887 | diffuse, decal, mod, mask | 4.7% | 73,677 | decal by mask, dirt |
| 60027 | diffuse, decal, mod | 2.5% | 98,993 | decal, dirt |
| 27353 | diffuse, mod | 2.5% | 339,460 | dirt |
| 19910 | diffuse, decal, mod, mask | 1.2% | 42,858 | decal by mask, dirt |

- 65% of the surface has a decal or a projector slot. 56% has a rule now (87% of it).
- With the dirt maps alone counted too: 85% of the surface could change, 75% does.

| Kind of rule | surface | uses |
| --- | ---: | ---: |
| 3 layers: decal and projector, dirt | 24.4% | 191,410 |
| first texture with a dirt map only | 19.0% | 1,091,867 |
| 2 layers: projector, dirt | 17.6% | 301,017 |
| 2 layers: decal, dirt | 13.1% | 478,289 |
| other | 1.3% | 73,487 |

## 4. No rule, on purpose

| Why | surface | AMATs |
| --- | ---: | --- |
| a texture is moved by another texture, or by an offset | 7.1% | 519245, 1676792, 1601802, 106586, 82375, 564821 (ice, glass, water, ramps) |
| no texture is plain paint | 2.5% | 228144, 78363 (fire, water) |
| the dirt map fades out under a second decal | 2.0% | 69913 |
| a constant changes the colour in another way | 1.6% | 3711326 |
| a tint whose strength cannot be read | 1.2% | 62511 |
| other weights (a smoothstep with an edge of its own) | 0.5% | 2600238, 512135 |

These draw as before: the first texture.

## 5. What differs from the game

- N is the mesh's normal. The game adds the normal maps first, so snow and sand edges are smoother
  here, and bare cracks do not show through.
- Shine, reflections and glows are not in the sum. Lit windows that are painted in a layer show;
  ones that only glow do not.
- Blender ignores a placement's own `prkfall`; the Map Window uses it.
- The small pictures in the prop list come from another renderer and show the first texture.

## 6. In Unity

2026-12-29. Castlemist/GW2 does the same sum (`Shaders/GW2ColorLayers.cginc`), filled in by
`Editor/CastlemistColorLayers.cs` from `models[].colorLayers`.

- The shader already drew some layers with blocks of its own: a decal, a second decal, the mod and
  the snow or sand on top. Where the export has the layers, the layers win and those blocks are off.
  The layers come from the game's own shader for that material; the blocks were picked by texture
  name, one texture each. The shine those blocks took from a decal or from snow is kept.
- A material with an effect of its own (water, glass, parallax, a room behind a window, a moving
  picture) keeps it. The sum does not describe those.
- The pictures are imported as sRGB, so Unity decodes them. The shader puts them back to the stored
  numbers, adds them up and decodes once, with the exact curve both ways. Masks keep their numbers.
- "Faces up" is the world normal after the normal map, so it follows each placement's turn. The
  bake uses the mesh's normal.
- There are no new shader variants. The pictures use the texture slots of the blocks that are off
  (a Unity shader has at most 64).

## 7. A layer that is only light and shade (AMAT 157432)

2026-12-29. This material has one texture, a normal map, and multiplies what is behind it
twice (DstColor / SrcColor). The Materials look drew the normal map as paint, so the ground had
solid blue sheets on it (map 1839188). Its pixel shader:

    n   = (2 r - 1, 2 g - 1, sqrt(1 - x^2 - y^2))
    out = dot(L, n) - L.z + 0.5       L = the sun along the texture's u, v and out of the surface

0.5 changes nothing, so a flat map is not seen. The Materials look now does this sum
(2,006 uses on 53 maps). The mesh gives u and v by how the texture lies on it.

- 3718974 also takes a colour texture and a fade (768 uses, 2 maps). It is not drawn.
- 15206 multiplies once by a colour (DstColor / Zero, 110 uses) and is drawn so now.

## 7. Paint: the alpha is how thick it is

2026-12-29. Paint on wood, cloth and roads is a mesh of its own over the surface (AMAT 188773, 58246,
1262251). On map 969663 it stood as pure white ragged patches in Unity and Blender. Its pixel shader:

    o.a = sat(2a), dropped below AlphaRef (0.25); SrcAlpha / InvSrcAlpha, no depth write

Texture 996366 has an alpha of 70 of 255 at most, so the game's paint is 55% solid. The exports read that
alpha as holes only: 0 or 255. Now `diffuse_alpha_blends` (exportgltf) asks the shader itself, and the alpha
is sat(2a), times the opacity texture where there is one (187842). The .glb blends instead of cutting.

- Only shaders in the profile table; one we do not know may have more factors.
- The Map Window's In-game look runs the shader and was right.
