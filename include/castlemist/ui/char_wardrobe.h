/// @file
/// @brief Character Creation's wardrobe: every skin and outfit of the archive by slot, found by name,
///        with its icon.
/// @ingroup ui
///
/// After upstream castlemist's wardrobe (src/ui/detail/wardrobe.h, commit 92f9ed7; Ridwan
/// Hidayatullah, MIT): the list is matched to the race once, not at every key, and a skin is
/// found by a part of its name or by its exact number. Where upstream asks its API catalogue
/// what a skin is, this reads it from the content map (cmap::SkinFacts).
///
/// The list and the filter are plain functions; CharWardrobe adds the workers. UI thread only.

#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/infusions.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_editor_source.h"
#include "castlemist/ui/picture_side.h"

namespace castlemist::ui {
class ToolWorker;
}

namespace castlemist::ui::char_editor {

/// One skin of the archive, as the content map and the name file have it.
struct WardrobeSkin {
    uint32_t skin = 0;
    std::string name;               ///< "" = none known
    cmap::SkinFacts facts;
    uint64_t token = 0;             ///< cmap::skin_token
    std::vector<uint32_t> files;    ///< what its record names: the model, the icon, race variants
    bool outfit = false;            ///< an outfit: skin is its id, token its coat's, and files its icon
    bool model = true;              ///< weapons and back items: one of the files is a model
};

/// What a race has for the skins, and what any race has.
struct WardrobePieces {
    std::set<std::pair<uint64_t, int>> pieces;   ///< (appearance token, Slot) it has a model for
    std::set<uint64_t> any_tokens;               ///< the tokens some race has a model for
    std::string race;                            ///< "CharrMale"; for the infusions
};

/// What @p race and the race it shares pieces with have.
WardrobePieces wardrobe_pieces(const composite::Composite& comp, const composite::CompositeRace& race);

/// The same, matched to a race.
struct WardrobeRow {
    uint32_t skin = 0;
    std::string name, key;          ///< key: the name in lower case, for the filter
    cmap::SkinFacts facts;
    std::vector<uint32_t> icons;    ///< files to try for the icon, the likely one first
    uint32_t slots = 0;             ///< a bit per Slot it can go in
    bool fits = true;               ///< the race can wear it
    bool outfit = false;            ///< an outfit: skin is its id
    bool model = true;              ///< some race can; false: no piece or no model is known
    bool infusion = false;          ///< an infusion: skin is its item's id, 0 for "None"
    std::string detail;             ///< an infusion's second line
    std::string hint;               ///< and what of it no picture here shows, "" for nothing
    /// What its icon is kept by: an outfit and a skin can have the same number.
    uint32_t icon_key() const { return outfit ? skin | 0x80000000u : infusion ? skin | 0x40000000u : skin; }
};

/// WardrobeRow::slots of an infusion: a bit no Slot has.
inline constexpr uint32_t kInfusionBit = 1u << static_cast<int>(Slot::Count);
/// "None", then the infusions by name, as @p race ("CharrMale") shows them: what does nothing to it does not fit.
/// @p name: an item's name, "" when it is not known.
std::vector<WardrobeRow> infusion_rows(const infusion::Table& table, const std::string& race,
                                       const std::function<std::string(uint32_t)>& name);

/// The slots a skin can go in, a bit each; 0 for tools and what is not known. Two-handed weapons,
/// scepters and bundles go in the main hand; focus, torch and warhorn in the off hand.
uint32_t wardrobe_slots(const cmap::SkinFacts& facts);

/// A bundle: what a player picks up and holds in place of the weapons.
bool is_bundle(const cmap::SkinFacts& facts);

/// The skins that can go in some slot, by name (those without one last), matched to a race's
/// pieces. Weapons and back items with a model fit every race. An outfit
/// fits with its coat.
std::vector<WardrobeRow> match_wardrobe(const std::vector<WardrobeSkin>& skins, const WardrobePieces& race);

/// The rows for @p slot, by index: every word of @p query is in the name, whatever the case, or
/// the query is the skin's number. Without a query only what fits the race; with one, what does
/// not fit comes after the rest. Without a name one shows only by number, unless none in
/// the slot has one.
/// Bundles come last, together, also those without a name (most of them); "bundle" finds them.
std::vector<uint32_t> find_in_wardrobe(const std::vector<WardrobeRow>& rows, Slot slot, std::string_view query);
/// The same for more than one slot at once: a bit each in @p slots.
std::vector<uint32_t> find_in_wardrobe(const std::vector<WardrobeRow>& rows, uint32_t slots, std::string_view query);

/// "Heavy", "Greatsword", "Back item", "Outfit"; "Not made for Charr Male" when it does not fit; "No piece for
/// any race" (armor) or "No model found" when it fits none.
std::string wardrobe_detail(const WardrobeRow& row, const std::string& race);
/// The name; "Skin 517" or "Outfit 12" without one.
std::string wardrobe_name(const WardrobeRow& row);

/// Keeps the @p limit values used last.
template <typename T, typename Key = uint32_t>
class RecentCache {
public:
    explicit RecentCache(size_t limit) : limit_(limit) {}
    /// Null when it is not (or no longer) there. A find counts as a use.
    const T* find(Key key) {
        const auto it = at_.find(key);
        if (it == at_.end()) return nullptr;
        order_.splice(order_.begin(), order_, it->second);
        return &it->second->second;
    }
    void put(Key key, T value) {
        if (const auto it = at_.find(key); it != at_.end()) {
            it->second->second = std::move(value);
            order_.splice(order_.begin(), order_, it->second);
            return;
        }
        order_.emplace_front(key, std::move(value));
        at_[key] = order_.begin();
        while (order_.size() > limit_) {
            at_.erase(order_.back().first);
            order_.pop_back();
        }
    }
    size_t size() const { return order_.size(); }
    size_t limit() const { return limit_; }

private:
    size_t limit_;
    std::list<std::pair<Key, T>> order_;   // the last used first
    std::unordered_map<Key, typename std::list<std::pair<Key, T>>::iterator> at_;
};

/// A decoded icon; no pixels when the skin has none that can be read.
struct WardrobeIcon {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

/// A skin's files in the order to try them for its icon: a record names the model first, then the icon.
std::vector<uint32_t> icon_order(std::vector<uint32_t> files);
/// The same for a skin by its number. Reads the content map: UI thread, while it is there and not being built.
std::vector<uint32_t> skin_icon_files(uint32_t skin);
/// The first of @p files that is a picture, at most @p side pixels wide and high (picture_side.h). Workers only.
WardrobeIcon read_icon(Gw2Dat& dat, const std::vector<uint32_t>& files, int side);

class Editor;

class CharWardrobe {
public:
    static constexpr int kIconSide = 48;        ///< px, at most, unless a window says how large it draws them
    static constexpr size_t kIconLimit = 512;   ///< icons kept
    static constexpr size_t kWantedLimit = 64;  ///< icons waited for; older ones scrolled away

