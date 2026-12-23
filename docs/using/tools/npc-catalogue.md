# NPC catalogue

**Tools > NPC catalogue...**

Every creature and NPC in the game's data.

| Part | Shows |
| --- | --- |
| **Creatures** | each body type, and how many NPCs use it |
| **NPCs** | the NPCs with that body, and their weapons |
| **Clips** | the body's animation clips |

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
