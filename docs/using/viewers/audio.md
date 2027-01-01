# Sounds

Sound files are under **Sounds** in the tree.

## Single sounds

Click a sound to play it. Use the player to play, pause and seek.

## Soundbanks (ABNK)

A soundbank shows all its sounds in a table: format, length and size. Each row
has a **Play** and an **Export** button; locked (encrypted) sounds have
neither. Click a column title to sort.

## Voice bank index (ABIX)

Lists every voice bank. Pick a **Bank** to see its **Sounds of the bank**:
length, format and size for each.

![The voice bank index: banks on the left, the sounds of one bank on the right](../../assets/v064/audio-index.webp)

- **Hide encrypted** hides lines you can't play yet.

## Sound scripts (AMSP)

A sound script tells the game how to play sounds: which files, how loud,
which pitch. Castlemist plays it with **Volume** and **Pitch** sliders.

![A sound script with its sounds and the Volume and Pitch sliders](../../assets/v064/audio-script.webp)

Each sound says how it plays, in plain words:

- **Loops**: it plays over and over. Here it plays three times, or fewer if it is long.
- **Plays again 5 – 12 s after its end**: it waits, then plays again.
- **High priority**: it wins when too many sounds play.
- **At most 2 at once**: no more than two copies play together.
- **Fades out over 0.5 s**: it gets quiet slowly.

A sound with no words is a normal one. A sound that sits on a bone shows it:
**on mouth**. Click a sound to read more. Open it with the arrow to see its
volume, pitch, files and every stored number.

### Echo

In the game, sounds echo: long in a cave, hardly at all in a field. Tick
**Echo** under the sliders to hear a sound that way.

![A sound script with Echo on](../../assets/v064/audio-echo.webp)

- Pick a place next to it, like **Cave** or **City**. If the script turns on an
  echo itself, that one is on top.
- Castlemist uses the game's own numbers, but not the game's own echo. It comes
  near and is not the same.
- Some sounds never echo in the game, like music. Then it says so.
- With **Echo** off you hear the sound as it is stored.

To see all the game's echoes, open the audio settings script (base ID 111904) and
its **Echo** tab.

Many scripts also use a shared one. Then you see **Also uses the shared
script**. Press **Show** to jump to its sounds at the end of the list, or
**Open** to go to that script.

A model's sounds are in its **Details**: first its own, then the shared ones.
Press the arrow next to a script to open it.

Creatures have step sounds for each ground. Pick a **Ground** (Sand, Snow,
Grass ...) to see its steps and hear one.

### Handlers

A handler is a small program in the script. It picks the sound: one step on
sand, another on stone. Click the **Handlers** tab to see them.

![A handler with its choices](../../assets/v064/audio-handlers.webp)

- Click a handler. If it can pick, you see choices above the list, like
  **Ground**, **Feet** or **Who**. Click one to hear that sound.
- **Feet** are bare feet, hard shoes, soft shoes or paws.
- The line below says which sound it plays now.
- Click the arrow next to a handler to read what it does, step by step.

Some things only the running game knows, like which map you are on. Then the
line says so.

**Try it:** open base ID 820756, click **Handlers**, then *hwalkheel*.

### Makes others quieter

Some sounds turn others down while they play. When a story voice speaks, the
music gets softer. Such a script has the tab **Makes others quieter**. It shows:

- who gets softer, and how much
- how close you must be
- how fast it goes down and comes back

Some scripts get these numbers only while the game runs. Then the tab says so.

**Try it:** open base ID 756922.

### Mixes

The game has a mix for a fight, for under water, for a cutscene, for when you
are down, and more. A mix makes some kinds of sound softer or dull.

Open the audio settings script (base ID 111904) and click **Mixes**. Open a mix with the arrow to see what
it does to each kind of sound.

Values marked **UNPROVEN** or **(guess)** are guesses.

## Videos

Cinematics have their own viewer. See [Cinematics](cinematics.md).

**See also:** [Command line: sound and text](../../cli/audio-text.md).
