/// @file
/// @brief Tools > Achievements for the shell: every achievement of the archive under its group and
///        category, with its tiers, rewards and steps; the titles, masteries and mastery points.
///
/// The list comes from the content packs (castlemist/format/achievements.h) and shows before the
/// names do; names, texts and pictures are read on workers. Nothing goes online.
#pragma once

#include "castlemist/format/achievements.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/wiki_thing.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// What a row of the list is.
enum class AchieveSection : uint8_t { Achievements, Titles, Masteries, Points };
inline constexpr size_t kAchieveSections = 4;

/// All of it with its names, ready to be searched.
struct NamedAchievements {
    std::shared_ptr<const achieve::Achievements> all;
    achieve::Names names;
    std::array<std::vector<std::string>, kAchieveSections> keys;   ///< in lower case, by place
    std::array<std::vector<uint32_t>, kAchieveSections> order;     ///< titles from A to Z, masteries as in the game
};
std::shared_ptr<const NamedAchievements> name_list(std::shared_ptr<const achieve::Achievements> all, achieve::Names names);

struct AchieveQuery {
    static constexpr int kAny = -1, kNoGroup = -2;
    AchieveSection section = AchieveSection::Achievements;
    int group = kAny;           ///< in Achievements::groups; kNoGroup: the categories in none
    int category = kAny;        ///< in Achievements::categories
    int region = kAny;          ///< of masteries and points
    bool loose = false;         ///< only achievements in no category
    LinkSearch search;
};
struct AchieveView {
    AchieveSection section = AchieveSection::Achievements;
    std::vector<uint32_t> rows;             ///< places in that section's list
    /// How many each choice at the left would show under the search.
    std::array<size_t, kAchieveSections> sections{};
    std::vector<size_t> groups, categories, masteries, points;   ///< the last two by region
    size_t no_group = 0;
};
AchieveView view_achievements(const NamedAchievements& all, const AchieveQuery& query);

/// A line for each tier, "25 - 15 points - Bait"; many alike from the first on are one: "Every 5 up to 50 - 1 point".
std::string tier_lines(const std::vector<achieve::Tier>& tiers, const std::function<std::string(const achieve::Gift&)>& gift_name);
/// "1 gold 5 silver 20 copper".
std::string coins_text(uint32_t copper);

// ---------------------------------------------------------------- tool --

class AchievementTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, Top = 16 };
    using Picture = ripper::ImageRgba;
    using Section = AchieveSection;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;   ///< starts what the names need
        std::function<uint64_t()> names_epoch;
        std::function<std::string(uint32_t type, uint32_t id)> known_name;       ///< on a worker; "" for none
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;    ///< on a worker
        std::function<std::vector<cmap::GameText>(Gw2Dat* dat, const std::vector<uint32_t>& texts)> read_texts;   ///< on a worker
        std::function<std::string(uint32_t map)> map_name;                       ///< "" while it is not known
        std::function<uint64_t()> maps_serial;
        std::function<bool(uint32_t map, const std::array<float, 3>& pos)> open_map;   ///< false: the map has no file
        std::function<void(const achieve::Thing&)> open_thing;                   ///< the shell's window has it
        std::function<void(const cschema::ContentObjectId&)> open_object;        ///< and this
    };
    static Host app_host();

    /// A line at the left. Those of a group or of the masteries show while it is open.
    struct SideRow {
        enum class Kind : uint8_t { All, Group, NoGroup, Category, Titles, Masteries, Region, Points };
        Kind kind = Kind::All;
        int at = -1;             ///< the group, category or region
        std::string label;
        size_t count = 0;
        bool current = false, inner = false, open = false, opens = false;
    };
    struct Row {
        std::string name, about;     ///< "Daily - 10 points"
        uint32_t file = 0;           ///< its picture; 0: none
        bool faint = false;          ///< no open name
    };
    /// A thing in the details, with what a click on it does.
    struct Tile {
        enum class Go : uint8_t { Nowhere, Thing, Achievement, Title, Point, Category };
        std::string name, sub, about;
        uint32_t file = 0;
        bool faint = false;
        Go go = Go::Nowhere;
        uint32_t at = 0;             ///< a place in the list that goes with it
    };
    struct Block {
        enum class Kind : uint8_t { Head, Text, Faint, Tiles, Rows };   ///< Rows: a line each, for long texts
        Kind kind = Kind::Text;
        std::string text;
        std::vector<Tile> tiles;
    };
    struct Picked {
        bool any = false;
        std::string title, line;     ///< "Commander of Fools"; "Achievement 8660 - 25 points"
        uint32_t file = 0;
        std::vector<Block> blocks;
        std::string link;            ///< "" for one without a chat link
        bool can_map = false;
        std::string wrong;           ///< why the map did not open
        WikiThing wiki;              ///< for the button to its page
    };
    static constexpr size_t kPicturesKept = 1500;

    explicit AchievementTool(Host host);
    ~AchievementTool();
    AchievementTool(const AchievementTool&) = delete;
    AchievementTool& operator=(const AchievementTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(uint32_t file)> on_picture;   ///< that file's picture is here now

    void start();

    std::vector<SideRow> side() const;
    /// Picks a line at the left. A group that is picked again closes.
    void pick_side(SideRow::Kind kind, int at);
    void search(const std::string& typed);
    const std::string& typed() const { return typed_; }
    void only_loose(bool on);
    bool loose() const { return query_.loose; }
    const AchieveQuery& query() const { return query_; }

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    uint32_t id_of(size_t row) const;
    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    /// A click on a thing of the details.
    void go(size_t block, size_t tile);
    void open_object();
    void open_map();
    /// Shows one of a list, whatever is picked at the left.
    void show(Section section, uint32_t at);
    /// What the star is of; nothing for one that has no number.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h).
    void show_favorite(const std::string& kind, int64_t id);

    /// A file's picture, at most @p side pixels wide and high (picture_side.h). Null while it is read, without pixels
    /// when it has none.
    const Picture* picture(uint32_t file, int side);

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_; }
    float progress() const;
    /// How long each took, in milliseconds (the tour's log).
    struct Times {
        double list = 0, names = 0;
    };
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }
    bool texts_waiting() const { return asking_texts_; }
    const NamedAchievements* all() const { return all_.get(); }

private:
    struct Impl;
    struct Spot {
        Section section = Section::Achievements;
        uint32_t at = achieve::kNone;
        bool operator==(const Spot&) const = default;
        bool any() const { return at != achieve::kNone; }
    };
    void emit(unsigned changed);
    void read();
    void name();
    void list(unsigned also = 0);
    void timer(UINT_PTR id);
    void next_pictures();
    void pick_spot(Spot spot);
    bool show_waiting();
    void ask_texts();
    void show_picked();
    void show_achievement(uint32_t at);
    void show_title(uint32_t at);
    void show_mastery(uint32_t at);
    void show_point(uint32_t at);
    std::vector<uint32_t> texts_of(const Spot& spot) const;
    std::string text(uint32_t number, bool& locked) const;
    void add_text(uint32_t number, Block::Kind kind, const achieve::Achievement& a, bool counts, const char* before = "");
    void add_steps(const achieve::Achievement& a);
    void add_givers(const std::vector<uint32_t>& givers);
    Tile achievement_tile(uint32_t at) const;
    Tile thing_tile(uint32_t thing, uint32_t count) const;
    std::string category_path(uint32_t category) const;
    std::string shown(const achieve::Name& name) const;
    bool faint(const achieve::Name& name) const { return name.text.empty(); }
    const cschema::ContentObjectId* place_of(const Spot& spot) const;

    Host host_;
    std::shared_ptr<const NamedAchievements> all_;
    AchieveQuery query_;
    AchieveView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    int picked_row_ = -1;          ///< in view_.rows; -1 when the one picked is not in the list
    Spot spot_;
    Picked picked_;
    std::unordered_map<uint32_t, cmap::GameText> texts_;   ///< of the one picked
    char_editor::RecentCache<Picture, uint64_t> pictures_{kPicturesKept};   ///< by sized_key()
    std::vector<uint64_t> wanted_;   ///< the same keys; the newest last
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0, maps_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, text_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, asking_texts_ = false, drawing_ = false, picture_timer_ = false;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
