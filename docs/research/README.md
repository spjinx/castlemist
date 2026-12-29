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
| [gw2index-tool.md](gw2index-tool.md) | what the index records and why compression truth has to be verified rather than read off the flag |
| [gw2mcp-server.md](gw2mcp-server.md) | the CLI/MCP split over the dat tooling |
| [curated-test-ids.txt](curated-test-ids.txt) | known-good fileIds per format, with their type, the fixtures the `dat` test suite asserts against |
| [gw2-ida-naming-coverage.md](gw2-ida-naming-coverage.md) | how far the IDB naming pass got, what was deliberately left, and the prioritised worklist. Read before starting more RE |
| [gw2-cmp-img-symbol-map.md](gw2-cmp-img-symbol-map.md) | named IDA symbols for the Compress and image-decode clusters, recovered from the binary's embedded Perforce source paths. **The addresses in the older notes are from a previous build and no longer resolve** |
| [gw2-decode-walkthrough.md](gw2-decode-walkthrough.md) | plain-English tour of both stages, dat entry to pixels. Start here if you are not a reverse engineer |
| [gw2-chatlink-token-hash-map.md](gw2-chatlink-token-hash-map.md) | named symbols for chat links (the full 17-entry decoder table), Base64, CRC-32/32C and Murmur2A. **Token has two schemes, not one** — 32-bit base-23 and a 64-bit 5-bit-per-char packing |
| [gw2-strs-crypt-symbol-map.md](gw2-strs-crypt-symbol-map.md) | named symbols for the strs text pipeline: RC4, the 8→20 key expansion, the bit-unpack decoder, the runtime key map. RC4 is symmetric, so there is no separate encrypt function — and both retail hook signatures still match |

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
| [gw2-animation-banks.md](gw2-animation-banks.md) | **a rigged model does not contain its animation** — it keeps a zeropose and *imports* the rest by fileId through `ModelFileAnimationBank.imports`. The imported files have no bank and no token64: one Granny clip sits inline. Also the rigid attach (bindings, no vertex weights) that leaves a sword hanging in the air |
| [gw2-anim-blend-trees.md](gw2-anim-blend-trees.md) | **GW2 has real blend trees**, ArenaNet's own (Granny only mixes the poses). The state machine (`anic` 98781) plays clips or blend trees (content type 101, by GUID); `actionData` is a 5-way variant, not a dword. Blend-op types, the parameter switches, and clip ids as slot templates (`_gmrun____f`) |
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
| [skin-infusions.md](skin-infusions.md) | the infusions that change how a character looks: from the item to its effects, which material each takes on which race, and how the client lays the colour on |
| [gw2-blend-shapes.md](gw2-blend-shapes.md) | the 406 models with blend shapes of their own (face forms, breaking props, gliders), how they are stored, the clips that move them, and that none is a viseme |
| [gw2-face-morphs.md](gw2-face-morphs.md) | the character creator's face sliders: the content records (type 137), names, ranges, the shapes and bones they move, and how exports carry them. Found by Ridwan Hidayatullah, checked again here |
| [gw2-model-lods.md](gw2-model-lods.md) | index-buffer LODs inside one MODL, where the switch distances live (prp2 lod1/lod2, MODL lodOverride), and how to export them for a Unity LODGroup. Amended 2026-10-17: the client's own rule and the three maps' LOD coverage. Amended 2026-12-29: all models counted, per era |
| [poiyomi-10-importer.md](poiyomi-10-importer.md) | Poiyomi Toon 10 facts for the Unity importer: shader name, exact property names, presets, keywords and locking, and the editor APIs that build materials and a prefab. §6 (2026-10-17): Poiyomi Pro 10 and 11 shader names, how the version is told apart, and locking |

## Maps

| note | what it settles |
| ---- | --------------- |
| [gw2-map-names.md](gw2-map-names.md) | where a map's name is in the archive: the content database's map objects and the text files, in five languages |
| [asset-names.md](asset-names.md) | the names of items, skills, skins and more in the game's own text: each type's field, how a moved one is noticed. First found by Ridwan Hidayatullah |
| [gw2-map-metadata.md](gw2-map-metadata.md) | the mMet list of every map id with its type number, and which type names the web API confirms |
| [gw2-map-overrides.md](gw2-map-overrides.md) | what a map can change on the objects it places (textures, shader values, colour, material set, hidden parts), counted over all 289 maps, and which outputs use it |
| [gw2-map-layers.md](gw2-map-layers.md) | how the shaders of map objects lay decals, snow and dirt maps over the first texture, counted over all 289 maps, and how that sum is read off the shader |
| [gw2-map-scene.md](gw2-map-scene.md) | prop placement out of mapc/area prp2, and what the first map viewers taught (up is −Z, see gw2-world-frame) |
| [gw2-world-frame.md](gw2-world-frame.md) | the world's frame: Z-up map space, units, bounds, and the conversions to Unity and Blender (measured with the frame probe) |
| [gw2-terrain-to-unity.md](gw2-terrain-to-unity.md) | converting GW2 terrain, foliage (zon2), trees and decals to Unity Terrain for VRChat (Built-in, PC/Quest): mapping, pipeline proposal, unknowns. §1.3 corrected 2026-10-18 to the client's zon2 decode, plus the zone scatter rule that reproduces all 4750 collider trees |
| [gw2-map-decals.md](gw2-map-decals.md) | `dcal`: the pictures a map prints on its ground and props. The client's rule, the flags, how the look is read, and counts over every map |
| [gw2-zone-tint.md](gw2-zone-tint.md) | the colour each plant takes from its zone layer (`hslRanges`), with the flags, counts and what is still ours |
| [gw2-terrain-heightmap.md](gw2-terrain-heightmap.md) | the heightmap is chunk-**tiled**, 35x35 verts at stride 32 with 3 overlapping. Read flat, terrain renders as a squeezed wavy mat |
| [gw2-proofs.md](gw2-proofs.md) | what the UNPROVEN marks became on 2026-12-22: proven, likely or still open, with counts, and a ranked list of code changes |
| [gw2-sky.md](gw2-sky.md) | how GW2 draws its sky: the hemicube skybox, sky layers, the axis map to Unity, and (amendment 2026-10-17) haze, the material card and the approximate sky the Map Window and `--sky-approx` use |
| [gw2-map-shadows.md](gw2-map-shadows.md) | the `mpsd` baked sun shadow: a tiled 16-bit depth picture seen from the sun, its tile packing, and the proof against two maps' terrain |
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
| [gw2-sound-scripts.md](gw2-sound-scripts.md) | AMSP sound scripts field by field: bone, position, channel, loop, fades, start offset, curves and Bias; a scan of all 21,201 scripts, which enum names are proven by the tool's own script (84846) and which are guesses; footsteps by ground, the terrain table and what is read from handler byte code |
| [gw2-chat-links.md](gw2-chat-links.md) | `&[base64]` links: two systems, classic header-dispatch and message-pack templates |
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
| [castlemist-app.md](castlemist-app.md) | the first viewer's feature log (July 2026): what was built and what it was checked on |
