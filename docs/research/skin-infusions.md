---
id: skin-infusions
type: research
title: "Infusions that change how a character looks"
topics:
  - equipment
  - materials-shaders
confidence: high
validation: partially-validated
provenance:
  - content packs 1282830 to 1282861 of a live Gw2.dat, December 2026
  - the 64-bit client, read as machine code (functions named below)
implementation:
  - include/castlemist/format/infusions.h
  - include/castlemist/ripper/infusion.h
samples:
  - items 77274, 79639, 81612, 81761, 88522, 89005, 89010, 90966, 94481
---

# Infusions that change how a character looks

Which items are infusions, what each does to which race, and how the client
draws it. Measured on 2026-12-28 and 2026-12-29. Guesses are in their own part
at the end.

Showing an infusion on the character was Ridwan Hidayatullah's idea (upstream
castlemist, commit a58cce7, MIT). Upstream has a table of 14 infusions with
colours matched by eye and patterns of its own. Nothing of that table is used
here: everything below comes from the game's files.

## The list

383 items have such an effect. Items with the same effect are the same look
with other stats, mostly eight of each. That makes 48 looks. On
every race and sex 27 of them change the surface. The others only add something
around the body. No look does nothing on any of the ten.

| Kind | Looks (one item id each) |
| --- | --- |
| a colour blended over the body | Phospholuminescent 79639, Winter's Heart 79943 |
| a colour multiplied into everything | Polyluminescent Undulating 81612, 81624, 81641, 81809, Abyssal 94010 |
| a light along the edges | Polysaturating Reverberating 89005, 89007, 89026, Mystic 90966, 90961 |
| another material on skin, fur or hair | Celestial 81761, 81783, 81991, Ember 85388, Snow Diamond 86401, Crystal 88522, Toy-Shell 89382, Heart of the Khan-Ur 91897, Frost Legion 93720, Deldrimor Stoneskin 94481, Echo of the Dragonvoid 97993, Mote of Darkness 99869, Jotun 101124, Arcane Flow 101199, Volatile Ascension 109921 |
| only models around the body or at the eyes | Ghostly 77274, Moto's Bauble 78012 and 78016, Chak 81616, Queen Bee 81638, Liquid Aurillium 81715, Festive Confetti 84871, Peerless 91140, the dragon eyes 94928 to 94935, Imperial Everbloom 98083, Clockwork 99195, Silent Symphony 99914, Possession 100008, Bloodstone 104340, Ethereal Sea-Life 105450, Chromatic Bubbles 105717, 106901, Seer Transcendence 109243 |

90961 and 106901 have no readable name in this archive.

## From the item to its effects

All offsets are into the content object's record.

- **Item**, type 35. +44 is 23 for an upgrade component. +216 is 16 for an
  infusion (32 is an enrichment). +64 is the icon's file. +192 points to an
  object of type 37, whose +80 points to a skill.
- **Skill**, type 64. It names effects of type 183 itself, or through named
  slots: a slot is a pointer with the pointer to its name 24 bytes before it.
- The slot's name says who it is for: `CharrEffectBuff`, `AsuraEffectBuff`,
  `NonCharrBuff`, `EffectBuffCharrNorn`, `Effect Human F` and so on.
  `NormalEffectBuff` and `EffectBuffDefault` are for whoever has no slot of
  their own. `MyEffect` is for everybody.
- **Effect**, type 183. +40 is its kind: 1 and 11 hold other effects, 0 is a
  sound, 5 changes materials, 6 hangs a model on the character.

### Kind 5, materials

| Offset | Is |
| --- | --- |
| +132 | how the colour is laid on, see below |
| +144 | a colour, AARRGGBB |
| +148 | priority, signed |
| +168, +176 | pointer and count of **swaps**, 80 bytes each |
| +184, +188 | fade from and to |
| +192, +200 | pointer and count of **tints**, 48 bytes each |

A swap: +8/+16 the material tokens it takes only, +24/+32 the ones it skips,
+40 the AMAT file, +48/+56 its textures (token64 and file, 16 bytes; no file
means the character's own atlas), +64/+72 its constants (token32 and a colour or
a pointer to a curve, 16 bytes).

