# Search by picture

**Pictures and sound > Search by picture**

You have a picture. This window finds which file of the game it is.

![An icon cut out of a screenshot, and the file it is](../../assets/v064/search-by-picture.webp)

1. The first time, press **Read the game's pictures**. Castlemist looks at every
   picture in `Gw2.dat` once. This takes 3 to 10 minutes. You can go on working.
2. Drop a picture on the window. Or press **Choose...**, or copy one and press
   **Paste**.
3. Is there more in it than the part you look for? Draw a box around that part,
   close to its edge.
4. Click a result to open it in the main window.

| Part | Does |
| --- | --- |
| **Mouse wheel** | zooms your picture |
| **Right mouse button** | hold it to move your picture |
| **Remove the box** | looks for the whole picture again |
| **Number on a result** | how alike the two are |
| **3 files** | the same picture, saved in three sizes or formats |
| **Belongs to** | the item, skill, skin or achievement that uses it |
| **Stop** | ends the reading. What is done is kept, and it goes on from there next time |

To start from a picture of the game, right-click it in the main list and pick
**Find pictures like this**.

## What the answer means

- **This is most likely it.** The two pictures are nearly the same.
- **No sure match.** What you see only looks a little like it.
- **Nothing in the game looks like this.** Try a box that fits closer.

## Good to know

- It still finds a picture that is smaller, darker, saved as JPEG, or has a frame
  or a number on it.
- It does not find a picture that is turned, mirrored or in other colors, or a
  small part of a big texture.
- A very simple picture, like a white circle, can match the wrong file.
- It needs an index of `Gw2.dat`.
- After a game update it only reads the new and changed pictures.
- The result of the reading is a file of about 100 MB beside the index
  (`gw2_picture_prints.bin`). You can delete it. Castlemist then asks to read again.

## Your pictures stay yours

Your picture is only in memory while the window is open. Castlemist does not save
it, send it, or keep its name. It looks at the clipboard only when you paste.

**See also:** [Command line: search by picture](../../cli/lookup.md#which-file-is-this-picture).
