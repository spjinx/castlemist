# NPC catalogue

**Characters > NPC catalogue**

Look up any creature or NPC in the game's data. There are more than 23,000.

| Part | Shows |
| --- | --- |
| **Families** | creatures by kind, such as Bear or Centaur |
| **Bodies** | creatures by the model they use |
| **NPCs** | the creatures in the row you picked |
| **About** | what the game file says about one creature |
| **Skills** | its skills, with icons |
| **Clips** | the body's animation clips |
| **What it uses** | its model, textures, scenes and texts |
| **Voice lines** | what it says |

## Find a creature

Type in the search box:

- a name, or part of one
- a family or a skill
- a number: the creature's id, or the id of a file or text it uses
- words it says

You can also pick a rank, or tick a box:

- **Named only** hides creatures without a name.
- **Has skills** hides creatures without skills.
- **Has a body to show** hides creatures with nothing to draw.

Pick a language to see the names and lines in it.

## Read its page

Pick a creature, then **About**. You see its rank, family, size, weapons and more.

- **(likely)** means we are not sure.
- The rank is the one in the game file. The game can change it in an event or a
  dungeon.
- The family is the game's own group. It is not always the race: a dungeon can
  put all its creatures in one family.
- The game file does not hold a creature's level or the maps it stands on. The
  game server sends those.

**Skills** lists what it can do, and where each skill comes from. Click a skill
and the creature does it in the [Skill preview](skill-preview.md#watch-a-creature-fight).
Click **Watch it fight** to see it use all its skills. A row marked **always on
it** opens in [All chat links](all-chat-links.md).

## See and hear it

Pick another tab under the list.

- **What it uses:** click a row to open the file in the main window.
- **Voice lines:** click a line to play it. Click again to stop.

The game locks many names and lines. Those say **Locked** and show their number.
Some locked lines still play.

The first time, reading the names and lines takes a few seconds.

## Open and save it

- **Download names** names the minipets.
- **Open model** shows the NPC in the main window.
- **Wear this look...** puts the NPC's clothes, or all of its look, on a
  character in [Character Creation](character-creation.md#wear-an-npcs-look). It is
  gray for monsters and for NPCs with a model of their own.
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
