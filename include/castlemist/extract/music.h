/// @file
/// @brief The game's music and which map each piece belongs to.
/// @ingroup extract
///
/// What is music is the game's own word for it: every playlist of the global audio settings
/// (file 184774) and every sound a sound script puts in the category `music`. The files hold
/// no titles, so a piece is known by its playlist's name and its place in it.
///
/// A map gets its music three ways (docs/research/gw2-map-audio.md, "Music"):
///   - Script: the map object's own sound script plays the playlist. Certain.
///   - Place: a sound place in the map's folder of the content database plays it.
///   - Name: no file ties the playlist to any map, but its name is the short form of the
///     map's code name ("wilddeltaday" for WildDelta). A guess.
///
/// Reads bytes and content packs only; no window, no sound.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "castlemist/format/content_schema.h"

struct Gw2Dat;

namespace castlemist::music {

/// What a piece is for: the custom-soundtrack category its playlist names.
enum class Kind : uint8_t {
    Exploring, Night, City, Vista, Battle, Boss, Underwater, Victory, Defeated, Crafting,
    MainMenu, Festival, Jukebox, Scripted, Other
};
inline constexpr size_t kKinds = 15;
/// "Exploring", "Super Adventure Box".
const char* kind_label(Kind k);
/// The kind of a playlist from its primary and secondary category words.
Kind kind_of(std::string_view primary, std::string_view secondary);

/// When a piece plays: bits.
enum When : uint8_t { AnyTime = 0, Day = 1, Night = 2 };
/// "", "Day", "Night", "Day and night".
const char* when_label(uint8_t when);

enum class Proof : uint8_t { Script, Place, Name };

/// Pieces that belong together: a playlist, or one music sound of a sound script.
struct List {
    std::string name;                ///< "valleyday01"; a sound's own name for a script's
    Kind kind = Kind::Other;
    uint8_t when = AnyTime;          ///< what its name says ("...day" with a "...night" beside it)
    uint32_t script = 0;             ///< the sound script it comes from; 0: a playlist
    std::vector<uint32_t> files;     ///< file ids, in the game's order, each once
    bool day_alone = false;          ///< its name says day, and no other says night
    // ---- how the game plays a playlist (docs/research/gw2-engine-sound.md, chapter 8)
    uint8_t order = 1;               ///< the iterate mode of snd::SoundDeck::next; 3 and 4 open with the first file
    float volume = 1;                ///< a linear gain
    float fade_in = 0, fade_out = 0; ///< seconds
    float first_silence[2] = {0, 0}; ///< seconds, from - to: before its first piece
    float silence[2] = {0, 0};       ///< ... and between its pieces
    /// It plays one after another with nothing between them.
    bool goes_on() const { return !(silence[1] > 0); }
    bool opens_with_first() const { return order == 3 || order == 4; }
};

/// What the files say of a map's nights.
enum class QuietNight : uint8_t {
    No,
    Likely,   ///< its list for the day has none for the night beside it; what the map does with it is not known
    Yes,      ///< its own script gives the game a list for the day and none for the night: no music starts at night
};

/// One list on one map.
struct Use {
    uint32_t list = 0;
    uint8_t when = AnyTime;
    Proof proof = Proof::Script;
};
struct MapMusic {
    uint32_t map_file = 0;
    std::vector<Use> uses;           ///< by kind, then name; each list once
    QuietNight quiet_night = QuietNight::No;
};

/// One piece in a table: a file, and the first list that has it, one on a map before the others.
struct Piece {
    uint32_t file = 0;
    uint32_t list = 0;
    uint32_t place = 0;              ///< in that list, from 0
    uint8_t when = AnyTime;
    Proof proof = Proof::Script;
};

class Library {
public:
    std::vector<List> lists;         ///< the playlists by name, then the scripts' sounds
    std::vector<MapMusic> maps;      ///< the maps with music, by file id
    bool tied = false;               ///< the maps were read; false: only the playlists are here

    /// Counts and finds everything the rest asks for; after lists and maps are set.
    void finish();

    /// Every piece once.
    const std::vector<Piece>& all() const { return all_; }
    /// The pieces no map has.
    const std::vector<Piece>& elsewhere() const { return elsewhere_; }
    /// The pieces of a map, each once; empty for a map without music.
    std::vector<Piece> of_map(uint32_t map_file) const;
    size_t map_count(uint32_t map_file) const;
    QuietNight quiet_night(uint32_t map_file) const;
    /// The piece of a file, or null.
    const Piece* find(uint32_t file) const;

private:
    std::vector<Piece> all_, elsewhere_;
    std::unordered_map<uint32_t, size_t> by_file_;     ///< in all_
    std::unordered_map<uint32_t, size_t> map_counts_;
};

// ---- the rules, on their own: tested without the archive

/// A playlist named by a sound script's byte code.
struct Play {
    uint64_t list = 0;
    uint8_t when = AnyTime;
    bool operator==(const Play&) const = default;
};
/// The playlists @p code starts: `04 02 <list>` followed by the play instruction `12 0E`, or
/// by `04 02 <daymusic|nightmusic> 12 06`, which sets the map's day or night music. A list's
/// token anywhere else is a state's name ("underwater"), not music.
std::vector<Play> plays_in(std::span<const uint8_t> code, const std::function<bool(uint64_t)>& is_list);

/// The letters of a code name's words: "WildDelta" -> Wild, Delta.
std::vector<std::string> codename_words(std::string_view codename);
/// Whether @p stem is short forms of @p words run together, one for each: a short form starts
/// with its word's first letter, has two letters or more, and keeps the word's order.
bool stands_for(std::string_view stem, std::span<const std::string> words);

/// A map file and the developers' words for it.
struct MapFile {
    uint32_t file = 0;
    std::vector<std::string> codenames;
};
/// The playlists of @p lists (by index) whose names stand for a map, as (list, map file).
/// Only for exploring, night and vista lists. A name that covers one word counts only when the
/// list's files came with the same game update as the map (ids close together). A name that goes on
/// after one that stands for a map ("jdcitydock", "jdcityday01") is of a part of that map.
std::vector<std::pair<uint32_t, uint32_t>> lists_by_name(const std::vector<List>& lists, std::span<const uint32_t> which,
                                                         const std::vector<MapFile>& maps);

/// The folder rows of the content database that are a map's own, with the map files they are of.
std::unordered_map<uint32_t, std::vector<uint32_t>> map_folders(std::span<const cschema::ContentNamespace> folders,
                                                                const std::vector<MapFile>& maps);

/// The length in seconds that the head of a sound file tells (its first 256 bytes do); 0: it does not.
float length_in_head(std::span<const uint8_t> head);

// ---- reading

struct Source {
    /// A file's bytes, unpacked; empty when there is none. At most @p max_bytes of them. Any thread.
    std::function<std::vector<uint8_t>(uint32_t file, size_t max_bytes)> read;
    std::function<bool()> stop;                 ///< may be empty
    /// The playlists alone, long before the maps are read. May be empty.
    std::function<void(std::shared_ptr<const Library>)> lists_ready;
};
/// Reads the archive @p dat, which must stay as it is meanwhile.
Source dat_source(Gw2Dat& dat);

/// The whole library. Null with @p error when the playlists do not read, or when it was stopped.
std::shared_ptr<const Library> read_library(const Source& source, const std::vector<MapFile>& maps, std::string* error = nullptr);

/// A piece's length in seconds from its first bytes, else from the whole file; 0: not known.
float read_length(const Source& source, uint32_t file);

} // namespace castlemist::music
