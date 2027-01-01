# Research notes

The reverse-engineering behind castlemist. Nothing here was documented by
ArenaNet: every format below was recovered from the client binary, from a
running process, or from a RenderDoc capture.

These are kept close to how they were written, working notes rather than a
manual -- IDA addresses, dead ends, and the measurement that settled the
question. That is deliberate. Six months later the useful part of a note is
rarely the conclusion; it is the evidence, and which things were tried and did
not work.

Where a note names a source file, it names one in this repository. Where it
names an address, that is `Gw2-64.exe` with ASLR disabled, imagebase
`0x140000000`.

## The archive

| note | what it settles |
| ---- | --------------- |
| [filetypes.md](filetypes.md) | the file types in the dat and which ones castlemist handles |
| [gw2-archive-packfile-runtime.md](gw2-archive-packfile-runtime.md) | the client's own view of the dat. **Three of our `MftData` field names describe the wrong thing** — `compression_flag` is really `extraBytes`, `entry_flag` is two fields, `counter` is a stream-chain link. Also: the packfile signature is the uint16 `"PF"`, and the MFT CRC deliberately skips its own slot |
| [gw2-method0-degenerate-huff.md](gw2-method0-degenerate-huff.md) | an all-zero code-length table decodes to one symbol in **zero bits** -- this fixed 462 entries that had failed to decompress |
| [gw2-load-lists.md](gw2-load-lists.md) | the game's own load lists in Local.dat (`ARMF` v1, `MFST` v6): 307 groups, asset id against file id, larger textures, languages that are not installed. Layout by Ridwan Hidayatullah (upstream), checked here |
| [gw2-file-links.md](gw2-file-links.md) | which file uses which: the pointer table every chunk ends with, read for the whole archive without the struct template; what Gw2-64.exe names itself; the files nothing uses, and how far to trust that |
| [gw2-picture-search.md](gw2-picture-search.md) | finding a texture by a picture of it: three small descriptions measured on all 453,009 textures, how often each finds a changed copy, how to tell a find from a look-alike, and why the archive's own checksum does not say that two files are the same |
| [gw2-leftovers.md](gw2-leftovers.md) | what players never see: test maps, first tries, placeholder models and pictures, pets that never came, and how sure each one is |
| [gw2index-tool.md](gw2index-tool.md) | what the index records and why compression truth has to be verified rather than read off the flag |
| [gw2mcp-server.md](gw2mcp-server.md) | the CLI/MCP split over the dat tooling |
| [curated-test-ids.txt](curated-test-ids.txt) | known-good fileIds per format, with their type, the fixtures the `dat` test suite asserts against |
| [gw2-ida-naming-coverage.md](gw2-ida-naming-coverage.md) | how far the IDB naming pass got, what was deliberately left, and the prioritised worklist. Read before starting more RE |
| [gw2-program-map.md](gw2-program-map.md) | the whole client program as a map (2026-12-30): 87,308 functions tied to 2,433 source files and how far to trust it, what our notes cover, and the 30 areas most worth a deep read, with where to start |
| [gw2-cmp-img-symbol-map.md](gw2-cmp-img-symbol-map.md) | named IDA symbols for the Compress and image-decode clusters, recovered from the binary's embedded Perforce source paths. **The addresses in the older notes are from a previous build and no longer resolve** |
| [gw2-decode-walkthrough.md](gw2-decode-walkthrough.md) | plain-English tour of both stages, dat entry to pixels. Start here if you are not a reverse engineer |
| [gw2-chatlink-token-hash-map.md](gw2-chatlink-token-hash-map.md) | named symbols for chat links (the full 17-entry decoder table), Base64, CRC-32/32C and Murmur2A. **Token has two schemes, not one** — 32-bit base-23 and a 64-bit 5-bit-per-char packing |
| [gw2-strs-crypt-symbol-map.md](gw2-strs-crypt-symbol-map.md) | named symbols for the strs text pipeline: RC4, the 8→20 key expansion, the bit-unpack decoder, the runtime key map. RC4 is symmetric, so there is no separate encrypt function — and both retail hook signatures still match |
| [gw2-content-rules.md](gw2-content-rules.md) | the rules inside content objects (2026-12-30): when a skill's effect plays, weapon skins that change shots, what a buff does, numbers per game mode, skill bar choices, map layers, who may use an item |

