/// @file
/// @brief The model behind Tools > Books: the game's in-game books as a list, the search in their
///        titles and texts, and the pages of the one picked.
///
/// The books and their texts come from castlemist/format/books.h, the pages from
/// castlemist/ui/book_pages.h. A worker reads; everything else runs on the UI thread. The window
/// itself is src/shell/books_window.cpp.
#pragma once

#include "castlemist/format/books.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/ui/book_pages.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/wiki_thing.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

/// All books with their texts. Never changes once made.
struct BookShelf {
    book::Books books;
    std::vector<book::BookText> texts;     ///< by place in books.list, as the rest
    std::vector<uint32_t> pages;           ///< how many; 0: no text
    std::vector<std::string> titles;       ///< in lower case, for the search
    std::vector<std::string> words;        ///< the text without its marks, in lower case
    std::vector<uint32_t> by_title;        ///< from A to Z, those without an open title last
    size_t readable = 0;
};
std::shared_ptr<const BookShelf> make_shelf(book::Books books, std::vector<book::BookText> texts, const BookPress& press,
                                            const std::function<bool()>& stop = {});

struct BookQuery {
    LinkSearch search;       ///< its words in lower case
    bool readable = false;   ///< only those with a text
};
/// What to show, sorted by title: the books with the words in their title, then those with them in
/// their text. A number finds the book of that number first. A link to an item finds the books
/// whose item it is; @p items: the item of each book, empty while not known.
std::vector<uint32_t> view_books(const BookShelf& shelf, const BookQuery& query, const std::vector<uint32_t>& items);

class BookTool {
public:
    enum Changed : unsigned { Rows = 1, Status = 2, Detail = 4, Page = 8, Art = 16, Top = 32 };   ///< Top: to the row picked

    /// What the tool asks of the app. The tests use a made-up one.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<std::vector<uint8_t>(Gw2Dat* dat, uint32_t file)> file;   ///< a file's bytes; on a worker
        std::function<void(const cschema::ContentObjectId&)> open_object;       ///< the shell's window has it
        std::function<snd::Pcm(Gw2Dat* dat, uint32_t file)> sound;              ///< of a sound file; on a worker
        std::function<void(snd::Pcm&&)> play;    ///< beside what else plays; none: no page makes a sound
        std::function<bool()> page_sound;        ///< the switch, as it was left; none: on
        std::function<void(bool on)> keep_page_sound;
    };
    static Host app_host();
    /// The game's own sounds of a page that is turned, by file id (docs/research/gw2-books.md).
    static const std::vector<uint32_t>& page_sounds();

    struct Row {
        std::string title, pages;
        bool locked = false;     ///< no open title
        uint32_t id = 0;
    };
    struct Picked {
        bool any = false;
        std::string title, line;       ///< "Research Journal"; "Book 391 · 5 pages"
        std::string no_text;           ///< why there is nothing to read
        std::string achievement;       ///< "Counts for the achievement ..."
        std::string item, link;        ///< the item with the same name, and its chat link
        WikiThing wiki;                ///< for the button to its page
        size_t pages = 0, page = 0;
    };

    explicit BookTool(Host host);
    ~BookTool();
    BookTool(const BookTool&) = delete;
    BookTool& operator=(const BookTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    void start();
    void search(const std::string& typed);
    void only_readable(bool on);
    bool readable_only() const { return query_.readable; }

    size_t row_count() const { return rows_.size(); }
    Row row(size_t at) const;
    /// Opens a book, at the page with the word searched for when only its text has it.
    void pick(int row);
    int picked_row() const { return picked_row_; }
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    const std::string& typed() const { return typed_; }
    const Picked& picked() const { return picked_; }
    /// To another page; stays within the book. Plays the sound of a page, when that is on.
    void turn(int by);
    bool page_sound() const { return page_sound_; }
    void set_page_sound(bool on);
    /// The page on show: its ink on the whole paper (book_pages.h), its words, its pictures.
    ripper::ImageRgba ink(float scale) const;
    std::string page_words() const;
    const std::vector<BookPicture>& page_pictures() const;
    /// The game's paper; not valid() when the archive has none.
    const ImagePixels& paper() const { return paper_; }
    /// The whole book, to copy: its title and its text without marks.
    std::string text() const;
    void open_object() const;

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || finding_; }
    float progress() const;
    double read_ms() const { return read_ms_; }   ///< the last time (the tour's log)

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void find_items();
    void list();
    bool show_waiting();
    void open_row(int row);
    void show_picked();
    void play_page();
    void timer(uintptr_t id);

    Host host_;
    std::shared_ptr<const BookShelf> shelf_;
    std::shared_ptr<const BookPress> press_;
    std::vector<uint32_t> items_;      ///< by book; empty while not known
    ImagePixels paper_;
    BookQuery query_;
    std::string typed_, error_;
    FavoriteWait wait_;
    bool page_sound_ = true;
    size_t last_sound_ = ~size_t(0);   ///< in page_sounds()
    std::vector<uint32_t> rows_;       ///< in the shelf
    int picked_row_ = -1;
    int64_t picked_at_ = -1;           ///< in the shelf
    std::shared_ptr<const BookPages> pages_;
    Picked picked_;
    uint64_t archive_ = 0;
    unsigned generation_ = 0;
    size_t packs_total_ = 0;
    double read_ms_ = 0;
    bool reading_ = false, finding_ = false;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
