/// @file
/// @brief What the music player keeps in mind: the user's own playlists, and what plays next.
/// @ingroup ui
///
/// The playlists hold file ids, so they outlive a game update as long as the ids do. They lie
/// in music_lists.json beside the other files the user makes in the app (character/dress_store.h).
/// No window, no sound.

#pragma once

#include <cstdint>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace castlemist::ui {

struct MusicList {
    std::string name;
    std::vector<uint32_t> files;   ///< each once
    bool operator==(const MusicList&) const = default;
};

/// @brief The user's playlists, in the order they were made.
class MusicLists {
public:
    /// The lists of @p file; none when it does not exist. False with @p error when it is damaged or
    /// of a newer version: the lists here stay, and the file must not be written over.
    bool load(const std::filesystem::path& file, std::string* error);
    bool save(const std::filesystem::path& file, std::string* error) const;

    const std::vector<MusicList>& all() const { return lists_; }
    /// A new list. Its name is made the only one of its kind ("New playlist 2"). Returns its place.
    size_t add(const std::string& name);
    /// False for an empty name or one another list has.
    bool rename(size_t list, const std::string& name);
    void remove(size_t list);
    /// Puts files at the end of a list; those it has already stay where they are. How many are new.
    size_t put(size_t list, const std::vector<uint32_t>& files);
    void take(size_t list, const std::vector<uint32_t>& files);
    /// Moves @p files one place up or down together, in their order. False when nothing moved.
    bool move(size_t list, const std::vector<uint32_t>& files, bool up);
    /// The list's files in another order: @p files must be the same ones.
    void reorder(size_t list, std::vector<uint32_t> files);

private:
    std::vector<MusicList> lists_;
};

/// music_lists.json in the app's settings folder, or in CASTLEMIST_KEY_DIR when that is set.
std::filesystem::path default_music_lists_file();

enum class MusicRepeat : int { Off = 0, All = 1, One = 2 };

/// @brief The pieces that play one after another, and the way through them.
class PlayQueue {
public:
    explicit PlayQueue(uint32_t seed = std::random_device{}()) : random_(seed) {}

    /// @p leads[i] = a place that is not in a group.
    static constexpr size_t kAlone = static_cast<size_t>(-1);
    /// Plays @p files from place @p at on. @p leads: for the files of a list that opens with its first one, the
    /// place of that one; shuffled, it comes before the others of its list the first time round. May be empty.
    void set(std::vector<uint32_t> files, size_t at, std::vector<size_t> leads = {});
    void clear();
    bool empty() const { return files_.empty(); }
    size_t size() const { return files_.size(); }
    size_t at() const { return empty() ? 0 : order_[step_]; }   ///< the place in the files as given
    uint32_t file() const { return empty() ? 0 : files_[at()]; }

    bool shuffle() const { return shuffle_; }
    /// The piece on now stays; every other one comes once before any comes again.
    void set_shuffle(bool on);
    MusicRepeat repeat = MusicRepeat::Off;

    /// The piece ended by itself: repeats it, goes on, or false at the very end.
    bool ended();
    /// The user's Next: past the last one it starts over with repeat, else false.
    bool next();
    bool previous();   ///< false at the first one without repeat

private:
    void mix(size_t from);
    std::vector<uint32_t> files_;
    std::vector<size_t> leads_;
    bool first_round_ = true;
    std::vector<size_t> order_;   ///< the places in the order they play
    size_t step_ = 0;
    bool shuffle_ = false;
    std::mt19937 random_;
};

} // namespace castlemist::ui
