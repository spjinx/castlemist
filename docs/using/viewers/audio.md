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

![The voice bank index: banks on the left, the sounds of one bank on the right](../../assets/v060/audio-index.png)

- **Hide encrypted** hides lines you can't play yet.

## Sound scripts (AMSP)

A sound script tells the game how to play sounds: which files, how loud,
which pitch. Castlemist plays it with **Volume** and **Pitch** sliders.

![A sound script with its sounds and the Volume and Pitch sliders](../../assets/v060/audio-script.png)

Each sound says how it plays, in plain words:

- **Loops**: it plays over and over. Here it plays three times, or fewer if it is long.
- **Repeats after 5 – 12 s (guess)**: it likely waits, then plays again.
- **High priority**: it wins when too many sounds play.
- **At most 2 at once**: no more than two copies play together.
- **Fades out over 0.5 s**: it gets quiet slowly.

A sound with no words is a normal one. A sound that sits on a bone shows it:
**on mouth**. Click a sound to read more. Open it with the arrow to see its
volume, pitch, files and every stored number.

Many scripts also use a shared one. Then you see **Also uses the shared
script**. Press **Show** to jump to its sounds at the end of the list, or
**Open** to go to that script.

A model's sounds are in its **Details**: first its own, then the shared ones.
Press the arrow next to a script to open it.

Creatures have step sounds for each ground. Pick a **Ground** (Sand, Snow,
Grass ...) to see its steps and hear one.

Values marked **UNPROVEN** or **(guess)** are guesses.

## Videos

Cinematics have their own viewer. See [Cinematics](cinematics.md).

**See also:** [Command line: sound and text](../../cli/audio-text.md).