    explicit CharWardrobe(Gw2Dat& dat);
    ~CharWardrobe();
    CharWardrobe(const CharWardrobe&) = delete;
    CharWardrobe& operator=(const CharWardrobe&) = delete;

    std::function<void()> on_rows;                               ///< rows() or state() changed
    std::function<void(const std::vector<uint32_t>&)> on_icons;  ///< these rows' icons came in, by icon_key()

    enum class State {
        NoRace,    ///< build one first
        NoIndex,   ///< no content map, and no index to build one from
        NoMap,     ///< the content map is being built
        Loading,   ///< the list is being made
        NoNames,   ///< there, but no skin has a name: they were never downloaded
        Ready
    };
    State state() const { return state_; }
    /// One line for the user when there is something to say, else "".
    std::string note() const;

    /// Matches the skins to the race @p editor has built. On a worker; on_rows when done.
    void load(const Editor& editor);
    /// The same for a race's pieces known otherwise (wardrobe_pieces); none: no race yet.
    void load(std::optional<WardrobePieces> race);
    const std::vector<WardrobeRow>& rows() const { return rows_; }

    /// The icon of a row on show; null while it is not there, and then it is asked for.
    /// All are read at most @p side pixels wide and high; another side than before reads them again.
    const WardrobeIcon* icon(const WardrobeRow& row, int side = kIconSide);
    size_t icons_kept() const { return icons_.size(); }

    /// Starts the game's name download (Tools > Download all game names), and reads the names
    /// again as they come.
    void download_names();
    bool downloading() const { return downloading_; }

private:
    void match();
    void next_icons();

    Gw2Dat& dat_;
    std::unique_ptr<ToolWorker> worker_;
    std::shared_ptr<std::map<uint32_t, bool>> model_files_ = std::make_shared<std::map<uint32_t, bool>>();   // the worker's
    State state_ = State::NoRace;
    WardrobePieces pieces_;
    std::vector<WardrobeRow> rows_;
    bool have_race_ = false, downloading_ = false, decoding_ = false;
    bool icon_timer_ = false;   ///< running: asking for more rows must not put it off again
    unsigned generation_ = 0;
    RecentCache<WardrobeIcon> icons_{kIconLimit};
    int icon_side_ = kIconSide;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> wanted_;   // icon_key, files; the newest last
};

} // namespace castlemist::ui::char_editor
