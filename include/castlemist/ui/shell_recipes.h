/// @file
/// @brief Tools > Recipes for the shell: every crafting recipe of the archive, the one picked as a
///        tree of what goes into it, and what a thing is used in.
///
/// The list comes from the content packs (castlemist/format/recipes.h) and shows before the names
/// do; names and pictures are read on workers. Nothing goes online. No Slint here. UI thread only.
#pragma once

#include "castlemist/format/recipes.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The recipes with the names of all they name, ready to be searched.
struct NamedRecipes {
    static constexpr uint32_t kNone = 0xFFFFFFFF;
    std::shared_ptr<const recipes::Recipes> all;
    std::vector<collect::Name> names;    ///< by thing
    std::vector<uint32_t> made;          ///< by recipe: the thing it makes; kNone when the data has none
    std::vector<std::string> keys;       ///< by recipe, in lower case: the name and the group it is in
    std::vector<uint32_t> by_name;       ///< the recipes from A to Z, those without an open name last
    std::vector<uint32_t> raw;           ///< the things that go into a recipe and that none makes, the same way

    const collect::Name* name(recipes::Key key) const;   ///< nullptr: no such thing
};
std::shared_ptr<const NamedRecipes> name_recipes(std::shared_ptr<const recipes::Recipes> all, std::vector<collect::Name> names);

struct RecipeQuery {
    static constexpr int kEvery = -1, kNoCraft = recipes::kCrafts, kRaw = kNoCraft + 1, kGroups = kRaw + 1;
    int group = kEvery;                  ///< a craft, or one of these
    uint32_t from = 0, to = 0xFFFFFFFF;  ///< ratings
    LinkSearch search;
};
/// A row of the list: a recipe, or a thing that no recipe makes.
struct RecipeHit {
    enum class Is : uint8_t { Recipe, Makes, Uses, Learned, Raw };   ///< Makes, Uses, Learned: with the item of a pasted link
    uint32_t at = 0;                     ///< a recipe, or with Raw a thing
    Is is = Is::Recipe;
    bool operator==(const RecipeHit&) const = default;
};
struct RecipeView {
    std::vector<RecipeHit> rows;
    size_t all = 0;                      ///< how many each choice at the left would show
    std::array<size_t, RecipeQuery::kGroups> groups{};
};
RecipeView view_recipes(const NamedRecipes& all, const RecipeQuery& query);

/// "Exotic weapon, level 80", "Currency".
std::string thing_facts(const recipes::Thing& thing);
/// "1 second", "2.5 seconds", "3 minutes", "2 hours 5 minutes".
std::string making_time(uint64_t ms);

// ---------------------------------------------------------------- tool --

