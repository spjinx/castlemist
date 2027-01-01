# Cinematics

Cutscenes are under **Cinematics** in the tree.

## Timelines (CINP)

A cinematic file is a timeline. The viewer shows:

| Part | Shows |
| --- | --- |
| **Track groups** | the parts of the scene. Click one to see its tracks. |
| **Tracks** | each track's keys over time |
| **Dialogue** | the lines spoken, with time, speaker and voice |
| **Resources** | the files the scene uses. Click one to open it. |
| **3D** | the scene, played |

![A cinematic's timeline: track groups and their keys over time](../../assets/v064/cinematics.webp)

The command palette can switch between the timeline and the movie. Castlemist
remembers your pick: if you chose the movie, the next cinematic opens as a movie
too, also after a restart. Pick **Timeline** to go back.

Old cinematics open too. Castlemist reads every scene layout the game still has
(versions 6 to 36).

**Speaker** shows who says a line when the line's own text starts with a name,
like `Zojja: Stop right there!`. Many voiced lines do not say who speaks. For
those the column stays empty.

Open a group to see raw track types and inferred channel names. **Strong** means
linked tokens or synchronized light keys support the label. **Tentative** means
the group and value ranges suggest it. **Unknown** leaves the type uninterpreted.

- **Hide empty tracks** keeps tracks with any curve, flag or event key.
- **Keys & properties** lists static values, file references and every timed key.
  Events include both tokens, all four flags and all four values.
- **Swatches** appears for lights with matching key times on 7, 8 and 9: blue, green
  and red.

Dialogue times mark text loads, not when a line leaves the screen. The movie
shows and hides its lines as the scene says: see [Subtitles](#subtitles).

The reader counts repeated text references toward a scene limit of 65,536 entries
and 1,048,576 UTF-16 units. Exceeding either limit drops the text list and leaves
the timeline available. The dialogue list and the info text each have a
separate limit of 1,048,576 copied UTF-16 units. After that, lines show `[text truncated]`.

### Play a scene in 3D

Open the **3D** tab. Castlemist loads the scene's models, then its map. You can
press play as soon as the models are in. **Cancel** stops the loading and keeps
what is there.

- **Play** or Space starts and stops. Drag the bar to jump.
- **Scene camera** shows what the scene's cameras see, with their cuts.
- **Free camera** lets you look around: drag to look, W A S D to move, Q and E for
  down and up, Shift for faster. The mouse wheel moves you forward and back.
- **Look** changes how the scene is drawn. The time and the camera stay where they are.
- Fades to black or white show as in the game, but not with the free camera.
- Spoken lines play at their time, with their text under the picture.
- If the scene starts music, you hear it under the voices. It gets a bit softer while
  someone speaks. Films have it too: see [Music in a film](#music-in-a-film).

| Look | Key | Shows |
| --- | --- | --- |
| **Geometry** | 1 | plain gray shapes |
| **Materials** | 2 | textures in simple light |
| **Shader** | 3 | the game's own shaders |
| **In-game** | 4 | the game's shaders with the map's light, haze, sky and colors |

These are the same looks as in the [Map Window](../tools/map-window.md). Castlemist remembers your
pick for cinematics. The first time you pick **Shader** or **In-game** in a scene, it has to load
first: some seconds, or half a minute for a big scene. Until then you see **Materials**. In a big
scene **In-game** can be less smooth. Pick **Materials** for smooth playing.

A line under the picture says what is missing. Some things are never shown:

- your own character, and actors the game picks while it runs (they are counted)
- pictures, movies and effects laid over the screen
- sound effects
- leaves and grass, and moving parts of the map
- fire, smoke and other effects
- glows and colors that change while a model moves

If a model has no game shader Castlemist can read, it is drawn as in **Materials**. The line says
how many. In **Materials**, some see-through effects look solid. Pick **Shader** if one is in the way.

When the scene names no map, or the map is not in your archive, the models stand
on a plain floor. Without the index Castlemist cannot find the map: build it with
**File > Build Index DB**. Lights have the scene's colors there, but shine from where you
look: the direction in the file is not understood yet.

**Try it:** base id 611301. Soo-Won lies hurt in the Jade Sea, and Aurene comes to her.

**In-game** has the same finish as the Map Window: darker corners, shine on metal, smooth edges and shadows. Lamps
shine, those of the map and those the actors carry. The **Picture** button of the
[Map Window](../tools/map-window.md) counts here too. Pick **Low** there if a scene is not smooth. Until you pick one,
cinematics use **Medium**. **High** adds light rays from the sun.

Scenes that lie flat over the screen stay as they are.

People and things throw sharp shadows on what is near the camera. On a map they fall away from its
sun, and farther off the map's own soft shadows go on. Without a map the light comes from where you look, so the shadows
move with the camera. Actors that fade in or out have no shadow until they are fully there.

In **Shader** and **In-game**, shiny things on a map mirror the game's own pictures of the place. After a cut
they mirror the new place at once.

## Videos (Bink)

Videos play through `bink2w64.dll`, from your own game. Castlemist ships no
Bink files.

- If your game folder has `bink2w64.dll`, the setup window's **Use for
  videos** points Castlemist at it.
- Or set it in **Locations...** (**Bink video DLL**). See
  [Set up Castlemist](../tools/setup.md#locations).
- Or take it out of the archive. See
  [generating-data.md](https://github.com/spjinx/castlemist/blob/master/docs/generating-data.md#4-the-bink-runtime----bink2w64dll).

### Music in a film

Some films in the game have voices and noises only. The game plays their music beside them, and Castlemist does
the same. It goes with the film when you pause or jump, and it follows the film's volume and **Mute**.

For a film you open by itself, Castlemist needs the index to find its music.

### Subtitles

The **Subtitles** button is on when the video has lines you can read. It is gray
when there is nothing to show. The text beside it says why:

| Text | Means |
| --- | --- |
| **No subtitles** | the game has no lines for this video |
| **Subtitles locked: no text key** | the lines are encrypted and you have no key for them |
| **Subtitle text not found** | there are lines, but their text was not found |
| **Subtitles need the index** | build the index first |

**Some lines are locked** means the rest still show. Lines come in the language
of your text files, or in English when only the scene has the text.

The game does not say when some lines end. Those stay up long enough to read, or
until the next line. That part is a guess.

**See also:** [Sounds](audio.md),
[Command line: cinematic-tracks](../../cli/audio-text.md).
