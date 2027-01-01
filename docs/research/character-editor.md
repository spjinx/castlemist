---
id: character-editor
type: research
title: "Character Creation editor: what came from upstream and what is ours"
topics:
  - character-assembly
  - equipment
confidence: unassessed
validation: unassessed
provenance:
  - upstream castlemist 2d56a6f, 5028893 and f2aa4fe (Ridwan Hidayatullah, MIT), read from git objects only
  - three reviews of the upstream changes
implementation:
  - include/castlemist/render/character_rig.h
  - include/castlemist/ui/char_editor_source.h
samples:
  - fileId:2596928
---

# Character Creation editor

**Credit.** The Character Creation editor was designed and first built by
**Ridwan Hidayatullah** in upstream castlemist (MIT):

- `2d56a6f` added the editor: a race rig on the Game 1:1 surface, clip
  playback, thirteen equipment slots, weapon sockets and grips, piece and skin
  tint, and base-draw hiding (`src/ui/character_dialog.cpp` there).
- `5028893` added strict skin chat-link paste, race variants, weapon fixtures
  and the exposed skin, face and glow path.
- `f2aa4fe` added speed controls in character mode.

His research notes are in [bgfx-character.md](bgfx-character.md).

Castlemist's editor is a separate implementation that follows his design. It
does not copy his code:

- **Shell.** It runs in the Slint shell, under the name `char_editor`. Our
  `character_dialog.cpp` is still the Character Ripper.
- **Command id.** It has its own id, 1025. Upstream's ids 1016 and 2135–2142
  are already taken in our tree.
- **Its own 3D pane.** Upstream draws on the main window's Game 1:1 surface, and
  so did ours at first. Now the window has a Game 1:1 view of its own
  (`gw2bgfxview::create_view`, `ui/game11_surface.h`): one device, one state per
  view, so the main window keeps its picture. Full, Plain, Wire and Shader show
  the same character put together by the Ripper (`ui/char_creator.h`).
- **Wardrobe.** The searchable list of skins follows his wardrobe (`92f9ed7`,
  `src/ui/detail/wardrobe.h`): match to the race once, find by a part of the name
  or by the exact number. Ours asks the content map what a skin is, not an API
  catalogue, and reads the icons on a worker (`ui/char_wardrobe.h`).
- **Random buttons.** The idea follows his random character (`e86ebf4`). The
  picks are our own (`ui/char_random.h`): from our wardrobe's rows and the
  race's look options, with a seed, and one step back for each click.
- **Our own parts.** It reuses our Composite parser (`format/composite.h`), the
  Ripper's armour atlas (`ripper/armor_preview.h`), our chat-link decoder
  (`format/chat_link.h`), the content map, and our existing Game 1:1 surface.
  Upstream instead carries its own copies of the catalog and the content map.

## Facts taken from upstream

These are upstream's facts, each re-checked against our own code before use.

- **Composite types to slots** (`componentSlot`):
  - 5 → face
  - 6 → hair
  - 8 → boots
  - 9 → chest
  - 10 → gloves
  - 11 and 13 → head
  - 12 → legs
  - 14 → shoulders

  Bare-body parts (types 0–3), beards (4) and ears (7) fill no slot.
  See `render::character::slot_for_composite_type`.
- **Strict skin-link paste** (`characterLookup`):
  - type `0x0A`;
  - exactly five bytes;
  - the reserved byte is zero;
  - the id is not zero.

  His input vectors are in `tests/test_ui_char_editor.cpp`. Ours also takes
  item links (`0x02`), whose length must match the flags, and outfit links
  (`0x0B`). It rejects any base64 that does not re-encode to itself.
- **Fixtures.**
  - Weapon fixture: Aurene's Fang, model fileId 2596928, held in the main hand
    and, for dual wielding, in the off hand as well.
  - Rigged base: 16120.

## Bone pairing

The socket and grip pairs are the Character Ripper's
(`ripper/assemble.cpp`: `kRightHand`, `kLeftHand`, `kStow`, `kBackStow`). The
editor therefore holds a weapon where the export puts it. Upstream tried
`bone:WristR` / `bone:HandR` as fallbacks. We do not: a rig with no action
point fails with a message, and the user can pick a socket by hand.
