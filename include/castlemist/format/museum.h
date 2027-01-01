#ifndef CASTLEMIST_FORMAT_MUSEUM_H
#define CASTLEMIST_FORMAT_MUSEUM_H

// The museum: a small list, picked by hand, of what the game's makers left behind in the files.
// Only our own words and file ids are here (src/format/museum.cpp); names, shapes and pictures are
// read from the user's archive. docs/research/gw2-leftovers.md says how each piece was found.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::museum {

enum class Room : uint8_t { TestMaps, StandIns, FirstTries, Pets, Jokes, OldScreens, OddThings };
enum class Kind : uint8_t { Map, Model, Picture };
/// How sure it is that the sentence is true and that the piece is a leftover.
enum class Sure : uint8_t { Sure, Likely, Guess };

struct RoomText {
    const char* key;     ///< for the command line: "test-maps"
    const char* name;
    const char* about;
};

constexpr size_t kMostFiles = 8;

struct Piece {
    Room room;
    Kind kind;
    Sure sure;
    std::array<uint32_t, kMostFiles> files;   ///< the rest is 0; more than one: they belong together
    const char* title;
    const char* about;                        ///< what the file shows, in a sentence or two
    bool plain = false;                       ///< in 3D as on its card: at rest, without the game's shaders (they show it wrong, or not at all)

    std::span<const uint32_t> file_ids() const;
};

/// By Room.
std::span<const RoomText> rooms();
/// All of them, room by room, in the order they hang in.
std::span<const Piece> pieces();

const char* kind_key(Kind kind);     ///< "map"
const char* kind_word(Kind kind);    ///< "Map"
const char* sure_key(Sure sure);     ///< "likely"
const char* sure_word(Sure sure);    ///< "Likely"
const char* sure_text(Sure sure);    ///< what the word means

/// Whether @p piece is what was typed: all words are in its texts, its room or its kind, or the
/// number is one of its files. Nothing typed: true.
bool matches(const Piece& piece, const std::string& typed);

/// The files of @p piece that the archive has.
std::vector<uint32_t> files_there(Gw2Dat& dat, const Piece& piece);

} // namespace castlemist::museum

#endif // CASTLEMIST_FORMAT_MUSEUM_H
