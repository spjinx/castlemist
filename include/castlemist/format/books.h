/// @file
/// @brief The game's in-game books out of the content packs: title, text, the achievement that
///        counts them and the item with the same name.
///
/// docs/research/gw2-books.md says where each field was found and how it was checked. Reads no
/// window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::book {

inline constexpr uint32_t kBookType = 131;

/// The files of the game's own book window: the paper of a page and the font on it.
inline constexpr uint32_t kPaperFile = 1909316, kFontFile = 1318578;

struct Book {
    cschema::ContentObjectId place;
    uint32_t id = 0;                    ///< its running number among the books
    uint32_t title_text = 0;            ///< text numbers; 0: none
    uint32_t body_text = 0;
    std::vector<uint32_t> part_texts;   ///< a few books keep their text in parts
    uint32_t achievement = 0;           ///< reading it counts for this one; 0: none
    uint32_t achievement_text = 0;      ///< its name
    bool operator==(const Book&) const = default;
};
struct BookItem {
    uint32_t id = 0, name_text = 0;
};
struct Books {
    std::vector<Book> list;        ///< by id
    std::vector<BookItem> items;   ///< every item, by its name's text number, then its id
    std::string error;             ///< why the list is empty
    bool stopped = false;
};
/// @p progress(packs done) runs on the reading threads, one at a time.
Books load_books(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                 const std::function<bool()>& stop = {});

struct BookText {
    std::string title;           ///< "" when it has none that can be read
    std::string text;            ///< all of it, with its Markdown (castlemist/format/book_text.h)
    uint32_t title_locked = 0;   ///< the text number, when it is there but locked
    uint32_t text_locked = 0;
    std::string achievement;     ///< its name; "" when locked
    uint32_t item = 0;           ///< the item with the same name (find_book_items); 0: none
    bool readable() const { return !text.empty(); }
};
/// The texts of @p list, by place. Empty when @p stop said to stop.
std::vector<BookText> read_books(const std::vector<Book>& list, const cmap::TextSource& texts, const std::function<bool()>& stop = {});

/// Fills in BookText::item. The game's files do not say which item opens a book. An item that
/// shares the title's text number comes first, then one with the same words as its name; of more
/// than one, the lowest id. Reads the names of all items: seconds, not milliseconds.
void find_book_items(const Books& books, std::vector<BookText>& texts, const cmap::TextSource& source, const std::function<bool()>& stop = {});

/// The title, "Locked (text 1234)" or "No title".
std::string shown_title(const BookText& text);
/// Why there is nothing to read; "" when there is.
std::string no_text_reason(const BookText& text);

} // namespace castlemist::book
