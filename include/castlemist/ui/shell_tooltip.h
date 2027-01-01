/// @file
/// @brief The "Tooltip" card of Game content, the object tree and All chat links: the game's
///        own tooltip of the skill, buff, trait or item on show. Below the Slint surface.
/// @ingroup ui
///
/// The numbers come from format/tooltip.h, worked out on a worker. The first card that is
/// open reads the content packs (a few seconds, once); clear() lets go of them. The game mode,
/// the reader's own numbers and whether the card is folded are the same for every card and
/// last until the app closes.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/tooltip.h"
#include "castlemist/ui/char_wardrobe.h"

struct Gw2Dat;

namespace castlemist::ui::shell {

/// A line of the card.
struct TooltipRow {
    bool title = false;       ///< a title over the lines that follow
    std::string text;         ///< "Damage: 372"
    std::string note;         ///< "with Weaver", ""
    std::string stacks;       ///< the number on the picture, ""
    uint32_t icon = 0;        ///< a picture file, 0 for none
    std::string pve;          ///< not the same in PvE: "In PvE: Damage: 372"; "" when it is the same
    bool operator==(const TooltipRow&) const = default;
};
/// The lines with their titles. Pure.
std::vector<TooltipRow> tooltip_rows(const tooltip::Tooltip& t);
/// Cost, recharge and the like, one row each.
std::vector<TooltipRow> tooltip_corner(const tooltip::Tooltip& t);
/// "Exotic · Axe"; "" for none.
std::string tooltip_about(const tooltip::Tooltip& t);
/// What the reader typed as a number: 0 to 100,000; @p usual for anything else.
float tooltip_number(const std::string& typed, float usual);

/// What all cards share.
struct TooltipChoice {
    tooltip::Mode mode = tooltip::Mode::PvE;
    tooltip::Numbers numbers;
    bool open = true;
    bool operator==(const TooltipChoice&) const = default;
};
const TooltipChoice& tooltip_choice();
void set_tooltip_choice(const TooltipChoice& choice);

class TooltipCard {
public:
    using Icon = char_editor::WardrobeIcon;
    /// How the card reads the archive; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        struct Book {
            std::unique_ptr<tooltip::Tooltips> tips;
            std::function<int(uint64_t, uint64_t)> evade;
        };
        std::function<Book(Gw2Dat* dat)> read;                  ///< on a worker
        std::function<Icon(Gw2Dat* dat, uint32_t file, int side)> icon;   ///< on a worker
    };
    static Host app_host();

    enum class State { None, Folded, Loading, Ready, Error };

    explicit TooltipCard(Host host = app_host());
    ~TooltipCard();
    TooltipCard(const TooltipCard&) = delete;
    TooltipCard& operator=(const TooltipCard&) = delete;

    std::function<void()> on_change;

    /// The object on show; a @p type without a tooltip shows none.
    void show(uint32_t type, const cschema::ContentObjectId& object);
    /// Shows none and lets go of what was read.
    void clear();

    State state() const { return state_; }
    const tooltip::Tooltip& tip() const { return tip_; }
    /// Null while there is none.
    const Icon* icon(uint32_t file) const;
    /// They are read at most this many pixels wide and high (picture_side.h); another side than before reads them again.
    void set_icon_side(int side);
    std::string text() const { return tooltip::plain_text(tip_); }

private:
    friend void set_tooltip_choice(const TooltipChoice&);
    struct Impl;
    void ask();
    void set_state(State s);

    Host host_;
    uint32_t type_ = 0;
    cschema::ContentObjectId object_;
    State state_ = State::None;
    tooltip::Tooltip tip_;
    std::map<uint32_t, Icon> icons_;
    int icon_side_ = char_editor::CharWardrobe::kIconSide;
    unsigned generation_ = 0;
    uint64_t archive_ = 0;
    bool ready_ = false;      ///< the packs are read: an answer takes a moment only
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