## Textures and images

| note | what it settles |
| ---- | --------------- |
| [gw2-atex-atep-decode.md](gw2-atex-atep-decode.md) | the ATEX family. The container magic flag turns out to be write-only, so ATEP decodes identically to ATEX |
| [gw2_atex_fix.md](gw2_atex_fix.md) | ATEX inflate trace covering the dictionary codec, fill passes, raw planes and mip limits |
| [atex-bc7-fix-spec.md](atex-bc7-fix-spec.md) | Why mip flag `0x8` also applies to BC7 |
| [atex-debug-notes.md](atex-debug-notes.md) | the decoder debugging trail, kept for the failure modes |

## Models, animation and physics

| note | what it settles |
| ---- | --------------- |
| [gw2-render-asset-pipeline.md](gw2-render-asset-pipeline.md) | how shaders, models and animation load. **58 shader packages are baked into the exe; shaderId 58 loads an AMAT from the dat** — both paths traced to the branch. Also the definitive GrFvf → bgfx::VertexLayout builder, and the 28-entry granny-attribute → fvf table |
| [gw2-texture-upload.md](gw2-texture-upload.md) | decoded pixels → GPU texture, the half [gw2-cmp-img-symbol-map](gw2-cmp-img-symbol-map.md) stops short of. **DdiTexture carries two format fields four bytes apart** — GR_FORMAT at +0x0C, bgfx::TextureFormat at +0x10 — and confusing them breaks every pitch calculation. Also: **atex mip chains stop at 4x4**, so a mipped bgfx texture samples two levels the file never shipped |
| [vertex-fvf.md](vertex-fvf.md) | GrFvf, the flexible vertex format, and how a vertex declaration is read |
| [gw2-skeleton.md](gw2-skeleton.md) | bind pose from SKEL (inverse of the inverse-world), embedded animation, GPU skinning |
| [gw2-similar-models.md](gw2-similar-models.md) | finding recolours, shared meshes and near copies: **92 bytes per model** (a hash per mesh, a min-hash of the points, the surface in slices), made in the index build; thresholds, error rate and cost |
| [gw2-simple-models.md](gw2-simple-models.md) | a model with few faces for the addon RefOBJ: what it reads (metres, Y up, x turned over), and how few faces a decoration can have. **Quadrics alone lose slats and leaves**; the area that goes has to cost something |
| [gw2-animation-banks.md](gw2-animation-banks.md) | **a rigged model does not contain its animation** — it keeps a zeropose and *imports* the rest by fileId through `ModelFileAnimationBank.imports`. The imported files have no bank and no token64: one Granny clip sits inline. Also the rigid attach (bindings, no vertex weights) that leaves a sword hanging in the air |
| [gw2-anim-blend-trees.md](gw2-anim-blend-trees.md) | **GW2 has real blend trees**, ArenaNet's own (Granny only mixes the poses). The state machine (`anic` 98781) plays clips or blend trees (content type 101, by GUID); `actionData` is a 5-way variant, not a dword. Blend-op types, the parameter switches, and clip ids as slot templates (`_gmrun____f`) |
| [gw2-aim-ik.md](gw2-aim-ik.md) | how a character turns to what it looks at: the `anic` file's `cnfg` chunk has **eight aim settings** (which spine, neck and head bones, their share and limit) and seven leg groups for foot placement; a clip names its setting in `aimikpreset`. What the client reads of it and its built-in limits |
| [gw2-plant-wind.md](gw2-plant-wind.md) | **plants in the wind**: one wind a picture, mixed from the zones at the camera and from day and night; the grass and the tree formula of the 66 plant materials, what feeds them (vertex colours, `grvegp`), and how the Map Window draws it |
| [gw2-engine-model-parts.md](gw2-engine-model-parts.md) | small parts of the model engine, each with what feeds it and how many models have it: **the map's wind with its true scales** (and that wind from effects does nothing), **spring bones** (`boneConstraints`, 4,831 models), **bones that face the camera** (`boneFlags`, 1,809 models), start/loop/end clips, effects that play their owner's clip, morph weights, and **the state names of gadgets** (chests, torches, siege weapons, capture points) |
| [gw2-proofs-movement.md](gw2-proofs-movement.md) | **what makes the game pick an animation, and how it blends them**, with a verdict per point: states and speed limits, the names of the blend tree parameters, every blend step, the stand-in for a missing clip, sequences, clip properties |
| [gw2-creature-skills.md](gw2-creature-skills.md) | **how a creature chooses what it does**, with a verdict per field: skill lists, weights, rules, aggro and leash distance, phases, ranks (types 235, 236, 171, 169, 170), what only the server uses, how many skills we can play, and what the viewer could show |
| [gw2-emotes-finishers.md](gw2-emotes-finishers.md) | **emotes and finishers** in the content packs (types 19, 55 and 67): the move of the body, the effects with their time, race and sex, the texts, who has the move, and what the files do not say |
| [gw2-creature-book.md](gw2-creature-book.md) | **what the archive says about one creature** (type 67): rank, size, speed, family, all three places its skills come from, what else uses it, what only the server knows, and how it compares with the wiki |
| [gw2-engine-effects.md](gw2-engine-effects.md) | **how the game plays effects and shots**: the 12 kinds of effect, their flags, moment, place, size and end, the limiter, default hit effects, the full rule of a shot (start point, path, speed, aim, hit), beams, and a recipe with numbers for a skill preview |
| [gw2-engine-skill-numbers.md](gw2-engine-skill-numbers.md) | **the numbers of a skill, trait, buff and item**, 20,827 of 20,828 lines equal to the web API: where each lies, the formulas (damage, weapon strength, armor, attributes, times), order of the lines, PvE / PvP / WvW, what buffs change, chains, ammunition, skill bars, and the recipe for a skill window without the web |
| [gw2-guild-emblems.md](gw2-guild-emblems.md) | **guild emblems** (2026-12-30): the two lists (27 backgrounds, 313 emblems, the same as the web API's), the 26 dyes the game offers, how the layers, dyes and flips make one picture, and the skins, banners and props that take it (185 models) |
| [gw2-skin-colors.md](gw2-skin-colors.md) | **the colors of every skin** (2026-12-30): how they are read from the models, how skins are found for a color, and how well it works against icons and names |
| [gw2-movement-numbers.md](gw2-movement-numbers.md) | **the numbers behind movement**: gravity, jump, speeds, slopes, swimming and gliding on foot, all nine mounts, and every field of content types 303, 304 and 305 |
| [gw2-updrafts.md](gw2-updrafts.md) | **updrafts** (2026-12-31): the rule by which the game's wind carries a glider, why the server alone knows them all, the 67 columns seven map files do have, and what was searched in vain |
| [gw2-engine-riding-and-gear.md](gw2-engine-riding-and-gear.md) | **where a rider sits and how a weapon hangs**: seats of the ten mounts and of chairs, the rider's clip files per race, a recipe for a rider in the viewer; how a body turns, leans and tilts; the bone and size of every weapon type per race; which armor hides which body part (bare hands under bracelets); armor that opens in a fight; the Sylvari glow; and what Castlemist does differently |
| [gw2-engine-agents.md](gw2-engine-agents.md) | **characters and creatures in the world** (2026-12-30): how they turn and fall, how many are shown and the nine grey stand-in figures, fade-in, round shadow and target ring with their pictures, names over heads by distance, how the mouse picks, which maps count for completion, and **nine sound filters** (old film, hologram) in file 968318 |
| [gw2-engine-legs-and-collision.md](gw2-engine-legs-and-collision.md) | **feet and collision, as recipes**: the body you walk with (70 high, radius 24, step 24), steps, slopes, sliding, water, platforms, what blocks; feet and knees on uneven ground, body tilt, leg chains, head and eyes to a target; other characters and thrown things; 31 kinds of ground counted over 289 maps |
| [gw2-clip-material-anim.md](gw2-clip-material-anim.md) | what a clip's `uvAnimData` / `matConstAnim` do: **uvAnim type 3 = U, 4 = V translation** of the texture's UV set (mask split on MODL 2155705, the hall's staged rebuild), types 0/1/2 unapplied; the rest rule (zeropose's `initial`, then file order) and how often clips disagree on it |
| [gw2-granny-64bit.md](gw2-granny-64bit.md) | granny blobs are 32- **or** 64-bit. Read a 64-bit one as 32-bit and you get zero-length arrays, not an error -- animations silently came out 0.0 s long |
| [gw2-cloth-system.md](gw2-cloth-system.md) | the Verlet/PBD cloth solver, reconstructed |
| [gw2-cloth-weights.md](gw2-cloth-weights.md) | **every cloth piece stores its own bone weights** (`ModelClothData.groups`, group g = vertex g; all 9,210 pieces in the archive, never more than four bones). And a cape skin lists one model per race: we wore the human male's on everyone |
| [gw2-particle-system.md](gw2-particle-system.md) | baked emitters in MODL cloudData/lightData |
| [gw2-material-channels.md](gw2-material-channels.md) | what each channel of a model's textures means per shader (AMAT): the profile table the VRChat export is built on, plus a per-model survey. The same diffuse alpha is "interior weight" in one shader and "shine" in the next, so channels cannot be read without the AMAT |
| [gw2-shader-dyes.md](gw2-shader-dyes.md) | mounts dye **in the pixel shader**, not in a texture: a `dyemask` (RGBA = channels 1-4) and twelve `hsmnt*` affine rows in the MODL constants. The CPU dye matrix maps onto them exactly; also what a material/shader editing UI could change, and how |
| [bgfx-character.md](bgfx-character.md) | Ridwan Hidayatullah's upstream notes on character assembly in Game 1:1: the `PackCompositeV20` record offsets, blit-group order, `CharLightCurve` in AMAT 156199 PS 37, `TimeOfDay.x` and Sylvari glow. Castlemist's own editor after it: [character-editor.md](character-editor.md) |
| [character-editor.md](character-editor.md) | The Character Creation editor: what came from Ridwan's upstream editor (2d56a6f, 5028893, f2aa4fe) and what is ours: slot table, strict paste, bone pairing |
| [gw2-armor-atlas.md](gw2-armor-atlas.md) | the character atlas's 16 slots (`rectIndex` groups) per layout, measured on real meshes: slots 2 and 5 are the boot and glove overlap meshes, Medium armor uses the Heavy layout, and ArenaNet's own UV sheet agrees |
| [gw2-engine-body-and-gear.md](gw2-engine-body-and-gear.md) | how the game builds a dressed character, read in the program: the layers of the skin picture, what each piece hides, seams, sockets that thick armor pushes out, back items, armor effects and dyes. With recipes for bare hands under bracelets, an outfit closet and a dye helper, and where Castlemist differs |
| [skin-infusions.md](skin-infusions.md) | the infusions that change how a character looks: from the item to its effects, which material each takes on which race, and how the client lays the colour on |
| [gw2-blend-shapes.md](gw2-blend-shapes.md) | the 406 models with blend shapes of their own (face forms, breaking props, gliders), how they are stored, the clips that move them, and that none is a viseme |
| [gw2-saved-looks.md](gw2-saved-looks.md) | the game's 45 bytes for one look, byte by byte; what a homestead layout keeps for an armor stand and a weapon display, and where the game puts the figure and the weapon; `CFP1-` face codes |
| [gw2-face-morphs.md](gw2-face-morphs.md) | the character creator's face sliders: the content records (type 137), names, ranges, the shapes and bones they move, and how exports carry them. Found by Ridwan Hidayatullah, checked again here |
| [gw2-model-lods.md](gw2-model-lods.md) | index-buffer LODs inside one MODL, where the switch distances live (prp2 lod1/lod2, MODL lodOverride), and how to export them for a Unity LODGroup. Amended 2026-10-17: the client's own rule and the three maps' LOD coverage. Amended 2026-12-29: all models counted, per era |
| [poiyomi-10-importer.md](poiyomi-10-importer.md) | Poiyomi Toon 10 facts for the Unity importer: shader name, exact property names, presets, keywords and locking, and the editor APIs that build materials and a prefab. §6 (2026-10-17): Poiyomi Pro 10 and 11 shader names, how the version is told apart, and locking |

## Maps

| note | what it settles |
| ---- | --------------- |
| [gw2-map-names.md](gw2-map-names.md) | where a map's name is in the archive: the content database's map objects and the text files, in five languages |
| [asset-names.md](asset-names.md) | the names of items, skills, skins and more in the game's own text: each type's field, how a moved one is noticed. First found by Ridwan Hidayatullah |
| [gw2-map-markers.md](gw2-map-markers.md) | where the world map's waypoints, vistas, hearts, hero and mastery points and named areas are in the content packs, counted and compared with the web API |
| [gw2-engine-world-map.md](gw2-engine-world-map.md) | how the game draws its world map (2026-12-30): which name shows at which zoom, **which picture belongs to which floor and zoom**, the water recipe (the alpha is depth, not see-through), floors and the `area` chunk, **2,092 pictures of building insides**, marker sizes and states, the compass, and where Castlemist differs |
| [gw2-live-position.md](gw2-live-position.md) | the running game's MumbleLink block: who makes it, what the game writes, and the way into map space, proved in the program and against 282 vistas players recorded |
| [gw2-game-clock.md](gw2-game-clock.md) | the game's time of day from the real time: a two-hour day, the two cycles in the archive, and which maps use the second |
| [gw2-map-routes.md](gw2-map-routes.md) | the net of points and links the game's guide arrows run on in the cities: fields, directions, costs, which map has which, and the checks against the ground |
| [gw2-map-metadata.md](gw2-map-metadata.md) | the mMet list of every map id with its type number, and which type names the web API confirms |
| [gw2-map-overrides.md](gw2-map-overrides.md) | what a map can change on the objects it places (textures, shader values, colour, material set, hidden parts), counted over all 289 maps, and which outputs use it |
| [gw2-map-layers.md](gw2-map-layers.md) | how the shaders of map objects lay decals, snow and dirt maps over the first texture, counted over all 289 maps, and how that sum is read off the shader |
| [gw2-map-scene.md](gw2-map-scene.md) | prop placement out of mapc/area prp2, and what the first map viewers taught (up is −Z, see gw2-world-frame) |
| [gw2-world-frame.md](gw2-world-frame.md) | the world's frame: Z-up map space, units, bounds, and the conversions to Unity and Blender (measured with the frame probe) |
| [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md) | converting GW2 terrain, foliage (zon2), trees and decals to Unity Terrain for VRChat (Built-in, PC/Quest): mapping, pipeline proposal, unknowns. §1.3 corrected 2026-10-18 to the client's zon2 decode, plus the zone scatter rule that reproduces all 4750 collider trees |
| [gw2-map-decals.md](gw2-map-decals.md) | `dcal`: the pictures a map prints on its ground and props. The client's rule, the flags, how the look is read, and counts over every map |
| [gw2-zone-tint.md](gw2-zone-tint.md) | the colour each plant takes from its zone layer (`hslRanges`), with the flags, counts and what is still ours |
| [gw2-terrain-heightmap.md](gw2-terrain-heightmap.md) | the heightmap is chunk-**tiled**, 35x35 verts at stride 32 with 3 overlapping. Read flat, terrain renders as a squeezed wavy mat |
| [gw2-proofs-materials.md](gw2-proofs-materials.md) | what the game puts into materials: dyes, lights, glow, shine, texture direction, blends and armor flags, each proven, wrong or open |
| [gw2-proofs.md](gw2-proofs.md) | what the UNPROVEN marks became on 2026-12-22: proven, likely or still open, with counts, and a ranked list of code changes |
| [gw2-colour-filter.md](gw2-colour-filter.md) | the glow, tint, saturation and colour table the game lays over each map's picture, by day, at night and under water |
| [gw2-proofs-maps.md](gw2-proofs-maps.md) | the same for maps (2026-12-29): water, ground, props, hulls, sky and rivers as the program does them, and what the owner can settle in the game |
| [gw2-engine-map-parts.md](gw2-engine-map-parts.md) | seven parts of the program's map code (2026-12-30): grass that moves when you walk, rivers and their depth pictures, the mirror pictures by place, what hides props, and two parts no map uses |
| [gw2-engine-map-drawing.md](gw2-engine-map-drawing.md) | how the game puts a map together (2026-12-30): **map states as a recipe** (festivals, keeps, guild halls: what to list, what is on at the start), decals, lamps by day and night and how many, prop distances, water surfaces and waves, compared with the Map Window |
| [gw2-engine-cameras.md](gw2-engine-cameras.md) | every camera of the game (2026-12-30): **the player's camera as a recipe that can be built from the note alone**, mounts, which cinematic file is the flight of which vista, the framing of previews and of character creation by race, spectator, shake, and where Castlemist differs |
| [gw2-engine-last-picture.md](gw2-engine-last-picture.md) | what the game does to a map's picture after drawing it (2026-12-30): shadows, corner shadows, light pass, light adjustment, blur, light rays, glow and edge smoothing with all numbers, **the picture chain of a map** and **a portrait like the game's** as recipes, and where Castlemist differs |
| [gw2-engine-gadgets.md](gw2-engine-gadgets.md) | things in the world that act (2026-12-30): gadget kinds and who picks their clips, every field of a homestead decoration, props whose rest clip moves, map states, platforms and doors, and what Castlemist shows differently |
| [gw2-proofs-sound.md](gw2-proofs-sound.md) | what the sound numbers mean and what the game does with them: volume, distance, areas, music, echo, ground, script commands; read in the program |
| [gw2-sky.md](gw2-sky.md) | how GW2 draws its sky: the hemicube skybox, sky layers, the axis map to Unity, and (amendment 2026-10-17) haze, the material card and the approximate sky the Map Window and `--sky-approx` use |
| [gw2-sky-motion.md](gw2-sky-motion.md) | how the sky moves: turning cards, moving textures, flipbooks, sliding clouds; where lens flares stand, fade and hide; counts over all maps |
| [gw2-map-shadows.md](gw2-map-shadows.md) | the `mpsd` baked sun shadow: a tiled 16-bit depth picture seen from the sun, its tile packing, the proof against two maps' terrain, and how the client and the Map Window draw it |
| [gw2-map-lighting.md](gw2-map-lighting.md) | the per-map env sun and fill rig, and the tone mapping that stopped props blowing out to white |
| [map-game-look-plan.md](map-game-look-plan.md) | design note for the Map window's In-game mode: what terrain, water, foliage, animated props, fog and sky need on the game's shaders, what is proven, the frame order and the streaming budget |

## Shaders and the frame

| note | what it settles |
| ---- | --------------- |
| [gw2-bgfx-vendored-version.md](gw2-bgfx-vendored-version.md) | Castlemist pins upstream bgfx `2529e1a`, matching GW2 revision 8775 and API 128. The three fingerprints cover the vertex-layout attribute count, attribute type count and shader version |
| [gw2-shaders-dxbc.md](gw2-shaders-dxbc.md) | the game's DXBC shaders live in AMAT entries and load in D3D11 |
| [gw2-exe-shaders.md](gw2-exe-shaders.md) | ~2275 more bgfx blobs are embedded in the exe; how they are ordered |
| [gw2-amat-shader-roles.md](gw2-amat-shader-roles.md) | an AMAT holds *every* frame-pass shader. Picking the normal pre-pass is what renders models flat green, and `shaderPassFlags` cannot tell you which is which |
| [gw2-amat-effect-selection.md](gw2-amat-effect-selection.md) | technique = quality level, effect keyed by token64, and blend state comes only from `effect.renderState` |
| [gw2-frame-pass-order.md](gw2-frame-pass-order.md) | each model is drawn **twice**, linked by a screen-space light buffer. Opaque materials are alpha-cutout at 0.25 and the output alpha is a stencil id |
| [gw2-engine-uniform-values.md](gw2-engine-uniform-values.md) | measured values of the engine-global uniforms. Component order matters; wrong order renders dark and flat |
| [gw2-uniform-hash.md](gw2-uniform-hash.md) | the uniform-name hash is Murmur2A seed 0. MODL constant names are base-23 tokens (solved); the token inside the AMAT is neither, still open |
| [transparency-bug.md](transparency-bug.md) | two distinct causes of the same see-through look |
| [aurenes-fang-rendering.md](aurenes-fang-rendering.md) | Ridwan Hidayatullah's upstream investigation of Aurene's Fang (fileId 2596928) in Game 1:1: client RVAs for BgfxDraw/BgfxShader, the mesh/material/AMAT table, what PS 96 and the t12/t13/t15 inputs read, and **its X8 DDS files (pixel flags 0x40) must sample opaque**. Upstream names 1200316 and 2592479; measured here only 1200316 (flags 0x40, alpha mask 0xFF000000, padding bytes all 255 in the 2026-12 archive). Before/after pixel counts are his, against upstream `359f377` |
| [renderdoc-python-access.md](renderdoc-python-access.md) | why replay scripting has to go through `qrenderdoc.exe --python` |

## Text, audio and video

| note | what it settles |
| ---- | --------------- |
| [gw2-strs-decrypt.md](gw2-strs-decrypt.md) | packed strs are RC4 with a per-stringId key that exists only in the running client |
| [gw2-text-pack.md](gw2-text-pack.md) | how cntc content names and voice lines resolve through txtm/txtv/txtV |
| [gw2-voice-speakers.md](gw2-voice-speakers.md) | who speaks a voice line: content type 420 is a voice role (race and sex, no name), type 175 slots are the player's lines, type 176 slots name some speakers; why 13,534 variant voices have a sound file with no sound |
| [gw2-audio-banks.md](gw2-audio-banks.md) | ABNK voice banks and ASND sounds read by struct: one ten-voice group per bank, 165,880 encrypted voices, `otherData` is a nested MODL, and what the old MP3 frame scan got wrong |
| [gw2-sound-scripts.md](gw2-sound-scripts.md) | AMSP sound scripts field by field: bone, position, channel, loop, fades, start offset, curves and Bias; a scan of all 21,201 scripts, which enum names are proven by the tool's own script (84846) and which are guesses; footsteps by ground, the terrain table; the handlers' byte code: every instruction and function, and how it is run |
| [gw2-engine-character-effects.md](gw2-engine-character-effects.md) | **what makes a character sound and glow** (2026-12-30): the script per race and sex, steps by ground, feet and armor, dust, footprints, legendary auras, armor glow, emotes, and when and where a skill's effects play |
| [gw2-sound-echo.md](gw2-sound-echo.md) | the echo on the game's sounds: eleven stored reverbs (FMOD's own numbers, proven in the client), 176 rays that make the echo of a place from its walls and what they swallow, how much of each kind of sound goes into it, who turns a stored one on, and what a buss is |
| [gw2-sound-areas.md](gw2-sound-areas.md) | sound areas (content type 106): the shapes on a map that decide what you hear where, how they cover each other and fade, which map they are on, what a script plays once it is started, the parts of the day, and the distance rule for things placed large or small |
| [gw2-engine-sound.md](gw2-engine-sound.md) | the sound engine of the program: 30 kinds and their sliders, 74 mixes (fight, under water, cutscene, death), what ducks what and how fast, how many sounds play and who is dropped, distance and walls, random choice, music from track to track, and each difference to Castlemist |
| [gw2-chat-links.md](gw2-chat-links.md) | `&[base64]` links: what each of the 17 types holds, from the program and `Gw2.dat`, and what Castlemist does with it |
| [gw2-achievements.md](gw2-achievements.md) | achievements in the content packs: tiers, rewards, steps, flags and order, how groups and categories hold them, titles, masteries, mastery points and their place on a map, and the counts beside the public web lists |
| [gw2-gem-store.md](gw2-gem-store.md) | the Gem Store in the content packs: items, packages, story episodes and account upgrades, the two shops, what is in a box or a mount license, how a thing gets its group, and what only the server knows |
| [gw2-collectibles.md](gw2-collectibles.md) | mount skins, minis, novelties, gliders and outfits in the content packs: where each keeps its model, icon, name, dyes and item, how a mount is told from a chair, the counts beside the public web lists, and why the rest have none |
| [gw2-more-skins.md](gw2-more-skins.md) | jade bots, mail carriers, magic doors, fishing rods, gathering tools and finishers in the content packs: where each keeps its name, icon, model and dyes, and how a rider holds a glider |
| [gw2-books.md](gw2-books.md) | the game's books, letters and notes: what a book object holds, the Markdown text, the game's own book window with its paper and font, how pages come about, and why no item is named |
| [gw2-dialogs.md](gw2-dialogs.md) | what people say aloud (types 174 to 177): turns, lines, speakers, rank and waiting time, how much of it is locked; and why the talk window with its answers is not in the files |
| [gw2-transformations.md](gw2-transformations.md) | what a tonic, an elite skill or a mount turns you into (content type 414): the creature, its size, the armor, the skill on each key, the flags, what names it and why most are started by the servers, with checks against the web API and the wiki |
| [gw2-recipes.md](gw2-recipes.md) | crafting recipes in the content packs: every field of a recipe, what teaches it, the names and pictures of what it names, and the check against all 13,217 recipes of the public API |
| [gw2-stories.md](gw2-stories.md) | the stories in the order one plays them (content types 389, 68, 57, 341, 343): every field, who may play a quest, what comes before and after, which maps, talk scenes, cutscenes, lines and letters are its own, and what stays locked, with checks against the web API and the wiki |
| [aurenes-fang-skin-dependencies.md](aurenes-fang-skin-dependencies.md) | a weapon skin's sound package is a separate reference: skin 10702 links its MODL and an AMSP whose `lgnddraw` / `lgndstow` cues each pick from five ASND clips, which a preview of the model alone never loads |
| [gw2-bink-video.md](gw2-bink-video.md) | KB2i/KB2j playback through the game's own DLL, and why seeks are expensive |
| [gw2-fonts.md](gw2-fonts.md) | the bitmap font table (AFNT) and its headerless glyph files, both worked out from the bytes: 13 character ranges per font, run-packed grey or two-level glyphs. How typed text is spaced with them. Also the TrueType, WOFF and EOT fonts, and what is still not proven |
| [gw2-asset-path-conventions.md](gw2-asset-path-conventions.md) | how assets are filed and named, from the 9,252 real model paths: rig-family folders, `Anim` folders, `ignore:` bones, one sound script per model keyed by clip names, and 1 unit = 1 inch |
| [gw2-cinematic-tracks.md](gw2-cinematic-tracks.md) | CSCN curves and flags, group type 14 in v35 and v36, and how a scene plays: axes, angles, tangents, clips |
| [gw2-scene-video-subtitles.md](gw2-scene-video-subtitles.md) | **subtitles are called "chatter lines"** — searching for `subtitle` or `caption` finds nothing. 201 line types, each with a near/far duration picked by whether you are targeting the speaker. Also: Bink movies stream through the asset system, not off disk |