The textures are listed by name, in no fixed order. The AMAT's shaders ask for
them by number: the place in the AMAT's own names (GRMT `texTokens`). 11 of the
18 AMATs that swaps name have another order or more names than the swap lists.
The Celestial ones are listed as `triplaner`, `perturb`, `starfield`; their AMAT
has `triplaner`, `perturb`, `diffuse`, `starfield`. By place alone the stars are
drawn from the wrong picture.

A tint: +0/+8 the tokens it takes only, +16/+24 the ones it skips, +32 a curve,
+40 how it is laid on.

A curve: +0/+8 its keys, +16 a period in ms, +32 the colour when it has no keys.

The tokens are the model material's own: `skin`, `hair`, `hairtan`, `eye`,
`eyelash`, `armor`, `armoropaque`, `fx`. A charr's fur is `hair` and a
sylvari's hair is `skin`. That is why one infusion has other lists for charr.

### Kind 6, models

+96 is where it hangs (`aura`, `root`, `eyel`, `eyer`, `head`, ...), +104 a
sound, +120 the model, +136 a clip, +152/+156 a scale and +164 a speed.

## How the client draws it

Read in the 64-bit client: the choice of the tint at 0x141361e10, of the swap
at 0x141362400.

- The number at +132 or +40 picks another effect of the same AMAT file, by its
  token.

| Number | Effect | Token | What its shader does with the colour `c` |
| --- | --- | --- | --- |
| 0 | `add` | 0x1081 | lit + c |
| 1 | `blend` | 0x471582 | goes from lit to c by c's alpha, after the light |
| 3 | `mod x` | 0x18011ED | 2 x lit x c |
| 5 | `rimlight` | 0xA20E963532 | adds c by the angle to the camera |
| 6 | `transparent` | 0x51C59061370654 | see-through |

- The colour goes to the shader as `fxclr`: the bytes over 255, and for the
  edge light four times that less two.
- Its strength is one less the fade. The fade ends at 0 in every infusion, so
  worn for a while it is at full strength.
- For each material the tint with the highest priority wins, and the later one
  of two equal ones. Swaps have the same check of their own, so a material can
  get a swap and a tint. Snow Diamond and Crystal do that to hair.
- So several infusions worn at once are not mixed on one material. Models
  around the body do add up.

## What castlemist does with it

- One infusion at a time. A character read from an account starts with the one it
  wears; everything else starts with "None". Worn on several pieces, the one with
  the highest priority on a surface shows, and of equals the later one: that is
  our rule, not checked beside the running game.
- **Game 1:1** gives the client's own shaders the swap and the colour.
- **Full** and the exports work the same shaders out once, on the atlas. The
  part that is there without light becomes the glow, the rest the base colour.
  What comes out is the mean of three sides, in the strength of light that Game
  1:1 has (from all sides 0.66, sun 1, back light 1.5). In an even light Crystal
  is black, and stone half as bright as beside the skin in Game 1:1.
- Measured on a human woman, the mean colour of the skin in Game 1:1 and in the
  file: 9 of 13 patterns are within 30 of 255. Crystal is darker in the file
  (139, 73, 211 against 82, 26, 157). Jotun, Frost Legion and Arcane Flow are
  brighter, by up to 46.
- The atlas's alpha is the game's own there. It is where the skin takes a
  pattern; the exported atlas has only holes in it.
- The shaders for cloth and armour read the game's light buffer. It is a flat
  grey here, with no lamp's highlight in it.
- Left out, and said in the export's report: models around the body and at the
  eyes, the light along the edges, and any movement of a pattern.
- A swap that brings its own bumps (Toy-Shell, Crystal, Deldrimor) keeps the
  body's bumps in the exports.

## Guesses

- **Curves.** The last key is used. Whether the client repeats a curve or stops
  at its end was not found out. It matters for the glow of Heart of the
  Khan-Ur, which goes from 0 to full.
- **Constants.** The colour's bytes are taken as x, y, z and w over 255. That
  fits every value seen, but the function that does it was not found.
- **Weapons and back items** stay as they are. The token lists that take
  "everything" would reach them if the client gives them the effect too. That
  was not checked in the game.
- **Names the swap does not list** get the character's own atlas, the same as
  the ones listed without a file.
- **No picture from the game** was compared with these.
