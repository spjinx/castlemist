# Textures

![A loading screen texture with its details](../../assets/v064/texture.webp)

Every picture format in the game opens here: ATEX and its cousins, DDS, PNG,
JPEG and WebP.

## Controls

| Do | Button | Key |
| --- | --- | --- |
| Zoom | wheel, or the + and - buttons | + and - |
| Fit to the window | **Fit** | 0 or F |
| Real size | **1:1** | 1 |
| Move around | drag | arrow keys |
| Show one color channel | **R**, **G**, **B**, **A** | R, G, B, A |

Double-click to switch between Fit and 1:1.

The small squares set what shows behind a see-through picture: checker, black,
white, or **Color...** to pick your own. It is kept for next time, and it never
changes what you export.

## Atlases

World map tiles (PIMG) are many small pictures. Castlemist puts them
together into one picture.

![A world map atlas (PIMG): many map tiles in one picture](../../assets/v064/world-map-atlas.webp)

A big map shows whole right away, a little soft. Zoom in and the part you see
gets sharp as it loads. **Save picture…** saves the map as a PNG: pick a size
from the list. The biggest sizes are saved as several pictures. Press the
button again to stop a save.

### Water on the world map

A picture of the world map also says how deep the water is, in its alpha.
Castlemist paints the water with it, the way the game does. Two buttons choose:

| Button | You see |
| --- | --- |
| **Game's water** | the map as in the game |
| **As stored** | the file's own colors. The ground under the water shows |

**Save picture…** saves what you see. **A** shows the depth alone: black is
land. Pictures without water have no such buttons. In a narrow view there is one
button, **Water**.

### What a picture is

The name says it, like `Tyria (Surface), floor 1, explored, zoom 1` or
`Inside a building, Divinity's Reach, floor 2`. You can search for these names
too. Zoom 0 is the finest. A single map tile says which picture it is a part of.
The first time, the names take a few seconds. The corner says so, and then the
picture is drawn again.

## Map shadows

A map shadow (mpsd) shows the map as the sun sees it. Dark is close to
the sun. Light is far away. Clear spots have no shadow. The label names
the map it belongs to.

## Many textures at once

To browse every texture as thumbnails, open the
[Texture Gallery](../tools/texture-gallery.md).

**See also:** [Models](models.md), [Command line: texture](../../cli/models.md#textures).