## The client itself

Not used by castlemist. Kept because the questions recur and the answers cost
real time to establish.

| note | what it settles |
| ---- | --------------- |
| [gw2-login-flow.md](gw2-login-flow.md) | the three-gate STS / Portal / AuthSrv login and where credentials are actually validated |
| [gw2-map-loader-gates.md](gw2-map-loader-gates.md) | the 13-state map loader, and which two states are genuinely server-gated |
| [emu-ghidra-migration.md](emu-ghidra-migration.md) | what ties `tools/emu` to IDA (its addresses, not its code), proof that the RC4 patch VA is already stale on both installed clients and that a byte signature finds it on both, how little of the IDA annotation export survives a patch, and the plan to move to Ghidra |
| [gw2-net-crypto.md](gw2-net-crypto.md) | per-connection RC4 over MsgConn, keyed through the TLS/RSA handshake |
| [gw2-param-system.md](gw2-param-system.md) | the 194-entry command-line table. `-map` exists but is never read |

## About this program

| note | what it settles |
| ---- | --------------- |
| [print-export.md](print-export.md) | how an open game model becomes one closed body for a 3D printer: the ways tried with their numbers, the steps, what see-through and glowing parts become, why particles stay out, results for twenty models checked in Blender, and the limits |
| [castlemist-app.md](castlemist-app.md) | the first viewer's feature log (July 2026): what was built and what it was checked on |
