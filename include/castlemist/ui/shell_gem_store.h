/// @file
/// @brief Tools > Gem Store for the shell: everything the game's shop can sell, as the archive
///        knows it, by what it is, with the shop's own words and what is inside.
///
/// The list comes from the content packs (castlemist/format/gem_store.h) and shows before the
/// names do; names, texts and pictures are read on workers. Nothing goes online: prices and what
/// is on sale are the server's, and the window says so.
#pragma once

#include "castlemist/format/gem_store.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// All of it with its names, ready to be searched.
struct NamedGemStore {
    std::shared_ptr<const gems::GemStore> all;
    gems::Names names;
    std::vector<std::string> keys;    ///< the names in lower case, by offer
    std::vector<uint32_t> order;      ///< the offers from A to Z, those without a name last
};
std::shared_ptr<const NamedGemStore> name_list(std::shared_ptr<const gems::GemStore> all, gems::Names names);

struct GemQuery {
    static constexpr int kAny = -1;
    int group = kAny;                 ///< a gems::Group
    LinkSearch search;
};
struct GemView {
    std::vector<uint32_t> rows;       ///< places in GemStore::offers
    /// How many each group at the left would show under the search.
    std::array<size_t, gems::kGroups> groups{};
    size_t all = 0;
};
GemView view_gem_store(const NamedGemStore& all, const GemQuery& query);

/// What an offer looks like on somebody, as a wardrobe link for Character Creation: its outfit, or
/// the armor and back item it is or has in it. Nullopt when there is nothing to wear.
std::optional<chat::LookLink> look_of(const gems::GemStore& all, const gems::Offer& offer);

// ---------------------------------------------------------------- tool --

class GemStoreTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, Top = 16 };
    using Picture = ripper::ImageRgba;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;   ///< starts what the names need
        std::function<uint64_t()> names_epoch;
        std::function<std::string(uint32_t type, uint32_t id)> known_name;       ///< on a worker; "" for none
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;    ///< on a worker
        std::function<Picture(Gw2Dat* dat, uint32_t model, int side)> drawn;     ///< on a worker: a model from the front
        std::function<std::vector<cmap::GameText>(Gw2Dat* dat, const std::vector<uint32_t>& texts)> read_texts;   ///< on a worker
        std::function<void(uint32_t file)> open_file;                            ///< the main window shows it
        std::function<void(const chat::LookLink&)> open_look;                    ///< Character Creation puts it on
        std::function<void(const std::string& link)> open_collectible;           ///< the shell's window has it
        std::function<void(const cschema::ContentObjectId&)> open_object;        ///< and this
    };
    static Host app_host();

    struct SideRow {
        int group = GemQuery::kAny;
        std::string label;
        size_t count = 0;
        bool current = false;
    };
    struct Row {
        std::string name, about;     ///< "Glider - 93331"
        uint32_t file = 0;           ///< its picture; 0: none
        bool faint = false;          ///< no open name
    };
    /// An offer, or a thing that is only inside one.
    struct Spot {
        bool thing = false;
        uint32_t at = gems::kNone;   ///< in GemStore::offers or GemStore::things
        bool operator==(const Spot&) const = default;
        bool any() const { return at != gems::kNone; }
    };
    struct Tile {
        std::string name, sub;
        uint32_t file = 0;
        bool faint = false;
        Spot go;                     ///< what a click on it shows
    };
    struct Block {
        enum class Kind : uint8_t { Head, Text, Faint, Tiles };
        Kind kind = Kind::Text;
        std::string text;
        std::vector<Tile> tiles;
    };
    struct Picked {
        bool any = false;
        std::string title, line;     ///< "Item 93331 - unlocks glider 57"
        uint32_t type = 0, id = 0;   ///< its content type and number; 0: it has none
        uint32_t file = 0;           ///< its icon
        uint32_t model = 0;          ///< the file of its model; 0: none
        bool draws = false;          ///< drawn() gives a picture of it
        std::vector<Block> blocks;
        std::string link;            ///< "" for one without a chat link
        std::string collectible;     ///< the link that finds it in Collectibles; "" when it is not one
        bool can_wear = false;
        WikiThing wiki;              ///< for the button to its page
    };
    static constexpr size_t kPicturesKept = 1500, kDrawnKept = 24;

    explicit GemStoreTool(Host host);
    ~GemStoreTool();
    GemStoreTool(const GemStoreTool&) = delete;
    GemStoreTool& operator=(const GemStoreTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(uint32_t file)> on_picture;   ///< that file's picture is here now

    void start();

    std::vector<SideRow> side() const;
    void pick_side(int group);
    void search(const std::string& typed);
    const std::string& typed() const { return typed_; }
    const GemQuery& query() const { return query_; }

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    uint32_t offer_at(size_t row) const { return row < view_.rows.size() ? view_.rows[row] : gems::kNone; }
    int picked_row() const { return picked_row_; }
    void pick(int row);
    const Picked& picked() const { return picked_; }
    /// A click on a thing of the details.
    void go(size_t block, size_t tile);
    /// Shows an offer, whatever is picked at the left, or a thing that is only inside one.
    void show(Spot spot);
    /// What the star is of; nothing for one that has no number.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h).
    void show_favorite(const std::string& kind, int64_t id);
    void open_model();
    void open_collectible();
    void wear();
    void open_object();

    /// A file's picture; null while it is read, without pixels when it has none.
    /// At most @p side pixels wide and high (picture_side.h).
    const Picture* picture(uint32_t file, int side);
    /// The large picture of the one picked, drawn from its model; as above.
    const Picture* drawn(int side);

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_; }
    float progress() const;
    /// How long each took, in milliseconds (the tour's log).
    struct Times {
        double list = 0, names = 0, models = 0;
    };
    const Times& times() const { return times_; }
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0) + (drawing_model_ ? 1 : 0); }
    bool texts_waiting() const { return asking_texts_; }
    bool models_waiting() const { return !models_ && all_ != nullptr; }
    const NamedGemStore* all() const { return all_.get(); }

