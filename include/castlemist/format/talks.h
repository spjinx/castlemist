/// @file
/// @brief The spoken dialogs of the content packs: who says which lines, in which order, and where.
///
/// docs/research/gw2-dialogs.md says where each field was found and how it was checked. A dialog
/// (content type 174) is what people in the world say aloud to each other or to the player. The
/// window that opens when a player talks to someone, with its answers, is not in the files: the game's
/// server sends it. Reads no window and no archive: the packs come through a callback, on several
/// threads.
#pragma once

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::talk {

inline constexpr uint32_t kDialogType = 174;

/// How the game ranks a dialog when two want to play at once: the higher one wins.
enum class Kind : uint8_t { Ambient, Greeting, Battle, Event, MetaEvent, Story, Other };
inline constexpr size_t kKinds = 7;
const char* kind_name(Kind kind);
/// The kind with this name, in any case; nullopt for none.
std::optional<Kind> kind_of(const std::string& name);

struct Speaker {
    static constexpr uint8_t kNone = 255;
    bool player = false;       ///< the player's own character
    uint32_t name_text = 0;    ///< text number of the name; 0: none
    uint32_t creature = 0;     ///< the one creature these lines belong to; 0: none, or several
    uint32_t voice = 0;        ///< number of the voice role; 0: none
    uint8_t race = kNone;      ///< of the voice: 0 asura, 1 charr, 2 human, 3 norn, 4 sylvari, more without a name
    uint8_t sex = kNone;       ///< of the voice: 0 male, 1 female
    bool operator==(const Speaker&) const = default;
};
struct Line {
    uint32_t text = 0;         ///< text number; 0: none
    uint32_t speaker = 0;      ///< place in Talks::speakers
};
/// The lines of which the game's server picks one. Those of the player are the same words once for
/// each race and sex.
using Turn = std::vector<Line>;
struct Talk {
    cschema::ContentObjectId place;
    uint32_t id = 0;           ///< its running number
    Kind kind = Kind::Other;
    float again_min = 0, again_max = 0;   ///< seconds before it can play again
    std::string folder;        ///< the game's own folder: "Gw2.World.Tyria.Jade.City._Dialog"
    std::vector<Turn> turns;   ///< in the order they are said
};
struct Talks {
    std::vector<Talk> list;           ///< by folder, then id
    std::vector<Speaker> speakers;    ///< the first is nobody
    std::string error;                ///< why the list is empty
    bool stopped = false;
};
/// @p progress(packs done) runs on the reading threads, one at a time.
Talks load_talks(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                 const std::function<bool()>& stop = {});

/// The words of all lines and names.
struct Words {
    struct Entry {
        uint32_t text = 0;
        bool locked = false;    ///< the game has the text, but not its key
        std::string words;      ///< "" when locked or empty
        bool operator==(const Entry&) const = default;
    };
    std::vector<Entry> list;    ///< by text number
    const Entry& of(uint32_t text) const;
};
/// Empty when @p stop said to stop.
Words read_words(const Talks& talks, const cmap::TextSource& texts, const std::function<bool()>& stop = {});

/// "Your character", "Taimi", "Name is locked (asura female)", "Creature 1234", "Human male",
/// "Voice 41" or "Not named".
std::string speaker_words(const Speaker& speaker, const Words& words);
/// Whether speaker_words() says who it is, not only how the voice sounds.
bool speaker_known(const Speaker& speaker, const Words& words);

/// One row of a dialog as a person reads it. Lines with the same words and speaker are one row, and so
/// are the locked ones of a speaker.
struct Say {
    std::string who, words;     ///< words: "" when locked or missing
    std::string why;            ///< "Locked (text 12)", "Locked (text 12 and 9 more)", "No text"; "" when it can be read
    std::string note;           ///< "One of 3 is said"; only at the first row of its turn
    uint32_t turn = 0;          ///< from 0
    uint32_t text = 0;          ///< the first line's text number
    bool player = false;
    bool first = false;         ///< the first row of its turn
};
std::vector<Say> script(const Talks& talks, const Talk& talk, const Words& words);
/// The whole dialog as text: "Taimi: Hello there."
std::string script_text(const std::vector<Say>& says);

struct Facts {
    size_t lines = 0, open = 0, locked = 0;   ///< every line of every turn
    bool named = false;                       ///< a speaker other than the player is known
};
Facts facts_of(const Talks& talks, const Talk& talk, const Words& words);

/// Where a dialog belongs, out of its folder: "Jade" of "Gw2.World.Tyria.Jade.City._Dialog". "" where
/// the folder's name is not known.
std::string place_of(const std::string& folder);
/// The folder without the parts that are the same for all or have no known name: "Jade > City".
std::string shown_folder(const std::string& folder);
/// "at once", "after 5 minutes", "after 30 seconds to 2 minutes": when it can play again.
std::string again_words(const Talk& talk);

} // namespace castlemist::talk
