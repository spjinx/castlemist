/// @file
/// @brief Tools > All chat links: every chat link the archive can give, behind the shell's
///        window -- the kinds, the search, what tells likely links from the others, the row picked,
///        and the links without a list (coins, builds, templates and the rest), read and put together.
/// @ingroup ui
///
/// Nothing is read before the window opens. A worker reads the content packs once
/// (castlemist/format/chat_link_list.h) and gathers the names; every search and order runs
/// on a worker too. The window (src/shell/chat_links_window.cpp) reads the state after each
/// on_change and calls the actions. No Slint here. UI thread only.
///
/// Names are the app's own (content_names.cpp): the web API's when saved, else the game's
/// text. A row on show whose name nobody asked for yet is asked for, as in the main list.
///
/// A pasted link can carry the keys of its own locked texts. They are tried on those texts, and
/// what they open shows until the program ends. No key and no player's name of a pasted link is
/// saved or written to a log.
#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_list.h"
#include "castlemist/format/chat_link_texts.h"
#include "castlemist/format/chat_link_words.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_chat_links.cpp

/// What the search box asks for.
struct LinkSearch {
    enum class By { Nothing, Words, Id, Link, OtherLink };
    By by = By::Nothing;
    std::vector<std::string> words;   ///< lower case; all must be in the name
    uint32_t id = 0;                  ///< Id, Link
    int kind = -1;                    ///< Link
    chat::ItemLink item;              ///< Link to an item: its quantity, skin and upgrades
    std::string other;                ///< OtherLink: what it is ("Coin"); "" when it does not read
    chat::Decoded link;               ///< Link, OtherLink
};
/// "[&AgH1WQAA]" is a link, "23029" an id (or a number in a name), the rest words.
LinkSearch parse_link_search(const std::string& typed);

/// What the star of a kind of link is kept as, by chat::link_kinds(): "item", "skin". An outfit is one of Collectibles'.
const char* favorite_kind_of_link(int kind);

/// The list with its names. Never changes once made.
struct NamedLinks {
    std::shared_ptr<const chat::LinkList> list;
    std::vector<std::string> names;    ///< by row; "" for none
    std::vector<uint8_t> marks;        ///< by row: chat::LinkMark
    std::string keys;                  ///< what the search looks in, in lower case, one row after the other
    std::vector<uint32_t> key_at;      ///< by row, and the end
    std::vector<uint32_t> by_name;     ///< the rows from A to Z, those without a name last
    std::string_view key(uint32_t row) const { return std::string_view(keys).substr(key_at[row], key_at[row + 1] - key_at[row]); }
};
/// @p maps: the maps' names by id; a map point is found by its kind and its map too.
/// Null when @p stop is set.
std::shared_ptr<const NamedLinks> name_links(std::shared_ptr<const chat::LinkList> list, std::vector<std::string> names,
                                             const std::unordered_map<uint32_t, std::string>& maps, const std::atomic<bool>* stop = nullptr);

enum class LinkColumn : int { Name = 0, Id = 1, Users = 2 };
struct LinkQuery {
    int kind = -1;    ///< a place in chat::link_kinds(); -1: all
    int mark = -1;    ///< a chat::LinkMark; -1: all
    LinkSearch search;
    LinkColumn column = LinkColumn::Id;
    bool ascending = true;
};
struct LinkView {
    std::vector<uint32_t> rows;                         ///< places in LinkList::rows()
    std::array<size_t, chat::kLinkKinds> kinds{};       ///< what each kind has under the search and the mark
    std::array<size_t, chat::kLinkMarks> marks{};       ///< what each mark has under the search and the kind
    size_t all_kinds = 0, all_marks = 0;
};
LinkView view_links(const NamedLinks& links, const LinkQuery& query);

/// "Exotic weapon, level 80"; "" when nothing is known.
std::string item_facts(const chat::LinkRow& row);
/// "Heavy coat", "Greatsword".
std::string skin_facts_text(const cmap::SkinFacts& facts);

// ---- the window's model