private:
    struct Impl;
    /// What Collectibles knows of a thing: the file of its model, and the link that finds it there.
    struct Seen {
        uint32_t model = 0;
        std::string link;
    };
    using Models = std::unordered_map<uint64_t, Seen>;   ///< by content type and number
    void emit(unsigned changed);
    void read();
    void name();
    void read_models();
    void list(unsigned also = 0);
    void timer(UINT_PTR id);
    void next_pictures();
    void next_drawn();
    void pick_spot(Spot spot);
    bool show_waiting();
    void ask_texts();
    void show_picked();
    void show_offer(const gems::Offer& o, const gems::Name& name);
    void show_item(const gems::Thing& t);
    void add_text(uint32_t number, Block::Kind kind);
    std::string text(uint32_t number) const;
    std::vector<uint32_t> texts_of(const Spot& spot) const;
    /// The thing a spot is of; null for a package, a story or an upgrade.
    const gems::Thing* thing_of(const Spot& spot) const;
    uint32_t model_of(const gems::Thing& t) const;
    Tile offer_tile(uint32_t at, uint32_t count) const;
    Tile thing_tile(uint32_t at, uint32_t count) const;
    std::string shown(const gems::Name& name) const;

    Host host_;
    std::shared_ptr<const NamedGemStore> all_;
    std::shared_ptr<const Models> models_;
    GemQuery query_;
    GemView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    int picked_row_ = -1;          ///< in view_.rows; -1 when the one picked is not in the list
    Spot spot_;
    Picked picked_;
    std::unordered_map<uint32_t, cmap::GameText> texts_;   ///< of the one picked
    char_editor::RecentCache<Picture, uint64_t> pictures_{kPicturesKept};   ///< by sized_key()
    char_editor::RecentCache<Picture, uint64_t> drawn_{kDrawnKept};
    std::vector<uint64_t> wanted_;   ///< the same keys; the newest last
    uint64_t wanted_model_ = 0;
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, text_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, asking_texts_ = false, drawing_ = false, drawing_model_ = false, picture_timer_ = false;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
