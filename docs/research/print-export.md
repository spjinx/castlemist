---
id: print-export
type: research
title: "A closed body for 3D printers"
topics:
  - blender
  - tooling
confidence: high
validation: partially-validated
provenance:
  - Exported figures measured in Blender, December 2026
implementation:
  - src/exportgltf/print_body.cpp
  - src/exportgltf/print_parts.cpp
  - src/exportgltf/print_picture.cpp
  - src/exportgltf/print_soup.cpp
  - src/exportgltf/print_stl.cpp
  - src/exportgltf/print_surface.cpp
samples: []
---

# A closed body for 3D printers

How `make_print` (`src/exportgltf/print_*.cpp`) turns a game model into one closed
body, why it is done this way, and what was measured. December 2026.

## The problem

A game model is a skin for looking at. A dressed human of 6,358 triangles, checked
in Blender: 4,354 edges that do not have two triangles, 280 separate pieces. Capes,
skirts, hair and blades are sheets without a thickness. Bodies have holes where
clothes cover them. Cut-out textures draw the edge of a feather or of torn cloth.
A slicer needs one surface with an inside and an outside, and walls the printer can
make.

## Ways that were tried

The same character with hair, 150 mm tall, a wall of 0.8 mm, steps of 0.16 mm:

| way | edges without two triangles | pieces | triangles | memory | |
| --- | --- | --- | --- | --- | --- |
| as it is | 4,354 | 280 | 6,358 | | |
| Blender Solidify, 0.8 mm | 256 | 280 | 17,070 | | sheets get a thickness, nothing is joined |
| Blender voxel remesh | 0 | 1,595 | 834,076 | 1,127 MB | sheets are eaten: half the volume is gone |
| Solidify, then voxel remesh | 0 | 44 | 1,562,722 | 2,100 MB | thick parts get thicker too; pieces stay loose |
| **ours** | 0 | 1 | 384,108 | 199 MB | |

Blender's two steps take 4 s, ours 16 s with six threads. Most of ours goes
into finding out where the body is thin, and into the simplifying that Blender
leaves out. Joining the triangles exactly (mesh booleans) was not tried: it needs
closed parts to start with, and these are not.

## The steps

All of it happens in a sparse grid of voxels, in blocks of 8 x 8 x 8. A voxel is a
fifth of the wall, 0.05 to 0.4 mm.

1. **Cut.** Triangles with a texture that cuts, blends or glows are cut along the
   outline of what it shows (see "See-through and glowing parts").
2. **Distance.** Every voxel near a triangle gets its distance to the nearest one.
3. **Outside.** What a walk from the edge of the grid reaches without coming
   nearer than 1.75 voxels to a triangle. So gaps up to 3.5 voxels are shut. Behind
   the skin of a body the walk does not go even through a big hole, such as an open
   neck: the winding number says what is behind it [1][2]. Only triangles the game
   draws from one side count there; a cape has no inside.
4. **Sign.** A voxel is outside when it lies in an empty ball round a voxel of the
   walk. Thick parts so keep their exact surface.
5. **Wall.** From points all over the triangles: how far is it straight through? Where
   that is less than the wall, the triangle grows by half of what is missing. The
   sharp edge of a thick thing stays as it is: when the edge sticks out less than
   half a wall from a full ball of the wall's width, nothing grows. A triangle grows
   as one, so a thorn gets no thin neck where it leaves the body. Thin spots
   still left get a ball as wide as the wall.
6. **Specks, stand, loose pieces.** Bits smaller than a ball of twice the wall go. The
   stand is joined; the body sinks into it until enough of it touches. Loose
   pieces get the shortest pins that join them all. Hollows are filled.
7. **Surface.** Marching cubes [3] with one rule for the doubtful cases, so that no
   edge stays open. Then triangles are joined [4] as long as the surface moves less
   than 0.15 voxel. A step that would open, fold or flatten something is not taken.
8. **Check.** `check_print` reads the finished triangles as the file has them: by
   corner position, not by our own numbering.

## See-through and glowing parts

**The picture.** Such a part is a sheet with a picture on it. The picture is made by
the game's own pixel shader, run on the processor (`extract/see_through`), so it
has the opacity the game gives it: rims, masks, scrolling layers. With a clip on
show, or a texture that moves, it is made for that moment (`surface_at`). See-through
parts use the opacity, glowing (additive) ones brightness times opacity.

**Where it ends.** One fixed level does not work: the pictures' brightest level runs
from 12 to 255. So the level is set for each picture (`shape_of`):

- The peak is the level that 99.5 % of the area lies below. Under 10 of 255 there is
  nothing to see, and the list says so.
