/// @file
/// @brief The game's stories out of the content packs, in the order one plays them: seasons, their
///        stories, the quests of a story, the steps and goals of a quest, and what belongs to it:
///        maps, talk scenes, cutscenes, spoken lines and letters.
///
/// docs/research/gw2-stories.md says where each field was found, how it was checked and how sure each
/// link is. Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::story {

/// No place in a list.
inline constexpr uint32_t kNone = 0xFFFFFFFF;

/// Who may play a story: the numbers of the five races, or everyone.
inline constexpr uint32_t kEveryRace = 5;
/// "Asura"; "" for kEveryRace and any other number.
const char* race_name(uint32_t race);

/// What an earlier choice of the player decides: the order joined, or the people helped.
enum class Choice : uint8_t { None, Vigil, Whispers, Priory, Grawl, Hylek, Ogre, Quaggan, Skritt };
/// "Durmand Priory"; "" for None.
const char* choice_name(Choice choice);
inline bool is_order(Choice c) { return c == Choice::Vigil || c == Choice::Whispers || c == Choice::Priory; }

struct Season {
    cschema::ContentObjectId place;
    std::string api_id;             ///< the web API's id
    uint32_t name_text = 0;
    uint32_t picture = 0;           ///< file: a wide strip
    uint32_t order = 0;
    std::vector<uint32_t> stories;  ///< in Stories::stories, as one plays them
};

/// A chapter of a story that has several.
struct Act {
    uint32_t name_text = 0;
    std::vector<uint32_t> quests;
};

struct Story {
    uint32_t id = 0;                ///< the web API's too
    cschema::ContentObjectId place;
    uint32_t season = kNone;        ///< in Stories::seasons
    uint32_t name_text = 0, about_text = 0;
    uint32_t when_text = 0;         ///< "1325 AE"
    uint32_t need_text = 0;         ///< what one must have to play it
    uint32_t level = 0, order = 0;
    uint32_t race = kEveryRace;
    uint32_t picture = 0;           ///< file; few have one
    bool unlocks = false;           ///< it has to be unlocked first
    std::vector<Act> acts;
    std::vector<uint32_t> quests;   ///< in Stories::quests: those of the chain by act and stage, then the others
    uint32_t in_chain = 0;          ///< how many of `quests` the first one leads to
};

struct Goal {
    uint32_t number = 0, kind = 0;
    uint32_t text = 0;
    uint32_t area_text = 0;         ///< the name of the area it is in
};

struct Step {
    uint32_t active_text = 0;       ///< the journal while it is the current one
    uint32_t done_text = 0;         ///< and once it is done
    uint32_t extra_text = 0;
    uint32_t map = kNone;           ///< in Stories::maps: where it takes place
    std::vector<uint32_t> inside;   ///< in Stories::maps: the instances it opens
    std::vector<Goal> goals;
};

/// A letter the player gets for a quest.
struct Letter {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t title_text = 0, from_text = 0, text = 0;
};

struct Quest {
    uint32_t id = 0;                ///< the web API's too
    cschema::ContentObjectId place;
    uint32_t story = kNone, act = kNone;   ///< act: in that story's `acts`
    uint32_t name_text = 0;
    uint32_t level = 0;
    uint32_t picture = 0;           ///< file; one in eight has one
    uint32_t stage = 0;             ///< 1 for the first of its story; quests with one stage are choices. 0: not in the chain
    std::vector<uint32_t> next, before;   ///< quests; more than one: the player's choices decide
    Choice choice = Choice::None;   ///< only for players who chose this
    std::vector<uint32_t> unlocked_by;    ///< quests that give what this one asks for
    std::vector<Step> steps;
    std::vector<uint32_t> own_maps;       ///< the instances of its steps, in order, each once
    std::vector<Letter> letters;
};

/// Someone in a talk scene.
struct Person {
    uint32_t slot = 0;
    bool player = false;
    uint32_t race = kEveryRace, sex = 2;  ///< 0 male, 1 female
    uint32_t creature = 0;          ///< the number of the character; 0: none
    uint32_t name_text = 0;         ///< what the scene calls them
    uint32_t creature_text = 0;     ///< the character's own name
};
/// People who talk in front of a painted or a plain background.
struct Scene {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t file = 0;              ///< the stage: a cutscene file that many scenes share
    std::vector<Person> cast;
    struct Line {
        uint32_t text = 0;
        uint32_t who = kNone;       ///< in `cast`
    };
    std::vector<Line> lines;
};

