# NPC catalogue

**Tools > NPC catalogue...**

Every creature and NPC in the game's data.

| Part | Shows |
| --- | --- |
| **Creatures** | each body type, and how many NPCs use it. **All bodies** has everyone |
| **NPCs** | the NPCs with that body |
| **Clips** | the body's animation clips |
| **What it uses** | its model, textures, scenes and texts |
| **Voice lines** | what it says |

## Find an NPC

Type in the search box:

- a name, or part of one
- a number: the NPC's id, or the id of a file or text it uses
- words the NPC says

Tick **Named only** to hide NPCs without a name. Pick a language to see the
names and lines in it.

## See and hear it

Pick an NPC, then a tab under the list.

- **What it uses:** click a row to open the file in the main window.
- **Voice lines:** click a line to play it. Click again to stop.

The game locks many names and lines. Those say **Locked** and show their number.
Some locked lines still play.

The first time, reading the names and lines takes a few seconds.

## Open and save it

- **Fetch names (GW2 API)** names the minipets.
- **Open model** shows the NPC in the main window.
- **Export...** saves the NPC as a `.glb`. If it wears armor, the file also
  has [the body under it](character-ripper.md#the-body-under-the-armor).
- Tick **Hide body under armor** to leave out the body parts that armor covers.
  It is off at the start. It works for both exports.
  The picture always looks like the game: the file has more than you see.
- **Export to Unity...** puts it in your Unity project's
  `Castlemist_Exports/NPCs`. See [Exporting](../exports.md#export-to-unity-project).

To add an NPC to a Unity map, see
[Unity: add an NPC](../../unity/worlds.md#add-an-npc).

**See also:** [Command line: NPCs](../../cli/characters.md#npcs).