class RecipeTool {
public:
    /// What an on_change tells the window to read again. Lines: the right side's rows, both tabs.
    /// Top: to the row picked.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, Lines = 16, Top = 32 };
    using Picture = ripper::ImageRgba;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;   ///< starts the content map: a thing's model comes from it
        std::function<bool()> map_ready;
        std::function<uint64_t()> names_epoch;
        std::function<std::string(uint32_t type, uint32_t id)> known_name;       ///< on a worker; "" for none
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;    ///< on a worker
        std::function<std::string(Gw2Dat* dat, uint32_t text)> text;             ///< "" when locked; on a worker
        std::function<std::vector<uint32_t>(uint32_t type, uint32_t id)> files;  ///< of an object; while map_ready() only
        std::function<std::vector<uint32_t>(uint32_t item)> given_files;         ///< of what an item gives: its skin
        /// The ids of the game's public recipe list, from its web API; @p why says what went wrong. On a
        /// worker, and only when the user asks for the marks.
        std::function<std::vector<uint32_t>(std::string& why)> public_recipes;
        std::function<bool(uint32_t file)> is_model;                             ///< the shell's window has it
        std::function<void(uint32_t file)> open_file;
        std::function<void(const cschema::ContentObjectId&)> open_object;        ///< the shell's window has it
    };
    static Host app_host();
    static std::vector<uint32_t> app_public_recipes(std::string& why);   ///< kept for a day

    /// A line at the left: a RecipeQuery::group.
    struct SideRow {
        int group = RecipeQuery::kEvery;
        std::string label;
        size_t count = 0;
        bool current = false;
    };
    struct Row {
        std::string name, line;   ///< "Gift of Metal"; "Weaponsmith · Legendary trophy"
        std::string rating;       ///< "400"; "" for a raw material
        std::string tag;          ///< "Makes it", "Uses it", "It teaches" when the item of a link is asked for; "Extra"
        uint32_t icon = 0;        ///< file; 0: none
        bool locked = false;      ///< no open name
    };
    struct Picked {
        bool any = false;
        std::string title, line;      ///< "Gift of Metal"; "Recipe 6074 · Weaponsmith · rating 400"
        std::string facts;            ///< "Exotic weapon, level 80"
        std::string about;            ///< the game's own words
        std::string learned, needs, also;
        std::string extra;            ///< that it is not in the public list, when these are marked
        std::string link;             ///< the recipe's, or that of an item without one
        uint32_t icon = 0;
        size_t recipes = 0, recipe_at = 0;   ///< how many make it
        size_t uses = 0;
        bool can_model = false;
        bool made = false;            ///< it has a recipe: the tree is there
        WikiThing wiki;               ///< the thing's, for the button to its page
    };
    /// A row at the right: of the tree, of the raw materials, or a recipe it goes into.
    struct Line {
        std::string name, count, note;   ///< note: "Weaponsmith, rating 400"; "needs itself"
        uint32_t icon = 0;
        int depth = 0;
        bool can_open = false, open = false, locked = false;
        size_t choices = 0, choice = 0;  ///< how many recipes make it, when more than one does
    };
    static constexpr size_t kPicturesKept = 1500;

    explicit RecipeTool(Host host);
    ~RecipeTool();
    RecipeTool(const RecipeTool&) = delete;
    RecipeTool& operator=(const RecipeTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void()> on_pictures;   ///< some of those asked for are there

    void start();

    std::vector<SideRow> side() const;
    void pick_side(int group);
    void search(const std::string& typed);
    /// "" for no end: from 0, or up to the highest.
    void set_ratings(const std::string& from, const std::string& to);

    /// Marks the recipes that are not in the game's public list. Off at first.
    void mark_extra(bool on);
    bool marks_extra() const { return mark_extra_; }

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    RecipeHit hit(size_t at) const { return at < view_.rows.size() ? view_.rows[at] : RecipeHit{}; }
    /// A file's picture; null while it is read, without pixels when there is none.
    /// At most @p side pixels wide and high (picture_side.h).
    const Picture* picture(uint32_t file, int side);
    int picked_row() const { return picked_row_; }
    void pick(int row);

    const Picked& picked() const { return picked_; }
    /// Shows a thing with the recipe that makes it (its first, or the place in list() given).
    void show(recipes::Key what, int recipe = -1);
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    /// The one before.
    void back();
    bool can_back() const { return !before_.empty(); }
    /// Another recipe for the thing picked.
    void step_recipe(int by);

    /// The right side: the tree (or all raw materials), or what it is used in.
    enum class Tab { Tree, Uses };
    Tab tab() const;
    void set_tab(Tab tab);
    bool raw() const { return raw_; }
    void set_raw(bool on);
    size_t line_count() const;
    Line line(size_t at) const;
    std::string lines_note() const;        ///< over the rows
    void toggle(size_t at);                ///< opens or closes a row of the tree
    void step_choice(size_t at, int by);   ///< another recipe for a row of the tree
    void open_all();
    void close_all();
    void pick_line(size_t at);             ///< shows that thing, or that recipe

    void open_model();
    void open_object();

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_; }
    float progress() const;
    struct Times {
        double list = 0, names = 0;        ///< in milliseconds (the tour's log)
    };
    const std::string& typed() const { return typed_; }
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }
    const NamedRecipes* all() const { return all_.get(); }

private:
    struct Impl;
    struct Shown {
        recipes::Key what;
        int recipe = -1;
        bool operator==(const Shown&) const = default;
    };
    void emit(unsigned changed);
    void read();
    void name();
    void list();
    bool show_waiting();
    void ask_public();
    bool is_extra(size_t recipe) const;
    void timer(UINT_PTR id);
    void next_pictures();
    void go(const Shown& to);
    void show_picked();
    void find_model();
    void make_tree();
    void make_lines();
    bool is_shown(const RecipeHit& hit) const;
    std::string name_of(recipes::Key key, bool* locked = nullptr) const;

    Host host_;
    std::shared_ptr<const recipes::Recipes> list_;
    std::shared_ptr<const NamedRecipes> all_;
    RecipeQuery query_;
    RecipeView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    std::vector<uint32_t> public_;        ///< the public list's ids, in order; empty while not known
    std::string public_error_;
    bool mark_extra_ = false, asking_public_ = false;
    int picked_row_ = -1;                 ///< in view_.rows
    Shown shown_;                         ///< with picked_.any
    std::vector<Shown> before_;
    Picked picked_;
    uint32_t model_ = 0;                  ///< file
    recipes::Choices choices_;
    recipes::Tree tree_;
    std::vector<recipes::Amount> raw_list_;   ///< by name
    std::string raw_note_;
    std::vector<uint32_t> uses_;
    Tab tab_ = Tab::Tree;
    bool raw_ = false, whole_ = true;
    char_editor::RecentCache<Picture, uint64_t> pictures_{kPicturesKept};   ///< by sized_key()
    std::vector<uint64_t> wanted_;        ///< the same keys; the newest last
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, text_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, drawing_ = false, picture_timer_ = false, map_was_ready_ = false;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
