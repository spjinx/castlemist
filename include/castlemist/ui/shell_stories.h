/// @file
/// @brief Tools > Stories for the shell: the seasons and stories of the archive as one plays them, the
///        quests of a story, and for each quest its steps, maps, talk scenes, cutscenes, people,
///        letters and spoken lines.
///
/// The list comes from the content packs (castlemist/format/stories.h) and shows before the texts
/// do; texts and pictures are read on workers. Nothing goes online.
#pragma once

#include "castlemist/format/stories.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/wiki_thing.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// All of it with its texts, ready to be searched.
struct NamedStories {
    std::shared_ptr<const story::Stories> all;
    story::Texts texts;
    std::vector<std::string> stories;   ///< the name of each: "My Story (charr)", "Story 4"
    std::vector<bool> open_story;       ///< whether that name is the game's
    std::vector<std::string> keys;      ///< of the quests, in small letters
};
std::shared_ptr<const NamedStories> name_stories(std::shared_ptr<const story::Stories> all, story::Texts texts);

struct StoryQuery {
    static constexpr int kAny = -1, kLoose = -2;
    int season = kAny;          ///< in Stories::seasons; kLoose: the stories in none
    int story = kAny;           ///< in Stories::stories
    int race = kAny;            ///< only what this race can play (0-4)
    int order = kAny;           ///< and players of this order (0 Vigil, 1 Whispers, 2 Priory)
    LinkSearch search;
};
struct StoryView {
    /// A line of the list: a quest, or the heading above some.
    struct Line {
        uint32_t quest = story::kNone;
        uint32_t story = story::kNone;
        uint32_t act = story::kNone;    ///< of a heading; kNone: the story's own, or that of quests in no chain
        bool loose = false;             ///< the heading of quests that no other leads to
    };
    std::vector<Line> lines;
    size_t quests = 0;                  ///< in `lines`
    /// How many quests each choice at the left would show under the search.
    size_t all = 0, loose = 0;
    std::vector<size_t> seasons, stories;
};
StoryView view_stories(const NamedStories& all, const StoryQuery& query);

/// "human players of the Vigil"; "" when everyone may play it.
std::string quest_players(const story::Stories& all, const story::Quest& q);

// ---------------------------------------------------------------- tool --

class StoryTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, Top = 16 };
    using Picture = ripper::ImageRgba;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;   ///< on a worker
        story::KnownName known_name;             ///< on a worker: the names the web API gave
        std::function<uint64_t()> names_epoch;   ///< moves when it may know more names
        std::function<void(uint32_t file)> open_map;
        std::function<void(uint32_t file)> open_file;                           ///< in the main window's viewer
        std::function<void(const std::string& of, std::vector<uint32_t> texts)> open_lines;   ///< the shell's window has it
        std::function<void(const std::string& name)> open_person;               ///< and this
        std::function<void(const cschema::ContentObjectId&)> open_object;       ///< and this
    };
    static Host app_host();

    /// A line at the left. The stories of a season show while it is open.
    struct SideRow {
        enum class Kind : uint8_t { All, Season, Loose, Story };
        Kind kind = Kind::All;
        int at = -1;                 ///< the season or story
        std::string label;
        size_t count = 0;
        bool current = false, inner = false, open = false, opens = false;
    };
    struct Row {
        bool head = false;           ///< a heading: `name` alone
        std::string name, about;     ///< "Lion's Arch - level 20 - Vigil"
        std::string number;          ///< its place in the story; "" for one in no chain
        uint32_t file = 0;           ///< its picture; 0: none
        bool faint = false;          ///< no open name; a heading: of a chapter, not of a story
    };
    /// A thing in the details, with what a click on it does.
    struct Tile {
        enum class Go : uint8_t { Nowhere, Quest, Map, File, Person, Lines };
        std::string name, sub, about;
        uint32_t file = 0;
        bool faint = false;
        Go go = Go::Nowhere;
        uint32_t at = 0;             ///< a place in the list that goes with it, or a file
    };
    struct Block {
        enum class Kind : uint8_t { Head, Text, Faint, Tiles, Rows };   ///< Tiles: maps, with wide pictures
        Kind kind = Kind::Text;
        std::string text;
        std::vector<Tile> tiles;
    };
    struct Picked {
        bool any = false;
        /// What it is, for whoever shows more of it: its number and whether that is a story's or a quest's.
        enum class What : uint8_t { Story, Quest } what = What::Quest;
        uint32_t id = 0;
        std::string title, line;     ///< "Quest 102 - level 30 - My Story (charr)"
        uint32_t file = 0;
        std::vector<Block> blocks;
        bool can_before = false, can_after = false;   ///< the list has a quest above or below
        WikiThing wiki;              ///< for the button to its page
    };
    static constexpr size_t kPicturesKept = 900;

    explicit StoryTool(Host host);
    ~StoryTool();
    StoryTool(const StoryTool&) = delete;
    StoryTool& operator=(const StoryTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(uint32_t file)> on_picture;   ///< that file's picture is here now

    void start();

    std::vector<SideRow> side() const;
    /// Picks a line at the left. A season that is picked again closes.
    void pick_side(SideRow::Kind kind, int at);
    void search(const std::string& typed);
    const std::string& typed() const { return typed_; }
    void only_for(int race, int order);
    const StoryQuery& query() const { return query_; }

    size_t row_count() const { return view_.lines.size(); }
    Row row(size_t at) const;
    uint32_t id_of(size_t row) const;       ///< a quest's number; 0 for a heading
    int picked_row() const { return picked_row_; }
    void pick(int row);
    /// The quest above (-1) or below (+1) the one picked; headings are stepped over.
    void step(int by);
    const Picked& picked() const { return picked_; }
    /// A click on a thing of the details.
    void go(size_t block, size_t tile);
    void open_object();
    /// Shows a quest or a story, whatever is picked at the left.
    void show_quest(uint32_t at);
    void show_story(uint32_t at);
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);

    /// A file's picture; null while it is read, without pixels when it has none.
    /// At most @p side pixels wide and high (picture_side.h).
    const Picture* picture(uint32_t file, int side);

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_; }
    float progress() const;
    /// How long each took, in milliseconds (the tour's log).
    struct Times {
        double list = 0, texts = 0;
    };
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }
    const NamedStories* all() const { return all_.get(); }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void name();
    void list(unsigned also = 0);
    bool show_waiting();
    void timer(UINT_PTR id);
    void next_pictures();
    void show_picked();
    void show_story_details(uint32_t at);
    void show_quest_details(uint32_t at);
    void add_steps(const story::Quest& q);
    void add_ways(const char* head, const char* many, const std::vector<uint32_t>& quests);
    void add_scenes(const story::Quest& q);
    void add_cutscenes(const std::vector<uint32_t>& cutscenes, const char* head, const char* note);
    void add_lines(const story::Quest& q);
    void head(std::string text) { picked_.blocks.push_back({Block::Kind::Head, std::move(text), {}}); }
    void words(std::string text, bool faint = false) { picked_.blocks.push_back({faint ? Block::Kind::Faint : Block::Kind::Text, std::move(text), {}}); }
    Tile quest_tile(uint32_t at) const;
    Tile map_tile(uint32_t map) const;
    std::string quest_name(uint32_t at) const;
    std::string story_name(uint32_t at) const;
    std::string map_name(uint32_t at) const;

    Host host_;
    std::shared_ptr<const NamedStories> all_;
    StoryQuery query_;
    StoryView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    int picked_row_ = -1;          ///< in view_.lines; -1 when the one picked is not in the list
    uint32_t quest_ = story::kNone, story_ = story::kNone;   ///< the one picked; the story while no quest is
    Picked picked_;
    char_editor::RecentCache<Picture, uint64_t> pictures_{kPicturesKept};   ///< by sized_key()
    std::vector<uint64_t> wanted_;   ///< the same keys; the newest last
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, drawing_ = false, picture_timer_ = false;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
