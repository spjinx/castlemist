---
id: gw2-books
type: research
title: In-game books, letters and notes in the content packs
topics:
  - archive-structures
  - binary-formats
confidence: high
validation: validated
provenance:
  - Retail Gw2.dat, all 32 cntc packs and the English text files (2026-12-29)
  - The game's own book window, files 1909316 to 1909322 (html, css, js, pictures)
  - Gw2-64.exe, read as a file (2026-12-29)
implementation:
  - src/format/books.cpp
  - src/format/book_text.cpp
  - src/ui/book_pages.cpp
  - src/ui/shell_books.cpp
samples:
  - fileId:1282830
  - fileId:1909322
  - fileId:1909316
---

# Books

The books, letters, diaries and notes a player can read in the game are content objects of type 131.
Game lists > Books shows them; `gw2dat_cli books` prints them.

## The object

"Text" is a text number, "link" a pointer to another object.

| At | What |
| --- | --- |
| +20 | running number, each used once |
| +40 | text: the whole book |
| +44 | text: the title |
| +48 | link to an achievement's progress (type 53), or nothing |
| +56 | 16 bytes: the id of one step (type 317) of that progress, or zeros |
| +72, +80 | list of text numbers and its count: a book in parts |

There is no page count, no order of pages, no picture, background, sound or voice in the object.

## The counts

Archive of 2026-12-29, English texts.

| What | Books |
| --- | --- |
| All | 1,047 |
| Can be read | 1,043 |
| No text in the files | 4 (210 has nothing, 217 only a title; 44 and 346 have the game's mark for a text not written yet, a number in double brackets) |
| Locked text or title | 0 |
| No title | 17 |
| Title and text the wrong way round | 3 (372, 543, 1017): the title's place holds a page of text and the text's place the title. Castlemist puts them right |
| In parts | 6: the five volumes of "A Collective History" have no main text, only 2 or 3 parts; 987 has a main text and one empty part |
| With a picture | 6 |
| Counts for a progress | 230, for 178 different ones; 62 of them name a step, always one of that same progress |

The middle book has 710 letters, the longest 6,350. 44 titles are used by more than one book (149
books): often the same story placed twice.

12 of the 178 progresses belong to an achievement (type 0, link at +72); 64 books count for one of
them. The others are used by nothing else in the packs that was found.

## The text is Markdown

The game's window turns the text into pages with a Markdown reader. Seen in the books: headings,
bold, italics, crossed-out words, lines across the page, lists in lists, quotes, code and hard line
breaks. `[lbracket]` and `[rbracket]` stand for square brackets, as in all game texts.

## Pictures

Six books show a picture of a stone tablet (70, 168, 538, 722, 736, 889). Their text names a PNG on
the game's own web server (`loadinginfo.staticwars.com`). **The pictures are not in the archive.**
Castlemist shows a frame in their place and fetches nothing by itself.

## The game's book window

File 968347 lists the game's small web windows by name; `ui_Book` is 1909322.

| File | What |
| --- | --- |
| 1909322 | the window: 520 by 640, and which page and background it has |
| 1909320, 1909318, 1909319 | its html, css and script |
| 1909321 | background of the window |
| 1909315 | the title's banner, 498 by 61 |
| 1909316 | the paper, 420 by 560, the same for every book |
| 1909317 | the two arrows |
| 1318578 | the font, Menomonia |

The text is set at 16 pixels, 20 to a line, in columns of 348 by 498: each column is a page. So the
number of pages comes from the length of the text, and Castlemist counts them by setting the text the
same way, with the same font and paper. It puts the words on lines with Windows' own text engine, not
with the game's browser, so a line can break at another word and a long book can differ by a page.

One sound package serves all books (type 204, GUID `021cba84-b441-4afb-a6d0-9d8e4edcf949`): a sound
for opening a book and one for turning a page. No book has its own sound or voice. The page sound
(script 1893379) picks one of the 24 files 1893355 to 1893378, the opening sound one of the ten files
1893345 to 1893354. Castlemist plays the page files at half their loudness.

In the program the function at `0x140334a90` hands a book's title and text to the window, through a
module named `gw2/books`. `0x1402e89d0` names `ui_Book` when it opens. Their source files, WuFrame.cpp
and DialogManager.cpp, are a guess.

## What opens a book: not in the files

No object that a player finds in the world, and no item, links to a book. The other way round there is
only the link to a progress. So the game's server must say which book opens.

What can be found is an item with the **same name**. Of the items with an open name, about 100 have the
title of a book, for 93 titles. For 37 of them it is even the same text number, which says that the two
were made together. Castlemist shows such an item as "has the same name", not as the one that opens
the book. A title that more than one item has can lead to the wrong one.

## Not checked

- Texts in other languages.
- The page numbers beside the running game.
- Whether each book can still be opened in the game.