class ChatLinkTool {
public:
    /// What an on_change tells the window to read again.
    /// Parts: the lines of a link without a list. Typed: what the search box shows.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Boxes = 8, Top = 16, Parts = 32, Typed = 64, Reveal = 128 };   ///< Reveal: scroll to the row picked
    using Icon = char_editor::WardrobeIcon;
    enum class FileKind { None, Picture, Model, Other };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;   ///< its content packs; null without one
        /// Starts what the names and pictures need (the content map); on @p notify when it is done.
        std::function<void(HWND notify)> prepare;
        std::function<bool()> map_ready;         ///< the content map can be asked now
        std::function<uint64_t()> names_epoch;   ///< moves when the names have to be gathered again
        /// The name of each row, "" for none. On a worker.
        std::function<std::vector<std::string>(const chat::LinkList&, const std::atomic<bool>& stop)> names;
        /// One name as it is now; nullopt: nobody asked for it yet.
        std::function<std::optional<std::string>(uint32_t type, uint32_t id)> name;
        std::function<void(const std::vector<cmap::ContentRef>&)> want_names;
        std::function<std::unordered_map<uint32_t, std::string>()> maps;   ///< the maps' names by id
        std::function<uint64_t()> maps_serial;
        std::function<std::string(const chat::LinkRow&)> facts;            ///< of a skin, skill or trait
        /// The files of an object, the likely picture first; while map_ready() only.
        std::function<std::vector<uint32_t>(uint32_t type, uint32_t id)> files;
        /// The files of what an item gives: its skin, outfit or mount skin.
        std::function<std::vector<uint32_t>(uint32_t item)> given_files;
        std::function<FileKind(uint32_t file)> file_kind;
        std::function<Icon(Gw2Dat* dat, const std::vector<uint32_t>& files, int side)> read_icon;       ///< on a worker
        std::function<ripper::ImageRgba(Gw2Dat* dat, const std::vector<uint32_t>& files)> read_picture;   ///< on a worker
        /// Reads texts by number, with the keys of the link they came with. On a worker.
        std::function<std::vector<chat::TextAnswer>(Gw2Dat* dat, const std::vector<chat::TextAsk>& asks)> read_texts;
        std::function<std::optional<uint32_t>(uint32_t dye)> dye_rgb;     ///< 0xRRGGBB
        /// Every object with its name of a type that has no list here: dyes, gliders, doorways, mount skins.
        std::function<std::vector<std::pair<uint32_t, std::string>>(uint32_t type)> all_names;
        std::function<void(uint32_t file)> open_file;                     ///< in the main window's viewer
        std::function<bool(uint32_t map)> open_map;                       ///< in the Map Window; false: the map has no file
        std::function<void(const cschema::ContentObjectId&)> open_object; ///< in the object tree
        std::function<void(const chat::LookLink&)> open_look;             ///< on a character, in Character Creation
    };
    /// Everything but file_kind and open_object, which the shell's window has.
    static Host app_host();

    struct Row {
        std::string name;    ///< "" for none
        std::string about, id, link, users;
        int kind = 0, mark = 0;
        uint32_t key = 0;    ///< what its picture is kept by
    };
    struct Kind {
        int kind = -1;
        std::string label;
        size_t count = 0;
    };
    struct Mark {
        int mark = -1;
        std::string label;
        size_t count = 0;
    };
    enum class PictureState { None = 0, Loading = 1, Ready = 2 };
    struct Picked {
        bool any = false, item = false;
        bool can_model = false, can_picture = false, can_map = false;
        bool can_look = false;     ///< a wardrobe template with something in it
        int mark = 0;
        std::string title, line;   ///< "Zojja's Claymore"; "Item 46762"
        std::string about;
        std::string meaning;       ///< why it has its mark
        std::string used_by;       ///< one kind of object to a line
        std::string link;          ///< with the parts of the builder
        std::string parts;         ///< what the builder's numbers are: "Skin: Dreamwalker"
        std::string wrong;         ///< why the builder makes no link
        std::string notes;         ///< what to know before using the link, one to a line
        bool other = false;        ///< a link without a list: its lines are in parts()
        WikiThing wiki;            ///< for the button to its page
        PictureState state = PictureState::None;
        ripper::ImageRgba picture;
    };
    /// What the user typed in the item builder: numbers or links.
    struct Build {
        std::string quantity = "1", skin, upgrade1, upgrade2;
        bool operator==(const Build&) const = default;
    };
    /// A line of a link without a list: chat::LinkPart with what the window adds.
    struct Part {
        struct Dye {
            std::string name;
            std::optional<uint32_t> rgb;
        };
        std::string label, value;
        bool empty = false, hidden = false, can_change = false;
        int depth = 0;
        uint32_t key = 0;          ///< what its picture is kept by; 0: it has none
        std::vector<Dye> dyes;
    };
    /// What the picked line of such a link can be changed to.
    struct Edit {
        bool any = false, dyes = false;
        std::string label, hint;
        std::string dye_names;     ///< as typed: with commas
        bool shown = true;
        bool can_hide = false;
    };
    static constexpr int kPicture = 192;   ///< the picture's side, at most, pixels

    explicit ChatLinkTool(Host host);
    ~ChatLinkTool();
    ChatLinkTool(const ChatLinkTool&) = delete;
    ChatLinkTool& operator=(const ChatLinkTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t at)> on_row;   ///< that row has its name or its picture now

    void start();

    std::vector<Kind> kinds() const;
    int kind() const { return query_.kind; }
    void pick_kind(int kind);
    std::vector<Mark> marks() const;
    int mark() const { return query_.mark; }
    void pick_mark(int mark);
    const std::string& typed() const { return typed_; }
    void search(const std::string& typed);
    LinkColumn column() const { return query_.column; }
    bool ascending() const { return query_.ascending; }
    void sort_by(LinkColumn column);

    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at);
    /// The picture of a row on show; null while it is read, without pixels when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const Icon* icon(size_t at, int side);
    int picked_row() const { return picked_row_; }
    void pick(int at);
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    const Picked& picked() const { return picked_; }
    const Build& build() const { return build_; }
    void set_build(const Build& build);

    /// @name A link without a list
    /// @{
    static std::vector<std::string> starts();   ///< the kinds to make by hand: "Coins"
    void start_link(size_t start);
    size_t part_count() const { return parts_.size(); }
    Part part(size_t at) const;
    const Icon* part_icon(size_t at, int side);       ///< as icon()
    int picked_part() const { return picked_part_; }
    void pick_part(int at);
    Edit edit() const;
    /// Each puts the new link in the search box, or says in picked().wrong why not.
    void change(const std::string& typed);
    void change_dyes(const std::string& typed);
    /// Both in one, for a window with one button: what was typed, and the dyes when they are other ones.
    void change_all(const std::string& typed, const std::string& dyes);
    void show_part(bool shown);
    /// @}
    /// The picked link's object; nullopt for a link without a list.
    struct PickedObject {
        uint32_t type = 0;
        cschema::ContentObjectId id;
    };
    std::optional<PickedObject> picked_object() const;
    void open_model();
    void open_picture();
    void open_object();
    void open_look();
    void open_map();

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_ || listing_; }
    /// How far the reading is, 0 to 1; below 0: not known.
    float progress() const;
    /// How long the last of each took, in milliseconds (the tour's log).
    struct Times {
        double read = 0, name = 0, list = 0;
    };
    const Times& times() const { return times_; }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void gather();
    void list();
    void timer(UINT_PTR id);
    void next_icons();
    void show_picked();
    void show_waiting();
    void apply_build();
    std::string name_of(uint32_t row) const;
    std::pair<uint32_t, uint32_t> named_by(const chat::LinkRow& row) const;
    std::vector<uint32_t> icon_files(const chat::LinkRow& row) const;
    const Icon* icon_of(uint32_t key, int side, const std::function<std::vector<uint32_t>()>& files);
    std::string part_name(uint32_t type, uint32_t id);
    chat::LinkWords words();
    void show_other();
    void ask_texts(std::vector<chat::TextAsk> asks);
    void take_keys();
    void changed_link(const chat::LinkChange& change);
    std::string about(const chat::LinkRow& row) const;
    std::string used_by(const chat::LinkRow& row) const;

    Host host_;
    std::shared_ptr<const chat::LinkList> list_;
    std::shared_ptr<const NamedLinks> links_;
    std::unordered_map<uint32_t, std::string> maps_;
    LinkQuery query_;
    LinkView view_;
    std::string typed_, error_;
    FavoriteWait wait_;
    bool reveal_ = false;             ///< the list on its way scrolls to the row picked
    int picked_row_ = -1;             ///< in view_.rows
    int64_t picked_link_ = -1;        ///< in list_->rows()
    Picked picked_;
    Build build_;
    uint32_t model_file_ = 0, picture_file_ = 0;
    std::unordered_map<uint32_t, std::string> late_;   ///< names that came after links_, by row
    std::map<uint32_t, int> waiting_;                  ///< rows whose name was asked for -> looks at it so far
    std::vector<cmap::ContentRef> want_;
    std::shared_ptr<const chat::LinkFacts> facts_;
    std::vector<chat::LinkPart> parts_;                ///< of query_.search.link
    int picked_part_ = -1;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> part_keys_;   ///< type, id -> what its picture is kept by
    std::map<std::pair<uint32_t, uint32_t>, int> waiting_parts_;    ///< as waiting_, by type and id
    std::unordered_map<uint32_t, std::string> texts_;  ///< by number, as stored: read for a link, or opened by its key
    std::set<uint32_t> asked_texts_;
    std::string key_notes_;                            ///< what became of the pasted link's keys
    char_editor::RecentCache<Icon> icons_{1024};
    int icon_side_ = 0;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> wanted_icons_;   ///< row, files; the newest last
    std::unordered_map<uint32_t, size_t> shown_at_;    ///< by row: where the list last asked for it
    Times times_;
    double list_started_ = 0;
    uint64_t archive_ = 0, epoch_ = 0, maps_serial_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, list_gen_ = 0, pick_gen_ = 0, link_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, listing_ = false, decoding_ = false, icon_timer_ = false, name_timer_ = false;
    bool map_was_ready_ = false;
    std::unique_ptr<Impl> impl_;      // last: its results use the rest
};

} // namespace castlemist::ui::shell