- The cut is the emptiest level of the histogram between a tenth and 0.35 of the
  peak (0.4 for glow), with a slight pull to 0.22.
- If all but 2 % of the area is above that, the whole sheet is there.

The histogram is taken over the triangles, not the texture, because most of an atlas
belongs to something else. The outline is read from the picture through a cubic
B-spline, so texels leave no steps.

**Is it a shape at all?** A halo fades all the way from its middle. When the way from
the outline to nothing is more than a fifth of half the shape's width, and more
than 4 % of the picture's side, it is a soft shine and stays out. The histogram
alone cannot tell: that also threw out holograms and flames.

**How thick.** Two ways were compared on a veined wing, a hologram and a flame: a
sheet that tapers to its soft rim, and a relief that stands out where the
picture shows more. The taper looked like a plain sheet of plastic. The relief shows
veins, scales and tongues of flame, and is the one used: each side gets up to half a
wall more. Nothing gets thinner than the wall.

**Mostly solid parts.** Hair, feathers and torn cloth also use a blend, but only for
their edges. When half of what is there is at 200 or more, the part counts as solid,
with that outline.

**Layers.** All sheets go into the same grid, so sheets that cross or touch become one
body. Two layers further apart than 3.5 voxels plus their walls stay two.

**What a solid one would hide.** Two kinds of see-through parts do not start as solid
(`judge_parts`, `print_parts.cpp`). They are found by what lies behind what, in the
pose the model is made in. No names or ids are used, but for the game's own word for
the eyes, which says where the face is and where it looks.

- *A veil.* Rays go to the face from the front, on a grid as wide as the eyes and down
  past the chin. The face is what lies round the eyes; if no ray reaches an eye, a mask is
  in the way and there is no face to hide. A veil is there when see-through sheets cover
  40 % of it. Only the connected pieces that the rays met count, so wings in the same mesh
  stay.
- *Glass with something in it.* From 400 points on the solid parts inside the box round
  the see-through part, 40 looks go out in all directions. A point is inside when four
  of five looks that get out go through something see-through. A solid piece counts when
  most of its surface is inside: a lid, a floor or a cork does not. The pieces must
  have 23 % of the glass's area. Glass closer than 0.35 % of the model's size
  (half a millimetre of 150) is no use as a second file. And a see-through layer of
  fur or frost that follows the body all over is a coat: solid it has the same shape.

What that finds in the game's own models:

| Looked at | With see-through parts | Found | Wrong |
| --- | --- | --- | --- |
| 824 helmets on a human woman | 48 | 3 veils, all of one design. 83 % of the face is behind it. The next one, a gem on a solid mask, has 25 %. | 0 |
| that veil on 5 races, women and men, some with see-through wings | 70 | 70 veils. The wings stay. | 0 |
| 60 hair styles | 0 | nothing | 0 |
| 388 whole armor sets | 18 | 3 veils | 0 |
| 137 outfits, on a human and on a charr | 13 and 12 | see-through layers over the face: Hologram on both, Igneous Regalia on the human | 0 |
| 580 props with names like glass, bottle, tank and lamp | 98 | 20 with something inside: glasses, bottles, hourglasses, lamps, a fish tank | 0 |
| 2,500 models picked at random | about 380 | 7 with something inside | 1 |

The wrong one is a dragon's head (2589949) with two layers of see-through fur: it gets a
second file. Glass with less than 2 % of the solid parts' area stays solid; without that
rule a splinter on the crown of the Frozen Regalia outfit got a file.
The Mist Stranger outfit has mist before a mask, not a face, so the mist stays.

**The second file.** The first body is finished first. Then the other parts are made in
the same grid, and what is nearer to the first body than the gap is taken away. A
sheet that lies along the first body grows outwards by what the gap takes. So
both files have the same origin and scale, and nothing overlaps. The gap is at least
0.6 voxel. A hollow with a part of the first body in it is on purpose.

| model, 150 mm | what | triangles | time | memory |
| --- | --- | --- | --- | --- |
| insect wings (3374688) | see-through wings with veins | 108,436 | 6 s | 115 MB |
| human, holographic set and wings | nine glowing parts | 673,836 | 13 s | 250 MB |
| human, lightning wings | torn see-through wings, bolts | 1,048,102 | 21 s | 454 MB |
| ghost owl (27186) | all of it glows | 373,458 | 16 s | 194 MB |
| forged brazier (1792637) | flames | 303,982 | 28 s | 456 MB |
| champagne glass (2594032) | clear glass | 41,570 | 6 s | 182 MB |
| hourglass (904376), two files | glass round sand | 240,142 and 50,420 | 28 s | 471 MB |
| warclaw (3376226) | mane and tail of light | 617,270 | 35 s | 451 MB |

