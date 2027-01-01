#include "castlemist/format/museum.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "castlemist/native/gw2dat.h"

namespace castlemist::museum {
namespace {

constexpr RoomText kRooms[] = {
    {"test-maps", "Test maps", "Maps that nothing leads to, as far as we can see. By name or look they are tests or early tries."},
    {"stand-ins", "Stand-ins", "Plain shapes that hold a place until the real thing is made."},
    {"first-tries", "First tries", "Things whose place in the files says test or prototype."},
    {"pets", "Pets nobody has", "Six ranger pets with a name and a text. No player has one, as far as we can see."},
    {"jokes", "Jokes and doodles", "Quick drawings and a funny window."},
    {"old-screens", "Old screens", "Pictures for screens and signs that nothing in the files asks for."},
    {"odd-things", "Odd things", "Things with a story, also some that players meet every day."},
};

// To add a piece: put it into its room. Look at the file first, and say only what it shows. No
// names of people or guilds, and nothing about what somebody meant or what may still come.
constexpr Piece kPieces[] = {
    // --- test maps
    {Room::TestMaps, Kind::Map, Sure::Likely, {2257438}, "The test map",
     "Its name is just Test. Hills, a pond, ramps, a half-pipe and rows of posts: as if to try out how things move."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {193081}, "Another Lake Doric",
     "A whole zone with a lake and a round city in it. The Lake Doric that players know is a different map."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {1513556}, "The walled town",
     "A town inside high walls. It is named as the second Infection map for PvP."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {1513607}, "The valley with a waterfall",
     "A Conquest map called Vine: a gate at each end, a stream, and a dark cliff with water running down."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {1513620}, "The river islands",
     "A Conquest map called Islands. The middle of it lies on small islands in a river."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {1513675}, "The bare floor",
     "A Conquest map called Mocap. A few dark platforms stand on a floor that is one stone, over and over."},
    {Room::TestMaps, Kind::Map, Sure::Likely, {1498193}, "The Conquest prototype",
     "Green hills, a river and bare round places. The word Prototype is in its name."},
    {Room::TestMaps, Kind::Map, Sure::Guess, {2644298}, "The green whirlpool",
     "A whirlpool in bright green with plain gray blocks in the middle, and a dragon among them."},
    {Room::TestMaps, Kind::Map, Sure::Sure, {184799}, "The empty field",
     "One flat field with nothing on it. 307 maps in the files use it, and one of them is called Awesome Map."},

    // --- stand-ins
    {Room::StandIns, Kind::Model, Sure::Likely, {2199639}, "The Breakable box", "A box that says what it is for: something to break. The file also has it damaged, in another color."},
    {Room::StandIns, Kind::Model, Sure::Likely, {3124126}, "The Container box", "A long blue box that says Container, for something to open."},
    {Room::StandIns, Kind::Model, Sure::Likely, {2247865}, "The Gate gate", "A gate that says Gate, on every side."},
    {Room::StandIns, Kind::Model, Sure::Likely, {1677028}, "The box in six colors",
     "White, yellow, blue, green, red and black, all in one file. By its name it is for a thing that can look more than one way."},
    {Room::StandIns, Kind::Model, Sure::Likely, {1677045}, "The gray lever", "A lever with no color yet. Its folder is called Greybox."},
    {Room::StandIns, Kind::Model, Sure::Likely, {241905}, "The gray doors", "Two plain doors with a knob each. By their name they are a gate for PvP."},
    {Room::StandIns, Kind::Model, Sure::Likely, {3188968}, "The gray beacon", "Eight flat sides and no color. By its name it is a beacon of the Kryptis.", true},

    // --- first tries
    {Room::FirstTries, Kind::Model, Sure::Likely, {241982}, "The sonic mole machine",
     "A digging machine with a big wheel on its side. The word sonic and the word prototype are in its name."},
    {Room::FirstTries, Kind::Model, Sure::Likely, {919958}, "The skritt station",
     "A barrel high up on a pole. By its name it is a stop where skritt travel fast."},
    {Room::FirstTries, Kind::Model, Sure::Likely, {107052}, "The krait cage", "A round cage on a chain, from the folder for tests."},
    {Room::FirstTries, Kind::Model, Sure::Likely, {2141612}, "A dragon's head in blue",
     "The head of Kralkatorrik in one bright blue, with nothing painted on it."},
    {Room::FirstTries, Kind::Model, Sure::Guess, {234892}, "The hylek temple",
     "A round temple with spikes and a purple crystal on top. Nothing in the files puts it on a map."},

    // --- pets
    {Room::Pets, Kind::Model, Sure::Likely, {14091}, "Pocket raptor", "Its text says that they normally come in packs. This one stands by itself."},
    {Room::Pets, Kind::Model, Sure::Likely, {855827}, "Spikenose beetle", "A big flying beetle. Its text says that it charges when it is angry."},
    {Room::Pets, Kind::Model, Sure::Likely, {903240}, "Sprayer beetle", "A spotted beetle. Its text says that it sprays gas to confuse its foes."},
    {Room::Pets, Kind::Model, Sure::Likely, {1760194}, "Sand shark", "An orange fish with a long blue fin on its back. Its text jokes that you need a bigger wagon."},
    {Room::Pets, Kind::Model, Sure::Likely, {1749716}, "Shadhavar", "One long horn on its nose. Even its text does not believe that the name is real."},
    {Room::Pets, Kind::Model, Sure::Likely, {1760527}, "Sand eel", "Its text says what it would taste good with: sushi rice and soy sauce."},

    // --- jokes and doodles
    {Room::Jokes, Kind::Model, Sure::Likely, {106244}, "The window to break", "A window for tests. In case you wonder what to do with it, it says BREAK MEH!", true},
    {Room::Jokes, Kind::Picture, Sure::Likely, {965657}, "The hand-written logo", "GW2 HoT Beta, written by hand in red. A dot fills in for the letter O."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {1508681}, "The placeholder logo", "A fine Guild Wars 2 logo. Under it stand the words Art Placeholder."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {157043, 157042}, "The doodled face", "A face in a few white lines, and the same face crossed out in red."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {157352}, "The SPAWN stone", "A stone with SPAWN across it, in the brightest green there is."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {155008, 155009, 155014, 155015, 155010, 155012, 155011, 155013}, "Gamepad buttons",
     "A, B, X, Y and the four buttons at the back, as on a gamepad, all drawn by hand."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {157082, 157083, 157084}, "Three ladybugs", "One pale, one pink, one red. It looks like a button to report a bug."},
    {Room::Jokes, Kind::Picture, Sure::Likely, {156204, 156206, 156205}, "Loud arrows", "Bright pink, bright green, and one with pink scribbles all over it."},

    // --- old screens
    {Room::OldScreens, Kind::Picture, Sure::Likely, {155189, 155190, 155191}, "Three groups of heroes",
     "Humans, charr and norn, each in a row above a painted lake. They look made for the start of a new character."},
    {Room::OldScreens, Kind::Picture, Sure::Likely, {156250, 156251, 156252, 156257}, "Four painted heroes",
     "An asura and three others in loose paint. Dark bars leave room for words."},
    {Room::OldScreens, Kind::Picture, Sure::Likely, {965667, 1775690}, "BETA and DEMO stamps",
     "Two black stamps. Players of a test version may have seen them on their screen."},
    {Room::OldScreens, Kind::Picture, Sure::Likely, {1863946, 1863947, 1863948}, "Blank cards", "Gray playing cards: one empty, one with a mark, and a whole pile."},
    {Room::OldScreens, Kind::Picture, Sure::Likely, {52509, 52510, 52511, 52512}, "Paintings of a test scene",
     "A town, a castle, a land on fire and falling crystals. In the files only a test scene shows them."},

    // --- odd things
    {Room::OddThings, Kind::Model, Sure::Sure, {58652}, "The measuring arrows", "Three arrows for up, across and along. A tool to measure huts and one to measure norn both look like this."},
    {Room::OddThings, Kind::Model, Sure::Sure, {21534}, "The golem of 82 champions",
     "The files have 82 test champions: an ogre, a harpy, a crystal dragon and more. Every one looks like this golem."},
    {Room::OddThings, Kind::Model, Sure::Sure, {52092}, "The test that stayed",
     "The Shadow Behemoth. Players fight it every day in Queensdale, but its model still lies in a folder called Test."},
    {Room::OddThings, Kind::Model, Sure::Sure, {831401}, "The stuck chicken", "A chicken upside down. In the files its name is really Chickenstuck, in the folder for tests."},
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::span<const uint32_t> Piece::file_ids() const {
    return std::span(files).first(static_cast<size_t>(std::ranges::find(files, 0u) - files.begin()));
}

std::span<const RoomText> rooms() { return kRooms; }
std::span<const Piece> pieces() { return kPieces; }

const char* kind_key(Kind kind) { return kind == Kind::Map ? "map" : kind == Kind::Model ? "model" : "picture"; }
const char* kind_word(Kind kind) { return kind == Kind::Map ? "Map" : kind == Kind::Model ? "Model" : "Picture"; }
const char* sure_key(Sure sure) { return sure == Sure::Sure ? "sure" : sure == Sure::Likely ? "likely" : "guess"; }
const char* sure_word(Sure sure) { return sure == Sure::Sure ? "Sure" : sure == Sure::Likely ? "Likely" : "A guess"; }
const char* sure_text(Sure sure) {
    switch (sure) {
    case Sure::Sure: return "The files show it.";
    case Sure::Likely: return "Its name or look says so, and we found nothing that shows it to players.";
    default: return "We found nothing that uses it, but the game could still show it.";
    }
}

bool matches(const Piece& piece, const std::string& typed) {
    const RoomText& room = kRooms[static_cast<size_t>(piece.room)];
    const std::string all = lower(std::string(piece.title) + '\n' + piece.about + '\n' + room.name + '\n' + kind_word(piece.kind) + '\n' + sure_word(piece.sure));
    std::istringstream words(lower(typed));
    for (std::string word; words >> word;) {
        const bool file = std::ranges::any_of(piece.file_ids(), [&](uint32_t id) { return std::to_string(id) == word; });
        if (!file && all.find(word) == std::string::npos) return false;
    }
    return true;
}

std::vector<uint32_t> files_there(Gw2Dat& dat, const Piece& piece) {
    std::vector<uint32_t> out;
    for (const uint32_t file : piece.file_ids()) {
        uint32_t base = 0, row = 0;
        if (mft_row_of_file_id(dat, file, base, row)) out.push_back(file);
    }
    return out;
}

} // namespace castlemist::museum
