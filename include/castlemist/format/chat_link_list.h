/// @file
/// @brief Every chat link the archive can give: one for each item, skill, recipe, skin,
///        achievement, map point, trait and outfit in the content packs.
/// @ingroup format
///
/// A link names one of these by its data id (chat_link.h). load_link_list() reads the packs
/// once and keeps what tells the links apart: the number of the name's text, which other
/// objects point at the object, and whether the developers keep it in a folder for tests or
/// old things. None of that says a link works in the game: only the game can.
///
/// The other links have no list here. Coins, build, wardrobe and travel templates and player
/// links are made of values, not of one object; a WvW objective's needs a map too; and any
/// number of a text makes an NPC text link. What the numbers in them mean is gathered on the
/// way (chat_link_facts.h), and chat_link_words.h puts them into words.
#pragma once

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_facts.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::chat {

/// A kind of link that names one object.
struct LinkKind {
    const char* name;   ///< "Map point"
    const char* many;   ///< "Map points"
    uint32_t type;      ///< its content type
    uint8_t header;     ///< the link's first byte
};
inline constexpr size_t kLinkKinds = 8;
/// In the order of a list. A LinkRow::kind is a place in it.
const std::array<LinkKind, kLinkKinds>& link_kinds();
int link_kind_of_header(uint8_t header);   ///< -1: not one of them
/// The kind called @p name: "item", "Items", "map-points"; -1 for no such kind.
int link_kind_called(std::string_view name);
inline constexpr uint8_t kItemLinks = 0, kSkillLinks = 1, kRecipeLinks = 2, kSkinLinks = 3, kAchievementLinks = 4,
                         kMapPointLinks = 5, kTraitLinks = 6, kOutfitLinks = 7;

/// What the archive proves about a link's object, the best first.
enum class LinkMark : uint8_t {
    Used,     ///< it has a name, and other objects point at it
    Named,    ///< it has a name; nothing in the archive points at it
    Locked,   ///< it has a name that is locked
    NoName,   ///< it stores no name at all
    Test,     ///< the developers call it a test or a left-over
};
inline constexpr size_t kLinkMarks = 5;
const char* link_mark_name(LinkMark mark);     ///< "Named, in use"
const char* link_mark_meaning(LinkMark mark);  ///< one plain sentence

struct LinkRow {
    static constexpr uint32_t kUnknownText = 0xFFFFFFFF;   ///< a game update moved the field: not known
    uint32_t id = 0;          ///< the data id the link holds
    uint32_t offset = 0;      ///< the object's place in its pack
    uint32_t text = 0;        ///< the number of its name's text; 0: it has none
    uint32_t about = 0;       ///< an item: the number of its description's text; 0: it has none
    uint32_t target = 0;      ///< a recipe: the item it makes; a map point: its map's id
    uint32_t first_user = 0, users = 0;
    uint16_t folder = 0;
    uint8_t kind = 0;
    uint8_t pack = 0;
    uint8_t what = 0xff;      ///< an item's type; a map point's kind (map_point_name); 0xff not known
    uint8_t rarity = 0xff;    ///< an item's
    uint8_t level = 0;        ///< an item's
    bool test = false;        ///< in a folder for tests or old things (test_folder)
};

/// An object that points at a link's object, or whose part does.
struct LinkUser {
    uint32_t type = 0;
    uint32_t id = 0;          ///< its data id; without one its uid
    bool data_id = false;
    auto operator<=>(const LinkUser&) const = default;
};

/// "Landmark", "Waypoint", "Unlock point", "Vista"; nullptr for another number.
const char* map_point_name(uint8_t what);
/// The part of a dotted folder path that says the developers keep tests or old things there
/// ("Gw2.Common.Item.Test.MTX": "Test"); "" for none. Whole folder names only.
std::string_view test_folder(std::string_view folder);
/// Whether a name says itself that it is not for players: "(Unused)", "DO NOT LOCALIZE".
/// A name that only has "test" in it is not enough: "Test Subject Captivity" is a real item.
bool test_name(std::string_view name);

/// Never changes once built, so any thread may read it.
class LinkList {
public:
    /// By kind, then id.
    const std::vector<LinkRow>& rows() const { return rows_; }
    /// A kind's rows: the first and the one after the last.
    std::pair<size_t, size_t> of_kind(size_t kind) const { return {first_[kind], first_[kind + 1]}; }
    /// The row of a link; -1 when the archive has no such object.
    int find(size_t kind, uint32_t id) const;
    std::span<const LinkUser> users(const LinkRow& row) const { return {users_.data() + row.first_user, row.users}; }
    std::string_view folder(const LinkRow& row) const { return folders_[row.folder]; }
    cschema::ContentObjectId object(const LinkRow& row) const { return {packs_[row.pack], row.offset}; }
    std::string link(const LinkRow& row) const;
    /// @p name: what can be shown for it, "" for nothing (a recipe shows the item it makes).
    static LinkMark mark(const LinkRow& row, std::string_view name);

private:
    friend struct LinkListBuilder;
    std::vector<LinkRow> rows_;
    std::array<size_t, kLinkKinds + 1> first_{};
    std::vector<LinkUser> users_;
    std::vector<std::string> folders_;
    std::vector<uint32_t> packs_;
};

/// The number of a text an item link can carry a key for; 0: the item, or its upgrade, has none.
uint32_t item_text_number(const LinkList& list, const LinkFacts& facts, const ItemLink& item, ItemText what);

struct LinkListLoad {
    std::shared_ptr<const LinkList> list;   ///< null when it failed or was stopped
    std::shared_ptr<const LinkFacts> facts;                ///< with the list
    std::shared_ptr<const cmap::ContentTextNames> names;   ///< with texts only: the names in the game's own text, and those of colours, gliders, mounts and other things a link names
    std::string error;
    bool stopped = false;
};

/// Reads every content pack, one at a time. @p progress(done) runs after each, @p stop is
/// asked before each. With @p texts it reads the names too. Any thread.
LinkListLoad load_link_list(const cschema::ReadContentPack& read_pack, const std::function<void(size_t done)>& progress = {},
                            const std::function<bool()>& stop = {}, const cmap::TextSource* texts = nullptr,
                            std::string_view folder_table = cschema::known_namespace_table());

} // namespace castlemist::chat