Blender finds every one closed, and no triangle of one file crosses the other. The
smallest gap it measures is 0.075 to 0.096 mm for 0.1 asked. Where the second file
squeezes past the first it can be thinner than the wall: 0.35 to 0.41 mm on
a staff, a bottle and the holographic set. A note says so.

**What looks worse.** Bolts and ribbons narrower than a wall turn into knobbly cords
(a rainbow staff, a lightning sword). The hologram of a whale has gaps in its belly
where the game shows almost nothing. A solid veil is a mask, so it starts left out.

**Particles were tried and left out.** Six fires were run for four seconds, frozen, and
each larger sprite cut out as above and added as a flat piece. Two had sprites to
use. One became a stack of cards with straight edges and crumbs in the air above it;
the other a few loose squares. All sprites face the camera, so from the side the
flame is one thin plate; turned round the middle they look like a crate. What makes a
flame of them in the game is thirty soft layers that move, and that has no outline.
Flames that are meshes, as in the forged brazier, do print.

## Results

Six threads, a wall of 0.8 mm, longest side about 150 mm. "Memory" is the export's
own data; the whole program peaked at 119 to 829 MB. Times are from a PC that was
building other things at the same time.

| model | size, mm | triangles | smallest wall | time | memory |
| --- | --- | --- | --- | --- | --- |
| human, armour and cape, round stand | 63 x 56 x 153 | 315,490 | 0.78 | 16 s | 198 MB |
| human, long hair, round stand | 66 x 46 x 153 | 308,302 | 0.78 | 17 s | 204 MB |
| Charr, armour and cape, round stand | 89 x 151 x 152 | 801,652 | 0.78 | 42 s | 437 MB |
| Norn, armour and cape, round stand | 90 x 68 x 152 | 607,846 | 0.78 | 32 s | 402 MB |
| sword (64037), upright, round stand | 30 x 37 x 151 | 13,146 | 0.78 | 2 s | 28 MB |
| shield (57013), square stand | 67 x 150 x 152 | 72,856 | 0.80 | 16 s | 249 MB |
| chair (57683), 100 mm | 53 x 48 x 100 | 21,042 | 0.80 | 4 s | 113 MB |
| statue (51979) | 124 x 151 x 143 | 930,584 | 0.80 | 31 s | 669 MB |
| raven (27200), wings out | 145 x 74 x 40 | 278,108 | 0.79 | 38 s | 176 MB |
| raven, in a move | 149 x 76 x 34 | 249,972 | 0.78 | 36 s | 176 MB |
| human, 200 mm, filament (1.2 mm) | 85 x 71 x 203 | 276,788 | 1.17 | 11 s | 118 MB |
| human, 75 mm | 32 x 29 x 78 | 130,232 | 0.78 | 3 s | 32 MB |

These are without see-through and glowing parts. Each is one closed piece. Blender 4.5 read every file and agrees: no edge without
two triangles, no pair of triangles that face different ways, no flat triangle,
and the same volume.

"Smallest wall" is what 999 of 1,000 points of the surface have at least. The last one
in 1,000 is left out because the tip of something sharp has no wall. Rays straight
in from random points, in Blender, find 0.87 mm or more on 95 % of a character
(wall 0.8) and 0.74 mm or more on 99 %. The rest is the edges and tips that step 5
leaves alone.

## Limits

- Nothing was printed, and no slicer was at hand.
- Particles are left out, and so is glow without a clear shape.
- A solid shell closes over what is inside it: the sand of an hourglass shows only
  with a separate file. That is how glass starts, but not when the glass lies very close
  round what it holds.
- With the glass in its own file, a cork touches nothing in the first one. It gets a pin,
  or is left out when there is no short way. The notes say which.
- Characters have up to 22 triangles that cross another one, out of hundreds of
  thousands. They lie in slits narrower than a voxel. Slicers join such places.
- Where two surfaces meet at a very flat angle the joint shows small teeth, one
  voxel high.
- A gap narrower than 3.5 voxels (0.56 mm at a wall of 0.8) is shut.
- The stand reaches under the weight. Whether a print holds on it also depends on
  the material.

## Sources

1. Jacobson, Kavan, Sorkine-Hornung: Robust Inside-Outside Segmentation using
   Generalized Winding Numbers, 2013.
2. Barill, Dickson, Schmidt, Levin, Jacobson: Fast Winding Numbers for Soups and
   Clouds, 2018.
3. Lorensen, Cline: Marching Cubes, 1987.
4. Garland, Heckbert: Surface Simplification Using Quadric Error Metrics, 1997.