struct Cutscene {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t file = 0;
    std::vector<uint32_t> lines;    ///< text numbers
};

/// A line of a script: people talk as one walks by, or when one talks to them.
struct Spoken {
    uint32_t text = 0;
    uint32_t name_text = 0;         ///< the speaker's
    bool player = false;
};

/// A map that quests use, with what lies in its own folder of the game's content.
struct Map {
    uint32_t id = 0;
    cschema::ContentObjectId place;
    uint32_t file = 0;              ///< the map's file
    uint32_t picture = 0;           ///< file: its loading picture
    uint32_t name_text = 0;
    bool instance = false;          ///< of its own for each player or party
    std::vector<uint32_t> quests;   ///< those that have it in `own_maps`
    std::vector<uint32_t> scenes, cutscenes;   ///< in Stories; read for instances only
    std::vector<Spoken> spoken;     ///< each text once
};

struct Stories {
    std::vector<Season> seasons;    ///< in the game's order
    std::vector<Story> stories;     ///< by season, as one plays them; those in none last, by id
    std::vector<Quest> quests;      ///< by id
    std::vector<Map> maps;          ///< by id
    std::vector<Scene> scenes;
    std::vector<Cutscene> cutscenes;
    /// Cutscenes in a folder named after the same episode as a story's quests: by story. Likely, not proven.
    std::vector<std::vector<uint32_t>> episode_cutscenes;
    std::string error;              ///< why the list is empty
    bool stopped = false;
    uint32_t find_quest(uint32_t id) const;   ///< kNone for no such number
    uint32_t find_story(uint32_t id) const;
    /// The one quest of a story's chain, or kNone when it has several.
    uint32_t only_quest(const Story& s) const { return s.in_chain == 1 ? s.quests.front() : kNone; }
    /// What to show for a quest: its own picture, else that of its first own map, else of its first map; 0: none.
    uint32_t picture_of(const Quest& q) const;
    /// The map a quest is in first: an instance before an open map; kNone.
    uint32_t main_map(const Quest& q) const;
};

/// Reads them all. @p read_pack is called on up to eight threads at once. @p progress gets the
/// number of packs done, on any of them; @p stop is asked before each pack.
Stories load_stories(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {}, const std::function<bool()>& stop = {});

/// A quest's name and where it comes from.
struct QuestName {
    /// Story: it is the only quest of it. Map: called like its own map, which is right for most. Known: the web API's.
    enum class From : uint8_t { None, Own, Story, Map, Known };
    std::string text;               ///< "" when no name is open
    From from = From::None;
    uint32_t locked = 0;            ///< its own text, when the game has not given its key
    bool operator==(const QuestName&) const = default;
};

/// Every text of the stories, the scenes and the cutscenes, but not the scripts' lines.
struct Texts {
    std::unordered_map<uint32_t, cmap::GameText> by_number;
    std::vector<QuestName> quests;  ///< by place in Stories::quests
    /// "" for a text that is locked, empty or not there.
    const std::string& text(uint32_t number) const;
    bool locked(uint32_t number) const;
    /// Someone's name, as the scene has it or their own; "" when both are locked.
    const std::string& name(const Person& p) const { return text(p.name_text).empty() ? text(p.creature_text) : text(p.name_text); }
};
Texts read_texts(const Stories& all, const cmap::TextSource& source, const std::function<bool()>& stop = {});
/// Names from somewhere else, for what the files keep locked: "" for one that is not known.
/// @p api_id: a season's, which has no number.
enum class Named : uint8_t { Season, Story, Quest };
using KnownName = std::function<std::string(Named what, uint32_t id, const std::string& api_id)>;
/// Puts them where @p texts has no name, or only that of a quest's map.
void add_known_names(const Stories& all, Texts& texts, const KnownName& known);
/// "Ever Vigilant", "Locked (text 12)" or "No name".
std::string shown_name(const QuestName& name);

/// A map's name cut to what a quest would be called: "Hallowed Ground: Kodash Bazaar" is "Hallowed Ground";
/// "" for one that says it is a place ("Lion's Arch (Past)").
std::string quest_name_of_map(const std::string& map);
/// A story's name without its number: "8. City of Hope" is "City of Hope".
std::string quest_name_of_story(const std::string& story);

} // namespace castlemist::story
