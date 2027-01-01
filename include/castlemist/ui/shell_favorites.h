/// @file
/// @brief The star of the shell and Tools > Favorites: which things are starred, and the window
///        that shows the favorites and the collections.
///
/// All windows share one Favorites (favorites()), which reads favorites.json at its first use
/// (character/favorites_store.h). A window that wants a star needs three things: a FavoriteThing for
/// what it shows, toggle() for the click, and listen() to follow a star that was set elsewhere.
/// UI thread only.
#pragma once

#include "castlemist/character/favorites_store.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

using character::FavoriteList;
using character::FavoritesStore;
using character::FavoriteThing;

/// What a thing is called when it has no name: "File 183215", "Mini 14".
std::string favorite_number_name(const FavoriteThing& t);

class Favorites {
public:
    /// What it asks of the app; the tests bring their own.
    struct Host {
        std::function<uint64_t()> archive;     ///< moves when another archive is opened; 0: none is open
        std::function<uint32_t(uint32_t file)> base_of_file;                ///< 0: it is not there
        std::function<std::vector<uint32_t>(uint32_t base)> files_of_base;  ///< the lowest first
        std::function<std::string(uint32_t base)> name_of_base;             ///< no guess; "" for none
    };
    static Host app_host();

    Favorites(std::filesystem::path file, Host host) : store_(std::move(file)), host_(std::move(host)) {}

    const FavoritesStore& store();
    /// What is wrong with the file; "" when it is fine.
    const std::string& problem();

    /// What to keep for a file of the archive. Nothing for one without a file id: it could not be
    /// found again after a game update.
    std::optional<FavoriteThing> file_thing(uint32_t base);
    /// The base id a file has now, by its file id. 0: gone, or no archive is open.
    uint32_t base_of(const FavoriteThing& t);
    bool archive_open() { return host_.archive() != 0; }
    uint64_t archive() const { return host_.archive(); }

    bool starred(const std::string& key) { return store().has(character::kFavoritesList, key); }
    bool starred_file(uint32_t base);
    /// The base ids of the starred files that the open archive has, sorted.
    std::shared_ptr<const std::vector<uint32_t>> starred_files();
    /// How many starred things the main list cannot show: gone files, and what is no file.
    size_t starred_elsewhere();

    /// Stars @p t, or takes the star off. Words for the status line come back.
    std::string toggle(const FavoriteThing& t) { return toggle_in(character::kFavoritesList, t); }
    std::string toggle_in(const std::string& list, const FavoriteThing& t);

    /// Any other change: @p change gets the store. Everybody who listens hears of it when it went well.
    bool change(const std::function<bool(FavoritesStore&, std::string& error)>& change, std::string& error);
    /// Reads the file again: another Castlemist may have changed it.
    void read_again();

    /// @p changed is called after each change. The number is for unlisten().
    int listen(std::function<void()> changed);
    void unlisten(int id) { listeners_.erase(id); }

private:
    void resolve();
    void tell();

    FavoritesStore store_;
    Host host_;
    std::string problem_;
    bool loaded_ = false;
    bool resolved_ = false;
    uint64_t archive_ = 0;                                ///< that the two below are of
    std::unordered_map<uint32_t, std::string> key_of_;    ///< base id -> the thing that is that file
    std::shared_ptr<const std::vector<uint32_t>> starred_ = std::make_shared<std::vector<uint32_t>>();
    size_t elsewhere_ = 0;
    std::map<int, std::function<void()>> listeners_;
    int next_listener_ = 1;
};

/// The one all windows share.
Favorites& favorites();

// ---------------------------------------------------------------- the window --

class FavoritesTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Side = 1, Rows = 2, Detail = 4, Status = 8, Top = 16 };
    using Picture = ripper::ImageRgba;

    /// What the main list knows of a file.
    struct FileFacts {
        std::string type;        ///< "ATEX texture"
        int icon = -1, tone = 0; ///< of its category
        bool texture = false, model = false;   ///< it can be drawn
    };
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<FileFacts(uint32_t base)> facts;
        std::function<Picture(Gw2Dat* dat, uint32_t file, bool model, int side)> picture;   ///< on a worker
        std::function<bool(const FavoriteThing& t, uint32_t base, std::string& why)> open;
    };
    static Host app_host();   ///< without facts and open, which the shell has

    struct SideRow {
        std::string id, name;
        size_t count = 0;
        bool current = false;
    };
    struct Row {
        std::string key, name, about, note;
        bool gone = false;     ///< its file is not in the open archive
        uint32_t file = 0;     ///< its picture; 0: none
        bool model = false;    ///< the picture is of a model
        int icon = -1, tone = 0;
    };
    struct In {
        std::string id, name;
        bool in = false;
    };
    struct Picked {
        bool any = false;
        Row row;
        std::string line;      ///< "ATEX texture - file 183215 - base 99"
        std::string warning;   ///< why it cannot be opened
        bool can_open = false, can_up = false, can_down = false;
        std::vector<In> lists;
    };
    static constexpr size_t kPicturesKept = 400;

    FavoritesTool(Favorites& of, Host host);
    ~FavoritesTool();
    FavoritesTool(const FavoritesTool&) = delete;
    FavoritesTool& operator=(const FavoritesTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(uint32_t file)> on_picture;   ///< that file's picture is here now

    void start();

    std::vector<SideRow> side() const;
    const std::string& list() const { return list_; }
    std::string list_name() const;
    bool is_collection() const { return list_ != character::kFavoritesList; }
    void pick_list(const std::string& id);

    size_t row_count() const { return keys_.size(); }
    Row row(size_t at) const;
    int picked_row() const;
    void pick(int at);
    void step(int by) { pick(std::max(0, picked_row() + by)); }
    Picked picked() const;
    /// A file's picture; null while it is read, without pixels when it has none.
    /// At most @p side pixels wide and high (picture_side.h).
    const Picture* picture(uint32_t file, bool model, int side);

    void open();
    /// Moves the picked thing up (-1) or down (+1).
    void move(int by);
    /// Takes the picked thing out of the list; the next one is picked.
    void take_out();
    void set_note(const std::string& note);
    /// Puts the picked thing in another list, or takes it out there.
    void toggle_in(const std::string& id);

    /// A new empty collection, picked at once. False: the status says why.
    bool create(const std::string& name = {});
    bool rename(const std::string& name);
    bool remove();
    /// The list as text to share; "" for an empty list, and the status says so.
    std::string shared_text(bool with_notes);
    /// Makes a collection of what somebody shared.
    bool add_shared(const std::string& text);

    void say(std::string words);
    std::string status() const;
    bool problem() const { return problem_; }   ///< the status is of something that went wrong
    std::string empty_text() const;
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }

private:
    struct Impl;
    void emit(unsigned changed);
    void list_again(unsigned also);
    bool change(const std::function<bool(FavoritesStore&, std::string&)>& fn, std::string words = {});
    void next_picture();
    static uint64_t picture_key(uint32_t file, bool model, int side) { return sized_key(file, model ? -side : side); }

    Favorites& of_;
    Host host_;
    std::string list_ = character::kFavoritesList;
    std::vector<std::string> keys_;   ///< of the list on show
    std::string picked_;              ///< a key, or ""
    std::string words_;
    bool problem_ = false, own_change_ = false, drawing_ = false;
    size_t gone_ = 0;
    int listener_ = 0;
    std::string dat_;
    uint64_t archive_ = 0;            ///< the one of `dat_`: the same path can be another state of the file
    std::map<uint64_t, Picture> pictures_;
    std::vector<uint64_t> kept_;      ///< the pictures, the oldest first
    std::vector<uint64_t> wanted_;    ///< the newest last
    std::unique_ptr<Impl> impl_;      // last: its results use the rest
};

} // namespace castlemist::ui::shell
