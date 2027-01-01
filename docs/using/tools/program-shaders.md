# Shaders in the program

**Tools > Shaders in the program**

A shader is a small program that draws one thing, like water or the sky. Some
of the game's shaders are not in `Gw2.dat`. They are inside the game's own
program, `Gw2-64.exe`. This window lists them and shows how they look.

![The window with a water shader picked](../../assets/v064/program-shaders.webp)

| Part | Does |
| --- | --- |
| **Tabs** | show one kind: vertex, pixel or compute shaders, or pictures |
| **Search box** | finds a shader by the values, textures and inputs it uses, by its likely use, or by its number |
| **List** and **Grid** | the grid shows bigger pictures and less text |
| **Likely use** | a guess, like Water or Shadows, from the names inside the shader. If those say nothing, it comes from the names in the game's own shader files |
| **Copies** | how many times the program has this shader |
| **Shader files** | how many shader files in your `Gw2.dat` have the very same code |
| **Right side** | the shader you picked: how it looks, what it takes, and its code as text |

1. Type what you look for, like `water` or `shadow`.
2. Click a shader to see it.
3. Click a number under **The very same code is in...** to open that
   [shader file](../viewers/shaders.md) in the main window.

Click a column's title to sort by it.

![The grid with a pixel shader picked](../../assets/v064/program-shaders-grid.webp)

## How a shader looks

The game's own code draws the picture. But a shader needs more than its code: a
shape, textures and values. Castlemist uses stand-ins for these. **So the game's
own look can differ.**

- **Pixel shaders** color a shape. They are drawn together with the vertex shader
  the game pairs them with, if there is one.
- **Vertex shaders** move the points of a shape. Gray lines show the shape as it
  was.
- **Compute shaders** work out a picture or numbers. Numbers are shown as bars.

| Button | Does |
| --- | --- |
| **Sphere**, **Box**, **Ground**... | puts the shader on another shape. Some shaders make their own shape and have no such buttons |
| **On screen**, **Color**, **Alpha**, **Depth**... | shows the other things the shader writes |
| **Save picture...** | saves what you see |
| **Go to its partner** | picks the shader it is drawn with |

Some shaders move, like water. They only move while you can see the window.

Some shaders write just one color, or only how far away things are. The text
beside the picture says so.

## Save them

- **Copy text** copies the code of the shader you picked.
- **Save text...** and **Save .dxbc...** save that shader.
- **Save all...** saves every shader in the list, with its picture. They go into
  a new folder, `gw2-exe-shaders`, with a table of them, `shaders.txt`. A
  shader's files share one name.

Drawing the pictures takes a while. You can go on using the window.
**Stop saving** ends it and keeps what is done. At the end it says how many
files and pictures it saved, and how many shaders have no picture of their own.

## Pictures

The **Pictures** tab shows the pictures inside the program: the start picture
of the game and its icons.

## Good to know

- Castlemist looks for `Gw2-64.exe` next to your `Gw2.dat`. If yours is
  somewhere else, click **Choose Gw2-64.exe...**.
- Castlemist only reads the program. It never starts or changes it.
- The game does not name its shaders. The number, like `3F2A91BC`, comes from
  the code. It stays the same after a game update if the code did not change.
- **Shader files** fills in after a while, when all of them were compared.
- The small pictures fill in while you look. The ones you see come first.
- The pictures use a part of the graphics card that is kept apart. If a shader
  stops it, only that picture is missing.

**See also:** [Command line: shaders in the game program](../../cli/lookup.md#which-shaders-are-in-the-game-program),
[Shaders](../viewers/shaders.md).
