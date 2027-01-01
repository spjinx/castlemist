/// @file
/// @brief Favorites and collections: the things a user wants to find again, in one JSON file.
///
/// The file is favorites.json beside the closet. It is private: it says what somebody likes.
///
/// A thing is a kind and a number. For a file of the archive (kind "file") the number is the
/// *file id* the archive keeps when the file changes. The base id is only a row of one archive, so it
/// moves with a game update and differs between two people. It is stored as a hint to show, never
/// used to open anything, and it is left out of a shared collection.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace castlemist::character {

/// The kind of a file of the archive.
inline constexpr char kFileKind[] = "file";
/// The id of the list behind the star. Collections have ids of their own.
inline constexpr char kFavoritesList[] = "favorites";

inline constexpr size_t kCollectionsMost = 500;     ///< Collections in one store.
inline constexpr size_t kListThingsMost = 20000;    ///< Things in one list.
inline constexpr size_t kSharedThingsMost = 5000;   ///< Things read from a shared collection.
inline constexpr size_t kSharedBytesMost = 4u * 1024 * 1024;  ///< Size of a shared collection.

/// One thing in a list.
struct FavoriteThing {
    std::string kind;     ///< Small letters, digits and '-', like "file" or "mini".
    int64_t id = 0;       ///< File id, or the game's number of the thing.
    int64_t base = 0;     ///< Files only: the base id it had when it was kept. A hint, 0: not known.
    int64_t picture = 0;  ///< File id of its picture, 0: none (a file is its own picture).
    std::string name;     ///< Its name when it was kept, so a thing that is gone still has one.
    std::string note;     ///< The user's own words, one line.

    /// "file:183215": how the lists name it.
    std::string key() const;
};

/// A named group of things. The first one of a store is always the favorites.
struct FavoriteList {
    std::string id;
    std::string name;
    std::vector<std::string> keys;  ///< In the user's order.
};

/// Whether @p kind and @p id can name a thing.
bool good_thing(std::string_view kind, int64_t id);

/// A name or a note as the store keeps it: one line, no marks that turn text around, cut to size.
std::string favorite_name(std::string_view text);
std::string favorite_note(std::string_view text);

/// What reading a shared collection gave.
struct SharedResult {
    std::string id;      ///< The new collection.
    std::string name;    ///< Its name, which can differ from the shared one ("Dragons (2)").
    size_t added = 0;    ///< Things in it.
    size_t skipped = 0;  ///< Things that could not be read, or came twice.
    size_t cut = 0;      ///< Things after the most a shared collection can have.
};

/// A collection somebody shared, as it was read.
struct SharedCollection {
    std::string name;
    std::vector<FavoriteThing> things;
    size_t skipped = 0, cut = 0;   ///< as in SharedResult
};
/// Reads the text of one. False with words in @p error for anything that is none.
bool read_shared(std::string_view text, SharedCollection& out, std::string& error);

/// The file with the lists. Every change reads the file again first, so two windows of the program
/// do not lose each other's stars, and writes it whole or not at all.
class FavoritesStore {
public:
    enum class State {
        Fine,
        Older,   ///< Of an older format: read, and kept as a copy at the first change.
        Broken,  ///< Damaged: moved aside at the first change, never thrown away.
        Newer,   ///< Of a newer program: can be read, not changed.
        Locked,  ///< Cannot be read right now.
    };

    explicit FavoritesStore(std::filesystem::path file) : file_(std::move(file)) { reset(); }

    /// Read the file. No file is an empty store. False with words in @p error when there is
    /// something to say; what could be read is there all the same.
    bool load(std::string& error);

    State state() const { return state_; }
    const std::filesystem::path& file() const { return file_; }
    size_t unreadable() const { return unreadable_; }  ///< Entries that are kept but not shown.

    /// The favorites first, then the collections in the user's order.
    const std::vector<FavoriteList>& lists() const { return lists_; }
    const FavoriteList* list(const std::string& id) const;
    const FavoriteThing* thing(const std::string& key) const;
    bool has(const std::string& list, const std::string& key) const;

    // By value: what is passed may be a piece of lists() or thing(), which every change reads anew.

    /// Put @p what at the end of @p list. A thing that is in it already is fine. Its note stays.
    bool put(std::string list, FavoriteThing what, std::string& error);
    /// Take it out. Its note is kept, for when it comes back; without one it is forgotten.
    bool take_out(std::string list, std::string key, std::string& error);
    /// Move it to place @p to of the list, counted without it.
    bool move(std::string list, std::string key, size_t to, std::string& error);
    bool set_note(std::string key, std::string note, std::string& error);

    /// A new empty collection. An empty name becomes "Collection", a taken one gets a number.
    bool create(std::string name, std::string& id, std::string& error);
    /// Refuses an empty name and one that another collection has.
    bool rename(std::string id, std::string name, std::string& error);
    /// Delete a collection. The things stay in the other lists.
    bool remove(std::string id, std::string& error);

    /// A list as text to share: names and numbers only, notes when @p with_notes. Empty: no such list.
    std::string shared_text(const std::string& id, bool with_notes) const;
    /// Read such text into a new collection. Nothing that is there is changed: an own note wins.
    bool add_shared(std::string_view text, SharedResult& result, std::string& error);

private:
    void reset();
    void index();
    bool ready_to_write(std::string& error);
    bool write(std::string& error);
    nlohmann::json* keys_of(const std::string& list);
    nlohmann::json* entry_of(const std::string& key);
    void add_thing(const FavoriteThing& what);
    void forget_unused();
    std::string free_name(const std::string& name) const;

    std::filesystem::path file_;
    nlohmann::json root_;  // the truth: what is not understood stays in it
    std::vector<FavoriteList> lists_;
    std::map<std::string, FavoriteThing> things_;
    std::map<std::string, size_t> places_;  // of a thing in root_["things"]
    size_t unreadable_ = 0;
    State state_ = State::Fine;
};

/// Read a file somebody shared, with its size checked first.
bool read_shared_file(const std::filesystem::path& file, std::string& text, std::string& error);

/// A file name for a shared collection that Windows takes: "Castlemist - Dragons.json".
std::string shared_file_name(const std::string& collection);

/// favorites.json beside the closet.
std::filesystem::path default_favorites_file();

} // namespace castlemist::character
